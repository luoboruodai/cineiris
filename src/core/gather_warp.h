#pragma once
// KinoLens — Private variable-depth gather warp & SIMD kernels (Squad A).
// Header-only so no build-list change is required. SIMD lanes own adjacent
// destination pixels on globally aligned row spans (VL-aligned columns from x=0),
// taps are traversed in fixed order, and scratch state is frame-local — making
// 1/4/8/auto thread counts bit-identical. No -ffast-math, no unordered reductions.

#include "core/module_interfaces.h"
#include "core/render_pipeline.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif

#if defined(__aarch64__) || defined(__arm64__)
#include <arm_neon.h>
#define KIRIS_HAVE_NEON 1
#else
#define KIRIS_HAVE_NEON 0
#endif

#if defined(__x86_64__) || defined(_M_X64)
#if defined(_MSC_VER)
#define KIRIS_SIMD_TARGET
#else
#define KIRIS_SIMD_TARGET __attribute__((target("avx2")))
#endif
#else
#define KIRIS_SIMD_TARGET
#endif

namespace aliris {
namespace detail {
namespace gather {

inline float finiteOr(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

inline float clampFiniteLocal(float v, float lo, float hi, float fallback) {
    return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
}

// Test-only configuration: force scalar reference path instead of SIMD. Set before
// renders, never by a render.
inline std::atomic<bool>& forceScalarGatherStorage() {
    static std::atomic<bool> v{false};
    return v;
}
inline void setForceScalarGatherForTest(bool force) {
    forceScalarGatherStorage().store(force, std::memory_order_relaxed);
}

// Runtime AVX2 detection: CPU AVX + AVX2 bits and OS YMM state via XGETBV.
inline bool runtimeHasAvx2() {
#if defined(__x86_64__) || defined(_M_X64)
    static const bool supported = []() {
#if defined(_MSC_VER)
        int info[4] = {0, 0, 0, 0};
        __cpuid(info, 1);
        const unsigned int ecx1 = static_cast<unsigned int>(info[2]);
        if ((ecx1 & (1u << 27)) == 0 || (ecx1 & (1u << 28)) == 0) return false;
        const unsigned long long xcr0 = _xgetbv(0);
        if ((xcr0 & 0x6ull) != 0x6ull) return false;
        __cpuidex(info, 7, 0);
        const unsigned int ebx7 = static_cast<unsigned int>(info[1]);
        return (ebx7 & (1u << 5)) != 0;
#else
        unsigned int a = 0, b = 0, c = 0, d = 0;
        if (!__get_cpuid(1, &a, &b, &c, &d)) return false;
        if ((c & (1u << 27)) == 0 || (c & (1u << 28)) == 0) return false;
        unsigned int eax0 = 0, edx0 = 0;
        __asm__ volatile("xgetbv" : "=a"(eax0), "=d"(edx0) : "c"(0));
        if ((eax0 & 0x6u) != 0x6u) return false;
        if (!__get_cpuid_count(7, 0, &a, &b, &c, &d)) return false;
        return (b & (1u << 5)) != 0;
#endif
    }();
    return supported;
#else
    return false;
#endif
}

inline Color3 clampedCAScales(float signedCoC, const IrisParams& params) {
    Color3 ca = computeBokehCAScales(signedCoC, params);
    ca.r = std::clamp(finiteOr(ca.r, 1.0f), 0.05f, 20.0f);
    ca.g = std::clamp(finiteOr(ca.g, 1.0f), 0.05f, 20.0f);
    ca.b = std::clamp(finiteOr(ca.b, 1.0f), 0.05f, 20.0f);
    return ca;
}

// Packed sanitized premultiplied RGB and alpha planes (built once per frame),
// plus interleaved RGBA texels for vector-wide AoS bilerp on SIMD lanes.
struct PremulImage {
    int width = 0;
    int height = 0;
    std::vector<float> r, g, b, a;
    std::vector<PixelF> rgba;
};

inline PremulImage packPremulImage(const FloatImage& input, int numThreads) {
    PremulImage out;
    const int w = input.width;
    const int h = input.height;
    out.width = w;
    out.height = h;
    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
    out.r.resize(count);
    out.g.resize(count);
    out.b.resize(count);
    out.a.resize(count);
    out.rgba.resize(count);
    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
            for (int x = 0; x < w; ++x) {
                const size_t i = row + static_cast<size_t>(x);
                const PixelF& p = input.pixels[i];
                const float a = sanitizeAlpha(p.a);
                const float pr = sanitizeChannel(p.r) * a;
                const float pg = sanitizeChannel(p.g) * a;
                const float pb = sanitizeChannel(p.b) * a;
                out.r[i] = pr;
                out.g[i] = pg;
                out.b[i] = pb;
                out.a[i] = a;
                out.rgba[i] = {pr, pg, pb, a};
            }
        }
    });
    return out;
}

struct TapWarpInfo {
    float ux = 0.0f;
    float uy = 0.0f;
    float apRadius = 0.0f;
    float radiusNorm = 0.0f;
    float pupilFlare = 0.35f;
    float twistGain = 0.55f;
    float weight = 0.0f;
};

inline std::vector<TapWarpInfo> makeTapWarpTable(const std::vector<PupilTap>& taps) {
    std::vector<TapWarpInfo> out(taps.size());
    for (size_t i = 0; i < taps.size(); ++i) {
        float u = finiteOr(taps[i].uv.x, 0.0f);
        float v = finiteOr(taps[i].uv.y, 0.0f);
        const float rawR = std::hypot(u, v);
        if (rawR > 2.0f) {
            const float s = 2.0f / rawR;
            u *= s;
            v *= s;
        }
        const float hyp = std::hypot(u, v);
        const float apR = std::min(1.0f, hyp);
        TapWarpInfo t;
        t.ux = u;
        t.uy = v;
        t.apRadius = apR;
        t.radiusNorm = hyp;
        t.pupilFlare = 0.35f + 0.65f * apR * apR;
        t.twistGain = 0.55f + 0.45f * apR;
        t.weight = std::max(0.0f, finiteOr(taps[i].weight, 0.0f));
        out[i] = t;
    }
    return out;
}

struct CaTriplet {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
};

struct FrameWarpParams {
    float cx = 0.0f;
    float cy = 0.0f;
    float invMaxCornerDist = 1.0f;
    float maxX = 0.0f;
    float maxY = 0.0f;
    float swirlEff = 0.0f;
    float comaEff = 0.0f;
    float astigExpScale = 0.0f;
    float catEyeEff = 0.0f;
    bool hasAstig = false;
    bool useCA = false;
    CaTriplet caPos{1.0f, 1.0f, 1.0f};
    CaTriplet caNeg{1.0f, 1.0f, 1.0f};
    float highlightGain = 0.0f;
    bool hasBoost = false;
    float maxSearchRadius = 1.0f;
    bool neutralGeom = false;
};

inline FrameWarpParams makeFrameWarpParams(int w, int h, const IrisParams& params) {
    FrameWarpParams fp;
    const float extentX = static_cast<float>(std::max(0, w - 1));
    const float extentY = static_cast<float>(std::max(0, h - 1));
    const float ocx = clampFiniteLocal(params.opticCenterX, -2.0f, 3.0f, 0.5f);
    const float ocy = clampFiniteLocal(params.opticCenterY, -2.0f, 3.0f, 0.5f);
    fp.cx = ocx * extentX;
    fp.cy = ocy * extentY;
    const float maxDx = std::max(std::fabs(fp.cx), std::fabs(extentX - fp.cx));
    const float maxDy = std::max(std::fabs(fp.cy), std::fabs(extentY - fp.cy));
    const float maxCornerDist = std::max(1.0e-5f, std::hypot(maxDx, maxDy));
    fp.invMaxCornerDist = 1.0f / maxCornerDist;
    fp.maxX = extentX;
    fp.maxY = extentY;

    const float swirl = clampFiniteLocal(params.swirl, -2.0f, 2.0f, 0.0f);
    const float coma = clampFiniteLocal(params.coma, -50.0f, 50.0f, 0.0f) * 0.02f;
    const float astig = clampFiniteLocal(params.astigmatism, -50.0f, 50.0f, 0.0f) * 0.02f;
    const float catEye = clampFiniteLocal(params.catEyeVignette, 0.0f, 1.0f, 0.0f);
    fp.swirlEff = (std::fabs(swirl) > 1e-6f) ? swirl : 0.0f;
    fp.comaEff = (std::fabs(coma) > 1e-6f) ? coma : 0.0f;
    fp.hasAstig = (std::fabs(astig) > 1e-6f);
    fp.astigExpScale = fp.hasAstig ? (0.85f * astig) : 0.0f;
    fp.catEyeEff = (catEye > 1e-6f) ? catEye : 0.0f;

    fp.useCA = std::fabs(finiteOr(params.bokehCA, 0.0f)) > 1e-4f;
    if (fp.useCA) {
        const Color3 cp = clampedCAScales(1.0f, params);
        const Color3 cn = clampedCAScales(-1.0f, params);
        fp.caPos = {cp.r, cp.g, cp.b};
        fp.caNeg = {cn.r, cn.g, cn.b};
    }
    fp.highlightGain = clampFiniteLocal(params.highlightGain, 0.0f, 8.0f, 0.0f);
    fp.hasBoost = fp.highlightGain > 0.0f;
    fp.maxSearchRadius = static_cast<float>(std::max(w, h));
    fp.neutralGeom = (fp.swirlEff == 0.0f && fp.comaEff == 0.0f &&
                      !fp.hasAstig && fp.catEyeEff == 0.0f);
    return fp;
}

// Coarse 16x16 tile bounds of CoC, normalized depth, and straight luma, built
// once per frame. Used only for conservative, mathematically exact per-span
// early-out bounds (never changes computed values outside proven-safe regions).
struct FieldBoundsGrid {
    static constexpr int kTile = 16;
    int cw = 0, ch = 0;
    std::vector<float> minCoc, maxCoc, minZ, maxZ, maxLuma;

    void init(int w, int h, const float* cocSigned, const float* normDepth,
              const std::vector<PixelF>& premulRgba, int numThreads) {
        cw = (w + kTile - 1) / kTile;
        ch = (h + kTile - 1) / kTile;
        minCoc.resize(static_cast<size_t>(cw) * ch);
        maxCoc.resize(static_cast<size_t>(cw) * ch);
        minZ.resize(static_cast<size_t>(cw) * ch);
        maxZ.resize(static_cast<size_t>(cw) * ch);
        maxLuma.resize(static_cast<size_t>(cw) * ch);
        detail::parallelForChunks(ch, numThreads, [&](int ty0, int ty1) {
            for (int ty = ty0; ty < ty1; ++ty) {
                for (int tx = 0; tx < cw; ++tx) {
                    float mnC = std::numeric_limits<float>::infinity();
                    float mxC = -std::numeric_limits<float>::infinity();
                    float mnZ = std::numeric_limits<float>::infinity();
                    float mxZ = -std::numeric_limits<float>::infinity();
                    float mxL = 0.0f;
                    const int xEnd = std::min(w, (tx + 1) * kTile);
                    const int yEnd = std::min(h, (ty + 1) * kTile);
                    for (int y = ty * kTile; y < yEnd; ++y) {
                        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
                        for (int x = tx * kTile; x < xEnd; ++x) {
                            const size_t i = row + static_cast<size_t>(x);
                            const float c = cocSigned[i];
                            const float z = normDepth[i];
                            if (c < mnC) mnC = c;
                            if (c > mxC) mxC = c;
                            if (z < mnZ) mnZ = z;
                            if (z > mxZ) mxZ = z;
                            const PixelF& p = premulRgba[i];
                            if (p.a > 0.0f) {
                                const float L = (0.2126f * p.r + 0.7152f * p.g + 0.0722f * p.b) / p.a;
                                if (L > mxL) mxL = L;
                            }
                        }
                    }
                    const size_t ti = static_cast<size_t>(ty) * cw + static_cast<size_t>(tx);
                    minCoc[ti] = mnC; maxCoc[ti] = mxC;
                    minZ[ti] = mnZ; maxZ[ti] = mxZ; maxLuma[ti] = mxL;
                }
            }
        });
    }

    struct Bounds { float minC, maxC, minZ, maxZ, maxL; };

