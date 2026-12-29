// CineIris — Seat 5 unit tests: pupil energy, highlight boost, and bokeh finish.

#include "core/bokeh_finish.h"
#include "core/render_pipeline.h"
#include "test_helpers.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace {

aliris::IrisParams makeNeutralFinishParams() {
    aliris::IrisParams p;
    p.highlightGain = 0.0f;
    p.rimIntensity = 0.0f;
    p.rimWidth = 0.115f;
    p.impression = 0.0f;
    p.onionRings = 0.0f;
    p.ringCount = 11;
    p.deakinizer = 0.0f;
    p.arcsIntensity = 0.0f;
    p.ringGlow = 0.0f;
    p.bloomAmount = 0.0f;
    p.bloomThreshold = 0.8f;
    p.bloomWarmth = 0.0f;
    return p;
}

void testRimHighlightBoostsEdge() {
    aliris::IrisParams p = makeNeutralFinishParams();
    p.rimIntensity = 1.2f;
    p.rimWidth = 0.12f;

    const float centerBg = aliris::evaluatePupilEnergy(0.0f, 0.0f, false, p);
    const float midBg = aliris::evaluatePupilEnergy(0.5f, 0.7f, false, p);
    const float rRim = 1.0f - p.rimWidth * 0.5f;
    const float rimBg = aliris::evaluatePupilEnergy(rRim, 1.3f, false, p);
    const float edgeBg = aliris::evaluatePupilEnergy(1.0f, 0.0f, false, p);

    CHECK_NEAR(centerBg, 1.0f, 1e-4);
    CHECK(rimBg > centerBg + 0.5f);
    CHECK(rimBg > midBg);
    CHECK(edgeBg > centerBg);

    // Foreground matches background when impression == 0.
    const float rimFg = aliris::evaluatePupilEnergy(rRim, 1.3f, true, p);
    CHECK_NEAR(rimFg, rimBg, 1e-6);

    // Default rimIntensity (0.4) also produces a clear rim > center boost.
    aliris::IrisParams pDef = makeNeutralFinishParams();
    pDef.rimIntensity = 0.4f;
    const float rDef = 1.0f - pDef.rimWidth * 0.5f;
    CHECK(aliris::evaluatePupilEnergy(rDef, 0.0f, false, pDef) >
          aliris::evaluatePupilEnergy(0.0f, 0.0f, false, pDef) + 0.1f);
}

void testImpressionFrontBackInversion() {
    aliris::IrisParams pZero = makeNeutralFinishParams();
    for (int i = 0; i <= 20; ++i) {
        const float r = static_cast<float>(i) / 20.0f;
        const float fg = aliris::evaluatePupilEnergy(r, 0.4f, true, pZero);
        const float bg = aliris::evaluatePupilEnergy(r, 0.4f, false, pZero);
        CHECK_NEAR(fg, bg, 1e-6);
    }

    // Positive impression: background creamy (core > rim), foreground soap-bubble (rim > core).
    aliris::IrisParams pPos = makeNeutralFinishParams();
    pPos.impression = 0.85f;
    const float bgCenterPos = aliris::evaluatePupilEnergy(0.0f, 0.0f, false, pPos);
    const float bgRimPos = aliris::evaluatePupilEnergy(0.88f, 0.0f, false, pPos);
    const float fgCenterPos = aliris::evaluatePupilEnergy(0.0f, 0.0f, true, pPos);
    const float fgRimPos = aliris::evaluatePupilEnergy(0.88f, 0.0f, true, pPos);

    CHECK(bgCenterPos > bgRimPos);
    CHECK(fgRimPos > fgCenterPos);
    CHECK(fgRimPos > bgRimPos);
    CHECK(bgCenterPos > fgCenterPos);

    // Negative impression: exact reversal (background soap-bubble, foreground creamy).
    aliris::IrisParams pNeg = makeNeutralFinishParams();
    pNeg.impression = -0.85f;
    const float bgCenterNeg = aliris::evaluatePupilEnergy(0.0f, 0.0f, false, pNeg);
    const float bgRimNeg = aliris::evaluatePupilEnergy(0.88f, 0.0f, false, pNeg);
    const float fgCenterNeg = aliris::evaluatePupilEnergy(0.0f, 0.0f, true, pNeg);
    const float fgRimNeg = aliris::evaluatePupilEnergy(0.88f, 0.0f, true, pNeg);

    CHECK(bgRimNeg > bgCenterNeg);
    CHECK(fgCenterNeg > fgRimNeg);
    CHECK_NEAR(bgRimNeg, fgRimPos, 1e-6);
    CHECK_NEAR(fgCenterNeg, bgCenterPos, 1e-6);
}

