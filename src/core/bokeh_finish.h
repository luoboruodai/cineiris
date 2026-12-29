#pragma once
// CineIris for After Effects — Seat 5: Bokeh Pupil Energy, Highlight Boost & Optical Finish
// Pure C++17, zero AE SDK dependency. Implements the frozen Seat 5 contract.

#include "core/module_interfaces.h"

namespace aliris {

// Compute pupil energy multiplier at normalized radius r in [0, 1] and angle theta (rad).
// Incorporates:
//  - Rim highlight (soap-bubble / donut ring near r = 1 - rimWidth * 0.5)
//  - Impression (front/back spherical-aberration inversion: creamy vs bright-rimmed)
//  - Onion rings (band-limited concentric aspherical ripple)
// Always returns a strictly positive, finite multiplier.
float evaluatePupilEnergy(float r, float theta,
                          bool isForeground,
                          const IrisParams& params);

// Compute highlight boost multiplier for a source pixel before bokeh splat/gather.
// Bright specular highlights above the ~0.5 luminance knee are boosted so point lights
// form crisp, energetic bokeh discs rather than dim gray blurs.
float computeHighlightBoost(const PixelF& px, const IrisParams& params);

// Apply post-DoF finishing:
//  - Deakinizer peripheral radial/tangential bokeh smear (CoC-weighted, outside ~0.28 radius)
//  - Internal reflection arcs on bright peripheral bokeh highlights (tinted by arcsColor)
//  - Chromatic / rainbow ring glow around high-CoC bright bokeh edges
//  - 3-octave downsampled Gaussian highlight bloom (threshold + cool/warm tint)
// Fast-path returns dofImage unchanged when all four finish knobs are zero.
// Always preserves original alpha and guarantees finite, non-negative RGB output.
FloatImage applyBokehFinish(const FloatImage& dofImage,
                            const ScalarField& cocAbs,
                            const IrisParams& params,
                            const RenderContext& ctx);

}  // namespace aliris