    Bounds query(float x0f, float y0f, float x1f, float y1f, int w, int h) const {
        Bounds b{std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
                 std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), 0.0f};
        const float cx0f = std::clamp(x0f, 0.0f, static_cast<float>(std::max(0, w - 1)));
        const float cx1f = std::clamp(x1f, 0.0f, static_cast<float>(std::max(0, w - 1)));
        const float cy0f = std::clamp(y0f, 0.0f, static_cast<float>(std::max(0, h - 1)));
        const float cy1f = std::clamp(y1f, 0.0f, static_cast<float>(std::max(0, h - 1)));
        const int tx0 = std::min(cw - 1, std::max(0, static_cast<int>(cx0f) / kTile));
        const int tx1 = std::min(cw - 1, std::max(0, static_cast<int>(cx1f) / kTile));
        const int ty0 = std::min(ch - 1, std::max(0, static_cast<int>(cy0f) / kTile));
        const int ty1 = std::min(ch - 1, std::max(0, static_cast<int>(cy1f) / kTile));
        for (int ty = ty0; ty <= ty1; ++ty) {
            const float* mc = minCoc.data() + static_cast<size_t>(ty) * cw;
            const float* xc = maxCoc.data() + static_cast<size_t>(ty) * cw;
            const float* mz = minZ.data() + static_cast<size_t>(ty) * cw;
            const float* xz = maxZ.data() + static_cast<size_t>(ty) * cw;
            const float* ml = maxLuma.data() + static_cast<size_t>(ty) * cw;
            for (int tx = tx0; tx <= tx1; ++tx) {
                b.minC = std::min(b.minC, mc[tx]);
                b.maxC = std::max(b.maxC, xc[tx]);
                b.minZ = std::min(b.minZ, mz[tx]);
                b.maxZ = std::max(b.maxZ, xz[tx]);
                b.maxL = std::max(b.maxL, ml[tx]);
            }
        }
        return b;
    }
};

struct VariableGatherJob {
    int w = 0;
    int h = 0;
    const PremulImage* premul = nullptr;
    const float* cocSigned = nullptr;
    const float* cocAbs = nullptr;
    const float* fgSpreadWeight = nullptr;
    const float* fgMaxRadius = nullptr;
    const float* normDepth = nullptr;
    PixelF* out = nullptr;  // prefilled with sanitizePixel(input)
    const std::vector<TapWarpInfo>* bgTaps = nullptr;
    const std::vector<TapWarpInfo>* fgTaps = nullptr;
    FrameWarpParams fp;
    bool useFgLayer = false;
    bool cocAbsIsAbsOfSigned = false;
    FieldBoundsGrid bounds;
    float offBoundX = 1.0f;   // max |offX| per unit gather radius (conservative)
    float offBoundY = 1.0f;   // max |offY| per unit gather radius (conservative)
    float maxCaScale = 1.0f;  // max CA sample scale for luma search box
};

// ---------------------------------------------------------------------------
// Scalar double reference (also scalar tail and baseline non-SIMD kernel)
// ---------------------------------------------------------------------------

struct ScalarBilerpLoc {
    int i00, i10, i01, i11;
    double fx, fy;
};

inline ScalarBilerpLoc scalarBilerpLoc(double x, double y, const FrameWarpParams& fp, int w, int h) {
    if (!std::isfinite(x)) x = 0.0;
    if (!std::isfinite(y)) y = 0.0;
    const double cx = std::clamp(x, 0.0, static_cast<double>(fp.maxX));
    const double cy = std::clamp(y, 0.0, static_cast<double>(fp.maxY));
    const int x0 = std::clamp(static_cast<int>(std::floor(cx)), 0, w - 1);
    const int y0 = std::clamp(static_cast<int>(std::floor(cy)), 0, h - 1);
    const int x1 = std::min(x0 + 1, w - 1);
    const int y1 = std::min(y0 + 1, h - 1);
    ScalarBilerpLoc L{y0 * w + x0, y0 * w + x1, y1 * w + x0, y1 * w + x1,
                      cx - static_cast<double>(x0), cy - static_cast<double>(y0)};
    return L;
}

inline double lerpD(double a, double b, double t) { return a + (b - a) * t; }

inline double bilerpScalarD(const float* f, const ScalarBilerpLoc& L) {
    const double top = lerpD(static_cast<double>(f[L.i00]), static_cast<double>(f[L.i10]), L.fx);
    const double bot = lerpD(static_cast<double>(f[L.i01]), static_cast<double>(f[L.i11]), L.fx);
    return lerpD(top, bot, L.fy);
}

inline double bilerpFieldAt(const float* f, double x, double y,
                            const FrameWarpParams& fp, int w, int h, double fallback) {
    if (!std::isfinite(x) || !std::isfinite(y)) return fallback;
    const double v = bilerpScalarD(f, scalarBilerpLoc(x, y, fp, w, h));
    return std::isfinite(v) ? v : fallback;
}

inline double bilerpPlaneD(const std::vector<float>& p, const ScalarBilerpLoc& L) {
    return bilerpScalarD(p.data(), L);
}

inline PixelF bilerpPremulD(const PremulImage& pm, const ScalarBilerpLoc& L) {
    return {static_cast<float>(bilerpPlaneD(pm.r, L)),
            static_cast<float>(bilerpPlaneD(pm.g, L)),
            static_cast<float>(bilerpPlaneD(pm.b, L)),
            static_cast<float>(bilerpPlaneD(pm.a, L))};
}

struct DoubleLayerGeom {
    double rx, ry, tx, ty;
    double sr, st, radius;
    double cComaR, catInward, cSwirl, cComaT, comaWCoef, invComaStretch, catVig;
};

inline DoubleLayerGeom scalarLayerGeom(double radiusCoc, double px, double py,
                                       const FrameWarpParams& fp) {
    DoubleLayerGeom g{};
    const double dx = px - static_cast<double>(fp.cx);
    const double dy = py - static_cast<double>(fp.cy);
    const double dist = std::hypot(dx, dy);
    const double rNorm = std::clamp(dist * static_cast<double>(fp.invMaxCornerDist), 0.0, 1.0);
    const double rNorm2 = rNorm * rNorm;
    double rx = 1.0, ry = 0.0;
    if (dist > 1.0e-5) {
        rx = dx / dist;
        ry = dy / dist;
    }
    g.rx = rx;
    g.ry = ry;
    g.tx = -ry;
    g.ty = rx;

    const double swirlField = static_cast<double>(fp.swirlEff) * rNorm2;
    double areaStretch = 1.0 + 0.70 * std::fabs(swirlField);
    if (fp.hasAstig) {
        areaStretch *= std::exp(static_cast<double>(fp.astigExpScale) * rNorm2);
    }
    areaStretch = std::clamp(areaStretch, 0.25, 3.5);
    const double comaStretch = 1.0 + 0.30 * std::fabs(static_cast<double>(fp.comaEff)) * rNorm;
    double sr = comaStretch / areaStretch;
    const double vignette = static_cast<double>(fp.catEyeEff) * rNorm2;
    sr *= (1.0 - 0.35 * vignette);
    g.sr = std::clamp(sr, 0.1, 5.0);
    g.st = std::clamp(areaStretch, 0.1, 5.0);
    g.radius = radiusCoc;
    g.cComaR = 0.55 * static_cast<double>(fp.comaEff) * rNorm * radiusCoc;
    g.cComaT = 0.18 * static_cast<double>(fp.comaEff) * rNorm * radiusCoc;
    g.comaWCoef = 0.60 * static_cast<double>(fp.comaEff) * rNorm;
    g.invComaStretch = 1.0 / comaStretch;
    g.cSwirl = 0.45 * swirlField * radiusCoc;
    g.catInward = 0.30 * vignette * radiusCoc;
    g.catVig = vignette;
    return g;
}

inline void scalarTapOffset(const DoubleLayerGeom& g, const TapWarpInfo& t,
                            double& offX, double& offY, double& wm) {
    const double apRproj = t.ux * g.rx + t.uy * g.ry;
    const double apTproj = t.ux * g.tx + t.uy * g.ty;
    const double shiftR = g.cComaR * t.pupilFlare - g.catInward;
    const double shiftT = g.cSwirl * t.twistGain + g.cComaT * (t.apRadius * apTproj);
    const double offR = (apRproj * g.sr) * g.radius + shiftR;
    const double offT = (apTproj * g.st) * g.radius + shiftT;
    offX = g.rx * offR + g.tx * offT;
    offY = g.ry * offR + g.ty * offT;
    const double wComa = std::max(0.05, 1.0 + g.comaWCoef * apRproj) * g.invComaStretch;
    const double outerT = std::clamp((apRproj + 0.20) / 1.20, 0.0, 1.0);
    const double smoothOuter = outerT * outerT * (3.0 - 2.0 * outerT);
    const double wCat = 1.0 - 0.95 * g.catVig * smoothOuter;
    wm = std::max(0.0, wComa * wCat);
}

inline double scalarBoost(const PixelF& premulG, const FrameWarpParams& fp) {
    if (!fp.hasBoost) return 1.0;
    const double a = static_cast<double>(std::clamp(finiteOr(premulG.a, 0.0f), 0.0f, 1.0f));
    if (!(a > 0.0)) return 1.0;
    const double sr = detail::sanitizeChannel(static_cast<float>(premulG.r / premulG.a));
    const double sg = detail::sanitizeChannel(static_cast<float>(premulG.g / premulG.a));
    const double sb = detail::sanitizeChannel(static_cast<float>(premulG.b / premulG.a));
    const double L = 0.2126 * sr + 0.7152 * sg + 0.0722 * sb;
    const double t = std::clamp((L - 0.4) / (1.5 - 0.4), 0.0, 1.0);
    const double knee = t * t * (3.0 - 2.0 * t);
    const double boost = 1.0 + static_cast<double>(fp.highlightGain) * knee * std::max(L, 0.25);
    return std::isfinite(boost) ? std::max(1.0, boost) : 1.0;
}

inline PixelF scalarResolveAccum(double r, double g, double b, double a, double w,
                                 const PixelF& fallback) {
    if (!(w > 1e-9)) return fallback;
    const double outA = std::clamp(a / w, 0.0, 1.0);
    if (!(a > 1e-9)) return {0.0f, 0.0f, 0.0f, static_cast<float>(outA)};
    const double invA = 1.0 / a;
    return {static_cast<float>(std::max(0.0, r * invA)),
            static_cast<float>(std::max(0.0, g * invA)),
            static_cast<float>(std::max(0.0, b * invA)),
            static_cast<float>(outA)};
}

inline PixelF scalarCompositeOver(const PixelF& fg, float coverage, const PixelF& bg) {
    const float cov = std::clamp(finiteOr(coverage, 0.0f), 0.0f, 1.0f);
    if (cov <= 1e-5f) return bg;
    if (cov >= 1.0f - 1e-5f && fg.a >= 1.0f - 1e-5f) return fg;
    const double aF = static_cast<double>(cov) * static_cast<double>(fg.a);
    const double aB = static_cast<double>(bg.a);
    const double invF = 1.0 - aF;
    const double outA = aF + aB * invF;
    if (!(outA > 1e-9)) return {0.0f, 0.0f, 0.0f, 0.0f};
    const double invOutA = 1.0 / outA;
    return {static_cast<float>((fg.r * aF + bg.r * aB * invF) * invOutA),
            static_cast<float>((fg.g * aF + bg.g * aB * invF) * invOutA),
            static_cast<float>((fg.b * aF + bg.b * aB * invF) * invOutA),
            static_cast<float>(std::clamp(outA, 0.0, 1.0))};
}

inline CaTriplet scalarCAScales(double srcSigned, const FrameWarpParams& fp) {
    if (!fp.useCA || !(std::fabs(srcSigned) > 1e-6)) {
        return {1.0f, 1.0f, 1.0f};
    }
    return (srcSigned > 0.0) ? fp.caPos : fp.caNeg;
}

