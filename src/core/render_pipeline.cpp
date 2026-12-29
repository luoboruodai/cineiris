// CineIris for After Effects — Main Render Pipeline (Seat 6)
// Multi-threaded, deterministic, depth-aware two-layer optical DoF pipeline.

#include "core/render_pipeline.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <thread>
#include <vector>

namespace aliris {
namespace {

// ---------------------------------------------------------------------------
// Small numeric / image helpers
// ---------------------------------------------------------------------------

inline float finiteOr(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

inline PixelF sanitizePixel(const PixelF& p) {
    const float alpha = detail::sanitizeAlpha(p.a);
    if (alpha == 0.0f) return {0, 0, 0, 0};
    return {detail::sanitizeChannel(p.r), detail::sanitizeChannel(p.g),
            detail::sanitizeChannel(p.b), alpha};
}

inline float smoothstep01(float edge0, float edge1, float x) {
    if (!(edge1 > edge0)) return (x >= edge1) ? 1.0f : 0.0f;
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline bool fieldBufferValid(const ScalarField& f) {
    if (f.empty()) return false;
    const size_t expected = static_cast<size_t>(f.width) * static_cast<size_t>(f.height);
    return f.data.size() >= expected;
}

inline float fieldAt(const ScalarField& f, int x, int y, float fallback = 0.0f) {
    if (!fieldBufferValid(f) || !f.inBounds(x, y)) return fallback;
    return finiteOr(f.at(x, y), fallback);
}

inline float fieldSample(const ScalarField& f, float x, float y, float fallback = 0.0f) {
    // ScalarField::sampleBilinear casts floor(x) to int; non-finite coordinates would be UB.
    if (!fieldBufferValid(f) || !std::isfinite(x) || !std::isfinite(y)) return fallback;
    return finiteOr(f.sampleBilinear(x, y), fallback);
}

// ---------------------------------------------------------------------------
// Scoped render timer for RenderStats
// ---------------------------------------------------------------------------

struct StatsScope {
    RenderStats* stats = nullptr;
    std::chrono::steady_clock::time_point start;

    explicit StatsScope(RenderStats* s)
        : stats(s), start(std::chrono::steady_clock::now()) {
        if (stats) {
            stats->samplesUsed = 0;
            stats->elapsedMs = 0.0;
        }
    }

    ~StatsScope() {
        if (stats) {
            const auto end = std::chrono::steady_clock::now();
            stats->elapsedMs = std::chrono::duration<double, std::milli>(end - start).count();
        }
    }
};

// ---------------------------------------------------------------------------
// Thread pool-free scanline / column parallelism (pure per-index writes).
// Exception-safe implementation lives in aliris::detail (core/render_pipeline.h)
// so both render_pipeline and bokeh_finish share it and tests can exercise it.
// ---------------------------------------------------------------------------

using detail::parallelForChunks;
using detail::resolveThreadCount;

// ---------------------------------------------------------------------------
// Exact O(n) separable sliding-window maximum (van Herk / monotonic deque)
// ---------------------------------------------------------------------------

void maxFilter1D(const float* src, float* dst, int len, int stride, int radius,
                 std::deque<int>& window) {
    if (len <= 0) return;
    radius = std::min(radius, len - 1);
    if (radius <= 0) {
        for (int i = 0; i < len; ++i) dst[static_cast<size_t>(i) * stride] = src[static_cast<size_t>(i) * stride];
        return;
    }
    window.clear();
    for (int64_t i = 0; i < static_cast<int64_t>(len) + radius; ++i) {
        if (i < len) {
            const float v = src[static_cast<size_t>(i) * stride];
            while (!window.empty() && src[static_cast<size_t>(window.back()) * stride] <= v) {
                window.pop_back();
            }
            window.push_back(i);
        }
        const int outIdx = i - radius;
        if (outIdx >= 0) {
            const int minIdx = outIdx - radius;
            while (!window.empty() && window.front() < minIdx) {
                window.pop_front();
            }
            dst[static_cast<size_t>(outIdx) * stride] =
                window.empty() ? src[static_cast<size_t>(outIdx) * stride]
                               : src[static_cast<size_t>(window.front()) * stride];
        }
    }
}

ScalarField dilateMaxSeparable(const ScalarField& src, int radius, int numThreads) {
    ScalarField dst(src.width, src.height, 0.0f);
    if (src.empty()) return dst;
    if (radius <= 0) return src;

    ScalarField tmp(src.width, src.height, 0.0f);
    parallelForChunks(src.height, numThreads, [&](int y0, int y1) {
        std::deque<int> window;
        for (int y = y0; y < y1; ++y) {
            const size_t row = static_cast<size_t>(y) * static_cast<size_t>(src.width);
            maxFilter1D(src.data.data() + row, tmp.data.data() + row, src.width, 1, radius, window);
        }
    });
    parallelForChunks(src.width, numThreads, [&](int x0, int x1) {
        std::deque<int> window;
        for (int x = x0; x < x1; ++x) {
            maxFilter1D(&tmp.at(x, 0), &dst.at(x, 0), src.height, src.width, radius, window);
        }
    });
    return dst;
}

// ---------------------------------------------------------------------------
// Aperture sample preparation (Seat 2 samples + Seat 5 pupil energy)
// ---------------------------------------------------------------------------

struct PreparedTap {
    Vec2 uv{0.0f, 0.0f};
    float weight = 0.0f;  // Normalized so all tap weights (incl. chief ray) sum to 1.
};

struct PreparedSampleSet {
    std::vector<PreparedTap> taps;
    int apertureSampleCount = 0;
};

PreparedSampleSet prepareSampleSet(int sampleCount,
                                   const IrisParams& params,
                                   const FloatImage* customMap,
                                   bool isForeground) {
    const ApertureSampleSet raw =
        generateApertureSamples(sampleCount, params, customMap, isForeground);

    PreparedSampleSet out;
    int n = 0;
    if (raw.count > 0 && !raw.offsets.empty()) {
        n = std::min(raw.count, static_cast<int>(raw.offsets.size()));
    }
    out.apertureSampleCount = n;
    out.taps.reserve(static_cast<size_t>(n) + 1);

    std::vector<Vec2> uvs(static_cast<size_t>(n));
    std::vector<float> weights(static_cast<size_t>(n), 0.0f);
    double sumW = 0.0;
    for (int i = 0; i < n; ++i) {
        Vec2 uv = raw.offsets[static_cast<size_t>(i)];
        uv.x = finiteOr(uv.x, 0.0f);
        uv.y = finiteOr(uv.y, 0.0f);
        uvs[static_cast<size_t>(i)] = uv;

        const float baseW = (static_cast<size_t>(i) < raw.weights.size())
                                ? std::max(0.0f, finiteOr(raw.weights[static_cast<size_t>(i)], 0.0f))
                                : 1.0f;
        const float r = std::sqrt(uv.x * uv.x + uv.y * uv.y);
        const float theta = std::atan2(uv.y, uv.x);
        const float pupil =
            std::max(0.0f, finiteOr(evaluatePupilEnergy(r, theta, isForeground, params), 1.0f));
        const float w = baseW * pupil;
        weights[static_cast<size_t>(i)] = w;
        sumW += static_cast<double>(w);
    }

    if (n == 0 || !(sumW > 1e-8)) {
        out.taps.push_back({{0.0f, 0.0f}, 1.0f});
        out.apertureSampleCount = 0;
        return out;
    }

    // Chief-ray (center) tap: fills the ~0.5/N pupil area inside the innermost Vogel ring
    // so single-pixel point sources never leave a dark pinhole at their bokeh center.
    const double centerShare = 0.5 / (static_cast<double>(n) + 0.5);
    const double ringScale = (1.0 - centerShare) / sumW;
    out.taps.push_back({{0.0f, 0.0f}, static_cast<float>(centerShare)});
    for (int i = 0; i < n; ++i) {
        out.taps.push_back({uvs[static_cast<size_t>(i)],
                            static_cast<float>(static_cast<double>(weights[static_cast<size_t>(i)]) * ringScale)});
    }
    return out;
}

// ---------------------------------------------------------------------------
// Aberration warp convention probe (Seat 3)
// ---------------------------------------------------------------------------

// AberrationWarp::offset is the pixel-space tap displacement. Probe once per frame with
// neutral aberrations; if only an additive displacement comes back, apply the returned
// radial/tangential stretch factors here so both conventions produce identical taps.
bool probeWarpReturnsFullOffset(const IrisParams& params, const RenderContext& ctx) {
    IrisParams neutral = params;
    neutral.swirl = 0.0f;
    neutral.coma = 0.0f;
    neutral.astigmatism = 0.0f;
    neutral.catEyeVignette = 0.0f;
    neutral.deakinizer = 0.0f;
    neutral.anamorphicRatio = 1.0f;
    neutral.bokehCA = 0.0f;

    const Vec2 probePos{static_cast<float>(ctx.width) * 0.5f,
                        static_cast<float>(ctx.height) * 0.5f};
    const AberrationWarp w =
        computeAberrationWarp(probePos, {0.7f, 0.7f}, 20.0f, false, neutral, ctx);
    const float mag =
        std::fabs(finiteOr(w.offset.x, 0.0f)) + std::fabs(finiteOr(w.offset.y, 0.0f));
    return mag > 1.0f;
}

// Local optical-axis field basis at a pixel: radial points outward from the optical
// center, tangent is +90 deg. Swirl / astigmatism / cat-eye stretch along this frame.
// Uses the exact same optical-center convention as aberrations.cpp / depth_focus.cpp /
// breathing.cpp (normalized center in [-2, 3] mapped onto the [0, dim - 1] pixel grid)
// so the stretch tensor applied in resolveTapOffset shares its axes with the coma and
// cat-eye weights computed inside computeAberrationWarp, including off-frame centers.
struct FieldBasis {
    Vec2 radial{1.0f, 0.0f};
    Vec2 tangent{0.0f, 1.0f};
};

inline FieldBasis computeFieldBasis(Vec2 pixelPos, const IrisParams& params, const RenderContext& ctx) {
    const float extentX = static_cast<float>(std::max(0, ctx.width - 1));
    const float extentY = static_cast<float>(std::max(0, ctx.height - 1));
    const float cx = std::clamp(finiteOr(params.opticCenterX, 0.5f), -2.0f, 3.0f) * extentX;
    const float cy = std::clamp(finiteOr(params.opticCenterY, 0.5f), -2.0f, 3.0f) * extentY;
    const float dx = pixelPos.x - cx;
    const float dy = pixelPos.y - cy;
    const float dist = std::hypot(dx, dy);
    FieldBasis basis;
    if (dist > 1e-5f) {
        basis.radial = {dx / dist, dy / dist};
    }
    basis.tangent = {-basis.radial.y, basis.radial.x};
    return basis;
}

inline Vec2 resolveTapOffset(const AberrationWarp& warp, Vec2 uv, float radiusPx,
                             bool fullOffset, const FieldBasis& basis) {
    Vec2 off{finiteOr(warp.offset.x, 0.0f), finiteOr(warp.offset.y, 0.0f)};
    if (fullOffset) return off;

    const float sr = finiteOr(warp.scaleRadial, 1.0f);
    const float st = finiteOr(warp.scaleTangential, 1.0f);
    const float apR = (uv.x * basis.radial.x + uv.y * basis.radial.y) * sr;
    const float apT = (uv.x * basis.tangent.x + uv.y * basis.tangent.y) * st;
    off.x += (basis.radial.x * apR + basis.tangent.x * apT) * radiusPx;
    off.y += (basis.radial.y * apR + basis.tangent.y * apT) * radiusPx;
    return off;
}

inline Color3 fetchCAScales(float signedCoC, const IrisParams& params, bool useCA) {
    if (!useCA) return {1.0f, 1.0f, 1.0f};
    Color3 ca = computeBokehCAScales(signedCoC, params);
    ca.r = std::clamp(finiteOr(ca.r, 1.0f), 0.05f, 20.0f);
    ca.g = std::clamp(finiteOr(ca.g, 1.0f), 0.05f, 20.0f);
    ca.b = std::clamp(finiteOr(ca.b, 1.0f), 0.05f, 20.0f);
    return ca;
}

// Accumulator for premultiplied, highlight-boosted color.
struct LayerAccum {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    double a = 0.0;
    double w = 0.0;

    inline void add(double weight, const PixelF& px) {
        const double pa = static_cast<double>(std::clamp(finiteOr(px.a, 1.0f), 0.0f, 1.0f));
        const double wa = weight * pa;
        r += wa * static_cast<double>(std::max(0.0f, finiteOr(px.r, 0.0f)));
        g += wa * static_cast<double>(std::max(0.0f, finiteOr(px.g, 0.0f)));
        b += wa * static_cast<double>(std::max(0.0f, finiteOr(px.b, 0.0f)));
        a += wa;
        w += weight;
    }

    inline void addRGB(double wR, double wG, double wB, double wAlpha,
                       const PixelF& pxR, const PixelF& pxG, const PixelF& pxB) {
        const double aR = static_cast<double>(std::clamp(finiteOr(pxR.a, 1.0f), 0.0f, 1.0f));
        const double aG = static_cast<double>(std::clamp(finiteOr(pxG.a, 1.0f), 0.0f, 1.0f));
        const double aB = static_cast<double>(std::clamp(finiteOr(pxB.a, 1.0f), 0.0f, 1.0f));
        r += wR * aR * static_cast<double>(std::max(0.0f, finiteOr(pxR.r, 0.0f)));
        g += wG * aG * static_cast<double>(std::max(0.0f, finiteOr(pxG.g, 0.0f)));
        b += wB * aB * static_cast<double>(std::max(0.0f, finiteOr(pxB.b, 0.0f)));
        a += wAlpha * aG;
        w += wAlpha;
    }

    inline PixelF resolve(const PixelF& fallback) const {
        if (!(w > 1e-9)) return fallback;
        const float outA = static_cast<float>(std::clamp(a / w, 0.0, 1.0));
        if (!(a > 1e-9)) return {0.0f, 0.0f, 0.0f, outA};
        const double invA = 1.0 / a;
        return {static_cast<float>(std::max(0.0, r * invA)),
                static_cast<float>(std::max(0.0, g * invA)),
                static_cast<float>(std::max(0.0, b * invA)),
                outA};
    }
};

// Straight-alpha Porter-Duff "over" with fractional foreground coverage.
inline PixelF compositeOver(const PixelF& fg, float coverage, const PixelF& bg) {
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

// ---------------------------------------------------------------------------
// Diagnostic display modes
// ---------------------------------------------------------------------------

FloatImage renderDepthMapView(const ScalarField& normalizedDepth, int w, int h, int numThreads) {
    FloatImage out(w, h, {0.0f, 0.0f, 0.0f, 1.0f});
    parallelForChunks(h, numThreads, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                const float d = std::clamp(fieldAt(normalizedDepth, x, y, 0.0f), 0.0f, 1.0f);
                out.at(x, y) = {d, d, d, 1.0f};
            }
        }
    });
    return out;
}

FloatImage renderCoCView(const ScalarField& cocSigned, float blurRadiusPx, int w, int h, int numThreads) {
    // depth_focus.cpp caps blurRadiusPx at 1e5 px and scales foreground CoC by 1.15x, so
    // clamping the reference radius here keeps the diagnostic view from crushing to black
    // when a host passes an extreme blurRadiusPx (e.g. FLT_MAX).
    constexpr float kMaxEffectiveCoC = 1.15e5f;
    const float maxR = std::clamp(std::fabs(finiteOr(blurRadiusPx, 1.0f)), 1.0f, kMaxEffectiveCoC);
    FloatImage out(w, h, {0.0f, 0.0f, 0.0f, 1.0f});
    parallelForChunks(h, numThreads, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                const float s = fieldAt(cocSigned, x, y, 0.0f);
                PixelF px{0.0f, 0.0f, 0.0f, 1.0f};
                if (s < -1e-4f) {
                    // Foreground: warm red/orange proportional to |CoC|.
                    const float t = std::clamp(-s / maxR, 0.0f, 1.0f);
                    px.r = t;
                    px.g = 0.38f * t;
                    px.b = 0.06f * t;
                } else if (s > 1e-4f) {
                    // Background: cool cyan/blue proportional to CoC.
                    const float t = std::clamp(s / maxR, 0.0f, 1.0f);
                    px.r = 0.05f * t;
                    px.g = 0.55f * t;
                    px.b = t;
                }
                out.at(x, y) = px;
            }
        }
    });
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------
// Public entry point
// ---------------------------------------------------------------------------

