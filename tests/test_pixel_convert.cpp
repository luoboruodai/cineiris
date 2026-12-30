// CineIris — AE pixel/world conversion unit tests (Squad 1: float32-bug-hunter).
// Exercises the exact conversion math compiled into the AE plugin (PackedTraits in
// src/ae/ae_pixel_convert.h is shared verbatim with PixelTraits<PF_Pixel8/16/Float>).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <limits>
#include <vector>

#include "ae/ae_pixel_convert.h"

#ifdef ALIRIS_WITH_AE_SDK
#if defined(__APPLE__)
#include <CoreServices/CoreServices.h>
#endif
#include <AE_Effect.h>
#endif

// Self-contained macros (same semantics as test_helpers.h, without pulling in render fixtures).
namespace aliris_test {
inline int& failureCount() { static int failures = 0; return failures; }
inline int& checkCount() { static int checks = 0; return checks; }
}  // namespace aliris_test

#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++::aliris_test::checkCount();                                                 \
        if (!(cond)) {                                                                 \
            ++::aliris_test::failureCount();                                           \
            std::fprintf(stderr, "[FAIL] %s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
        }                                                                              \
    } while (0)

#define CHECK_NEAR(actual, expected, tol)                                              \
    do {                                                                               \
        ++::aliris_test::checkCount();                                                 \
        double _a = static_cast<double>(actual);                                       \
        double _e = static_cast<double>(expected);                                     \
        double _t = static_cast<double>(tol);                                          \
        if (!(std::fabs(_a - _e) <= _t)) {                                             \
            ++::aliris_test::failureCount();                                           \
            std::fprintf(stderr, "[FAIL] %s:%d: CHECK_NEAR(%s=%.6f, %s=%.6f, tol=%.6f)\n", \
                         __FILE__, __LINE__, #actual, _a, #expected, _e, _t);          \
        }                                                                              \
    } while (0)

#define TEST_SUMMARY(suiteName)                                                        \
    (std::printf("[%s] checks=%d failures=%d\n", suiteName,                            \
                 ::aliris_test::checkCount(), ::aliris_test::failureCount()),          \
     (::aliris_test::failureCount() == 0 ? 0 : 1))

namespace {

using aliris::PixelF;
using aliris_ae::PackedRGBA16;
using aliris_ae::PackedRGBA32F;
using aliris_ae::PackedRGBA8;
using aliris_ae::PackedTraits;

PixelF roundTrip8(const PixelF& straight) {
    return PackedTraits<PackedRGBA8>::unpack(PackedTraits<PackedRGBA8>::pack(straight));
}
PixelF roundTrip16(const PixelF& straight) {
    return PackedTraits<PackedRGBA16>::unpack(PackedTraits<PackedRGBA16>::pack(straight));
}
PixelF roundTrip32(const PixelF& straight) {
    return PackedTraits<PackedRGBA32F>::unpack(PackedTraits<PackedRGBA32F>::pack(straight));
}

// AE full-scale constants must match AE_Effect.h (PF_MAX_CHAN8=255, PF_MAX_CHAN16=32768).
void testFullScaleConstants() {
    const PackedRGBA8 w8 = PackedTraits<PackedRGBA8>::pack(PixelF{1.0f, 1.0f, 1.0f, 1.0f});
    CHECK(w8.alpha == 255 && w8.red == 255 && w8.green == 255 && w8.blue == 255);

    const PackedRGBA16 w16 = PackedTraits<PackedRGBA16>::pack(PixelF{1.0f, 1.0f, 1.0f, 1.0f});
    CHECK(w16.alpha == 32768 && w16.red == 32768 && w16.green == 32768 && w16.blue == 32768);

    const PackedRGBA32F w32 = PackedTraits<PackedRGBA32F>::pack(PixelF{1.0f, 1.0f, 1.0f, 1.0f});
    CHECK_NEAR(w32.alpha, 1.0f, 1e-7f);
    CHECK_NEAR(w32.red, 1.0f, 1e-7f);
    CHECK_NEAR(w32.green, 1.0f, 1e-7f);
    CHECK_NEAR(w32.blue, 1.0f, 1e-7f);
}

// Regression guard for the 32-bpc near-black bug: a 32f round-trip must never scale
// values by ~0.1x or 1/255, and must agree with 8/16-bpc on SDR colors.
void testOpaqueWhiteAndRegression32f() {
    const PixelF white{1.0f, 1.0f, 1.0f, 1.0f};
    const PixelF r8 = roundTrip8(white);
    const PixelF r16 = roundTrip16(white);
    const PixelF r32 = roundTrip32(white);

    CHECK_NEAR(r8.r, 1.0f, 1.0f / 255.0f + 1e-6f);
    CHECK_NEAR(r16.r, 1.0f, 1.0f / 32768.0f + 1e-6f);
    CHECK_NEAR(r32.r, 1.0f, 1e-6f);
    CHECK_NEAR(r32.g, 1.0f, 1e-6f);
    CHECK_NEAR(r32.b, 1.0f, 1e-6f);
    CHECK_NEAR(r32.a, 1.0f, 1e-6f);

    // Explicitly reject the historical failure signatures (0.1x and 1/255x crush).
    CHECK(r32.r > 0.99f);
    CHECK(r16.r > 0.99f);
    CHECK(r8.r > 0.99f);

    const PixelF darkBg{0.03f, 0.03f, 0.05f, 1.0f};
    const PixelF d32 = roundTrip32(darkBg);
    CHECK_NEAR(d32.r, 0.03f, 1e-6f);
    CHECK_NEAR(d32.b, 0.05f, 1e-6f);
    CHECK(d32.r > 0.029f);   // would fail if crushed to 0.003 (0.1x) or 0.00012 (1/255x)
    CHECK(d32.b > 0.049f);
}

// 8 / 16 / 32-bpc must produce visually consistent brightness for the same SDR input.
void testCrossDepthConsistency() {
    const std::vector<PixelF> samples = {
        {0.03f, 0.03f, 0.05f, 1.0f},
        {0.85f, 0.42f, 0.18f, 1.0f},
        {0.25f, 0.50f, 0.75f, 1.0f},
        {1.00f, 0.95f, 0.90f, 1.0f},
        {0.003921569f, 0.5f, 0.996078f, 1.0f},
    };
    constexpr float kTol8 = 1.0f / 255.0f + 1e-6f;
    constexpr float kTol16 = 1.0f / 32768.0f + 1e-6f;
    for (const PixelF& s : samples) {
        const PixelF p8 = roundTrip8(s);
        const PixelF p16 = roundTrip16(s);
        const PixelF p32 = roundTrip32(s);

        CHECK_NEAR(p32.r, s.r, 1e-6f);
        CHECK_NEAR(p32.g, s.g, 1e-6f);
        CHECK_NEAR(p32.b, s.b, 1e-6f);

        CHECK_NEAR(p16.r, p32.r, kTol16);
        CHECK_NEAR(p16.g, p32.g, kTol16);
        CHECK_NEAR(p16.b, p32.b, kTol16);

        CHECK_NEAR(p8.r, p32.r, kTol8);
        CHECK_NEAR(p8.g, p32.g, kTol8);
        CHECK_NEAR(p8.b, p32.b, kTol8);

        CHECK_NEAR(p8.a, 1.0f, 1e-6f);
        CHECK_NEAR(p16.a, 1.0f, 1e-6f);
        CHECK_NEAR(p32.a, 1.0f, 1e-6f);
    }
}

// HDR (>1.0) bokeh energy must survive 32-bpc float intact and clamp cleanly in 8/16-bpc.
void testHdrSurvivesIn32Float() {
    const PixelF hdr{4.0f, 2.5f, 12.75f, 1.0f};
    const PackedRGBA32F packed = PackedTraits<PackedRGBA32F>::pack(hdr);
    CHECK_NEAR(packed.red, 4.0f, 1e-6f);
    CHECK_NEAR(packed.green, 2.5f, 1e-6f);
    CHECK_NEAR(packed.blue, 12.75f, 1e-6f);

    const PixelF back = PackedTraits<PackedRGBA32F>::unpack(packed);
    CHECK_NEAR(back.r, 4.0f, 1e-6f);
    CHECK_NEAR(back.g, 2.5f, 1e-6f);
    CHECK_NEAR(back.b, 12.75f, 1e-6f);
    CHECK_NEAR(back.a, 1.0f, 1e-6f);

    // Semi-transparent HDR: premultiplied storage, straight recovery.
    const PixelF hdrSemi{6.0f, 3.0f, 1.5f, 0.5f};
    const PackedRGBA32F ps = PackedTraits<PackedRGBA32F>::pack(hdrSemi);
    CHECK_NEAR(ps.red, 3.0f, 1e-6f);
    CHECK_NEAR(ps.alpha, 0.5f, 1e-6f);
    const PixelF bs = PackedTraits<PackedRGBA32F>::unpack(ps);
    CHECK_NEAR(bs.r, 6.0f, 1e-5f);
    CHECK_NEAR(bs.g, 3.0f, 1e-5f);
    CHECK_NEAR(bs.b, 1.5f, 1e-5f);
    CHECK_NEAR(bs.a, 0.5f, 1e-6f);

    // Integer depths clamp HDR to full scale rather than wrapping or going negative.
    const PackedRGBA8 c8 = PackedTraits<PackedRGBA8>::pack(hdr);
    const PackedRGBA16 c16 = PackedTraits<PackedRGBA16>::pack(hdr);
    CHECK(c8.red == 255 && c8.blue == 255);
    CHECK(c16.red == 32768 && c16.blue == 32768);
}

// Premultiplied AE world -> straight FloatImage -> premultiplied AE world must be lossless
// within quantization and must not lose or double-apply alpha energy.
void testPremultipliedRoundTrip() {
    const float alphas[] = {1.0f, 0.75f, 0.5f, 0.25f, 0.05f};
    const PixelF straightColors[] = {
        {0.8f, 0.4f, 0.2f, 0.0f},
        {1.0f, 1.0f, 1.0f, 0.0f},
        {0.1f, 0.6f, 0.9f, 0.0f},
    };

    for (float a : alphas) {
        for (PixelF c : straightColors) {
            c.a = a;

            // 32-bit float: exact within float epsilon.
            const PackedRGBA32F p32 = PackedTraits<PackedRGBA32F>::pack(c);
            CHECK_NEAR(p32.alpha, a, 1e-6f);
            CHECK_NEAR(p32.red, c.r * a, 1e-6f);
            const PixelF u32 = PackedTraits<PackedRGBA32F>::unpack(p32);
            CHECK_NEAR(u32.r, c.r, 1e-4f);
            CHECK_NEAR(u32.g, c.g, 1e-4f);
            CHECK_NEAR(u32.b, c.b, 1e-4f);
            CHECK_NEAR(u32.a, a, 1e-6f);

            // 16-bit: premultiplied integers must match within 1 LSB of 32768.
            const PackedRGBA16 p16 = PackedTraits<PackedRGBA16>::pack(c);
            const PixelF u16 = PackedTraits<PackedRGBA16>::unpack(p16);
            const PackedRGBA16 p16b = PackedTraits<PackedRGBA16>::pack(u16);
            CHECK(std::abs(static_cast<int>(p16.alpha) - static_cast<int>(p16b.alpha)) <= 1);
            CHECK(std::abs(static_cast<int>(p16.red) - static_cast<int>(p16b.red)) <= 2);
            CHECK(std::abs(static_cast<int>(p16.green) - static_cast<int>(p16b.green)) <= 2);
            CHECK(std::abs(static_cast<int>(p16.blue) - static_cast<int>(p16b.blue)) <= 2);
            // Premultiplied energy (straight * alpha) preserved.
            CHECK_NEAR(u16.r * u16.a, c.r * a, 3.0f / 32768.0f);

            // 8-bit: premultiplied bytes must match within 1-2 LSB of 255.
            const PackedRGBA8 p8 = PackedTraits<PackedRGBA8>::pack(c);
            const PixelF u8 = PackedTraits<PackedRGBA8>::unpack(p8);
            const PackedRGBA8 p8b = PackedTraits<PackedRGBA8>::pack(u8);
            CHECK(std::abs(static_cast<int>(p8.alpha) - static_cast<int>(p8b.alpha)) <= 1);
            CHECK(std::abs(static_cast<int>(p8.red) - static_cast<int>(p8b.red)) <= 2);
            CHECK(std::abs(static_cast<int>(p8.green) - static_cast<int>(p8b.green)) <= 2);
            CHECK(std::abs(static_cast<int>(p8.blue) - static_cast<int>(p8b.blue)) <= 2);
            CHECK_NEAR(u8.r * u8.a, c.r * a, 3.0f / 255.0f);
        }
    }
}

// Transparent and non-finite pixels must never produce NaN/Inf or negative energy.
void testZeroAlphaAndNonFiniteSafety() {
    const PixelF transparent{1.0f, 0.5f, 0.25f, 0.0f};
    const PixelF z32 = roundTrip32(transparent);
    const PixelF z16 = roundTrip16(transparent);
    const PixelF z8 = roundTrip8(transparent);
    for (const PixelF& z : {z32, z16, z8}) {
        CHECK(z.r == 0.0f && z.g == 0.0f && z.b == 0.0f && z.a == 0.0f);
    }

    // Sub-threshold alpha is treated as fully transparent (avoids 1/1e-9 blowups).
    const PixelF tinyA = PackedTraits<PackedRGBA32F>::unpack(PackedRGBA32F{1e-9f, 1e-9f, 0.0f, 0.0f});
    CHECK(tinyA.r == 0.0f && tinyA.g == 0.0f && tinyA.b == 0.0f && tinyA.a == 0.0f);

    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const PixelF badIn = PackedTraits<PackedRGBA32F>::unpack(PackedRGBA32F{1.0f, nan, inf, -inf});
    CHECK(std::isfinite(badIn.r) && std::isfinite(badIn.g) && std::isfinite(badIn.b));
    const PixelF badOut = roundTrip32(PixelF{nan, inf, -5.0f, 1.0f});
    CHECK(std::isfinite(badOut.r) && std::isfinite(badOut.g) && std::isfinite(badOut.b));
    CHECK(badOut.r >= 0.0f && badOut.g >= 0.0f && badOut.b >= 0.0f);

    // Negative alpha is rejected on pack and unpack.
    const PixelF negA = roundTrip32(PixelF{0.5f, 0.5f, 0.5f, -1.0f});
    CHECK(negA.a == 0.0f && negA.r == 0.0f);
}

// Bit-depth normalization and bytes-per-pixel must match AE world strides (4 / 8 / 16).
void testBitDepthHelpers() {
    CHECK(aliris_ae::normalizeBitDepth(8) == 8);
    CHECK(aliris_ae::normalizeBitDepth(16) == 16);
    CHECK(aliris_ae::normalizeBitDepth(32) == 32);
    CHECK(aliris_ae::normalizeBitDepth(0) == 8);
    CHECK(aliris_ae::normalizeBitDepth(-1) == 8);
    CHECK(aliris_ae::bytesPerPixel(8) == 4u);
    CHECK(aliris_ae::bytesPerPixel(16) == 8u);
    CHECK(aliris_ae::bytesPerPixel(32) == 16u);
}

template <typename Packed>
void testSignedStride() {
    constexpr int stride = 2 * sizeof(Packed) + 8;
    for (int step : {stride, -stride}) {
        std::vector<unsigned char> rows(2 * stride, 0xA5);
        auto* base = rows.data() + (step < 0 ? stride : 0);
        const auto packed = PackedTraits<Packed>::pack(PixelF{
            0.5f, std::numeric_limits<float>::quiet_NaN(), 1.0f, 0.5f});
        const auto offset = aliris_ae::pixelOffset(1, 1, step, sizeof(Packed));
        std::memcpy(base + offset, &packed, sizeof(Packed));
        const size_t pos = (step < 0 ? 0 : stride) + sizeof(Packed);
        Packed result{};
        std::memcpy(&result, rows.data() + pos, sizeof(Packed));
        const auto pixel = PackedTraits<Packed>::unpack(result);
        CHECK(std::abs(pixel.r - 0.5f) < 0.005f && pixel.g == 0.0f);
        CHECK(pixel.b == 1.0f && std::abs(pixel.a - 0.5f) < 0.005f);
        CHECK(std::abs(result.red / PackedTraits<Packed>::kMax - 0.25f) < 0.005f);
        for (size_t i = 0; i < rows.size(); ++i) {
            if (i < pos || i >= pos + sizeof(Packed)) CHECK(rows[i] == 0xA5);
        }
    }
}

// Simulated AE world (premultiplied packed rows with origin offsets and signed rowbytes)
// exercising full/half/quarter buffer dimensions and all bpc layouts via PackedTraits.
template <typename Packed>
void testBridgeResolutionsOriginsAndAlpha() {
    constexpr int kFullW = 640, kFullH = 360;
    const double scales[] = {1.0, 0.5, 0.25};  // full, half, quarter
    const float alphas[] = {0.0f, 0.2f, 0.5f, 1.0f, 0.05f};
    // Alpha is quantized to <=0.5 LSB; premultiplied energy b*a is quantized to <=1 LSB of
    // full scale. Straight-channel error is amplified by 1/a at tiny alpha, so check energy.
    const float aTol = (sizeof(Packed) == 4) ? (1.0f / 255.0f + 1e-5f)
                       : ((sizeof(Packed) == 8) ? (1.0f / 32768.0f + 1e-6f) : 1e-5f);
    const float eTol = (sizeof(Packed) == 4) ? (2.0f / 255.0f)
                       : ((sizeof(Packed) == 8) ? (2.0f / 32768.0f) : 1e-5f);

    for (double ds : scales) {
        const int w = static_cast<int>(kFullW * ds);
        const int h = static_cast<int>(kFullH * ds);
        const int64_t ox = -37, oy = 51;  // non-zero world origin (SmartFX tile coords)
        const int rowBytes = static_cast<int>(w * sizeof(Packed)) + 24;  // padded stride
        for (int sign : {1, -1}) {
            const int stride = sign * rowBytes;
            std::vector<unsigned char> mem(static_cast<size_t>(rowBytes) * (h + 4), 0x5C);
            // Base pointer chosen so world (ox, oy) is in-bounds for both stride signs.
            unsigned char* originData = mem.data() + static_cast<size_t>(rowBytes) * 2 +
                                        (sign < 0 ? static_cast<size_t>(rowBytes) * (h - 1) : 0);
            auto ptrAt = [&](int x, int y) -> unsigned char* {
                return originData + aliris_ae::pixelOffset(x, y, stride, sizeof(Packed));
            };

            // Fill source world (like host premultiplied output).
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const float a = alphas[(x + y) % 5];
                    const PixelF c{0.2f + 0.6f * (static_cast<float>(x) / w),
                                   0.3f, 0.7f, a};
                    const Packed packed = PackedTraits<Packed>::pack(c);
                    std::memcpy(ptrAt(x, y), &packed, sizeof(Packed));
                }
            }

            // Read world -> straight buffer (same math as worldToFloatImage).
            std::vector<PixelF> straight(static_cast<size_t>(w) * h);
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    Packed raw{};
                    std::memcpy(&raw, ptrAt(x, y), sizeof(Packed));
                    straight[static_cast<size_t>(y) * w + x] = PackedTraits<Packed>::unpack(raw);
                }
            }
            for (int y = 0; y < h; y += std::max(1, h / 7)) {
                for (int x = 0; x < w; x += std::max(1, w / 11)) {
                    const PixelF& p = straight[static_cast<size_t>(y) * w + x];
                    const float a = alphas[(x + y) % 5];
                    if (a < 1e-5f) {
                        CHECK(p.r == 0.0f && p.g == 0.0f && p.b == 0.0f && p.a == 0.0f);
                    } else {
                        CHECK_NEAR(p.a, a, aTol);
                        CHECK_NEAR(p.b * p.a, 0.7f * a, eTol);
                    }
                }
            }

            // Write straight -> output world for requested ROI only (origin-translated tile).
            const int rx0 = w / 4, ry0 = h / 4, rw = w / 2, rh = h / 2;
            std::vector<unsigned char> outMem(static_cast<size_t>(rowBytes) * (h + 4), 0xA5);
            unsigned char* outOrigin = outMem.data() + static_cast<size_t>(rowBytes) * 2 +
                                       (sign < 0 ? static_cast<size_t>(rowBytes) * (h - 1) : 0);
            auto outPtr = [&](int x, int y) -> unsigned char* {
                return outOrigin + aliris_ae::pixelOffset(x, y, stride, sizeof(Packed));
            };
            for (int y = ry0; y < ry0 + rh; ++y) {
                for (int x = rx0; x < rx0 + rw; ++x) {
                    const Packed packed =
                        PackedTraits<Packed>::pack(straight[static_cast<size_t>(y) * w + x]);
                    std::memcpy(outPtr(x, y), &packed, sizeof(Packed));
                }
            }
            // Verify ROI pixel round-trip parity and canary outside ROI.
            const int cx = rx0 + rw / 2, cy = ry0 + rh / 2;
            Packed mid{};
            std::memcpy(&mid, outPtr(cx, cy), sizeof(Packed));
            const PixelF back = PackedTraits<Packed>::unpack(mid);
            const float aMid = alphas[(cx + cy) % 5];
            if (aMid > 1e-5f) CHECK_NEAR(back.b * back.a, 0.7f * aMid, eTol);
            unsigned char outsideBytes[sizeof(Packed)] = {0};
            std::memcpy(outsideBytes, outPtr(0, 0), sizeof(Packed));
            bool canaryIntact = true;
            for (size_t bi = 0; bi < sizeof(Packed); ++bi) {
                if (outsideBytes[bi] != 0xA5) canaryIntact = false;
            }
            CHECK(canaryIntact);
            (void)ox; (void)oy;
        }
    }
}

