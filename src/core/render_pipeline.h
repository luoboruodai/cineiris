#pragma once
// CineIris for After Effects — Main Render Pipeline (Seat 6)
// Public contract (renderIrisFrame, RenderStats) lives in module_interfaces.h.

#include "core/module_interfaces.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace aliris {
namespace detail {

// Hard upper bound on worker threads to avoid oversubscription on high-core hosts.
inline constexpr int kMaxRenderThreads = 16;

// Finite ceiling for sanitized HDR color channels. Far above any physical scene
// luminance (EXR sun ~1e5-1e7) while keeping sums of thousands of taps and float
// products well clear of overflow. Mapping +Inf here (instead of 0) prevents
// over-bright HDR pixels from turning black.
inline constexpr float kMaxFiniteChannel = 1.0e30f;

// Optional thread-count override for deterministic testing / host throttling.
// <= 0 (default) selects automatic hardware-based thread count; > 0 pins the
// worker budget to that value (still clamped to [1, kMaxRenderThreads] and workItems).
inline std::atomic<int>& threadCountOverrideStorage() {
    static std::atomic<int> overrideCount{0};
    return overrideCount;
}

inline void setThreadCountOverride(int numThreads) {
    threadCountOverrideStorage().store(numThreads, std::memory_order_relaxed);
}

inline int threadCountOverride() {
    return threadCountOverrideStorage().load(std::memory_order_relaxed);
}

// Clamp worker count to [1, kMaxRenderThreads] and never exceed the number of
// independent work items. Honors setThreadCountOverride() when > 0.
inline int resolveThreadCount(int workItems) {
    if (workItems <= 1) return 1;
    const int pinned = threadCountOverride();
    if (pinned > 0) {
        return std::max(1, std::min(std::min(pinned, kMaxRenderThreads), workItems));
    }
    const unsigned int hw = std::thread::hardware_concurrency();
    const int capped = static_cast<int>(
        std::clamp(hw == 0u ? 4u : hw, 2u, static_cast<unsigned int>(kMaxRenderThreads)));
    return std::max(1, std::min(capped, workItems));
}

// Joins every worker on scope exit so an exception thrown mid-dispatch can never
// destroy a joinable std::thread (which would call std::terminate).
struct ThreadJoinGuard {
    std::vector<std::thread>& workers;
    ~ThreadJoinGuard() {
        for (std::thread& w : workers) {
            if (w.joinable()) w.join();
        }
    }
};

// Sanitize a single color channel: NaN / negatives / -Inf -> 0; +Inf / huge -> ceiling.
inline float sanitizeChannel(float v) {
    if (!(v > 0.0f)) return 0.0f;  // catches NaN, <= 0, and -Inf
    return (v > kMaxFiniteChannel) ? kMaxFiniteChannel : v;  // catches +Inf
}

// Sanitize alpha into [0, 1]; non-finite -> 0.
inline float sanitizeAlpha(float a) {
    if (!std::isfinite(a)) return 0.0f;
    return std::clamp(a, 0.0f, 1.0f);
}

// Structural buffer check beyond FloatImage::empty(): guards against malformed images
// whose pixel vector is shorter than width * height (prevents OOB reads).
inline bool imageBufferValid(const FloatImage& img) {
    if (img.width <= 0 || img.height <= 0) return false;
    const size_t need = static_cast<size_t>(img.width) * static_cast<size_t>(img.height);
    return img.pixels.size() >= need;
}

// Premultiplied-alpha bilinear sample. Returns {r*a, g*a, b*a, a} with every texel
// sanitized first. Interpolating premultiplied light instead of straight RGBA removes
// dark halos from transparent-black texels and stops RGB hidden in fully transparent
// (a == 0) texels from polluting opaque neighbors. Bit-exact with straight bilinear
// when every texel is opaque (a == 1) and finite.
inline PixelF sampleBilinearPremulRaw(const FloatImage& img, float x, float y) {
    if (!imageBufferValid(img)) return {0.0f, 0.0f, 0.0f, 0.0f};
    const float maxX = static_cast<float>(img.width - 1);
    const float maxY = static_cast<float>(img.height - 1);
    const float cx = std::clamp(std::isfinite(x) ? x : 0.0f, 0.0f, maxX);
    const float cy = std::clamp(std::isfinite(y) ? y : 0.0f, 0.0f, maxY);

    // Clamp the integer texel index as well: for widths > 2^24, static_cast<float>(width - 1)
    // can round up to `width`, which would otherwise index one texel past the buffer.
    const int x0 = std::clamp(static_cast<int>(std::floor(cx)), 0, img.width - 1);
    const int y0 = std::clamp(static_cast<int>(std::floor(cy)), 0, img.height - 1);
    const int x1 = std::min(x0 + 1, img.width - 1);
    const int y1 = std::min(y0 + 1, img.height - 1);
    const float fx = cx - static_cast<float>(x0);
    const float fy = cy - static_cast<float>(y0);

    auto premulTexel = [](const PixelF& p) -> PixelF {
        const float a = sanitizeAlpha(p.a);
        return {sanitizeChannel(p.r) * a, sanitizeChannel(p.g) * a,
                sanitizeChannel(p.b) * a, a};
    };
    const PixelF p00 = premulTexel(img.at(x0, y0));
    const PixelF p10 = premulTexel(img.at(x1, y0));
    const PixelF p01 = premulTexel(img.at(x0, y1));
    const PixelF p11 = premulTexel(img.at(x1, y1));

    auto bilerp = [&](float c00, float c10, float c01, float c11) {
        const float top = c00 + (c10 - c00) * fx;
        const float bot = c01 + (c11 - c01) * fx;
        return top + (bot - top) * fy;
    };
    return {bilerp(p00.r, p10.r, p01.r, p11.r), bilerp(p00.g, p10.g, p01.g, p11.g),
            bilerp(p00.b, p10.b, p01.b, p11.b), bilerp(p00.a, p10.a, p01.a, p11.a)};
}

// Straight-alpha view of sampleBilinearPremulRaw: un-premultiplies RGB by the
// interpolated alpha so downstream premultiplied accumulators (weight * a * rgb)
// recover the exact premultiplied light. Zero alpha yields zero RGB (no fringe).
inline PixelF sampleBilinearPremul(const FloatImage& img, float x, float y) {
    const PixelF p = sampleBilinearPremulRaw(img, x, y);
    if (!(p.a > 0.0f)) return {0, 0, 0, 0};
    return {sanitizeChannel(p.r / p.a), sanitizeChannel(p.g / p.a),
            sanitizeChannel(p.b / p.a), p.a};
}

// Execute fn(begin, end) over [0, count) split into `numThreads` disjoint chunks.
// Exceptions from any chunk are captured and rethrown on the calling thread after
// all workers join; if thread creation itself throws, the main thread runs every
// unscheduled chunk so no work is silently dropped.
template <typename Fn>
void parallelForChunks(int count, int numThreads, Fn&& fn) {
    if (count <= 0) return;
    const int threads = std::clamp(numThreads, 1, std::min(count, kMaxRenderThreads));
    if (threads <= 1) {
        fn(0, count);
        return;
    }

    std::mutex errMutex;
    std::exception_ptr firstError;
    auto runChunk = [&](int begin, int end) {
        if (begin >= end) return;
        try {
            fn(begin, end);
        } catch (...) {
            std::lock_guard<std::mutex> lock(errMutex);
            if (!firstError) firstError = std::current_exception();
        }
    };

    std::vector<std::thread> workers;
    ThreadJoinGuard joinGuard{workers};
    try {
        workers.reserve(static_cast<size_t>(threads - 1));
    } catch (...) {
        runChunk(0, count);
        if (firstError) std::rethrow_exception(firstError);
        return;
    }

    const int mainEnd = count / threads;
    int nextUnscheduled = mainEnd;
    try {
        for (int t = 1; t < threads; ++t) {
            const int begin = static_cast<int>((static_cast<int64_t>(count) * t) / threads);
            const int end = static_cast<int>((static_cast<int64_t>(count) * (t + 1)) / threads);
            if (begin < end) {
                workers.emplace_back([&runChunk, begin, end]() { runChunk(begin, end); });
            }
            nextUnscheduled = end;
        }
    } catch (...) {
        runChunk(0, mainEnd);
        runChunk(nextUnscheduled, count);
        for (std::thread& w : workers) w.join();
        if (firstError) std::rethrow_exception(firstError);
        return;
    }

    runChunk(0, mainEnd);
    for (std::thread& w : workers) w.join();
    if (firstError) std::rethrow_exception(firstError);
}

}  // namespace detail
}  // namespace aliris