inline PixelF gatherVariablePixelScalar(const VariableGatherJob& job, int x, int y,
                                        const PixelF& srcPx) {
    const int w = job.w;
    const int h = job.h;
    const PremulImage& pm = *job.premul;
    const FrameWarpParams& fp = job.fp;
    const double px = static_cast<double>(x);
    const double py = static_cast<double>(y);
    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);

    const double localSigned = job.cocSigned[idx];
    const double localAbs = std::max(0.0, static_cast<double>(job.cocAbs[idx]));
    const double localBgCoC = (localSigned >= 0.0) ? localAbs : 0.0;
    const double localFgCoC = (localSigned < 0.0) ? localAbs : 0.0;
    const double nearbyFg = job.useFgLayer
                                ? std::min(static_cast<double>(job.fgMaxRadius[idx]),
                                           static_cast<double>(fp.maxSearchRadius))
                                : 0.0;
    const double zP = static_cast<double>(job.normDepth[idx]);

    if (localAbs < 0.5 && nearbyFg < 0.5) {
        return srcPx;
    }

    PixelF fgColor{0.0f, 0.0f, 0.0f, 0.0f};
    float fgCoverage = 0.0f;
    if (job.useFgLayer && nearbyFg >= 0.5) {
        const DoubleLayerGeom g = scalarLayerGeom(nearbyFg, px, py, fp);
        double totalGeomW = 0.0, hitGeomW = 0.0;
        double accR = 0.0, accG = 0.0, accB = 0.0, accA = 0.0, accW = 0.0;
        for (const TapWarpInfo& t : *job.fgTaps) {
            double offX = 0.0, offY = 0.0, wm = 1.0;
            scalarTapOffset(g, t, offX, offY, wm);
            const double geomW = static_cast<double>(t.weight) * wm;
            totalGeomW += geomW;
            if (!(geomW > 0.0)) continue;
            const double qx = px - offX;
            const double qy = py - offY;
            const double dist = std::sqrt(offX * offX + offY * offY);

            const double srcSigned = bilerpFieldAt(job.cocSigned, qx, qy, fp, w, h, 0.0);
            if (!(srcSigned < -0.25)) continue;
            const double srcFgCoC = std::max(0.0, bilerpFieldAt(job.cocAbs, qx, qy, fp, w, h, 0.0));
            if (srcFgCoC < 0.25) continue;
            double spreadW = bilerpFieldAt(job.fgSpreadWeight, qx, qy, fp, w, h, 1.0);
            if (!(spreadW > 0.0)) continue;
            spreadW = std::clamp(spreadW, 0.0, 1.0);

            const CaTriplet ca = scalarCAScales(srcSigned, fp);
            const double edgeSoft = std::max(1.0, 0.12 * srcFgCoC);
            auto coverageAt = [&](double scale) {
                const double d = dist * scale;
                const double tt = std::clamp((srcFgCoC - d) / edgeSoft + 0.5, 0.0, 1.0);
                return tt * tt * (3.0 - 2.0 * tt) * spreadW;
            };
            const double covG = coverageAt(ca.g);
            const double covR = fp.useCA ? coverageAt(ca.r) : covG;
            const double covB = fp.useCA ? coverageAt(ca.b) : covG;
            if (!(covR > 0.0 || covG > 0.0 || covB > 0.0)) continue;

            const ScalarBilerpLoc lG = scalarBilerpLoc(px - offX * ca.g, py - offY * ca.g, fp, w, h);
            const PixelF sampleG = bilerpPremulD(pm, lG);
            const double boost = scalarBoost(sampleG, fp);
            const double baseW = geomW * boost;
            hitGeomW += geomW * covG;

            const double prR = (fp.useCA && ca.r != ca.g)
                                   ? bilerpPlaneD(pm.r, scalarBilerpLoc(px - offX * ca.r, py - offY * ca.r, fp, w, h))
                                   : static_cast<double>(sampleG.r);
            const double pbB = (fp.useCA && ca.b != ca.g)
                                   ? bilerpPlaneD(pm.b, scalarBilerpLoc(px - offX * ca.b, py - offY * ca.b, fp, w, h))
                                   : static_cast<double>(sampleG.b);
            const double aG = static_cast<double>(sampleG.a);
            const double wR = baseW * covR;
            const double wG = baseW * covG;
            const double wB = baseW * covB;
            accR += wR * prR;
            accG += wG * static_cast<double>(sampleG.g);
            accB += wB * pbB;
            accA += wG * aG;
            accW += wG;
        }
        if (totalGeomW > 1e-9 && hitGeomW > 1e-9) {
            fgCoverage = static_cast<float>(std::clamp(hitGeomW / totalGeomW, 0.0, 1.0));
            fgColor = scalarResolveAccum(accR, accG, accB, accA, accW, srcPx);
        }
    }

    if (fgCoverage >= 0.999f && fgColor.a >= 0.999f) {
        return fgColor;
    }

    const bool pixelIsForeground = localFgCoC >= 0.5;
    const bool bgInpaintBehindFg = pixelIsForeground && job.useFgLayer;
    const bool fgBlurInPlace = pixelIsForeground && !job.useFgLayer;
    double bgGatherRadius = localBgCoC;
    if (bgInpaintBehindFg) {
        bgGatherRadius = std::max(localFgCoC, nearbyFg);
    } else if (fgBlurInPlace) {
        bgGatherRadius = localFgCoC;
    }

    PixelF bgColor = srcPx;
    if (bgGatherRadius >= 0.5) {
        const std::vector<TapWarpInfo>& tapSet = fgBlurInPlace ? *job.fgTaps : *job.bgTaps;
        const DoubleLayerGeom g = scalarLayerGeom(bgGatherRadius, px, py, fp);
        double accR = 0.0, accG = 0.0, accB = 0.0, accA = 0.0, accW = 0.0;
        for (const TapWarpInfo& t : tapSet) {
            double offX = 0.0, offY = 0.0, wm = 1.0;
            scalarTapOffset(g, t, offX, offY, wm);
            const double geomW = static_cast<double>(t.weight) * wm;
            if (!(geomW > 0.0)) continue;

            const double qx = px - offX;
            const double qy = py - offY;
            const double dist = std::sqrt(offX * offX + offY * offY);
            const bool isCenterTap = dist < 1e-4;

            const double srcSigned = bilerpFieldAt(job.cocSigned, qx, qy, fp, w, h, 0.0);
            const double srcAbs = std::max(0.0, bilerpFieldAt(job.cocAbs, qx, qy, fp, w, h, 0.0));
            const double srcFgCoCQ = (srcSigned < 0.0) ? srcAbs : 0.0;

            double occW = 1.0;
            if (bgInpaintBehindFg) {
                if (srcFgCoCQ >= 0.5) occW = 0.0;
            } else if (fgBlurInPlace) {
                if (srcFgCoCQ < 0.25 && !isCenterTap) occW = 0.0;
            } else if (!isCenterTap) {
                const double zQ = bilerpFieldAt(job.normDepth, qx, qy, fp, w, h, zP);
                const double dz = zQ - zP;
                const double absDz = std::fabs(dz);
                if (absDz > 0.02) {
                    const double zMid = bilerpFieldAt(job.normDepth, px - 0.5 * offX, py - 0.5 * offY,
                                                     fp, w, h, 0.5 * (zP + zQ));
                    const double cliff = std::fabs(zMid - 0.5 * (zP + zQ));
                    const bool isCliff = (cliff > 0.06) || (absDz > 0.05 + 0.04 * dist);
                    if (isCliff) {
                        if (dz < 0.0) {
                            occW = 0.0;
                        } else {
                            const double st = std::clamp((localBgCoC - 0.5) / 2.0, 0.0, 1.0);
                            occW = st * st * (3.0 - 2.0 * st);
                        }
                    }
                }
            }
            if (!(occW > 0.0)) continue;

            const double srcBgCoCQ = (srcSigned > 0.0) ? srcAbs : 0.0;
            const double acceptRadius = (bgInpaintBehindFg || fgBlurInPlace)
                                            ? bgGatherRadius
                                            : std::max(localBgCoC, srcBgCoCQ);
            const double edgeSoft = std::max(1.0, 0.10 * acceptRadius);
            const double covT = std::clamp((acceptRadius - dist) / edgeSoft + 0.5, 0.0, 1.0);
            const double cov = covT * covT * (3.0 - 2.0 * covT);
            if (!(cov > 0.0)) continue;

            const CaTriplet ca = scalarCAScales(srcSigned, fp);
            const ScalarBilerpLoc lG = scalarBilerpLoc(px - offX * ca.g, py - offY * ca.g, fp, w, h);
            const PixelF sampleG = bilerpPremulD(pm, lG);
            const double boost = scalarBoost(sampleG, fp);
            const double wTap = geomW * occW * cov * boost;
            const double prR = (fp.useCA && ca.r != ca.g)
                                   ? bilerpPlaneD(pm.r, scalarBilerpLoc(px - offX * ca.r, py - offY * ca.r, fp, w, h))
                                   : static_cast<double>(sampleG.r);
            const double pbB = (fp.useCA && ca.b != ca.g)
                                   ? bilerpPlaneD(pm.b, scalarBilerpLoc(px - offX * ca.b, py - offY * ca.b, fp, w, h))
                                   : static_cast<double>(sampleG.b);
            accR += wTap * prR;
            accG += wTap * static_cast<double>(sampleG.g);
            accB += wTap * pbB;
            accA += wTap * static_cast<double>(sampleG.a);
            accW += wTap;
        }

        if (bgInpaintBehindFg && !(accW > 1e-9) && fgCoverage > 0.0f) {
            return fgColor;
        }
        bgColor = scalarResolveAccum(accR, accG, accB, accA, accW, srcPx);
    }

    return (fgCoverage > 0.0f) ? scalarCompositeOver(fgColor, fgCoverage, bgColor) : bgColor;
}

inline void runScalarVariableGather(const VariableGatherJob& job, int numThreads) {
    const int w = job.w;
    const int h = job.h;
    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
                job.out[i] = gatherVariablePixelScalar(job, x, y, job.out[i]);
            }
        }
    });
}

// ---------------------------------------------------------------------------
// SIMD abstraction: NEON float4 (arm64) and AVX2 float8 (isolated x86_64 kernel)
// ---------------------------------------------------------------------------

#if KIRIS_HAVE_NEON

struct NeonOps {
    using V = float32x4_t;
    using I = int32x4_t;
    using M = uint32x4_t;
    using D = float64x2_t;
    static constexpr int VL = 4;

    KIRIS_SIMD_TARGET static V set1(float x) { return vdupq_n_f32(x); }
    KIRIS_SIMD_TARGET static I set1i(int x) { return vdupq_n_s32(x); }
    KIRIS_SIMD_TARGET static V zero() { return vdupq_n_f32(0.0f); }
    KIRIS_SIMD_TARGET static V one() { return vdupq_n_f32(1.0f); }
    KIRIS_SIMD_TARGET static M allMask() { return vdupq_n_u32(0xffffffffu); }

    KIRIS_SIMD_TARGET static V load(const float* p) { return vld1q_f32(p); }
    KIRIS_SIMD_TARGET static void store(float* p, V v) { vst1q_f32(p, v); }
    KIRIS_SIMD_TARGET static M loadMask(const uint32_t* p) { return vld1q_u32(p); }

    KIRIS_SIMD_TARGET static V add(V a, V b) { return vaddq_f32(a, b); }
    KIRIS_SIMD_TARGET static V sub(V a, V b) { return vsubq_f32(a, b); }
    KIRIS_SIMD_TARGET static V mul(V a, V b) { return vmulq_f32(a, b); }
    KIRIS_SIMD_TARGET static V div(V a, V b) { return vdivq_f32(a, b); }
    KIRIS_SIMD_TARGET static V sqrt(V a) { return vsqrtq_f32(a); }
    KIRIS_SIMD_TARGET static V abs(V a) { return vabsq_f32(a); }
    KIRIS_SIMD_TARGET static V min(V a, V b) { return vminq_f32(a, b); }
    KIRIS_SIMD_TARGET static V max(V a, V b) { return vmaxq_f32(a, b); }
    KIRIS_SIMD_TARGET static V clamp(V v, V lo, V hi) { return vminq_f32(vmaxq_f32(v, lo), hi); }

    KIRIS_SIMD_TARGET static I iadd(I a, I b) { return vaddq_s32(a, b); }
    KIRIS_SIMD_TARGET static I imul(I a, I b) { return vmulq_s32(a, b); }
    KIRIS_SIMD_TARGET static I imin(I a, I b) { return vminq_s32(a, b); }
    KIRIS_SIMD_TARGET static I imax(I a, I b) { return vmaxq_s32(a, b); }
    KIRIS_SIMD_TARGET static I toInt(V v) { return vcvtq_s32_f32(v); }
    KIRIS_SIMD_TARGET static V toFloat(I v) { return vcvtq_f32_s32(v); }

