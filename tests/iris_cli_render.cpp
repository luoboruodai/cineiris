// CineIris — Offline CLI Visual Test Renderer
// Generates synthetic optical test scenes (point-light grid, foreground silhouette,
// horizontal depth ramp) and renders a 12-image PPM demonstration suite into work/renders/.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "core/iris_param_spec.h"
#include "core/iris_types.h"
#include "core/module_interfaces.h"
#include "test_helpers.h"

namespace {

using aliris::ApertureShape;
using aliris::Color3;
using aliris::DepthMode;
using aliris::DepthSource;
using aliris::DisplayMode;
using aliris::ExternalInputs;
using aliris::FloatImage;
using aliris::IrisParams;
using aliris::LensPreset;
using aliris::PixelF;
using aliris::QualityLevel;
using aliris::RenderContext;
using aliris::RenderStats;

struct CliOptions {
    std::filesystem::path outDir;
    int width = 320;
    int height = 180;
    QualityLevel quality = QualityLevel::Preview;
    std::string filter;
    bool hdr = false;             // --hdr: also render 13_hdr_anamorphic_32f.ppm
    bool bitdepthSanity = false;  // --bitdepth-sanity / --selftest: 8/16/32-equivalent parity gate
    double parityTolPct = 12.0;   // --parity-tol <pct>: max relative encoded-mean diff across bit depths
};

std::filesystem::path defaultOutputDir() {
    namespace fs = std::filesystem;
    if (fs::exists("src/core/iris_types.h")) {
        return fs::path("work/renders");
    }
    if (fs::exists("../src/core/iris_types.h")) {
        return fs::path("../work/renders");
    }
    return fs::path("work/renders");
}

void printUsage(const char* argv0) {
    std::cout
        << "Usage: " << argv0 << " [options]\n"
        << "Options:\n"
        << "  --out-dir <path>      Output directory for PPM renders (default: work/renders)\n"
        << "  --width <px>          Frame width (default: 320)\n"
        << "  --height <px>         Frame height (default: 180)\n"
        << "  --quality <level>     draft | preview | standard | final (default: preview)\n"
        << "  --only <substring>    Render only demos whose filename contains <substring>\n"
        << "  --hdr                 Also render 13_hdr_anamorphic_32f.ppm (32-bit float HDR scene)\n"
        << "  --bitdepth-sanity     Assert 8/16/32-bit-equivalent input paths agree in brightness\n"
        << "                        and none collapses to near-black (alias: --selftest)\n"
        << "  --parity-tol <pct>    Relative encoded-mean tolerance for --bitdepth-sanity (default: 12)\n"
        << "  -h, --help            Show this help message\n";
}

bool parseArgs(int argc, char** argv, CliOptions& opts) {
    opts.outDir = defaultOutputDir();
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto needValue = [&](const char* flag) -> const char* {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << flag << "\n";
                return nullptr;
            }
            return argv[++i];
        };
        if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            std::exit(0);
        } else if (arg == "--out-dir") {
            const char* v = needValue("--out-dir");
            if (!v) return false;
            opts.outDir = v;
        } else if (arg == "--width") {
            const char* v = needValue("--width");
            if (!v) return false;
            opts.width = std::max(16, std::atoi(v));
        } else if (arg == "--height") {
            const char* v = needValue("--height");
            if (!v) return false;
            opts.height = std::max(16, std::atoi(v));
        } else if (arg == "--quality") {
            const char* v = needValue("--quality");
            if (!v) return false;
            const std::string q = v;
            if (q == "draft") opts.quality = QualityLevel::Draft;
            else if (q == "preview") opts.quality = QualityLevel::Preview;
            else if (q == "standard") opts.quality = QualityLevel::Standard;
            else if (q == "final") opts.quality = QualityLevel::Final;
            else {
                std::cerr << "Unknown quality level: " << q << "\n";
                return false;
            }
        } else if (arg == "--only") {
            const char* v = needValue("--only");
            if (!v) return false;
            opts.filter = v;
        } else if (arg == "--hdr") {
            opts.hdr = true;
        } else if (arg == "--bitdepth-sanity" || arg == "--selftest") {
            opts.bitdepthSanity = true;
        } else if (arg == "--parity-tol") {
            const char* v = needValue("--parity-tol");
            if (!v) return false;
            opts.parityTolPct = std::atof(v);
            if (!(opts.parityTolPct > 0.0)) {
                std::cerr << "Invalid --parity-tol value: " << v << "\n";
                return false;
            }
        } else {
            std::cerr << "Unknown argument: " << arg << "\n";
            printUsage(argv[0]);
            return false;
        }
    }
    return true;
}

