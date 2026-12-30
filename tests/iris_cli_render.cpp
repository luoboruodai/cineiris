// KinoLens — Offline CLI Visual Test Renderer & Fixture Dumper
// Default invocation renders the exact original 12-scene v1 PPM suite.
// --dump-raw <dir> additionally writes pre-PPM linear float32 RGBA .kraw files
// (plus the extended v1-compatible parity fixture suite) outside the render timer.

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
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "core/iris_param_spec.h"
#include "core/iris_types.h"
#include "core/module_interfaces.h"
#include "core/render_pipeline.h"
#include "test_helpers.h"

namespace {

using aliris::ApertureShape;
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
using aliris_test::CliFixture;
using aliris_test::CliFixtureKind;

struct CliOptions {
    std::filesystem::path outDir;
    std::filesystem::path dumpRawDir;
    std::filesystem::path statsFile;
    int width = 320;
    int height = 180;
    QualityLevel quality = QualityLevel::Preview;
    bool qualityExplicitlySet = false;  // True whenever --quality appears on argv (even preview)
    std::string filter;
    std::vector<std::string> benchCases;  // --bench-case names (typical_i / typical_ii / ...)
    bool hdr = false;
    bool v2Scenes = false;      // Opt-in v2 showcase scenes (23+); never in default suite
    bool parityFixtures = false;// Explicit request for extended v1 parity scenes without --dump-raw
    bool noPpm = false;
    int repeat = 1;
    int warmup = 0;
    int threads = 0;            // 0 = auto, >0 pinned worker budget
    bool bitdepthSanity = false;
    double parityTolPct = 12.0;
};

std::filesystem::path defaultOutputDir() {
    namespace fs = std::filesystem;
    if (fs::exists("src/core/iris_types.h")) return fs::path("work/renders");
    if (fs::exists("../src/core/iris_types.h")) return fs::path("../work/renders");
    return fs::path("work/renders");
}

void printUsage(const char* argv0) {
    std::cout
        << "Usage: " << argv0 << " [options]\n"
        << "Default (no options) renders the exact original 12 PPM scenes.\n"
        << "Options:\n"
        << "  --out-dir <path>      Output directory for PPM renders (default: work/renders)\n"
        << "  --width <px>          Frame width (default: 320)\n"
        << "  --height <px>         Frame height (default: 180)\n"
        << "  --quality <level>     draft | preview | standard | final (default: preview);\n"
        << "                        explicit flag overrides fixture-preset quality on every case\n"
        << "  --only <substring>    Render only scenes whose filename contains <substring>\n"
        << "  --hdr                 Include 13_hdr_anamorphic_32f.ppm in PPM output\n"
        << "  --v2-scenes           Also render v2 showcase scenes 23+ (streak, ghosts, halation,\n"
        << "                        grain, rolloff, letterbox, CinemaScope preset, ring pupil)\n"
        << "  --dump-raw <dir>      Write pre-PPM linear float32 RGBA <stem>.kraw files to <dir>;\n"
        << "                        also includes extended v1 parity fixtures (excluding v2-only\n"
        << "                        showcases unless --v2-scenes is also given). Excluded from timing.\n"
        << "  --no-ppm              Do not write PPM files (raw/stats output still written)\n"
        << "  --repeat N            Timed renders per selected scene (default: 1)\n"
        << "  --warmup K            Untimed warmup renders before timed repeats (default: 0)\n"
        << "  --threads N           Worker override: 0 = auto, 1/4/8 = pinned budget (default: 0)\n"
        << "  --stats-file <path>   Write key=value timing/stage records for external harnesses\n"
        << "  --bench-case <name>   Render benchmark-only case: typical_i, typical_ii, typical_iii,\n"
        << "                        optics_02_input (KINOLENS_V2 build), or 'all'. Repeatable.\n"
        << "  --bitdepth-sanity     Assert 8/16/32-bit-equivalent input paths agree in brightness\n"
        << "                        and none collapses to near-black (alias: --selftest)\n"
        << "  --parity-tol <pct>    Relative encoded-mean tolerance for --bitdepth-sanity (default: 12)\n"
        << "  -h, --help            Show this help message\n";
}

std::vector<std::string> splitComma(const std::string& s) {
    std::vector<std::string> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ',')) {
        if (!item.empty()) out.push_back(item);
    }
    return out;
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
        } else if (arg == "--dump-raw") {
            const char* v = needValue("--dump-raw");
            if (!v) return false;
            opts.dumpRawDir = v;
        } else if (arg == "--stats-file") {
            const char* v = needValue("--stats-file");
            if (!v) return false;
            opts.statsFile = v;
        } else if (arg == "--width") {
            const char* v = needValue("--width");
            if (!v) return false;
            opts.width = std::max(1, std::atoi(v));
        } else if (arg == "--height") {
            const char* v = needValue("--height");
            if (!v) return false;
            opts.height = std::max(1, std::atoi(v));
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
            opts.qualityExplicitlySet = true;
        } else if (arg == "--only") {
            const char* v = needValue("--only");
            if (!v) return false;
            opts.filter = v;
        } else if (arg == "--repeat") {
            const char* v = needValue("--repeat");
            if (!v) return false;
            opts.repeat = std::max(1, std::atoi(v));
        } else if (arg == "--warmup") {
            const char* v = needValue("--warmup");
            if (!v) return false;
            opts.warmup = std::max(0, std::atoi(v));
        } else if (arg == "--threads") {
            const char* v = needValue("--threads");
            if (!v) return false;
            opts.threads = std::max(0, std::atoi(v));
        } else if (arg == "--hdr") {
            opts.hdr = true;
        } else if (arg == "--v2-scenes") {
            opts.v2Scenes = true;
        } else if (arg == "--parity-fixtures") {
            opts.parityFixtures = true;
        } else if (arg == "--no-ppm") {
            opts.noPpm = true;
        } else if (arg == "--bench-case") {
            const char* v = needValue("--bench-case");
            if (!v) return false;
            auto items = splitComma(v);
            opts.benchCases.insert(opts.benchCases.end(), items.begin(), items.end());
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

    aliris_test::ScenePair sdrScene = aliris_test::makeHdrStressScene(w, h);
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
            aliris::renderIrisFrame(input, sdrExt, p, aliris_test::makeCliRenderContext(input, p), &rs);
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
                      << " max=" << stats[i].maxChannel << " mean=" << stats[i].meanLuma << "\n";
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
                  << bitDepths[a] << "bpc vs " << bitDepths[b] << "bpc: rel="
                  << std::fixed << std::setprecision(2) << relPct << "% (tol=" << tolPct << "%)\n";
    }

    const aliris_test::ScenePair hdrScene = aliris_test::makeHdrStressScene(w, h);
    ExternalInputs hdrExt;
    hdrExt.depthLayer = &hdrScene.depth;
    RenderStats rs16, rs32;
    const FloatImage in16 = quantizeForBitDepth(hdrScene.color, 16);
    const FloatImage out16 = aliris::renderIrisFrame(in16, hdrExt, p,
                                                     aliris_test::makeCliRenderContext(in16, p), &rs16);
    const FloatImage out32 = aliris::renderIrisFrame(hdrScene.color, hdrExt, p,
                                                     aliris_test::makeCliRenderContext(hdrScene.color, p), &rs32);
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

