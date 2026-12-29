// CineIris — Seat 8 (bilingual-ui) + Squad 2 (ae-params-ui) + Squad 4 (bilingual-spec-audit) unit tests.
// Pure C++17, compiled WITHOUT -DALIRIS_WITH_AE_SDK. Links only against src/ae/bilingual_ui.cpp;
// ae/ae_params.h contributes its SDK-independent parameter helpers.

#include "ae/ae_params.h"
#include "ae/bilingual_ui.h"
#include "test_helpers.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr size_t kAeMaxParamNameBytes = 31;
constexpr size_t kAeParamNameBufSize = kAeMaxParamNameBytes + 1;  // 32

bool isGroupEndParam(aliris::ParamID id) {
    switch (id) {
        case aliris::PARAM_GRP_LENS_END:
        case aliris::PARAM_GRP_IRIS_END:
        case aliris::PARAM_GRP_ABERRATION_END:
        case aliris::PARAM_GRP_BREATHING_END:
        case aliris::PARAM_GRP_FINISH_END:
        case aliris::PARAM_GRP_QUALITY_END:
            return true;
        default:
            return false;
    }
}

// Strict UTF-8 validator: rejects truncated sequences, stray continuation bytes,
// overlong encodings, UTF-16 surrogates, and codepoints > U+10FFFF.
// Never reads past the terminating NUL byte.
bool isValidUtf8(const char* s) {
    if (s == nullptr) return false;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
    while (*p != 0) {
        if (*p < 0x80) {
            ++p;
        } else if ((*p & 0xE0) == 0xC0) {
            if (*p < 0xC2) return false;  // overlong 2-byte
            if (p[1] == 0 || (p[1] & 0xC0) != 0x80) return false;
            p += 2;
        } else if ((*p & 0xF0) == 0xE0) {
            if (p[1] == 0 || (p[1] & 0xC0) != 0x80) return false;
            if (p[2] == 0 || (p[2] & 0xC0) != 0x80) return false;
            if (*p == 0xE0 && p[1] < 0xA0) return false;  // overlong 3-byte
            if (*p == 0xED && p[1] >= 0xA0) return false;  // surrogate range
            p += 3;
        } else if ((*p & 0xF8) == 0xF0) {
            if (*p > 0xF4) return false;  // > U+10FFFF
            if (p[1] == 0 || (p[1] & 0xC0) != 0x80) return false;
            if (p[2] == 0 || (p[2] & 0xC0) != 0x80) return false;
            if (p[3] == 0 || (p[3] & 0xC0) != 0x80) return false;
            if (*p == 0xF0 && p[1] < 0x90) return false;  // overlong 4-byte
            if (*p == 0xF4 && p[1] >= 0x90) return false;  // > U+10FFFF
            p += 4;
        } else {
            return false;  // stray continuation byte or invalid lead byte
        }
    }
    return true;
}

size_t countUtf8Codepoints(const char* s) {
    size_t count = 0;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p != 0; ++p) {
        if ((*p & 0xC0) != 0x80) {
            ++count;
        }
    }
    return count;
}

void testAllParamNames() {
    const aliris::UILanguage langs[3] = {
        aliris::UILanguage::Bilingual,
        aliris::UILanguage::Chinese,
        aliris::UILanguage::English,
    };

    size_t maxBytes[3] = {0, 0, 0};
    int namedParams = 0;
    int groupEndParams = 0;

    for (int idx = aliris::PARAM_UI_LANGUAGE; idx <= aliris::PARAM_GRP_QUALITY_END; ++idx) {
        const aliris::ParamID id = static_cast<aliris::ParamID>(idx);
        const bool isEnd = isGroupEndParam(id);
        if (isEnd) {
            ++groupEndParams;
        } else {
            ++namedParams;
        }

        for (int li = 0; li < 3; ++li) {
            const char* name = aliris_ui::getParamName(id, langs[li]);
            CHECK(name != nullptr);
            if (name == nullptr) continue;

            const size_t len = std::strlen(name);
            if (len > maxBytes[li]) maxBytes[li] = len;

            CHECK(len <= kAeMaxParamNameBytes);
            CHECK(isValidUtf8(name));
            if (!isEnd) {
                CHECK(len > 0);
            } else {
                CHECK(len == 0);
            }

            // Must survive copying into an AE PF_ParamDef::name[32] buffer untouched.
            char aeName[kAeParamNameBufSize];
            std::memset(aeName, 0x7F, sizeof(aeName));
            aliris_ui::fitUtf8ParamName(name, aeName, sizeof(aeName));
            CHECK(std::strcmp(aeName, name) == 0);
            CHECK(std::strlen(aeName) <= kAeMaxParamNameBytes);
            CHECK(isValidUtf8(aeName));
        }
    }

    // 67 IDs total: 6 GROUP_END markers + 61 named params (including 6 GROUP_START topics).
    CHECK(groupEndParams == 6);
    CHECK(namedParams == 61);

    // Every bilingual label must be "<non-empty CJK> / <non-empty ASCII>", Chinese labels
    // must contain CJK bytes, and English labels must be pure ASCII.
    auto hasNonAscii = [](const char* s) {
        for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p != 0; ++p) {
            if (*p >= 0x80) return true;
        }
        return false;
    };
    auto isPureAscii = [](const char* s) {
        for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p != 0; ++p) {
            if (*p >= 0x80) return false;
        }
        return true;
    };
    for (int idx = aliris::PARAM_UI_LANGUAGE; idx <= aliris::PARAM_GRP_QUALITY_END; ++idx) {
        const aliris::ParamID id = static_cast<aliris::ParamID>(idx);
        if (isGroupEndParam(id)) continue;
        const char* bi = aliris_ui::getParamName(id, aliris::UILanguage::Bilingual);
        const char* zh = aliris_ui::getParamName(id, aliris::UILanguage::Chinese);
        const char* en = aliris_ui::getParamName(id, aliris::UILanguage::English);

        CHECK(hasNonAscii(zh));
        CHECK(isPureAscii(en));
        CHECK(std::strcmp(zh, en) != 0);

        const char* sep = std::strstr(bi, " / ");
        CHECK(sep != nullptr);
        if (sep != nullptr) {
            CHECK(sep != bi);                    // non-empty Chinese half
            CHECK(sep[3] != '\0');               // non-empty English half
            CHECK(std::strstr(sep + 3, " / ") == nullptr);  // exactly one separator
            CHECK(hasNonAscii(bi));
            CHECK(isPureAscii(sep + 3));
        }
    }

    // Names must be pairwise distinct across all 61 named params in EVERY UI language
    // (Bilingual, Chinese, and English) so no two Effect Controls rows ever share a label.
    for (aliris::UILanguage lang : langs) {
        std::set<std::string> uniqueNames;
        for (int idx = aliris::PARAM_UI_LANGUAGE; idx <= aliris::PARAM_GRP_QUALITY_END; ++idx) {
            const aliris::ParamID id = static_cast<aliris::ParamID>(idx);
            if (isGroupEndParam(id)) continue;
            const char* name = aliris_ui::getParamName(id, lang);
            const auto inserted = uniqueNames.insert(name ? name : "");
            CHECK(inserted.second);
        }
        CHECK(uniqueNames.size() == 61);
    }

    // Sentinel lookups (including all 6 GROUP_START topics).
    CHECK(std::strcmp(aliris_ui::getParamName(aliris::PARAM_UI_LANGUAGE, aliris::UILanguage::Bilingual),
                      "界面语言 / UI Language") == 0);
    CHECK(std::strcmp(aliris_ui::getParamName(aliris::PARAM_GRP_LENS_START, aliris::UILanguage::Bilingual),
                      "镜头与对焦 / Lens & Focus") == 0);
    CHECK(std::strcmp(aliris_ui::getParamName(aliris::PARAM_GRP_IRIS_START, aliris::UILanguage::Bilingual),
                      "光圈与叶片 / Aperture") == 0);
    CHECK(std::strcmp(aliris_ui::getParamName(aliris::PARAM_GRP_ABERRATION_START, aliris::UILanguage::Bilingual),
                      "旋焦与像差 / Aberration") == 0);
    CHECK(std::strcmp(aliris_ui::getParamName(aliris::PARAM_GRP_BREATHING_START, aliris::UILanguage::Bilingual),
                      "对焦呼吸 / Breathing") == 0);
    CHECK(std::strcmp(aliris_ui::getParamName(aliris::PARAM_GRP_FINISH_START, aliris::UILanguage::Bilingual),
                      "光斑与质感 / Bokeh Finish") == 0);
    CHECK(std::strcmp(aliris_ui::getParamName(aliris::PARAM_GRP_QUALITY_START, aliris::UILanguage::Bilingual),
                      "画质与显示 / Quality") == 0);
    CHECK(std::strcmp(aliris_ui::getParamName(aliris::PARAM_MIX, aliris::UILanguage::Bilingual),
                      "效果混合 / Mix %") == 0);
    CHECK(std::strcmp(aliris_ui::getParamName(aliris::PARAM_DEPTH_LAYER, aliris::UILanguage::Chinese),
                      "深度图层") == 0);
    CHECK(std::strcmp(aliris_ui::getParamName(aliris::PARAM_OPTIC_CENTER, aliris::UILanguage::English),
                      "Optical Center") == 0);

    // Out-of-range IDs and unknown language values fall back safely.
    CHECK(aliris_ui::getParamName(aliris::PARAM_INPUT, aliris::UILanguage::Bilingual) != nullptr);
    CHECK(std::strlen(aliris_ui::getParamName(aliris::PARAM_INPUT, aliris::UILanguage::Bilingual)) == 0);
    CHECK(aliris_ui::getParamName(aliris::PARAM_COUNT, aliris::UILanguage::Bilingual) != nullptr);
    CHECK(std::strlen(aliris_ui::getParamName(aliris::PARAM_COUNT, aliris::UILanguage::Bilingual)) == 0);
    CHECK(std::strcmp(aliris_ui::getParamName(aliris::PARAM_MIX, static_cast<aliris::UILanguage>(99)),
                      aliris_ui::getParamName(aliris::PARAM_MIX, aliris::UILanguage::Bilingual)) == 0);

    std::printf("[bilingual_ui] max UTF-8 bytes: bilingual=%zu chinese=%zu english=%zu (limit=%zu)\n",
                maxBytes[0], maxBytes[1], maxBytes[2], kAeMaxParamNameBytes);
}