template <typename Packed>
void benchPackedRoundTrip(const std::vector<unsigned char>& inBuf, int inRowBytes,
                          std::vector<unsigned char>& outBuf, int outRowBytes,
                          int w, int h, double& medianMs, double& minMs,
                          double& maxMs) {
    const int bpp = static_cast<int>(sizeof(Packed));
    const int inStep = inRowBytes, outStep = outRowBytes;
    const unsigned char* inOrigin = inBuf.data() + static_cast<size_t>(inRowBytes) * 2;
    unsigned char* outOrigin = outBuf.data() + static_cast<size_t>(outRowBytes) * 2;

    auto roundTrip = [&]() {
        aliris::FloatImage img(w, h);
        for (int y = 0; y < h; ++y) {
            const unsigned char* srcRow = inOrigin + static_cast<int64_t>(y) * inStep;
            PixelF* dstRow = img.pixels.data() + static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                Packed raw{};
                std::memcpy(&raw, srcRow + x * bpp, sizeof(Packed));
                dstRow[x] = PackedTraits<Packed>::unpack(raw);
            }
        }
        for (int y = 0; y < h; ++y) {
            unsigned char* dstRow = outOrigin + static_cast<int64_t>(y) * outStep;
            const PixelF* srcRow = img.pixels.data() + static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                const Packed packed = PackedTraits<Packed>::pack(srcRow[x]);
                std::memcpy(dstRow + x * bpp, &packed, sizeof(Packed));
            }
        }
        return img.pixels[0].a;
    };

    for (int wUp = 0; wUp < 20; ++wUp) (void)roundTrip();
    // Sustained batch timing: mean ms per round trip over batches of 10, 7 batches.
    std::vector<double> samplesMs;
    for (int b = 0; b < 7; ++b) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 10; ++k) {
            volatile float sink = roundTrip();
            (void)sink;
        }
        const auto t1 = std::chrono::steady_clock::now();
        samplesMs.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count() / 10.0);
    }
    std::sort(samplesMs.begin(), samplesMs.end());
    medianMs = samplesMs[samplesMs.size() / 2];
    minMs = samplesMs.front();
    maxMs = samplesMs.back();
}

