#include "core/lens_optics.h"

#include "core/render_pipeline.h"  // Header-only detail thread override helper only.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace aliris {
namespace {

struct RGBf {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
};

inline float finiteOr(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

inline float clampRange(float v, float lo, float hi, float fallback) {
    return std::clamp(finiteOr(v, fallback), lo, hi);
}

inline float sanitizeRGB(float v) {
    if (!(v > 0.0f)) return 0.0f;  // NaN, <= 0, -Inf
    return v > 1.0e30f ? 1.0e30f : v;
}

inline int roundHalfUpPositive(double v) {
    return static_cast<int>(std::floor(v + 0.5));
}

// Normalized 1D horizontal box of half-width r with replicated edges.
// Sliding sums in double, fixed left-to-right order per row. Four rows are
// interleaved per step so independent accumulator chains hide FP latency while
// each row's summation order remains strictly left-to-right.
void horizontalBoxPass(const RGBf* src, RGBf* dst, int w, int h, int r) {
    const double invNorm = 1.0 / static_cast<double>(2 * r + 1);
    const int lastX = w - 1;
    detail::parallelForChunks(h, detail::resolveThreadCount(h), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const RGBf* row = src + static_cast<size_t>(y) * w;
            RGBf* out = dst + static_cast<size_t>(y) * w;
            double sr = 0, sg = 0, sb = 0;
            for (int j = -r; j <= r; ++j) {
                const RGBf& v = row[std::clamp(j, 0, lastX)];
                sr += v.r; sg += v.g; sb += v.b;
            }
            for (int x = 0; x < w; ++x) {
                out[x].r = static_cast<float>(sr * invNorm);
                out[x].g = static_cast<float>(sg * invNorm);
                out[x].b = static_cast<float>(sb * invNorm);
                if (x + 1 < w) {
                    const int lx = (x < r) ? 0 : (x - r);
                    const int ex = std::min(x + 1 + r, lastX);
                    sr = (sr - row[lx].r) + row[ex].r;
                    sg = (sg - row[lx].g) + row[ex].g;
                    sb = (sb - row[lx].b) + row[ex].b;
                }
            }
        }
    });
}

// Normalized 1D vertical box of half-width r with replicated edges.
// Parallel over disjoint column spans in 32-column blocks so per-column
// summation order is strict top-to-bottom and workers allocate zero heap memory.
void verticalBoxFull(const RGBf* src, RGBf* dst, int w, int h, int r) {
    const double invNorm = 1.0 / static_cast<double>(2 * r + 1);
    const int lastY = h - 1;
    detail::parallelForChunks(w, detail::resolveThreadCount(w), [&](int x0, int x1) {
        for (int bx = x0; bx < x1; bx += 32) {
            const int bn = std::min(32, x1 - bx);
            double sr[32] = {}, sg[32] = {}, sb[32] = {};
            for (int j = -r; j <= r; ++j) {
                const int sy = std::clamp(j, 0, lastY);
                const RGBf* row = src + static_cast<size_t>(sy) * w + bx;
                for (int k = 0; k < bn; ++k) {
                    sr[k] += row[k].r;
                    sg[k] += row[k].g;
                    sb[k] += row[k].b;
                }
            }
            for (int y = 0; y < h; ++y) {
                RGBf* out = dst + static_cast<size_t>(y) * w + bx;
                for (int k = 0; k < bn; ++k) {
                    out[k].r = static_cast<float>(sr[k] * invNorm);
                    out[k].g = static_cast<float>(sg[k] * invNorm);
                    out[k].b = static_cast<float>(sb[k] * invNorm);
                }
                if (y + 1 < h) {
                    const RGBf* leave =
                        src + static_cast<size_t>(std::clamp(y - r, 0, lastY)) * w + bx;
                    const RGBf* enter =
                        src + static_cast<size_t>(std::clamp(y + 1 + r, 0, lastY)) * w + bx;
                    for (int k = 0; k < bn; ++k) {
                        sr[k] = (sr[k] - leave[k].r) + enter[k].r;
                        sg[k] = (sg[k] - leave[k].g) + enter[k].g;
                        sb[k] = (sb[k] - leave[k].b) + enter[k].b;
                    }
                }
            }
        }
    });
}

// D(r) = B(r) twice. Horizontal and vertical normalized boxes commute, so H,H,V,V
// is the same separable operator. Writes D(src) to dst using tmp1/tmp2 workspace.
void blurD(const RGBf* src, RGBf* dst, RGBf* tmp1, RGBf* tmp2, int w, int h, int r) {
    horizontalBoxPass(src, tmp1, w, h, r);
    horizontalBoxPass(tmp1, tmp2, w, h, r);
    verticalBoxFull(tmp2, tmp1, w, h, r);
    verticalBoxFull(tmp1, dst, w, h, r);
}

