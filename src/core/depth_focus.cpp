// CineIris for After Effects — Seat 1: Depth Extraction & Circle of Confusion (CoC)
// Pure C++17, thread-safe (no shared mutable state), zero AE SDK dependency.

#include "core/depth_focus.h"

#include "core/render_pipeline.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace aliris {
namespace {

constexpr float kRec709R = 0.2126f;
constexpr float kRec709G = 0.7152f;
constexpr float kRec709B = 0.0722f;

// Foreground bokeh can appear slightly larger than background bokeh on real lenses
// because near objects subtend a larger solid angle at the entrance pupil.
constexpr float kForegroundMagnification = 1.15f;
constexpr float kBackgroundMagnification = 1.00f;

inline float finiteOr(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

// Rec.709 luminance with non-finite / negative component protection (keeps HDR > 1).
inline float rec709Luminance(const PixelF& p) {
    const float r = std::max(0.0f, finiteOr(p.r, 0.0f));
    const float g = std::max(0.0f, finiteOr(p.g, 0.0f));
    const float b = std::max(0.0f, finiteOr(p.b, 0.0f));
    const float y = kRec709R * r + kRec709G * g + kRec709B * b;
    return std::isfinite(y) ? y : 0.0f;
}

// Structural validity check beyond FloatImage::empty(): guards against malformed
// buffers whose pixel vector is shorter than width * height (prevents OOB reads).
inline bool isImageUsable(const FloatImage& img) {
    if (img.width <= 0 || img.height <= 0) return false;
    const size_t need = static_cast<size_t>(img.width) * static_cast<size_t>(img.height);
    return img.pixels.size() >= need;
}

// Sanitized [nearM, farM] range with strictly positive span.
inline void resolveMeterRange(const IrisParams& params, float& nearM, float& farM) {
    constexpr float kMinM = 0.01f;
    constexpr float kMaxM = 1.0e6f;
    nearM = std::clamp(finiteOr(params.focusNearM, 0.85f), kMinM, kMaxM);
    farM = std::clamp(finiteOr(params.focusFarM, 8.0f), kMinM, kMaxM);
    // Ensure a strictly positive span even for huge nearM where `nearM + 1.0f == nearM`.
    const double minSpan = std::max(1.0e-3, static_cast<double>(nearM) * 1.0e-2);
    if (static_cast<double>(farM) <= static_cast<double>(nearM) + minSpan) {
        const double gap = std::max(1.0, minSpan);
        const double targetFar = static_cast<double>(nearM) + gap;
        if (targetFar <= static_cast<double>(kMaxM)) {
            farM = static_cast<float>(targetFar);
        } else {
            farM = kMaxM;
            nearM = static_cast<float>(std::max(static_cast<double>(kMinM),
                                                static_cast<double>(kMaxM) - gap));
        }
    }
}

// Perceptual 1/z (diopter) mapping from linear meters to normalized depth [0, 1].
// Matches thin-lens defocus geometry, where CoC is proportional to |1/z - 1/z_focus|.
float normalizeLinearMeters(float zMeters, const IrisParams& params) {
    if (!std::isfinite(zMeters) || zMeters <= 0.0f) return 0.0f;
    float nearM = 0.85f;
    float farM = 8.0f;
    resolveMeterRange(params, nearM, farM);
    if (zMeters <= nearM) return 0.0f;
    if (zMeters >= farM) return 1.0f;
    const double invNear = 1.0 / static_cast<double>(nearM);
    const double invFar = 1.0 / static_cast<double>(farM);
    const double invZ = 1.0 / static_cast<double>(zMeters);
    const double d = (invNear - invZ) / (invNear - invFar);
    return std::clamp(static_cast<float>(d), 0.0f, 1.0f);
}

// Normalized squared radius from the optical center in [0, 1], normalized by the
// farthest pixel corner so r2 == 1 at the most distant corner. Normalized opticCenter
// maps onto the exact pixel-center grid [0, dim - 1] (identical to aberrations.cpp and
// breathing.cpp) so 0.5 is the true geometric center on even and odd sizes alike,
// opticCenter 0 and 1 sit exactly on the first/last pixel, and 1x1 / 1xN buffers put
// every pixel on the axis (r2 == 0) instead of claiming r2 == 1.
float normalizedRadiusSquared(int x, int y, int w, int h, float cxNorm, float cyNorm) {
    const float extentX = static_cast<float>(std::max(0, w - 1));
    const float extentY = static_cast<float>(std::max(0, h - 1));
    const float cx = std::clamp(cxNorm, -2.0f, 3.0f) * extentX;
    const float cy = std::clamp(cyNorm, -2.0f, 3.0f) * extentY;
    const float maxDx = std::max(std::fabs(cx), std::fabs(extentX - cx));
    const float maxDy = std::max(std::fabs(cy), std::fabs(extentY - cy));
    const float maxR2 = maxDx * maxDx + maxDy * maxDy;
    if (!(maxR2 > 1e-8f)) return 0.0f;
    const float dx = static_cast<float>(x) - cx;
    const float dy = static_cast<float>(y) - cy;
    return std::clamp((dx * dx + dy * dy) / maxR2, 0.0f, 1.0f);
}

// Synthetic pseudo-depth for footage / adjustment layers without a depth pass:
// vertical perspective gradient (top = farther, bottom = nearer) blended with
// Reinhard-compressed luminance (brighter atmospheric / sky regions slightly farther).
float autoLumaGradientDepth(const PixelF& px, int y, int h) {
    const float v = (h > 1) ? static_cast<float>(y) / static_cast<float>(h - 1) : 0.5f;
    const float luma = rec709Luminance(px);
    const float lum01 = luma / (1.0f + luma);
    return std::clamp(0.68f * (1.0f - v) + 0.32f * lum01, 0.0f, 1.0f);
}

// Sample external depth layer luminance, bilinearly resampling when dimensions differ.
// Endpoint-aligned mapping preserves exact texel values when sizes match and keeps
// full [0..1] ramp range when scaling.
float sampleExternalDepth(const FloatImage& depthImg, int x, int y, int dstW, int dstH) {
    const int sw = depthImg.width;
    const int sh = depthImg.height;
    if (sw == dstW && sh == dstH) {
        return rec709Luminance(depthImg.at(x, y));
    }
    const float sx = (dstW > 1)
                         ? static_cast<float>(x) * static_cast<float>(sw - 1) / static_cast<float>(dstW - 1)
                         : 0.5f * static_cast<float>(sw - 1);
    const float sy = (dstH > 1)
                         ? static_cast<float>(y) * static_cast<float>(sh - 1) / static_cast<float>(dstH - 1)
                         : 0.5f * static_cast<float>(sh - 1);
    return rec709Luminance(depthImg.sampleBilinear(sx, sy));
}

// C1-smooth dead-zone of total width `band` centered at 0:
// identically 0 inside [-band/2, +band/2], quadratic ease-in knee outside, then linear.
float applySmoothFocusBand(float delta, float band) {
    if (!(band > 0.0f)) return delta;
    const float half = 0.5f * band;
    const float ad = std::fabs(delta);
    if (ad <= half) return 0.0f;
    const float knee = std::max(0.5f * half, 0.005f);
    const float over = ad - half;
    const float mag = (over < knee) ? (0.5f * over * over / knee) : (over - 0.5f * knee);
    return (delta < 0.0f) ? -mag : mag;
}

// 1D parabolic dilation: dst[q] = max(0, max_p (src[p] - k * (q - p)^2)) for k > 0.
// Computed in O(n) as the negated Felzenszwalb-Huttenlocher lower envelope of parabolas.
// Because the quadratic penalty is separable, running rows then columns yields an exact
// Euclidean (circular) falloff rather than a boxy square max-filter footprint.
void parabolicDilate1D(const float* src, float* dst, int n, double k,
                       std::vector<int>& v, std::vector<double>& z) {
    if (n <= 0) return;
    if (n == 1 || !(k > 0.0)) {
        for (int i = 0; i < n; ++i) {
            dst[i] = (std::isfinite(src[i]) && src[i] > 0.0f) ? src[i] : 0.0f;
        }
        return;
    }

    v.resize(static_cast<size_t>(n));
    z.resize(static_cast<size_t>(n) + 1);
    constexpr double kNegInf = -std::numeric_limits<double>::infinity();
    constexpr double kPosInf = std::numeric_limits<double>::infinity();

    int m = 0;
    v[0] = 0;
    z[0] = kNegInf;
    z[1] = kPosInf;

    // Sanitize non-finite samples up front: a NaN/+Inf height would make every
    // intersection `s` NaN/-Inf and walk the envelope index below 0.
    auto heightAt = [&](int idx) -> double {
        const float v0 = src[idx];
        return (std::isfinite(v0) && v0 > 0.0f) ? static_cast<double>(v0) : 0.0;
    };

    for (int q = 1; q < n; ++q) {
        const double dq = static_cast<double>(q);
        const double fq = -heightAt(q) + k * dq * dq;
        double s = 0.0;
        while (true) {
            const int p = v[m];
            const double dp = static_cast<double>(p);
            const double fp = -heightAt(p) + k * dp * dp;
            s = (fq - fp) / (2.0 * k * (dq - dp));
            if (s > z[m]) break;  // z[0] == -inf guarantees termination at m == 0
            --m;
        }
        ++m;
        v[m] = q;
        z[m] = s;
        z[m + 1] = kPosInf;
    }

    int cur = 0;
    for (int q = 0; q < n; ++q) {
        const double dq = static_cast<double>(q);
        while (dq >= z[cur + 1]) ++cur;
        const int p = v[cur];
        const double d = dq - static_cast<double>(p);
        const double val = heightAt(p) - k * d * d;
        dst[q] = (val > 0.0 && std::isfinite(val)) ? static_cast<float>(val) : 0.0f;
    }
}

// Separable 2D Euclidean parabolic dilation. Clamping negatives to 0 between passes is
// exact because subtracting a non-negative quadratic term can never lift a non-positive
// candidate above 0.
void parabolicDilate2D(const ScalarField& src, double k, ScalarField& dst, int numThreads) {
    const int w = src.width;
    const int h = src.height;
    dst = ScalarField(w, h, 0.0f);
    if (src.empty()) return;
    if (!(k > 0.0) || !std::isfinite(k)) {
        detail::parallelForChunks(static_cast<int>(src.data.size()), numThreads, [&](int i0, int i1) {
            for (int i = i0; i < i1; ++i) {
                dst.data[static_cast<size_t>(i)] =
                    (std::isfinite(src.data[static_cast<size_t>(i)]) && src.data[static_cast<size_t>(i)] > 0.0f)
                        ? src.data[static_cast<size_t>(i)] : 0.0f;
            }
        });
        return;
    }

    ScalarField tmp(w, h, 0.0f);
    // Independent rows with private envelope storage per claimed span.
    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
        std::vector<int> v(static_cast<size_t>(w));
        std::vector<double> z(static_cast<size_t>(w) + 1);
        for (int y = y0; y < y1; ++y) {
            const float* row = &src.data[static_cast<size_t>(y) * static_cast<size_t>(w)];
            float* outRow = &tmp.data[static_cast<size_t>(y) * static_cast<size_t>(w)];
            parabolicDilate1D(row, outRow, w, k, v, z);
        }
    });
    // Independent columns with private line/envelope storage per claimed span.
    detail::parallelForChunks(w, numThreads, [&](int x0, int x1) {
        std::vector<float> lineIn(static_cast<size_t>(h), 0.0f);
        std::vector<float> lineOut(static_cast<size_t>(h), 0.0f);
        std::vector<int> v(static_cast<size_t>(h));
        std::vector<double> z(static_cast<size_t>(h) + 1);
        for (int x = x0; x < x1; ++x) {
            for (int y = 0; y < h; ++y) {
                lineIn[static_cast<size_t>(y)] = tmp.at(x, y);
            }
            parabolicDilate1D(lineIn.data(), lineOut.data(), h, k, v, z);
            for (int y = 0; y < h; ++y) {
                dst.at(x, y) = lineOut[static_cast<size_t>(y)];
            }
        }
    });
}

}  // namespace

