#include <cstring>
// CineIris — Seat 6 render-pipeline unit tests.
// Exercises display modes, depth-aware two-layer DoF, foreground spread,
// occlusion (no halo bleeding), mix %, determinism, and output sanitization.

#include "core/render_pipeline.h"
#include "core/gather_warp.h"
#include "test_helpers.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <mutex>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

using namespace aliris;

IrisParams makeNeutralParams() {
    IrisParams p;
    p.lensPreset = LensPreset::Custom;

    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::Normalized;
    p.focusDistanceM = 2.5f;
    p.rackFocus = 0.5f;
    p.blurRadiusPx = 16.0f;
    p.focusBand = 0.03f;
    p.depthGain = 1.0f;
    p.depthBias = 0.0f;
    p.fieldCurvature = 0.0f;
    p.spreadForeground = true;
    p.protectEdges = true;

    p.apertureShape = ApertureShape::Round;
    p.blades = 6;
    p.roundness = 1.0f;
    p.bladeOpening = 1.0f;
    p.rotationDeg = 0.0f;
    p.bladeSoftness = 0.0f;
    p.rotationOnCloseDeg = 0.0f;
    p.mapScale = 1.0f;
    p.mapAngleDeg = 0.0f;
    p.anamorphicRatio = 1.0f;

    p.swirl = 0.0f;
    p.coma = 0.0f;
    p.astigmatism = 0.0f;
    p.catEyeVignette = 0.0f;
    p.bokehCA = 0.0f;
    p.lateralCA = 0.0f;
    p.lensDistortion = 0.0f;
    p.opticCenterX = 0.5f;
    p.opticCenterY = 0.5f;

    p.breathingEnabled = false;
    p.breathingAmount = 0.0f;

    p.highlightGain = 0.0f;
    p.rimIntensity = 0.0f;
    p.rimWidth = 0.1f;
    p.impression = 0.0f;
    p.onionRings = 0.0f;
    p.deakinizer = 0.0f;
    p.arcsIntensity = 0.0f;
    p.ringGlow = 0.0f;
    p.bloomAmount = 0.0f;
    p.bloomThreshold = 0.8f;
    p.bloomWarmth = 0.0f;

    p.quality = QualityLevel::Preview;
    p.displayMode = DisplayMode::Beauty;
    p.mixPercent = 100.0f;
    return p;
}

RenderContext makeCtx(int w, int h, int samples = 128) {
    RenderContext ctx;
    ctx.width = w;
    ctx.height = h;
    ctx.pixelAspect = 1.0f;
    ctx.qualitySamples = samples;
    return ctx;
}

// Depth map with a vertical split: leftVal for x < splitX, rightVal otherwise.
FloatImage makeSplitDepth(int w, int h, int splitX, float leftVal, float rightVal) {
    FloatImage d(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float v = (x < splitX) ? leftVal : rightVal;
            d.at(x, y) = {v, v, v, 1.0f};
        }
    }
    return d;
}

// Depth map matching makeForegroundSilhouette(): boxVal inside the central half, bgVal outside.
FloatImage makeBoxDepth(int w, int h, float bgVal, float boxVal) {
    FloatImage d(w, h, {bgVal, bgVal, bgVal, 1.0f});
    const int x0 = w / 4, x1 = 3 * w / 4;
    const int y0 = h / 4, y1 = 3 * h / 4;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (d.inBounds(x, y)) d.at(x, y) = {boxVal, boxVal, boxVal, 1.0f};
        }
    }
    return d;
}

bool isValidOutput(const FloatImage& img, int w, int h) {
    if (img.width != w || img.height != h) return false;
    if (img.pixels.size() != static_cast<size_t>(w) * static_cast<size_t>(h)) return false;
    if (!aliris_test::allFinite(img)) return false;
    for (const PixelF& p : img.pixels) {
        if (p.r < 0.0f || p.g < 0.0f || p.b < 0.0f) return false;
        if (p.a < 0.0f || p.a > 1.0f) return false;
    }
    return true;
}

float maxAbsDiff(const FloatImage& a, const FloatImage& b) {
    if (a.width != b.width || a.height != b.height || a.pixels.size() != b.pixels.size()) {
        return std::numeric_limits<float>::infinity();
    }
    float m = 0.0f;
    for (size_t i = 0; i < a.pixels.size(); ++i) {
        m = std::max(m, std::fabs(a.pixels[i].r - b.pixels[i].r));
        m = std::max(m, std::fabs(a.pixels[i].g - b.pixels[i].g));
        m = std::max(m, std::fabs(a.pixels[i].b - b.pixels[i].b));
        m = std::max(m, std::fabs(a.pixels[i].a - b.pixels[i].a));
    }
    return m;
}

// 1. blurRadiusPx = 0 with neutral params must be an exact identity.
void testZeroBlurIdentity() {
    const int w = 64, h = 48;
    const FloatImage input = aliris_test::makeForegroundSilhouette(w, h);
    const FloatImage depth = makeBoxDepth(w, h, 0.8f, 0.2f);

    ExternalInputs ext;
    ext.depthLayer = &depth;

    IrisParams params = makeNeutralParams();
    params.blurRadiusPx = 0.0f;

    RenderStats stats;
    const FloatImage out = renderIrisFrame(input, ext, params, makeCtx(w, h), &stats);

    CHECK(isValidOutput(out, w, h));
    CHECK_NEAR(maxAbsDiff(out, input), 0.0f, 1e-6);
    CHECK(stats.samplesUsed == 0);
    CHECK(stats.elapsedMs >= 0.0);
}

// 2. In-focus point light keeps its peak; out-of-focus point light spreads into a wide disc.
void testInFocusVsOutOfFocusPointLights() {
    const int w = 96, h = 64;
    FloatImage input(w, h, {0.0f, 0.0f, 0.0f, 1.0f});
    input.at(24, 32) = {4.0f, 4.0f, 4.0f, 1.0f};  // In-focus side (x < 48)
    input.at(72, 32) = {4.0f, 4.0f, 4.0f, 1.0f};  // Far background side (x >= 48)

    const FloatImage depth = makeSplitDepth(w, h, 48, 0.5f, 1.0f);
    ExternalInputs ext;
    ext.depthLayer = &depth;

    IrisParams params = makeNeutralParams();
    params.blurRadiusPx = 20.0f;
    params.rackFocus = 0.5f;
    params.quality = QualityLevel::Standard;

    RenderStats stats;
    const FloatImage out = renderIrisFrame(input, ext, params, makeCtx(w, h, 256), &stats);

    CHECK(isValidOutput(out, w, h));
    CHECK(stats.samplesUsed == 256);

    // In-focus light stays sharp and does not spread.
    CHECK(out.at(24, 32).r >= 3.9f);
    CHECK(out.at(29, 32).r < 1e-4f);
    CHECK(out.at(24, 27).r < 1e-4f);

    // Out-of-focus light loses its peak and spreads energy over a wide bokeh disc.
    CHECK(out.at(72, 32).r < 1.5f);
    CHECK(out.at(78, 32).r > 0.002f);
    CHECK(out.at(72, 38).r > 0.002f);

    int litPixels = 0;
    for (int y = 12; y <= 52; ++y) {
        for (int x = 52; x <= 92; ++x) {
            if (out.at(x, y).r > 0.002f) ++litPixels;
        }
    }
    CHECK(litPixels >= 40);
}

