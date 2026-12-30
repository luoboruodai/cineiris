#pragma once
// KinoLens for After Effects — Parameter Registration & Reading (Seat 7: ae-bridge)
// Registers ALL 89 explicit parameters (PARAM_UI_LANGUAGE=1 .. PARAM_GRP_FILM_END=89; ID 0
// is the implicit input) in exact ParamID order from core/iris_param_spec.h, and reads
// them back into aliris::IrisParams.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "core/iris_param_spec.h"
#include "core/iris_types.h"

namespace aliris_ae {

// ---- SDK-independent parameter helpers (exercised offline by tests/test_bilingual_ui.cpp) ----

// AE PF_PopupDef items and param names share PF_MAX_EFFECT_PARAM_NAME_LEN == 31 bytes.
inline constexpr size_t kMaxPopupItemBytes = 31;

// AE popup parameters are strictly 1-based: valid values are [1, choiceCount].
// Out-of-range or corrupt values fall back to `fallback` (the IrisParams default).
template <typename EnumT>
inline EnumT clampPopup(long v, int minV, int maxV, EnumT fallback) {
    if (v < minV || v > maxV) {
        return fallback;
    }
    return static_cast<EnumT>(v);
}

inline float clampFiniteF(double v, float lo, float hi, float fallback) {
    if (!std::isfinite(v)) {
        return fallback;
    }
    return static_cast<float>(std::clamp(v, static_cast<double>(lo), static_cast<double>(hi)));
}

// Converts a Full-resolution pixel-denominated parameter (blurRadiusPx, lateralCA) into
// current-buffer pixels so Half/Quarter previews match Full-resolution renders.
// Non-finite or non-positive downsample factors are treated as 1.0 (Full resolution).
inline float scalePixelParam(float fullResPx, double downsample, float lo, float hi) {
    const double ds = (std::isfinite(downsample) && downsample > 0.0) ? downsample : 1.0;
    const double base = std::isfinite(fullResPx) ? static_cast<double>(fullResPx) : 0.0;
    const double scaled = base * ds;
    if (!std::isfinite(scaled)) {
        return clampFiniteF(base, lo, hi, lo);
    }
    return clampFiniteF(scaled, lo, hi, lo);
}

// Normalizes one axis of an AE PF_Param_POINT (fixed 16.16 in downsampled source-layer pixels)
// into the [0, 1] coordinate expected by IrisParams::opticCenterX / opticCenterY.
inline float normalizePointCoord(std::int64_t fixed16_16, double layerExtent, float fallback) {
    if (!(layerExtent > 0.0) || !std::isfinite(layerExtent)) {
        return fallback;
    }
    const double px = static_cast<double>(fixed16_16) / 65536.0;
    return clampFiniteF(px / layerExtent, 0.0f, 1.0f, fallback);
}

constexpr size_t popupCstrLen(const char* s) {
    size_t n = 0;
    while (s[n] != '\0') {
        ++n;
    }
    return n;
}

constexpr int countPopupItems(const char* choices) {
    int n = 1;
    for (size_t i = 0; choices[i] != '\0'; ++i) {
        if (choices[i] == '|') {
            ++n;
        }
    }
    return n;
}

// Every '|'-separated popup item must be non-empty and fit AE's 31-byte name limit.
constexpr bool popupItemsFitAE(const char* choices) {
    const size_t total = popupCstrLen(choices);
    if (total == 0) {
        return false;
    }
    size_t itemStart = 0;
    for (size_t i = 0; i <= total; ++i) {
        if (choices[i] == '|' || choices[i] == '\0') {
            const size_t itemLen = i - itemStart;
            if (itemLen == 0 || itemLen > kMaxPopupItemBytes) {
                return false;
            }
            itemStart = i + 1;
        }
    }
    return true;
}

struct PopupSpec {
    aliris::ParamID id;
    int choiceCount;
    const char* choices;
};

// Single source of truth for all 9 popup registrations and their 1-based read-back bounds.
inline constexpr PopupSpec kPopupSpecs[] = {
    {aliris::PARAM_UI_LANGUAGE, 3, aliris::popup_choices::kUILanguage},
    {aliris::PARAM_LENS_PRESET, 6, aliris::popup_choices::kLensPreset},
    {aliris::PARAM_DEPTH_SOURCE, 5, aliris::popup_choices::kDepthSource},
    {aliris::PARAM_DEPTH_MODE, 4, aliris::popup_choices::kDepthMode},
    {aliris::PARAM_APERTURE_SHAPE, 7, aliris::popup_choices::kApertureShape},
    {aliris::PARAM_QUALITY, 4, aliris::popup_choices::kQuality},
    {aliris::PARAM_DISPLAY_MODE, 4, aliris::popup_choices::kDisplayMode},
    {aliris::PARAM_PUPIL_PROFILE, 3, aliris::popup_choices::kPupilProfile},
    {aliris::PARAM_BARS_ASPECT, 6, aliris::popup_choices::kBarsAspect},
};

inline constexpr size_t kPopupSpecCount = sizeof(kPopupSpecs) / sizeof(kPopupSpecs[0]);

constexpr bool popupSpecsAreConsistent() {
    for (size_t i = 0; i < kPopupSpecCount; ++i) {
        if (countPopupItems(kPopupSpecs[i].choices) != kPopupSpecs[i].choiceCount) {
            return false;
        }
        if (!popupItemsFitAE(kPopupSpecs[i].choices)) {
            return false;
        }
        if (i > 0 && kPopupSpecs[i].id <= kPopupSpecs[i - 1].id) {
            return false;
        }
    }
    return true;
}

static_assert(popupSpecsAreConsistent(),
              "Popup choice counts must match '|'-delimited strings (each item 1..31 bytes)");

inline int popupChoiceCount(aliris::ParamID id) {
    for (const PopupSpec& spec : kPopupSpecs) {
        if (spec.id == id) {
            return spec.choiceCount;
        }
    }
    return 0;
}

}  // namespace aliris_ae

#ifdef ALIRIS_WITH_AE_SDK

#if defined(__APPLE__)
#include <CoreServices/CoreServices.h>
#endif

#include <AE_Effect.h>
#include <AE_EffectCB.h>
#include <AE_Macros.h>
#include <Param_Utils.h>