void testFitUtf8ParamName() {
    // Zero-sized buffer and null output buffer must not write anything.
    char untouched = 'X';
    aliris_ui::fitUtf8ParamName("abc", &untouched, 0);
    CHECK(untouched == 'X');
    aliris_ui::fitUtf8ParamName("abc", nullptr, 16);  // must not crash

    // Null source produces empty NUL-terminated string.
    char buf[8] = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H'};
    aliris_ui::fitUtf8ParamName(nullptr, buf, sizeof(buf));
    CHECK(buf[0] == '\0');

    // Empty source.
    aliris_ui::fitUtf8ParamName("", buf, sizeof(buf));
    CHECK(std::strcmp(buf, "") == 0);

    // Size-1 buffer holds only NUL.
    char one[2] = {'Z', 'Y'};
    aliris_ui::fitUtf8ParamName("hello", one, 1);
    CHECK(one[0] == '\0');
    CHECK(one[1] == 'Y');

    // Exact-fit ASCII and overflowing ASCII.
    char ascii[4];
    aliris_ui::fitUtf8ParamName("abc", ascii, sizeof(ascii));
    CHECK(std::strcmp(ascii, "abc") == 0);
    aliris_ui::fitUtf8ParamName("abcdef", ascii, sizeof(ascii));
    CHECK(std::strcmp(ascii, "abc") == 0);

    // Every buffer size 1..64 with canary guard bytes on both sides of the window.
    // Sources cover 1-byte ASCII, 2-byte Latin, 3-byte CJK, and 4-byte emoji codepoints.
    const char* sources[] = {
        "镜头与对焦 / Lens & Focus",
        "光斑与质感 / Bokeh Finish Extra Long Suffix 12345",
        "éàüÖç mixed 中文 and ASCII",
        "A😀B😀C😀D😀E😀F😀G😀H😀",
        "界界界界界界界界界界界界界界界界",  // 16 x 3 = 48 bytes, no ASCII
        "\xE9\x95",                         // truncated 3-byte sequence at end of src
        "\xF0\x9F\x98",                     // truncated 4-byte sequence at end of src
        "ok\x80\xE9\x95\x9C",               // stray continuation byte mid-string
    };
    for (const char* src : sources) {
        const size_t srcLen = std::strlen(src);
        for (size_t bufSize = 1; bufSize <= 64; ++bufSize) {
            unsigned char guarded[70];
            std::memset(guarded, 0x5A, sizeof(guarded));
            char* window = reinterpret_cast<char*>(guarded + 2);
            aliris_ui::fitUtf8ParamName(src, window, bufSize);

            // Guard bytes untouched (no overflow or underflow).
            CHECK(guarded[0] == 0x5A && guarded[1] == 0x5A);
            for (size_t g = 2 + bufSize; g < sizeof(guarded); ++g) {
                if (guarded[g] != 0x5A) {
                    CHECK(guarded[g] == 0x5A);
                    break;
                }
            }

            const size_t outLen = std::strlen(window);
            CHECK(outLen < bufSize);
            CHECK(isValidUtf8(window));
            // Output must always be a byte prefix of src.
            CHECK(std::strncmp(window, src, outLen) == 0);
            // For well-formed UTF-8 sources: maximal prefix (either everything fit, or
            // fewer than 4 bytes remained because the next codepoint could not fit).
            if (isValidUtf8(src)) {
                if (outLen < srcLen) {
                    CHECK(bufSize - 1 - outLen < 4);
                }
                if (bufSize > srcLen) {
                    CHECK(outLen == srcLen);
                }
            }
        }
    }

    // Malformed / truncated sources stop cleanly at the last complete codepoint.
    {
        char out[32];
        aliris_ui::fitUtf8ParamName("\xE9\x95", out, sizeof(out));  // truncated 3-byte
        CHECK(std::strcmp(out, "") == 0);
        aliris_ui::fitUtf8ParamName("\xF0\x9F\x98", out, sizeof(out));  // truncated 4-byte
        CHECK(std::strcmp(out, "") == 0);
        aliris_ui::fitUtf8ParamName("ok\x80\xE9\x95\x9C", out, sizeof(out));  // stray continuation
        CHECK(std::strcmp(out, "ok") == 0);
        aliris_ui::fitUtf8ParamName("镜\xE9\x95", out, sizeof(out));  // valid char then truncated
        CHECK(std::strcmp(out, "镜") == 0);
        CHECK(isValidUtf8(out));
    }

    // Regression (Squad 4): RFC 3629 ill-formed sequences (overlong encodings, UTF-16
    // surrogates, codepoints > U+10FFFF, and 0xF5..0xFF lead bytes) must be rejected rather
    // than copied verbatim into AE's PF_ParamDef::name buffer.
    {
        const char* illFormed[] = {
            "\xC0\x80",             // overlong NUL
            "\xC0\xAF",             // overlong '/'
            "\xC1\xBF",             // overlong 2-byte max
            "\xE0\x80\xAF",         // overlong 3-byte
            "\xE0\x9F\xBF",         // overlong 3-byte just below U+0800
            "\xED\xA0\x80",         // UTF-16 high surrogate U+D800
            "\xED\xAF\xBF",         // UTF-16 high surrogate U+DBFF
            "\xED\xB0\x80",         // UTF-16 low surrogate U+DC00
            "\xED\xBF\xBF",         // UTF-16 low surrogate U+DFFF
            "\xF0\x80\x80\xAF",     // overlong 4-byte
            "\xF0\x8F\xBF\xBF",     // overlong 4-byte just below U+10000
            "\xF4\x90\x80\x80",     // U+110000 (> U+10FFFF)
            "\xF4\xBF\xBF\xBF",     // > U+10FFFF
            "\xF5\x80\x80\x80",     // invalid lead byte 0xF5
            "\xF7\xBF\xBF\xBF",     // invalid lead byte 0xF7
            "\xF8\x88\x80\x80\x80", // obsolete 5-byte lead 0xF8
            "\xFE",                 // invalid byte 0xFE
            "\xFF",                 // invalid byte 0xFF
            "\x80",                 // lone continuation byte
            "\xBF",                 // lone continuation byte
        };
        char out[kAeParamNameBufSize];
        for (const char* bad : illFormed) {
            CHECK(!isValidUtf8(bad));
            aliris_ui::fitUtf8ParamName(bad, out, sizeof(out));
            CHECK(std::strcmp(out, "") == 0);
            CHECK(isValidUtf8(out));

            // Prepending a valid prefix must preserve exactly that prefix and stop before
            // the ill-formed byte sequence.
            const std::string prefixed = std::string("OK镜") + bad;
            aliris_ui::fitUtf8ParamName(prefixed.c_str(), out, sizeof(out));
            CHECK(std::strcmp(out, "OK镜") == 0);
            CHECK(isValidUtf8(out));
        }
    }

    // Valid RFC 3629 boundary codepoints (1-, 2-, 3-, and 4-byte extremes on both sides of
    // the surrogate gap) must be preserved verbatim.
    {
        const char* validBoundaries[] = {
            "\x7F",                 // U+007F max 1-byte
            "\xC2\x80",             // U+0080 min 2-byte
            "\xDF\xBF",             // U+07FF max 2-byte
            "\xE0\xA0\x80",         // U+0800 min 3-byte
            "\xED\x9F\xBF",         // U+D7FF last codepoint before surrogates
            "\xEE\x80\x80",         // U+E000 first codepoint after surrogates
            "\xEF\xBF\xBF",         // U+FFFF max BMP
            "\xF0\x90\x80\x80",     // U+10000 min 4-byte
            "\xF4\x8F\xBF\xBF",     // U+10FFFF max Unicode scalar value
        };
        char out[kAeParamNameBufSize];
        for (const char* good : validBoundaries) {
            CHECK(isValidUtf8(good));
            aliris_ui::fitUtf8ParamName(good, out, sizeof(out));
            CHECK(std::strcmp(out, good) == 0);
            CHECK(isValidUtf8(out));
            CHECK(countUtf8Codepoints(out) == 1);
        }
    }

    // Concrete truncation case: "镜头" = 6 bytes (2 x 3-byte CJK).
    {
        char out[5];  // room for 4 bytes + NUL -> only "镜" (3 bytes) fits
        aliris_ui::fitUtf8ParamName("镜头", out, sizeof(out));
        CHECK(std::strcmp(out, "镜") == 0);
        CHECK(std::strlen(out) == 3);
        CHECK(isValidUtf8(out));
    }
    {
        char out[4];  // room for 3 bytes + NUL -> exactly "镜"
        aliris_ui::fitUtf8ParamName("镜头", out, sizeof(out));
        CHECK(std::strcmp(out, "镜") == 0);
    }
    {
        char out[3];  // room for 2 bytes + NUL -> cannot fit a 3-byte char -> empty
        aliris_ui::fitUtf8ParamName("镜头", out, sizeof(out));
        CHECK(std::strcmp(out, "") == 0);
    }
    // 2-byte codepoint boundary: "ééé" (6 bytes).
    {
        char out[4];  // 3 bytes + NUL -> "é" (2 bytes), second 'é' does not fit
        aliris_ui::fitUtf8ParamName("ééé", out, sizeof(out));
        CHECK(std::strcmp(out, "é") == 0);
        CHECK(countUtf8Codepoints(out) == 1);
    }
    // 4-byte codepoint boundary: "😀😀" (8 bytes).
    {
        char out[6];  // 5 bytes + NUL -> one emoji (4 bytes)
        aliris_ui::fitUtf8ParamName("😀😀", out, sizeof(out));
        CHECK(std::strcmp(out, "😀") == 0);
        CHECK(countUtf8Codepoints(out) == 1);
    }
    // AE-sized 32-byte buffer with a >31-byte bilingual string.
    {
        char out[kAeParamNameBufSize];
        aliris_ui::fitUtf8ParamName("镜头与对焦 / Lens & Focus Long Overflow Tail", out, sizeof(out));
        CHECK(std::strlen(out) <= kAeMaxParamNameBytes);
        CHECK(isValidUtf8(out));
    }
    // In-place truncation (outBuf == src) is safe.
    {
        char longer[16];
        std::strcpy(longer, "镜头对焦");  // 12 bytes + NUL
        aliris_ui::fitUtf8ParamName(longer, longer, 8);  // 7 bytes + NUL -> "镜头" (6 bytes)
        CHECK(std::strcmp(longer, "镜头") == 0);
        CHECK(isValidUtf8(longer));
    }
}