    KIRIS_SIMD_TARGET static V gatherF(const float* p, I idx) {
        V v = vdupq_n_f32(p[vgetq_lane_s32(idx, 0)]);
        v = vld1q_lane_f32(p + vgetq_lane_s32(idx, 1), v, 1);
        v = vld1q_lane_f32(p + vgetq_lane_s32(idx, 2), v, 2);
        v = vld1q_lane_f32(p + vgetq_lane_s32(idx, 3), v, 3);
        return v;
    }

    // Gather 4 interleaved RGBA texels (float4 each) and transpose to planar lanes.
    KIRIS_SIMD_TARGET static void loadFloat4Lanes(const float* rgba, I idx,
                                              V& r, V& g, V& b, V& a) {
        static_assert(sizeof(PixelF) == 4 * sizeof(float), "PixelF must be packed RGBA");
        alignas(16) int32_t bo[4];
        vst1q_s32(bo, vshlq_n_s32(idx, 4));
        const char* base = reinterpret_cast<const char*>(rgba);
        const float32x4_t t0 = vld1q_f32(reinterpret_cast<const float*>(base + bo[0]));
        const float32x4_t t1 = vld1q_f32(reinterpret_cast<const float*>(base + bo[1]));
        const float32x4_t t2 = vld1q_f32(reinterpret_cast<const float*>(base + bo[2]));
        const float32x4_t t3 = vld1q_f32(reinterpret_cast<const float*>(base + bo[3]));
        const float32x4_t s0 = vtrn1q_f32(t0, t1);  // [r0 r1 b0 b1]
        const float32x4_t s1 = vtrn2q_f32(t0, t1);  // [g0 g1 a0 a1]
        const float32x4_t s2 = vtrn1q_f32(t2, t3);  // [r2 r3 b2 b3]
        const float32x4_t s3 = vtrn2q_f32(t2, t3);  // [g2 g3 a2 a3]
        r = vreinterpretq_f32_f64(vtrn1q_f64(vreinterpretq_f64_f32(s0), vreinterpretq_f64_f32(s2)));
        b = vreinterpretq_f32_f64(vtrn2q_f64(vreinterpretq_f64_f32(s0), vreinterpretq_f64_f32(s2)));
        g = vreinterpretq_f32_f64(vtrn1q_f64(vreinterpretq_f64_f32(s1), vreinterpretq_f64_f32(s3)));
        a = vreinterpretq_f32_f64(vtrn2q_f64(vreinterpretq_f64_f32(s1), vreinterpretq_f64_f32(s3)));
    }

    KIRIS_SIMD_TARGET static M gt(V a, V b) { return vcgtq_f32(a, b); }
    KIRIS_SIMD_TARGET static M ge(V a, V b) { return vcgeq_f32(a, b); }
    KIRIS_SIMD_TARGET static M lt(V a, V b) { return vcltq_f32(a, b); }
    KIRIS_SIMD_TARGET static M eq(V a, V b) { return vceqq_f32(a, b); }
    KIRIS_SIMD_TARGET static M mand(M a, M b) { return vandq_u32(a, b); }
    KIRIS_SIMD_TARGET static M mor(M a, M b) { return vorrq_u32(a, b); }
    KIRIS_SIMD_TARGET static M mnot(M a) { return vmvnq_u32(a); }
    KIRIS_SIMD_TARGET static V select(M m, V a, V b) { return vbslq_f32(m, a, b); }
    KIRIS_SIMD_TARGET static bool any(M m) { return vmaxvq_u32(m) != 0u; }

    KIRIS_SIMD_TARGET static D dzero() { return vdupq_n_f64(0.0); }
    KIRIS_SIMD_TARGET static D dadd(D a, D b) { return vaddq_f64(a, b); }
    KIRIS_SIMD_TARGET static D dmul(D a, D b) { return vmulq_f64(a, b); }
    KIRIS_SIMD_TARGET static D dlo(V v) { return vcvt_f64_f32(vget_low_f32(v)); }
    KIRIS_SIMD_TARGET static D dhi(V v) { return vcvt_f64_f32(vget_high_f32(v)); }
    KIRIS_SIMD_TARGET static void storeD(double* p, D v) { vst1q_f64(p, v); }
};

#endif  // KIRIS_HAVE_NEON

#if defined(__x86_64__) || defined(_M_X64)

struct Avx2Ops {
    using V = __m256;
    using I = __m256i;
    using M = __m256;
    using D = __m256d;
    static constexpr int VL = 8;

    KIRIS_SIMD_TARGET static V set1(float x) { return _mm256_set1_ps(x); }
    KIRIS_SIMD_TARGET static I set1i(int x) { return _mm256_set1_epi32(x); }
    KIRIS_SIMD_TARGET static V zero() { return _mm256_setzero_ps(); }
    KIRIS_SIMD_TARGET static V one() { return _mm256_set1_ps(1.0f); }
    KIRIS_SIMD_TARGET static M allMask() { return _mm256_castsi256_ps(_mm256_set1_epi32(-1)); }

    KIRIS_SIMD_TARGET static V load(const float* p) { return _mm256_loadu_ps(p); }
    KIRIS_SIMD_TARGET static void store(float* p, V v) { _mm256_storeu_ps(p, v); }
    KIRIS_SIMD_TARGET static M loadMask(const uint32_t* p) {
        return _mm256_castsi256_ps(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p)));
    }

    KIRIS_SIMD_TARGET static V add(V a, V b) { return _mm256_add_ps(a, b); }
    KIRIS_SIMD_TARGET static V sub(V a, V b) { return _mm256_sub_ps(a, b); }
    KIRIS_SIMD_TARGET static V mul(V a, V b) { return _mm256_mul_ps(a, b); }
    KIRIS_SIMD_TARGET static V div(V a, V b) { return _mm256_div_ps(a, b); }
    KIRIS_SIMD_TARGET static V sqrt(V a) { return _mm256_sqrt_ps(a); }
    KIRIS_SIMD_TARGET static V abs(V a) { return _mm256_andnot_ps(_mm256_set1_ps(-0.0f), a); }
    KIRIS_SIMD_TARGET static V min(V a, V b) { return _mm256_min_ps(a, b); }
    KIRIS_SIMD_TARGET static V max(V a, V b) { return _mm256_max_ps(a, b); }
    KIRIS_SIMD_TARGET static V clamp(V v, V lo, V hi) { return _mm256_min_ps(_mm256_max_ps(v, lo), hi); }

    KIRIS_SIMD_TARGET static I iadd(I a, I b) { return _mm256_add_epi32(a, b); }
    KIRIS_SIMD_TARGET static I imul(I a, I b) { return _mm256_mullo_epi32(a, b); }
    KIRIS_SIMD_TARGET static I imin(I a, I b) { return _mm256_min_epi32(a, b); }
    KIRIS_SIMD_TARGET static I imax(I a, I b) { return _mm256_max_epi32(a, b); }
    KIRIS_SIMD_TARGET static I toInt(V v) { return _mm256_cvttps_epi32(v); }
    KIRIS_SIMD_TARGET static V toFloat(I v) { return _mm256_cvtepi32_ps(v); }

    KIRIS_SIMD_TARGET static V gatherF(const float* p, I idx) { return _mm256_i32gather_ps(p, idx, 4); }

    KIRIS_SIMD_TARGET static M gt(V a, V b) { return _mm256_cmp_ps(a, b, _CMP_GT_OQ); }
    KIRIS_SIMD_TARGET static M ge(V a, V b) { return _mm256_cmp_ps(a, b, _CMP_GE_OQ); }
    KIRIS_SIMD_TARGET static M lt(V a, V b) { return _mm256_cmp_ps(a, b, _CMP_LT_OQ); }
    KIRIS_SIMD_TARGET static M eq(V a, V b) { return _mm256_cmp_ps(a, b, _CMP_EQ_OQ); }
    KIRIS_SIMD_TARGET static M mand(M a, M b) { return _mm256_and_ps(a, b); }
    KIRIS_SIMD_TARGET static M mor(M a, M b) { return _mm256_or_ps(a, b); }
    KIRIS_SIMD_TARGET static M mnot(M a) {
        return _mm256_xor_ps(a, _mm256_castsi256_ps(_mm256_set1_epi32(-1)));
    }
    KIRIS_SIMD_TARGET static V select(M m, V a, V b) { return _mm256_blendv_ps(b, a, m); }
    KIRIS_SIMD_TARGET static bool any(M m) { return _mm256_movemask_ps(m) != 0; }

    KIRIS_SIMD_TARGET static D dzero() { return _mm256_setzero_pd(); }
    KIRIS_SIMD_TARGET static D dadd(D a, D b) { return _mm256_add_pd(a, b); }
    KIRIS_SIMD_TARGET static D dmul(D a, D b) { return _mm256_mul_pd(a, b); }
    KIRIS_SIMD_TARGET static D dlo(V v) { return _mm256_cvtps_pd(_mm256_castps256_ps128(v)); }
    KIRIS_SIMD_TARGET static D dhi(V v) { return _mm256_cvtps_pd(_mm256_extractf128_ps(v, 1)); }
    KIRIS_SIMD_TARGET static void storeD(double* p, D v) { _mm256_storeu_pd(p, v); }
};

#endif  // x86_64

// Float32 SIMD accumulators: fixed tap order per lane keeps 1/4/8/auto thread
// counts bit-identical and avoids costly per-tap FP64 conversions. If hostile HDR
// inputs overflow any lane's accumulator, that lane falls back to the exact double
// scalar reference pixel routine at resolve time.
template <typename Ops>
struct AccumVec {
    typename Ops::V r, g, b, a, w;

    KIRIS_SIMD_TARGET AccumVec()
        : r(Ops::zero()), g(Ops::zero()), b(Ops::zero()), a(Ops::zero()), w(Ops::zero()) {}

    KIRIS_SIMD_TARGET static void accOne(typename Ops::V& dst, typename Ops::V wt,
                                         typename Ops::V c) {
        dst = Ops::add(dst, Ops::mul(wt, c));
    }
};

// Vectorized span/tap helpers (KIRIS_SIMD_TARGET matches Ops method targets).
template <typename Ops>
struct BilerpLocVec {
    typename Ops::I i00, i10, i01, i11;
    typename Ops::V fx, fy;
};

template <typename Ops>
KIRIS_SIMD_TARGET BilerpLocVec<Ops> makeBilerpLocVec(typename Ops::V x, typename Ops::V y,
                                                    int w, int h) {
    using V = typename Ops::V;
    using I = typename Ops::I;
    const V maxX = Ops::set1(static_cast<float>(w - 1));
    const V maxY = Ops::set1(static_cast<float>(h - 1));
    const V cx = Ops::clamp(x, Ops::zero(), maxX);
    const V cy = Ops::clamp(y, Ops::zero(), maxY);
    I ix0 = Ops::imax(Ops::imin(Ops::toInt(cx), Ops::set1i(w - 1)), Ops::set1i(0));
    I iy0 = Ops::imax(Ops::imin(Ops::toInt(cy), Ops::set1i(h - 1)), Ops::set1i(0));
    const I one = Ops::set1i(1);
    const I ix1 = Ops::imin(Ops::iadd(ix0, one), Ops::set1i(w - 1));
    const I iy1 = Ops::imin(Ops::iadd(iy0, one), Ops::set1i(h - 1));
    const I row0 = Ops::imul(iy0, Ops::set1i(w));
    const I row1 = Ops::imul(iy1, Ops::set1i(w));
    BilerpLocVec<Ops> L;
    L.i00 = Ops::iadd(row0, ix0);
    L.i10 = Ops::iadd(row0, ix1);
    L.i01 = Ops::iadd(row1, ix0);
    L.i11 = Ops::iadd(row1, ix1);
    L.fx = Ops::sub(cx, Ops::toFloat(ix0));
    L.fy = Ops::sub(cy, Ops::toFloat(iy0));
    return L;
}

