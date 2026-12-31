// KinoLens for After Effects — Native C++17 Plugin Entry Point (Seat 7: ae-bridge)
// Host bridge for aliris::renderIrisFrame:
//  * PiPL identity & flags (ali_iris_identity.h / ali_iris.r)
//  * PF_Cmd_PARAMS_SETUP: all 89 explicit parameters in exact ParamID order (ae_params.h)
//  * PF_Cmd_USER_CHANGED_PARAM / PF_Cmd_UPDATE_PARAMS_UI: lens presets + bilingual UI (Seat 8)
//  * PF_Cmd_SMART_PRE_RENDER / PF_Cmd_SMART_RENDER: SmartFX + MFR (PF_OutFlag2_I_AM_THREADSAFE)
//  * PF_Cmd_RENDER: legacy fallback (8/16/32-bpc)
//  * Works identically on Adjustment Layers (调整图层) and Footage Layers (普通图层):
//    neither PF_OutFlag_PIX_INDEPENDENT nor PF_OutFlag_WORKS_IN_PLACE is ever set.

#ifdef ALIRIS_WITH_AE_SDK

#if defined(__APPLE__)
#include <CoreServices/CoreServices.h>
#endif

#include <AE_Effect.h>
#include <AE_EffectCB.h>
#pragma push_macro("register")
#define register
#include <AE_EffectCBSuites.h>
#pragma pop_macro("register")
#include <AE_EffectPixelFormat.h>
#include <AE_Macros.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <new>

#include "ae/ae_params.h"
#include "ae/ae_pixel_convert.h"
#include "ae/ali_iris_identity.h"
#if defined(__has_include)
#if __has_include("ae/bilingual_ui.h")
#include "ae/bilingual_ui.h"
#endif
#endif
#include "core/iris_param_spec.h"
#include "core/iris_types.h"
#include "core/module_interfaces.h"

// ---- Compile-time verification of PiPL identity constants against AE SDK headers ----
static_assert(sizeof(ALI_NAME) <= PF_MAX_EFFECT_NAME_LEN, "Effect name exceeds AE limit");
static_assert(sizeof(ALI_NAME) - 1 == 27 && sizeof(ALI_NAME) <= 32,
              "KinoLens display name must be 27 UTF-8 bytes and fit PF_ParamDef::name");
static_assert(ALI_MATCH != nullptr, "Match name must be defined");
static_assert(ALI_VERSION == 0x00100601, "Packed v2.0.1 version must be 0x00100601");
static_assert(ALI_VERSION == PF_VERSION(2, 0, 0, PF_Stage_RELEASE, 1), "PiPL version mismatch");
static_assert(aliris::PARAM_COUNT == 90, "v2 param table must have 90 slots (IDs 0..89)");
static_assert(aliris::PARAM_GRP_FILM_END == 89, "Last explicit param must be ID 89");
static_assert(ALI_FLAGS == (PF_OutFlag_DEEP_COLOR_AWARE | PF_OutFlag_SEND_UPDATE_PARAMS_UI),
              "ALI_FLAGS must match AE SDK PF_OutFlag constants");
static_assert(ALI_FLAGS2 == (PF_OutFlag2_SUPPORTS_SMART_RENDER | PF_OutFlag2_FLOAT_COLOR_AWARE |
                             PF_OutFlag2_I_AM_THREADSAFE),
              "ALI_FLAGS2 must match AE SDK PF_OutFlag2 constants");
static_assert((ALI_FLAGS & PF_OutFlag_PIX_INDEPENDENT) == 0,
              "DoF neighborhood sampling forbids PF_OutFlag_PIX_INDEPENDENT");
static_assert((ALI_FLAGS & PF_OutFlag_WORKS_IN_PLACE) == 0,
              "Adjustment Layer support forbids PF_OutFlag_WORKS_IN_PLACE");

