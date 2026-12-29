#pragma once
// CineIris — Shared lightweight test harness (Master-owned contract)
// Used by tests/test_*.cpp across all swarm seats. No external test framework needed.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "core/iris_types.h"

namespace aliris_test {

inline int& failureCount() {
    static int failures = 0;
    return failures;
}

inline int& checkCount() {
    static int checks = 0;
    return checks;
}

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

// Synthetic scene: sharp black background + grid of bright point lights (for bokeh shape inspection).
inline aliris::FloatImage makePointLightGrid(int w, int h, int spacing = 24, float intensity = 4.0f) {
    aliris::FloatImage img(w, h, {0.02f, 0.02f, 0.03f, 1.0f});
    for (int y = spacing / 2; y < h; y += spacing) {
        for (int x = spacing / 2; x < w; x += spacing) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (img.inBounds(x + dx, y + dy)) {
                        float falloff = (dx == 0 && dy == 0) ? 1.0f : 0.5f;
                        img.at(x + dx, y + dy) = {intensity * falloff, intensity * falloff, intensity * falloff, 1.0f};
                    }
                }
            }
        }
    }
    return img;
}

// Synthetic scene: horizontal depth ramp (0..1 encoded in RGB gray).
inline aliris::FloatImage makeHorizontalDepthRamp(int w, int h, bool invert = false) {
    aliris::FloatImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float t = (w > 1) ? static_cast<float>(x) / static_cast<float>(w - 1) : 0.5f;
            if (invert) t = 1.0f - t;
            img.at(x, y) = {t, t, t, 1.0f};
        }
    }
    return img;
}

// Synthetic scene: sharp foreground rectangle over textured background.
inline aliris::FloatImage makeForegroundSilhouette(int w, int h) {
    aliris::FloatImage img(w, h, {0.15f, 0.35f, 0.65f, 1.0f});
    const int x0 = w / 4, x1 = 3 * w / 4;
    const int y0 = h / 4, y1 = 3 * h / 4;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (img.inBounds(x, y)) img.at(x, y) = {0.9f, 0.25f, 0.15f, 1.0f};
        }
    }
    return img;
}

inline float averageLuminance(const aliris::FloatImage& img) {
    if (img.empty()) return 0.0f;
    double sum = 0.0;
    for (const auto& p : img.pixels) {
        sum += 0.2126 * p.r + 0.7152 * p.g + 0.0722 * p.b;
    }
    return static_cast<float>(sum / static_cast<double>(img.pixels.size()));
}

inline bool allFinite(const aliris::FloatImage& img) {
    for (const auto& p : img.pixels) {
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b) || !std::isfinite(p.a)) {
            return false;
        }
    }
    return true;
}

}  // namespace aliris_test
