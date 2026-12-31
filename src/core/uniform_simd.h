#pragma once
// Private SIMD kernels for KinoLens v2 uniform opaque gather (Squad B).
// Lanes own adjacent destination pixels; tap order is fixed and identical to scalar.

#include "core/iris_types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#if defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
#define KINOLENS_UNIFORM_HAS_NEON 1
#include <arm_neon.h>
#else
#define KINOLENS_UNIFORM_HAS_NEON 0
#endif

// Pure MSVC does not support per-function __attribute__((target("avx2"))) or inline asm xgetbv;
// restrict this block to Clang/GCC (on pure MSVC x64 we fall back to the scalar/other kernels).
#if (defined(__x86_64__) || defined(_M_X64)) && (!defined(_MSC_VER) || defined(__clang__))
#define KINOLENS_UNIFORM_HAS_AVX2 1
#include <cpuid.h>
#include <immintrin.h>
#else
#define KINOLENS_UNIFORM_HAS_AVX2 0
#endif

#ifdef __clang__
#pragma clang fp contract(on)
#endif

namespace aliris {
namespace uniform_simd {

struct TapPrep {
    float g = 0.0f;
    int32_t bx = 0;
    int32_t by = 0;
    float fx = 0.0f;
    float fy = 0.0f;
};

struct PlanarRGB {
    const float* r = nullptr;
    const float* g = nullptr;
    const float* b = nullptr;
};

inline float lerpChannel(float a, float b, float t) {
    return a + (b - a) * t;
}

inline float boostFromLuma(float luma, float gain) {
    if (gain <= 0.0f || luma <= 0.4f) return 1.0f;
    const float u = std::clamp((luma - 0.4f) * (1.0f / (1.5f - 0.4f)), 0.0f, 1.0f);
    const float knee = u * u * (3.0f - 2.0f * u);
    return 1.0f + gain * knee * std::max(luma, 0.25f);
}

// Interpolated channel from four planar pointers (already offset to the row).
inline void samplePlanarTap(const float* r0r, const float* r0g, const float* r0b,
                            const float* r1r, const float* r1g, const float* r1b,
                            int sx0, int sx1, float fx, float fy,
                            float& cr, float& cg, float& cb) {
    const float t00 = r0r[sx0], t10 = r0r[sx1], b00 = r1r[sx0], b10 = r1r[sx1];
    cr = lerpChannel(lerpChannel(t00, t10, fx), lerpChannel(b00, b10, fx), fy);
    const float u00 = r0g[sx0], u10 = r0g[sx1], v00 = r1g[sx0], v10 = r1g[sx1];
    cg = lerpChannel(lerpChannel(u00, u10, fx), lerpChannel(v00, v10, fx), fy);
    const float w00 = r0b[sx0], w10 = r0b[sx1], z00 = r1b[sx0], z10 = r1b[sx1];
    cb = lerpChannel(lerpChannel(w00, w10, fx), lerpChannel(z00, z10, fx), fy);
}

inline void accumulateScalarRange(PlanarRGB src, int W,
                                  const float* r0r, const float* r1r,
                                  const float* r0g, const float* r1g,
                                  const float* r0b, const float* r1b,
                                  int x0, int x1, const TapPrep& tap, float gain,
                                  float* ar, float* ag, float* ab, float* aw,
                                  int baseX) {
    (void)src;
    for (int x = x0; x < x1; ++x) {
        const int sx0 = std::clamp(x + tap.bx, 0, W - 1);
        const int sx1 = std::clamp(x + tap.bx + 1, 0, W - 1);
        float cr, cg, cb;
        samplePlanarTap(r0r, r0g, r0b, r1r, r1g, r1b, sx0, sx1, tap.fx, tap.fy, cr, cg, cb);
        const float luma = 0.2126f * cr + 0.7152f * cg + 0.0722f * cb;
        const float wb = tap.g * boostFromLuma(luma, gain);
        const int i = x - baseX;
        ar[i] += wb * cr;
        ag[i] += wb * cg;
        ab[i] += wb * cb;
        aw[i] += wb;
    }
}

#if KINOLENS_UNIFORM_HAS_NEON
inline float32x4_t lerp4v(float32x4_t a, float32x4_t b, float32x4_t t) {
    return vfmaq_f32(a, vsubq_f32(b, a), t);
}


struct NeonColor {
    float32x4_t r, g, b;
};

inline NeonColor sampleColor4(const float* r0r, const float* r0g, const float* r0b,
                              const float* r1r, const float* r1g, const float* r1b,
                              float32x4_t fx, float32x4_t fy) {
    const float32x4_t r00 = vld1q_f32(r0r), r10 = vld1q_f32(r0r + 1);
    const float32x4_t r01 = vld1q_f32(r1r), r11 = vld1q_f32(r1r + 1);
    const float32x4_t cr = lerp4v(lerp4v(r00, r10, fx), lerp4v(r01, r11, fx), fy);
    const float32x4_t g00 = vld1q_f32(r0g), g10 = vld1q_f32(r0g + 1);
    const float32x4_t g01 = vld1q_f32(r1g), g11 = vld1q_f32(r1g + 1);
    const float32x4_t cg = lerp4v(lerp4v(g00, g10, fx), lerp4v(g01, g11, fx), fy);
    const float32x4_t b00 = vld1q_f32(r0b), b10 = vld1q_f32(r0b + 1);
    const float32x4_t b01 = vld1q_f32(r1b), b11 = vld1q_f32(r1b + 1);
    const float32x4_t cb = lerp4v(lerp4v(b00, b10, fx), lerp4v(b01, b11, fx), fy);
    return {cr, cg, cb};
}

inline bool neonSpanMayCrossKnee(const float* cellMax, int cw, int ch, int cellSize,
                                 int x0, int x1, int y0, int y1, int W, int H) {
    const int cx0 = std::clamp(x0, 0, W - 1) / cellSize;
    const int cx1 = std::clamp(x1, 0, W - 1) / cellSize;
    const int cy0 = std::clamp(y0, 0, H - 1) / cellSize;
    const int cy1 = std::clamp(y1, 0, H - 1) / cellSize;
    const int maxCx0 = std::min(cx0, cw - 1), maxCx1 = std::min(cx1, cw - 1);
    const int maxCy0 = std::min(cy0, ch - 1), maxCy1 = std::min(cy1, ch - 1);
    for (int cy = maxCy0; cy <= maxCy1; ++cy) {
        const float* row = cellMax + static_cast<size_t>(cy) * static_cast<size_t>(cw);
        for (int cx = maxCx0; cx <= maxCx1; ++cx) {
            if (row[cx] > 0.399f) return true;
        }
    }
    return false;
}

struct NeonSample {
    float32x4_t r, g, b, wb;
};

inline NeonSample sampleBoost4(const float* r0r, const float* r0g, const float* r0b,
                               const float* r1r, const float* r1g, const float* r1b,
                               float32x4_t fx, float32x4_t fy,
                               float32x4_t gw, float32x4_t gainV,
                               float32x4_t kOne, float32x4_t kZero,
                               float32x4_t kInvSpan, float32x4_t k04,
                               float32x4_t k3, float32x4_t k025) {
    const float32x4_t r00 = vld1q_f32(r0r), r10 = vld1q_f32(r0r + 1);
    const float32x4_t r01 = vld1q_f32(r1r), r11 = vld1q_f32(r1r + 1);
    const float32x4_t cr = lerp4v(lerp4v(r00, r10, fx), lerp4v(r01, r11, fx), fy);

    const float32x4_t g00 = vld1q_f32(r0g), g10 = vld1q_f32(r0g + 1);
    const float32x4_t g01 = vld1q_f32(r1g), g11 = vld1q_f32(r1g + 1);
    const float32x4_t cg = lerp4v(lerp4v(g00, g10, fx), lerp4v(g01, g11, fx), fy);

    const float32x4_t b00 = vld1q_f32(r0b), b10 = vld1q_f32(r0b + 1);
    const float32x4_t b01 = vld1q_f32(r1b), b11 = vld1q_f32(r1b + 1);
    const float32x4_t cb = lerp4v(lerp4v(b00, b10, fx), lerp4v(b01, b11, fx), fy);

    const float32x4_t luma = vaddq_f32(
        vaddq_f32(vmulq_n_f32(cr, 0.2126f), vmulq_n_f32(cg, 0.7152f)),
        vmulq_n_f32(cb, 0.0722f));
    // Branchless boost: smoothstep is exactly 0 for luma <= 0.4 and gain=0 gives 1+g...=1.
    const float32x4_t u = vminq_f32(vmaxq_f32(vmulq_f32(vsubq_f32(luma, k04), kInvSpan), kZero), kOne);
    const float32x4_t knee = vmulq_f32(vmulq_f32(u, u), vsubq_f32(k3, vaddq_f32(u, u)));
    const float32x4_t boost = vaddq_f32(kOne, vmulq_f32(gainV, vmulq_f32(knee, vmaxq_f32(luma, k025))));
    const float32x4_t wb = vmulq_f32(gw, boost);
    return {cr, cg, cb, wb};
}

inline void directTileNeon(PlanarRGB src, PixelF* out,
                           int W, int H, int tx0, int ty0, int tx1, int ty1,
                           float gain, const TapPrep* taps, int tapCount,
                           const float* cellMax = nullptr, int cellW = 0, int cellH = 0,
                           int cellSize = 16) {
    const float32x4_t kOne = vdupq_n_f32(1.0f);
    const float32x4_t kZero = vdupq_n_f32(0.0f);
    const float32x4_t kGain = vdupq_n_f32(gain);
    const float32x4_t kInvSpan = vdupq_n_f32(1.0f / (1.5f - 0.4f));
    const float32x4_t k04 = vdupq_n_f32(0.4f);
    const float32x4_t k3 = vdupq_n_f32(3.0f);
    const float32x4_t k025 = vdupq_n_f32(0.25f);

    for (int y = ty0; y < ty1; ++y) {
        const size_t rowBase = static_cast<size_t>(y) * static_cast<size_t>(W);
        for (int xb = tx0; xb < tx1; xb += 16) {
            const int spanEnd = std::min(xb + 16, tx1);
            float32x4_t ar0 = kZero, ar1 = kZero, ar2 = kZero, ar3 = kZero;
            float32x4_t ag0 = kZero, ag1 = kZero, ag2 = kZero, ag3 = kZero;
            float32x4_t ab0 = kZero, ab1 = kZero, ab2 = kZero, ab3 = kZero;
            float32x4_t aw0 = kZero, aw1 = kZero, aw2 = kZero, aw3 = kZero;

            for (int t = 0; t < tapCount; ++t) {
                const TapPrep& tap = taps[t];
                const int ry0 = std::clamp(y + tap.by, 0, H - 1);
                const int ry1 = std::clamp(y + tap.by + 1, 0, H - 1);
                const size_t base0 = static_cast<size_t>(ry0) * static_cast<size_t>(W);
                const size_t base1 = static_cast<size_t>(ry1) * static_cast<size_t>(W);
                const float* r0r = src.r + base0; const float* r0g = src.g + base0; const float* r0b = src.b + base0;
                const float* r1r = src.r + base1; const float* r1g = src.g + base1; const float* r1b = src.b + base1;
                const int s0 = xb + tap.bx;

                const bool needBoost = (gain > 0.0f) &&
                    (cellMax == nullptr ||
                     neonSpanMayCrossKnee(cellMax, cellW, cellH, cellSize,
                                          s0, s0 + 17, y + tap.by, y + tap.by + 1, W, H));
                if (!needBoost && spanEnd - xb == 16 && s0 >= 0 && s0 + 16 < W) {
                    const float32x4_t fx = vdupq_n_f32(tap.fx);
                    const float32x4_t fy = vdupq_n_f32(tap.fy);
                    const float32x4_t gw = vdupq_n_f32(tap.g);
                    const NeonColor a = sampleColor4(r0r + s0, r0g + s0, r0b + s0,
                                                     r1r + s0, r1g + s0, r1b + s0, fx, fy);
                    const NeonColor b = sampleColor4(r0r + s0 + 4, r0g + s0 + 4, r0b + s0 + 4,
                                                     r1r + s0 + 4, r1g + s0 + 4, r1b + s0 + 4, fx, fy);
                    const NeonColor c = sampleColor4(r0r + s0 + 8, r0g + s0 + 8, r0b + s0 + 8,
                                                     r1r + s0 + 8, r1g + s0 + 8, r1b + s0 + 8, fx, fy);
                    const NeonColor d = sampleColor4(r0r + s0 + 12, r0g + s0 + 12, r0b + s0 + 12,
                                                     r1r + s0 + 12, r1g + s0 + 12, r1b + s0 + 12, fx, fy);
                    ar0 = vfmaq_f32(ar0, gw, a.r); ar1 = vfmaq_f32(ar1, gw, b.r);
                    ar2 = vfmaq_f32(ar2, gw, c.r); ar3 = vfmaq_f32(ar3, gw, d.r);
                    ag0 = vfmaq_f32(ag0, gw, a.g); ag1 = vfmaq_f32(ag1, gw, b.g);
                    ag2 = vfmaq_f32(ag2, gw, c.g); ag3 = vfmaq_f32(ag3, gw, d.g);
                    ab0 = vfmaq_f32(ab0, gw, a.b); ab1 = vfmaq_f32(ab1, gw, b.b);
                    ab2 = vfmaq_f32(ab2, gw, c.b); ab3 = vfmaq_f32(ab3, gw, d.b);
                    aw0 = vaddq_f32(aw0, gw); aw1 = vaddq_f32(aw1, gw);
                    aw2 = vaddq_f32(aw2, gw); aw3 = vaddq_f32(aw3, gw);
                } else if (spanEnd - xb == 16 && s0 >= 0 && s0 + 16 < W) {
                    const float32x4_t fx = vdupq_n_f32(tap.fx);
                    const float32x4_t fy = vdupq_n_f32(tap.fy);
                    const float32x4_t gw = vdupq_n_f32(tap.g);
                    const NeonSample a = sampleBoost4(r0r + s0, r0g + s0, r0b + s0,
                                                      r1r + s0, r1g + s0, r1b + s0,
                                                      fx, fy, gw, kGain, kOne, kZero, kInvSpan, k04, k3, k025);
                    const NeonSample b = sampleBoost4(r0r + s0 + 4, r0g + s0 + 4, r0b + s0 + 4,
                                                      r1r + s0 + 4, r1g + s0 + 4, r1b + s0 + 4,
                                                      fx, fy, gw, kGain, kOne, kZero, kInvSpan, k04, k3, k025);
                    const NeonSample c = sampleBoost4(r0r + s0 + 8, r0g + s0 + 8, r0b + s0 + 8,
                                                      r1r + s0 + 8, r1g + s0 + 8, r1b + s0 + 8,
                                                      fx, fy, gw, kGain, kOne, kZero, kInvSpan, k04, k3, k025);
                    const NeonSample d = sampleBoost4(r0r + s0 + 12, r0g + s0 + 12, r0b + s0 + 12,
                                                      r1r + s0 + 12, r1g + s0 + 12, r1b + s0 + 12,
                                                      fx, fy, gw, kGain, kOne, kZero, kInvSpan, k04, k3, k025);
                    ar0 = vfmaq_f32(ar0, a.wb, a.r);
                    ar1 = vfmaq_f32(ar1, b.wb, b.r);
                    ar2 = vfmaq_f32(ar2, c.wb, c.r);
                    ar3 = vfmaq_f32(ar3, d.wb, d.r);
                    ag0 = vfmaq_f32(ag0, a.wb, a.g);
                    ag1 = vfmaq_f32(ag1, b.wb, b.g);
                    ag2 = vfmaq_f32(ag2, c.wb, c.g);
                    ag3 = vfmaq_f32(ag3, d.wb, d.g);
                    ab0 = vfmaq_f32(ab0, a.wb, a.b);
                    ab1 = vfmaq_f32(ab1, b.wb, b.b);
                    ab2 = vfmaq_f32(ab2, c.wb, c.b);
                    ab3 = vfmaq_f32(ab3, d.wb, d.b);
                    aw0 = vaddq_f32(aw0, a.wb);
                    aw1 = vaddq_f32(aw1, b.wb);
                    aw2 = vaddq_f32(aw2, c.wb);
                    aw3 = vaddq_f32(aw3, d.wb);
                } else {
                    alignas(64) float lr[16] = {}, lg[16] = {}, lb[16] = {}, lw[16] = {};
                    accumulateScalarRange(src, W, r0r, r1r, r0g, r1g, r0b, r1b,
                                          xb, spanEnd, tap, gain, lr, lg, lb, lw, xb);
                    ar0 = vaddq_f32(ar0, vld1q_f32(lr)); ar1 = vaddq_f32(ar1, vld1q_f32(lr + 4));
                    ar2 = vaddq_f32(ar2, vld1q_f32(lr + 8)); ar3 = vaddq_f32(ar3, vld1q_f32(lr + 12));
                    ag0 = vaddq_f32(ag0, vld1q_f32(lg)); ag1 = vaddq_f32(ag1, vld1q_f32(lg + 4));
                    ag2 = vaddq_f32(ag2, vld1q_f32(lg + 8)); ag3 = vaddq_f32(ag3, vld1q_f32(lg + 12));
                    ab0 = vaddq_f32(ab0, vld1q_f32(lb)); ab1 = vaddq_f32(ab1, vld1q_f32(lb + 4));
                    ab2 = vaddq_f32(ab2, vld1q_f32(lb + 8)); ab3 = vaddq_f32(ab3, vld1q_f32(lb + 12));
                    aw0 = vaddq_f32(aw0, vld1q_f32(lw)); aw1 = vaddq_f32(aw1, vld1q_f32(lw + 4));
                    aw2 = vaddq_f32(aw2, vld1q_f32(lw + 8)); aw3 = vaddq_f32(aw3, vld1q_f32(lw + 12));
                }
            }

            alignas(64) float fr[16], fg[16], fb[16], fw[16];
            vst1q_f32(fr, ar0); vst1q_f32(fr + 4, ar1); vst1q_f32(fr + 8, ar2); vst1q_f32(fr + 12, ar3);
            vst1q_f32(fg, ag0); vst1q_f32(fg + 4, ag1); vst1q_f32(fg + 8, ag2); vst1q_f32(fg + 12, ag3);
            vst1q_f32(fb, ab0); vst1q_f32(fb + 4, ab1); vst1q_f32(fb + 8, ab2); vst1q_f32(fb + 12, ab3);
            vst1q_f32(fw, aw0); vst1q_f32(fw + 4, aw1); vst1q_f32(fw + 8, aw2); vst1q_f32(fw + 12, aw3);
            for (int x = xb; x < spanEnd; ++x) {
                const int i = x - xb;
                PixelF& dst = out[rowBase + static_cast<size_t>(x)];
                if (fw[i] > 1e-9f) {
                    dst = {fr[i] / fw[i], fg[i] / fw[i], fb[i] / fw[i], 1.0f};
                } else {
                    dst = {src.r[rowBase + static_cast<size_t>(x)],
                           src.g[rowBase + static_cast<size_t>(x)],
                           src.b[rowBase + static_cast<size_t>(x)], 1.0f};
                }
            }
        }
    }
}
#endif  // KINOLENS_UNIFORM_HAS_NEON

#if KINOLENS_UNIFORM_HAS_AVX2
inline bool avx2RuntimeSupported() {
    static const bool supported = []() {
        unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
        if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx)) return false;
        const bool avx = (ecx & (1u << 28)) != 0;
        const bool osxsave = (ecx & (1u << 27)) != 0;
        if (!avx || !osxsave) return false;
        unsigned int xcr0Lo = 0, xcr0Hi = 0;
        __asm__ volatile("xgetbv" : "=a"(xcr0Lo), "=d"(xcr0Hi) : "c"(0));
        (void)xcr0Hi;
        if ((xcr0Lo & 0x6u) != 0x6u) return false;
        if (!__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) return false;
        return (ebx & (1u << 5)) != 0;
    }();
    return supported;
}

