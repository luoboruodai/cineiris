// CineIris — Focus Breathing unit tests (Seat 4)

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

#include "core/breathing.h"
#include "core/render_pipeline.h"
#include "test_helpers.h"  // sibling in tests/; resolves without extra -I flags

namespace {

using aliris::BreathingTransform;
using aliris::DepthMode;
using aliris::FloatImage;
using aliris::IrisParams;
using aliris::PixelF;
using aliris::RenderContext;
using aliris::applyFocusBreathing;
using aliris::computeBreathingTransform;
using aliris_test::allFinite;
using aliris_test::makeHorizontalDepthRamp;
using aliris_test::makePointLightGrid;

RenderContext makeCtx(int w, int h) {
    RenderContext ctx;
    ctx.width = w;
    ctx.height = h;
    ctx.pixelAspect = 1.0f;
    return ctx;
}

// Enabled breathing centered on the frame, parked at far focus (identity).
IrisParams makeBaseParams() {
    IrisParams p;
    p.breathingEnabled = true;
    p.breathingAmount = 0.35f;
    p.breathingX = 1.0f;
    p.breathingY = 1.0f;
    p.focusNearM = 0.85f;
    p.focusFarM = 8.0f;
    p.opticCenterX = 0.5f;
    p.opticCenterY = 0.5f;
    p.depthMode = DepthMode::PositiveZ;
    p.rackFocus = 1.0f;
    p.focusDistanceM = 8.0f;
    return p;
}

bool isIdentityTransform(const BreathingTransform& tr) {
    return tr.scaleX == 1.0f && tr.scaleY == 1.0f &&
           tr.shiftX == 0.0f && tr.shiftY == 0.0f &&
           tr.normalizedFocusPull == 0.0f;
}

bool sameImage(const FloatImage& a, const FloatImage& b, float tol) {
    if (a.width != b.width || a.height != b.height || a.pixels.size() != b.pixels.size()) {
        return false;
    }
    for (size_t i = 0; i < a.pixels.size(); ++i) {
        const PixelF& pa = a.pixels[i];
        const PixelF& pb = b.pixels[i];
        if (std::fabs(pa.r - pb.r) > tol || std::fabs(pa.g - pb.g) > tol ||
            std::fabs(pa.b - pb.b) > tol || std::fabs(pa.a - pb.a) > tol) {
            return false;
        }
    }
    return true;
}

FloatImage makeVerticalRamp(int w, int h) {
    FloatImage img(w, h);
    for (int y = 0; y < h; ++y) {
        const float t = (h > 1) ? static_cast<float>(y) / static_cast<float>(h - 1) : 0.5f;
        for (int x = 0; x < w; ++x) {
            img.at(x, y) = {t, t, t, 1.0f};
        }
    }
    return img;
}

FloatImage makeSingleSpot(int w, int h, int sx, int sy) {
    FloatImage img(w, h, {0.0f, 0.0f, 0.0f, 1.0f});
    img.at(sx, sy) = {1.0f, 1.0f, 1.0f, 1.0f};
    return img;
}

void findBrightest(const FloatImage& img, int& outX, int& outY) {
    float best = -std::numeric_limits<float>::infinity();
    outX = 0;
    outY = 0;
    for (int y = 0; y < img.height; ++y) {
        for (int x = 0; x < img.width; ++x) {
            const float v = img.at(x, y).r;
            if (v > best) {
                best = v;
                outX = x;
                outY = y;
            }
        }
    }
}

// 1. Disabled breathing -> exact identity transform and bit-identical image.
void testDisabledIsIdentity() {
    const int w = 64, h = 64;
    const FloatImage src = makePointLightGrid(w, h, 16);
    IrisParams p = makeBaseParams();
    p.breathingEnabled = false;
    p.rackFocus = 0.0f;        // near focus
    p.focusDistanceM = 0.85f;
    p.breathingAmount = 1.0f;
    p.opticCenterX = 0.8f;

    const BreathingTransform tr = computeBreathingTransform(p);
    CHECK(isIdentityTransform(tr));

    const FloatImage out = applyFocusBreathing(src, p, makeCtx(w, h));
    CHECK(sameImage(out, src, 0.0f));
}

// 2. Enabled + far focus -> identity in both rack-focus and LinearMeters modes.
void testFarFocusIsIdentity() {
    const int w = 64, h = 64;
    const FloatImage src = makePointLightGrid(w, h, 16);
    const RenderContext ctx = makeCtx(w, h);

    for (DepthMode mode : {DepthMode::PositiveZ, DepthMode::NegativeZ, DepthMode::Normalized}) {
        IrisParams p = makeBaseParams();
        p.depthMode = mode;
        p.rackFocus = 1.0f;  // far
        const BreathingTransform tr = computeBreathingTransform(p);
        CHECK(isIdentityTransform(tr));
        CHECK(sameImage(applyFocusBreathing(src, p, ctx), src, 0.0f));
    }

    IrisParams pm = makeBaseParams();
    pm.depthMode = DepthMode::LinearMeters;
    pm.focusDistanceM = pm.focusFarM;  // exactly far
    CHECK(isIdentityTransform(computeBreathingTransform(pm)));
    CHECK(sameImage(applyFocusBreathing(src, pm, ctx), src, 0.0f));

    pm.focusDistanceM = 40.0f;  // beyond far -> clamped to far
    CHECK(isIdentityTransform(computeBreathingTransform(pm)));
    CHECK(sameImage(applyFocusBreathing(src, pm, ctx), src, 0.0f));
}

// 3. Enabled + near focus -> FOV narrows (scale > 1), zoom is anchored & border-free.
void testNearFocusNarrowsFov() {
    const int w = 64, h = 64;
    const RenderContext ctx = makeCtx(w, h);
    const float expectedScale = 1.0f + 0.35f * 0.25f;  // 1.0875 (~8.75% zoom-in)

    IrisParams p = makeBaseParams();
    p.rackFocus = 0.0f;  // near
    BreathingTransform tr = computeBreathingTransform(p);
    CHECK(tr.scaleX > 1.0f);
    CHECK(tr.scaleY > 1.0f);
    CHECK_NEAR(tr.scaleX, expectedScale, 1e-5);
    CHECK_NEAR(tr.scaleY, expectedScale, 1e-5);
    CHECK_NEAR(tr.normalizedFocusPull, 1.0f, 1e-6);

    IrisParams pm = makeBaseParams();
    pm.depthMode = DepthMode::LinearMeters;
    pm.focusDistanceM = pm.focusNearM;  // near
    tr = computeBreathingTransform(pm);
    CHECK(tr.scaleX > 1.0f);
    CHECK_NEAR(tr.scaleX, expectedScale, 1e-5);
    CHECK_NEAR(tr.normalizedFocusPull, 1.0f, 1e-6);

    pm.focusDistanceM = 0.1f;  // closer than near -> clamped to near
    tr = computeBreathingTransform(pm);
    CHECK_NEAR(tr.scaleX, expectedScale, 1e-5);

    // Diopter space check: halfway in 1/d between 0.85m and 8.0m gives pull ~0.5.
    pm.focusDistanceM = 2.0f / (1.0f / pm.focusNearM + 1.0f / pm.focusFarM);
    tr = computeBreathingTransform(pm);
    CHECK_NEAR(tr.normalizedFocusPull, 0.5f, 1e-4);

    // A spot left of center must move further from center when FOV narrows.
    IrisParams pz = makeBaseParams();
    pz.rackFocus = 0.0f;
    pz.breathingAmount = 1.0f;  // scale = 1.25
    const FloatImage spot = makeSingleSpot(w, h, 16, 32);
    const FloatImage zoomed = applyFocusBreathing(spot, pz, ctx);
    int bx = 0, by = 0;
    findBrightest(zoomed, bx, by);
    CHECK(bx < 16);             // moved outward (16 -> ~12)
    CHECK(bx >= 10 && bx <= 14);
    CHECK(by == 32);
    CHECK(allFinite(zoomed));

    // Constant-color frame must stay constant everywhere (no black borders).
    const PixelF fill{0.6f, 0.4f, 0.2f, 1.0f};
    const FloatImage flat(w, h, fill);
    const FloatImage flatOut = applyFocusBreathing(flat, pz, ctx);
    CHECK(allFinite(flatOut));
    bool flatPreserved = true;
    for (const PixelF& px : flatOut.pixels) {
        if (std::fabs(px.r - fill.r) > 1e-6f || std::fabs(px.g - fill.g) > 1e-6f ||
            std::fabs(px.b - fill.b) > 1e-6f || std::fabs(px.a - fill.a) > 1e-6f) {
            flatPreserved = false;
            break;
        }
    }
    CHECK(flatPreserved);
}

// 4. Negative breathingAmount widens FOV (scale < 1) at near focus.
void testNegativeAmountReversesDirection() {
    IrisParams p = makeBaseParams();
    p.rackFocus = 0.0f;
    p.breathingAmount = -0.4f;
    BreathingTransform tr = computeBreathingTransform(p);
    CHECK(tr.scaleX < 1.0f);
    CHECK(tr.scaleY < 1.0f);
    CHECK_NEAR(tr.scaleX, 1.0f - 0.4f * 0.25f, 1e-5);
    CHECK_NEAR(tr.scaleY, 1.0f - 0.4f * 0.25f, 1e-5);

    IrisParams pm = p;
    pm.depthMode = DepthMode::LinearMeters;
    pm.focusDistanceM = pm.focusNearM;
    tr = computeBreathingTransform(pm);
    CHECK(tr.scaleX < 1.0f);
    CHECK_NEAR(tr.scaleX, 0.9f, 1e-5);
}

// 5. Independent X / Y control: X-only breathing leaves Y untouched and vice versa.
void testIndependentXY() {
    const int w = 64, h = 64;
    const RenderContext ctx = makeCtx(w, h);
    const FloatImage hRamp = makeHorizontalDepthRamp(w, h);
    const FloatImage vRamp = makeVerticalRamp(w, h);

    IrisParams px = makeBaseParams();
    px.rackFocus = 0.0f;
    px.breathingAmount = 0.8f;
    px.breathingX = 1.0f;
    px.breathingY = 0.0f;
    BreathingTransform tr = computeBreathingTransform(px);
    CHECK(tr.scaleX > 1.0f);
    CHECK_NEAR(tr.scaleX, 1.2f, 1e-5);
    CHECK_NEAR(tr.scaleY, 1.0f, 1e-6);
    CHECK_NEAR(tr.shiftX, 0.0f, 1e-6);
    CHECK_NEAR(tr.shiftY, 0.0f, 1e-6);

    const FloatImage vUnderX = applyFocusBreathing(vRamp, px, ctx);
    const FloatImage hUnderX = applyFocusBreathing(hRamp, px, ctx);
    CHECK(sameImage(vUnderX, vRamp, 1e-6f));   // vertical-only signal unaffected
    CHECK(!sameImage(hUnderX, hRamp, 1e-3f));  // horizontal signal zoomed

    IrisParams py = makeBaseParams();
    py.rackFocus = 0.0f;
    py.breathingAmount = 0.8f;
    py.breathingX = 0.0f;
    py.breathingY = 1.0f;
    tr = computeBreathingTransform(py);
    CHECK_NEAR(tr.scaleX, 1.0f, 1e-6);
    CHECK_NEAR(tr.scaleY, 1.2f, 1e-5);

    const FloatImage hUnderY = applyFocusBreathing(hRamp, py, ctx);
    const FloatImage vUnderY = applyFocusBreathing(vRamp, py, ctx);
    CHECK(sameImage(hUnderY, hRamp, 1e-6f));
    CHECK(!sameImage(vUnderY, vRamp, 1e-3f));
}

// 6. Optical-center anchoring and subtle asymmetric framing shift.
void testOpticalCenterAndAsymmetricShift() {
    const int w = 64, h = 64;
    const RenderContext ctx = makeCtx(w, h);

    // Off-center optical axis + anisotropic breathing -> subtle X drift, zero Y drift.
    IrisParams pa = makeBaseParams();
    pa.rackFocus = 0.0f;
    pa.opticCenterX = 0.75f;
    pa.opticCenterY = 0.5f;
    pa.breathingX = 1.0f;
    pa.breathingY = 0.0f;
    BreathingTransform tr = computeBreathingTransform(pa);
    CHECK(tr.shiftX > 0.0f);
    CHECK(tr.shiftX < 0.05f);
    CHECK_NEAR(tr.shiftY, 0.0f, 1e-7);

    // Symmetric X/Y breathing never introduces an artificial shift, even off-center.
    pa.breathingY = 1.0f;
    pa.opticCenterY = 0.25f;
    tr = computeBreathingTransform(pa);
    CHECK_NEAR(tr.shiftX, 0.0f, 1e-7);
    CHECK_NEAR(tr.shiftY, 0.0f, 1e-7);

    // Centered optical axis has no lever arm -> no shift even when X != Y.
    pa.breathingY = 0.0f;
    pa.opticCenterX = 0.5f;
    pa.opticCenterY = 0.5f;
    tr = computeBreathingTransform(pa);
    CHECK_NEAR(tr.shiftX, 0.0f, 1e-7);
    CHECK_NEAR(tr.shiftY, 0.0f, 1e-7);

    // The true optical center stays fixed under pure scaling: normalized 0.5 maps to the
    // midpoint of the sampleBilinear grid [0, w - 1], i.e. x = 31.5 on a 64 px frame
    // (previously 0.5 * 64 = 32, which drifted the frame center by half a pixel).
    IrisParams pc = makeBaseParams();
    pc.rackFocus = 0.0f;
    const FloatImage hRamp = makeHorizontalDepthRamp(w, h);
    const FloatImage out = applyFocusBreathing(hRamp, pc, ctx);
    for (int y = 0; y < h; y += 7) {
        // Midpoint of the two central texels straddling 31.5 stays at the ramp midpoint 0.5.
        CHECK_NEAR(0.5f * (out.at(31, y).r + out.at(32, y).r), 0.5f, 1e-5);
        // Left/right mirror symmetry about the true center: out(x) + out(w - 1 - x) == 1.
        for (int x = 0; x < w / 2; x += 5) {
            CHECK_NEAR(out.at(x, y).r + out.at(w - 1 - x, y).r, 1.0f, 1e-5);
        }
    }
}

// 7. Rack focus far -> near -> far: smooth, monotonic, and exact framing recovery.
void testRackFocusRoundTrip() {
    const int w = 64, h = 64;
    const RenderContext ctx = makeCtx(w, h);
    const FloatImage src = makePointLightGrid(w, h, 16);
    const int steps = 48;

    // --- Normalized rack focus ---
    IrisParams p = makeBaseParams();
    CHECK(sameImage(applyFocusBreathing(src, p, ctx), src, 0.0f));

    float prevScale = 1.0f;
    float maxStepJump = 0.0f;
    for (int i = 1; i <= steps; ++i) {
        p.rackFocus = 1.0f - static_cast<float>(i) / static_cast<float>(steps);
        const BreathingTransform tr = computeBreathingTransform(p);
        CHECK(tr.scaleX >= prevScale - 1e-6f);
        maxStepJump = std::max(maxStepJump, std::fabs(tr.scaleX - prevScale));
        prevScale = tr.scaleX;
    }
    CHECK_NEAR(prevScale, 1.0875f, 1e-5);
    CHECK(maxStepJump < 0.01f);  // smooth cam, no jumps

    for (int i = steps - 1; i >= 0; --i) {
        p.rackFocus = 1.0f - static_cast<float>(i) / static_cast<float>(steps);
        const BreathingTransform tr = computeBreathingTransform(p);
        CHECK(tr.scaleX <= prevScale + 1e-6f);
        prevScale = tr.scaleX;
    }
    CHECK(isIdentityTransform(computeBreathingTransform(p)));
    CHECK(sameImage(applyFocusBreathing(src, p, ctx), src, 0.0f));  // exact recovery

    // --- LinearMeters focus throw ---
    IrisParams pm = makeBaseParams();
    pm.depthMode = DepthMode::LinearMeters;
    pm.focusDistanceM = pm.focusFarM;
    CHECK(sameImage(applyFocusBreathing(src, pm, ctx), src, 0.0f));

    prevScale = 1.0f;
    maxStepJump = 0.0f;
    for (int i = 1; i <= steps; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(steps);
        pm.focusDistanceM = pm.focusFarM + (pm.focusNearM - pm.focusFarM) * u;
        const BreathingTransform tr = computeBreathingTransform(pm);
        CHECK(tr.scaleX >= prevScale - 1e-6f);
        maxStepJump = std::max(maxStepJump, std::fabs(tr.scaleX - prevScale));
        prevScale = tr.scaleX;
    }
    CHECK_NEAR(prevScale, 1.0875f, 1e-5);
    CHECK(maxStepJump < 0.05f);

    pm.focusDistanceM = pm.focusFarM;
    CHECK(isIdentityTransform(computeBreathingTransform(pm)));
    CHECK(sameImage(applyFocusBreathing(src, pm, ctx), src, 0.0f));  // exact recovery
}

// 8. Scale clamping, degenerate ranges, NaN inputs, empty images.
void testClampingAndRobustness() {
    const int w = 32, h = 32;
    const RenderContext ctx = makeCtx(w, h);
    const FloatImage src = makePointLightGrid(w, h, 8);
    const float nan = std::numeric_limits<float>::quiet_NaN();

    IrisParams p = makeBaseParams();
    p.rackFocus = 0.0f;
    p.breathingAmount = 100.0f;
    p.breathingX = 100.0f;
    p.breathingY = 100.0f;
    BreathingTransform tr = computeBreathingTransform(p);
    CHECK_NEAR(tr.scaleX, 2.5f, 1e-6);
    CHECK_NEAR(tr.scaleY, 2.5f, 1e-6);

    p.breathingAmount = -100.0f;
    tr = computeBreathingTransform(p);
    CHECK_NEAR(tr.scaleX, 0.5f, 1e-6);
    CHECK_NEAR(tr.scaleY, 0.5f, 1e-6);

    // Inverted / zero focus distances must not divide by zero or produce NaN.
    IrisParams pm = makeBaseParams();
    pm.depthMode = DepthMode::LinearMeters;
    pm.focusNearM = 5.0f;
    pm.focusFarM = 1.0f;
    pm.focusDistanceM = 2.0f;
    tr = computeBreathingTransform(pm);
    CHECK(std::isfinite(tr.scaleX) && tr.scaleX >= 0.5f && tr.scaleX <= 2.5f);
    CHECK(std::isfinite(tr.normalizedFocusPull) &&
          tr.normalizedFocusPull >= 0.0f && tr.normalizedFocusPull <= 1.0f);

    pm.focusNearM = 0.0f;
    pm.focusFarM = 0.0f;
    pm.focusDistanceM = 0.0f;
    tr = computeBreathingTransform(pm);
    CHECK(std::isfinite(tr.scaleX) && std::isfinite(tr.scaleY));
    CHECK(allFinite(applyFocusBreathing(src, pm, ctx)));

    // NaN parameters degrade gracefully to finite output.
    IrisParams pn = makeBaseParams();
    pn.depthMode = DepthMode::LinearMeters;
    pn.focusDistanceM = nan;
    pn.rackFocus = nan;
    pn.breathingAmount = nan;
    pn.opticCenterX = nan;
    tr = computeBreathingTransform(pn);
    CHECK(std::isfinite(tr.scaleX) && std::isfinite(tr.scaleY));
    CHECK(std::isfinite(tr.shiftX) && std::isfinite(tr.shiftY));
    CHECK(allFinite(applyFocusBreathing(src, pn, ctx)));

    // Empty image is a safe no-op.
    const FloatImage empty;
    const FloatImage emptyOut = applyFocusBreathing(empty, makeBaseParams(), ctx);
    CHECK(emptyOut.empty());
}

// 9. Deterministic and thread-safe: concurrent runs match the serial reference exactly.
void testDeterministicAndThreadSafe() {
    const int w = 64, h = 64;
    const RenderContext ctx = makeCtx(w, h);
    const FloatImage src = makePointLightGrid(w, h, 16);

    IrisParams p = makeBaseParams();
    p.rackFocus = 0.15f;
    p.breathingAmount = 0.6f;
    p.breathingX = 1.0f;
    p.breathingY = 0.25f;
    p.opticCenterX = 0.62f;
    p.opticCenterY = 0.41f;

    const BreathingTransform refTr = computeBreathingTransform(p);
    const FloatImage refOut = applyFocusBreathing(src, p, ctx);

    constexpr int kThreads = 4;
    std::vector<int> mismatches(kThreads, 0);
    std::vector<std::thread> workers;
    workers.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([&, t]() {
            for (int iter = 0; iter < 8; ++iter) {
                const BreathingTransform tr = computeBreathingTransform(p);
                const FloatImage out = applyFocusBreathing(src, p, ctx);
                if (tr.scaleX != refTr.scaleX || tr.scaleY != refTr.scaleY ||
                    tr.shiftX != refTr.shiftX || tr.shiftY != refTr.shiftY ||
                    tr.normalizedFocusPull != refTr.normalizedFocusPull ||
                    !sameImage(out, refOut, 0.0f)) {
                    ++mismatches[t];
                }
            }
        });
    }
    for (auto& th : workers) {
        th.join();
    }
    for (int t = 0; t < kThreads; ++t) {
        CHECK(mismatches[t] == 0);
    }
}