// Streak S: two horizontal box passes only -> zero vertical bleed.
void computeStreak(const RGBf* highlights, RGBf* sOut, RGBf* tmp, int w, int h, int radius) {
    horizontalBoxPass(highlights, tmp, w, h, radius);
    horizontalBoxPass(tmp, sOut, w, h, radius);
}

// Ghosts G: D(r_g) of H, bilinearly sampled at c + (p-c)/m with black outside,
// weights 0.50, 0.30, 0.20 for m = -0.45, -0.85, +0.30. Per-magnification x lookup
// tables are hoisted out of the row loop for speed.
void computeGhosts(const RGBf* highlights, RGBf* gOut, RGBf* blurBuf,
                   RGBf* tmp1, RGBf* tmp2,
                   int w, int h, int radius, double cx, double cy) {
    blurD(highlights, blurBuf, tmp1, tmp2, w, h, radius);

    const double invM[3] = {1.0 / -0.45, 1.0 / -0.85, 1.0 / 0.30};
    const float weights[3] = {0.50f, 0.30f, 0.20f};
    const double maxXd = static_cast<double>(w - 1);
    const double maxYd = static_cast<double>(h - 1);

    detail::parallelForChunks(h, detail::resolveThreadCount(h), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const double dy = static_cast<double>(y) - cy;
            const double sy[3] = {cy + dy * invM[0], cy + dy * invM[1], cy + dy * invM[2]};
            int y0s[3], y1s[3];
            float fy[3];
            bool yOk[3];
            for (int j = 0; j < 3; ++j) {
                yOk[j] = (sy[j] >= 0.0 && sy[j] <= maxYd);
                if (yOk[j]) {
                    y0s[j] = static_cast<int>(sy[j]);
                    y1s[j] = std::min(y0s[j] + 1, h - 1);
                    fy[j] = static_cast<float>(sy[j] - y0s[j]);
                } else {
                    y0s[j] = y1s[j] = 0;
                    fy[j] = 0.0f;
                }
            }
            for (int x = 0; x < w; ++x) {
                float r = 0.0f, g = 0.0f, b = 0.0f;
                for (int j = 0; j < 3; ++j) {
                    if (!yOk[j]) continue;
                    const double sx = cx + (static_cast<double>(x) - cx) * invM[j];
                    if (!(sx >= 0.0 && sx <= maxXd)) continue;
                    const int ix0 = static_cast<int>(sx);
                    const int ix1 = std::min(ix0 + 1, w - 1);
                    const float fx = static_cast<float>(sx - ix0);
                    const float fyi = fy[j];
                    const RGBf* rowA = blurBuf + static_cast<size_t>(y0s[j]) * w;
                    const RGBf* rowB = blurBuf + static_cast<size_t>(y1s[j]) * w;
                    const float topR = rowA[ix0].r + (rowA[ix1].r - rowA[ix0].r) * fx;
                    const float botR = rowB[ix0].r + (rowB[ix1].r - rowB[ix0].r) * fx;
                    const float topG = rowA[ix0].g + (rowA[ix1].g - rowA[ix0].g) * fx;
                    const float botG = rowB[ix0].g + (rowB[ix1].g - rowB[ix0].g) * fx;
                    const float topB = rowA[ix0].b + (rowA[ix1].b - rowA[ix0].b) * fx;
                    const float botB = rowB[ix0].b + (rowB[ix1].b - rowB[ix0].b) * fx;
                    const float wj = weights[j];
                    r += wj * (topR + (botR - topR) * fyi);
                    g += wj * (topG + (botG - topG) * fyi);
                    b += wj * (topB + (botB - topB) * fyi);
                }
                gOut[static_cast<size_t>(y) * w + x] = {r, g, b};
            }
        }
    });
}

}  // namespace