void testIsParamDisabled() {
    aliris::IrisParams p;  // defaults

    // --- DepthSource controls DEPTH_LAYER only; DEPTH_MODE applies to every source ---
    // Regression (Squad 2): DEPTH_MODE used to be grayed unless DepthSource == ExternalLayer,
    // trapping users who picked LinearMeters and then switched back to Auto (Rack Focus stayed
    // disabled and Depth Mode could no longer be edited), even though depth_focus.cpp honors
    // NegativeZ and LinearMeters for all five depth sources.
    const aliris::DepthSource allSources[] = {
        aliris::DepthSource::AutoLumaGradient,
        aliris::DepthSource::ExternalLayer,
        aliris::DepthSource::AlphaChannel,
        aliris::DepthSource::RadialDistance,
        aliris::DepthSource::FlatPlane,
    };
    for (aliris::DepthSource ds : allSources) {
        p.depthSource = ds;
        const bool expectDisabled = (ds != aliris::DepthSource::ExternalLayer);
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_DEPTH_LAYER, p) == expectDisabled);
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_DEPTH_MODE, p));
        // DEPTH_SOURCE itself is always enabled.
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_DEPTH_SOURCE, p));
    }

    // --- DepthMode alone selects FOCUS_DISTANCE vs RACK_FOCUS (mutually exclusive) ---
    // Regression (Squad 2): breathingEnabled used to enable BOTH sliders at once. The core
    // reads focusDistanceM iff depthMode == LinearMeters and rackFocus otherwise, in both
    // depth_focus.cpp (baseFocus, FlatPlane) and breathing.cpp (computeBreathingTransform).
    const aliris::DepthMode allModes[] = {
        aliris::DepthMode::PositiveZ,
        aliris::DepthMode::NegativeZ,
        aliris::DepthMode::Normalized,
        aliris::DepthMode::LinearMeters,
    };
    for (aliris::DepthMode dm : allModes) {
        for (int b = 0; b < 2; ++b) {
            p.depthMode = dm;
            p.breathingEnabled = (b == 1);
            const bool isLinear = (dm == aliris::DepthMode::LinearMeters);
            CHECK(aliris_ui::isParamDisabled(aliris::PARAM_FOCUS_DISTANCE, p) == !isLinear);
            CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RACK_FOCUS, p) == isLinear);
            // Exactly one focal-plane slider is editable in every state.
            const bool fdDisabled = aliris_ui::isParamDisabled(aliris::PARAM_FOCUS_DISTANCE, p);
            const bool rfDisabled = aliris_ui::isParamDisabled(aliris::PARAM_RACK_FOCUS, p);
            CHECK(fdDisabled != rfDisabled);
        }
    }

    // --- ApertureShape controls BLADES/ROUNDNESS and MAP_LAYER/MAP_SCALE/MAP_ANGLE ---
    const aliris::ApertureShape allShapes[] = {
        aliris::ApertureShape::Round,
        aliris::ApertureShape::Polygon,
        aliris::ApertureShape::Heart,
        aliris::ApertureShape::Star,
        aliris::ApertureShape::Flower,
        aliris::ApertureShape::CatEye,
        aliris::ApertureShape::CustomMap,
    };
    for (aliris::ApertureShape shape : allShapes) {
        p.apertureShape = shape;
        const bool polyDisabled = (shape != aliris::ApertureShape::Polygon);
        const bool mapDisabled = (shape != aliris::ApertureShape::CustomMap);
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BLADES, p) == polyDisabled);
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_ROUNDNESS, p) == polyDisabled);
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_APERTURE_MAP_LAYER, p) == mapDisabled);
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_MAP_SCALE, p) == mapDisabled);
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_MAP_ANGLE, p) == mapDisabled);
        // Other aperture knobs remain enabled for every shape.
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_APERTURE_SHAPE, p));
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_BLADE_OPENING, p));
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_ROTATION, p));
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_BLADE_SOFTNESS, p));
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_ROTATION_ON_CLOSE, p));
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_ANAMORPHIC_RATIO, p));
    }

    // --- breathingEnabled controls breathing knobs; near/far also serve LinearMeters ---
    // Regression (Squad 2): FOCUS_NEAR_M / FOCUS_FAR_M were grayed whenever breathing was Off,
    // but depth_focus.cpp::resolveMeterRange() uses them for the LinearMeters focal plane
    // regardless of breathingEnabled.
    const aliris::ParamID breathingKnobs[] = {
        aliris::PARAM_BREATHING_AMOUNT,
        aliris::PARAM_BREATHING_X,
        aliris::PARAM_BREATHING_Y,
    };
    const aliris::ParamID meterRangeKnobs[] = {
        aliris::PARAM_FOCUS_NEAR_M,
        aliris::PARAM_FOCUS_FAR_M,
    };
    for (aliris::DepthMode dm : allModes) {
        p.depthMode = dm;
        const bool isLinear = (dm == aliris::DepthMode::LinearMeters);
        p.breathingEnabled = false;
        for (aliris::ParamID id : breathingKnobs) {
            CHECK(aliris_ui::isParamDisabled(id, p));
        }
        for (aliris::ParamID id : meterRangeKnobs) {
            CHECK(aliris_ui::isParamDisabled(id, p) == !isLinear);
        }
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_BREATHING_ENABLE, p));
        p.breathingEnabled = true;
        for (aliris::ParamID id : breathingKnobs) {
            CHECK(!aliris_ui::isParamDisabled(id, p));
        }
        for (aliris::ParamID id : meterRangeKnobs) {
            CHECK(!aliris_ui::isParamDisabled(id, p));
        }
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_BREATHING_ENABLE, p));
    }

    // --- Rim intensity controls RIM_WIDTH ---
    p.rimIntensity = 0.0f;
    CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RIM_WIDTH, p));
    p.rimIntensity = 0.001f;
    CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RIM_WIDTH, p));
    p.rimIntensity = 0.0011f;
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_RIM_WIDTH, p));
    p.rimIntensity = 0.4f;
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_RIM_WIDTH, p));
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_RIM_INTENSITY, p));

    // --- Onion rings controls RING_COUNT ---
    p.onionRings = 0.0f;
    CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RING_COUNT, p));
    p.onionRings = 0.001f;
    CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RING_COUNT, p));
    p.onionRings = 0.0011f;
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_RING_COUNT, p));
    p.onionRings = 0.5f;
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_RING_COUNT, p));
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_ONION_RINGS, p));

    // --- Arcs intensity controls ARCS_COLOR ---
    p.arcsIntensity = 0.0f;
    CHECK(aliris_ui::isParamDisabled(aliris::PARAM_ARCS_COLOR, p));
    p.arcsIntensity = 0.001f;
    CHECK(aliris_ui::isParamDisabled(aliris::PARAM_ARCS_COLOR, p));
    p.arcsIntensity = 0.0011f;
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_ARCS_COLOR, p));
    p.arcsIntensity = 0.8f;
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_ARCS_COLOR, p));
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_ARCS_INTENSITY, p));

    // --- Bloom amount controls BLOOM_THRESHOLD and BLOOM_WARMTH ---
    p.bloomAmount = 0.0f;
    CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_THRESHOLD, p));
    CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_WARMTH, p));
    p.bloomAmount = 0.001f;
    CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_THRESHOLD, p));
    CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_WARMTH, p));
    p.bloomAmount = 0.0011f;
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_THRESHOLD, p));
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_WARMTH, p));
    p.bloomAmount = 0.15f;
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_THRESHOLD, p));
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_WARMTH, p));
    CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_AMOUNT, p));

    // --- Independent params are always enabled ---
    const aliris::ParamID alwaysEnabled[] = {
        aliris::PARAM_UI_LANGUAGE,   aliris::PARAM_LENS_PRESET,   aliris::PARAM_GRP_LENS_START,
        aliris::PARAM_DEPTH_MODE,    aliris::PARAM_BLUR_RADIUS,   aliris::PARAM_FOCUS_BAND,
        aliris::PARAM_DEPTH_GAIN,    aliris::PARAM_DEPTH_BIAS,    aliris::PARAM_FIELD_CURVATURE,
        aliris::PARAM_SPREAD_FOREGROUND, aliris::PARAM_PROTECT_EDGES, aliris::PARAM_SWIRL,
        aliris::PARAM_COMA,          aliris::PARAM_ASTIGMATISM,   aliris::PARAM_CATEYE_VIGNETTE,
        aliris::PARAM_BOKEH_CA,      aliris::PARAM_LATERAL_CA,    aliris::PARAM_LENS_DISTORTION,
        aliris::PARAM_OPTIC_CENTER,  aliris::PARAM_HIGHLIGHT_GAIN, aliris::PARAM_IMPRESSION,
        aliris::PARAM_DEAKINIZER,    aliris::PARAM_RING_GLOW,     aliris::PARAM_QUALITY,
        aliris::PARAM_DISPLAY_MODE,  aliris::PARAM_MIX,
    };
    for (aliris::ParamID id : alwaysEnabled) {
        CHECK(!aliris_ui::isParamDisabled(id, p));
    }
}

