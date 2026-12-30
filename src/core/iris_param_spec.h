#pragma once
// KinoLens for After Effects — Permanent IDs, Popup Strings & Presets (Master-owned contract)

#include "core/iris_types.h"

namespace aliris {

// AE parameter IDs. Note: index 0 in AE params[] is always the implicit input layer.
// All user-visible parameters start at 1 and MUST keep stable numeric IDs.
enum ParamID : int {
    PARAM_INPUT = 0,

    // Top-level globals
    PARAM_UI_LANGUAGE = 1,
    PARAM_LENS_PRESET = 2,

    // Group 1: Lens & Focus
    PARAM_GRP_LENS_START = 3,
    PARAM_DEPTH_SOURCE = 4,
    PARAM_DEPTH_LAYER = 5,
    PARAM_DEPTH_MODE = 6,
    PARAM_FOCUS_DISTANCE = 7,
    PARAM_RACK_FOCUS = 8,
    PARAM_BLUR_RADIUS = 9,
    PARAM_FOCUS_BAND = 10,
    PARAM_DEPTH_GAIN = 11,
    PARAM_DEPTH_BIAS = 12,
    PARAM_FIELD_CURVATURE = 13,
    PARAM_SPREAD_FOREGROUND = 14,
    PARAM_PROTECT_EDGES = 15,
    PARAM_GRP_LENS_END = 16,

    // Group 2: Aperture & Iris
    PARAM_GRP_IRIS_START = 17,
    PARAM_APERTURE_SHAPE = 18,
    PARAM_BLADES = 19,
    PARAM_ROUNDNESS = 20,
    PARAM_BLADE_OPENING = 21,
    PARAM_ROTATION = 22,
    PARAM_BLADE_SOFTNESS = 23,
    PARAM_ROTATION_ON_CLOSE = 24,
    PARAM_APERTURE_MAP_LAYER = 25,
    PARAM_MAP_SCALE = 26,
    PARAM_MAP_ANGLE = 27,
    PARAM_ANAMORPHIC_RATIO = 28,
    PARAM_GRP_IRIS_END = 29,

    // Group 3: Swirl & Aberrations
    PARAM_GRP_ABERRATION_START = 30,
    PARAM_SWIRL = 31,
    PARAM_COMA = 32,
    PARAM_ASTIGMATISM = 33,
    PARAM_CATEYE_VIGNETTE = 34,
    PARAM_BOKEH_CA = 35,
    PARAM_LATERAL_CA = 36,
    PARAM_LENS_DISTORTION = 37,
    PARAM_OPTIC_CENTER = 38,
    PARAM_GRP_ABERRATION_END = 39,

    // Group 4: Focus Breathing
    PARAM_GRP_BREATHING_START = 40,
    PARAM_BREATHING_ENABLE = 41,
    PARAM_BREATHING_AMOUNT = 42,
    PARAM_BREATHING_X = 43,
    PARAM_BREATHING_Y = 44,
    PARAM_FOCUS_NEAR_M = 45,
    PARAM_FOCUS_FAR_M = 46,
    PARAM_GRP_BREATHING_END = 47,

    // Group 5: Bokeh & Finish
    PARAM_GRP_FINISH_START = 48,
    PARAM_HIGHLIGHT_GAIN = 49,
    PARAM_RIM_INTENSITY = 50,
    PARAM_RIM_WIDTH = 51,
    PARAM_IMPRESSION = 52,
    PARAM_ONION_RINGS = 53,
    PARAM_RING_COUNT = 54,
    PARAM_DEAKINIZER = 55,
    PARAM_ARCS_INTENSITY = 56,
    PARAM_ARCS_COLOR = 57,
    PARAM_RING_GLOW = 58,
    PARAM_BLOOM_AMOUNT = 59,
    PARAM_BLOOM_THRESHOLD = 60,
    PARAM_BLOOM_WARMTH = 61,
    PARAM_GRP_FINISH_END = 62,

    // Group 6: Quality & Display
    PARAM_GRP_QUALITY_START = 63,
    PARAM_QUALITY = 64,
    PARAM_DISPLAY_MODE = 65,
    PARAM_MIX = 66,
    PARAM_GRP_QUALITY_END = 67,

    // Group 7: Cinema Optics
    PARAM_GRP_OPTICS_START = 68,
    PARAM_PUPIL_PROFILE = 69,
    PARAM_STREAK_AMOUNT = 70,
    PARAM_STREAK_LENGTH = 71,
    PARAM_GHOST_AMOUNT = 72,
    PARAM_VEIL_AMOUNT = 73,
    PARAM_FLARE_THRESHOLD = 74,
    PARAM_COATING_TINT = 75,
    PARAM_VIGNETTE_STOPS = 76,
    PARAM_GRP_OPTICS_END = 77,

    // Group 8: Film & Framing
    PARAM_GRP_FILM_START = 78,
    PARAM_HALATION_AMOUNT = 79,
    PARAM_HALATION_RADIUS = 80,
    PARAM_GRAIN_AMOUNT = 81,
    PARAM_GRAIN_SIZE = 82,
    PARAM_GRAIN_CHROMA = 83,
    PARAM_GRAIN_SEED = 84,
    PARAM_ROLLOFF = 85,
    PARAM_BLACK_POINT = 86,
    PARAM_BARS_ASPECT = 87,
    PARAM_CUSTOM_ASPECT = 88,
    PARAM_GRP_FILM_END = 89,