void testOnionRingsRadialOscillation() {
    aliris::IrisParams pFlat = makeNeutralFinishParams();
    for (int i = 0; i <= 40; ++i) {
        const float r = static_cast<float>(i) / 40.0f;
        CHECK_NEAR(aliris::evaluatePupilEnergy(r, 0.0f, false, pFlat), 1.0f, 1e-5);
    }

    aliris::IrisParams pOnion = makeNeutralFinishParams();
    pOnion.onionRings = 0.8f;
    pOnion.ringCount = 10;

    float minV = 1e9f;
    float maxV = -1e9f;
    int signChanges = 0;
    float prevDiff = 0.0f;
    bool hasPrev = false;

    const int steps = 240;
    for (int i = 0; i <= steps; ++i) {
        const float r = 0.15f + 0.70f * static_cast<float>(i) / static_cast<float>(steps);
        const float v = aliris::evaluatePupilEnergy(r, 0.0f, false, pOnion);
        CHECK(std::isfinite(v));
        CHECK(v > 0.0f);
        minV = std::min(minV, v);
        maxV = std::max(maxV, v);
        const float diff = v - 1.0f;
        if (hasPrev && ((prevDiff < 0.0f && diff > 0.0f) || (prevDiff > 0.0f && diff < 0.0f))) {
            ++signChanges;
        }
        if (std::fabs(diff) > 1e-4f) {
            prevDiff = diff;
            hasPrev = true;
        }
    }

    CHECK(maxV > 1.15f);
    CHECK(minV < 0.85f);
    CHECK(signChanges >= 8);
}

void testPupilEnergyPositivityAndRobustness() {
    aliris::IrisParams p;
    p.rimIntensity = 3.0f;
    p.rimWidth = 0.01f;
    p.impression = -1.0f;
    p.onionRings = 1.0f;
    p.ringCount = 32;

    for (int ir = -5; ir <= 25; ++ir) {
        const float r = static_cast<float>(ir) / 20.0f;
        for (int it = 0; it < 8; ++it) {
            const float theta = static_cast<float>(it) * aliris::kTwoPi / 8.0f;
            const float fg = aliris::evaluatePupilEnergy(r, theta, true, p);
            const float bg = aliris::evaluatePupilEnergy(r, theta, false, p);
            CHECK(std::isfinite(fg) && fg > 0.0f);
            CHECK(std::isfinite(bg) && bg > 0.0f);
        }
    }

    const float nanVal = std::nanf("");
    const float safe = aliris::evaluatePupilEnergy(nanVal, nanVal, false, p);
    CHECK(std::isfinite(safe) && safe > 0.0f);
}

