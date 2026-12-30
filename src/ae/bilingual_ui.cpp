// KinoLens for After Effects — Trilingual Effect Controls UI & Dynamic Graying
#include "ae/bilingual_ui.h"

#include <cstring>

#ifdef ALIRIS_WITH_AE_SDK
#include "AE_EffectSuites.h"
#endif

namespace aliris_ui {
namespace {

// PF_MAX_EFFECT_PARAM_NAME_LEN == 31 in AE_Effect.h; kept as a literal here so the
// table stays compile-time checked in host-only builds without the AE SDK.
constexpr size_t kMaxParamNameBytes = 31;

#ifdef ALIRIS_WITH_AE_SDK
static_assert(PF_MAX_EFFECT_PARAM_NAME_LEN == kMaxParamNameBytes,
              "AE param name length assumption changed");
#endif

struct TrilingualName {
    const char* bilingual;
    const char* chinese;
    const char* english;
};

constexpr bool isGroupEndParam(aliris::ParamID id) {
    switch (id) {
        case aliris::PARAM_GRP_LENS_END:
        case aliris::PARAM_GRP_IRIS_END:
        case aliris::PARAM_GRP_ABERRATION_END:
        case aliris::PARAM_GRP_BREATHING_END:
        case aliris::PARAM_GRP_FINISH_END:
        case aliris::PARAM_GRP_QUALITY_END:
        case aliris::PARAM_GRP_OPTICS_END:
        case aliris::PARAM_GRP_FILM_END:
            return true;
        default:
            return false;
    }
}

// Indexed directly by aliris::ParamID (0 .. PARAM_COUNT - 1).
// Entry order MUST match the ParamID enum in core/iris_param_spec.h.
constexpr TrilingualName kParamNames[aliris::PARAM_COUNT] = {
    {"", "", ""},                                                    // 0  PARAM_INPUT
    // Top-level globals
    {"界面语言 / UI Language", "界面语言", "UI Language"},            // 1  PARAM_UI_LANGUAGE
    {"镜头预设 / Lens Preset", "镜头预设", "Lens Preset"},            // 2  PARAM_LENS_PRESET
    // Group 1: Lens & Focus
    {"镜头与对焦 / Lens & Focus", "镜头与对焦", "Lens & Focus"},      // 3  PARAM_GRP_LENS_START
    {"深度来源 / Depth Source", "深度来源", "Depth Source"},          // 4  PARAM_DEPTH_SOURCE
    {"深度图层 / Depth Layer", "深度图层", "Depth Layer"},            // 5  PARAM_DEPTH_LAYER
    {"深度模式 / Depth Mode", "深度模式", "Depth Mode"},              // 6  PARAM_DEPTH_MODE
    {"对焦距离 / Focus Dist", "对焦距离 (m)", "Focus Distance (m)"},  // 7  PARAM_FOCUS_DISTANCE
    {"焦点位置 / Rack Focus", "焦点位置", "Rack Focus"},              // 8  PARAM_RACK_FOCUS
    {"虚化半径 / Blur Radius", "虚化半径 (px)", "Blur Radius (px)"},  // 9  PARAM_BLUR_RADIUS
    {"清晰范围 / Focus Band", "清晰范围", "Focus Band"},              // 10 PARAM_FOCUS_BAND
    {"深度增益 / Depth Gain", "深度增益", "Depth Gain"},              // 11 PARAM_DEPTH_GAIN
    {"深度偏移 / Depth Bias", "深度偏移", "Depth Bias"},              // 12 PARAM_DEPTH_BIAS
    {"像场弯曲 / Field Curve", "像场弯曲", "Field Curvature"},        // 13 PARAM_FIELD_CURVATURE
    {"前景扩散 / Spread FG", "前景扩散", "Spread Foreground"},        // 14 PARAM_SPREAD_FOREGROUND
    {"边缘保护 / Protect Edge", "边缘保护", "Protect Edges"},         // 15 PARAM_PROTECT_EDGES
    {"", "", ""},                                                    // 16 PARAM_GRP_LENS_END
    // Group 2: Aperture & Iris
    {"光圈与叶片 / Aperture", "光圈与叶片", "Aperture & Iris"},       // 17 PARAM_GRP_IRIS_START
    {"光圈形状 / Iris Shape", "光圈形状", "Aperture Shape"},          // 18 PARAM_APERTURE_SHAPE
    {"叶片数量 / Blades", "叶片数量", "Blade Count"},                 // 19 PARAM_BLADES
    {"叶片圆度 / Roundness", "叶片圆度", "Blade Roundness"},          // 20 PARAM_ROUNDNESS
    {"光圈开孔 / Opening", "光圈开孔", "Aperture Opening"},           // 21 PARAM_BLADE_OPENING
    {"光圈旋转 / Rotation", "光圈旋转", "Aperture Rotation"},         // 22 PARAM_ROTATION
    {"叶片柔化 / Blade Soft", "叶片柔化", "Blade Softness"},          // 23 PARAM_BLADE_SOFTNESS
    {"收缩旋转 / Close Twist", "收缩旋转", "Rotation on Close"},      // 24 PARAM_ROTATION_ON_CLOSE
    {"光圈贴图 / Aperture Map", "光圈贴图", "Aperture Map Layer"},    // 25 PARAM_APERTURE_MAP_LAYER
    {"贴图缩放 / Map Scale", "贴图缩放", "Map Scale"},                // 26 PARAM_MAP_SCALE
    {"贴图角度 / Map Angle", "贴图角度", "Map Angle"},                // 27 PARAM_MAP_ANGLE
    {"变形宽银幕 / Anamorphic", "变形宽银幕", "Anamorphic Ratio"},    // 28 PARAM_ANAMORPHIC_RATIO
    {"", "", ""},                                                    // 29 PARAM_GRP_IRIS_END
    // Group 3: Swirl & Aberrations
    {"旋焦与像差 / Aberration", "旋焦与像差", "Swirl & Aberrations"}, // 30 PARAM_GRP_ABERRATION_START
    {"旋焦强度 / Swirl", "旋焦强度", "Swirl Strength"},               // 31 PARAM_SWIRL
    {"彗差 / Coma", "彗差", "Coma"},                                  // 32 PARAM_COMA
    {"像散 / Astigmatism", "像散", "Astigmatism"},                    // 33 PARAM_ASTIGMATISM
    {"口径蚀 / Cat-Eye", "口径蚀", "Cat-Eye Vignette"},               // 34 PARAM_CATEYE_VIGNETTE
    {"焦外色差 / Bokeh CA", "焦外色差", "Bokeh CA"},                  // 35 PARAM_BOKEH_CA
    {"倍率色差 / Lateral CA", "倍率色差", "Lateral CA"},              // 36 PARAM_LATERAL_CA
    {"镜头畸变 / Distortion", "镜头畸变", "Lens Distortion"},         // 37 PARAM_LENS_DISTORTION
    {"光学中心 / Optic Center", "光学中心", "Optical Center"},        // 38 PARAM_OPTIC_CENTER
    {"", "", ""},                                                    // 39 PARAM_GRP_ABERRATION_END
    // Group 4: Focus Breathing
    {"对焦呼吸 / Breathing", "对焦呼吸", "Focus Breathing"},          // 40 PARAM_GRP_BREATHING_START
    {"启用呼吸 / Enable Breath", "启用对焦呼吸", "Enable Breathing"}, // 41 PARAM_BREATHING_ENABLE
    {"呼吸强度 / Breath Amt", "呼吸强度", "Breathing Amount"},        // 42 PARAM_BREATHING_AMOUNT
    {"水平呼吸 / Breath X", "水平呼吸", "Breathing X"},               // 43 PARAM_BREATHING_X
    {"垂直呼吸 / Breath Y", "垂直呼吸", "Breathing Y"},               // 44 PARAM_BREATHING_Y
    {"近焦基准 / Near Ref(m)", "近焦基准 (m)", "Near Ref (m)"},       // 45 PARAM_FOCUS_NEAR_M
    {"远焦基准 / Far Ref(m)", "远焦基准 (m)", "Far Ref (m)"},         // 46 PARAM_FOCUS_FAR_M
    {"", "", ""},                                                    // 47 PARAM_GRP_BREATHING_END
    // Group 5: Bokeh & Finish
    {"光斑与质感 / Bokeh Finish", "光斑与质感", "Bokeh & Finish"},    // 48 PARAM_GRP_FINISH_START
    {"高光增益 / Highlight", "高光增益", "Highlight Gain"},           // 49 PARAM_HIGHLIGHT_GAIN
    {"边缘亮环 / Rim Light", "边缘亮环", "Rim Intensity"},            // 50 PARAM_RIM_INTENSITY
    {"亮环宽度 / Rim Width", "亮环宽度", "Rim Width"},                // 51 PARAM_RIM_WIDTH
    {"前后焦反转 / Impression", "前后焦反转", "Front/Back Impression"}, // 52 PARAM_IMPRESSION
    {"洋葱圈 / Onion Rings", "洋葱圈", "Onion Rings"},                // 53 PARAM_ONION_RINGS
    {"圈数 / Ring Count", "洋葱圈数", "Ring Count"},                  // 54 PARAM_RING_COUNT
    {"边缘形变 / Deakinizer", "边缘形变", "Deakinizer"},              // 55 PARAM_DEAKINIZER
    {"弧形光纹 / Arcs", "弧形光纹", "Arcs Intensity"},                // 56 PARAM_ARCS_INTENSITY
    {"光纹色彩 / Arcs Color", "光纹色彩", "Arcs Color"},              // 57 PARAM_ARCS_COLOR
    {"彩色光环 / Ring Glow", "彩色光环", "Ring Glow"},                // 58 PARAM_RING_GLOW
    {"高光柔光 / Bloom", "高光柔光", "Bloom Amount"},                 // 59 PARAM_BLOOM_AMOUNT
    {"柔光阈值 / Threshold", "柔光阈值", "Bloom Threshold"},          // 60 PARAM_BLOOM_THRESHOLD
    {"柔光色温 / Warmth", "柔光色温", "Bloom Warmth"},                // 61 PARAM_BLOOM_WARMTH
    {"", "", ""},                                                    // 62 PARAM_GRP_FINISH_END
    // Group 6: Quality & Display
    {"画质与显示 / Quality", "画质与显示", "Quality & Display"},      // 63 PARAM_GRP_QUALITY_START
    {"采样精度 / Quality", "采样精度", "Sampling Quality"},           // 64 PARAM_QUALITY
    {"显示模式 / Display", "显示模式", "Display Mode"},               // 65 PARAM_DISPLAY_MODE
    {"效果混合 / Mix %", "效果混合", "Mix %"},                        // 66 PARAM_MIX
    {"", "", ""},                                                    // 67 PARAM_GRP_QUALITY_END
    // Group 7: Cinema Optics (names verbatim from work/v2_architecture.md appendix)
    {"电影光学 / Cinema Optics", "电影光学", "Cinema Optics"},        // 68 PARAM_GRP_OPTICS_START
    {"光瞳分布 / Pupil Profile", "光瞳分布", "Pupil Profile"},        // 69 PARAM_PUPIL_PROFILE
    {"横向光芒 / Streak", "横向光芒", "Streak Amount"},              // 70 PARAM_STREAK_AMOUNT
    {"光芒长度 / Length", "光芒长度", "Streak Length"},              // 71 PARAM_STREAK_LENGTH
    {"镜片鬼影 / Ghosts", "镜片鬼影", "Ghost Amount"},               // 72 PARAM_GHOST_AMOUNT
    {"雾状眩光 / Veil", "雾状眩光", "Veiling Glare"},                // 73 PARAM_VEIL_AMOUNT
    {"眩光阈值 / Threshold", "眩光阈值", "Flare Threshold"},         // 74 PARAM_FLARE_THRESHOLD
    {"镀膜颜色 / Coating", "镀膜颜色", "Coating Tint"},              // 75 PARAM_COATING_TINT
    {"暗角档数 / Vignette", "暗角档数", "Vignette (EV)"},            // 76 PARAM_VIGNETTE_STOPS
    {"", "", ""},                                                    // 77 PARAM_GRP_OPTICS_END
    // Group 8: Film & Framing
    {"胶片与画幅 / Film & Frame", "胶片与画幅", "Film & Framing"},    // 78 PARAM_GRP_FILM_START
    {"胶片光晕 / Halation", "胶片光晕", "Halation"},                 // 79 PARAM_HALATION_AMOUNT
    {"光晕半径 / Halo Radius", "光晕半径", "Halo Radius (px)"},      // 80 PARAM_HALATION_RADIUS
    {"胶片颗粒 / Grain", "胶片颗粒", "Grain Amount"},                // 81 PARAM_GRAIN_AMOUNT
    {"颗粒大小 / Grain Size", "颗粒大小", "Grain Size (px)"},        // 82 PARAM_GRAIN_SIZE
    {"颗粒色度 / Chroma", "颗粒色度", "Grain Chroma"},               // 83 PARAM_GRAIN_CHROMA
    {"颗粒种子 / Seed", "颗粒种子", "Grain Seed"},                   // 84 PARAM_GRAIN_SEED
    {"高光压缩 / Rolloff", "高光压缩", "Highlight Rolloff"},         // 85 PARAM_ROLLOFF
    {"黑场基准 / Black Point", "黑场基准", "Black Point"},           // 86 PARAM_BLACK_POINT
    {"画幅遮幅 / Letterbox", "画幅遮幅", "Letterbox"},               // 87 PARAM_BARS_ASPECT
    {"自定宽高比 / Aspect", "自定宽高比", "Custom Aspect"},          // 88 PARAM_CUSTOM_ASPECT
    {"", "", ""},                                                    // 89 PARAM_GRP_FILM_END
};

constexpr size_t cstrLen(const char* s) {
    size_t n = 0;
    while (s[n] != '\0') {
        ++n;
    }
    return n;
}

constexpr bool cstrEq(const char* a, const char* b) {
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return false;
        }
        ++i;
    }
    return a[i] == b[i];
}

