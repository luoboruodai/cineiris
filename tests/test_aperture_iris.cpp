// CineIris — Unit tests for Seat 2: aperture_iris
// Covers all 7 ApertureShape modes, foreground 180-degree optical inversion,
// blade opening / rotation / roundness / softness / anamorphic squeeze,
// deterministic Vogel-disk sample generation, and aperture preview rendering.

#include "core/aperture_iris.h"
#include "tests/test_helpers.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

using namespace aliris;

namespace {

IrisParams makeBaseParams(ApertureShape shape) {
    IrisParams p;
    p.apertureShape = shape;
    p.bladeOpening = 1.0f;
    p.bladeSoftness = 0.0f;
    p.rotationDeg = 0.0f;
    p.rotationOnCloseDeg = 0.0f;
    p.roundness = 0.0f;
    p.anamorphicRatio = 1.0f;
    p.mapScale = 1.0f;
    p.mapAngleDeg = 0.0f;
    return p;
}

Vec2 rotate2D(float x, float y, float deg) {
    const float rad = deg * kDegToRad;
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    return {x * c - y * s, x * s + y * c};
}

// Estimate normalized aperture area on a regular grid over [-1, 1]^2.
float estimateArea(const IrisParams& p, const FloatImage* map = nullptr, bool fg = false, int grid = 81) {
    double sum = 0.0;
    for (int j = 0; j < grid; ++j) {
        const float v = -1.0f + 2.0f * static_cast<float>(j) / static_cast<float>(grid - 1);
        for (int i = 0; i < grid; ++i) {
            const float u = -1.0f + 2.0f * static_cast<float>(i) / static_cast<float>(grid - 1);
            sum += evaluateApertureTransmission(u, v, p, map, fg);
        }
    }
    const double cell = 4.0 / static_cast<double>((grid - 1) * (grid - 1));
    return static_cast<float>(sum * cell);
}

void testRound() {
    IrisParams p = makeBaseParams(ApertureShape::Round);
    p.bladeOpening = 0.8f;

    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.0f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.7f, 0.0f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, -0.7f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.5f, 0.5f, p, nullptr, false), 1.0f, 1e-6);  // r = 0.707
    CHECK_NEAR(evaluateApertureTransmission(0.85f, 0.0f, p, nullptr, false), 0.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.9f, p, nullptr, false), 0.0f, 1e-6);

    // Softness feathering centered on the mathematical radius.
    p.bladeSoftness = 0.1f;
    CHECK_NEAR(evaluateApertureTransmission(0.8f, 0.0f, p, nullptr, false), 0.5f, 0.02);
    CHECK_NEAR(evaluateApertureTransmission(0.5f, 0.0f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.95f, 0.0f, p, nullptr, false), 0.0f, 1e-6);
    const float tIn = evaluateApertureTransmission(0.75f, 0.0f, p, nullptr, false);
    const float tOut = evaluateApertureTransmission(0.85f, 0.0f, p, nullptr, false);
    CHECK(tIn > 0.5f && tOut < 0.5f && tIn > tOut);

    // Opening scales the disk radius.
    p.bladeSoftness = 0.0f;
    p.bladeOpening = 0.4f;
    CHECK_NEAR(evaluateApertureTransmission(0.3f, 0.0f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.5f, 0.0f, p, nullptr, false), 0.0f, 1e-6);

    // Round is centrally symmetric: foreground == background.
    for (int i = 0; i <= 10; ++i) {
        const float u = -0.5f + 0.1f * static_cast<float>(i);
        CHECK_NEAR(evaluateApertureTransmission(u, 0.2f, p, nullptr, true),
                   evaluateApertureTransmission(u, 0.2f, p, nullptr, false), 1e-6);
    }

    // Anamorphic > 1 produces vertically elongated oval bokeh.
    IrisParams anam = makeBaseParams(ApertureShape::Round);
    anam.anamorphicRatio = 2.0f;
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.9f, anam, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.45f, 0.0f, anam, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.6f, 0.0f, anam, nullptr, false), 0.0f, 1e-6);
}

void testPolygon() {
    // --- 4 blades (square / diamond): 4-fold + central symmetry ---
    IrisParams sq = makeBaseParams(ApertureShape::Polygon);
    sq.blades = 4;
    sq.bladeOpening = 1.0f;

    // Circumradius = 1.0 along +y vertex; apothem = cos(45 deg) = 0.7071 along diagonals.
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.95f, sq, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 1.02f, sq, nullptr, false), 0.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.48f, 0.48f, sq, nullptr, false), 1.0f, 1e-6);  // r=0.679 < 0.707
    CHECK_NEAR(evaluateApertureTransmission(0.52f, 0.52f, sq, nullptr, false), 0.0f, 1e-6);  // r=0.735 > 0.707

    // 90-degree rotational symmetry + mirror symmetry + 180-deg foreground invariance.
    // Offset off exact |x|+|y|=1 edge lines so hard-edge float rounding cannot flip a sample.
    for (int j = -4; j <= 4; ++j) {
        for (int i = -4; i <= 4; ++i) {
            const float x = 0.2f * static_cast<float>(i) + 0.031f;
            const float y = 0.2f * static_cast<float>(j) + 0.017f;
            const Vec2 r90 = rotate2D(x, y, 90.0f);
            const float base = evaluateApertureTransmission(x, y, sq, nullptr, false);
            CHECK_NEAR(evaluateApertureTransmission(r90.x, r90.y, sq, nullptr, false), base, 1e-5);
            CHECK_NEAR(evaluateApertureTransmission(-x, y, sq, nullptr, false), base, 1e-5);
            CHECK_NEAR(evaluateApertureTransmission(x, y, sq, nullptr, true), base, 1e-5);
        }
    }

    // --- 6 blades (hexagon): 6-fold symmetry, NOT 4-fold ---
    IrisParams hex = makeBaseParams(ApertureShape::Polygon);
    hex.blades = 6;
    hex.bladeOpening = 1.0f;

    // Pointy-top hexagon: vertex at (0, 1), flat edge normal along +x at apothem cos(30) = 0.866.
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.95f, hex, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.84f, 0.0f, hex, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.89f, 0.0f, hex, nullptr, false), 0.0f, 1e-6);
    // Distinguishes 6-fold from 4-fold: (0, 0.95) is inside, (0.95, 0) is outside.
    CHECK(evaluateApertureTransmission(0.0f, 0.95f, hex, nullptr, false) !=
          evaluateApertureTransmission(0.95f, 0.0f, hex, nullptr, false));

    for (int j = -4; j <= 4; ++j) {
        for (int i = -4; i <= 4; ++i) {
            const float x = 0.2f * static_cast<float>(i);
            const float y = 0.2f * static_cast<float>(j);
            const Vec2 r60 = rotate2D(x, y, 60.0f);
            const float base = evaluateApertureTransmission(x, y, hex, nullptr, false);
            CHECK_NEAR(evaluateApertureTransmission(r60.x, r60.y, hex, nullptr, false), base, 1e-5);
            CHECK_NEAR(evaluateApertureTransmission(x, y, hex, nullptr, true), base, 1e-5);
        }
    }

    // Hexagon encloses more area than a square at equal circumradius.
    CHECK(estimateArea(hex) > estimateArea(sq) + 0.3f);

    // --- Roundness interpolates polygon edges toward the circumscribed circle ---
    IrisParams curved = sq;
    curved.roundness = 1.0f;
    CHECK_NEAR(evaluateApertureTransmission(0.52f, 0.52f, curved, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.95f, curved, nullptr, false), 1.0f, 1e-6);
    IrisParams half = sq;
    half.roundness = 0.5f;
    CHECK(estimateArea(sq) < estimateArea(half));
    CHECK(estimateArea(half) < estimateArea(curved));

    // --- Rotation: 45 deg turns the 4-blade diamond into an axis-aligned square ---
    IrisParams rot = sq;
    rot.rotationDeg = 45.0f;
    CHECK_NEAR(evaluateApertureTransmission(0.95f, 0.0f, rot, nullptr, false), 0.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.65f, 0.0f, rot, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.65f, 0.65f, rot, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.72f, 0.72f, rot, nullptr, false), 0.0f, 1e-6);

    // --- rotationOnCloseDeg adds twist proportional to (1 - bladeOpening) ---
    IrisParams twistOpen = sq;
    twistOpen.rotationOnCloseDeg = 90.0f;
    twistOpen.bladeOpening = 1.0f;  // extra twist = 0
    CHECK_NEAR(evaluateApertureTransmission(0.95f, 0.0f, twistOpen, nullptr, false), 1.0f, 1e-6);

    IrisParams twistClosed = sq;
    twistClosed.rotationOnCloseDeg = 90.0f;
    twistClosed.bladeOpening = 0.5f;  // extra twist = 45 deg, apothem = 0.5 * 0.707 = 0.3536
    CHECK_NEAR(evaluateApertureTransmission(0.45f, 0.0f, twistClosed, nullptr, false), 0.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.32f, 0.0f, twistClosed, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.32f, 0.32f, twistClosed, nullptr, false), 1.0f, 1e-6);

    // --- Odd blade count (5) flips 180 degrees in foreground ---
    IrisParams pent = makeBaseParams(ApertureShape::Polygon);
    pent.blades = 5;
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.95f, pent, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.95f, pent, nullptr, true), 0.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, -0.95f, pent, nullptr, true), 1.0f, 1e-6);
    for (int i = -4; i <= 4; ++i) {
        const float u = 0.2f * static_cast<float>(i);
        const float v = 0.15f * static_cast<float>(i);
        CHECK_NEAR(evaluateApertureTransmission(u, v, pent, nullptr, true),
                   evaluateApertureTransmission(-u, -v, pent, nullptr, false), 1e-5);
    }
}

