// CineIris — Seat 1 unit tests: depth extraction, CoC, field curvature, spread & edge protection.

#include "core/depth_focus.h"
#include "core/render_pipeline.h"
#include "tests/test_helpers.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace {

using namespace aliris;
using namespace aliris_test;

RenderContext makeCtx(int w, int h) {
    RenderContext ctx;
    ctx.width = w;
    ctx.height = h;
    ctx.pixelAspect = 1.0f;
    ctx.qualitySamples = 96;
    return ctx;
}

bool fieldAllFinite(const ScalarField& f) {
    for (float v : f.data) {
        if (!std::isfinite(v)) return false;
    }
    return true;
}

void checkOutputBounds(const DepthFocusOutput& out, float blurRadiusPx) {
    CHECK(fieldAllFinite(out.normalizedDepth));
    CHECK(fieldAllFinite(out.cocSigned));
    CHECK(fieldAllFinite(out.cocAbs));
    CHECK(fieldAllFinite(out.fgSpreadWeight));

    const float maxFg = std::max(0.0f, blurRadiusPx) * 1.15f + 1e-3f;
    const float maxBg = std::max(0.0f, blurRadiusPx) * 1.00f + 1e-3f;
    const size_t n = out.normalizedDepth.data.size();
    CHECK(out.cocSigned.data.size() == n);
    CHECK(out.cocAbs.data.size() == n);
    CHECK(out.fgSpreadWeight.data.size() == n);

    for (size_t i = 0; i < n; ++i) {
        const float d = out.normalizedDepth.data[i];
        const float cs = out.cocSigned.data[i];
        const float ca = out.cocAbs.data[i];
        const float fw = out.fgSpreadWeight.data[i];
        CHECK(d >= 0.0f && d <= 1.0f);
        CHECK(cs >= -maxFg && cs <= maxBg);
        CHECK(ca >= 0.0f && ca <= maxFg);
        CHECK_NEAR(ca, std::fabs(cs), 1e-4);
        CHECK(fw >= 0.0f && fw <= 1.0f);
    }
}

void testPositiveVsNegativeZ() {
    const int w = 64, h = 16;
    const FloatImage input = makePointLightGrid(w, h);
    const FloatImage ramp = makeHorizontalDepthRamp(w, h, false);

    IrisParams p;
    p.depthSource = DepthSource::ExternalLayer;
    p.depthGain = 1.0f;
    p.depthBias = 0.0f;

    p.depthMode = DepthMode::PositiveZ;
    const ScalarField posZ = extractNormalizedDepth(input, &ramp, p);

    p.depthMode = DepthMode::NegativeZ;
    const ScalarField negZ = extractNormalizedDepth(input, &ramp, p);

    p.depthMode = DepthMode::Normalized;
    const ScalarField norm = extractNormalizedDepth(input, &ramp, p);

    CHECK(posZ.width == w && posZ.height == h);
    CHECK_NEAR(posZ.at(0, 0), 0.0f, 1e-5);
    CHECK_NEAR(posZ.at(w - 1, 0), 1.0f, 1e-5);
    CHECK_NEAR(negZ.at(0, 0), 1.0f, 1e-5);
    CHECK_NEAR(negZ.at(w - 1, 0), 0.0f, 1e-5);

    for (int x = 0; x < w; ++x) {
        CHECK_NEAR(posZ.at(x, 3) + negZ.at(x, 3), 1.0f, 1e-5);
        CHECK_NEAR(norm.at(x, 3), posZ.at(x, 3), 1e-5);
    }

    // CoC sign flips when the depth convention is inverted at fixed rackFocus.
    p.rackFocus = 0.5f;
    p.blurRadiusPx = 24.0f;
    p.focusBand = 0.02f;
    p.spreadForeground = false;
    p.protectEdges = false;
    const RenderContext ctx = makeCtx(w, h);

    p.depthMode = DepthMode::PositiveZ;
    const DepthFocusOutput outPos = computeDepthAndCoC(input, &ramp, p, ctx);
    p.depthMode = DepthMode::NegativeZ;
    const DepthFocusOutput outNeg = computeDepthAndCoC(input, &ramp, p, ctx);

    CHECK(outPos.cocSigned.at(0, 8) < 0.0f);       // near (dark) -> foreground
    CHECK(outPos.cocSigned.at(w - 1, 8) > 0.0f);   // far (bright) -> background
    CHECK(outNeg.cocSigned.at(0, 8) > 0.0f);       // inverted: dark -> far -> background
    CHECK(outNeg.cocSigned.at(w - 1, 8) < 0.0f);   // inverted: bright -> near -> foreground
    checkOutputBounds(outPos, p.blurRadiusPx);
    checkOutputBounds(outNeg, p.blurRadiusPx);
}

void testFocusBandAndForegroundBackgroundSign() {
    const int w = 65, h = 9;
    const FloatImage input = makePointLightGrid(w, h);
    const FloatImage ramp = makeHorizontalDepthRamp(w, h, false);

    IrisParams p;
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::PositiveZ;
    p.rackFocus = 0.5f;
    p.blurRadiusPx = 30.0f;
    p.focusBand = 0.10f;  // dead-zone covers depth in [0.45, 0.55]
    p.spreadForeground = false;
    p.protectEdges = false;
    p.fieldCurvature = 0.0f;

    const DepthFocusOutput out = computeDepthAndCoC(input, &ramp, p, makeCtx(w, h));

    int zeroCount = 0;
    for (int x = 0; x < w; ++x) {
        const float d = out.normalizedDepth.at(x, 4);
        const float coc = out.cocSigned.at(x, 4);
        if (std::fabs(d - 0.5f) <= 0.05f + 1e-5f) {
            CHECK_NEAR(coc, 0.0f, 1e-6);
            CHECK_NEAR(out.cocAbs.at(x, 4), 0.0f, 1e-6);
            ++zeroCount;
        } else if (d < 0.45f) {
            CHECK(coc < 0.0f);
        } else if (d > 0.55f) {
            CHECK(coc > 0.0f);
        }
    }
    CHECK(zeroCount >= 5);

    // Monotonic magnitude away from the focal plane.
    CHECK(out.cocSigned.at(0, 4) < out.cocSigned.at(16, 4));
    CHECK(out.cocSigned.at(w - 1, 4) > out.cocSigned.at(w - 17, 4));

    // Foreground magnification exceeds background for symmetric excursions.
    CHECK(std::fabs(out.cocSigned.at(0, 4)) > out.cocSigned.at(w - 1, 4));
    checkOutputBounds(out, p.blurRadiusPx);
}

void testZeroBlurRadius() {
    const int w = 48, h = 32;
    const FloatImage input = makeForegroundSilhouette(w, h);
    const FloatImage ramp = makeHorizontalDepthRamp(w, h, false);

    IrisParams p;
    p.depthSource = DepthSource::ExternalLayer;
    p.blurRadiusPx = 0.0f;
    p.spreadForeground = true;
    p.protectEdges = true;

    const DepthFocusOutput out = computeDepthAndCoC(input, &ramp, p, makeCtx(w, h));
    CHECK(out.normalizedDepth.width == w && out.normalizedDepth.height == h);
    for (size_t i = 0; i < out.cocSigned.data.size(); ++i) {
        CHECK(out.cocSigned.data[i] == 0.0f);
        CHECK(out.cocAbs.data[i] == 0.0f);
        CHECK(out.fgSpreadWeight.data[i] == 0.0f);
    }
    checkOutputBounds(out, 0.0f);

    p.blurRadiusPx = -10.0f;
    const DepthFocusOutput outNeg = computeDepthAndCoC(input, &ramp, p, makeCtx(w, h));
    for (float v : outNeg.cocSigned.data) CHECK(v == 0.0f);
}

