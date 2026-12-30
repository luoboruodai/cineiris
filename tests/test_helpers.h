#pragma once
// KinoLens — Shared lightweight test harness and parity fixtures
// Used by tests/test_*.cpp across all swarm seats. No external test framework needed.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include "core/iris_param_spec.h"
#include "core/iris_types.h"
#include "core/module_interfaces.h"

namespace aliris_test {

inline int& failureCount() {
    static int failures = 0;
    return failures;
}

inline int& checkCount() {
    static int checks = 0;
    return checks;
}

#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++::aliris_test::checkCount();                                                 \
        if (!(cond)) {                                                                 \
            ++::aliris_test::failureCount();                                           \
            std::fprintf(stderr, "[FAIL] %s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
        }                                                                              \
    } while (0)

#define CHECK_NEAR(actual, expected, tol)                                              \
    do {                                                                               \
        ++::aliris_test::checkCount();                                                 \
        double _a = static_cast<double>(actual);                                       \
        double _e = static_cast<double>(expected);                                     \
        double _t = static_cast<double>(tol);                                          \
        if (!(std::fabs(_a - _e) <= _t)) {                                             \
            ++::aliris_test::failureCount();                                           \
            std::fprintf(stderr, "[FAIL] %s:%d: CHECK_NEAR(%s=%.6f, %s=%.6f, tol=%.6f)\n", \
                         __FILE__, __LINE__, #actual, _a, #expected, _e, _t);          \
        }                                                                              \
    } while (0)

#define TEST_SUMMARY(suiteName)                                                        \
    (std::printf("[%s] checks=%d failures=%d\n", suiteName,                            \
                 ::aliris_test::checkCount(), ::aliris_test::failureCount()),          \
     (::aliris_test::failureCount() == 0 ? 0 : 1))

// Synthetic scene: sharp black background + grid of bright point lights (for bokeh shape inspection).
inline aliris::FloatImage makePointLightGrid(int w, int h, int spacing = 24, float intensity = 4.0f) {
    aliris::FloatImage img(w, h, {0.02f, 0.02f, 0.03f, 1.0f});
    for (int y = spacing / 2; y < h; y += spacing) {
        for (int x = spacing / 2; x < w; x += spacing) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (img.inBounds(x + dx, y + dy)) {
                        float falloff = (dx == 0 && dy == 0) ? 1.0f : 0.5f;
                        img.at(x + dx, y + dy) = {intensity * falloff, intensity * falloff, intensity * falloff, 1.0f};
                    }
                }
            }
        }
    }
    return img;
}

// Synthetic scene: horizontal depth ramp (0..1 encoded in RGB gray).
inline aliris::FloatImage makeHorizontalDepthRamp(int w, int h, bool invert = false) {
    aliris::FloatImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float t = (w > 1) ? static_cast<float>(x) / static_cast<float>(w - 1) : 0.5f;
            if (invert) t = 1.0f - t;
            img.at(x, y) = {t, t, t, 1.0f};
        }
    }
    return img;
}

// Synthetic scene: sharp foreground rectangle over textured background.
inline aliris::FloatImage makeForegroundSilhouette(int w, int h) {
    aliris::FloatImage img(w, h, {0.15f, 0.35f, 0.65f, 1.0f});
    const int x0 = w / 4, x1 = 3 * w / 4;
    const int y0 = h / 4, y1 = 3 * h / 4;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (img.inBounds(x, y)) img.at(x, y) = {0.9f, 0.25f, 0.15f, 1.0f};
        }
    }
    return img;
}

inline float averageLuminance(const aliris::FloatImage& img) {
    if (img.empty()) return 0.0f;
    double sum = 0.0;
    for (const auto& p : img.pixels) {
        sum += 0.2126 * p.r + 0.7152 * p.g + 0.0722 * p.b;
    }
    return static_cast<float>(sum / static_cast<double>(img.pixels.size()));
}

inline bool allFinite(const aliris::FloatImage& img) {
    for (const auto& p : img.pixels) {
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b) || !std::isfinite(p.a)) {
            return false;
        }
    }
    return true;
}

// ============================================================================
// Shared CLI scenes, raw float32 interchange format, and v1<->v2 parity fixtures
// ============================================================================

// ScenePair: color + external depth buffer. Kept byte-identical in construction
// to the v1 CLI so v1 and v2 invocations are apples-to-apples.
struct ScenePair {
    aliris::FloatImage color;
    aliris::FloatImage depth;
};

inline ScenePair makeFlatBokehScene(int w, int h) {
    ScenePair s;
    s.color = makePointLightGrid(w, h, std::max(16, w / 10), 4.5f);
    for (int y = 0; y < h; ++y) {
        const float fy = static_cast<float>(y) / static_cast<float>(std::max(1, h - 1));
        for (int x = 0; x < w; ++x) {
            const float fx = static_cast<float>(x) / static_cast<float>(std::max(1, w - 1));
            aliris::PixelF& p = s.color.at(x, y);
            p.r += 0.015f + 0.03f * fx;
            p.g += 0.020f + 0.02f * fy;
            p.b += 0.035f + 0.03f * (1.0f - fx);
        }
    }
    s.depth = aliris::FloatImage(w, h, {0.92f, 0.92f, 0.92f, 1.0f});
    return s;
}

