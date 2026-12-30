// CineIris — Seat 3 unit tests: Optical Aberrations, Bokeh CA & Lens Warp

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>
#include "core/aberrations.h"
#include "core/iris_param_spec.h"
#include "core/render_pipeline.h"
#include "test_helpers.h"

namespace {

using aliris::AberrationWarp;
using aliris::Color3;
using aliris::FloatImage;
using aliris::IrisParams;
using aliris::LensPreset;
using aliris::PixelF;
using aliris::RenderContext;
using aliris::Vec2;

inline float dot(Vec2 a, Vec2 b) {
    return a.x * b.x + a.y * b.y;
}

inline float length(Vec2 v) {
    return std::hypot(v.x, v.y);
}

inline bool isFiniteWarp(const AberrationWarp& w) {
    return std::isfinite(w.offset.x) && std::isfinite(w.offset.y) &&
           std::isfinite(w.scaleRadial) && std::isfinite(w.scaleTangential) &&
           std::isfinite(w.weightMultiplier);
}

// True optical center in pixel coordinates: normalized [0, 1] maps onto the exact
// sampleBilinear grid [0, dim - 1], so 0.5 is the geometric center for even and odd sizes.
inline Vec2 opticCenterPx(const IrisParams& p, const RenderContext& ctx) {
    return {p.opticCenterX * static_cast<float>(std::max(0, ctx.width - 1)),
            p.opticCenterY * static_cast<float>(std::max(0, ctx.height - 1))};
}

// Build local radial/tangential unit vectors at pixelPos for a given optical center.
void fieldBasis(Vec2 pixelPos, const IrisParams& p, const RenderContext& ctx,
                Vec2& radialDir, Vec2& tangentDir, float& rNorm) {
    const float ex = static_cast<float>(std::max(0, ctx.width - 1));
    const float ey = static_cast<float>(std::max(0, ctx.height - 1));
    const float cx = p.opticCenterX * ex;
    const float cy = p.opticCenterY * ey;
    const float dx = pixelPos.x - cx;
    const float dy = pixelPos.y - cy;
    const float dist = std::hypot(dx, dy);
    const float maxDist = std::hypot(std::max(std::fabs(cx), std::fabs(ex - cx)),
                                     std::max(std::fabs(cy), std::fabs(ey - cy)));
    rNorm = (maxDist > 0.0f) ? std::min(1.0f, dist / maxDist) : 0.0f;
    if (dist > 1e-5f) {
        radialDir = {dx / dist, dy / dist};
    } else {
        radialDir = {1.0f, 0.0f};
    }
    tangentDir = {-radialDir.y, radialDir.x};
}

IrisParams makeNeutralParams() {
    IrisParams p;
    p.swirl = 0.0f;
    p.coma = 0.0f;
    p.astigmatism = 0.0f;
    p.catEyeVignette = 0.0f;
    p.bokehCA = 0.0f;
    p.lateralCA = 0.0f;
    p.lensDistortion = 0.0f;
    p.opticCenterX = 0.5f;
    p.opticCenterY = 0.5f;
    return p;
}

bool exactImageMatch(const FloatImage& a, const FloatImage& b) {
    if (a.width != b.width || a.height != b.height || a.pixels.size() != b.pixels.size()) {
        return false;
    }
    for (size_t i = 0; i < a.pixels.size(); ++i) {
        const PixelF& pa = a.pixels[i];
        const PixelF& pb = b.pixels[i];
        if (pa.r != pb.r || pa.g != pb.g || pa.b != pb.b || pa.a != pb.a) return false;
    }
    return true;
}

void testIdentityAndEdgeCases() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;

    const IrisParams p = makeNeutralParams();
    const Vec2 corner{1800.0f, 1000.0f};
    const Vec2 ap{0.6f, -0.4f};

    const AberrationWarp w = aliris::computeAberrationWarp(corner, ap, 24.0f, false, p, ctx);
    CHECK_NEAR(w.offset.x, 0.0f, 1e-6f);
    CHECK_NEAR(w.offset.y, 0.0f, 1e-6f);
    CHECK_NEAR(w.scaleRadial, 1.0f, 1e-6f);
    CHECK_NEAR(w.scaleTangential, 1.0f, 1e-6f);
    CHECK_NEAR(w.weightMultiplier, 1.0f, 1e-6f);

    // Zero CoC (in focus) -> identity even when all aberrations are enabled.
    IrisParams allOn = p;
    aliris::applyLensPreset(LensPreset::Petzval85, allOn);
    const AberrationWarp sharp = aliris::computeAberrationWarp(corner, ap, 0.0f, false, allOn, ctx);
    CHECK_NEAR(sharp.offset.x, 0.0f, 1e-6f);
    CHECK_NEAR(sharp.offset.y, 0.0f, 1e-6f);
    CHECK_NEAR(sharp.scaleRadial, 1.0f, 1e-6f);
    CHECK_NEAR(sharp.scaleTangential, 1.0f, 1e-6f);
    CHECK_NEAR(sharp.weightMultiplier, 1.0f, 1e-6f);

    // Degenerate context -> safe identity.
    RenderContext emptyCtx;
    const AberrationWarp emptyW = aliris::computeAberrationWarp(corner, ap, 20.0f, true, allOn, emptyCtx);
    CHECK_NEAR(emptyW.scaleRadial, 1.0f, 1e-6f);
    CHECK_NEAR(emptyW.scaleTangential, 1.0f, 1e-6f);
    CHECK_NEAR(emptyW.weightMultiplier, 1.0f, 1e-6f);
}

void testSwirl() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;

    IrisParams pPos = makeNeutralParams();
    pPos.swirl = 1.4f;
    IrisParams pNeg = makeNeutralParams();
    pNeg.swirl = -1.4f;

    const Vec2 center = opticCenterPx(pPos, ctx);
    const Vec2 corner{static_cast<float>(ctx.width - 1), static_cast<float>(ctx.height - 1)};
    const Vec2 mid{center.x + 0.25f * static_cast<float>(ctx.width), center.y};
    const Vec2 ap{0.5f, 0.5f};
    const float coc = 20.0f;

    // 1. Swirl must be exactly zero at the optical center.
    const AberrationWarp wCenter = aliris::computeAberrationWarp(center, ap, coc, false, pPos, ctx);
    CHECK_NEAR(wCenter.offset.x, 0.0f, 1e-6f);
    CHECK_NEAR(wCenter.offset.y, 0.0f, 1e-6f);
    CHECK_NEAR(wCenter.scaleTangential, 1.0f, 1e-6f);
    CHECK_NEAR(wCenter.scaleRadial, 1.0f, 1e-6f);
    CHECK_NEAR(wCenter.weightMultiplier, 1.0f, 1e-6f);

    // 2. Non-zero tangential stretch and radial compression at frame corners.
    const AberrationWarp wPos = aliris::computeAberrationWarp(corner, ap, coc, false, pPos, ctx);
    const AberrationWarp wNeg = aliris::computeAberrationWarp(corner, ap, coc, false, pNeg, ctx);
    CHECK(wPos.scaleTangential > 1.2f);
    CHECK(wPos.scaleRadial < 1.0f);
    CHECK(wPos.scaleTangential > wPos.scaleRadial);
    // Area-preserving stretch: radial * tangential ~= 1.
    CHECK_NEAR(wPos.scaleRadial * wPos.scaleTangential, 1.0f, 1e-4f);

    // 3. Opposite tangential displacement signs for +swirl vs -swirl.
    Vec2 rDir, tDir;
    float rNorm = 0.0f;
    fieldBasis(corner, pPos, ctx, rDir, tDir, rNorm);
    CHECK_NEAR(rNorm, 1.0f, 1e-4f);

    const float tangPos = dot(wPos.offset, tDir);
    const float tangNeg = dot(wNeg.offset, tDir);
    CHECK(tangPos > 1e-3f);
    CHECK(tangNeg < -1e-3f);
    CHECK_NEAR(tangPos, -tangNeg, 1e-4f);
    CHECK_NEAR(wNeg.offset.x, -wPos.offset.x, 1e-4f);
    CHECK_NEAR(wNeg.offset.y, -wPos.offset.y, 1e-4f);

    // 4. Swirl grows toward edges (corner > mid-field).
    const AberrationWarp wMid = aliris::computeAberrationWarp(mid, ap, coc, false, pPos, ctx);
    CHECK(wPos.scaleTangential > wMid.scaleTangential);
    CHECK(wMid.scaleTangential > 1.0f);
    CHECK(length(wPos.offset) > length(wMid.offset));
}