template <typename Ops>
KIRIS_SIMD_TARGET typename Ops::V bilerpPlaneVec(const float* p, const BilerpLocVec<Ops>& L) {
    using V = typename Ops::V;
    const V c00 = Ops::gatherF(p, L.i00);
    const V c10 = Ops::gatherF(p, L.i10);
    const V c01 = Ops::gatherF(p, L.i01);
    const V c11 = Ops::gatherF(p, L.i11);
    const V top = Ops::add(c00, Ops::mul(Ops::sub(c10, c00), L.fx));
    const V bot = Ops::add(c01, Ops::mul(Ops::sub(c11, c01), L.fx));
    return Ops::add(top, Ops::mul(Ops::sub(bot, top), L.fy));
}

template <typename Ops>
struct Sample4Vec {
    typename Ops::V r, g, b, a;
};

template <typename Ops>
KIRIS_SIMD_TARGET Sample4Vec<Ops> bilerpPremulVec(const PremulImage& pm, const BilerpLocVec<Ops>& L) {
    Sample4Vec<Ops> s;
    s.r = bilerpPlaneVec<Ops>(pm.r.data(), L);
    s.g = bilerpPlaneVec<Ops>(pm.g.data(), L);
    s.b = bilerpPlaneVec<Ops>(pm.b.data(), L);
    s.a = bilerpPlaneVec<Ops>(pm.a.data(), L);
    return s;
}

#if KIRIS_HAVE_NEON
template <>
KIRIS_SIMD_TARGET inline Sample4Vec<NeonOps> bilerpPremulVec<NeonOps>(const PremulImage& pm,
                                                               const BilerpLocVec<NeonOps>& L) {
    using Ops = NeonOps;
    const float* rgba = reinterpret_cast<const float*>(pm.rgba.data());
    Ops::V r00, g00, b00, a00, r10, g10, b10, a10, r01, g01, b01, a01, r11, g11, b11, a11;
    Ops::loadFloat4Lanes(rgba, L.i00, r00, g00, b00, a00);
    Ops::loadFloat4Lanes(rgba, L.i10, r10, g10, b10, a10);
    const Ops::V tr = Ops::add(r00, Ops::mul(Ops::sub(r10, r00), L.fx));
    const Ops::V tg = Ops::add(g00, Ops::mul(Ops::sub(g10, g00), L.fx));
    const Ops::V tb = Ops::add(b00, Ops::mul(Ops::sub(b10, b00), L.fx));
    const Ops::V ta = Ops::add(a00, Ops::mul(Ops::sub(a10, a00), L.fx));
    Ops::loadFloat4Lanes(rgba, L.i01, r01, g01, b01, a01);
    Ops::loadFloat4Lanes(rgba, L.i11, r11, g11, b11, a11);
    const Ops::V br = Ops::add(r01, Ops::mul(Ops::sub(r11, r01), L.fx));
    const Ops::V bg = Ops::add(g01, Ops::mul(Ops::sub(g11, g01), L.fx));
    const Ops::V bb = Ops::add(b01, Ops::mul(Ops::sub(b11, b01), L.fx));
    const Ops::V ba = Ops::add(a01, Ops::mul(Ops::sub(a11, a01), L.fx));
    Sample4Vec<Ops> s;
    s.r = Ops::add(tr, Ops::mul(Ops::sub(br, tr), L.fy));
    s.g = Ops::add(tg, Ops::mul(Ops::sub(bg, tg), L.fy));
    s.b = Ops::add(tb, Ops::mul(Ops::sub(bb, tb), L.fy));
    s.a = Ops::add(ta, Ops::mul(Ops::sub(ba, ta), L.fy));
    return s;
}
#endif  // KIRIS_HAVE_NEON

template <typename Ops>
struct LayerGeomVec {
    typename Ops::V rx, ry, tx, ty;
    typename Ops::V sr, st, radius;
    typename Ops::V cComaR, catInward, cSwirl, cComaT, comaWCoef, invComaStretch, catVig;
};

template <typename Ops>
KIRIS_SIMD_TARGET LayerGeomVec<Ops> computeLayerGeomVec(typename Ops::V radiusCoc,
                                                       typename Ops::V pxVec, typename Ops::V pyVec,
                                                       const FrameWarpParams& fp) {
    using V = typename Ops::V;
    LayerGeomVec<Ops> g{};
    if (fp.neutralGeom) {
        g.radius = radiusCoc;
        return g;
    }
    const V dx = Ops::sub(pxVec, Ops::set1(fp.cx));
    const V dy = Ops::sub(pyVec, Ops::set1(fp.cy));
    const V dist = Ops::sqrt(Ops::add(Ops::mul(dx, dx), Ops::mul(dy, dy)));
    const V rNorm = Ops::clamp(Ops::mul(dist, Ops::set1(fp.invMaxCornerDist)), Ops::zero(), Ops::one());
    const V rNorm2 = Ops::mul(rNorm, rNorm);

    const V safeDist = Ops::max(dist, Ops::set1(1.0e-5f));
    const typename Ops::M onAxis = Ops::gt(dist, Ops::set1(1.0e-5f));
    const V rx = Ops::select(onAxis, Ops::div(dx, safeDist), Ops::one());
    const V ry = Ops::select(onAxis, Ops::div(dy, safeDist), Ops::zero());
    g.rx = rx;
    g.ry = ry;
    g.tx = Ops::sub(Ops::zero(), ry);
    g.ty = rx;

    const V swirlField = Ops::mul(Ops::set1(fp.swirlEff), rNorm2);
    V areaStretch = Ops::add(Ops::one(), Ops::mul(Ops::set1(0.70f), Ops::abs(swirlField)));
    if (fp.hasAstig) {
        alignas(64) float r2buf[Ops::VL];
        alignas(64) float expbuf[Ops::VL];
        Ops::store(r2buf, rNorm2);
        for (int i = 0; i < Ops::VL; ++i) {
            expbuf[i] = std::exp(fp.astigExpScale * r2buf[i]);
        }
        areaStretch = Ops::mul(areaStretch, Ops::load(expbuf));
    }
    areaStretch = Ops::clamp(areaStretch, Ops::set1(0.25f), Ops::set1(3.5f));
    const V comaAbs = Ops::abs(Ops::set1(fp.comaEff));
    const V comaStretch = Ops::add(Ops::one(),
        Ops::mul(Ops::mul(Ops::set1(0.30f), comaAbs), rNorm));
    const V vignette = Ops::mul(Ops::set1(fp.catEyeEff), rNorm2);
    V sr = Ops::div(comaStretch, areaStretch);
    sr = Ops::mul(sr, Ops::sub(Ops::one(), Ops::mul(Ops::set1(0.35f), vignette)));

    g.sr = Ops::clamp(sr, Ops::set1(0.1f), Ops::set1(5.0f));
    g.st = Ops::clamp(areaStretch, Ops::set1(0.1f), Ops::set1(5.0f));
    g.radius = radiusCoc;
    const V rNormCoc = Ops::mul(rNorm, radiusCoc);
    g.cComaR = Ops::mul(Ops::set1(0.55f * fp.comaEff), rNormCoc);
    g.cComaT = Ops::mul(Ops::set1(0.18f * fp.comaEff), rNormCoc);
    g.comaWCoef = Ops::mul(Ops::set1(0.60f * fp.comaEff), rNorm);
    g.invComaStretch = Ops::div(Ops::one(), comaStretch);
    g.cSwirl = Ops::mul(Ops::set1(0.45f), Ops::mul(swirlField, radiusCoc));
    g.catInward = Ops::mul(Ops::mul(Ops::set1(0.30f), vignette), radiusCoc);
    g.catVig = vignette;
    return g;
}

template <typename Ops, bool kNeutralGeom>
KIRIS_SIMD_TARGET void computeTapGeomVec(const LayerGeomVec<Ops>& g, const TapWarpInfo& t,
                                        typename Ops::V& offX, typename Ops::V& offY,
                                        typename Ops::V& geomW, typename Ops::V& dist) {
    using V = typename Ops::V;
    if constexpr (kNeutralGeom) {
        offX = Ops::mul(g.radius, Ops::set1(t.ux));
        offY = Ops::mul(g.radius, Ops::set1(t.uy));
        geomW = Ops::set1(t.weight);
        dist = Ops::mul(g.radius, Ops::set1(t.radiusNorm));
        return;
    }
    const V ux = Ops::set1(t.ux);
    const V uy = Ops::set1(t.uy);
    const V apRproj = Ops::add(Ops::mul(ux, g.rx), Ops::mul(uy, g.ry));
    const V apTproj = Ops::add(Ops::mul(ux, g.tx), Ops::mul(uy, g.ty));
    const V shiftR = Ops::sub(Ops::mul(g.cComaR, Ops::set1(t.pupilFlare)), g.catInward);
    const V shiftT = Ops::add(Ops::mul(g.cSwirl, Ops::set1(t.twistGain)),
                              Ops::mul(g.cComaT, Ops::mul(Ops::set1(t.apRadius), apTproj)));
    const V offR = Ops::add(Ops::mul(Ops::mul(apRproj, g.sr), g.radius), shiftR);
    const V offT = Ops::add(Ops::mul(Ops::mul(apTproj, g.st), g.radius), shiftT);
    offX = Ops::add(Ops::mul(g.rx, offR), Ops::mul(g.tx, offT));
    offY = Ops::add(Ops::mul(g.ry, offR), Ops::mul(g.ty, offT));

    const V wComa = Ops::mul(
        Ops::max(Ops::set1(0.05f), Ops::add(Ops::one(), Ops::mul(g.comaWCoef, apRproj))),
        g.invComaStretch);
    dist = Ops::sqrt(Ops::add(Ops::mul(offX, offX), Ops::mul(offY, offY)));
    const V outerT = Ops::clamp(Ops::mul(Ops::add(apRproj, Ops::set1(0.20f)), Ops::set1(1.0f / 1.20f)),
                                Ops::zero(), Ops::one());
    const V smoothOuter = Ops::mul(Ops::mul(outerT, outerT),
                                   Ops::sub(Ops::set1(3.0f), Ops::mul(Ops::set1(2.0f), outerT)));
    const V wCat = Ops::sub(Ops::one(), Ops::mul(Ops::mul(Ops::set1(0.95f), g.catVig), smoothOuter));
    const V wm = Ops::max(Ops::zero(), Ops::mul(wComa, wCat));
    geomW = Ops::mul(Ops::set1(t.weight), wm);
}

template <typename Ops>
KIRIS_SIMD_TARGET void computeCAVec(typename Ops::V srcSigned, const FrameWarpParams& fp,
                                    typename Ops::V& caR, typename Ops::V& caG, typename Ops::V& caB) {
    if (!fp.useCA) {
        caR = caG = caB = Ops::one();
        return;
    }
    using V = typename Ops::V;
    const V one = Ops::one();
    const typename Ops::M nonNeutral = Ops::gt(Ops::abs(srcSigned), Ops::set1(1e-6f));
    const typename Ops::M pos = Ops::gt(srcSigned, Ops::zero());
    caR = Ops::select(nonNeutral, Ops::select(pos, Ops::set1(fp.caPos.r), Ops::set1(fp.caNeg.r)), one);
    caG = Ops::select(nonNeutral, Ops::select(pos, Ops::set1(fp.caPos.g), Ops::set1(fp.caNeg.g)), one);
    caB = Ops::select(nonNeutral, Ops::select(pos, Ops::set1(fp.caPos.b), Ops::set1(fp.caNeg.b)), one);
}

template <typename Ops>
KIRIS_SIMD_TARGET typename Ops::V highlightBoostVec(const Sample4Vec<Ops>& sg,
                                                   const FrameWarpParams& fp) {
    using V = typename Ops::V;
    if (!fp.hasBoost) return Ops::one();
    const typename Ops::M aPosM = Ops::gt(sg.a, Ops::zero());
    const V aSafe = Ops::max(sg.a, Ops::set1(1e-30f));
    V lPre = Ops::add(Ops::mul(Ops::set1(0.2126f), sg.r), Ops::mul(Ops::set1(0.7152f), sg.g));
    lPre = Ops::add(lPre, Ops::mul(Ops::set1(0.0722f), sg.b));
    const V L = Ops::select(aPosM, Ops::min(Ops::div(lPre, aSafe), Ops::set1(1.0e30f)), Ops::zero());
    const V t = Ops::clamp(Ops::mul(Ops::sub(L, Ops::set1(0.4f)), Ops::set1(1.0f / 1.1f)),
                           Ops::zero(), Ops::one());
    const V knee = Ops::mul(Ops::mul(t, t), Ops::sub(Ops::set1(3.0f), Ops::mul(Ops::set1(2.0f), t)));
    const V boost = Ops::add(Ops::one(),
        Ops::mul(Ops::mul(Ops::set1(fp.highlightGain), knee),
                 Ops::max(L, Ops::set1(0.25f))));
    return Ops::max(Ops::one(), boost);
}