// ============================================================================
// Regression tests (Squad 4 audit)
// ============================================================================

bool isFiniteBounded(const BreathingTransform& tr) {
    return std::isfinite(tr.scaleX) && std::isfinite(tr.scaleY) &&
           std::isfinite(tr.shiftX) && std::isfinite(tr.shiftY) &&
           std::isfinite(tr.normalizedFocusPull) &&
           tr.scaleX >= 0.5f && tr.scaleX <= 2.5f &&
           tr.scaleY >= 0.5f && tr.scaleY <= 2.5f &&
           std::fabs(tr.shiftX) <= 0.25f && std::fabs(tr.shiftY) <= 0.25f &&
           tr.normalizedFocusPull >= 0.0f && tr.normalizedFocusPull <= 1.0f;
}

// R1. Extreme finite knobs must never overflow intermediate products into Inf * 0 -> NaN.
//     Previously amount=1e30, X=1e30, Y=-1e30 at the default centered optical axis
//     (offX == 0) produced shiftX = NaN, which flowed into FloatImage::sampleBilinear's
//     std::clamp(NaN) -> static_cast<int>(floor(NaN)) undefined behavior.
void testExtremeKnobsNeverProduceNaN() {
    const int w = 48, h = 32;
    const RenderContext ctx = makeCtx(w, h);
    const FloatImage src = makePointLightGrid(w, h, 12);
    const float fmax = std::numeric_limits<float>::max();
    const float pinf = std::numeric_limits<float>::infinity();
    const float ninf = -std::numeric_limits<float>::infinity();
    const float qnan = std::numeric_limits<float>::quiet_NaN();

    const float knobs[] = {1e30f, -1e30f, fmax, -fmax, pinf, ninf, qnan, 1e6f, -1e6f, 0.0f};
    const float centers[] = {0.5f, 0.75f, 0.0f, 1.0f, -0.5f, 1.5f};
    for (float amount : knobs) {
        for (float bx : {1e30f, -1e30f, 1.0f, 0.0f, -1.0f, fmax}) {
            IrisParams p = makeBaseParams();
            p.rackFocus = 0.0f;  // near -> pull == 1
            p.breathingAmount = amount;
            p.breathingX = bx;
            p.breathingY = -bx;  // maximal imbalance
            for (float oc : centers) {
                p.opticCenterX = oc;
                p.opticCenterY = oc;
                const BreathingTransform tr = computeBreathingTransform(p);
                CHECK(isFiniteBounded(tr));
                const FloatImage out = applyFocusBreathing(src, p, ctx);
                CHECK(out.width == w && out.height == h);
                CHECK(allFinite(out));
            }
        }
    }

    // Specifically: centered optical axis (zero lever arm) with opposite-sign huge gains.
    IrisParams pZeroLever = makeBaseParams();
    pZeroLever.rackFocus = 0.0f;
    pZeroLever.breathingAmount = 1e30f;
    pZeroLever.breathingX = 1e30f;
    pZeroLever.breathingY = -1e30f;
    pZeroLever.opticCenterX = 0.5f;
    pZeroLever.opticCenterY = 0.5f;
    const BreathingTransform trZero = computeBreathingTransform(pZeroLever);
    CHECK(std::isfinite(trZero.shiftX) && std::isfinite(trZero.shiftY));
    CHECK_NEAR(trZero.shiftX, 0.0f, 1e-7);
    CHECK_NEAR(trZero.shiftY, 0.0f, 1e-7);
    CHECK(allFinite(applyFocusBreathing(src, pZeroLever, ctx)));
}