// Smooth HDR -> 8-bit tone mapper for Beauty renders; linear clamp for debug modes.
uint8_t encodeChannel(float v, bool isDebug) {
    if (!std::isfinite(v)) v = 0.0f;
    float mapped = 0.0f;
    if (isDebug) {
        mapped = std::clamp(v, 0.0f, 1.0f);
    } else {
        const float pos = std::max(0.0f, v);
        const float tonemapped = 1.0f - std::exp(-pos * 1.25f);
        mapped = std::pow(std::clamp(tonemapped, 0.0f, 1.0f), 1.0f / 2.2f);
    }
    return static_cast<uint8_t>(std::lround(mapped * 255.0f));
}

bool writePPM(const std::filesystem::path& path, const FloatImage& img, bool isDebug) {
    if (img.empty()) return false;
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out << "P6\n" << img.width << " " << img.height << "\n255\n";
    std::vector<uint8_t> row(static_cast<size_t>(img.width) * 3u);
    for (int y = 0; y < img.height; ++y) {
        for (int x = 0; x < img.width; ++x) {
            const PixelF& p = img.at(x, y);
            const size_t idx = static_cast<size_t>(x) * 3u;
            row[idx + 0] = encodeChannel(p.r, isDebug);
            row[idx + 1] = encodeChannel(p.g, isDebug);
            row[idx + 2] = encodeChannel(p.b, isDebug);
        }
        out.write(reinterpret_cast<const char*>(row.data()), static_cast<std::streamsize>(row.size()));
    }
    return out.good();
}

// Scene 1: Point-light grid over subtle dark gradient + matching uniform far depth map.
struct ScenePair {
    FloatImage color;
    FloatImage depth;
};

ScenePair makeFlatBokehScene(int w, int h) {
    ScenePair s;
    s.color = aliris_test::makePointLightGrid(w, h, std::max(16, w / 10), 4.5f);
    // Add subtle background gradient so bloom/rim/lens effects have context.
    for (int y = 0; y < h; ++y) {
        const float fy = static_cast<float>(y) / static_cast<float>(std::max(1, h - 1));
        for (int x = 0; x < w; ++x) {
            const float fx = static_cast<float>(x) / static_cast<float>(std::max(1, w - 1));
            PixelF& p = s.color.at(x, y);
            p.r += 0.015f + 0.03f * fx;
            p.g += 0.020f + 0.02f * fy;
            p.b += 0.035f + 0.03f * (1.0f - fx);
        }
    }
    s.depth = FloatImage(w, h, {0.92f, 0.92f, 0.92f, 1.0f});
    return s;
}

// Scene 2: Composite foreground silhouette + foreground/background point lights + horizontal depth ramp.
ScenePair makeCompositeDepthScene(int w, int h) {
    ScenePair s;
    s.color = aliris_test::makePointLightGrid(w, h, std::max(18, w / 9), 4.0f);
    s.depth = aliris_test::makeHorizontalDepthRamp(w, h, false);

    // Foreground silhouette (center-left) at near depth = 0.06.
    const FloatImage silhouette = aliris_test::makeForegroundSilhouette(w, h);
    const int x0 = w / 5;
    const int x1 = w / 2;
    const int y0 = h / 5;
    const int y1 = 4 * h / 5;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (!s.color.inBounds(x, y)) continue;
            s.color.at(x, y) = silhouette.at(x, y);
            s.depth.at(x, y) = {0.06f, 0.06f, 0.06f, 1.0f};
        }
    }

    // Bright foreground specular dots on right-of-center near strip (depth = 0.04).
    const int step = std::max(20, h / 4);
    for (int y = step / 2; y < h; y += step) {
        const int x = static_cast<int>(0.16f * static_cast<float>(w));
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (s.color.inBounds(x + dx, y + dy)) {
                    const float falloff = (dx == 0 && dy == 0) ? 5.0f : 2.5f;
                    s.color.at(x + dx, y + dy) = {falloff, falloff * 0.92f, falloff * 0.80f, 1.0f};
                    s.depth.at(x + dx, y + dy) = {0.04f, 0.04f, 0.04f, 1.0f};
                }
            }
        }
    }
    return s;
}