template <typename Ops>
KIRIS_SIMD_TARGET typename Ops::V fgCoverageAtVec(typename Ops::V scale, typename Ops::V dist,
                                                 typename Ops::V srcFgCoC, typename Ops::V edgeSoft,
                                                 typename Ops::V spreadW) {
    using V = typename Ops::V;
    const V d = Ops::mul(dist, scale);
    const V tt = Ops::clamp(Ops::add(Ops::div(Ops::sub(srcFgCoC, d), edgeSoft), Ops::set1(0.5f)),
                            Ops::zero(), Ops::one());
    return Ops::mul(Ops::mul(Ops::mul(tt, tt), Ops::sub(Ops::set1(3.0f), Ops::mul(Ops::set1(2.0f), tt))), spreadW);
}

template <typename Ops, bool kNeutralGeom>
KIRIS_SIMD_TARGET void runFgTapsVec(const VariableGatherJob& job, const LayerGeomVec<Ops>& fgGeom,
                                   typename Ops::V needFgOn, typename Ops::M needFgMask,
                                   typename Ops::V pxVec, typename Ops::V pyVec,
                                   bool doBoost,
                                   AccumVec<Ops>& acc,
                                   typename Ops::V& fgTotalGeomW, typename Ops::V& fgHitGeomW) {
    using V = typename Ops::V;
    using M = typename Ops::M;
    const int w = job.w;
    const int h = job.h;
    const PremulImage& pm = *job.premul;
    const bool useCA = job.fp.useCA;

    for (const TapWarpInfo& t : *job.fgTaps) {
        V offX, offY, geomW, dist;
        computeTapGeomVec<Ops, kNeutralGeom>(fgGeom, t, offX, offY, geomW, dist);
        const M geomOnMask = Ops::mand(needFgMask, Ops::gt(geomW, Ops::zero()));
        if (!Ops::any(geomOnMask)) continue;  // exact: geomWOn is zero in every lane
        const V geomWOn = Ops::mul(geomW, needFgOn);
        fgTotalGeomW = Ops::add(fgTotalGeomW, geomWOn);

        const BilerpLocVec<Ops> lField = makeBilerpLocVec<Ops>(
            Ops::sub(pxVec, offX), Ops::sub(pyVec, offY), w, h);
        const V srcSigned = bilerpPlaneVec<Ops>(job.cocSigned, lField);
        const M fgSignMask = Ops::mand(geomOnMask, Ops::lt(srcSigned, Ops::set1(-0.25f)));
        if (!Ops::any(fgSignMask)) continue;  // no foreground source in any lane

        const V srcAbs = Ops::max(bilerpPlaneVec<Ops>(job.cocAbs, lField), Ops::zero());
        const V srcFgCoC = srcAbs;
        V spreadW = Ops::clamp(bilerpPlaneVec<Ops>(job.fgSpreadWeight, lField), Ops::zero(), Ops::one());
        const M validSrc = Ops::mand(fgSignMask, Ops::ge(srcFgCoC, Ops::set1(0.25f)));
        const M validAll = Ops::mand(validSrc, Ops::gt(spreadW, Ops::zero()));
        if (!Ops::any(validAll)) continue;

        const V edgeSoft = Ops::max(Ops::one(), Ops::mul(Ops::set1(0.12f), srcFgCoC));
        V caR, caG, caB;
        computeCAVec<Ops>(srcSigned, job.fp, caR, caG, caB);
        const V covG = Ops::select(validAll, fgCoverageAtVec<Ops>(caG, dist, srcFgCoC, edgeSoft, spreadW), Ops::zero());
        const V covR = useCA ? Ops::select(validAll, fgCoverageAtVec<Ops>(caR, dist, srcFgCoC, edgeSoft, spreadW), Ops::zero()) : covG;
        const V covB = useCA ? Ops::select(validAll, fgCoverageAtVec<Ops>(caB, dist, srcFgCoC, edgeSoft, spreadW), Ops::zero()) : covG;

        const BilerpLocVec<Ops> lG = useCA
            ? makeBilerpLocVec<Ops>(Ops::sub(pxVec, Ops::mul(offX, caG)),
                                    Ops::sub(pyVec, Ops::mul(offY, caG)), w, h)
            : lField;
        const Sample4Vec<Ops> sg = bilerpPremulVec<Ops>(pm, lG);
        const V boost = doBoost ? highlightBoostVec<Ops>(sg, job.fp) : Ops::one();
        const V baseW = Ops::mul(geomWOn, boost);

        const V wR = Ops::mul(baseW, covR);
        const V wG = Ops::mul(baseW, covG);
        const V wB = Ops::mul(baseW, covB);
        if (!Ops::any(Ops::gt(Ops::add(wR, wG), wB))) continue;  // all coverages vanish

        V prR = sg.r;
        V pbB = sg.b;
        if (useCA) {
            prR = bilerpPlaneVec<Ops>(pm.r.data(), makeBilerpLocVec<Ops>(
                Ops::sub(pxVec, Ops::mul(offX, caR)), Ops::sub(pyVec, Ops::mul(offY, caR)), w, h));
            pbB = bilerpPlaneVec<Ops>(pm.b.data(), makeBilerpLocVec<Ops>(
                Ops::sub(pxVec, Ops::mul(offX, caB)), Ops::sub(pyVec, Ops::mul(offY, caB)), w, h));
        }
        AccumVec<Ops>::accOne(acc.r, wR, prR);
        AccumVec<Ops>::accOne(acc.g, wG, sg.g);
        AccumVec<Ops>::accOne(acc.b, wB, pbB);
        AccumVec<Ops>::accOne(acc.a, wG, sg.a);
        AccumVec<Ops>::accOne(acc.w, wG, Ops::one());
        fgHitGeomW = Ops::add(fgHitGeomW, Ops::mul(geomWOn, covG));
    }
}

// Specialized per-span BG tap loop. Template flags statically remove occlusion
// branches that cannot apply to active lanes of the current tap set, eliminating
// FG CoC selects, depth mid-point gathers, and inactive-lane cliff work.
template <typename Ops, bool kNeutralGeom, bool kInpaint, bool kInPlace, bool kNormal>
KIRIS_SIMD_TARGET void runBgTapsVec(const VariableGatherJob& job, const LayerGeomVec<Ops>& bgGeom,
                                   const std::vector<TapWarpInfo>& tapSet, typename Ops::V laneOn,
                                   typename Ops::M maskInpaint, typename Ops::M maskBlurInPlace,
                                   typename Ops::M maskSpecial, typename Ops::M normalActiveMask,
                                   typename Ops::V localBgCoC,
                                   typename Ops::V localBgSmooth, typename Ops::V zP, typename Ops::V pxVec, typename Ops::V pyVec,
                                   bool cocPosRegion, bool doDepthCheck, bool doBoost,
                                   AccumVec<Ops>& acc) {
    using V = typename Ops::V;
    using M = typename Ops::M;
    const int w = job.w;
    const int h = job.h;
    const PremulImage& pm = *job.premul;
    const bool useCA = job.fp.useCA;

    for (const TapWarpInfo& t : tapSet) {
        V offX, offY, geomW, dist;
        computeTapGeomVec<Ops, kNeutralGeom>(bgGeom, t, offX, offY, geomW, dist);
        const V geomWActive = Ops::mul(geomW, laneOn);
        if (!Ops::any(Ops::gt(geomWActive, Ops::zero()))) continue;  // exact zero-weight span

        const BilerpLocVec<Ops> lField = makeBilerpLocVec<Ops>(
            Ops::sub(pxVec, offX), Ops::sub(pyVec, offY), w, h);
        const V srcSigned = bilerpPlaneVec<Ops>(job.cocSigned, lField);
        // Exact in pure non-negative CoC neighborhoods: cocAbs==c and bilerp(c)>=0.
        const V srcAbs = cocPosRegion
                             ? Ops::max(srcSigned, Ops::zero())
                             : Ops::max(bilerpPlaneVec<Ops>(job.cocAbs, lField), Ops::zero());

        V occW = Ops::one();
        if constexpr (kNormal) {
            if (doDepthCheck) {
            const V zQ = bilerpPlaneVec<Ops>(job.normDepth, lField);
            const V dz = Ops::sub(zQ, zP);
            const V absDz = Ops::abs(dz);
            const M midMask = Ops::mand(Ops::gt(absDz, Ops::set1(0.02f)), normalActiveMask);
            if (Ops::any(midMask)) {
                const V zMid = bilerpPlaneVec<Ops>(job.normDepth, makeBilerpLocVec<Ops>(
                    Ops::sub(pxVec, Ops::mul(Ops::set1(0.5f), offX)),
                    Ops::sub(pyVec, Ops::mul(Ops::set1(0.5f), offY)), w, h));
                const V zAvg = Ops::mul(Ops::add(zP, zQ), Ops::set1(0.5f));
                const V cliff = Ops::abs(Ops::sub(zMid, zAvg));
                const M isCliff = Ops::mor(
                    Ops::gt(cliff, Ops::set1(0.06f)),
                    Ops::gt(absDz, Ops::add(Ops::set1(0.05f), Ops::mul(Ops::set1(0.04f), dist))));
                const M needCliff = Ops::mand(midMask, isCliff);
                const V farOcc = Ops::select(Ops::lt(dz, Ops::zero()), Ops::zero(), localBgSmooth);
                occW = Ops::select(needCliff, farOcc, Ops::one());
            }
            }
        }
        if constexpr (kInPlace) {
            const V srcFgCoCQ = Ops::select(Ops::lt(srcSigned, Ops::zero()), srcAbs, Ops::zero());
            const M isCenter = Ops::lt(dist, Ops::set1(1e-4f));
            const M rejectInPlace = Ops::mand(
                Ops::lt(srcFgCoCQ, Ops::set1(0.25f)), Ops::mnot(isCenter));
            occW = Ops::select(maskBlurInPlace, Ops::select(rejectInPlace, Ops::zero(), Ops::one()), occW);
        }
        if constexpr (kInpaint) {
            const V srcFgCoCQ = Ops::select(Ops::lt(srcSigned, Ops::zero()), srcAbs, Ops::zero());
            const V occInpaint = Ops::select(Ops::ge(srcFgCoCQ, Ops::set1(0.5f)), Ops::zero(), Ops::one());
            occW = Ops::select(maskInpaint, occInpaint, occW);
        }

        const V srcBgCoCQ = Ops::select(Ops::gt(srcSigned, Ops::zero()), srcAbs, Ops::zero());
        const V acceptRadius = Ops::select(maskSpecial, bgGeom.radius,
                                           Ops::max(localBgCoC, srcBgCoCQ));
        const V edgeSoft = Ops::max(Ops::one(), Ops::mul(Ops::set1(0.10f), acceptRadius));
        const V covT = Ops::clamp(Ops::add(Ops::div(Ops::sub(acceptRadius, dist), edgeSoft), Ops::set1(0.5f)),
                                  Ops::zero(), Ops::one());
        const V cov = Ops::mul(Ops::mul(covT, covT), Ops::sub(Ops::set1(3.0f), Ops::mul(Ops::set1(2.0f), covT)));

        // Weight before highlight boost: all factors are non-negative, and boost >= 1.
        // If this pre-boost weight is zero in every lane, the tap adds exact zeros.
        const V wPre = Ops::mul(geomWActive, Ops::mul(occW, cov));
        if (!Ops::any(Ops::gt(wPre, Ops::zero()))) continue;

        V caR, caG, caB;
        computeCAVec<Ops>(srcSigned, job.fp, caR, caG, caB);
        const BilerpLocVec<Ops> lG = useCA
            ? makeBilerpLocVec<Ops>(Ops::sub(pxVec, Ops::mul(offX, caG)),
                                    Ops::sub(pyVec, Ops::mul(offY, caG)), w, h)
            : lField;
        const Sample4Vec<Ops> sg = bilerpPremulVec<Ops>(pm, lG);
        const V boost = doBoost ? highlightBoostVec<Ops>(sg, job.fp) : Ops::one();
        const V wFinal = Ops::mul(wPre, boost);

        V prR = sg.r;
        V pbB = sg.b;
        if (useCA) {
            prR = bilerpPlaneVec<Ops>(pm.r.data(), makeBilerpLocVec<Ops>(
                Ops::sub(pxVec, Ops::mul(offX, caR)), Ops::sub(pyVec, Ops::mul(offY, caR)), w, h));
            pbB = bilerpPlaneVec<Ops>(pm.b.data(), makeBilerpLocVec<Ops>(
                Ops::sub(pxVec, Ops::mul(offX, caB)), Ops::sub(pyVec, Ops::mul(offY, caB)), w, h));
        }

        AccumVec<Ops>::accOne(acc.r, wFinal, prR);
        AccumVec<Ops>::accOne(acc.g, wFinal, sg.g);
        AccumVec<Ops>::accOne(acc.b, wFinal, pbB);
        AccumVec<Ops>::accOne(acc.a, wFinal, sg.a);
        AccumVec<Ops>::accOne(acc.w, wFinal, Ops::one());
    }
}

