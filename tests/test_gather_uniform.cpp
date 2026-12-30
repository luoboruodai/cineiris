// KinoLens v2 — Squad B unit tests for uniform opaque gather (boundary 3 & 7).
// Verifies precomputed offset o=R*uv, soft acceptance, bilinear-then-boost,
// kernel folding + knee-crossing residual, replicated borders, vanishing-weight
// fallback, scalar vs SIMD parity, and 1/4/8/auto bit-identity.

#include "core/gather_uniform.h"
#include "core/render_pipeline.h"
#include "tests/test_helpers.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

using namespace aliris;

namespace {

double g_worstPsnrVsDouble = 1e9;
double g_maxMadVsDouble = 0.0;
double g_worstPsnrVsV1 = 1e9;
double g_maxMadVsV1 = 0.0;

double smoothstepD(double e0, double e1, double x) {
    const double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// Independent double-precision boundary-3 reference: interpolate C at p-o with
// replicated borders first, then apply highlight boost, then normalize sum(g*b*C)/sum(g*b).
FloatImage referenceUniformDouble(const FloatImage& input,
                                  const std::vector<PupilTap>& taps,
                                  float radiusPx,
                                  const IrisParams& params) {
    const int W = input.width, H = input.height;
    FloatImage out(W, H, {0.0f, 0.0f, 0.0f, 1.0f});
    const double R = std::max(0.0, static_cast<double>(radiusPx));
    const double edgeSoft = std::max(1.0, 0.10 * R);
    const double gain = std::clamp(static_cast<double>(params.highlightGain), 0.0, 8.0);

    std::vector<double> ox(taps.size()), oy(taps.size()), g(taps.size());
    for (size_t t = 0; t < taps.size(); ++t) {
        ox[t] = R * static_cast<double>(taps[t].uv.x);
        oy[t] = R * static_cast<double>(taps[t].uv.y);
        const double dist = std::hypot(ox[t], oy[t]);
        const double u = std::clamp((R - dist) / edgeSoft + 0.5, 0.0, 1.0);
        g[t] = static_cast<double>(taps[t].weight) * u * u * (3.0 - 2.0 * u);
    }

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            double sr = 0.0, sg = 0.0, sb = 0.0, sw = 0.0;
            for (size_t t = 0; t < taps.size(); ++t) {
                if (!(g[t] > 0.0)) continue;
                const double sx = static_cast<double>(x) - ox[t];
                const double sy = static_cast<double>(y) - oy[t];
                const double flx = std::floor(sx), fly = std::floor(sy);
                const int bx = static_cast<int>(std::clamp(flx, -1000000.0, 1000000.0));
                const int by = static_cast<int>(std::clamp(fly, -1000000.0, 1000000.0));
                const double fx = sx - flx, fy = sy - fly;
                const int x00 = std::clamp(bx, 0, W - 1);
                const int x10 = std::clamp(bx + 1, 0, W - 1);
                const int y00 = std::clamp(by, 0, H - 1);
                const int y10 = std::clamp(by + 1, 0, H - 1);
                const PixelF& p00 = input.at(x00, y00);
                const PixelF& p10 = input.at(x10, y00);
                const PixelF& p01 = input.at(x00, y10);
                const PixelF& p11 = input.at(x10, y10);
                auto lerpD = [](double a, double b, double f) { return a + (b - a) * f; };
                const double cr = lerpD(lerpD(p00.r, p10.r, fx), lerpD(p01.r, p11.r, fx), fy);
                const double cg = lerpD(lerpD(p00.g, p10.g, fx), lerpD(p01.g, p11.g, fx), fy);
                const double cb = lerpD(lerpD(p00.b, p10.b, fx), lerpD(p01.b, p11.b, fx), fy);
                const double Y = 0.2126 * cr + 0.7152 * cg + 0.0722 * cb;
                const double b = 1.0 + gain * smoothstepD(0.4, 1.5, Y) * std::max(Y, 0.25);
                const double wb = g[t] * b;
                sr += wb * cr;
                sg += wb * cg;
                sb += wb * cb;
                sw += wb;
            }
            if (sw > 1e-9) {
                out.at(x, y) = {static_cast<float>(sr / sw), static_cast<float>(sg / sw),
                                static_cast<float>(sb / sw), 1.0f};
            } else {
                const PixelF& p = input.at(x, y);
                out.at(x, y) = {p.r, p.g, p.b, 1.0f};
            }
        }
    }
    return out;
}