// 3. Blurry foreground silhouette bleeds softly over the sharp background when spreadForeground=true,
//    and stays contained when spreadForeground=false.
void testForegroundSilhouetteBleed() {
    const int w = 96, h = 72;
    const FloatImage input = aliris_test::makeForegroundSilhouette(w, h);
    // Box occupies x in [24, 72), y in [18, 54). Background is sharp (z = rackFocus = 0.5).
    const FloatImage depth = makeBoxDepth(w, h, 0.5f, 0.0f);
    ExternalInputs ext;
    ext.depthLayer = &depth;

    IrisParams params = makeNeutralParams();
    params.blurRadiusPx = 16.0f;
    params.spreadForeground = true;

    const FloatImage spread = renderIrisFrame(input, ext, params, makeCtx(w, h, 256));
    CHECK(isValidOutput(spread, w, h));

    // 6px outside the red box edge: red bleeds in, blue drops.
    const PixelF nearEdge = spread.at(18, 36);
    CHECK(nearEdge.r > input.at(18, 36).r + 0.07f);
    CHECK(nearEdge.b < input.at(18, 36).b - 0.05f);

    // Soft falloff: bleed decreases monotonically with distance from the silhouette.
    CHECK(spread.at(10, 36).r < nearEdge.r);
    CHECK(spread.at(2, 36).r <= spread.at(10, 36).r + 1e-4f);

    // Deep inside the foreground box the red subject is preserved.
    CHECK(spread.at(48, 36).r > 0.7f);

    // With spreadForeground = false the sharp background outside the box is untouched.
    params.spreadForeground = false;
    const FloatImage contained = renderIrisFrame(input, ext, params, makeCtx(w, h, 256));
    CHECK(isValidOutput(contained, w, h));
    CHECK_NEAR(contained.at(18, 36).r, input.at(18, 36).r, 0.02f);
    CHECK_NEAR(contained.at(18, 36).b, input.at(18, 36).b, 0.02f);
}

// 4. Depth occlusion: blurry background must not bleed over a sharp foreground silhouette,
//    and the sharp foreground must not halo into the blurry background.
void testNoHaloBleeding() {
    const int w = 96, h = 72;
    const FloatImage input = aliris_test::makeForegroundSilhouette(w, h);
    // Red box is sharp (z = rackFocus = 0.5); blue background is far and blurry (z = 1.0).
    const FloatImage depth = makeBoxDepth(w, h, 1.0f, 0.5f);
    ExternalInputs ext;
    ext.depthLayer = &depth;

    IrisParams params = makeNeutralParams();
    params.blurRadiusPx = 16.0f;

    const FloatImage out = renderIrisFrame(input, ext, params, makeCtx(w, h, 256));
    CHECK(isValidOutput(out, w, h));

    // Just inside the sharp red box: stays crisp red (no blue background wash).
    CHECK(out.at(26, 36).r > 0.85f);
    CHECK(out.at(26, 36).b < 0.20f);

    // Just outside the sharp red box, in the blurry background: stays blue (no red halo).
    CHECK(out.at(20, 36).b > out.at(20, 36).r);
    CHECK(out.at(20, 36).r < 0.35f);
}

// 5. All four display modes produce valid finite images with exact input dimensions.
void testDisplayModes() {
    const int w = 80, h = 50;
    const FloatImage input = aliris_test::makeForegroundSilhouette(w, h);
    const FloatImage depth = aliris_test::makeHorizontalDepthRamp(w, h);
    ExternalInputs ext;
    ext.depthLayer = &depth;

    const DisplayMode modes[4] = {
        DisplayMode::Beauty, DisplayMode::DepthMap, DisplayMode::CoC, DisplayMode::Aperture};

    for (DisplayMode mode : modes) {
        IrisParams params = makeNeutralParams();
        params.displayMode = mode;
        RenderStats stats;
        const FloatImage out = renderIrisFrame(input, ext, params, makeCtx(w, h), &stats);
        CHECK(isValidOutput(out, w, h));
        CHECK(stats.elapsedMs >= 0.0);

        if (mode == DisplayMode::DepthMap) {
            for (const PixelF& p : out.pixels) {
                CHECK_NEAR(p.a, 1.0f, 1e-6);
                CHECK_NEAR(p.r, p.g, 1e-6);
                CHECK_NEAR(p.g, p.b, 1e-6);
            }
        } else if (mode == DisplayMode::CoC) {
            for (const PixelF& p : out.pixels) {
                CHECK_NEAR(p.a, 1.0f, 1e-6);
            }
        }
    }
}

// 6. Mix %: 0 returns exact input, 100 returns the full effect, 50 is the linear midpoint.
void testMixPercent() {
    const int w = 96, h = 64;
    FloatImage input(w, h, {0.0f, 0.0f, 0.0f, 1.0f});
    input.at(72, 32) = {4.0f, 3.0f, 2.0f, 1.0f};
    const FloatImage depth = makeSplitDepth(w, h, 48, 0.5f, 1.0f);
    ExternalInputs ext;
    ext.depthLayer = &depth;

    IrisParams params = makeNeutralParams();
    params.blurRadiusPx = 18.0f;

    params.mixPercent = 0.0f;
    const FloatImage out0 = renderIrisFrame(input, ext, params, makeCtx(w, h, 128));
    CHECK(isValidOutput(out0, w, h));
    CHECK_NEAR(maxAbsDiff(out0, input), 0.0f, 1e-6);

    params.mixPercent = 100.0f;
    const FloatImage out100 = renderIrisFrame(input, ext, params, makeCtx(w, h, 128));
    CHECK(isValidOutput(out100, w, h));
    CHECK(maxAbsDiff(out100, input) > 0.05f);

    params.mixPercent = 50.0f;
    const FloatImage out50 = renderIrisFrame(input, ext, params, makeCtx(w, h, 128));
    CHECK(isValidOutput(out50, w, h));
    for (size_t i = 0; i < out50.pixels.size(); ++i) {
        CHECK_NEAR(out50.pixels[i].r, 0.5f * (input.pixels[i].r + out100.pixels[i].r), 1e-4);
        CHECK_NEAR(out50.pixels[i].g, 0.5f * (input.pixels[i].g + out100.pixels[i].g), 1e-4);
        CHECK_NEAR(out50.pixels[i].b, 0.5f * (input.pixels[i].b + out100.pixels[i].b), 1e-4);
        CHECK_NEAR(out50.pixels[i].a, 0.5f * (input.pixels[i].a + out100.pixels[i].a), 1e-4);
    }
}