template <typename Ops, bool kNeutralGeom>
KIRIS_SIMD_TARGET void runBgSpanTapsTemplated(const VariableGatherJob& job,
                                             const LayerGeomVec<Ops>& bgGeom,
                                             typename Ops::V bgOnMain, typename Ops::V bgOnFg,
                                             bool hasMainBg, bool hasBlurFg,
                                             typename Ops::M maskInpaint, typename Ops::M maskBlurInPlace,
                                             typename Ops::M maskSpecial, typename Ops::M normalActiveMask,
                                             bool anyNormalLane,
                                             typename Ops::V localBgCoC, typename Ops::V localBgSmooth,
                                             typename Ops::V zP, typename Ops::V pxVec, typename Ops::V pyVec,
                                             bool cocPosRegion, bool doDepthCheck, bool doBoost,
                                             AccumVec<Ops>& acc) {
    const bool depthCheck = doDepthCheck && anyNormalLane;
    if (hasMainBg) {
        const bool hasInpaint = Ops::any(maskInpaint);
        if (hasInpaint && anyNormalLane) {
            runBgTapsVec<Ops, kNeutralGeom, true, false, true>(
                job, bgGeom, *job.bgTaps, bgOnMain, maskInpaint, maskBlurInPlace, maskSpecial, normalActiveMask,
                localBgCoC, localBgSmooth, zP, pxVec, pyVec, cocPosRegion, depthCheck, doBoost, acc);
        } else if (hasInpaint) {
            runBgTapsVec<Ops, kNeutralGeom, true, false, false>(
                job, bgGeom, *job.bgTaps, bgOnMain, maskInpaint, maskBlurInPlace, maskSpecial, normalActiveMask,
                localBgCoC, localBgSmooth, zP, pxVec, pyVec, cocPosRegion, depthCheck, doBoost, acc);
        } else {
            runBgTapsVec<Ops, kNeutralGeom, false, false, true>(
                job, bgGeom, *job.bgTaps, bgOnMain, maskInpaint, maskBlurInPlace, maskSpecial, normalActiveMask,
                localBgCoC, localBgSmooth, zP, pxVec, pyVec, cocPosRegion, depthCheck, doBoost, acc);
        }
    }
    if (hasBlurFg && job.fgTaps != nullptr) {
        runBgTapsVec<Ops, kNeutralGeom, false, true, false>(
            job, bgGeom, *job.fgTaps, bgOnFg, maskInpaint, maskBlurInPlace, maskSpecial, normalActiveMask,
            localBgCoC, localBgSmooth, zP, pxVec, pyVec, cocPosRegion, doDepthCheck, doBoost, acc);
    }
}

template <typename Ops>
KIRIS_SIMD_TARGET void processSpanSimd(const VariableGatherJob& job, int y, int x0) {
    using V = typename Ops::V;
    using M = typename Ops::M;
    constexpr int VL = Ops::VL;
    const int w = job.w;
    const FrameWarpParams& fp = job.fp;
    const size_t base = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x0);

    const V zero = Ops::zero();
    const V one = Ops::one();
    const V half = Ops::set1(0.5f);
    const V localSigned = Ops::load(job.cocSigned + base);
    const V localAbs = job.cocAbsIsAbsOfSigned
                           ? Ops::abs(localSigned)
                           : Ops::max(Ops::load(job.cocAbs + base), zero);
    const V localBgCoC = Ops::select(Ops::ge(localSigned, zero), localAbs, zero);
    const V localFgCoC = Ops::select(Ops::lt(localSigned, zero), localAbs, zero);
    const V nearbyFg = job.useFgLayer
                           ? Ops::min(Ops::load(job.fgMaxRadius + base), Ops::set1(fp.maxSearchRadius))
                           : zero;

    const M earlyOutMask = Ops::mand(Ops::lt(localAbs, half), Ops::lt(nearbyFg, half));
    const M activeMask = Ops::mnot(earlyOutMask);
    if (!Ops::any(activeMask)) return;

    alignas(64) float srcArr[4][VL];
    for (int i = 0; i < VL; ++i) {
        const PixelF& p = job.out[base + static_cast<size_t>(i)];
        srcArr[0][i] = p.r;
        srcArr[1][i] = p.g;
        srcArr[2][i] = p.b;
        srcArr[3][i] = p.a;
    }
    alignas(64) float pxBuf[VL];
    for (int i = 0; i < VL; ++i) pxBuf[i] = static_cast<float>(x0 + i);
    const V pxV = Ops::load(pxBuf);
    const V pyV = Ops::set1(static_cast<float>(y));

    PixelF fgCol[VL];
    float fgCov[VL];
    uint32_t fgOpaqueBits[VL];
    bool overflowFallback[VL];
    PixelF overflowPx[VL];
    for (int i = 0; i < VL; ++i) {
        fgCol[i] = {0.0f, 0.0f, 0.0f, 0.0f};
        fgCov[i] = 0.0f;
        fgOpaqueBits[i] = 0u;
        overflowFallback[i] = false;
        overflowPx[i] = {0.0f, 0.0f, 0.0f, 1.0f};
    }

    M needFgMask = Ops::mand(activeMask, Ops::mnot(activeMask));  // zero mask
    if (job.useFgLayer) {
        needFgMask = Ops::mand(activeMask, Ops::ge(nearbyFg, half));
        if (Ops::any(needFgMask)) {
            const LayerGeomVec<Ops> fgGeom = computeLayerGeomVec<Ops>(nearbyFg, pxV, pyV, fp);
            const V fgOn = Ops::select(needFgMask, one, zero);
            AccumVec<Ops> acc;
            V fgTotalGeomW = zero, fgHitGeomW = zero;
            alignas(64) float fgRArr[VL];
            Ops::store(fgRArr, nearbyFg);
            float fgRMax = 0.0f;
            for (int i = 0; i < VL; ++i) fgRMax = std::max(fgRMax, fgRArr[i]);
            float fgMaxL = 0.0f;
            if (job.fp.hasBoost) {
                const float lrx = fgRMax * job.offBoundX * job.maxCaScale + 2.0f;
                const float lry = fgRMax * job.offBoundY * job.maxCaScale + 2.0f;
                fgMaxL = job.bounds.query(static_cast<float>(x0) - lrx, static_cast<float>(y) - lry,
                                          static_cast<float>(x0 + VL - 1) + lrx, static_cast<float>(y) + lry,
                                          job.w, job.h).maxL;
            }
            const bool fgDoBoost = job.fp.hasBoost && (fgMaxL > 0.399f);
            if (fp.neutralGeom) {
                runFgTapsVec<Ops, true>(job, fgGeom, fgOn, needFgMask, pxV, pyV,
                                        fgDoBoost, acc, fgTotalGeomW, fgHitGeomW);
            } else {
                runFgTapsVec<Ops, false>(job, fgGeom, fgOn, needFgMask, pxV, pyV,
                                         fgDoBoost, acc, fgTotalGeomW, fgHitGeomW);
            }
            alignas(64) float aR[VL], aG[VL], aB[VL], aA[VL], aW[VL];
            Ops::store(aR, acc.r); Ops::store(aG, acc.g);
            Ops::store(aB, acc.b); Ops::store(aA, acc.a);
            Ops::store(aW, acc.w);
            alignas(64) float tW[VL], hW[VL], onArr[VL];
            Ops::store(tW, fgTotalGeomW); Ops::store(hW, fgHitGeomW);
            Ops::store(onArr, fgOn);
            for (int i = 0; i < VL; ++i) {
                if (!std::isfinite(aR[i] + aG[i] + aB[i] + aA[i] + aW[i])) {
                    overflowFallback[i] = true;
                    overflowPx[i] = gatherVariablePixelScalar(
                        job, x0 + i, y, {srcArr[0][i], srcArr[1][i], srcArr[2][i], srcArr[3][i]});
                    continue;
                }
                if (onArr[i] > 0.0f && tW[i] > 1e-9f && hW[i] > 1e-9f) {
                    fgCov[i] = static_cast<float>(std::clamp(static_cast<double>(hW[i]) / static_cast<double>(tW[i]), 0.0, 1.0));
                    fgCol[i] = scalarResolveAccum(aR[i], aG[i], aB[i], aA[i], aW[i], {srcArr[0][i], srcArr[1][i], srcArr[2][i], srcArr[3][i]});
                    if (fgCov[i] >= 0.999f && fgCol[i].a >= 0.999f) fgOpaqueBits[i] = 0xffffffffu;
                }
            }
        }
    }

    // BG layer masks & radius.
    const M pixelIsFgMask = Ops::ge(localFgCoC, half);
    const M maskInpaint = job.useFgLayer ? pixelIsFgMask : Ops::mand(activeMask, Ops::mnot(activeMask));
    const M maskBlurInPlace = job.useFgLayer ? Ops::mand(activeMask, Ops::mnot(activeMask)) : pixelIsFgMask;
    const M maskSpecial = Ops::mor(maskInpaint, maskBlurInPlace);
    const V bgGatherRadius = Ops::select(maskInpaint, Ops::max(localFgCoC, nearbyFg),
                                         Ops::select(maskBlurInPlace, localFgCoC, localBgCoC));

    const M fgOpaqueMask = Ops::loadMask(fgOpaqueBits);
    const M bgActiveMask = Ops::mand(activeMask,
                                    Ops::mand(Ops::ge(bgGatherRadius, half), Ops::mnot(fgOpaqueMask)));

    AccumVec<Ops> acc;
    if (Ops::any(bgActiveMask)) {
        const LayerGeomVec<Ops> bgGeom = computeLayerGeomVec<Ops>(bgGatherRadius, pxV, pyV, fp);
        const M normalActiveMask = Ops::mand(bgActiveMask, Ops::mnot(maskSpecial));
        const bool anyNormalLane = Ops::any(normalActiveMask);

        const V stT = Ops::clamp(Ops::mul(Ops::sub(localBgCoC, Ops::set1(0.5f)), Ops::set1(0.5f)), zero, one);
        const V localBgSmooth = Ops::mul(Ops::mul(stT, stT), Ops::sub(Ops::set1(3.0f), Ops::mul(Ops::set1(2.0f), stT)));
        const V zP = Ops::load(job.normDepth + base);

        const M normalSetMask = Ops::mnot(maskBlurInPlace);
        const M mainBgMask = Ops::mand(bgActiveMask, normalSetMask);
        const M blurFgMask = Ops::mand(bgActiveMask, maskBlurInPlace);
        const V bgOnMain = Ops::select(mainBgMask, one, zero);
        const V bgOnFg = Ops::select(blurFgMask, one, zero);
        const bool hasMainBg = Ops::any(mainBgMask);
        const bool hasBlurFg = Ops::any(blurFgMask);

        alignas(64) float bgRArr[VL];
        Ops::store(bgRArr, bgGatherRadius);
        float bgRMax = 0.0f;
        for (int i = 0; i < VL; ++i) bgRMax = std::max(bgRMax, bgRArr[i]);
        const float rx0 = static_cast<float>(x0) - bgRMax * job.offBoundX - 2.0f;
        const float rx1 = static_cast<float>(x0 + VL - 1) + bgRMax * job.offBoundX + 2.0f;
        const float ry0 = static_cast<float>(y) - bgRMax * job.offBoundY - 2.0f;
        const float ry1 = static_cast<float>(y) + bgRMax * job.offBoundY + 2.0f;
        const FieldBoundsGrid::Bounds bb = job.bounds.query(rx0, ry0, rx1, ry1, job.w, job.h);
        const bool cocPosRegion = job.cocAbsIsAbsOfSigned && (bb.minC >= 0.0f);
        bool doDepthCheck = anyNormalLane;
        if (doDepthCheck) {
            alignas(64) float zpArr[VL];
            Ops::store(zpArr, zP);
            float zpMin = zpArr[0], zpMax = zpArr[0];
            for (int i = 1; i < VL; ++i) {
                zpMin = std::min(zpMin, zpArr[i]);
                zpMax = std::max(zpMax, zpArr[i]);
            }
            // Bilerp weights are non-negative and sum to 1; margin 0.0195 keeps
            // |zQ - zP| strictly below the 0.02 threshold for every tap.
            doDepthCheck = !(bb.maxZ - zpMin < 0.0195f && zpMax - bb.minZ < 0.0195f);
        }
        float bgMaxL = bb.maxL;
        if (job.fp.useCA && job.maxCaScale > 1.0f) {
            const float lrx = bgRMax * job.offBoundX * job.maxCaScale + 2.0f;
            const float lry = bgRMax * job.offBoundY * job.maxCaScale + 2.0f;
            bgMaxL = job.bounds.query(static_cast<float>(x0) - lrx, static_cast<float>(y) - lry,
                                      static_cast<float>(x0 + VL - 1) + lrx, static_cast<float>(y) + lry,
                                      job.w, job.h).maxL;
        }
        const bool doBoost = job.fp.hasBoost && (bgMaxL > 0.399f);

        if (fp.neutralGeom) {
            runBgSpanTapsTemplated<Ops, true>(job, bgGeom, bgOnMain, bgOnFg, hasMainBg, hasBlurFg,
                                             maskInpaint, maskBlurInPlace, maskSpecial, normalActiveMask,
                                             anyNormalLane, localBgCoC, localBgSmooth, zP, pxV, pyV,
                                             cocPosRegion, doDepthCheck, doBoost, acc);
        } else {
            runBgSpanTapsTemplated<Ops, false>(job, bgGeom, bgOnMain, bgOnFg, hasMainBg, hasBlurFg,
                                              maskInpaint, maskBlurInPlace, maskSpecial, normalActiveMask,
                                              anyNormalLane, localBgCoC, localBgSmooth, zP, pxV, pyV,
                                              cocPosRegion, doDepthCheck, doBoost, acc);
        }
    }

    alignas(64) float bR[VL], bG[VL], bB[VL], bA[VL], bW[VL];
    Ops::store(bR, acc.r); Ops::store(bG, acc.g);
    Ops::store(bB, acc.b); Ops::store(bA, acc.a); Ops::store(bW, acc.w);
    alignas(64) float eaArr[VL];
    Ops::store(eaArr, Ops::select(earlyOutMask, one, zero));
    alignas(64) float inptF[VL], opqF[VL];
    Ops::store(inptF, Ops::select(maskInpaint, one, zero));
    Ops::store(opqF, Ops::select(fgOpaqueMask, one, zero));

    for (int i = 0; i < VL; ++i) {
        if (overflowFallback[i]) {
            job.out[base + static_cast<size_t>(i)] = overflowPx[i];
            continue;
        }
        PixelF dst = {srcArr[0][i], srcArr[1][i], srcArr[2][i], srcArr[3][i]};
        if (eaArr[i] < 0.5f) {  // not early-out sharp
            if (opqF[i] > 0.5f) {
                dst = fgCol[i];
            } else {
                if (inptF[i] > 0.5f && !(bW[i] > 1e-9f) && fgCov[i] > 0.0f) {
                    dst = fgCol[i];
                } else {
                    const PixelF bgColor = scalarResolveAccum(bR[i], bG[i], bB[i], bA[i], bW[i], dst);
                    dst = (fgCov[i] > 0.0f) ? scalarCompositeOver(fgCol[i], fgCov[i], bgColor) : bgColor;
                }
            }
        }
        job.out[base + static_cast<size_t>(i)] = dst;
    }
}