namespace {

// Per-render state passed from PF_Cmd_SMART_PRE_RENDER to PF_Cmd_SMART_RENDER.
// Immutable during render; freed by AE via pre_render_data_destructor (MFR-safe).
struct PreRenderData {
    aliris::IrisParams params{};
    PF_LRect outputRect{0, 0, 0, 0};
    bool hasDepthLayer = false;
    bool hasApertureLayer = false;
};

void destroyPreRenderData(void* pre_render_data) {
    delete static_cast<PreRenderData*>(pre_render_data);
}

int resolveQualitySamples(aliris::QualityLevel quality) {
    switch (quality) {
        case aliris::QualityLevel::Draft: return 32;
        case aliris::QualityLevel::Preview: return 96;
        case aliris::QualityLevel::Standard: return 256;
        case aliris::QualityLevel::Final: return 768;
    }
    return 96;
}

aliris::RenderContext makeRenderContext(const PF_InData* in_data, const aliris::FloatImage& input,
                                        const aliris::IrisParams& params) {
    aliris::RenderContext ctx{};
    ctx.width = input.width;
    ctx.height = input.height;
    ctx.pixelAspect = aliris_ae::pixelAspect(in_data);
    const double dsx = aliris_ae::downsampleX(in_data);
    const double dsy = aliris_ae::downsampleY(in_data);
    const double dsAspect = dsy / dsx;
    ctx.downsampleAspect = (std::isfinite(dsAspect) && dsAspect > 0.0)
                               ? static_cast<float>(dsAspect)
                               : 1.0f;
    ctx.qualitySamples = resolveQualitySamples(in_data->quality == PF_Quality_LO
                                                   ? aliris::QualityLevel::Draft : params.quality);
    ctx.randomSeed = 0xA11715u;
    return ctx;
}

void reportProgress(PF_InData* in_data, A_long step) {
    if (in_data->inter.abort) {
        if (const PF_Err err = PF_ABORT(in_data)) throw err;
    }
    if (in_data->inter.progress) {
        if (const PF_Err err = PF_PROGRESS(in_data, step, 2)) throw err;
    }
}

void setErrorMessage(PF_OutData* out_data, const char* msg) {
    if (!out_data) {
        return;
    }
    std::snprintf(out_data->return_msg, sizeof(out_data->return_msg), "%s",
                  msg ? msg : "KinoLens: unexpected error.");
    out_data->out_flags |= PF_OutFlag_DISPLAY_ERROR_MESSAGE;
}

// Tracks SmartFX layer-pixel checkouts and always checks them in (exception-safe).
class SmartLayerCheckins {
public:
    SmartLayerCheckins(PF_InData* in_data, PF_SmartRenderCallbacks* cb)
        : in_data_(in_data), cb_(cb) {}
    ~SmartLayerCheckins() { release(); }
    PF_Err release() {
        PF_Err first = PF_Err_NONE;
        while (count_ > 0) {
            const PF_Err err = cb_->checkin_layer_pixels(in_data_->effect_ref, ids_[--count_]);
            if (!first) first = err;
        }
        return first;
    }
    SmartLayerCheckins(const SmartLayerCheckins&) = delete;
    SmartLayerCheckins& operator=(const SmartLayerCheckins&) = delete;

