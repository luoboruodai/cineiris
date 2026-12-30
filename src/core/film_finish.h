#pragma once
// KinoLens v2 — Squad D: Film & framing finish (halation, black point, highlight
// rolloff, deterministic film grain, anamorphic letterbox bars).
// Private module header; public frozen signature also lives in module_interfaces.h.

#include "core/module_interfaces.h"

namespace aliris {

void applyFilmFinish(FloatImage& image, const IrisParams& params, const RenderContext& ctx);

}  // namespace aliris
