// KinoLens v2 — Squad D unit tests & benchmarks for applyFilmFinish.
// Self-contained harness (no tests/test_helpers.h dependency).

#include "core/film_finish.h"
#include "core/render_pipeline.h"  // detail::setThreadCountOverride (header-only)

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#if defined(_WIN32)
#include <malloc.h>
#endif

#ifndef __has_feature
#define __has_feature(x) 0
#endif
#include <cstring>
#include <limits>
#include <new>
#include <numeric>
#include <vector>

// ---------------------------------------------------------------------------
// Global allocation counter (used only around zero-bypass calls).
// ---------------------------------------------------------------------------
namespace {
std::atomic<bool> g_trackAlloc{false};
std::atomic<long long> g_allocCalls{0};
std::atomic<long long> g_allocBytes{0};
}  // namespace

void* operator new(std::size_t size) {
    if (g_trackAlloc.load(std::memory_order_relaxed)) {
        g_allocCalls.fetch_add(1, std::memory_order_relaxed);
        g_allocBytes.fetch_add(static_cast<long long>(size), std::memory_order_relaxed);
    }
    void* p = std::malloc(size ? size : 1);
    if (!p) throw std::bad_alloc();
    return p;
}

void* operator new[](std::size_t size) {
    if (g_trackAlloc.load(std::memory_order_relaxed)) {
        g_allocCalls.fetch_add(1, std::memory_order_relaxed);
        g_allocBytes.fetch_add(static_cast<long long>(size), std::memory_order_relaxed);
    }
    void* p = std::malloc(size ? size : 1);
    if (!p) throw std::bad_alloc();
    return p;
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    return std::malloc(size ? size : 1);
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    return std::malloc(size ? size : 1);
}
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }

void* operator new(std::size_t size, std::align_val_t align) {
#if defined(_WIN32)
    void* p = _aligned_malloc(size ? size : 1, static_cast<std::size_t>(align));
    if (!p) throw std::bad_alloc();
    return p;
#else
    void* p = nullptr;
    if (posix_memalign(&p, static_cast<std::size_t>(align), size ? size : 1) != 0) {
        throw std::bad_alloc();
    }
    return p;
#endif
}
void operator delete(void* p, std::align_val_t) noexcept {
#if defined(_WIN32)
    _aligned_free(p);
#else
    std::free(p);
#endif
}
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { operator delete(p, std::align_val_t(1)); }
void* operator new[](std::size_t size, std::align_val_t align) {
    return operator new(size, align);
}
void operator delete[](void* p, std::align_val_t align) noexcept {
    operator delete(p, align);
}

// ---------------------------------------------------------------------------
// Lightweight CHECK harness
// ---------------------------------------------------------------------------
namespace {

int g_checks = 0;
int g_failures = 0;
int g_testCases = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++g_checks;                                                                    \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::fprintf(stderr, "[FAIL] %s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
        }                                                                              \
    } while (0)