double medianOf(std::vector<double> v) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const size_t n = v.size();
    return (n % 2 == 1) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

double nearestRankP95(std::vector<double> v) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const size_t rank = std::max<size_t>(1, static_cast<size_t>(std::ceil(0.95 * v.size())));
    return v[std::min(v.size() - 1, rank - 1)];
}

std::string joinSamples(const std::vector<double>& v) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(6);
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) os << ',';
        os << v[i];
    }
    return os.str();
}

struct RenderRecord {
    std::string name;       // stem + ".ppm" for compatibility with PPM filenames
    std::string stem;
    int width = 0;
    int height = 0;
    int qualityLevel = 2;         // IrisParams.quality enum value (1=draft..4=final)
    int samples = 0;
    int qualitySamples = 0;
    double elapsedMs = 0.0;       // Median wall ms per frame (no I/O)
    double p95Ms = 0.0;           // Nearest-rank p95 wall ms
    double internalMedianMs = 0.0;
    double depthMs = 0.0;
    double pupilMs = 0.0;
    double gatherMs = 0.0;
    double finishMs = 0.0;
    bool usedUniformGather = false;
    double activePixelFraction = 0.0;
    double changedPixelFraction = 0.0;
    std::vector<double> wallSamplesMs;
    float meanLuma = 0.0f;
    bool finite = false;
    bool wrote = false;
    bool dumpedRaw = false;
    bool ok = false;
};