// 7. Determinism across runs, null stats, default context, empty input, and NaN sanitization.
void testDeterminismAndEdgeCases() {
    const int w = 72, h = 54;
    const FloatImage input = aliris_test::makeForegroundSilhouette(w, h);
    const FloatImage depth = makeBoxDepth(w, h, 0.9f, 0.1f);
    ExternalInputs ext;
    ext.depthLayer = &depth;

    IrisParams params = makeNeutralParams();
    params.blurRadiusPx = 14.0f;

    const FloatImage a = renderIrisFrame(input, ext, params, makeCtx(w, h, 96));
    const FloatImage b = renderIrisFrame(input, ext, params, makeCtx(w, h, 96));
    CHECK(maxAbsDiff(a, b) == 0.0f);

    // Null stats pointer must be safe.
    const FloatImage noStats = renderIrisFrame(input, ext, params, makeCtx(w, h, 96), nullptr);
    CHECK(maxAbsDiff(a, noStats) == 0.0f);

    // Default-constructed RenderContext (zero dims / samples) resolves from input & quality.
    RenderStats defStats;
    const FloatImage defCtx = renderIrisFrame(input, ext, params, RenderContext{}, &defStats);
    CHECK(isValidOutput(defCtx, w, h));
    CHECK(defStats.samplesUsed == samplesForQuality(params.quality));

    // Empty input returns empty output without touching stats incorrectly.
    RenderStats emptyStats;
    const FloatImage emptyOut = renderIrisFrame(FloatImage(), ext, params, makeCtx(w, h), &emptyStats);
    CHECK(emptyOut.empty());
    CHECK(emptyStats.samplesUsed == 0);

    // Non-finite / negative input channels are sanitized in the output.
    FloatImage dirty = input;
    dirty.at(5, 5) = {std::numeric_limits<float>::quiet_NaN(), -1.0f,
                      std::numeric_limits<float>::infinity(), 2.0f};
    IrisParams idParams = makeNeutralParams();
    idParams.blurRadiusPx = 0.0f;
    const FloatImage cleaned = renderIrisFrame(dirty, ext, idParams, makeCtx(w, h));
    CHECK(isValidOutput(cleaned, w, h));
}

}  // namespace

void testThreadCountsAndAlpha() {
    IrisParams p = makeNeutralParams();
    FloatImage input = aliris_test::makeForegroundSilhouette(37, 23);
    const FloatImage depth = makeBoxDepth(37, 23, 0.95f, 0.05f);
    p.bokehCA = 0.5f;
    p.ringGlow = p.bloomAmount = p.onionRings = 0.5f;
    detail::setThreadCountOverride(1);
    const auto serial = renderIrisFrame(input, {&depth}, p, makeCtx(37, 23, 64));
    CHECK(isValidOutput(serial, 37, 23));
    for (int threads : {7, std::numeric_limits<int>::max(), 0}) {
        detail::setThreadCountOverride(threads);
        const auto out = renderIrisFrame(input, {&depth}, p, makeCtx(37, 23, 64));
        CHECK(out.pixels.size() == serial.pixels.size() &&
              std::memcmp(out.pixels.data(), serial.pixels.data(), serial.pixels.size() * sizeof(PixelF)) == 0);
    }
    p = makeNeutralParams();
    p.blurRadiusPx = 5;
    FloatImage edge(17, 9, {0, 500, 0, 0});
    edge.at(8, 4) = {2, 0, 0, 1};
    FloatImage plane(17, 9, {1, 1, 1, 1});
    for (float mix : {50.0f, 100.0f}) {
        p.mixPercent = mix;
        const auto out = renderIrisFrame(edge, {&plane}, p, makeCtx(17, 9, 128));
        CHECK(out.at(9, 4).a > 0);
        for (const auto& px : out.pixels) {
            if (px.a > 1e-6f) CHECK_NEAR(px.r, 2, 1e-5);
            CHECK(px.g == 0);
        }
    }
    p.blurRadiusPx = std::numeric_limits<float>::max();
    for (int w : {1, 17}) for (int h : {1, 13}) {
        FloatImage nearDepth(w, h, {0, 0, 0, 1});
        FloatImage half(w, h, {1, 0, 0, 0.5f});
        const auto out = renderIrisFrame(half, {&nearDepth}, p, makeCtx(w, h, 32));
        CHECK(isValidOutput(out, w, h));
        for (const auto& px : out.pixels) CHECK_NEAR(px.a, 0.5f, 1e-5);
    }
    edge.width = std::numeric_limits<int>::max();
    CHECK(renderIrisFrame(edge, {}, p, {}).empty());
    detail::setThreadCountOverride(0);
}