void testComa() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;

    IrisParams pPos = makeNeutralParams();
    pPos.coma = 30.0f;
    IrisParams pNeg = makeNeutralParams();
    pNeg.coma = -30.0f;

    const Vec2 center = opticCenterPx(pPos, ctx);
    const Vec2 rightEdge{1800.0f, 540.0f};
    const Vec2 nearAxis{1100.0f, 540.0f};
    const Vec2 apOuter{0.8f, 0.2f};
    const Vec2 apInner{-0.8f, -0.2f};
    const float coc = 24.0f;

    // Zero at optical center.
    const AberrationWarp wCenter = aliris::computeAberrationWarp(center, apOuter, coc, false, pPos, ctx);
    CHECK_NEAR(length(wCenter.offset), 0.0f, 1e-6f);
    CHECK_NEAR(wCenter.weightMultiplier, 1.0f, 1e-6f);

    Vec2 rDir, tDir;
    float rNorm = 0.0f;
    fieldBasis(rightEdge, pPos, ctx, rDir, tDir, rNorm);

    const AberrationWarp wPos = aliris::computeAberrationWarp(rightEdge, apOuter, coc, false, pPos, ctx);
    const AberrationWarp wNeg = aliris::computeAberrationWarp(rightEdge, apOuter, coc, false, pNeg, ctx);

    // Positive coma flares outward (+radialDir); negative coma reverses (-radialDir).
    const float radPos = dot(wPos.offset, rDir);
    const float radNeg = dot(wNeg.offset, rDir);
    CHECK(radPos > 1e-3f);
    CHECK(radNeg < -1e-3f);
    CHECK_NEAR(radPos, -radNeg, 1e-4f);
    CHECK_NEAR(wPos.offset.x, -wNeg.offset.x, 1e-4f);
    CHECK_NEAR(wPos.offset.y, -wNeg.offset.y, 1e-4f);

    // Grows with field radius rNorm.
    const AberrationWarp wNear = aliris::computeAberrationWarp(nearAxis, apOuter, coc, false, pPos, ctx);
    CHECK(radPos > dot(wNear.offset, rDir));
    CHECK(dot(wNear.offset, rDir) > 0.0f);

    // Brightness weighting reverses between outer and inner pupil sides when coma flips.
    const AberrationWarp wPosIn = aliris::computeAberrationWarp(rightEdge, apInner, coc, false, pPos, ctx);
    const AberrationWarp wNegIn = aliris::computeAberrationWarp(rightEdge, apInner, coc, false, pNeg, ctx);
    CHECK(wPos.weightMultiplier > wPosIn.weightMultiplier);
    CHECK(wNeg.weightMultiplier < wNegIn.weightMultiplier);
}

void testAstigmatism() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;

    IrisParams pPos = makeNeutralParams();
    pPos.astigmatism = 20.0f;
    IrisParams pNeg = makeNeutralParams();
    pNeg.astigmatism = -20.0f;

    const Vec2 center = opticCenterPx(pPos, ctx);
    const Vec2 offAxis{1750.0f, 950.0f};
    const Vec2 ap{0.5f, -0.3f};
    const float coc = 18.0f;

    // Zero at optical center.
    const AberrationWarp wCenter = aliris::computeAberrationWarp(center, ap, coc, false, pPos, ctx);
    CHECK_NEAR(wCenter.scaleRadial, 1.0f, 1e-6f);
    CHECK_NEAR(wCenter.scaleTangential, 1.0f, 1e-6f);

    const AberrationWarp wPos = aliris::computeAberrationWarp(offAxis, ap, coc, false, pPos, ctx);
    const AberrationWarp wNeg = aliris::computeAberrationWarp(offAxis, ap, coc, false, pNeg, ctx);

    // Positive astigmatism: tangential long axis (scaleTangential > 1, scaleRadial < 1).
    CHECK(wPos.scaleTangential > 1.0f);
    CHECK(wPos.scaleRadial < 1.0f);
    CHECK(wPos.scaleTangential > wPos.scaleRadial);

    // Negative astigmatism: radial long axis (scaleRadial > 1, scaleTangential < 1).
    CHECK(wNeg.scaleRadial > 1.0f);
    CHECK(wNeg.scaleTangential < 1.0f);
    CHECK(wNeg.scaleRadial > wNeg.scaleTangential);

    // Long axis swaps across sign flip.
    CHECK((wPos.scaleTangential / wPos.scaleRadial) > 1.0f);
    CHECK((wNeg.scaleTangential / wNeg.scaleRadial) < 1.0f);
    CHECK_NEAR(wPos.scaleRadial * wPos.scaleTangential, 1.0f, 1e-4f);
    CHECK_NEAR(wNeg.scaleRadial * wNeg.scaleTangential, 1.0f, 1e-4f);
}

void testCatEyeVignetting() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;

    IrisParams pOff = makeNeutralParams();
    pOff.catEyeVignette = 0.0f;
    IrisParams pOn = makeNeutralParams();
    pOn.catEyeVignette = 0.85f;

    const Vec2 center = opticCenterPx(pOn, ctx);
    const Vec2 corner{1850.0f, 1020.0f};
    const float coc = 22.0f;

    Vec2 rDir, tDir;
    float rNorm = 0.0f;
    fieldBasis(corner, pOn, ctx, rDir, tDir, rNorm);
    const Vec2 apOuter = rDir;                           // Outer side of pupil (+radialDir)
    const Vec2 apInner{-rDir.x, -rDir.y};                // Inner side of pupil (-radialDir)

    // Zero at optical center.
    const AberrationWarp wCenter = aliris::computeAberrationWarp(center, apOuter, coc, false, pOn, ctx);
    CHECK_NEAR(wCenter.weightMultiplier, 1.0f, 1e-6f);
    CHECK_NEAR(length(wCenter.offset), 0.0f, 1e-6f);

    const AberrationWarp wOuterOff = aliris::computeAberrationWarp(corner, apOuter, coc, false, pOff, ctx);
    const AberrationWarp wOuterOn = aliris::computeAberrationWarp(corner, apOuter, coc, false, pOn, ctx);
    const AberrationWarp wInnerOn = aliris::computeAberrationWarp(corner, apInner, coc, false, pOn, ctx);

    // Outer-edge bokeh weight is attenuated vs no-vignette and vs inner-pupil tap.
    CHECK_NEAR(wOuterOff.weightMultiplier, 1.0f, 1e-6f);
    CHECK(wOuterOn.weightMultiplier < wOuterOff.weightMultiplier);
    CHECK(wOuterOn.weightMultiplier < wInnerOn.weightMultiplier);
    CHECK(wOuterOn.weightMultiplier >= 0.0f);

    // Bokeh centroid shifts inward toward optical axis (-radialDir) and compresses radially.
    CHECK(dot(wOuterOn.offset, rDir) < 0.0f);
    CHECK(wOuterOn.scaleRadial < 1.0f);
    CHECK_NEAR(wOuterOn.scaleTangential, 1.0f, 1e-6f);
}

void testBokehCAScales() {
    IrisParams p = makeNeutralParams();

    // Identity when bokehCA == 0 or signedCoC == 0.
    p.bokehCA = 0.0f;
    Color3 c0 = aliris::computeBokehCAScales(-20.0f, p);
    CHECK_NEAR(c0.r, 1.0f, 1e-6f);
    CHECK_NEAR(c0.g, 1.0f, 1e-6f);
    CHECK_NEAR(c0.b, 1.0f, 1e-6f);

    p.bokehCA = 1.2f;
    Color3 cZeroCoC = aliris::computeBokehCAScales(0.0f, p);
    CHECK_NEAR(cZeroCoC.r, 1.0f, 1e-6f);
    CHECK_NEAR(cZeroCoC.g, 1.0f, 1e-6f);
    CHECK_NEAR(cZeroCoC.b, 1.0f, 1e-6f);

    // Foreground (signedCoC < 0) vs Background (signedCoC > 0).
    const Color3 fg = aliris::computeBokehCAScales(-18.0f, p);
    const Color3 bg = aliris::computeBokehCAScales(18.0f, p);

    // Foreground: magenta/red-biased vs green.
    CHECK(fg.r > fg.g);
    CHECK(fg.b > fg.g);

    // Background: green/cyan vs red (opposite of foreground).
    CHECK(bg.g > bg.r);
    CHECK(bg.b > bg.r);

    // R/B ratio reverses across the focal plane.
    const float ratioFG = fg.r / fg.b;
    const float ratioBG = bg.r / bg.b;
    CHECK(ratioFG > 1.0f);
    CHECK(ratioBG < 1.0f);
    CHECK(ratioFG > ratioBG);

    // All scales stay positive and around 1.0.
    CHECK(fg.r > 0.5f && fg.r < 1.5f);
    CHECK(fg.g > 0.5f && fg.g < 1.5f);
    CHECK(fg.b > 0.5f && fg.b < 1.5f);
    CHECK(bg.r > 0.5f && bg.r < 1.5f);
    CHECK(bg.g > 0.5f && bg.g < 1.5f);
    CHECK(bg.b > 0.5f && bg.b < 1.5f);

    // Negative bokehCA flips polarity while keeping FG and BG opposed.
    p.bokehCA = -1.2f;
    const Color3 fgNeg = aliris::computeBokehCAScales(-18.0f, p);
    const Color3 bgNeg = aliris::computeBokehCAScales(18.0f, p);
    CHECK((fgNeg.r / fgNeg.b) < 1.0f);
    CHECK((bgNeg.r / bgNeg.b) > 1.0f);
}

