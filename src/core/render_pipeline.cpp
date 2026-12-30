// CineIris for After Effects — Main Render Pipeline (Seat 6)
// Multi-threaded, deterministic, depth-aware two-layer optical DoF pipeline.

#include "core/render_pipeline.h"

#include "core/gather_warp.h"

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

inline bool fieldBufferValid(const ScalarField& f) {
    if (f.empty()) return false;
    const size_t expected = static_cast<size_t>(f.width) * static_cast<size_t>(f.height);
    return f.data.size() >= expected;
}

inline float fieldAt(const ScalarField& f, int x, int y, float fallback = 0.0f) {
    if (!fieldBufferValid(f) || !f.inBounds(x, y)) return fallback;
    return finiteOr(f.at(x, y), fallback);
}

// ---------------------------------------------------------------------------
// Scoped render timer for RenderStats
// ---------------------------------------------------------------------------

struct StatsScope {
    RenderStats* stats = nullptr;
    std::chrono::steady_clock::time_point start;

    explicit StatsScope(RenderStats* s)
        : stats(s), start(std::chrono::steady_clock::now()) {
        // Reset every RenderStats member at entry, even on failure or early exit.
        if (stats) *stats = RenderStats{};
    }

    ~StatsScope() {
        if (stats) {
            const auto end = std::chrono::steady_clock::now();
            stats->elapsedMs = std::chrono::duration<double, std::milli>(end - start).count();
        }
    }
};

// Disjoint wall-time stage measurement using a monotonic clock; stages execute
// sequentially so fields never overlap and sum to <= elapsedMs (residual = Mix/alloc).
template <typename Fn>
void runTimedStage(RenderStats* stats, double RenderStats::*field, Fn&& fn) {
    if (!stats) {
        fn();
        return;
    }
    const auto t0 = std::chrono::steady_clock::now();
    fn();
    const auto t1 = std::chrono::steady_clock::now();
    stats->*field += std::chrono::duration<double, std::milli>(t1 - t0).count();
}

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

struct PreparedSampleSet {
    std::vector<PupilTap> taps;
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
        out.taps.push_back({{0.0f, 0.0f}, 1.0f, 0.0f});
        out.apertureSampleCount = 0;
        return out;
    }

    // Chief-ray (center) tap: fills the ~0.5/N pupil area inside the innermost Vogel ring
    // so single-pixel point sources never leave a dark pinhole at their bokeh center.
    const double centerShare = 0.5 / (static_cast<double>(n) + 0.5);
    const double ringScale = (1.0 - centerShare) / sumW;
    out.taps.push_back({{0.0f, 0.0f}, static_cast<float>(centerShare), 0.0f});
    for (int i = 0; i < n; ++i) {
        const Vec2 uv = uvs[static_cast<size_t>(i)];
        const float radius = std::min(1.0f, std::hypot(uv.x, uv.y));
        out.taps.push_back({uv,
                            static_cast<float>(static_cast<double>(weights[static_cast<size_t>(i)]) * ringScale),
                            radius});
    }
    return out;
}

// ---------------------------------------------------------------------------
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


// ---------------------------------------------------------------------------
// Public entry point
// ---------------------------------------------------------------------------

// Uniform dispatch eligibility of aperture taps and bounded optical settings.
bool uniformSettingsAndTapsValid(const IrisParams& params,
                                 const std::vector<PupilTap>& taps,
                                 float uniformRadiusPx) {
    if (taps.empty() || taps.size() > 4096u) return false;
    if (!std::isfinite(uniformRadiusPx) || uniformRadiusPx < 0.5f || uniformRadiusPx > 1.0e5f) {
        return false;
    }
    if (!(params.swirl == 0.0f) || !(params.coma == 0.0f) || !(params.astigmatism == 0.0f) ||
        !(params.catEyeVignette == 0.0f) || !(params.bokehCA == 0.0f)) {
        return false;
    }
    if (!std::isfinite(params.highlightGain) || params.highlightGain < 0.0f || params.highlightGain > 8.0f) {
        return false;
    }
    if (!std::isfinite(params.anamorphicRatio) || params.anamorphicRatio < 0.1f ||
        params.anamorphicRatio > 10.0f) {
        return false;
    }
    if (!std::isfinite(params.opticCenterX) || !std::isfinite(params.opticCenterY)) return false;

    for (const PupilTap& t : taps) {
        if (!std::isfinite(t.uv.x) || !std::isfinite(t.uv.y)) return false;
        if (std::hypot(t.uv.x, t.uv.y) > 2.0f) return false;
        if (!std::isfinite(t.weight) || t.weight < 0.0f || t.weight > 1.0f) return false;
    }
    return true;
}

bool activeLensOptics(const IrisParams& params) {
    return (std::isfinite(params.streakAmount) && params.streakAmount > 0.0f) ||
           (std::isfinite(params.ghostAmount) && params.ghostAmount > 0.0f) ||
           (std::isfinite(params.veilAmount) && params.veilAmount > 0.0f) ||
           (std::isfinite(params.vignetteStops) && params.vignetteStops > 0.0f);
}