// Exhaustive graying truth table over all 5 DepthSource x 4 DepthMode x 2 breathing states,
// plus NaN threshold handling and the exact set of 18 disable-capable ParamIDs.
void testGrayingTruthTable() {
    const aliris::DepthSource sources[] = {
        aliris::DepthSource::AutoLumaGradient, aliris::DepthSource::ExternalLayer,
        aliris::DepthSource::AlphaChannel,     aliris::DepthSource::RadialDistance,
        aliris::DepthSource::FlatPlane,
    };
    const aliris::DepthMode modes[] = {
        aliris::DepthMode::PositiveZ, aliris::DepthMode::NegativeZ,
        aliris::DepthMode::Normalized, aliris::DepthMode::LinearMeters,
    };

    for (aliris::DepthSource ds : sources) {
        for (aliris::DepthMode dm : modes) {
            for (int b = 0; b < 2; ++b) {
                aliris::IrisParams p{};
                p.depthSource = ds;
                p.depthMode = dm;
                p.breathingEnabled = (b == 1);
                const bool ext = (ds == aliris::DepthSource::ExternalLayer);
                const bool lin = (dm == aliris::DepthMode::LinearMeters);

                CHECK(aliris_ui::isParamDisabled(aliris::PARAM_DEPTH_LAYER, p) == !ext);
                CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_DEPTH_MODE, p));
                CHECK(aliris_ui::isParamDisabled(aliris::PARAM_FOCUS_DISTANCE, p) == !lin);
                CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RACK_FOCUS, p) == lin);
                CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BREATHING_AMOUNT, p) == !b);
                CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BREATHING_X, p) == !b);
                CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BREATHING_Y, p) == !b);
                CHECK(aliris_ui::isParamDisabled(aliris::PARAM_FOCUS_NEAR_M, p) == (!b && !lin));
                CHECK(aliris_ui::isParamDisabled(aliris::PARAM_FOCUS_FAR_M, p) == (!b && !lin));
            }
        }
    }

    // Regression: the exact user sequence that previously produced an unrecoverable UI trap.
    // Auto source -> External -> Depth Mode = LinearMeters -> back to Auto. Rack Focus must be
    // disabled (mode is LinearMeters) AND Depth Mode must remain editable to escape the state.
    {
        aliris::IrisParams p{};
        p.depthSource = aliris::DepthSource::ExternalLayer;
        p.depthMode = aliris::DepthMode::LinearMeters;
        p.depthSource = aliris::DepthSource::AutoLumaGradient;
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_DEPTH_MODE, p));
        CHECK(!aliris_ui::isParamDisabled(aliris::PARAM_FOCUS_DISTANCE, p));
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RACK_FOCUS, p));
    }

    // NaN and negative intensity values must gray out their dependent knobs (never enable).
    {
        aliris::IrisParams p{};
        const float nan = std::numeric_limits<float>::quiet_NaN();
        p.rimIntensity = nan;
        p.onionRings = nan;
        p.arcsIntensity = nan;
        p.bloomAmount = nan;
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RIM_WIDTH, p));
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RING_COUNT, p));
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_ARCS_COLOR, p));
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_THRESHOLD, p));
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_WARMTH, p));

        p.rimIntensity = -1.0f;
        p.onionRings = -0.5f;
        p.arcsIntensity = -0.5f;
        p.bloomAmount = -0.5f;
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RIM_WIDTH, p));
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RING_COUNT, p));
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_ARCS_COLOR, p));
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_THRESHOLD, p));
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BLOOM_WARMTH, p));
    }

    // Preset-driven graying: applying each real preset must yield consistent enable states.
    for (int pi = 1; pi <= 4; ++pi) {
        aliris::IrisParams p{};
        aliris::applyLensPreset(static_cast<aliris::LensPreset>(pi), p);
        const bool isPoly = (p.apertureShape == aliris::ApertureShape::Polygon);
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_BLADES, p) == !isPoly);
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_ROUNDNESS, p) == !isPoly);
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_APERTURE_MAP_LAYER, p));
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RIM_WIDTH, p) == !(p.rimIntensity > 0.001f));
        CHECK(aliris_ui::isParamDisabled(aliris::PARAM_RING_COUNT, p) == !(p.onionRings > 0.001f));
    }

    // Exactly these 18 ParamIDs are disable-capable; everything else in 1..67 stays enabled.
    const std::set<int> disableCapable = {
        aliris::PARAM_DEPTH_LAYER,       aliris::PARAM_FOCUS_DISTANCE,
        aliris::PARAM_RACK_FOCUS,        aliris::PARAM_BLADES,
        aliris::PARAM_ROUNDNESS,         aliris::PARAM_APERTURE_MAP_LAYER,
        aliris::PARAM_MAP_SCALE,         aliris::PARAM_MAP_ANGLE,
        aliris::PARAM_BREATHING_AMOUNT,  aliris::PARAM_BREATHING_X,
        aliris::PARAM_BREATHING_Y,       aliris::PARAM_FOCUS_NEAR_M,
        aliris::PARAM_FOCUS_FAR_M,       aliris::PARAM_RIM_WIDTH,
        aliris::PARAM_RING_COUNT,        aliris::PARAM_ARCS_COLOR,
        aliris::PARAM_BLOOM_THRESHOLD,   aliris::PARAM_BLOOM_WARMTH,
    };
    CHECK(disableCapable.size() == 18);

    // Drive every knob into its "disabled" state at once; no other ID may become disabled.
    aliris::IrisParams allOff{};
    allOff.depthSource = aliris::DepthSource::AutoLumaGradient;
    allOff.depthMode = aliris::DepthMode::LinearMeters;
    allOff.apertureShape = aliris::ApertureShape::Heart;
    allOff.breathingEnabled = false;
    allOff.rimIntensity = 0.0f;
    allOff.onionRings = 0.0f;
    allOff.arcsIntensity = 0.0f;
    allOff.bloomAmount = 0.0f;
    int observedDisabled = 0;
    for (int idx = aliris::PARAM_UI_LANGUAGE; idx <= aliris::PARAM_GRP_QUALITY_END; ++idx) {
        const aliris::ParamID id = static_cast<aliris::ParamID>(idx);
        const bool disabled = aliris_ui::isParamDisabled(id, allOff);
        if (disabled) {
            ++observedDisabled;
            CHECK(disableCapable.count(idx) == 1);
        }
    }
    // 18 disable-capable IDs minus FOCUS_DISTANCE (enabled by LinearMeters) minus
    // FOCUS_NEAR_M / FOCUS_FAR_M (enabled by LinearMeters) = 15 disabled in this state.
    CHECK(observedDisabled == 15);
}

// Popup 1-based indexing: spec table consistency, enum value alignment, and clamping bounds.
void testPopupSpecsAndIndexing() {
    CHECK(aliris_ae::kPopupSpecCount == 7);
    CHECK(aliris_ae::popupSpecsAreConsistent());

    // Enum <-> popup table parity: each enum's values must be exactly 1..choiceCount.
    CHECK(aliris_ae::popupChoiceCount(aliris::PARAM_UI_LANGUAGE) == 3);
    CHECK(aliris_ae::popupChoiceCount(aliris::PARAM_LENS_PRESET) == 5);
    CHECK(aliris_ae::popupChoiceCount(aliris::PARAM_DEPTH_SOURCE) == 5);
    CHECK(aliris_ae::popupChoiceCount(aliris::PARAM_DEPTH_MODE) == 4);
    CHECK(aliris_ae::popupChoiceCount(aliris::PARAM_APERTURE_SHAPE) == 7);
    CHECK(aliris_ae::popupChoiceCount(aliris::PARAM_QUALITY) == 4);
    CHECK(aliris_ae::popupChoiceCount(aliris::PARAM_DISPLAY_MODE) == 4);

    CHECK(static_cast<int>(aliris::UILanguage::Bilingual) == 1);
    CHECK(static_cast<int>(aliris::UILanguage::English) == 3);
    CHECK(static_cast<int>(aliris::LensPreset::DoubleGauss50) == 1);
    CHECK(static_cast<int>(aliris::LensPreset::Custom) == 5);
    CHECK(static_cast<int>(aliris::DepthSource::AutoLumaGradient) == 1);
    CHECK(static_cast<int>(aliris::DepthSource::FlatPlane) == 5);
    CHECK(static_cast<int>(aliris::DepthMode::PositiveZ) == 1);
    CHECK(static_cast<int>(aliris::DepthMode::LinearMeters) == 4);
    CHECK(static_cast<int>(aliris::ApertureShape::Round) == 1);
    CHECK(static_cast<int>(aliris::ApertureShape::CustomMap) == 7);
    CHECK(static_cast<int>(aliris::QualityLevel::Draft) == 1);
    CHECK(static_cast<int>(aliris::QualityLevel::Final) == 4);
    CHECK(static_cast<int>(aliris::DisplayMode::Beauty) == 1);
    CHECK(static_cast<int>(aliris::DisplayMode::Aperture) == 4);

    // Every registered default must sit inside [1, choiceCount].
    const aliris::IrisParams def{};
    CHECK(static_cast<int>(def.uiLanguage) >= 1 && static_cast<int>(def.uiLanguage) <= 3);
    CHECK(static_cast<int>(def.lensPreset) >= 1 && static_cast<int>(def.lensPreset) <= 5);
    CHECK(static_cast<int>(def.depthSource) >= 1 && static_cast<int>(def.depthSource) <= 5);
    CHECK(static_cast<int>(def.depthMode) >= 1 && static_cast<int>(def.depthMode) <= 4);
    CHECK(static_cast<int>(def.apertureShape) >= 1 && static_cast<int>(def.apertureShape) <= 7);
    CHECK(static_cast<int>(def.quality) >= 1 && static_cast<int>(def.quality) <= 4);
    CHECK(static_cast<int>(def.displayMode) >= 1 && static_cast<int>(def.displayMode) <= 4);

    // Non-popup IDs report 0 choices.
    CHECK(aliris_ae::popupChoiceCount(aliris::PARAM_BLUR_RADIUS) == 0);
    CHECK(aliris_ae::popupChoiceCount(aliris::PARAM_INPUT) == 0);
    CHECK(aliris_ae::popupChoiceCount(aliris::PARAM_COUNT) == 0);

    // Every popup item is non-empty, <= 31 bytes, valid UTF-8, and survives AE name copying.
    for (const aliris_ae::PopupSpec& spec : aliris_ae::kPopupSpecs) {
        CHECK(aliris_ae::countPopupItems(spec.choices) == spec.choiceCount);
        CHECK(aliris_ae::popupItemsFitAE(spec.choices));
        const std::string all(spec.choices);
        size_t start = 0;
        int items = 0;
        while (start <= all.size()) {
            const size_t bar = all.find('|', start);
            const size_t end = (bar == std::string::npos) ? all.size() : bar;
            const std::string item = all.substr(start, end - start);
            ++items;
            CHECK(!item.empty());
            CHECK(item.size() <= aliris_ae::kMaxPopupItemBytes);
            CHECK(isValidUtf8(item.c_str()));
            if (bar == std::string::npos) break;
            start = bar + 1;
        }
        CHECK(items == spec.choiceCount);
    }

    // clampPopup: in-range values round-trip; 0 (the classic 0-based mistake), negative, and
    // out-of-range values all fall back to the supplied default.
    for (const aliris_ae::PopupSpec& spec : aliris_ae::kPopupSpecs) {
        const int n = spec.choiceCount;
        for (long v = -4; v <= static_cast<long>(n) + 4; ++v) {
            const int got = aliris_ae::clampPopup<int>(v, 1, n, 1);
            if (v >= 1 && v <= n) {
                CHECK(got == static_cast<int>(v));
            } else {
                CHECK(got == 1);
            }
        }
        // 0 must never map to a 0-valued enum.
        CHECK(aliris_ae::clampPopup<int>(0, 1, n, 2) == 2);
    }
    CHECK(aliris_ae::clampPopup(static_cast<long>(aliris::DepthSource::FlatPlane), 1, 5,
                                aliris::DepthSource::AutoLumaGradient) ==
          aliris::DepthSource::FlatPlane);
    CHECK(aliris_ae::clampPopup(6L, 1, 5, aliris::DepthSource::AutoLumaGradient) ==
          aliris::DepthSource::AutoLumaGradient);
    CHECK(aliris_ae::clampPopup(0L, 1, 5, aliris::DepthSource::AutoLumaGradient) ==
          aliris::DepthSource::AutoLumaGradient);
    CHECK(aliris_ae::clampPopup(-1L, 1, 4, aliris::DepthMode::PositiveZ) ==
          aliris::DepthMode::PositiveZ);
}