void testLensWarpAndLateralCA() {
    RenderContext ctx;
    ctx.width = 128;
    ctx.height = 96;

    // Horizontal + vertical color ramp so warps and channel shifts are measurable.
    FloatImage src(ctx.width, ctx.height);
    for (int y = 0; y < ctx.height; ++y) {
        for (int x = 0; x < ctx.width; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(ctx.width - 1);
            const float v = static_cast<float>(y) / static_cast<float>(ctx.height - 1);
            src.at(x, y) = {u, 0.5f * (u + v), v, 1.0f};
        }
    }

    // 1. Identity at 0 (exact fast-path copy).
    IrisParams pZero = makeNeutralParams();
    const FloatImage identity = aliris::applyLensWarpAndLateralCA(src, pZero, ctx);
    CHECK(identity.width == src.width);
    CHECK(identity.height == src.height);
    CHECK(aliris_test::allFinite(identity));
    CHECK(exactImageMatch(src, identity));

    // 2. Empty image returns empty safely.
    const FloatImage emptyOut = aliris::applyLensWarpAndLateralCA(FloatImage{}, pZero, ctx);
    CHECK(emptyOut.empty());

    // 3. Barrel & pincushion distortion: finite, same size, center preserved, edges warped.
    IrisParams pBarrel = makeNeutralParams();
    pBarrel.lensDistortion = -0.35f;
    const FloatImage barrel = aliris::applyLensWarpAndLateralCA(src, pBarrel, ctx);
    CHECK(barrel.width == src.width && barrel.height == src.height);
    CHECK(aliris_test::allFinite(barrel));
    CHECK_NEAR(barrel.at(ctx.width / 2, ctx.height / 2).r, src.at(ctx.width / 2, ctx.height / 2).r, 1e-5f);
    CHECK(std::fabs(barrel.at(ctx.width - 8, ctx.height / 2).r - src.at(ctx.width - 8, ctx.height / 2).r) > 1e-3f);

    IrisParams pPincushion = makeNeutralParams();
    pPincushion.lensDistortion = 0.35f;
    const FloatImage pincushion = aliris::applyLensWarpAndLateralCA(src, pPincushion, ctx);
    CHECK(pincushion.width == src.width && pincushion.height == src.height);
    CHECK(aliris_test::allFinite(pincushion));
    // Barrel and pincushion warp edges in opposite directions.
    const int ex = ctx.width - 8;
    const int ey = ctx.height / 2;
    CHECK((barrel.at(ex, ey).r - src.at(ex, ey).r) * (pincushion.at(ex, ey).r - src.at(ex, ey).r) < 0.0f);

    // 4. Lateral CA: finite, green preserved, R/B separate radially with opposite sign on opposite edges.
    IrisParams pCA = makeNeutralParams();
    pCA.lateralCA = 12.0f;
    const FloatImage caImg = aliris::applyLensWarpAndLateralCA(src, pCA, ctx);
    CHECK(caImg.width == src.width && caImg.height == src.height);
    CHECK(aliris_test::allFinite(caImg));

    const PixelF rightPx = caImg.at(ctx.width - 6, ctx.height / 2);
    const PixelF rightSrc = src.at(ctx.width - 6, ctx.height / 2);
    const PixelF leftPx = caImg.at(6, ctx.height / 2);
    const PixelF leftSrc = src.at(6, ctx.height / 2);

    // Green channel matches reference at distortion == 0.
    CHECK_NEAR(rightPx.g, rightSrc.g, 1e-5f);
    CHECK_NEAR(leftPx.g, leftSrc.g, 1e-5f);
    // R/B separate in opposite radial directions on left vs right edges.
    CHECK((rightPx.r - rightPx.b) * (leftPx.r - leftPx.b) < 0.0f);
    CHECK(std::fabs(rightPx.r - rightPx.b) > 1e-3f);

    // 5. Combined distortion + lateral CA remains finite.
    IrisParams pBoth = makeNeutralParams();
    pBoth.lensDistortion = -0.25f;
    pBoth.lateralCA = 10.0f;
    const FloatImage both = aliris::applyLensWarpAndLateralCA(src, pBoth, ctx);
    CHECK(both.width == src.width && both.height == src.height);
    CHECK(aliris_test::allFinite(both));
}

void testCombinedPetzvalPresetFinite() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;
    IrisParams p;
    aliris::applyLensPreset(LensPreset::Petzval85, p);

    const Vec2 positions[] = {{960.0f, 540.0f}, {1400.0f, 300.0f}, {1900.0f, 1060.0f}, {20.0f, 20.0f}};
    const Vec2 aps[] = {{0.0f, 0.0f}, {0.7f, 0.3f}, {-0.6f, 0.6f}, {1.0f, 0.0f}};

    for (Vec2 pos : positions) {
        for (Vec2 ap : aps) {
            for (bool fg : {false, true}) {
                const AberrationWarp w = aliris::computeAberrationWarp(pos, ap, fg ? -24.0f : 24.0f, fg, p, ctx);
                CHECK(isFiniteWarp(w));
                CHECK(w.scaleRadial > 0.0f);
                CHECK(w.scaleTangential > 0.0f);
                CHECK(w.weightMultiplier >= 0.0f);
            }
        }
    }
}

// ============================================================================
// Regression tests (Squad 4 audit)
// ============================================================================

// R1. Non-finite pixelPos / apertureUV / CoC / params must never leak NaN or Inf into
//     AberrationWarp (render_pipeline feeds offset straight into sampleBilinear).
void testNonFiniteInputsStayFinite() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;

    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float pinf = std::numeric_limits<float>::infinity();
    const float ninf = -std::numeric_limits<float>::infinity();
    const float fmax = std::numeric_limits<float>::max();

    IrisParams p = makeNeutralParams();
    p.swirl = 1.6f;
    p.coma = 35.0f;
    p.astigmatism = -30.0f;
    p.catEyeVignette = 0.8f;

    const Vec2 badPos[] = {{qnan, 540.0f}, {960.0f, qnan}, {pinf, 540.0f}, {ninf, ninf},
                           {fmax, fmax}, {-fmax, fmax}};
    const Vec2 badAp[] = {{qnan, 0.5f}, {0.5f, qnan}, {pinf, 0.0f}, {0.0f, ninf},
                          {fmax, -fmax}, {qnan, qnan}};
    for (Vec2 pos : badPos) {
        for (bool fg : {false, true}) {
            const AberrationWarp w = aliris::computeAberrationWarp(pos, {0.5f, 0.5f}, 20.0f, fg, p, ctx);
            CHECK(isFiniteWarp(w));
            CHECK(w.scaleRadial > 0.0f && w.scaleTangential > 0.0f && w.weightMultiplier >= 0.0f);
        }
    }
    for (Vec2 ap : badAp) {
        const AberrationWarp w = aliris::computeAberrationWarp({1500.0f, 400.0f}, ap, 20.0f, false, p, ctx);
        CHECK(isFiniteWarp(w));
        CHECK(w.scaleRadial > 0.0f && w.scaleTangential > 0.0f && w.weightMultiplier >= 0.0f);
    }

    // Non-finite pixelPos collapses onto the optical axis -> exact identity warp.
    const AberrationWarp wNanPos = aliris::computeAberrationWarp({qnan, qnan}, {0.7f, 0.3f}, 20.0f, false, p, ctx);
    CHECK_NEAR(length(wNanPos.offset), 0.0f, 1e-6f);
    CHECK_NEAR(wNanPos.scaleRadial, 1.0f, 1e-6f);
    CHECK_NEAR(wNanPos.scaleTangential, 1.0f, 1e-6f);

    // Non-finite CoC -> exact identity.
    for (float badCoc : {qnan, pinf, ninf}) {
        const AberrationWarp w = aliris::computeAberrationWarp({1500.0f, 400.0f}, {0.5f, 0.5f}, badCoc, false, p, ctx);
        CHECK(isFiniteWarp(w));
        CHECK_NEAR(length(w.offset), 0.0f, 1e-6f);
        CHECK_NEAR(w.scaleRadial, 1.0f, 1e-6f);
    }

    // Non-finite params -> sanitized, finite, neutral fallback.
    IrisParams pBad = p;
    pBad.swirl = qnan;
    pBad.coma = pinf;
    pBad.astigmatism = ninf;
    pBad.catEyeVignette = qnan;
    pBad.opticCenterX = pinf;
    pBad.opticCenterY = qnan;
    const AberrationWarp wBadP = aliris::computeAberrationWarp({1500.0f, 400.0f}, {0.5f, 0.5f}, 20.0f, false, pBad, ctx);
    CHECK(isFiniteWarp(wBadP));
    CHECK_NEAR(length(wBadP.offset), 0.0f, 1e-6f);
    CHECK_NEAR(wBadP.scaleRadial, 1.0f, 1e-6f);
    CHECK_NEAR(wBadP.weightMultiplier, 1.0f, 1e-6f);

    // Bokeh CA scales: non-finite CoC or bokehCA -> {1, 1, 1}.
    IrisParams pCa = makeNeutralParams();
    pCa.bokehCA = 1.5f;
    for (float badCoc : {qnan, pinf, ninf}) {
        const Color3 c = aliris::computeBokehCAScales(badCoc, pCa);
        CHECK_NEAR(c.r, 1.0f, 1e-6f);
        CHECK_NEAR(c.g, 1.0f, 1e-6f);
        CHECK_NEAR(c.b, 1.0f, 1e-6f);
    }
    pCa.bokehCA = qnan;
    const Color3 cNan = aliris::computeBokehCAScales(20.0f, pCa);
    CHECK_NEAR(cNan.r, 1.0f, 1e-6f);
    CHECK_NEAR(cNan.g, 1.0f, 1e-6f);
    CHECK_NEAR(cNan.b, 1.0f, 1e-6f);
}