#define CHECK_NEAR(actual, expected, tol)                                              \
    do {                                                                               \
        ++g_checks;                                                                    \
        double _a = static_cast<double>(actual);                                       \
        double _e = static_cast<double>(expected);                                     \
        double _t = static_cast<double>(tol);                                          \
        if (!(std::fabs(_a - _e) <= _t)) {                                             \
            ++g_failures;                                                              \
            std::fprintf(stderr,                                                       \
                         "[FAIL] %s:%d: CHECK_NEAR(%s=%.8f, %s=%.8f, tol=%.8f)\n",      \
                         __FILE__, __LINE__, #actual, _a, #expected, _e, _t);          \
        }                                                                              \
    } while (0)

using aliris::BarsAspect;
using aliris::FloatImage;
using aliris::IrisParams;
using aliris::PixelF;
using aliris::RenderContext;

bool bitExact(const FloatImage& a, const FloatImage& b) {
    return a.width == b.width && a.height == b.height &&
           (a.pixels.empty() ||
            std::memcmp(a.pixels.data(), b.pixels.data(),
                        a.pixels.size() * sizeof(PixelF)) == 0);
}

bool pixelBitEqual(const PixelF& a, const PixelF& b) {
    return std::memcmp(&a, &b, sizeof(PixelF)) == 0;
}

struct AllocSnapshot {
    long long calls = 0;
    long long bytes = 0;
};

AllocSnapshot measureDisabledAllocs(const FloatImage& src, const IrisParams& params,
                                    const RenderContext& ctx, FloatImage& dstOut) {
    dstOut = src;
    g_allocCalls.store(0, std::memory_order_relaxed);
    g_allocBytes.store(0, std::memory_order_relaxed);
    g_trackAlloc.store(true, std::memory_order_relaxed);
    aliris::applyFilmFinish(dstOut, params, ctx);
    g_trackAlloc.store(false, std::memory_order_relaxed);
    AllocSnapshot s;
    s.calls = g_allocCalls.load(std::memory_order_relaxed);
    s.bytes = g_allocBytes.load(std::memory_order_relaxed);
    return s;
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

void testDisabledBypass() {
    ++g_testCases;
    std::printf("[TEST] Disabled bypass (0 bytes, bit-exact)\n");
    FloatImage img(97, 63, {0.37f, -0.2f, 4.5f, 0.8f});
    // Include special float bit patterns (NaN, -0.0, Inf) to prove untouched image.
    img.pixels[5].r = std::numeric_limits<float>::quiet_NaN();
    img.pixels[6].g = -0.0f;
    img.pixels[7].b = std::numeric_limits<float>::infinity();
    img.pixels[8].a = 0.0f;

    RenderContext ctx;
    ctx.pixelAspect = 2.0f;
    ctx.randomSeed = 12345u;

    FloatImage out;
    IrisParams p;  // defaults: all film knobs off
    AllocSnapshot s = measureDisabledAllocs(img, p, ctx, out);
    CHECK(s.calls == 0);
    CHECK(s.bytes == 0);
    CHECK(bitExact(img, out));

    // Negative amounts and NaN knobs sanitize to off -> still zero-allocation bypass.
    IrisParams neg = p;
    neg.halationAmount = -0.5f;
    neg.grainAmount = -1.0f;
    neg.rolloff = -0.2f;
    neg.blackPoint = 0.0f;
    neg.barsAspect = BarsAspect::Off;
    s = measureDisabledAllocs(img, neg, ctx, out);
    CHECK(s.calls == 0 && s.bytes == 0);
    CHECK(bitExact(img, out));

    IrisParams nanP = p;
    nanP.halationAmount = std::numeric_limits<float>::quiet_NaN();
    nanP.grainAmount = std::numeric_limits<float>::infinity();
    nanP.rolloff = -std::numeric_limits<float>::infinity();
    nanP.blackPoint = std::numeric_limits<float>::quiet_NaN();
    s = measureDisabledAllocs(img, nanP, ctx, out);
    CHECK(s.calls == 0 && s.bytes == 0);
    CHECK(bitExact(img, out));
}

void testHalation() {
    ++g_testCases;
    std::printf("[TEST] Film halation (fringe outside core, uniform & alpha=0 no halo)\n");
    IrisParams p;
    p.halationAmount = 0.8f;
    p.halationRadiusPx = 8.0f;

    // Uniform opaque bright field has zero halo -> bit-exact.
    FloatImage uniform(96, 80, {2.0f, 2.0f, 2.0f, 1.0f});
    FloatImage uOut = uniform;
    aliris::applyFilmFinish(uOut, p, RenderContext{});
    CHECK(bitExact(uniform, uOut));

    // Bright core surrounded by dark 0.2 field.
    FloatImage img(96, 80, {0.2f, 0.2f, 0.2f, 1.0f});
    for (int y = 34; y <= 45; ++y) {
        for (int x = 40; x <= 55; ++x) {
            img.at(x, y) = {4.0f, 4.0f, 4.0f, 1.0f};
        }
    }
    FloatImage out = img;
    aliris::applyFilmFinish(out, p, RenderContext{});

    // Outside core, 3 px right of core edge (x=58, y=40): halo present, red-weighted.
    const PixelF bg = img.at(58, 40);
    const PixelF haloP = out.at(58, 40);
    const float dR = haloP.r - bg.r;
    const float dG = haloP.g - bg.g;
    const float dB = haloP.b - bg.b;
    CHECK(dR > 0.01f);
    CHECK(dR > dG && dG > dB);
    CHECK_NEAR(dG / std::max(dR, 1e-6f), 0.24f, 0.01);
    CHECK_NEAR(dB / std::max(dR, 1e-6f), 0.06f, 0.01);

    // Far corner outside 2r support is untouched; core interior stays >= original.
    CHECK(out.at(2, 2).r == bg.r && out.at(2, 2).g == bg.g);
    CHECK(out.at(48, 40).r >= img.at(48, 40).r);
    for (size_t i = 0; i < out.pixels.size(); ++i) {
        if (out.pixels[i].a != img.pixels[i].a) {
            CHECK(false);
            break;
        }
    }
    CHECK(true);  // alpha preserved loop completed

    // Transparent bright block (alpha=0) emits no halation light.
    FloatImage hidden(64, 64, {0.2f, 0.2f, 0.2f, 1.0f});
    for (int y = 24; y < 40; ++y) {
        for (int x = 24; x < 40; ++x) hidden.at(x, y) = {30.0f, 30.0f, 30.0f, 0.0f};
    }
    FloatImage hOut = hidden;
    IrisParams hp;
    hp.halationAmount = 1.0f;
    hp.halationRadiusPx = 6.0f;
    aliris::applyFilmFinish(hOut, hp, RenderContext{});
    CHECK(bitExact(hidden, hOut));
}

void testBlackPointAndRolloff() {
    ++g_testCases;
    std::printf("[TEST] Black point pedestal/white anchor & rolloff shoulder\n");
    FloatImage img(4, 1);
    img.at(0, 0) = {1.0f, 1.0f, 1.0f, 1.0f};
    img.at(1, 0) = {0.525f, 0.05f, 0.2f, 1.0f};
    img.at(2, 0) = {0.0f, 0.0f, 0.0f, 1.0f};
    img.at(3, 0) = {0.75f, 0.75f, 0.75f, 1.0f};

    IrisParams pos;
    pos.blackPoint = 0.05f;
    FloatImage pOut = img;
    aliris::applyFilmFinish(pOut, pos, RenderContext{});
    CHECK(pOut.at(0, 0).r == 1.0f && pOut.at(0, 0).g == 1.0f && pOut.at(0, 0).b == 1.0f);
    CHECK(pOut.at(2, 0).r == 0.0f);
    CHECK_NEAR(pOut.at(1, 0).r, (0.525 - 0.05) / 0.95, 1e-5);
    CHECK(pOut.at(1, 0).g == 0.0f);  // 0.05 pedestal maps to 0
    CHECK(pOut.at(2, 0).a == 1.0f && pOut.at(3, 0).a == 1.0f);

    IrisParams neg;
    neg.blackPoint = -0.05f;
    FloatImage nOut = img;
    aliris::applyFilmFinish(nOut, neg, RenderContext{});
    CHECK(nOut.at(0, 0).r == 1.0f);  // white still anchored for negative b
    CHECK_NEAR(nOut.at(2, 0).r, 0.05 / 1.05, 1e-5);  // negative lifts black

    // Rolloff shoulder: monotonic for Y > 0.75, unit asymptote at strength 1, knee continuous.
    const int N = 2000;
    FloatImage ramp(N, 1);
    std::vector<double> expectedY(static_cast<size_t>(N));
    for (int i = 0; i < N; ++i) {
        // Geometric spacing from 0.5 up to 500 to cover below-knee, knee, and far HDR tail.
        const double y = 0.5 * std::pow(1000.0, static_cast<double>(i) / (N - 1));
        ramp.at(i, 0) = {static_cast<float>(y), static_cast<float>(y * 0.5),
                         static_cast<float>(y * 0.25), 1.0f};
    }
    IrisParams r;
    r.rolloff = 1.0f;
    FloatImage rOut = ramp;
    aliris::applyFilmFinish(rOut, r, RenderContext{});

    double prevY = -1.0;
    bool monotonic = true;
    for (int i = 0; i < N; ++i) {
        const PixelF& p = rOut.at(i, 0);
        const double Y = 0.2126 * p.r + 0.7152 * p.g + 0.0722 * p.b;
        const double inY = static_cast<double>(ramp.at(i, 0).r);
        if (!(Y > prevY)) monotonic = false;
        prevY = Y;
        if (inY <= 0.75 + 1e-4) {
            CHECK_NEAR(p.r, ramp.at(i, 0).r, 1e-6);
        }
        // Hue preservation: scale is uniform across channels.
        CHECK_NEAR(static_cast<double>(p.g) / static_cast<double>(p.r), 0.5, 1e-4);
    }
    CHECK(monotonic);
    CHECK(prevY < 1.0 + 1e-6);
    CHECK(prevY > 0.99);  // near asymptote 1.0 at Y = 500

    // Zero rolloff skips completely (HDR above knee untouched).
    IrisParams r0;
    r0.rolloff = 0.0f;
    FloatImage r0Out = ramp;
    aliris::applyFilmFinish(r0Out, r0, RenderContext{});
    CHECK(bitExact(ramp, r0Out));
}

void computeGrainStats(const FloatImage& out, float base, double& meanDelta,
                       double& rmsDelta, double& stdDelta) {
    const size_t n = out.pixels.size();
    double sum = 0.0, sumSq = 0.0;
    for (const PixelF& p : out.pixels) {
        const double d = (static_cast<double>(p.r) + static_cast<double>(p.g) +
                          static_cast<double>(p.b)) / 3.0 - static_cast<double>(base);
        sum += d;
        sumSq += d * d;
    }
    meanDelta = sum / static_cast<double>(n);
    rmsDelta = std::sqrt(sumSq / static_cast<double>(n));
    stdDelta = std::sqrt(std::max(0.0, sumSq / static_cast<double>(n) - meanDelta * meanDelta));
}

void testGrain() {
    ++g_testCases;
    std::printf("[TEST] Film grain RMS, chroma endpoints, seeds & floor\n");
    const int W = 512, H = 512;
    FloatImage gray(W, H, {0.5f, 0.5f, 0.5f, 1.0f});

    IrisParams p;
    p.grainAmount = 0.05f;
    p.grainSizePx = 1.5f;
    p.grainChroma = 0.0f;

    FloatImage mono = gray;
    aliris::applyFilmFinish(mono, p, RenderContext{});
    double meanD = 0, rmsD = 0, stdD = 0;
    computeGrainStats(mono, 0.5, meanD, rmsD, stdD);
    CHECK(rmsD > 0.05 * 0.95 && rmsD < 0.05 * 1.05);
    CHECK(stdD > 0.05 * 0.95 && stdD < 0.05 * 1.05);

    // Chroma = 0 -> monochrome: R, G, B deviations are identical per pixel.
    bool monoExact = true;
    for (const PixelF& q : mono.pixels) {
        if (q.r != q.g || q.g != q.b) monoExact = false;
    }
    CHECK(monoExact);

    // Chroma = 1 -> independent R, G, B grain fields.
    IrisParams pc = p;
    pc.grainChroma = 1.0f;
    FloatImage chroma1 = gray;
    aliris::applyFilmFinish(chroma1, pc, RenderContext{});

    auto corrRG = [](const FloatImage& im) {
        double sr = 0, sg = 0, srr = 0, sgg = 0, srg = 0;
        const double n = static_cast<double>(im.pixels.size());
        for (const PixelF& q : im.pixels) {
            const double dr = q.r - 0.5, dg = q.g - 0.5;
            sr += dr; sg += dg; srr += dr * dr; sgg += dg * dg; srg += dr * dg;
        }
        const double cov = srg / n - (sr / n) * (sg / n);
        const double vr = srr / n - (sr / n) * (sr / n);
        const double vg = sgg / n - (sg / n) * (sg / n);
        return cov / std::sqrt(vr * vg);
    };
    const double c0 = corrRG(mono);
    const double c1 = corrRG(chroma1);
    CHECK(std::fabs(c0 - 1.0) < 1e-6);
    CHECK(std::fabs(c1) < 0.05);

    IrisParams pmid = p;
    pmid.grainChroma = 0.15f;
    FloatImage cmid = gray;
    aliris::applyFilmFinish(cmid, pmid, RenderContext{});
    const double cm = corrRG(cmid);
    CHECK(cm > 0.75 && cm < 0.93);

    // Same seed deterministic & bit-exact; different grainSeed or randomSeed changes grain.
    FloatImage seedA1 = gray, seedA2 = gray, seedB = gray, seedR = gray;
    aliris::applyFilmFinish(seedA1, pmid, RenderContext{});
    aliris::applyFilmFinish(seedA2, pmid, RenderContext{});
    CHECK(bitExact(seedA1, seedA2));

    IrisParams pSeed2 = pmid;
    pSeed2.grainSeed = 2;
    aliris::applyFilmFinish(seedB, pSeed2, RenderContext{});
    CHECK(!bitExact(seedA1, seedB));

    RenderContext ctxOtherSeed;
    ctxOtherSeed.randomSeed = 0x55AA11u;
    aliris::applyFilmFinish(seedR, pmid, ctxOtherSeed);
    CHECK(!bitExact(seedA1, seedR));

    // Grain signal floor: RGB never negative even on dim pixels with strong grain.
    FloatImage dark(64, 64, {0.02f, 0.05f, 0.1f, 1.0f});
    IrisParams strong;
    strong.grainAmount = 0.2f;
    strong.grainSizePx = 1.0f;
    strong.grainChroma = 1.0f;
    aliris::applyFilmFinish(dark, strong, RenderContext{});
    bool nonNeg = true;
    for (const PixelF& q : dark.pixels) {
        if (q.r < 0.0f || q.g < 0.0f || q.b < 0.0f) nonNeg = false;
        if (q.a != 1.0f) nonNeg = false;
    }
    CHECK(nonNeg);
}

double expectedBarCoverage(int y, int w, int h, double aspectA, const RenderContext& ctx) {
    float pa = ctx.pixelAspect;
    if (!std::isfinite(pa) || pa <= 0.0f) pa = 1.0f;
    float ds = ctx.downsampleAspect;
    if (!std::isfinite(ds) || ds <= 0.0f) ds = 1.0f;
    const double a = static_cast<double>(pa) * static_cast<double>(ds);
    const double ah = std::min(static_cast<double>(h), static_cast<double>(w) * a / aspectA);
    const double t = (static_cast<double>(h) - ah) * 0.5;
    const double cov = std::min(static_cast<double>(y) + 1.0, t + ah) - std::max(static_cast<double>(y), t);
    return std::clamp(cov, 0.0, 1.0);
}

void verifyBarsAgainstContext(const FloatImage& orig, const FloatImage& out,
                              double aspectA, const RenderContext& ctx) {
    for (int y = 0; y < out.height; ++y) {
        const double cov = expectedBarCoverage(y, out.width, out.height, aspectA, ctx);
        for (int x = 0; x < out.width; x += 7) {
            const PixelF& o = orig.at(x, y);
            const PixelF& q = out.at(x, y);
            CHECK_NEAR(q.r, static_cast<double>(o.r) * cov, 1e-5);
            CHECK_NEAR(q.g, static_cast<double>(o.g) * cov, 1e-5);
            CHECK_NEAR(q.b, static_cast<double>(o.b) * cov, 1e-5);
            CHECK(q.a == o.a);
        }
    }
}

void testBars() {
    ++g_testCases;
    std::printf("[TEST] Letterbox exact coverage (2.39, odd heights, custom, PAR)\n");
    FloatImage img(640, 360, {0.8f, 0.6f, 0.4f, 1.0f});
    IrisParams p;
    p.barsAspect = BarsAspect::Scope239;
    RenderContext ctx;
    ctx.pixelAspect = 1.0f;

    FloatImage out = img;
    aliris::applyFilmFinish(out, p, ctx);

    int blackTop = 0, blackBottom = 0, partial = 0;
    for (int y = 0; y < 360; ++y) {
        const PixelF& q = out.at(320, y);
        CHECK(q.a == 1.0f);
        if (q.r == 0.0f && q.g == 0.0f && q.b == 0.0f) {
            if (y < 180) ++blackTop; else ++blackBottom;
        } else if (q.r < img.at(320, y).r - 1e-5f || q.g < img.at(320, y).g - 1e-5f) {
            ++partial;
        }
    }
    CHECK(blackTop == 46);
    CHECK(blackBottom == 46);
    CHECK(partial == 2);
    CHECK(out.at(320, 46).r > 0.0f && out.at(320, 46).r < img.at(320, 46).r);
    CHECK(out.at(320, 313).r > 0.0f && out.at(320, 313).r < img.at(320, 313).r);
    CHECK(out.at(320, 47).r == img.at(320, 47).r);
    CHECK(out.at(320, 312).r == img.at(320, 312).r);
    verifyBarsAgainstContext(img, out, 2.39, ctx);

    // Odd height + PAR != 1 and downsampleAspect scaling.
    FloatImage odd(641, 359, {1.1f, 0.9f, 0.7f, 0.85f});
    RenderContext parCtx;
    parCtx.pixelAspect = 2.0f;
    parCtx.downsampleAspect = 0.75f;
    IrisParams p2;
    p2.barsAspect = BarsAspect::Ultra276;
    FloatImage oddOut = odd;
    aliris::applyFilmFinish(oddOut, p2, parCtx);
    verifyBarsAgainstContext(odd, oddOut, 2.76, parCtx);

    // Invalid / nonfinite downsampleAspect falls back to factor 1.
    parCtx.downsampleAspect = std::numeric_limits<float>::quiet_NaN();
    FloatImage nanDsOut = odd;
    aliris::applyFilmFinish(nanDsOut, p2, parCtx);
    RenderContext dsOne = parCtx;
    dsOne.downsampleAspect = 1.0f;
    verifyBarsAgainstContext(odd, nanDsOut, 2.76, dsOne);

    // Custom aspect & clamp of active height to H (no bars when custom aspect narrower than H/W).
    IrisParams pc;
    pc.barsAspect = BarsAspect::Custom;
    pc.customAspect = 1.2f;
    RenderContext sq;
    sq.pixelAspect = 1.0f;
    FloatImage customOut = odd;
    aliris::applyFilmFinish(customOut, pc, sq);
    verifyBarsAgainstContext(odd, customOut, 1.2, sq);

    // 1x1 and narrow frames with bars: no crash, alpha intact.
    FloatImage tiny(1, 3, {0.9f, 0.5f, 0.2f, 1.0f});
    IrisParams toff = pc;
    toff.customAspect = 2.39f;
    aliris::applyFilmFinish(tiny, toff, sq);
    for (const PixelF& q : tiny.pixels) CHECK(q.a == 1.0f);
}

void testAlphaZeroAndPreservation() {
    ++g_testCases;
    std::printf("[TEST] Alpha preservation, alpha=0 hidden-RGB untouched & non-emission\n");
    const int W = 80, H = 60;
    FloatImage img(W, H);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const bool transBorder = (x < 8 || y < 5 || x >= W - 4 || y >= H - 6);
            const float a = transBorder ? 0.0f : ((x % 11 == 0) ? 0.5f : 1.0f);
            img.at(x, y) = {7.3f, 2.9f, 5.1f, a};
        }
    }
    // Bright opaque core next to transparent border so halo crosses into alpha=0 rows.
    for (int y = 6; y < 30; ++y) {
        for (int x = 8; x < 28; ++x) img.at(x, y) = {5.0f, 5.0f, 5.0f, 1.0f};
    }

    IrisParams p;
    p.halationAmount = 1.0f;
    p.halationRadiusPx = 12.0f;
    p.grainAmount = 0.06f;
    p.rolloff = 0.9f;
    p.blackPoint = 0.03f;
    p.barsAspect = BarsAspect::Scope239;

    FloatImage out = img;
    aliris::applyFilmFinish(out, p, RenderContext{});

    int alphaZeroChecked = 0;
    for (size_t i = 0; i < img.pixels.size(); ++i) {
        if (img.pixels[i].a == 0.0f) {
            ++alphaZeroChecked;
            CHECK(pixelBitEqual(out.pixels[i], img.pixels[i]));
        } else {
            CHECK(out.pixels[i].a == img.pixels[i].a);  // alpha bit-exact
        }
    }
    CHECK(alphaZeroChecked > 500);
}