// v1-style reference mirroring legacy background gather in v1 render_pipeline.cpp:
// detail bilinear sample at p-off, computeHighlightBoost AFTER bilinear, double LayerAccum.
FloatImage referenceUniformV1(const FloatImage& input,
                              const std::vector<PupilTap>& taps,
                              float radiusPx,
                              const IrisParams& params) {
    const int W = input.width, H = input.height;
    FloatImage out(W, H, {0.0f, 0.0f, 0.0f, 1.0f});
    const float edgeSoft = std::max(1.0f, 0.10f * radiusPx);

    struct Prep { float ox, oy, g; };
    std::vector<Prep> prep;
    prep.reserve(taps.size());
    for (const PupilTap& t : taps) {
        if (!(t.weight > 0.0f)) continue;
        const float ox = radiusPx * t.uv.x, oy = radiusPx * t.uv.y;
        const float dist = std::sqrt(ox * ox + oy * oy);
        const float covT = std::clamp((radiusPx - dist) / edgeSoft + 0.5f, 0.0f, 1.0f);
        const float cov = covT * covT * (3.0f - 2.0f * covT);
        if (!(cov > 0.0f)) continue;
        prep.push_back({ox, oy, t.weight * cov});
    }

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            double ar = 0.0, ag = 0.0, ab = 0.0, aw = 0.0;
            for (const Prep& p : prep) {
                const PixelF s = input.sampleBilinear(static_cast<float>(x) - p.ox,
                                                      static_cast<float>(y) - p.oy);
                const float boost = std::max(0.0f, computeHighlightBoost(s, params));
                const double w = static_cast<double>(p.g) * static_cast<double>(boost);
                ar += w * static_cast<double>(std::max(0.0f, s.r));
                ag += w * static_cast<double>(std::max(0.0f, s.g));
                ab += w * static_cast<double>(std::max(0.0f, s.b));
                aw += w;
            }
            if (aw > 1e-9) {
                out.at(x, y) = {static_cast<float>(ar / aw), static_cast<float>(ag / aw),
                                static_cast<float>(ab / aw), 1.0f};
            } else {
                const PixelF& s = input.at(x, y);
                out.at(x, y) = {s.r, s.g, s.b, 1.0f};
            }
        }
    }
    return out;
}

void computeParityMetrics(const FloatImage& a, const FloatImage& b,
                          double& outPsnr, double& outMad) {
    const size_t n = static_cast<size_t>(a.width) * static_cast<size_t>(a.height);
    double mseSum = 0.0, madSum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const float dr = a.pixels[i].r - b.pixels[i].r;
        const float dg = a.pixels[i].g - b.pixels[i].g;
        const float db = a.pixels[i].b - b.pixels[i].b;
        mseSum += static_cast<double>(dr) * dr + static_cast<double>(dg) * dg + static_cast<double>(db) * db;
        madSum += std::fabs(static_cast<double>(dr)) + std::fabs(static_cast<double>(dg)) +
                  std::fabs(static_cast<double>(db));
    }
    const double mse = mseSum / static_cast<double>(3 * n);
    outMad = madSum / static_cast<double>(3 * n);
    outPsnr = (mse <= 1e-30) ? 999.0 : 10.0 * std::log10(1.0 / mse);
}