// R2. Astigmatism sign symmetry: flipping the sign must rotate the same ellipse by 90 deg
//     (scaleTangential(+a) == scaleRadial(-a) and vice versa), not amplify one sign ~5x.
void testAstigmatismSignSymmetry() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;
    const Vec2 ap{0.6f, -0.4f};
    const float coc = 20.0f;

    const Vec2 positions[] = {{1400.0f, 539.5f}, {1750.0f, 950.0f}, {1919.0f, 1079.0f}, {0.0f, 0.0f}};
    for (float mag : {1.0f, 10.0f, 25.0f, 40.0f, 50.0f}) {
        IrisParams pPos = makeNeutralParams();
        pPos.astigmatism = mag;
        IrisParams pNeg = makeNeutralParams();
        pNeg.astigmatism = -mag;
        for (Vec2 pos : positions) {
            const AberrationWarp wp = aliris::computeAberrationWarp(pos, ap, coc, false, pPos, ctx);
            const AberrationWarp wn = aliris::computeAberrationWarp(pos, ap, coc, false, pNeg, ctx);
            CHECK_NEAR(wp.scaleTangential, wn.scaleRadial, 1e-5f);
            CHECK_NEAR(wp.scaleRadial, wn.scaleTangential, 1e-5f);
            CHECK_NEAR(wp.scaleRadial * wp.scaleTangential, 1.0f, 1e-5f);
            CHECK_NEAR(wn.scaleRadial * wn.scaleTangential, 1.0f, 1e-5f);
            // Astigmatism alone never displaces the centroid or changes tap weight.
            CHECK_NEAR(length(wp.offset), 0.0f, 1e-6f);
            CHECK_NEAR(wp.weightMultiplier, 1.0f, 1e-6f);
        }
    }
}

// R3. Area preservation (sR * sT == 1) and strictly-interior output scales must hold even at
//     extreme swirl x astigmatism combinations (the old code clamped sT at 5.0 and broke
//     both area preservation and swirl magnitude at +/- max).
void testAreaPreservationAtExtremes() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;
    const Vec2 corner{1919.0f, 1079.0f};
    const Vec2 ap{0.7f, 0.3f};
    const float coc = 24.0f;

    for (float swirl : {-2.0f, -1.0f, 0.0f, 1.0f, 2.0f}) {
        for (float astig : {-50.0f, -25.0f, 0.0f, 25.0f, 50.0f}) {
            IrisParams p = makeNeutralParams();
            p.swirl = swirl;
            p.astigmatism = astig;
            const AberrationWarp w = aliris::computeAberrationWarp(corner, ap, coc, false, p, ctx);
            CHECK(isFiniteWarp(w));
            CHECK_NEAR(w.scaleRadial * w.scaleTangential, 1.0f, 1e-4f);
            // Strictly inside the [0.1, 5.0] safety clamp (never saturated).
            CHECK(w.scaleTangential > 0.1f && w.scaleTangential < 5.0f);
            CHECK(w.scaleRadial > 0.1f && w.scaleRadial < 5.0f);
            // Swirl magnitude is |swirl|-driven; sign only flips the twist direction.
            IrisParams pFlip = p;
            pFlip.swirl = -swirl;
            const AberrationWarp wf = aliris::computeAberrationWarp(corner, ap, coc, false, pFlip, ctx);
            CHECK_NEAR(w.scaleTangential, wf.scaleTangential, 1e-5f);
            CHECK_NEAR(w.offset.x, -wf.offset.x, 1e-4f);
            CHECK_NEAR(w.offset.y, -wf.offset.y, 1e-4f);
        }
    }

    // Adding coma and cat-eye must keep every output finite and inside [0.1, 5.0].
    for (float swirl : {-2.0f, 2.0f}) {
        for (float coma : {-50.0f, 50.0f}) {
            for (float astig : {-50.0f, 50.0f}) {
                IrisParams p = makeNeutralParams();
                p.swirl = swirl;
                p.coma = coma;
                p.astigmatism = astig;
                p.catEyeVignette = 1.0f;
                for (Vec2 uv : {Vec2{0.0f, 0.0f}, Vec2{1.0f, 0.0f}, Vec2{-1.0f, -1.0f}, Vec2{0.6f, -0.8f}}) {
                    const AberrationWarp w = aliris::computeAberrationWarp(corner, uv, 30.0f, true, p, ctx);
                    CHECK(isFiniteWarp(w));
                    CHECK(w.scaleRadial >= 0.1f && w.scaleRadial <= 5.0f);
                    CHECK(w.scaleTangential >= 0.1f && w.scaleTangential <= 5.0f);
                    CHECK(w.weightMultiplier >= 0.0f);
                }
            }
        }
    }
}

// R4. Off-frame optical centers (matching depth_focus.cpp's [-2, 3] convention) must not be
//     silently snapped to the frame edge, and must stay finite across all modules.
void testOffFrameOpticCenter() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;
    const Vec2 probe{960.0f, 540.0f};
    const Vec2 ap{0.5f, 0.5f};

    IrisParams pEdge = makeNeutralParams();
    pEdge.swirl = 1.5f;
    pEdge.coma = 25.0f;
    pEdge.catEyeVignette = 0.7f;
    pEdge.opticCenterX = 0.0f;

    IrisParams pOff = pEdge;
    pOff.opticCenterX = -0.5f;

    const AberrationWarp wEdge = aliris::computeAberrationWarp(probe, ap, 20.0f, false, pEdge, ctx);
    const AberrationWarp wOff = aliris::computeAberrationWarp(probe, ap, 20.0f, false, pOff, ctx);
    CHECK(isFiniteWarp(wOff));
    // cx = -0.5 puts the axis 960 px further away than cx = 0.0: warp MUST differ.
    CHECK(length(wOff.offset) > length(wEdge.offset) + 1e-3f);
    CHECK(std::fabs(wOff.scaleTangential - wEdge.scaleTangential) > 1e-3f);

    // Exact center of an off-frame axis is identity.
    const Vec2 offAxisCenter = opticCenterPx(pOff, ctx);
    const AberrationWarp wAtAxis = aliris::computeAberrationWarp(offAxisCenter, ap, 20.0f, false, pOff, ctx);
    CHECK_NEAR(length(wAtAxis.offset), 0.0f, 1e-6f);
    CHECK_NEAR(wAtAxis.scaleRadial, 1.0f, 1e-6f);
    CHECK_NEAR(wAtAxis.scaleTangential, 1.0f, 1e-6f);
    CHECK_NEAR(wAtAxis.weightMultiplier, 1.0f, 1e-6f);

    // Extreme off-frame centers (beyond [-2, 3]) clamp safely; lens warp stays finite.
    FloatImage ramp(64, 48);
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x)
            ramp.at(x, y) = {static_cast<float>(x) / 63.0f, static_cast<float>(y) / 47.0f, 0.5f, 1.0f};
    for (float oc : {-100.0f, -2.0f, -0.5f, 1.5f, 3.0f, 100.0f}) {
        IrisParams p = pEdge;
        p.opticCenterX = oc;
        p.opticCenterY = 0.5f * oc;
        CHECK(isFiniteWarp(aliris::computeAberrationWarp(probe, ap, 20.0f, false, p, ctx)));
        p.lensDistortion = -0.5f;
        p.lateralCA = 20.0f;
        const FloatImage out = aliris::applyLensWarpAndLateralCA(ramp, p, ctx);
        CHECK(out.width == 64 && out.height == 48);
        CHECK(aliris_test::allFinite(out));
    }
}