void testAutoLumaGradientAndFallback() {
    const int w = 64, h = 64;
    const FloatImage input = makePointLightGrid(w, h, 16, 3.0f);

    IrisParams p;
    p.depthSource = DepthSource::AutoLumaGradient;
    p.depthMode = DepthMode::PositiveZ;

    const ScalarField autoDepth = extractNormalizedDepth(input, nullptr, p);
    CHECK(autoDepth.width == w && autoDepth.height == h);
    CHECK(fieldAllFinite(autoDepth));
    for (float v : autoDepth.data) CHECK(v >= 0.0f && v <= 1.0f);

    // Vertical perspective: average depth near top (far) > average depth near bottom (near).
    double topSum = 0.0, botSum = 0.0;
    for (int x = 0; x < w; ++x) {
        topSum += autoDepth.at(x, 1);
        botSum += autoDepth.at(x, h - 2);
    }
    CHECK(topSum / w > botSum / w + 0.2);

    // Missing / empty external layer falls back gracefully to AutoLumaGradient.
    p.depthSource = DepthSource::ExternalLayer;
    const ScalarField fallbackNull = extractNormalizedDepth(input, nullptr, p);
    const FloatImage emptyDepth;
    const ScalarField fallbackEmpty = extractNormalizedDepth(input, &emptyDepth, p);
    for (size_t i = 0; i < autoDepth.data.size(); ++i) {
        CHECK_NEAR(fallbackNull.data[i], autoDepth.data[i], 1e-6);
        CHECK_NEAR(fallbackEmpty.data[i], autoDepth.data[i], 1e-6);
    }

    // Works with zero external inputs through the full CoC stage.
    p.depthSource = DepthSource::AutoLumaGradient;
    const DepthFocusOutput out = computeDepthAndCoC(input, nullptr, p, makeCtx(w, h));
    checkOutputBounds(out, p.blurRadiusPx);
}

void testExternalResampleAndOtherSources() {
    const int w = 48, h = 36;
    const FloatImage input = makePointLightGrid(w, h);
    const FloatImage smallRamp = makeHorizontalDepthRamp(12, 9, false);

    IrisParams p;
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::PositiveZ;
    const ScalarField resampled = extractNormalizedDepth(input, &smallRamp, p);
    CHECK(resampled.width == w && resampled.height == h);
    CHECK_NEAR(resampled.at(0, 0), 0.0f, 1e-4);
    CHECK_NEAR(resampled.at(w - 1, h - 1), 1.0f, 1e-4);
    CHECK(resampled.at(w / 4, h / 2) < resampled.at(3 * w / 4, h / 2));

    // AlphaChannel
    FloatImage alphaImg(w, h, {0.5f, 0.5f, 0.5f, 0.25f});
    alphaImg.at(5, 5).a = 0.8f;
    alphaImg.at(6, 5).a = 1.5f;  // out-of-range alpha is clamped
    p.depthSource = DepthSource::AlphaChannel;
    const ScalarField alphaDepth = extractNormalizedDepth(alphaImg, nullptr, p);
    CHECK_NEAR(alphaDepth.at(0, 0), 0.25f, 1e-6);
    CHECK_NEAR(alphaDepth.at(5, 5), 0.8f, 1e-6);
    CHECK_NEAR(alphaDepth.at(6, 5), 1.0f, 1e-6);

    // RadialDistance: 0 at optical center, ~1 at farthest corner.
    p.depthSource = DepthSource::RadialDistance;
    p.opticCenterX = 0.5f;
    p.opticCenterY = 0.5f;
    const ScalarField radial = extractNormalizedDepth(input, nullptr, p);
    const float centerVal = radial.at(w / 2, h / 2);
    const float cornerVal = radial.at(0, 0);
    CHECK(centerVal < 0.05f);
    CHECK(cornerVal > 0.9f && cornerVal <= 1.0f);
    CHECK(radial.at(w / 4, h / 2) > centerVal);
    CHECK(radial.at(w / 4, h / 2) < cornerVal);

    // FlatPlane: uniform field at rackFocus + 0.3 (clamped).
    p.depthSource = DepthSource::FlatPlane;
    p.rackFocus = 0.35f;
    const ScalarField flat = extractNormalizedDepth(input, nullptr, p);
    for (float v : flat.data) CHECK_NEAR(v, 0.65f, 1e-6);
    p.rackFocus = 0.9f;
    const ScalarField flatHigh = extractNormalizedDepth(input, nullptr, p);
    for (float v : flatHigh.data) CHECK_NEAR(v, 1.0f, 1e-6);

    // Gain & bias remap: d' = clamp((d - 0.5) * gain + 0.5 + bias, 0, 1).
    p.depthSource = DepthSource::FlatPlane;
    p.rackFocus = 0.1f;  // base 0.4
    p.depthGain = 2.0f;
    p.depthBias = 0.1f;  // (0.4 - 0.5) * 2 + 0.5 + 0.1 = 0.4
    const ScalarField graded = extractNormalizedDepth(input, nullptr, p);
    for (float v : graded.data) CHECK_NEAR(v, 0.4f, 1e-5);
}

void testLinearMetersMode() {
    const int w = 30, h = 10;
    const FloatImage input = makePointLightGrid(w, h);
    FloatImage meterDepth(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float z = (x < 10) ? 1.5f : ((x < 20) ? 3.0f : 6.0f);
            meterDepth.at(x, y) = {z, z, z, 1.0f};
        }
    }

    IrisParams p;
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::LinearMeters;
    p.focusNearM = 1.0f;
    p.focusFarM = 9.0f;
    p.focusDistanceM = 3.0f;
    p.blurRadiusPx = 20.0f;
    p.focusBand = 0.02f;
    p.spreadForeground = false;
    p.protectEdges = false;

    const DepthFocusOutput out = computeDepthAndCoC(input, &meterDepth, p, makeCtx(w, h));
    CHECK(out.normalizedDepth.at(5, 5) < out.normalizedDepth.at(15, 5));
    CHECK(out.normalizedDepth.at(15, 5) < out.normalizedDepth.at(25, 5));
    CHECK_NEAR(out.normalizedDepth.at(15, 5), 0.75f, 1e-4);  // (1 - 1/3) / (1 - 1/9)
    CHECK(out.cocSigned.at(5, 5) < 0.0f);                    // 1.5m nearer than 3m focus
    CHECK_NEAR(out.cocSigned.at(15, 5), 0.0f, 1e-5);         // at focus distance
    CHECK(out.cocSigned.at(25, 5) > 0.0f);                   // 6m farther than 3m focus
    checkOutputBounds(out, p.blurRadiusPx);

    // Values outside [nearM, farM] clamp cleanly to [0, 1].
    FloatImage extreme(w, h, {0.1f, 0.1f, 0.1f, 1.0f});
    extreme.at(0, 0) = {50.0f, 50.0f, 50.0f, 1.0f};
    const ScalarField clamped = extractNormalizedDepth(input, &extreme, p);
    CHECK_NEAR(clamped.at(0, 0), 1.0f, 1e-6);
    CHECK_NEAR(clamped.at(5, 5), 0.0f, 1e-6);
}

