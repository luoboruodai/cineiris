#pragma once
// CineIris for After Effects — Pixel & World Conversion (Seat 7: ae-bridge)
// Converts AE PF_EffectWorld (8-bit PF_Pixel8, 16-bit PF_Pixel16, 32-bit float PF_PixelFloat)
// to/from straight-alpha aliris::FloatImage.
//
// Host invariants handled here:
//  * AE worlds are PREMULTIPLIED alpha; aliris::FloatImage is STRAIGHT alpha.
//    Reading unpremultiplies (guarded by alpha > 1e-6); writing re-premultiplies.
//    Alpha == 0 stays {0,0,0,0} in both directions (never NaN/Inf).
//  * rowbytes may be negative (bottom-up) or padded; origin_x/origin_y may be non-zero (SmartFX).
//  * 32-bit float worlds preserve HDR (>1.0) bokeh energy; only non-finite values are sanitized.
//  * Output writes honor the requested ROI rect (SmartFX output_request.rect / legacy extent_hint).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "core/iris_types.h"

// ============================================================================
// SDK-independent pixel math (also compiled into offline unit tests so the
// exact shipping conversion code is covered without requiring the AE SDK).
// ============================================================================
namespace aliris_ae {

constexpr float kMinPremulAlpha = 1.0e-6f;
// AE full-scale channel constants (AE_Effect.h: PF_MAX_CHAN8 / PF_MAX_CHAN16).
// NOTE: AE 16-bpc full scale is 32768 (0x8000), NOT 65535.
constexpr float kMaxChan8 = 255.0f;
constexpr float kMaxChan16 = 32768.0f;
constexpr float kMaxChan32 = 1.0f;

inline int64_t pixelOffset(int64_t x, int64_t y, int64_t rowbytes, int64_t pixelBytes) {
    return y * rowbytes + x * pixelBytes;
}

inline int normalizeBitDepth(int bitDepth) {
    if (bitDepth == 16 || bitDepth == 32) {
        return bitDepth;
    }
    return 8;
}

inline size_t bytesPerPixel(int bitDepth) {
    switch (normalizeBitDepth(bitDepth)) {
        case 16: return 8u;   // PF_Pixel16  = 4 x uint16
        case 32: return 16u;  // PF_PixelFloat = 4 x float
        default: return 4u;   // PF_Pixel8   = 4 x uint8
    }
}

inline float finiteOrZero(float v) {
    return std::isfinite(v) ? v : 0.0f;
}

// Unpremultiply helper shared by all bit depths (straight-alpha output, NaN-safe).
inline aliris::PixelF unpremultiply(float r, float g, float b, float a) {
    r = finiteOrZero(r);
    g = finiteOrZero(g);
    b = finiteOrZero(b);
    a = finiteOrZero(a);
    if (!(a > kMinPremulAlpha)) {
        return aliris::PixelF{0.0f, 0.0f, 0.0f, 0.0f};
    }
    const float invA = 1.0f / a;
    return aliris::PixelF{finiteOrZero(r * invA), finiteOrZero(g * invA), finiteOrZero(b * invA), a};
}

// Layout-identical stand-ins for PF_Pixel8 / PF_Pixel16 / PF_PixelFloat.
struct PackedRGBA8 {
    uint8_t alpha, red, green, blue;
};
struct PackedRGBA16 {
    uint16_t alpha, red, green, blue;
};
struct PackedRGBA32F {
    float alpha, red, green, blue;
};

template <typename PackedT>
struct PackedTraits;

template <>
struct PackedTraits<PackedRGBA8> {
    static constexpr float kMax = kMaxChan8;

    static aliris::PixelF unpack(const PackedRGBA8& p) {
        constexpr float inv = 1.0f / kMax;
        return unpremultiply(static_cast<float>(p.red) * inv,
                             static_cast<float>(p.green) * inv,
                             static_cast<float>(p.blue) * inv,
                             static_cast<float>(p.alpha) * inv);
    }