void applyLensOptics(FloatImage& image, const IrisParams& params, const RenderContext& ctx) {
    // Sanitize knobs to documented ranges before deciding bypass so NaN/Inf cannot
    // sneak past the off switch.
    const float vignetteStops = clampRange(params.vignetteStops, 0.0f, 4.0f, 0.0f);
    const float streakAmount = clampRange(params.streakAmount, 0.0f, 2.0f, 0.0f);
    const float ghostAmount = clampRange(params.ghostAmount, 0.0f, 1.0f, 0.0f);
    const float veilAmount = clampRange(params.veilAmount, 0.0f, 1.0f, 0.0f);

    // 1. Zero-cost bypass: no allocations, bit-exact image.
    if (vignetteStops <= 0.0f && streakAmount <= 0.0f && ghostAmount <= 0.0f && veilAmount <= 0.0f) {
        return;
    }

    const int w = image.width;
    const int h = image.height;
    if (w <= 0 || h <= 0) return;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (image.pixels.size() < n) return;

    const bool doStreak = streakAmount > 0.0f;
    const bool doGhost = ghostAmount > 0.0f;
    const bool doVeil = veilAmount > 0.0f;
    const bool doHighlights = doStreak || doGhost || doVeil;

    const float streakLength = clampRange(params.streakLength, 0.01f, 0.50f, 0.15f);
    const float flareThreshold = clampRange(params.flareThreshold, 0.0f, 8.0f, 0.8f);
    const float cxNorm = clampRange(params.opticCenterX, 0.0f, 1.0f, 0.5f);
    const float cyNorm = clampRange(params.opticCenterY, 0.0f, 1.0f, 0.5f);
    const float tintR = clampRange(params.coatingTint.r, 0.0f, 1.0f, 128.0f / 255.0f);
    const float tintG = clampRange(params.coatingTint.g, 0.0f, 1.0f, 191.0f / 255.0f);
    const float tintB = clampRange(params.coatingTint.b, 0.0f, 1.0f, 1.0f);

    const double cx = static_cast<double>(cxNorm) * static_cast<double>(w - 1);
    const double cy = static_cast<double>(cyNorm) * static_cast<double>(h - 1);

    float pa = ctx.pixelAspect;
    if (!std::isfinite(pa) || pa <= 0.0f) pa = 1.0f;
    float ds = ctx.downsampleAspect;
    if (!std::isfinite(ds) || ds <= 0.0f) ds = 1.0f;
    double a = static_cast<double>(pa) * static_cast<double>(ds);
    if (!std::isfinite(a) || a <= 0.0) a = 1.0;

    // Max squared aspect-corrected corner distance for rho normalization.
    double maxD2 = 0.0;
    const double cornerX[4] = {0.0, static_cast<double>(w - 1),
                               0.0, static_cast<double>(w - 1)};
    const double cornerY[4] = {0.0, 0.0,
                               static_cast<double>(h - 1), static_cast<double>(h - 1)};
    for (int i = 0; i < 4; ++i) {
        const double dx = cornerX[i] - cx;
        const double dy = cornerY[i] - cy;
        const double adx = a * dx;
        const double d2 = adx * adx + dy * dy;
        if (d2 > maxD2) maxD2 = d2;
    }
    const double invMaxD2 = maxD2 > 0.0 ? 1.0 / maxD2 : 0.0;
    const double k = (vignetteStops > 0.0f)
                         ? (std::pow(2.0, static_cast<double>(vignetteStops) * 0.5) - 1.0)
                         : 0.0;
    auto vignetteAt = [&](int x, int y) -> float {
        if (vignetteStops <= 0.0f || invMaxD2 <= 0.0) return 1.0f;
        const double dx = static_cast<double>(x) - cx;
        const double dy = static_cast<double>(y) - cy;
        const double adx = a * dx;
        const double rho2 = (adx * adx + dy * dy) * invMaxD2;
        const double base = 1.0 + k * rho2;
        return static_cast<float>(1.0 / (base * base));
    };

    // Fast vignette-only path (no highlight/reflection buffers or threads).
    if (!doHighlights) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                PixelF& p = image.pixels[static_cast<size_t>(y) * w + x];
                const float v = vignetteAt(x, y);
                p.r = v * sanitizeRGB(p.r);
                p.g = v * sanitizeRGB(p.g);
                p.b = v * sanitizeRGB(p.b);
            }
        }
        return;
    }

    // Bounded thread-local scratch: allocate only the planes required by the
    // active configuration and share work planes between independent passes.
    // Retained capacity never exceeds 30 MiB (< 32 MB) per thread; larger working
    // sets run in a transient local arena that is freed before returning.
    constexpr size_t kMaxRetainedBytes = 30u * 1024u * 1024u;
    const size_t maxRetainedElems = kMaxRetainedBytes / sizeof(RGBf);
    const int numOutputs = (doStreak ? 1 : 0) + (doGhost ? 1 : 0) + (doVeil ? 1 : 0);
    const int numWork = doGhost ? 3 : (doVeil ? 2 : (doStreak ? 1 : 0));
    const size_t numPlanes = static_cast<size_t>(1 + numOutputs + numWork);
    const size_t neededElems = numPlanes * n;

    thread_local std::vector<RGBf> retainedArena;
    std::vector<RGBf> localArena;
    RGBf* base = nullptr;
    if (neededElems > maxRetainedElems) {
        if (retainedArena.capacity() > 0) {
            std::vector<RGBf>().swap(retainedArena);
        }
        localArena.resize(neededElems);
        base = localArena.data();
    } else {
        if (retainedArena.capacity() > maxRetainedElems) {
            std::vector<RGBf>().swap(retainedArena);
        }
        if (neededElems > retainedArena.capacity()) {
            // Exact-size construction avoids geometric vector growth overshooting
            // the retention cap. If this allocation throws, retainedArena is intact.
            std::vector<RGBf> exact(neededElems);
            retainedArena.swap(exact);
        } else if (retainedArena.size() != neededElems) {
            retainedArena.resize(neededElems);
        }
        base = retainedArena.data();
    }

    size_t slot = 0;
    RGBf* highlights = base + (slot++) * n;
    RGBf* sBuf = doStreak ? (base + (slot++) * n) : nullptr;
    RGBf* gBuf = doGhost ? (base + (slot++) * n) : nullptr;
    RGBf* uBuf = doVeil ? (base + (slot++) * n) : nullptr;
    RGBf* work0 = (numWork > 0) ? (base + (slot++) * n) : nullptr;
    RGBf* work1 = (numWork > 1) ? (base + (slot++) * n) : nullptr;
    RGBf* work2 = (numWork > 2) ? (base + (slot++) * n) : nullptr;

    // Highlight extraction H from immutable C0 (parallel over rows, fixed order).
    detail::parallelForChunks(h, detail::resolveThreadCount(h), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                const PixelF& p = image.pixels[i];
                const float r = sanitizeRGB(p.r);
                const float g = sanitizeRGB(p.g);
                const float b = sanitizeRGB(p.b);
                const float yLum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                const float excess = yLum - flareThreshold;
                float alpha = p.a;
                if (!std::isfinite(alpha) || alpha < 0.0f) alpha = 0.0f;
                if (!(excess > 0.0f) || !(alpha > 0.0f)) {
                    highlights[i] = {0.0f, 0.0f, 0.0f};
                } else {
                    const float scale = alpha * excess / std::max(yLum, 1.0e-6f);
                    highlights[i] = {r * scale, g * scale, b * scale};
                }
            }
        }
    });

    const int radiusS = std::max(1, roundHalfUpPositive(0.5 * static_cast<double>(w) * streakLength));
    const int radiusG = std::max(1, roundHalfUpPositive(0.006 * std::min(w, h)));
    const int radiusU = std::max(1, roundHalfUpPositive(0.08 * std::min(w, h)));

    // Each pass parallelizes over disjoint rows/columns on the shared bounded
    // executor (no ad-hoc std::thread lifetimes; worker exceptions are captured and
    // rethrown on the caller after all helpers drain). Shared work planes are only
    // touched sequentially between components.
    if (doStreak) {
        computeStreak(highlights, sBuf, work0, w, h, radiusS);
    }
    if (doGhost) {
        computeGhosts(highlights, gBuf, work0, work1, work2, w, h, radiusG, cx, cy);
    }
    if (doVeil) {
        blurD(highlights, uBuf, work0, work1, w, h, radiusU);
    }

    // Composite: V*C0.rgb + coatingTint * (streakAmount*S + ghostAmount*G + veilAmount*U).
    // Fixed summation order per pixel -> bit-identical for any worker count.
    // Alpha untouched bit-exactly; destinations with alpha <= 0 (or NaN) keep their
    // original RGB bit-exactly and receive no reflection light.
    detail::parallelForChunks(h, detail::resolveThreadCount(h), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                PixelF& p = image.pixels[i];
                if (!(p.a > 0.0f)) continue;
                const float v = vignetteAt(x, y);
                const float c0r = sanitizeRGB(p.r);
                const float c0g = sanitizeRGB(p.g);
                const float c0b = sanitizeRGB(p.b);
                float sr = 0.0f, sg = 0.0f, sb = 0.0f;
                if (doStreak) {
                    sr += streakAmount * sBuf[i].r;
                    sg += streakAmount * sBuf[i].g;
                    sb += streakAmount * sBuf[i].b;
                }
                if (doGhost) {
                    sr += ghostAmount * gBuf[i].r;
                    sg += ghostAmount * gBuf[i].g;
                    sb += ghostAmount * gBuf[i].b;
                }
                if (doVeil) {
                    sr += veilAmount * uBuf[i].r;
                    sg += veilAmount * uBuf[i].g;
                    sb += veilAmount * uBuf[i].b;
                }
                p.r = v * c0r + tintR * sr;
                p.g = v * c0g + tintG * sg;
                p.b = v * c0b + tintB * sb;
            }
        }
    });
}

}  // namespace aliris