inline ScenePair makeCompositeDepthScene(int w, int h) {
    ScenePair s;
    s.color = makePointLightGrid(w, h, std::max(18, w / 9), 4.0f);
    s.depth = makeHorizontalDepthRamp(w, h, false);

    const aliris::FloatImage silhouette = makeForegroundSilhouette(w, h);
    const int x0 = w / 5;
    const int x1 = w / 2;
    const int y0 = h / 5;
    const int y1 = 4 * h / 5;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (!s.color.inBounds(x, y)) continue;
            s.color.at(x, y) = silhouette.at(x, y);
            s.depth.at(x, y) = {0.06f, 0.06f, 0.06f, 1.0f};
        }
    }

    const int step = std::max(20, h / 4);
    for (int y = step / 2; y < h; y += step) {
        const int x = static_cast<int>(0.16f * static_cast<float>(w));
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (s.color.inBounds(x + dx, y + dy)) {
                    const float falloff = (dx == 0 && dy == 0) ? 5.0f : 2.5f;
                    s.color.at(x + dx, y + dy) = {falloff, falloff * 0.92f, falloff * 0.80f, 1.0f};
                    s.depth.at(x + dx, y + dy) = {0.04f, 0.04f, 0.04f, 1.0f};
                }
            }
        }
    }
    return s;
}

inline ScenePair makeBreathingGridScene(int w, int h) {
    ScenePair s;
    s.color = aliris::FloatImage(w, h, {0.06f, 0.07f, 0.09f, 1.0f});
    s.depth = makeHorizontalDepthRamp(w, h, false);

    const int gridStep = std::max(12, std::min(w, h) / 8);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const bool onGrid = (x % gridStep == 0) || (y % gridStep == 0);
            const bool onBorder = (x < 3 || x >= w - 3 || y < 3 || y >= h - 3);
            const float dx = (static_cast<float>(x) - 0.5f * static_cast<float>(w)) / (0.25f * static_cast<float>(h));
            const float dy = (static_cast<float>(y) - 0.5f * static_cast<float>(h)) / (0.25f * static_cast<float>(h));
            const float r = std::sqrt(dx * dx + dy * dy);
            const bool onRing = std::fabs(r - 1.0f) < 0.06f;

            aliris::PixelF& p = s.color.at(x, y);
            if (onBorder) {
                p = {0.95f, 0.85f, 0.20f, 1.0f};
            } else if (onRing) {
                p = {0.20f, 0.90f, 0.95f, 1.0f};
            } else if (onGrid) {
                p = {0.55f, 0.60f, 0.70f, 1.0f};
            }
        }
    }
    return s;
}

inline ScenePair makeHdrStressScene(int w, int h) {
    ScenePair s;
    s.color = aliris::FloatImage(w, h, {0.02f, 0.025f, 0.04f, 1.0f});
    s.depth = makeHorizontalDepthRamp(w, h, false);

    const int cols = 8;
    const int rows = 5;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const float cx = (0.09f + 0.82f * static_cast<float>(c) / static_cast<float>(cols - 1)) * static_cast<float>(w);
            const float cy = (0.13f + 0.74f * static_cast<float>(r) / static_cast<float>(rows - 1)) * static_cast<float>(h);
            const float intensity = 5.0f + 4.0f * static_cast<float>((r + c) % 3) / 2.0f;
            const int ix = static_cast<int>(std::lround(cx));
            const int iy = static_cast<int>(std::lround(cy));
            const int rad = std::max(2, std::min(w, h) / 45);
            for (int dy = -rad; dy <= rad; ++dy) {
                for (int dx = -rad; dx <= rad; ++dx) {
                    if (!s.color.inBounds(ix + dx, iy + dy)) continue;
                    const float fall = (dx == 0 && dy == 0) ? 1.0f : 0.55f;
                    s.color.at(ix + dx, iy + dy) = {
                        intensity * fall, intensity * 0.94f * fall, intensity * 0.82f * fall, 1.0f};
                }
            }
        }
    }

    for (int y = 0; y < h; ++y) {
        const float fy = static_cast<float>(y) / static_cast<float>(std::max(1, h - 1));
        for (int x = 0; x < w; ++x) {
            const float fx = static_cast<float>(x) / static_cast<float>(std::max(1, w - 1));
            aliris::PixelF& p = s.color.at(x, y);
            p.r += 0.02f + 0.06f * fx;
            p.g += 0.02f + 0.04f * fy;
            p.b += 0.04f + 0.07f * (1.0f - fx);
        }
    }

    const int x0 = w / 3, x1 = x0 + std::max(8, w / 5);
    const int y0 = h / 3, y1 = y0 + std::max(8, h / 3);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (!s.color.inBounds(x, y)) continue;
            s.color.at(x, y) = {0.85f, 0.30f, 0.20f, 1.0f};
            s.depth.at(x, y) = {0.18f, 0.18f, 0.18f, 1.0f};
        }
    }
    return s;
}