void testHeart() {
    IrisParams p = makeBaseParams(ApertureShape::Heart);

    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.0f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.45f, 0.35f, p, nullptr, false), 1.0f, 1e-6);   // right lobe
    CHECK_NEAR(evaluateApertureTransmission(-0.45f, 0.35f, p, nullptr, false), 1.0f, 1e-6);  // left lobe
    CHECK_NEAR(evaluateApertureTransmission(0.0f, -0.65f, p, nullptr, false), 1.0f, 1e-6);   // bottom tip
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.72f, p, nullptr, false), 0.0f, 1e-6);    // top cleft
    CHECK_NEAR(evaluateApertureTransmission(0.95f, 0.95f, p, nullptr, false), 0.0f, 1e-6);

    // Left-right mirror symmetry.
    for (int i = 0; i <= 8; ++i) {
        const float u = 0.1f * static_cast<float>(i);
        const float v = -0.5f + 0.12f * static_cast<float>(i);
        CHECK_NEAR(evaluateApertureTransmission(u, v, p, nullptr, false),
                   evaluateApertureTransmission(-u, v, p, nullptr, false), 1e-5);
    }

    // Foreground 180-degree optical inversion: T_fg(u, v) == T_bg(-u, -v).
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.72f, p, nullptr, true), 1.0f, 1e-6);    // cleft -> tip
    CHECK_NEAR(evaluateApertureTransmission(0.0f, -0.65f, p, nullptr, true), 0.0f, 1e-6);   // tip -> cleft
    CHECK_NEAR(evaluateApertureTransmission(0.45f, 0.35f, p, nullptr, true), 0.0f, 1e-6);   // lobe inverted
    CHECK_NEAR(evaluateApertureTransmission(-0.45f, -0.35f, p, nullptr, true), 1.0f, 1e-6);

    for (int j = -8; j <= 8; ++j) {
        for (int i = -8; i <= 8; ++i) {
            const float u = 0.11f * static_cast<float>(i);
            const float v = 0.11f * static_cast<float>(j);
            CHECK_NEAR(evaluateApertureTransmission(u, v, p, nullptr, true),
                       evaluateApertureTransmission(-u, -v, p, nullptr, false), 1e-5);
        }
    }
}

void testStar() {
    IrisParams p = makeBaseParams(ApertureShape::Star);

    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.0f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.85f, p, nullptr, false), 1.0f, 1e-6);   // top point
    CHECK_NEAR(evaluateApertureTransmission(0.55f, 0.75f, p, nullptr, false), 0.0f, 1e-6);  // gap
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.95f, p, nullptr, false), 0.0f, 1e-6);

    // Left-right mirror symmetry & 5-fold (72 deg) rotational symmetry.
    for (int i = 1; i <= 6; ++i) {
        const float x = 0.1f * static_cast<float>(i);
        const float y = 0.08f * static_cast<float>(i);
        CHECK_NEAR(evaluateApertureTransmission(x, y, p, nullptr, false),
                   evaluateApertureTransmission(-x, y, p, nullptr, false), 1e-5);
        const Vec2 r72 = rotate2D(x, y, 72.0f);
        CHECK_NEAR(evaluateApertureTransmission(r72.x, r72.y, p, nullptr, false),
                   evaluateApertureTransmission(x, y, p, nullptr, false), 1e-5);
    }

    // 5-pointed star is not centrally symmetric: foreground inverts it.
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.85f, p, nullptr, true), 0.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, -0.85f, p, nullptr, true), 1.0f, 1e-6);
}

void testFlower() {
    IrisParams p = makeBaseParams(ApertureShape::Flower);

    // r(theta) = 0.62 + 0.32 * cos(5 * theta): petal at theta = 0 (R = 0.94), valley at pi (R = 0.30).
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.0f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.8f, 0.0f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.96f, 0.0f, p, nullptr, false), 0.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(-0.2f, 0.0f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(-0.5f, 0.0f, p, nullptr, false), 0.0f, 1e-6);

    // 5-fold (72 deg) rotational symmetry.
    for (int i = 1; i <= 6; ++i) {
        const float x = 0.11f * static_cast<float>(i);
        const float y = 0.07f * static_cast<float>(i);
        const Vec2 r72 = rotate2D(x, y, 72.0f);
        CHECK_NEAR(evaluateApertureTransmission(r72.x, r72.y, p, nullptr, false),
                   evaluateApertureTransmission(x, y, p, nullptr, false), 1e-5);
    }

    // Foreground flips the flower 180 degrees.
    CHECK_NEAR(evaluateApertureTransmission(0.8f, 0.0f, p, nullptr, true), 0.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(-0.8f, 0.0f, p, nullptr, true), 1.0f, 1e-6);
}

void testCatEye() {
    IrisParams p = makeBaseParams(ApertureShape::CatEye);

    // Intersection of two circles (R = 1.05, offset = +-0.48): taller than wide, clipped sides.
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.0f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.85f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, -0.85f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.45f, 0.0f, p, nullptr, false), 1.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.7f, 0.0f, p, nullptr, false), 0.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(-0.7f, 0.0f, p, nullptr, false), 0.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.6f, 0.6f, p, nullptr, false), 0.0f, 1e-6);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.98f, p, nullptr, false), 0.0f, 1e-6);

    // Centrally symmetric: foreground == background.
    for (int i = -4; i <= 4; ++i) {
        const float u = 0.15f * static_cast<float>(i);
        const float v = 0.2f * static_cast<float>(i);
        CHECK_NEAR(evaluateApertureTransmission(u, v, p, nullptr, true),
                   evaluateApertureTransmission(u, v, p, nullptr, false), 1e-6);
    }
}

void testCustomMap() {
    // Null / empty map falls back to Round.
    IrisParams custom = makeBaseParams(ApertureShape::CustomMap);
    custom.bladeOpening = 0.75f;
    custom.bladeSoftness = 0.05f;
    IrisParams round = custom;
    round.apertureShape = ApertureShape::Round;
    FloatImage emptyMap;
    for (int i = -5; i <= 5; ++i) {
        const float u = 0.16f * static_cast<float>(i);
        CHECK_NEAR(evaluateApertureTransmission(u, 0.3f, custom, nullptr, false),
                   evaluateApertureTransmission(u, 0.3f, round, nullptr, false), 1e-6);
        CHECK_NEAR(evaluateApertureTransmission(u, 0.3f, custom, &emptyMap, false),
                   evaluateApertureTransmission(u, 0.3f, round, nullptr, false), 1e-6);
    }

    // Left half white, right half black.
    FloatImage splitMap(64, 64, {0.0f, 0.0f, 0.0f, 1.0f});
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 32; ++x) {
            splitMap.at(x, y) = {1.0f, 1.0f, 1.0f, 1.0f};
        }
    }

    IrisParams p = makeBaseParams(ApertureShape::CustomMap);
    CHECK_NEAR(evaluateApertureTransmission(-0.5f, 0.0f, p, &splitMap, false), 1.0f, 1e-4);
    CHECK_NEAR(evaluateApertureTransmission(0.5f, 0.0f, p, &splitMap, false), 0.0f, 1e-4);
    // Foreground flips custom map 180 degrees.
    CHECK_NEAR(evaluateApertureTransmission(-0.5f, 0.0f, p, &splitMap, true), 0.0f, 1e-4);
    CHECK_NEAR(evaluateApertureTransmission(0.5f, 0.0f, p, &splitMap, true), 1.0f, 1e-4);

    // mapAngleDeg = +90 rotates left half to bottom (-v).
    IrisParams rot = p;
    rot.mapAngleDeg = 90.0f;
    CHECK_NEAR(evaluateApertureTransmission(0.0f, -0.5f, rot, &splitMap, false), 1.0f, 1e-4);
    CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.5f, rot, &splitMap, false), 0.0f, 1e-4);

    // mapScale enlarges a small centered square.
    FloatImage dotMap(64, 64, {0.0f, 0.0f, 0.0f, 1.0f});
    for (int y = 22; y <= 41; ++y) {
        for (int x = 22; x <= 41; ++x) {
            dotMap.at(x, y) = {1.0f, 1.0f, 1.0f, 1.0f};  // roughly [-0.3, 0.3]^2
        }
    }
    IrisParams s1 = p;
    s1.mapScale = 1.0f;
    IrisParams s2 = p;
    s2.mapScale = 2.5f;
    CHECK_NEAR(evaluateApertureTransmission(0.5f, 0.0f, s1, &dotMap, false), 0.0f, 1e-4);
    CHECK_NEAR(evaluateApertureTransmission(0.5f, 0.0f, s2, &dotMap, false), 1.0f, 1e-4);

    // Alpha channel modulates transmission (straight-alpha cutout).
    FloatImage alphaMap(32, 32, {1.0f, 1.0f, 1.0f, 0.0f});
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 16; ++x) alphaMap.at(x, y).a = 1.0f;
    }
    CHECK_NEAR(evaluateApertureTransmission(-0.5f, 0.0f, p, &alphaMap, false), 1.0f, 1e-4);
    CHECK_NEAR(evaluateApertureTransmission(0.5f, 0.0f, p, &alphaMap, false), 0.0f, 1e-4);
}