constexpr bool isUtf8Continuation(unsigned char b) {
    return (b & 0xC0u) == 0x80u;
}

// Strict RFC 3629 UTF-8 codepoint validator: returns the sequence length (1..4) of the
// codepoint at `s`, or 0 if the bytes do not form a well-formed UTF-8 scalar value within
// `maxBytes`. Rejects stray continuation bytes, overlong encodings (0xC0..0xC1,
// 0xE0 0x80..0x9F, 0xF0 0x80..0x8F), UTF-16 surrogates (0xED 0xA0..0xBF), codepoints
// above U+10FFFF (0xF4 0x90..0xBF and 0xF5..0xFF), and truncated sequences.
// Continuation bytes are inspected sequentially, so evaluation always stops at the first
// NUL byte and never reads past the terminating NUL of `s`.
constexpr size_t validUtf8SequenceLength(const char* s, size_t maxBytes) {
    if (maxBytes == 0) return 0;
    const unsigned char c = static_cast<unsigned char>(s[0]);
    if (c == 0) return 0;
    if (c < 0x80u) return 1;
    if (c >= 0xC2u && c <= 0xDFu) {
        if (maxBytes < 2 || !isUtf8Continuation(static_cast<unsigned char>(s[1]))) return 0;
        return 2;
    }
    if (c >= 0xE0u && c <= 0xEFu) {
        if (maxBytes < 3) return 0;
        const unsigned char b1 = static_cast<unsigned char>(s[1]);
        if (!isUtf8Continuation(b1)) return 0;
        if (c == 0xE0u && b1 < 0xA0u) return 0;   // overlong 3-byte
        if (c == 0xEDu && b1 >= 0xA0u) return 0;  // UTF-16 surrogate U+D800..U+DFFF
        if (!isUtf8Continuation(static_cast<unsigned char>(s[2]))) return 0;
        return 3;
    }
    if (c >= 0xF0u && c <= 0xF4u) {
        if (maxBytes < 4) return 0;
        const unsigned char b1 = static_cast<unsigned char>(s[1]);
        if (!isUtf8Continuation(b1)) return 0;
        if (c == 0xF0u && b1 < 0x90u) return 0;   // overlong 4-byte
        if (c == 0xF4u && b1 >= 0x90u) return 0;  // > U+10FFFF
        if (!isUtf8Continuation(static_cast<unsigned char>(s[2]))) return 0;
        if (!isUtf8Continuation(static_cast<unsigned char>(s[3]))) return 0;
        return 4;
    }
    return 0;
}