// Scene 3: Calibrated geometric grid + horizontal depth ramp for focus breathing & CoC inspection.
ScenePair makeBreathingGridScene(int w, int h) {
    ScenePair s;
    s.color = FloatImage(w, h, {0.06f, 0.07f, 0.09f, 1.0f});
    s.depth = aliris_test::makeHorizontalDepthRamp(w, h, false);

    const int gridStep = std::max(12, std::min(w, h) / 8);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const bool onGrid = (x % gridStep == 0) || (y % gridStep == 0);
            const bool onBorder = (x < 3 || x >= w - 3 || y < 3 || y >= h - 3);
            const float dx = (static_cast<float>(x) - 0.5f * static_cast<float>(w)) / (0.25f * static_cast<float>(h));
            const float dy = (static_cast<float>(y) - 0.5f * static_cast<float>(h)) / (0.25f * static_cast<float>(h));
            const float r = std::sqrt(dx * dx + dy * dy);
            const bool onRing = std::fabs(r - 1.0f) < 0.06f;

            PixelF& p = s.color.at(x, y);
            if (onBorder) {
                p = {0.95f, 0.85f, 0.20f, 1.0f};
            } else if (onRing) {
                p = {0.20f, 0.90f, 0.95f, 1.0f};
            } else if (onGrid) {
                p = {0.55f, 0.60f, 0.70f, 1.0f};
            }
        }
    }
    return s;
}

RenderContext makeContext(const FloatImage& img, const IrisParams& params) {
    RenderContext ctx;
    ctx.width = img.width;
    ctx.height = img.height;
    ctx.pixelAspect = 1.0f;
    ctx.qualitySamples = aliris::samplesForQuality(params.quality);
    ctx.randomSeed = 0xA11715u;
    return ctx;
}

// Scene 4 (opt-in via --hdr / --bitdepth-sanity): 32-bit float HDR stress scene mirroring the
// AE 32-bpc anamorphic case — bright specular emitters (>1.0 linear), low-key gradient fill,
// and a near-to-far depth ramp with a foreground subject.
ScenePair makeHdrStressScene(int w, int h) {
    ScenePair s;
    s.color = FloatImage(w, h, {0.02f, 0.025f, 0.04f, 1.0f});
    s.depth = aliris_test::makeHorizontalDepthRamp(w, h, false);

    const int cols = 8;
    const int rows = 5;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const float cx = (0.09f + 0.82f * static_cast<float>(c) / static_cast<float>(cols - 1)) * static_cast<float>(w);
            const float cy = (0.13f + 0.74f * static_cast<float>(r) / static_cast<float>(rows - 1)) * static_cast<float>(h);
            const float intensity = 5.0f + 4.0f * static_cast<float>((r + c) % 3) / 2.0f;
            const int ix = static_cast<int>(std::lround(cx));
            const int iy = static_cast<int>(std::lround(cy));
            const int rad = std::max(2, std::min(w, h) / 45);
            for (int dy = -rad; dy <= rad; ++dy) {
                for (int dx = -rad; dx <= rad; ++dx) {
                    if (!s.color.inBounds(ix + dx, iy + dy)) continue;
                    const float fall = (dx == 0 && dy == 0) ? 1.0f : 0.55f;
                    s.color.at(ix + dx, iy + dy) = {
                        intensity * fall, intensity * 0.94f * fall, intensity * 0.82f * fall, 1.0f};
                }
            }
        }
    }

    // Smooth low-key background gradient (stresses dark-end precision in 32-bpc linear).
    for (int y = 0; y < h; ++y) {
        const float fy = static_cast<float>(y) / static_cast<float>(std::max(1, h - 1));
        for (int x = 0; x < w; ++x) {
            const float fx = static_cast<float>(x) / static_cast<float>(std::max(1, w - 1));
            PixelF& p = s.color.at(x, y);
            p.r += 0.02f + 0.06f * fx;
            p.g += 0.02f + 0.04f * fy;
            p.b += 0.04f + 0.07f * (1.0f - fx);
        }
    }

    // Mid-ground warm subject block (matches the AE FG_Subject layer).
    const int x0 = w / 3, x1 = x0 + std::max(8, w / 5);
    const int y0 = h / 3, y1 = y0 + std::max(8, h / 3);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (!s.color.inBounds(x, y)) continue;
            s.color.at(x, y) = {0.85f, 0.30f, 0.20f, 1.0f};
            s.depth.at(x, y) = {0.18f, 0.18f, 0.18f, 1.0f};
        }
    }
    return s;
}