// Every param name in all 3 languages must truncate cleanly at every AE-relevant buffer size
// without ever splitting a multi-byte UTF-8 sequence or exceeding 31 bytes in a 32-byte field.
void testNameUtf8TruncationSweep() {
    const aliris::UILanguage langs[3] = {
        aliris::UILanguage::Bilingual,
        aliris::UILanguage::Chinese,
        aliris::UILanguage::English,
    };
    for (int idx = aliris::PARAM_UI_LANGUAGE; idx <= aliris::PARAM_GRP_QUALITY_END; ++idx) {
        const aliris::ParamID id = static_cast<aliris::ParamID>(idx);
        for (aliris::UILanguage lang : langs) {
            const char* name = aliris_ui::getParamName(id, lang);
            if (name == nullptr) {
                CHECK(name != nullptr);
                continue;
            }
            const size_t fullLen = std::strlen(name);
            for (size_t bufSize = 1; bufSize <= 40; ++bufSize) {
                char out[44];
                std::memset(out, 0x3F, sizeof(out));
                aliris_ui::fitUtf8ParamName(name, out, bufSize);
                const size_t outLen = std::strlen(out);
                CHECK(outLen < bufSize);
                CHECK(isValidUtf8(out));
                CHECK(std::strncmp(out, name, outLen) == 0);
                // Maximal prefix: the next codepoint could not fit in the remaining room, and
                // truncation always lands on a codepoint boundary (the next source byte is a
                // lead byte or ASCII, never a stranded continuation byte).
                if (outLen < fullLen) {
                    CHECK(bufSize - 1 - outLen < 4);
                    const unsigned char next = static_cast<unsigned char>(name[outLen]);
                    CHECK((next & 0xC0) != 0x80);
                } else {
                    CHECK(outLen == fullLen);
                }
                // Canary after the window is untouched.
                CHECK(out[bufSize] == 0x3F);
                if (bufSize == kAeParamNameBufSize) {
                    CHECK(outLen <= kAeMaxParamNameBytes);
                }
            }
        }
    }
}

// Regression (Squad 2): pixel-denominated parameters must follow AE's downsample factor so
// Half/Quarter previews produce the same visual result as a Full-resolution render.
// lateralCA previously bypassed downsample scaling (aberrations.cpp shifts buffer coordinates
// by 0.5 * lateralCA * r^2), doubling the R-B fringe at Half res and quadrupling it at Quarter.
void testPixelParamScaling() {
    using aliris_ae::scalePixelParam;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // blurRadiusPx: Full=28 -> Half=14 -> Quarter=7.
    CHECK_NEAR(scalePixelParam(28.0f, 1.0, 0.0f, 2000.0f), 28.0, 1e-6);
    CHECK_NEAR(scalePixelParam(28.0f, 0.5, 0.0f, 2000.0f), 14.0, 1e-6);
    CHECK_NEAR(scalePixelParam(28.0f, 0.25, 0.0f, 2000.0f), 7.0, 1e-6);

    // lateralCA: Full=10 -> Half=5 -> Quarter=2.5.
    CHECK_NEAR(scalePixelParam(10.0f, 1.0, 0.0f, 20.0f), 10.0, 1e-6);
    CHECK_NEAR(scalePixelParam(10.0f, 0.5, 0.0f, 20.0f), 5.0, 1e-6);
    CHECK_NEAR(scalePixelParam(10.0f, 0.25, 0.0f, 20.0f), 2.5, 1e-6);

    // Visual invariance: model aberrations.cpp's caShift = 0.5 * lateralCA * r^2 at the frame
    // corner (r^2 == 1) and confirm the fringe as a fraction of frame width is resolution-free.
    const double fullWidth = 1920.0;
    const double fullLateralCA = 12.0;
    const double dsFactors[4] = {1.0, 0.5, 0.25, 0.125};
    double refFringeFraction = -1.0;
    double refBlurFraction = -1.0;
    for (double ds : dsFactors) {
        const double bufferWidth = fullWidth * ds;
        const float scaledCA = scalePixelParam(static_cast<float>(fullLateralCA), ds, 0.0f, 20.0f);
        const double caShift = 0.5 * static_cast<double>(scaledCA) * 1.0;
        const double fringeFraction = caShift / bufferWidth;
        const float scaledBlur = scalePixelParam(28.0f, ds, 0.0f, 2000.0f);
        const double blurFraction = static_cast<double>(scaledBlur) / bufferWidth;
        if (refFringeFraction < 0.0) {
            refFringeFraction = fringeFraction;
            refBlurFraction = blurFraction;
        } else {
            CHECK_NEAR(fringeFraction, refFringeFraction, 1e-7);
            CHECK_NEAR(blurFraction, refBlurFraction, 1e-7);
        }
    }

    // Degenerate downsample factors fall back to 1.0 (Full resolution), never zero or NaN.
    CHECK_NEAR(scalePixelParam(28.0f, 0.0, 0.0f, 2000.0f), 28.0, 1e-6);
    CHECK_NEAR(scalePixelParam(28.0f, -0.5, 0.0f, 2000.0f), 28.0, 1e-6);
    CHECK_NEAR(scalePixelParam(28.0f, std::numeric_limits<double>::quiet_NaN(), 0.0f, 2000.0f),
               28.0, 1e-6);
    CHECK_NEAR(scalePixelParam(28.0f, std::numeric_limits<double>::infinity(), 0.0f, 2000.0f),
               28.0, 1e-6);

    // Non-finite inputs and range clamping always produce finite, in-range output.
    CHECK_NEAR(scalePixelParam(nan, 0.5, 0.0f, 20.0f), 0.0, 1e-6);
    CHECK_NEAR(scalePixelParam(inf, 0.5, 0.0f, 20.0f), 0.0, 1e-6);
    CHECK_NEAR(scalePixelParam(100.0f, 2.0, 0.0f, 150.0f), 150.0, 1e-6);
    CHECK_NEAR(scalePixelParam(-5.0f, 0.5, 0.0f, 20.0f), 0.0, 1e-6);
    CHECK(std::isfinite(scalePixelParam(nan, nan, 0.0f, 20.0f)));
}

// Regression (Squad 2): PF_Param_POINT is fixed 16.16 in downsampled source-layer pixels.
// Normalizing against a padded SmartFX world or a partial tile shifted the optical center.
void testNormalizePointCoord() {
    using aliris_ae::normalizePointCoord;

    // Frame center on a 640x360 layer at Full, Half, and Quarter resolution.
    CHECK_NEAR(normalizePointCoord(320LL << 16, 640.0, 0.5f), 0.5, 1e-6);
    CHECK_NEAR(normalizePointCoord(180LL << 16, 360.0, 0.5f), 0.5, 1e-6);
    CHECK_NEAR(normalizePointCoord(160LL << 16, 320.0, 0.5f), 0.5, 1e-6);
    CHECK_NEAR(normalizePointCoord(80LL << 16, 160.0, 0.5f), 0.5, 1e-6);

    // Edges, corners, and sub-pixel fixed-point precision.
    CHECK_NEAR(normalizePointCoord(0, 640.0, 0.5f), 0.0, 1e-6);
    CHECK_NEAR(normalizePointCoord(640LL << 16, 640.0, 0.5f), 1.0, 1e-6);
    CHECK_NEAR(normalizePointCoord((100LL << 16) + 32768LL, 640.0, 0.5f), 100.5 / 640.0, 1e-6);

    // Off-frame points clamp into the core's [0, 1] contract.
    CHECK_NEAR(normalizePointCoord(-50LL * 65536LL, 640.0, 0.5f), 0.0, 1e-6);
    CHECK_NEAR(normalizePointCoord(900LL << 16, 640.0, 0.5f), 1.0, 1e-6);

    // Invalid extents fall back rather than dividing by zero or producing NaN/Inf.
    CHECK_NEAR(normalizePointCoord(320LL << 16, 0.0, 0.5f), 0.5, 1e-6);
    CHECK_NEAR(normalizePointCoord(320LL << 16, -640.0, 0.25f), 0.25, 1e-6);
    CHECK_NEAR(normalizePointCoord(320LL << 16, std::numeric_limits<double>::quiet_NaN(), 0.5f),
               0.5, 1e-6);

    // Demonstrates the SmartFX bug that preferring in_data->width * downsample_x fixes:
    // a padded 768x448 world would report 320/768 = 0.4167 instead of the true 0.5.
    const float wrong = normalizePointCoord(320LL << 16, 768.0, 0.5f);
    const float right = normalizePointCoord(320LL << 16, 640.0, 0.5f);
    CHECK(std::fabs(wrong - 0.5f) > 0.08f);
    CHECK_NEAR(right, 0.5, 1e-6);
}