constexpr bool isValidUtf8Literal(const char* s) {
    const size_t len = cstrLen(s);
    size_t i = 0;
    while (i < len) {
        const size_t cpLen = validUtf8SequenceLength(s + i, len - i);
        if (cpLen == 0) return false;
        i += cpLen;
    }
    return true;
}

constexpr const char* nameForLangIndex(const TrilingualName& e, int langIdx) {
    return (langIdx == 0) ? e.bilingual : ((langIdx == 1) ? e.chinese : e.english);
}

constexpr bool tableIsCompleteAndFits() {
    if (cstrLen(kParamNames[aliris::PARAM_INPUT].bilingual) != 0 ||
        cstrLen(kParamNames[aliris::PARAM_INPUT].chinese) != 0 ||
        cstrLen(kParamNames[aliris::PARAM_INPUT].english) != 0) {
        return false;
    }
    for (int i = 1; i < aliris::PARAM_COUNT; ++i) {
        const TrilingualName& entry = kParamNames[i];
        if (cstrLen(entry.bilingual) > kMaxParamNameBytes) return false;
        if (cstrLen(entry.chinese) > kMaxParamNameBytes) return false;
        if (cstrLen(entry.english) > kMaxParamNameBytes) return false;
        if (!isValidUtf8Literal(entry.bilingual) ||
            !isValidUtf8Literal(entry.chinese) ||
            !isValidUtf8Literal(entry.english)) {
            return false;
        }
        const bool empty = (cstrLen(entry.bilingual) == 0 ||
                            cstrLen(entry.chinese) == 0 ||
                            cstrLen(entry.english) == 0);
        if (isGroupEndParam(static_cast<aliris::ParamID>(i)) != empty) {
            return false;
        }
    }
    return true;
}

