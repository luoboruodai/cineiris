#pragma once
// KinoLens for After Effects — Trilingual Effect Controls UI & Dynamic Graying
#include "core/iris_types.h"
#include "core/iris_param_spec.h"
#include <cstddef>

#ifdef ALIRIS_WITH_AE_SDK
// Carbon-era type shims: the CS6 AE_Effect.h references Fixed/Boolean/Handle on
// non-Windows builds, which modern macOS SDKs no longer provide on the default
// include path. Skipped when <MacTypes.h> or carbon_shims.h was already included,
// and identical to carbon_shims.h so a later include of it remains valid C++.
#if defined(__APPLE__) && !defined(__MACTYPES__) && !defined(EDGEVIZ_CARBON_SHIMS) && \
    !defined(ALIRIS_CARBON_SHIMS)
#define ALIRIS_CARBON_SHIMS
#include <cstdint>
typedef int32_t Fixed;
typedef unsigned char Boolean;
typedef void** Handle;
#endif
#include "AE_Effect.h"
#endif

namespace aliris_ui {

void fitUtf8ParamName(const char* src, char* outBuf, size_t outBufSize);
const char* getParamName(aliris::ParamID id, aliris::UILanguage lang);
bool isParamDisabled(aliris::ParamID id, const aliris::IrisParams& params);

#ifdef ALIRIS_WITH_AE_SDK
PF_Err applyBilingualParamUI(PF_InData* in_data, PF_ParamDef* params[], const aliris::IrisParams& currentParams);
#endif

}  // namespace aliris_ui