void testFieldCurvature() {
    const int w = 65, h = 65;
    const FloatImage input = makePointLightGrid(w, h);
    const FloatImage flatDepth(w, h, {0.5f, 0.5f, 0.5f, 1.0f});

    IrisParams p;
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::PositiveZ;
    p.rackFocus = 0.5f;
    p.blurRadiusPx = 25.0f;
    p.focusBand = 0.01f;
    p.opticCenterX = 0.5f;
    p.opticCenterY = 0.5f;
    p.spreadForeground = false;
    p.protectEdges = false;

    p.fieldCurvature = 0.0f;
    const DepthFocusOutput flat = computeDepthAndCoC(input, &flatDepth, p, makeCtx(w, h));
    for (float v : flat.cocSigned.data) CHECK_NEAR(v, 0.0f, 1e-6);

    p.fieldCurvature = 1.0f;
    const DepthFocusOutput curvedPos = computeDepthAndCoC(input, &flatDepth, p, makeCtx(w, h));
    CHECK_NEAR(curvedPos.cocSigned.at(w / 2, h / 2), 0.0f, 1e-4);
    CHECK(curvedPos.cocSigned.at(0, 0) < -1.0f);

    p.fieldCurvature = -1.0f;
    const DepthFocusOutput curvedNeg = computeDepthAndCoC(input, &flatDepth, p, makeCtx(w, h));
    CHECK_NEAR(curvedNeg.cocSigned.at(w / 2, h / 2), 0.0f, 1e-4);
    CHECK(curvedNeg.cocSigned.at(0, 0) > 1.0f);
    checkOutputBounds(curvedPos, p.blurRadiusPx);
    checkOutputBounds(curvedNeg, p.blurRadiusPx);
}

void testSpreadForeground() {
    const int w = 64, h = 64;
    const FloatImage input = makeForegroundSilhouette(w, h);
    // Silhouette occupies [16, 48) x [16, 48): near foreground inside, sharp mid-plane outside.
    FloatImage depthImg(w, h, {0.5f, 0.5f, 0.5f, 1.0f});
    for (int y = 16; y < 48; ++y) {
        for (int x = 16; x < 48; ++x) {
            depthImg.at(x, y) = {0.0f, 0.0f, 0.0f, 1.0f};
        }
    }

    IrisParams p;
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::PositiveZ;
    p.rackFocus = 0.5f;
    p.blurRadiusPx = 20.0f;
    p.focusBand = 0.02f;
    p.protectEdges = false;

    p.spreadForeground = false;
    const DepthFocusOutput noSpread = computeDepthAndCoC(input, &depthImg, p, makeCtx(w, h));
    CHECK(noSpread.cocSigned.at(32, 32) < -15.0f);
    CHECK_NEAR(noSpread.cocSigned.at(50, 32), 0.0f, 1e-6);
    CHECK_NEAR(noSpread.fgSpreadWeight.at(50, 32), 0.0f, 1e-6);

    p.spreadForeground = true;
    const DepthFocusOutput spread = computeDepthAndCoC(input, &depthImg, p, makeCtx(w, h));
    // Interior foreground remains strongly negative.
    CHECK(spread.cocSigned.at(32, 32) < -15.0f);
    // Bleeds past all four silhouette edges into the sharp background.
    CHECK(spread.cocSigned.at(50, 32) < 0.0f);
    CHECK(spread.cocSigned.at(13, 32) < 0.0f);
    CHECK(spread.cocSigned.at(32, 50) < 0.0f);
    CHECK(spread.cocSigned.at(32, 13) < 0.0f);
    CHECK(spread.fgSpreadWeight.at(50, 32) > 0.0f);
    CHECK(spread.fgSpreadWeight.at(32, 50) > 0.0f);
    // Spread decays smoothly with distance and stops beyond ~0.5 * blurRadiusPx.
    CHECK(spread.cocSigned.at(50, 32) < spread.cocSigned.at(54, 32));
    CHECK_NEAR(spread.cocSigned.at(62, 32), 0.0f, 1e-6);
    CHECK_NEAR(spread.fgSpreadWeight.at(62, 32), 0.0f, 1e-6);
    // Spread weight inside the blurred foreground is high.
    CHECK(spread.fgSpreadWeight.at(32, 32) > 0.8f);
    checkOutputBounds(spread, p.blurRadiusPx);
}

// Regression: a single small foreground object must NOT wipe out background CoC
// across the rest of the frame. (Previously `spreadPx (>= 0) > -cocSigned` was
// always true for background pixels, zeroing background blur whenever any
// foreground pixel existed — reproduced in real AE with Auto depth + rack=0.03.)
void testSpreadForegroundPreservesDistantBackgroundCoC() {
    const int w = 96, h = 64;
    const FloatImage input = makeForegroundSilhouette(w, h);
    // Far, strongly defocused background (depth 1.0) with a small near foreground square.
    FloatImage depthImg(w, h, {1.0f, 1.0f, 1.0f, 1.0f});
    for (int y = 24; y < 36; ++y) {
        for (int x = 12; x < 24; ++x) {
            depthImg.at(x, y) = {0.0f, 0.0f, 0.0f, 1.0f};
        }
    }

    IrisParams p;
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::PositiveZ;
    p.rackFocus = 0.35f;
    p.blurRadiusPx = 20.0f;
    p.focusBand = 0.04f;
    p.protectEdges = false;

    p.spreadForeground = false;
    const DepthFocusOutput noSpread = computeDepthAndCoC(input, &depthImg, p, makeCtx(w, h));
    CHECK(noSpread.cocSigned.at(70, 32) > 10.0f);

    p.spreadForeground = true;
    const DepthFocusOutput spread = computeDepthAndCoC(input, &depthImg, p, makeCtx(w, h));
    // Distant background keeps its positive (background) CoC — identical to no-spread.
    CHECK_NEAR(spread.cocSigned.at(70, 32), noSpread.cocSigned.at(70, 32), 1e-5);
    CHECK_NEAR(spread.cocSigned.at(90, 5), noSpread.cocSigned.at(90, 5), 1e-5);
    CHECK(spread.cocAbs.at(70, 32) > 10.0f);
    // Foreground interior stays negative and still bleeds just outside its edge.
    CHECK(spread.cocSigned.at(18, 30) < -10.0f);
    CHECK(spread.cocSigned.at(26, 30) < 0.0f);
    checkOutputBounds(spread, p.blurRadiusPx);

    // Same scenario with Auto depth + very near rack focus (the exact AE host repro):
    // top of frame is far (depth ~0.68) and must stay background-blurred even though
    // the bottom rows fall slightly in front of the focal plane.
    IrisParams pa;
    pa.depthSource = DepthSource::AutoLumaGradient;
    pa.depthMode = DepthMode::PositiveZ;
    pa.rackFocus = 0.03f;
    pa.focusBand = 0.04f;
    pa.blurRadiusPx = 24.0f;
    pa.spreadForeground = true;
    FloatImage darkScene(w, h, {0.03f, 0.03f, 0.05f, 1.0f});
    const DepthFocusOutput autoOut = computeDepthAndCoC(darkScene, nullptr, pa, makeCtx(w, h));
    CHECK(autoOut.cocSigned.at(w / 2, 2) > 10.0f);
    CHECK(autoOut.cocSigned.at(w / 2, h / 2) > 5.0f);
    checkOutputBounds(autoOut, pa.blurRadiusPx);
}