ScalarField extractNormalizedDepth(const FloatImage& input,
                                   const FloatImage* externalDepth,
                                   const IrisParams& params) {
    if (!isImageUsable(input)) return ScalarField();

    const int w = input.width;
    const int h = input.height;
    ScalarField depth(w, h, 0.5f);

    const bool hasExternal = (externalDepth != nullptr) && isImageUsable(*externalDepth);
    DepthSource source = params.depthSource;
    if (source == DepthSource::ExternalLayer && !hasExternal) {
        source = DepthSource::AutoLumaGradient;
    }

    const DepthMode mode = params.depthMode;
    const float cxNorm = finiteOr(params.opticCenterX, 0.5f);
    const float cyNorm = finiteOr(params.opticCenterY, 0.5f);
    const double gain = static_cast<double>(finiteOr(params.depthGain, 1.0f));
    const double bias = static_cast<double>(finiteOr(params.depthBias, 0.0f));

    // FlatPlane targets a uniform background plane slightly behind the focal plane so
    // lens aberrations, bokeh character, and breathing remain visible. Encode the raw
    // value in the active mode's convention (pre-inverted for NegativeZ) so the
    // post-mode field lands on target in every depth mode.
    float flatTarget = 0.5f;
    if (source == DepthSource::FlatPlane) {
        const float focusNorm = (mode == DepthMode::LinearMeters)
                                    ? normalizeLinearMeters(finiteOr(params.focusDistanceM, 2.5f), params)
                                    : std::clamp(finiteOr(params.rackFocus, 0.35f), 0.0f, 1.0f);
        const float postTarget = std::clamp(focusNorm + 0.3f, 0.0f, 1.0f);
        flatTarget = (mode == DepthMode::NegativeZ) ? (1.0f - postTarget) : postTarget;
    }

    const int numThreads = detail::resolveThreadCount(h);
    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
      for (int y = y0; y < y1; ++y) {
        for (int x = 0; x < w; ++x) {
            float raw = 0.5f;
            bool rawIsMeters = false;

            switch (source) {
                case DepthSource::ExternalLayer:
                    raw = sampleExternalDepth(*externalDepth, x, y, w, h);
                    rawIsMeters = (mode == DepthMode::LinearMeters);
                    break;
                case DepthSource::AlphaChannel:
                    raw = std::max(0.0f, finiteOr(input.at(x, y).a, 0.0f));
                    break;
                case DepthSource::RadialDistance:
                    raw = std::sqrt(normalizedRadiusSquared(x, y, w, h, cxNorm, cyNorm));
                    break;
                case DepthSource::FlatPlane:
                    raw = flatTarget;
                    break;
                case DepthSource::AutoLumaGradient:
                default:
                    raw = autoLumaGradientDepth(input.at(x, y), y, h);
                    break;
            }

            float d = 0.0f;
            switch (mode) {
                case DepthMode::PositiveZ:
                case DepthMode::Normalized:
                    d = std::clamp(raw, 0.0f, 1.0f);
                    break;
                case DepthMode::NegativeZ:
                    d = 1.0f - std::clamp(raw, 0.0f, 1.0f);
                    break;
                case DepthMode::LinearMeters:
                    // External depth passes carry true meter distances; synthetic sources
                    // are already normalized diopter fractions in the same [0, 1] space.
                    d = rawIsMeters ? normalizeLinearMeters(raw, params) : std::clamp(raw, 0.0f, 1.0f);
                    break;
                default:
                    d = std::clamp(raw, 0.0f, 1.0f);
                    break;
            }

            // Evaluate gain/bias in double so extreme finite gain/bias (e.g. 3e38)
            // saturate cleanly to 0/1 instead of overflowing to Inf and resetting to 0.5.
            const double scaled = (static_cast<double>(d) - 0.5) * gain + 0.5 + bias;
            depth.at(x, y) = std::isfinite(scaled)
                                 ? static_cast<float>(std::clamp(scaled, 0.0, 1.0))
                                 : 0.5f;
        }
      }
    });

    return depth;
}

