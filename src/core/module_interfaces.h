#pragma once
// KinoLens for After Effects — Frozen Module Interfaces (Master-owned contract)
// Legacy seat numbers identify v1 modules. See work/v2_architecture.md for v2 ownership.

#include "core/iris_types.h"
#include "core/iris_param_spec.h"

namespace aliris {

// ============================================================================
// SEAT 1: depth-focus  ->  src/core/depth_focus.h / src/core/depth_focus.cpp
// ============================================================================
struct DepthFocusOutput {
    ScalarField normalizedDepth;  // 0..1 processed depth (0 = near, 1 = far)
    ScalarField cocSigned;        // Signed CoC in pixels: <0 = foreground, 0 = sharp, >0 = background
    ScalarField cocAbs;           // Absolute CoC radius in pixels (>= 0)
    ScalarField fgSpreadWeight;   // 0..1 foreground protection/dilation weight
};

// Extract normalized depth (0..1) from input + optional external depth layer according to params.
ScalarField extractNormalizedDepth(const FloatImage& input,
                                   const FloatImage* externalDepth,
                                   const IrisParams& params);

// Compute signed/absolute Circle of Confusion (CoC) and foreground spread weights.
DepthFocusOutput computeDepthAndCoC(const FloatImage& input,
                                    const FloatImage* externalDepth,
                                    const IrisParams& params,
                                    const RenderContext& ctx);

// ============================================================================
// SEAT 2: aperture-iris  ->  src/core/aperture_iris.h / src/core/aperture_iris.cpp
// ============================================================================
struct ApertureSampleSet {
    int count = 0;
    std::vector<Vec2> offsets;    // Normalized aperture coordinates in [-1, 1] x [-1, 1]
    std::vector<float> weights;   // Normalized base transmission weights (sum ~= 1.0)
};

// Evaluate whether normalized aperture coordinate (u, v) in [-1, 1]^2 is inside the shaped iris.
// isForeground=true flips non-symmetric shapes (heart/flower/custom map) by 180 degrees.
// Returns transmission in [0, 1] accounting for blade softness & opening.
float evaluateApertureTransmission(float u, float v,
                                   const IrisParams& params,
                                   const FloatImage* customMap,
                                   bool isForeground);

// Generate deterministic low-discrepancy aperture sample points (Vogel / golden-angle disk)
// shaped by blades, roundness, opening, rotation, anamorphic ratio, custom shape/map.
ApertureSampleSet generateApertureSamples(int sampleCount,
                                          const IrisParams& params,
                                          const FloatImage* customMap,
                                          bool isForeground);

// Rasterize a preview thumbnail of the current aperture shape into a FloatImage (for DisplayMode::Aperture).
FloatImage renderAperturePreview(int width, int height,
                                 const IrisParams& params,
                                 const FloatImage* customMap);

// ============================================================================
// SEAT 3: aberrations  ->  src/core/aberrations.h / src/core/aberrations.cpp
// ============================================================================
struct AberrationWarp {
    Vec2 offset{0.0f, 0.0f};        // Pixel-space displacement of this bokeh tap
    float scaleRadial = 1.0f;       // Radial stretch factor (astigmatism/cat-eye/deakinizer)
    float scaleTangential = 1.0f;   // Tangential stretch factor (swirl/astigmatism)
    float weightMultiplier = 1.0f;  // Transmission attenuation (cat-eye vignetting / coma falloff)
};

// Compute per-pixel, per-aperture-tap optical aberration transform.
// pixelPos: destination pixel coordinates (px). apertureUV: normalized aperture sample in [-1, 1]^2.
// cocRadiusPx: local CoC radius in pixels. isForeground: signed CoC < 0.
AberrationWarp computeAberrationWarp(Vec2 pixelPos,
                                     Vec2 apertureUV,
                                     float cocRadiusPx,
                                     bool isForeground,
                                     const IrisParams& params,
                                     const RenderContext& ctx);

// Compute per-channel CoC scale multipliers for longitudinal bokeh chromatic aberration.
// Returns {rScale, gScale, bScale} around 1.0 (e.g. front bokeh magenta/green, back bokeh reversed).
Color3 computeBokehCAScales(float signedCoC, const IrisParams& params);

// Apply full-frame lateral chromatic aberration and barrel/pincushion distortion.
FloatImage applyLensWarpAndLateralCA(const FloatImage& src,
                                     const IrisParams& params,
                                     const RenderContext& ctx);

// ============================================================================
// SEAT 4: breathing  ->  src/core/breathing.h / src/core/breathing.cpp
// ============================================================================
struct BreathingTransform {
    float scaleX = 1.0f;   // >1 = FOV narrows (zoom in), <1 = FOV widens
    float scaleY = 1.0f;
    float shiftX = 0.0f;   // Normalized frame shift
    float shiftY = 0.0f;
    float normalizedFocusPull = 0.0f;  // 0 = far (no breathing), 1 = near (max breathing)
};

// Compute optical focus breathing scale/offset from current focus distance & rack focus.
BreathingTransform computeBreathingTransform(const IrisParams& params);

// Apply focus breathing zoom/shift to an image (identity when breathingEnabled == false).
FloatImage applyFocusBreathing(const FloatImage& src,
                               const IrisParams& params,
                               const RenderContext& ctx);

// ============================================================================
// SEAT 5: bokeh-finish  ->  src/core/bokeh_finish.h / src/core/bokeh_finish.cpp
// ============================================================================
// Compute pupil energy multiplier at normalized radius r in [0, 1] and angle theta (rad).
// Incorporates rim highlight (soap bubble), impression (front/back inversion), onion rings.
float evaluatePupilEnergy(float r, float theta,
                          bool isForeground,
                          const IrisParams& params);

// Compute highlight boost multiplier for a source pixel before bokeh splat/gather.
float computeHighlightBoost(const PixelF& px, const IrisParams& params);

// Apply post-DoF finishing: Deakinizer peripheral smear, internal reflection arcs,
// creative ring glow, and highlight bloom diffusion (threshold + warmth).
FloatImage applyBokehFinish(const FloatImage& dofImage,
                            const ScalarField& cocAbs,
                            const IrisParams& params,
                            const RenderContext& ctx);

// Uniform positive depth and CoC, opaque finite nonnegative input, neutral field warp
// and zero bokeh CA. Caller supplies normalized taps including the chief ray and a
// distinct, pre-sized output. This stage includes highlight gain, before any finish.
void gatherUniformOpaque(const FloatImage& input,
                         FloatImage& output,
                         const std::vector<PupilTap>& taps,
                         float radiusPx,
                         const IrisParams& params,
                         int numThreads);

// Beauty only, after applyBokehFinish and before Mix. Each stage preserves alpha,
// reads neighborhoods from immutable data, and leaves the image untouched when off.
void applyLensOptics(FloatImage& image, const IrisParams& params, const RenderContext& ctx);
void applyFilmFinish(FloatImage& image, const IrisParams& params, const RenderContext& ctx);

// ============================================================================
// SEAT 6: render-pipeline  ->  src/core/render_pipeline.h / src/core/render_pipeline.cpp
// ============================================================================
struct RenderStats {
    int samplesUsed = 0;  // Aperture samples, excluding the chief ray
    double elapsedMs = 0.0;
    double depthMs = 0.0;    // Depth, CoC, classification and foreground dilation
    double pupilMs = 0.0;    // Sample generation and energy normalization
    double gatherMs = 0.0;
    double finishMs = 0.0;   // Warp, breathing, bokeh finish, optics and film
    bool usedUniformGather = false;
};

// Full optical lens DoF render pipeline:
// 1. Extract depth & CoC (seat 1)
// 2. Generate aperture samples (seat 2)
// 3. Depth-aware layered gather/scatter DoF with aberration warps (seat 3) & pupil energy (seat 5)
// 4. Apply lens warp / lateral CA (seat 3) & focus breathing (seat 4)
// 5. Apply bokeh finish / bloom / arcs / ring glow (seat 5)
// 6. Apply lens optics, then film finish, then Mix % (diagnostic views bypass Beauty)
FloatImage renderIrisFrame(const FloatImage& input,
                           const ExternalInputs& external,
                           const IrisParams& params,
                           const RenderContext& ctx,
                           RenderStats* outStats = nullptr);

}  // namespace aliris