FloatImage makeComplexImage(int w, int h, uint32_t seed) {
    FloatImage img(w, h);
    uint32_t s = seed;
    auto nextRand = [&]() -> float {
        s = s * 1664525u + 1013904223u;
        return static_cast<float>((s >> 8) & 0xFFFFFFu) / 16777216.0f;
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float a = nextRand();
            if ((x + y) % 7 == 0) a = 0.0f;
            else if ((x * 3 + y) % 5 == 0) a = 0.4f;
            else a = 1.0f;
            img.at(x, y) = {nextRand() * 4.0f, nextRand() * 2.5f, nextRand() * 1.5f, a};
        }
    }
    return img;
}

void testShapesAndThreads() {
    ++g_testCases;
    std::printf("[TEST] Dimensions (1xN, odd, 641x359) & 1/4/8/auto thread bit-identity\n");
    IrisParams p;
    p.halationAmount = 0.7f;
    p.halationRadiusPx = 5.5f;
    p.grainAmount = 0.05f;
    p.grainSizePx = 2.3f;
    p.grainChroma = 0.4f;
    p.blackPoint = -0.03f;
    p.rolloff = 0.8f;
    p.barsAspect = BarsAspect::Custom;
    p.customAspect = 2.15f;

    RenderContext ctx;
    ctx.pixelAspect = 1.4f;
    ctx.downsampleAspect = 0.8f;

    const int sizes[][2] = {{1, 1}, {1, 137}, {89, 1}, {3, 5}, {17, 19}, {127, 73}, {641, 359}};
    const size_t numSizes = sizeof(sizes) / sizeof(sizes[0]);

    aliris::detail::setThreadCountOverride(1);
    for (size_t s = 0; s < numSizes; ++s) {
        FloatImage base = makeComplexImage(sizes[s][0], sizes[s][1], 1000u + static_cast<uint32_t>(s));
        FloatImage ref = base;
        aliris::applyFilmFinish(ref, p, ctx);

        bool allFiniteAlpha = true;
        for (size_t i = 0; i < ref.pixels.size(); ++i) {
            if (!std::isfinite(ref.pixels[i].r) || !std::isfinite(ref.pixels[i].g) ||
                !std::isfinite(ref.pixels[i].b) || ref.pixels[i].a != base.pixels[i].a) {
                allFiniteAlpha = false;
            }
        }
        CHECK(allFiniteAlpha);

        for (int threads : {4, 8, 0, 1}) {
            aliris::detail::setThreadCountOverride(threads);
            FloatImage cand = base;
            aliris::applyFilmFinish(cand, p, ctx);
            CHECK(bitExact(ref, cand));
        }
    }
    aliris::detail::setThreadCountOverride(0);
}