// Simulates feeding the float core from an integer AE pixel buffer of the given bit depth:
// 8/16-bit buffers clamp to [0, 1] and quantize; 32-bit float preserves the full HDR range.
FloatImage quantizeForBitDepth(const FloatImage& src, int bits) {
    if (bits >= 32) return src;
    const float maxVal = (bits == 16) ? 65535.0f : 255.0f;
    FloatImage out = src;
    for (auto& p : out.pixels) {
        auto q = [maxVal](float v) {
            if (!std::isfinite(v)) return 0.0f;
            const float c = std::clamp(v, 0.0f, 1.0f);
            return std::round(c * maxVal) / maxVal;
        };
        p.r = q(p.r);
        p.g = q(p.g);
        p.b = q(p.b);
    }
    return out;
}

// Statistics in the same 0..255 display-encoded space that scripts/check_render_stats.py uses.
struct EncodedStats {
    double meanLuma = 0.0;
    int maxChannel = 0;
    double nearBlackPct = 0.0;
};

EncodedStats computeEncodedStats(const FloatImage& img, bool isDebug) {
    EncodedStats st;
    if (img.empty()) return st;
    double sumLuma = 0.0;
    size_t nearBlack = 0;
    for (const auto& p : img.pixels) {
        const int r = encodeChannel(p.r, isDebug);
        const int g = encodeChannel(p.g, isDebug);
        const int b = encodeChannel(p.b, isDebug);
        sumLuma += 0.2126 * r + 0.7152 * g + 0.0722 * b;
        st.maxChannel = std::max(st.maxChannel, std::max(r, std::max(g, b)));
        if (r < 8 && g < 8 && b < 8) ++nearBlack;
    }
    const double n = static_cast<double>(img.pixels.size());
    st.meanLuma = sumLuma / n;
    st.nearBlackPct = 100.0 * static_cast<double>(nearBlack) / n;
    return st;
}