DepthFocusOutput computeDepthAndCoC(const FloatImage& input,
                                    const FloatImage* externalDepth,
                                    const IrisParams& params,
                                    const RenderContext& ctx) {
    (void)ctx;  // Buffer dimensions are authoritative from `input`.

    DepthFocusOutput out;
    if (!isImageUsable(input)) return out;

    const int w = input.width;
    const int h = input.height;
    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);

    out.normalizedDepth = extractNormalizedDepth(input, externalDepth, params);
    out.cocSigned = ScalarField(w, h, 0.0f);
    out.cocAbs = ScalarField(w, h, 0.0f);
    out.fgSpreadWeight = ScalarField(w, h, 0.0f);

    // Cap at 1e5 px (matches the spread-radius ceiling below) so maxBlur * 1.15 and
    // derived thresholds never overflow float to Inf and silently zero out the CoC.
    constexpr float kMaxBlurPx = 1.0e5f;
    const float maxBlur = std::min(finiteOr(params.blurRadiusPx, 28.0f), kMaxBlurPx);
    if (!(maxBlur > 0.0f)) {
        return out;  // blurRadiusPx <= 0 -> everything stays razor sharp.
    }

    const float maxFgPx = maxBlur * kForegroundMagnification;
    const float maxBgPx = maxBlur * kBackgroundMagnification;

    const float baseFocus = (params.depthMode == DepthMode::LinearMeters)
                                ? normalizeLinearMeters(finiteOr(params.focusDistanceM, 2.5f), params)
                                : std::clamp(finiteOr(params.rackFocus, 0.35f), 0.0f, 1.0f);
    const float curvature = std::clamp(finiteOr(params.fieldCurvature, 0.0f), -1.0f, 1.0f);
    // |depth - focus| <= 1, so any band >= 2 already keeps the whole frame sharp.
    const float focusBand = std::clamp(finiteOr(params.focusBand, 0.035f), 0.0f, 2.0f);
    const float halfBand = 0.5f * focusBand;
    const float cxNorm = finiteOr(params.opticCenterX, 0.5f);
    const float cyNorm = finiteOr(params.opticCenterY, 0.5f);

    const int numThreads = detail::resolveThreadCount(h);

    // 1. Base signed CoC (pre-spread) from depth, Petzval field curvature, and focus band.
    ScalarField rawCoc(w, h, 0.0f);
    std::vector<float> rowPeakFg(static_cast<size_t>(h), 0.0f);
    std::vector<float> rowPeakBg(static_cast<size_t>(h), 0.0f);
    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float rowFg = 0.0f;
            float rowBg = 0.0f;
            for (int x = 0; x < w; ++x) {
                const float depth = out.normalizedDepth.at(x, y);
                float effectiveFocus = baseFocus;
                if (curvature != 0.0f) {
                    const float r2 = normalizedRadiusSquared(x, y, w, h, cxNorm, cyNorm);
                    effectiveFocus = std::clamp(baseFocus + curvature * 0.35f * r2, 0.0f, 1.0f);
                }

                const float banded = applySmoothFocusBand(depth - effectiveFocus, focusBand);
                float cocPx = 0.0f;
                if (banded < 0.0f) {
                    // Normalize against available foreground depth range (floored to avoid
                    // singular amplification when focus sits very close to 0).
                    const float fgRange = std::max(0.25f, effectiveFocus - halfBand);
                    cocPx = -std::min(1.0f, (-banded) / fgRange) * maxFgPx;
                    rowFg = std::max(rowFg, -cocPx);
                } else if (banded > 0.0f) {
                    const float bgRange = std::max(0.25f, (1.0f - effectiveFocus) - halfBand);
                    cocPx = std::min(1.0f, banded / bgRange) * maxBgPx;
                    rowBg = std::max(rowBg, cocPx);
                }
                rawCoc.at(x, y) = cocPx;
                out.cocSigned.at(x, y) = cocPx;
            }
            rowPeakFg[static_cast<size_t>(y)] = rowFg;
            rowPeakBg[static_cast<size_t>(y)] = rowBg;
        }
    });
    float peakFgPx = 0.0f;
    float peakBgPx = 0.0f;
    for (int y = 0; y < h; ++y) {
        peakFgPx = std::max(peakFgPx, rowPeakFg[static_cast<size_t>(y)]);
        peakBgPx = std::max(peakBgPx, rowPeakBg[static_cast<size_t>(y)]);
    }

    // 2. Foreground spread: bleed out-of-focus near objects softly over sharper / farther
    //    pixels behind them using Euclidean parabolic dilation up to ~0.5 * blurRadiusPx.
    if (params.spreadForeground && peakFgPx > 0.0f) {
        ScalarField fgMag(w, h, 0.0f);
        detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
                for (int x = 0; x < w; ++x) {
                    fgMag.data[row + static_cast<size_t>(x)] =
                        std::max(0.0f, -rawCoc.data[row + static_cast<size_t>(x)]);
                }
            }
        });
        const double spreadRadius = std::clamp(static_cast<double>(maxBlur) * 0.5, 0.5, 1.0e5);
        const double k = static_cast<double>(maxFgPx) / (spreadRadius * spreadRadius);
        ScalarField fgSpread;
        parabolicDilate2D(fgMag, k, fgSpread, numThreads);
        detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
                for (int x = 0; x < w; ++x) {
                    const size_t i = row + static_cast<size_t>(x);
                    const float spreadPx = std::min(fgSpread.data[i], maxFgPx);
                    // Only pixels actually reached by spreading foreground (spreadPx > 0) may be
                    // claimed as foreground. Without this guard, any background pixel
                    // (cocSigned > 0) satisfies `spreadPx (>= 0) > -cocSigned`, which wiped
                    // background CoC to zero across the whole frame whenever a single
                    // foreground pixel existed anywhere in the image.
                    if (spreadPx > 1e-4f && spreadPx > -out.cocSigned.data[i]) {
                        out.cocSigned.data[i] = -spreadPx;
                    }
                }
            }
        });
    }

    // 3. Edge protection: keep in-focus foreground silhouettes razor sharp and damp
    //    background CoC immediately behind them so background bokeh does not spill across.
    if (params.protectEdges && peakBgPx > 0.0f) {
        const float sharpEps = std::max(1e-4f, maxBlur * 0.02f);
        const float bgBlurThresh = std::max(sharpEps * 2.0f, maxBlur * 0.15f);
        ScalarField seed(w, h, 0.0f);
        std::vector<uint8_t> rowHasSeed(static_cast<size_t>(h), 0);

        detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                bool hasSeed = false;
                for (int x = 0; x < w; ++x) {
                    // Must be locally sharp and not already claimed by spreading foreground.
                    if (std::fabs(rawCoc.at(x, y)) > sharpEps) continue;
                    if (out.cocSigned.at(x, y) < -sharpEps) continue;
                    const float dHere = out.normalizedDepth.at(x, y);
                    bool bordersBlurredBackground = false;
                    for (int dy = -1; dy <= 1 && !bordersBlurredBackground; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            if (dx == 0 && dy == 0) continue;
                            const int nx = x + dx;
                            const int ny = y + dy;
                            if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                            if (rawCoc.at(nx, ny) > bgBlurThresh && dHere < out.normalizedDepth.at(nx, ny)) {
                                bordersBlurredBackground = true;
                                break;
                            }
                        }
                    }
                    if (bordersBlurredBackground) {
                        seed.at(x, y) = 1.0f;
                        hasSeed = true;
                    }
                }
                rowHasSeed[static_cast<size_t>(y)] = hasSeed ? 1u : 0u;
            }
        });
        bool anySeed = false;
        for (int y = 0; y < h && !anySeed; ++y) {
            anySeed = (rowHasSeed[static_cast<size_t>(y)] != 0);
        }

        if (anySeed) {
            const double guardRadius = std::clamp(static_cast<double>(maxBlur) * 0.2, 1.0, 8.0);
            const double kGuard = 1.0 / (guardRadius * guardRadius);
            ScalarField edgeGuard;
            parabolicDilate2D(seed, kGuard, edgeGuard, numThreads);
            detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
                for (int y = y0; y < y1; ++y) {
                    const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
                    for (int x = 0; x < w; ++x) {
                        const size_t i = row + static_cast<size_t>(x);
                        const float guard = std::clamp(edgeGuard.data[i], 0.0f, 1.0f);
                        if (guard <= 0.0f) continue;
                        float& coc = out.cocSigned.data[i];
                        if (coc > 0.0f) {
                            coc *= (1.0f - 0.6f * guard);
                        } else if (coc >= -sharpEps) {
                            coc = 0.0f;
                        }
                    }
                }
            });
        }
    }

    // 4. Derive non-negative CoC radius and normalized foreground weight.
    // Double reciprocal avoids +Inf when blurRadiusPx is a tiny subnormal float.
    const double invMaxFg = (maxFgPx > 0.0f) ? (1.0 / static_cast<double>(maxFgPx)) : 0.0;
    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
            for (int x = 0; x < w; ++x) {
                const size_t i = row + static_cast<size_t>(x);
                float coc = out.cocSigned.data[i];
                if (!std::isfinite(coc)) coc = 0.0f;
                coc = std::clamp(coc, -maxFgPx, maxBgPx);
                out.cocSigned.data[i] = coc;
                out.cocAbs.data[i] = std::fabs(coc);
                out.fgSpreadWeight.data[i] =
                    (coc < 0.0f)
                        ? static_cast<float>(std::clamp(-static_cast<double>(coc) * invMaxFg, 0.0, 1.0))
                        : 0.0f;
            }
        }
    });
    (void)count;

    return out;
}

}  // namespace aliris