void testComputeHighlightBoost() {
    aliris::IrisParams p = makeNeutralFinishParams();
    p.highlightGain = 2.0f;

    const aliris::PixelF dark{0.02f, 0.02f, 0.03f, 1.0f};
    const aliris::PixelF mid{0.8f, 0.8f, 0.8f, 1.0f};
    const aliris::PixelF bright{4.0f, 4.0f, 4.0f, 1.0f};

    const float bDark = aliris::computeHighlightBoost(dark, p);
    const float bMid = aliris::computeHighlightBoost(mid, p);
    const float bBright = aliris::computeHighlightBoost(bright, p);

    CHECK_NEAR(bDark, 1.0f, 1e-6);
    CHECK(bMid > 1.0f);
    CHECK(bBright > bMid);
    CHECK(bBright > 5.0f);

    // Zero gain -> exact 1.0 regardless of brightness.
    p.highlightGain = 0.0f;
    CHECK_NEAR(aliris::computeHighlightBoost(bright, p), 1.0f, 1e-6);
    CHECK_NEAR(aliris::computeHighlightBoost(dark, p), 1.0f, 1e-6);
}

void testApplyBokehFinishIdentity() {
    aliris::FloatImage img = aliris_test::makePointLightGrid(64, 48, 16, 4.0f);
    // Assign varying alpha to verify exact alpha preservation on fast path.
    for (int y = 0; y < img.height; ++y) {
        for (int x = 0; x < img.width; ++x) {
            img.at(x, y).a = 0.25f + 0.5f * static_cast<float>((x + y) % 7) / 6.0f;
        }
    }
    aliris::ScalarField coc(64, 48, 12.0f);
    aliris::RenderContext ctx;
    ctx.width = 64;
    ctx.height = 48;

    aliris::IrisParams p = makeNeutralFinishParams();
    const aliris::FloatImage out = aliris::applyBokehFinish(img, coc, p, ctx);

    CHECK(out.width == img.width);
    CHECK(out.height == img.height);
    CHECK(out.pixels.size() == img.pixels.size());
    for (size_t i = 0; i < img.pixels.size(); ++i) {
        CHECK(out.pixels[i].r == img.pixels[i].r);
        CHECK(out.pixels[i].g == img.pixels[i].g);
        CHECK(out.pixels[i].b == img.pixels[i].b);
        CHECK(out.pixels[i].a == img.pixels[i].a);
    }

    // Empty input safety.
    const aliris::FloatImage emptyOut = aliris::applyBokehFinish(aliris::FloatImage(), aliris::ScalarField(), p, ctx);
    CHECK(emptyOut.empty());
}

void testApplyBokehFinishBloomSpreadAndWarmth() {
    const int w = 64, h = 64;
    aliris::FloatImage img(w, h, {0.01f, 0.01f, 0.01f, 0.6f});
    img.at(32, 32) = {6.0f, 6.0f, 6.0f, 0.85f};
    aliris::ScalarField coc(w, h, 10.0f);
    aliris::RenderContext ctx;
    ctx.width = w;
    ctx.height = h;

    aliris::IrisParams p = makeNeutralFinishParams();
    p.bloomAmount = 0.6f;
    p.bloomThreshold = 0.8f;
    p.bloomWarmth = 0.0f;

    const aliris::FloatImage out = aliris::applyBokehFinish(img, coc, p, ctx);
    CHECK(aliris_test::allFinite(out));

    // Neighboring dark pixels receive spread energy from the bright point light.
    const float baseNeighbor = img.at(35, 32).r;
    CHECK(out.at(35, 32).r > baseNeighbor + 1e-3f);
    CHECK(out.at(32, 35).g > img.at(32, 35).g + 1e-3f);
    CHECK(out.at(38, 32).b > img.at(38, 32).b + 1e-4f);
    // Point light itself retains HDR energy.
    CHECK(out.at(32, 32).r >= 6.0f);

    // Alpha preserved exactly.
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            CHECK(out.at(x, y).a == img.at(x, y).a);
            CHECK(out.at(x, y).r >= 0.0f && out.at(x, y).g >= 0.0f && out.at(x, y).b >= 0.0f);
        }
    }

    // Warm amber tint pushes glow R > B; cool tint pushes glow B > R.
    p.bloomWarmth = 1.0f;
    const aliris::FloatImage warm = aliris::applyBokehFinish(img, coc, p, ctx);
    CHECK((warm.at(36, 32).r - 0.01f) > (warm.at(36, 32).b - 0.01f));

    p.bloomWarmth = -1.0f;
    const aliris::FloatImage cool = aliris::applyBokehFinish(img, coc, p, ctx);
    CHECK((cool.at(36, 32).b - 0.01f) > (cool.at(36, 32).r - 0.01f));

    // Threshold above point-light luminance suppresses bloom.
    p.bloomWarmth = 0.0f;
    p.bloomThreshold = 12.0f;
    const aliris::FloatImage gated = aliris::applyBokehFinish(img, coc, p, ctx);
    CHECK_NEAR(gated.at(35, 32).r, baseNeighbor, 1e-6);
}