// Asserts two things about 8 / 16 / 32-bit-equivalent input paths through the float core:
//  1) SDR parity: on an SDR-range scene (all pixels in [0, 1], like AE's solid-based comps)
//     8/16/32-bpc display-encoded means must agree within `tolPct` percent.
//  2) HDR no-collapse: on an HDR scene with >1.0 emitters, the 32-bpc float path must be
//     finite, non-near-black, and never darker than 85% of the 16-bpc clamped path
//     (legitimate HDR energy gain is allowed; the 32-bpc near-black collapse bug is not).
// Returns true when every assertion passes.
bool runBitDepthSanity(int w, int h, QualityLevel quality, double tolPct) {
    IrisParams p;
    aliris::applyLensPreset(LensPreset::Anamorphic40, p);
    p.quality = quality;
    p.depthSource = DepthSource::ExternalLayer;
    p.depthMode = DepthMode::Normalized;
    p.rackFocus = 0.25f;
    p.blurRadiusPx = 20.0f;
    p.anamorphicRatio = 2.0f;
    p.highlightGain = 2.0f;
    p.bloomAmount = 0.35f;
    p.mixPercent = 100.0f;

    // SDR-range variant of the HDR stress scene (emitters clamped to <= 1.0) for tight parity.
    ScenePair sdrScene = makeHdrStressScene(w, h);
    for (auto& px : sdrScene.color.pixels) {
        px.r = std::clamp(px.r, 0.0f, 1.0f);
        px.g = std::clamp(px.g, 0.0f, 1.0f);
        px.b = std::clamp(px.b, 0.0f, 1.0f);
    }
    ExternalInputs sdrExt;
    sdrExt.depthLayer = &sdrScene.depth;

    const int bitDepths[3] = {8, 16, 32};
    EncodedStats stats[3];
    bool ok = true;

    std::cout << "\n=== Bit-Depth Sanity (8 / 16 / 32-bit-equivalent input paths) ===\n"
              << "Scene A (SDR [0,1] anamorphic parity): " << w << "x" << h
              << "  samples=" << aliris::samplesForQuality(quality)
              << "  tol=" << std::fixed << std::setprecision(1) << tolPct << "%\n"
              << std::left << std::setw(8) << "STATUS" << std::setw(8) << "PATH"
              << std::right << std::setw(12) << "MEAN(0-255)" << std::setw(10) << "MAX"
              << std::setw(10) << "NB%" << std::setw(10) << "FINITE" << "\n";

    for (int i = 0; i < 3; ++i) {
        const FloatImage input = quantizeForBitDepth(sdrScene.color, bitDepths[i]);
        RenderStats rs;
        const FloatImage output =
            aliris::renderIrisFrame(input, sdrExt, p, makeContext(input, p), &rs);
        stats[i] = computeEncodedStats(output, false);
        const bool finite = aliris_test::allFinite(output) && !output.empty();
        const bool bright = stats[i].maxChannel >= 60 && stats[i].meanLuma >= 5.0;
        const bool pass = finite && bright;
        if (!pass) ok = false;
        std::cout << std::left << std::setw(8) << (pass ? "PASS" : "FAIL")
                  << std::setw(8) << (std::to_string(bitDepths[i]) + "bpc")
                  << std::right << std::fixed << std::setprecision(2)
                  << std::setw(12) << stats[i].meanLuma
                  << std::setw(10) << stats[i].maxChannel
                  << std::setw(10) << std::setprecision(1) << stats[i].nearBlackPct
                  << std::setw(10) << (finite ? "YES" : "NO") << "\n";
        if (!pass) {
            std::cerr << "  [FAIL] SDR " << bitDepths[i] << "bpc path: finite=" << finite
                      << " max=" << stats[i].maxChannel
                      << " mean=" << stats[i].meanLuma << "\n";
        }
    }

    const int pairs[3][2] = {{0, 1}, {0, 2}, {1, 2}};
    for (int i = 0; i < 3; ++i) {
        const int a = pairs[i][0];
        const int b = pairs[i][1];
        const double denom = std::max(1e-6, 0.5 * (stats[a].meanLuma + stats[b].meanLuma));
        const double relPct = 100.0 * std::fabs(stats[a].meanLuma - stats[b].meanLuma) / denom;
        const bool pass = relPct <= tolPct;
        if (!pass) ok = false;
        std::cout << "  [" << (pass ? "PASS" : "FAIL") << "] SDR "
                  << bitDepths[a] << "bpc vs " << bitDepths[b] << "bpc: rel_mean_diff="
                  << std::fixed << std::setprecision(2) << relPct << "% (tol=" << tolPct << "%)\n";
    }

    // Scene B: HDR emitters (>1.0) through 16-bpc clamped vs 32-bpc float.
    const ScenePair hdrScene = makeHdrStressScene(w, h);
    ExternalInputs hdrExt;
    hdrExt.depthLayer = &hdrScene.depth;
    RenderStats rs16, rs32;
    const FloatImage in16 = quantizeForBitDepth(hdrScene.color, 16);
    const FloatImage out16 = aliris::renderIrisFrame(in16, hdrExt, p, makeContext(in16, p), &rs16);
    const FloatImage out32 =
        aliris::renderIrisFrame(hdrScene.color, hdrExt, p, makeContext(hdrScene.color, p), &rs32);
    const EncodedStats st16 = computeEncodedStats(out16, false);
    const EncodedStats st32 = computeEncodedStats(out32, false);
    const bool fin32 = aliris_test::allFinite(out32) && !out32.empty();
    const bool bright32 = st32.maxChannel >= 60 && st32.meanLuma >= 5.0;
    const bool noCollapse = st32.meanLuma >= 0.85 * st16.meanLuma;
    const bool hdrPass = fin32 && bright32 && noCollapse;
    if (!hdrPass) ok = false;
    std::cout << "Scene B (HDR >1.0 no-collapse):\n"
              << "  [" << (hdrPass ? "PASS" : "FAIL") << "] 32bpc HDR mean="
              << std::fixed << std::setprecision(2) << st32.meanLuma
              << " max=" << st32.maxChannel
              << " finite=" << (fin32 ? "YES" : "NO")
              << " vs 16bpc clamped mean=" << st16.meanLuma
              << " (ratio=" << std::setprecision(3)
              << (st32.meanLuma / std::max(1e-6, st16.meanLuma)) << "x, must be >= 0.850x)\n";

    std::cout << "Bit-depth sanity result: " << (ok ? "PASS" : "FAIL") << "\n";
    return ok;
}

struct RenderRecord {
    std::string name;
    int width = 0;
    int height = 0;
    int samples = 0;
    double elapsedMs = 0.0;
    float meanLuma = 0.0f;
    bool finite = false;
    bool wrote = false;
};