    PARAM_COUNT = 90
};

// Static lifetime popup choice strings (AE requires '|' separated, static lifetime, <=31 UTF-8 bytes per item).
namespace popup_choices {
inline constexpr const char* kUILanguage =
    "中英双语 Bilingual|中文|English";
inline constexpr const char* kLensPreset =
    "DoubleGauss 50 标准|Petzval 85 旋焦|Anamorphic 宽银幕|Vintage 35 复古|Custom 自定义|CinemaScope 电影宽幅";
inline constexpr const char* kDepthSource =
    "自动景深 Auto|外部深度层 Depth Layer|Alpha 通道|径向深度 Radial|平面 Flat";
inline constexpr const char* kDepthMode =
    "PositiveZ 近黑远白|NegativeZ 近白远黑|Normalized 0-1|Linear 米制";
inline constexpr const char* kApertureShape =
    "圆形 Round|多边形 Polygon|心形 Heart|星形 Star|五瓣花 Flower|猫眼 Cat-Eye|外部贴图 Map";
inline constexpr const char* kQuality =
    "草稿 Draft 32|预览 Preview 96|标准 Standard 256|最终 Final 768";
inline constexpr const char* kDisplayMode =
    "最终成像 Beauty|深度图 Depth|弥散圆 CoC|光圈预览 Aperture";
inline constexpr const char* kPupilProfile =
    "原始 Native|柔心 Soft|环形 Ring";
inline constexpr const char* kBarsAspect =
    "关闭 Off|1.85:1|2.00:1|2.39:1|2.76:1|自定义 Custom";
}  // namespace popup_choices

inline int samplesForQuality(QualityLevel q) {
    switch (q) {
        case QualityLevel::Draft: return 32;
        case QualityLevel::Preview: return 96;
        case QualityLevel::Standard: return 256;
        case QualityLevel::Final: return 768;
    }
    return 96;
}

// Apply optical preset defaults onto IrisParams when user selects a non-Custom preset.
// Only touches optical character knobs (preserves user's UI language, depth source/layer,
// quality, display mode, and mix).
inline void applyLensPreset(LensPreset preset, IrisParams& p) {
    p.lensPreset = preset;
    switch (preset) {
        case LensPreset::DoubleGauss50:
            p.blurRadiusPx = 28.0f;
            p.apertureShape = ApertureShape::Polygon;
            p.blades = 7;
            p.roundness = 0.45f;
            p.anamorphicRatio = 1.0f;
            p.swirl = 0.15f;
            p.coma = 2.0f;
            p.astigmatism = 0.0f;
            p.catEyeVignette = 0.2f;
            p.bokehCA = 0.15f;
            p.rimIntensity = 0.35f;
            p.onionRings = 0.12f;
            p.deakinizer = 0.0f;
            p.breathingAmount = 0.25f;
            break;
        case LensPreset::Petzval85:
            p.blurRadiusPx = 36.0f;
            p.apertureShape = ApertureShape::Round;
            p.roundness = 1.0f;
            p.anamorphicRatio = 1.0f;
            p.swirl = 1.35f;
            p.coma = 12.0f;
            p.astigmatism = 8.0f;
            p.catEyeVignette = 0.55f;
            p.bokehCA = 0.35f;
            p.rimIntensity = 0.85f;
            p.onionRings = 0.05f;
            p.deakinizer = 0.35f;
            p.breathingAmount = 0.45f;
            break;
        case LensPreset::CinemaScope:
        case LensPreset::Anamorphic40:
            p.blurRadiusPx = 32.0f;
            p.apertureShape = ApertureShape::Round;
            p.anamorphicRatio = 2.0f;
            p.swirl = 0.0f;
            p.coma = 6.0f;
            p.astigmatism = 14.0f;
            p.catEyeVignette = 0.3f;
            p.bokehCA = 0.45f;
            p.rimIntensity = 0.6f;
            p.onionRings = 0.0f;
            p.deakinizer = 0.2f;
            p.arcsColor = {0.35f, 0.72f, 1.0f};
            p.breathingAmount = 0.4f;
            break;
        case LensPreset::VintagePrime35:
            p.blurRadiusPx = 24.0f;
            p.apertureShape = ApertureShape::Polygon;
            p.blades = 5;
            p.roundness = 0.15f;
            p.anamorphicRatio = 1.0f;
            p.swirl = 0.85f;
            p.coma = 18.0f;
            p.astigmatism = -10.0f;
            p.catEyeVignette = 0.45f;
            p.bokehCA = 0.6f;
            p.rimIntensity = 0.95f;
            p.onionRings = 0.3f;
            p.deakinizer = 0.25f;
            p.breathingAmount = 0.5f;
            break;
        case LensPreset::Custom:
        default:
            return;
    }

    // Restore neutral v2 optics when switching back to any v1 lens. Film stays independent.
    const IrisParams defaults{};
    const bool scope = preset == LensPreset::CinemaScope;
    p.pupilProfile = scope ? PupilProfile::Soft : defaults.pupilProfile;
    p.streakAmount = scope ? 0.35f : defaults.streakAmount;
    p.streakLength = scope ? 0.22f : defaults.streakLength;
    p.ghostAmount = scope ? 0.08f : defaults.ghostAmount;
    p.veilAmount = scope ? 0.04f : defaults.veilAmount;
    p.flareThreshold = defaults.flareThreshold;
    p.coatingTint = defaults.coatingTint;
    p.vignetteStops = scope ? 0.7f : defaults.vignetteStops;
}

}  // namespace aliris