bool activeFilmFinish(const IrisParams& params) {
    return (std::isfinite(params.halationAmount) && params.halationAmount > 0.0f) ||
           (std::isfinite(params.grainAmount) && params.grainAmount > 0.0f) ||
           (std::isfinite(params.rolloff) && params.rolloff > 0.0f) ||
           (std::isfinite(params.blackPoint) && params.blackPoint != 0.0f) ||
           (params.barsAspect != BarsAspect::Off);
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
    if (!(effectiveCtx.downsampleAspect > 0.0f) || !std::isfinite(effectiveCtx.downsampleAspect)) {
        effectiveCtx.downsampleAspect = 1.0f;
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
    const bool needOptics = activeLensOptics(params);
    const bool needFilm = activeFilmFinish(params);

    // Fast path: zero blur radius and no whole-frame lens/breathing/finish/optics/film
    // effect. Pupil profile alone cannot activate zero blur; active v2 post stages run.
    if (noBlur && !needLensWarp && !needBreathing && !needFinish && !needOptics && !needFilm) {
        FloatImage out = input;
        for (PixelF& p : out.pixels) p = sanitizePixel(p);
        return out;
    }

    DepthFocusOutput df;
    float maxBgCoC = 0.0f;
    float maxFgCoC = 0.0f;
    bool uniformCandidate = false;
    float uniformCoCRadius = 0.0f;
    bool useFgLayer = false;
    ScalarField fgMaxRadius(w, h, 0.0f);

    runTimedStage(outStats, &RenderStats::depthMs, [&]() {
        // --- Stage 1: Depth & Circle of Confusion (Seat 1) ---
        if (noBlur) {
            df.normalizedDepth = ScalarField(w, h, 0.5f);
            df.cocSigned = ScalarField(w, h, 0.0f);
            df.cocAbs = ScalarField(w, h, 0.0f);
            df.fgSpreadWeight = ScalarField(w, h, 0.0f);
        } else {
            df = computeDepthAndCoC(input, external.depthLayer, params, effectiveCtx);
        }

        // Scan CoC extents to decide which layers are needed and classify exact
        // uniform positive-depth / opaque frames during the same pass.
        const float maxSearchRadius = static_cast<float>(std::max(w, h));
        const bool fieldsOk =
            fieldBufferValid(df.cocSigned) && fieldBufferValid(df.cocAbs) &&
            fieldBufferValid(df.normalizedDepth) &&
            df.cocSigned.width == w && df.cocSigned.height == h &&
            df.cocAbs.width == w && df.cocAbs.height == h &&
            df.normalizedDepth.width == w && df.normalizedDepth.height == h;

        const float dRef = fieldsOk ? df.normalizedDepth.at(0, 0) : 0.0f;
        const float sRef = fieldsOk ? df.cocSigned.at(0, 0) : 0.0f;
        const float aRef = fieldsOk ? df.cocAbs.at(0, 0) : 0.0f;

        struct ScanAccum {
            float maxBg = 0.0f;
            float maxFg = 0.0f;
            bool uniDepth = true;
            bool uniCoC = true;
            bool opaque = true;
            bool saneRgb = true;
        };
        ScanAccum globalScan;
        std::mutex scanMutex;

        if (fieldsOk) {
            parallelForChunks(h, numThreads, [&](int y0, int y1) {
                ScanAccum local;
                for (int y = y0; y < y1; ++y) {
                    const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
                    for (int x = 0; x < w; ++x) {
                        const size_t i = row + static_cast<size_t>(x);
                        const float s = fieldAt(df.cocSigned, x, y, 0.0f);
                        const float a = std::max(0.0f, fieldAt(df.cocAbs, x, y, std::fabs(s)));
                        const float bg = (s >= 0.0f) ? a : 0.0f;
                        const float fg = (s < 0.0f) ? a : 0.0f;
                        if (bg > local.maxBg) local.maxBg = bg;
                        if (fg > local.maxFg) local.maxFg = fg;

                        if (local.uniDepth) {
                            const float dv = df.normalizedDepth.data[i];
                            local.uniDepth = (dv == dRef) && std::isfinite(dRef) && dRef > 0.0f;
                        }
                        if (local.uniCoC) {
                            const float sv = df.cocSigned.data[i];
                            const float av = df.cocAbs.data[i];
                            local.uniCoC = (sv == sRef) && (av == aRef) &&
                                           std::isfinite(sRef) && std::isfinite(aRef) &&
                                           sRef >= 0.5f && aRef >= 0.5f && sRef == aRef;
                        }
                        if (local.opaque || local.saneRgb) {
                            const PixelF& px = input.pixels[i];
                            if (local.opaque) local.opaque = (px.a == 1.0f);
                            if (local.saneRgb) {
                                local.saneRgb =
                                    std::isfinite(px.r) && px.r >= 0.0f && px.r <= 65504.0f &&
                                    std::isfinite(px.g) && px.g >= 0.0f && px.g <= 65504.0f &&
                                    std::isfinite(px.b) && px.b >= 0.0f && px.b <= 65504.0f;
                            }
                        }
                    }
                }
                std::lock_guard<std::mutex> lk(scanMutex);
                globalScan.maxBg = std::max(globalScan.maxBg, local.maxBg);
                globalScan.maxFg = std::max(globalScan.maxFg, local.maxFg);
                globalScan.uniDepth = globalScan.uniDepth && local.uniDepth;
                globalScan.uniCoC = globalScan.uniCoC && local.uniCoC;
                globalScan.opaque = globalScan.opaque && local.opaque;
                globalScan.saneRgb = globalScan.saneRgb && local.saneRgb;
            });
        } else {
            globalScan.maxBg = 0.0f;
            globalScan.maxFg = 0.0f;
            globalScan.uniDepth = globalScan.uniCoC = globalScan.opaque = globalScan.saneRgb = false;
        }

        maxBgCoC = std::min(globalScan.maxBg, maxSearchRadius);
        maxFgCoC = std::min(globalScan.maxFg, maxSearchRadius);
        useFgLayer = params.spreadForeground && (maxFgCoC >= 0.5f);
        uniformCandidate = fieldsOk && globalScan.uniDepth && globalScan.uniCoC &&
                           globalScan.opaque && globalScan.saneRgb && !useFgLayer &&
                           (maxFgCoC < 0.5f) && (maxBgCoC >= 0.5f) && sRef >= 0.5f && aRef >= 0.5f;
        uniformCoCRadius = aRef;

        if (!noBlur && useFgLayer) {
            ScalarField fgRadius(w, h, 0.0f);
            parallelForChunks(h, numThreads, [&](int y0, int y1) {
                for (int y = y0; y < y1; ++y) {
                    for (int x = 0; x < w; ++x) {
                        const float s = fieldAt(df.cocSigned, x, y, 0.0f);
                        const float a = std::max(0.0f, fieldAt(df.cocAbs, x, y, std::fabs(s)));
                        fgRadius.at(x, y) = (s < 0.0f) ? a : 0.0f;
                    }
                }
            });
            const int dilateR = std::min(static_cast<int>(std::ceil(maxFgCoC)),
                                         static_cast<int>(maxSearchRadius));
            fgMaxRadius = dilateMaxSeparable(fgRadius, dilateR, numThreads);
        }
    });

    const bool anyBlur = (maxBgCoC >= 0.5f) || (maxFgCoC >= 0.5f);

    FloatImage dofImage(w, h);
    if (!anyBlur) {
        dofImage = input;
    } else {
        // --- Stage 2: Aperture sample sets (Seat 2 + Seat 5 pupil energy) ---
        PreparedSampleSet bgSamples;
        PreparedSampleSet fgSamples;
        runTimedStage(outStats, &RenderStats::pupilMs, [&]() {
            bgSamples = prepareSampleSet(sampleCount, params, external.apertureLayer, false);
            fgSamples = (useFgLayer || maxFgCoC >= 0.5f)
                            ? prepareSampleSet(sampleCount, params, external.apertureLayer, true)
                            : bgSamples;
        });
        if (outStats) {
            outStats->samplesUsed = bgSamples.apertureSampleCount;
        }

        // --- Stage 3: Uniform dispatch (B) or variable-depth gather (A) ---
        runTimedStage(outStats, &RenderStats::gatherMs, [&]() {
            bool dispatchedUniform = false;
            if (uniformCandidate && !noBlur &&
                uniformSettingsAndTapsValid(params, bgSamples.taps, uniformCoCRadius)) {
                FloatImage uniformOut(w, h);
                gatherUniformOpaque(input, uniformOut, bgSamples.taps, uniformCoCRadius,
                                    params, numThreads);
                if (uniformOut.width == w && uniformOut.height == h &&
                    uniformOut.pixels.size() == static_cast<size_t>(w) * static_cast<size_t>(h)) {
                    dofImage = std::move(uniformOut);
                    dispatchedUniform = true;
                    if (outStats) outStats->usedUniformGather = true;
                }
            }

            if (!dispatchedUniform) {
                detail::gather::renderVariableGather(
                    input, df, bgSamples.taps, fgSamples.taps, params, useFgLayer,
                    fgMaxRadius, dofImage, numThreads, false);
            }
        });
    }

    // --- Stage 4: Post-DoF optical chain (v1 warp -> breathing -> finish -> C -> D) ---
    FloatImage processed = std::move(dofImage);
    runTimedStage(outStats, &RenderStats::finishMs, [&]() {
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

        applyLensOptics(processed, params, effectiveCtx);
        applyFilmFinish(processed, params, effectiveCtx);
    });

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