void testApplyBokehFinishDeakinizerArcsAndRingGlow() {
    const int w = 80, h = 60;
    aliris::FloatImage img(w, h, {0.02f, 0.02f, 0.03f, 0.9f});
    // Sharp bright center reference + bright defocused bokeh discs near the right edge.
    img.at(w / 2, h / 2) = {1.5f, 1.5f, 1.5f, 0.4f};
    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            if (dx * dx + dy * dy <= 16 && img.inBounds(68 + dx, 30 + dy)) {
                img.at(68 + dx, 30 + dy) = {2.0f, 1.9f, 1.8f, 0.75f};
            }
        }
    }

    aliris::ScalarField coc(w, h, 14.0f);
    coc.at(w / 2, h / 2) = 0.0f;  // Center pixel is in focus.

    aliris::RenderContext ctx;
    ctx.width = w;
    ctx.height = h;

    // Deakinizer: peripheral bokeh smears while sharp center stays unchanged.
    {
        aliris::IrisParams p = makeNeutralFinishParams();
        p.deakinizer = 0.9f;
        const aliris::FloatImage out = aliris::applyBokehFinish(img, coc, p, ctx);
        CHECK(aliris_test::allFinite(out));
        CHECK_NEAR(out.at(w / 2, h / 2).r, img.at(w / 2, h / 2).r, 1e-6);
        // Outer peripheral neighbor of the bokeh disc gains radially smeared energy.
        CHECK(out.at(73, 30).r > img.at(73, 30).r + 1e-2f);
    }

    // Arcs: peripheral highlights gain tinted crescent energy.
    {
        aliris::IrisParams p = makeNeutralFinishParams();
        p.arcsIntensity = 0.9f;
        p.arcsColor = {0.2f, 0.5f, 1.0f};
        const aliris::FloatImage out = aliris::applyBokehFinish(img, coc, p, ctx);
        CHECK(aliris_test::allFinite(out));
        CHECK(aliris_test::averageLuminance(out) > aliris_test::averageLuminance(img));
        CHECK(out.at(68, 30).b >= img.at(68, 30).b);
    }

    // Ring Glow: chromatic fringe modifies bokeh disc rim channels.
    {
        aliris::IrisParams p = makeNeutralFinishParams();
        p.ringGlow = 0.9f;
        const aliris::FloatImage out = aliris::applyBokehFinish(img, coc, p, ctx);
        CHECK(aliris_test::allFinite(out));
        bool rimChanged = false;
        for (int dy = -6; dy <= 6; ++dy) {
            for (int dx = -6; dx <= 6; ++dx) {
                const int x = 68 + dx;
                const int y = 30 + dy;
                if (img.inBounds(x, y)) {
                    const float dr = std::fabs(out.at(x, y).r - img.at(x, y).r);
                    const float db = std::fabs(out.at(x, y).b - img.at(x, y).b);
                    if (dr > 1e-3f || db > 1e-3f) {
                        rimChanged = true;
                    }
                }
            }
        }
        CHECK(rimChanged);
    }

    // All finish effects combined: finite, non-negative RGB, exact alpha preservation.
    {
        aliris::IrisParams p;
        p.deakinizer = 0.5f;
        p.arcsIntensity = 0.5f;
        p.ringGlow = 0.5f;
        p.bloomAmount = 0.4f;
        p.bloomWarmth = 0.5f;
        const aliris::FloatImage out = aliris::applyBokehFinish(img, coc, p, ctx);
        CHECK(aliris_test::allFinite(out));
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const aliris::PixelF& px = out.at(x, y);
                CHECK(px.r >= 0.0f && px.g >= 0.0f && px.b >= 0.0f);
                CHECK(px.a == img.at(x, y).a);
            }
        }
    }
}