bool runSingleDemo(const CliFixture& fixture,
                   const CliOptions& opts,
                   std::vector<RenderRecord>& records) {
    RenderRecord rec;
    rec.stem = fixture.stem;
    rec.name = fixture.stem + ".ppm";
    rec.wallSamplesMs.reserve(static_cast<size_t>(opts.repeat));
    std::vector<double> internalSamples, depthSamples, pupilSamples, gatherSamples, finishSamples;
    RenderStats lastStats;
    FloatImage output;

    // Warmups are untimed and excluded from every reported statistic.
    for (int k = 0; k < opts.warmup; ++k) {
        auto warm = aliris_test::renderCliFixture(fixture);
        output = std::move(warm.image);
    }

    bool anyUniform = false;
    for (int r = 0; r < opts.repeat; ++r) {
        // Timer covers only in-core render (including allocations/finishing), never I/O.
        const auto t0 = std::chrono::steady_clock::now();
        auto run = aliris_test::renderCliFixture(fixture);
        const auto t1 = std::chrono::steady_clock::now();
        const double wallMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        rec.wallSamplesMs.push_back(wallMs);
        internalSamples.push_back(run.stats.elapsedMs);
        output = std::move(run.image);
        lastStats = run.stats;
#ifdef KINOLENS_V2
        double d = 0.0, p = 0.0, g = 0.0, fin = 0.0;
        for (const auto& ps : run.passStats) {
            d += ps.depthMs;
            p += ps.pupilMs;
            g += ps.gatherMs;
            fin += ps.finishMs;
            anyUniform = anyUniform || ps.usedUniformGather;
        }
        depthSamples.push_back(d);
        pupilSamples.push_back(p);
        gatherSamples.push_back(g);
        finishSamples.push_back(fin);
#endif
    }

    const bool isDebug = (fixture.params.displayMode != DisplayMode::Beauty);
    rec.width = output.width;
    rec.height = output.height;
    rec.samples = lastStats.samplesUsed;
    rec.qualityLevel = static_cast<int>(fixture.params.quality);
    rec.qualitySamples = aliris::samplesForQuality(fixture.params.quality);
    rec.elapsedMs = medianOf(rec.wallSamplesMs);
    rec.p95Ms = nearestRankP95(rec.wallSamplesMs);
    rec.internalMedianMs = medianOf(internalSamples);
    rec.depthMs = medianOf(depthSamples);
    rec.pupilMs = medianOf(pupilSamples);
    rec.gatherMs = medianOf(gatherSamples);
    rec.finishMs = medianOf(finishSamples);
    rec.usedUniformGather = anyUniform;
    rec.meanLuma = aliris_test::averageLuminance(output);
    rec.finite = aliris_test::allFinite(output) && !output.empty();

    // Active footprint proxy: CoC >= 0.5 px; changed fraction uses Beauty output delta.
    size_t activeCount = 0, changedCount = 0;
    try {
        ExternalInputs ext{fixture.hasDepth ? &fixture.depth : nullptr,
                           fixture.hasAperture ? &fixture.aperture : nullptr};
        const RenderContext ctx = aliris_test::makeCliRenderContext(
            fixture.input, fixture.params, fixture.pixelAspect, fixture.downsampleAspect,
            fixture.randomSeed);
        const auto coc = aliris::computeDepthAndCoC(fixture.input, ext.depthLayer, fixture.params, ctx);
        const size_t n = static_cast<size_t>(std::max(0, fixture.input.width)) *
                         static_cast<size_t>(std::max(0, fixture.input.height));
        for (size_t i = 0; i < n; ++i) {
            if (i < coc.cocAbs.data.size() && coc.cocAbs.data[i] >= 0.5f) ++activeCount;
            if (i < fixture.input.pixels.size() && i < output.pixels.size()) {
                const PixelF& a = fixture.input.pixels[i];
                const PixelF& b = output.pixels[i];
                if (std::fabs(a.r - b.r) > 1e-5f || std::fabs(a.g - b.g) > 1e-5f ||
                    std::fabs(a.b - b.b) > 1e-5f || std::fabs(a.a - b.a) > 1e-5f) {
                    ++changedCount;
                }
            }
        }
        if (n > 0) {
            rec.activePixelFraction = static_cast<double>(activeCount) / static_cast<double>(n);
            rec.changedPixelFraction = static_cast<double>(changedCount) / static_cast<double>(n);
        }
    } catch (...) {
        rec.activePixelFraction = 0.0;
    }

    // All file writes happen strictly after the render timer has stopped.
    rec.wrote = opts.noPpm ? true : writePPM(opts.outDir / rec.name, output, isDebug);
    if (!opts.dumpRawDir.empty()) {
        const uint32_t flags = fixture.exact ? aliris_test::kRawFlagExact : 0u;
        rec.dumpedRaw = aliris_test::writeRawFloatImage(opts.dumpRawDir / (fixture.stem + ".kraw"),
                                                        output, flags);
    } else {
        rec.dumpedRaw = true;
    }
    rec.ok = rec.finite && rec.wrote && rec.dumpedRaw;
    records.push_back(rec);

    std::cout << "  [" << (rec.ok ? "OK" : "FAIL") << "] "
              << std::left << std::setw(34) << rec.name
              << " " << rec.width << "x" << rec.height
              << "  samples=" << std::setw(4) << rec.samples
              << "  elapsed=" << std::fixed << std::setprecision(2) << std::setw(8) << rec.elapsedMs << " ms"
              << "  p95=" << std::setw(8) << rec.p95Ms << " ms"
              << "  mean_luma=" << std::setprecision(4) << rec.meanLuma
              << "  finite=" << (rec.finite ? "YES" : "NO");
    if (!opts.noPpm) std::cout << "  -> " << (opts.outDir / rec.name).string();
    if (!opts.dumpRawDir.empty()) {
        std::cout << "  raw=" << (rec.dumpedRaw ? "OK" : "FAIL");
    }
    std::cout << "\n";
    return rec.ok;
}