inline aliris::RenderContext makeCliRenderContext(const aliris::FloatImage& img,
                                                  const aliris::IrisParams& params,
                                                  float pixelAspect = 1.0f,
                                                  float downsampleAspect = 1.0f,
                                                  uint32_t randomSeed = 0xA11715u) {
    aliris::RenderContext ctx;
    ctx.width = img.width;
    ctx.height = img.height;
    ctx.pixelAspect = pixelAspect;
    ctx.qualitySamples = aliris::samplesForQuality(params.quality);
    ctx.randomSeed = randomSeed;
#ifdef KINOLENS_V2
    ctx.downsampleAspect = downsampleAspect;
#else
    (void)downsampleAspect;
#endif
    return ctx;
}

enum class CliFixtureKind { SinglePass, BreathingStitch };

struct CliFixture {
    std::string stem;              // Filename without extension, e.g. "02_round_bokeh"
    CliFixtureKind kind = CliFixtureKind::SinglePass;
    aliris::FloatImage input;
    aliris::FloatImage depth;
    aliris::FloatImage aperture;
    bool hasDepth = false;
    bool hasAperture = false;
    aliris::IrisParams params;
    aliris::IrisParams paramsFar{}; // Used only by BreathingStitch
    float pixelAspect = 1.0f;
    float downsampleAspect = 1.0f;
    uint32_t randomSeed = 0xA11715u;
    bool exact = false;            // Identity / Mix 0 / diagnostic views
};

struct CliFixtureRender {
    aliris::FloatImage image;
    aliris::RenderStats stats{};
    std::vector<aliris::RenderStats> passStats;
};

inline CliFixtureRender renderCliFixture(const CliFixture& f) {
    namespace al = aliris;
    using namespace aliris;
    CliFixtureRender out;
    const ExternalInputs ext{f.hasDepth ? &f.depth : nullptr,
                             f.hasAperture ? &f.aperture : nullptr};
    if (f.kind == CliFixtureKind::SinglePass) {
        const RenderContext ctx = makeCliRenderContext(f.input, f.params, f.pixelAspect,
                                                       f.downsampleAspect, f.randomSeed);
        out.image = al::renderIrisFrame(f.input, ext, f.params, ctx, &out.stats);
        out.passStats.push_back(out.stats);
        return out;
    }

    RenderStats statsNear{}, statsFar{};
    const RenderContext ctxNear = makeCliRenderContext(f.input, f.params, f.pixelAspect,
                                                       f.downsampleAspect, f.randomSeed);
    const RenderContext ctxFar = makeCliRenderContext(f.input, f.paramsFar, f.pixelAspect,
                                                      f.downsampleAspect, f.randomSeed);
    FloatImage imgNear = al::renderIrisFrame(f.input, ext, f.params, ctxNear, &statsNear);
    FloatImage imgFar = al::renderIrisFrame(f.input, ext, f.paramsFar, ctxFar, &statsFar);

    const int W = f.input.width, H = f.input.height;
    FloatImage stitched(W, H, {0.0f, 0.0f, 0.0f, 1.0f});
    const int mid = W / 2;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (x == mid || x == mid - 1) {
                stitched.at(x, y) = {1.0f, 1.0f, 1.0f, 1.0f};
            } else if (x < mid) {
                stitched.at(x, y) = imgNear.sampleBilinear(static_cast<float>(x) * 2.0f, static_cast<float>(y));
            } else {
                stitched.at(x, y) = imgFar.sampleBilinear(static_cast<float>(x - mid) * 2.0f, static_cast<float>(y));
            }
        }
    }
    out.image = std::move(stitched);
    out.stats.samplesUsed = statsNear.samplesUsed + statsFar.samplesUsed;
    out.stats.elapsedMs = statsNear.elapsedMs + statsFar.elapsedMs;
    out.passStats.push_back(statsNear);
    out.passStats.push_back(statsFar);
    return out;
}

inline aliris::IrisParams cliBaseParams(aliris::QualityLevel quality) {
    using namespace aliris;
    IrisParams p;
    p.quality = quality;
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::Normalized;
    p.rackFocus = 0.35f;
    p.blurRadiusPx = 18.0f;
    p.focusBand = 0.03f;
    p.highlightGain = 2.0f;
    p.rimIntensity = 0.45f;
    p.bloomAmount = 0.12f;
    p.mixPercent = 100.0f;
    return p;
}