void checkParity(const FloatImage& got, const FloatImage& input,
                 const std::vector<PupilTap>& taps, float radiusPx,
                 const IrisParams& params, const char* label) {
    CHECK(got.width == input.width && got.height == input.height);
    const FloatImage refD = referenceUniformDouble(input, taps, radiusPx, params);
    const FloatImage refV1 = referenceUniformV1(input, taps, radiusPx, params);
    double psnrD, madD, psnrV, madV;
    computeParityMetrics(got, refD, psnrD, madD);
    computeParityMetrics(got, refV1, psnrV, madV);
    g_worstPsnrVsDouble = std::min(g_worstPsnrVsDouble, psnrD);
    g_maxMadVsDouble = std::max(g_maxMadVsDouble, madD);
    g_worstPsnrVsV1 = std::min(g_worstPsnrVsV1, psnrV);
    g_maxMadVsV1 = std::max(g_maxMadVsV1, madV);
    if (!(psnrD >= 54.0 && madD <= 0.0005 && psnrV >= 54.0 && madV <= 0.0005)) {
        std::fprintf(stderr, "  parity[%s]: vsDouble PSNR=%.2f MAD=%.7f | vsV1 PSNR=%.2f MAD=%.7f\n",
                     label, psnrD, madD, psnrV, madV);
    }
    CHECK(psnrD >= 54.0);
    CHECK(madD <= 0.0005);
    CHECK(psnrV >= 54.0);
    CHECK(madV <= 0.0005);
    bool alphaOk = true, finiteOk = true;
    for (const PixelF& p : got.pixels) {
        if (p.a != 1.0f) alphaOk = false;
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b)) finiteOk = false;
    }
    CHECK(alphaOk);
    CHECK(finiteOk);
}

std::vector<PupilTap> makeTapsLikePipeline(int count, const IrisParams& params,
                                           const FloatImage* map, bool isForeground,
                                           int* outSampleCount = nullptr) {
    const ApertureSampleSet raw = generateApertureSamples(count, params, map, isForeground);
    const int n = raw.count;
    if (outSampleCount) *outSampleCount = n;
    std::vector<PupilTap> taps;
    std::vector<float> weights(static_cast<size_t>(n), 0.0f);
    double sumW = 0.0;
    for (int i = 0; i < n; ++i) {
        const Vec2 uv = raw.offsets[static_cast<size_t>(i)];
        const float r = std::sqrt(uv.x * uv.x + uv.y * uv.y);
        const float theta = std::atan2(uv.y, uv.x);
        const float baseW = (static_cast<size_t>(i) < raw.weights.size())
                                ? std::max(0.0f, raw.weights[static_cast<size_t>(i)]) : 1.0f;
        const float w = baseW * std::max(0.0f, evaluatePupilEnergy(r, theta, isForeground, params));
        weights[static_cast<size_t>(i)] = w;
        sumW += static_cast<double>(w);
    }
    if (n == 0 || !(sumW > 1e-8)) {
        taps.push_back({{0.0f, 0.0f}, 1.0f, 0.0f});
        return taps;
    }
    const double centerShare = 0.5 / (static_cast<double>(n) + 0.5);
    const double scale = (1.0 - centerShare) / sumW;
    taps.push_back({{0.0f, 0.0f}, static_cast<float>(centerShare), 0.0f});
    for (int i = 0; i < n; ++i) {
        const Vec2 uv = raw.offsets[static_cast<size_t>(i)];
        taps.push_back({uv, static_cast<float>(static_cast<double>(weights[static_cast<size_t>(i)]) * scale),
                        std::min(1.0f, std::hypot(uv.x, uv.y))});
    }
    return taps;
}

FloatImage makeMixedKneeScene(int W, int H, uint32_t seed = 1234) {
    FloatImage img(W, H);
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> uni(0.0f, 1.0f);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            // Mostly below-knee background with bright knee-crossing clusters & sharp edges.
            float base = 0.04f + 0.12f * uni(rng);
            PixelF p{base, base * 1.1f, base * 0.9f, 1.0f};
            if (((x / 7) + (y / 5)) % 5 == 0 && (x % 7) < 3 && (y % 5) < 2) {
                p = {1.8f + uni(rng), 0.9f + uni(rng), 2.4f * uni(rng), 1.0f};
            } else if (((x * 13 + y * 7) % 97) == 0) {
                p = {0.405f, 0.398f, 0.399f, 1.0f};  // right at knee proof boundary
            }
            img.at(x, y) = p;
        }
    }
    return img;
}