// R2. Focus-distance / reference-range guards: Focus Dist == 0 / < 0, Near Ref <= 0,
//     Far Ref <= Near Ref, Near Ref == Far Ref, focus far outside [Near, Far].
void testFocusRangeGuards() {
    const int w = 32, h = 24;
    const RenderContext ctx = makeCtx(w, h);
    const FloatImage src = makePointLightGrid(w, h, 8);
    const float fmax = std::numeric_limits<float>::max();
    const float tiny = 1e-30f;

    struct Case { float nearM, farM, distM; };
    const Case cases[] = {
        {0.85f, 8.0f, 0.0f},        // Focus Dist == 0
        {0.85f, 8.0f, -3.5f},       // Focus Dist < 0
        {0.85f, 8.0f, tiny},        // Focus Dist denormal-small
        {0.85f, 8.0f, 1e30f},       // Focus Dist >> Far
        {0.85f, 8.0f, fmax},        // Focus Dist == FLT_MAX
        {0.0f, 8.0f, 1.0f},         // Near Ref == 0
        {-2.0f, 8.0f, 1.0f},        // Near Ref < 0
        {0.85f, 0.0f, 1.0f},        // Far Ref == 0
        {0.85f, -4.0f, 1.0f},       // Far Ref < 0
        {5.0f, 1.0f, 3.0f},         // Far Ref < Near Ref
        {2.0f, 2.0f, 2.0f},         // Near Ref == Far Ref
        {2.0f, 2.0f, 0.5f},         // Near == Far, focus below
        {2.0f, 2.0f, 50.0f},        // Near == Far, focus above
        {1e7f, 1e7f, 1e7f},         // Near + 0.1 rounds back to Near in float32
        {fmax, fmax, fmax},         // FLT_MAX everywhere (denom underflows to 0)
        {tiny, tiny, tiny},         // tiny everywhere
    };

    for (const Case& c : cases) {
        IrisParams p = makeBaseParams();
        p.depthMode = DepthMode::LinearMeters;
        p.focusNearM = c.nearM;
        p.focusFarM = c.farM;
        p.focusDistanceM = c.distM;
        p.breathingAmount = 0.8f;
        const BreathingTransform tr = computeBreathingTransform(p);
        CHECK(isFiniteBounded(tr));
        const FloatImage out = applyFocusBreathing(src, p, ctx);
        CHECK(out.width == w && out.height == h);
        CHECK(allFinite(out));
    }

    // Focus Dist == 0 or negative clamps to Near -> full near-focus breathing (pull == 1).
    for (float d : {0.0f, -5.0f, tiny}) {
        IrisParams p = makeBaseParams();
        p.depthMode = DepthMode::LinearMeters;
        p.focusDistanceM = d;
        const BreathingTransform tr = computeBreathingTransform(p);
        CHECK_NEAR(tr.normalizedFocusPull, 1.0f, 1e-6);
        CHECK_NEAR(tr.scaleX, 1.0f + 0.35f * 0.25f, 1e-5);
    }

    // Focus Dist well beyond Far clamps to Far -> exact identity.
    for (float d : {8.0f, 50.0f, 1e30f, fmax}) {
        IrisParams p = makeBaseParams();
        p.depthMode = DepthMode::LinearMeters;
        p.focusDistanceM = d;
        CHECK(isIdentityTransform(computeBreathingTransform(p)));
        CHECK(sameImage(applyFocusBreathing(src, p, ctx), src, 0.0f));
    }
}