// Original 12 CLI cases with exact v1 scene parameters. Order matches the v1 CLI:
// 01..09, 11, 12, then 10 (breathing stitch). If includeHdr is true, 13_hdr follows 12.
inline std::vector<CliFixture> makeOriginalCliFixtures(int w, int h, aliris::QualityLevel quality,
                                                       bool includeHdr = false) {
    using namespace aliris;
    const ScenePair flatScene = makeFlatBokehScene(w, h);
    const ScenePair compScene = makeCompositeDepthScene(w, h);
    const ScenePair gridScene = makeBreathingGridScene(w, h);

    auto make = [&](const char* stem, const FloatImage& input, const FloatImage& depth,
                    const IrisParams& p, bool exact = false) {
        CliFixture f;
        f.stem = stem;
        f.input = input;
        f.depth = depth;
        f.hasDepth = true;
        f.params = p;
        f.exact = exact;
        return f;
    };

    std::vector<CliFixture> v;
    {
        IrisParams p = cliBaseParams(quality);
        p.blurRadiusPx = 0.0f;
        p.highlightGain = 1.0f;
        p.rimIntensity = 0.0f;
        p.bloomAmount = 0.0f;
        v.push_back(make("01_identity", compScene.color, compScene.depth, p, true));
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Round;
        p.roundness = 1.0f;
        p.blurRadiusPx = 20.0f;
        v.push_back(make("02_round_bokeh", flatScene.color, flatScene.depth, p));
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Polygon;
        p.blades = 6;
        p.roundness = 0.0f;
        p.rotationDeg = 15.0f;
        p.bladeSoftness = 0.015f;
        p.blurRadiusPx = 20.0f;
        v.push_back(make("03_hex_blades", flatScene.color, flatScene.depth, p));
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Heart;
        p.rackFocus = 0.50f;
        p.focusBand = 0.06f;
        p.blurRadiusPx = 16.0f;
        p.spreadForeground = true;
        p.highlightGain = 2.4f;
        v.push_back(make("04_heart_foreground_background", compScene.color, compScene.depth, p));
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Round;
        p.swirl = 1.4f;
        p.catEyeVignette = 0.55f;
        p.rimIntensity = 0.85f;
        p.blurRadiusPx = 22.0f;
        v.push_back(make("05_petzval_swirl", flatScene.color, flatScene.depth, p));
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Round;
        p.coma = 32.0f;
        p.blurRadiusPx = 18.0f;
        v.push_back(make("06_coma_positive", flatScene.color, flatScene.depth, p));
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Round;
        p.coma = -32.0f;
        p.blurRadiusPx = 18.0f;
        v.push_back(make("07_coma_negative", flatScene.color, flatScene.depth, p));
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Round;
        p.astigmatism = 30.0f;
        p.rimIntensity = 0.6f;
        p.blurRadiusPx = 20.0f;
        v.push_back(make("08_astigmatism", flatScene.color, flatScene.depth, p));
    }
    {
        IrisParams p = cliBaseParams(quality);
        applyLensPreset(LensPreset::Anamorphic40, p);
        p.quality = quality;
        p.depthSource = DepthSource::ExternalLayer;
        p.depthMode = DepthMode::Normalized;
        p.rackFocus = 0.35f;
        p.blurRadiusPx = 20.0f;
        p.anamorphicRatio = 2.0f;
        p.highlightGain = 2.2f;
        v.push_back(make("09_anamorphic", flatScene.color, flatScene.depth, p));
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.rackFocus = 0.50f;
        p.blurRadiusPx = 24.0f;
        p.displayMode = DisplayMode::CoC;
        v.push_back(make("11_coc_debug", compScene.color, compScene.depth, p, true));
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Polygon;
        p.blades = 6;
        p.roundness = 0.15f;
        p.rotationDeg = 15.0f;
        p.displayMode = DisplayMode::Aperture;
        v.push_back(make("12_aperture_preview", flatScene.color, flatScene.depth, p, true));
    }
    if (includeHdr) {
        const ScenePair hdr = makeHdrStressScene(w, h);
        IrisParams p;
        applyLensPreset(LensPreset::Anamorphic40, p);
        p.quality = quality;
        p.depthSource = DepthSource::ExternalLayer;
        p.depthMode = DepthMode::Normalized;
        p.rackFocus = 0.25f;
        p.blurRadiusPx = 20.0f;
        p.anamorphicRatio = 2.0f;
        p.highlightGain = 2.0f;
        p.bloomAmount = 0.35f;
        p.mixPercent = 100.0f;
        v.push_back(make("13_hdr_anamorphic_32f", hdr.color, hdr.depth, p));
    }
    {
        IrisParams pNear = cliBaseParams(quality);
        pNear.depthSource = DepthSource::FlatPlane;
        pNear.blurRadiusPx = 0.0f;
        pNear.highlightGain = 1.0f;
        pNear.rimIntensity = 0.0f;
        pNear.bloomAmount = 0.0f;
        pNear.breathingEnabled = true;
        pNear.breathingAmount = 0.35f;
        pNear.breathingX = 1.0f;
        pNear.breathingY = 1.0f;
        pNear.focusNearM = 0.85f;
        pNear.focusFarM = 8.0f;
        pNear.focusDistanceM = pNear.focusNearM;
        pNear.rackFocus = 0.0f;

        IrisParams pFar = pNear;
        pFar.focusDistanceM = pFar.focusFarM;
        pFar.rackFocus = 1.0f;

        CliFixture f = make("10_breathing_near_vs_far", gridScene.color, gridScene.depth, pNear);
        f.kind = CliFixtureKind::BreathingStitch;
        f.paramsFar = pFar;
        v.push_back(std::move(f));
    }
    return v;
}

