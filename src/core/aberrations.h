#pragma once
// CineIris for After Effects — Seat 3: Optical Aberrations, Bokeh CA & Lens Warp
// Pure C++17, zero AE SDK dependency. Implements the frozen Seat 3 contract.

#include "core/module_interfaces.h"

namespace aliris {

// Compute per-pixel, per-aperture-tap optical aberration transform in pixel space.
// Models:
//  - Swirl (Petzval vortex): tangential elongation + radial compression (~ rNorm^2)
//    plus signed tangential twist (zero at optical center, opposite signs for +/- swirl).
//  - Coma: asymmetric off-axis comet-tail flare growing with rNorm; positive flares
//    outward (+radialDir), negative reverses inward (-radialDir), with pupil weight bias.
//  - Astigmatism: area-preserving sagittal/tangential split (~ rNorm^2); positive stretches
//    tangentially (scaleTangential > 1, scaleRadial < 1), negative flips to radial with the
//    exact reciprocal magnitude (sign flip rotates the same ellipse by 90 deg).
//  - Cat-Eye Vignetting: inward pupil shift, radial squeeze, and outer-pupil attenuation
//    toward frame edges/corners, turning circular bokeh into lemon/cat-eye shapes.
// Off-axis radius uses true pixel distance around (opticCenterX * (width - 1),
// opticCenterY * (height - 1)) (off-frame centers in [-2, 3] supported), normalized by the
// farthest frame corner; the orthonormal radial/tangential basis introduces no shear on
// non-square frames. Non-finite inputs degrade smoothly to finite values.
// Returns identity ({0,0}, 1, 1, 1) at the optical center or when CoC ~ 0.
AberrationWarp computeAberrationWarp(Vec2 pixelPos,
                                     Vec2 apertureUV,
                                     float cocRadiusPx,
                                     bool isForeground,
                                     const IrisParams& params,
                                     const RenderContext& ctx);

// Compute per-channel CoC scale multipliers for longitudinal bokeh chromatic aberration.
// Foreground (signedCoC < 0) is magenta/red-biased vs green; background (signedCoC > 0)
// is green/cyan-biased vs red/blue, reversing the R/B scale ratio across the focal plane.
// Returns {1, 1, 1} when bokehCA == 0 or signedCoC == 0.
Color3 computeBokehCAScales(float signedCoC, const IrisParams& params);

// Apply full-frame barrel (lensDistortion < 0) / pincushion (lensDistortion > 0)
// distortion around (opticCenterX * (w - 1), opticCenterY * (h - 1)) and radial transverse
// (lateral) RGB chromatic aberration toward frame edges (R outward, B inward; G and alpha
// untouched) using clamped bilinear sampling. params.lateralCA is already expressed in
// current-buffer pixels (host pre-scales it for downsampled renders) and is NOT scaled by
// resolution here. The radial distortion map is strictly monotonic across [-0.5, 0.5]
// (no corner fold/wrap). Fast-path returns a direct copy of src when both are zero.
FloatImage applyLensWarpAndLateralCA(const FloatImage& src,
                                     const IrisParams& params,
                                     const RenderContext& ctx);

}  // namespace aliris