void testAllShapesParity() {
    const ApertureShape shapes[] = {
        ApertureShape::Round, ApertureShape::Polygon, ApertureShape::Heart,
        ApertureShape::Star, ApertureShape::Flower, ApertureShape::CatEye
    };
    const FloatImage img = makeMixedKneeScene(97, 73, 77);
    for (ApertureShape shape : shapes) {
        for (bool fg : {false, true}) {
            IrisParams p;
            p.apertureShape = shape;
            p.blades = 6;
            p.roundness = (shape == ApertureShape::Round) ? 1.0f : 0.2f;
            p.anamorphicRatio = 1.6f;  // squeezed pupil offsets still supported
            p.impression = 0.4f;
            p.rimIntensity = 0.5f;
            p.highlightGain = 2.0f;
            const std::vector<PupilTap> taps = makeTapsLikePipeline(64, p, nullptr, fg);
            for (float gain : {0.0f, 1.5f, 6.0f}) {
                p.highlightGain = gain;
                for (float radius : {3.2f, 11.7f}) {
                    FloatImage out(img.width, img.height);
                    gatherUniformOpaque(img, out, taps, radius, p, 4);
                    checkParity(out, img, taps, radius, p, "shape");
                }
            }
        }
    }
}

void testCustomMapsAndFallback() {
    FloatImage map(48, 40, {0.0f, 0.0f, 0.0f, 1.0f});
    for (int y = 0; y < map.height; ++y) {
        for (int x = 0; x < map.width; ++x) {
            const float dx = (x - 20) / 14.0f, dy = (y - 18) / 16.0f;
            const float v = (dx * dx + dy * dy < 1.0f) ? 0.85f : 0.0f;
            map.at(x, y) = {v, v, v, 1.0f};
        }
    }
    const FloatImage img = makeMixedKneeScene(83, 61, 99);
    for (bool fg : {false, true}) {
        IrisParams p;
        p.apertureShape = ApertureShape::CustomMap;
        p.highlightGain = 3.0f;
        const std::vector<PupilTap> taps = makeTapsLikePipeline(80, p, &map, fg);
        FloatImage out;
        gatherUniformOpaque(img, out, taps, 8.5f, p, 3);  // pre-sized by callee if needed
        checkParity(out, img, taps, 8.5f, p, "custom_map");
    }

    // CustomMap with null map falls back to Round disk in aperture, still gatherable.
    IrisParams pNull;
    pNull.apertureShape = ApertureShape::CustomMap;
    pNull.highlightGain = 1.2f;
    const std::vector<PupilTap> tapsNull = makeTapsLikePipeline(32, pNull, nullptr, false);
    FloatImage outNull(img.width, img.height);
    gatherUniformOpaque(img, outNull, tapsNull, 5.0f, pNull, 2);
    checkParity(outNull, img, tapsNull, 5.0f, pNull, "custom_null_map");

    // Vanishing weight fallbacks: empty taps, zero weights, all taps rejected by soft acceptance.
    for (int mode = 0; mode < 3; ++mode) {
        std::vector<PupilTap> vtaps;
        if (mode == 1) vtaps = {{{0.2f, -0.1f}, 0.0f, 0.0f}, {{0.0f, 0.0f}, 0.0f, 0.0f}};
        if (mode == 2) vtaps = {{{5.0f, 5.0f}, 0.5f, 1.0f}, {{-4.0f, 6.0f}, 0.5f, 1.0f}};
        FloatImage out(img.width, img.height, {9.0f, 9.0f, 9.0f, 0.0f});
        gatherUniformOpaque(img, out, vtaps, 2.0f, pNull, 2);
        for (int y = 0; y < img.height; ++y) {
            for (int x = 0; x < img.width; ++x) {
                const PixelF& a = out.at(x, y);
                const PixelF& b = img.at(x, y);
                CHECK(a.r == b.r && a.g == b.g && a.b == b.b && a.a == 1.0f);
            }
        }
    }
}