// R1. Full-stack bit-exact determinism (1 thread vs N threads) with every pipeline stage
//     active: two-layer FG/BG DoF, pupil energy, CA, aberrations, lens warp, breathing,
//     all four finish stages, and all four display modes.
void testFullStackDeterminismAcrossThreadCounts() {
    const int w = 45, h = 29;  // odd dimensions
    FloatImage input = aliris_test::makeForegroundSilhouette(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if ((x + y) % 11 == 0) input.at(x, y) = {5.0f, 4.5f, 4.0f, 0.75f};
        }
    }
    const FloatImage depth = makeBoxDepth(w, h, 0.92f, 0.08f);
    ExternalInputs ext;
    ext.depthLayer = &depth;

    IrisParams p = makeNeutralParams();
    p.apertureShape = ApertureShape::Polygon;
    p.blades = 7;
    p.roundness = 0.4f;
    p.anamorphicRatio = 1.8f;
    p.swirl = 0.9f;
    p.coma = 10.0f;
    p.astigmatism = 12.0f;
    p.catEyeVignette = 0.4f;
    p.bokehCA = 0.6f;
    p.lateralCA = 4.0f;
    p.lensDistortion = -0.15f;
    p.breathingEnabled = true;
    p.breathingAmount = 0.5f;
    p.breathingX = 1.0f;
    p.breathingY = 0.4f;
    p.highlightGain = 1.5f;
    p.rimIntensity = 0.6f;
    p.impression = -0.5f;
    p.onionRings = 0.5f;
    p.deakinizer = 0.5f;
    p.arcsIntensity = 0.5f;
    p.ringGlow = 0.5f;
    p.bloomAmount = 0.5f;
    p.bloomWarmth = 0.3f;
    p.mixPercent = 80.0f;

    for (DisplayMode mode : {DisplayMode::Beauty, DisplayMode::DepthMap,
                             DisplayMode::CoC, DisplayMode::Aperture}) {
        p.displayMode = mode;
        detail::setThreadCountOverride(1);
        const FloatImage serial = renderIrisFrame(input, ext, p, makeCtx(w, h, 48));
        CHECK(isValidOutput(serial, w, h));
        for (int threads : {2, 5, 16, std::numeric_limits<int>::max(), 0, -1}) {
            detail::setThreadCountOverride(threads);
            const FloatImage out = renderIrisFrame(input, ext, p, makeCtx(w, h, 48));
            CHECK(out.pixels.size() == serial.pixels.size());
            if (out.pixels.size() == serial.pixels.size()) {
                CHECK(std::memcmp(out.pixels.data(), serial.pixels.data(),
                                  serial.pixels.size() * sizeof(PixelF)) == 0);
            }
        }
    }
    detail::setThreadCountOverride(0);
}

// R2. All display modes on 1x1, 1xN, Nx1, and odd sizes produce valid finite output.
void testAllDisplayModesOddAndTinySizes() {
    const int dims[][2] = {{1, 1}, {1, 9}, {9, 1}, {3, 2}, {17, 13}};
    for (const auto& d : dims) {
        const int w = d[0], h = d[1];
        FloatImage input(w, h, {0.4f, 0.5f, 0.6f, 1.0f});
        input.at(w - 1, h - 1) = {3.0f, 2.0f, 1.0f, 0.5f};
        FloatImage depth(w, h, {0.9f, 0.9f, 0.9f, 1.0f});
        depth.at(0, 0) = {0.05f, 0.05f, 0.05f, 1.0f};
        ExternalInputs ext;
        ext.depthLayer = &depth;

        for (DisplayMode mode : {DisplayMode::Beauty, DisplayMode::DepthMap,
                                 DisplayMode::CoC, DisplayMode::Aperture}) {
            IrisParams p = makeNeutralParams();
            p.displayMode = mode;
            p.blurRadiusPx = 12.0f;
            p.bloomAmount = 0.3f;
            const FloatImage out = renderIrisFrame(input, ext, p, makeCtx(w, h, 32));
            CHECK(isValidOutput(out, w, h));
        }
    }
}

// R3. Off-frame optical centers must be honored (not clamped into [0, 1]) and clamped at
//     the same [-2, 3] bound used by aberrations.cpp / depth_focus.cpp / breathing.cpp.
void testOffFrameOpticCenterConsistency() {
    const int w = 64, h = 48;
    const FloatImage input = aliris_test::makePointLightGrid(w, h, 16, 3.0f);
    const FloatImage depth(w, h, {0.95f, 0.95f, 0.95f, 1.0f});
    ExternalInputs ext;
    ext.depthLayer = &depth;

    IrisParams p = makeNeutralParams();
    p.blurRadiusPx = 10.0f;
    p.swirl = 1.2f;
    p.catEyeVignette = 0.6f;
    p.coma = 12.0f;
    p.astigmatism = 15.0f;

    auto renderWithCenter = [&](float ocx) {
        IrisParams q = p;
        q.opticCenterX = ocx;
        return renderIrisFrame(input, ext, q, makeCtx(w, h, 64));
    };
    const FloatImage cNegHalf = renderWithCenter(-0.5f);
    const FloatImage cZero = renderWithCenter(0.0f);
    const FloatImage cMinus2 = renderWithCenter(-2.0f);
    const FloatImage cMinus99 = renderWithCenter(-99.0f);
    CHECK(isValidOutput(cNegHalf, w, h));
    // -0.5 is outside [0, 1]: must differ from the old clamped-to-0 behavior.
    CHECK(maxAbsDiff(cNegHalf, cZero) > 1e-4f);
    // Beyond the shared [-2, 3] bound: identical to the bound itself.
    CHECK_NEAR(maxAbsDiff(cMinus2, cMinus99), 0.0f, 1e-6);
}

// R4. CoC diagnostic view must stay visible even when blurRadiusPx is extreme (FLT_MAX).
void testCoCViewWithExtremeBlurRadius() {
    const int w = 48, h = 32;
    const FloatImage input = aliris_test::makeForegroundSilhouette(w, h);
    const FloatImage depth = makeBoxDepth(w, h, 1.0f, 0.0f);
    ExternalInputs ext;
    ext.depthLayer = &depth;

    IrisParams p = makeNeutralParams();
    p.displayMode = DisplayMode::CoC;
    p.blurRadiusPx = std::numeric_limits<float>::max();
    const FloatImage view = renderIrisFrame(input, ext, p, makeCtx(w, h, 32));
    CHECK(isValidOutput(view, w, h));
    float maxChan = 0.0f;
    for (const PixelF& px : view.pixels) {
        maxChan = std::max(maxChan, std::max(px.r, std::max(px.g, px.b)));
    }
    CHECK(maxChan > 0.05f);  // would be ~1e-33 before clamping maxR
}