// R3. Macro near reference down to the documented 0.01 m spec bound must interpolate
//     instead of flooring at 0.05 m (which saturated pull to 1.0 for d in [0.01, 0.05]).
void testMacroNearReferenceAlignment() {
    IrisParams p = makeBaseParams();
    p.depthMode = DepthMode::LinearMeters;
    p.focusNearM = 0.02f;  // 2 cm macro
    p.focusFarM = 1.0f;

    p.focusDistanceM = 0.02f;
    const BreathingTransform trNear = computeBreathingTransform(p);
    CHECK_NEAR(trNear.normalizedFocusPull, 1.0f, 1e-6);

    p.focusDistanceM = 0.03f;  // between 2 cm and 5 cm: must NOT already be saturated
    const BreathingTransform trMid = computeBreathingTransform(p);
    CHECK(trMid.normalizedFocusPull > 0.0f && trMid.normalizedFocusPull < 0.99f);

    p.focusDistanceM = 0.04f;
    const BreathingTransform trFurther = computeBreathingTransform(p);
    CHECK(trFurther.normalizedFocusPull < trMid.normalizedFocusPull);

    p.focusDistanceM = 1.0f;
    CHECK(isIdentityTransform(computeBreathingTransform(p)));
}

// R4. Off-frame optical centers (matching depth_focus / aberrations [-2, 3]) stay finite,
//     pivot around the requested off-frame axis, and clamp consistently between
//     computeBreathingTransform (shift lever arm) and applyFocusBreathing (zoom pivot).
void testOffFrameOpticCenterConsistency() {
    const int w = 64, h = 48;
    const RenderContext ctx = makeCtx(w, h);
    const FloatImage hRamp = makeHorizontalDepthRamp(w, h);

    // Off-frame pivot at normalized x = -0.5 -> cx = -0.5 * 63 = -31.5 px.
    IrisParams p = makeBaseParams();
    p.rackFocus = 0.0f;
    p.breathingAmount = 1.0f;  // scale = 1.25
    p.opticCenterX = -0.5f;
    p.opticCenterY = 0.5f;
    const BreathingTransform tr = computeBreathingTransform(p);
    CHECK(isFiniteBounded(tr));
    const FloatImage out = applyFocusBreathing(hRamp, p, ctx);
    CHECK(allFinite(out));
    // Inverse map: srcX = cx + (x - cx)/1.25. At x = 0: srcX = -31.5 + 31.5/1.25 = -6.3 -> clamped 0.
    // At x = 63: srcX = -31.5 + 94.5/1.25 = 44.1 -> ramp value 44.1 / 63 = 0.7.
    CHECK_NEAR(out.at(0, 24).r, 0.0f, 1e-5);
    CHECK_NEAR(out.at(63, 24).r, 44.1f / 63.0f, 1e-4);

    // Lever-arm clamp consistency: opticCenter beyond [-2, 3] produces the same transform
    // as the clamped bound (no unbounded drift from a stale unclamped lever arm).
    IrisParams pClamp = makeBaseParams();
    pClamp.rackFocus = 0.0f;
    pClamp.breathingX = 1.0f;
    pClamp.breathingY = 0.0f;
    pClamp.opticCenterX = 3.0f;
    IrisParams pHuge = pClamp;
    pHuge.opticCenterX = 1e6f;
    const BreathingTransform trClamp = computeBreathingTransform(pClamp);
    const BreathingTransform trHuge = computeBreathingTransform(pHuge);
    CHECK_NEAR(trHuge.shiftX, trClamp.shiftX, 1e-7);
    CHECK_NEAR(trHuge.scaleX, trClamp.scaleX, 1e-7);

    // Off-frame centers are NOT snapped into [0, 1]: cx = -0.5 differs from cx = 0.0.
    IrisParams pEdge = p;
    pEdge.opticCenterX = 0.0f;
    const FloatImage outEdge = applyFocusBreathing(hRamp, pEdge, ctx);
    CHECK(!sameImage(out, outEdge, 1e-3f));
    // At cx = 0 (left column is the pivot), column 0 stays fixed.
    CHECK_NEAR(outEdge.at(0, 24).r, hRamp.at(0, 24).r, 1e-5);
}