FloatImage renderIrisFrame(const FloatImage& input,
                           const ExternalInputs& inputs,
                           const IrisParams& params,
                           const RenderContext& ctx,
                           RenderStats* outStats) {
    StatsScope statsScope(outStats);

    if (!detail::imageBufferValid(input)) {
        return FloatImage();
    }

    ExternalInputs external = inputs;
    if (external.depthLayer && !detail::imageBufferValid(*external.depthLayer)) external.depthLayer = nullptr;
    if (external.apertureLayer && !detail::imageBufferValid(*external.apertureLayer)) external.apertureLayer = nullptr;
    const int w = input.width;
    const int h = input.height;

    // Output always matches input dimensions; keep downstream modules consistent with the buffer.
    RenderContext effectiveCtx = ctx;
    effectiveCtx.width = w;
    effectiveCtx.height = h;
    if (!(effectiveCtx.pixelAspect > 0.0f) || !std::isfinite(effectiveCtx.pixelAspect)) {
        effectiveCtx.pixelAspect = 1.0f;
    }
    if (effectiveCtx.qualitySamples <= 0) {
        effectiveCtx.qualitySamples = samplesForQuality(params.quality);
    }
    const int sampleCount = std::clamp(effectiveCtx.qualitySamples, 1, 2048);
    const int numThreads = resolveThreadCount(std::max(w, h));

    // --- Diagnostic display modes (direct visualization, unaffected by Mix %) ---
    if (params.displayMode == DisplayMode::Aperture) {
        FloatImage preview = renderAperturePreview(w, h, params, external.apertureLayer);
        if (preview.width != w || preview.height != h || preview.empty()) {
            preview = FloatImage(w, h, {0.0f, 0.0f, 0.0f, 1.0f});
        }
        for (PixelF& p : preview.pixels) p = sanitizePixel(p);
        return preview;
    }

    if (params.displayMode == DisplayMode::DepthMap || params.displayMode == DisplayMode::CoC) {
        const DepthFocusOutput df = computeDepthAndCoC(input, external.depthLayer, params, effectiveCtx);
        FloatImage view = (params.displayMode == DisplayMode::DepthMap)
                              ? renderDepthMapView(df.normalizedDepth, w, h, numThreads)
                              : renderCoCView(df.cocSigned, params.blurRadiusPx, w, h, numThreads);
        for (PixelF& p : view.pixels) p = sanitizePixel(p);
        return view;
    }

    // --- Beauty mode ---
    const float mix =
        std::clamp(finiteOr(params.mixPercent, 100.0f), 0.0f, 100.0f) * 0.01f;
    if (mix <= 0.0f) {
        FloatImage out = input;
        for (PixelF& p : out.pixels) p = sanitizePixel(p);
        return out;
    }

    const float blurRadius = finiteOr(params.blurRadiusPx, 0.0f);
    const bool noBlur = blurRadius <= 0.01f;
    const bool needLensWarp = std::fabs(finiteOr(params.lateralCA, 0.0f)) > 1e-6f ||
                              std::fabs(finiteOr(params.lensDistortion, 0.0f)) > 1e-6f;
    const bool needBreathing = params.breathingEnabled &&
                               std::fabs(finiteOr(params.breathingAmount, 0.0f)) > 1e-6f;
    const bool needFinish = std::fabs(finiteOr(params.deakinizer, 0.0f)) > 1e-6f ||
                            std::fabs(finiteOr(params.arcsIntensity, 0.0f)) > 1e-6f ||
                            std::fabs(finiteOr(params.ringGlow, 0.0f)) > 1e-6f ||
                            std::fabs(finiteOr(params.bloomAmount, 0.0f)) > 1e-6f;

    // Fast path: zero blur radius and no whole-frame lens/breathing/finish effects.
    if (noBlur && !needLensWarp && !needBreathing && !needFinish) {
        FloatImage out = input;
        for (PixelF& p : out.pixels) p = sanitizePixel(p);
        return out;
    }

    // --- Stage 1: Depth & Circle of Confusion (Seat 1) ---
    DepthFocusOutput df;
    if (noBlur) {
        df.normalizedDepth = ScalarField(w, h, 0.5f);
        df.cocSigned = ScalarField(w, h, 0.0f);
        df.cocAbs = ScalarField(w, h, 0.0f);
        df.fgSpreadWeight = ScalarField(w, h, 0.0f);
    } else {
        df = computeDepthAndCoC(input, external.depthLayer, params, effectiveCtx);
    }

    // Scan CoC extents to decide which layers are needed at all.
    const float maxSearchRadius = static_cast<float>(std::max(w, h));
    float maxBgCoC = 0.0f;
    float maxFgCoC = 0.0f;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float s = fieldAt(df.cocSigned, x, y, 0.0f);
            const float a = std::max(0.0f, fieldAt(df.cocAbs, x, y, std::fabs(s)));
            const float bg = (s >= 0.0f) ? a : 0.0f;
            const float fg = (s < 0.0f) ? a : 0.0f;
            if (bg > maxBgCoC) maxBgCoC = bg;
            if (fg > maxFgCoC) maxFgCoC = fg;
        }
    }
    maxBgCoC = std::min(maxBgCoC, maxSearchRadius);
    maxFgCoC = std::min(maxFgCoC, maxSearchRadius);

    const bool useFgLayer = params.spreadForeground && (maxFgCoC >= 0.5f);
    const bool anyBlur = (maxBgCoC >= 0.5f) || (maxFgCoC >= 0.5f);

    FloatImage dofImage(w, h);
    if (!anyBlur) {
        dofImage = input;
    } else {
        // --- Stage 2: Aperture sample sets (Seat 2 + Seat 5 pupil energy) ---
        const PreparedSampleSet bgSamples =
            prepareSampleSet(sampleCount, params, external.apertureLayer, false);
        const PreparedSampleSet fgSamples =
            (useFgLayer || maxFgCoC >= 0.5f)
                ? prepareSampleSet(sampleCount, params, external.apertureLayer, true)
                : bgSamples;
        if (outStats) {
            outStats->samplesUsed = bgSamples.apertureSampleCount;
        }

        const bool warpFullOffset = probeWarpReturnsFullOffset(params, effectiveCtx);
        const bool useCA = std::fabs(finiteOr(params.bokehCA, 0.0f)) > 1e-4f;

        // Foreground radius field + separable max dilation -> exact FG search radius per pixel.
        ScalarField fgMaxRadius(w, h, 0.0f);
        if (useFgLayer) {
            ScalarField fgRadius(w, h, 0.0f);
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const float s = fieldAt(df.cocSigned, x, y, 0.0f);
                    const float a = std::max(0.0f, fieldAt(df.cocAbs, x, y, std::fabs(s)));
                    fgRadius.at(x, y) = (s < 0.0f) ? a : 0.0f;
                }
            }
            const int dilateR = std::min(static_cast<int>(std::ceil(maxFgCoC)),
                                         static_cast<int>(maxSearchRadius));
            fgMaxRadius = dilateMaxSeparable(fgRadius, dilateR, numThreads);
        }

        // --- Stage 3: Two-layer depth-aware gather DoF (parallel per scanline) ---
        parallelForChunks(h, numThreads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const float py = static_cast<float>(y);
                for (int x = 0; x < w; ++x) {
                    const float px = static_cast<float>(x);
                    const Vec2 pixelPos{px, py};
                    const PixelF srcPx = sanitizePixel(input.at(x, y));

                    const float localSigned = fieldAt(df.cocSigned, x, y, 0.0f);
                    const float localAbs =
                        std::max(0.0f, fieldAt(df.cocAbs, x, y, std::fabs(localSigned)));
                    const float localBgCoC = (localSigned >= 0.0f) ? localAbs : 0.0f;
                    const float localFgCoC = (localSigned < 0.0f) ? localAbs : 0.0f;
                    const float nearbyFg =
                        useFgLayer ? std::min(fgMaxRadius.at(x, y), maxSearchRadius) : 0.0f;
                    const float zP = fieldAt(df.normalizedDepth, x, y, 0.5f);

                    // Early-out: razor-sharp in-focus pixel with no foreground spread nearby.
                    if (localAbs < 0.5f && nearbyFg < 0.5f) {
                        dofImage.at(x, y) = srcPx;
                        continue;
                    }

                    const FieldBasis fieldBasis = computeFieldBasis(pixelPos, params, effectiveCtx);

                    // ---- Foreground layer gather ----
                    PixelF fgColor{0.0f, 0.0f, 0.0f, 0.0f};
                    float fgCoverage = 0.0f;
                    if (useFgLayer && nearbyFg >= 0.5f) {
                        LayerAccum fgAccum;
                        double hitGeomW = 0.0;
                        double totalGeomW = 0.0;

                        for (const PreparedTap& tap : fgSamples.taps) {
                            const AberrationWarp warp = computeAberrationWarp(
                                pixelPos, tap.uv, nearbyFg, true, params, effectiveCtx);
                            const Vec2 off = resolveTapOffset(warp, tap.uv, nearbyFg,
                                                              warpFullOffset, fieldBasis);
                            const float wMult =
                                std::max(0.0f, finiteOr(warp.weightMultiplier, 1.0f));
                            const float geomW = tap.weight * wMult;
                            totalGeomW += static_cast<double>(geomW);
                            if (!(geomW > 0.0f)) continue;

                            const float dist = std::sqrt(off.x * off.x + off.y * off.y);
                            const float qx = px - off.x;
                            const float qy = py - off.y;

                            const float srcSigned = fieldSample(df.cocSigned, qx, qy, 0.0f);
                            if (!(srcSigned < -0.25f)) continue;  // Not a foreground source.
                            const float srcFgCoC =
                                std::max(0.0f, fieldSample(df.cocAbs, qx, qy, -srcSigned));
                            if (srcFgCoC < 0.25f) continue;

                            float spreadW = fieldSample(df.fgSpreadWeight, qx, qy, 1.0f);
                            if (!(spreadW > 0.0f)) continue;
                            spreadW = std::clamp(spreadW, 0.0f, 1.0f);

                            const float edgeSoft = std::max(1.0f, 0.12f * srcFgCoC);
                            auto coverageAt = [&](float scale) {
                                const float d = dist * scale;
                                const float t =
                                    std::clamp((srcFgCoC - d) / edgeSoft + 0.5f, 0.0f, 1.0f);
                                return t * t * (3.0f - 2.0f * t) * spreadW;
                            };

                            const Color3 ca = fetchCAScales(srcSigned, params, useCA);
                            const float covG = coverageAt(ca.g);
                            const float covR = useCA ? coverageAt(ca.r) : covG;
                            const float covB = useCA ? coverageAt(ca.b) : covG;
                            if (!(covR > 0.0f || covG > 0.0f || covB > 0.0f)) continue;

                            const PixelF sampleG = detail::sampleBilinearPremul(input, px - off.x * ca.g,
                                                                        py - off.y * ca.g);
                            const float boost = std::max(
                                0.0f, finiteOr(computeHighlightBoost(sampleG, params), 1.0f));
                            const double baseW = static_cast<double>(geomW) * static_cast<double>(boost);

                            hitGeomW += static_cast<double>(geomW) * static_cast<double>(covG);
                            if (useCA) {
                                const PixelF sampleR =
                                    detail::sampleBilinearPremul(input, px - off.x * ca.r, py - off.y * ca.r);
                                const PixelF sampleB =
                                    detail::sampleBilinearPremul(input, px - off.x * ca.b, py - off.y * ca.b);
                                fgAccum.addRGB(baseW * covR, baseW * covG, baseW * covB,
                                               baseW * covG, sampleR, sampleG, sampleB);
                            } else {
                                fgAccum.add(baseW * covG, sampleG);
                            }
                        }

                        if (totalGeomW > 1e-9 && hitGeomW > 1e-9) {
                            fgCoverage = static_cast<float>(
                                std::clamp(hitGeomW / totalGeomW, 0.0, 1.0));
                            fgColor = fgAccum.resolve(srcPx);
                        }
                    }

                    // Fully covered by blurry foreground: background is completely hidden.
                    if (fgCoverage >= 0.999f && fgColor.a >= 0.999f) {
                        dofImage.at(x, y) = fgColor;
                        continue;
                    }

                    // ---- Background / Sharp layer gather ----
                    const bool pixelIsForeground = localFgCoC >= 0.5f;
                    const bool bgInpaintBehindFg = pixelIsForeground && useFgLayer;
                    const bool fgBlurInPlace = pixelIsForeground && !useFgLayer;
                    float bgGatherRadius = localBgCoC;
                    if (bgInpaintBehindFg) {
                        bgGatherRadius = std::max(localFgCoC, nearbyFg);
                    } else if (fgBlurInPlace) {
                        bgGatherRadius = localFgCoC;
                    }

                    PixelF bgColor = srcPx;
                    if (bgGatherRadius >= 0.5f) {
                        const PreparedSampleSet& tapSet = fgBlurInPlace ? fgSamples : bgSamples;
                        const bool tapIsFg = fgBlurInPlace;
                        LayerAccum bgAccum;

                        for (const PreparedTap& tap : tapSet.taps) {
                            const AberrationWarp warp = computeAberrationWarp(
                                pixelPos, tap.uv, bgGatherRadius, tapIsFg, params, effectiveCtx);
                            const Vec2 off = resolveTapOffset(warp, tap.uv, bgGatherRadius,
                                                              warpFullOffset, fieldBasis);
                            const float wMult =
                                std::max(0.0f, finiteOr(warp.weightMultiplier, 1.0f));
                            const float geomW = tap.weight * wMult;
                            if (!(geomW > 0.0f)) continue;

                            const float qx = px - off.x;
                            const float qy = py - off.y;
                            const float dist = std::sqrt(off.x * off.x + off.y * off.y);
                            const bool isCenterTap = dist < 1e-4f;

                            const float srcSigned = fieldSample(df.cocSigned, qx, qy, 0.0f);
                            const float srcAbs =
                                std::max(0.0f, fieldSample(df.cocAbs, qx, qy, std::fabs(srcSigned)));
                            const float srcFgCoCQ = (srcSigned < 0.0f) ? srcAbs : 0.0f;

                            // Depth occlusion: sharp/foreground occluders never leak into the
                            // background layer, and blurry background never bleeds over a
                            // sharper foreground surface across a depth discontinuity.
                            float occW = 1.0f;
                            if (bgInpaintBehindFg) {
                                // Behind a blurry foreground: fill from non-foreground samples only.
                                if (srcFgCoCQ >= 0.5f) occW = 0.0f;
                            } else if (fgBlurInPlace) {
                                // spreadForeground == false: blur foreground in place only.
                                if (srcFgCoCQ < 0.25f && !isCenterTap) occW = 0.0f;
                            } else if (!isCenterTap) {
                                const float zQ = fieldSample(df.normalizedDepth, qx, qy, zP);
                                const float dz = zQ - zP;
                                const float absDz = std::fabs(dz);
                                if (absDz > 0.02f) {
                                    const float zMid = fieldSample(
                                        df.normalizedDepth, px - 0.5f * off.x, py - 0.5f * off.y,
                                        0.5f * (zP + zQ));
                                    const float cliff = std::fabs(zMid - 0.5f * (zP + zQ));
                                    const bool isCliff =
                                        (cliff > 0.06f) || (absDz > 0.05f + 0.04f * dist);
                                    if (isCliff) {
                                        if (dz < 0.0f) {
                                            occW = 0.0f;  // Nearer occluder: reject.
                                        } else {
                                            // Farther sample: visible only where p itself blurs.
                                            occW = smoothstep01(0.5f, 2.5f, localBgCoC);
                                        }
                                    }
                                }
                            }
                            if (!(occW > 0.0f)) continue;

                            // Acceptance radius honors max(localCoC, sampleCoC) with a soft edge.
                            const float srcBgCoCQ = (srcSigned > 0.0f) ? srcAbs : 0.0f;
                            const float acceptRadius =
                                (bgInpaintBehindFg || fgBlurInPlace)
                                    ? bgGatherRadius
                                    : std::max(localBgCoC, srcBgCoCQ);
                            const float edgeSoft = std::max(1.0f, 0.10f * acceptRadius);
                            const float covT =
                                std::clamp((acceptRadius - dist) / edgeSoft + 0.5f, 0.0f, 1.0f);
                            const float cov = covT * covT * (3.0f - 2.0f * covT);
                            if (!(cov > 0.0f)) continue;

                            const Color3 ca = fetchCAScales(srcSigned, params, useCA);
                            const PixelF sampleG =
                                detail::sampleBilinearPremul(input, px - off.x * ca.g, py - off.y * ca.g);
                            const float boost = std::max(
                                0.0f, finiteOr(computeHighlightBoost(sampleG, params), 1.0f));
                            const double w = static_cast<double>(geomW) *
                                             static_cast<double>(occW) *
                                             static_cast<double>(cov) *
                                             static_cast<double>(boost);

                            if (useCA) {
                                const PixelF sampleR =
                                    detail::sampleBilinearPremul(input, px - off.x * ca.r, py - off.y * ca.r);
                                const PixelF sampleB =
                                    detail::sampleBilinearPremul(input, px - off.x * ca.b, py - off.y * ca.b);
                                bgAccum.addRGB(w, w, w, w, sampleR, sampleG, sampleB);
                            } else {
                                bgAccum.add(w, sampleG);
                            }
                        }

                        // Avoid compositing a translucent foreground over itself.
                        if (bgInpaintBehindFg && bgAccum.w <= 1e-9 && fgCoverage > 0.0f) {
                            dofImage.at(x, y) = fgColor;
                            continue;
                        }
                        bgColor = bgAccum.resolve(srcPx);
                    }

                    dofImage.at(x, y) = (fgCoverage > 0.0f)
                                            ? compositeOver(fgColor, fgCoverage, bgColor)
                                            : bgColor;
                }
            }
        });
    }

    // --- Stage 4: Post-DoF optical chain (Seats 3, 4, 5) ---
    FloatImage processed = std::move(dofImage);

    if (needLensWarp) {
        FloatImage warped = applyLensWarpAndLateralCA(processed, params, effectiveCtx);
        if (warped.width == w && warped.height == h && !warped.empty()) {
            processed = std::move(warped);
        }
    }

    if (needBreathing) {
        FloatImage breathed = applyFocusBreathing(processed, params, effectiveCtx);
        if (breathed.width == w && breathed.height == h && !breathed.empty()) {
            processed = std::move(breathed);
        }
    }

    if (needFinish) {
        FloatImage finished = applyBokehFinish(processed, df.cocAbs, params, effectiveCtx);
        if (finished.width == w && finished.height == h && !finished.empty()) {
            processed = std::move(finished);
        }
    }

    // --- Stage 5: Mix % + output sanitization (finite, RGB >= 0, alpha in [0,1]) ---
    FloatImage output(w, h);
    if (mix >= 1.0f) {
        parallelForChunks(h, numThreads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                for (int x = 0; x < w; ++x) {
                    output.at(x, y) = sanitizePixel(processed.at(x, y));
                }
            }
        });
    } else {
        parallelForChunks(h, numThreads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                for (int x = 0; x < w; ++x) {
                    const PixelF a = sanitizePixel(input.at(x, y));
                    const PixelF b = sanitizePixel(processed.at(x, y));
                    const float wa = (1.0f - mix) * a.a;
                    const float wb = mix * b.a;
                    const float alpha = wa + wb;
                    if (alpha > 0.0f) {
                        output.at(x, y) = {(a.r * wa + b.r * wb) / alpha,
                                           (a.g * wa + b.g * wb) / alpha,
                                           (a.b * wa + b.b * wb) / alpha, alpha};
                    }
                }
            }
        });
    }

    return output;
}

}  // namespace aliris
