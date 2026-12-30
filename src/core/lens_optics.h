#pragma once
// KinoLens v2 — Seat C: Cinema lens optics (vignetting, anamorphic streak, ghosts, veil).
// Private module header; public frozen signature also lives in module_interfaces.h.

#include "core/module_interfaces.h"

namespace aliris {

void applyLensOptics(FloatImage& image, const IrisParams& params, const RenderContext& ctx);

}  // namespace aliris