// Seat 8 owns src/ae/bilingual_ui.h; fall back to the frozen contract declarations only while
// that header has not landed yet so parallel syntax checks stay unblocked.
#if defined(__has_include)
#if __has_include("ae/bilingual_ui.h")
#include "ae/bilingual_ui.h"
#define ALIRIS_AE_HAS_BILINGUAL_UI_HEADER 1
#endif
#endif
#ifndef ALIRIS_AE_HAS_BILINGUAL_UI_HEADER
namespace aliris_ui {
void fitUtf8ParamName(const char* src, char* outBuf, size_t outBufSize);
const char* getParamName(aliris::ParamID id, aliris::UILanguage lang);
bool isParamDisabled(aliris::ParamID id, const aliris::IrisParams& params);
PF_Err applyBilingualParamUI(PF_InData* in_data, PF_ParamDef* params[],
                             const aliris::IrisParams& currentParams);
}  // namespace aliris_ui
#endif

namespace aliris_ae {

static_assert(aliris::PARAM_INPUT == 0, "ParamID contract mismatch");
static_assert(aliris::PARAM_UI_LANGUAGE == 1, "ParamID contract mismatch");
static_assert(aliris::PARAM_GRP_QUALITY_END == 67, "ParamID contract mismatch");
static_assert(aliris::PARAM_GRP_OPTICS_START == 68, "ParamID contract mismatch");
static_assert(aliris::PARAM_GRP_FILM_END == 89, "ParamID contract mismatch");
static_assert(aliris::PARAM_COUNT == 90, "ParamID contract mismatch");

// Safe, UTF-8-boundary-aware name copy used by all PF_ADD_* macros below.
// Overrides the SDK PF_STRCPY (which dereferences in_data->utils->ansi.strcpy and can overflow
// the 32-byte PF_ParamDef::name buffer on bilingual CJK names).
inline void safeCopyParamName(char* dst, const char* src, size_t dstSize) {
    if (!dst || dstSize == 0) {
        return;
    }
    aliris_ui::fitUtf8ParamName(src ? src : "", dst, dstSize);
    dst[dstSize - 1] = '\0';
}

inline const char* bilingualParamName(aliris::ParamID id) {
    return aliris_ui::getParamName(id, aliris::UILanguage::Bilingual);
}

inline double downsampleX(const PF_InData* in_data) {
    if (!in_data || in_data->downsample_x.den == 0 || in_data->downsample_x.num <= 0) {
        return 1.0;
    }
    return static_cast<double>(in_data->downsample_x.num) /
           static_cast<double>(in_data->downsample_x.den);
}

inline double downsampleY(const PF_InData* in_data) {
    if (!in_data || in_data->downsample_y.den == 0 || in_data->downsample_y.num <= 0) {
        return 1.0;
    }
    return static_cast<double>(in_data->downsample_y.num) /
           static_cast<double>(in_data->downsample_y.den);
}

inline float pixelAspect(const PF_InData* in_data) {
    if (!in_data || in_data->pixel_aspect_ratio.den == 0 || in_data->pixel_aspect_ratio.num <= 0) {
        return 1.0f;
    }
    return static_cast<float>(in_data->pixel_aspect_ratio.num) /
           static_cast<float>(in_data->pixel_aspect_ratio.den);
}

}  // namespace aliris_ae

// Redefine PF_STRCPY after including Param_Utils.h so every PF_ADD_* macro uses our UTF-8-safe copy.
#ifdef PF_STRCPY
#undef PF_STRCPY
#endif
#define PF_STRCPY(DST, SRC) ::aliris_ae::safeCopyParamName((DST), (SRC), sizeof(DST))