// 16-step focus rack (rackFocus 0.05 -> 0.85) over a hard depth cliff with bright
// edge highlights. Fixed 160x90 intrinsic size; v1/v2-compatible IrisParams fields only,
// so both the frozen v1 harness and v2 produce matching rack_00..rack_15 fixtures.
inline std::vector<CliFixture> makeRackParityFixtures(aliris::QualityLevel quality) {
    using namespace aliris;
    const int w = 160, h = 90;
    FloatImage img(w, h);
    FloatImage depth(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const bool left = x < static_cast<int>(w * 0.45f);
            const float d = left ? 0.10f : 0.90f;
            depth.at(x, y) = {d, d, d, 1.0f};
            img.at(x, y) = left ? PixelF{0.10f, 0.13f, 0.22f, 1.0f}
                                : PixelF{0.24f, 0.30f, 0.42f, 1.0f};
        }
    }
    // Sparse point highlights on both depth planes make temporal defocus changes observable.
    for (int y = 12; y < h - 8; y += 22) {
        for (int x = 14; x < w - 10; x += 24) {
            const bool left = x < static_cast<int>(w * 0.45f);
            const float k = left ? 6.0f : 8.0f;
            img.at(x, y) = {k, k * 0.92f, k * 0.80f, 1.0f};
            depth.at(x, y) = {left ? 0.10f : 0.90f, left ? 0.10f : 0.90f, left ? 0.10f : 0.90f, 1.0f};
        }
    }

    std::vector<CliFixture> out;
    out.reserve(16);
    for (int i = 0; i < 16; ++i) {
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Round;
        p.rackFocus = 0.05f + (0.85f - 0.05f) * static_cast<float>(i) / 15.0f;
        p.focusBand = 0.035f;
        p.blurRadiusPx = 20.0f;
        p.spreadForeground = true;
        CliFixture f;
        f.stem = "rack_" + std::string(i < 10 ? "0" : "") + std::to_string(i);
        f.input = img;
        f.depth = depth;
        f.hasDepth = true;
        f.params = p;
        out.push_back(std::move(f));
    }
    return out;
}