void checkSampleSetSanity(const ApertureSampleSet& set, int expectedCount,
                          const IrisParams& p, const FloatImage* map, bool fg) {
    CHECK(set.count == expectedCount);
    CHECK(static_cast<int>(set.offsets.size()) == expectedCount);
    CHECK(static_cast<int>(set.weights.size()) == expectedCount);

    double wSum = 0.0;
    for (int i = 0; i < set.count; ++i) {
        const Vec2& o = set.offsets[static_cast<std::size_t>(i)];
        const float w = set.weights[static_cast<std::size_t>(i)];
        CHECK(std::isfinite(o.x) && std::isfinite(o.y) && std::isfinite(w));
        CHECK(o.x >= -1.0f && o.x <= 1.0f && o.y >= -1.0f && o.y <= 1.0f);
        CHECK(w >= 0.0f);
        wSum += w;
        if (w > 1e-3f) {
            CHECK(evaluateApertureTransmission(o.x, o.y, p, map, fg) > 0.0f);
        }
    }
    CHECK_NEAR(wSum, 1.0, 1e-4);
}

void testGenerateSamples() {
    const int counts[3] = {32, 96, 256};
    const ApertureShape shapes[6] = {
        ApertureShape::Round, ApertureShape::Polygon, ApertureShape::Heart,
        ApertureShape::Star, ApertureShape::Flower, ApertureShape::CatEye
    };

    for (ApertureShape shape : shapes) {
        for (int n : counts) {
            IrisParams p = makeBaseParams(shape);
            p.bladeOpening = 0.85f;
            p.bladeSoftness = 0.02f;
            p.blades = 6;
            p.roundness = 0.25f;
            p.rotationDeg = 15.0f;

            const ApertureSampleSet bg = generateApertureSamples(n, p, nullptr, false);
            const ApertureSampleSet fg = generateApertureSamples(n, p, nullptr, true);
            const ApertureSampleSet bg2 = generateApertureSamples(n, p, nullptr, false);

            checkSampleSetSanity(bg, n, p, nullptr, false);
            checkSampleSetSanity(fg, n, p, nullptr, true);

            // Determinism: identical calls produce bit-identical results.
            bool identical = true;
            for (int i = 0; i < n; ++i) {
                if (bg.offsets[i].x != bg2.offsets[i].x || bg.offsets[i].y != bg2.offsets[i].y ||
                    bg.weights[i] != bg2.weights[i]) {
                    identical = false;
                    break;
                }
            }
            CHECK(identical);
        }
    }

    // Vogel radius check on a wide-open hard Round aperture: r_i == sqrt((i + 0.5) / N).
    {
        IrisParams p = makeBaseParams(ApertureShape::Round);
        const int n = 64;
        const ApertureSampleSet set = generateApertureSamples(n, p, nullptr, false);
        checkSampleSetSanity(set, n, p, nullptr, false);
        for (int i = 0; i < n; ++i) {
            const float r = std::hypot(set.offsets[i].x, set.offsets[i].y);
            const float expected = std::sqrt((static_cast<float>(i) + 0.5f) / static_cast<float>(n));
            CHECK_NEAR(r, expected, 1e-4);
            CHECK_NEAR(set.weights[i], 1.0f / static_cast<float>(n), 1e-5);
        }
    }

    // Anamorphic ratio > 1 stretches bokeh vertically (~2:1 height:width at ratio 2.0).
    {
        IrisParams p = makeBaseParams(ApertureShape::Round);
        p.anamorphicRatio = 2.0f;
        const ApertureSampleSet set = generateApertureSamples(256, p, nullptr, false);
        checkSampleSetSanity(set, 256, p, nullptr, false);
        float maxX = 0.0f;
        float maxY = 0.0f;
        for (const Vec2& o : set.offsets) {
            maxX = std::max(maxX, std::fabs(o.x));
            maxY = std::max(maxY, std::fabs(o.y));
        }
        CHECK(maxY > 0.9f);
        CHECK(maxX < 0.55f);
        CHECK_NEAR(maxY / maxX, 2.0f, 0.1);
    }

    // Anamorphic ratio < 1 stretches horizontally.
    {
        IrisParams p = makeBaseParams(ApertureShape::Round);
        p.anamorphicRatio = 0.5f;
        const ApertureSampleSet set = generateApertureSamples(256, p, nullptr, false);
        float maxX = 0.0f;
        float maxY = 0.0f;
        for (const Vec2& o : set.offsets) {
            maxX = std::max(maxX, std::fabs(o.x));
            maxY = std::max(maxY, std::fabs(o.y));
        }
        CHECK_NEAR(maxX / maxY, 2.0f, 0.1);
    }

    // 4-blade polygon samples stay strictly inside the crisp diamond |u| + |v| <= opening
    // and reach the blade boundary (no rejection gaps).
    {
        IrisParams p = makeBaseParams(ApertureShape::Polygon);
        p.blades = 4;
        p.bladeOpening = 0.9f;
        const ApertureSampleSet set = generateApertureSamples(256, p, nullptr, false);
        checkSampleSetSanity(set, 256, p, nullptr, false);
        float maxManhattan = 0.0f;
        for (const Vec2& o : set.offsets) {
            const float m = std::fabs(o.x) + std::fabs(o.y);
            CHECK(m <= 0.9f + 1e-4f);
            maxManhattan = std::max(maxManhattan, m);
        }
        CHECK(maxManhattan > 0.88f);
    }

    // Foreground Heart sample cloud is the 180-deg inverted image of background:
    // background heart has more area in upper lobes (cy > 0); foreground flips it (cy < 0).
    {
        IrisParams p = makeBaseParams(ApertureShape::Heart);
        const ApertureSampleSet bg = generateApertureSamples(256, p, nullptr, false);
        const ApertureSampleSet fg = generateApertureSamples(256, p, nullptr, true);
        double cyBg = 0.0;
        double cyFg = 0.0;
        for (int i = 0; i < bg.count; ++i) {
            cyBg += bg.offsets[i].y * bg.weights[i];
            cyFg += fg.offsets[i].y * fg.weights[i];
        }
        CHECK(cyBg > 0.05);
        CHECK(cyFg < -0.05);
        CHECK_NEAR(cyBg, -cyFg, 1e-4);
    }

    // CustomMap sampling: exact count, weights sum to 1, all samples land in the bright half.
    {
        FloatImage splitMap(64, 64, {0.0f, 0.0f, 0.0f, 1.0f});
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 32; ++x) splitMap.at(x, y) = {1.0f, 1.0f, 1.0f, 1.0f};
        }
        IrisParams p = makeBaseParams(ApertureShape::CustomMap);
        const ApertureSampleSet bg = generateApertureSamples(128, p, &splitMap, false);
        const ApertureSampleSet fg = generateApertureSamples(128, p, &splitMap, true);
        checkSampleSetSanity(bg, 128, p, &splitMap, false);
        checkSampleSetSanity(fg, 128, p, &splitMap, true);
        for (const Vec2& o : bg.offsets) CHECK(o.x < 0.02f);
        for (const Vec2& o : fg.offsets) CHECK(o.x > -0.02f);

        // All-black map still yields valid, normalized fallback samples.
        FloatImage blackMap(32, 32, {0.0f, 0.0f, 0.0f, 1.0f});
        const ApertureSampleSet fallback = generateApertureSamples(64, p, &blackMap, false);
        CHECK(fallback.count == 64);
        double sum = 0.0;
        for (float w : fallback.weights) sum += w;
        CHECK_NEAR(sum, 1.0, 1e-4);
    }

    // Degenerate counts.
    {
        IrisParams p = makeBaseParams(ApertureShape::Round);
        const ApertureSampleSet zero = generateApertureSamples(0, p, nullptr, false);
        CHECK(zero.count == 0 && zero.offsets.empty() && zero.weights.empty());
        const ApertureSampleSet neg = generateApertureSamples(-4, p, nullptr, false);
        CHECK(neg.count == 0 && neg.offsets.empty());
        const ApertureSampleSet one = generateApertureSamples(1, p, nullptr, false);
        CHECK(one.count == 1);
        CHECK_NEAR(one.weights[0], 1.0f, 1e-6);
    }
}