// R5. Squad 6 lead check: Anamorphic 40 preset + HDR 32-bpc float input (plus bloom,
//     bokeh CA, ring glow, and heart aperture as in ae_08) must NOT crush to near-black.
void testAnamorphicPresetHdrFloatNotCrushed() {
    const int w = 96, h = 54;
    FloatImage input(w, h, {0.03f, 0.03f, 0.05f, 1.0f});
    for (int y = 6; y < h; y += 12) {
        for (int x = 6; x < w; x += 12) {
            input.at(x, y) = {6.0f, 5.0f, 4.0f, 1.0f};  // HDR specular lights
        }
    }
    for (int y = 18; y < 38; ++y) {
        for (int x = 20; x < 44; ++x) {
            input.at(x, y) = {0.85f, 0.30f, 0.20f, 1.0f};  // foreground subject
        }
    }
    const FloatImage depth = aliris_test::makeHorizontalDepthRamp(w, h);
    ExternalInputs ext;
    ext.depthLayer = &depth;

    IrisParams p;
    applyLensPreset(LensPreset::Anamorphic40, p);
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::Normalized;
    p.rackFocus = 0.475f;
    p.apertureShape = ApertureShape::Heart;
    p.bokehCA = 0.85f;
    p.ringGlow = 0.35f;
    p.bloomAmount = 0.35f;
    p.breathingEnabled = false;
    p.displayMode = DisplayMode::Beauty;

    const FloatImage out = renderIrisFrame(input, ext, p, makeCtx(w, h, 96));
    CHECK(isValidOutput(out, w, h));
    const float inMean = aliris_test::averageLuminance(input);
    const float outMean = aliris_test::averageLuminance(out);
    float maxR = 0.0f;
    for (const PixelF& px : out.pixels) maxR = std::max(maxR, px.r);
    // Energy must be preserved within a sane band (never crushed to near-black).
    CHECK(outMean > 0.5f * inMean);
    CHECK(outMean < 4.0f * inMean);
    CHECK(maxR > 0.8f);

    // Same scene with SDR-clamped input (what 16-bpc delivers) must also stay normal.
    FloatImage sdr = input;
    for (PixelF& px : sdr.pixels) {
        px.r = std::min(px.r, 1.0f);
        px.g = std::min(px.g, 1.0f);
        px.b = std::min(px.b, 1.0f);
    }
    const FloatImage outSdr = renderIrisFrame(sdr, ext, p, makeCtx(w, h, 96));
    CHECK(isValidOutput(outSdr, w, h));
    CHECK(aliris_test::averageLuminance(outSdr) > 0.5f * aliris_test::averageLuminance(sdr));
}

namespace {

bool sameBits(const FloatImage& a, const FloatImage& b) {
    return a.width == b.width && a.height == b.height &&
           a.pixels.size() == b.pixels.size() &&
           (a.pixels.empty() ||
            std::memcmp(a.pixels.data(), b.pixels.data(), a.pixels.size() * sizeof(PixelF)) == 0);
}

int meanRgbDiffCount(const FloatImage& a, const FloatImage& b, float tol) {
    int n = 0;
    for (size_t i = 0; i < a.pixels.size() && i < b.pixels.size(); ++i) {
        if (std::fabs(a.pixels[i].r - b.pixels[i].r) > tol ||
            std::fabs(a.pixels[i].g - b.pixels[i].g) > tol ||
            std::fabs(a.pixels[i].b - b.pixels[i].b) > tol) {
            ++n;
        }
    }
    return n;
}

FloatImage makeUniformBgDepth(int w, int h, float value) {
    return FloatImage(w, h, {value, value, value, 1.0f});
}

}  // namespace

// Zero blur radius must still run active v1/v2 post stages; pupil profile alone and
// Mix 0 must remain exact bypasses, and RenderStats must be reset on bypass/early exit.
void testZeroBlurPostStagesAndBypassStats() {
    const int w = 73, h = 41;
    FloatImage input(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float t = static_cast<float>(x) / static_cast<float>(w - 1);
            input.at(x, y) = {0.2f + 0.6f * t, 0.25f, 0.15f + 0.5f * t, 1.0f};
        }
    }
    for (int y = 6; y < h; y += 9) {
        for (int x = 5; x < w; x += 11) input.at(x, y) = {6.0f, 5.0f, 3.0f, 0.8f};
    }

    IrisParams base = makeNeutralParams();
    base.blurRadiusPx = 0.0f;
    base.bloomAmount = 0.0f;
    base.deakinizer = 0.0f;
    base.arcsIntensity = 0.0f;
    base.ringGlow = 0.0f;

    RenderStats stats;
    stats.samplesUsed = 999;
    stats.usedUniformGather = true;
    stats.depthMs = 42.0;
    const FloatImage identityOut = renderIrisFrame(input, {}, base, makeCtx(w, h, 64), &stats);
    CHECK(sameBits(identityOut, input));
    CHECK(stats.samplesUsed == 0 && !stats.usedUniformGather);
    CHECK(stats.depthMs == 0.0 && stats.pupilMs == 0.0 && stats.gatherMs == 0.0 && stats.finishMs == 0.0);
    CHECK(stats.elapsedMs >= 0.0);

    // Invalid input resets every stats field even on early return.
    stats.samplesUsed = 55;
    stats.usedUniformGather = true;
    stats.elapsedMs = 123.0;
    stats.gatherMs = 9.0;
    CHECK(renderIrisFrame(FloatImage(), {}, base, {}, &stats).empty());
    CHECK(stats.samplesUsed == 0 && !stats.usedUniformGather);
    CHECK(stats.depthMs == 0.0 && stats.pupilMs == 0.0 && stats.gatherMs == 0.0 &&
          stats.finishMs == 0.0 && stats.elapsedMs >= 0.0);

    // Pupil profile alone cannot activate zero blur.
    for (PupilProfile prof : {PupilProfile::Soft, PupilProfile::Ring}) {
        IrisParams p = base;
        p.pupilProfile = prof;
        const FloatImage out = renderIrisFrame(input, {}, p, makeCtx(w, h, 64));
        CHECK(sameBits(out, input));
    }

    struct PostCase { const char* name; IrisParams p; };
    IrisParams pOptics = base;
    pOptics.streakAmount = 1.0f; pOptics.streakLength = 0.2f;
    pOptics.ghostAmount = 0.5f; pOptics.veilAmount = 0.5f; pOptics.vignetteStops = 2.0f;
    IrisParams pVignetteOnly = base;
    pVignetteOnly.vignetteStops = 1.5f;
    IrisParams pHalation = base;
    pHalation.halationAmount = 0.6f; pHalation.halationRadiusPx = 6.0f;
    IrisParams pGrain = base;
    pGrain.grainAmount = 0.05f; pGrain.grainSizePx = 1.5f;
    IrisParams pTone = base;
    pTone.rolloff = 0.8f; pTone.blackPoint = 0.02f;
    IrisParams pBars = base;
    pBars.barsAspect = BarsAspect::Scope239;
    IrisParams pBloom = base;
    pBloom.bloomAmount = 0.4f;
    IrisParams pWarp = base;
    pWarp.lateralCA = 3.0f;

    const PostCase cases[] = {
        {"optics", pOptics}, {"vignette_only", pVignetteOnly}, {"halation", pHalation},
        {"grain", pGrain}, {"tone", pTone}, {"bars", pBars}, {"bloom", pBloom}, {"lateralCA", pWarp}
    };
    for (const PostCase& c : cases) {
        const FloatImage out = renderIrisFrame(input, {}, c.p, makeCtx(w, h, 64));
        CHECK(isValidOutput(out, w, h));
        CHECK(meanRgbDiffCount(input, out, 1e-4f) > 0);
        for (size_t i = 0; i < out.pixels.size(); ++i) {
            CHECK_NEAR(out.pixels[i].a, input.pixels[i].a, 1e-5f);
        }
        // Mix 0 bypasses every active post stage bit-exactly.
        IrisParams pm = c.p;
        pm.mixPercent = 0.0f;
        CHECK(sameBits(renderIrisFrame(input, {}, pm, makeCtx(w, h, 64)), input));
    }

    // downsampleAspect <= 0 or nonfinite falls back to 1; v1-only geometry ignores it.
    IrisParams pv = pVignetteOnly;
    RenderContext c1 = makeCtx(w, h, 64);
    RenderContext cBad = c1;
    cBad.downsampleAspect = 0.0f;
    RenderContext cNan = c1;
    cNan.downsampleAspect = std::numeric_limits<float>::quiet_NaN();
    CHECK(sameBits(renderIrisFrame(input, {}, pv, c1), renderIrisFrame(input, {}, pv, cBad)));
    CHECK(sameBits(renderIrisFrame(input, {}, pv, c1), renderIrisFrame(input, {}, pv, cNan)));
    RenderContext cDs2 = c1;
    cDs2.downsampleAspect = 2.0f;
    CHECK(!sameBits(renderIrisFrame(input, {}, pv, c1), renderIrisFrame(input, {}, pv, cDs2)));
    CHECK(sameBits(renderIrisFrame(input, {}, base, c1), renderIrisFrame(input, {}, base, cDs2)));
}