// R1. Bit-exact determinism across worker-thread counts for all four finish stages.
void testFinishThreadCountBitExactDeterminism() {
    const int w = 73, h = 41;  // odd dimensions, prime-ish vs thread counts
    aliris::FloatImage img(w, h, {0.03f, 0.04f, 0.06f, 1.0f});
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float fx = static_cast<float>(x) / static_cast<float>(w - 1);
            const float fy = static_cast<float>(y) / static_cast<float>(h - 1);
            img.at(x, y) = {0.05f + 0.4f * fx, 0.04f + 0.3f * fy, 0.08f + 0.2f * fx * fy,
                            0.3f + 0.7f * fy};
        }
    }
    // Peripheral HDR bokeh discs to drive deakinizer, ring glow, arcs, and bloom together.
    const int centers[3][2] = {{60, 10}, {62, 32}, {12, 34}};
    for (const auto& c : centers) {
        for (int dy = -3; dy <= 3; ++dy) {
            for (int dx = -3; dx <= 3; ++dx) {
                if (dx * dx + dy * dy <= 9 && img.inBounds(c[0] + dx, c[1] + dy)) {
                    img.at(c[0] + dx, c[1] + dy) = {4.5f, 4.0f, 3.5f, 0.85f};
                }
            }
        }
    }
    aliris::ScalarField coc(w, h, 16.0f);
    coc.at(w / 2, h / 2) = 0.0f;

    aliris::RenderContext ctx;
    ctx.width = w;
    ctx.height = h;

    aliris::IrisParams p = makeNeutralFinishParams();
    p.deakinizer = 0.7f;
    p.ringGlow = 0.8f;
    p.arcsIntensity = 0.6f;
    p.arcsColor = {0.35f, 0.72f, 1.0f};
    p.bloomAmount = 0.5f;
    p.bloomThreshold = 0.7f;
    p.bloomWarmth = 0.4f;

    aliris::detail::setThreadCountOverride(1);
    const aliris::FloatImage serial = aliris::applyBokehFinish(img, coc, p, ctx);
    CHECK(aliris_test::allFinite(serial));

    for (int threads : {2, 3, 7, 16, std::numeric_limits<int>::max(), 0, -3}) {
        aliris::detail::setThreadCountOverride(threads);
        const aliris::FloatImage out = aliris::applyBokehFinish(img, coc, p, ctx);
        CHECK(out.pixels.size() == serial.pixels.size());
        if (out.pixels.size() == serial.pixels.size()) {
            CHECK(std::memcmp(out.pixels.data(), serial.pixels.data(),
                              serial.pixels.size() * sizeof(aliris::PixelF)) == 0);
        }
    }
    aliris::detail::setThreadCountOverride(0);
}

