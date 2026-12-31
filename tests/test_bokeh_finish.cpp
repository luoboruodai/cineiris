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

void testPupilProfilesBothSigns() {
    using namespace aliris;
    IrisParams base = makeNeutralFinishParams();
    base.rimIntensity = 0.85f;
    base.rimWidth = 0.12f;
    base.impression = 0.55f;
    base.onionRings = 0.35f;
    base.ringCount = 13;

    IrisParams pNative = base, pSoft = base, pRing = base, pBad = base;
    pNative.pupilProfile = PupilProfile::Native;
    pSoft.pupilProfile = PupilProfile::Soft;
    pRing.pupilProfile = PupilProfile::Ring;
    pBad.pupilProfile = static_cast<PupilProfile>(99);

    const float radii[] = {0.0f, 0.13f, 0.37f, 0.62f, 0.88f, 1.0f, 1.4f};
    const float angles[] = {0.0f, 0.7f, -1.2f, 2.4f};
    for (bool fg : {false, true}) {
        for (float r : radii) {
            for (float theta : angles) {
                const float u = r * std::cos(theta), v = r * std::sin(theta);
                const float pr = std::min(1.0f, std::hypot(u, v));
                const float nat = evaluatePupilEnergy(r, theta, fg, pNative);
                const float soft = evaluatePupilEnergy(r, theta, fg, pSoft);
                const float ring = evaluatePupilEnergy(r, theta, fg, pRing);
                const float expectedSoft = nat * (1.0f - 0.85f * pr * pr);
                const float expectedRing = nat * (0.15f + 1.85f * pr * pr * pr * pr);
                CHECK_NEAR(soft, expectedSoft, 1e-5f * std::max(1.0f, nat));
                CHECK_NEAR(ring, expectedRing, 1e-5f * std::max(1.0f, nat));
                CHECK(soft > 0.0f && ring > 0.0f);
                CHECK_NEAR(evaluatePupilEnergy(r, theta, fg, pBad), nat, 0.0f);
            }
        }
    }

    // Squeeze geometry: after squeeze uv = (0.4*sx, sy), r passed by A is hypot(u, v),
    // so profile must NOT use unsqueezed local radius.
    const float sx = 1.0f, sy = 0.2f;
    const float u = 0.4f * sx, v = sy;
    const float squeezedR = std::sqrt(u * u + v * v);
    const float thetaSq = std::atan2(v, u);
    const float softSq = evaluatePupilEnergy(squeezedR, thetaSq, false, pSoft);
    const float natSq = evaluatePupilEnergy(squeezedR, thetaSq, false, pNative);
    const float unsqueezedR = std::hypot(sx, sy);  // ~1.02, saturates to 1.0 -> factor .15
    CHECK(unsqueezedR > squeezedR + 0.5f);
    CHECK_NEAR(softSq / natSq, 1.0f - 0.85f * squeezedR * squeezedR, 1e-4f);
    CHECK(std::fabs(softSq / natSq - 0.15f) > 0.2f);

    // Non-finite inputs remain finite and positive.
    const float nanR = evaluatePupilEnergy(std::numeric_limits<float>::quiet_NaN(), 0.0f, false, pSoft);
    CHECK(std::isfinite(nanR) && nanR > 0.0f);
}

// Original unoptimized 3-octave bloom math as parity reference for Stage D optimization.
aliris::PixelF refBilinear(const std::vector<aliris::PixelF>& buf, int w, int h, float x, float y) {
    x = std::clamp(x, 0.0f, static_cast<float>(w - 1));
    y = std::clamp(y, 0.0f, static_cast<float>(h - 1));
    const int x0 = std::clamp(static_cast<int>(std::floor(x)), 0, w - 1);
    const int y0 = std::clamp(static_cast<int>(std::floor(y)), 0, h - 1);
    const int x1 = std::min(x0 + 1, w - 1);
    const int y1 = std::min(y0 + 1, h - 1);
    const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
    const auto& p00 = buf[y0 * w + x0]; const auto& p10 = buf[y0 * w + x1];
    const auto& p01 = buf[y1 * w + x0]; const auto& p11 = buf[y1 * w + x1];
    auto l = [](float a, float b, float t) { return a + (b - a) * t; };
    return {l(l(p00.r, p10.r, fx), l(p01.r, p11.r, fx), fy),
            l(l(p00.g, p10.g, fx), l(p01.g, p11.g, fx), fy),
            l(l(p00.b, p10.b, fx), l(p01.b, p11.b, fx), fy), 1.0f};
}