void testKneeCrossingFoldResidualAndNoCornerPreboost() {
    // Hand-built neighborhood: single very bright pixel adjacent to dark below-knee pixels.
    // Preboosting corner texels would brighten a single texel before bilinear, which the
    // boundary-3 formula forbids. Compare Auto (fold+residual) and Simd against reference.
    const int W = 80, H = 40;
    FloatImage img(W, H, {0.1f, 0.12f, 0.11f, 1.0f});
    for (int y = 10; y < 30; ++y)
        for (int x = 10; x < 30; ++x) img.at(x, y) = {0.2f, 0.2f, 0.2f, 1.0f};
    img.at(20, 20) = {25.0f, 18.0f, 30.0f, 1.0f};
    img.at(50, 20) = {0.42f, 0.39f, 0.38f, 1.0f};  // just over max-channel knee proof
    img.at(55, 22) = {1.2f, 0.3f, 0.4f, 1.0f};

    std::vector<PupilTap> taps;
    for (int i = 0; i < 48; ++i) {
        const float a = static_cast<float>(i) * 2.39996323f;
        const float r = std::sqrt((static_cast<float>(i) + 0.5f) / 48.0f);
        const Vec2 uv{r * std::cos(a), r * std::sin(a)};
        taps.push_back({uv, 1.0f / 48.0f, r});
    }
    IrisParams p;
    p.highlightGain = 5.0f;
    for (float R : {1.5f, 6.0f, 15.0f}) {
        FloatImage autoOut(W, H), simdOut(W, H), scalarOut(W, H);
        gatherUniformOpaque(img, autoOut, taps, R, p, 4);
        detail::gatherUniformOpaqueKernel(img, simdOut, taps, R, p, 4,
                                          detail::UniformGatherKernel::Simd);
        detail::gatherUniformOpaqueKernel(img, scalarOut, taps, R, p, 4,
                                          detail::UniformGatherKernel::Scalar);
        checkParity(autoOut, img, taps, R, p, "knee_auto_fold_residual");
        checkParity(simdOut, img, taps, R, p, "knee_simd");
        checkParity(scalarOut, img, taps, R, p, "knee_scalar");
        float maxDiff = 0.0f;
        for (size_t i = 0; i < autoOut.pixels.size(); ++i) {
            maxDiff = std::max(maxDiff, std::fabs(autoOut.pixels[i].r - scalarOut.pixels[i].r));
            maxDiff = std::max(maxDiff, std::fabs(autoOut.pixels[i].g - scalarOut.pixels[i].g));
            maxDiff = std::max(maxDiff, std::fabs(autoOut.pixels[i].b - scalarOut.pixels[i].b));
        }
        CHECK(maxDiff <= 0.0005f);
    }

    // Pure below-knee max channel <= .399 exercises pure fold normalization by total g.
    FloatImage below(W, H);
    for (size_t i = 0; i < below.pixels.size(); ++i) {
        const float v = 0.05f + 0.349f * std::fmod(static_cast<float>(i) * 0.618034f, 1.0f);
        below.pixels[i] = {v, std::min(0.399f, v * 1.05f), v * 0.9f, 1.0f};
    }
    IrisParams pHighGain = p;
    pHighGain.highlightGain = 8.0f;
    FloatImage belowOut(W, H);
    gatherUniformOpaque(below, belowOut, taps, 7.3f, pHighGain, 4);
    checkParity(belowOut, below, taps, 7.3f, pHighGain, "below_knee_fold_gain8");
}