void testRenderPreview() {
    // Square preview: dark corners, bright center, finite RGBA.
    {
        IrisParams p = makeBaseParams(ApertureShape::Round);
        const FloatImage img = renderAperturePreview(128, 128, p, nullptr);
        CHECK(img.width == 128 && img.height == 128);
        CHECK(aliris_test::allFinite(img));
        CHECK(img.at(64, 64).r > 0.8f);
        CHECK(img.at(2, 2).r < 0.1f);
        CHECK(img.at(125, 125).r < 0.1f);
        CHECK_NEAR(img.at(0, 0).a, 1.0f, 1e-6);
    }

    // Wide 2:1 preview preserves circular aspect ratio of a Round aperture.
    {
        IrisParams p = makeBaseParams(ApertureShape::Round);
        const FloatImage img = renderAperturePreview(256, 128, p, nullptr);
        int minX = 256, maxX = -1, minY = 128, maxY = -1;
        for (int y = 0; y < img.height; ++y) {
            for (int x = 0; x < img.width; ++x) {
                if (img.at(x, y).r > 0.5f) {
                    minX = std::min(minX, x);
                    maxX = std::max(maxX, x);
                    minY = std::min(minY, y);
                    maxY = std::max(maxY, y);
                }
            }
        }
        CHECK(maxX > minX && maxY > minY);
        const int bw = maxX - minX + 1;
        const int bh = maxY - minY + 1;
        CHECK_NEAR(static_cast<double>(bw) / static_cast<double>(bh), 1.0, 0.05);
    }

    // Anamorphic preview is ~2x taller than wide.
    {
        IrisParams p = makeBaseParams(ApertureShape::Round);
        p.anamorphicRatio = 2.0f;
        const FloatImage img = renderAperturePreview(128, 128, p, nullptr);
        int minX = 128, maxX = -1, minY = 128, maxY = -1;
        for (int y = 0; y < img.height; ++y) {
            for (int x = 0; x < img.width; ++x) {
                if (img.at(x, y).r > 0.5f) {
                    minX = std::min(minX, x);
                    maxX = std::max(maxX, x);
                    minY = std::min(minY, y);
                    maxY = std::max(maxY, y);
                }
            }
        }
        const int bw = maxX - minX + 1;
        const int bh = maxY - minY + 1;
        CHECK_NEAR(static_cast<double>(bh) / static_cast<double>(bw), 2.0, 0.1);
    }

    // Heart preview is upright: top-center cleft darker than upper lobes, bottom tip bright.
    {
        IrisParams p = makeBaseParams(ApertureShape::Heart);
        const FloatImage img = renderAperturePreview(129, 129, p, nullptr);
        // v = +0.72 (cleft) -> y ~ 26; v = +0.35, u = +-0.45 (lobes) -> y ~ 45, x ~ 41 / 87
        const float cleft = img.at(64, 26).r;
        const float lobeL = img.at(41, 45).r;
        const float lobeR = img.at(87, 45).r;
        const float tip = img.at(64, 98).r;  // v ~ -0.65
        CHECK(cleft < 0.2f);
        CHECK(lobeL > 0.8f && lobeR > 0.8f);
        CHECK(tip > 0.8f);
    }

    // Invalid dimensions return an empty image safely.
    {
        IrisParams p = makeBaseParams(ApertureShape::Round);
        CHECK(renderAperturePreview(0, 64, p, nullptr).empty());
        CHECK(renderAperturePreview(64, -1, p, nullptr).empty());
    }
}

// ---------------------------------------------------------------------------
// Squad 3 audit regressions & boundary sweeps
// ---------------------------------------------------------------------------

const ApertureShape kAllShapes[7] = {
    ApertureShape::Round,   ApertureShape::Polygon, ApertureShape::Heart,
    ApertureShape::Star,    ApertureShape::Flower,  ApertureShape::CatEye,
    ApertureShape::CustomMap,
};

bool imageFiniteInUnitRange(const FloatImage& img) {
    if (img.empty()) return false;
    for (const PixelF& px : img.pixels) {
        if (!std::isfinite(px.r) || !std::isfinite(px.g) ||
            !std::isfinite(px.b) || !std::isfinite(px.a)) {
            return false;
        }
        if (px.r < 0.0f || px.r > 1.0f || px.g < 0.0f || px.g > 1.0f ||
            px.b < 0.0f || px.b > 1.0f) {
            return false;
        }
    }
    return true;
}

// Regression: std::clamp propagates NaN, so any NaN float parameter used to poison
// transmissions, sample offsets, and preview pixels with NaN.
void testNonFiniteParamsAndCoords() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const float badVals[3] = {qnan, inf, -inf};

    FloatImage cleanMap(32, 32, PixelF{1.0f, 1.0f, 1.0f, 1.0f});
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 16; ++x) cleanMap.at(x, y) = PixelF{0.0f, 0.0f, 0.0f, 1.0f};
    }

    // Each float parameter individually set to NaN / +Inf / -Inf across all 7 shapes.
    for (ApertureShape shape : kAllShapes) {
        for (float bad : badVals) {
            for (int which = 0; which < 8; ++which) {
                IrisParams p = makeBaseParams(shape);
                p.bladeOpening = 0.8f;
                p.bladeSoftness = 0.05f;
                switch (which) {
                    case 0: p.roundness = bad; break;
                    case 1: p.bladeOpening = bad; break;
                    case 2: p.bladeSoftness = bad; break;
                    case 3: p.rotationDeg = bad; break;
                    case 4: p.rotationOnCloseDeg = bad; break;
                    case 5: p.mapScale = bad; break;
                    case 6: p.mapAngleDeg = bad; break;
                    case 7: p.anamorphicRatio = bad; break;
                }
                const FloatImage* map = (shape == ApertureShape::CustomMap) ? &cleanMap : nullptr;
                for (bool fg : {false, true}) {
                    for (int gy = -4; gy <= 4; ++gy) {
                        for (int gx = -4; gx <= 4; ++gx) {
                            const float u = 0.25f * static_cast<float>(gx);
                            const float v = 0.25f * static_cast<float>(gy);
                            const float t = evaluateApertureTransmission(u, v, p, map, fg);
                            CHECK(std::isfinite(t) && t >= 0.0f && t <= 1.0f);
                        }
                    }
                    const ApertureSampleSet s = generateApertureSamples(48, p, map, fg);
                    CHECK(s.count == 48);
                    double wSum = 0.0;
                    for (int i = 0; i < s.count; ++i) {
                        const Vec2& o = s.offsets[static_cast<std::size_t>(i)];
                        const float w = s.weights[static_cast<std::size_t>(i)];
                        CHECK(std::isfinite(o.x) && std::isfinite(o.y) && std::isfinite(w));
                        CHECK(o.x >= -1.0f && o.x <= 1.0f && o.y >= -1.0f && o.y <= 1.0f);
                        CHECK(w >= 0.0f);
                        wSum += w;
                    }
                    CHECK_NEAR(wSum, 1.0, 1e-4);
                }
                const FloatImage pv = renderAperturePreview(32, 24, p, map);
                CHECK(imageFiniteInUnitRange(pv));
            }
        }
    }

    // Custom map containing NaN / Inf / negative pixels must never yield NaN transmission.
    {
        FloatImage dirtyMap(16, 16, PixelF{qnan, inf, -inf, qnan});
        dirtyMap.at(8, 8) = PixelF{3.0e38f, 3.0e38f, 3.0e38f, 1.0f};
        dirtyMap.at(4, 4) = PixelF{1.0f, 1.0f, 1.0f, inf};
        IrisParams p = makeBaseParams(ApertureShape::CustomMap);
        for (bool fg : {false, true}) {
            for (int y = 0; y < 16; ++y) {
                for (int x = 0; x < 16; ++x) {
                    const float u = -1.0f + 2.0f * static_cast<float>(x) / 15.0f;
                    const float v = -1.0f + 2.0f * static_cast<float>(y) / 15.0f;
                    const float t = evaluateApertureTransmission(u, v, p, &dirtyMap, fg);
                    CHECK(std::isfinite(t) && t >= 0.0f && t <= 1.0f);
                }
            }
            const ApertureSampleSet s = generateApertureSamples(64, p, &dirtyMap, fg);
            for (float w : s.weights) CHECK(std::isfinite(w) && w >= 0.0f);
        }
        CHECK(imageFiniteInUnitRange(renderAperturePreview(24, 24, p, &dirtyMap)));
    }

    // Non-finite and extreme pupil coordinates always return 0 without UB.
    {
        for (ApertureShape shape : kAllShapes) {
            IrisParams p = makeBaseParams(shape);
            p.bladeSoftness = 0.05f;
            const FloatImage* map = (shape == ApertureShape::CustomMap) ? &cleanMap : nullptr;
            for (float bad : badVals) {
                CHECK(evaluateApertureTransmission(bad, 0.0f, p, map, false) == 0.0f);
                CHECK(evaluateApertureTransmission(0.0f, bad, p, map, true) == 0.0f);
                CHECK(evaluateApertureTransmission(bad, bad, p, map, false) == 0.0f);
            }
            const float tHuge = evaluateApertureTransmission(3.0e38f, -3.0e38f, p, map, false);
            CHECK(std::isfinite(tHuge) && tHuge == 0.0f);
            const float tBig = evaluateApertureTransmission(1.0e20f, 1.0e20f, p, map, false);
            CHECK(std::isfinite(tBig) && tBig == 0.0f);
        }
    }
}

