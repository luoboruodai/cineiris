// KinoLens v2 — Squad D: Film & framing finish implementation.
// Pipeline order: halation -> black point -> highlight rolloff -> grain -> bars.
// Black point, rolloff, grain and bars are per-pixel/per-row pointwise operations
// and run fused in one deterministic pass after the neighborhood halation blur.

#include "core/film_finish.h"

#include "core/render_pipeline.h"  // Header-only detail::parallelForChunks / thread overrides.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

namespace aliris {
namespace {

constexpr float kLumR = 0.2126f;
constexpr float kLumG = 0.7152f;
constexpr float kLumB = 0.0722f;

inline float finiteOr(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

inline float clampRange(float v, float lo, float hi, float fallback) {
    return std::clamp(finiteOr(v, fallback), lo, hi);
}

inline float sanitizeColor(float v) {
    if (std::isnan(v)) return 0.0f;
    if (v > 1.0e30f) return 1.0e30f;  // includes +Inf
    if (v < -1.0e30f) return -1.0e30f;  // includes -Inf
    return v;
}

inline int roundHalfUpPositive(double v) {
    return static_cast<int>(std::floor(v + 0.5));
}

// Normalized 1D horizontal box of half-width r with replicated edges.
// Parallel over independent rows; each row accumulates in double in strict
// left-to-right order, so results are bit-identical for any worker count.
void horizontalBoxPass(const float* src, float* dst, int w, int h, int r) {
    const double invNorm = 1.0 / static_cast<double>(2 * r + 1);
    const int lastX = w - 1;
    detail::parallelForChunks(h, detail::resolveThreadCount(h), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float* row = src + static_cast<size_t>(y) * w;
            float* out = dst + static_cast<size_t>(y) * w;
            double sum = 0.0;
            for (int j = -r; j <= r; ++j) {
                sum += static_cast<double>(row[std::clamp(j, 0, lastX)]);
            }
            for (int x = 0; x < w; ++x) {
                out[x] = static_cast<float>(sum * invNorm);
                if (x + 1 < w) {
                    const int lx = (x < r) ? 0 : (x - r);
                    const int ex = x + 1 + r;
                    const int e = (ex > lastX) ? lastX : ex;
                    sum = (sum - static_cast<double>(row[lx])) + static_cast<double>(row[e]);
                }
            }
        }
    });
}

// Normalized 1D vertical box of half-width r with replicated edges.
// Parallel over disjoint column spans; each column accumulates in double from
// top to bottom in strict order, independent of span partitioning.
void verticalBoxPass(const float* src, float* dst, int w, int h, int r) {
    const double invNorm = 1.0 / static_cast<double>(2 * r + 1);
    const int lastY = h - 1;
    detail::parallelForChunks(w, detail::resolveThreadCount(w), [&](int x0, int x1) {
        for (int bx = x0; bx < x1; bx += 32) {
            const int bn = std::min(32, x1 - bx);
            double sums[32] = {};
            for (int j = -r; j <= r; ++j) {
                const int sy = std::clamp(j, 0, lastY);
                const float* row = src + static_cast<size_t>(sy) * w + bx;
                for (int k = 0; k < bn; ++k) {
                    sums[k] += static_cast<double>(row[k]);
                }
            }
            for (int y = 0; y < h; ++y) {
                float* out = dst + static_cast<size_t>(y) * w + bx;
                for (int k = 0; k < bn; ++k) {
                    out[k] = static_cast<float>(sums[k] * invNorm);
                }
                if (y + 1 < h) {
                    const int ly = std::clamp(y - r, 0, lastY);
                    const int ey = std::clamp(y + 1 + r, 0, lastY);
                    const float* leave = src + static_cast<size_t>(ly) * w + bx;
                    const float* enter = src + static_cast<size_t>(ey) * w + bx;
                    for (int k = 0; k < bn; ++k) {
                        sums[k] = (sums[k] - static_cast<double>(leave[k])) +
                                  static_cast<double>(enter[k]);
                    }
                }
            }
        }
    });
}

// Exact unsigned 32-bit wraparound lattice hash -> zero-mean unit-variance noise.
inline float grainNoise(uint32_t randomSeed, uint32_t grainSeed, uint32_t ix, uint32_t iy,
                        uint32_t channel) {
    uint32_t u = randomSeed ^ (grainSeed * 0x9e3779b9u) ^ (ix * 0x85ebca6bu) ^
                 (iy * 0xc2b2ae35u) ^ (channel * 0x27d4eb2du);
    u ^= u >> 16;
    u *= 0x7feb352du;
    u ^= u >> 15;
    u *= 0x846ca68bu;
    u ^= u >> 16;
    const double unit = (static_cast<double>(u >> 8) + 0.5) / 16777216.0 - 0.5;
    return static_cast<float>(std::sqrt(12.0) * unit);
}

struct FilmWorkspace {
    std::vector<float> b0;
    std::vector<float> b1;
    std::vector<float> b2;
    std::vector<float> b3;
    std::vector<float> lattice;  // 4 planar fields of lw * lh floats
    std::vector<int> xIx;
    std::vector<double> xFx;
};

thread_local FilmWorkspace g_ws;

}  // namespace

