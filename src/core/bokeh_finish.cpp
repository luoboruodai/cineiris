#include "core/bokeh_finish.h"

#include "core/render_pipeline.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace aliris {
namespace {

inline float finiteOr(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

inline float clampRange(float v, float lo, float hi, float fallback) {
    return std::clamp(finiteOr(v, fallback), lo, hi);
}

inline float clamp01(float v, float fallback = 0.0f) {
    return clampRange(v, 0.0f, 1.0f, fallback);
}

inline float smoothstep(float edge0, float edge1, float x) {
    if (!(edge1 > edge0)) {
        return x >= edge1 ? 1.0f : 0.0f;
    }
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float lerpF(float a, float b, float t) {
    return a + (b - a) * t;
}

inline float nonNegFinite(float v) {
    return detail::sanitizeChannel(v);
}

inline float pixelLuminance(const PixelF& p) {
    return 0.2126f * nonNegFinite(p.r) + 0.7152f * nonNegFinite(p.g) + 0.0722f * nonNegFinite(p.b);
}

inline float sampleCoC(const ScalarField& cocAbs, int x, int y, int imgW, int imgH) {
    if (cocAbs.empty() || cocAbs.data.size() < static_cast<size_t>(cocAbs.width) * cocAbs.height) {
        return 0.0f;
    }
    float v = 0.0f;
    if (cocAbs.width == imgW && cocAbs.height == imgH) {
        v = cocAbs.at(x, y);
    } else {
        const float u = (imgW > 1) ? static_cast<float>(x) / static_cast<float>(imgW - 1) : 0.5f;
        const float w = (imgH > 1) ? static_cast<float>(y) / static_cast<float>(imgH - 1) : 0.5f;
        v = cocAbs.sampleBilinear(u * static_cast<float>(cocAbs.width - 1),
                                  w * static_cast<float>(cocAbs.height - 1));
    }
    return nonNegFinite(v);
}

// 2x2 box downsample from RGB float buffer into half-resolution buffer.
void downsample2x(const std::vector<PixelF>& src, int sw, int sh,
                  std::vector<PixelF>& dst, int& dw, int& dh, int numThreads) {
    dw = sw / 2 + sw % 2;
    dh = sh / 2 + sh % 2;
    dst.assign(static_cast<size_t>(dw) * static_cast<size_t>(dh), PixelF{0.0f, 0.0f, 0.0f, 1.0f});
    detail::parallelForChunks(dh, numThreads, [&](int yc0, int yc1) {
        for (int y = yc0; y < yc1; ++y) {
            const int y0 = std::min(2 * y, sh - 1);
            const int y1 = std::min(2 * y + 1, sh - 1);
            for (int x = 0; x < dw; ++x) {
                const int x0 = std::min(2 * x, sw - 1);
                const int x1 = std::min(2 * x + 1, sw - 1);
                const PixelF& p00 = src[static_cast<size_t>(y0) * sw + x0];
                const PixelF& p10 = src[static_cast<size_t>(y0) * sw + x1];
                const PixelF& p01 = src[static_cast<size_t>(y1) * sw + x0];
                const PixelF& p11 = src[static_cast<size_t>(y1) * sw + x1];
                dst[static_cast<size_t>(y) * dw + x] = {
                    0.25f * (p00.r + p10.r + p01.r + p11.r),
                    0.25f * (p00.g + p10.g + p01.g + p11.g),
                    0.25f * (p00.b + p10.b + p01.b + p11.b),
                    1.0f
                };
            }
        }
    });
}

// Separable Gaussian blur with clamped borders on RGB float buffer.
// Horizontal and vertical passes each write disjoint scanlines -> bit-exact for any thread count.
// Tap accumulation runs outer-k / inner-x with identical per-pixel k order and tap weights,
// avoiding per-tap clamp work while keeping every lane's floating-point sequence unchanged.
void gaussianBlurSeparable(std::vector<PixelF>& buf, int w, int h, int radius, int numThreads,
                          std::vector<PixelF>& tmp) {
    if (w <= 0 || h <= 0 || radius <= 0 || buf.empty()) {
        return;
    }
    const float sigma = std::max(0.5f, static_cast<float>(radius) * 0.5f);
    const float invTwoSigmaSq = 1.0f / (2.0f * sigma * sigma);
    std::vector<float> kernel(static_cast<size_t>(2 * radius + 1));
    float sum = 0.0f;
    for (int i = -radius; i <= radius; ++i) {
        const float wt = std::exp(-static_cast<float>(i * i) * invTwoSigmaSq);
        kernel[static_cast<size_t>(i + radius)] = wt;
        sum += wt;
    }
    const float invSum = (sum > 0.0f) ? (1.0f / sum) : 1.0f;
    for (float& wt : kernel) {
        wt *= invSum;
    }

    if (tmp.size() != buf.size()) tmp.resize(buf.size());

    // Horizontal pass: zero destination rows, then accumulate tap planes left-to-right.
    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
            PixelF* dst = tmp.data() + row;
            for (int x = 0; x < w; ++x) dst[x] = {0.0f, 0.0f, 0.0f, 1.0f};
            for (int k = -radius; k <= radius; ++k) {
                const float wt = kernel[static_cast<size_t>(k + radius)];
                const int i0 = std::clamp(-k, 0, w);
                const int i1 = std::clamp(w - k, i0, w);
                const PixelF* srcR = buf.data() + row + (i1 > i0 ? (i0 + k) : 0);
                PixelF* dstR = dst + i0;
                for (int x = i0; x < i1; ++x, ++dstR, ++srcR) {
                    dstR[0].r += srcR[0].r * wt;
                    dstR[0].g += srcR[0].g * wt;
                    dstR[0].b += srcR[0].b * wt;
                }
                for (int x = 0; x < i0; ++x) {
                    const PixelF& p = buf[row + 0];
                    dst[x].r += p.r * wt;
                    dst[x].g += p.g * wt;
                    dst[x].b += p.b * wt;
                }
                for (int x = i1; x < w; ++x) {
                    const PixelF& p = buf[row + static_cast<size_t>(w - 1)];
                    dst[x].r += p.r * wt;
                    dst[x].g += p.g * wt;
                    dst[x].b += p.b * wt;
                }
            }
        }
    });
    // Vertical pass: precompute clamped source row pointers once per destination row.
    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
        std::vector<const PixelF*> rowPtrs(static_cast<size_t>(2 * radius + 1));
        for (int y = y0; y < y1; ++y) {
            for (int k = -radius; k <= radius; ++k) {
                const int sy = std::clamp(y + k, 0, h - 1);
                rowPtrs[static_cast<size_t>(k + radius)] =
                    tmp.data() + static_cast<size_t>(sy) * static_cast<size_t>(w);
            }
            const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
            PixelF* dst = buf.data() + row;
            for (int x = 0; x < w; ++x) dst[x] = {0.0f, 0.0f, 0.0f, 1.0f};
            for (int k = -radius; k <= radius; ++k) {
                const float wt = kernel[static_cast<size_t>(k + radius)];
                const PixelF* srcRow = rowPtrs[static_cast<size_t>(k + radius)];
                for (int x = 0; x < w; ++x) {
                    dst[x].r += srcRow[x].r * wt;
                    dst[x].g += srcRow[x].g * wt;
                    dst[x].b += srcRow[x].b * wt;
                }
            }
        }
    });
}