template <typename Ops>
struct VariableRowWorker {
    const VariableGatherJob* job;
    void operator()(int y0, int y1) const KIRIS_SIMD_TARGET {
        const int w = job->w;
        const int h = job->h;
        (void)h;
        for (int y = y0; y < y1; ++y) {
            int x = 0;
            for (; x + Ops::VL <= w; x += Ops::VL) {
                processSpanSimd<Ops>(*job, y, x);
            }
            const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
            for (; x < w; ++x) {
                const size_t idx = row + static_cast<size_t>(x);
                job->out[idx] = gatherVariablePixelScalar(*job, x, y, job->out[idx]);
            }
        }
    }
};

template <typename Ops>
void runSimdVariableGather(const VariableGatherJob& job, int numThreads) {
    VariableRowWorker<Ops> worker{&job};
    detail::parallelForChunks(job.h, numThreads, worker);
}

inline void runVariableGatherDispatch(const VariableGatherJob& job, int numThreads) {
    if (forceScalarGatherStorage().load(std::memory_order_relaxed)) {
        runScalarVariableGather(job, numThreads);
        return;
    }
    const size_t count = static_cast<size_t>(job.w) * static_cast<size_t>(job.h);
    if (count > static_cast<size_t>(std::numeric_limits<int32_t>::max() - job.w * 2)) {
        runScalarVariableGather(job, numThreads);
        return;
    }
#if KIRIS_HAVE_NEON
    runSimdVariableGather<NeonOps>(job, numThreads);
#elif defined(__x86_64__) || defined(_M_X64)
    if (runtimeHasAvx2()) {
        runSimdVariableGather<Avx2Ops>(job, numThreads);
    } else {
        runScalarVariableGather(job, numThreads);
    }
#else
    runScalarVariableGather(job, numThreads);
#endif
}

// Full variable-depth gather entry used by renderIrisFrame and by tests comparing
// against the double scalar reference. `dofImage` must be pre-sized w x h and is
// prefilled here with sanitized input pixels (sharp pixels keep this exact value).
inline void renderVariableGather(const FloatImage& input,
                                 const DepthFocusOutput& df,
                                 const std::vector<PupilTap>& bgTaps,
                                 const std::vector<PupilTap>& fgTaps,
                                 const IrisParams& params,
                                 bool useFgLayer,
                                 const ScalarField& fgMaxRadiusField,
                                 FloatImage& dofImage,
                                 int numThreads,
                                 bool forceScalar = false) {
    const int w = input.width;
    const int h = input.height;
    if (w <= 0 || h <= 0 || dofImage.width != w || dofImage.height != h) return;

    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
            for (int x = 0; x < w; ++x) {
                const size_t i = row + static_cast<size_t>(x);
                const PixelF& p = input.pixels[i];
                const float alpha = sanitizeAlpha(p.a);
                if (alpha == 0.0f) {
                    dofImage.pixels[i] = {0.0f, 0.0f, 0.0f, 0.0f};
                } else {
                    dofImage.pixels[i] = {sanitizeChannel(p.r), sanitizeChannel(p.g),
                                          sanitizeChannel(p.b), alpha};
                }
            }
        }
    });

    // Ensure valid field buffers of exact dimensions before raw-pointer access.
    auto validField = [w, h](const ScalarField& f) {
        return f.width == w && f.height == h &&
               f.data.size() >= static_cast<size_t>(w) * static_cast<size_t>(h);
    };
    // Keep separate owning buffers if any field is malformed (rare path).
    ScalarField fbDepth, fbSigned, fbAbs, fbSpread, fbMaxR;
    if (!validField(df.normalizedDepth)) fbDepth = ScalarField(w, h, 0.5f);
    if (!validField(df.cocSigned)) fbSigned = ScalarField(w, h, 0.0f);
    if (!validField(df.cocAbs)) fbAbs = ScalarField(w, h, 0.0f);
    if (!validField(df.fgSpreadWeight)) fbSpread = ScalarField(w, h, 1.0f);
    if (!validField(fgMaxRadiusField)) fbMaxR = ScalarField(w, h, 0.0f);

    PremulImage premul = packPremulImage(input, numThreads);
    const std::vector<TapWarpInfo> bgTable = makeTapWarpTable(bgTaps);
    const std::vector<TapWarpInfo> fgTable = makeTapWarpTable(fgTaps);

    VariableGatherJob job;
    job.w = w;
    job.h = h;
    job.premul = &premul;
    job.cocSigned = validField(df.cocSigned) ? df.cocSigned.data.data() : fbSigned.data.data();
    job.cocAbs = validField(df.cocAbs) ? df.cocAbs.data.data() : fbAbs.data.data();
    job.fgSpreadWeight = validField(df.fgSpreadWeight) ? df.fgSpreadWeight.data.data() : fbSpread.data.data();
    job.fgMaxRadius = validField(fgMaxRadiusField) ? fgMaxRadiusField.data.data() : fbMaxR.data.data();
    job.normDepth = validField(df.normalizedDepth) ? df.normalizedDepth.data.data() : fbDepth.data.data();
    job.out = dofImage.pixels.data();
    job.bgTaps = &bgTable;
    job.fgTaps = &fgTable;
    job.fp = makeFrameWarpParams(w, h, params);
    job.useFgLayer = useFgLayer;

    // Verify once per frame (deterministically) that cocAbs == fabs(cocSigned)
    // everywhere so inner tap loops can reuse the single cocSigned bilerp.
    {
        std::atomic<bool> absMismatch{false};
        const float* cs = job.cocSigned;
        const float* ca = job.cocAbs;
        detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
            if (absMismatch.load(std::memory_order_relaxed)) return;
            const size_t begin = static_cast<size_t>(y0) * static_cast<size_t>(w);
            const size_t end = static_cast<size_t>(y1) * static_cast<size_t>(w);
            for (size_t i = begin; i < end; ++i) {
                if (ca[i] != std::fabs(cs[i])) {
                    absMismatch.store(true, std::memory_order_relaxed);
                    return;
                }
            }
        });
        job.cocAbsIsAbsOfSigned = !absMismatch.load(std::memory_order_relaxed);
    }

    if (!forceScalar && !forceScalarGatherStorage().load(std::memory_order_relaxed)) {
        job.bounds.init(w, h, job.cocSigned, job.normDepth, premul.rgba, numThreads);

        // Conservative per-unit-radius bounds on |offX| and |offY| for query boxes.
        float maxAbsUx = 0.0f, maxAbsUy = 0.0f, maxU = 0.0f, maxFlare = 1.0f, maxTwist = 1.0f;
        auto scanTaps = [&](const std::vector<TapWarpInfo>& tabs) {
            for (const TapWarpInfo& t : tabs) {
                maxAbsUx = std::max(maxAbsUx, std::fabs(t.ux));
                maxAbsUy = std::max(maxAbsUy, std::fabs(t.uy));
                maxU = std::max(maxU, std::fabs(t.ux) + std::fabs(t.uy));
                maxFlare = std::max(maxFlare, t.pupilFlare);
                maxTwist = std::max(maxTwist, t.twistGain);
            }
        };
        scanTaps(bgTable);
        scanTaps(fgTable);
        if (job.fp.neutralGeom) {
            job.offBoundX = maxAbsUx;
            job.offBoundY = maxAbsUy;
        } else {
            const float bR = 5.0f * maxU + 0.55f * std::fabs(job.fp.comaEff) * maxFlare + 0.30f * job.fp.catEyeEff;
            const float bT = 5.0f * maxU + 0.45f * std::fabs(job.fp.swirlEff) * maxTwist + 0.18f * std::fabs(job.fp.comaEff) * maxU;
            job.offBoundX = bR + bT;
            job.offBoundY = bR + bT;
        }
        job.maxCaScale = 1.0f;
        if (job.fp.useCA) {
            job.maxCaScale = std::max({1.0f, job.fp.caPos.r, job.fp.caPos.g, job.fp.caPos.b,
                                       job.fp.caNeg.r, job.fp.caNeg.g, job.fp.caNeg.b});
        }
    }

    if (forceScalar) {
        runScalarVariableGather(job, numThreads);
    } else {
        runVariableGatherDispatch(job, numThreads);
    }
}

}  // namespace gather
}  // namespace detail
}  // namespace aliris