// Lens preset mapping + spec parity against the AE registered ranges and preserved fields.
void testLensPresetMappingAndSpecParity() {
    auto makeUserState = [] {
        aliris::IrisParams p{};
        p.uiLanguage = aliris::UILanguage::English;
        p.depthSource = aliris::DepthSource::ExternalLayer;
        p.depthMode = aliris::DepthMode::LinearMeters;
        p.focusDistanceM = 4.2f;
        p.rackFocus = 0.61f;
        p.quality = aliris::QualityLevel::Final;
        p.displayMode = aliris::DisplayMode::CoC;
        p.mixPercent = 73.0f;
        p.breathingEnabled = true;
        p.blades = 12;
        p.roundness = 0.8f;
        p.arcsColor = {0.1f, 0.2f, 0.3f};
        return p;
    };

    // Custom must not modify any optical field.
    {
        aliris::IrisParams p = makeUserState();
        const aliris::IrisParams before = p;
        aliris::applyLensPreset(aliris::LensPreset::Custom, p);
        CHECK(p.lensPreset == aliris::LensPreset::Custom);
        CHECK_NEAR(p.blurRadiusPx, before.blurRadiusPx, 0.0);
        CHECK(p.apertureShape == before.apertureShape);
        CHECK(p.blades == before.blades);
        CHECK_NEAR(p.roundness, before.roundness, 0.0);
        CHECK_NEAR(p.swirl, before.swirl, 0.0);
        CHECK_NEAR(p.coma, before.coma, 0.0);
        CHECK_NEAR(p.astigmatism, before.astigmatism, 0.0);
        CHECK_NEAR(p.rimIntensity, before.rimIntensity, 0.0);
        CHECK_NEAR(p.onionRings, before.onionRings, 0.0);
        CHECK_NEAR(p.arcsColor.r, before.arcsColor.r, 0.0);
    }

    struct ExpectedPreset {
        aliris::LensPreset preset;
        float blur;
        aliris::ApertureShape shape;
        int blades;      // -1 = unchanged by preset
        float roundness; // -1 = unchanged by preset
        float anamorphic;
        float swirl;
        float coma;
        float astigmatism;
        float catEye;
        float bokehCA;
        float rim;
        float onion;
        float deakinizer;
        float breathAmount;
        bool setsArcsColor;
    };
    const ExpectedPreset expected[] = {
        {aliris::LensPreset::DoubleGauss50, 28.0f, aliris::ApertureShape::Polygon, 7, 0.45f, 1.0f,
         0.15f, 2.0f, 0.0f, 0.2f, 0.15f, 0.35f, 0.12f, 0.0f, 0.25f, false},
        {aliris::LensPreset::Petzval85, 36.0f, aliris::ApertureShape::Round, -1, 1.0f, 1.0f, 1.35f,
         12.0f, 8.0f, 0.55f, 0.35f, 0.85f, 0.05f, 0.35f, 0.45f, false},
        {aliris::LensPreset::Anamorphic40, 32.0f, aliris::ApertureShape::Round, -1, -1.0f, 2.0f,
         0.0f, 6.0f, 14.0f, 0.3f, 0.45f, 0.6f, 0.0f, 0.2f, 0.4f, true},
        {aliris::LensPreset::VintagePrime35, 24.0f, aliris::ApertureShape::Polygon, 5, 0.15f, 1.0f,
         0.85f, 18.0f, -10.0f, 0.45f, 0.6f, 0.95f, 0.3f, 0.25f, 0.5f, false},
    };

    for (const ExpectedPreset& e : expected) {
        aliris::IrisParams p = makeUserState();
        aliris::applyLensPreset(e.preset, p);

        CHECK(p.lensPreset == e.preset);
        CHECK_NEAR(p.blurRadiusPx, e.blur, 1e-6);
        CHECK(p.apertureShape == e.shape);
        CHECK(p.blades == (e.blades >= 0 ? e.blades : 12));
        CHECK_NEAR(p.roundness, e.roundness >= 0.0f ? e.roundness : 0.8f, 1e-6);
        CHECK_NEAR(p.anamorphicRatio, e.anamorphic, 1e-6);
        CHECK_NEAR(p.swirl, e.swirl, 1e-6);
        CHECK_NEAR(p.coma, e.coma, 1e-6);
        CHECK_NEAR(p.astigmatism, e.astigmatism, 1e-6);
        CHECK_NEAR(p.catEyeVignette, e.catEye, 1e-6);
        CHECK_NEAR(p.bokehCA, e.bokehCA, 1e-6);
        CHECK_NEAR(p.rimIntensity, e.rim, 1e-6);
        CHECK_NEAR(p.onionRings, e.onion, 1e-6);
        CHECK_NEAR(p.deakinizer, e.deakinizer, 1e-6);
        CHECK_NEAR(p.breathingAmount, e.breathAmount, 1e-6);
        if (e.setsArcsColor) {
            CHECK_NEAR(p.arcsColor.r, 0.35, 1e-6);
            CHECK_NEAR(p.arcsColor.g, 0.72, 1e-6);
            CHECK_NEAR(p.arcsColor.b, 1.00, 1e-6);
        } else {
            CHECK_NEAR(p.arcsColor.r, 0.1, 1e-6);
            CHECK_NEAR(p.arcsColor.g, 0.2, 1e-6);
            CHECK_NEAR(p.arcsColor.b, 0.3, 1e-6);
        }

        // Non-optical user state is preserved across every preset.
        CHECK(p.uiLanguage == aliris::UILanguage::English);
        CHECK(p.depthSource == aliris::DepthSource::ExternalLayer);
        CHECK(p.depthMode == aliris::DepthMode::LinearMeters);
        CHECK_NEAR(p.focusDistanceM, 4.2, 1e-6);
        CHECK_NEAR(p.rackFocus, 0.61, 1e-6);
        CHECK(p.quality == aliris::QualityLevel::Final);
        CHECK(p.displayMode == aliris::DisplayMode::CoC);
        CHECK_NEAR(p.mixPercent, 73.0, 1e-6);
        CHECK(p.breathingEnabled);

        // Spec parity: every preset-written value must sit inside the AE registered valid range
        // for its ParamID, so writeLensPresetToAEParams() can never emit a rejected value.
        CHECK(p.blurRadiusPx >= 0.0f && p.blurRadiusPx <= 500.0f);
        CHECK(static_cast<int>(p.apertureShape) >= 1 && static_cast<int>(p.apertureShape) <= 7);
        CHECK(p.blades >= 3 && p.blades <= 16);
        CHECK(p.roundness >= 0.0f && p.roundness <= 1.0f);
        CHECK(p.anamorphicRatio >= 0.5f && p.anamorphicRatio <= 2.5f);
        CHECK(p.swirl >= -2.0f && p.swirl <= 2.0f);
        CHECK(p.coma >= -50.0f && p.coma <= 50.0f);
        CHECK(p.astigmatism >= -50.0f && p.astigmatism <= 50.0f);
        CHECK(p.catEyeVignette >= 0.0f && p.catEyeVignette <= 1.0f);
        CHECK(p.bokehCA >= -2.0f && p.bokehCA <= 2.0f);
        CHECK(p.rimIntensity >= 0.0f && p.rimIntensity <= 3.0f);
        CHECK(p.onionRings >= 0.0f && p.onionRings <= 1.0f);
        CHECK(p.deakinizer >= 0.0f && p.deakinizer <= 1.0f);
        CHECK(p.breathingAmount >= -1.0f && p.breathingAmount <= 1.0f);

        // 8-bit ARGB round-trip used by writeLensPresetToAEParams() must keep alpha at 255.
        const auto toByte = [](float v) {
            return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
        };
        const int r = toByte(p.arcsColor.r);
        const int g = toByte(p.arcsColor.g);
        const int b = toByte(p.arcsColor.b);
        const int a = 255;
        CHECK(r >= 0 && r <= 255);
        CHECK(g >= 0 && g <= 255);
        CHECK(b >= 0 && b <= 255);
        CHECK(a == 255);
        CHECK_NEAR(static_cast<float>(r) / 255.0f, p.arcsColor.r, 1.0 / 255.0);
        CHECK_NEAR(static_cast<float>(g) / 255.0f, p.arcsColor.g, 1.0 / 255.0);
        CHECK_NEAR(static_cast<float>(b) / 255.0f, p.arcsColor.b, 1.0 / 255.0);
    }
}

// ParamID layout parity with docs/PARAMETERS.md §11 and bilingual_ui.cpp's name table.
void testParamIdContract() {
    CHECK(static_cast<int>(aliris::PARAM_INPUT) == 0);
    CHECK(static_cast<int>(aliris::PARAM_UI_LANGUAGE) == 1);
    CHECK(static_cast<int>(aliris::PARAM_LENS_PRESET) == 2);
    CHECK(static_cast<int>(aliris::PARAM_DEPTH_LAYER) == 5);
    CHECK(static_cast<int>(aliris::PARAM_DEPTH_MODE) == 6);
    CHECK(static_cast<int>(aliris::PARAM_FOCUS_DISTANCE) == 7);
    CHECK(static_cast<int>(aliris::PARAM_RACK_FOCUS) == 8);
    CHECK(static_cast<int>(aliris::PARAM_LATERAL_CA) == 36);
    CHECK(static_cast<int>(aliris::PARAM_OPTIC_CENTER) == 38);
    CHECK(static_cast<int>(aliris::PARAM_FOCUS_NEAR_M) == 45);
    CHECK(static_cast<int>(aliris::PARAM_FOCUS_FAR_M) == 46);
    CHECK(static_cast<int>(aliris::PARAM_ARCS_COLOR) == 57);
    CHECK(static_cast<int>(aliris::PARAM_MIX) == 66);
    CHECK(static_cast<int>(aliris::PARAM_GRP_QUALITY_END) == 67);
    CHECK(static_cast<int>(aliris::PARAM_COUNT) == 68);

    // The 6 group pairs must be strictly ordered start < end and non-overlapping.
    const int starts[] = {
        aliris::PARAM_GRP_LENS_START,       aliris::PARAM_GRP_IRIS_START,
        aliris::PARAM_GRP_ABERRATION_START, aliris::PARAM_GRP_BREATHING_START,
        aliris::PARAM_GRP_FINISH_START,     aliris::PARAM_GRP_QUALITY_START,
    };
    const int ends[] = {
        aliris::PARAM_GRP_LENS_END,       aliris::PARAM_GRP_IRIS_END,
        aliris::PARAM_GRP_ABERRATION_END, aliris::PARAM_GRP_BREATHING_END,
        aliris::PARAM_GRP_FINISH_END,     aliris::PARAM_GRP_QUALITY_END,
    };
    for (int i = 0; i < 6; ++i) {
        CHECK(starts[i] < ends[i]);
        if (i > 0) {
            CHECK(ends[i - 1] < starts[i]);
        }
    }
    CHECK(ends[5] == static_cast<int>(aliris::PARAM_GRP_QUALITY_END));

    // samplesForQuality parity with popup_choices::kQuality labels (32/96/256/768).
    CHECK(aliris::samplesForQuality(aliris::QualityLevel::Draft) == 32);
    CHECK(aliris::samplesForQuality(aliris::QualityLevel::Preview) == 96);
    CHECK(aliris::samplesForQuality(aliris::QualityLevel::Standard) == 256);
    CHECK(aliris::samplesForQuality(aliris::QualityLevel::Final) == 768);
}

