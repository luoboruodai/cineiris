// CineIris for After Effects — Seat 3: Per-Pixel Optical Aberrations & Geometric Warp
// Pure C++17, thread-safe (no shared mutable state), zero AE SDK dependency.

#include "core/aberrations.h"

#include "core/render_pipeline.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace aliris {
namespace {

// Normalized optical center is allowed outside the frame (tilted/shifted or cropped
// lenses) and clamped to the same [-2, 3] range used by depth_focus.cpp so radial
// depth, aberrations, distortion and focus breathing agree on an off-frame axis while
// staying far away from float overflow.
constexpr float kMinOpticCenter = -2.0f;
constexpr float kMaxOpticCenter = 3.0f;

// Pixel positions farther than this from the origin are clamped before hypot() so
// extreme float inputs cannot overflow dist to +Inf.
constexpr float kMaxPixelCoord = 1.0e6f;

// Real aperture taps live in [-1, 1]^2 (unit-square corners reach sqrt(2)); bounding
// |uv| <= 2 leaves every pipeline tap untouched while keeping direct calls finite.
constexpr float kMaxApertureRadius = 2.0f;

// Combined swirl x astigmatism area-preserving tangential stretch clamp. Its reciprocal
// (>= 1/3.5) times coma's max radial gain (1.3) and cat-eye's min gain (0.65) stays
// strictly inside the final [0.1, 5.0] output clamp, so area preservation sR*sT == 1
// never breaks at extreme settings.
constexpr float kMinAreaStretch = 0.25f;
constexpr float kMaxAreaStretch = 3.5f;

inline float clampFinite(float v, float lo, float hi, float fallback = 0.0f) {
    if (!std::isfinite(v)) return fallback;
    return std::clamp(v, lo, hi);
}

inline float finiteOr(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

// Structural validity check beyond FloatImage::empty(): guards against malformed
// buffers whose pixel vector is shorter than width * height (prevents OOB reads in
// sampleBilinear and prevents returning malformed buffers from the neutral fast path).
inline bool isImageUsable(const FloatImage& img) {
    if (img.width <= 0 || img.height <= 0) return false;
    const std::size_t need =
        static_cast<std::size_t>(img.width) * static_cast<std::size_t>(img.height);
    return img.pixels.size() >= need;
}

// Pixel-center geometry shared by per-tap aberrations and full-frame warp.
// Normalized opticCenter in [0, 1] maps onto the exact sampleBilinear grid [0, dim - 1],
// so 0.5 is the true geometric center for both even and odd dimensions (no 1 px
// left/right or top/bottom asymmetry) and 1xN / 1x1 images degrade to identity.
struct FieldGeometry {
    float cx = 0.0f;
    float cy = 0.0f;
    float maxCornerDist = 1.0e-5f;
    float invMaxCornerDist = 1.0e5f;
    float invMaxCornerDist2 = 1.0e10f;
};

FieldGeometry computeFieldGeometry(int width, int height, const IrisParams& params) {
    const float extentX = static_cast<float>(std::max(0, width - 1));
    const float extentY = static_cast<float>(std::max(0, height - 1));

    FieldGeometry g;
    g.cx = clampFinite(params.opticCenterX, kMinOpticCenter, kMaxOpticCenter, 0.5f) * extentX;
    g.cy = clampFinite(params.opticCenterY, kMinOpticCenter, kMaxOpticCenter, 0.5f) * extentY;

    const float maxDx = std::max(std::fabs(g.cx), std::fabs(extentX - g.cx));
    const float maxDy = std::max(std::fabs(g.cy), std::fabs(extentY - g.cy));
    g.maxCornerDist = std::max(1.0e-5f, std::hypot(maxDx, maxDy));
    g.invMaxCornerDist = 1.0f / g.maxCornerDist;
    g.invMaxCornerDist2 = g.invMaxCornerDist * g.invMaxCornerDist;
    return g;
}

}  // namespace

AberrationWarp computeAberrationWarp(Vec2 pixelPos,
                                     Vec2 apertureUV,
                                     float cocRadiusPx,
                                     bool /*isForeground*/,
                                     const IrisParams& params,
                                     const RenderContext& ctx) {
    AberrationWarp warp;  // identity: offset={0,0}, scaleRadial=1, scaleTangential=1, weightMultiplier=1

    const float coc = std::abs(cocRadiusPx);
    if (ctx.width <= 0 || ctx.height <= 0 || !std::isfinite(coc) || coc <= 1e-6f) {
        return warp;
    }

    const FieldGeometry geom = computeFieldGeometry(ctx.width, ctx.height, params);

    // Sanitize inputs: non-finite pixel positions collapse onto the optical axis
    // (smooth identity), non-finite pupil taps collapse onto the chief ray.
    const float px = clampFinite(pixelPos.x, -kMaxPixelCoord, kMaxPixelCoord, geom.cx);
    const float py = clampFinite(pixelPos.y, -kMaxPixelCoord, kMaxPixelCoord, geom.cy);
    float apU = finiteOr(apertureUV.x, 0.0f);
    float apV = finiteOr(apertureUV.y, 0.0f);
    const float apRawRadius = std::hypot(apU, apV);
    if (apRawRadius > kMaxApertureRadius) {
        const float s = kMaxApertureRadius / apRawRadius;
        apU *= s;
        apV *= s;
    }

    // Off-axis field radius in true Euclidean pixel distance, normalized by the
    // farthest frame corner so rNorm == 1 at the most distant corner on any aspect ratio.
    const float dx = px - geom.cx;
    const float dy = py - geom.cy;
    const float dist = std::hypot(dx, dy);
    const float rNorm = std::clamp(dist * geom.invMaxCornerDist, 0.0f, 1.0f);
    const float rNorm2 = rNorm * rNorm;

    // Orthonormal radial / tangential basis in pixel space. Because both vectors are
    // unit length and perpendicular on every aspect ratio, the stretch tensor
    // M = sR*(r r^T) + sT*(t t^T) is symmetric (pure anisotropic stretch, zero shear).
    // Every term below that uses the basis is weighted by rNorm or rNorm^2, so the
    // r -> 0 fallback direction cannot introduce a discontinuity seam.
    Vec2 radialDir{1.0f, 0.0f};
    if (dist > 1.0e-5f) {
        radialDir = {dx / dist, dy / dist};
    }
    const Vec2 tangentDir{-radialDir.y, radialDir.x};

    const float apRadius = std::min(1.0f, std::hypot(apU, apV));
    const float apR = apU * radialDir.x + apV * radialDir.y;
    const float apT = apU * tangentDir.x + apV * tangentDir.y;

    Vec2 offset{0.0f, 0.0f};
    float areaStretch = 1.0f;  // area-preserving tangential stretch (radial gets 1/areaStretch)
    float radialGain = 1.0f;   // non-area-preserving radial factor (coma, cat-eye)
    float weightMultiplier = 1.0f;

    // ------------------------------------------------------------------------
    // 1. Swirl (Petzval field curvature): tangential bokeh elongation + slight twist
    // ------------------------------------------------------------------------
    const float swirl = clampFinite(params.swirl, -2.0f, 2.0f);
    if (std::abs(swirl) > 1e-6f && rNorm2 > 0.0f) {
        const float swirlField = swirl * rNorm2;
        const float swirlStretch = 1.0f + 0.70f * std::abs(swirlField);
        areaStretch *= swirlStretch;

        // Petzval swirl also pulls peripheral bokeh slightly along the tangent
        // (marginal rays displaced more than chief ray), creating the helical vortex.
        const float twistGain = 0.55f + 0.45f * apRadius;
        const float swirlShift = 0.45f * swirlField * coc * twistGain;
        offset.x += tangentDir.x * swirlShift;
        offset.y += tangentDir.y * swirlShift;
    }

    // ------------------------------------------------------------------------
    // 2. Coma: asymmetric radial/tangential flare + one-sided pupil brightness
    // ------------------------------------------------------------------------
    const float coma = clampFinite(params.coma, -50.0f, 50.0f) * 0.02f;
    if (std::abs(coma) > 1e-6f && rNorm > 0.0f) {
        // Marginal rays flare outward (sign flips tail direction); chief ray barely moves.
        const float pupilFlare = 0.35f + 0.65f * apRadius * apRadius;
        const float comaRadialShift = 0.55f * coma * rNorm * coc * pupilFlare;
        // Tangential fan proportional to the tap's tangential pupil coordinate -> comet tail.
        const float comaTangentFan = 0.18f * coma * rNorm * coc * apRadius * apT;

        offset.x += radialDir.x * comaRadialShift + tangentDir.x * comaTangentFan;
        offset.y += radialDir.y * comaRadialShift + tangentDir.y * comaTangentFan;

        // Radial stretch of the coma blur; conserve energy by scaling tap weight inversely.
        const float comaStretch = 1.0f + 0.30f * std::abs(coma) * rNorm;
        radialGain *= comaStretch;

        // Outer pupil brighter for +coma, inner pupil brighter for -coma (odd in both
        // coma and apR, so +coma/-coma are exact pupil-mirror images).
        const float comaWeight = std::max(0.05f, 1.0f + 0.60f * coma * rNorm * apR);
        weightMultiplier *= comaWeight / comaStretch;
    }

    // ------------------------------------------------------------------------
    // 3. Astigmatism: sagittal (radial) vs tangential (meridional) focus split
    // ------------------------------------------------------------------------
    const float astig = clampFinite(params.astigmatism, -50.0f, 50.0f) * 0.02f;
    if (std::abs(astig) > 1e-6f && rNorm2 > 0.0f) {
        // Exponential stretch: stretch(-a) == 1 / stretch(+a), so flipping the sign
        // rotates the exact same bokeh ellipse by 90 deg (a linear 1 + k*a would clip
        // negative values at 0.25 and make -astigmatism ~5x more extreme than +).
        const float astigStretch = std::exp(0.85f * astig * rNorm2);
        areaStretch *= astigStretch;
    }

    areaStretch = std::clamp(areaStretch, kMinAreaStretch, kMaxAreaStretch);
    const float scaleTangential = areaStretch;
    float scaleRadial = radialGain / areaStretch;

    // ------------------------------------------------------------------------
    // 4. Cat-Eye Vignetting: mechanical barrel clipping of oblique peripheral rays
    // ------------------------------------------------------------------------
    const float catEye = clampFinite(params.catEyeVignette, 0.0f, 1.0f);
    if (catEye > 1e-6f && rNorm2 > 0.0f) {
        const float vignette = catEye * rNorm2;

        // Oblique pupil clipping pulls the bokeh centroid inward toward the optical axis
        // and narrows the disc radially (lemon / cat-eye shape).
        const float inwardShift = 0.30f * vignette * coc;
        offset.x -= radialDir.x * inwardShift;
        offset.y -= radialDir.y * inwardShift;
        scaleRadial *= (1.0f - 0.35f * vignette);

        // Smooth barrel occlusion on the outer half of the pupil (apR > -0.2),
        // reaching ~95% transmission loss at the outer rim of the farthest corner.
        const float outerT = std::clamp((apR + 0.20f) / 1.20f, 0.0f, 1.0f);
        const float smoothOuter = outerT * outerT * (3.0f - 2.0f * outerT);
        const float catEyeTransmission = 1.0f - 0.95f * vignette * smoothOuter;
        weightMultiplier *= catEyeTransmission;
    }

    warp.offset = {finiteOr(offset.x, 0.0f), finiteOr(offset.y, 0.0f)};
    warp.scaleRadial = std::clamp(finiteOr(scaleRadial, 1.0f), 0.1f, 5.0f);
    warp.scaleTangential = std::clamp(finiteOr(scaleTangential, 1.0f), 0.1f, 5.0f);
    warp.weightMultiplier = std::max(0.0f, finiteOr(weightMultiplier, 1.0f));
    return warp;
}

Color3 computeBokehCAScales(float signedCoC, const IrisParams& params) {
    const float ca = clampFinite(params.bokehCA, -2.0f, 2.0f);
    if (std::abs(ca) <= 1e-6f || !std::isfinite(signedCoC) || std::abs(signedCoC) <= 1e-6f) {
        return {1.0f, 1.0f, 1.0f};
    }

    // Longitudinal (axial) chromatic aberration / spherochromatism:
    //  - Foreground (signedCoC < 0, ca > 0): s < 0 -> R & B scale > G (magenta/red fringe).
    //  - Background (signedCoC > 0, ca > 0): s > 0 -> G & B scale > R (green/cyan fringe).
    // R/B scale ratio is > 1 on one side of focus and < 1 on the other.
    const float dir = (signedCoC > 0.0f) ? 1.0f : -1.0f;
    const float s = 0.12f * ca * dir;

    // Normalize so the mean RGB scale stays 1.0 (preserves overall bokeh radius).
    const float meanScale = 1.0f + (0.35f / 3.0f) * s;
    const float invMean = 1.0f / meanScale;
    const float rScale = std::max(0.25f, (1.0f - s) * invMean);
    const float gScale = std::max(0.25f, (1.0f + s) * invMean);
    const float bScale = std::max(0.25f, (1.0f + 0.35f * s) * invMean);
    return {rScale, gScale, bScale};
}

FloatImage applyLensWarpAndLateralCA(const FloatImage& src,
                                     const IrisParams& params,
                                     const RenderContext& /*ctx*/) {
    if (!isImageUsable(src)) {
        return FloatImage();
    }

    // ctx is intentionally unused: geometry derives from the current buffer size and
    // params.lateralCA is already expressed in current-buffer pixels (ae_params.h
    // pre-scales it by downsample_x). Applying any resolution/downsample factor here
    // would double-scale the fringe.
    const float distortion = clampFinite(params.lensDistortion, -0.5f, 0.5f);
    const float lateralCA = clampFinite(params.lateralCA, 0.0f, 20.0f);
    if (std::abs(distortion) <= 1e-6f && lateralCA <= 1e-6f) {
        return src;
    }

    const int w = src.width;
    const int h = src.height;
    const FieldGeometry geom = computeFieldGeometry(w, h, params);
    const float cx = geom.cx;
    const float cy = geom.cy;
    const float invMaxRadius = geom.invMaxCornerDist;
    const float invMaxRadius2 = geom.invMaxCornerDist2;

    FloatImage dst(w, h);

    const int numThreads = detail::resolveThreadCount(h);
    detail::parallelForChunks(h, numThreads, [&](int y0, int y1) {
      for (int y = y0; y < y1; ++y) {
        const float dy = static_cast<float>(y) - cy;
        for (int x = 0; x < w; ++x) {
            const float dx = static_cast<float>(x) - cx;
            const float r = std::hypot(dx, dy);
            const float rNorm = std::min(1.0f, r * invMaxRadius);
            const float r2 = rNorm * rNorm;

            // Inverse radial distortion around optical center:
            //  - distortion < 0 (barrel): magnification drops at edges -> sample outward.
            //    Rational-saturating gain 1 + |d|*r^2/(1 + r^2) matches 1 + |d|*r^2 near
            //    the axis but caps corner overshoot at 1.25x max radius (was 1.5x, i.e.
            //    25% of frame width outside the buffer).
            //  - distortion > 0 (pincushion): magnification rises at edges -> sample inward.
            //    Reciprocal gain 1/(1 + d*r^2) keeps r_src = r/(1 + d*r^2) strictly
            //    monotonic for all d <= 0.5; the polynomial 1 - d*r^2 folded back inward
            //    (wrapped/echoed corners) for d > 1/3.
            // Both branches equal 1 at d == 0 and share slope -r^2 at d == 0 (C1 smooth).
            const float distScale = (distortion < 0.0f)
                                        ? (1.0f + (-distortion) * r2 / (1.0f + r2))
                                        : (1.0f / (1.0f + distortion * r2));
            const float gx = cx + dx * distScale;
            const float gy = cy + dy * distScale;

            // Lateral (transverse) CA: radial R/B shift proportional to r^2 in buffer pixels.
            // (dx/r) * (0.5*ca*r^2/maxR^2) == dx * (0.5*ca*r/maxR^2): algebraically identical
            // for r > 0 and exactly 0 at r == 0 with no 1/r singularity or branch seam.
            const float caRadialScale = 0.5f * lateralCA * r * invMaxRadius2;
            const float shiftX = dx * caRadialScale;
            const float shiftY = dy * caRadialScale;

            // sampleBilinear clamps to [0, w-1] x [0, h-1] (edge replication, never black
            // borders or wrap) and all coordinates above are finite by construction.
            const PixelF pG = src.sampleBilinear(gx, gy);
            const float rVal = src.sampleBilinear(gx - shiftX, gy - shiftY).r;
            const float bVal = src.sampleBilinear(gx + shiftX, gy + shiftY).b;
            dst.at(x, y) = {rVal, pG.g, bVal, pG.a};
        }
      }
    });

    return dst;
}

}  // namespace aliris