namespace aliris_ae {

// Registers all 89 explicit parameters (PARAM_UI_LANGUAGE=1 .. PARAM_GRP_FILM_END=89) in exact order.
// NOTE: PF_ADD_* macros require local variables named `in_data` and `def` and `return` on error.
inline PF_Err registerIrisParams(PF_InData* in_data, PF_OutData* out_data) {
    if (!in_data || !out_data || !in_data->inter.add_param) {
        return PF_Err_BAD_CALLBACK_PARAM;
    }
    PF_ParamDef def{};
    const aliris::IrisParams defaults{};

    // ---- Top-level: UI Language & Lens Preset (supervised) ----
    PF_ADD_POPUPX(bilingualParamName(aliris::PARAM_UI_LANGUAGE),
                  static_cast<A_short>(popupChoiceCount(aliris::PARAM_UI_LANGUAGE)),
                  static_cast<A_short>(defaults.uiLanguage),
                  const_cast<char*>(aliris::popup_choices::kUILanguage),
                  PF_ParamFlag_SUPERVISE, aliris::PARAM_UI_LANGUAGE);

    PF_ADD_POPUPX(bilingualParamName(aliris::PARAM_LENS_PRESET),
                  static_cast<A_short>(popupChoiceCount(aliris::PARAM_LENS_PRESET)),
                  static_cast<A_short>(defaults.lensPreset),
                  const_cast<char*>(aliris::popup_choices::kLensPreset),
                  PF_ParamFlag_SUPERVISE, aliris::PARAM_LENS_PRESET);

    // ---- Group 1: Lens & Focus (3..16) ----
    AEFX_CLR_STRUCT(def);
    PF_ADD_TOPIC(bilingualParamName(aliris::PARAM_GRP_LENS_START), aliris::PARAM_GRP_LENS_START);

    PF_ADD_POPUPX(bilingualParamName(aliris::PARAM_DEPTH_SOURCE),
                  static_cast<A_short>(popupChoiceCount(aliris::PARAM_DEPTH_SOURCE)),
                  static_cast<A_short>(defaults.depthSource),
                  const_cast<char*>(aliris::popup_choices::kDepthSource),
                  PF_ParamFlag_NONE, aliris::PARAM_DEPTH_SOURCE);

    AEFX_CLR_STRUCT(def);
    PF_ADD_LAYER(bilingualParamName(aliris::PARAM_DEPTH_LAYER), PF_LayerDefault_NONE,
                 aliris::PARAM_DEPTH_LAYER);

    PF_ADD_POPUPX(bilingualParamName(aliris::PARAM_DEPTH_MODE),
                  static_cast<A_short>(popupChoiceCount(aliris::PARAM_DEPTH_MODE)),
                  static_cast<A_short>(defaults.depthMode),
                  const_cast<char*>(aliris::popup_choices::kDepthMode),
                  PF_ParamFlag_NONE, aliris::PARAM_DEPTH_MODE);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_FOCUS_DISTANCE), 0.01, 1000.0, 0.1, 50.0,
                         defaults.focusDistanceM, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_FOCUS_DISTANCE);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_RACK_FOCUS), 0.0, 1.0, 0.0, 1.0,
                         defaults.rackFocus, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_RACK_FOCUS);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_BLUR_RADIUS), 0.0, 500.0, 0.0, 150.0,
                         defaults.blurRadiusPx, 1, PF_ValueDisplayFlag_NONE, PF_ParamFlag_SUPERVISE,
                         aliris::PARAM_BLUR_RADIUS);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_FOCUS_BAND), 0.0, 1.0, 0.0, 0.5,
                         defaults.focusBand, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_FOCUS_BAND);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_DEPTH_GAIN), 0.0, 10.0, 0.0, 4.0,
                         defaults.depthGain, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_DEPTH_GAIN);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_DEPTH_BIAS), -2.0, 2.0, -1.0, 1.0,
                         defaults.depthBias, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_DEPTH_BIAS);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_FIELD_CURVATURE), -1.0, 1.0, -1.0, 1.0,
                         defaults.fieldCurvature, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_FIELD_CURVATURE);

    PF_ADD_CHECKBOXX(bilingualParamName(aliris::PARAM_SPREAD_FOREGROUND),
                     defaults.spreadForeground ? TRUE : FALSE, PF_ParamFlag_NONE,
                     aliris::PARAM_SPREAD_FOREGROUND);

    PF_ADD_CHECKBOXX(bilingualParamName(aliris::PARAM_PROTECT_EDGES),
                     defaults.protectEdges ? TRUE : FALSE, PF_ParamFlag_NONE,
                     aliris::PARAM_PROTECT_EDGES);

    AEFX_CLR_STRUCT(def);
    PF_END_TOPIC(aliris::PARAM_GRP_LENS_END);

    // ---- Group 2: Aperture & Iris (17..29) ----
    AEFX_CLR_STRUCT(def);
    PF_ADD_TOPIC(bilingualParamName(aliris::PARAM_GRP_IRIS_START), aliris::PARAM_GRP_IRIS_START);

    PF_ADD_POPUPX(bilingualParamName(aliris::PARAM_APERTURE_SHAPE),
                  static_cast<A_short>(popupChoiceCount(aliris::PARAM_APERTURE_SHAPE)),
                  static_cast<A_short>(defaults.apertureShape),
                  const_cast<char*>(aliris::popup_choices::kApertureShape),
                  PF_ParamFlag_NONE, aliris::PARAM_APERTURE_SHAPE);

    AEFX_CLR_STRUCT(def);
    PF_ADD_SLIDER(bilingualParamName(aliris::PARAM_BLADES), 3, 16, 3, 16, defaults.blades,
                  aliris::PARAM_BLADES);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_ROUNDNESS), 0.0, 1.0, 0.0, 1.0,
                         defaults.roundness, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_ROUNDNESS);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_BLADE_OPENING), 0.1, 1.0, 0.1, 1.0,
                         defaults.bladeOpening, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_BLADE_OPENING);

    AEFX_CLR_STRUCT(def);
    PF_ADD_ANGLE(bilingualParamName(aliris::PARAM_ROTATION), defaults.rotationDeg,
                 aliris::PARAM_ROTATION);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_BLADE_SOFTNESS), 0.0, 0.3, 0.0, 0.3,
                         defaults.bladeSoftness, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_BLADE_SOFTNESS);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_ROTATION_ON_CLOSE), -90.0, 90.0, -90.0,
                         90.0, defaults.rotationOnCloseDeg, 1, PF_ValueDisplayFlag_NONE,
                         PF_ParamFlag_NONE, aliris::PARAM_ROTATION_ON_CLOSE);

    AEFX_CLR_STRUCT(def);
    PF_ADD_LAYER(bilingualParamName(aliris::PARAM_APERTURE_MAP_LAYER), PF_LayerDefault_NONE,
                 aliris::PARAM_APERTURE_MAP_LAYER);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_MAP_SCALE), 0.1, 3.0, 0.1, 3.0,
                         defaults.mapScale, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_MAP_SCALE);

    AEFX_CLR_STRUCT(def);
    PF_ADD_ANGLE(bilingualParamName(aliris::PARAM_MAP_ANGLE), defaults.mapAngleDeg,
                 aliris::PARAM_MAP_ANGLE);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_ANAMORPHIC_RATIO), 0.5, 2.5, 0.5, 2.5,
                         defaults.anamorphicRatio, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_ANAMORPHIC_RATIO);

    AEFX_CLR_STRUCT(def);
    PF_END_TOPIC(aliris::PARAM_GRP_IRIS_END);

    // ---- Group 3: Swirl & Aberrations (30..39) ----
    AEFX_CLR_STRUCT(def);
    PF_ADD_TOPIC(bilingualParamName(aliris::PARAM_GRP_ABERRATION_START),
                 aliris::PARAM_GRP_ABERRATION_START);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_SWIRL), -2.0, 2.0, -2.0, 2.0,
                         defaults.swirl, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_SWIRL);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_COMA), -50.0, 50.0, -50.0, 50.0,
                         defaults.coma, 1, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_COMA);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_ASTIGMATISM), -50.0, 50.0, -50.0, 50.0,
                         defaults.astigmatism, 1, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_ASTIGMATISM);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_CATEYE_VIGNETTE), 0.0, 1.0, 0.0, 1.0,
                         defaults.catEyeVignette, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_CATEYE_VIGNETTE);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_BOKEH_CA), -2.0, 2.0, -2.0, 2.0,
                         defaults.bokehCA, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_BOKEH_CA);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_LATERAL_CA), 0.0, 20.0, 0.0, 20.0,
                         defaults.lateralCA, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_LATERAL_CA);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_LENS_DISTORTION), -0.5, 0.5, -0.5, 0.5,
                         defaults.lensDistortion, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_LENS_DISTORTION);

    AEFX_CLR_STRUCT(def);
    PF_ADD_POINT(bilingualParamName(aliris::PARAM_OPTIC_CENTER), 50, 50, FALSE,
                 aliris::PARAM_OPTIC_CENTER);

    AEFX_CLR_STRUCT(def);
    PF_END_TOPIC(aliris::PARAM_GRP_ABERRATION_END);

    // ---- Group 4: Focus Breathing (40..47) ----
    AEFX_CLR_STRUCT(def);
    PF_ADD_TOPIC(bilingualParamName(aliris::PARAM_GRP_BREATHING_START),
                 aliris::PARAM_GRP_BREATHING_START);

    PF_ADD_CHECKBOXX(bilingualParamName(aliris::PARAM_BREATHING_ENABLE),
                     defaults.breathingEnabled ? TRUE : FALSE, PF_ParamFlag_NONE,
                     aliris::PARAM_BREATHING_ENABLE);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_BREATHING_AMOUNT), -1.0, 1.0, -1.0, 1.0,
                         defaults.breathingAmount, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_BREATHING_AMOUNT);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_BREATHING_X), -1.0, 1.0, -1.0, 1.0,
                         defaults.breathingX, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_BREATHING_X);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_BREATHING_Y), -1.0, 1.0, -1.0, 1.0,
                         defaults.breathingY, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_BREATHING_Y);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_FOCUS_NEAR_M), 0.01, 100.0, 0.1, 10.0,
                         defaults.focusNearM, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_FOCUS_NEAR_M);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_FOCUS_FAR_M), 0.1, 10000.0, 1.0, 100.0,
                         defaults.focusFarM, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_FOCUS_FAR_M);

    AEFX_CLR_STRUCT(def);
    PF_END_TOPIC(aliris::PARAM_GRP_BREATHING_END);

    // ---- Group 5: Bokeh & Finish (48..62) ----
    AEFX_CLR_STRUCT(def);
    PF_ADD_TOPIC(bilingualParamName(aliris::PARAM_GRP_FINISH_START),
                 aliris::PARAM_GRP_FINISH_START);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_HIGHLIGHT_GAIN), 0.0, 8.0, 0.0, 8.0,
                         defaults.highlightGain, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_HIGHLIGHT_GAIN);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_RIM_INTENSITY), 0.0, 3.0, 0.0, 3.0,
                         defaults.rimIntensity, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_RIM_INTENSITY);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_RIM_WIDTH), 0.01, 0.4, 0.01, 0.4,
                         defaults.rimWidth, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_RIM_WIDTH);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_IMPRESSION), -1.0, 1.0, -1.0, 1.0,
                         defaults.impression, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_IMPRESSION);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_ONION_RINGS), 0.0, 1.0, 0.0, 1.0,
                         defaults.onionRings, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_ONION_RINGS);

    AEFX_CLR_STRUCT(def);
    PF_ADD_SLIDER(bilingualParamName(aliris::PARAM_RING_COUNT), 2, 32, 2, 32, defaults.ringCount,
                  aliris::PARAM_RING_COUNT);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_DEAKINIZER), 0.0, 1.0, 0.0, 1.0,
                         defaults.deakinizer, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_DEAKINIZER);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_ARCS_INTENSITY), 0.0, 1.0, 0.0, 1.0,
                         defaults.arcsIntensity, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_ARCS_INTENSITY);

    AEFX_CLR_STRUCT(def);
    PF_ADD_COLOR(bilingualParamName(aliris::PARAM_ARCS_COLOR), 166, 224, 255,
                 aliris::PARAM_ARCS_COLOR);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_RING_GLOW), 0.0, 1.0, 0.0, 1.0,
                         defaults.ringGlow, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_RING_GLOW);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_BLOOM_AMOUNT), 0.0, 1.0, 0.0, 1.0,
                         defaults.bloomAmount, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_BLOOM_AMOUNT);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_BLOOM_THRESHOLD), 0.0, 4.0, 0.0, 4.0,
                         defaults.bloomThreshold, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_BLOOM_THRESHOLD);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_BLOOM_WARMTH), -1.0, 1.0, -1.0, 1.0,
                         defaults.bloomWarmth, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_BLOOM_WARMTH);

    AEFX_CLR_STRUCT(def);
    PF_END_TOPIC(aliris::PARAM_GRP_FINISH_END);

    // ---- Group 6: Quality & Display (63..67) ----
    AEFX_CLR_STRUCT(def);
    PF_ADD_TOPIC(bilingualParamName(aliris::PARAM_GRP_QUALITY_START),
                 aliris::PARAM_GRP_QUALITY_START);

    PF_ADD_POPUPX(bilingualParamName(aliris::PARAM_QUALITY),
                  static_cast<A_short>(popupChoiceCount(aliris::PARAM_QUALITY)),
                  static_cast<A_short>(defaults.quality),
                  const_cast<char*>(aliris::popup_choices::kQuality),
                  PF_ParamFlag_NONE, aliris::PARAM_QUALITY);

    PF_ADD_POPUPX(bilingualParamName(aliris::PARAM_DISPLAY_MODE),
                  static_cast<A_short>(popupChoiceCount(aliris::PARAM_DISPLAY_MODE)),
                  static_cast<A_short>(defaults.displayMode),
                  const_cast<char*>(aliris::popup_choices::kDisplayMode),
                  PF_ParamFlag_SUPERVISE, aliris::PARAM_DISPLAY_MODE);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_MIX), 0.0, 100.0, 0.0, 100.0,
                         defaults.mixPercent, 1, PF_ValueDisplayFlag_PERCENT, PF_ParamFlag_NONE,
                         aliris::PARAM_MIX);

    AEFX_CLR_STRUCT(def);
    PF_END_TOPIC(aliris::PARAM_GRP_QUALITY_END);

    // ---- Group 7: Cinema Optics (68..77) ----
    // Float precision per frozen appendix: 3 decimals generally, 1 for radii, 4 for grain amount.
    // Active UI drivers (70, 72, 73) use PF_ParamFlag_SUPERVISE so dependent knobs gray out live.
    AEFX_CLR_STRUCT(def);
    PF_ADD_TOPIC(bilingualParamName(aliris::PARAM_GRP_OPTICS_START), aliris::PARAM_GRP_OPTICS_START);

    PF_ADD_POPUPX(bilingualParamName(aliris::PARAM_PUPIL_PROFILE),
                  static_cast<A_short>(popupChoiceCount(aliris::PARAM_PUPIL_PROFILE)),
                  static_cast<A_short>(defaults.pupilProfile),
                  const_cast<char*>(aliris::popup_choices::kPupilProfile),
                  PF_ParamFlag_NONE, aliris::PARAM_PUPIL_PROFILE);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_STREAK_AMOUNT), 0.0, 2.0, 0.0, 2.0,
                         defaults.streakAmount, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_SUPERVISE,
                         aliris::PARAM_STREAK_AMOUNT);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_STREAK_LENGTH), 0.01, 0.50, 0.01, 0.50,
                         defaults.streakLength, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_STREAK_LENGTH);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_GHOST_AMOUNT), 0.0, 1.0, 0.0, 1.0,
                         defaults.ghostAmount, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_SUPERVISE,
                         aliris::PARAM_GHOST_AMOUNT);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_VEIL_AMOUNT), 0.0, 1.0, 0.0, 1.0,
                         defaults.veilAmount, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_SUPERVISE,
                         aliris::PARAM_VEIL_AMOUNT);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_FLARE_THRESHOLD), 0.0, 8.0, 0.0, 8.0,
                         defaults.flareThreshold, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_FLARE_THRESHOLD);

    AEFX_CLR_STRUCT(def);
    PF_ADD_COLOR(bilingualParamName(aliris::PARAM_COATING_TINT), 128, 191, 255,
                 aliris::PARAM_COATING_TINT);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_VIGNETTE_STOPS), 0.0, 4.0, 0.0, 4.0,
                         defaults.vignetteStops, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_VIGNETTE_STOPS);

    AEFX_CLR_STRUCT(def);
    PF_END_TOPIC(aliris::PARAM_GRP_OPTICS_END);

    // ---- Group 8: Film & Framing (78..89) ----
    AEFX_CLR_STRUCT(def);
    PF_ADD_TOPIC(bilingualParamName(aliris::PARAM_GRP_FILM_START), aliris::PARAM_GRP_FILM_START);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_HALATION_AMOUNT), 0.0, 1.0, 0.0, 1.0,
                         defaults.halationAmount, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_SUPERVISE,
                         aliris::PARAM_HALATION_AMOUNT);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_HALATION_RADIUS), 1.0, 64.0, 1.0, 64.0,
                         defaults.halationRadiusPx, 1, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_HALATION_RADIUS);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_GRAIN_AMOUNT), 0.0, 0.2, 0.0, 0.2,
                         defaults.grainAmount, 4, PF_ValueDisplayFlag_NONE, PF_ParamFlag_SUPERVISE,
                         aliris::PARAM_GRAIN_AMOUNT);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_GRAIN_SIZE), 1.0, 8.0, 1.0, 8.0,
                         defaults.grainSizePx, 1, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_GRAIN_SIZE);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_GRAIN_CHROMA), 0.0, 1.0, 0.0, 1.0,
                         defaults.grainChroma, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_GRAIN_CHROMA);

    AEFX_CLR_STRUCT(def);
    PF_ADD_SLIDER(bilingualParamName(aliris::PARAM_GRAIN_SEED), 0, 65535, 0, 65535,
                  defaults.grainSeed, aliris::PARAM_GRAIN_SEED);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_ROLLOFF), 0.0, 1.0, 0.0, 1.0,
                         defaults.rolloff, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_ROLLOFF);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_BLACK_POINT), -0.1, 0.1, -0.1, 0.1,
                         defaults.blackPoint, 3, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_BLACK_POINT);

    PF_ADD_POPUPX(bilingualParamName(aliris::PARAM_BARS_ASPECT),
                  static_cast<A_short>(popupChoiceCount(aliris::PARAM_BARS_ASPECT)),
                  static_cast<A_short>(defaults.barsAspect),
                  const_cast<char*>(aliris::popup_choices::kBarsAspect),
                  PF_ParamFlag_SUPERVISE, aliris::PARAM_BARS_ASPECT);

    PF_ADD_FLOAT_SLIDERX(bilingualParamName(aliris::PARAM_CUSTOM_ASPECT), 1.0, 4.0, 1.0, 4.0,
                         defaults.customAspect, 2, PF_ValueDisplayFlag_NONE, PF_ParamFlag_NONE,
                         aliris::PARAM_CUSTOM_ASPECT);

    AEFX_CLR_STRUCT(def);
    PF_END_TOPIC(aliris::PARAM_GRP_FILM_END);

    if (out_data) {
        out_data->num_params = aliris::PARAM_COUNT;
    }
    return PF_Err_NONE;
}