std::vector<std::string> splitPopupItems(const char* choices) {
    std::vector<std::string> items;
    if (choices == nullptr) return items;
    const std::string all(choices);
    size_t start = 0;
    while (start <= all.size()) {
        const size_t bar = all.find('|', start);
        const size_t end = (bar == std::string::npos) ? all.size() : bar;
        items.push_back(all.substr(start, end - start));
        if (bar == std::string::npos) break;
        start = bar + 1;
    }
    return items;
}

// Exhaustive 1-based AE popup index <-> 0-offset core enum value <-> bilingual label audit
// across all 32 items of all 7 popups (guards against off-by-one or reordered menu items).
void testPopupEnumOrderExhaustive() {
    struct ExpectedItem {
        int enumValue;
        const char* label;
    };
    struct ExpectedPopup {
        aliris::ParamID id;
        const char* choices;
        std::vector<ExpectedItem> items;
    };

    const std::vector<ExpectedPopup> popups = {
        {aliris::PARAM_UI_LANGUAGE, aliris::popup_choices::kUILanguage,
         {{static_cast<int>(aliris::UILanguage::Bilingual), "中英双语 Bilingual"},
          {static_cast<int>(aliris::UILanguage::Chinese), "中文"},
          {static_cast<int>(aliris::UILanguage::English), "English"}}},
        {aliris::PARAM_LENS_PRESET, aliris::popup_choices::kLensPreset,
         {{static_cast<int>(aliris::LensPreset::DoubleGauss50), "DoubleGauss 50 标准"},
          {static_cast<int>(aliris::LensPreset::Petzval85), "Petzval 85 旋焦"},
          {static_cast<int>(aliris::LensPreset::Anamorphic40), "Anamorphic 宽银幕"},
          {static_cast<int>(aliris::LensPreset::VintagePrime35), "Vintage 35 复古"},
          {static_cast<int>(aliris::LensPreset::Custom), "Custom 自定义"}}},
        {aliris::PARAM_DEPTH_SOURCE, aliris::popup_choices::kDepthSource,
         {{static_cast<int>(aliris::DepthSource::AutoLumaGradient), "自动景深 Auto"},
          {static_cast<int>(aliris::DepthSource::ExternalLayer), "外部深度层 Depth Layer"},
          {static_cast<int>(aliris::DepthSource::AlphaChannel), "Alpha 通道"},
          {static_cast<int>(aliris::DepthSource::RadialDistance), "径向深度 Radial"},
          {static_cast<int>(aliris::DepthSource::FlatPlane), "平面 Flat"}}},
        {aliris::PARAM_DEPTH_MODE, aliris::popup_choices::kDepthMode,
         {{static_cast<int>(aliris::DepthMode::PositiveZ), "PositiveZ 近黑远白"},
          {static_cast<int>(aliris::DepthMode::NegativeZ), "NegativeZ 近白远黑"},
          {static_cast<int>(aliris::DepthMode::Normalized), "Normalized 0-1"},
          {static_cast<int>(aliris::DepthMode::LinearMeters), "Linear 米制"}}},
        {aliris::PARAM_APERTURE_SHAPE, aliris::popup_choices::kApertureShape,
         {{static_cast<int>(aliris::ApertureShape::Round), "圆形 Round"},
          {static_cast<int>(aliris::ApertureShape::Polygon), "多边形 Polygon"},
          {static_cast<int>(aliris::ApertureShape::Heart), "心形 Heart"},
          {static_cast<int>(aliris::ApertureShape::Star), "星形 Star"},
          {static_cast<int>(aliris::ApertureShape::Flower), "五瓣花 Flower"},
          {static_cast<int>(aliris::ApertureShape::CatEye), "猫眼 Cat-Eye"},
          {static_cast<int>(aliris::ApertureShape::CustomMap), "外部贴图 Map"}}},
        {aliris::PARAM_QUALITY, aliris::popup_choices::kQuality,
         {{static_cast<int>(aliris::QualityLevel::Draft), "草稿 Draft 32"},
          {static_cast<int>(aliris::QualityLevel::Preview), "预览 Preview 96"},
          {static_cast<int>(aliris::QualityLevel::Standard), "标准 Standard 256"},
          {static_cast<int>(aliris::QualityLevel::Final), "最终 Final 768"}}},
        {aliris::PARAM_DISPLAY_MODE, aliris::popup_choices::kDisplayMode,
         {{static_cast<int>(aliris::DisplayMode::Beauty), "最终成像 Beauty"},
          {static_cast<int>(aliris::DisplayMode::DepthMap), "深度图 Depth"},
          {static_cast<int>(aliris::DisplayMode::CoC), "弥散圆 CoC"},
          {static_cast<int>(aliris::DisplayMode::Aperture), "光圈预览 Aperture"}}},
    };

    CHECK(popups.size() == aliris_ae::kPopupSpecCount);
    int totalItems = 0;
    for (size_t pi = 0; pi < popups.size(); ++pi) {
        const ExpectedPopup& ep = popups[pi];
        CHECK(aliris_ae::kPopupSpecs[pi].id == ep.id);
        CHECK(aliris_ae::kPopupSpecs[pi].choices == ep.choices);  // same static literal pointer
        CHECK(aliris_ae::popupChoiceCount(ep.id) == static_cast<int>(ep.items.size()));

        const std::vector<std::string> actual = splitPopupItems(ep.choices);
        CHECK(actual.size() == ep.items.size());
        for (size_t ii = 0; ii < ep.items.size() && ii < actual.size(); ++ii) {
            ++totalItems;
            const int expectedPopupIndex = static_cast<int>(ii) + 1;  // AE popups are 1-based
            CHECK(ep.items[ii].enumValue == expectedPopupIndex);
            CHECK(actual[ii] == ep.items[ii].label);
            CHECK(!actual[ii].empty());
            CHECK(actual[ii].size() <= kAeMaxParamNameBytes);
            CHECK(isValidUtf8(actual[ii].c_str()));

            // Must survive copying into a 32-byte AE buffer without truncation or mojibake.
            char buf[kAeParamNameBufSize];
            aliris_ui::fitUtf8ParamName(actual[ii].c_str(), buf, sizeof(buf));
            CHECK(actual[ii] == buf);

            // 1-based read-back round-trip: AE popup value -> enum -> identical integer.
            const int roundTrip = aliris_ae::clampPopup<int>(
                expectedPopupIndex, 1, static_cast<int>(ep.items.size()), -1);
            CHECK(roundTrip == ep.items[ii].enumValue);
        }
    }
    CHECK(totalItems == 32);

    // Verify the numeric sample count embedded in each Quality label matches samplesForQuality().
    const std::vector<std::string> qItems = splitPopupItems(aliris::popup_choices::kQuality);
    const aliris::QualityLevel qLevels[4] = {
        aliris::QualityLevel::Draft, aliris::QualityLevel::Preview,
        aliris::QualityLevel::Standard, aliris::QualityLevel::Final,
    };
    for (int qi = 0; qi < 4 && static_cast<size_t>(qi) < qItems.size(); ++qi) {
        const int samples = aliris::samplesForQuality(qLevels[qi]);
        const std::string suffix = " " + std::to_string(samples);
        CHECK(qItems[static_cast<size_t>(qi)].size() > suffix.size());
        CHECK(qItems[static_cast<size_t>(qi)].compare(
                  qItems[static_cast<size_t>(qi)].size() - suffix.size(),
                  suffix.size(), suffix) == 0);
    }
}