// Every named parameter (including the 8 group topics) must have a unique label within
// each UI language so no two controls in Effect Controls ever collide.
constexpr bool tableHasUniqueNames() {
    for (int langIdx = 0; langIdx < 3; ++langIdx) {
        for (int i = 1; i < aliris::PARAM_COUNT; ++i) {
            if (isGroupEndParam(static_cast<aliris::ParamID>(i))) continue;
            const char* a = nameForLangIndex(kParamNames[i], langIdx);
            for (int j = i + 1; j < aliris::PARAM_COUNT; ++j) {
                if (isGroupEndParam(static_cast<aliris::ParamID>(j))) continue;
                if (cstrEq(a, nameForLangIndex(kParamNames[j], langIdx))) {
                    return false;
                }
            }
        }
    }
    return true;
}

static_assert(tableIsCompleteAndFits(),
              "Every non-GROUP_END param needs valid UTF-8 bilingual/Chinese/English names <= 31 bytes");
static_assert(tableHasUniqueNames(),
              "Parameter names must be pairwise distinct in Bilingual, Chinese, and English");

// Sentinel checks guarding against row misalignment with ParamID.
static_assert(cstrEq(kParamNames[aliris::PARAM_UI_LANGUAGE].english, "UI Language"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_GRP_LENS_START].english, "Lens & Focus"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_PROTECT_EDGES].english, "Protect Edges"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_GRP_IRIS_START].english, "Aperture & Iris"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_ANAMORPHIC_RATIO].english, "Anamorphic Ratio"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_GRP_ABERRATION_START].english, "Swirl & Aberrations"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_OPTIC_CENTER].english, "Optical Center"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_GRP_BREATHING_START].english, "Focus Breathing"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_FOCUS_FAR_M].english, "Far Ref (m)"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_GRP_FINISH_START].english, "Bokeh & Finish"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_BLOOM_WARMTH].english, "Bloom Warmth"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_GRP_QUALITY_START].english, "Quality & Display"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_MIX].english, "Mix %"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_GRP_OPTICS_START].english, "Cinema Optics"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_PUPIL_PROFILE].bilingual, "光瞳分布 / Pupil Profile"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_STREAK_AMOUNT].english, "Streak Amount"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_VEIL_AMOUNT].english, "Veiling Glare"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_COATING_TINT].chinese, "镀膜颜色"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_VIGNETTE_STOPS].bilingual, "暗角档数 / Vignette"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_GRP_FILM_START].bilingual, "胶片与画幅 / Film & Frame"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_HALATION_RADIUS].english, "Halo Radius (px)"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_GRAIN_AMOUNT].bilingual, "胶片颗粒 / Grain"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_BARS_ASPECT].english, "Letterbox"), "table misaligned");
static_assert(cstrEq(kParamNames[aliris::PARAM_CUSTOM_ASPECT].chinese, "自定宽高比"), "table misaligned");

