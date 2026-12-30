#include "core/gather_uniform.h"

#include "core/render_pipeline.h"
#include "core/uniform_simd.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#ifdef __clang__
#pragma clang fp contract(on)
#endif

namespace aliris {
namespace {

using uniform_simd::PlanarRGB;
using uniform_simd::TapPrep;
using uniform_simd::accumulateScalarRange;
using uniform_simd::boostFromLuma;

constexpr int kTileWidth = 32;
constexpr int kTileHeight = 8;
constexpr int kBrightCellSize = 16;
constexpr float kKneeProofMaxChannel = 0.399f;
constexpr float kVanishingWeight = 1e-9f;

inline float finiteOr(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

inline int clampFloorToInt(float v) {
    if (!std::isfinite(v)) return 0;
    const double f = std::floor(static_cast<double>(v));
    return static_cast<int>(std::clamp(f, -1.0e7, 1.0e7));
}

struct KernelEntry {
    int dx = 0;
    int dy = 0;
    float coeff = 0.0f;
};

struct CellMaxGrid {
    int cw = 0;
    int ch = 0;
    std::vector<float> maxChannel;

    bool rectMayCross(float x0f, float y0f, float x1f, float y1f, int W, int H) const {
        // Replicated borders: clamp source coordinates independently to edge texels.
        const int x0 = static_cast<int>(std::clamp(x0f, 0.0f, static_cast<float>(W - 1)));
        const int y0 = static_cast<int>(std::clamp(y0f, 0.0f, static_cast<float>(H - 1)));
        const int x1 = static_cast<int>(std::clamp(x1f, 0.0f, static_cast<float>(W - 1)));
        const int y1 = static_cast<int>(std::clamp(y1f, 0.0f, static_cast<float>(H - 1)));
        if (x1 < x0 || y1 < y0) return true;
        const int cx0 = std::min(x0 / kBrightCellSize, cw - 1);
        const int cx1 = std::min(x1 / kBrightCellSize, cw - 1);
        const int cy0 = std::min(y0 / kBrightCellSize, ch - 1);
        const int cy1 = std::min(y1 / kBrightCellSize, ch - 1);
        for (int cy = cy0; cy <= cy1; ++cy) {
            const float* row = maxChannel.data() + static_cast<size_t>(cy) * static_cast<size_t>(cw);
            for (int cx = cx0; cx <= cx1; ++cx) {
                if (row[cx] > kKneeProofMaxChannel) return true;
            }
        }
        return false;
    }
};

CellMaxGrid buildCellMaxGrid(const PlanarRGB& src, int W, int H, float& globalMaxOut) {
    CellMaxGrid grid;
    grid.cw = (W + kBrightCellSize - 1) / kBrightCellSize;
    grid.ch = (H + kBrightCellSize - 1) / kBrightCellSize;
    grid.maxChannel.assign(static_cast<size_t>(grid.cw) * static_cast<size_t>(grid.ch), 0.0f);
    float globalMax = 0.0f;
    for (int y = 0; y < H; ++y) {
        const size_t base = static_cast<size_t>(y) * static_cast<size_t>(W);
        float* cellRow = grid.maxChannel.data() + static_cast<size_t>(y / kBrightCellSize) * grid.cw;
        for (int x = 0; x < W; ++x) {
            const float m = std::max({src.r[base + x], src.g[base + x], src.b[base + x], 0.0f});
            float& cell = cellRow[x / kBrightCellSize];
            if (m > cell) cell = m;
            if (m > globalMax) globalMax = m;
        }
    }
    globalMaxOut = globalMax;
    return grid;
}

inline void accumulateFoldRow(PlanarRGB src, int W, int H, int y, int tx0, int tw,
                              const std::vector<KernelEntry>& kernel,
                              float* ar, float* ag, float* ab) {
    for (const KernelEntry& e : kernel) {
        const int ry = std::clamp(y + e.dy, 0, H - 1);
        const size_t base = static_cast<size_t>(ry) * static_cast<size_t>(W);
        const float* rr = src.r + base;
        const float* rg = src.g + base;
        const float* rb = src.b + base;
        int i0 = std::clamp(-tx0 - e.dx, 0, tw);
        int i1 = std::clamp(W - tx0 - e.dx, 0, tw);
        if (i1 < i0) i1 = i0;
        const float wt = e.coeff;

        const float lr = rr[0], lg = rg[0], lb = rb[0];
        for (int i = 0; i < i0; ++i) {
            ar[i] += wt * lr;
            ag[i] += wt * lg;
            ab[i] += wt * lb;
        }
        if (i1 > i0) {
            const float* pr = rr + (tx0 + i0 + e.dx);
            const float* pg = rg + (tx0 + i0 + e.dx);
            const float* pb = rb + (tx0 + i0 + e.dx);
            for (int i = i0; i < i1; ++i) {
                const int k = i - i0;
                ar[i] += wt * pr[k];
                ag[i] += wt * pg[k];
                ab[i] += wt * pb[k];
            }
        }
        const float br = rr[W - 1], bg = rg[W - 1], bb = rb[W - 1];
        for (int i = i1; i < tw; ++i) {
            ar[i] += wt * br;
            ag[i] += wt * bg;
            ab[i] += wt * bb;
        }
    }
}

inline 
void accumulateFoldTileRows(PlanarRGB src, int W, int H, int tx0, int ty0, int tx1, int ty1,
                            const std::vector<KernelEntry>& kernel, float totalG, PixelF* out) {
#if KINOLENS_UNIFORM_HAS_NEON
    const float32x4_t vTotalG = vdupq_n_f32(totalG);
    for (int y = ty0; y < ty1; ++y) {
        const size_t outRow = static_cast<size_t>(y) * static_cast<size_t>(W);
        for (int xb = tx0; xb < tx1; xb += 16) {
            const int spanEnd = std::min(xb + 16, tx1);
            float32x4_t ar0 = vdupq_n_f32(0.0f), ar1 = ar0, ar2 = ar0, ar3 = ar0;
            float32x4_t ag0 = ar0, ag1 = ar0, ag2 = ar0, ag3 = ar0;
            float32x4_t ab0 = ar0, ab1 = ar0, ab2 = ar0, ab3 = ar0;
            for (const KernelEntry& e : kernel) {
                const int ry = std::clamp(y + e.dy, 0, H - 1);
                const size_t base = static_cast<size_t>(ry) * static_cast<size_t>(W);
                const int s = xb + e.dx;
                const float32x4_t wt = vdupq_n_f32(e.coeff);
                if (spanEnd - xb == 16 && s >= 0 && s + 16 <= W) {
                    const float* pr = src.r + base + s;
                    const float* pg = src.g + base + s;
                    const float* pb = src.b + base + s;
                    ar0 = vfmaq_f32(ar0, wt, vld1q_f32(pr));      ar1 = vfmaq_f32(ar1, wt, vld1q_f32(pr + 4));
                    ar2 = vfmaq_f32(ar2, wt, vld1q_f32(pr + 8));  ar3 = vfmaq_f32(ar3, wt, vld1q_f32(pr + 12));
                    ag0 = vfmaq_f32(ag0, wt, vld1q_f32(pg));      ag1 = vfmaq_f32(ag1, wt, vld1q_f32(pg + 4));
                    ag2 = vfmaq_f32(ag2, wt, vld1q_f32(pg + 8));  ag3 = vfmaq_f32(ag3, wt, vld1q_f32(pg + 12));
                    ab0 = vfmaq_f32(ab0, wt, vld1q_f32(pb));      ab1 = vfmaq_f32(ab1, wt, vld1q_f32(pb + 4));
                    ab2 = vfmaq_f32(ab2, wt, vld1q_f32(pb + 8));  ab3 = vfmaq_f32(ab3, wt, vld1q_f32(pb + 12));
                } else {
                    alignas(64) float lr[16] = {}, lg[16] = {}, lb[16] = {};
                    for (int i = 0; i < spanEnd - xb; ++i) {
                        const int sx = std::clamp(xb + i + e.dx, 0, W - 1);
                        lr[i] = src.r[base + sx]; lg[i] = src.g[base + sx]; lb[i] = src.b[base + sx];
                    }
                    ar0 = vfmaq_f32(ar0, wt, vld1q_f32(lr));      ar1 = vfmaq_f32(ar1, wt, vld1q_f32(lr + 4));
                    ar2 = vfmaq_f32(ar2, wt, vld1q_f32(lr + 8));  ar3 = vfmaq_f32(ar3, wt, vld1q_f32(lr + 12));
                    ag0 = vfmaq_f32(ag0, wt, vld1q_f32(lg));      ag1 = vfmaq_f32(ag1, wt, vld1q_f32(lg + 4));
                    ag2 = vfmaq_f32(ag2, wt, vld1q_f32(lg + 8));  ag3 = vfmaq_f32(ag3, wt, vld1q_f32(lg + 12));
                    ab0 = vfmaq_f32(ab0, wt, vld1q_f32(lb));      ab1 = vfmaq_f32(ab1, wt, vld1q_f32(lb + 4));
                    ab2 = vfmaq_f32(ab2, wt, vld1q_f32(lb + 8));  ab3 = vfmaq_f32(ab3, wt, vld1q_f32(lb + 12));
                }
            }
            alignas(64) float fr[16], fg[16], fb[16];
            vst1q_f32(fr, vdivq_f32(ar0, vTotalG));       vst1q_f32(fr + 4, vdivq_f32(ar1, vTotalG));
            vst1q_f32(fr + 8, vdivq_f32(ar2, vTotalG));   vst1q_f32(fr + 12, vdivq_f32(ar3, vTotalG));
            vst1q_f32(fg, vdivq_f32(ag0, vTotalG));       vst1q_f32(fg + 4, vdivq_f32(ag1, vTotalG));
            vst1q_f32(fg + 8, vdivq_f32(ag2, vTotalG));   vst1q_f32(fg + 12, vdivq_f32(ag3, vTotalG));
            vst1q_f32(fb, vdivq_f32(ab0, vTotalG));       vst1q_f32(fb + 4, vdivq_f32(ab1, vTotalG));
            vst1q_f32(fb + 8, vdivq_f32(ab2, vTotalG));   vst1q_f32(fb + 12, vdivq_f32(ab3, vTotalG));
            for (int x = xb; x < spanEnd; ++x) {
                const int i = x - xb;
                out[outRow + static_cast<size_t>(x)] = {fr[i], fg[i], fb[i], 1.0f};
            }
        }
    }
#else
    for (int y = ty0; y < ty1; ++y) {
        alignas(64) float ar[32] = {}, ag[32] = {}, ab[32] = {};
        const int tw = tx1 - tx0;
        accumulateFoldRow(src, W, H, y, tx0, tw, kernel, ar, ag, ab);
        for (int i = 0, x = tx0; x < tx1; ++x, ++i) {
            out[static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)] =
                {ar[i] / totalG, ag[i] / totalG, ab[i] / totalG, 1.0f};
        }
    }
#endif
}

void directTileScalar(PlanarRGB src, PixelF* out,
                             int W, int H, int tx0, int ty0, int tx1, int ty1,
                             float gain, const TapPrep* taps, int tapCount) {
    for (int y = ty0; y < ty1; ++y) {
        alignas(64) float ar[32] = {};
        alignas(64) float ag[32] = {};
        alignas(64) float ab[32] = {};
        alignas(64) float aw[32] = {};
        const size_t rowBase = static_cast<size_t>(y) * static_cast<size_t>(W);
        for (int t = 0; t < tapCount; ++t) {
            const TapPrep& tap = taps[t];
            const int ry0 = std::clamp(y + tap.by, 0, H - 1);
            const int ry1 = std::clamp(y + tap.by + 1, 0, H - 1);
            const size_t base0 = static_cast<size_t>(ry0) * static_cast<size_t>(W);
            const size_t base1 = static_cast<size_t>(ry1) * static_cast<size_t>(W);
            accumulateScalarRange(src, W, src.r + base0, src.r + base1,
                                  src.g + base0, src.g + base1,
                                  src.b + base0, src.b + base1,
                                  tx0, tx1, tap, gain, ar, ag, ab, aw, tx0);
        }
        for (int i = 0, x = tx0; x < tx1; ++x, ++i) {
            PixelF& dst = out[rowBase + static_cast<size_t>(x)];
            if (aw[i] > kVanishingWeight) {
                dst = {ar[i] / aw[i], ag[i] / aw[i], ab[i] / aw[i], 1.0f};
            } else {
                dst = {src.r[rowBase + x], src.g[rowBase + x], src.b[rowBase + x], 1.0f};
            }
        }
    }
}

void runDirectTileBackend(PlanarRGB src, PixelF* out,
                          int W, int H, int tx0, int ty0, int tx1, int ty1,
                          float gain, const std::vector<TapPrep>& taps,
                          detail::UniformGatherKernel kernel,
                          const CellMaxGrid* cells = nullptr) {
    (void)cells;
    if (kernel == detail::UniformGatherKernel::Scalar || taps.empty()) {
        directTileScalar(src, out, W, H, tx0, ty0, tx1, ty1,
                         gain, taps.data(), static_cast<int>(taps.size()));
        return;
    }
#if KINOLENS_UNIFORM_HAS_NEON
    uniform_simd::directTileNeon(src, out, W, H, tx0, ty0, tx1, ty1,
                                 gain, taps.data(), static_cast<int>(taps.size()),
                                 cells ? cells->maxChannel.data() : nullptr,
                                 cells ? cells->cw : 0, cells ? cells->ch : 0,
                                 kBrightCellSize);
#elif KINOLENS_UNIFORM_HAS_AVX2
    if (uniform_simd::avx2RuntimeSupported()) {
        uniform_simd::directTileAvx2(src, out, W, H, tx0, ty0, tx1, ty1,
                                     gain, taps.data(), static_cast<int>(taps.size()));
        return;
    }
    directTileScalar(src, out, W, H, tx0, ty0, tx1, ty1,
                     gain, taps.data(), static_cast<int>(taps.size()));
#else
    directTileScalar(src, out, W, H, tx0, ty0, tx1, ty1,
                     gain, taps.data(), static_cast<int>(taps.size()));
#endif
}

}  // namespace

namespace detail {

bool uniformGatherAvx2Available() {
#if KINOLENS_UNIFORM_HAS_AVX2
    return uniform_simd::avx2RuntimeSupported();
#else
    return false;
#endif
}

void gatherUniformOpaqueKernel(const FloatImage& input,
                               FloatImage& output,
                               const std::vector<PupilTap>& taps,
                               float radiusPx,
                               const IrisParams& params,
                               int numThreads,
                               UniformGatherKernel kernel) {
    if (!detail::imageBufferValid(input)) return;
    const int W = input.width;
    const int H = input.height;
    const size_t count = static_cast<size_t>(W) * static_cast<size_t>(H);
    if (output.width != W || output.height != H || output.pixels.size() < count) {
        output = FloatImage(W, H, {0.0f, 0.0f, 0.0f, 1.0f});
    }

    const float R = std::max(0.0f, finiteOr(radiusPx, 0.0f));
    const float edgeSoft = std::max(1.0f, 0.10f * R);
    const float gain = std::clamp(finiteOr(params.highlightGain, 0.0f), 0.0f, 8.0f);

    std::vector<TapPrep> active;
    active.reserve(taps.size());
    float totalG = 0.0f;
    int minBx = 0, maxBx1 = 0, minBy = 0, maxBy1 = 0;
    for (const PupilTap& t : taps) {
        const float weight = finiteOr(t.weight, 0.0f);
        if (!(weight > 0.0f)) continue;
        const float ox = R * finiteOr(t.uv.x, 0.0f);
        const float oy = R * finiteOr(t.uv.y, 0.0f);
        const float dist = std::sqrt(ox * ox + oy * oy);
        const float u = std::clamp((R - dist) / edgeSoft + 0.5f, 0.0f, 1.0f);
        const float g = weight * u * u * (3.0f - 2.0f * u);
        if (!(g > 0.0f) || !std::isfinite(g)) continue;

        const float nx = -ox;
        const float ny = -oy;
        TapPrep prep;
        prep.g = g;
        prep.bx = clampFloorToInt(nx);
        prep.by = clampFloorToInt(ny);
        prep.fx = nx - static_cast<float>(prep.bx);
        prep.fy = ny - static_cast<float>(prep.by);
        if (active.empty()) {
            minBx = prep.bx;
            maxBx1 = prep.bx + 1;
            minBy = prep.by;
            maxBy1 = prep.by + 1;
        } else {
            minBx = std::min(minBx, prep.bx);
            maxBx1 = std::max(maxBx1, prep.bx + 1);
            minBy = std::min(minBy, prep.by);
            maxBy1 = std::max(maxBy1, prep.by + 1);
        }
        active.push_back(prep);
        totalG += g;
    }

    const int threads = numThreads > 0 ? std::clamp(numThreads, 1, detail::kMaxRenderThreads)
                                       : detail::resolveThreadCount(std::max(W, H));
    PixelF* out = output.pixels.data();

    // Planar RGB preconditioning once per call: contiguous SIMD loads for all corners.
    // Private per-thread scratch avoids heap churn and page faults across warm frames.
    thread_local std::vector<float> planarStorage;
    planarStorage.resize(count * 3);
    float* pr = planarStorage.data();
    float* pg = pr + count;
    float* pb = pg + count;
    for (size_t i = 0; i < count; ++i) {
        const PixelF& p = input.pixels[i];
        pr[i] = std::max(0.0f, finiteOr(p.r, 0.0f));
        pg[i] = std::max(0.0f, finiteOr(p.g, 0.0f));
        pb[i] = std::max(0.0f, finiteOr(p.b, 0.0f));
    }
    const PlanarRGB planar{pr, pg, pb};

    if (active.empty() || !(totalG > kVanishingWeight)) {
        detail::parallelForChunks(H, threads, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                for (int x = 0; x < W; ++x) {
                    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x);
                    out[idx] = {planar.r[idx], planar.g[idx], planar.b[idx], 1.0f};
                }
            }
        });
        return;
    }

    // Forced Scalar / Simd kernels bypass folding so tests/benchmarks measure direct spans.
    if (kernel != UniformGatherKernel::Auto) {
        const int tilesX = (W + kTileWidth - 1) / kTileWidth;
        const int tilesY = (H + kTileHeight - 1) / kTileHeight;
        const int tileCount = tilesX * tilesY;
        detail::parallelForChunks(tileCount, threads, [&](int b0, int b1) {
            for (int tid = b0; tid < b1; ++tid) {
                const int tx0 = (tid % tilesX) * kTileWidth;
                const int ty0 = (tid / tilesX) * kTileHeight;
                const int tx1 = std::min(tx0 + kTileWidth, W);
                const int ty1 = std::min(ty0 + kTileHeight, H);
                if (kernel == UniformGatherKernel::Scalar) {
                    directTileScalar(planar, out, W, H, tx0, ty0, tx1, ty1,
                                     gain, active.data(), static_cast<int>(active.size()));
                } else {
                    runDirectTileBackend(planar, out, W, H, tx0, ty0, tx1, ty1, gain, active, kernel);
                }
            }
        });
        return;
    }

    float globalMax = 0.0f;
    CellMaxGrid cellGrid = buildCellMaxGrid(planar, W, H, globalMax);
    const bool gainIsZero = (gain == 0.0f);
    const bool imageBelowKnee = (globalMax <= kKneeProofMaxChannel);

    // Sparse integer convolution kernel: four bilinear weights per tap folded in
    // fixed (tap, corner) order. stable_sort preserves tap order within each collision.
    std::vector<KernelEntry> rawKernel;
    rawKernel.reserve(active.size() * 4);
    for (const TapPrep& t : active) {
        const float ix0 = 1.0f - t.fx;
        const float iy0 = 1.0f - t.fy;
        const float c00 = (t.g * ix0) * iy0;
        const float c10 = (t.g * t.fx) * iy0;
        const float c01 = (t.g * ix0) * t.fy;
        const float c11 = (t.g * t.fx) * t.fy;
        if (c00 != 0.0f) rawKernel.push_back({t.bx, t.by, c00});
        if (c10 != 0.0f) rawKernel.push_back({t.bx + 1, t.by, c10});
        if (c01 != 0.0f) rawKernel.push_back({t.bx, t.by + 1, c01});
        if (c11 != 0.0f) rawKernel.push_back({t.bx + 1, t.by + 1, c11});
    }
    std::stable_sort(rawKernel.begin(), rawKernel.end(),
                     [](const KernelEntry& a, const KernelEntry& b) {
                         if (a.dy != b.dy) return a.dy < b.dy;
                         return a.dx < b.dx;
                     });
    std::vector<KernelEntry> kernelEntries;
    kernelEntries.reserve(rawKernel.size());
    for (size_t i = 0; i < rawKernel.size();) {
        size_t j = i + 1;
        float sum = rawKernel[i].coeff;
        while (j < rawKernel.size() && rawKernel[j].dx == rawKernel[i].dx &&
               rawKernel[j].dy == rawKernel[i].dy) {
            sum += rawKernel[j].coeff;
            ++j;
        }
        if (sum != 0.0f) kernelEntries.push_back({rawKernel[i].dx, rawKernel[i].dy, sum});
        i = j;
    }
    rawKernel.clear();

    // Prefer direct spans wherever folding expands the offset count or adds a large
    // scalar residual: folding only pays off when taps collide heavily on offsets.
    const size_t kernelCount = kernelEntries.size();
    const size_t activeCount = active.size();
    const bool kernelCompact = kernelCount <= std::max<size_t>(16, activeCount);
    const int tilesX = (W + kTileWidth - 1) / kTileWidth;
    const int tilesY = (H + kTileHeight - 1) / kTileHeight;
    const int tileCount = tilesX * tilesY;

    detail::parallelForChunks(tileCount, threads, [&](int b0, int b1) {
        std::vector<int> crossTaps;
        if (kernelCompact && activeCount <= 4096) crossTaps.reserve(activeCount);

        for (int tid = b0; tid < b1; ++tid) {
            const int tx0 = (tid % tilesX) * kTileWidth;
            const int ty0 = (tid / tilesX) * kTileHeight;
            const int tx1 = std::min(tx0 + kTileWidth, W);
            const int ty1 = std::min(ty0 + kTileHeight, H);
            const int tw = tx1 - tx0;

            bool pureBelowKnee = gainIsZero || imageBelowKnee;
            if (!pureBelowKnee) {
                pureBelowKnee = !cellGrid.rectMayCross(
                    static_cast<float>(tx0 + minBx),
                    static_cast<float>(ty0 + minBy),
                    static_cast<float>((tx1 - 1) + maxBx1),
                    static_cast<float>((ty1 - 1) + maxBy1), W, H);
            }

            // Pure below-knee tiles use register-blocked sparse convolution directly
            // (each bilinear tap collapses to one multiply-add per integer offset).
            if (pureBelowKnee && (gainIsZero || kernelCompact || kernelCount <= activeCount * 4)) {
                accumulateFoldTileRows(planar, W, H, tx0, ty0, tx1, ty1, kernelEntries, totalG, out);
                continue;
            }

            bool useFoldResidual = false;
            if (kernelCompact && activeCount <= 4096) {
                crossTaps.clear();
                for (size_t ti = 0; ti < activeCount; ++ti) {
                    const TapPrep& tp = active[ti];
                    if (cellGrid.rectMayCross(static_cast<float>(tx0 + tp.bx),
                                              static_cast<float>(ty0 + tp.by),
                                              static_cast<float>((tx1 - 1) + tp.bx + 1),
                                              static_cast<float>((ty1 - 1) + tp.by + 1), W, H)) {
                        crossTaps.push_back(static_cast<int>(ti));
                    }
                }
                const size_t crossCount = crossTaps.size();
                useFoldResidual = (kernelCount + crossCount * 8 <= activeCount * 2);
            }

            if (useFoldResidual) {
                for (int y = ty0; y < ty1; ++y) {
                    alignas(64) float ar[32] = {};
                    alignas(64) float ag[32] = {};
                    alignas(64) float ab[32] = {};
                    alignas(64) float aw[32];
                    for (int i = 0; i < 32; ++i) aw[i] = totalG;
                    accumulateFoldRow(planar, W, H, y, tx0, tw, kernelEntries, ar, ag, ab);

                    // Exact residual for taps that can cross the highlight knee: g*(b-1)*(C,1).
                    for (int ti : crossTaps) {
                        const TapPrep& tap = active[static_cast<size_t>(ti)];
                        const int ry0 = std::clamp(y + tap.by, 0, H - 1);
                        const int ry1 = std::clamp(y + tap.by + 1, 0, H - 1);
                        const size_t base0 = static_cast<size_t>(ry0) * static_cast<size_t>(W);
                        const size_t base1 = static_cast<size_t>(ry1) * static_cast<size_t>(W);
                        for (int i = 0, x = tx0; x < tx1; ++x, ++i) {
                            const int sx0 = std::clamp(x + tap.bx, 0, W - 1);
                            const int sx1 = std::clamp(x + tap.bx + 1, 0, W - 1);
                            float cr, cg, cb;
                            uniform_simd::samplePlanarTap(planar.r + base0, planar.g + base0, planar.b + base0,
                                                          planar.r + base1, planar.g + base1, planar.b + base1,
                                                          sx0, sx1, tap.fx, tap.fy, cr, cg, cb);
                            const float luma = 0.2126f * cr + 0.7152f * cg + 0.0722f * cb;
                            const float wb = tap.g * (boostFromLuma(luma, gain) - 1.0f);
                            ar[i] += wb * cr;
                            ag[i] += wb * cg;
                            ab[i] += wb * cb;
                            aw[i] += wb;
                        }
                    }

                    for (int i = 0, x = tx0; x < tx1; ++x, ++i) {
                        PixelF& dst = out[static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)];
                        if (aw[i] > kVanishingWeight) {
                            dst = {ar[i] / aw[i], ag[i] / aw[i], ab[i] / aw[i], 1.0f};
                        } else {
                            const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x);
                            dst = {planar.r[idx], planar.g[idx], planar.b[idx], 1.0f};
                        }
                    }
                }
            } else {
                runDirectTileBackend(planar, out, W, H, tx0, ty0, tx1, ty1, gain, active, kernel, &cellGrid);
            }
        }
    });
}

}  // namespace detail

void gatherUniformOpaque(const FloatImage& input,
                         FloatImage& output,
                         const std::vector<PupilTap>& taps,
                         float radiusPx,
                         const IrisParams& params,
                         int numThreads) {
    detail::gatherUniformOpaqueKernel(input, output, taps, radiusPx, params, numThreads,
                                      detail::UniformGatherKernel::Auto);
}

}  // namespace aliris