    PF_Err checkout(A_long checkoutId, PF_EffectWorld** outWorld) {
        *outWorld = nullptr;
        if (!in_data_ || !cb_ || !cb_->checkout_layer_pixels) {
            return PF_Err_BAD_CALLBACK_PARAM;
        }
        const PF_Err err = cb_->checkout_layer_pixels(in_data_->effect_ref, checkoutId, outWorld);
        if (err == PF_Err_NONE) {
            if (count_ < kMaxTracked) {
                ids_[count_++] = checkoutId;
            } else if (cb_->checkin_layer_pixels) {
                // Never leak a host checkout if the tracking table is ever exhausted.
                cb_->checkin_layer_pixels(in_data_->effect_ref, checkoutId);
                *outWorld = nullptr;
                return PF_Err_INTERNAL_STRUCT_DAMAGED;
            }
        }
        return err;
    }

private:
    static constexpr int kMaxTracked = 4;
    PF_InData* in_data_ = nullptr;
    PF_SmartRenderCallbacks* cb_ = nullptr;
    A_long ids_[kMaxTracked] = {0, 0, 0, 0};
    int count_ = 0;
};

// ---- Command handlers ----

PF_Err handleAbout(PF_OutData* out_data) {
    if (!out_data) {
        return PF_Err_BAD_CALLBACK_PARAM;
    }
    std::snprintf(out_data->return_msg, sizeof(out_data->return_msg),
                  "%s\nKinoLens Optical Lens Depth of Field / 电影光学镜头\n"
                  "Native After Effects Edition (migrated from Nuke AL_Iris 2.1)\n"
                  "8/16/32-bpc, SmartFX + MFR, Adjustment Layers / 调整图层.",
                  ALI_NAME);
    return PF_Err_NONE;
}

PF_Err handleGlobalSetup(PF_OutData* out_data) {
    if (!out_data) {
        return PF_Err_BAD_CALLBACK_PARAM;
    }
    out_data->my_version = ALI_VERSION;
    out_data->out_flags |= ALI_FLAGS;
    out_data->out_flags2 |= ALI_FLAGS2;
    return PF_Err_NONE;
}

PF_Err handleParamsSetup(PF_InData* in_data, PF_OutData* out_data) {
    return aliris_ae::registerIrisParams(in_data, out_data);
}

PF_Err handleUserChangedParam(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[],
                              PF_UserChangedParamExtra* extra) {
    if (!in_data || !out_data || !extra || !params) return PF_Err_BAD_CALLBACK_PARAM;
    const A_long changedIndex = extra->param_index;

    // Lens presets apply ONLY on supervised ID 2 edits (never on UPDATE_PARAMS_UI / time changes).
    if (changedIndex == aliris::PARAM_LENS_PRESET) {
        auto current = aliris_ae::readIrisParamsFromAE(in_data, params);
        if (current.lensPreset != aliris::LensPreset::Custom) {
            aliris::applyLensPreset(current.lensPreset, current);
            aliris_ae::writeLensPresetToAEParams(params, current);
            out_data->out_flags |= PF_OutFlag_FORCE_RERENDER;
        }
        // Custom (5) intentionally leaves every parameter value untouched.
        out_data->out_flags |= PF_OutFlag_REFRESH_UI;
        const PF_Err uiErr = aliris_ui::applyBilingualParamUI(in_data, params, current);
        return uiErr;
    }

    // Supervised dependent-UI drivers: 1 (language), 9 (blur), 65 (display), 70 (streak),
    // 72 (ghosts), 73 (veil), 79 (halation), 81 (grain), 87 (letterbox). Time changes arrive
    // separately via PF_Cmd_UPDATE_PARAMS_UI -> handleUpdateParamsUI (SEND_UPDATE_PARAMS_UI).
    switch (changedIndex) {
        case aliris::PARAM_UI_LANGUAGE:
        case aliris::PARAM_BLUR_RADIUS:
        case aliris::PARAM_DISPLAY_MODE:
        case aliris::PARAM_STREAK_AMOUNT:
        case aliris::PARAM_GHOST_AMOUNT:
        case aliris::PARAM_VEIL_AMOUNT:
        case aliris::PARAM_HALATION_AMOUNT:
        case aliris::PARAM_GRAIN_AMOUNT:
        case aliris::PARAM_BARS_ASPECT:
            break;
        default:
            return PF_Err_NONE;
    }

    const auto current = aliris_ae::readIrisParamsFromAE(in_data, params);
    out_data->out_flags |= PF_OutFlag_REFRESH_UI;
    return aliris_ui::applyBilingualParamUI(in_data, params, current);
}

PF_Err handleUpdateParamsUI(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[]) {
    if (!in_data || !params || !out_data) return PF_Err_BAD_CALLBACK_PARAM;
    // AE is already updating the controls. Do not request another refresh here.
    const auto current = aliris_ae::readIrisParamsFromAE(in_data, params);
    return aliris_ui::applyBilingualParamUI(in_data, params, current);
}

PF_Err handleSmartPreRender(PF_InData* in_data, PF_PreRenderExtra* extra) {
    if (!in_data || !extra || !extra->input || !extra->output || !extra->cb ||
        !extra->cb->checkout_layer) {
        return PF_Err_BAD_CALLBACK_PARAM;
    }

    const PF_LRect requestRect = extra->input->output_request.rect;
    aliris::IrisParams params = aliris_ae::readIrisParamsFromAE(
        in_data, nullptr, static_cast<int>(aliris_ae::rectWidth(requestRect)),
        static_cast<int>(aliris_ae::rectHeight(requestRect)));

    // Lens geometry and sampling use normalized frame coordinates. A padded tile
    // would move the optical center and change the aperture as the ROI moves.
    PF_RenderRequest req = extra->input->output_request;
    req.preserve_rgb_of_zero_alpha = TRUE;
    req.channel_mask = PF_ChannelMask_ARGB;
    req.rect = PF_LRect{-30000, -30000, 30000, 30000};

    PF_CheckoutResult inputResult;
    AEFX_CLR_STRUCT(inputResult);
    PF_Err err = extra->cb->checkout_layer(in_data->effect_ref, aliris::PARAM_INPUT,
                                           aliris::PARAM_INPUT, &req, in_data->current_time,
                                           in_data->time_step, in_data->time_scale, &inputResult);
    if (err != PF_Err_NONE) {
        return err;
    }

    // DoF preserves layer bounds; we can return extra pixels beyond the requested tile.
    extra->output->result_rect = inputResult.result_rect;
    extra->output->max_result_rect = inputResult.max_result_rect;
    extra->output->solid = FALSE;
    extra->output->reserved = 0;
    extra->output->flags |= PF_RenderOutputFlag_RETURNS_EXTRA_PIXELS;

    PreRenderData data{};
    data.params = params;
    data.outputRect = extra->output->result_rect;

    // SmartFX checkout_layer declares dependencies. Only checkout_layer_pixels
    // acquires pixels requiring a matching checkin during Smart Render.
    auto checkoutOptional = [&](aliris::ParamID id) {
        PF_CheckoutResult layerResult{};
        const PF_Err layerErr = extra->cb->checkout_layer(
            in_data->effect_ref, static_cast<PF_ParamIndex>(id), static_cast<PF_ParamIndex>(id),
            &req, in_data->current_time, in_data->time_step, in_data->time_scale, &layerResult);
        if (layerErr) throw layerErr;
        return !aliris_ae::isRectEmpty(layerResult.result_rect);
    };
    if (params.depthSource == aliris::DepthSource::ExternalLayer)
        data.hasDepthLayer = checkoutOptional(aliris::PARAM_DEPTH_LAYER);
    if (params.apertureShape == aliris::ApertureShape::CustomMap)
        data.hasApertureLayer = checkoutOptional(aliris::PARAM_APERTURE_MAP_LAYER);

    extra->output->pre_render_data = new PreRenderData(data);
    extra->output->delete_pre_render_data_func = &destroyPreRenderData;
    return PF_Err_NONE;
}

PF_Err handleSmartRender(PF_InData* in_data, PF_SmartRenderExtra* extra) {
    if (!in_data || !extra || !extra->input || !extra->cb || !extra->cb->checkout_layer_pixels ||
        !extra->cb->checkin_layer_pixels || !extra->cb->checkout_output ||
        !extra->input->pre_render_data) {
        return PF_Err_BAD_CALLBACK_PARAM;
    }
    const auto* preData = static_cast<const PreRenderData*>(extra->input->pre_render_data);
    if (aliris_ae::isRectEmpty(preData->outputRect)) return PF_Err_NONE;

    SmartLayerCheckins checkins(in_data, extra->cb);

    PF_EffectWorld* inputWorld = nullptr;
    PF_Err err = checkins.checkout(aliris::PARAM_INPUT, &inputWorld);
    if (err != PF_Err_NONE) {
        return err;
    }
    PF_EffectWorld* outputWorld = nullptr;
    err = extra->cb->checkout_output(in_data->effect_ref, &outputWorld);
    if (err != PF_Err_NONE) {
        return err;
    }

    // Never trust extra->input->bitdepth blindly: always ask PF_WorldSuite2 for the real
    // pixel format of EACH world (input, output, and optional layers can differ), and only
    // fall back to the host hint when PICA suites cannot answer.
    const int hintDepth = (extra->input->bitdepth == 8 || extra->input->bitdepth == 16 ||
                           extra->input->bitdepth == 32)
                              ? static_cast<int>(extra->input->bitdepth)
                              : 0;
    const int inDepth = aliris_ae::detectWorldBitDepth(in_data, inputWorld, hintDepth);
    const int outDepth = aliris_ae::detectWorldBitDepth(in_data, outputWorld, inDepth);

    if (!aliris_ae::isWorldValid(inputWorld, inDepth) ||
        !aliris_ae::isWorldValid(outputWorld, outDepth)) {
        return PF_Err_BAD_CALLBACK_PARAM;
    }

    reportProgress(in_data, 0);
    const auto& params = preData->params;

    const PF_LRect inputBounds = aliris_ae::worldBounds(*inputWorld);
    aliris::FloatImage depthImg;
    aliris::FloatImage apertureImg;
    aliris::ExternalInputs external{};

    auto checkoutOptionalPixels = [&](aliris::ParamID id, aliris::FloatImage& dst) {
        PF_EffectWorld* layerWorld = nullptr;
        if (const PF_Err layerErr = checkins.checkout(static_cast<A_long>(id), &layerWorld))
            throw layerErr;
        const int layerDepth = aliris_ae::detectWorldBitDepth(in_data, layerWorld, inDepth);
        if (!aliris_ae::isWorldValid(layerWorld, layerDepth))
            throw static_cast<PF_Err>(PF_Err_BAD_CALLBACK_PARAM);
        dst = id == aliris::PARAM_APERTURE_MAP_LAYER
                  ? aliris_ae::readWorldAsFloatImage(*layerWorld, layerDepth)
                  : aliris_ae::readWorldAlignedToRect(*layerWorld, layerDepth, inputBounds);
    };

    if (preData->hasDepthLayer) {
        checkoutOptionalPixels(aliris::PARAM_DEPTH_LAYER, depthImg);
        external.depthLayer = &depthImg;
    }
    if (preData->hasApertureLayer) {
        checkoutOptionalPixels(aliris::PARAM_APERTURE_MAP_LAYER, apertureImg);
        external.apertureLayer = &apertureImg;
    }

    const aliris::FloatImage inputImg = aliris_ae::readWorldAsFloatImage(*inputWorld, inDepth);
    const aliris::RenderContext ctx = makeRenderContext(in_data, inputImg, params);
    aliris::RenderStats stats{};
    reportProgress(in_data, 1);
    const aliris::FloatImage resultImg =
        aliris::renderIrisFrame(inputImg, external, params, ctx, &stats);

    reportProgress(in_data, 2);
    // Fill the entire result advertised with RETURNS_EXTRA_PIXELS, clipped to the output world.
    aliris_ae::writeFloatImageToWorld(resultImg, inputWorld->origin_x, inputWorld->origin_y,
                                      *outputWorld, outDepth, preData->outputRect);
    return checkins.release();
}

PF_Err handleLegacyRender(PF_InData* in_data, PF_ParamDef* params[], PF_LayerDef* output) {
    if (!in_data || !params || !output || !params[aliris::PARAM_INPUT]) {
        return PF_Err_BAD_CALLBACK_PARAM;
    }
    const PF_EffectWorld* inputWorld = &params[aliris::PARAM_INPUT]->u.ld;
    // Input and output worlds are queried independently (PF_GetPixelFormat is the only
    // reliable way to detect 32-bpc float in legacy PF_Cmd_RENDER).
    const int inDepth = aliris_ae::detectWorldBitDepth(in_data, inputWorld);
    const int outDepth = aliris_ae::detectWorldBitDepth(in_data, output, inDepth);

    if (!aliris_ae::isWorldValid(inputWorld, inDepth) ||
        !aliris_ae::isWorldValid(output, outDepth)) {
        return PF_Err_BAD_CALLBACK_PARAM;
    }
    reportProgress(in_data, 0);

    const aliris::IrisParams irisParams = aliris_ae::readIrisParamsFromAE(
        in_data, params, static_cast<int>(inputWorld->width), static_cast<int>(inputWorld->height));

    const PF_LRect inputBounds = aliris_ae::worldBounds(*inputWorld);
    aliris::FloatImage depthImg;
    aliris::FloatImage apertureImg;
    aliris::ExternalInputs external{};

    auto checkoutOptionalLayer = [&](aliris::ParamID id, aliris::FloatImage& dst) {
        aliris_ae::ScopedParamCheckout guard(in_data, id);
        const auto& world = guard.def().u.ld;
        if (world.data) {
            const int layerDepth = aliris_ae::detectWorldBitDepth(in_data, &world, inDepth);
            if (!aliris_ae::isWorldValid(&world, layerDepth))
                throw static_cast<PF_Err>(PF_Err_BAD_CALLBACK_PARAM);
            dst = id == aliris::PARAM_APERTURE_MAP_LAYER
                      ? aliris_ae::readWorldAsFloatImage(world, layerDepth)
                      : aliris_ae::readWorldAlignedToRect(world, layerDepth, inputBounds);
        }
        if (const PF_Err err = guard.release()) throw err;
        return !dst.empty();
    };

    if (irisParams.depthSource == aliris::DepthSource::ExternalLayer &&
        checkoutOptionalLayer(aliris::PARAM_DEPTH_LAYER, depthImg)) {
        external.depthLayer = &depthImg;
    }
    if (irisParams.apertureShape == aliris::ApertureShape::CustomMap &&
        checkoutOptionalLayer(aliris::PARAM_APERTURE_MAP_LAYER, apertureImg)) {
        external.apertureLayer = &apertureImg;
    }

    const aliris::FloatImage inputImg = aliris_ae::readWorldAsFloatImage(*inputWorld, inDepth);
    const aliris::RenderContext ctx = makeRenderContext(in_data, inputImg, irisParams);
    aliris::RenderStats stats{};
    reportProgress(in_data, 1);
    const aliris::FloatImage resultImg =
        aliris::renderIrisFrame(inputImg, external, irisParams, ctx, &stats);

    reportProgress(in_data, 2);
    // extent_hint describes content and can omit new pixels produced by defocus.
    const PF_LRect writeRect = aliris_ae::worldBounds(*output);
    aliris_ae::writeFloatImageToWorld(resultImg, inputWorld->origin_x, inputWorld->origin_y, *output,
                                      outDepth, writeRect);
    return PF_Err_NONE;
}

}  // namespace