// R5. Pixel-center symmetry on even, odd, 1D-strip and tiny images: zooming about the
//     default center must be exactly left/right and top/bottom symmetric, and 1x1 must
//     be an exact identity.
void testCenterSymmetryEvenOddTiny() {
    const int dims[][2] = {{64, 48}, {65, 49}, {3, 2}, {2, 3}, {1, 1}, {1, 7}, {7, 1}};

    IrisParams p = makeBaseParams();
    p.rackFocus = 0.0f;
    p.breathingAmount = 1.0f;  // scale = 1.25, isotropic, zero shift

    for (const auto& d : dims) {
        const int w = d[0], h = d[1];
        const RenderContext ctx = makeCtx(w, h);
        FloatImage src(w, h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                src.at(x, y) = {static_cast<float>(x), static_cast<float>(y), 0.5f, 1.0f};

        const FloatImage out = applyFocusBreathing(src, p, ctx);
        CHECK(out.width == w && out.height == h);
        CHECK(allFinite(out));

        // Horizontal mirror symmetry: sampled srcX(x) + srcX(w - 1 - x) == w - 1 (before clamp).
        if (w >= 2) {
            const float cx = 0.5f * static_cast<float>(w - 1);
            for (int x = 0; x < w; ++x) {
                const float sxL = out.at(x, h / 2).r;
                const float sxR = out.at(w - 1 - x, h / 2).r;
                const bool unclamped = (sxL > 0.5f && sxL < w - 1.5f && sxR > 0.5f && sxR < w - 1.5f);
                if (unclamped) {
                    CHECK_NEAR(0.5f * (sxL + sxR), cx, 1e-3f);
                }
            }
        }
        // Vertical mirror symmetry: sampled srcY(y) + srcY(h - 1 - y) == h - 1 (before clamp).
        if (h >= 2) {
            const float cy = 0.5f * static_cast<float>(h - 1);
            for (int y = 0; y < h; ++y) {
                const float syT = out.at(w / 2, y).g;
                const float syB = out.at(w / 2, h - 1 - y).g;
                const bool unclamped = (syT > 0.5f && syT < h - 1.5f && syB > 0.5f && syB < h - 1.5f);
                if (unclamped) {
                    CHECK_NEAR(0.5f * (syT + syB), cy, 1e-3f);
                }
            }
        }
        // 1x1 has a single texel at the exact center -> breathing is an exact identity.
        if (w == 1 && h == 1) {
            CHECK(sameImage(out, src, 0.0f));
        }
        // 1xN strip: no horizontal extent -> R channel is exact identity.
        if (w == 1) {
            for (int y = 0; y < h; ++y) CHECK_NEAR(out.at(0, y).r, src.at(0, y).r, 1e-6);
        }
        if (h == 1) {
            for (int x = 0; x < w; ++x) CHECK_NEAR(out.at(x, 0).g, src.at(x, 0).g, 1e-6);
        }
    }
}

// R6. Direction regression across all depth modes: focusing closer ALWAYS narrows FOV
//     (scale > 1, image magnifies) for positive breathingAmount, and widens for negative.
void testNearAlwaysNarrowsFovAllModes() {
    for (DepthMode mode : {DepthMode::PositiveZ, DepthMode::NegativeZ,
                           DepthMode::Normalized, DepthMode::LinearMeters}) {
        IrisParams p = makeBaseParams();
        p.depthMode = mode;
        p.breathingAmount = 0.6f;
        if (mode == DepthMode::LinearMeters) {
            p.focusDistanceM = p.focusNearM;
        } else {
            p.rackFocus = 0.0f;
        }
        const BreathingTransform trNear = computeBreathingTransform(p);
        CHECK(trNear.scaleX > 1.0f && trNear.scaleY > 1.0f);
        CHECK_NEAR(trNear.scaleX, 1.0f + 0.6f * 0.25f, 1e-5);

        // Mid-focus sits strictly between identity and full near magnification.
        if (mode == DepthMode::LinearMeters) {
            p.focusDistanceM = 2.0f / (1.0f / p.focusNearM + 1.0f / p.focusFarM);
        } else {
            p.rackFocus = 0.5f;
        }
        const BreathingTransform trMid = computeBreathingTransform(p);
        CHECK(trMid.scaleX > 1.0f && trMid.scaleX < trNear.scaleX);

        // Far focus -> exact identity.
        if (mode == DepthMode::LinearMeters) {
            p.focusDistanceM = p.focusFarM;
        } else {
            p.rackFocus = 1.0f;
        }
        CHECK(isIdentityTransform(computeBreathingTransform(p)));

        // Negative amount reverses direction at near focus.
        p.breathingAmount = -0.6f;
        if (mode == DepthMode::LinearMeters) {
            p.focusDistanceM = p.focusNearM;
        } else {
            p.rackFocus = 0.0f;
        }
        const BreathingTransform trRev = computeBreathingTransform(p);
        CHECK(trRev.scaleX < 1.0f && trRev.scaleY < 1.0f);
    }
}

// R7. Breath X / Breath Y axis independence: scaleX depends only on breathingX and
//     scaleY only on breathingY across a grid of (bx, by) combinations.
void testAxisIndependenceGrid() {
    const float gains[] = {-1.0f, -0.5f, 0.0f, 0.3f, 1.0f};
    for (float bx : gains) {
        float refScaleX = -1.0f;
        for (float by : gains) {
            IrisParams p = makeBaseParams();
            p.rackFocus = 0.0f;
            p.breathingAmount = 0.8f;
            p.breathingX = bx;
            p.breathingY = by;
            const BreathingTransform tr = computeBreathingTransform(p);
            CHECK(isFiniteBounded(tr));
            if (refScaleX < 0.0f) refScaleX = tr.scaleX;
            CHECK_NEAR(tr.scaleX, refScaleX, 1e-6);  // unaffected by by
            CHECK_NEAR(tr.scaleX, std::clamp(1.0f + 0.8f * bx * 0.25f, 0.5f, 2.5f), 1e-5);
            CHECK_NEAR(tr.scaleY, std::clamp(1.0f + 0.8f * by * 0.25f, 0.5f, 2.5f), 1e-5);
        }
    }

    // Neutral axis gains (bx == by == 0) -> exact identity image even at near focus.
    const int w = 32, h = 32;
    const FloatImage src = makePointLightGrid(w, h, 8);
    IrisParams pZero = makeBaseParams();
    pZero.rackFocus = 0.0f;
    pZero.breathingX = 0.0f;
    pZero.breathingY = 0.0f;
    CHECK(sameImage(applyFocusBreathing(src, pZero, makeCtx(w, h)), src, 0.0f));

    // Zero amount -> exact identity image even at near focus.
    IrisParams pAmt = makeBaseParams();
    pAmt.rackFocus = 0.0f;
    pAmt.breathingAmount = 0.0f;
    CHECK(sameImage(applyFocusBreathing(src, pAmt, makeCtx(w, h)), src, 0.0f));
}

// R8. Edge clamping: extreme breathing (zoom in AND out, anisotropic drift, off-frame
//     centers) on a constant-color frame must never expose black borders or drift values.
void testNoBlackBordersUnderExtremeBreathing() {
    const int w = 80, h = 60;
    const RenderContext ctx = makeCtx(w, h);
    const PixelF fill{0.6f, 0.4f, 0.2f, 1.0f};
    const FloatImage flat(w, h, fill);

    for (float amount : {-1.0f, -0.35f, 0.35f, 1.0f}) {
        for (float bx : {-1.0f, 0.0f, 1.0f}) {
            for (float by : {-1.0f, 0.5f, 1.0f}) {
                for (float oc : {-2.0f, -0.5f, 0.0f, 0.5f, 1.0f, 1.5f, 3.0f}) {
                    IrisParams p = makeBaseParams();
                    p.rackFocus = 0.0f;
                    p.breathingAmount = amount;
                    p.breathingX = bx;
                    p.breathingY = by;
                    p.opticCenterX = oc;
                    p.opticCenterY = 1.0f - 0.5f * oc;
                    const FloatImage out = applyFocusBreathing(flat, p, ctx);
                    CHECK(allFinite(out));
                    CHECK(sameImage(out, flat, 1e-6f));  // constant frame stays constant
                }
            }
        }
    }
}

// R9. Bit-exact determinism across worker-thread counts (AE Multi-Frame Rendering).
void testThreadCountBitExactDeterminism() {
    const int w = 65, h = 37;  // odd dimensions, not divisible by any thread count
    const RenderContext ctx = makeCtx(w, h);
    FloatImage src(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float fx = static_cast<float>(x) / static_cast<float>(w - 1);
            const float fy = static_cast<float>(y) / static_cast<float>(h - 1);
            const float a = ((x * 7 + y * 3) % 5 == 0) ? 0.0f : (0.25f + 0.75f * fx);
            src.at(x, y) = {0.1f + 3.0f * fx, 0.2f + 2.0f * fy, 0.3f + fx * fy, a};
        }
    }

    IrisParams p = makeBaseParams();
    p.rackFocus = 0.12f;
    p.breathingAmount = 0.85f;
    p.breathingX = 1.0f;
    p.breathingY = -0.4f;
    p.opticCenterX = 0.63f;
    p.opticCenterY = 0.37f;

    aliris::detail::setThreadCountOverride(1);
    const FloatImage serial = applyFocusBreathing(src, p, ctx);
    CHECK(serial.width == w && serial.height == h);

    for (int threads : {2, 3, 7, 16, std::numeric_limits<int>::max(), 0, -5}) {
        aliris::detail::setThreadCountOverride(threads);
        const FloatImage out = applyFocusBreathing(src, p, ctx);
        CHECK(out.width == w && out.height == h && out.pixels.size() == serial.pixels.size());
        if (out.pixels.size() == serial.pixels.size()) {
            CHECK(std::memcmp(out.pixels.data(), serial.pixels.data(),
                              serial.pixels.size() * sizeof(PixelF)) == 0);
        }
    }
    aliris::detail::setThreadCountOverride(0);
}