// R2. Tiny, 1D-strip, odd, empty, and malformed buffers stay finite and preserve alpha.
void testFinishOddTinyAndMalformedSizes() {
    aliris::IrisParams p = makeNeutralFinishParams();
    p.deakinizer = 0.8f;
    p.ringGlow = 0.8f;
    p.arcsIntensity = 0.8f;
    p.bloomAmount = 0.8f;
    p.bloomThreshold = 0.3f;

    const int dims[][2] = {{1, 1}, {1, 9}, {9, 1}, {2, 3}, {3, 2}, {17, 13}};
    for (const auto& d : dims) {
        const int w = d[0], h = d[1];
        aliris::FloatImage img(w, h, {0.2f, 0.3f, 0.4f, 0.6f});
        img.at(w - 1, h - 1) = {8.0f, 6.0f, 4.0f, 1.0f};
        aliris::ScalarField coc(w, h, 10.0f);
        aliris::RenderContext ctx;
        ctx.width = w;
        ctx.height = h;
        const aliris::FloatImage out = aliris::applyBokehFinish(img, coc, p, ctx);
        CHECK(out.width == w && out.height == h);
        CHECK(out.pixels.size() == static_cast<size_t>(w) * static_cast<size_t>(h));
        CHECK(aliris_test::allFinite(out));
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const aliris::PixelF& px = out.at(x, y);
                CHECK(px.r >= 0.0f && px.g >= 0.0f && px.b >= 0.0f);
                CHECK(px.a == img.at(x, y).a);
            }
        }
    }

    // Empty and structurally malformed images return empty without reading OOB.
    aliris::FloatImage malformed(4, 4, {1.0f, 1.0f, 1.0f, 1.0f});
    malformed.width = 500;
    CHECK(aliris::applyBokehFinish(malformed, aliris::ScalarField(), p, {}).empty());
    CHECK(aliris::applyBokehFinish(aliris::FloatImage(0, 0), aliris::ScalarField(), p, {}).empty());
}

// R3. Alpha-halo / hidden-RGB isolation: RGB stored in fully transparent pixels must never
//     leak into bloom, arcs, ring glow, or deakinizer, and transparent neighbors of a
//     bright opaque pixel must never darken it.
void testFinishAlphaHaloAndHiddenRgb() {
    const int w = 33, h = 25;
    // Transparent canvas carrying extreme hidden magenta RGB (classic straight-alpha trap).
    aliris::FloatImage img(w, h, {500.0f, 0.0f, 500.0f, 0.0f});
    img.at(16, 12) = {3.0f, 3.0f, 3.0f, 1.0f};
    aliris::ScalarField coc(w, h, 12.0f);
    aliris::RenderContext ctx;
    ctx.width = w;
    ctx.height = h;

    aliris::IrisParams p = makeNeutralFinishParams();
    p.deakinizer = 1.0f;
    p.ringGlow = 1.0f;
    p.arcsIntensity = 1.0f;
    p.bloomAmount = 1.0f;
    p.bloomThreshold = 0.5f;

    const aliris::FloatImage out = aliris::applyBokehFinish(img, coc, p, ctx);
    CHECK(aliris_test::allFinite(out));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const aliris::PixelF& px = out.at(x, y);
            CHECK(px.a == img.at(x, y).a);
            if (x == 16 && y == 12) {
                // The opaque white pixel must not be darkened by transparent neighbors
                // or tinted magenta by their hidden RGB.
                CHECK(px.r >= 3.0f && px.g >= 3.0f && px.b >= 3.0f);
                CHECK_NEAR(px.r, px.b, 0.25f);
            } else {
                // Fully transparent pixels keep zero RGB (no hidden-color leakage).
                CHECK(px.r == 0.0f && px.g == 0.0f && px.b == 0.0f);
            }
        }
    }
}