// Exact-guard uniform classification: identical positive depth & CoC, opaque alpha,
// sane RGB and zero field warp / bokeh CA dispatch to B; every tiny violation falls back.
void testUniformDispatchGuardExactness() {
    const int w = 96, h = 60;
    FloatImage input(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float v = 0.05f + 0.9f * static_cast<float>(x + y * w) / static_cast<float>(w * h);
            input.at(x, y) = {v, 0.5f * v + 0.1f, 0.8f * v, 1.0f};
        }
    }
    input.at(20, 15) = {4.0f, 3.0f, 2.0f, 1.0f};  // HDR below 65504
    input.at(60, 40) = {2.5f, 1.5f, 0.5f, 1.0f};

    FloatImage depth = makeUniformBgDepth(w, h, 0.85f);
    IrisParams p = makeNeutralParams();
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::Normalized;
    p.rackFocus = 0.2f;
    p.focusBand = 0.02f;
    p.blurRadiusPx = 20.0f;
    p.spreadForeground = true;
    p.protectEdges = true;
    p.highlightGain = 2.0f;
    p.bloomAmount = 0.12f;
    const RenderContext ctx = makeCtx(w, h, 64);

    RenderStats st;
    const FloatImage uni = renderIrisFrame(input, {&depth}, p, ctx, &st);
    CHECK(st.usedUniformGather);
    CHECK(st.samplesUsed == 64);
    CHECK(isValidOutput(uni, w, h));
    CHECK(meanRgbDiffCount(input, uni, 1e-4f) > (w * h) / 4);

    // Positive depth guard: depth = 0 is not > 0, and in-focus CoC = 0 is < 0.5.
    {
        FloatImage zeroDepth = makeUniformBgDepth(w, h, 0.0f);
        IrisParams pz = p;
        pz.rackFocus = 0.0f;  // CoC 0 at depth 0 -> below 0.5 threshold
        RenderStats sz;
        renderIrisFrame(input, {&zeroDepth}, pz, ctx, &sz);
        CHECK(!sz.usedUniformGather);
    }

    // Single-pixel perturbations of exact classification conditions.
    {
        FloatImage d2 = depth;
        d2.at(3, 4) = {0.8505f, 0.8505f, 0.8505f, 1.0f};
        RenderStats s;
        renderIrisFrame(input, {&d2}, p, ctx, &s);
        CHECK(!s.usedUniformGather);
        CHECK(s.samplesUsed == 64);  // still blurred via general gather
    }
    {
        FloatImage in2 = input;
        in2.at(7, 8).a = 0.999999f;
        RenderStats s;
        renderIrisFrame(in2, {&depth}, p, ctx, &s);
        CHECK(!s.usedUniformGather);
    }
    {
        FloatImage in2 = input;
        in2.at(7, 8).r = 65505.0f;  // above 65504 bound
        RenderStats s;
        renderIrisFrame(in2, {&depth}, p, ctx, &s);
        CHECK(!s.usedUniformGather);
    }
    {
        FloatImage in2 = input;
        in2.at(7, 8).g = -1e-6f;  // negative RGB
        RenderStats s;
        renderIrisFrame(in2, {&depth}, p, ctx, &s);
        CHECK(!s.usedUniformGather);
    }
    {
        FloatImage in2 = input;
        in2.at(7, 8).b = std::numeric_limits<float>::quiet_NaN();
        RenderStats s;
        renderIrisFrame(in2, {&depth}, p, ctx, &s);
        CHECK(!s.usedUniformGather);
    }
    struct KnobCase { const char* name; IrisParams p; };
    IrisParams ps = p; ps.swirl = 1e-3f;
    IrisParams pc = p; pc.coma = 1e-3f;
    IrisParams pa = p; pa.astigmatism = 1e-3f;
    IrisParams pce = p; pce.catEyeVignette = 1e-3f;
    IrisParams pbca = p; pbca.bokehCA = 1e-3f;
    IrisParams pg = p; pg.highlightGain = 9.0f;  // outside bounded [0,8] setting
    const KnobCase knobs[] = {
        {"swirl", ps}, {"coma", pc}, {"astig", pa}, {"catEye", pce},
        {"bokehCA", pbca}, {"gainBound", pg}
    };
    for (const KnobCase& k : knobs) {
        RenderStats s;
        renderIrisFrame(input, {&depth}, k.p, ctx, &s);
        CHECK(!s.usedUniformGather);
    }

    // Small uniform CoC (< 0.5 px) must not dispatch to B and reports zero prepared samples.
    {
        IrisParams pr = p;
        pr.blurRadiusPx = 0.2f;
        pr.bloomAmount = 0.0f;
        RenderStats sr;
        renderIrisFrame(input, {&depth}, pr, ctx, &sr);
        CHECK(!sr.usedUniformGather);
        CHECK(sr.samplesUsed == 0);
        CHECK(sr.pupilMs == 0.0);
    }

    // Squeezed / anamorphic uniform frames and non-Round shapes still dispatch (shape stays in taps).
    {
        IrisParams pAn = p;
        pAn.apertureShape = ApertureShape::Polygon;
        pAn.blades = 6;
        pAn.anamorphicRatio = 2.0f;
        RenderStats sa;
        renderIrisFrame(input, {&depth}, pAn, ctx, &sa);
        CHECK(sa.usedUniformGather);
    }

    // Custom bokehCA=0 but foreground negative CoC anywhere must prevent uniform dispatch.
    {
        FloatImage dFg = depth;
        for (int y = 10; y < 20; ++y)
            for (int x = 10; x < 20; ++x) dFg.at(x, y) = {0.05f, 0.05f, 0.05f, 1.0f};
        RenderStats sf;
        renderIrisFrame(input, {&dFg}, p, ctx, &sf);
        CHECK(!sf.usedUniformGather);
    }

    // Effective highlight gain parity between B dispatch and A fallback: gain 8.0 (dispatch)
    // vs gain 8.5 (rejected by setting bound, internally clamped to 8.0 by both paths).
    {
        IrisParams p8 = p;
        p8.highlightGain = 8.0f;
        p8.bloomAmount = 0.0f;
        IrisParams p85 = p8;
        p85.highlightGain = 8.5f;
        RenderStats s8, s85;
        const FloatImage o8 = renderIrisFrame(input, {&depth}, p8, ctx, &s8);
        const FloatImage o85 = renderIrisFrame(input, {&depth}, p85, ctx, &s85);
        CHECK(s8.usedUniformGather && !s85.usedUniformGather);
        const float l8 = aliris_test::averageLuminance(o8);
        const float l85 = aliris_test::averageLuminance(o85);
        CHECK(l8 > 1e-4f);
        CHECK_NEAR(l85, l8, 0.08f * l8 + 1e-3f);
    }
}