// R5. Swirl singularity at r -> 0: offset must vanish smoothly (~r^2) with no NaN/Inf and no
//     hard discontinuity seam across the r = 1e-5 basis fallback threshold.
void testSwirlSingularitySmoothAtCenter() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;
    IrisParams p = makeNeutralParams();
    p.swirl = 2.0f;
    p.coma = 50.0f;
    p.astigmatism = 50.0f;
    p.catEyeVignette = 1.0f;
    // Put the optical axis at the origin so sub-micropixel radii (1e-6 px) are exactly
    // representable in float32 (at x ~ 960 the float ULP is ~6e-5 px and would swallow them).
    p.opticCenterX = 0.0f;
    p.opticCenterY = 0.0f;
    const Vec2 center = opticCenterPx(p, ctx);
    const Vec2 ap{0.8f, 0.6f};
    const float coc = 25.0f;

    // Exactly on axis: exact identity.
    const AberrationWarp w0 = aliris::computeAberrationWarp(center, ap, coc, false, p, ctx);
    CHECK_NEAR(length(w0.offset), 0.0f, 0.0f);
    CHECK_NEAR(w0.scaleRadial, 1.0f, 0.0f);
    CHECK_NEAR(w0.scaleTangential, 1.0f, 0.0f);
    CHECK_NEAR(w0.weightMultiplier, 1.0f, 0.0f);

    // March outward along +X across the 1e-5 fallback threshold; offset must grow smoothly.
    const float radii[] = {0.0f, 1e-6f, 5e-6f, 9e-6f, 1e-5f, 2e-5f, 1e-4f, 1e-3f, 1e-2f, 0.1f, 1.0f, 10.0f};
    float prevOff = 0.0f;
    float maxRelJump = 0.0f;
    for (size_t i = 0; i < sizeof(radii) / sizeof(radii[0]); ++i) {
        const float r = radii[i];
        const AberrationWarp w = aliris::computeAberrationWarp({center.x + r, center.y}, ap, coc, false, p, ctx);
        CHECK(isFiniteWarp(w));
        const float off = length(w.offset);
        CHECK(off >= prevOff - 1e-9f);  // monotonic growth from the axis
        if (i > 0 && radii[i - 1] > 0.0f && r <= 1e-3f) {
            const float ratio = off / std::max(1e-20f, prevOff);
            const float rRatio = r / radii[i - 1];
            // Offset scales ~ r (coma) to r^2 (swirl): ratio must stay within [0.5*rRatio, 2.5*rRatio^2].
            maxRelJump = std::max(maxRelJump, std::fabs(ratio - rRatio * rRatio) / (rRatio * rRatio));
        }
        prevOff = off;
    }
    CHECK(maxRelJump < 2.0f);  // no seam / discontinuity spike near r = 1e-5

    // Rotating around a tiny circle of radius 1e-4 px produces smoothly varying, finite offsets.
    float maxCircleOff = 0.0f;
    for (int k = 0; k < 32; ++k) {
        const float a = 6.2831853f * static_cast<float>(k) / 32.0f;
        const Vec2 pos{center.x + 1e-4f * std::cos(a), center.y + 1e-4f * std::sin(a)};
        const AberrationWarp w = aliris::computeAberrationWarp(pos, ap, coc, false, p, ctx);
        CHECK(isFiniteWarp(w));
        maxCircleOff = std::max(maxCircleOff, length(w.offset));
    }
    CHECK(maxCircleOff < 1e-3f);  // negligible near the axis, no directional spike
}

// R6. Non-square aspect ratios: the radial/tangential stretch tensor must stay symmetric
//     (zero shear) and rNorm must reach 1 at the farthest corner on every aspect ratio.
void testNoShearOnNonSquareAspect() {
    const int dims[][2] = {{1920, 1080}, {2560, 1080}, {1080, 1920}, {2048, 858}, {640, 480}};
    const Vec2 ap{0.5f, -0.5f};

    for (const auto& d : dims) {
        RenderContext ctx;
        ctx.width = d[0];
        ctx.height = d[1];
        IrisParams p = makeNeutralParams();
        p.swirl = 1.0f;
        p.astigmatism = 25.0f;

        // Farthest corner has rNorm == 1 -> identical stretch on every aspect ratio
        // (values chosen below the combined area-stretch clamp so the formula is exact).
        const Vec2 corner{static_cast<float>(d[0] - 1), static_cast<float>(d[1] - 1)};
        const AberrationWarp wc = aliris::computeAberrationWarp(corner, ap, 20.0f, false, p, ctx);
        CHECK_NEAR(wc.scaleTangential, 1.70f * std::exp(0.85f * 0.5f), 1e-3f);
        CHECK_NEAR(wc.scaleRadial * wc.scaleTangential, 1.0f, 1e-5f);

        // At arbitrary field points the basis is orthonormal -> tensor M is symmetric.
        for (Vec2 pos : {Vec2{0.13f * d[0], 0.77f * d[1]}, Vec2{0.88f * d[0], 0.22f * d[1]},
                         Vec2{0.5f * d[0], 0.95f * d[1]}}) {
            Vec2 rDir, tDir;
            float rNorm = 0.0f;
            fieldBasis(pos, p, ctx, rDir, tDir, rNorm);
            CHECK_NEAR(dot(rDir, tDir), 0.0f, 1e-6f);
            CHECK_NEAR(length(rDir), 1.0f, 1e-6f);
            CHECK_NEAR(length(tDir), 1.0f, 1e-6f);

            const AberrationWarp w = aliris::computeAberrationWarp(pos, ap, 20.0f, false, p, ctx);
            const float mxx = w.scaleRadial * rDir.x * rDir.x + w.scaleTangential * tDir.x * tDir.x;
            const float myy = w.scaleRadial * rDir.y * rDir.y + w.scaleTangential * tDir.y * tDir.y;
            const float mxy = w.scaleRadial * rDir.x * rDir.y + w.scaleTangential * tDir.x * tDir.y;
            const float myx = w.scaleRadial * rDir.y * rDir.x + w.scaleTangential * tDir.y * tDir.x;
            CHECK_NEAR(mxy, myx, 1e-6f);  // symmetric => pure stretch, zero shear
            CHECK(std::isfinite(mxx) && std::isfinite(myy));
            // det(M) == sR * sT == 1 (area-preserving).
            CHECK_NEAR(mxx * myy - mxy * myx, 1.0f, 1e-4f);
        }
    }
}

// R7. Coma mirror symmetry (spatial mirror about the optical axis and pupil mirror).
void testComaMirrorSymmetry() {
    RenderContext ctx;
    ctx.width = 1280;
    ctx.height = 720;
    IrisParams p = makeNeutralParams();
    p.coma = 35.0f;
    const Vec2 center = opticCenterPx(p, ctx);
    const Vec2 ap{0.7f, 0.4f};
    const float coc = 20.0f;

    const Vec2 right{center.x + 420.0f, center.y + 190.0f};
    const Vec2 left{center.x - 420.0f, center.y - 190.0f};
    const AberrationWarp wR = aliris::computeAberrationWarp(right, ap, coc, false, p, ctx);
    const AberrationWarp wL = aliris::computeAberrationWarp(left, {-ap.x, -ap.y}, coc, false, p, ctx);
    // Point reflection (pos -> -pos, ap -> -ap) maps rDir -> -rDir and tDir -> -tDir while
    // preserving apR and apT, so the flare vector negates and scales/weights are identical.
    CHECK_NEAR(wR.offset.x, -wL.offset.x, 1e-4f);
    CHECK_NEAR(wR.offset.y, -wL.offset.y, 1e-4f);
    CHECK_NEAR(wR.scaleRadial, wL.scaleRadial, 1e-5f);
    CHECK_NEAR(wR.weightMultiplier, wL.weightMultiplier, 1e-5f);

    // Simultaneous coma-sign flip + pupil mirror at the same pixel: the radial flare (odd in
    // coma, even in apR) negates, while the tangential fan (odd in both) is preserved.
    IrisParams pNeg = p;
    pNeg.coma = -p.coma;
    Vec2 rDir, tDir;
    float rNorm = 0.0f;
    fieldBasis(right, p, ctx, rDir, tDir, rNorm);
    const AberrationWarp wPos = aliris::computeAberrationWarp(right, ap, coc, false, p, ctx);
    const AberrationWarp wNegMirror = aliris::computeAberrationWarp(right, {-ap.x, -ap.y}, coc, false, pNeg, ctx);
    CHECK_NEAR(dot(wPos.offset, rDir), -dot(wNegMirror.offset, rDir), 1e-4f);
    CHECK_NEAR(dot(wPos.offset, tDir), dot(wNegMirror.offset, tDir), 1e-4f);
    CHECK_NEAR(wPos.weightMultiplier, wNegMirror.weightMultiplier, 1e-5f);
    CHECK_NEAR(wPos.scaleRadial, wNegMirror.scaleRadial, 1e-5f);
}