// R4. Extreme blurRadiusPx (e.g. FLT_MAX) must not inflate ringGlow's CoC reference or
//     zero out arcs' CoC normalization (both effects silently died before the clamp).
void testFinishExtremeBlurRadiusKeepsEffectsAlive() {
    const int w = 80, h = 60;
    aliris::FloatImage img(w, h, {0.02f, 0.02f, 0.03f, 1.0f});
    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            if (dx * dx + dy * dy <= 16) {
                img.at(66 + dx, 30 + dy) = {2.0f, 1.9f, 1.8f, 1.0f};
            }
        }
    }
    // Realistic CoC field (what depth_focus.cpp produces for moderate blur), paired with
    // an out-of-range blurRadiusPx knob.
    aliris::ScalarField coc(w, h, 18.0f);
    aliris::RenderContext ctx;
    ctx.width = w;
    ctx.height = h;

    aliris::IrisParams pGlow = makeNeutralFinishParams();
    pGlow.ringGlow = 1.0f;
    pGlow.blurRadiusPx = 20.0f;
    const aliris::FloatImage glowNormal = aliris::applyBokehFinish(img, coc, pGlow, ctx);
    pGlow.blurRadiusPx = std::numeric_limits<float>::max();
    const aliris::FloatImage glowHuge = aliris::applyBokehFinish(img, coc, pGlow, ctx);
    CHECK(aliris_test::allFinite(glowHuge));

    auto rimDelta = [&](const aliris::FloatImage& o) {
        float m = 0.0f;
        for (int dy = -6; dy <= 6; ++dy) {
            for (int dx = -6; dx <= 6; ++dx) {
                m = std::max(m, std::fabs(o.at(66 + dx, 30 + dy).r - img.at(66 + dx, 30 + dy).r));
            }
        }
        return m;
    };
    // Ring glow must still fire with FLT_MAX blur radius (at least half as strong as at 20 px).
    CHECK(rimDelta(glowNormal) > 1e-3f);
    CHECK(rimDelta(glowHuge) > 0.5f * rimDelta(glowNormal));

    // Arcs must still fire with FLT_MAX blur radius.
    aliris::IrisParams pArcs = makeNeutralFinishParams();
    pArcs.arcsIntensity = 1.0f;
    pArcs.arcsColor = {0.35f, 0.72f, 1.0f};
    pArcs.blurRadiusPx = std::numeric_limits<float>::max();
    const aliris::FloatImage arcsHuge = aliris::applyBokehFinish(img, coc, pArcs, ctx);
    CHECK(aliris_test::allFinite(arcsHuge));
    CHECK(aliris_test::averageLuminance(arcsHuge) > aliris_test::averageLuminance(img) + 1e-5f);
}

}  // namespace

int main() {
    using namespace aliris;
    IrisParams p = makeNeutralFinishParams();
    p.highlightGain = 8;
    p.deakinizer = p.arcsIntensity = p.ringGlow = p.bloomAmount = 1;
    FloatImage img(17, 13, {0, 0, 0, 1});
    ScalarField coc(17, 13, 12);
    img.at(2, 2) = {500, 100, 200, 0};
    CHECK(computeHighlightBoost(img.at(2, 2), p) == 1);
    const FloatImage dark = applyBokehFinish(img, coc, p, {});
    for (const auto& px : dark.pixels) CHECK(px.r == 0 && px.g == 0 && px.b == 0);
    img.at(1, 1) = {100, 100, 100, 1};
    p.deakinizer = p.ringGlow = p.bloomAmount = 0;
    CHECK(applyBokehFinish(img, coc, p, {}).at(0, 0).r > 0);
    img.at(1, 1) = {1e35f, -1, NAN, 1};
    p.deakinizer = p.ringGlow = p.bloomAmount = 1;
    const FloatImage hdr = applyBokehFinish(img, coc, p, {});
    CHECK(aliris_test::allFinite(hdr));
    CHECK(hdr.at(1, 1).r > 1e20f);
    testRimHighlightBoostsEdge();
    testImpressionFrontBackInversion();
    testOnionRingsRadialOscillation();
    testPupilEnergyPositivityAndRobustness();
    testComputeHighlightBoost();
    testApplyBokehFinishIdentity();
    testApplyBokehFinishBloomSpreadAndWarmth();
    testApplyBokehFinishDeakinizerArcsAndRingGlow();
    testFinishThreadCountBitExactDeterminism();
    testFinishOddTinyAndMalformedSizes();
    testFinishAlphaHaloAndHiddenRgb();
    testFinishExtremeBlurRadiusKeepsEffectsAlive();
    return TEST_SUMMARY("bokeh_finish");
}