// Extended v1-compatible parity fixtures from the acceptance protocol. These
// compile against the frozen v1 headers (no KINOLENS_V2 fields referenced).
inline std::vector<CliFixture> makeExtendedParityFixtures(aliris::QualityLevel quality) {
    using namespace aliris;
    std::vector<CliFixture> out;
    auto addSingle = [&](const std::string& stem, const FloatImage& input, const FloatImage& depth,
                         const IrisParams& p, bool hasDepth = true, bool exact = false) {
        CliFixture f;
        f.stem = stem;
        f.input = input;
        f.depth = depth;
        f.hasDepth = hasDepth;
        f.params = p;
        f.exact = exact;
        out.push_back(std::move(f));
    };

    // 13b HDR anamorphic at fixed intrinsic 128x72 (always present in raw golden set).
    // Distinct stem from 13_hdr_anamorphic_32f (WxH in makeOriginalCliFixtures) so the two
    // never collide in directory dumps, manifests, or the in-process fixture lookup map.
    {
        const ScenePair hdr = makeHdrStressScene(128, 72);
        IrisParams p;
        applyLensPreset(LensPreset::Anamorphic40, p);
        p.quality = quality;
        p.depthSource = DepthSource::ExternalLayer;
        p.depthMode = DepthMode::Normalized;
        p.rackFocus = 0.25f;
        p.blurRadiusPx = 20.0f;
        p.anamorphicRatio = 2.0f;
        p.highlightGain = 2.0f;
        p.bloomAmount = 0.35f;
        addSingle("13b_hdr_anamorphic_32f_128x72", hdr.color, hdr.depth, p);
    }

    // 14 Real-like smooth gradients and soft color masses.
    {
        const int w = 128, h = 72;
        FloatImage img(w, h);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const float u = float(x) / float(w - 1), v = float(y) / float(h - 1);
                const float glow = std::exp(-((u - 0.68f) * (u - 0.68f) + (v - 0.32f) * (v - 0.32f)) / 0.018f);
                img.at(x, y) = {0.06f + 0.42f * u + 2.2f * glow,
                                0.09f + 0.26f * v + 1.6f * glow,
                                0.16f + 0.30f * (1.0f - u) + 0.9f * glow, 1.0f};
            }
        }
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Round;
        p.depthSource = DepthSource::AutoLumaGradient;
        p.rackFocus = 0.42f;
        p.swirl = 0.2f;
        p.coma = 3.5f;
        p.catEyeVignette = 0.25f;
        addSingle("14_real_like_gradient", img, img, p, false);
    }

    // 15 HDR impulse grid (isolated highlight energy / centroid probe).
    {
        const int w = 128, h = 96;
        FloatImage img(w, h, {0.01f, 0.012f, 0.016f, 1.0f});
        for (int y = 8; y < h; y += 16) {
            for (int x = 8; x < w; x += 16) {
                const float k = 4.0f + float((x + y) % 5) * 3.0f;
                img.at(x, y) = {k, k * 0.9f, k * 0.75f, 1.0f};
            }
        }
        FloatImage depth(w, h, {0.80f, 0.80f, 0.80f, 1.0f});
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Round;
        p.rackFocus = 0.30f;
        p.blurRadiusPx = 14.0f;
        p.rimIntensity = 0.5f;
        addSingle("15_impulse_grid", img, depth, p);
    }

    // 16 Fine line pairs (1 px and 2 px periods).
    {
        const int w = 127, h = 73;
        FloatImage img(w, h);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const float v = (y < h / 2) ? ((x % 2) ? 0.85f : 0.04f)
                                             : ((x % 4 < 2) ? 0.9f : 0.03f);
                img.at(x, y) = {v, v * 0.95f, v * 1.05f, 1.0f};
            }
        }
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Polygon;
        p.blades = 6;
        p.rackFocus = 0.45f;
        p.blurRadiusPx = 11.0f;
        addSingle("16_fine_line_pairs", img, img, p);
    }

    // 17 Semi-transparent silhouette including alpha=0 texels with nonzero RGB.
    {
        const int w = 130, h = 78;
        FloatImage img = makePointLightGrid(w, h, 20, 5.0f);
        FloatImage depth = makeHorizontalDepthRamp(w, h, true);
        for (int y = 10; y < h - 10; ++y) {
            for (int x = 18; x < 68; ++x) {
                const float a = float((x + y) % 5) * 0.2f;
                img.at(x, y) = {0.9f * a + 0.4f * (1.0f - a), 0.2f * a, 0.15f * a, a};
                depth.at(x, y) = {0.12f, 0.12f, 0.12f, 1.0f};
            }
        }
        IrisParams p = cliBaseParams(quality);
        p.rackFocus = 0.52f;
        p.blurRadiusPx = 18.0f;
        p.spreadForeground = true;
        addSingle("17_semi_transparent_silhouette", img, depth, p);
    }

    // 18 Off-axis optical center with combined aberrations and lens warp.
    {
        const ScenePair flat = makeFlatBokehScene(128, 72);
        IrisParams p = cliBaseParams(quality);
        p.opticCenterX = 0.18f;
        p.opticCenterY = 0.78f;
        p.swirl = 1.1f;
        p.coma = 22.0f;
        p.astigmatism = -18.0f;
        p.catEyeVignette = 0.6f;
        p.bokehCA = 0.7f;
        p.lateralCA = 4.0f;
        p.lensDistortion = 0.2f;
        addSingle("18_offaxis_center", flat.color, flat.depth, p);
    }

    // 19 Custom asymmetrical aperture map (also nonuniform PAR context).
    {
        const int w = 127, h = 81;
        FloatImage map(w, h, {0.0f, 0.0f, 0.0f, 1.0f});
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const float u = float(x) / float(w - 1) - 0.38f;
                const float v = float(y) / float(h - 1) - 0.56f;
                const float ang = std::atan2(v, u);
                const float rad = std::sqrt(u * u + v * v);
                const float lim = 0.30f + 0.08f * std::sin(3.0f * ang + 0.7f) + 0.04f * std::cos(5.0f * ang);
                const float t = std::clamp((lim - rad) * w * 0.3f, 0.0f, 1.0f);
                map.at(x, y) = {t, t, t, 1.0f};
            }
        }
        const ScenePair flat = makeFlatBokehScene(w, h);
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::CustomMap;
        p.mapScale = 1.35f;
        p.mapAngleDeg = 37.0f;
        p.anamorphicRatio = 1.4f;
        p.blurRadiusPx = 16.0f;
        CliFixture f;
        f.stem = "19_custom_asym_mask";
        f.input = flat.color;
        f.depth = flat.depth;
        f.hasDepth = true;
        f.aperture = map;
        f.hasAperture = true;
        f.params = p;
        f.pixelAspect = 1.25f;
        out.push_back(std::move(f));
    }

    // 20 / 20b Rack across a hard depth cliff (two focus positions).
    for (int side = 0; side < 2; ++side) {
        const int w = 131, h = 75;
        FloatImage img(w, h);
        FloatImage depth(w, h);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const bool left = x < w * 0.46;
                const float d = left ? 0.14f : 0.88f;
                depth.at(x, y) = {d, d, d, 1.0f};
                const float edge = std::exp(-float((x - w * 0.46) * (x - w * 0.46)) / 18.0f);
                img.at(x, y) = left ? PixelF{0.12f + 3.0f * edge, 0.15f, 0.25f, 1.0f}
                                    : PixelF{0.85f, 0.55f + 4.0f * edge, 0.22f, 1.0f};
            }
        }
        IrisParams p = cliBaseParams(quality);
        p.rackFocus = side == 0 ? 0.16f : 0.72f;
        p.focusBand = 0.04f;
        p.blurRadiusPx = 22.0f;
        p.spreadForeground = true;
        addSingle(side == 0 ? "20_depth_cliff_rack_near" : "20b_depth_cliff_rack_far", img, depth, p);
    }

    // Explicit Mix=0 and Depth debug exact-match gates.
    {
        const ScenePair comp = makeCompositeDepthScene(96, 54);
        IrisParams p = cliBaseParams(quality);
        p.mixPercent = 0.0f;
        addSingle("21_mix0", comp.color, comp.depth, p, true, true);
        p.mixPercent = 100.0f;
        p.displayMode = DisplayMode::DepthMap;
        addSingle("22_depth_debug", comp.color, comp.depth, p, true, true);
    }

    // SIMD tails / narrow / 1xN dimensions on the same pipeline.
    const int dims[][2] = {{1, 17}, {17, 1}, {3, 3}, {13, 11}, {33, 19}, {65, 37}};
    for (const auto& d : dims) {
        const ScenePair flat = makeFlatBokehScene(d[0], d[1]);
        IrisParams p = cliBaseParams(quality);
        p.quality = QualityLevel::Draft;  // Tiny geometry edge cases run 32 samples.
        p.rackFocus = 0.28f;
        p.blurRadiusPx = 7.0f;
        addSingle("dim_" + std::to_string(d[0]) + "x" + std::to_string(d[1]),
                  flat.color, flat.depth, p);
    }

    // Hostile pixel values (NaN / Inf / negative HDR) sanitized by the core.
    {
        const int w = 64, h = 40;
        FloatImage img = makePointLightGrid(w, h, 16, 4.0f);
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        img.at(5, 5) = {nan, 1.0f, 0.2f, 1.0f};
        img.at(6, 5) = {inf, -inf, 0.5f, 1.0f};
        img.at(7, 5) = {-4.0f, 2.0f, nan, 0.0f};
        img.at(8, 5) = {0.5f, nan, inf, 0.6f};
        FloatImage depth = makeHorizontalDepthRamp(w, h, false);
        depth.at(9, 5) = {nan, nan, nan, 1.0f};
        IrisParams p = cliBaseParams(quality);
        p.blurRadiusPx = 8.0f;
        addSingle("hostile_pixels", img, depth, p);
    }

    // 16-step temporal focus rack across a hard depth cliff (rack_00..rack_15).
    for (auto& f : makeRackParityFixtures(quality)) out.push_back(std::move(f));
    return out;
}