bool runSingleDemo(const std::string& filename,
                   const std::filesystem::path& outDir,
                   const FloatImage& input,
                   const ExternalInputs& external,
                   const IrisParams& params,
                   std::vector<RenderRecord>& records) {
    RenderContext ctx = makeContext(input, params);
    RenderStats stats;
    const auto t0 = std::chrono::steady_clock::now();
    FloatImage output = aliris::renderIrisFrame(input, external, params, ctx, &stats);
    const auto t1 = std::chrono::steady_clock::now();
    const double wallMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double elapsed = (stats.elapsedMs > 0.0) ? stats.elapsedMs : wallMs;

    const bool isDebug = (params.displayMode != DisplayMode::Beauty);
    const std::filesystem::path outPath = outDir / filename;
    const bool wrote = writePPM(outPath, output, isDebug);
    const float meanLuma = aliris_test::averageLuminance(output);
    const bool finite = aliris_test::allFinite(output) && !output.empty();

    RenderRecord rec;
    rec.name = filename;
    rec.width = output.width;
    rec.height = output.height;
    rec.samples = stats.samplesUsed;
    rec.elapsedMs = elapsed;
    rec.meanLuma = meanLuma;
    rec.finite = finite;
    rec.wrote = wrote;
    records.push_back(rec);

    std::cout << "  [" << (finite && wrote ? "OK" : "FAIL") << "] "
              << std::left << std::setw(34) << filename
              << " " << output.width << "x" << output.height
              << "  samples=" << std::setw(4) << stats.samplesUsed
              << "  elapsed=" << std::fixed << std::setprecision(2) << std::setw(8) << elapsed << " ms"
              << "  mean_luma=" << std::setprecision(4) << meanLuma
              << "  finite=" << (finite ? "YES" : "NO")
              << "  -> " << outPath.string() << "\n";
    return finite && wrote;
}

}  // namespace