void testSanitizeKnobs() {
    ++g_testCases;
    std::printf("[TEST] NaN/Inf and out-of-range knob sanitization\n");
    FloatImage img = makeComplexImage(128, 96, 77u);
    RenderContext ctx;

    // Active amounts paired with NaN companion knobs -> companion defaults.
    IrisParams nanComp;
    nanComp.halationAmount = 0.5f;
    nanComp.halationRadiusPx = std::numeric_limits<float>::quiet_NaN();
    nanComp.grainAmount = 0.04f;
    nanComp.grainSizePx = std::numeric_limits<float>::infinity();
    nanComp.grainChroma = -std::numeric_limits<float>::infinity();
    nanComp.rolloff = 0.3f;
    nanComp.blackPoint = std::numeric_limits<float>::quiet_NaN();

    IrisParams refComp = nanComp;
    refComp.halationRadiusPx = 6.0f;
    refComp.grainSizePx = 1.5f;
    refComp.grainChroma = 0.15f;
    refComp.blackPoint = 0.0f;

    FloatImage a = img, b = img;
    aliris::applyFilmFinish(a, nanComp, ctx);
    aliris::applyFilmFinish(b, refComp, ctx);
    CHECK(bitExact(a, b));

    // Out-of-range finite knobs clamp to documented range.
    IrisParams clampMe;
    clampMe.halationAmount = 9.0f;
    clampMe.halationRadiusPx = 999.0f;
    clampMe.grainAmount = 2.0f;
    clampMe.grainSizePx = -4.0f;
    clampMe.grainChroma = 5.0f;
    clampMe.rolloff = 3.0f;
    clampMe.blackPoint = 0.5f;  // also tests b < 1 protection
    clampMe.barsAspect = BarsAspect::Custom;
    clampMe.customAspect = 99.0f;

    IrisParams refClamp;
    refClamp.halationAmount = 1.0f;
    refClamp.halationRadiusPx = 64.0f;
    refClamp.grainAmount = 0.2f;
    refClamp.grainSizePx = 0.25f;  // core lower floor is 0.25 buffer px (downsampled)
    refClamp.grainChroma = 1.0f;
    refClamp.rolloff = 1.0f;
    refClamp.blackPoint = 0.1f;
    refClamp.barsAspect = BarsAspect::Custom;
    refClamp.customAspect = 4.0f;

    a = img; b = img;
    aliris::applyFilmFinish(a, clampMe, ctx);
    aliris::applyFilmFinish(b, refClamp, ctx);
    CHECK(bitExact(a, b));

    // NaN customAspect -> default 2.39; unknown bars enum -> Off bypass.
    IrisParams nanCustom;
    nanCustom.barsAspect = BarsAspect::Custom;
    nanCustom.customAspect = std::numeric_limits<float>::quiet_NaN();
    IrisParams defCustom;
    defCustom.barsAspect = BarsAspect::Custom;
    defCustom.customAspect = 2.39f;
    a = img; b = img;
    aliris::applyFilmFinish(a, nanCustom, ctx);
    aliris::applyFilmFinish(b, defCustom, ctx);
    CHECK(bitExact(a, b));

    IrisParams badEnum;
    badEnum.barsAspect = static_cast<BarsAspect>(99);
    a = img; b = img;
    aliris::applyFilmFinish(a, badEnum, ctx);
    CHECK(bitExact(a, b));  // b untouched

    // Non-finite input pixels with active stages do not produce NaN outputs (alpha > 0).
    FloatImage badPix(32, 32, {0.5f, 0.5f, 0.5f, 1.0f});
    badPix.at(4, 4).r = std::numeric_limits<float>::quiet_NaN();
    badPix.at(5, 5).g = std::numeric_limits<float>::infinity();
    badPix.at(6, 6).b = -std::numeric_limits<float>::infinity();
    IrisParams mild;
    mild.grainAmount = 0.03f;
    mild.blackPoint = 0.01f;
    mild.rolloff = 0.5f;
    mild.halationAmount = 0.2f;
    aliris::applyFilmFinish(badPix, mild, ctx);
    bool finiteAll = true;
    for (const PixelF& q : badPix.pixels) {
        if (!std::isfinite(q.r) || !std::isfinite(q.g) || !std::isfinite(q.b)) finiteAll = false;
    }
    CHECK(finiteAll);
}