void applyFilmFinish(FloatImage& image, const IrisParams& params, const RenderContext& ctx) {
    // Sanitize knobs to documented ranges before testing bypass (pure scalar ops).
    const float halationAmount = clampRange(params.halationAmount, 0.0f, 1.0f, 0.0f);
    // Pixel sizes already scaled by downsample X in ae_params.h with a 0.25 buffer-px
    // floor; accept that floor here so downsampled grain/halation stay faithful.
    const float halationRadiusPx = clampRange(params.halationRadiusPx, 0.25f, 64.0f, 6.0f);
    const float grainAmount = clampRange(params.grainAmount, 0.0f, 0.2f, 0.0f);
    const float grainSizePx = clampRange(params.grainSizePx, 0.25f, 8.0f, 1.5f);
    const float grainChroma = clampRange(params.grainChroma, 0.0f, 1.0f, 0.15f);
    const int grainSeedClamped = std::clamp(params.grainSeed, 0, 65535);
    const float rolloff = clampRange(params.rolloff, 0.0f, 1.0f, 0.0f);
    const float blackPoint = clampRange(params.blackPoint, -0.1f, 0.1f, 0.0f);
    const float customAspect = clampRange(params.customAspect, 1.0f, 4.0f, 2.39f);

    double barsA = 0.0;
    switch (params.barsAspect) {
        case BarsAspect::Flat185: barsA = 1.85; break;
        case BarsAspect::Univisium200: barsA = 2.00; break;
        case BarsAspect::Scope239: barsA = 2.39; break;
        case BarsAspect::Ultra276: barsA = 2.76; break;
        case BarsAspect::Custom: barsA = static_cast<double>(customAspect); break;
        case BarsAspect::Off:
        default: barsA = 0.0; break;
    }

    // 1. Zero-allocation disabled bypass: bit-exact image.
    if (halationAmount <= 0.0f && grainAmount <= 0.0f && rolloff <= 0.0f &&
        blackPoint == 0.0f && barsA <= 0.0) {
        return;
    }

    const int w = image.width;
    const int h = image.height;
    if (w <= 0 || h <= 0) return;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (image.pixels.size() < n) return;

    const int radius = std::max(0, roundHalfUpPositive(static_cast<double>(halationRadiusPx)));
    const bool doHalation = (halationAmount > 0.0f && radius > 0);
    const bool doBlackPoint = (blackPoint != 0.0f);
    const bool doRolloff = (rolloff > 0.0f);
    const bool doGrain = (grainAmount > 0.0f);
    const bool doBars = (barsA > 0.0);

    // 2. Film halation: h = alpha * max(Y - 0.65, 0); halo = max(D(r)(h) - h, 0).
    FilmWorkspace& ws = g_ws;
    if (doHalation) {
        ws.b0.resize(n);
        ws.b1.resize(n);
        ws.b2.resize(n);
        ws.b3.resize(n);
        detail::parallelForChunks(h, detail::resolveThreadCount(h), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(w);
                for (int x = 0; x < w; ++x) {
                    const size_t i = rowOff + static_cast<size_t>(x);
                    const PixelF& p = image.pixels[i];
                    float alpha = p.a;
                    if (!std::isfinite(alpha) || alpha <= 0.0f) {
                        ws.b0[i] = 0.0f;
                        continue;
                    }
                    const float Y = kLumR * sanitizeColor(p.r) + kLumG * sanitizeColor(p.g) +
                                    kLumB * sanitizeColor(p.b);
                    const float excess = Y - 0.65f;
                    ws.b0[i] = (excess > 0.0f) ? (alpha * excess) : 0.0f;
                }
            }
        });

        // D(r) = B(r) twice. Horizontal and vertical boxes commute: H, H, V, V.
        horizontalBoxPass(ws.b0.data(), ws.b1.data(), w, h, radius);
        horizontalBoxPass(ws.b1.data(), ws.b2.data(), w, h, radius);
        verticalBoxPass(ws.b2.data(), ws.b1.data(), w, h, radius);
        verticalBoxPass(ws.b1.data(), ws.b3.data(), w, h, radius);

        detail::parallelForChunks(h, detail::resolveThreadCount(h), [&](int y0, int y1) {
            const size_t b = static_cast<size_t>(y0) * static_cast<size_t>(w);
            const size_t e = static_cast<size_t>(y1) * static_cast<size_t>(w);
            for (size_t i = b; i < e; ++i) {
                ws.b0[i] = std::max(ws.b3[i] - ws.b0[i], 0.0f);
            }
        });
    }

    // 5. Precompute grain lattice fields (pure hash per integer lattice vertex).
    int lw = 0, lh = 0;
    size_t planeSize = 0;
    if (doGrain) {
        ws.xIx.resize(static_cast<size_t>(w));
        ws.xFx.resize(static_cast<size_t>(w));
        const double gs = static_cast<double>(grainSizePx);
        for (int x = 0; x < w; ++x) {
            const double u = static_cast<double>(x) / gs;
            const int ix = static_cast<int>(std::floor(u));
            ws.xIx[static_cast<size_t>(x)] = ix;
            ws.xFx[static_cast<size_t>(x)] = u - static_cast<double>(ix);
        }
        lw = ws.xIx[static_cast<size_t>(w - 1)] + 2;
        lh = static_cast<int>(std::floor(static_cast<double>(h - 1) / gs)) + 2;
        planeSize = static_cast<size_t>(lw) * static_cast<size_t>(lh);
        ws.lattice.resize(planeSize * 4u);

        const uint32_t seed = ctx.randomSeed;
        const uint32_t gsU = static_cast<uint32_t>(grainSeedClamped);
        const int totalLatticeRows = 4 * lh;
        detail::parallelForChunks(totalLatticeRows,
                                  detail::resolveThreadCount(totalLatticeRows),
                                  [&](int r0, int r1) {
            for (int row = r0; row < r1; ++row) {
                const int field = row / lh;
                const int iy = row % lh;
                float* dstRow = ws.lattice.data() + static_cast<size_t>(field) * planeSize +
                                static_cast<size_t>(iy) * static_cast<size_t>(lw);
                for (int ix = 0; ix < lw; ++ix) {
                    dstRow[ix] = grainNoise(seed, gsU, static_cast<uint32_t>(ix),
                                            static_cast<uint32_t>(iy),
                                            static_cast<uint32_t>(field));
                }
            }
        });
    }

    // Letterbox geometry (display pixel aspect a = PAR * downsampleAspect).
    double barsH = 0.0, barsTop = 0.0;
    if (doBars) {
        float pa = ctx.pixelAspect;
        if (!std::isfinite(pa) || pa <= 0.0f) pa = 1.0f;
        float ds = ctx.downsampleAspect;
        if (!std::isfinite(ds) || ds <= 0.0f) ds = 1.0f;
        double a = static_cast<double>(pa) * static_cast<double>(ds);
        if (!std::isfinite(a) || a <= 0.0) a = 1.0;
        barsH = std::min(static_cast<double>(h),
                         static_cast<double>(w) * a / barsA);
        barsTop = (static_cast<double>(h) - barsH) * 0.5;
    }

    const float bpDenom = 1.0f - blackPoint;
    const double grainAmtD = static_cast<double>(grainAmount);
    const double sqCommon = std::sqrt(1.0 - static_cast<double>(grainChroma));
    const double sqField = std::sqrt(static_cast<double>(grainChroma));
    const double invGrainSize = 1.0 / static_cast<double>(grainSizePx);

    // 3, 4, 5, 6. Fused per-pixel pointwise chain + row letterbox multiply.
    // Alpha is never written. Pixels with alpha <= 0 (and NaN alpha) keep their
    // hidden RGB bit-exactly untouched and emit/receive nothing.
    detail::parallelForChunks(h, detail::resolveThreadCount(h), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(w);

            float covF = 1.0f;
            if (doBars) {
                const double yd = static_cast<double>(y);
                const double cov = std::clamp(
                    std::min(yd + 1.0, barsTop + barsH) - std::max(yd, barsTop), 0.0, 1.0);
                covF = static_cast<float>(cov);
            }

            int r0Off = 0;
            double fy = 0.0;
            if (doGrain) {
                const double v = static_cast<double>(y) * invGrainSize;
                const int iy = static_cast<int>(std::floor(v));
                fy = v - static_cast<double>(iy);
                r0Off = iy * lw;
            }
            const double fy1 = 1.0 - fy;
            const size_t pStride = planeSize;

            for (int x = 0; x < w; ++x) {
                const size_t i = rowOff + static_cast<size_t>(x);
                PixelF& p = image.pixels[i];
                const float alpha = p.a;
                if (!(alpha > 0.0f)) continue;  // NaN, -0.0, <= 0: leave untouched.

                float r = sanitizeColor(p.r);
                float g = sanitizeColor(p.g);
                float b = sanitizeColor(p.b);

                if (doHalation) {
                    const float add = halationAmount * ws.b0[i];
                    r += add;  // (1, 0.24, 0.06) red-biased fringe
                    g += add * 0.24f;
                    b += add * 0.06f;
                }

                if (doBlackPoint) {
                    r = std::max(0.0f, (r - blackPoint) / bpDenom);
                    g = std::max(0.0f, (g - blackPoint) / bpDenom);
                    b = std::max(0.0f, (b - blackPoint) / bpDenom);
                }

                if (doRolloff) {
                    const float Y = kLumR * r + kLumG * g + kLumB * b;
                    if (Y > 0.75f) {
                        const double Yd = static_cast<double>(Y);
                        const double xd = Yd - 0.75;
                        const double Td = 0.75 + 0.25 * xd / (0.25 + xd);
                        const float scale = static_cast<float>(
                            1.0 + static_cast<double>(rolloff) * (Td / Yd - 1.0));
                        r *= scale;
                        g *= scale;
                        b *= scale;
                    }
                }

                if (doGrain) {
                    const float Y = kLumR * r + kLumG * g + kLumB * b;
                    const double l = static_cast<double>(std::clamp(Y, 0.0f, 1.0f));
                    const double gScale = grainAmtD * std::sqrt(4.0 * l * (1.0 - l));

                    const size_t ix = static_cast<size_t>(ws.xIx[static_cast<size_t>(x)]);
                    const double fx = ws.xFx[static_cast<size_t>(x)];
                    const double fx1 = 1.0 - fx;
                    const double w00 = fx1 * fy1;
                    const double w10 = fx * fy1;
                    const double w01 = fx1 * fy;
                    const double w11 = fx * fy;
                    const double norm = 1.0 / std::sqrt(
                        w00 * w00 + w10 * w10 + w01 * w01 + w11 * w11);

                    const size_t li = static_cast<size_t>(r0Off) + ix;
                    const size_t lo = static_cast<size_t>(lw);
                    const float* lat = ws.lattice.data() + li;

                    const double n0 = (w00 * lat[0] + w10 * lat[1] +
                                       w01 * lat[lo] + w11 * lat[lo + 1]) * norm;
                    const double n1 = (w00 * lat[pStride] + w10 * lat[pStride + 1] +
                                       w01 * lat[pStride + lo] + w11 * lat[pStride + lo + 1]) * norm;
                    const double n2 = (w00 * lat[2 * pStride] + w10 * lat[2 * pStride + 1] +
                                       w01 * lat[2 * pStride + lo] + w11 * lat[2 * pStride + lo + 1]) * norm;
                    const double n3 = (w00 * lat[3 * pStride] + w10 * lat[3 * pStride + 1] +
                                       w01 * lat[3 * pStride + lo] + w11 * lat[3 * pStride + lo + 1]) * norm;

                    r = static_cast<float>(std::max(0.0, static_cast<double>(r) +
                        gScale * (sqCommon * n0 + sqField * n1)));
                    g = static_cast<float>(std::max(0.0, static_cast<double>(g) +
                        gScale * (sqCommon * n0 + sqField * n2)));
                    b = static_cast<float>(std::max(0.0, static_cast<double>(b) +
                        gScale * (sqCommon * n0 + sqField * n3)));
                }

                if (doBars) {
                    r *= covF;
                    g *= covF;
                    b *= covF;
                }

                p.r = r;
                p.g = g;
                p.b = b;
            }
        }
    });
}

}  // namespace aliris