// R10. Malformed buffers (declared size > allocated pixels, negative/huge dims) and
//      collapsed Near == Far focus ranges never crash, divide by zero, or flip the image.
void testMalformedBufferAndCollapsedRangeNoFlip() {
    FloatImage malformed(16, 16, {1.0f, 0.0f, 0.0f, 1.0f});
    malformed.width = 1000;  // pixels.size() (256) < 1000 * 16
    IrisParams p = makeBaseParams();
    p.rackFocus = 0.0f;
    p.breathingAmount = 1.0f;
    CHECK(applyFocusBreathing(malformed, p, makeCtx(1000, 16)).empty());

    FloatImage hugeDim(2, 2, {1.0f, 0.0f, 0.0f, 1.0f});
    hugeDim.width = std::numeric_limits<int>::max();
    CHECK(applyFocusBreathing(hugeDim, p, makeCtx(hugeDim.width, 2)).empty());

    // Near == Far: scale stays strictly positive (never flips) for focus below / at / above.
    const int w = 32, h = 24;
    FloatImage ramp = makeHorizontalDepthRamp(w, h);
    for (float nf : {0.5f, 2.0f, 8.0f}) {
        for (float dist : {0.01f, nf * 0.5f, nf, nf * 2.0f, 100.0f}) {
            IrisParams pm = makeBaseParams();
            pm.depthMode = DepthMode::LinearMeters;
            pm.focusNearM = nf;
            pm.focusFarM = nf;
            pm.focusDistanceM = dist;
            pm.breathingAmount = 1.0f;
            const BreathingTransform tr = computeBreathingTransform(pm);
            CHECK(isFiniteBounded(tr));
            CHECK(tr.scaleX > 0.0f && tr.scaleY > 0.0f);
            const FloatImage out = applyFocusBreathing(ramp, pm, makeCtx(w, h));
            CHECK(allFinite(out));
            // Monotonicity preserved (no horizontal flip): left edge <= right edge.
            CHECK(out.at(0, h / 2).r <= out.at(w - 1, h / 2).r + 1e-6f);
        }
    }
}

}  // namespace