// Blade count, roundness, opening, softness, mapScale, anamorphic clamping & boundaries.
void testParamClampingAndBoundaries() {
    // Blades: <= 3 behaves identically to 3; >= 16 behaves identically to 16.
    {
        auto sampleTrans = [](int blades) {
            IrisParams p = makeBaseParams(ApertureShape::Polygon);
            p.blades = blades;
            p.bladeOpening = 0.9f;
            p.bladeSoftness = 0.03f;
            std::vector<float> out;
            for (int i = 0; i <= 40; ++i) {
                const float a = 6.2831853f * static_cast<float>(i) / 40.0f;
                out.push_back(evaluateApertureTransmission(0.75f * std::cos(a),
                                                           0.75f * std::sin(a), p, nullptr, false));
            }
            return out;
        };
        const std::vector<float> ref3 = sampleTrans(3);
        for (int b : {-1000, -1, 0, 1, 2, 3}) {
            const std::vector<float> cur = sampleTrans(b);
            CHECK(std::memcmp(ref3.data(), cur.data(), ref3.size() * sizeof(float)) == 0);
        }
        const std::vector<float> ref16 = sampleTrans(16);
        for (int b : {16, 17, 100, 100000}) {
            const std::vector<float> cur = sampleTrans(b);
            CHECK(std::memcmp(ref16.data(), cur.data(), ref16.size() * sizeof(float)) == 0);
        }
        // 3-blade and 16-blade differ (clamping is not collapsing everything to one value).
        CHECK(std::memcmp(ref3.data(), ref16.data(), ref3.size() * sizeof(float)) != 0);
    }

    // Roundness outside [0, 1] clamps to endpoints.
    {
        auto sampleTrans = [](float roundness) {
            IrisParams p = makeBaseParams(ApertureShape::Polygon);
            p.blades = 3;
            p.roundness = roundness;
            std::vector<float> out;
            for (int i = 0; i <= 40; ++i) {
                const float a = 6.2831853f * static_cast<float>(i) / 40.0f;
                out.push_back(evaluateApertureTransmission(0.75f * std::cos(a),
                                                           0.75f * std::sin(a), p, nullptr, false));
            }
            return out;
        };
        const std::vector<float> ref0 = sampleTrans(0.0f);
        const std::vector<float> ref1 = sampleTrans(1.0f);
        for (float r : {-5.0f, -1e-6f, 0.0f}) {
            const std::vector<float> cur = sampleTrans(r);
            CHECK(std::memcmp(ref0.data(), cur.data(), ref0.size() * sizeof(float)) == 0);
        }
        for (float r : {1.0f, 1.0001f, 5.0f}) {
            const std::vector<float> cur = sampleTrans(r);
            CHECK(std::memcmp(ref1.data(), cur.data(), ref1.size() * sizeof(float)) == 0);
        }
        CHECK(std::memcmp(ref0.data(), ref1.data(), ref0.size() * sizeof(float)) != 0);
    }

    // Opening = 0 (and negative): clamped to 0.05 -> tiny but non-empty iris, no div-by-zero.
    for (ApertureShape shape : kAllShapes) {
        FloatImage white(16, 16, PixelF{1.0f, 1.0f, 1.0f, 1.0f});
        const FloatImage* map = (shape == ApertureShape::CustomMap) ? &white : nullptr;
        for (float opening : {-5.0f, 0.0f, 1e-6f, 0.05f, 0.5f, 1.0f, 5.0f}) {
            for (float soft : {-1.0f, 0.0f, 1e-6f, 0.02f, 1.0f, 100.0f}) {
                IrisParams p = makeBaseParams(shape);
                p.bladeOpening = opening;
                p.bladeSoftness = soft;
                const float center = evaluateApertureTransmission(0.0f, 0.0f, p, map, false);
                CHECK(std::isfinite(center));
                // Never all-black; with softness comparable to the iris radius,
                // non-circular SDFs may legitimately sit slightly below 1 at the origin.
                CHECK(center > 0.5f);
                if (soft <= 1e-3f) CHECK_NEAR(center, 1.0f, 1e-5);
                const float outside = evaluateApertureTransmission(1.5f, 0.0f, p, map, false);
                CHECK(std::isfinite(outside));
                const ApertureSampleSet s = generateApertureSamples(64, p, map, false);
                checkSampleSetSanity(s, 64, p, map, false);
                CHECK(imageFiniteInUnitRange(renderAperturePreview(24, 24, p, map)));
                if (opening <= 0.05f) {
                    // Fully stopped down: center open, r = 0.5 closed.
                    CHECK(evaluateApertureTransmission(0.5f, 0.0f, p, map, false) < 1e-3f);
                }
            }
        }
    }

    // Blade Soft = 0 gives a crisp binary edge; Blade Soft = 1 gives a smooth ramp.
    for (ApertureShape shape : kAllShapes) {
        if (shape == ApertureShape::CustomMap) continue;
        IrisParams hard = makeBaseParams(shape);
        hard.bladeOpening = 0.7f;
        hard.bladeSoftness = 0.0f;
        IrisParams soft = hard;
        soft.bladeSoftness = 1.0f;  // sanitized to min(0.5, opening)
        int softIntermediate = 0;
        for (int i = 0; i <= 100; ++i) {
            const float r = static_cast<float>(i) / 100.0f;
            const float th = evaluateApertureTransmission(r, 0.0f, hard, nullptr, false);
            const float ts = evaluateApertureTransmission(r, 0.0f, soft, nullptr, false);
            CHECK(th == 0.0f || th == 1.0f);
            CHECK(std::isfinite(ts) && ts >= 0.0f && ts <= 1.0f);
            if (ts > 0.01f && ts < 0.99f) ++softIntermediate;
        }
        CHECK(softIntermediate > 0);
        checkSampleSetSanity(generateApertureSamples(64, hard, nullptr, false), 64, hard, nullptr, false);
        checkSampleSetSanity(generateApertureSamples(64, soft, nullptr, false), 64, soft, nullptr, false);
    }

    // Map scale / anamorphic extremes stay finite.
    {
        FloatImage white(16, 16, PixelF{1.0f, 1.0f, 1.0f, 1.0f});
        for (float ms : {-5.0f, 0.0f, 1e-6f, 0.1f, 3.0f, 1e6f}) {
            for (float ar : {-2.0f, 0.0f, 0.05f, 1.0f, 2.0f, 1e6f}) {
                IrisParams p = makeBaseParams(ApertureShape::CustomMap);
                p.mapScale = ms;
                p.anamorphicRatio = ar;
                p.bladeSoftness = 0.1f;
                const float t = evaluateApertureTransmission(0.0f, 0.0f, p, &white, false);
                CHECK(std::isfinite(t) && t >= 0.0f && t <= 1.0f);
                const ApertureSampleSet s = generateApertureSamples(32, p, &white, false);
                for (const Vec2& o : s.offsets) {
                    CHECK(std::isfinite(o.x) && std::isfinite(o.y));
                    CHECK(std::fabs(o.x) <= 1.0f && std::fabs(o.y) <= 1.0f);
                }
            }
        }
    }
}