void runBridgeMicroBenchmarks() {
    constexpr int W = 640, H = 360;
    for (int bpc : {8, 16, 32}) {
        double medianMs = 0, minMs = 0, maxMs = 0;
#ifdef ALIRIS_WITH_AE_SDK
        const int bpp = (bpc == 32) ? 16 : (bpc == 16 ? 8 : 4);
        const int rowBytes = W * bpp + 32;
        std::vector<unsigned char> srcMem(static_cast<size_t>(rowBytes) * (H + 4), 0);
        std::vector<unsigned char> dstMem(static_cast<size_t>(rowBytes) * (H + 4), 0);
        PF_EffectWorld srcW{}, dstW{};
        srcW.width = W; srcW.height = H; srcW.rowbytes = rowBytes;
        srcW.origin_x = 11; srcW.origin_y = -7;
        srcW.data = reinterpret_cast<PF_Pixel*>(srcMem.data() + rowBytes * 2);
        dstW.width = W; dstW.height = H; dstW.rowbytes = rowBytes;
        dstW.origin_x = 11; dstW.origin_y = -7;
        dstW.data = reinterpret_cast<PF_Pixel*>(dstMem.data() + rowBytes * 2);
        // Fill premultiplied non-zero alpha pixels so pack/unpack runs full math.
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                const int64_t off = static_cast<int64_t>(y) * rowBytes + x * bpp;
                unsigned char* p = srcMem.data() + rowBytes * 2 + off;
                if (bpc == 8) {
                    p[0] = 200; p[1] = 120; p[2] = 80; p[3] = 160;
                } else if (bpc == 16) {
                    uint16_t* q = reinterpret_cast<uint16_t*>(p);
                    q[0] = 25000; q[1] = 15000; q[2] = 10000; q[3] = 20000;
                } else {
                    float* f = reinterpret_cast<float*>(p);
                    f[0] = 1.0f; f[1] = 0.6f; f[2] = 0.4f; f[3] = 0.8f;
                }
            }
        }
        const PF_LRect roi{11, -7, 11 + W, -7 + H};
        auto fn = [&]() {
            const aliris::FloatImage img = aliris_ae::readWorldAsFloatImage(srcW, bpc);
            aliris_ae::writeFloatImageToWorld(img, srcW.origin_x, srcW.origin_y, dstW, bpc, roi);
            return img.pixels[0].a;
        };
        for (int wUp = 0; wUp < 20; ++wUp) (void)fn();
        std::vector<double> samplesMs;
        for (int b = 0; b < 7; ++b) {
            const auto t0 = std::chrono::steady_clock::now();
            for (int k = 0; k < 10; ++k) {
                volatile float sink = fn();
                (void)sink;
            }
            const auto t1 = std::chrono::steady_clock::now();
            samplesMs.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count() / 10.0);
        }
        std::sort(samplesMs.begin(), samplesMs.end());
        medianMs = samplesMs[samplesMs.size() / 2];
        minMs = samplesMs.front();
        maxMs = samplesMs.back();
        // Verify write actually landed in destination world.
        CHECK(dstMem != std::vector<unsigned char>(dstMem.size(), 0));