#if defined(_WIN32) || defined(_WIN64)
#define ALI_EXPORT extern "C" __declspec(dllexport)
#else
#define ALI_EXPORT extern "C" __attribute__((visibility("default")))
#endif

ALI_EXPORT PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data,
                             PF_ParamDef* params[], PF_LayerDef* output, void* extra) {
    if (!in_data || !out_data) {
        return PF_Err_BAD_CALLBACK_PARAM;
    }
    try {
        switch (cmd) {
            case PF_Cmd_ABOUT:
                return handleAbout(out_data);
            case PF_Cmd_GLOBAL_SETUP:
                return handleGlobalSetup(out_data);
            case PF_Cmd_PARAMS_SETUP:
                return handleParamsSetup(in_data, out_data);
            case PF_Cmd_USER_CHANGED_PARAM:
                return handleUserChangedParam(in_data, out_data, params,
                                              static_cast<PF_UserChangedParamExtra*>(extra));
            case PF_Cmd_UPDATE_PARAMS_UI:
                return handleUpdateParamsUI(in_data, out_data, params);
            case PF_Cmd_SMART_PRE_RENDER:
                return handleSmartPreRender(in_data, static_cast<PF_PreRenderExtra*>(extra));
            case PF_Cmd_SMART_RENDER:
                return handleSmartRender(in_data, static_cast<PF_SmartRenderExtra*>(extra));
            case PF_Cmd_RENDER:
                return handleLegacyRender(in_data, params, output);
            default:
                return PF_Err_NONE;
        }
    } catch (PF_Err err) {
        return err;
    } catch (const std::bad_alloc&) {
        setErrorMessage(out_data, "KinoLens: out of memory while rendering frame.");
        return PF_Err_OUT_OF_MEMORY;
    } catch (const std::exception& e) {
        setErrorMessage(out_data, e.what());
        return PF_Err_INTERNAL_STRUCT_DAMAGED;
    } catch (...) {
        setErrorMessage(out_data, "KinoLens: unknown C++ exception during host callback.");
        return PF_Err_INTERNAL_STRUCT_DAMAGED;
    }
}

#endif  // ALIRIS_WITH_AE_SDK