// Regression: rotation angles are wrapped mod 360 before trig, so multi-turn angles
// match their wrapped equivalents; close-twist scales with (1 - opening).
void testRotationWrapAndCloseTwist() {
    auto maxGridDiff = [](const IrisParams& a, const IrisParams& b) {
        float d = 0.0f;
        for (int j = 0; j <= 60; ++j) {
            for (int i = 0; i <= 60; ++i) {
                const float u = -1.0f + 2.0f * static_cast<float>(i) / 60.0f;
                const float v = -1.0f + 2.0f * static_cast<float>(j) / 60.0f;
                d = std::max(d, std::fabs(evaluateApertureTransmission(u, v, a, nullptr, false) -
                                          evaluateApertureTransmission(u, v, b, nullptr, false)));
            }
        }
        return d;
    };

    IrisParams base = makeBaseParams(ApertureShape::Polygon);
    base.blades = 5;
    base.bladeSoftness = 0.02f;
    base.rotationDeg = 37.0f;
    for (float k : {1.0f, -1.0f, 2.0f, 10.0f, 100.0f, -100.0f}) {
        IrisParams wrapped = base;
        wrapped.rotationDeg = base.rotationDeg + 360.0f * k;
        CHECK(maxGridDiff(base, wrapped) < 1e-3f);
    }
    // Extreme finite rotation (1e30 deg) stays finite and valid.
    {
        IrisParams huge = base;
        huge.rotationDeg = 1.0e30f;
        CHECK(imageFiniteInUnitRange(renderAperturePreview(32, 32, huge, nullptr)));
        checkSampleSetSanity(generateApertureSamples(64, huge, nullptr, false), 64, huge, nullptr, false);
    }

    // Close twist: zero effect when fully open, 0.95 * twist at minimum opening.
    {
        IrisParams openA = makeBaseParams(ApertureShape::Polygon);
        openA.blades = 4;
        openA.bladeOpening = 1.0f;
        openA.bladeSoftness = 0.01f;
        openA.rotationDeg = 15.0f;
        IrisParams openB = openA;
        openB.rotationOnCloseDeg = 80.0f;
        CHECK(maxGridDiff(openA, openB) == 0.0f);

        IrisParams closed = makeBaseParams(ApertureShape::Polygon);
        closed.blades = 4;
        closed.bladeOpening = 0.05f;
        closed.bladeSoftness = 0.01f;
        closed.rotationDeg = 10.0f;
        closed.rotationOnCloseDeg = 60.0f;  // effective = 10 + 60 * 0.95 = 67 deg
        IrisParams closedRef = closed;
        closedRef.rotationOnCloseDeg = 0.0f;
        closedRef.rotationDeg = 67.0f;
        CHECK(maxGridDiff(closed, closedRef) < 1e-4f);

        // Negative twist rotates the opposite way.
        IrisParams negTwist = closed;
        negTwist.rotationOnCloseDeg = -60.0f;
        IrisParams negRef = closed;
        negRef.rotationOnCloseDeg = 0.0f;
        negRef.rotationDeg = 10.0f - 57.0f;
        CHECK(maxGridDiff(negTwist, negRef) < 1e-4f);
        CHECK(maxGridDiff(closed, negTwist) > 0.1f);
    }

    // Map angle wrap on a custom map.
    {
        FloatImage asym(32, 32, PixelF{0.0f, 0.0f, 0.0f, 1.0f});
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 32; ++x) {
                if (std::hypot(x - 22.0f, y - 10.0f) <= 6.0f) asym.at(x, y) = PixelF{1, 1, 1, 1};
            }
        }
        IrisParams a = makeBaseParams(ApertureShape::CustomMap);
        a.mapAngleDeg = 30.0f;
        IrisParams b = a;
        b.mapAngleDeg = 30.0f + 720.0f;
        float maxDiff = 0.0f;
        for (int j = 0; j <= 40; ++j) {
            for (int i = 0; i <= 40; ++i) {
                const float u = -1.0f + 2.0f * static_cast<float>(i) / 40.0f;
                const float v = -1.0f + 2.0f * static_cast<float>(j) / 40.0f;
                maxDiff = std::max(maxDiff, std::fabs(evaluateApertureTransmission(u, v, a, &asym, false) -
                                                      evaluateApertureTransmission(u, v, b, &asym, false)));
            }
        }
        CHECK(maxDiff < 1e-4f);
    }
}

// Front-focus 180-degree bokeh flip: T_fg(u, v) == T_bg(-u, -v) for every shape and
// custom map, while background (isForeground=false) keeps the canonical orientation.
void testForegroundFlip180AllShapes() {
    // Strongly asymmetric custom map: single dot in upper-right quadrant (+u, +v).
    FloatImage dot(64, 64, PixelF{0.0f, 0.0f, 0.0f, 1.0f});
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            if (std::hypot(x - 46.0f, y - 18.0f) <= 7.0f) dot.at(x, y) = PixelF{1, 1, 1, 1};
        }
    }

    for (ApertureShape shape : kAllShapes) {
        const FloatImage* map = (shape == ApertureShape::CustomMap) ? &dot : nullptr;
        for (float rot : {0.0f, 23.0f, -70.0f}) {
            for (float anam : {0.6f, 1.0f, 2.0f}) {
                IrisParams p = makeBaseParams(shape);
                p.bladeOpening = 0.85f;
                p.bladeSoftness = 0.04f;
                p.rotationDeg = rot;
                p.rotationOnCloseDeg = 35.0f;
                p.anamorphicRatio = anam;
                p.mapAngleDeg = -18.0f;
                p.mapScale = 1.3f;
                for (int j = -8; j <= 8; ++j) {
                    for (int i = -8; i <= 8; ++i) {
                        const float u = 0.125f * static_cast<float>(i);
                        const float v = 0.125f * static_cast<float>(j);
                        const float bg = evaluateApertureTransmission(u, v, p, map, false);
                        const float fgFlip = evaluateApertureTransmission(-u, -v, p, map, true);
                        CHECK_NEAR(bg, fgFlip, 1e-5);
                    }
                }
                const ApertureSampleSet s = generateApertureSamples(96, p, map, true);
                checkSampleSetSanity(s, 96, p, map, true);
            }
        }
    }

    // Background is NOT flipped: custom dot stays in (+u, +v) for bg, moves to (-u, -v) for fg.
    {
        IrisParams p = makeBaseParams(ApertureShape::CustomMap);
        CHECK(evaluateApertureTransmission(0.42f, 0.42f, p, &dot, false) > 0.9f);
        CHECK(evaluateApertureTransmission(-0.42f, -0.42f, p, &dot, false) < 1e-4f);
        CHECK(evaluateApertureTransmission(-0.42f, -0.42f, p, &dot, true) > 0.9f);
        CHECK(evaluateApertureTransmission(0.42f, 0.42f, p, &dot, true) < 1e-4f);

        // Sample centroids mirror about the origin.
        const ApertureSampleSet bg = generateApertureSamples(256, p, &dot, false);
        const ApertureSampleSet fg = generateApertureSamples(256, p, &dot, true);
        double bx = 0, by = 0, fx = 0, fy = 0;
        for (int i = 0; i < bg.count; ++i) {
            bx += bg.offsets[i].x * bg.weights[i];
            by += bg.offsets[i].y * bg.weights[i];
            fx += fg.offsets[i].x * fg.weights[i];
            fy += fg.offsets[i].y * fg.weights[i];
        }
        CHECK(bx > 0.2 && by > 0.2);   // background NOT flipped
        CHECK(fx < -0.2 && fy < -0.2); // foreground flipped 180 deg
        // R2 candidates are not centrally symmetric, so centroids agree to ~1e-3.
        CHECK_NEAR(bx, -fx, 5e-3);
        CHECK_NEAR(by, -fy, 5e-3);
    }

    // Heart background keeps lobes up (+v), cleft open at +v, and tip down (-v).
    {
        IrisParams p = makeBaseParams(ApertureShape::Heart);
        CHECK(evaluateApertureTransmission(0.45f, 0.35f, p, nullptr, false) > 0.5f);
        CHECK(evaluateApertureTransmission(0.0f, 0.72f, p, nullptr, false) < 1e-4f);   // cleft
        CHECK(evaluateApertureTransmission(0.0f, -0.65f, p, nullptr, false) > 0.5f);   // tip
        CHECK(evaluateApertureTransmission(-0.45f, -0.35f, p, nullptr, true) > 0.5f);  // fg lobe
        CHECK(evaluateApertureTransmission(0.0f, 0.72f, p, nullptr, true) > 0.5f);     // fg cleft->tip
    }
}

// Anamorphic squeeze must not be inverted: ratio 2.0 -> taller than wide, 0.5 -> wider,
// and the relative aspect ratio between them is exactly 4x for every procedural shape.
void testAnamorphicOrientation() {
    for (ApertureShape shape : kAllShapes) {
        if (shape == ApertureShape::CustomMap) continue;
        auto aspectRatio = [&](float anam, bool fg) {
            IrisParams p = makeBaseParams(shape);
            p.bladeSoftness = 0.0f;
            p.anamorphicRatio = anam;
            const ApertureSampleSet s = generateApertureSamples(512, p, nullptr, fg);
            double mx = 0.0, my = 0.0;
            for (const Vec2& o : s.offsets) {
                mx = std::max(mx, std::fabs(static_cast<double>(o.x)));
                my = std::max(my, std::fabs(static_cast<double>(o.y)));
            }
            return my / mx;  // > 1 means taller than wide
        };
        for (bool fg : {false, true}) {
            const double rTall = aspectRatio(2.0f, fg);
            const double rWide = aspectRatio(0.5f, fg);
            CHECK(rTall > 1.0);  // ratio 2 -> taller than wide, never inverted
            CHECK(rWide < 1.0);  // ratio 0.5 -> wider than tall
            CHECK_NEAR(rTall / rWide, 4.0, 0.05);
        }
    }
}