// 1 / 4 / 8 / auto and zero-worker inline fallback are bit-identical, including
// SIMD-tail sizes and full v2 post chain; SIMD also matches scalar reference closely.
void testBitIdentity1_4_8_AutoNoWorkerAndTails() {
    detail::gather::setForceScalarGatherForTest(false);
    detail::setExecutorTestMaxHelpers(-1);
    struct Dim { int w, h; };
    const Dim dims[] = {{65, 37}, {1, 19}, {23, 1}, {3, 3}, {13, 11}, {641, 359}};
    for (const Dim d : dims) {
        FloatImage input(d.w, d.h);
        for (int y = 0; y < d.h; ++y) {
            for (int x = 0; x < d.w; ++x) {
                const float t = static_cast<float>(x) / static_cast<float>(d.w);
                const float u = static_cast<float>(y) / static_cast<float>(d.h);
                const float a = (x % 9 == 0) ? 0.55f : 1.0f;
                input.at(x, y) = {0.1f + 0.7f * t, 0.2f + 0.5f * u, 0.3f + 0.3f * t * u, a};
            }
        }
        FloatImage depth(d.w, d.h);
        for (int y = 0; y < d.h; ++y) {
            for (int x = 0; x < d.w; ++x) {
                // Depth cliff + smooth ramp.
                float z = (x < d.w / 3) ? 0.12f : 0.88f - 0.3f * (static_cast<float>(y) / d.h);
                depth.at(x, y) = {z, z, z, 1.0f};
            }
        }
        IrisParams p = makeNeutralParams();
        p.quality = QualityLevel::Standard;
        p.blurRadiusPx = 14.0f;
        p.spreadForeground = true;
        p.swirl = 0.45f;
        p.coma = 8.0f;
        p.astigmatism = 6.0f;
        p.catEyeVignette = 0.35f;
        p.bokehCA = 0.4f;
        p.anamorphicRatio = 1.6f;
        p.apertureShape = ApertureShape::Polygon;
        p.blades = 7;
        p.highlightGain = 1.2f;
        p.bloomAmount = 0.08f;
        p.lensDistortion = -0.06f;
        p.lateralCA = 0.7f;
        p.grainAmount = 0.02f;
        p.rolloff = 0.4f;

        RenderContext ctx = makeCtx(d.w, d.h, 32);
        ctx.randomSeed = 12345u;
        const bool heavy = (d.w * d.h > 200000);
        const int budgets[] = {1, 4, 8, 0};
        FloatImage ref;
        for (int th : budgets) {
            detail::setThreadCountOverride(th);
            RenderStats s;
            const FloatImage out = renderIrisFrame(input, {&depth}, p, ctx, &s);
            if (th == 1) {
                ref = out;
                CHECK(!s.usedUniformGather);
                CHECK(s.samplesUsed == 32);
            } else {
                CHECK(sameBits(out, ref));
            }
            (void)heavy;
        }
        // No-worker fallback (inline spans, zero helpers leased) must also be bit-exact.
        detail::setThreadCountOverride(0);
        detail::setExecutorTestMaxHelpers(0);
        CHECK(sameBits(renderIrisFrame(input, {&depth}, p, ctx), ref));
        detail::setExecutorTestMaxHelpers(-1);

        // Scalar reference vs SIMD kernel closeness (parity sanity).
        if (d.w * d.h <= 200000 || d.w == 641) {
            detail::gather::setForceScalarGatherForTest(true);
            const FloatImage sc = renderIrisFrame(input, {&depth}, p, ctx);
            detail::gather::setForceScalarGatherForTest(false);
            CHECK(isValidOutput(sc, d.w, d.h));
            float maxD = 0.0f;
            for (size_t i = 0; i < ref.pixels.size(); ++i) {
                maxD = std::max(maxD, std::fabs(ref.pixels[i].r - sc.pixels[i].r));
                maxD = std::max(maxD, std::fabs(ref.pixels[i].g - sc.pixels[i].g));
            }
            CHECK(maxD < 0.02f);
        }
    }
    detail::setThreadCountOverride(0);
    detail::gather::setForceScalarGatherForTest(false);
    detail::setExecutorTestMaxHelpers(-1);
}