std::vector<aliris::PixelF> refBlur(std::vector<aliris::PixelF> buf, int w, int h, int radius) {
    const float sigma = std::max(0.5f, static_cast<float>(radius) * 0.5f);
    // Mirror gaussianBlurSeparable's exact kernel arithmetic (reciprocal multiply for both
    // 1/(2*sigma^2) and 1/sum). Dividing per tap instead rounds each weight differently by
    // ~1 ULP, which FMA contraction on GCC/x86_64 then amplifies across 3 HDR blur octaves.
    const float invTwoSigmaSq = 1.0f / (2.0f * sigma * sigma);
    std::vector<float> kernel(2 * radius + 1);
    float sum = 0.0f;
    for (int i = -radius; i <= radius; ++i) {
        kernel[i + radius] = std::exp(-static_cast<float>(i * i) * invTwoSigmaSq);
        sum += kernel[i + radius];
    }
    const float invSum = (sum > 0.0f) ? (1.0f / sum) : 1.0f;
    for (float& k : kernel) k *= invSum;
    std::vector<aliris::PixelF> tmp(buf.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float r = 0, g = 0, b = 0;
            for (int k = -radius; k <= radius; ++k) {
                const auto& p = buf[y * w + std::clamp(x + k, 0, w - 1)];
                const float wt = kernel[k + radius];
                r += p.r * wt; g += p.g * wt; b += p.b * wt;
            }
            tmp[y * w + x] = {r, g, b, 1.0f};
        }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float r = 0, g = 0, b = 0;
            for (int k = -radius; k <= radius; ++k) {
                const auto& p = tmp[std::clamp(y + k, 0, h - 1) * w + x];
                const float wt = kernel[k + radius];
                r += p.r * wt; g += p.g * wt; b += p.b * wt;
            }
            buf[y * w + x] = {r, g, b, 1.0f};
        }
    return buf;
}