// Custom map regressions: aspect-preserving fit for non-square maps, full-pupil R2
// sampling when mapScale > 1 with anamorphic squeeze, malformed / tiny / opaque maps.
void testCustomMapAspectAndSampling() {
    // Base 64x64 map: centered disk radius 20 px.
    FloatImage base(64, 64, PixelF{0.0f, 0.0f, 0.0f, 1.0f});
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            if (std::hypot(x - 31.5f, y - 31.5f) <= 20.0f) base.at(x, y) = PixelF{1, 1, 1, 1};
        }
    }
    // 128x64: same disk padded with black bars left/right; 64x128: padded top/bottom.
    FloatImage wideMap(128, 64, PixelF{0.0f, 0.0f, 0.0f, 1.0f});
    FloatImage tallMap(64, 128, PixelF{0.0f, 0.0f, 0.0f, 1.0f});
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 128; ++x) {
            if (std::hypot(x - 63.5f, y - 31.5f) <= 20.0f) wideMap.at(x, y) = PixelF{1, 1, 1, 1};
        }
    }
    for (int y = 0; y < 128; ++y) {
        for (int x = 0; x < 64; ++x) {
            if (std::hypot(x - 31.5f, y - 63.5f) <= 20.0f) tallMap.at(x, y) = PixelF{1, 1, 1, 1};
        }
    }

    IrisParams p = makeBaseParams(ApertureShape::CustomMap);
    // Disk radius 20 px in a 64 px tall map -> ~0.635 pupil units in BOTH axes for all maps.
    for (const FloatImage* m : {&base, &wideMap, &tallMap}) {
        const float inX = evaluateApertureTransmission(0.55f, 0.0f, p, m, false);
        const float inY = evaluateApertureTransmission(0.0f, 0.55f, p, m, false);
        const float outX = evaluateApertureTransmission(0.72f, 0.0f, p, m, false);
        const float outY = evaluateApertureTransmission(0.0f, 0.72f, p, m, false);
        CHECK_NEAR(inX, 1.0f, 1e-4);
        CHECK_NEAR(inY, 1.0f, 1e-4);
        CHECK_NEAR(outX, 0.0f, 1e-4);
        CHECK_NEAR(outY, 0.0f, 1e-4);
    }
    // Area of the disk is preserved (within 5%) across square / wide / tall maps.
    const double aBase = estimateArea(p, &base, false, 121);
    const double aWide = estimateArea(p, &wideMap, false, 121);
    const double aTall = estimateArea(p, &tallMap, false, 121);
    CHECK_NEAR(aWide / aBase, 1.0, 0.05);
    CHECK_NEAR(aTall / aBase, 1.0, 0.05);

    // Regression: anamorphic=2 with mapScale=2.5 on an all-white map transmits across
    // [-1, 1]^2, so generated samples must not be clipped to |u| <= 0.5.
    {
        FloatImage white(32, 32, PixelF{1.0f, 1.0f, 1.0f, 1.0f});
        IrisParams q = makeBaseParams(ApertureShape::CustomMap);
        q.anamorphicRatio = 2.0f;
        q.mapScale = 2.5f;
        CHECK_NEAR(evaluateApertureTransmission(0.8f, 0.0f, q, &white, false), 1.0f, 1e-4);
        const ApertureSampleSet s = generateApertureSamples(256, q, &white, false);
        checkSampleSetSanity(s, 256, q, &white, false);
        float maxAbsX = 0.0f;
        for (const Vec2& o : s.offsets) maxAbsX = std::max(maxAbsX, std::fabs(o.x));
        CHECK(maxAbsX > 0.9f);
    }

    // Malformed custom map (pixels.size() < w*h): no OOB read; falls back to Round.
    {
        FloatImage malformed;
        malformed.width = 32;
        malformed.height = 32;
        malformed.pixels.resize(1, PixelF{1.0f, 1.0f, 1.0f, 1.0f});
        IrisParams q = makeBaseParams(ApertureShape::CustomMap);
        const float t = evaluateApertureTransmission(0.95f, 0.95f, q, &malformed, false);
        CHECK(std::isfinite(t) && t == 0.0f);  // Round fallback at r=1.34
        CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.0f, q, &malformed, false), 1.0f, 1e-5);
        const ApertureSampleSet s = generateApertureSamples(64, q, &malformed, false);
        checkSampleSetSanity(s, 64, q, &malformed, false);
        CHECK(imageFiniteInUnitRange(renderAperturePreview(24, 24, q, &malformed)));
    }

    // Tiny / strip / opaque / out-of-bounds custom maps.
    {
        IrisParams q = makeBaseParams(ApertureShape::CustomMap);
        const FloatImage oneByOne(1, 1, PixelF{1.0f, 1.0f, 1.0f, 1.0f});
        CHECK_NEAR(evaluateApertureTransmission(0.5f, -0.5f, q, &oneByOne, false), 1.0f, 1e-4);
        CHECK(evaluateApertureTransmission(1.2f, 0.0f, q, &oneByOne, false) == 0.0f);
        const FloatImage stripH(32, 1, PixelF{1.0f, 1.0f, 1.0f, 1.0f});
        const FloatImage stripV(1, 32, PixelF{1.0f, 1.0f, 1.0f, 1.0f});
        for (const FloatImage* m : {&oneByOne, &stripH, &stripV}) {
            checkSampleSetSanity(generateApertureSamples(64, q, m, false), 64, q, m, false);
            checkSampleSetSanity(generateApertureSamples(64, q, m, true), 64, q, m, true);
            CHECK(imageFiniteInUnitRange(renderAperturePreview(32, 32, q, m)));
        }
        const FloatImage opaque(32, 32, PixelF{0.0f, 0.0f, 0.0f, 1.0f});
        const FloatImage zeroAlpha(32, 32, PixelF{1.0f, 1.0f, 1.0f, 0.0f});
        for (const FloatImage* m : {&opaque, &zeroAlpha}) {
            CHECK(evaluateApertureTransmission(0.0f, 0.0f, q, m, false) == 0.0f);
            // Fully opaque map falls back to Round sampling so weights stay valid
            // (transmission under the opaque map is 0, so checkSampleSetSanity's
            // "sample lies in open pupil" check does not apply here).
            const ApertureSampleSet s = generateApertureSamples(64, q, m, false);
            CHECK(s.count == 64);
            double wSum = 0.0;
            for (int i = 0; i < s.count; ++i) {
                const Vec2& o = s.offsets[static_cast<std::size_t>(i)];
                CHECK(std::isfinite(o.x) && std::isfinite(o.y) && std::isfinite(s.weights[i]));
                CHECK(std::fabs(o.x) <= 1.0f && std::fabs(o.y) <= 1.0f);
                CHECK(s.weights[i] > 0.0f);
                wSum += s.weights[i];
            }
            CHECK_NEAR(wSum, 1.0, 1e-4);
        }
        // Out-of-bounds UV always returns 0 (never clamps edge texels into the pupil).
        const FloatImage full(16, 16, PixelF{1.0f, 1.0f, 1.0f, 1.0f});
        CHECK(evaluateApertureTransmission(1.01f, 0.0f, q, &full, false) == 0.0f);
        CHECK(evaluateApertureTransmission(0.0f, -1.01f, q, &full, false) == 0.0f);
    }
}

// Sample count edge cases, signed-overflow regression (sampleCount * 256), determinism.
void testSampleCountSweepAndDeterminism() {
    FloatImage asym(32, 32, PixelF{0.0f, 0.0f, 0.0f, 1.0f});
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            if (std::hypot(x - 20.0f, y - 14.0f) <= 9.0f) asym.at(x, y) = PixelF{1, 1, 1, 1};
        }
    }

    for (ApertureShape shape : kAllShapes) {
        const FloatImage* map = (shape == ApertureShape::CustomMap) ? &asym : nullptr;
        IrisParams p = makeBaseParams(shape);
        p.bladeOpening = 0.8f;
        p.bladeSoftness = 0.05f;
        p.rotationDeg = 17.0f;
        p.anamorphicRatio = 1.6f;

        for (int n : {-5, 0}) {
            const ApertureSampleSet s = generateApertureSamples(n, p, map, false);
            CHECK(s.count == 0 && s.offsets.empty() && s.weights.empty());
        }
        for (int n : {1, 2, 3, 7, 64, 513}) {
            for (bool fg : {false, true}) {
                const ApertureSampleSet a = generateApertureSamples(n, p, map, fg);
                const ApertureSampleSet b = generateApertureSamples(n, p, map, fg);
                checkSampleSetSanity(a, n, p, map, fg);
                CHECK(std::memcmp(a.offsets.data(), b.offsets.data(),
                                  a.offsets.size() * sizeof(Vec2)) == 0);
                CHECK(std::memcmp(a.weights.data(), b.weights.data(),
                                  a.weights.size() * sizeof(float)) == 0);
            }
        }
        // Determinism of transmission & preview.
        const FloatImage pv1 = renderAperturePreview(48, 32, p, map);
        const FloatImage pv2 = renderAperturePreview(48, 32, p, map);
        CHECK(std::memcmp(pv1.pixels.data(), pv2.pixels.data(),
                          pv1.pixels.size() * sizeof(PixelF)) == 0);
    }

    // Regression (UBSan): sampleCount = 2^23 made `sampleCount * 256` overflow int.
    {
        const FloatImage white(8, 8, PixelF{1.0f, 1.0f, 1.0f, 1.0f});
        IrisParams p = makeBaseParams(ApertureShape::CustomMap);
        const int bigN = 1 << 23;
        const ApertureSampleSet s = generateApertureSamples(bigN, p, &white, false);
        CHECK(s.count == bigN);
        CHECK(s.offsets.size() == static_cast<std::size_t>(bigN));
        CHECK(s.weights.size() == static_cast<std::size_t>(bigN));
        CHECK(std::isfinite(s.weights[0]) && std::isfinite(s.weights.back()));
    }
}

