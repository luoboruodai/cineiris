#pragma once
// KinoLens for After Effects — Effect Identity & PiPL Constants
// Keep this file preprocessor-only for the Rez resource and the C++ entry point.

#define ALI_NAME "KinoLens 电影光学镜头"
#define ALI_MATCH "KinoLens_CinemaLens"
#define ALI_CATEGORY "KinoLens"
#define ALI_ENTRY "EffectMain"
#define ALI_BUNDLE_ID "com.luoboruodai.kinolens"

// Rez and make_pipl.py need the packed integer without SDK casts or enums.
#if defined(__cplusplus) && defined(PF_VERSION)
#define ALI_VERSION PF_VERSION(2, 0, 0, PF_Stage_RELEASE, 0)
#else
#define ALI_VERSION 0x00100600
#endif

// PF_OutFlag_DEEP_COLOR_AWARE (1<<25) | PF_OutFlag_SEND_UPDATE_PARAMS_UI (1<<26)
// Deliberately omits PF_OutFlag_PIX_INDEPENDENT (DoF needs neighborhood sampling)
// and PF_OutFlag_WORKS_IN_PLACE (required for Adjustment Layers).
#define ALI_FLAGS 0x06000000

// PF_OutFlag2_SUPPORTS_SMART_RENDER (1<<10) | PF_OutFlag2_FLOAT_COLOR_AWARE (1<<12)
// | PF_OutFlag2_I_AM_THREADSAFE (1<<4, Multi-Frame Rendering)
#define ALI_FLAGS2 0x00001410