void testProtectEdges() {
    const int w = 64, h = 64;
    const FloatImage input = makeForegroundSilhouette(w, h);
    // Sharp in-focus foreground silhouette in front of a far blurred background.
    FloatImage depthImg(w, h, {1.0f, 1.0f, 1.0f, 1.0f});
    for (int y = 16; y < 48; ++y) {
        for (int x = 16; x < 48; ++x) {
            depthImg.at(x, y) = {0.5f, 0.5f, 0.5f, 1.0f};
        }
    }

    IrisParams p;
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::PositiveZ;
    p.rackFocus = 0.5f;
    p.blurRadiusPx = 20.0f;
    p.focusBand = 0.02f;
    p.spreadForeground = false;

    p.protectEdges = false;
    const DepthFocusOutput unprot = computeDepthAndCoC(input, &depthImg, p, makeCtx(w, h));
    p.protectEdges = true;
    const DepthFocusOutput prot = computeDepthAndCoC(input, &depthImg, p, makeCtx(w, h));

    // Sharp foreground silhouette stays pinned at zero CoC right up to the edge.
    CHECK_NEAR(prot.cocSigned.at(32, 32), 0.0f, 1e-6);
    CHECK_NEAR(prot.cocSigned.at(47, 32), 0.0f, 1e-6);
    CHECK_NEAR(prot.cocSigned.at(16, 32), 0.0f, 1e-6);

    // Background CoC immediately behind the silhouette is suppressed...
    CHECK(unprot.cocSigned.at(48, 32) > 15.0f);
    CHECK(prot.cocSigned.at(48, 32) > 0.0f);
    CHECK(prot.cocSigned.at(48, 32) < unprot.cocSigned.at(48, 32) * 0.75f);
    // ...while distant background blur is untouched.
    CHECK_NEAR(prot.cocSigned.at(62, 32), unprot.cocSigned.at(62, 32), 1e-3);
    CHECK_NEAR(prot.cocSigned.at(32, 2), unprot.cocSigned.at(32, 2), 1e-3);
    checkOutputBounds(prot, p.blurRadiusPx);
}

void testEdgeCasesAndRobustness() {
    const RenderContext emptyCtx = makeCtx(0, 0);
    const FloatImage emptyImg;
    IrisParams p;
    const ScalarField emptyDepth = extractNormalizedDepth(emptyImg, nullptr, p);
    CHECK(emptyDepth.empty());
    const DepthFocusOutput emptyOut = computeDepthAndCoC(emptyImg, nullptr, p, emptyCtx);
    CHECK(emptyOut.normalizedDepth.empty());
    CHECK(emptyOut.cocSigned.empty());
    CHECK(emptyOut.cocAbs.empty());
    CHECK(emptyOut.fgSpreadWeight.empty());

    // 1x1 image across every depth source and mode.
    const FloatImage onePx(1, 1, {0.4f, 0.6f, 0.2f, 0.7f});
    const RenderContext oneCtx = makeCtx(1, 1);
    const DepthSource sources[] = {DepthSource::AutoLumaGradient, DepthSource::ExternalLayer,
                                   DepthSource::AlphaChannel, DepthSource::RadialDistance,
                                   DepthSource::FlatPlane};
    const DepthMode modes[] = {DepthMode::PositiveZ, DepthMode::NegativeZ,
                               DepthMode::Normalized, DepthMode::LinearMeters};
    for (DepthSource s : sources) {
        for (DepthMode m : modes) {
            p.depthSource = s;
            p.depthMode = m;
            const DepthFocusOutput out = computeDepthAndCoC(onePx, &onePx, p, oneCtx);
            CHECK(out.normalizedDepth.width == 1 && out.normalizedDepth.height == 1);
            checkOutputBounds(out, p.blurRadiusPx);
        }
    }

    // Non-finite pixels and hostile parameter values never produce NaN/Inf.
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();
    FloatImage nasty(16, 16, {nanVal, infVal, -infVal, nanVal});
    nasty.at(3, 3) = {1e20f, -1e20f, 0.5f, 2.0f};
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::LinearMeters;
    p.blurRadiusPx = 16.0f;
    p.focusNearM = 0.0f;
    p.focusFarM = 0.0f;
    p.focusDistanceM = nanVal;
    p.fieldCurvature = 5.0f;
    p.depthGain = nanVal;
    p.depthBias = infVal;
    p.opticCenterX = nanVal;
    const DepthFocusOutput nastyOut = computeDepthAndCoC(nasty, &nasty, p, makeCtx(16, 16));
    checkOutputBounds(nastyOut, 16.0f);

    // Wide ramp + spread + protect + curvature stress test.
    const FloatImage grid = makePointLightGrid(96, 54, 12, 5.0f);
    const FloatImage ramp = makeHorizontalDepthRamp(96, 54, true);
    IrisParams sp;
    sp.depthSource = DepthSource::ExternalLayer;
    sp.blurRadiusPx = 40.0f;
    sp.fieldCurvature = -0.8f;
    sp.spreadForeground = true;
    sp.protectEdges = true;
    const DepthFocusOutput stress = computeDepthAndCoC(grid, &ramp, sp, makeCtx(96, 54));
    checkOutputBounds(stress, sp.blurRadiusPx);
}

// ---------------------------------------------------------------------------
// Squad 3 audit regressions & boundary sweeps
// ---------------------------------------------------------------------------

// Finiteness + internal consistency check with an explicit finite CoC ceiling.
void checkFiniteConsistent(const DepthFocusOutput& out, int w, int h, double maxBlurBound) {
    CHECK(out.normalizedDepth.width == w && out.normalizedDepth.height == h);
    CHECK(out.cocSigned.width == w && out.cocSigned.height == h);
    CHECK(out.cocAbs.width == w && out.cocAbs.height == h);
    CHECK(out.fgSpreadWeight.width == w && out.fgSpreadWeight.height == h);
    CHECK(fieldAllFinite(out.normalizedDepth));
    CHECK(fieldAllFinite(out.cocSigned));
    CHECK(fieldAllFinite(out.cocAbs));
    CHECK(fieldAllFinite(out.fgSpreadWeight));
    const double maxFg = maxBlurBound * 1.15 + 1e-2;
    const double maxBg = maxBlurBound * 1.00 + 1e-2;
    for (size_t i = 0; i < out.normalizedDepth.data.size(); ++i) {
        const float d = out.normalizedDepth.data[i];
        const float cs = out.cocSigned.data[i];
        const float ca = out.cocAbs.data[i];
        const float fw = out.fgSpreadWeight.data[i];
        CHECK(std::isfinite(d) && d >= 0.0f && d <= 1.0f);
        CHECK(std::isfinite(cs) && cs >= -maxFg && cs <= maxBg);
        CHECK(std::isfinite(ca) && ca >= 0.0f && ca <= maxFg);
        CHECK_NEAR(ca, std::fabs(cs), 1e-5);
        CHECK(std::isfinite(fw) && fw >= 0.0f && fw <= 1.0f);
        if (cs >= 0.0f) CHECK(fw == 0.0f);
    }
}

