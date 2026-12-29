#pragma once
// CineIris for After Effects — Effect Identity & PiPL Constants (Seat 7: ae-bridge)
// Shared by the Rez PiPL resource (ali_iris.r) and the C++ entry point (ae_effect.cpp).
// Keep this file preprocessor-only (valid under `clang -E -x c` for Rez).

#define ALI_NAME "CineIris 电影光学景深"
#define ALI_MATCH "CineIris_OpticalDoF"
#define ALI_CATEGORY "CineIris"
#define ALI_ENTRY "EffectMain"
#define ALI_VERSION 0x00080600

// PF_OutFlag_DEEP_COLOR_AWARE (1<<25) | PF_OutFlag_SEND_UPDATE_PARAMS_UI (1<<26)
// Deliberately omits PF_OutFlag_PIX_INDEPENDENT (DoF needs neighborhood sampling)
// and PF_OutFlag_WORKS_IN_PLACE (required for Adjustment Layers).
#define ALI_FLAGS 0x06000000

// PF_OutFlag2_SUPPORTS_SMART_RENDER (1<<10) | PF_OutFlag2_FLOAT_COLOR_AWARE (1<<12)
// | PF_OutFlag2_I_AM_THREADSAFE (1<<4, Multi-Frame Rendering)
#define ALI_FLAGS2 0x00001410