void testEdgeClampSubpixelAndTails() {
    // Large offsets exceeding image bounds on all sides (replicated borders).
    FloatImage small = makeMixedKneeScene(13, 9, 5);
    std::vector<PupilTap> wideTaps = {
        {{0.0f, 0.0f}, 0.2f, 0.0f}, {{1.0f, 1.0f}, 0.2f, 1.0f},
        {{-1.0f, 1.0f}, 0.2f, 1.0f}, {{1.0f, -1.0f}, 0.2f, 1.0f},
        {{-1.0f, -1.0f}, 0.2f, 1.0f}, {{0.95f, 0.1f}, 0.0f, 0.95f}
    };
    IrisParams p;
    p.highlightGain = 2.5f;
    FloatImage wideOut;
    gatherUniformOpaque(small, wideOut, wideTaps, 25.0f, p, 3);
    checkParity(wideOut, small, wideTaps, 25.0f, p, "border_replication_large_offsets");

    // Subpixel and zero radii.
    const FloatImage med = makeMixedKneeScene(41, 29, 11);
    for (float R : {0.0f, 0.05f, 0.25f, 0.49f, 0.5f, 0.99f, 1.0f}) {
        FloatImage out;
        gatherUniformOpaque(med, out, wideTaps, R, p, 0);
        checkParity(out, med, wideTaps, R, p, "subpixel_coc");
    }

    // SIMD tail widths: 1xN, Nx1, odd, prime, non-multiple-of-8/32.
    const int dims[][2] = {
        {1, 1}, {1, 2}, {1, 17}, {1, 65}, {2, 1}, {3, 1}, {33, 1}, {64, 1},
        {2, 3}, {3, 2}, {5, 7}, {7, 5}, {9, 11}, {15, 9}, {17, 13}, {31, 17},
        {32, 9}, {33, 9}, {63, 7}, {65, 11}, {127, 3}
    };
    const std::vector<PupilTap> tailTaps = makeTapsLikePipeline(32, p, nullptr, false);
    for (const auto& d : dims) {
        const FloatImage img = makeMixedKneeScene(d[0], d[1], static_cast<uint32_t>(d[0] * 31 + d[1]));
        for (auto kernel : {detail::UniformGatherKernel::Auto, detail::UniformGatherKernel::Simd,
                            detail::UniformGatherKernel::Scalar}) {
            FloatImage out;
            detail::gatherUniformOpaqueKernel(img, out, tailTaps, 4.7f, p, 3, kernel);
            checkParity(out, img, tailTaps, 4.7f, p, "simd_tails");
        }
        // 1/4/8/auto bit-identity on every tail size.
        FloatImage b1, b4, b8, bAuto;
        gatherUniformOpaque(img, b1, tailTaps, 4.7f, p, 1);
        gatherUniformOpaque(img, b4, tailTaps, 4.7f, p, 4);
        gatherUniformOpaque(img, b8, tailTaps, 4.7f, p, 8);
        gatherUniformOpaque(img, bAuto, tailTaps, 4.7f, p, 0);
        const size_t bytes = b1.pixels.size() * sizeof(PixelF);
        CHECK(std::memcmp(b1.pixels.data(), b4.pixels.data(), bytes) == 0);
        CHECK(std::memcmp(b1.pixels.data(), b8.pixels.data(), bytes) == 0);
        CHECK(std::memcmp(b1.pixels.data(), bAuto.pixels.data(), bytes) == 0);
    }
}

void testLarge641x359ParityAndDeterminism() {
    const int W = 641, H = 359;
    const FloatImage img = makeMixedKneeScene(W, H, 2024);
    IrisParams p;
    p.apertureShape = ApertureShape::Round;
    p.roundness = 1.0f;
    p.highlightGain = 2.0f;
    const std::vector<PupilTap> taps = makeTapsLikePipeline(96, p, nullptr, false);

    FloatImage scalar(W, H), simd(W, H), autoOut(W, H);
    detail::gatherUniformOpaqueKernel(img, scalar, taps, 13.4f, p, 4,
                                      detail::UniformGatherKernel::Scalar);
    detail::gatherUniformOpaqueKernel(img, simd, taps, 13.4f, p, 4,
                                      detail::UniformGatherKernel::Simd);
    gatherUniformOpaque(img, autoOut, taps, 13.4f, p, 4);
    checkParity(scalar, img, taps, 13.4f, p, "641x359_scalar");
    checkParity(simd, img, taps, 13.4f, p, "641x359_simd");
    checkParity(autoOut, img, taps, 13.4f, p, "641x359_auto");

    double psnrSS, madSS;
    computeParityMetrics(scalar, simd, psnrSS, madSS);
    CHECK(psnrSS >= 54.0);
    CHECK(madSS <= 0.0005);

    FloatImage b1(W, H), b4(W, H), b8(W, H), bAuto(W, H);
    gatherUniformOpaque(img, b1, taps, 13.4f, p, 1);
    gatherUniformOpaque(img, b4, taps, 13.4f, p, 4);
    gatherUniformOpaque(img, b8, taps, 13.4f, p, 8);
    gatherUniformOpaque(img, bAuto, taps, 13.4f, p, 0);
    const size_t bytes = b1.pixels.size() * sizeof(PixelF);
    CHECK(std::memcmp(b1.pixels.data(), b4.pixels.data(), bytes) == 0);
    CHECK(std::memcmp(b1.pixels.data(), b8.pixels.data(), bytes) == 0);
    CHECK(std::memcmp(b1.pixels.data(), bAuto.pixels.data(), bytes) == 0);

    // Thread override storage with auto numThreads must not change bit-exact output.
    struct ResetOverride {
        ~ResetOverride() { detail::setThreadCountOverride(0); }
    } resetGuard;
    detail::setThreadCountOverride(1);
    FloatImage ovr1(W, H);
    gatherUniformOpaque(img, ovr1, taps, 13.4f, p, 0);
    detail::setThreadCountOverride(4);
    FloatImage ovr4(W, H);
    gatherUniformOpaque(img, ovr4, taps, 13.4f, p, 0);
    CHECK(std::memcmp(ovr1.pixels.data(), b1.pixels.data(), bytes) == 0);
    CHECK(std::memcmp(ovr4.pixels.data(), b1.pixels.data(), bytes) == 0);
}