void testDownsampledGrainAndHalation() {
    ++g_testCases;
    std::printf("[TEST] Downsampled grainSizePx=0.375 & halationRadiusPx=0.25 floor\n");
    RenderContext ctx;
    ctx.downsampleAspect = 0.5f;

    // Grain: 0.375 is respected as-is (not clamped to 1.0) and deterministic.
    FloatImage gray(320, 200, {0.5f, 0.5f, 0.5f, 1.0f});
    IrisParams pg;
    pg.grainAmount = 0.06f;
    pg.grainSizePx = 0.375f;

    FloatImage g0375 = gray, g0375b = gray, g100 = gray;
    aliris::applyFilmFinish(g0375, pg, ctx);
    aliris::applyFilmFinish(g0375b, pg, ctx);
    IrisParams pg1 = pg;
    pg1.grainSizePx = 1.0f;
    aliris::applyFilmFinish(g100, pg1, ctx);

    CHECK(bitExact(g0375, g0375b));
    CHECK(!bitExact(g0375, g100));  // 0.375 not clamped up to 1.0

    double meanD = 0, rmsD = 0, stdD = 0;
    computeGrainStats(g0375, 0.5, meanD, rmsD, stdD);
    CHECK(rmsD > 0.05 && rmsD < 0.07);

    // 0.25 buffer-px floor: values below 0.25 clamp to 0.25, and match explicit 0.25.
    IrisParams pgFloor = pg;
    pgFloor.grainSizePx = 0.10f;
    IrisParams pgQuarter = pg;
    pgQuarter.grainSizePx = 0.25f;
    FloatImage gFloor = gray, gQuarter = gray;
    aliris::applyFilmFinish(gFloor, pgFloor, ctx);
    aliris::applyFilmFinish(gQuarter, pgQuarter, ctx);
    CHECK(bitExact(gFloor, gQuarter));
    CHECK(!bitExact(g0375, gQuarter));

    // Thread-count bit-identity for fine sub-pixel grain.
    aliris::detail::setThreadCountOverride(1);
    FloatImage g1 = gray;
    aliris::applyFilmFinish(g1, pg, ctx);
    for (int nt : {4, 8}) {
        aliris::detail::setThreadCountOverride(nt);
        FloatImage gn = gray;
        aliris::applyFilmFinish(gn, pg, ctx);
        CHECK(bitExact(g1, gn));
    }
    aliris::detail::setThreadCountOverride(0);

    // Halation: radius 0.25 rounds to integer 0 -> halation skipped (D(0) identity).
    FloatImage scene(160, 120, {0.2f, 0.2f, 0.2f, 1.0f});
    for (int y = 50; y < 70; ++y) {
        for (int x = 70; x < 90; ++x) scene.at(x, y) = {6.0f, 6.0f, 6.0f, 1.0f};
    }
    IrisParams phOff;
    phOff.halationAmount = 0.0f;
    IrisParams phQuarter;
    phQuarter.halationAmount = 0.8f;
    phQuarter.halationRadiusPx = 0.25f;

    FloatImage hOff = scene, hQuarter = scene, hOne = scene;
    aliris::applyFilmFinish(hOff, phOff, ctx);
    aliris::applyFilmFinish(hQuarter, phQuarter, ctx);
    IrisParams phOne = phQuarter;
    phOne.halationRadiusPx = 1.0f;
    aliris::applyFilmFinish(hOne, phOne, ctx);

    CHECK(bitExact(hQuarter, hOff));  // skipped halation == no halation at all
    CHECK(!bitExact(hQuarter, hOne)); // radius 1.0 produces real halo

    // Radius 0.6 rounds to 1 and is not clamped away; NaN falls back to default 6.
    IrisParams phSix;
    phSix.halationAmount = 0.8f;
    phSix.halationRadiusPx = 0.6f;
    FloatImage hSix = scene;
    aliris::applyFilmFinish(hSix, phSix, ctx);
    CHECK(!bitExact(hSix, hOff));
}