// R8. Cat-eye vignetting: custom optical center + already-squeezed anamorphic pupil taps.
//     computeAberrationWarp must NOT re-apply params.anamorphicRatio (aperture_iris.cpp
//     already bakes the squeeze into apertureUV).
void testCatEyeCustomCenterAndAnamorphic() {
    RenderContext ctx;
    ctx.width = 1920;
    ctx.height = 1080;
    const float coc = 20.0f;

    IrisParams p = makeNeutralParams();
    p.catEyeVignette = 0.9f;
    p.opticCenterX = 0.35f;
    p.opticCenterY = 0.65f;
    const Vec2 center = opticCenterPx(p, ctx);

    // Exact identity at the custom center.
    const AberrationWarp wC = aliris::computeAberrationWarp(center, {1.0f, 0.0f}, coc, false, p, ctx);
    CHECK_NEAR(wC.weightMultiplier, 1.0f, 1e-6f);
    CHECK_NEAR(length(wC.offset), 0.0f, 1e-6f);

    // Attenuation increases monotonically with distance from the custom center.
    float prevW = 1.0f;
    for (int step = 1; step <= 6; ++step) {
        const Vec2 pos{center.x + 150.0f * step, center.y};
        const AberrationWarp w = aliris::computeAberrationWarp(pos, {1.0f, 0.0f}, coc, false, p, ctx);
        CHECK(w.weightMultiplier < prevW);
        CHECK(w.weightMultiplier >= 0.0f);
        CHECK(w.offset.x < 0.0f);  // pulled inward toward center
        prevW = w.weightMultiplier;
    }

    // Anamorphic interaction: at the left/right frame edge (radialDir = +X), a 2x
    // horizontally squeezed pupil reaches only apR = +0.5 instead of +1.0, so the barrel
    // clips it less (higher transmission) than a full-width pupil. params.anamorphicRatio
    // itself must have zero effect on computeAberrationWarp (no double squeeze).
    IrisParams pAnam = makeNeutralParams();
    pAnam.catEyeVignette = 1.0f;
    pAnam.anamorphicRatio = 2.0f;
    IrisParams pIso = pAnam;
    pIso.anamorphicRatio = 1.0f;

    const Vec2 squeezedTap{0.5f, 0.0f};
    const Vec2 fullTap{1.0f, 0.0f};
    const Vec2 rightMid{1919.0f, 539.5f};
    const AberrationWarp wSqueezed = aliris::computeAberrationWarp(rightMid, squeezedTap, coc, false, pAnam, ctx);
    const AberrationWarp wFull = aliris::computeAberrationWarp(rightMid, fullTap, coc, false, pAnam, ctx);
    CHECK(isFiniteWarp(wSqueezed) && isFiniteWarp(wFull));
    CHECK(wFull.weightMultiplier < wSqueezed.weightMultiplier);  // wider pupil clips more

    const AberrationWarp wIso = aliris::computeAberrationWarp(rightMid, squeezedTap, coc, false, pIso, ctx);
    CHECK_NEAR(wSqueezed.offset.x, wIso.offset.x, 0.0f);
    CHECK_NEAR(wSqueezed.offset.y, wIso.offset.y, 0.0f);
    CHECK_NEAR(wSqueezed.scaleRadial, wIso.scaleRadial, 0.0f);
    CHECK_NEAR(wSqueezed.weightMultiplier, wIso.weightMultiplier, 0.0f);
}

// R9. Lateral CA: exact buffer-pixel shift 0.5 * lateralCA * r^2 (NO extra downsample
//     scaling — ae_params.h already pre-scales lateralCA by downsample_x), correct R/G/B
//     channel ordering, mirror symmetry on even and odd widths, and edge clamping.
void testLateralCAExactShiftAndChannels() {
    const int W = 129, H = 97;  // odd dims -> exact integer center (64, 48)
    RenderContext ctx;
    ctx.width = W;
    ctx.height = H;
    ctx.pixelAspect = 1.0f;

    // Linear x-ramp in R, linear y-ramp in G, distinct ramp in B, constant alpha.
    FloatImage src(W, H);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const float fx = static_cast<float>(x);
            const float fy = static_cast<float>(y);
            src.at(x, y) = {fx, 10.0f + fy, 100.0f + 2.0f * fx, 0.75f};
        }
    }

    IrisParams p = makeNeutralParams();
    p.lateralCA = 10.0f;
    const FloatImage out = aliris::applyLensWarpAndLateralCA(src, p, ctx);
    CHECK(aliris_test::allFinite(out));

    // Center pixel: zero shift on every channel.
    CHECK_NEAR(out.at(64, 48).r, 64.0f, 1e-4f);
    CHECK_NEAR(out.at(64, 48).g, 58.0f, 1e-4f);
    CHECK_NEAR(out.at(64, 48).b, 228.0f, 1e-4f);
    CHECK_NEAR(out.at(64, 48).a, 0.75f, 1e-6f);

    // Off-center pixel (x=104, y=48): dx=40, dy=0 -> verify exact shift magnitude & direction.
    const float cx = 64.0f, cy = 48.0f;
    const float maxR2 = cx * cx + cy * cy;
    const float dx = 40.0f;
    const float expectedShift = 0.5f * 10.0f * dx * dx / maxR2;  // = 0.5 * ca * r^2
    const PixelF px = out.at(104, 48);
    // Green untouched (samples at gx = 104).
    CHECK_NEAR(px.g, 58.0f, 1e-4f);
    // Red sampled inward (gx - shift): R = 104 - expectedShift.
    CHECK_NEAR(px.r, 104.0f - expectedShift, 1e-3f);
    // Blue sampled outward (gx + shift): B = 100 + 2*(104 + expectedShift).
    CHECK_NEAR(px.b, 100.0f + 2.0f * (104.0f + expectedShift), 1e-3f);
    CHECK_NEAR(px.a, 0.75f, 1e-6f);
    CHECK(px.r < 104.0f);  // R shifted outward in image space => sampled inward
    CHECK(px.b > 228.0f);  // B shifted inward in image space => sampled outward

    // Squad 2 contract: ctx must NOT rescale lateralCA (no double downsample scaling).
    RenderContext quarterCtx;
    quarterCtx.width = W / 4;
    quarterCtx.height = H / 4;
    quarterCtx.pixelAspect = 2.0f;
    const FloatImage outQuarterCtx = aliris::applyLensWarpAndLateralCA(src, p, quarterCtx);
    CHECK(exactImageMatch(out, outQuarterCtx));

    // Mirror symmetry on both even and odd widths: R-B fringe is equal and opposite.
    for (int w : {128, 129}) {
        RenderContext c;
        c.width = w;
        c.height = 96;
        FloatImage ramp(w, 96);
        for (int y = 0; y < 96; ++y)
            for (int x = 0; x < w; ++x) {
                const float fx = static_cast<float>(x);
                ramp.at(x, y) = {fx, fx, fx, 1.0f};
            }
        const FloatImage o = aliris::applyLensWarpAndLateralCA(ramp, p, c);
        for (int inset : {4, 12, 24}) {
            const float fL = o.at(inset, 48).r - o.at(inset, 48).b;
            const float fR = o.at(w - 1 - inset, 48).r - o.at(w - 1 - inset, 48).b;
            CHECK_NEAR(fL, -fR, 1e-3f);
            CHECK(fL * fR < 0.0f);
        }
    }

    // Border clamping: constant bright image stays exactly constant (no black fringe).
    const PixelF fill{0.8f, 0.6f, 0.4f, 1.0f};
    const FloatImage flat(64, 48, fill);
    IrisParams pMax = makeNeutralParams();
    pMax.lateralCA = 20.0f;
    const FloatImage flatOut = aliris::applyLensWarpAndLateralCA(flat, pMax, ctx);
    CHECK(exactImageMatch(flat, flatOut));
}