// Preview boundary sweep: 0x0, negative, 1x1, 1xN, Nx1, odd sizes across all shapes.
void testPreviewBoundarySweep() {
    FloatImage map(16, 16, PixelF{1.0f, 1.0f, 1.0f, 1.0f});
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 16; ++x) map.at(x, y) = PixelF{0.0f, 0.0f, 0.0f, 1.0f};
    }
    const int dims[][2] = {{0, 0}, {-1, 16}, {16, -1}, {1, 1}, {1, 64}, {64, 1}, {2, 3}, {33, 17}};
    for (ApertureShape shape : kAllShapes) {
        IrisParams p = makeBaseParams(shape);
        p.bladeSoftness = 0.05f;
        p.anamorphicRatio = 1.8f;
        p.rotationDeg = 33.0f;
        const FloatImage* m = (shape == ApertureShape::CustomMap) ? &map : nullptr;
        for (const auto& wh : dims) {
            const FloatImage pv = renderAperturePreview(wh[0], wh[1], p, m);
            if (wh[0] <= 0 || wh[1] <= 0) {
                CHECK(pv.empty());
            } else {
                CHECK(pv.width == wh[0] && pv.height == wh[1]);
                CHECK(imageFiniteInUnitRange(pv));
            }
        }
    }
}

// Every blade count in the supported 3..16 range produces exact N-fold rotational
// symmetry, mirror symmetry, monotonically increasing area, and valid Vogel samples
// (with and without roundness, close-twist, and anamorphic squeeze).
void testAllBladeCounts3To16() {
    float prevArea = 0.0f;
    for (int blades = 3; blades <= 16; ++blades) {
        IrisParams p = makeBaseParams(ApertureShape::Polygon);
        p.blades = blades;
        p.bladeOpening = 0.9f;
        p.bladeSoftness = 0.0f;

        // N-fold rotational + mirror symmetry (probed off exact edge lines).
        const float stepDeg = 360.0f / static_cast<float>(blades);
        for (int k = 1; k <= 5; ++k) {
            const float ang = 0.37f * static_cast<float>(k);
            const float rad = 0.13f * static_cast<float>(k);
            const float x = rad * std::cos(ang);
            const float y = rad * std::sin(ang);
            const float base = evaluateApertureTransmission(x, y, p, nullptr, false);
            const Vec2 rot = rotate2D(x, y, stepDeg);
            CHECK_NEAR(evaluateApertureTransmission(rot.x, rot.y, p, nullptr, false), base, 1e-5);
            CHECK_NEAR(evaluateApertureTransmission(-x, y, p, nullptr, false), base, 1e-5);
        }

        // Area increases monotonically toward the circle (pi * 0.9^2 ~= 2.545) as blades grow.
        const float area = estimateArea(p, nullptr, false, 101);
        CHECK(area > prevArea);
        CHECK(area < 3.14159265f * 0.9f * 0.9f);
        prevArea = area;

        // Vertex at +y always reaches r = opening; apothem along the flat edge is
        // opening * cos(pi / blades).
        const float apothem = 0.9f * std::cos(kPi / static_cast<float>(blades));
        const float edgeAng = kPi * 0.5f + kPi / static_cast<float>(blades);
        CHECK_NEAR(evaluateApertureTransmission(0.0f, 0.89f, p, nullptr, false), 1.0f, 1e-6);
        CHECK_NEAR(evaluateApertureTransmission((apothem - 0.01f) * std::cos(edgeAng),
                                                (apothem - 0.01f) * std::sin(edgeAng),
                                                p, nullptr, false), 1.0f, 1e-6);
        CHECK_NEAR(evaluateApertureTransmission((apothem + 0.01f) * std::cos(edgeAng),
                                                (apothem + 0.01f) * std::sin(edgeAng),
                                                p, nullptr, false), 0.0f, 1e-6);

        // Sample generation stays valid for soft, rounded, twisted, anamorphic irises.
        IrisParams fancy = p;
        fancy.roundness = 0.4f;
        fancy.bladeSoftness = 0.06f;
        fancy.bladeOpening = 0.7f;
        fancy.rotationDeg = 11.0f;
        fancy.rotationOnCloseDeg = -45.0f;
        fancy.anamorphicRatio = 1.8f;
        checkSampleSetSanity(generateApertureSamples(96, fancy, nullptr, false), 96, fancy, nullptr, false);
        checkSampleSetSanity(generateApertureSamples(96, fancy, nullptr, true), 96, fancy, nullptr, true);
    }
}

void testPupilProfileShapedWeights() {
    // Aperture sampling itself ignores pupilProfile; A combines baseW * evaluatePupilEnergy
    // over squeezed uv, then normalizes and adds chief ray for both FG and BG signs.
    const ApertureShape shapes[] = {ApertureShape::Round, ApertureShape::Polygon,
                                    ApertureShape::Heart, ApertureShape::Star};
    FloatImage map(32, 32, {0.0f, 0.0f, 0.0f, 1.0f});
    for (int y = 4; y < 28; ++y)
        for (int x = 6; x < 26; ++x) map.at(x, y) = {1.0f, 1.0f, 1.0f, 1.0f};

    for (ApertureShape shape : shapes) {
        for (float anamorphic : {1.0f, 2.2f, 0.6f}) {
            for (bool useMap : {false, true}) {
                if (useMap && shape != ApertureShape::Heart) continue;
                for (bool fg : {false, true}) {
                    IrisParams base;
                    base.apertureShape = useMap ? ApertureShape::CustomMap : shape;
                    base.blades = 6;
                    base.anamorphicRatio = anamorphic;
                    base.impression = 0.3f;
                    base.rimIntensity = 0.5f;
                    base.onionRings = 0.2f;
                    const FloatImage* mapPtr = useMap ? &map : nullptr;

                    const ApertureSampleSet raw =
                        generateApertureSamples(72, base, mapPtr, fg);
                    IrisParams pNative = base, pSoft = base, pRing = base;
                    pNative.pupilProfile = PupilProfile::Native;
                    pSoft.pupilProfile = PupilProfile::Soft;
                    pRing.pupilProfile = PupilProfile::Ring;
                    // Sample offsets are independent of profile selection.
                    CHECK(raw.offsets.size() ==
                          generateApertureSamples(72, pRing, mapPtr, fg).offsets.size());

                    std::vector<double> wNat(72), wSoft(72), wRing(72);
                    for (int i = 0; i < raw.count; ++i) {
                        const Vec2 uv = raw.offsets[static_cast<size_t>(i)];
                        const float r = std::sqrt(uv.x * uv.x + uv.y * uv.y);
                        const float theta = std::atan2(uv.y, uv.x);
                        const float baseW = raw.weights[static_cast<size_t>(i)];
                        wNat[i] = baseW * evaluatePupilEnergy(r, theta, fg, pNative);
                        wSoft[i] = baseW * evaluatePupilEnergy(r, theta, fg, pSoft);
                        wRing[i] = baseW * evaluatePupilEnergy(r, theta, fg, pRing);

                        const float pr = std::min(1.0f, std::hypot(uv.x, uv.y));
                        const double fSoft = 1.0 - 0.85 * pr * pr;
                        const double fRing = 0.15 + 1.85 * pr * pr * pr * pr;
                        // Within 1e-4: r/theta reconstruction + exp rounding vs direct uv.
                        CHECK_NEAR(wSoft[i], wNat[i] * fSoft, std::max(1.0, wNat[i]) * 1e-4);
                        CHECK_NEAR(wRing[i], wNat[i] * fRing, std::max(1.0, wNat[i]) * 1e-4);
                    }
                    // Profiles must alter relative transmission (not a uniform scale) on
                    // soft/ring shapes where samples span interior and outer pupil.
                    double sNat = 0, sSoft = 0, sRing = 0;
                    for (int i = 0; i < raw.count; ++i) {
                        sNat += wNat[i]; sSoft += wSoft[i]; sRing += wRing[i];
                    }
                    CHECK(sSoft > 0 && sRing > 0);
                    double maxRelSoft = 0.0, maxRelRing = 0.0;
                    for (int i = 0; i < raw.count; ++i) {
                        const double n0 = wNat[i] / sNat;
                        maxRelSoft = std::max(maxRelSoft, std::fabs(wSoft[i] / sSoft / n0 - 1.0));
                        maxRelRing = std::max(maxRelRing, std::fabs(wRing[i] / sRing / n0 - 1.0));
                    }
                    CHECK(maxRelSoft > 0.05);
                    CHECK(maxRelRing > 0.05);
                }
            }
        }
    }
}

}  // namespace

int main() {
    testRound();
    testPolygon();
    testHeart();
    testStar();
    testFlower();
    testCatEye();
    testCustomMap();
    testGenerateSamples();
    testRenderPreview();
    testNonFiniteParamsAndCoords();
    testParamClampingAndBoundaries();
    testRotationWrapAndCloseTwist();
    testForegroundFlip180AllShapes();
    testAnamorphicOrientation();
    testCustomMapAspectAndSampling();
    testSampleCountSweepAndDeterminism();
    testPreviewBoundarySweep();
    testAllBladeCounts3To16();
    testPupilProfileShapedWeights();
    return TEST_SUMMARY("aperture_iris");
}