// String pointers returned to AE must point to immutable static storage (never stack/heap
// temporaries) and remain identical and race-free under concurrent MFR / UI queries.
void testStringPointerStabilityAndThreadSafety() {
    const aliris::UILanguage langs[3] = {
        aliris::UILanguage::Bilingual,
        aliris::UILanguage::Chinese,
        aliris::UILanguage::English,
    };

    // Snapshot every pointer on the main thread.
    std::vector<const char*> snapshot(static_cast<size_t>(aliris::PARAM_COUNT) * 3, nullptr);
    for (int idx = aliris::PARAM_INPUT; idx < aliris::PARAM_COUNT; ++idx) {
        const aliris::ParamID id = static_cast<aliris::ParamID>(idx);
        for (int li = 0; li < 3; ++li) {
            const char* p = aliris_ui::getParamName(id, langs[li]);
            CHECK(p != nullptr);
            CHECK(isValidUtf8(p));
            snapshot[static_cast<size_t>(idx) * 3 + static_cast<size_t>(li)] = p;
        }
    }

    // Repeated and interleaved lookups return the exact same pointer addresses.
    for (int rep = 0; rep < 16; ++rep) {
        for (int idx = aliris::PARAM_COUNT - 1; idx >= aliris::PARAM_INPUT; --idx) {
            const aliris::ParamID id = static_cast<aliris::ParamID>(idx);
            for (int li = 0; li < 3; ++li) {
                const char* p = aliris_ui::getParamName(id, langs[li]);
                CHECK(p == snapshot[static_cast<size_t>(idx) * 3 + static_cast<size_t>(li)]);
            }
        }
    }

    // Out-of-range IDs return a stable non-null pointer to "".
    const int badIds[] = {
        std::numeric_limits<int>::min(), -100, -1, aliris::PARAM_INPUT,
        aliris::PARAM_COUNT, aliris::PARAM_COUNT + 1, 9999, std::numeric_limits<int>::max(),
    };
    for (int rawId : badIds) {
        for (aliris::UILanguage lang : langs) {
            const char* a = aliris_ui::getParamName(static_cast<aliris::ParamID>(rawId), lang);
            const char* b = aliris_ui::getParamName(static_cast<aliris::ParamID>(rawId), lang);
            CHECK(a != nullptr);
            CHECK(a == b);
            CHECK(std::strcmp(a, "") == 0);
        }
    }

    // Concurrent readers (simulating AE MFR render threads + main UI thread) must observe
    // identical static pointers, valid UTF-8 names, and thread-local fit/disable results.
    std::atomic<int> threadErrors{0};
    std::vector<std::thread> workers;
    for (int t = 0; t < 8; ++t) {
        workers.emplace_back([&, t]() {
            aliris::IrisParams local{};
            local.depthMode = (t % 2 == 0) ? aliris::DepthMode::LinearMeters
                                           : aliris::DepthMode::PositiveZ;
            local.breathingEnabled = (t % 3 == 0);
            char localBuf[kAeParamNameBufSize];
            for (int iter = 0; iter < 250; ++iter) {
                for (int idx = aliris::PARAM_INPUT; idx < aliris::PARAM_COUNT; ++idx) {
                    const aliris::ParamID id = static_cast<aliris::ParamID>(idx);
                    for (int li = 0; li < 3; ++li) {
                        const char* p = aliris_ui::getParamName(id, langs[li]);
                        if (p != snapshot[static_cast<size_t>(idx) * 3 + static_cast<size_t>(li)]) {
                            threadErrors.fetch_add(1, std::memory_order_relaxed);
                            return;
                        }
                        aliris_ui::fitUtf8ParamName(p, localBuf, sizeof(localBuf));
                        if (!isValidUtf8(localBuf) || std::strcmp(localBuf, p) != 0) {
                            threadErrors.fetch_add(1, std::memory_order_relaxed);
                            return;
                        }
                    }
                    (void)aliris_ui::isParamDisabled(id, local);
                }
            }
        });
    }
    for (std::thread& w : workers) {
        w.join();
    }
    CHECK(threadErrors.load() == 0);
}

// Every IrisParams default must sit inside both the AE valid range and the AE slider range
// registered in ae/ae_params.h (and documented in docs/PARAMETERS.md).
void testAllParamDefaultsWithinRanges() {
    const aliris::IrisParams d{};

    struct FloatRange {
        aliris::ParamID id;
        float value;
        float validMin;
        float validMax;
        float sliderMin;
        float sliderMax;
    };
    const FloatRange floatParams[] = {
        {aliris::PARAM_FOCUS_DISTANCE, d.focusDistanceM, 0.01f, 1000.0f, 0.1f, 50.0f},
        {aliris::PARAM_RACK_FOCUS, d.rackFocus, 0.0f, 1.0f, 0.0f, 1.0f},
        {aliris::PARAM_BLUR_RADIUS, d.blurRadiusPx, 0.0f, 500.0f, 0.0f, 150.0f},
        {aliris::PARAM_FOCUS_BAND, d.focusBand, 0.0f, 1.0f, 0.0f, 0.5f},
        {aliris::PARAM_DEPTH_GAIN, d.depthGain, 0.0f, 10.0f, 0.0f, 4.0f},
        {aliris::PARAM_DEPTH_BIAS, d.depthBias, -2.0f, 2.0f, -1.0f, 1.0f},
        {aliris::PARAM_FIELD_CURVATURE, d.fieldCurvature, -1.0f, 1.0f, -1.0f, 1.0f},
        {aliris::PARAM_ROUNDNESS, d.roundness, 0.0f, 1.0f, 0.0f, 1.0f},
        {aliris::PARAM_BLADE_OPENING, d.bladeOpening, 0.1f, 1.0f, 0.1f, 1.0f},
        {aliris::PARAM_BLADE_SOFTNESS, d.bladeSoftness, 0.0f, 0.3f, 0.0f, 0.3f},
        {aliris::PARAM_ROTATION_ON_CLOSE, d.rotationOnCloseDeg, -90.0f, 90.0f, -90.0f, 90.0f},
        {aliris::PARAM_MAP_SCALE, d.mapScale, 0.1f, 3.0f, 0.1f, 3.0f},
        {aliris::PARAM_ANAMORPHIC_RATIO, d.anamorphicRatio, 0.5f, 2.5f, 0.5f, 2.5f},
        {aliris::PARAM_SWIRL, d.swirl, -2.0f, 2.0f, -2.0f, 2.0f},
        {aliris::PARAM_COMA, d.coma, -50.0f, 50.0f, -50.0f, 50.0f},
        {aliris::PARAM_ASTIGMATISM, d.astigmatism, -50.0f, 50.0f, -50.0f, 50.0f},
        {aliris::PARAM_CATEYE_VIGNETTE, d.catEyeVignette, 0.0f, 1.0f, 0.0f, 1.0f},
        {aliris::PARAM_BOKEH_CA, d.bokehCA, -2.0f, 2.0f, -2.0f, 2.0f},
        {aliris::PARAM_LATERAL_CA, d.lateralCA, 0.0f, 20.0f, 0.0f, 20.0f},
        {aliris::PARAM_LENS_DISTORTION, d.lensDistortion, -0.5f, 0.5f, -0.5f, 0.5f},
        {aliris::PARAM_BREATHING_AMOUNT, d.breathingAmount, -1.0f, 1.0f, -1.0f, 1.0f},
        {aliris::PARAM_BREATHING_X, d.breathingX, -1.0f, 1.0f, -1.0f, 1.0f},
        {aliris::PARAM_BREATHING_Y, d.breathingY, -1.0f, 1.0f, -1.0f, 1.0f},
        {aliris::PARAM_FOCUS_NEAR_M, d.focusNearM, 0.01f, 100.0f, 0.1f, 10.0f},
        {aliris::PARAM_FOCUS_FAR_M, d.focusFarM, 0.1f, 10000.0f, 1.0f, 100.0f},
        {aliris::PARAM_HIGHLIGHT_GAIN, d.highlightGain, 0.0f, 8.0f, 0.0f, 8.0f},
        {aliris::PARAM_RIM_INTENSITY, d.rimIntensity, 0.0f, 3.0f, 0.0f, 3.0f},
        {aliris::PARAM_RIM_WIDTH, d.rimWidth, 0.01f, 0.4f, 0.01f, 0.4f},
        {aliris::PARAM_IMPRESSION, d.impression, -1.0f, 1.0f, -1.0f, 1.0f},
        {aliris::PARAM_ONION_RINGS, d.onionRings, 0.0f, 1.0f, 0.0f, 1.0f},
        {aliris::PARAM_DEAKINIZER, d.deakinizer, 0.0f, 1.0f, 0.0f, 1.0f},
        {aliris::PARAM_ARCS_INTENSITY, d.arcsIntensity, 0.0f, 1.0f, 0.0f, 1.0f},
        {aliris::PARAM_RING_GLOW, d.ringGlow, 0.0f, 1.0f, 0.0f, 1.0f},
        {aliris::PARAM_BLOOM_AMOUNT, d.bloomAmount, 0.0f, 1.0f, 0.0f, 1.0f},
        {aliris::PARAM_BLOOM_THRESHOLD, d.bloomThreshold, 0.0f, 4.0f, 0.0f, 4.0f},
        {aliris::PARAM_BLOOM_WARMTH, d.bloomWarmth, -1.0f, 1.0f, -1.0f, 1.0f},
        {aliris::PARAM_MIX, d.mixPercent, 0.0f, 100.0f, 0.0f, 100.0f},
    };
    for (const FloatRange& r : floatParams) {
        CHECK(r.id > aliris::PARAM_INPUT && r.id < aliris::PARAM_COUNT);
        CHECK(std::isfinite(r.value));
        CHECK(r.validMin <= r.sliderMin && r.sliderMin <= r.sliderMax && r.sliderMax <= r.validMax);
        CHECK(r.value >= r.validMin && r.value <= r.validMax);
        CHECK(r.value >= r.sliderMin && r.value <= r.sliderMax);
    }

    // Integer sliders, angles, point, color, checkboxes, and physical ordering invariants.
    CHECK(d.blades >= 3 && d.blades <= 16);
    CHECK(d.ringCount >= 2 && d.ringCount <= 32);
    CHECK(std::isfinite(d.rotationDeg));
    CHECK(std::isfinite(d.mapAngleDeg));
    CHECK(d.opticCenterX >= 0.0f && d.opticCenterX <= 1.0f);
    CHECK(d.opticCenterY >= 0.0f && d.opticCenterY <= 1.0f);
    CHECK(d.arcsColor.r >= 0.0f && d.arcsColor.r <= 1.0f);
    CHECK(d.arcsColor.g >= 0.0f && d.arcsColor.g <= 1.0f);
    CHECK(d.arcsColor.b >= 0.0f && d.arcsColor.b <= 1.0f);
    CHECK(d.focusNearM < d.focusFarM);
    CHECK(d.spreadForeground);
    CHECK(d.protectEdges);
    CHECK(!d.breathingEnabled);
}

}  // namespace

int main() {
    testAllParamNames();
    testFitUtf8ParamName();
    testIsParamDisabled();
    testGrayingTruthTable();
    testPopupSpecsAndIndexing();
    testPopupEnumOrderExhaustive();
    testNameUtf8TruncationSweep();
    testStringPointerStabilityAndThreadSafety();
    testAllParamDefaultsWithinRanges();
    testPixelParamScaling();
    testNormalizePointCoord();
    testLensPresetMappingAndSpecParity();
    testParamIdContract();
    return TEST_SUMMARY("bilingual_ui");
}