#ifdef KINOLENS_V2
// New v2-only showcase fixtures (never part of default unfiltered CLI output).
inline std::vector<CliFixture> makeV2ShowcaseFixtures(int w, int h, aliris::QualityLevel quality) {
    using namespace aliris;
    const ScenePair hdr = makeHdrStressScene(w, h);
    const ScenePair flat = makeFlatBokehScene(w, h);
    const ScenePair comp = makeCompositeDepthScene(w, h);
    std::vector<CliFixture> v;
    auto make = [&](const char* stem, const ScenePair& s, const IrisParams& p) {
        CliFixture f;
        f.stem = stem;
        f.input = s.color;
        f.depth = s.depth;
        f.hasDepth = true;
        f.params = p;
        v.push_back(std::move(f));
    };

    {
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Round;
        p.blurRadiusPx = 12.0f;
        p.streakAmount = 1.2f;
        p.streakLength = 0.20f;
        p.vignetteStops = 1.0f;
        p.flareThreshold = 0.7f;
        make("23_streak", hdr, p);
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.apertureShape = ApertureShape::Round;
        p.blurRadiusPx = 14.0f;
        p.ghostAmount = 0.85f;
        p.veilAmount = 0.30f;
        p.flareThreshold = 0.6f;
        p.coatingTint = {0.55f, 0.80f, 1.0f};
        make("24_ghosts_veil", hdr, p);
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.blurRadiusPx = 10.0f;
        p.halationAmount = 0.85f;
        p.halationRadiusPx = 12.0f;
        make("25_halation", hdr, p);
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.blurRadiusPx = 8.0f;
        p.grainAmount = 0.06f;
        p.grainSizePx = 2.0f;
        p.grainChroma = 0.40f;
        p.grainSeed = 17;
        make("26_grain", comp, p);
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.blurRadiusPx = 10.0f;
        p.rolloff = 0.85f;
        p.blackPoint = 0.03f;
        make("27_rolloff_blackpoint", hdr, p);
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.blurRadiusPx = 10.0f;
        p.grainAmount = 0.04f;
        p.barsAspect = BarsAspect::Scope239;
        make("28_letterbox_scope239", comp, p);
    }
    {
        IrisParams p;
        applyLensPreset(LensPreset::CinemaScope, p);
        p.quality = quality;
        p.depthSource = DepthSource::ExternalLayer;
        p.depthMode = DepthMode::Normalized;
        p.rackFocus = 0.35f;
        p.bloomAmount = 0.12f;
        make("29_cinemascope_preset", hdr, p);
    }
    {
        IrisParams p = cliBaseParams(quality);
        p.pupilProfile = PupilProfile::Ring;
        p.blurRadiusPx = 18.0f;
        make("30_pupil_ring", flat, p);
    }
    return v;
}
#endif  // KINOLENS_V2

// Declared typical-shot proxy fixtures from the acceptance protocol at 640x360 Standard.
inline std::vector<CliFixture> makeTypicalBenchmarkFixtures() {
    using namespace aliris;
    const ScenePair comp = makeCompositeDepthScene(640, 360);
    const ScenePair flat = makeFlatBokehScene(640, 360);
    const std::vector<CliFixture> original =
        makeOriginalCliFixtures(640, 360, QualityLevel::Standard, false);
    std::vector<CliFixture> out;
    {
        CliFixture f;
        f.stem = "typical_i_auto_composite";
        f.input = comp.color;
        f.hasDepth = false;
        IrisParams p{};  // IrisParams{} otherwise; benchmark condition is Standard.
        p.quality = QualityLevel::Standard;
        p.depthSource = DepthSource::AutoLumaGradient;
        f.params = p;
        out.push_back(std::move(f));
    }
    for (const auto& f : original) {
        if (f.stem == "04_heart_foreground_background") {
            CliFixture c = f;
            c.stem = "typical_ii_04_ramp_fg";
            out.push_back(std::move(c));
        } else if (f.stem == "03_hex_blades") {
            CliFixture c = f;
            c.stem = "typical_iii_03_r8";
            c.params.blurRadiusPx = 8.0f;
            out.push_back(std::move(c));
        }
    }
    (void)flat;
    return out;
}