bool writeStatsFile(const std::filesystem::path& path, const std::vector<RenderRecord>& records) {
    if (path.empty()) return true;
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::trunc);
    if (!out) return false;
    out << std::fixed << std::setprecision(6);
    for (size_t i = 0; i < records.size(); ++i) {
        const auto& r = records[i];
        if (i) out << "---\n";
        out << "fixture=" << r.stem << "\n"
            << "filename=" << r.name << "\n"
            << "width=" << r.width << "\n"
            << "height=" << r.height << "\n"
            << "quality_level=" << r.qualityLevel << "\n"
            << "samples_per_frame=" << r.qualitySamples << "\n"
            << "quality_samples=" << r.qualitySamples << "\n"
            << "samples_used=" << r.samples << "\n"
            << "wall_median_ms=" << r.elapsedMs << "\n"
            << "wall_p95_ms=" << r.p95Ms << "\n"
            << "internal_median_ms=" << r.internalMedianMs << "\n"
            << "depth_median_ms=" << r.depthMs << "\n"
            << "pupil_median_ms=" << r.pupilMs << "\n"
            << "gather_median_ms=" << r.gatherMs << "\n"
            << "finish_median_ms=" << r.finishMs << "\n"
            << "uniform_gather=" << (r.usedUniformGather ? 1 : 0) << "\n"
            << "active_pixel_fraction=" << r.activePixelFraction << "\n"
            << "changed_pixel_fraction=" << r.changedPixelFraction << "\n"
            << "mean_luma=" << r.meanLuma << "\n"
            << "finite=" << (r.finite ? 1 : 0) << "\n"
            << "wall_samples_ms=" << joinSamples(r.wallSamplesMs) << "\n";
    }
    return out.good();
}