static_assert(cstrLen(kParamNames[aliris::PARAM_GRP_OPTICS_START].bilingual) == 28, "appendix byte count");
static_assert(cstrLen(kParamNames[aliris::PARAM_GRP_FILM_START].bilingual) == 30, "appendix byte count");

}  // namespace

void fitUtf8ParamName(const char* src, char* outBuf, size_t outBufSize) {
    if (outBuf == nullptr || outBufSize == 0) {
        return;
    }
    if (src == nullptr) {
        outBuf[0] = '\0';
        return;
    }

    const size_t maxCopy = outBufSize - 1;
    size_t i = 0;
    while (i < maxCopy && src[i] != '\0') {
        const size_t cpLen = validUtf8SequenceLength(src + i, maxCopy - i);
        if (cpLen == 0) {
            break;
        }
        i += cpLen;
    }

    if (i > 0 && outBuf != src) {
        std::memmove(outBuf, src, i);
    }
    outBuf[i] = '\0';
}

const char* getParamName(aliris::ParamID id, aliris::UILanguage lang) {
    const int idx = static_cast<int>(id);
    if (idx <= aliris::PARAM_INPUT || idx >= aliris::PARAM_COUNT) {
        return "";
    }
    const TrilingualName& entry = kParamNames[idx];
    switch (lang) {
        case aliris::UILanguage::Chinese:
            return entry.chinese;
        case aliris::UILanguage::English:
            return entry.english;
        case aliris::UILanguage::Bilingual:
        default:
            return entry.bilingual;
    }
}