// Regression: FlatPlane encoded its raw target in post-mode space without
// pre-inverting for NegativeZ, so NegativeZ landed the plane on / in front of
// the focal plane instead of 0.3 behind it.
void testFlatPlaneAllDepthModesRegression() {
    const int w = 16, h = 12;
    const FloatImage input(w, h, PixelF{0.4f, 0.4f, 0.4f, 1.0f});
    const RenderContext ctx = makeCtx(w, h);
    const DepthMode modes[4] = {DepthMode::PositiveZ, DepthMode::NegativeZ,
                                DepthMode::Normalized, DepthMode::LinearMeters};

    for (float rack : {0.0f, 0.35f, 0.7f, 1.0f}) {
        for (DepthMode mode : modes) {
            IrisParams p;
            p.depthSource = DepthSource::FlatPlane;
            p.depthMode = mode;
            p.rackFocus = rack;
            p.focusDistanceM = 0.85f + rack * (8.0f - 0.85f);
            p.blurRadiusPx = 20.0f;
            p.focusBand = 0.02f;
            p.spreadForeground = false;
            p.protectEdges = false;

            const ScalarField d = extractNormalizedDepth(input, nullptr, p);
            const DepthFocusOutput out = computeDepthAndCoC(input, nullptr, p, ctx);
            checkFiniteConsistent(out, w, h, p.blurRadiusPx);

            const float focusNorm = (mode == DepthMode::LinearMeters)
                                        ? ((1.0f / 0.85f - 1.0f / p.focusDistanceM) /
                                           (1.0f / 0.85f - 1.0f / 8.0f))
                                        : rack;
            const float expected = std::min(1.0f, focusNorm + 0.3f);
            CHECK_NEAR(d.at(0, 0), expected, 1e-4);
            CHECK_NEAR(d.at(w - 1, h - 1), expected, 1e-4);
            if (rack < 0.7f) {
                // FlatPlane sits behind focus -> background (positive) CoC in every mode.
                CHECK(out.cocSigned.at(w / 2, h / 2) > 0.0f);
            }
        }
    }

    // NegativeZ and PositiveZ FlatPlane outputs must now agree exactly.
    IrisParams pos, neg;
    pos.depthSource = neg.depthSource = DepthSource::FlatPlane;
    pos.rackFocus = neg.rackFocus = 0.35f;
    pos.blurRadiusPx = neg.blurRadiusPx = 20.0f;
    pos.focusBand = neg.focusBand = 0.02f;
    pos.depthMode = DepthMode::PositiveZ;
    neg.depthMode = DepthMode::NegativeZ;
    const DepthFocusOutput oPos = computeDepthAndCoC(input, nullptr, pos, ctx);
    const DepthFocusOutput oNeg = computeDepthAndCoC(input, nullptr, neg, ctx);
    CHECK(std::memcmp(oPos.normalizedDepth.data.data(), oNeg.normalizedDepth.data.data(),
                      oPos.normalizedDepth.data.size() * sizeof(float)) == 0);
    CHECK(std::memcmp(oPos.cocSigned.data.data(), oNeg.cocSigned.data.data(),
                      oPos.cocSigned.data.size() * sizeof(float)) == 0);
}

// Full 5 DepthSource x 4 DepthMode sweep with spread/protect toggles and
// matched / mismatched / tiny external buffers.
void testSourceModeMatrixSweep() {
    const int w = 24, h = 18;
    FloatImage input(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float t = static_cast<float>(x) / static_cast<float>(w - 1);
            input.at(x, y) = PixelF{t, 1.0f - t, t, t};
        }
    }
    const FloatImage extMatch = makeHorizontalDepthRamp(w, h, false);
    const FloatImage extSmall(1, 1, PixelF{0.6f, 0.6f, 0.6f, 1.0f});
    const FloatImage extStrip = makeHorizontalDepthRamp(7, 1, true);
    FloatImage extMeters(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float m = 0.2f + 20.0f * static_cast<float>(x) / static_cast<float>(w - 1);
            extMeters.at(x, y) = PixelF{m, m, m, 1.0f};
        }
    }

    const DepthSource sources[5] = {DepthSource::AutoLumaGradient, DepthSource::ExternalLayer,
                                    DepthSource::AlphaChannel, DepthSource::RadialDistance,
                                    DepthSource::FlatPlane};
    const DepthMode modes[4] = {DepthMode::PositiveZ, DepthMode::NegativeZ,
                                DepthMode::Normalized, DepthMode::LinearMeters};
    const FloatImage* exts[4] = {&extMatch, &extSmall, &extStrip, &extMeters};

    for (DepthSource src : sources) {
        for (DepthMode mode : modes) {
            for (const FloatImage* ext : exts) {
                for (int flags = 0; flags < 4; ++flags) {
                    IrisParams p;
                    p.depthSource = src;
                    p.depthMode = mode;
                    p.rackFocus = 0.4f;
                    p.focusDistanceM = 2.0f;
                    p.focusNearM = 0.5f;
                    p.focusFarM = 12.0f;
                    p.blurRadiusPx = 14.0f;
                    p.focusBand = 0.03f;
                    p.fieldCurvature = 0.5f;
                    p.spreadForeground = (flags & 1) != 0;
                    p.protectEdges = (flags & 2) != 0;
                    const ScalarField d = extractNormalizedDepth(input, ext, p);
                    CHECK(d.width == w && d.height == h && fieldAllFinite(d));
                    for (float v : d.data) CHECK(v >= 0.0f && v <= 1.0f);
                    const DepthFocusOutput out = computeDepthAndCoC(input, ext, p, makeCtx(w, h));
                    checkFiniteConsistent(out, w, h, p.blurRadiusPx);
                }
            }
        }
    }

    // Squad 2 contract: Near/Far Ref drive LinearMeters regardless of breathingEnabled,
    // rackFocus is ignored in LinearMeters, and focusDistanceM is ignored otherwise.
    {
        IrisParams a, b;
        a.depthSource = b.depthSource = DepthSource::ExternalLayer;
        a.depthMode = b.depthMode = DepthMode::LinearMeters;
        a.focusNearM = b.focusNearM = 0.5f;
        a.focusFarM = b.focusFarM = 10.0f;
        a.focusDistanceM = b.focusDistanceM = 2.0f;
        a.rackFocus = 0.0f;
        b.rackFocus = 1.0f;
        a.breathingEnabled = false;
        b.breathingEnabled = true;
        const DepthFocusOutput oa = computeDepthAndCoC(input, &extMeters, a, makeCtx(w, h));
        const DepthFocusOutput ob = computeDepthAndCoC(input, &extMeters, b, makeCtx(w, h));
        CHECK(std::memcmp(oa.cocSigned.data.data(), ob.cocSigned.data.data(),
                          oa.cocSigned.data.size() * sizeof(float)) == 0);

        IrisParams c = a;
        c.breathingEnabled = false;
        c.focusNearM = 1.0f;
        c.focusFarM = 20.0f;
        const ScalarField da = extractNormalizedDepth(input, &extMeters, a);
        const ScalarField dc = extractNormalizedDepth(input, &extMeters, c);
        CHECK(da.at(0, 0) == 0.0f && dc.at(0, 0) == 0.0f);
        CHECK(da.at(w - 1, 0) == 1.0f && dc.at(w - 1, 0) == 1.0f);
        // At x=6 (~5.4 m) both ranges interpolate smoothly but to different values.
        CHECK(std::fabs(da.at(6, 0) - dc.at(6, 0)) > 0.05f);
    }
}