void testBreathingExecutorFallbackAndTailIdentity() {
    aliris::detail::setExecutorTestMaxHelpers(-1);
    const int dims[][2] = {{1, 1}, {1, 31}, {19, 1}, {7, 5}, {641, 359}};
    for (const auto& d : dims) {
        FloatImage src(d[0], d[1]);
        for (int y = 0; y < d[1]; ++y) {
            for (int x = 0; x < d[0]; ++x) {
                src.at(x, y) = {0.2f + 0.01f * x, 0.3f + 0.01f * y, 0.5f, 0.9f};
            }
        }
        IrisParams p;
        p.breathingEnabled = true;
        p.breathingAmount = 0.45f;
        p.breathingX = 0.8f;
        p.breathingY = -0.4f;
        p.focusNearM = 0.85f;
        p.focusFarM = 8.0f;
        p.focusDistanceM = 0.9f;
        p.opticCenterX = 0.44f;
        p.opticCenterY = 0.53f;
        RenderContext ctx;
        ctx.width = d[0];
        ctx.height = d[1];

        aliris::detail::setThreadCountOverride(1);
        const FloatImage ref = applyFocusBreathing(src, p, ctx);
        for (int th : {4, 8, 0}) {
            aliris::detail::setThreadCountOverride(th);
            const FloatImage out = applyFocusBreathing(src, p, ctx);
            CHECK(out.pixels.size() == ref.pixels.size() &&
                  std::memcmp(out.pixels.data(), ref.pixels.data(),
                              ref.pixels.size() * sizeof(PixelF)) == 0);
        }
        aliris::detail::setThreadCountOverride(0);
        aliris::detail::setExecutorTestMaxHelpers(0);
        const FloatImage inl = applyFocusBreathing(src, p, ctx);
        CHECK(std::memcmp(inl.pixels.data(), ref.pixels.data(),
                          ref.pixels.size() * sizeof(PixelF)) == 0);
        aliris::detail::setExecutorTestMaxHelpers(-1);
    }
}