void testGainZeroFoldBitExactAcrossThreads() {
    const FloatImage img = makeMixedKneeScene(173, 97, 555);
    IrisParams p;
    p.apertureShape = ApertureShape::Polygon;
    p.blades = 6;
    p.highlightGain = 0.0f;  // forces gain-zero sparse convolution folding
    const std::vector<PupilTap> taps = makeTapsLikePipeline(128, p, nullptr, true);
    FloatImage b1, b4, b8, bAuto;
    gatherUniformOpaque(img, b1, taps, 9.2f, p, 1);
    gatherUniformOpaque(img, b4, taps, 9.2f, p, 4);
    gatherUniformOpaque(img, b8, taps, 9.2f, p, 8);
    gatherUniformOpaque(img, bAuto, taps, 9.2f, p, 0);
    const size_t bytes = b1.pixels.size() * sizeof(PixelF);
    CHECK(std::memcmp(b1.pixels.data(), b4.pixels.data(), bytes) == 0);
    CHECK(std::memcmp(b1.pixels.data(), b8.pixels.data(), bytes) == 0);
    CHECK(std::memcmp(b1.pixels.data(), bAuto.pixels.data(), bytes) == 0);
    checkParity(bAuto, img, taps, 9.2f, p, "gain0_fold_128");
}

void testInvalidInputAndNonFiniteHandling() {
    // Malformed/empty input leaves output untouched or safe without crashing.
    FloatImage empty;
    FloatImage out(4, 4, {0.5f, 0.5f, 0.5f, 1.0f});
    const std::vector<PupilTap> taps = {{{0.0f, 0.0f}, 1.0f, 0.0f}};
    IrisParams p;
    gatherUniformOpaque(empty, out, taps, 3.0f, p, 1);
    CHECK(out.width == 4 && out.height == 4);

    // Non-finite radius / gain or non-finite tap coordinates never produce NaNs.
    FloatImage img(17, 13, {0.3f, 0.5f, 0.7f, 1.0f});
    img.at(3, 3) = {2.0f, 1.0f, 4.0f, 1.0f};
    const std::vector<PupilTap> nanTaps = {{{0.0f, 0.0f}, 1.0f, 0.0f},
                                           {{std::numeric_limits<float>::quiet_NaN(), 0.5f}, 1.0f, 0.5f}};
    FloatImage rOut;
    gatherUniformOpaque(img, rOut, nanTaps, std::numeric_limits<float>::quiet_NaN(), p, 2);
    for (const PixelF& px : rOut.pixels) {
        CHECK(std::isfinite(px.r) && std::isfinite(px.g) && std::isfinite(px.b) && px.a == 1.0f);
    }
    p.highlightGain = std::numeric_limits<float>::infinity();
    gatherUniformOpaque(img, rOut, nanTaps, 4.0f, p, 2);
    for (const PixelF& px : rOut.pixels) {
        CHECK(std::isfinite(px.r) && std::isfinite(px.g) && std::isfinite(px.b));
    }
}

}  // namespace

int main() {
    testAllShapesParity();
    testCustomMapsAndFallback();
    testKneeCrossingFoldResidualAndNoCornerPreboost();
    testEdgeClampSubpixelAndTails();
    testLarge641x359ParityAndDeterminism();
    testGainZeroFoldBitExactAcrossThreads();
    testInvalidInputAndNonFiniteHandling();

    std::printf("[gather_uniform parity summary] vsDouble minPSNR=%.2f dB maxMAD=%.7f | "
                "vsV1 minPSNR=%.2f dB maxMAD=%.7f\n",
                g_worstPsnrVsDouble, g_maxMadVsDouble, g_worstPsnrVsV1, g_maxMadVsV1);
    return TEST_SUMMARY("gather_uniform");
}