// RAII guard for PF_CHECKOUT_PARAM / PF_CHECKIN_PARAM (MFR-safe, exception-safe).
class ScopedParamCheckout {
public:
    ScopedParamCheckout(PF_InData* in_data, aliris::ParamID id)
        : in_data_(in_data), valid_(false) {
        AEFX_CLR_STRUCT(def_);
        if (!in_data_ || !in_data_->inter.checkout_param || !in_data_->inter.checkin_param)
            throw static_cast<PF_Err>(PF_Err_BAD_CALLBACK_PARAM);
        const PF_Err err = PF_CHECKOUT_PARAM(in_data_, static_cast<PF_ParamIndex>(id),
                                             in_data_->current_time, in_data_->time_step,
                                             in_data_->time_scale, &def_);
        if (err) throw err;
        valid_ = true;
    }
    ~ScopedParamCheckout() { release(); }
    PF_Err release() {
        if (!valid_) return PF_Err_NONE;
        valid_ = false;
        return PF_CHECKIN_PARAM(in_data_, &def_);
    }
    ScopedParamCheckout(const ScopedParamCheckout&) = delete;
    ScopedParamCheckout& operator=(const ScopedParamCheckout&) = delete;

    bool valid() const { return valid_; }
    const PF_ParamDef& def() const { return def_; }

private:
    PF_InData* in_data_ = nullptr;
    PF_ParamDef def_{};
    bool valid_ = false;
};