int main(int argc, char** argv) {
    CliOptions opts;
    if (!parseArgs(argc, argv, opts)) {
        return 2;
    }

    std::error_code ec;
    std::filesystem::create_directories(opts.outDir, ec);
    if (ec) {
        std::cerr << "Failed to create output directory " << opts.outDir << ": " << ec.message() << "\n";
        return 1;
    }

    const int W = opts.width;
    const int H = opts.height;
    const ScenePair flatScene = makeFlatBokehScene(W, H);
    const ScenePair compScene = makeCompositeDepthScene(W, H);
    const ScenePair gridScene = makeBreathingGridScene(W, H);

    ExternalInputs flatExt;
    flatExt.depthLayer = &flatScene.depth;

    ExternalInputs compExt;
    compExt.depthLayer = &compScene.depth;

    ExternalInputs gridExt;
    gridExt.depthLayer = &gridScene.depth;

    auto baseParams = [&]() {
        IrisParams p;
        p.quality = opts.quality;
        p.depthSource = DepthSource::ExternalLayer;
        p.depthMode = DepthMode::Normalized;
        p.rackFocus = 0.35f;
        p.blurRadiusPx = 18.0f;
        p.focusBand = 0.03f;
        p.highlightGain = 2.0f;
        p.rimIntensity = 0.45f;
        p.bloomAmount = 0.12f;
        p.mixPercent = 100.0f;
        return p;
    };

    struct DemoCase {
        const char* filename;
        const ScenePair* scene;
        const ExternalInputs* ext;
        IrisParams params;
    };

    std::vector<DemoCase> demos;

    // 01: Identity pass-through (blur = 0)
    {
        IrisParams p = baseParams();
        p.blurRadiusPx = 0.0f;
        p.highlightGain = 1.0f;
        p.rimIntensity = 0.0f;
        p.bloomAmount = 0.0f;
        demos.push_back({"01_identity.ppm", &compScene, &compExt, p});
    }

    // 02: Round bokeh on uniform far point-light grid
    {
        IrisParams p = baseParams();
        p.apertureShape = ApertureShape::Round;
        p.roundness = 1.0f;
        p.blurRadiusPx = 20.0f;
        demos.push_back({"02_round_bokeh.ppm", &flatScene, &flatExt, p});
    }

    // 03: 6-blade polygonal iris
    {
        IrisParams p = baseParams();
        p.apertureShape = ApertureShape::Polygon;
        p.blades = 6;
        p.roundness = 0.0f;
        p.rotationDeg = 15.0f;
        p.bladeSoftness = 0.015f;
        p.blurRadiusPx = 20.0f;
        demos.push_back({"03_hex_blades.ppm", &flatScene, &flatExt, p});
    }

    // 04: Heart aperture with both foreground (flipped 180°) and background bokeh
    {
        IrisParams p = baseParams();
        p.apertureShape = ApertureShape::Heart;
        p.rackFocus = 0.50f;
        p.focusBand = 0.06f;
        p.blurRadiusPx = 16.0f;
        p.spreadForeground = true;
        p.highlightGain = 2.4f;
        demos.push_back({"04_heart_foreground_background.ppm", &compScene, &compExt, p});
    }

    // 05: Petzval swirl = 1.4
    {
        IrisParams p = baseParams();
        p.apertureShape = ApertureShape::Round;
        p.swirl = 1.4f;
        p.catEyeVignette = 0.55f;
        p.rimIntensity = 0.85f;
        p.blurRadiusPx = 22.0f;
        demos.push_back({"05_petzval_swirl.ppm", &flatScene, &flatExt, p});
    }

    // 06: Positive coma
    {
        IrisParams p = baseParams();
        p.apertureShape = ApertureShape::Round;
        p.coma = 32.0f;
        p.blurRadiusPx = 18.0f;
        demos.push_back({"06_coma_positive.ppm", &flatScene, &flatExt, p});
    }

    // 07: Negative coma
    {
        IrisParams p = baseParams();
        p.apertureShape = ApertureShape::Round;
        p.coma = -32.0f;
        p.blurRadiusPx = 18.0f;
        demos.push_back({"07_coma_negative.ppm", &flatScene, &flatExt, p});
    }

    // 08: Astigmatism (sagittal vs tangential focus split)
    {
        IrisParams p = baseParams();
        p.apertureShape = ApertureShape::Round;
        p.astigmatism = 30.0f;
        p.rimIntensity = 0.6f;
        p.blurRadiusPx = 20.0f;
        demos.push_back({"08_astigmatism.ppm", &flatScene, &flatExt, p});
    }

    // 09: Anamorphic 2.0x bokeh squeeze
    {
        IrisParams p = baseParams();
        aliris::applyLensPreset(LensPreset::Anamorphic40, p);
        p.quality = opts.quality;
        p.depthSource = DepthSource::ExternalLayer;
        p.depthMode = DepthMode::Normalized;
        p.rackFocus = 0.35f;
        p.blurRadiusPx = 20.0f;
        p.anamorphicRatio = 2.0f;
        p.highlightGain = 2.2f;
        demos.push_back({"09_anamorphic.ppm", &flatScene, &flatExt, p});
    }

    // 11: CoC debug visualization on composite depth scene
    {
        IrisParams p = baseParams();
        p.rackFocus = 0.50f;
        p.blurRadiusPx = 24.0f;
        p.displayMode = DisplayMode::CoC;
        demos.push_back({"11_coc_debug.ppm", &compScene, &compExt, p});
    }

    // 12: Aperture preview display mode
    {
        IrisParams p = baseParams();
        p.apertureShape = ApertureShape::Polygon;
        p.blades = 6;
        p.roundness = 0.15f;
        p.rotationDeg = 15.0f;
        p.displayMode = DisplayMode::Aperture;
        demos.push_back({"12_aperture_preview.ppm", &flatScene, &flatExt, p});
    }

    // 13 (opt-in via --hdr): 32-bit float HDR anamorphic scene mirroring AE Test C / C2.
    ScenePair hdrScene;
    ExternalInputs hdrExt;
    if (opts.hdr) {
        hdrScene = makeHdrStressScene(W, H);
        hdrExt.depthLayer = &hdrScene.depth;
        IrisParams p;
        aliris::applyLensPreset(LensPreset::Anamorphic40, p);
        p.quality = opts.quality;
        p.depthSource = DepthSource::ExternalLayer;
        p.depthMode = DepthMode::Normalized;
        p.rackFocus = 0.25f;
        p.blurRadiusPx = 20.0f;
        p.anamorphicRatio = 2.0f;
        p.highlightGain = 2.0f;
        p.bloomAmount = 0.35f;
        p.mixPercent = 100.0f;
        demos.push_back({"13_hdr_anamorphic_32f.ppm", &hdrScene, &hdrExt, p});
    }

    std::cout << "=== CineIris Offline Visual Render Suite ===\n"
              << "Resolution: " << W << "x" << H
              << "  Quality samples: " << aliris::samplesForQuality(opts.quality)
              << "  Output dir: " << opts.outDir.string() << "\n\n";

    std::vector<RenderRecord> records;
    int failures = 0;
    int executed = 0;

    for (const auto& demo : demos) {
        const std::string fname = demo.filename;
        if (!opts.filter.empty() && fname.find(opts.filter) == std::string::npos) {
            continue;
        }
        ++executed;
        if (!runSingleDemo(fname, opts.outDir, demo.scene->color, *demo.ext, demo.params, records)) {
            ++failures;
        }
    }

    // 10: Focus breathing near vs far split-frame comparison
    const std::string breathingName = "10_breathing_near_vs_far.ppm";
    if (opts.filter.empty() || breathingName.find(opts.filter) != std::string::npos) {
        ++executed;
        IrisParams pNear = baseParams();
        pNear.depthSource = DepthSource::FlatPlane;
        pNear.blurRadiusPx = 0.0f;
        pNear.highlightGain = 1.0f;
        pNear.rimIntensity = 0.0f;
        pNear.bloomAmount = 0.0f;
        pNear.breathingEnabled = true;
        pNear.breathingAmount = 0.35f;
        pNear.breathingX = 1.0f;
        pNear.breathingY = 1.0f;
        pNear.focusNearM = 0.85f;
        pNear.focusFarM = 8.0f;
        pNear.focusDistanceM = pNear.focusNearM;
        pNear.rackFocus = 0.0f;

        IrisParams pFar = pNear;
        pFar.focusDistanceM = pFar.focusFarM;
        pFar.rackFocus = 1.0f;

        RenderStats statsNear;
        RenderStats statsFar;
        const auto t0 = std::chrono::steady_clock::now();
        FloatImage imgNear = aliris::renderIrisFrame(gridScene.color, gridExt, pNear,
                                                     makeContext(gridScene.color, pNear), &statsNear);
        FloatImage imgFar = aliris::renderIrisFrame(gridScene.color, gridExt, pFar,
                                                    makeContext(gridScene.color, pFar), &statsFar);
        const auto t1 = std::chrono::steady_clock::now();
        const double wallMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        // Stitch left half (near focus) and right half (far focus) with a 2px white divider.
        FloatImage stitched(W, H, {0.0f, 0.0f, 0.0f, 1.0f});
        const int mid = W / 2;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                if (x == mid || x == mid - 1) {
                    stitched.at(x, y) = {1.0f, 1.0f, 1.0f, 1.0f};
                } else if (x < mid) {
                    stitched.at(x, y) = imgNear.sampleBilinear(static_cast<float>(x) * 2.0f, static_cast<float>(y));
                } else {
                    stitched.at(x, y) = imgFar.sampleBilinear(static_cast<float>(x - mid) * 2.0f, static_cast<float>(y));
                }
            }
        }

        const std::filesystem::path outPath = opts.outDir / breathingName;
        const bool wrote = writePPM(outPath, stitched, false);
        const float meanLuma = aliris_test::averageLuminance(stitched);
        const bool finite = aliris_test::allFinite(stitched) && !stitched.empty();
        const double elapsed = (statsNear.elapsedMs + statsFar.elapsedMs > 0.0)
                                   ? (statsNear.elapsedMs + statsFar.elapsedMs)
                                   : wallMs;

        RenderRecord rec;
        rec.name = breathingName;
        rec.width = stitched.width;
        rec.height = stitched.height;
        rec.samples = statsNear.samplesUsed + statsFar.samplesUsed;
        rec.elapsedMs = elapsed;
        rec.meanLuma = meanLuma;
        rec.finite = finite;
        rec.wrote = wrote;
        records.push_back(rec);

        std::cout << "  [" << (finite && wrote ? "OK" : "FAIL") << "] "
                  << std::left << std::setw(34) << breathingName
                  << " " << stitched.width << "x" << stitched.height
                  << "  samples=" << std::setw(4) << rec.samples
                  << "  elapsed=" << std::fixed << std::setprecision(2) << std::setw(8) << elapsed << " ms"
                  << "  mean_luma=" << std::setprecision(4) << meanLuma
                  << "  finite=" << (finite ? "YES" : "NO")
                  << "  -> " << outPath.string() << "\n";
        if (!(finite && wrote)) ++failures;
    }

    double totalMs = 0.0;
    for (const auto& r : records) totalMs += r.elapsedMs;

    std::cout << "\nSummary: " << records.size() << "/" << executed
              << " renders written, failures=" << failures
              << ", total_elapsed=" << std::fixed << std::setprecision(2) << totalMs << " ms\n";

    bool sanityOk = true;
    if (opts.bitdepthSanity) {
        sanityOk = runBitDepthSanity(W, H, opts.quality, opts.parityTolPct);
    }
    return (failures == 0 && executed > 0 && sanityOk) ? 0 : 1;
}
