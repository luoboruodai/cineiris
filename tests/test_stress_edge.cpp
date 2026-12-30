// KinoLens — SDK-independent stress, edge-case, hostile-input, determinism & fuzz suite.
// Pure C++17; links against src/core/*.cpp and src/ae/bilingual_ui.cpp without the AE SDK.
//
// Coverage:
//   1. Degenerate / odd image sizes (0x0, 1x1, 1x64, 64x1, 2x2, 3x5, 641x359, 333x777)
//   2. Extreme parameters (every numeric param at AE min & max, blur 0/1e-4/500/neg/FLT_MAX,
//      blades 3/16, anamorphic squeeze extremes, focusDistance 0/1e-4/1e6, near==far breathing,
//      hostile NaN/Inf params, pixel-aspect extremes)
//   3. Full matrix: all presets x aperture shapes x depth sources x display modes (700 combos)
//   4. Hostile pixel inputs (NaN, +/-Inf, negative HDR, 1e6 HDR, alpha=0 with RGB, NaN depth,
//      mismatched/malformed external buffers) — asserts finite, non-negative, bounded output
//   5. Bilingual UI helpers (fitUtf8ParamName / getParamName / isParamDisabled edge cases)
//   6. Thread determinism: 1 vs 4 vs 8 threads at 96x64 must be bit-identical
//   7. Seeded randomized fuzz (224 combos) asserting finite output and no crash
//
// Returns 0 when every check passes, 1 otherwise.

#include "ae/bilingual_ui.h"
#include "core/iris_param_spec.h"
#include "core/render_pipeline.h"

#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <iostream>
#include <limits>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace aliris;
using std::to_string;

int gPassed = 0;
int gFailed = 0;
const char* gSection = "";

void beginSection(const char* name) {
    gSection = name;
    std::cout << "\n[" << name << "]\n";
}

void check(bool ok, const std::string& label) {
    if (ok) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "FAIL [" << gSection << "] " << label << '\n';
    }
}

// ---------------------------------------------------------------------------
// Synthetic inputs
// ---------------------------------------------------------------------------

FloatImage makeScene(int w, int h) {
    FloatImage image(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float fx = (w > 1) ? float(x) / float(w - 1) : 0.5f;
            const float fy = (h > 1) ? float(y) / float(h - 1) : 0.5f;
            const bool hot = ((x + y) % 13) == 0;
            image.at(x, y) = {hot ? 6.0f : fx, fy, float(x % 5) * 0.25f,
                              0.25f + 0.75f * float(y % 8) / 7.0f};
        }
    }
    return image;
}

FloatImage makeDepthRamp(int w, int h) {
    FloatImage depth(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float t = (w > 1) ? float(x) / float(w - 1) : 0.5f;
            const float u = (h > 1) ? float(y) / float(h - 1) : 0.5f;
            const float z = 0.5f * (t + u);
            depth.at(x, y) = {z, z, z, 1.0f};
        }
    }
    return depth;
}

// ---------------------------------------------------------------------------
// Output validation
// ---------------------------------------------------------------------------

// Every rendered pixel must be finite, non-negative in RGB, have alpha in [0, 1],
// and stay below `maxChannel` (guards against runaway HDR gain / overflow).
bool validateOutput(const FloatImage& out, int w, int h, float maxChannel, std::string& why) {
    if (out.width != w || out.height != h) {
        why = "dims " + to_string(out.width) + "x" + to_string(out.height) +
              " != " + to_string(w) + "x" + to_string(h);
        return false;
    }
    if (out.pixels.size() != static_cast<size_t>(w) * static_cast<size_t>(h)) {
        why = "pixel count " + to_string(out.pixels.size());
        return false;
    }
    for (size_t i = 0; i < out.pixels.size(); ++i) {
        const PixelF& c = out.pixels[i];
        if (!std::isfinite(c.r) || !std::isfinite(c.g) || !std::isfinite(c.b) ||
            !std::isfinite(c.a)) {
            why = "non-finite at " + to_string(i) + " rgba=" + to_string(c.r) + "," +
                  to_string(c.g) + "," + to_string(c.b) + "," + to_string(c.a);
            return false;
        }
        if (c.r < 0.0f || c.g < 0.0f || c.b < 0.0f) {
            why = "negative rgb at " + to_string(i) + " rgb=" + to_string(c.r) + "," +
                  to_string(c.g) + "," + to_string(c.b);
            return false;
        }
        if (c.a < 0.0f || c.a > 1.0f) {
            why = "alpha out of range at " + to_string(i) + " a=" + to_string(c.a);
            return false;
        }
        if (c.r > maxChannel || c.g > maxChannel || c.b > maxChannel) {
            why = "channel above bound " + to_string(maxChannel) + " at " + to_string(i) +
                  " rgb=" + to_string(c.r) + "," + to_string(c.g) + "," + to_string(c.b);
            return false;
        }
    }
    return true;
}

struct RenderOutcome {
    FloatImage image;
    RenderStats stats;
    bool threw = false;
    std::string what;
};

RenderOutcome renderSafe(const FloatImage& image, const ExternalInputs& ext, const IrisParams& p,
                         float pixelAspect = 1.0f, uint32_t randomSeed = 0xA11715u,
                         float downsampleAspect = 1.0f) {
    RenderOutcome r;
    RenderContext ctx{image.width, image.height};
    ctx.pixelAspect = pixelAspect;
    ctx.qualitySamples = samplesForQuality(p.quality);
    ctx.randomSeed = randomSeed;
#ifdef KINOLENS_V2
    ctx.downsampleAspect = downsampleAspect;
#else
    (void)downsampleAspect;
#endif
    try {
        r.image = renderIrisFrame(image, ext, p, ctx, &r.stats);
    } catch (const std::exception& e) {
        r.threw = true;
        r.what = e.what();
    } catch (...) {
        r.threw = true;
        r.what = "unknown exception";
    }
    return r;
}