// Extreme / degenerate / non-finite parameters: zero, subnormal, huge, Inf, NaN.
void testExtremeAndNonFiniteParams() {
    const int w = 16, h = 16;
    const FloatImage input(w, h, PixelF{0.5f, 0.5f, 0.5f, 0.5f});
    const FloatImage ramp = makeHorizontalDepthRamp(w, h, false);
    const RenderContext ctx = makeCtx(w, h);
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // Blur radius sweep: 0, negative, subnormal, tiny, huge (regression: 3e38 used to
    // overflow maxFgPx to +Inf and silently zero the foreground CoC), Inf, NaN.
    const float blurs[] = {0.0f, -10.0f, 1e-45f, 1e-38f, 1e-3f, 30.0f, 500.0f, 3.0e38f, inf, qnan};
    for (float b : blurs) {
        IrisParams p;
        p.depthSource = DepthSource::ExternalLayer;
        p.rackFocus = 0.5f;
        p.focusBand = 0.02f;
        p.blurRadiusPx = b;
        p.spreadForeground = true;
        p.protectEdges = true;
        const DepthFocusOutput out = computeDepthAndCoC(input, &ramp, p, ctx);
        double bound = std::isfinite(b) ? std::min(static_cast<double>(b), 1.0e5) : 28.0;
        checkFiniteConsistent(out, w, h, std::max(0.0, bound));
        if (b == 3.0e38f) {
            // Must saturate at the finite ceiling with large FG blur, not collapse to 0.
            // (With spread on, a 1e5 px foreground radius covers the whole 16 px frame.)
            CHECK(out.cocSigned.at(0, h / 2) < -1000.0f);
            p.spreadForeground = false;
            p.protectEdges = false;
            const DepthFocusOutput noSpread = computeDepthAndCoC(input, &ramp, p, ctx);
            CHECK(noSpread.cocSigned.at(0, h / 2) < -1000.0f);
            CHECK(noSpread.cocSigned.at(w - 1, h / 2) > 1000.0f);
        }
        if (b == 1e-45f) {
            // Subnormal blur: foreground weight stays in [0, 1], never NaN from 1/maxFg.
            CHECK(out.fgSpreadWeight.at(0, h / 2) > 0.5f);
        }
    }

    // Focus band sweep: 0, tiny, full, huge, Inf, NaN (no div-by-zero on knee).
    for (float band : {0.0f, 1e-8f, 0.02f, 2.0f, 3.0e38f, inf, qnan}) {
        IrisParams p;
        p.depthSource = DepthSource::ExternalLayer;
        p.rackFocus = 0.5f;
        p.focusBand = band;
        p.blurRadiusPx = 10.0f;
        const DepthFocusOutput out = computeDepthAndCoC(input, &ramp, p, ctx);
        checkFiniteConsistent(out, w, h, p.blurRadiusPx);
        // Inf falls back to the 0.035 default; finite bands >= 2 pin the whole frame sharp.
        if (band == 2.0f || band == 3.0e38f) {
            for (float v : out.cocSigned.data) CHECK(v == 0.0f);
        }
    }

    // Depth gain / bias extremes (double path must saturate to 0/1, not reset to 0.5).
    {
        IrisParams p;
        p.depthSource = DepthSource::ExternalLayer;
        p.depthGain = 3.0e38f;
        p.depthBias = 3.0e38f;
        const ScalarField hi = extractNormalizedDepth(input, &ramp, p);
        for (float v : hi.data) CHECK_NEAR(v, 1.0f, 1e-6);
        p.depthGain = 3.0e38f;
        p.depthBias = -3.0e38f;
        const ScalarField lo = extractNormalizedDepth(input, &ramp, p);
        for (float v : lo.data) CHECK(v == 0.0f);
        // Huge gain with zero bias saturates both ends cleanly (old float path gave 0.5).
        p.depthGain = 3.0e38f;
        p.depthBias = 0.0f;
        const ScalarField sat = extractNormalizedDepth(input, &ramp, p);
        CHECK(sat.at(0, 0) == 0.0f && sat.at(w - 1, 0) == 1.0f);
    }

    // Focus Dist / Near Ref / Far Ref degenerate & extreme values in LinearMeters.
    {
        const float nanInfVals[] = {0.0f, -5.0f, 1e-4f, 2.0f, 1.0e8f, 3.0e38f, inf, qnan};
        for (float fd : nanInfVals) {
            for (float nr : nanInfVals) {
                for (float fr : {nr, nr * 0.5f, 8.0f, qnan}) {
                    IrisParams p;
                    p.depthSource = DepthSource::ExternalLayer;
                    p.depthMode = DepthMode::LinearMeters;
                    p.focusDistanceM = fd;
                    p.focusNearM = nr;
                    p.focusFarM = fr;
                    p.blurRadiusPx = 12.0f;
                    const ScalarField d = extractNormalizedDepth(input, &ramp, p);
                    CHECK(fieldAllFinite(d));
                    for (float v : d.data) CHECK(v >= 0.0f && v <= 1.0f);
                    const DepthFocusOutput out = computeDepthAndCoC(input, &ramp, p, ctx);
                    checkFiniteConsistent(out, w, h, p.blurRadiusPx);
                }
            }
        }
        // Regression: Near Ref = 1e8, Far Ref = 5e7 used to collapse farM == nearM
        // (nearM + 1.0f rounds back to nearM), making the mapping a hard 0/1 step.
        IrisParams p;
        p.depthSource = DepthSource::ExternalLayer;
        p.depthMode = DepthMode::LinearMeters;
        p.focusNearM = 1.0e8f;
        p.focusFarM = 5.0e7f;
        const FloatImage strip(3, 1, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
        FloatImage zBuf(3, 1);
        zBuf.at(0, 0) = PixelF{5.0e5f, 5.0e5f, 5.0e5f, 1.0f};
        zBuf.at(1, 0) = PixelF{9.95e5f, 9.95e5f, 9.95e5f, 1.0f};
        zBuf.at(2, 0) = PixelF{2.0e6f, 2.0e6f, 2.0e6f, 1.0f};
        const ScalarField d = extractNormalizedDepth(strip, &zBuf, p);
        CHECK(d.at(0, 0) == 0.0f);
        CHECK(d.at(1, 0) > 0.1f && d.at(1, 0) < 0.9f);
        CHECK(d.at(2, 0) == 1.0f);
    }

    // NaN / Inf / negative in every remaining float parameter + NaN pixels in buffers.
    {
        FloatImage dirty(w, h, PixelF{qnan, inf, -inf, qnan});
        dirty.at(3, 3) = PixelF{3.0e38f, 3.0e38f, 3.0e38f, 1.0f};
        FloatImage dirtyDepth(w, h, PixelF{qnan, -inf, inf, 1.0f});
        dirtyDepth.at(4, 4) = PixelF{0.7f, 0.7f, 0.7f, 1.0f};
        const DepthSource sources[5] = {DepthSource::AutoLumaGradient, DepthSource::ExternalLayer,
                                        DepthSource::AlphaChannel, DepthSource::RadialDistance,
                                        DepthSource::FlatPlane};
        for (DepthSource src : sources) {
            IrisParams p;
            p.depthSource = src;
            p.rackFocus = qnan;
            p.focusDistanceM = inf;
            p.blurRadiusPx = 16.0f;
            p.focusBand = qnan;
            p.depthGain = qnan;
            p.depthBias = -inf;
            p.fieldCurvature = inf;
            p.opticCenterX = qnan;
            p.opticCenterY = -inf;
            p.spreadForeground = true;
            p.protectEdges = true;
            const DepthFocusOutput out = computeDepthAndCoC(dirty, &dirtyDepth, p, ctx);
            checkFiniteConsistent(out, w, h, p.blurRadiusPx);
        }
        // Out-of-range finite rackFocus / fieldCurvature / opticCenter clamp cleanly.
        IrisParams p;
        p.depthSource = DepthSource::RadialDistance;
        p.rackFocus = -3.0f;
        p.fieldCurvature = 50.0f;
        p.opticCenterX = -100.0f;
        p.opticCenterY = 100.0f;
        p.blurRadiusPx = 16.0f;
        checkFiniteConsistent(computeDepthAndCoC(input, nullptr, p, ctx), w, h, p.blurRadiusPx);
        p.rackFocus = 3.0f;
        p.fieldCurvature = -50.0f;
        checkFiniteConsistent(computeDepthAndCoC(input, nullptr, p, ctx), w, h, p.blurRadiusPx);
    }
}

// Tiny / degenerate image dimensions and malformed buffers (ASan OOB regressions).
void testTinyAndMalformedImages() {
    // Negative dimensions are built via member assignment because the frozen
    // FloatImage(w, h) constructor throws std::length_error on negative w * h.
    const int dims[][2] = {{0, 0}, {0, 5}, {5, 0}, {-3, 4}, {4, -3}, {1, 1}, {1, 7}, {7, 1}, {2, 2}, {3, 1}};
    for (const auto& wh : dims) {
        const int w = wh[0], h = wh[1];
        FloatImage img, ext;
        if (w > 0 && h > 0) {
            img = FloatImage(w, h, PixelF{0.5f, 0.5f, 0.5f, 0.5f});
            ext = FloatImage(w, h, PixelF{0.1f, 0.1f, 0.1f, 1.0f});
            if (w > 1) {
                for (int y = 0; y < h; ++y) {
                    ext.at(w - 1, y) = PixelF{1.0f, 1.0f, 1.0f, 1.0f};
                }
            }
        } else {
            img.width = w;
            img.height = h;
            ext.width = w;
            ext.height = h;
        }
        for (int flags = 0; flags < 4; ++flags) {
            IrisParams p;
            p.depthSource = DepthSource::ExternalLayer;
            p.rackFocus = 0.5f;
            p.focusBand = 0.0f;
            p.blurRadiusPx = 8.0f;
            p.spreadForeground = (flags & 1) != 0;
            p.protectEdges = (flags & 2) != 0;
            const DepthFocusOutput out = computeDepthAndCoC(img, &ext, p, makeCtx(w, h));
            if (w <= 0 || h <= 0) {
                CHECK(out.normalizedDepth.empty());
                CHECK(out.cocSigned.empty());
                CHECK(out.cocAbs.empty());
                CHECK(out.fgSpreadWeight.empty());
            } else {
                checkFiniteConsistent(out, w, h, p.blurRadiusPx);
            }
        }
    }

    // Malformed buffers (pixels.size() < width * height) must not read out of bounds.
    FloatImage malformed;
    malformed.width = 16;
    malformed.height = 16;
    malformed.pixels.resize(1, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
    IrisParams p;
    p.blurRadiusPx = 12.0f;
    CHECK(extractNormalizedDepth(malformed, nullptr, p).empty());
    const DepthFocusOutput out = computeDepthAndCoC(malformed, nullptr, p, makeCtx(16, 16));
    CHECK(out.normalizedDepth.empty() && out.cocSigned.empty());

    // Malformed external depth falls back to AutoLumaGradient instead of reading OOB.
    const FloatImage ok(8, 8, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
    p.depthSource = DepthSource::ExternalLayer;
    const DepthFocusOutput fb = computeDepthAndCoC(ok, &malformed, p, makeCtx(8, 8));
    checkFiniteConsistent(fb, 8, 8, p.blurRadiusPx);
}

// Bit-for-bit determinism across repeated calls (identical inputs -> identical outputs).
void testDeterminism() {
    const int w = 37, h = 23;
    const FloatImage grid = makePointLightGrid(w, h, 6, 4.0f);
    const FloatImage ramp = makeHorizontalDepthRamp(w, h, true);
    for (int flags = 0; flags < 4; ++flags) {
        IrisParams p;
        p.depthSource = DepthSource::ExternalLayer;
        p.rackFocus = 0.42f;
        p.blurRadiusPx = 18.0f;
        p.focusBand = 0.025f;
        p.fieldCurvature = -0.6f;
        p.spreadForeground = (flags & 1) != 0;
        p.protectEdges = (flags & 2) != 0;
        const DepthFocusOutput a = computeDepthAndCoC(grid, &ramp, p, makeCtx(w, h));
        const DepthFocusOutput b = computeDepthAndCoC(grid, &ramp, p, makeCtx(w, h));
        CHECK(std::memcmp(a.normalizedDepth.data.data(), b.normalizedDepth.data.data(),
                          a.normalizedDepth.data.size() * sizeof(float)) == 0);
        CHECK(std::memcmp(a.cocSigned.data.data(), b.cocSigned.data.data(),
                          a.cocSigned.data.size() * sizeof(float)) == 0);
        CHECK(std::memcmp(a.cocAbs.data.data(), b.cocAbs.data.data(),
                          a.cocAbs.data.size() * sizeof(float)) == 0);
        CHECK(std::memcmp(a.fgSpreadWeight.data.data(), b.fgSpreadWeight.data.data(),
                          a.fgSpreadWeight.data.size() * sizeof(float)) == 0);
    }
}

// Regression: normalizedRadiusSquared mapped opticCenter onto [0, w] x [0, h] instead of
// the pixel-center grid [0, w - 1] x [0, h - 1] used by aberrations.cpp / breathing.cpp.
// That made RadialDistance and fieldCurvature left/right & top/bottom asymmetric on even
// dimensions, made opticCenter=0 and opticCenter=1 non-mirror-images, disagreed with the
// aberration optical axis by 0.5-1 px, and returned depth 1.0 (farthest corner) on 1x1.
void testOpticalCenterSymmetryAndAlignment() {
    const int w = 64, h = 48;  // even dimensions expose the half-pixel drift
    const FloatImage input(w, h, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
    const RenderContext ctx = makeCtx(w, h);

    // 1. Centered RadialDistance is exactly mirror-symmetric on even dimensions and
    //    reaches 1.0 at all four corners.
    {
        IrisParams p;
        p.depthSource = DepthSource::RadialDistance;
        p.depthMode = DepthMode::PositiveZ;
        p.opticCenterX = 0.5f;
        p.opticCenterY = 0.5f;
        const ScalarField r = extractNormalizedDepth(input, nullptr, p);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                CHECK_NEAR(r.at(x, y), r.at(w - 1 - x, y), 1e-6);
                CHECK_NEAR(r.at(x, y), r.at(x, h - 1 - y), 1e-6);
            }
        }
        CHECK_NEAR(r.at(0, 0), 1.0f, 1e-6);
        CHECK_NEAR(r.at(w - 1, 0), 1.0f, 1e-6);
        CHECK_NEAR(r.at(0, h - 1), 1.0f, 1e-6);
        CHECK_NEAR(r.at(w - 1, h - 1), 1.0f, 1e-6);
    }

    // 2. opticCenter = 0 and opticCenter = 1 are exact mirror images, with depth 0 on
    //    the first / last pixel column respectively (old code put cx = w, 1 px outside).
    {
        IrisParams pL;
        pL.depthSource = DepthSource::RadialDistance;
        pL.opticCenterX = 0.0f;
        pL.opticCenterY = 0.0f;
        IrisParams pR = pL;
        pR.opticCenterX = 1.0f;
        pR.opticCenterY = 1.0f;
        const ScalarField rL = extractNormalizedDepth(input, nullptr, pL);
        const ScalarField rR = extractNormalizedDepth(input, nullptr, pR);
        CHECK_NEAR(rL.at(0, 0), 0.0f, 1e-6);
        CHECK_NEAR(rR.at(w - 1, h - 1), 0.0f, 1e-6);
        CHECK_NEAR(rL.at(w - 1, h - 1), 1.0f, 1e-6);
        CHECK_NEAR(rR.at(0, 0), 1.0f, 1e-6);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                CHECK_NEAR(rL.at(x, y), rR.at(w - 1 - x, h - 1 - y), 1e-6);
            }
        }
    }

    // 3. Off-center axis (0.25, 0.75) sits on the exact pixel-grid coordinate
    //    (0.25 * (w - 1), 0.75 * (h - 1)) shared with aberrations.cpp, and
    //    fieldCurvature CoC is mirror-symmetric when centered on even dimensions.
    {
        IrisParams p;
        p.depthSource = DepthSource::RadialDistance;
        p.opticCenterX = 0.25f;
        p.opticCenterY = 0.75f;
        const ScalarField r = extractNormalizedDepth(input, nullptr, p);
        const int cxPx = static_cast<int>(std::lround(0.25 * (w - 1)));
        const int cyPx = static_cast<int>(std::lround(0.75 * (h - 1)));
        CHECK(r.at(cxPx, cyPx) < r.at(cxPx + 1, cyPx));
        CHECK(r.at(cxPx, cyPx) < r.at(cxPx, cyPx - 1));
        CHECK(r.at(cxPx, cyPx) < 0.01f);

        IrisParams pc;
        pc.depthSource = DepthSource::FlatPlane;
        pc.rackFocus = 0.35f;  // flat plane at 0.65
        pc.blurRadiusPx = 24.0f;
        pc.focusBand = 0.01f;
        pc.fieldCurvature = 0.8f;
        pc.opticCenterX = 0.5f;
        pc.opticCenterY = 0.5f;
        pc.spreadForeground = false;
        pc.protectEdges = false;
        const DepthFocusOutput fc = computeDepthAndCoC(input, nullptr, pc, ctx);
        checkFiniteConsistent(fc, w, h, pc.blurRadiusPx);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                CHECK_NEAR(fc.cocSigned.at(x, y), fc.cocSigned.at(w - 1 - x, y), 1e-4);
                CHECK_NEAR(fc.cocSigned.at(x, y), fc.cocSigned.at(x, h - 1 - y), 1e-4);
            }
        }
    }

    // 4. 1x1 and 1xN buffers: the single column/row lies on the optical axis at center.
    {
        IrisParams p;
        p.depthSource = DepthSource::RadialDistance;
        p.opticCenterX = 0.5f;
        p.opticCenterY = 0.5f;
        const FloatImage one(1, 1, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
        const ScalarField r1 = extractNormalizedDepth(one, nullptr, p);
        CHECK_NEAR(r1.at(0, 0), 0.0f, 1e-6);
        const FloatImage col(1, 9, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
        const ScalarField rc = extractNormalizedDepth(col, nullptr, p);
        CHECK_NEAR(rc.at(0, 4), 0.0f, 1e-6);
        CHECK_NEAR(rc.at(0, 0), 1.0f, 1e-6);
        CHECK_NEAR(rc.at(0, 8), 1.0f, 1e-6);
    }
}

}  // namespace