inline float sampleScalarBufferBilinear(const std::vector<float>& buf, int w, int h, float x, float y) {
    if (w <= 0 || h <= 0 || buf.empty()) {
        return 0.0f;
    }
    x = std::clamp(std::isfinite(x) ? x : 0.0f, 0.0f, static_cast<float>(w - 1));
    y = std::clamp(std::isfinite(y) ? y : 0.0f, 0.0f, static_cast<float>(h - 1));
    const int x0 = std::clamp(static_cast<int>(std::floor(x)), 0, w - 1);
    const int y0 = std::clamp(static_cast<int>(std::floor(y)), 0, h - 1);
    const int x1 = std::min(x0 + 1, w - 1);
    const int y1 = std::min(y0 + 1, h - 1);
    const float fx = x - static_cast<float>(x0);
    const float fy = y - static_cast<float>(y0);
    const float v00 = buf[static_cast<size_t>(y0) * w + x0];
    const float v10 = buf[static_cast<size_t>(y0) * w + x1];
    const float v01 = buf[static_cast<size_t>(y1) * w + x0];
    const float v11 = buf[static_cast<size_t>(y1) * w + x1];
    return lerpF(lerpF(v00, v10, fx), lerpF(v01, v11, fx), fy);
}

// HDR-safe screen blend: identical to classic screen on [0, 1], additive above 1.0.
inline float hdrScreen(float base, float glow) {
    const float b = nonNegFinite(base);
    const float g = nonNegFinite(glow);
    return b + g - std::min(b, 1.0f) * std::min(g, 1.0f);
}

}  // namespace