// Each rule below mirrors where the frozen core actually reads the parameter, so a control is
// grayed out only when changing it cannot affect the rendered frame.
bool isParamDisabled(aliris::ParamID id, const aliris::IrisParams& params) {
    const bool isLinearMeters = (params.depthMode == aliris::DepthMode::LinearMeters);
    const bool isBeauty = (params.displayMode == aliris::DisplayMode::Beauty);
    // Appendix L: any of IDs 70, 72, 73 positive. Written with `>` so NaN never enables.
    const bool flareDriversPositive = (params.streakAmount > 0.0f ||
                                       params.ghostAmount > 0.0f ||
                                       params.veilAmount > 0.0f);
    switch (id) {
        // Only DEPTH_LAYER needs an External Layer source. DEPTH_MODE stays enabled for every
        // source: NegativeZ inverts any source (depth_focus.cpp) and LinearMeters switches the
        // focal plane to focusDistanceM for every source (depth_focus.cpp, breathing.cpp).
        case aliris::PARAM_DEPTH_LAYER:
            return params.depthSource != aliris::DepthSource::ExternalLayer;

        // Focal-plane selector is strictly mode-exclusive in both depth_focus.cpp and
        // breathing.cpp: LinearMeters reads focusDistanceM, all other modes read rackFocus.
        case aliris::PARAM_FOCUS_DISTANCE:
            return !isLinearMeters;

        case aliris::PARAM_RACK_FOCUS:
            return isLinearMeters;

        case aliris::PARAM_BLADES:
        case aliris::PARAM_ROUNDNESS:
            return params.apertureShape != aliris::ApertureShape::Polygon;

        case aliris::PARAM_APERTURE_MAP_LAYER:
        case aliris::PARAM_MAP_SCALE:
        case aliris::PARAM_MAP_ANGLE:
            return params.apertureShape != aliris::ApertureShape::CustomMap;

        case aliris::PARAM_BREATHING_AMOUNT:
        case aliris::PARAM_BREATHING_X:
        case aliris::PARAM_BREATHING_Y:
            return !params.breathingEnabled;

        // Near/Far reference distances also drive normalizeLinearMeters() for the focal plane
        // whenever depthMode == LinearMeters, even with focus breathing turned off.
        case aliris::PARAM_FOCUS_NEAR_M:
        case aliris::PARAM_FOCUS_FAR_M:
            return !params.breathingEnabled && !isLinearMeters;

        // Written as !(x > eps) rather than (x <= eps) so a NaN driver also disables the
        // dependent knob (IEEE-754 makes (NaN <= eps) false). Identical for finite values.
        case aliris::PARAM_RIM_WIDTH:
            return !(params.rimIntensity > 0.001f);

        case aliris::PARAM_RING_COUNT:
            return !(params.onionRings > 0.001f);

        case aliris::PARAM_ARCS_COLOR:
            return !(params.arcsIntensity > 0.001f);

        case aliris::PARAM_BLOOM_THRESHOLD:
        case aliris::PARAM_BLOOM_WARMTH:
            return !(params.bloomAmount > 0.001f);

        // ---- Group 7 & 8 appendix Enabled column ----
        // Every new value control also requires Beauty display mode; topics 68/78 stay
        // navigable in every display mode. NaN drivers never enable a dependent control.
        case aliris::PARAM_PUPIL_PROFILE:
            return !isBeauty || !(params.blurRadiusPx > 0.01f);

        case aliris::PARAM_STREAK_AMOUNT:
        case aliris::PARAM_GHOST_AMOUNT:
        case aliris::PARAM_VEIL_AMOUNT:
        case aliris::PARAM_VIGNETTE_STOPS:
            return !isBeauty;

        case aliris::PARAM_STREAK_LENGTH:
            return !isBeauty || !(params.streakAmount > 0.0f);

        case aliris::PARAM_FLARE_THRESHOLD:
        case aliris::PARAM_COATING_TINT:
            return !isBeauty || !flareDriversPositive;

        case aliris::PARAM_HALATION_AMOUNT:
            return !isBeauty;

        case aliris::PARAM_HALATION_RADIUS:
            return !isBeauty || !(params.halationAmount > 0.0f);

        case aliris::PARAM_GRAIN_AMOUNT:
        case aliris::PARAM_ROLLOFF:
        case aliris::PARAM_BLACK_POINT:
        case aliris::PARAM_BARS_ASPECT:
            return !isBeauty;

        case aliris::PARAM_GRAIN_SIZE:
        case aliris::PARAM_GRAIN_CHROMA:
        case aliris::PARAM_GRAIN_SEED:
            return !isBeauty || !(params.grainAmount > 0.0f);

        case aliris::PARAM_CUSTOM_ASPECT:
            return !isBeauty || params.barsAspect != aliris::BarsAspect::Custom;

        default:
            return false;
    }
}

