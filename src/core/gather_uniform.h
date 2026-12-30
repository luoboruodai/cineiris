#pragma once
// Private hooks for KinoLens v2 uniform opaque gather tests/benchmarks.
// The public ABI entry point is declared in core/module_interfaces.h.

#include "core/module_interfaces.h"

namespace aliris {
namespace detail {

enum class UniformGatherKernel : int {
    Auto = 0,
    Scalar = 1,  // Force scalar direct spans (reference for SIMD parity tests)
    Simd = 2     // Force native SIMD direct spans (falls back to scalar if ISA unavailable)
};

void gatherUniformOpaqueKernel(const FloatImage& input,
                               FloatImage& output,
                               const std::vector<PupilTap>& taps,
                               float radiusPx,
                               const IrisParams& params,
                               int numThreads,
                               UniformGatherKernel kernel);

bool uniformGatherAvx2Available();

}  // namespace detail
}  // namespace aliris