// Concurrent shuffled renders with different seeds/params, executor saturation,
// nested dispatch, first-exception propagation after drain, and stats stage bounds.
void testConcurrentShuffledAndExecutorGuarantees() {
    struct Task { IrisParams p; FloatImage input; FloatImage depth; uint32_t seed; };
    std::vector<Task> tasks;
    const int w = 53, h = 37;
    for (int k = 0; k < 8; ++k) {
        Task t;
        t.input = aliris_test::makePointLightGrid(w, h, 11, 2.0f + k);
        for (PixelF& px : t.input.pixels) px.a = (px.a * 0.9f);
        t.depth = makeBoxDepth(w, h, 0.85f - 0.05f * (k % 3), 0.15f + 0.04f * (k % 4));
        t.p = makeNeutralParams();
        t.p.blurRadiusPx = 10.0f + k;
        t.p.coma = 5.0f * ((k % 3) - 1);
        t.p.bokehCA = 0.25f;
        t.p.swirl = (k % 2) ? 0.3f : -0.2f;
        t.p.catEyeVignette = 0.2f;
        t.p.mixPercent = 70.0f + 3.0f * k;
        t.seed = 1000u + static_cast<uint32_t>(k) * 77u;
        tasks.push_back(std::move(t));
    }
    std::vector<FloatImage> expected;
    for (const Task& t : tasks) {
        RenderContext ctx = makeCtx(w, h, 32);
        ctx.randomSeed = t.seed;
        expected.push_back(renderIrisFrame(t.input, {&t.depth}, t.p, ctx));
    }

    detail::setThreadCountOverride(0);  // all concurrent callers use auto budget -> saturate pool
    for (int round = 0; round < 3; ++round) {
        std::vector<int> order(tasks.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
        std::mt19937 rng(42u + static_cast<uint32_t>(round));
        std::shuffle(order.begin(), order.end(), rng);
        std::vector<FloatImage> got(order.size());
        std::atomic<size_t> nextIdx{0};
        std::vector<std::thread> hostThreads;
        for (int t = 0; t < 6; ++t) {
            hostThreads.emplace_back([&]() {
                for (;;) {
                    const size_t slot = nextIdx.fetch_add(1);
                    if (slot >= order.size()) break;
                    const Task& tk = tasks[static_cast<size_t>(order[slot])];
                    RenderContext ctx = makeCtx(w, h, 32);
                    ctx.randomSeed = tk.seed;
                    got[slot] = renderIrisFrame(tk.input, {&tk.depth}, tk.p, ctx);
                }
            });
        }
        for (std::thread& th : hostThreads) th.join();
        for (size_t i = 0; i < order.size(); ++i) {
            CHECK(sameBits(got[i], expected[static_cast<size_t>(order[i])]));
        }
    }

    // Saturation + nested parallelForChunks + exact once-only chunk coverage.
    {
        const int count = 517;
        std::vector<int> visits(static_cast<size_t>(count), 0);
        std::atomic<int> nestedCalls{0};
        std::vector<std::thread> callers;
        std::mutex visitMu;
        for (int c = 0; c < 8; ++c) {
            callers.emplace_back([&]() {
                detail::parallelForChunks(count, 8, [&](int b, int e) {
                    // Nested call from inside an executing job must run inline, never deadlock.
                    detail::parallelForChunks(32, 4, [&](int b2, int e2) {
                        (void)b2; (void)e2;
                        nestedCalls.fetch_add(1, std::memory_order_relaxed);
                    });
                    std::lock_guard<std::mutex> lk(visitMu);
                    for (int i = b; i < e; ++i) visits[static_cast<size_t>(i)]++;
                });
            });
        }
        for (std::thread& th : callers) th.join();
        CHECK(nestedCalls.load() > 0);
        bool allOnce = true;
        for (int v : visits) if (v != 8) allOnce = false;  // 8 outer callers, each covers [0,count)
        CHECK(allOnce);
    }

    // First exception rethrown on caller after all leased spans finish; pool reusable afterwards.
    {
        std::atomic<int> activeSpans{0};
        std::atomic<int> completedChunks{0};
        bool caught = false;
        try {
            detail::parallelForChunks(256, 8, [&](int b, int e) {
                (void)e;
                activeSpans.fetch_add(1, std::memory_order_acq_rel);
                if (b == 64) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    activeSpans.fetch_sub(1, std::memory_order_acq_rel);
                    throw std::runtime_error("squad-a executor test throw");
                }
                if (b == 0) {
                    activeSpans.fetch_sub(1, std::memory_order_acq_rel);
                    throw std::runtime_error("earlier span");
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                completedChunks.fetch_add(1, std::memory_order_relaxed);
                activeSpans.fetch_sub(1, std::memory_order_acq_rel);
            });
        } catch (const std::runtime_error& err) {
            caught = true;
            CHECK(std::string(err.what()).find("earlier span") != std::string::npos ||
                  std::string(err.what()).find("squad-a executor test throw") != std::string::npos);
        }
        CHECK(caught);
        CHECK(activeSpans.load() == 0);
        CHECK(completedChunks.load() > 0);
        // Inline path (threads=1) exception propagation too.
        bool caughtInline = false;
        try {
            detail::parallelForChunks(16, 1, [&](int b, int e) {
                (void)e;
                if (b <= 3 && 3 < e) throw std::runtime_error("inline throw");
            });
        } catch (const std::runtime_error&) {
            caughtInline = true;
        }
        CHECK(caughtInline);
        std::atomic<int> after{0};
        detail::parallelForChunks(64, 4, [&](int b, int e) {
            after.fetch_add(e - b, std::memory_order_relaxed);
        });
        CHECK(after.load() == 64);
    }

    // Disjoint monotonic stage timings and residual sum <= elapsedMs.
    {
        RenderStats s;
        s.depthMs = s.pupilMs = s.gatherMs = s.finishMs = 77.0;
        renderIrisFrame(tasks[0].input, {&tasks[0].depth}, tasks[0].p, makeCtx(w, h, 32), &s);
        CHECK(s.depthMs >= 0.0 && s.pupilMs >= 0.0 && s.gatherMs >= 0.0 && s.finishMs >= 0.0);
        const double sum = s.depthMs + s.pupilMs + s.gatherMs + s.finishMs;
        CHECK(sum <= s.elapsedMs + 1e-6);
        CHECK(s.samplesUsed == 32);
    }
}

int main() {
    testZeroBlurPostStagesAndBypassStats();
    testUniformDispatchGuardExactness();
    testBitIdentity1_4_8_AutoNoWorkerAndTails();
    testConcurrentShuffledAndExecutorGuarantees();
    testThreadCountsAndAlpha();
    testZeroBlurIdentity();
    testInFocusVsOutOfFocusPointLights();
    testForegroundSilhouetteBleed();
    testNoHaloBleeding();
    testDisplayModes();
    testMixPercent();
    testDeterminismAndEdgeCases();
    testFullStackDeterminismAcrossThreadCounts();
    testAllDisplayModesOddAndTinySizes();
    testOffFrameOpticCenterConsistency();
    testCoCViewWithExtremeBlurRadius();
    testAnamorphicPresetHdrFloatNotCrushed();
    return TEST_SUMMARY("render_pipeline");
}