// ============================================================================
// 1. Pupil Energy: Rim Highlight + Impression (Front/Back SA) + Onion Rings
// ============================================================================
float evaluatePupilEnergy(float r, float theta,
                          bool isForeground,
                          const IrisParams& params) {
    // Rotationally symmetric pupil transmission; theta reserved for azimuthal coupling.
    (void)theta;

    const float rn = clamp01(r, 0.0f);
    const float rimIntensity = clampRange(params.rimIntensity, 0.0f, 3.0f, 0.0f);
    const float rimWidth = clampRange(params.rimWidth, 0.01f, 0.4f, 0.115f);
    const float impression = clampRange(params.impression, -1.0f, 1.0f, 0.0f);
    const float onion = clamp01(params.onionRings, 0.0f);
    const int rings = std::clamp(params.ringCount, 2, 32);

    // --- Rim highlight (soap-bubble / donut ring near outer aperture edge) ---
    const float rRim = 1.0f - rimWidth * 0.5f;
    const float rimSigma = std::max(rimWidth * 0.36f, 0.015f);
    const float drRim = (rn - rRim) / rimSigma;
    const float rimGauss = std::exp(-0.5f * drRim * drRim);
    const float rimBoost = rimIntensity * (0.80f + 2.0f * rimWidth) * rimGauss;

    // --- Impression (spherical aberration front/back bokeh inversion) ---
    // Positive impression: background (!isForeground) -> creamy/core-weighted,
    //                      foreground (isForeground)  -> bright-rimmed soap-bubble.
    // Negative impression reverses the two. At 0, both share identical profile.
    const float saSigned = isForeground ? impression : -impression;
    const float bubble = std::max(0.0f, saSigned);
    const float cream = std::max(0.0f, -saSigned);

    float impressionFactor = 1.0f;
    if (bubble > 0.0f) {
        // Soap-bubble: bright outer ring + mild central hollow (under-corrected SA).
        const float drB = (rn - 0.88f) / 0.11f;
        const float bubbleRing = 1.40f * bubble * std::exp(-0.5f * drB * drB);
        const float coreHollow = 1.0f - 0.35f * bubble * std::exp(-(rn * rn) / (2.0f * 0.45f * 0.45f));
        impressionFactor = coreHollow + bubbleRing;
    } else if (cream > 0.0f) {
        // Creamy: core-weighted Gaussian lift + smooth outer-edge roll-off (over-corrected SA).
        const float creamCore = 0.65f * cream * std::exp(-(rn * rn) / (2.0f * 0.38f * 0.38f));
        const float edgeRollOff = 1.0f - 0.65f * cream * smoothstep(0.55f, 1.0f, rn);
        impressionFactor = (1.0f + creamCore) * edgeRollOff;
    }

    // --- Onion rings (aspherical lathe ripple, smoothly band-limited) ---
    float onionFactor = 1.0f;
    if (onion > 0.0f) {
        const float phase = rn * static_cast<float>(rings) * kTwoPi;
        // Smoothly fade in from apex, taper near rim cutoff, and damp extreme ring counts
        // so high-frequency ripples do not alias against the aperture edge.
        const float centerFade = smoothstep(0.05f, 0.22f, rn);
        const float edgeFade = 1.0f - 0.45f * smoothstep(0.88f, 1.0f, rn);
        const float bandLimit = 1.0f / (1.0f + 0.02f * static_cast<float>(std::max(0, rings - 18)));
        const float envelope = centerFade * edgeFade * bandLimit;
        onionFactor = 1.0f + onion * 0.45f * envelope * std::cos(phase);
    }

    float energy = (1.0f + rimBoost) * impressionFactor * onionFactor;

    // Pupil distribution profile (PUPIL_PROFILE): pr is the clamped normalized
    // pupil radius rn (already hypot(uv) after anamorphic squeeze).
    // Multiplier is applied before normalization by A, for both FG and BG signs.
    const PupilProfile profile = params.pupilProfile;
    if (profile == PupilProfile::Soft || profile == PupilProfile::Ring) {
        const float pr = rn;
        float profileFactor = 1.0f;
        if (profile == PupilProfile::Soft) {
            profileFactor = 1.0f - 0.85f * pr * pr;
        } else {
            const float r2 = pr * pr;
            profileFactor = 0.15f + 1.85f * r2 * r2;
        }
        energy *= profileFactor;
    }
    return std::isfinite(energy) ? std::max(energy, 1e-4f) : 1.0f;
}

// ============================================================================
// 2. Specular Highlight Boost
// ============================================================================
float computeHighlightBoost(const PixelF& px, const IrisParams& params) {
    const float gain = clampRange(params.highlightGain, 0.0f, 8.0f, 0.0f);
    if (gain <= 0.0f || !(detail::sanitizeAlpha(px.a) > 0.0f)) {
        return 1.0f;
    }
    const float L = pixelLuminance(px);
    const float knee = smoothstep(0.4f, 1.5f, L);
    const float boost = 1.0f + gain * knee * std::max(L, 0.25f);
    return std::isfinite(boost) ? std::max(1.0f, boost) : 1.0f;
}