// Invokes `fn(const PF_ParamDef&)` from params[] when populated (legacy Render / UI commands),
// otherwise via PF_CHECKOUT_PARAM (Smart PreRender / Smart Render).
template <typename Fn>
inline void withParam(PF_InData* in_data, PF_ParamDef* params[], aliris::ParamID id, Fn&& fn) {
    const int idx = static_cast<int>(id);
    if (params && idx >= 0 && idx < static_cast<int>(aliris::PARAM_COUNT) && params[idx]) {
        fn(*params[idx]);
        return;
    }
    ScopedParamCheckout guard(in_data, id);
    fn(guard.def());
    if (const PF_Err err = guard.release()) throw err;
}

// Reads all scalar parameters into aliris::IrisParams.
//  * params[]: pass AE's params array when valid (legacy Render / UI commands); pass nullptr in
//    SmartFX commands to read via PF_CHECKOUT_PARAM at in_data->current_time.
//  * PF_Param_POINT values are fixed 16.16 in downsampled source-layer pixels, i.e. the space
//    spanned by (in_data->width * downsample_x, in_data->height * downsample_y). That layer
//    extent is always preferred over bufferWidth / bufferHeight, because SmartFX callers pass
//    padded tile / world dimensions that would otherwise shift the optical center. The
//    bufferWidth / bufferHeight arguments are only a fallback when in_data reports no size.
//  * Pixel-denominated parameters (blurRadiusPx, lateralCA) are scaled by in_data->downsample_x
//    so Half/Quarter previews match Full-resolution renders.
inline aliris::IrisParams readIrisParamsFromAE(PF_InData* in_data, PF_ParamDef* params[],
                                               int bufferWidth = 0, int bufferHeight = 0) {
    aliris::IrisParams p{};
    const double dsx = downsampleX(in_data);

    const double layerW =
        (in_data && in_data->width > 0) ? static_cast<double>(in_data->width) * dsx : 0.0;
    const double layerH = (in_data && in_data->height > 0)
                              ? static_cast<double>(in_data->height) * downsampleY(in_data)
                              : 0.0;
    double refW = (layerW > 0.0) ? layerW : static_cast<double>(bufferWidth);
    double refH = (layerH > 0.0) ? layerH : static_cast<double>(bufferHeight);
    if (!(refW > 0.0)) refW = 1.0;
    if (!(refH > 0.0)) refH = 1.0;

    // Popup bounds always come from kPopupSpecs, so read-back clamping cannot drift from the
    // number of '|'-separated choices registered in registerIrisParams().
    auto popup = [&](aliris::ParamID id, auto& target) {
        const int choiceCount = popupChoiceCount(id);
        withParam(in_data, params, id, [&](const PF_ParamDef& d) {
            target = clampPopup(d.u.pd.value, 1, choiceCount, target);
        });
    };
    auto flt = [&](aliris::ParamID id, float& target, float lo, float hi) {
        withParam(in_data, params, id, [&](const PF_ParamDef& d) {
            target = clampFiniteF(d.u.fs_d.value, lo, hi, target);
        });
    };
    auto intSlider = [&](aliris::ParamID id, int& target, int lo, int hi) {
        withParam(in_data, params, id, [&](const PF_ParamDef& d) {
            target = static_cast<int>(std::clamp<A_long>(d.u.sd.value, lo, hi));
        });
    };
    auto angleDeg = [&](aliris::ParamID id, float& target, float lo, float hi) {
        withParam(in_data, params, id, [&](const PF_ParamDef& d) {
            target = clampFiniteF(FIX_2_FLOAT(d.u.ad.value), lo, hi, target);
        });
    };
    auto checkbox = [&](aliris::ParamID id, bool& target) {
        withParam(in_data, params, id, [&](const PF_ParamDef& d) {
            target = (d.u.bd.value != 0);
        });
    };

    popup(aliris::PARAM_UI_LANGUAGE, p.uiLanguage);
    popup(aliris::PARAM_LENS_PRESET, p.lensPreset);

    // Lens & Focus
    popup(aliris::PARAM_DEPTH_SOURCE, p.depthSource);
    popup(aliris::PARAM_DEPTH_MODE, p.depthMode);
    flt(aliris::PARAM_FOCUS_DISTANCE, p.focusDistanceM, 0.01f, 1000.0f);
    flt(aliris::PARAM_RACK_FOCUS, p.rackFocus, 0.0f, 1.0f);
    flt(aliris::PARAM_BLUR_RADIUS, p.blurRadiusPx, 0.0f, 500.0f);
    p.blurRadiusPx = scalePixelParam(p.blurRadiusPx, dsx, 0.0f, 2000.0f);
    flt(aliris::PARAM_FOCUS_BAND, p.focusBand, 0.0f, 1.0f);
    flt(aliris::PARAM_DEPTH_GAIN, p.depthGain, 0.0f, 10.0f);
    flt(aliris::PARAM_DEPTH_BIAS, p.depthBias, -2.0f, 2.0f);
    flt(aliris::PARAM_FIELD_CURVATURE, p.fieldCurvature, -1.0f, 1.0f);
    checkbox(aliris::PARAM_SPREAD_FOREGROUND, p.spreadForeground);
    checkbox(aliris::PARAM_PROTECT_EDGES, p.protectEdges);

    // Aperture & Iris
    popup(aliris::PARAM_APERTURE_SHAPE, p.apertureShape);
    intSlider(aliris::PARAM_BLADES, p.blades, 3, 16);
    flt(aliris::PARAM_ROUNDNESS, p.roundness, 0.0f, 1.0f);
    flt(aliris::PARAM_BLADE_OPENING, p.bladeOpening, 0.1f, 1.0f);
    angleDeg(aliris::PARAM_ROTATION, p.rotationDeg, -36000.0f, 36000.0f);
    flt(aliris::PARAM_BLADE_SOFTNESS, p.bladeSoftness, 0.0f, 0.3f);
    flt(aliris::PARAM_ROTATION_ON_CLOSE, p.rotationOnCloseDeg, -90.0f, 90.0f);
    flt(aliris::PARAM_MAP_SCALE, p.mapScale, 0.1f, 3.0f);
    angleDeg(aliris::PARAM_MAP_ANGLE, p.mapAngleDeg, -36000.0f, 36000.0f);
    flt(aliris::PARAM_ANAMORPHIC_RATIO, p.anamorphicRatio, 0.5f, 2.5f);

    // Swirl & Aberrations
    flt(aliris::PARAM_SWIRL, p.swirl, -2.0f, 2.0f);
    flt(aliris::PARAM_COMA, p.coma, -50.0f, 50.0f);
    flt(aliris::PARAM_ASTIGMATISM, p.astigmatism, -50.0f, 50.0f);
    flt(aliris::PARAM_CATEYE_VIGNETTE, p.catEyeVignette, 0.0f, 1.0f);
    flt(aliris::PARAM_BOKEH_CA, p.bokehCA, -2.0f, 2.0f);
    // lateralCA is pixel-denominated (aberrations.cpp shifts buffer coords by 0.5*lateralCA*r^2),
    // so it must follow downsampling exactly like blurRadiusPx. coma/astigmatism are
    // dimensionless ratios (0.02 * value * maxRadius) and are intentionally not scaled.
    flt(aliris::PARAM_LATERAL_CA, p.lateralCA, 0.0f, 20.0f);
    p.lateralCA = scalePixelParam(p.lateralCA, dsx, 0.0f, 20.0f);
    flt(aliris::PARAM_LENS_DISTORTION, p.lensDistortion, -0.5f, 0.5f);
    withParam(in_data, params, aliris::PARAM_OPTIC_CENTER, [&](const PF_ParamDef& d) {
        // AE PF_Param_POINT x_value/y_value are fixed 16.16 in downsampled layer pixels.
        p.opticCenterX = normalizePointCoord(d.u.td.x_value, refW, p.opticCenterX);
        p.opticCenterY = normalizePointCoord(d.u.td.y_value, refH, p.opticCenterY);
    });

    // Focus Breathing
    checkbox(aliris::PARAM_BREATHING_ENABLE, p.breathingEnabled);
    flt(aliris::PARAM_BREATHING_AMOUNT, p.breathingAmount, -1.0f, 1.0f);
    flt(aliris::PARAM_BREATHING_X, p.breathingX, -1.0f, 1.0f);
    flt(aliris::PARAM_BREATHING_Y, p.breathingY, -1.0f, 1.0f);
    flt(aliris::PARAM_FOCUS_NEAR_M, p.focusNearM, 0.01f, 100.0f);
    flt(aliris::PARAM_FOCUS_FAR_M, p.focusFarM, 0.1f, 10000.0f);

    // Bokeh & Finish
    flt(aliris::PARAM_HIGHLIGHT_GAIN, p.highlightGain, 0.0f, 8.0f);
    flt(aliris::PARAM_RIM_INTENSITY, p.rimIntensity, 0.0f, 3.0f);
    flt(aliris::PARAM_RIM_WIDTH, p.rimWidth, 0.01f, 0.4f);
    flt(aliris::PARAM_IMPRESSION, p.impression, -1.0f, 1.0f);
    flt(aliris::PARAM_ONION_RINGS, p.onionRings, 0.0f, 1.0f);
    intSlider(aliris::PARAM_RING_COUNT, p.ringCount, 2, 32);
    flt(aliris::PARAM_DEAKINIZER, p.deakinizer, 0.0f, 1.0f);
    flt(aliris::PARAM_ARCS_INTENSITY, p.arcsIntensity, 0.0f, 1.0f);
    withParam(in_data, params, aliris::PARAM_ARCS_COLOR, [&](const PF_ParamDef& d) {
        p.arcsColor = aliris::Color3{static_cast<float>(d.u.cd.value.red) / 255.0f,
                                     static_cast<float>(d.u.cd.value.green) / 255.0f,
                                     static_cast<float>(d.u.cd.value.blue) / 255.0f};
    });
    flt(aliris::PARAM_RING_GLOW, p.ringGlow, 0.0f, 1.0f);
    flt(aliris::PARAM_BLOOM_AMOUNT, p.bloomAmount, 0.0f, 1.0f);
    flt(aliris::PARAM_BLOOM_THRESHOLD, p.bloomThreshold, 0.0f, 4.0f);
    flt(aliris::PARAM_BLOOM_WARMTH, p.bloomWarmth, -1.0f, 1.0f);

    // Quality & Display
    popup(aliris::PARAM_QUALITY, p.quality);
    popup(aliris::PARAM_DISPLAY_MODE, p.displayMode);
    flt(aliris::PARAM_MIX, p.mixPercent, 0.0f, 100.0f);

    // Cinema Optics (68..76; 68 is topic and 77 is group end)
    popup(aliris::PARAM_PUPIL_PROFILE, p.pupilProfile);
    flt(aliris::PARAM_STREAK_AMOUNT, p.streakAmount, 0.0f, 2.0f);
    flt(aliris::PARAM_STREAK_LENGTH, p.streakLength, 0.01f, 0.50f);
    flt(aliris::PARAM_GHOST_AMOUNT, p.ghostAmount, 0.0f, 1.0f);
    flt(aliris::PARAM_VEIL_AMOUNT, p.veilAmount, 0.0f, 1.0f);
    flt(aliris::PARAM_FLARE_THRESHOLD, p.flareThreshold, 0.0f, 8.0f);
    withParam(in_data, params, aliris::PARAM_COATING_TINT, [&](const PF_ParamDef& d) {
        p.coatingTint = aliris::Color3{static_cast<float>(d.u.cd.value.red) / 255.0f,
                                       static_cast<float>(d.u.cd.value.green) / 255.0f,
                                       static_cast<float>(d.u.cd.value.blue) / 255.0f};
    });
    flt(aliris::PARAM_VIGNETTE_STOPS, p.vignetteStops, 0.0f, 4.0f);

    // Film & Framing (79..88; 78 is topic and 89 is group end). Pixel controls 80 and 82
    // scale once by downsample X like blurRadiusPx (ID 9), with a 0.25 buffer-px floor.
    flt(aliris::PARAM_HALATION_AMOUNT, p.halationAmount, 0.0f, 1.0f);
    flt(aliris::PARAM_HALATION_RADIUS, p.halationRadiusPx, 1.0f, 64.0f);
    p.halationRadiusPx = scalePixelParam(p.halationRadiusPx, dsx, 0.25f, 4096.0f);
    flt(aliris::PARAM_GRAIN_AMOUNT, p.grainAmount, 0.0f, 0.2f);
    flt(aliris::PARAM_GRAIN_SIZE, p.grainSizePx, 1.0f, 8.0f);
    p.grainSizePx = scalePixelParam(p.grainSizePx, dsx, 0.25f, 4096.0f);
    flt(aliris::PARAM_GRAIN_CHROMA, p.grainChroma, 0.0f, 1.0f);
    intSlider(aliris::PARAM_GRAIN_SEED, p.grainSeed, 0, 65535);
    flt(aliris::PARAM_ROLLOFF, p.rolloff, 0.0f, 1.0f);
    flt(aliris::PARAM_BLACK_POINT, p.blackPoint, -0.1f, 0.1f);
    popup(aliris::PARAM_BARS_ASPECT, p.barsAspect);
    flt(aliris::PARAM_CUSTOM_ASPECT, p.customAspect, 1.0f, 4.0f);

    return p;
}