    static PackedRGBA8 pack(const aliris::PixelF& c) {
        const float a = std::clamp(finiteOrZero(c.a), 0.0f, 1.0f);
        if (!(a > kMinPremulAlpha)) {
            return PackedRGBA8{0, 0, 0, 0};
        }
        const float r = std::max(0.0f, finiteOrZero(c.r)) * a;
        const float g = std::max(0.0f, finiteOrZero(c.g)) * a;
        const float b = std::max(0.0f, finiteOrZero(c.b)) * a;
        auto to8 = [](float v) -> uint8_t {
            return static_cast<uint8_t>(std::clamp<long>(std::lround(std::min(v, 1.0f) * kMax), 0L, 255L));
        };
        return PackedRGBA8{to8(a), to8(r), to8(g), to8(b)};
    }
};

template <>
struct PackedTraits<PackedRGBA16> {
    static constexpr float kMax = kMaxChan16;

    static aliris::PixelF unpack(const PackedRGBA16& p) {
        constexpr float inv = 1.0f / kMax;
        return unpremultiply(static_cast<float>(p.red) * inv,
                             static_cast<float>(p.green) * inv,
                             static_cast<float>(p.blue) * inv,
                             static_cast<float>(p.alpha) * inv);
    }

    static PackedRGBA16 pack(const aliris::PixelF& c) {
        const float a = std::clamp(finiteOrZero(c.a), 0.0f, 1.0f);
        if (!(a > kMinPremulAlpha)) {
            return PackedRGBA16{0, 0, 0, 0};
        }
        const float r = std::max(0.0f, finiteOrZero(c.r)) * a;
        const float g = std::max(0.0f, finiteOrZero(c.g)) * a;
        const float b = std::max(0.0f, finiteOrZero(c.b)) * a;
        auto to16 = [](float v) -> uint16_t {
            return static_cast<uint16_t>(std::clamp<long>(std::lround(std::min(v, 1.0f) * kMax), 0L, 32768L));
        };
        return PackedRGBA16{to16(a), to16(r), to16(g), to16(b)};
    }
};

template <>
struct PackedTraits<PackedRGBA32F> {
    static constexpr float kMax = kMaxChan32;

    static aliris::PixelF unpack(const PackedRGBA32F& p) {
        return unpremultiply(p.red, p.green, p.blue, p.alpha);
    }

    // Preserves HDR (>1.0) values for physically plausible bokeh highlights & bloom.
    static PackedRGBA32F pack(const aliris::PixelF& c) {
        const float a = std::clamp(finiteOrZero(c.a), 0.0f, 1.0f);
        if (!(a > kMinPremulAlpha)) {
            return PackedRGBA32F{0.0f, 0.0f, 0.0f, 0.0f};
        }
        const float r = std::max(0.0f, finiteOrZero(c.r)) * a;
        const float g = std::max(0.0f, finiteOrZero(c.g)) * a;
        const float b = std::max(0.0f, finiteOrZero(c.b)) * a;
        return PackedRGBA32F{a, r, g, b};
    }
};

}  // namespace aliris_ae

#ifdef ALIRIS_WITH_AE_SDK

// macOS: Carbon-era typedefs (Fixed / Boolean / Handle) referenced by the frozen AE SDK headers.
#if defined(__APPLE__)
#include <CoreServices/CoreServices.h>
#endif

#include <AE_Effect.h>
// AE_EffectCBSuites.h (CS6-era C header) uses the `register` keyword, which C++17 rejects.
// Suppress it only while parsing that SDK header, then restore the keyword.
#pragma push_macro("register")
#define register
#include <AE_EffectCBSuites.h>
#pragma pop_macro("register")
#include <AE_EffectPixelFormat.h>