__attribute__((target("avx2"), noinline))
inline __m256 lerp8(__m256 a, __m256 b, __m256 t) {
    return _mm256_add_ps(a, _mm256_mul_ps(_mm256_sub_ps(b, a), t));
}

__attribute__((target("avx2"), noinline))
inline void directTileAvx2(PlanarRGB src, PixelF* out,
                           int W, int H, int tx0, int ty0, int tx1, int ty1,
                           float gain, const TapPrep* taps, int tapCount) {
    const __m256 kOne = _mm256_set1_ps(1.0f);
    const __m256 kZero = _mm256_setzero_ps();
    const __m256 kGain = _mm256_set1_ps(gain);
    const __m256 kInvSpan = _mm256_set1_ps(1.0f / (1.5f - 0.4f));
    const __m256 k04 = _mm256_set1_ps(0.4f);
    const __m256 k3 = _mm256_set1_ps(3.0f);
    const __m256 k025 = _mm256_set1_ps(0.25f);
    const __m256 kLumR = _mm256_set1_ps(0.2126f);
    const __m256 kLumG = _mm256_set1_ps(0.7152f);
    const __m256 kLumB = _mm256_set1_ps(0.0722f);

    for (int y = ty0; y < ty1; ++y) {
        const size_t rowBase = static_cast<size_t>(y) * static_cast<size_t>(W);
        for (int xb = tx0; xb < tx1; xb += 8) {
            const int spanEnd = std::min(xb + 8, tx1);
            __m256 ar = kZero, ag = kZero, ab = kZero, aw = kZero;

            for (int t = 0; t < tapCount; ++t) {
                const TapPrep& tap = taps[t];
                const int ry0 = std::clamp(y + tap.by, 0, H - 1);
                const int ry1 = std::clamp(y + tap.by + 1, 0, H - 1);
                const size_t base0 = static_cast<size_t>(ry0) * static_cast<size_t>(W);
                const size_t base1 = static_cast<size_t>(ry1) * static_cast<size_t>(W);
                const float* r0r = src.r + base0; const float* r0g = src.g + base0; const float* r0b = src.b + base0;
                const float* r1r = src.r + base1; const float* r1g = src.g + base1; const float* r1b = src.b + base1;
                const int s0 = xb + tap.bx;

                if (spanEnd - xb == 8 && s0 >= 0 && s0 + 8 < W) {
                    const __m256 fx = _mm256_set1_ps(tap.fx);
                    const __m256 fy = _mm256_set1_ps(tap.fy);
                    const __m256 gw = _mm256_set1_ps(tap.g);
                    const __m256 cr = lerp8(lerp8(_mm256_loadu_ps(r0r + s0), _mm256_loadu_ps(r0r + s0 + 1), fx),
                                            lerp8(_mm256_loadu_ps(r1r + s0), _mm256_loadu_ps(r1r + s0 + 1), fx), fy);
                    const __m256 cg = lerp8(lerp8(_mm256_loadu_ps(r0g + s0), _mm256_loadu_ps(r0g + s0 + 1), fx),
                                            lerp8(_mm256_loadu_ps(r1g + s0), _mm256_loadu_ps(r1g + s0 + 1), fx), fy);
                    const __m256 cb = lerp8(lerp8(_mm256_loadu_ps(r0b + s0), _mm256_loadu_ps(r0b + s0 + 1), fx),
                                            lerp8(_mm256_loadu_ps(r1b + s0), _mm256_loadu_ps(r1b + s0 + 1), fx), fy);
                    const __m256 luma = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(cr, kLumR), _mm256_mul_ps(cg, kLumG)),
                                                     _mm256_mul_ps(cb, kLumB));
                    __m256 u = _mm256_mul_ps(_mm256_sub_ps(luma, k04), kInvSpan);
                    u = _mm256_min_ps(_mm256_max_ps(u, kZero), kOne);
                    const __m256 knee = _mm256_mul_ps(_mm256_mul_ps(u, u),
                                                     _mm256_sub_ps(k3, _mm256_add_ps(u, u)));
                    const __m256 boost = _mm256_add_ps(kOne, _mm256_mul_ps(kGain,
                        _mm256_mul_ps(knee, _mm256_max_ps(luma, k025))));
                    const __m256 wb = _mm256_mul_ps(gw, boost);
                    ar = _mm256_add_ps(ar, _mm256_mul_ps(wb, cr));
                    ag = _mm256_add_ps(ag, _mm256_mul_ps(wb, cg));
                    ab = _mm256_add_ps(ab, _mm256_mul_ps(wb, cb));
                    aw = _mm256_add_ps(aw, wb);
                } else {
                    alignas(64) float lr[8] = {}, lg[8] = {}, lb[8] = {}, lw[8] = {};
                    accumulateScalarRange(src, W, r0r, r1r, r0g, r1g, r0b, r1b,
                                          xb, spanEnd, tap, gain, lr, lg, lb, lw, xb);
                    ar = _mm256_add_ps(ar, _mm256_load_ps(lr));
                    ag = _mm256_add_ps(ag, _mm256_load_ps(lg));
                    ab = _mm256_add_ps(ab, _mm256_load_ps(lb));
                    aw = _mm256_add_ps(aw, _mm256_load_ps(lw));
                }
            }

            alignas(64) float fr[8], fg[8], fb[8], fw[8];
            _mm256_store_ps(fr, ar); _mm256_store_ps(fg, ag);
            _mm256_store_ps(fb, ab); _mm256_store_ps(fw, aw);
            for (int x = xb; x < spanEnd; ++x) {
                const int i = x - xb;
                PixelF& dst = out[rowBase + static_cast<size_t>(x)];
                if (fw[i] > 1e-9f) {
                    dst = {fr[i] / fw[i], fg[i] / fw[i], fb[i] / fw[i], 1.0f};
                } else {
                    dst = {src.r[rowBase + static_cast<size_t>(x)],
                           src.g[rowBase + static_cast<size_t>(x)],
                           src.b[rowBase + static_cast<size_t>(x)], 1.0f};
                }
            }
        }
    }
}
#endif  // KINOLENS_UNIFORM_HAS_AVX2

}  // namespace uniform_simd
}  // namespace aliris