// Standalone v2 optics on the 02 input with blur zero and all legacy post effects off.
#ifdef KINOLENS_V2
inline CliFixture makeOptics02InputBenchmarkFixture() {
    using namespace aliris;
    const ScenePair flat = makeFlatBokehScene(640, 360);
    CliFixture f;
    f.stem = "optics_02_input";
    f.input = flat.color;
    f.depth = flat.depth;
    f.hasDepth = true;
    IrisParams p{};
    p.quality = QualityLevel::Standard;
    p.blurRadiusPx = 0.0f;
    p.highlightGain = 1.0f;
    p.rimIntensity = 0.0f;
    p.bloomAmount = 0.0f;
    p.bloomThreshold = 0.8f;
    p.lensDistortion = 0.0f;
    p.lateralCA = 0.0f;
    p.breathingEnabled = false;
    p.streakAmount = 1.0f;
    p.ghostAmount = 0.5f;
    p.veilAmount = 0.5f;
    p.vignetteStops = 2.0f;
    p.flareThreshold = 0.8f;
    f.params = p;
    return f;
}
#endif

// --- Self-describing raw float32 RGBA format (.kraw) ---
// Header (20 bytes): 8 bytes magic "KLRW001\0", uint32 LE width, uint32 LE height,
// uint32 LE flags (bit 0 = exact required), then width*height*4 float32 LE
// in row-major RGBA order (straight scene-linear core output, pre-PPM).
inline constexpr uint32_t kRawFlagExact = 0x1u;

inline void appendU32LE(std::vector<uint8_t>& bytes, uint32_t v) {
    bytes.push_back(static_cast<uint8_t>(v & 0xFFu));
    bytes.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    bytes.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    bytes.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

inline bool appendF32LE(std::vector<uint8_t>& bytes, float f) {
    if (!std::isfinite(f)) return false;
    uint32_t u = 0;
    static_assert(sizeof(float) == sizeof(uint32_t), "float32 required");
    std::memcpy(&u, &f, sizeof(u));
    appendU32LE(bytes, u);
    return true;
}

inline bool writeRawFloatImage(const std::filesystem::path& path, const aliris::FloatImage& img,
                               uint32_t flags) {
    if (img.empty() || img.pixels.size() != static_cast<size_t>(img.width) * img.height) return false;
    std::vector<uint8_t> bytes;
    bytes.reserve(20 + img.pixels.size() * 16);
    const uint8_t magic[8] = {'K', 'L', 'R', 'W', '0', '0', '1', 0};
    bytes.insert(bytes.end(), magic, magic + 8);
    appendU32LE(bytes, static_cast<uint32_t>(img.width));
    appendU32LE(bytes, static_cast<uint32_t>(img.height));
    appendU32LE(bytes, flags);
    for (const aliris::PixelF& p : img.pixels) {
        if (!appendF32LE(bytes, p.r) || !appendF32LE(bytes, p.g) ||
            !appendF32LE(bytes, p.b) || !appendF32LE(bytes, p.a)) {
            return false;  // Raw golden files must contain finite values only.
        }
    }
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

inline uint32_t readU32LE(const std::vector<uint8_t>& b, size_t off) {
    return uint32_t(b[off]) | (uint32_t(b[off + 1]) << 8) |
           (uint32_t(b[off + 2]) << 16) | (uint32_t(b[off + 3]) << 24);
}

inline bool readRawFloatImage(const std::filesystem::path& path, aliris::FloatImage& img,
                              uint32_t& flags, std::string& err) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "cannot open " + path.string();
        return false;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() < 20 || std::memcmp(bytes.data(), "KLRW001\0", 8) != 0) {
        err = "bad KLRW001 magic/truncated header: " + path.string();
        return false;
    }
    const uint32_t w = readU32LE(bytes, 8);
    const uint32_t h = readU32LE(bytes, 12);
    flags = readU32LE(bytes, 16);
    if (w == 0 || h == 0 || w > 100000 || h > 100000 ||
        uint64_t(w) * uint64_t(h) > uint64_t(1) << 31) {
        err = "invalid dimensions in " + path.string();
        return false;
    }
    const size_t expected = 20 + static_cast<size_t>(w) * h * 16;
    if (bytes.size() != expected) {
        err = "size mismatch in " + path.string() + " got " + std::to_string(bytes.size()) +
              " expected " + std::to_string(expected);
        return false;
    }
    img = aliris::FloatImage(static_cast<int>(w), static_cast<int>(h));
    size_t off = 20;
    for (aliris::PixelF& p : img.pixels) {
        auto getF = [&]() {
            const uint32_t u = readU32LE(bytes, off);
            off += 4;
            float f = 0.0f;
            std::memcpy(&f, &u, sizeof(f));
            return f;
        };
        p.r = getF();
        p.g = getF();
        p.b = getF();
        p.a = getF();
    }
    return true;
}

}  // namespace aliris_test