// R10. Distortion: barrel (-) samples outward, pincushion (+) samples inward, center fixed,
//      strictly monotonic radial map across the full [-0.5, 0.5] range (no corner fold /
//      wrap), bounded barrel overshoot, no black borders, exact identity at 0.
void testDistortionMonotonicNoFold() {
    const int W = 201, H = 201;  // odd -> exact integer center (100, 100)
    RenderContext ctx;
    ctx.width = W;
    ctx.height = H;

    // Encode source coordinates in R,G so we can recover the exact sampled location.
    FloatImage src(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            src.at(x, y) = {static_cast<float>(x), static_cast<float>(y), 0.0f, 1.0f};

    const float cx = 100.0f, cy = 100.0f;
    const float maxR = std::hypot(cx, cy);

    for (float d : {-0.5f, -0.4f, -0.25f, -0.05f, 0.05f, 0.25f, 1.0f / 3.0f, 0.4f, 0.5f}) {
        IrisParams p = makeNeutralParams();
        p.lensDistortion = d;
        const FloatImage out = aliris::applyLensWarpAndLateralCA(src, p, ctx);
        CHECK(out.width == W && out.height == H);
        CHECK(aliris_test::allFinite(out));

        // Center stays exactly fixed.
        CHECK_NEAR(out.at(100, 100).r, 100.0f, 1e-3f);
        CHECK_NEAR(out.at(100, 100).g, 100.0f, 1e-3f);

        // March along the diagonal (100+k, 100+k) from center to corner:
        // sampled radius must never decrease (no fold-back / wrap), must strictly increase
        // wherever the sample is still inside the frame (barrel legitimately saturates at
        // the clamped corner), and must move in the physically correct direction.
        float prevRSrc = -1.0f;
        for (int k = 1; k <= 100; ++k) {
            const int x = 100 + k, y = 100 + k;
            const float rDst = std::hypot(static_cast<float>(k), static_cast<float>(k)) / maxR;
            const float sx = out.at(x, y).r;
            const float sy = out.at(x, y).g;
            const float rSrc = std::hypot(sx - cx, sy - cy) / maxR;
            CHECK(rSrc >= prevRSrc - 1e-4f);  // monotonic non-decreasing => no fold / wrap
            const bool interior = (sx > 0.5f && sx < W - 1.5f && sy > 0.5f && sy < H - 1.5f);
            if (interior && prevRSrc >= 0.0f) {
                CHECK(rSrc > prevRSrc + 1e-4f);  // strictly increasing inside the frame
            }
            if (d < 0.0f) {
                CHECK(rSrc > rDst - 1e-4f);  // barrel samples outward
            } else {
                CHECK(rSrc < rDst + 1e-4f);  // pincushion samples inward
                CHECK(rSrc <= 1.0f + 1e-3f); // pincushion never leaves the frame
            }
            prevRSrc = rSrc;
        }
    }

    // Barrel corner overshoot stays bounded (<= 1.25x max radius, was 1.5x).
    {
        IrisParams p = makeNeutralParams();
        p.lensDistortion = -0.5f;
        const FloatImage out = aliris::applyLensWarpAndLateralCA(src, p, ctx);
        // At (0,0) the sample clamps to 0; check just inside the corner along the diagonal.
        const float sx = out.at(1, 1).r;
        const float sy = out.at(1, 1).g;
        const float rSrc = std::hypot(sx - cx, sy - cy) / maxR;
        CHECK(rSrc <= 1.25f + 1e-3f);
    }

    // Constant-color frame stays constant under extreme distortion (edge clamp, no black).
    const PixelF fill{0.7f, 0.3f, 0.9f, 1.0f};
    const FloatImage flat(96, 64, fill);
    for (float d : {-0.5f, 0.5f}) {
        IrisParams p = makeNeutralParams();
        p.lensDistortion = d;
        const FloatImage out = aliris::applyLensWarpAndLateralCA(flat, p, ctx);
        CHECK(exactImageMatch(flat, out));
    }

    // Negative lateralCA is clamped to 0 (identity), matching the [0, 20] param spec.
    IrisParams pNegCA = makeNeutralParams();
    pNegCA.lateralCA = -5.0f;
    const FloatImage negOut = aliris::applyLensWarpAndLateralCA(src, pNegCA, ctx);
    CHECK(exactImageMatch(src, negOut));
}

// R11. Tiny / degenerate image sizes (1x1, 1xN, Nx1, 3x2): finite, exact identity at neutral,
//      and center pixel unaffected by aberrations, lateral CA or distortion.
void testTinyImagesAndDegenerateContexts() {
    const int dims[][2] = {{1, 1}, {1, 5}, {5, 1}, {3, 2}, {2, 3}, {2, 2}};
    for (const auto& d : dims) {
        const int w = d[0], h = d[1];
        RenderContext ctx;
        ctx.width = w;
        ctx.height = h;

        FloatImage src(w, h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                src.at(x, y) = {0.1f * x + 0.2f, 0.1f * y + 0.3f, 0.5f, 1.0f};

        // Neutral => exact identity.
        const IrisParams pNeutral = makeNeutralParams();
        CHECK(exactImageMatch(src, aliris::applyLensWarpAndLateralCA(src, pNeutral, ctx)));

        // Extreme warp params => finite, same size, never leaves the source value range
        // wildly (clamped bilinear sampling).
        IrisParams pExt = makeNeutralParams();
        pExt.lensDistortion = -0.5f;
        pExt.lateralCA = 20.0f;
        const FloatImage out = aliris::applyLensWarpAndLateralCA(src, pExt, ctx);
        CHECK(out.width == w && out.height == h);
        CHECK(aliris_test::allFinite(out));

        // 1x1: the single pixel is the optical center => warp must be exact identity.
        if (w == 1 && h == 1) {
            CHECK(exactImageMatch(src, out));
            IrisParams pSw = makeNeutralParams();
            pSw.swirl = 2.0f;
            pSw.coma = 50.0f;
            pSw.catEyeVignette = 1.0f;
            const AberrationWarp w1 = aliris::computeAberrationWarp({0.0f, 0.0f}, {0.7f, 0.0f}, 20.0f, false, pSw, ctx);
            CHECK_NEAR(length(w1.offset), 0.0f, 1e-6f);
            CHECK_NEAR(w1.scaleRadial, 1.0f, 1e-6f);
            CHECK_NEAR(w1.scaleTangential, 1.0f, 1e-6f);
            CHECK_NEAR(w1.weightMultiplier, 1.0f, 1e-6f);
        }
    }
}

// R12. Boundary sweep: every aberration parameter at min / max / out-of-range / NaN / Inf
//      produces finite outputs; neutral settings produce exact identity.
void testBoundarySweepFiniteAndNeutralIdentity() {
    RenderContext ctx;
    ctx.width = 64;
    ctx.height = 48;
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float pinf = std::numeric_limits<float>::infinity();

    const float swirls[] = {-100.0f, -2.0f, -1.0f, 0.0f, 1.0f, 2.0f, 100.0f, qnan, pinf};
    const float comas[] = {-500.0f, -50.0f, 0.0f, 50.0f, 500.0f, qnan};
    const float astigs[] = {-500.0f, -50.0f, 0.0f, 50.0f, 500.0f, pinf};
    const float catEyes[] = {-1.0f, 0.0f, 0.5f, 1.0f, 5.0f, qnan};
    const float dists[] = {-5.0f, -0.5f, 0.0f, 0.5f, 5.0f, qnan};
    const float cas[] = {-10.0f, 0.0f, 10.0f, 20.0f, 100.0f, pinf};

    FloatImage src(64, 48);
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x)
            src.at(x, y) = {0.01f * x, 0.02f * y, 0.5f, 1.0f};

    const Vec2 probes[] = {{0.0f, 0.0f}, {31.5f, 23.5f}, {63.0f, 47.0f}, {50.0f, 10.0f}};
    const Vec2 taps[] = {{0.0f, 0.0f}, {0.8f, 0.6f}, {-1.0f, 0.5f}};

    for (float sw : swirls) {
        for (float cm : comas) {
            IrisParams p = makeNeutralParams();
            p.swirl = sw;
            p.coma = cm;
            for (Vec2 pos : probes) {
                for (Vec2 tap : taps) {
                    CHECK(isFiniteWarp(aliris::computeAberrationWarp(pos, tap, 16.0f, false, p, ctx)));
                }
            }
        }
    }
    for (float as : astigs) {
        for (float ce : catEyes) {
            IrisParams p = makeNeutralParams();
            p.astigmatism = as;
            p.catEyeVignette = ce;
            for (Vec2 pos : probes) {
                CHECK(isFiniteWarp(aliris::computeAberrationWarp(pos, {0.6f, -0.4f}, 16.0f, true, p, ctx)));
            }
        }
    }
    for (float ds : dists) {
        for (float ca : cas) {
            IrisParams p = makeNeutralParams();
            p.lensDistortion = ds;
            p.lateralCA = ca;
            const FloatImage out = aliris::applyLensWarpAndLateralCA(src, p, ctx);
            CHECK(out.width == 64 && out.height == 48);
            CHECK(aliris_test::allFinite(out));
        }
    }

    // Bokeh CA extremes: finite, positive, mean scale == 1.0 (preserves bokeh radius).
    for (float ca : {-100.0f, -2.0f, -1.0f, 1.0f, 2.0f, 100.0f}) {
        IrisParams p = makeNeutralParams();
        p.bokehCA = ca;
        for (float coc : {-40.0f, -1.0f, 1.0f, 40.0f}) {
            const Color3 c = aliris::computeBokehCAScales(coc, p);
            CHECK(std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b));
            CHECK(c.r > 0.0f && c.g > 0.0f && c.b > 0.0f);
            CHECK_NEAR((c.r + c.g + c.b) / 3.0f, 1.0f, 1e-5f);
            // Channel ordering: BG (coc > 0, ca > 0) => g > b > r; FG => r > b > g.
            if (ca * coc > 0.0f) {
                CHECK(c.g > c.b && c.b > c.r);
            } else if (ca * coc < 0.0f) {
                CHECK(c.r > c.b && c.b > c.g);
            }
        }
    }

    // Exact identity at neutral settings (bit-for-bit).
    const IrisParams neutral = makeNeutralParams();
    CHECK(exactImageMatch(src, aliris::applyLensWarpAndLateralCA(src, neutral, ctx)));
    for (Vec2 pos : probes) {
        const AberrationWarp w = aliris::computeAberrationWarp(pos, {0.9f, -0.3f}, 30.0f, false, neutral, ctx);
        CHECK(w.offset.x == 0.0f && w.offset.y == 0.0f);
        CHECK(w.scaleRadial == 1.0f && w.scaleTangential == 1.0f && w.weightMultiplier == 1.0f);
    }
}