void testSpreadGuardExactnessAndPoolThreadBitIdentity() {
    struct Dim { int w, h; };
    const Dim dims[] = {{67, 41}, {1, 23}, {17, 1}, {7, 5}, {641, 359}};
    detail::setExecutorTestMaxHelpers(-1);
    for (const Dim d : dims) {
        FloatImage img(d.w, d.h, {0.3f, 0.4f, 0.5f, 1.0f});
        FloatImage depth(d.w, d.h, {0.9f, 0.9f, 0.9f, 1.0f});
        // Small near blob well separated from most of the distant background.
        for (int y = d.h / 4; y < d.h / 4 + std::max(1, d.h / 16); ++y) {
            for (int x = d.w / 4; x < d.w / 4 + std::max(1, d.w / 16); ++x) {
                depth.at(x, y) = {0.05f, 0.05f, 0.05f, 1.0f};
            }
        }
        IrisParams p;
        p.depthSource = DepthSource::ExternalLayer;
        p.depthMode = DepthMode::Normalized;
        p.rackFocus = 0.5f;
        p.focusBand = 0.03f;
        p.blurRadiusPx = 36.0f;
        p.spreadForeground = true;
        p.protectEdges = true;
        p.fieldCurvature = 0.15f;
        RenderContext ctx;
        ctx.width = d.w; ctx.height = d.h;

        detail::setThreadCountOverride(1);
        detail::setExecutorTestMaxHelpers(-1);
        const DepthFocusOutput ref = computeDepthAndCoC(img, &depth, p, ctx);

        // Positive spread guard: distant corner background keeps positive CoC (never wiped to 0).
        if (d.w >= 7 && d.h >= 7) {
            const float cornerCoc = ref.cocSigned.at(d.w - 1, d.h - 1);
            CHECK(cornerCoc > 0.5f);
            CHECK(cornerCoc == ref.cocAbs.at(d.w - 1, d.h - 1));
        }

        for (int th : {4, 8, 0}) {
            detail::setThreadCountOverride(th);
            detail::setExecutorTestMaxHelpers(-1);
            const DepthFocusOutput out = computeDepthAndCoC(img, &depth, p, ctx);
            CHECK(out.cocSigned.data == ref.cocSigned.data);
            CHECK(out.cocAbs.data == ref.cocAbs.data);
            CHECK(out.normalizedDepth.data == ref.normalizedDepth.data);
            CHECK(out.fgSpreadWeight.data == ref.fgSpreadWeight.data);
        }

        // Zero-worker inline fallback: identical parabolic & max dilation results.
        detail::setThreadCountOverride(0);
        detail::setExecutorTestMaxHelpers(0);
        const DepthFocusOutput inl = computeDepthAndCoC(img, &depth, p, ctx);
        CHECK(inl.cocSigned.data == ref.cocSigned.data);
        CHECK(inl.fgSpreadWeight.data == ref.fgSpreadWeight.data);
        detail::setExecutorTestMaxHelpers(-1);
    }
    detail::setThreadCountOverride(0);
}

int main() {
    testSpreadGuardExactnessAndPoolThreadBitIdentity();
    testPositiveVsNegativeZ();
    testFocusBandAndForegroundBackgroundSign();
    testZeroBlurRadius();
    testAutoLumaGradientAndFallback();
    testExternalResampleAndOtherSources();
    testLinearMetersMode();
    testFieldCurvature();
    testSpreadForeground();
    testSpreadForegroundPreservesDistantBackgroundCoC();
    testProtectEdges();
    testEdgeCasesAndRobustness();
    testFlatPlaneAllDepthModesRegression();
    testSourceModeMatrixSweep();
    testExtremeAndNonFiniteParams();
    testTinyAndMalformedImages();
    testDeterminism();
    testOpticalCenterSymmetryAndAlignment();
    return TEST_SUMMARY("depth_focus");
}