// Writes optical values produced by aliris::applyLensPreset back into AE params[] and marks each
// modified param with PF_ChangeFlag_CHANGED_VALUE (only valid inside PF_Cmd_USER_CHANGED_PARAM).
inline void writeLensPresetToAEParams(PF_ParamDef* params[], const aliris::IrisParams& p) {
    if (!params) {
        return;
    }
    auto setFloat = [&](aliris::ParamID id, float v) {
        PF_ParamDef* d = params[static_cast<int>(id)];
        if (!d) return;
        d->u.fs_d.value = static_cast<PF_FpLong>(v);
        d->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
    };
    auto setInt = [&](aliris::ParamID id, int v) {
        PF_ParamDef* d = params[static_cast<int>(id)];
        if (!d) return;
        d->u.sd.value = static_cast<PF_ParamValue>(v);
        d->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
    };
    auto setPopup = [&](aliris::ParamID id, A_short v) {
        PF_ParamDef* d = params[static_cast<int>(id)];
        if (!d) return;
        d->u.pd.value = v;
        d->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
    };
    auto setColor = [&](aliris::ParamID id, const aliris::Color3& col) {
        PF_ParamDef* c = params[static_cast<int>(id)];
        if (!c) return;
        auto to8 = [](float v) -> A_u_char {
            const float s = std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) * 255.0f : 0.0f;
            return static_cast<A_u_char>(std::clamp<long>(std::lround(s), 0L, 255L));
        };
        c->u.cd.value.alpha = 255;
        c->u.cd.value.red = to8(col.r);
        c->u.cd.value.green = to8(col.g);
        c->u.cd.value.blue = to8(col.b);
        c->uu.change_flags |= PF_ChangeFlag_CHANGED_VALUE;
    };

    setFloat(aliris::PARAM_BLUR_RADIUS, p.blurRadiusPx);
    setPopup(aliris::PARAM_APERTURE_SHAPE, static_cast<A_short>(p.apertureShape));
    setInt(aliris::PARAM_BLADES, p.blades);
    setFloat(aliris::PARAM_ROUNDNESS, p.roundness);
    setFloat(aliris::PARAM_ANAMORPHIC_RATIO, p.anamorphicRatio);
    setFloat(aliris::PARAM_SWIRL, p.swirl);
    setFloat(aliris::PARAM_COMA, p.coma);
    setFloat(aliris::PARAM_ASTIGMATISM, p.astigmatism);
    setFloat(aliris::PARAM_CATEYE_VIGNETTE, p.catEyeVignette);
    setFloat(aliris::PARAM_BOKEH_CA, p.bokehCA);
    setFloat(aliris::PARAM_RIM_INTENSITY, p.rimIntensity);
    setFloat(aliris::PARAM_ONION_RINGS, p.onionRings);
    setFloat(aliris::PARAM_DEAKINIZER, p.deakinizer);
    setFloat(aliris::PARAM_BREATHING_AMOUNT, p.breathingAmount);
    setColor(aliris::PARAM_ARCS_COLOR, p.arcsColor);

    // Cinema Optics IDs 69..76 written by lens presets (CinemaScope values or v2 defaults).
    setPopup(aliris::PARAM_PUPIL_PROFILE, static_cast<A_short>(p.pupilProfile));
    setFloat(aliris::PARAM_STREAK_AMOUNT, p.streakAmount);
    setFloat(aliris::PARAM_STREAK_LENGTH, p.streakLength);
    setFloat(aliris::PARAM_GHOST_AMOUNT, p.ghostAmount);
    setFloat(aliris::PARAM_VEIL_AMOUNT, p.veilAmount);
    setFloat(aliris::PARAM_FLARE_THRESHOLD, p.flareThreshold);
    setColor(aliris::PARAM_COATING_TINT, p.coatingTint);
    setFloat(aliris::PARAM_VIGNETTE_STOPS, p.vignetteStops);
}