bool matchesFilter(const CliFixture& f, const std::string& filter) {
    if (filter.empty()) return true;
    return (f.stem + ".ppm").find(filter) != std::string::npos ||
           f.stem.find(filter) != std::string::npos;
}

void appendUnique(std::vector<CliFixture>& dst, const CliFixture& item) {
    for (const auto& existing : dst) {
        if (existing.stem == item.stem) return;
    }
    dst.push_back(item);
}

bool selectBenchCase(const std::string& requested, std::vector<CliFixture>& selected) {
    const std::vector<CliFixture> typical = aliris_test::makeTypicalBenchmarkFixtures();
    auto matchOne = [&](const std::string& key, const CliFixture& f) {
        if (requested == key || requested == f.stem) {
            appendUnique(selected, f);
            return true;
        }
        return false;
    };
    if (requested == "all") {
        for (const auto& f : typical) appendUnique(selected, f);
#ifdef KINOLENS_V2
        appendUnique(selected, aliris_test::makeOptics02InputBenchmarkFixture());
#endif
        return true;
    }
    bool found = false;
    for (const auto& f : typical) {
        const std::string shortName =
            f.stem.find("typical_i_auto") == 0 ? "typical_i" :
            f.stem.find("typical_ii_") == 0 ? "typical_ii" :
            f.stem.find("typical_iii_") == 0 ? "typical_iii" : f.stem;
        found = matchOne(shortName, f) || found;
    }
#ifdef KINOLENS_V2
    const CliFixture optics = aliris_test::makeOptics02InputBenchmarkFixture();
    found = matchOne("optics_02_input", optics) || found;
#endif
    return found;
}

}  // namespace

