// CineIris for After Effects — Focus Breathing (Seat 4)
//
// Real cine lenses shift focal length slightly as the focus group travels:
// racking focus toward the near limit narrows the field of view (the image
// zooms in), and returning to the far limit restores the original framing.
//
// Focus pull is measured in diopter (1 / distance) space in LinearMeters mode,
// matching how a mechanical focus cam drives a lens group, and in normalized
// rack-focus space (0 = near, 1 = far) for the other depth modes. A smoothstep
// ease gives the throw a natural cam ramp at both ends while keeping far focus
// (pull = 0) and near focus (pull = 1) exact.

#include "core/breathing.h"

#include "core/render_pipeline.h"

#include <algorithm>
#include <cmath>

namespace aliris {
namespace {

// Matches iris_param_spec.h focusNearM lower bound (0.01 m) and depth_focus.cpp so macro
// focus pulls down to 1 cm interpolate instead of flooring at 5 cm.
constexpr float kMinNearM = 0.01f;
constexpr float kMinFocusSpanM = 0.1f;
constexpr float kFovGain = 0.25f;        // amount=0.35, X=1 -> 8.75% zoom-in at near limit
constexpr float kMinScale = 0.5f;
constexpr float kMaxScale = 2.5f;
constexpr float kAsymShiftGain = 0.05f;  // subtle framing drift for anisotropic breathing
constexpr float kMaxShift = 0.25f;       // normalized frame shift clamp
constexpr float kIdentityEps = 1e-5f;

// Off-frame optical centers are allowed (matching depth_focus.cpp / aberrations.cpp) but
// bounded so extreme floats cannot destroy precision in cx + (x - cx) / scale.
constexpr float kMinOpticCenter = -2.0f;
constexpr float kMaxOpticCenter = 3.0f;

// Generous finite bound on raw breathing knobs: keeps every intermediate product far
// from float overflow (so Inf * 0.0f can never turn a zero lever arm into NaN) while
// still driving the scale clamp to its rails for any out-of-range host value.
constexpr float kMaxKnob = 1.0e3f;

float finiteOr(float value, float fallback) {
    return std::isfinite(value) ? value : fallback;
}

float clampOr(float value, float lo, float hi, float fallback) {
    return std::isfinite(value) ? std::clamp(value, lo, hi) : fallback;
}

// Classic smoothstep on [0, 1]; exact at both endpoints (0 -> 0, 1 -> 1).
float smoothstep01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

}  // namespace

BreathingTransform computeBreathingTransform(const IrisParams& params) {
    BreathingTransform tr;  // identity: scaleX=1, scaleY=1, shiftX=0, shiftY=0, pull=0
    if (!params.breathingEnabled) {
        return tr;
    }

    // 1. Perceptual focus pull in [0, 1]: 0 = far (no breathing), 1 = near (max).
    float t = 0.0f;
    if (params.depthMode == DepthMode::LinearMeters) {
        const float nearM = std::max(kMinNearM, finiteOr(params.focusNearM, 0.85f));
        const float farM = std::max(nearM + kMinFocusSpanM, finiteOr(params.focusFarM, 8.0f));
        const float d = std::clamp(finiteOr(params.focusDistanceM, farM), nearM, farM);
        // Inverse-distance (diopter) interpolation, evaluated in double so large
        // near/far distances do not lose precision to reciprocal cancellation.
        const double invD = 1.0 / static_cast<double>(d);
        const double invNear = 1.0 / static_cast<double>(nearM);
        const double invFar = 1.0 / static_cast<double>(farM);
        const double denom = invNear - invFar;  // > 0 because farM >= nearM + 0.1
        if (denom > 0.0) {
            t = std::clamp(static_cast<float>((invD - invFar) / denom), 0.0f, 1.0f);
        }
    } else {
        // PositiveZ / NegativeZ / Normalized: rackFocus 0 = near, 1 = far.
        const float rack = std::clamp(finiteOr(params.rackFocus, 1.0f), 0.0f, 1.0f);
        t = 1.0f - rack;
    }

    // 2. Mechanical cam ease (exact 0 at far focus, exact 1 at near focus).
    t = smoothstep01(t);
    tr.normalizedFocusPull = t;

    // 3. Anisotropic FOV scale (> 1 narrows FOV / zooms in, < 1 widens).
    const float amount = clampOr(params.breathingAmount, -kMaxKnob, kMaxKnob, 0.0f);
    const float bx = clampOr(params.breathingX, -kMaxKnob, kMaxKnob, 0.0f);
    const float by = clampOr(params.breathingY, -kMaxKnob, kMaxKnob, 0.0f);
    const float breath = amount * t;

    tr.scaleX = std::clamp(1.0f + breath * bx * kFovGain, kMinScale, kMaxScale);
    tr.scaleY = std::clamp(1.0f + breath * by * kFovGain, kMinScale, kMaxScale);

    // 4. Subtle asymmetric framing drift: active only when X and Y breathe
    //    differently, levered by the optical axis offset from frame center and
    //    weighted by each axis's own gain so a non-breathing axis never drifts.
    //    Positive shiftX/shiftY moves the sampled source window right/down.
    //    offX/offY use the same [-2, 3] clamped center as applyFocusBreathing so the
    //    lever arm always matches the actual zoom pivot.
    const float offX = clampOr(params.opticCenterX, kMinOpticCenter, kMaxOpticCenter, 0.5f) - 0.5f;
    const float offY = clampOr(params.opticCenterY, kMinOpticCenter, kMaxOpticCenter, 0.5f) - 0.5f;
    const float imbalance = bx - by;
    tr.shiftX = std::clamp(kAsymShiftGain * breath * imbalance * bx * offX, -kMaxShift, kMaxShift);
    tr.shiftY = std::clamp(kAsymShiftGain * breath * (-imbalance) * by * offY, -kMaxShift, kMaxShift);

    return tr;
}

FloatImage applyFocusBreathing(const FloatImage& src,
                               const IrisParams& params,
                               const RenderContext& /*ctx*/) {
    if (!detail::imageBufferValid(src)) return {};
    if (!params.breathingEnabled) {
        return src;
    }

    const BreathingTransform tr = computeBreathingTransform(params);
    // Identity fast path: returns src untouched so far focus recovers exact framing.
    if (std::fabs(tr.scaleX - 1.0f) < kIdentityEps &&
        std::fabs(tr.scaleY - 1.0f) < kIdentityEps &&
        std::fabs(tr.shiftX) < kIdentityEps &&
        std::fabs(tr.shiftY) < kIdentityEps) {
        return src;
    }

    const int w = src.width;
    const int h = src.height;
    // Map normalized opticCenter [0, 1] onto the exact sampleBilinear grid [0, dim - 1] so
    // 0.5 is the true geometric center for even and odd sizes alike (no half-pixel drift
    // or 1 px left/right / top/bottom asymmetry when zooming) and 1xN images stay exact.
    // Off-frame centers are supported within [-2, 3] (matching depth_focus / aberrations)
    // so extreme floats cannot destroy precision in cx + (x - cx) / scale.
    const float extentX = static_cast<float>(std::max(0, w - 1));
    const float extentY = static_cast<float>(std::max(0, h - 1));
    const float cx = clampOr(params.opticCenterX, kMinOpticCenter, kMaxOpticCenter, 0.5f) * extentX;
    const float cy = clampOr(params.opticCenterY, kMinOpticCenter, kMaxOpticCenter, 0.5f) * extentY;
    const float invScaleX = 1.0f / tr.scaleX;
    const float invScaleY = 1.0f / tr.scaleY;
    const float shiftPxX = tr.shiftX * extentX;
    const float shiftPxY = tr.shiftY * extentY;

    // Inverse-map each destination pixel back into src around the optical center.
    // sampleBilinearPremul clamps to [0, w-1] x [0, h-1], so a narrowed FOV never
    // exposes black borders. Each scanline writes only its own row of `out` and reads
    // only `src`, so chunk parallelism is race-free and bit-exact across thread counts.
    FloatImage out(w, h);
    detail::parallelForChunks(h, detail::resolveThreadCount(h), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float srcY = cy + (static_cast<float>(y) - cy) * invScaleY + shiftPxY;
            for (int x = 0; x < w; ++x) {
                const float srcX = cx + (static_cast<float>(x) - cx) * invScaleX + shiftPxX;
                out.at(x, y) = detail::sampleBilinearPremul(src, srcX, srcY);
            }
        }
    });
    return out;
}

}  // namespace aliris