// Neighborhood radius (in current buffer pixels) needed around the SmartFX output request rect.
// Accounts for CoC blur, anamorphic squeeze, lateral CA, bloom halo, focus breathing scale,
// lens distortion, and swirl/coma displacement.
inline A_long computeBlurPaddingPx(const PF_InData* in_data, const aliris::IrisParams& p,
                                   int refWidth, int refHeight) {
    const double ds = std::max(downsampleX(in_data), downsampleY(in_data));
    const double anamorphic = std::max(0.5, static_cast<double>(p.anamorphicRatio));
    const double aniso = std::max(anamorphic, 1.0 / anamorphic);
    // p.blurRadiusPx and p.lateralCA were already scaled into current-buffer pixels by
    // readIrisParamsFromAE(), so neither is multiplied by the downsample factor again.
    const double baseBlur = std::max(0.0, static_cast<double>(p.blurRadiusPx));
    const double lateralCA = std::max(0.0, static_cast<double>(p.lateralCA));
    const double comaMargin = std::abs(static_cast<double>(p.coma)) * 0.05 * baseBlur;
    const double swirlMargin = std::abs(static_cast<double>(p.swirl)) * 0.15 * baseBlur;
    const double bloomMargin = (p.bloomAmount > 0.0f) ? (baseBlur * 0.5 + 16.0 * ds) : 0.0;
    const double breathScale =
        p.breathingEnabled ? (1.0 + std::abs(static_cast<double>(p.breathingAmount))) : 1.0;
    const double diag = std::hypot(static_cast<double>(std::max(0, refWidth)),
                                   static_cast<double>(std::max(0, refHeight)));
    const double distortMargin = std::abs(static_cast<double>(p.lensDistortion)) * 0.25 * diag;

    const double total =
        (baseBlur * aniso + comaMargin + swirlMargin + bloomMargin) * breathScale + lateralCA +
        distortMargin;
    const double padded = std::ceil(total * 1.25) + 8.0;
    return std::clamp<A_long>(static_cast<A_long>(padded), 0, 4096);
}

}  // namespace aliris_ae

#endif  // ALIRIS_WITH_AE_SDK