// ============================================================================
// 3. Post-DoF Optical Finish: Deakinizer, Ring Glow, Arcs, Bloom
// ============================================================================
FloatImage applyBokehFinish(const FloatImage& dofImage,
                            const ScalarField& cocAbs,
                            const IrisParams& params,
                            const RenderContext& ctx) {
    if (!detail::imageBufferValid(dofImage)) {
        return {};
    }

    const float deak = clamp01(params.deakinizer, 0.0f);
    const float arcs = clamp01(params.arcsIntensity, 0.0f);
    const float glow = clamp01(params.ringGlow, 0.0f);
    const float bloom = clamp01(params.bloomAmount, 0.0f);

    // Fast path: exact identity when all finish knobs are zero.
    if (deak == 0.0f && arcs == 0.0f && glow == 0.0f && bloom == 0.0f) {
        return dofImage;
    }

    const int w = dofImage.width;
    const int h = dofImage.height;
    const int numThreads = detail::resolveThreadCount(std::max(w, h));
    const float aspect = clampRange(ctx.pixelAspect, 0.1f, 10.0f, 1.0f);
    const float cx = clamp01(params.opticCenterX, 0.5f) * static_cast<float>(w - 1);
    const float cy = clamp01(params.opticCenterY, 0.5f) * static_cast<float>(h - 1);
    const float fw = static_cast<float>(w) * aspect;
    const float fh = static_cast<float>(h);
    const float halfDiag = std::max(1.0f, 0.5f * std::sqrt(fw * fw + fh * fh));
    // Effective CoC reference for finish gating: bounded by depth_focus.cpp's 1e5 px
    // ceiling AND by the strongest defocus actually present in this frame. Without the
    // frame-max cap, an oversized blurRadiusPx (e.g. 1000 px or FLT_MAX on a shot whose
    // CoC peaks at 18 px) inflated ringGlow's cocRef and arcs' cocNorm denominator until
    // both effects silently vanished. Serial max-reduction keeps it thread-count invariant.
    const float maxBlurCap = std::clamp(finiteOr(params.blurRadiusPx, 28.0f), 1.0f, 1.0e5f);
    float frameMaxCoC = 0.0f;
    if (!cocAbs.empty() && cocAbs.width == w && cocAbs.height == h &&
        cocAbs.data.size() >= static_cast<size_t>(w) * static_cast<size_t>(h)) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                frameMaxCoC = std::max(frameMaxCoC, nonNegFinite(cocAbs.at(x, y)));
            }
        }
    }
    const float maxBlur = (frameMaxCoC >= 1.0f) ? std::min(maxBlurCap, frameMaxCoC) : maxBlurCap;

    // Every stage below writes only its own destination index and reads immutable
    // buffers, so chunk parallelism is race-free and bit-exact across thread counts.
    FloatImage work = dofImage;
    work.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
        const size_t begin = static_cast<size_t>(y0) * static_cast<size_t>(w);
        const size_t end = static_cast<size_t>(y1) * static_cast<size_t>(w);
        for (size_t i = begin; i < end; ++i) {
            PixelF& p = work.pixels[i];
            p.a = detail::sanitizeAlpha(p.a);
            p.r = p.a > 0 ? nonNegFinite(p.r) : 0;
            p.g = p.a > 0 ? nonNegFinite(p.g) : 0;
            p.b = p.a > 0 ? nonNegFinite(p.b) : 0;
        }
    });

    // ------------------------------------------------------------------------
    // Stage A: Deakinizer (peripheral radial/tangential CoC-weighted smear)
    // ------------------------------------------------------------------------
    if (deak > 0.0f) {
        FloatImage smeared = work;
        static constexpr float kRadT[5] = {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f};
        static constexpr float kRadW[5] = {0.12f, 0.24f, 0.28f, 0.24f, 0.12f};
        static constexpr float kTanT[4] = {-0.75f, -0.35f, 0.35f, 0.75f};
        static constexpr float kTanW[4] = {0.18f, 0.32f, 0.32f, 0.18f};

        detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const float dy = static_cast<float>(y) - cy;
                for (int x = 0; x < w; ++x) {
                    const float dx = (static_cast<float>(x) - cx) * aspect;
                    const float dist = std::sqrt(dx * dx + dy * dy);
                    const float rho = dist / halfDiag;
                    const float zone = smoothstep(0.28f, 0.88f, rho);
                    if (zone <= 1e-4f) {
                        continue;
                    }
                    const float coc = sampleCoC(cocAbs, x, y, w, h);
                    const float cocGate = smoothstep(0.5f, 3.5f, coc);
                    const float strength = deak * zone * cocGate;
                    if (strength <= 1e-4f) {
                        continue;
                    }

                    const float invDist = (dist > 1e-4f) ? (1.0f / dist) : 0.0f;
                    const float rx = dx * invDist / aspect;
                    const float ry = dy * invDist;
                    const float tx = -ry;
                    const float ty = rx * aspect;

                    const float smearPx = strength * (2.0f + 0.55f * std::min(coc, maxBlur));
                    const float tanPx = smearPx * 0.55f;

                    float sr = 0.0f, sg = 0.0f, sb = 0.0f, sa = 0.0f;
                    for (int i = 0; i < 5; ++i) {
                        const PixelF p = detail::sampleBilinearPremulRaw(work, static_cast<float>(x) + rx * kRadT[i] * smearPx,
                                                             static_cast<float>(y) + ry * kRadT[i] * smearPx);
                        sa += p.a * kRadW[i];
                        sr += nonNegFinite(p.r) * kRadW[i];
                        sg += nonNegFinite(p.g) * kRadW[i];
                        sb += nonNegFinite(p.b) * kRadW[i];
                    }
                    float tr = 0.0f, tg = 0.0f, tb = 0.0f, ta = 0.0f;
                    for (int i = 0; i < 4; ++i) {
                        const PixelF p = detail::sampleBilinearPremulRaw(work, static_cast<float>(x) + tx * kTanT[i] * tanPx,
                                                             static_cast<float>(y) + ty * kTanT[i] * tanPx);
                        ta += p.a * kTanW[i];
                        tr += nonNegFinite(p.r) * kTanW[i];
                        tg += nonNegFinite(p.g) * kTanW[i];
                        tb += nonNegFinite(p.b) * kTanW[i];
                    }

                    const float coverage = 0.65f * sa + 0.35f * ta;
                    if (!(coverage > 0.0f)) continue;
                    const float br = 0.65f * sr + 0.35f * tr;
                    const float bg = 0.65f * sg + 0.35f * tg;
                    const float bb = 0.65f * sb + 0.35f * tb;

                    const PixelF& orig = work.at(x, y);
                    const float blend = std::clamp(strength, 0.0f, 1.0f);
                    smeared.at(x, y) = {
                        lerpF(nonNegFinite(orig.r), br / coverage, blend),
                        lerpF(nonNegFinite(orig.g), bg / coverage, blend),
                        lerpF(nonNegFinite(orig.b), bb / coverage, blend),
                        orig.a
                    };
                }
            }
        });
        work = std::move(smeared);
    }

    // ------------------------------------------------------------------------
    // Stage B: Ring Glow (chromatic / rainbow dispersion on high-CoC bokeh rings)
    // ------------------------------------------------------------------------
    if (glow > 0.0f) {
        const FloatImage src = work;
        const float cocRef = std::max(4.0f, maxBlur * 0.30f);
        detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const float dy = static_cast<float>(y) - cy;
                for (int x = 0; x < w; ++x) {
                    const float coc = sampleCoC(cocAbs, x, y, w, h);
                    const float cocGate = smoothstep(1.5f, cocRef, coc);
                    if (cocGate <= 1e-4f) {
                        continue;
                    }
                    const PixelF& orig = src.at(x, y);
                    const float L = pixelLuminance(orig);
                    const float brightGate = smoothstep(0.20f, 0.85f, L);
                    if (brightGate <= 1e-4f) {
                        continue;
                    }

                    const float step = std::clamp(coc * 0.30f, 1.0f, 12.0f);
                    const float gx = pixelLuminance(detail::sampleBilinearPremulRaw(src, static_cast<float>(x) + step, static_cast<float>(y))) -
                                     pixelLuminance(detail::sampleBilinearPremulRaw(src, static_cast<float>(x) - step, static_cast<float>(y)));
                    const float gy = pixelLuminance(detail::sampleBilinearPremulRaw(src, static_cast<float>(x), static_cast<float>(y) + step)) -
                                     pixelLuminance(detail::sampleBilinearPremulRaw(src, static_cast<float>(x), static_cast<float>(y) - step));
                    const float edgeMag = std::hypot(gx, gy);
                    if (edgeMag <= 1e-4f) {
                        continue;
                    }

                    const float dx = (static_cast<float>(x) - cx) * aspect;
                    const float dist = std::sqrt(dx * dx + dy * dy);
                    const float rho = dist / halfDiag;
                    float rx = 0.0f, ry = 0.0f;
                    if (dist > 1e-4f) {
                        rx = dx / dist / aspect;
                        ry = dy / dist;
                    } else if (edgeMag > 1e-4f) {
                        rx = gx / edgeMag;
                        ry = gy / edgeMag;
                    }

                    const float dispPx = glow * cocGate * std::clamp(coc * 0.16f, 0.5f, 4.0f);
                    const float rShift = nonNegFinite(detail::sampleBilinearPremulRaw(src, static_cast<float>(x) + rx * dispPx,
                                                                         static_cast<float>(y) + ry * dispPx).r);
                    const float bShift = nonNegFinite(detail::sampleBilinearPremulRaw(src, static_cast<float>(x) - rx * dispPx,
                                                                         static_cast<float>(y) - ry * dispPx).b);

                    const float ringMask = glow * cocGate * brightGate * std::clamp(edgeMag * 0.55f, 0.0f, 1.5f);
                    const float shiftMix = std::clamp(ringMask * 0.50f, 0.0f, 0.75f);

                    const float huePhase = std::atan2(dy, dx) / kTwoPi + rho * 0.75f;
                    const float rainbowR = 0.5f + 0.5f * std::cos(kTwoPi * huePhase);
                    const float rainbowG = 0.5f + 0.5f * std::cos(kTwoPi * (huePhase - 0.3333f));
                    const float rainbowB = 0.5f + 0.5f * std::cos(kTwoPi * (huePhase - 0.6667f));

                    const float fringe = ringMask * 0.26f * std::max(L, 0.25f);
                    PixelF& dst = work.at(x, y);
                    dst.r = lerpF(nonNegFinite(orig.r), rShift, shiftMix) + fringe * rainbowR;
                    dst.g = nonNegFinite(orig.g) + fringe * rainbowG;
                    dst.b = lerpF(nonNegFinite(orig.b), bShift, shiftMix) + fringe * rainbowB;
                }
            }
        });
    }

    // ------------------------------------------------------------------------
    // Stage C: Arcs (curved internal reflection crescents near frame edges)
    // ------------------------------------------------------------------------
    if (arcs > 0.0f) {
        const int hw = w / 2 + w % 2;
        const int hh = h / 2 + h % 2;
        std::vector<PixelF> hiRGB(static_cast<size_t>(hw) * static_cast<size_t>(hh), PixelF{0.0f, 0.0f, 0.0f, 1.0f});
        detail::parallelForChunks(hh, numThreads, [&](int hyc0, int hyc1) {
            for (int hy = hyc0; hy < hyc1; ++hy) {
                const int sy = std::min(2 * hy, h - 1);
                for (int hx = 0; hx < hw; ++hx) {
                    const int sx = std::min(2 * hx, w - 1);
                    float excess = 0.0f;
                    for (int j = 0; j < 2; ++j) {
                        for (int i = 0; i < 2; ++i) {
                            const int px = std::min(sx + i, w - 1);
                            const int py = std::min(sy + j, h - 1);
                            const PixelF& p = work.at(px, py);
                            const float coc = sampleCoC(cocAbs, px, py, w, h);
                            excess += 0.25f * p.a * std::max(0.0f, pixelLuminance(p) - 0.45f)
                                      * smoothstep(0.5f, 4.0f, coc);
                        }
                    }
                    hiRGB[static_cast<size_t>(hy) * hw + hx] = {excess, excess, excess, 1.0f};
                }
            }
        });
        const int hiBlurRadius = std::clamp(std::min(hw, hh) / 28, 1, 6);
        std::vector<PixelF> hiTmp;
        gaussianBlurSeparable(hiRGB, hw, hh, hiBlurRadius, numThreads, hiTmp);
        std::vector<float> hiLum(hiRGB.size(), 0.0f);
        for (size_t i = 0; i < hiRGB.size(); ++i) {
            hiLum[i] = hiRGB[i].r;
        }

        // Ghost reflection center offset from optical axis produces true curved crescents.
        const float ghostCx = cx + 0.22f * halfDiag / aspect;
        const float ghostCy = cy - 0.16f * halfDiag;
        const float arcR = nonNegFinite(params.arcsColor.r);
        const float arcG = nonNegFinite(params.arcsColor.g);
        const float arcB = nonNegFinite(params.arcsColor.b);

        static constexpr float kArcT[7] = {-1.0f, -0.6667f, -0.3333f, 0.0f, 0.3333f, 0.6667f, 1.0f};
        float arcW[7];
        float arcWSum = 0.0f;
        for (int i = 0; i < 7; ++i) {
            const float c = std::cos(kArcT[i] * kPi * 0.5f);
            arcW[i] = c * c;
            arcWSum += arcW[i];
        }
        for (float& wt : arcW) {
            wt /= arcWSum;
        }

        detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const float dy = static_cast<float>(y) - cy;
                for (int x = 0; x < w; ++x) {
                    const float dx = (static_cast<float>(x) - cx) * aspect;
                    const float rho = std::sqrt(dx * dx + dy * dy) / halfDiag;
                    const float edgeZone = smoothstep(0.32f, 0.90f, rho);
                    if (edgeZone <= 1e-4f) {
                        continue;
                    }

                    const float gx = (static_cast<float>(x) - ghostCx) * aspect;
                    const float gy = static_cast<float>(y) - ghostCy;
                    const float gDist = std::sqrt(gx * gx + gy * gy);
                    if (gDist <= 1e-3f) {
                        continue;
                    }
                    const float gAng = std::atan2(gy, gx);
                    const float coc = sampleCoC(cocAbs, x, y, w, h);
                    const float cocNorm = std::clamp(coc / maxBlur, 0.0f, 1.0f);
                    const float arcSpan = 0.10f + 0.24f * cocNorm;

                    float arcLum = 0.0f;
                    for (int i = 0; i < 7; ++i) {
                        const float a = gAng + kArcT[i] * arcSpan;
                        const float sx = ghostCx + (gDist * std::cos(a)) / aspect;
                        const float sy = ghostCy + gDist * std::sin(a);
                        const float hx = sx * 0.5f;
                        const float hy = sy * 0.5f;
                        arcLum += arcW[i] * sampleScalarBufferBilinear(hiLum, hw, hh, hx, hy);
                    }

                    if (arcLum <= 1e-5f) {
                        continue;
                    }
                    const float intensity = arcs * edgeZone * arcLum * 0.55f;
                    PixelF& dst = work.at(x, y);
                    dst.r = hdrScreen(dst.r, intensity * arcR);
                    dst.g = hdrScreen(dst.g, intensity * arcG);
                    dst.b = hdrScreen(dst.b, intensity * arcB);
                }
            }
        });
    }

    // ------------------------------------------------------------------------
    // Stage D: Highlight Diffusion / Bloom (3-octave Gaussian pyramid)
    // ------------------------------------------------------------------------
    if (bloom > 0.0f) {
        const float threshold = std::max(0.0f, finiteOr(params.bloomThreshold, 0.8f));
        const float knee = 0.25f;

        std::vector<PixelF> bright(static_cast<size_t>(w) * static_cast<size_t>(h), PixelF{0.0f, 0.0f, 0.0f, 1.0f});
        detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                for (int x = 0; x < w; ++x) {
                    const PixelF& p = work.at(x, y);
                    const float r = nonNegFinite(p.r);
                    const float g = nonNegFinite(p.g);
                    const float b = nonNegFinite(p.b);
                    const float L = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                    if (L <= 1e-6f) {
                        continue;
                    }
                    float soft = std::clamp(L - threshold + knee, 0.0f, 2.0f * knee);
                    soft = soft * soft / (4.0f * knee + 1e-5f);
                    const float contrib = std::max(soft, L - threshold) / std::max(L, 1e-5f);
                    const float scale = p.a * std::max(0.0f, contrib);
                    bright[static_cast<size_t>(y) * w + x] = {r * scale, g * scale, b * scale, 1.0f};
                }
            }
        });

        const int minDim = std::min(w, h);
        std::vector<PixelF> lvl0, lvl1, lvl2, blurTmp;
        int w0 = 0, h0 = 0, w1 = 0, h1 = 0, w2 = 0, h2 = 0;

        // Small pyramid levels run inline (or with a small worker budget) to avoid
        // leasing the full thread pool for tiny row counts on every bloom call.
        const int lvl0Threads = std::max(1, std::min(numThreads, 4));
        downsample2x(bright, w, h, lvl0, w0, h0, 1);
        gaussianBlurSeparable(lvl0, w0, h0, std::clamp(minDim / 48, 2, 12), lvl0Threads, blurTmp);

        downsample2x(lvl0, w0, h0, lvl1, w1, h1, 1);
        gaussianBlurSeparable(lvl1, w1, h1, std::clamp(minDim / 32, 2, 14), 1, blurTmp);

        downsample2x(lvl1, w1, h1, lvl2, w2, h2, 1);
        gaussianBlurSeparable(lvl2, w2, h2, std::clamp(minDim / 24, 3, 18), 1, blurTmp);

        // Cool (-1) .. neutral (0) .. warm amber (+1) tint, all multipliers > 0.
        const float warmth = clampRange(params.bloomWarmth, -1.0f, 1.0f, 0.0f);
        float tintR = 1.0f, tintG = 1.0f, tintB = 1.0f;
        if (warmth >= 0.0f) {
            tintR = 1.0f + 0.35f * warmth;
            tintG = 1.0f + 0.10f * warmth;
            tintB = 1.0f - 0.40f * warmth;
        } else {
            const float cool = -warmth;
            tintR = 1.0f - 0.38f * cool;
            tintG = 1.0f + 0.06f * cool;
            tintB = 1.0f + 0.38f * cool;
        }

        // Precompute per-axis bilinear indices/fractions once per level (same arithmetic
        // as nx*w-0.5 / ny*h-0.5 and clamp) so the per-pixel loop has no floor/clamp/div.
        struct LevelAxis {
            std::vector<int> x0, x1, y0, y1;
            std::vector<float> fx, fy;
        };
        auto buildLevelAxis = [](int outW, int outH, int srcW, int srcH, LevelAxis& ax) {
            ax.x0.resize(static_cast<size_t>(outW));
            ax.x1.resize(static_cast<size_t>(outW));
            ax.fx.resize(static_cast<size_t>(outW));
            for (int x = 0; x < outW; ++x) {
                const float nx = (static_cast<float>(x) + 0.5f) / static_cast<float>(outW);
                const float xp = nx * static_cast<float>(srcW) - 0.5f;
                const float xc = std::clamp(xp, 0.0f, static_cast<float>(srcW - 1));
                const int x0 = std::clamp(static_cast<int>(std::floor(xc)), 0, srcW - 1);
                ax.x0[static_cast<size_t>(x)] = x0;
                ax.x1[static_cast<size_t>(x)] = std::min(x0 + 1, srcW - 1);
                ax.fx[static_cast<size_t>(x)] = xc - static_cast<float>(x0);
            }
            ax.y0.resize(static_cast<size_t>(outH));
            ax.y1.resize(static_cast<size_t>(outH));
            ax.fy.resize(static_cast<size_t>(outH));
            for (int y = 0; y < outH; ++y) {
                const float ny = (static_cast<float>(y) + 0.5f) / static_cast<float>(outH);
                const float yp = ny * static_cast<float>(srcH) - 0.5f;
                const float yc = std::clamp(yp, 0.0f, static_cast<float>(srcH - 1));
                const int y0 = std::clamp(static_cast<int>(std::floor(yc)), 0, srcH - 1);
                ax.y0[static_cast<size_t>(y)] = y0;
                ax.y1[static_cast<size_t>(y)] = std::min(y0 + 1, srcH - 1);
                ax.fy[static_cast<size_t>(y)] = yc - static_cast<float>(y0);
            }
        };
        LevelAxis ax0, ax1, ax2;
        buildLevelAxis(w, h, w0, h0, ax0);
        buildLevelAxis(w, h, w1, h1, ax1);
        buildLevelAxis(w, h, w2, h2, ax2);

        auto sampleBilinearFast = [](const std::vector<PixelF>& buf, int width,
                                     int x0, int x1, float fx, int y0, int y1, float fy) -> PixelF {
            const size_t row0 = static_cast<size_t>(y0) * static_cast<size_t>(width);
            const size_t row1 = static_cast<size_t>(y1) * static_cast<size_t>(width);
            const PixelF& p00 = buf[row0 + static_cast<size_t>(x0)];
            const PixelF& p10 = buf[row0 + static_cast<size_t>(x1)];
            const PixelF& p01 = buf[row1 + static_cast<size_t>(x0)];
            const PixelF& p11 = buf[row1 + static_cast<size_t>(x1)];
            return {
                lerpF(lerpF(p00.r, p10.r, fx), lerpF(p01.r, p11.r, fx), fy),
                lerpF(lerpF(p00.g, p10.g, fx), lerpF(p01.g, p11.g, fx), fy),
                lerpF(lerpF(p00.b, p10.b, fx), lerpF(p01.b, p11.b, fx), fy),
                1.0f
            };
        };

        const float strength = bloom * 1.35f;
        detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const size_t rowIdx = static_cast<size_t>(y);
                PixelF* dstRow = work.pixels.data() + rowIdx * static_cast<size_t>(w);
                const int ly00 = ax0.y0[rowIdx], ly01 = ax0.y1[rowIdx];
                const int ly10 = ax1.y0[rowIdx], ly11 = ax1.y1[rowIdx];
                const int ly20 = ax2.y0[rowIdx], ly21 = ax2.y1[rowIdx];
                const float lfy0 = ax0.fy[rowIdx], lfy1 = ax1.fy[rowIdx], lfy2 = ax2.fy[rowIdx];
                for (int x = 0; x < w; ++x) {
                    const size_t cx = static_cast<size_t>(x);
                    const PixelF b0 = sampleBilinearFast(lvl0, w0, ax0.x0[cx], ax0.x1[cx], ax0.fx[cx],
                                                         ly00, ly01, lfy0);
                    const PixelF b1 = sampleBilinearFast(lvl1, w1, ax1.x0[cx], ax1.x1[cx], ax1.fx[cx],
                                                         ly10, ly11, lfy1);
                    const PixelF b2 = sampleBilinearFast(lvl2, w2, ax2.x0[cx], ax2.x1[cx], ax2.fx[cx],
                                                         ly20, ly21, lfy2);

                    const float gr = (0.50f * b0.r + 0.32f * b1.r + 0.18f * b2.r) * strength * tintR;
                    const float gg = (0.50f * b0.g + 0.32f * b1.g + 0.18f * b2.g) * strength * tintG;
                    const float gb = (0.50f * b0.b + 0.32f * b1.b + 0.18f * b2.b) * strength * tintB;

                    PixelF& dst = dstRow[x];
                    dst.r = hdrScreen(dst.r, gr);
                    dst.g = hdrScreen(dst.g, gg);
                    dst.b = hdrScreen(dst.b, gb);
                }
            }
        });
    }

    // Final contract guarantee: exact original alpha + finite, non-negative RGB.
    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
        const size_t begin = static_cast<size_t>(y0) * static_cast<size_t>(w);
        const size_t end = static_cast<size_t>(y1) * static_cast<size_t>(w);
        for (size_t i = begin; i < end; ++i) {
            PixelF& p = work.pixels[i];
            p.r = nonNegFinite(p.r);
            p.g = nonNegFinite(p.g);
            p.b = nonNegFinite(p.b);
            if (p.a == 0.0f) p.r = p.g = p.b = 0.0f;
        }
    });

    return work;
}

}  // namespace aliris