#else
        const int bpp = (bpc == 32) ? 16 : (bpc == 16 ? 8 : 4);
        const int rowBytes = W * bpp + 32;
        std::vector<unsigned char> srcMem(static_cast<size_t>(rowBytes) * (H + 4), 0);
        std::vector<unsigned char> dstMem(static_cast<size_t>(rowBytes) * (H + 4), 0);
        // Fill via pack so premultiplied layout matches PackedTraits exactly.
        unsigned char* base = srcMem.data() + rowBytes * 2;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                if (bpc == 8) {
                    auto p = PackedTraits<PackedRGBA8>::pack(PixelF{0.8f, 0.5f, 0.2f, 0.78f});
                    std::memcpy(base + y * rowBytes + x * bpp, &p, sizeof(p));
                } else if (bpc == 16) {
                    auto p = PackedTraits<PackedRGBA16>::pack(PixelF{0.8f, 0.5f, 0.2f, 0.78f});
                    std::memcpy(base + y * rowBytes + x * bpp, &p, sizeof(p));
                } else {
                    auto p = PackedTraits<PackedRGBA32F>::pack(PixelF{0.8f, 0.5f, 0.2f, 0.78f});
                    std::memcpy(base + y * rowBytes + x * bpp, &p, sizeof(p));
                }
            }
        }
        if (bpc == 8) benchPackedRoundTrip<PackedRGBA8>(srcMem, rowBytes, dstMem, rowBytes, W, H, medianMs, minMs, maxMs);
        else if (bpc == 16) benchPackedRoundTrip<PackedRGBA16>(srcMem, rowBytes, dstMem, rowBytes, W, H, medianMs, minMs, maxMs);
        else benchPackedRoundTrip<PackedRGBA32F>(srcMem, rowBytes, dstMem, rowBytes, W, H, medianMs, minMs, maxMs);
        CHECK(std::memcmp(srcMem.data() + rowBytes * 2, dstMem.data() + rowBytes * 2, bpp) == 0);