void testBloomParityWithReferencePyramid() {
    using namespace aliris;
    for (auto wh : {std::pair<int, int>{64, 64}, {73, 41}, {7, 5}}) {
        const int w = wh.first, h = wh.second;
        FloatImage img(w, h, {0.05f, 0.08f, 0.1f, 1.0f});
        for (int i = 0; i < w * h; ++i) {
            img.pixels[i].r += 0.2f * std::fabs(std::sin(i * 0.37f));
            img.pixels[i].g += 0.2f * std::fabs(std::cos(i * 0.21f));
            img.pixels[i].a = (i % 13 == 0) ? 0.4f : 1.0f;
        }
        img.at(w / 2, h / 2) = {12.0f, 9.0f, 14.0f, 0.8f};
        img.at(1, h - 2) = {4.0f, 6.0f, 2.0f, 1.0f};

        IrisParams p = makeNeutralFinishParams();
        p.bloomAmount = 0.6f;
        p.bloomThreshold = 0.7f;
        p.bloomWarmth = 0.5f;
        RenderContext ctx;
        ctx.width = w; ctx.height = h;
        const FloatImage out = applyBokehFinish(img, ScalarField(w, h, 8.0f), p, ctx);

        // Reference pyramid from sanitized work (alpha > 0 -> original RGB here).
        std::vector<PixelF> bright(static_cast<size_t>(w) * h, {0, 0, 0, 1});
        const float threshold = p.bloomThreshold, knee = 0.25f;
        for (int i = 0; i < w * h; ++i) {
            const PixelF& px = img.pixels[i];
            const float L = 0.2126f * px.r + 0.7152f * px.g + 0.0722f * px.b;
            if (L <= 1e-6f) continue;
            float soft = std::clamp(L - threshold + knee, 0.0f, 2.0f * knee);
            soft = soft * soft / (4.0f * knee + 1e-5f);
            const float contrib = std::max(soft, L - threshold) / std::max(L, 1e-5f);
            const float scale = px.a * std::max(0.0f, contrib);
            bright[i] = {px.r * scale, px.g * scale, px.b * scale, 1.0f};
        }
        auto down2 = [](const std::vector<PixelF>& src, int sw, int sh, int& dw, int& dh) {
            dw = sw / 2 + sw % 2; dh = sh / 2 + sh % 2;
            std::vector<PixelF> dst(static_cast<size_t>(dw) * dh);
            for (int y = 0; y < dh; ++y)
                for (int x = 0; x < dw; ++x) {
                    const PixelF& a = src[std::min(2 * y, sh - 1) * sw + std::min(2 * x, sw - 1)];
                    const PixelF& b = src[std::min(2 * y, sh - 1) * sw + std::min(2 * x + 1, sw - 1)];
                    const PixelF& c = src[std::min(2 * y + 1, sh - 1) * sw + std::min(2 * x, sw - 1)];
                    const PixelF& d = src[std::min(2 * y + 1, sh - 1) * sw + std::min(2 * x + 1, sw - 1)];
                    dst[y * dw + x] = {0.25f * (a.r + b.r + c.r + d.r),
                                       0.25f * (a.g + b.g + c.g + d.g),
                                       0.25f * (a.b + b.b + c.b + d.b), 1.0f};
                }
            return dst;
        };
        int w0 = 0, h0 = 0, w1 = 0, h1 = 0, w2 = 0, h2 = 0;
        auto l0 = refBlur(down2(bright, w, h, w0, h0), w0, h0, std::clamp(std::min(w, h) / 48, 2, 12));
        auto l1 = refBlur(down2(l0, w0, h0, w1, h1), w1, h1, std::clamp(std::min(w, h) / 32, 2, 14));
        auto l2 = refBlur(down2(l1, w1, h1, w2, h2), w2, h2, std::clamp(std::min(w, h) / 24, 3, 18));
        const float tintR = 1.0f + 0.35f * 0.5f, tintG = 1.0f + 0.10f * 0.5f, tintB = 1.0f - 0.40f * 0.5f;
        const float strength = 0.6f * 1.35f;

        float maxDiff = 0.0f; int wx = -1, wy = -1; float wGot = 0, wRef = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const float nx = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
                const float ny = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
                const PixelF b0 = refBilinear(l0, w0, h0, nx * w0 - 0.5f, ny * h0 - 0.5f);
                const PixelF b1 = refBilinear(l1, w1, h1, nx * w1 - 0.5f, ny * h1 - 0.5f);
                const PixelF b2 = refBilinear(l2, w2, h2, nx * w2 - 0.5f, ny * h2 - 0.5f);
                auto scr = [](float base, float glow) {
                    return base + glow - std::min(base, 1.0f) * std::min(glow, 1.0f);
                };
                const float er = scr(img.pixels[y * w + x].r,
                                     (0.5f * b0.r + 0.32f * b1.r + 0.18f * b2.r) * strength * tintR);
                const float eg = scr(img.pixels[y * w + x].g,
                                     (0.5f * b0.g + 0.32f * b1.g + 0.18f * b2.g) * strength * tintG);
                const float eb = scr(img.pixels[y * w + x].b,
                                     (0.5f * b0.b + 0.32f * b1.b + 0.18f * b2.b) * strength * tintB);
                const PixelF& got = out.at(x, y);
                const float d = std::max({std::fabs(got.r - er), std::fabs(got.g - eg), std::fabs(got.b - eb)});
                if (d > maxDiff) { maxDiff = d; wx = x; wy = y; wGot = got.r; wRef = er; }
            }
        // With identical kernel/lerp/tap-order arithmetic, maxDiff is 0.0 natively and ~3e-8
        // with FMA contraction; 1e-5f leaves >300x headroom for cross-platform libm expf ULP
        // differences on the 14.0 HDR spike while still catching any formula/weight bug.
        if (maxDiff > 1e-5f) {
            detail::setThreadCountOverride(1);
            const FloatImage refSingle = applyBokehFinish(img, ScalarField(w, h, 8.0f), p, ctx);
            detail::setThreadCountOverride(0);
            float outVsSingle = 0.0f;
            for (int i = 0; i < w * h; ++i) {
                outVsSingle = std::max(outVsSingle, std::max({std::fabs(out.pixels[i].r - refSingle.pixels[i].r),
                    std::fabs(out.pixels[i].g - refSingle.pixels[i].g), std::fabs(out.pixels[i].b - refSingle.pixels[i].b)}));
            }
            std::fprintf(stderr, "[bloom parity] %dx%d maxDiff=%.9g outVs1Thread=%.9g worst=(%d,%d) gotR=%.6f refR=%.6f imgR=%.6f a=%.6f\n",
                         w, h, maxDiff, outVsSingle, wx, wy, wGot, wRef,
                         img.at(wx < 0 ? 0 : wx, wy < 0 ? 0 : wy).r, img.at(wx < 0 ? 0 : wx, wy < 0 ? 0 : wy).a);
            const float nx = (wx + 0.5f) / w, ny = (wy + 0.5f) / h;
            std::fprintf(stderr, "  [ref detail] brightCenter=%.6f l0_16_16=%.6f b0=%.6f b1=%.6f b2=%.6f w0=%d h0=%d rad0=%d rad1=%d rad2=%d strength=%.6f\n",
                         bright[h/2*w + w/2].r, l0[16*w0 + 16].r,
                         refBilinear(l0, w0, h0, nx*w0-0.5f, ny*h0-0.5f).r,
                         refBilinear(l1, w1, h1, nx*w1-0.5f, ny*h1-0.5f).r,
                         refBilinear(l2, w2, h2, nx*w2-0.5f, ny*h2-0.5f).r,
                         w0, h0, (int)std::clamp(std::min(w,h)/48,2,12), (int)std::clamp(std::min(w,h)/32,2,14), (int)std::clamp(std::min(w,h)/24,3,18), strength);
        }
        CHECK(maxDiff <= 1e-5f);

        // Thread-count determinism of bloom output (1/4/8/auto).
        struct Guard { ~Guard() { detail::setThreadCountOverride(0); } } guard;
        FloatImage t1, t4, t8, tAuto;
        detail::setThreadCountOverride(1);
        t1 = applyBokehFinish(img, ScalarField(w, h, 8.0f), p, ctx);
        detail::setThreadCountOverride(4);
        t4 = applyBokehFinish(img, ScalarField(w, h, 8.0f), p, ctx);
        detail::setThreadCountOverride(8);
        t8 = applyBokehFinish(img, ScalarField(w, h, 8.0f), p, ctx);
        detail::setThreadCountOverride(0);
        tAuto = applyBokehFinish(img, ScalarField(w, h, 8.0f), p, ctx);
        CHECK(std::memcmp(t1.pixels.data(), t4.pixels.data(), t1.pixels.size() * sizeof(PixelF)) == 0);
        CHECK(std::memcmp(t1.pixels.data(), t8.pixels.data(), t1.pixels.size() * sizeof(PixelF)) == 0);
        CHECK(std::memcmp(t1.pixels.data(), tAuto.pixels.data(), t1.pixels.size() * sizeof(PixelF)) == 0);
    }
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
    testPupilProfilesBothSigns();
    testBloomParityWithReferencePyramid();
    return TEST_SUMMARY("bokeh_finish");
}