// R13. Determinism: identical inputs produce bit-identical outputs across repeated calls.
void testDeterminism() {
    RenderContext ctx;
    ctx.width = 96;
    ctx.height = 64;
    IrisParams p;
    aliris::applyLensPreset(LensPreset::Petzval85, p);
    p.lensDistortion = -0.3f;
    p.lateralCA = 8.0f;

    FloatImage src = aliris_test::makePointLightGrid(96, 64, 16);
    const FloatImage out1 = aliris::applyLensWarpAndLateralCA(src, p, ctx);
    const FloatImage out2 = aliris::applyLensWarpAndLateralCA(src, p, ctx);
    CHECK(exactImageMatch(out1, out2));

    for (int i = 0; i < 8; ++i) {
        const Vec2 pos{7.3f * i, 5.1f * i};
        const Vec2 ap{0.3f * std::cos(static_cast<float>(i)), 0.3f * std::sin(static_cast<float>(i))};
        const AberrationWarp a = aliris::computeAberrationWarp(pos, ap, 18.0f, false, p, ctx);
        const AberrationWarp b = aliris::computeAberrationWarp(pos, ap, 18.0f, false, p, ctx);
        CHECK(a.offset.x == b.offset.x && a.offset.y == b.offset.y);
        CHECK(a.scaleRadial == b.scaleRadial && a.scaleTangential == b.scaleTangential);
        CHECK(a.weightMultiplier == b.weightMultiplier);
    }
}

// R14. Regression (ASan heap-buffer-overflow): applyLensWarpAndLateralCA only checked
//      src.empty(), so a malformed FloatImage (0 < pixels.size() < width * height) read
//      out of bounds in sampleBilinear on the warp path and was returned as-is on the
//      neutral fast path. Both paths must now reject malformed buffers with an empty image.
void testMalformedBufferRejected() {
    RenderContext ctx;
    ctx.width = 16;
    ctx.height = 16;

    FloatImage truncated;
    truncated.width = 16;
    truncated.height = 16;
    truncated.pixels.resize(1, PixelF{0.5f, 0.5f, 0.5f, 1.0f});
    CHECK(!truncated.empty());  // passes the old empty() guard

    FloatImage emptyPixels;
    emptyPixels.width = 8;
    emptyPixels.height = 8;

    FloatImage negativeDims;
    negativeDims.width = -4;
    negativeDims.height = 8;
    negativeDims.pixels.resize(4, PixelF{0.5f, 0.5f, 0.5f, 1.0f});

    const FloatImage* badInputs[] = {&truncated, &emptyPixels, &negativeDims};
    for (const FloatImage* bad : badInputs) {
        // Warp path (previously OOB read).
        IrisParams pWarp = makeNeutralParams();
        pWarp.lensDistortion = -0.4f;
        pWarp.lateralCA = 15.0f;
        CHECK(aliris::applyLensWarpAndLateralCA(*bad, pWarp, ctx).empty());

        // Distortion-only and lateral-CA-only paths.
        IrisParams pDist = makeNeutralParams();
        pDist.lensDistortion = 0.5f;
        CHECK(aliris::applyLensWarpAndLateralCA(*bad, pDist, ctx).empty());
        IrisParams pCA = makeNeutralParams();
        pCA.lateralCA = 20.0f;
        CHECK(aliris::applyLensWarpAndLateralCA(*bad, pCA, ctx).empty());

        // Neutral fast path (previously returned the malformed buffer).
        const IrisParams pNeutral = makeNeutralParams();
        CHECK(aliris::applyLensWarpAndLateralCA(*bad, pNeutral, ctx).empty());
    }

    // Oversized backing store (pixels.size() > w * h) is still usable and exact.
    FloatImage oversized(4, 3, PixelF{0.2f, 0.4f, 0.6f, 1.0f});
    oversized.pixels.push_back(PixelF{9.0f, 9.0f, 9.0f, 1.0f});
    IrisParams pWarp = makeNeutralParams();
    pWarp.lensDistortion = -0.5f;
    pWarp.lateralCA = 20.0f;
    const FloatImage out = aliris::applyLensWarpAndLateralCA(oversized, pWarp, ctx);
    CHECK(out.width == 4 && out.height == 3);
    CHECK(out.pixels.size() == 12);
    CHECK(aliris_test::allFinite(out));
}

}  // namespace

void testWarpThreadPoolBitIdentityAndSignCA() {
    // Sign-sensitive bokeh CA: zero CA exact identity, front/back signs swap red/blue ordering.
    {
        IrisParams p;
        p.bokehCA = 0.0f;
        const Color3 n = aliris::computeBokehCAScales(12.0f, p);
        CHECK(n.r == 1.0f && n.g == 1.0f && n.b == 1.0f);
        p.bokehCA = 0.6f;
        const Color3 bg = aliris::computeBokehCAScales(12.0f, p);
        const Color3 fg = aliris::computeBokehCAScales(-12.0f, p);
        CHECK(bg.r < bg.b && fg.r > fg.b);
        CHECK(bg.r < fg.r && bg.b > fg.b);
    }

    aliris::detail::setExecutorTestMaxHelpers(-1);
    const int dims[][2] = {{1, 1}, {1, 19}, {23, 1}, {7, 5}, {641, 359}};
    for (const auto& d : dims) {
        FloatImage src(d[0], d[1]);
        for (int y = 0; y < d[1]; ++y) {
            for (int x = 0; x < d[0]; ++x) {
                src.at(x, y) = {0.1f * (x + 1), 0.05f * (y + 1), 0.3f, 0.8f};
            }
        }
        IrisParams p;
        p.lensDistortion = 0.22f;
        p.lateralCA = 2.4f;
        p.opticCenterX = 0.37f;
        p.opticCenterY = 0.62f;

        aliris::detail::setThreadCountOverride(1);
        aliris::detail::setExecutorTestMaxHelpers(-1);
        const FloatImage ref = aliris::applyLensWarpAndLateralCA(src, p, RenderContext{});
        for (int th : {4, 8, 0}) {
            aliris::detail::setThreadCountOverride(th);
            const FloatImage out = aliris::applyLensWarpAndLateralCA(src, p, RenderContext{});
            CHECK(out.pixels.size() == ref.pixels.size() &&
                  std::memcmp(out.pixels.data(), ref.pixels.data(),
                              ref.pixels.size() * sizeof(PixelF)) == 0);
        }
        aliris::detail::setThreadCountOverride(0);
        aliris::detail::setExecutorTestMaxHelpers(0);
        const FloatImage inl = aliris::applyLensWarpAndLateralCA(src, p, RenderContext{});
        CHECK(std::memcmp(inl.pixels.data(), ref.pixels.data(),
                          ref.pixels.size() * sizeof(PixelF)) == 0);
        aliris::detail::setExecutorTestMaxHelpers(-1);
    }
}

int main() {
    testWarpThreadPoolBitIdentityAndSignCA();
    testIdentityAndEdgeCases();
    testSwirl();
    testComa();
    testAstigmatism();
    testCatEyeVignetting();
    testBokehCAScales();
    testLensWarpAndLateralCA();
    testCombinedPetzvalPresetFinite();

    // Squad 4 audit regressions & boundary sweeps.
    testNonFiniteInputsStayFinite();
    testAstigmatismSignSymmetry();
    testAreaPreservationAtExtremes();
    testOffFrameOpticCenter();
    testSwirlSingularitySmoothAtCenter();
    testNoShearOnNonSquareAspect();
    testComaMirrorSymmetry();
    testCatEyeCustomCenterAndAnamorphic();
    testLateralCAExactShiftAndChannels();
    testDistortionMonotonicNoFold();
    testTinyImagesAndDegenerateContexts();
    testBoundarySweepFiniteAndNeutralIdentity();
    testDeterminism();
    testMalformedBufferRejected();
    return TEST_SUMMARY("test_aberrations");
}