namespace aliris_ae {

static_assert(sizeof(PF_Pixel8) == sizeof(PackedRGBA8), "PF_Pixel8 must be 4 bytes");
static_assert(sizeof(PF_Pixel16) == sizeof(PackedRGBA16), "PF_Pixel16 must be 8 bytes");
static_assert(sizeof(PF_PixelFloat) == sizeof(PackedRGBA32F), "PF_PixelFloat must be 16 bytes");


inline bool isRectEmpty(const PF_LRect& r) {
    return r.right <= r.left || r.bottom <= r.top;
}

inline A_long rectWidth(const PF_LRect& r) {
    return isRectEmpty(r) ? 0 : (r.right - r.left);
}

inline A_long rectHeight(const PF_LRect& r) {
    return isRectEmpty(r) ? 0 : (r.bottom - r.top);
}

inline PF_LRect intersectRects(const PF_LRect& a, const PF_LRect& b) {
    PF_LRect out{std::max(a.left, b.left), std::max(a.top, b.top),
                 std::min(a.right, b.right), std::min(a.bottom, b.bottom)};
    if (isRectEmpty(out)) {
        return PF_LRect{0, 0, 0, 0};
    }
    return out;
}

inline PF_LRect unionRects(const PF_LRect& a, const PF_LRect& b) {
    if (isRectEmpty(a)) return b;
    if (isRectEmpty(b)) return a;
    return PF_LRect{std::min(a.left, b.left), std::min(a.top, b.top),
                    std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}

inline bool containsRect(const PF_LRect& outer, const PF_LRect& inner) {
    return inner.left >= outer.left && inner.top >= outer.top &&
           inner.right <= outer.right && inner.bottom <= outer.bottom;
}

inline bool rectsEqual(const PF_LRect& a, const PF_LRect& b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

// Expands a non-empty rect by padX/padY, clamped to [-limit, limit] to prevent overflow.
inline PF_LRect expandRect(const PF_LRect& r, A_long padX, A_long padY, A_long limit = 30000) {
    if (isRectEmpty(r)) {
        return r;
    }
    PF_LRect out{
        std::max<A_long>(-limit, r.left - padX),
        std::max<A_long>(-limit, r.top - padY),
        std::min<A_long>(limit, r.right + padX),
        std::min<A_long>(limit, r.bottom + padY),
    };
    if (isRectEmpty(out)) {
        return PF_LRect{0, 0, 0, 0};
    }
    return out;
}

// World-space bounding box covered by an AE world's allocated buffer.
inline PF_LRect worldBounds(const PF_EffectWorld& w) {
    const A_long wClamped = std::max<A_long>(0, w.width);
    const A_long hClamped = std::max<A_long>(0, w.height);
    return PF_LRect{w.origin_x, w.origin_y, w.origin_x + wClamped, w.origin_y + hClamped};
}

inline bool isWorldValid(const PF_EffectWorld* world, int bitDepth) {
    if (!world || !world->data || world->width <= 0 || world->height <= 0) {
        return false;
    }
    if (world->width > 65535 || world->height > 65535) {
        return false;
    }
    const int64_t minRowBytes =
        static_cast<int64_t>(world->width) * static_cast<int64_t>(bytesPerPixel(bitDepth));
    const int64_t actualRowBytes = std::llabs(static_cast<int64_t>(world->rowbytes));
    return actualRowBytes >= minRowBytes;
}

// Authoritative query of a world's real pixel format via PF_WorldSuite2::PF_GetPixelFormat.
// Returns true only when the host actually told us the format (never guesses).
inline bool tryDetectWorldBitDepth(const PF_InData* in_data, const PF_EffectWorld* world,
                                   int& outBitDepth) {
    if (!world || !in_data || !in_data->pica_basicP || !in_data->pica_basicP->AcquireSuite ||
        !in_data->pica_basicP->ReleaseSuite) {
        return false;
    }
    const void* suitePtr = nullptr;
    if (in_data->pica_basicP->AcquireSuite(kPFWorldSuite, kPFWorldSuiteVersion2, &suitePtr) != 0 ||
        !suitePtr) {
        return false;
    }
    const auto* worldSuite = static_cast<const PF_WorldSuite2*>(suitePtr);
    PF_PixelFormat fmt = PF_PixelFormat_INVALID;
    const PF_Err err = worldSuite->PF_GetPixelFormat
                           ? worldSuite->PF_GetPixelFormat(world, &fmt)
                           : PF_Err_BAD_CALLBACK_PARAM;
    const auto releaseErr = in_data->pica_basicP->ReleaseSuite(kPFWorldSuite, kPFWorldSuiteVersion2);
    if (err) throw err;
    if (releaseErr) throw static_cast<PF_Err>(releaseErr);
    if (fmt == PF_PixelFormat_ARGB128) { outBitDepth = 32; return true; }
    if (fmt == PF_PixelFormat_ARGB64)  { outBitDepth = 16; return true; }
    if (fmt == PF_PixelFormat_ARGB32)  { outBitDepth = 8;  return true; }
    return false;
}

// Best-effort bit depth for a world. Prefers PF_GetPixelFormat (the only way to distinguish
// 32-bpc float in legacy PF_Cmd_RENDER); falls back to `hint` if valid, then PF_WORLD_IS_DEEP.
inline int detectWorldBitDepth(const PF_InData* in_data, const PF_EffectWorld* world,
                               int hint = 0) {
    int depth = 0;
    if (tryDetectWorldBitDepth(in_data, world, depth)) {
        return depth;
    }
    if (hint == 8 || hint == 16 || hint == 32) {
        return hint;
    }
    if (!world) {
        return 8;
    }
    return PF_WORLD_IS_DEEP(world) ? 16 : 8;
}

// Address a pixel by WORLD coordinates (wx, wy), honoring origin_x/origin_y and signed rowbytes.
template <typename PixelT>
inline const PixelT* worldPixelPtr(const PF_EffectWorld& w, A_long wx, A_long wy) {
    const auto* base = reinterpret_cast<const unsigned char*>(w.data);
    const int64_t offset = pixelOffset(static_cast<int64_t>(wx) - w.origin_x,
                                       static_cast<int64_t>(wy) - w.origin_y,
                                       w.rowbytes, sizeof(PixelT));
    return reinterpret_cast<const PixelT*>(base + offset);
}

template <typename PixelT>
inline PixelT* worldPixelPtr(PF_EffectWorld& w, A_long wx, A_long wy) {
    auto* base = reinterpret_cast<unsigned char*>(w.data);
    const int64_t offset = pixelOffset(static_cast<int64_t>(wx) - w.origin_x,
                                       static_cast<int64_t>(wy) - w.origin_y,
                                       w.rowbytes, sizeof(PixelT));
    return reinterpret_cast<PixelT*>(base + offset);
}

template <typename PixelT>
struct PixelTraits;

template <>
struct PixelTraits<PF_Pixel8> {
    static constexpr float kMax = kMaxChan8;

    static aliris::PixelF unpack(const PF_Pixel8& p) {
        return PackedTraits<PackedRGBA8>::unpack(
            PackedRGBA8{p.alpha, p.red, p.green, p.blue});
    }

    static PF_Pixel8 pack(const aliris::PixelF& c) {
        const PackedRGBA8 q = PackedTraits<PackedRGBA8>::pack(c);
        return PF_Pixel8{q.alpha, q.red, q.green, q.blue};
    }
};

template <>
struct PixelTraits<PF_Pixel16> {
    static constexpr float kMax = kMaxChan16;

    static aliris::PixelF unpack(const PF_Pixel16& p) {
        return PackedTraits<PackedRGBA16>::unpack(
            PackedRGBA16{p.alpha, p.red, p.green, p.blue});
    }

    static PF_Pixel16 pack(const aliris::PixelF& c) {
        const PackedRGBA16 q = PackedTraits<PackedRGBA16>::pack(c);
        return PF_Pixel16{q.alpha, q.red, q.green, q.blue};
    }
};

template <>
struct PixelTraits<PF_PixelFloat> {
    static constexpr float kMax = kMaxChan32;

    static aliris::PixelF unpack(const PF_PixelFloat& p) {
        return PackedTraits<PackedRGBA32F>::unpack(
            PackedRGBA32F{static_cast<float>(p.alpha), static_cast<float>(p.red),
                          static_cast<float>(p.green), static_cast<float>(p.blue)});
    }

    // Preserves HDR (>1.0) values for physically plausible bokeh highlights & bloom.
    static PF_PixelFloat pack(const aliris::PixelF& c) {
        const PackedRGBA32F q = PackedTraits<PackedRGBA32F>::pack(c);
        return PF_PixelFloat{q.alpha, q.red, q.green, q.blue};
    }
};

// Read an entire AE world into a straight-alpha FloatImage (pixel (0,0) == world (origin_x, origin_y)).
template <typename PixelT>
inline aliris::FloatImage worldToFloatImage(const PF_EffectWorld& world) {
    const int w = static_cast<int>(world.width);
    const int h = static_cast<int>(world.height);
    aliris::FloatImage img(w, h);
    for (int y = 0; y < h; ++y) {
        const A_long wy = world.origin_y + y;
        aliris::PixelF* dstRow = img.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = 0; x < w; ++x) {
            PixelT raw{};
            std::memcpy(&raw, worldPixelPtr<PixelT>(world, world.origin_x + x, wy), sizeof(PixelT));
            dstRow[x] = PixelTraits<PixelT>::unpack(raw);
        }
    }
    return img;
}

// Read an AE world into a FloatImage aligned to `targetRect` (world coordinates).
// Pixels outside the source world are transparent black {0,0,0,0}.
template <typename PixelT>
inline aliris::FloatImage worldToAlignedFloatImage(const PF_EffectWorld& world,
                                                   const PF_LRect& targetRect) {
    if (isRectEmpty(targetRect)) {
        return aliris::FloatImage{};
    }
    if (rectsEqual(worldBounds(world), targetRect)) {
        return worldToFloatImage<PixelT>(world);
    }
    const int w = static_cast<int>(rectWidth(targetRect));
    const int h = static_cast<int>(rectHeight(targetRect));
    aliris::FloatImage img(w, h, aliris::PixelF{0.0f, 0.0f, 0.0f, 0.0f});
    const PF_LRect overlap = intersectRects(worldBounds(world), targetRect);
    for (A_long wy = overlap.top; wy < overlap.bottom; ++wy) {
        const int dy = static_cast<int>(wy - targetRect.top);
        aliris::PixelF* dstRow = img.pixels.data() + static_cast<size_t>(dy) * static_cast<size_t>(w);
        for (A_long wx = overlap.left; wx < overlap.right; ++wx) {
            PixelT raw{};
            std::memcpy(&raw, worldPixelPtr<PixelT>(world, wx, wy), sizeof(PixelT));
            dstRow[wx - targetRect.left] = PixelTraits<PixelT>::unpack(raw);
        }
    }
    return img;
}

// Write only the requested output ROI into dstWorld.
// (frameOriginX, frameOriginY) is the world coordinate of image pixel (0, 0).
template <typename PixelT>
inline void floatImageToWorld(const aliris::FloatImage& image, A_long frameOriginX,
                              A_long frameOriginY, PF_EffectWorld& dstWorld,
                              const PF_LRect& requestedRect) {
    if (image.empty() || image.width <= 0 || image.height <= 0) {
        return;
    }
    const PF_LRect dstBounds = worldBounds(dstWorld);
    const PF_LRect imgBounds{frameOriginX, frameOriginY, frameOriginX + image.width,
                             frameOriginY + image.height};
    const PF_LRect writeRect = isRectEmpty(requestedRect) ? dstBounds
                                                          : intersectRects(dstBounds, requestedRect);
    // A larger or translated output may include areas outside the source.
    // Clear those pixels without touching the rest of the host's buffer.
    const PF_LRect overlap = intersectRects(writeRect, imgBounds);
    for (A_long wy = writeRect.top; wy < writeRect.bottom; ++wy) {
        if (!rectsEqual(overlap, writeRect)) {
            std::memset(static_cast<void*>(worldPixelPtr<PixelT>(dstWorld, writeRect.left, wy)),
                        0, static_cast<size_t>(rectWidth(writeRect)) * sizeof(PixelT));
        }
        if (wy < overlap.top || wy >= overlap.bottom) continue;
        const auto* srcRow = image.pixels.data() + static_cast<size_t>(wy - frameOriginY) * image.width;
        for (A_long wx = overlap.left; wx < overlap.right; ++wx) {
            const PixelT packed = PixelTraits<PixelT>::pack(srcRow[wx - frameOriginX]);
            std::memcpy(worldPixelPtr<PixelT>(dstWorld, wx, wy), &packed, sizeof(PixelT));
        }
    }
}

// Safe passthrough copy (respects origins, signed rowbytes, and ROI).
template <typename PixelT>
inline void copyWorldRegion(const PF_EffectWorld& src, PF_EffectWorld& dst,
                            const PF_LRect& requestedRect) {
    PF_LRect rect = intersectRects(worldBounds(src), worldBounds(dst));
    if (!isRectEmpty(requestedRect)) {
        rect = intersectRects(rect, requestedRect);
    }
    for (A_long wy = rect.top; wy < rect.bottom; ++wy) {
        for (A_long wx = rect.left; wx < rect.right; ++wx) {
            PixelT px{};
            std::memcpy(&px, worldPixelPtr<PixelT>(src, wx, wy), sizeof(PixelT));
            std::memcpy(worldPixelPtr<PixelT>(dst, wx, wy), &px, sizeof(PixelT));
        }
    }
}

// ---- Runtime bit-depth dispatchers ----

inline aliris::FloatImage readWorldAsFloatImage(const PF_EffectWorld& world, int bitDepth) {
    switch (normalizeBitDepth(bitDepth)) {
        case 16: return worldToFloatImage<PF_Pixel16>(world);
        case 32: return worldToFloatImage<PF_PixelFloat>(world);
        default: return worldToFloatImage<PF_Pixel8>(world);
    }
}

inline aliris::FloatImage readWorldAlignedToRect(const PF_EffectWorld& world, int bitDepth,
                                                 const PF_LRect& targetRect) {
    switch (normalizeBitDepth(bitDepth)) {
        case 16: return worldToAlignedFloatImage<PF_Pixel16>(world, targetRect);
        case 32: return worldToAlignedFloatImage<PF_PixelFloat>(world, targetRect);
        default: return worldToAlignedFloatImage<PF_Pixel8>(world, targetRect);
    }
}

inline void writeFloatImageToWorld(const aliris::FloatImage& image, A_long frameOriginX,
                                   A_long frameOriginY, PF_EffectWorld& dstWorld,
                                   int bitDepth, const PF_LRect& requestedRect) {
    switch (normalizeBitDepth(bitDepth)) {
        case 16:
            floatImageToWorld<PF_Pixel16>(image, frameOriginX, frameOriginY, dstWorld, requestedRect);
            break;
        case 32:
            floatImageToWorld<PF_PixelFloat>(image, frameOriginX, frameOriginY, dstWorld, requestedRect);
            break;
        default:
            floatImageToWorld<PF_Pixel8>(image, frameOriginX, frameOriginY, dstWorld, requestedRect);
            break;
    }
}

inline void copyWorld(const PF_EffectWorld& src, PF_EffectWorld& dst, int bitDepth,
                      const PF_LRect& requestedRect) {
    switch (normalizeBitDepth(bitDepth)) {
        case 16: copyWorldRegion<PF_Pixel16>(src, dst, requestedRect); break;
        case 32: copyWorldRegion<PF_PixelFloat>(src, dst, requestedRect); break;
        default: copyWorldRegion<PF_Pixel8>(src, dst, requestedRect); break;
    }
}

}  // namespace aliris_ae

#endif  // ALIRIS_WITH_AE_SDK