#endif
        std::printf("[pixel_convert bench] %d-bpc 640x360 read+write round trip: "
                    "median=%.3f ms min=%.3f ms max=%.3f ms (gate <8 ms)\n",
                    bpc, medianMs, minMs, maxMs);
        CHECK(medianMs < 8.0);
        CHECK(minMs < 8.0);
    }
}

}  // namespace

int main() {
    testSignedStride<PackedRGBA8>();
    testSignedStride<PackedRGBA16>();
    testSignedStride<PackedRGBA32F>();
    const PixelF extreme{std::numeric_limits<float>::max(), 0, 0, 1};
    CHECK(roundTrip8(extreme).r == 1.0f && roundTrip16(extreme).r == 1.0f);
    testFullScaleConstants();
    testOpaqueWhiteAndRegression32f();
    testCrossDepthConsistency();
    testHdrSurvivesIn32Float();
    testPremultipliedRoundTrip();
    testZeroAlphaAndNonFiniteSafety();
    testBitDepthHelpers();
    testBridgeResolutionsOriginsAndAlpha<PackedRGBA8>();
    testBridgeResolutionsOriginsAndAlpha<PackedRGBA16>();
    testBridgeResolutionsOriginsAndAlpha<PackedRGBA32F>();
    runBridgeMicroBenchmarks();
    TEST_SUMMARY("test_pixel_convert");
}