#ifdef ALIRIS_WITH_AE_SDK
PF_Err applyBilingualParamUI(PF_InData* in_data, PF_ParamDef* params[], const aliris::IrisParams& currentParams) {
    if (in_data == nullptr || in_data->pica_basicP == nullptr || in_data->effect_ref == nullptr ||
        params == nullptr) {
        return PF_Err_NONE;
    }

    const void* rawSuite = nullptr;
    const SPErr spErr = in_data->pica_basicP->AcquireSuite(
        kPFParamUtilsSuite, kPFParamUtilsSuiteVersion1, &rawSuite);
    if (spErr != kSPNoError || rawSuite == nullptr) {
        return static_cast<PF_Err>(spErr);
    }
    const PF_ParamUtilsSuite1* suite = reinterpret_cast<const PF_ParamUtilsSuite1*>(rawSuite);
    if (suite->PF_UpdateParamUI == nullptr) {
        in_data->pica_basicP->ReleaseSuite(kPFParamUtilsSuite, kPFParamUtilsSuiteVersion1);
        return PF_Err_NONE;
    }

    PF_Err firstErr = PF_Err_NONE;
    for (int idx = aliris::PARAM_UI_LANGUAGE; idx < aliris::PARAM_COUNT; ++idx) {
        const aliris::ParamID id = static_cast<aliris::ParamID>(idx);
        if (params[idx] == nullptr || isGroupEndParam(id) || params[idx]->param_type == PF_Param_GROUP_END) {
            continue;
        }

        PF_ParamDef copy = *params[idx];
        fitUtf8ParamName(getParamName(id, currentParams.uiLanguage), copy.name, sizeof(copy.name));

        if (isParamDisabled(id, currentParams)) {
            copy.ui_flags |= static_cast<PF_ParamUIFlags>(PF_PUI_DISABLED);
        } else {
            copy.ui_flags &= ~static_cast<PF_ParamUIFlags>(PF_PUI_DISABLED);
        }

        // Do NOT touch copy.u.pd.u.namesptr (popup choices) or copy.u.bd.u.nameptr
        // (checkbox label): After Effects owns and frees those pointers.

        const PF_Err callErr = suite->PF_UpdateParamUI(in_data->effect_ref, idx, &copy);
        if (firstErr == PF_Err_NONE && callErr != PF_Err_NONE) {
            firstErr = callErr;
        }
    }

    in_data->pica_basicP->ReleaseSuite(kPFParamUtilsSuite, kPFParamUtilsSuiteVersion1);
    return firstErr;
}
#endif

}  // namespace aliris_ui