void runBenchmark() {
    ++g_testCases;
    std::printf("[BENCH] 640x360 combined (.5/.03/.7/.02/Scope239)\n");
    const int W = 640, H = 360;
    FloatImage img(W, H);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const float nx = static_cast<float>(x) / W;
            const float ny = static_cast<float>(y) / H;
            const float base = 0.15f + 0.55f * ny;
            float r = base * (0.8f + 0.4f * nx);
            float g = base * 0.95f;
            float b = base * (1.1f - 0.3f * nx);
            if (x > 180 && x < 230 && y > 100 && y < 150) { r += 4.0f; g += 4.0f; b += 3.5f; }
            if (x > 420 && x < 450 && y > 200 && y < 240) { r += 8.0f; g += 7.0f; b += 6.0f; }
            img.at(x, y) = {r, g, b, 1.0f};
        }
    }

    IrisParams p;
    p.halationAmount = 0.5f;
    p.grainAmount = 0.03f;
    p.rolloff = 0.7f;
    p.blackPoint = 0.02f;
    p.barsAspect = BarsAspect::Scope239;
    // Others default: halationRadiusPx=6, grainSizePx=1.5, grainChroma=.15, grainSeed=1,
    // customAspect=2.39. barsAspect=Scope239 is enum value 4.

    aliris::detail::setThreadCountOverride(0);  // auto budget

    using Clock = std::chrono::steady_clock;
    auto nowMs = []() -> double {
        return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
    };

    // Warmups (includes arena allocation).
    for (int i = 0; i < 5; ++i) {
        FloatImage work = img;
        aliris::applyFilmFinish(work, p, RenderContext{});
    }

    std::vector<double> singles;
    for (int i = 0; i < 40; ++i) {
        FloatImage work = img;
        const double t0 = nowMs();
        aliris::applyFilmFinish(work, p, RenderContext{});
        const double t1 = nowMs();
        singles.push_back(t1 - t0);
    }
    std::sort(singles.begin(), singles.end());
    const double minSingle = singles.front();
    const double medianSingle = singles[singles.size() / 2];

    std::vector<double> batchMeans;
    const int kBatch = 25;
    for (int b = 0; b < 12; ++b) {
        const double t0 = nowMs();
        for (int i = 0; i < kBatch; ++i) {
            aliris::applyFilmFinish(img, p, RenderContext{});
        }
        const double t1 = nowMs();
        batchMeans.push_back((t1 - t0) / kBatch);
    }
    std::sort(batchMeans.begin(), batchMeans.end());
    const double minBatchMean = batchMeans.front();
    const double medianBatchMean = batchMeans[batchMeans.size() / 2];

    std::printf("  single-frame: min=%.3f ms, median=%.3f ms (incl. FloatImage copy)\n",
                minSingle, medianSingle);
    std::printf("  warm in-place batches(25): min mean=%.3f ms, median mean=%.3f ms\n",
                minBatchMean, medianBatchMean);

    // Also report 1/4/8 thread pinned timings for evidence.
    for (int threads : {1, 4, 8}) {
        aliris::detail::setThreadCountOverride(threads);
        for (int i = 0; i < 3; ++i) aliris::applyFilmFinish(img, p, RenderContext{});
        std::vector<double> bt;
        for (int b = 0; b < 8; ++b) {
            const double t0 = nowMs();
            for (int i = 0; i < kBatch; ++i) aliris::applyFilmFinish(img, p, RenderContext{});
            const double t1 = nowMs();
            bt.push_back((t1 - t0) / kBatch);
        }
        std::sort(bt.begin(), bt.end());
        std::printf("  threads=%d: min batch mean=%.3f ms, median batch mean=%.3f ms\n",
                    threads, bt.front(), bt[bt.size() / 2]);
    }
    aliris::detail::setThreadCountOverride(0);

#if defined(ALIRIS_DISABLE_TIMING_ASSERT) || defined(__SANITIZE_ADDRESS__) || \
    (defined(__has_feature) && __has_feature(address_sanitizer))
    std::printf("  timing gate skipped under sanitizer/disabled-timing flag\n");
#else
    CHECK(minBatchMean <= 12.0);
    CHECK(minSingle <= 12.0);
#endif
}

}  // namespace

int main() {
    testDisabledBypass();
    testHalation();
    testBlackPointAndRolloff();
    testGrain();
    testBars();
    testAlphaZeroAndPreservation();
    testShapesAndThreads();
    testSanitizeKnobs();
    testDownsampledGrainAndHalation();
    runBenchmark();

    std::printf("=====================================================\n");
    std::printf("film_finish tests: %d groups, %d checks, %d failures\n",
                g_testCases, g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