FloatImage run(const std::string& label, const FloatImage& image, const IrisParams& p,
               const FloatImage* depth = nullptr, const FloatImage* aperture = nullptr,
               float maxChannel = 1.0e8f, float pixelAspect = 1.0f,
               uint32_t randomSeed = 0xA11715u, float downsampleAspect = 1.0f) {
    ExternalInputs ext;
    ext.depthLayer = depth ? depth : &image;
    ext.apertureLayer = aperture ? aperture : &image;

    RenderOutcome r = renderSafe(image, ext, p, pixelAspect, randomSeed, downsampleAspect);
    if (r.threw) {
        check(false, label + " threw: " + r.what);
        return FloatImage();
    }
    std::string why;
    const bool ok = validateOutput(r.image, image.width, image.height, maxChannel, why) &&
                    std::isfinite(r.stats.elapsedMs) && r.stats.elapsedMs >= 0.0;
    check(ok, why.empty() ? label : (label + " (" + why + ")"));
    return r.image;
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

// ---------------------------------------------------------------------------
// Parameter ranges (mirrors AE valid ranges in ae_params.h / iris_param_spec.h)
// ---------------------------------------------------------------------------

struct Range {
    float IrisParams::*field;
    float lo;
    float hi;
    const char* name;
};

#define RANGE(f, a, b) {&IrisParams::f, a, b, #f}
constexpr Range kRanges[] = {
    RANGE(focusDistanceM, 0.01f, 1000.0f), RANGE(rackFocus, 0.0f, 1.0f),
    RANGE(blurRadiusPx, 0.0f, 500.0f),     RANGE(focusBand, 0.0f, 1.0f),
    RANGE(depthGain, 0.0f, 10.0f),         RANGE(depthBias, -2.0f, 2.0f),
    RANGE(fieldCurvature, -1.0f, 1.0f),    RANGE(roundness, 0.0f, 1.0f),
    RANGE(bladeOpening, 0.1f, 1.0f),       RANGE(rotationDeg, -180.0f, 180.0f),
    RANGE(bladeSoftness, 0.0f, 0.3f),      RANGE(rotationOnCloseDeg, -90.0f, 90.0f),
    RANGE(mapScale, 0.1f, 3.0f),           RANGE(mapAngleDeg, -180.0f, 180.0f),
    RANGE(anamorphicRatio, 0.5f, 2.5f),    RANGE(swirl, -2.0f, 2.0f),
    RANGE(coma, -50.0f, 50.0f),            RANGE(astigmatism, -50.0f, 50.0f),
    RANGE(catEyeVignette, 0.0f, 1.0f),     RANGE(bokehCA, -2.0f, 2.0f),
    RANGE(lateralCA, 0.0f, 20.0f),         RANGE(lensDistortion, -0.5f, 0.5f),
    RANGE(opticCenterX, 0.0f, 1.0f),       RANGE(opticCenterY, 0.0f, 1.0f),
    RANGE(breathingAmount, -1.0f, 1.0f),   RANGE(breathingX, -1.0f, 1.0f),
    RANGE(breathingY, -1.0f, 1.0f),        RANGE(focusNearM, 0.01f, 100.0f),
    RANGE(focusFarM, 0.1f, 10000.0f),      RANGE(highlightGain, 0.0f, 8.0f),
    RANGE(rimIntensity, 0.0f, 3.0f),       RANGE(rimWidth, 0.01f, 0.4f),
    RANGE(impression, -1.0f, 1.0f),        RANGE(onionRings, 0.0f, 1.0f),
    RANGE(deakinizer, 0.0f, 1.0f),         RANGE(arcsIntensity, 0.0f, 1.0f),
    RANGE(ringGlow, 0.0f, 1.0f),           RANGE(bloomAmount, 0.0f, 1.0f),
    RANGE(bloomThreshold, 0.0f, 4.0f),     RANGE(bloomWarmth, -1.0f, 1.0f),
    RANGE(mixPercent, 0.0f, 100.0f),
#ifdef KINOLENS_V2
    // v2 permanent appendix IDs 70,71,72,73,74,76 and 79,80,81,82,83,85,86,88.
    RANGE(streakAmount, 0.0f, 2.0f),       RANGE(streakLength, 0.01f, 0.50f),
    RANGE(ghostAmount, 0.0f, 1.0f),        RANGE(veilAmount, 0.0f, 1.0f),
    RANGE(flareThreshold, 0.0f, 8.0f),     RANGE(vignetteStops, 0.0f, 4.0f),
    RANGE(halationAmount, 0.0f, 1.0f),     RANGE(halationRadiusPx, 1.0f, 64.0f),
    RANGE(grainAmount, 0.0f, 0.2f),        RANGE(grainSizePx, 1.0f, 8.0f),
    RANGE(grainChroma, 0.0f, 1.0f),        RANGE(rolloff, 0.0f, 1.0f),
    RANGE(blackPoint, -0.1f, 0.1f),        RANGE(customAspect, 1.0f, 4.0f),
#endif
};
#undef RANGE

#ifdef KINOLENS_V2
constexpr size_t kLegacyRangeCount = 41;
#endif

constexpr size_t kRangeCount = sizeof(kRanges) / sizeof(kRanges[0]);

// Baseline with every dependent-knob driver enabled so min/max sweeps actually execute
// the code paths behind rimWidth, ringCount, arcsColor, bloomThreshold/Warmth, breathing.
IrisParams makeDriverBase() {
    IrisParams p;
    p.lensPreset = LensPreset::Custom;
    p.quality = QualityLevel::Draft;
    p.displayMode = DisplayMode::Beauty;
    p.blurRadiusPx = 3.0f;
    p.apertureShape = ApertureShape::Polygon;
    p.blades = 6;
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::Normalized;
    p.breathingEnabled = true;
    p.breathingAmount = 0.35f;
    p.rimIntensity = 0.5f;
    p.onionRings = 0.5f;
    p.arcsIntensity = 0.5f;
    p.bloomAmount = 0.5f;
    p.highlightGain = 1.0f;
    p.mixPercent = 100.0f;
    return p;
}

#ifdef KINOLENS_V2
// Baseline with every v2 driver active so dependent min/max and fuzz sweeps run
// the optics, reflections, halation, grain, tone and letterbox code paths.
IrisParams makeV2DriverBase() {
    IrisParams p = makeDriverBase();
    p.blurRadiusPx = 3.0f;
    p.pupilProfile = PupilProfile::Soft;
    p.streakAmount = 0.8f;
    p.streakLength = 0.12f;
    p.ghostAmount = 0.6f;
    p.veilAmount = 0.4f;
    p.flareThreshold = 0.7f;
    p.coatingTint = {0.6f, 0.8f, 1.0f};
    p.vignetteStops = 2.0f;
    p.halationAmount = 0.5f;
    p.halationRadiusPx = 5.0f;
    p.grainAmount = 0.04f;
    p.grainSizePx = 2.0f;
    p.grainChroma = 0.35f;
    p.grainSeed = 11;
    p.rolloff = 0.5f;
    p.blackPoint = 0.02f;
    p.barsAspect = BarsAspect::Custom;
    p.customAspect = 2.2f;
    return p;
}

bool bitIdentical(const FloatImage& a, const FloatImage& b) {
    return a.width == b.width && a.height == b.height &&
           a.pixels.size() == b.pixels.size() &&
           (a.pixels.empty() ||
            std::memcmp(a.pixels.data(), b.pixels.data(), a.pixels.size() * sizeof(PixelF)) == 0);
}
#endif

// ---------------------------------------------------------------------------
// 1. Degenerate & odd image sizes
// ---------------------------------------------------------------------------

void testDegenerateSizes() {
    beginSection("degenerate-sizes");
    detail::setThreadCountOverride(2);

    IrisParams base = makeDriverBase();
    base.depthSource = DepthSource::AutoLumaGradient;
    base.breathingEnabled = false;

    // Empty 0x0 image must return an empty image without crashing.
    RenderOutcome empty = renderSafe(FloatImage(), {}, base);
    check(!empty.threw && empty.image.empty(), "0x0 empty input returns empty output");

    // Degenerate strips / tiny frames across all four display modes + huge blur.
    const int tinySizes[][2] = {{1, 1}, {1, 64}, {64, 1}, {2, 2}, {3, 5}};
    for (const auto& sz : tinySizes) {
        const int w = sz[0], h = sz[1];
        const FloatImage img = makeScene(w, h);
        const FloatImage depth = makeDepthRamp(w, h);
        const std::string tag = to_string(w) + "x" + to_string(h);

        run(tag + " beauty", img, base, &depth);
        for (int dm = 1; dm <= 4; ++dm) {
            IrisParams p = base;
            p.displayMode = DisplayMode(dm);
            p.blurRadiusPx = 500.0f;
            p.apertureShape = (w + h) % 2 == 0 ? ApertureShape::CustomMap : ApertureShape::Polygon;
            p.depthSource = DepthSource::ExternalLayer;
            run(tag + " blur500 display=" + to_string(dm), img, p, &depth, &img);
        }
    }

    // 1x1 at Final quality with maximum blur and every effect enabled.
    {
        const FloatImage one = makeScene(1, 1);
        IrisParams p = makeDriverBase();
        p.quality = QualityLevel::Final;
        p.blurRadiusPx = 500.0f;
        p.apertureShape = ApertureShape::CustomMap;
        p.swirl = 2.0f;
        p.coma = 50.0f;
        p.astigmatism = -50.0f;
        p.lateralCA = 20.0f;
        p.lensDistortion = 0.5f;
        p.deakinizer = 1.0f;
        p.ringGlow = 1.0f;
        run("1x1 Final blur500 all-effects", one, p, &one, &one);
    }

#ifdef KINOLENS_V2
    // v2 optics + film on 1xN, narrow and SIMD-tail dimensions.
    detail::setThreadCountOverride(2);
    const int v2Sizes[][2] = {{1, 33}, {33, 1}, {19, 13}, {37, 101}, {3, 7}};
    for (const auto& sz : v2Sizes) {
        const int w = sz[0], h = sz[1];
        const FloatImage img = makeScene(w, h);
        const FloatImage depth = makeDepthRamp(w, h);
        IrisParams p = makeV2DriverBase();
        p.blurRadiusPx = 0.0f;  // Zero blur must still execute active v2 post stages.
        run("v2 zero-blur active posts " + to_string(w) + "x" + to_string(h),
            img, p, &depth, &img);
        p.blurRadiusPx = 6.0f;
        run("v2 active posts " + to_string(w) + "x" + to_string(h),
            img, p, &depth, &img);
    }
    detail::setThreadCountOverride(1);
#endif

    // Odd, non-power-of-two production-ish sizes (kept to 2 threads for host load).
    const int oddSizes[][2] = {{641, 359}, {333, 777}};
    for (const auto& sz : oddSizes) {
        const int w = sz[0], h = sz[1];
        const FloatImage img = makeScene(w, h);
        const FloatImage depth = makeDepthRamp(w, h);
        const std::string tag = to_string(w) + "x" + to_string(h);
        IrisParams p = base;
        p.depthSource = DepthSource::ExternalLayer;
        run(tag + " beauty Draft blur=3", img, p, &depth);
        p.displayMode = DisplayMode::CoC;
        run(tag + " CoC view", img, p, &depth);
    }
}

// ---------------------------------------------------------------------------
// 2. Extreme parameters
// ---------------------------------------------------------------------------

void testExtremeParams() {
    beginSection("extreme-params");
    detail::setThreadCountOverride(1);

    const FloatImage img = makeScene(13, 9);
    const FloatImage depth = makeDepthRamp(13, 9);

    // 2a. Every float parameter at its AE minimum and maximum.
    //     Two passes: Normalized (rackFocus drives focus) and LinearMeters (focusDistanceM drives).
    for (int pass = 0; pass < 2; ++pass) {
        IrisParams base = makeDriverBase();
        base.depthMode = (pass == 0) ? DepthMode::Normalized : DepthMode::LinearMeters;
        const std::string passTag = (pass == 0) ? "[norm] " : "[meters] ";
        for (size_t i = 0; i < kRangeCount; ++i) {
            const Range& r = kRanges[i];
            const float vals[2] = {r.lo, r.hi};
            for (int k = 0; k < 2; ++k) {
#ifdef KINOLENS_V2
                IrisParams p = (i >= kLegacyRangeCount) ? makeV2DriverBase() : base;
#else
                IrisParams p = base;
#endif
                if (r.field == &IrisParams::mapScale || r.field == &IrisParams::mapAngleDeg) {
                    p.apertureShape = ApertureShape::CustomMap;
                }
                p.*r.field = vals[k];
                run(passTag + r.name + (k == 0 ? "=min(" : "=max(") + to_string(vals[k]) + ")",
                    img, p, &depth, &img);
            }
        }
    }

    // 2b. Integer / boolean / color / quality extremes.
    IrisParams base = makeDriverBase();
    for (int hi = 0; hi < 2; ++hi) {
        IrisParams p = base;
        p.blades = hi ? 16 : 3;
        p.ringCount = hi ? 32 : 2;
        const float v = float(hi);
        p.arcsColor = {v, v, v};
        p.quality = hi ? QualityLevel::Final : QualityLevel::Draft;
        p.spreadForeground = (hi != 0);
        p.protectEdges = (hi != 0);
        p.breathingEnabled = (hi != 0);
        run(hi ? "int/bool/color max (blades=16 rings=32 Final)" : "int/bool/color min (blades=3 rings=2 Draft)",
            img, p, &depth, &img);
    }

    // 2c. Blur radius special values: 0, 1e-4, 0.01, 500, negative, FLT_MAX.
    const FloatImage small = makeScene(8, 6);
    const FloatImage smallDepth = makeDepthRamp(8, 6);
    const float blurVals[] = {0.0f, 1.0e-4f, 0.01f, 500.0f, -25.0f,
                              std::numeric_limits<float>::max()};
    const char* blurNames[] = {"0", "1e-4", "0.01", "500", "-25", "FLT_MAX"};
    for (int i = 0; i < 6; ++i) {
        IrisParams p = base;
        p.blurRadiusPx = blurVals[i];
        // FLT_MAX blur with Final quality on 1x1..8x6 stays cheap; keep Draft for safety.
        run(std::string("blurRadius=") + blurNames[i], small, p, &smallDepth, &small);
    }

    // 2d. Anamorphic squeeze extremes (AE range 0.5..2.5 plus hostile out-of-range values).
    const float anaVals[] = {0.5f, 2.5f, 0.0f, -2.0f, 50.0f};
    for (float a : anaVals) {
        IrisParams p = base;
        p.anamorphicRatio = a;
        p.blurRadiusPx = 6.0f;
        run("anamorphicRatio=" + to_string(a), img, p, &depth, &img);
    }

    // 2e. Focus distance extremes & degenerate breathing references (near == far, near > far).
    const float focusVals[] = {0.0f, 1.0e-4f, 1.0e6f};
    for (float fd : focusVals) {
        IrisParams p = base;
        p.depthMode = DepthMode::LinearMeters;
        p.focusDistanceM = fd;
        p.focusNearM = 1.0f;
        p.focusFarM = 1.0f;  // near == far
        run("focusDistance=" + to_string(fd) + " near==far==1", img, p, &depth, &img);
    }
    const float refPairs[][2] = {{0.0f, 0.0f}, {0.01f, 0.01f}, {100.0f, 100.0f},
                                 {1.0e6f, 1.0e6f}, {50.0f, 0.1f}, {0.01f, 10000.0f}};
    for (const auto& pair : refPairs) {
        IrisParams p = base;
        p.depthMode = DepthMode::LinearMeters;
        p.breathingEnabled = true;
        p.breathingAmount = 1.0f;
        p.focusNearM = pair[0];
        p.focusFarM = pair[1];
        run("breathing near=" + to_string(pair[0]) + " far=" + to_string(pair[1]),
            img, p, &depth, &img);
    }

    // 2f. Pixel-aspect extremes (anamorphic PAR, zero, negative, NaN) + downsampleAspect.
    const float pars[] = {2.0f, 0.5f, 0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN()};
    for (float par : pars) {
        IrisParams p = base;
        p.anamorphicRatio = 2.0f;
        run("pixelAspect=" + to_string(par), img, p, &depth, &img, 1.0e8f, par);
#ifdef KINOLENS_V2
        IrisParams v2 = makeV2DriverBase();
        run("v2 pixelAspect/downsampleAspect=" + to_string(par), img, v2, &depth, &img,
            1.0e8f, par, 0xA11715u, par);
#endif
    }

#ifdef KINOLENS_V2
    // 2h. v2 integer, popup enum, seed and tint extremes (IDs 69, 75, 84, 87).
    const int enumVals[] = {-2, -1, 0, 1, 2, 3, 4, 5, 6, 7, 99, INT_MAX, INT_MIN};
    for (int ev : enumVals) {
        IrisParams p = makeV2DriverBase();
        p.pupilProfile = static_cast<PupilProfile>(ev);
        p.barsAspect = static_cast<BarsAspect>(ev);
        p.grainSeed = ev;
        run("v2 enum/seed ev=" + to_string(ev), img, p, &depth, &img);
    }
    const float tintVals[][3] = {{0, 0, 0}, {1, 1, 1}, {4, -1, 0.5f},
                                 {std::numeric_limits<float>::quiet_NaN(), 1.0f,
                                  std::numeric_limits<float>::infinity()}};
    for (const auto& t : tintVals) {
        IrisParams p = makeV2DriverBase();
        p.coatingTint = {t[0], t[1], t[2]};
        run("v2 coatingTint extreme", img, p, &depth, &img);
    }

    // Per-field non-finite sweep on every v2 float knob while other optics/film stay active.
    const float localHostile[3] = {std::numeric_limits<float>::quiet_NaN(),
                                   std::numeric_limits<float>::infinity(),
                                   -std::numeric_limits<float>::infinity()};
    const char* localNames[3] = {"NaN", "+Inf", "-Inf"};
    for (size_t i = kLegacyRangeCount; i < kRangeCount; ++i) {
        for (int hv = 0; hv < 3; ++hv) {
            IrisParams p = makeV2DriverBase();
            p.*kRanges[i].field = localHostile[hv];
            run(std::string("v2 field ") + kRanges[i].name + " = " + localNames[hv],
                img, p, &depth, &img);
        }
    }
#endif

    // 2g. Hostile non-finite parameter values: every float NaN / +Inf / -Inf.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const float hostileParamVals[] = {nan, inf, -inf};
    const char* hostileParamNames[] = {"NaN", "+Inf", "-Inf"};
    for (int hv = 0; hv < 3; ++hv) {
        IrisParams p = base;
        for (size_t i = 0; i < kRangeCount; ++i) p.*kRanges[i].field = hostileParamVals[hv];
        p.arcsColor = {hostileParamVals[hv], hostileParamVals[hv], hostileParamVals[hv]};
#ifdef KINOLENS_V2
        p.coatingTint = {hostileParamVals[hv], hostileParamVals[hv], hostileParamVals[hv]};
#endif
        p.blurRadiusPx = 4.0f;  // Keep blur active so the gather loop actually runs.
        p.depthMode = DepthMode::LinearMeters;
        run(std::string("all params ") + hostileParamNames[hv], img, p, &depth, &img);
    }
}

// ---------------------------------------------------------------------------
// 3. Full matrix: presets x aperture shapes x depth sources x display modes
// ---------------------------------------------------------------------------

void testPresetShapeDepthDisplayMatrix() {
    beginSection("preset-shape-depth-display-matrix");
    detail::setThreadCountOverride(1);

    const FloatImage img = makeScene(13, 9);
    const FloatImage depth = makeDepthRamp(13, 9);
    int combos = 0;
    const int failedBefore = gFailed;

    const int maxLens = 6;  // Include CinemaScope preset (6) alongside v1 lenses 1..5.
    for (int lens = 1; lens <= maxLens; ++lens) {
        for (int shape = 1; shape <= 7; ++shape) {
            for (int depthSrc = 1; depthSrc <= 5; ++depthSrc) {
                for (int mode = 1; mode <= 4; ++mode) {
                    IrisParams p;
                    p.quality = QualityLevel::Draft;
                    applyLensPreset(LensPreset(lens), p);
                    // applyLensPreset overwrites apertureShape; set matrix axes afterwards.
                    p.apertureShape = ApertureShape(shape);
                    p.depthSource = DepthSource(depthSrc);
                    p.displayMode = DisplayMode(mode);
                    p.breathingEnabled = true;
                    ++combos;
                    run("lens=" + to_string(lens) + " shape=" + to_string(shape) +
                            " depth=" + to_string(depthSrc) + " display=" + to_string(mode),
                        img, p, &depth, &img);
                }
            }
        }
    }
    std::cout << "Matrix combos passed " << (combos - (gFailed - failedBefore)) << "/" << combos
              << '\n';
}

// ---------------------------------------------------------------------------
// 4. Hostile pixel & external-buffer inputs
// ---------------------------------------------------------------------------

void testHostilePixels() {
    beginSection("hostile-pixels");
    detail::setThreadCountOverride(1);

    const FloatImage clean = makeScene(13, 9);
    const FloatImage cleanDepth = makeDepthRamp(13, 9);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    IrisParams p = makeDriverBase();
    p.blurRadiusPx = 5.0f;
    p.depthSource = DepthSource::ExternalLayer;

    struct HostileCase {
        const char* name;
        PixelF fill;
        float bound;
    };
    const HostileCase cases[] = {
        {"all-NaN", {nan, nan, nan, nan}, 1.0e30f},
        {"all-+Inf", {inf, inf, inf, inf}, 1.0e30f},
        {"all--Inf", {-inf, -inf, -inf, -inf}, 1.0e30f},
        {"negative HDR -100", {-100.0f, -100.0f, -100.0f, 1.0f}, 1.0e8f},
        {"huge HDR 1e6", {1.0e6f, 1.0e6f, 1.0e6f, 1.0f}, 1.0e12f},
        {"alpha=0 with RGB (3,2,1)", {3.0f, 2.0f, 1.0f, 0.0f}, 1.0e8f},
        {"alpha=2 with negative RGB", {-5.0f, 10.0f, -1.0f, 2.0f}, 1.0e8f},
        {"all-zero", {0.0f, 0.0f, 0.0f, 0.0f}, 1.0e8f},
    };
    for (const auto& hc : cases) {
        FloatImage bad(clean.width, clean.height, hc.fill);
        run(std::string("color ") + hc.name, bad, p, &cleanDepth, &clean, hc.bound);

        // Same hostile buffer used as the external depth layer and aperture map.
        IrisParams pd = p;
        pd.apertureShape = ApertureShape::CustomMap;
        run(std::string("depth+aperture ") + hc.name, clean, pd, &bad, &bad, 1.0e8f);
    }

    // Mixed hostile checkerboard (color, depth, aperture) with every effect enabled.
    {
        FloatImage mixed(clean.width, clean.height);
        const PixelF palette[] = {
            {nan, 1.0f, -inf, nan}, {inf, -1.0e6f, 0.5f, 1.0f}, {-inf, inf, nan, 0.0f},
            {1.0e6f, 1.0e6f, 1.0e6f, 1.0f}, {500.0f, 0.0f, -250.0f, 0.0f},
            {0.25f, 0.5f, 0.75f, 1.5f},
        };
        for (int y = 0; y < mixed.height; ++y) {
            for (int x = 0; x < mixed.width; ++x) {
                mixed.at(x, y) = palette[(x + y * 3) % 6];
            }
        }
        IrisParams pm = makeDriverBase();
        pm.blurRadiusPx = 8.0f;
        pm.apertureShape = ApertureShape::CustomMap;
        pm.swirl = 1.5f;
        pm.coma = 30.0f;
        pm.astigmatism = -30.0f;
        pm.bokehCA = 2.0f;
        pm.lateralCA = 15.0f;
        pm.lensDistortion = -0.4f;
        pm.deakinizer = 1.0f;
        pm.ringGlow = 1.0f;
        pm.bloomAmount = 1.0f;
        pm.highlightGain = 8.0f;
        run("mixed hostile color+depth+aperture", mixed, pm, &mixed, &mixed, 1.0e30f);
        run("mixed hostile color, clean depth", mixed, pm, &cleanDepth, &clean, 1.0e30f);
        for (int dm = 2; dm <= 4; ++dm) {
            pm.displayMode = DisplayMode(dm);
            run("mixed hostile display=" + to_string(dm), mixed, pm, &mixed, &mixed, 1.0e30f);
        }
    }

    // Mismatched external depth size (smaller and larger than input) must not read OOB.
    {
        FloatImage smallDepth(5, 4, {0.2f, 0.2f, 0.2f, 1.0f});
        FloatImage largeDepth(29, 21, {0.8f, 0.8f, 0.8f, 1.0f});
        run("mismatched smaller depth 5x4", clean, p, &smallDepth, &smallDepth);
        run("mismatched larger depth 29x21", clean, p, &largeDepth, &largeDepth);
        FloatImage emptyDepth(0, 0);
        run("empty external depth", clean, p, &emptyDepth, &emptyDepth);
    }

    // Malformed buffer: pixel vector shorter than width*height must be rejected cleanly.
    {
        FloatImage malformed(16, 16);
        malformed.pixels.resize(7);
        RenderOutcome r = renderSafe(malformed, {}, p);
        check(!r.threw && r.image.empty(), "malformed short buffer returns empty without crash");
    }
}

// ---------------------------------------------------------------------------
// 5. Bilingual UI helper stress (src/ae/bilingual_ui.cpp, no AE SDK)
// ---------------------------------------------------------------------------

bool isValidUtf8(const char* s) {
    if (!s) return false;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
    while (*p) {
        size_t len = 0;
        if ((*p & 0x80u) == 0x00u) len = 1;
        else if ((*p & 0xE0u) == 0xC0u) len = 2;
        else if ((*p & 0xF0u) == 0xE0u) len = 3;
        else if ((*p & 0xF8u) == 0xF0u) len = 4;
        else return false;
        for (size_t k = 1; k < len; ++k) {
            if (p[k] == 0 || (p[k] & 0xC0u) != 0x80u) return false;
        }
        p += len;
    }
    return true;
}

void testBilingualUiStress() {
    beginSection("bilingual-ui-stress");

    // fitUtf8ParamName degenerate pointers / sizes (ASan guards the 1-byte and 0-byte cases).
    aliris_ui::fitUtf8ParamName("abc", nullptr, 32);  // must not crash
    char one[1] = {'X'};
    aliris_ui::fitUtf8ParamName("abc", one, 0);
    check(one[0] == 'X', "fitUtf8ParamName size=0 leaves buffer untouched");
    aliris_ui::fitUtf8ParamName("abc", one, 1);
    check(one[0] == '\0', "fitUtf8ParamName size=1 writes empty string");
    char buf[64];
    std::memset(buf, 'Z', sizeof(buf));
    aliris_ui::fitUtf8ParamName(nullptr, buf, sizeof(buf));
    check(buf[0] == '\0', "fitUtf8ParamName null src writes empty string");

    // Truncated / invalid UTF-8 sequences must never split a codepoint.
    const char* utf8Cases[] = {
        "界面语言 / UI Language",
        "\xE4\xB8",              // truncated 3-byte sequence
        "\xE4\xB8\xAD\xE6\x96",  // valid 3-byte + truncated 3-byte
        "\xC0\xAF",              // overlong / invalid continuation
        "\xF0\x9F\x8E\xA5 Lens", // 4-byte emoji + ASCII
        "\x80\x80\x80",          // stray continuation bytes
    };
    bool utf8Ok = true;
    for (const char* src : utf8Cases) {
        for (size_t cap = 1; cap <= 40; ++cap) {
            std::vector<char> dst(cap + 2, 'Q');
            aliris_ui::fitUtf8ParamName(src, dst.data() + 1, cap);
            const size_t len = std::strlen(dst.data() + 1);
            if (len >= cap || dst.front() != 'Q' || dst.back() != 'Q' ||
                !isValidUtf8(dst.data() + 1)) {
                utf8Ok = false;
                std::cerr << "  bad fitUtf8ParamName cap=" << cap << " len=" << len << '\n';
            }
        }
    }
    check(utf8Ok, "fitUtf8ParamName truncation never splits UTF-8 or overruns buffer");

    // In-place copy (outBuf == src) must be safe.
    char inplace[32] = "虚化半径 / Blur Radius";
    aliris_ui::fitUtf8ParamName(inplace, inplace, sizeof(inplace));
    check(isValidUtf8(inplace) && std::strlen(inplace) <= 31, "fitUtf8ParamName in-place copy");

    // Every ParamID (including out-of-range) x every UILanguage.
    bool namesOk = true;
    int changedZhVsEn = 0;
    for (int id = -2; id <= PARAM_COUNT + 2; ++id) {
        const ParamID pid = static_cast<ParamID>(id);
        for (int lang = 0; lang <= 4; ++lang) {
            const char* nm = aliris_ui::getParamName(pid, static_cast<UILanguage>(lang));
            if (!nm || std::strlen(nm) > 31 || !isValidUtf8(nm)) {
                namesOk = false;
                std::cerr << "  bad getParamName id=" << id << " lang=" << lang << '\n';
            }
        }
        const std::string zh = aliris_ui::getParamName(pid, UILanguage::Chinese);
        const std::string en = aliris_ui::getParamName(pid, UILanguage::English);
        if (zh != en) ++changedZhVsEn;
    }
    check(namesOk, "getParamName returns valid <=31-byte UTF-8 for all ids/languages");
    check(changedZhVsEn >= 40, "ZH vs EN names differ for >=40 params (got " +
                                   to_string(changedZhVsEn) + ")");

    // isParamDisabled across all shapes / depth sources / depth modes / NaN drivers.
    bool disabledOk = true;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (int shape = 1; shape <= 7; ++shape) {
        for (int ds = 1; ds <= 5; ++ds) {
            for (int dm = 1; dm <= 4; ++dm) {
                IrisParams p;
                p.apertureShape = ApertureShape(shape);
                p.depthSource = DepthSource(ds);
                p.depthMode = DepthMode(dm);
                p.breathingEnabled = ((shape + ds + dm) % 2) == 0;
                if ((shape + dm) % 3 == 0) {
                    p.rimIntensity = nan;
                    p.onionRings = nan;
                    p.arcsIntensity = nan;
                    p.bloomAmount = nan;
                }
                for (int id = -1; id <= PARAM_COUNT + 1; ++id) {
                    volatile bool d = aliris_ui::isParamDisabled(static_cast<ParamID>(id), p);
                    (void)d;
                }
                // Spot-check the NaN-driver contract: NaN intensity disables dependent knob.
                if ((shape + dm) % 3 == 0 &&
                    !aliris_ui::isParamDisabled(PARAM_RIM_WIDTH, p)) {
                    disabledOk = false;
                }
            }
        }
    }
    check(disabledOk, "isParamDisabled handles all combos + NaN drivers without crash");
}

// ---------------------------------------------------------------------------
// 6. Thread determinism: 1 vs 4 vs 8 threads at 96x64 (bit-exact)
// ---------------------------------------------------------------------------

void testDeterminism() {
    beginSection("determinism-1v4v8");
    const int w = 96, h = 64;
    const FloatImage img = makeScene(w, h);
    const FloatImage depth = makeDepthRamp(w, h);

    struct DetCase {
        const char* name;
        IrisParams params;
    };
    std::vector<DetCase> cases;

    {
        IrisParams p;
        applyLensPreset(LensPreset::Petzval85, p);
        p.quality = QualityLevel::Draft;
        p.blurRadiusPx = 7.0f;
        p.depthSource = DepthSource::ExternalLayer;
        p.breathingEnabled = true;
        p.bokehCA = 0.6f;
        p.ringGlow = 0.5f;
        p.onionRings = 0.5f;
        p.bloomAmount = 0.5f;
        p.deakinizer = 0.4f;
        cases.push_back({"Petzval beauty + breathing + finish", p});
    }
    {
        IrisParams p;
        applyLensPreset(LensPreset::Anamorphic40, p);
        p.quality = QualityLevel::Draft;
        p.blurRadiusPx = 6.0f;
        p.apertureShape = ApertureShape::CustomMap;
        p.depthSource = DepthSource::ExternalLayer;
        p.lateralCA = 8.0f;
        p.lensDistortion = 0.25f;
        p.bloomAmount = 0.4f;
        cases.push_back({"Anamorphic CustomMap + lateralCA + distortion", p});
    }
    {
        IrisParams p;
        p.quality = QualityLevel::Draft;
        p.depthSource = DepthSource::ExternalLayer;
        p.blurRadiusPx = 9.0f;
        p.displayMode = DisplayMode::DepthMap;
        cases.push_back({"DepthMap view", p});
    }
    {
        IrisParams p;
        p.quality = QualityLevel::Draft;
        p.depthSource = DepthSource::ExternalLayer;
        p.blurRadiusPx = 9.0f;
        p.displayMode = DisplayMode::CoC;
        cases.push_back({"CoC view", p});
    }
#ifdef KINOLENS_V2
    {
        IrisParams p = makeV2DriverBase();
        p.depthSource = DepthSource::ExternalLayer;
        p.apertureShape = ApertureShape::Round;
        p.blurRadiusPx = 8.0f;
        p.pupilProfile = PupilProfile::Ring;
        cases.push_back({"v2 all optics + film active", p});
    }
    {
        IrisParams p;
        applyLensPreset(LensPreset::CinemaScope, p);
        p.quality = QualityLevel::Draft;
        p.depthSource = DepthSource::ExternalLayer;
        p.blurRadiusPx = 7.0f;
        p.halationAmount = 0.6f;
        p.halationRadiusPx = 7.0f;
        p.grainAmount = 0.05f;
        p.grainSeed = 4242;
        p.rolloff = 0.7f;
        p.barsAspect = BarsAspect::Scope239;
        cases.push_back({"CinemaScope + halation/grain/bars", p});
    }
    {
        // Uniform positive-depth dispatch candidate + post stages active.
        IrisParams p = makeV2DriverBase();
        p.depthSource = DepthSource::ExternalLayer;
        p.apertureShape = ApertureShape::Round;
        p.roundness = 1.0f;
        p.swirl = p.coma = p.astigmatism = p.catEyeVignette = p.bokehCA = 0.0f;
        p.blurRadiusPx = 10.0f;
        p.depthGain = 0.0f;
        p.focusBand = 0.5f;
        cases.push_back({"Uniform-ish positive path + optics/film", p});
    }
    {
        IrisParams p = makeV2DriverBase();
        p.blurRadiusPx = 0.0f;
        cases.push_back({"v2 zero blur active posts determinism", p});
    }
#endif

    int allEqualCount = 0;
    int multiTotal = 0;
    for (const auto& dc : cases) {
        detail::setThreadCountOverride(1);
        const FloatImage ref = run(std::string(dc.name) + " [1T]", img, dc.params, &depth, &img);
        const bool nonIdentity = (ref.pixels.size() == img.pixels.size()) &&
                                 (maxAbsDiff(ref, img) > 0.0f);
        check(nonIdentity, std::string(dc.name) + " produces non-identity output");

        for (int n : {4, 8}) {
            detail::setThreadCountOverride(n);
            const int resolved = detail::resolveThreadCount(std::max(w, h));
            const FloatImage out =
                run(std::string(dc.name) + " [" + to_string(n) + "T]", img, dc.params, &depth, &img);
            const bool sameSize = out.pixels.size() == ref.pixels.size();
            const bool bitExact =
                sameSize &&
                std::memcmp(out.pixels.data(), ref.pixels.data(),
                            ref.pixels.size() * sizeof(PixelF)) == 0;
            const float mad = maxAbsDiff(ref, out);
            const bool ok = (resolved == n) && bitExact && (mad == 0.0f);
            check(ok, std::string(dc.name) + " 1T vs " + to_string(n) + "T bit-exact");
            ++multiTotal;
            if (ok) ++allEqualCount;
            std::cout << "  " << dc.name << ": 1T vs " << n << "T -> resolved=" << resolved
                      << " max_abs_diff=" << mad << (bitExact ? " (bit-identical)" : " (MISMATCH)")
                      << '\n';
        }
    }
    detail::setThreadCountOverride(1);
    std::cout << "Determinism: " << allEqualCount << "/" << multiTotal
              << " multithreaded comparisons bit-identical\n";
}

#ifdef KINOLENS_V2
void testV2DedicatedMatrixAndConcurrency() {
    beginSection("v2-params-matrix-zero-blur-diagnostics");
    detail::setThreadCountOverride(1);

    const FloatImage img = makeScene(35, 23);
    const FloatImage depth = makeDepthRamp(35, 23);

    // Full pupil profile x letterbox aspect matrix with other v2 stages active.
    for (int pp = 1; pp <= 3; ++pp) {
        for (int ba = 1; ba <= 6; ++ba) {
            IrisParams p = makeV2DriverBase();
            p.pupilProfile = PupilProfile(pp);
            p.barsAspect = BarsAspect(ba);
            p.customAspect = 2.71f;
            run("v2 popup pp=" + to_string(pp) + " bars=" + to_string(ba), img, p, &depth, &img);
        }
    }

    // Disabled -> enabled -> disabled: neutral v2 defaults must be bit-identical to baseline.
    {
        IrisParams neutral = makeV2DriverBase();
        neutral.pupilProfile = PupilProfile::Native;
        neutral.streakAmount = 0.0f;
        neutral.ghostAmount = 0.0f;
        neutral.veilAmount = 0.0f;
        neutral.vignetteStops = 0.0f;
        neutral.halationAmount = 0.0f;
        neutral.grainAmount = 0.0f;
        neutral.rolloff = 0.0f;
        neutral.blackPoint = 0.0f;
        neutral.barsAspect = BarsAspect::Off;
        const FloatImage offA = run("v2 neutral off baseline", img, neutral, &depth, &img);
        const FloatImage on = run("v2 enabled from disabled", img, makeV2DriverBase(), &depth, &img);
        check(maxAbsDiff(offA, on) > 0.0f, "v2 active params visibly change beauty output");
        const FloatImage offB = run("v2 disabled again", img, neutral, &depth, &img);
        check(bitIdentical(offA, offB), "disabled->enabled->disabled is bit-exact off");
        // Repeat with a different seed constant: grainSeed changes output only when grain on.
        IrisParams grainSeed2 = neutral;
        grainSeed2.grainSeed = 999;
        const FloatImage seedChangeOff = run("grainSeed ignored when grain off", img, grainSeed2, &depth, &img);
        check(bitIdentical(offA, seedChangeOff), "grainSeed change with grain=0 leaves output bit-exact");
    }

    // Zero blur with active optics/film must actually apply post effects (not early-bypass).
    {
        IrisParams p = makeV2DriverBase();
        p.blurRadiusPx = 0.0f;
        p.lensDistortion = p.lateralCA = 0.0f;
        p.breathingEnabled = false;
        const FloatImage zeroBlur = run("zero blur active v2 posts", img, p, &depth, &img);
        check(maxAbsDiff(zeroBlur, img) > 1e-3f, "zero blur still applies active v2 post stages");
        // Alpha preservation of post stages (input alpha is finite in [0.25, 1]).
        bool alphaSame = zeroBlur.pixels.size() == img.pixels.size();
        for (size_t i = 0; alphaSame && i < img.pixels.size(); ++i) {
            alphaSame = std::fabs(zeroBlur.pixels[i].a - img.pixels[i].a) <= 1e-6f;
        }
        check(alphaSame, "v2 post stages preserve alpha on zero-blur path");

        // Mix=0 must bypass all v2 additions identically to neutral v2.
        p.mixPercent = 0.0f;
        const FloatImage mix0On = run("Mix0 with v2 on", img, p, &depth, &img);
        IrisParams offP = p;
        offP.streakAmount = offP.ghostAmount = offP.veilAmount = 0.0f;
        offP.halationAmount = offP.grainAmount = offP.rolloff = 0.0f;
        offP.barsAspect = BarsAspect::Off;
        const FloatImage mix0Off = run("Mix0 with v2 off", img, offP, &depth, &img);
        check(bitIdentical(mix0On, mix0Off), "Mix=0 bypasses v2 stages bit-exactly");
    }

    // Diagnostic views must be untouched by every v2 addition.
    for (int dm = 2; dm <= 4; ++dm) {
        IrisParams onP = makeV2DriverBase();
        onP.displayMode = static_cast<DisplayMode>(dm);
        IrisParams offP = onP;
        offP.streakAmount = offP.ghostAmount = offP.veilAmount = 0.0f;
        offP.vignetteStops = 0.0f;
        offP.halationAmount = offP.grainAmount = offP.rolloff = 0.0f;
        offP.blackPoint = 0.0f;
        offP.barsAspect = BarsAspect::Off;
        offP.pupilProfile = PupilProfile::Native;
        const FloatImage a = run("diagnostic off dm=" + to_string(dm), img, offP, &depth, &img);
        const FloatImage b = run("diagnostic on dm=" + to_string(dm), img, onP, &depth, &img);
        check(bitIdentical(a, b), "v2 stages never modify diagnostic view dm=" + to_string(dm));
    }

    // Concurrent renders with different seeds/params must match sequential references bit-for-bit.
    detail::setThreadCountOverride(4);
    const FloatImage bigImg = makeScene(96, 64);
    const FloatImage bigDepth = makeDepthRamp(96, 64);
    const int kWorkers = 4;
    std::vector<IrisParams> ps(kWorkers);
    std::vector<uint32_t> seeds{1u, 999u, 65535u, 0xDEADBEEFu};
    std::vector<FloatImage> expected(kWorkers);
    for (int t = 0; t < kWorkers; ++t) {
        ps[t] = makeV2DriverBase();
        ps[t].streakAmount = 0.3f + 0.2f * t;
        ps[t].grainSeed = t * 17 + 1;
        ps[t].barsAspect = BarsAspect(t % 5 + 1);
        ps[t].blurRadiusPx = 4.0f + t;
        ExternalInputs ext{&bigDepth, &bigImg};
        RenderContext ctx = RenderContext{bigImg.width, bigImg.height};
        ctx.pixelAspect = 1.0f;
        ctx.qualitySamples = samplesForQuality(ps[t].quality);
        ctx.randomSeed = seeds[t];
        ctx.downsampleAspect = 1.0f + 0.25f * t;
        expected[t] = renderIrisFrame(bigImg, ext, ps[t], ctx, nullptr);
    }
    for (int wave = 0; wave < 3; ++wave) {
        std::vector<FloatImage> got(kWorkers);
        std::vector<RenderStats> stats(kWorkers);
        std::vector<bool> threw(kWorkers, false);
        std::vector<std::thread> pool;
        for (int t = 0; t < kWorkers; ++t) {
            const int idx = (t + wave) % kWorkers;  // Shuffled launch order.
            pool.emplace_back([&, idx]() {
                try {
                    ExternalInputs ext{&bigDepth, &bigImg};
                    RenderContext ctx = RenderContext{bigImg.width, bigImg.height};
                    ctx.pixelAspect = 1.0f;
                    ctx.qualitySamples = samplesForQuality(ps[idx].quality);
                    ctx.randomSeed = seeds[idx];
                    ctx.downsampleAspect = 1.0f + 0.25f * idx;
                    got[idx] = renderIrisFrame(bigImg, ext, ps[idx], ctx, &stats[idx]);
                } catch (...) {
                    threw[idx] = true;
                }
            });
        }
        for (auto& w : pool) w.join();
        for (int t = 0; t < kWorkers; ++t) {
            check(!threw[t] && bitIdentical(got[t], expected[t]) &&
                      stats[t].samplesUsed >= 0 && std::isfinite(stats[t].elapsedMs),
                  "concurrent shuffled v2 render bit-exact wave=" + to_string(wave) +
                      " t=" + to_string(t));
        }
    }
    detail::setThreadCountOverride(1);
}
#endif

// ---------------------------------------------------------------------------
// 7. Seeded randomized fuzz
// ---------------------------------------------------------------------------

void testFuzz() {
    beginSection("fuzz-seeded");
    detail::setThreadCountOverride(2);  // <=2 threads for heavy loops on a loaded host.

    const uint32_t seed = 0xC1E5u;
    std::mt19937 rng(seed);
    auto unit = [&]() { return float(rng() >> 8) / 16777216.0f; };

    const FloatImage imgSmall = makeScene(48, 32);
    const FloatImage depthSmall = makeDepthRamp(48, 32);
    const FloatImage imgWide = makeScene(96, 64);
    const FloatImage depthWide = makeDepthRamp(96, 64);

    const int kSmallCases = 200;
    const int kWideCases = 24;
    const int total = kSmallCases + kWideCases;
    const int failedBefore = gFailed;

    for (int i = 0; i < total; ++i) {
        const bool wide = (i >= kSmallCases);
        IrisParams p;
        for (size_t r = 0; r < kRangeCount; ++r) {
            p.*kRanges[r].field = kRanges[r].lo + unit() * (kRanges[r].hi - kRanges[r].lo);
        }
        p.lensPreset = LensPreset::Custom;
        p.apertureShape = ApertureShape(1 + int(rng() % 7));
        p.depthSource = DepthSource(1 + int(rng() % 5));
        p.depthMode = DepthMode(1 + int(rng() % 4));
        p.displayMode = DisplayMode(1 + int(rng() % 4));
        // Cap 96x64 cases at Preview so the ASan run stays fast on a loaded machine.
        const int qMax = wide ? 2 : 4;
        p.quality = QualityLevel(1 + int(rng() % uint32_t(qMax)));
        p.blades = 3 + int(rng() % 14);
        p.ringCount = 2 + int(rng() % 31);
        p.arcsColor = {unit(), unit(), unit()};
#ifdef KINOLENS_V2
        p.pupilProfile = PupilProfile(1 + int(rng() % 3));
        p.barsAspect = BarsAspect(1 + int(rng() % 6));
        p.grainSeed = int(rng() % 65536u);
        if ((i % 29) == 0) p.grainSeed = (i % 58 == 0) ? -100 : 999999;
        p.coatingTint = {unit() * 1.4f, unit() * 1.4f, unit() * 1.4f};
        if ((i % 37) == 0) {
            const float n = std::numeric_limits<float>::quiet_NaN();
            p.streakLength = n;
            p.halationRadiusPx = n;
            p.grainSizePx = std::numeric_limits<float>::infinity();
            p.customAspect = -n;
        }
        if (wide && p.blurRadiusPx > 12.0f) p.blurRadiusPx = 12.0f * unit();
        if (p.halationRadiusPx > 24.0f) p.halationRadiusPx = 24.0f;
#endif
        p.breathingEnabled = (rng() % 2) != 0;
        p.protectEdges = (rng() % 2) != 0;
        p.spreadForeground = (rng() % 2) != 0;
        // Keep radius modest at 96x64 so 24 wide cases stay quick under sanitizers.
        if (wide && p.blurRadiusPx > 16.0f) p.blurRadiusPx = 16.0f * unit();

        const bool useExtDepth = (rng() % 2) != 0;
        const float par = (rng() % 5 == 0) ? 2.0f : 1.0f;
        const FloatImage& img = wide ? imgWide : imgSmall;
        const FloatImage& depth = wide ? depthWide : depthSmall;
        run("seed=0xC1E5 case=" + to_string(i) + (wide ? " [96x64]" : " [48x32]"), img, p,
            useExtDepth ? &depth : nullptr, &depth, 1.0e8f, par);
    }

    const int failedCases = gFailed - failedBefore;
    std::cout << "Fuzz passed " << (total - failedCases) << "/" << total << " (seed=0x"
              << std::hex << seed << std::dec << ")\n";
}

}  // namespace

int main() {
    std::cout << "KinoLens stress / edge / sanitizer suite\n";
    testDegenerateSizes();
    testExtremeParams();
    testPresetShapeDepthDisplayMatrix();
    testHostilePixels();
    testBilingualUiStress();
    testDeterminism();
#ifdef KINOLENS_V2
    testV2DedicatedMatrixAndConcurrency();
#endif
    testFuzz();
    detail::setThreadCountOverride(0);

    std::cout << "\n=== KinoLens stress summary: passed=" << gPassed << " failed=" << gFailed
              << " ===\n";
    return gFailed ? 1 : 0;
}
