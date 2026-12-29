// CineIris — AE pixel/world conversion unit tests (Squad 1: float32-bug-hunter).
// Exercises the exact conversion math compiled into the AE plugin (PackedTraits in
// src/ae/ae_pixel_convert.h is shared verbatim with PixelTraits<PF_Pixel8/16/Float>).

#include <cmath>
#include <cstring>
#include <cstdint>
#include <limits>
#include <vector>

#include "ae/ae_pixel_convert.h"
#include "test_helpers.h"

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
    TEST_SUMMARY("test_pixel_convert");
}