int main() {
    testBreathingExecutorFallbackAndTailIdentity();
    IrisParams p;
    p.breathingEnabled = true;
    p.breathingAmount = 1.0f;
    p.depthMode = DepthMode::LinearMeters;
    p.focusDistanceM = p.focusNearM = p.focusFarM = 1.0f;
    FloatImage edge(3, 1, {0, 500, 0, 0});
    edge.at(1, 0) = {2, 0, 0, 1};
    const PixelF sample = applyFocusBreathing(edge, p, {}).at(0, 0);
    CHECK_NEAR(sample.a, 0.2f, 1e-5);
    CHECK_NEAR(sample.r, 2.0f, 1e-5);
    CHECK(sample.g == 0.0f);
    testDisabledIsIdentity();
    testFarFocusIsIdentity();
    testNearFocusNarrowsFov();
    testNegativeAmountReversesDirection();
    testIndependentXY();
    testOpticalCenterAndAsymmetricShift();
    testRackFocusRoundTrip();
    testClampingAndRobustness();
    testDeterministicAndThreadSafe();

    // Squad 4 audit regressions & boundary sweeps.
    testExtremeKnobsNeverProduceNaN();
    testFocusRangeGuards();
    testMacroNearReferenceAlignment();
    testOffFrameOpticCenterConsistency();
    testCenterSymmetryEvenOddTiny();
    testNearAlwaysNarrowsFovAllModes();
    testAxisIndependenceGrid();
    testNoBlackBordersUnderExtremeBreathing();
    testThreadCountBitExactDeterminism();
    testMalformedBufferAndCollapsedRangeNoFlip();
    return TEST_SUMMARY("breathing");
}