int main(int argc, char** argv) {
    CliOptions opts;
    if (!parseArgs(argc, argv, opts)) return 2;

    std::error_code ec;
    if (!opts.noPpm) {
        std::filesystem::create_directories(opts.outDir, ec);
        if (ec) {
            std::cerr << "Failed to create output directory " << opts.outDir << ": " << ec.message() << "\n";
            return 1;
        }
    }
    if (!opts.dumpRawDir.empty()) {
        std::filesystem::create_directories(opts.dumpRawDir, ec);
        if (ec) {
            std::cerr << "Failed to create raw directory " << opts.dumpRawDir << ": " << ec.message() << "\n";
            return 1;
        }
    }

    aliris::detail::setThreadCountOverride(opts.threads);

    const int W = opts.width, H = opts.height;
    // Default main list is the exact 12-case v1 suite (order 01..09, 11, 12, 13?, 10).
    std::vector<CliFixture> mainFixtures =
        aliris_test::makeOriginalCliFixtures(W, H, opts.quality, opts.hdr);

    std::vector<CliFixture> ordered;
    if (!opts.benchCases.empty()) {
        bool allKnown = true;
        for (const auto& bc : opts.benchCases) {
            if (!selectBenchCase(bc, ordered)) {
                std::cerr << "Unknown --bench-case: " << bc << "\n";
                allKnown = false;
            }
        }
        if (!allKnown) {
            aliris::detail::setThreadCountOverride(0);
            return 2;
        }
        // Bench fixtures pin Standard by default; an explicit --quality on argv overrides them.
    } else {
        ordered = mainFixtures;
        const bool wantExtended = opts.parityFixtures || (!opts.dumpRawDir.empty() && opts.filter.empty());
        if (wantExtended) {
            // Extended fixtures carry fixed intrinsic dimensions and distinct stems
            // (13b_hdr_anamorphic_32f_128x72, rack_00..rack_15, etc.), so none collide
            // with the WxH original CLI stems.
            for (const auto& f : aliris_test::makeExtendedParityFixtures(opts.quality)) {
                appendUnique(ordered, f);
            }
        }
#ifdef KINOLENS_V2
        if (opts.v2Scenes) {
            for (const auto& f : aliris_test::makeV2ShowcaseFixtures(W, H, opts.quality)) {
                appendUnique(ordered, f);
            }
        }
#endif
    }

    // Explicit --quality always wins, including explicit `--quality preview` (Preview is
    // also the default sentinel, so sentinel comparison alone cannot detect it).
    if (opts.qualityExplicitlySet) {
        for (auto& f : ordered) {
            f.params.quality = opts.quality;
            f.paramsFar.quality = opts.quality;
        }
    }

    std::cout << "=== KinoLens Offline Visual Render Suite ===\n"
              << "Resolution: " << W << "x" << H
              << "  Quality samples: " << aliris::samplesForQuality(opts.quality)
              << "  repeat=" << opts.repeat << " warmup=" << opts.warmup
              << " threads=" << (opts.threads == 0 ? "auto" : std::to_string(opts.threads)) << "\n"
              << "  PPM dir: " << (opts.noPpm ? "(disabled)" : opts.outDir.string());
    if (!opts.dumpRawDir.empty()) std::cout << "  Raw dir: " << opts.dumpRawDir.string();
    std::cout << "\n\n";

    std::vector<RenderRecord> records;
    int failures = 0;
    int executed = 0;
    for (const auto& f : ordered) {
        if (!matchesFilter(f, opts.filter)) continue;
        ++executed;
        if (!runSingleDemo(f, opts, records)) ++failures;
    }

    const double totalMs = [&]() {
        double s = 0.0;
        for (const auto& r : records) s += r.elapsedMs;
        return s;
    }();
    std::cout << "\nSummary: " << records.size() << "/" << executed
              << " renders succeeded (PPM + raw), failures=" << failures
              << ", sum_of_median_wall_ms=" << std::fixed << std::setprecision(2) << totalMs << " ms\n";

    if (!opts.dumpRawDir.empty()) {
        std::ofstream m(opts.dumpRawDir / "manifest.txt", std::ios::trunc);
        m << "format=KLRW001\n"
          << "width=" << opts.width << "\n"
          << "height=" << opts.height << "\n"
          << "quality=" << static_cast<int>(opts.quality) << "\n"
          << "samples=" << aliris::samplesForQuality(opts.quality) << "\n"
          << "quality_explicit=" << (opts.qualityExplicitlySet ? 1 : 0) << "\n"
          << "threads=" << opts.threads << "\n"
          << "complete_suite=" << (opts.filter.empty() && opts.benchCases.empty() ? 1 : 0) << "\n"
          << "v2_scenes=" << (opts.v2Scenes ? 1 : 0) << "\n";
        for (const auto& r : records) {
            if (r.dumpedRaw) m << "stem=" << r.stem << "\n";
        }
    }

    bool statsOk = writeStatsFile(opts.statsFile, records);
    if (!statsOk) std::cerr << "Failed to write --stats-file " << opts.statsFile << "\n";

    bool sanityOk = true;
    if (opts.bitdepthSanity) {
        sanityOk = runBitDepthSanity(W, H, opts.quality, opts.parityTolPct);
    }
    aliris::detail::setThreadCountOverride(0);
    return (failures == 0 && executed > 0 && statsOk && sanityOk) ? 0 : 1;
}
