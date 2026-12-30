// KinoLens v2.0.0 — Per-fixture parity gate against frozen v1 raw float32 dumps.
//
// Usage:
//   test_v2_parity --ref <v1_raw_dir> [--cand <v2_raw_dir>] [--threads N] [--filter sub]
//
// If --cand is omitted, v2 renders the matching shared fixtures in-process.
// With --cand, --ref and --cand are two directories containing matching .kraw
// stems (including rack_00..rack_15.kraw for the 16-step temporal rack check).
// Metrics follow work/v2_architecture.md "Acceptance protocol" exactly:
//   RGB channels are linear premultiplied, evaluated INDEPENDENTLY per channel R, G, B.
//   Per-channel P_c = max(1, max|ref premul channel c|).
//   d_c = (cand_c - ref_c) / P_c, MAD_c = mean(|d_c|), PSNR_c = -10*log10(mean(d_c^2)).
//   Every RGB channel must meet PSNR >= 54 dB and MAD <= 0.0005.
//   Alpha uses d=(candA-refA) with scale 1 (PSNR >= 66 dB, MAD <= 0.0001).
//   Unnormalized premultiplied RGB: abs<=0.02 for |ref|<=1; rel<=2% above 1.
//   Alpha max abs error <=0.002. Identity / Mix 0 / debug fixtures are bit-exact.
//   Isolated highlight (15_impulse_grid): ROI sum within 1%, centroid shift <= 0.1 px.
//   16-step focus rack: temporal frame-difference MAD vs reference <= 0.001 per channel.
//   All reference and candidate values must be finite. Exits non-zero on any miss.

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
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

struct Options {
    std::filesystem::path refDir;
    std::filesystem::path candDir;
    int threads = 0;     // 0 = auto
    int width = -1;
    int height = -1;
    int quality = -1;    // 1..4 QualityLevel, -1 = from manifest or Preview
    bool qualityExplicit = false;
    std::string filter;
};

void printUsage(const char* argv0) {
    std::cout
        << "Usage: " << argv0 << " --ref <v1_raw_dir> [options]\n"
        << "Options:\n"
        << "  --ref <dir>       Directory of v1 golden .kraw files (required)\n"
        << "  --cand <dir>      Directory of v2 .kraw files with matching stems\n"
        << "                    (including rack_00..rack_15; default: render v2 in-process)\n"
        << "  --threads N       Worker override for in-process v2 renders (0=auto, default 0)\n"
        << "  --width N         Override manifest width for in-process fixture generation\n"
        << "  --height N        Override manifest height for in-process fixture generation\n"
        << "  --quality Q       Override manifest quality (draft|preview|standard|final or 1..4)\n"
        << "  --filter <text>   Only check fixtures whose stem contains <text>\n"
        << "  -h, --help        Show this help\n";
}

bool parseQuality(const std::string& s, int& out) {
    if (s == "draft") { out = 1; return true; }
    if (s == "preview") { out = 2; return true; }
    if (s == "standard") { out = 3; return true; }
    if (s == "final") { out = 4; return true; }
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    if (end && *end == '\0' && v >= 1 && v <= 4) {
        out = static_cast<int>(v);
        return true;
    }
    return false;
}

bool parseArgs(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto val = [&]() -> const char* {
            if (i + 1 >= argc) return nullptr;
            return argv[++i];
        };
        if (a == "-h" || a == "--help") {
            printUsage(argv[0]);
            std::exit(0);
        } else if (a == "--ref") {
            const char* v = val();
            if (!v) return false;
            o.refDir = v;
        } else if (a == "--cand") {
            const char* v = val();
            if (!v) return false;
            o.candDir = v;
        } else if (a == "--threads") {
            const char* v = val();
            if (!v) return false;
            o.threads = std::max(0, std::atoi(v));
        } else if (a == "--width") {
            const char* v = val();
            if (!v) return false;
            o.width = std::atoi(v);
        } else if (a == "--height") {
            const char* v = val();
            if (!v) return false;
            o.height = std::atoi(v);
        } else if (a == "--quality") {
            const char* v = val();
            if (!v || !parseQuality(v, o.quality)) return false;
            o.qualityExplicit = true;
        } else if (a == "--filter") {
            const char* v = val();
            if (!v) return false;
            o.filter = v;
        } else {
            std::cerr << "Unknown argument: " << a << "\n";
            return false;
        }
    }
    return !o.refDir.empty();
}

void readManifest(const std::filesystem::path& dir, std::map<std::string, std::string>& kv) {
    std::ifstream in(dir / "manifest.txt");
    std::string line;
    while (std::getline(in, line)) {
        const auto pos = line.find('=');
        if (pos != std::string::npos) kv[line.substr(0, pos)] = line.substr(pos + 1);
    }
}

std::string lowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool exactRequiredByName(const std::string& stem) {
    const std::string s = lowerCopy(stem);
    return s.find("identity") != std::string::npos ||
           s.find("mix0") != std::string::npos ||
           s.find("debug") != std::string::npos ||
           s.find("aperture_preview") != std::string::npos;
}

// Returns true and sets step 0..15 for exact stems "rack_00" .. "rack_15".
bool parseRackStem(const std::string& stem, int& step) {
    if (stem.size() != 7 || stem.compare(0, 5, "rack_") != 0) return false;
    if (stem[5] < '0' || stem[5] > '9' || stem[6] < '0' || stem[6] > '9') return false;
    step = (stem[5] - '0') * 10 + (stem[6] - '0');
    return step >= 0 && step < 16;
}

struct Metrics {
    double pScale[3] = {1.0, 1.0, 1.0};
    double chPsnr[3] = {0.0, 0.0, 0.0};
    double chMad[3] = {0.0, 0.0, 0.0};
    double alphaPsnr = 0.0;
    double alphaMad = 0.0;
    double maxAbsLe1 = 0.0;
    double maxRelGt1 = 0.0;      // Fraction (0.02 == 2%)
    double alphaMaxAbs = 0.0;
    bool hasHighlight = false;
    double roiSumRelErr = 0.0;   // Fraction (0.01 == 1%)
    double centroidShiftPx = 0.0;
    bool finite = true;
    bool exactBitwise = false;
    bool pass = false;
    std::vector<std::string> reasons;
};

double lumaPremul(const aliris::PixelF& p) {
    return 0.2126 * double(p.r) * p.a + 0.7152 * double(p.g) * p.a +
           0.0722 * double(p.b) * p.a;
}

Metrics computeMetrics(const aliris::FloatImage& ref, uint32_t refFlags,
                       const aliris::FloatImage& cand, const std::string& stem) {
    Metrics m;
    static_assert(sizeof(aliris::PixelF) == 4 * sizeof(float), "PixelF must be tightly packed RGBA");
    if (ref.width != cand.width || ref.height != cand.height ||
        ref.pixels.size() != cand.pixels.size() || ref.empty()) {
        m.finite = false;
        m.reasons.push_back("dimension/pixel-count mismatch or empty image");
        return m;
    }

    m.exactBitwise = std::memcmp(ref.pixels.data(), cand.pixels.data(),
                                 ref.pixels.size() * sizeof(aliris::PixelF)) == 0;
    const bool requireExact = (refFlags & aliris_test::kRawFlagExact) != 0 ||
                              exactRequiredByName(stem);

    const size_t n = ref.pixels.size();
    double maxRefPremul[3] = {0.0, 0.0, 0.0};
    for (size_t i = 0; i < n; ++i) {
        const auto& r = ref.pixels[i];
        const float vals[4] = {r.r, r.g, r.b, r.a};
        for (float v : vals) {
            if (!std::isfinite(v)) m.finite = false;
        }
        const auto& c = cand.pixels[i];
        const float cv[4] = {c.r, c.g, c.b, c.a};
        for (float v : cv) {
            if (!std::isfinite(v)) m.finite = false;
        }
        const double rp[3] = {double(r.r) * r.a, double(r.g) * r.a, double(r.b) * r.a};
        for (int ch = 0; ch < 3; ++ch) maxRefPremul[ch] = std::max(maxRefPremul[ch], std::fabs(rp[ch]));
    }
    for (int ch = 0; ch < 3; ++ch) m.pScale[ch] = std::max(1.0, maxRefPremul[ch]);

    if (m.finite) {
        double chAbsSum[3] = {0.0, 0.0, 0.0}, chSqSum[3] = {0.0, 0.0, 0.0};
        double aAbsSum = 0.0, aSqSum = 0.0;
        for (size_t i = 0; i < n; ++i) {
            const auto& r = ref.pixels[i];
            const auto& c = cand.pixels[i];
            const double rp[3] = {double(r.r) * r.a, double(r.g) * r.a, double(r.b) * r.a};
            const double cp[3] = {double(c.r) * c.a, double(c.g) * c.a, double(c.b) * c.a};
            for (int ch = 0; ch < 3; ++ch) {
                const double d = (cp[ch] - rp[ch]) / m.pScale[ch];
                chAbsSum[ch] += std::fabs(d);
                chSqSum[ch] += d * d;
                const double uAbs = std::fabs(cp[ch] - rp[ch]);
                if (std::fabs(rp[ch]) <= 1.0) {
                    m.maxAbsLe1 = std::max(m.maxAbsLe1, uAbs);
                } else {
                    m.maxRelGt1 = std::max(m.maxRelGt1, uAbs / std::fabs(rp[ch]));
                }
            }
            const double ad = double(c.a) - double(r.a);
            aAbsSum += std::fabs(ad);
            aSqSum += ad * ad;
            m.alphaMaxAbs = std::max(m.alphaMaxAbs, std::fabs(ad));
        }
        m.alphaMad = aAbsSum / static_cast<double>(n);
        const double aMse = aSqSum / static_cast<double>(n);
        m.alphaPsnr = (aMse == 0.0) ? std::numeric_limits<double>::infinity()
                                    : -10.0 * std::log10(aMse);
        for (int ch = 0; ch < 3; ++ch) {
            m.chMad[ch] = chAbsSum[ch] / static_cast<double>(n);
            const double mse = chSqSum[ch] / static_cast<double>(n);
            m.chPsnr[ch] = (mse == 0.0) ? std::numeric_limits<double>::infinity()
                                        : -10.0 * std::log10(mse);
        }

        // Isolated highlight ROI energy and centroid probe (15_impulse_grid).
        if (stem == "15_impulse_grid") {
            double maxL = 0.0;
            for (size_t i = 0; i < n; ++i) maxL = std::max(maxL, lumaPremul(ref.pixels[i]));
            const double roiThr = 0.25 * maxL;
            const double pedestal = 0.5 * roiThr;
            double sumR = 0.0, sumC = 0.0;
            double wrSum = 0.0, wcSum = 0.0, wrX = 0.0, wrY = 0.0, wcX = 0.0, wcY = 0.0;
            const int w = ref.width;
            for (size_t i = 0; i < n; ++i) {
                const double lR = lumaPremul(ref.pixels[i]);
                const double lC = lumaPremul(cand.pixels[i]);
                if (lR >= roiThr) {
                    sumR += lR;
                    sumC += lC;
                }
                const double wR = std::max(0.0, lR - pedestal);
                const double wC = std::max(0.0, lC - pedestal);
                const double x = static_cast<double>(i % static_cast<size_t>(w));
                const double y = static_cast<double>(i / static_cast<size_t>(w));
                wrSum += wR; wrX += wR * x; wrY += wR * y;
                wcSum += wC; wcX += wC * x; wcY += wC * y;
            }
            m.hasHighlight = true;
            if (maxL <= 0.0 || sumR <= 0.0 || wrSum <= 0.0 || wcSum <= 0.0) {
                m.roiSumRelErr = std::numeric_limits<double>::infinity();
                m.centroidShiftPx = std::numeric_limits<double>::infinity();
            } else {
                m.roiSumRelErr = std::fabs(sumC - sumR) / sumR;
                const double dx = wcX / wcSum - wrX / wrSum;
                const double dy = wcY / wcSum - wrY / wrSum;
                m.centroidShiftPx = std::sqrt(dx * dx + dy * dy);
            }
        }
    } else {
        for (int ch = 0; ch < 3; ++ch) {
            m.chPsnr[ch] = m.chMad[ch] = std::numeric_limits<double>::quiet_NaN();
        }
        m.alphaPsnr = m.alphaMad =
            m.maxAbsLe1 = m.maxRelGt1 = m.alphaMaxAbs = std::numeric_limits<double>::quiet_NaN();
    }

    if (!m.finite) m.reasons.push_back("non-finite samples");
    if (requireExact && !m.exactBitwise) m.reasons.push_back("exact-match fixture not bit-identical");
    if (!requireExact) {
        static const char* const kChName[3] = {"R", "G", "B"};
        for (int ch = 0; ch < 3; ++ch) {
            if (!(m.chPsnr[ch] >= 54.0)) m.reasons.push_back(std::string(kChName[ch]) + " PSNR < 54 dB");
            if (!(m.chMad[ch] <= 0.0005)) m.reasons.push_back(std::string(kChName[ch]) + " MAD > 0.0005");
        }
        if (!(m.alphaPsnr >= 66.0)) m.reasons.push_back("alpha PSNR < 66 dB");
        if (!(m.alphaMad <= 0.0001)) m.reasons.push_back("alpha MAD > 0.0001");
        if (!(m.maxAbsLe1 <= 0.02)) m.reasons.push_back("RGB abs error > 0.02 for |ref|<=1");
        if (!(m.maxRelGt1 <= 0.02)) m.reasons.push_back("RGB rel error > 2% for |ref|>1");
        if (!(m.alphaMaxAbs <= 0.002)) m.reasons.push_back("alpha max error > 0.002");
        if (m.hasHighlight) {
            if (!(m.roiSumRelErr <= 0.01)) m.reasons.push_back("highlight ROI sum error > 1%");
            if (!(m.centroidShiftPx <= 0.1)) m.reasons.push_back("highlight centroid shift > 0.1 px");
        }
    }
    m.pass = m.reasons.empty();
    return m;
}

// Temporal frame-difference MAD between candidate and reference over consecutive rack
// steps: mean |(cand_k - cand_{k-1}) - (ref_k - ref_{k-1})| / P_ch on premultiplied RGB.
// Returns worst per-channel temporal MAD across all adjacent step pairs (NaN if none).
double computeRackTemporalMad(
    const std::map<int, std::pair<aliris::FloatImage, aliris::FloatImage>>& pairsByStep,
    std::string& worstPair) {
    double worst = -1.0;
    worstPair.clear();
    for (int k = 1; k < 16; ++k) {
        auto it0 = pairsByStep.find(k - 1);
        auto it1 = pairsByStep.find(k);
        if (it0 == pairsByStep.end() || it1 == pairsByStep.end()) continue;
        const auto& r0 = it0->second.first;
        const auto& c0 = it0->second.second;
        const auto& r1 = it1->second.first;
        const auto& c1 = it1->second.second;
        const size_t n = r0.pixels.size();
        if (n == 0 || r1.pixels.size() != n || c0.pixels.size() != n || c1.pixels.size() != n ||
            r0.width != r1.width || r0.height != r1.height) {
            return std::numeric_limits<double>::infinity();
        }
        double pScale[3] = {1.0, 1.0, 1.0};
        for (size_t i = 0; i < n; ++i) {
            const double r0p[3] = {double(r0.pixels[i].r) * r0.pixels[i].a,
                                   double(r0.pixels[i].g) * r0.pixels[i].a,
                                   double(r0.pixels[i].b) * r0.pixels[i].a};
            const double r1p[3] = {double(r1.pixels[i].r) * r1.pixels[i].a,
                                   double(r1.pixels[i].g) * r1.pixels[i].a,
                                   double(r1.pixels[i].b) * r1.pixels[i].a};
            for (int ch = 0; ch < 3; ++ch) {
                pScale[ch] = std::max({pScale[ch], std::fabs(r0p[ch]), std::fabs(r1p[ch])});
            }
        }
        double sumAbs[3] = {0.0, 0.0, 0.0};
        for (size_t i = 0; i < n; ++i) {
            const double r0p[3] = {double(r0.pixels[i].r) * r0.pixels[i].a,
                                   double(r0.pixels[i].g) * r0.pixels[i].a,
                                   double(r0.pixels[i].b) * r0.pixels[i].a};
            const double c0p[3] = {double(c0.pixels[i].r) * c0.pixels[i].a,
                                   double(c0.pixels[i].g) * c0.pixels[i].a,
                                   double(c0.pixels[i].b) * c0.pixels[i].a};
            const double r1p[3] = {double(r1.pixels[i].r) * r1.pixels[i].a,
                                   double(r1.pixels[i].g) * r1.pixels[i].a,
                                   double(r1.pixels[i].b) * r1.pixels[i].a};
            const double c1p[3] = {double(c1.pixels[i].r) * c1.pixels[i].a,
                                   double(c1.pixels[i].g) * c1.pixels[i].a,
                                   double(c1.pixels[i].b) * c1.pixels[i].a};
            for (int ch = 0; ch < 3; ++ch) {
                const double dRef = r1p[ch] - r0p[ch];
                const double dCand = c1p[ch] - c0p[ch];
                sumAbs[ch] += std::fabs(dCand - dRef);
            }
        }
        for (int ch = 0; ch < 3; ++ch) {
            const double mad = sumAbs[ch] / static_cast<double>(n) / pScale[ch];
            if (!std::isfinite(mad)) return std::numeric_limits<double>::quiet_NaN();
            if (mad > worst) {
                worst = mad;
                std::ostringstream os;
                os << "rack_" << std::setw(2) << std::setfill('0') << (k - 1) << "->"
                   << std::setw(2) << k << std::setfill(' ') << " ch=" << "RGB"[ch];
                worstPair = os.str();
            }
        }
    }
    return worst;
}

std::string fmtPsnr(double v) {
    if (std::isinf(v)) return "inf";
    if (!std::isfinite(v)) return "nan";
    std::ostringstream os;
    os << std::fixed << std::setprecision(2) << v;
    return os.str();
}

std::string fmtSci(double v) {
    if (std::isinf(v)) return "inf";
    if (!std::isfinite(v)) return "nan";
    std::ostringstream os;
    os << std::scientific << std::setprecision(2) << v;
    return os.str();
}

}  // namespace

int main(int argc, char** argv) {
    Options opts;
    if (!parseArgs(argc, argv, opts)) {
        printUsage(argv[0]);
        return 2;
    }
    if (!std::filesystem::is_directory(opts.refDir)) {
        std::cerr << "Reference raw directory not found: " << opts.refDir << "\n";
        return 2;
    }

    aliris::detail::setThreadCountOverride(opts.threads);

    std::map<std::string, std::string> manifest;
    readManifest(opts.refDir, manifest);
    int width = opts.width > 0 ? opts.width : 320;
    int height = opts.height > 0 ? opts.height : 180;
    int quality = opts.quality;
    if (manifest.count("width") && opts.width < 0) width = std::atoi(manifest["width"].c_str());
    if (manifest.count("height") && opts.height < 0) height = std::atoi(manifest["height"].c_str());
    if (quality < 0 && manifest.count("quality")) quality = std::atoi(manifest["quality"].c_str());
    if (quality < 1 || quality > 4) quality = 2;

    std::map<std::string, aliris_test::CliFixture> fixtureByStem;
    std::vector<std::string> stemCollisions;
    if (opts.candDir.empty()) {
        auto registerFixtures = [&](std::vector<aliris_test::CliFixture> fixtures) {
            for (auto& f : fixtures) {
                if (fixtureByStem.count(f.stem)) stemCollisions.push_back(f.stem);
                fixtureByStem[f.stem] = std::move(f);
            }
        };
        registerFixtures(aliris_test::makeOriginalCliFixtures(
            width, height, static_cast<aliris::QualityLevel>(quality), true));
        registerFixtures(aliris_test::makeExtendedParityFixtures(
            static_cast<aliris::QualityLevel>(quality)));
#ifdef KINOLENS_V2
        registerFixtures(aliris_test::makeV2ShowcaseFixtures(
            width, height, static_cast<aliris::QualityLevel>(quality)));
#endif
        const bool manifestQualityExplicit =
            manifest.count("quality_explicit") && manifest["quality_explicit"] == "1";
        if (opts.qualityExplicit || manifestQualityExplicit) {
            // Mirror iris_cli_render's explicit --quality override so fixture-preset
            // qualities (e.g. dim_* Draft) match the CLI dump on both sides.
            const auto ql = static_cast<aliris::QualityLevel>(quality);
            for (auto& kv : fixtureByStem) {
                kv.second.params.quality = ql;
                kv.second.paramsFar.quality = ql;
            }
        }
    }
    if (!stemCollisions.empty()) {
        std::cerr << "Duplicate fixture stems in in-process registry: ";
        for (const auto& s : stemCollisions) std::cerr << s << " ";
        std::cerr << "\n";
        aliris::detail::setThreadCountOverride(0);
        return 1;
    }

    std::vector<std::filesystem::path> refFiles;
    int refRackCount = 0;
    for (const auto& entry : std::filesystem::directory_iterator(opts.refDir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".kraw") {
            refFiles.push_back(entry.path());
            int step = -1;
            if (parseRackStem(entry.path().stem().string(), step)) ++refRackCount;
        }
    }
    std::sort(refFiles.begin(), refFiles.end());

    if (refFiles.empty()) {
        std::cerr << "No .kraw golden files found in " << opts.refDir << "\n";
        aliris::detail::setThreadCountOverride(0);
        return 2;
    }

    // If manifest declares a complete suite and expected stems, detect missing golden files.
    if (manifest.count("complete_suite") && manifest["complete_suite"] == "1") {
        std::set<std::string> present;
        for (const auto& p : refFiles) present.insert(p.stem().string());
        int listed = 0, missing = 0;
        std::ifstream mIn(opts.refDir / "manifest.txt");
        std::string line;
        while (std::getline(mIn, line)) {
            if (line.rfind("stem=", 0) == 0) {
                ++listed;
                const std::string s = line.substr(5);
                if (!present.count(s)) ++missing;
            }
        }
        if (listed > 0 && missing > 0) {
            std::cerr << "Incomplete golden directory: " << missing << " of " << listed
                      << " manifest stems missing on disk\n";
            aliris::detail::setThreadCountOverride(0);
            return 1;
        }
    }

    struct Row {
        std::string stem;
        Metrics m;
        std::string error;
    };
    std::vector<Row> rows;
    std::map<int, std::pair<aliris::FloatImage, aliris::FloatImage>> rackPairs;
    int passed = 0, failed = 0;

    for (const auto& path : refFiles) {
        const std::string stem = path.stem().string();
        if (!opts.filter.empty() && stem.find(opts.filter) == std::string::npos) continue;
        Row row;
        row.stem = stem;
        aliris::FloatImage ref;
        uint32_t refFlags = 0;
        std::string err;
        if (!aliris_test::readRawFloatImage(path, ref, refFlags, err)) {
            row.error = err;
            row.m.pass = false;
        } else {
            aliris::FloatImage cand;
            if (!opts.candDir.empty()) {
                uint32_t candFlags = 0;
                if (!aliris_test::readRawFloatImage(opts.candDir / (stem + ".kraw"), cand,
                                                    candFlags, err)) {
                    row.error = "candidate read failed: " + err;
                    row.m.pass = false;
                }
            } else {
                auto it = fixtureByStem.find(stem);
                if (it != fixtureByStem.end()) {
                    cand = aliris_test::renderCliFixture(it->second).image;
                }
                // Legacy golden dirs wrote the 128x72 extended HDR fixture under the
                // un-suffixed 13_hdr_anamorphic_32f stem; fall back by dimensions.
                if (stem == "13_hdr_anamorphic_32f" &&
                    (it == fixtureByStem.end() || cand.width != ref.width || cand.height != ref.height)) {
                    const auto legacyIt = fixtureByStem.find("13b_hdr_anamorphic_32f_128x72");
                    if (legacyIt != fixtureByStem.end()) {
                        aliris::FloatImage alt = aliris_test::renderCliFixture(legacyIt->second).image;
                        if (it == fixtureByStem.end() || (alt.width == ref.width && alt.height == ref.height)) {
                            cand = std::move(alt);
                        }
                    }
                }
                if (it == fixtureByStem.end() && cand.empty()) {
                    row.error = "no matching fixture definition for stem " + stem;
                    row.m.pass = false;
                }
            }
            if (row.error.empty()) {
                row.m = computeMetrics(ref, refFlags, cand, stem);
                int rackStep = -1;
                if (parseRackStem(stem, rackStep)) {
                    rackPairs[rackStep] = {ref, cand};
                }
            }
        }
        if (row.m.pass) ++passed;
        else ++failed;
        rows.push_back(std::move(row));
    }

    std::cout << "=== KinoLens v1<->v2 Raw Parity Gate ===\n"
              << "Reference: " << opts.refDir.string() << "\n"
              << "Candidate: " << (opts.candDir.empty() ? "in-process v2 render" : opts.candDir.string());
    if (opts.candDir.empty()) {
        std::cout << "  threads=" << (opts.threads == 0 ? "auto" : std::to_string(opts.threads));
    }
    std::cout << "\n"
              << "Per-channel linear premultiplied R, G, B gated independently with "
                 "P_c=max(1,max|ref_c|) (MAD<=5e-4, PSNR>=54dB); alpha scale=1.\n\n";

    std::cout << std::left << std::setw(32) << "FIXTURE"
              << std::right
              << std::setw(9) << "R_PSNR" << std::setw(9) << "G_PSNR" << std::setw(9) << "B_PSNR"
              << std::setw(11) << "R_MAD" << std::setw(11) << "G_MAD" << std::setw(11) << "B_MAD"
              << std::setw(10) << "A_PSNR"
              << std::setw(11) << "A_MAD"
              << std::setw(11) << "ABS<=1"
              << std::setw(12) << "REL>1%"
              << std::setw(11) << "A_MAX"
              << std::setw(7) << "EXACT"
              << std::setw(8) << "STATUS" << "\n";
    std::cout << std::string(162, '-') << "\n";

    for (const auto& r : rows) {
        std::string stem = r.stem.size() > 31 ? r.stem.substr(0, 28) + "..." : r.stem;
        if (!r.error.empty()) {
            std::cout << std::left << std::setw(32) << stem << std::right
                      << "ERROR: " << r.error << " -> FAIL\n";
            continue;
        }
        const Metrics& m = r.m;
        std::ostringstream relOs;
        const double relPct = 100.0 * m.maxRelGt1;
        if (relPct >= 1e6) relOs << std::scientific << std::setprecision(2) << relPct;
        else relOs << std::fixed << std::setprecision(3) << relPct;
        std::cout << std::left << std::setw(32) << stem
                  << std::right
                  << std::setw(9) << fmtPsnr(m.chPsnr[0])
                  << std::setw(9) << fmtPsnr(m.chPsnr[1])
                  << std::setw(9) << fmtPsnr(m.chPsnr[2])
                  << std::setw(11) << fmtSci(m.chMad[0])
                  << std::setw(11) << fmtSci(m.chMad[1])
                  << std::setw(11) << fmtSci(m.chMad[2])
                  << std::setw(10) << fmtPsnr(m.alphaPsnr)
                  << std::setw(11) << fmtSci(m.alphaMad)
                  << std::setw(11) << fmtSci(m.maxAbsLe1)
                  << std::setw(12) << relOs.str()
                  << std::setw(11) << fmtSci(m.alphaMaxAbs)
                  << std::setw(7) << (m.exactBitwise ? "YES" : "no")
                  << std::setw(8) << (m.pass ? "PASS" : "FAIL") << "\n";
        if (m.hasHighlight) {
            std::cout << "       highlight ROI sum err=" << std::fixed << std::setprecision(4)
                      << (100.0 * m.roiSumRelErr) << "% (<=1%), centroid shift="
                      << std::setprecision(4) << m.centroidShiftPx << " px (<=0.1 px)\n";
        }
        for (const auto& reason : m.reasons) {
            std::cout << "       reason: " << reason << "\n";
        }
    }

    // Temporal 16-step rack gate: frame-difference MAD vs reference <= 0.001.
    bool rackGatePass = true;
    std::string rackNote;
    if (!rackPairs.empty()) {
        std::string worstPair;
        const double temporalMad = computeRackTemporalMad(rackPairs, worstPair);
        const bool complete16 = rackPairs.size() == 16;
        rackGatePass = (temporalMad <= 0.001) && (complete16 || !opts.filter.empty());
        std::ostringstream os;
        os << "Rack temporal check: steps=" << rackPairs.size() << "/16"
           << " frame-diff MAD=" << fmtSci(temporalMad)
           << " (limit 0.001";
        if (!worstPair.empty()) os << ", worst " << worstPair;
        os << ") -> " << (rackGatePass ? "PASS" : "FAIL");
        rackNote = os.str();
        if (!complete16) {
            rackNote += " [incomplete rack sequence]";
            if (opts.filter.empty()) rackGatePass = false;
        }
        if (!rackGatePass) ++failed;
    } else if (refRackCount > 0 && opts.filter.empty() && refRackCount < 16) {
        rackGatePass = false;
        ++failed;
        rackNote = "Rack temporal check: FAIL (partial rack stems in ref, count=" +
                   std::to_string(refRackCount) + ")";
    }
    if (!rackNote.empty()) std::cout << "\n" << rackNote << "\n";

    aliris::detail::setThreadCountOverride(0);
    std::cout << "\nParity summary: passed=" << passed << " failed=" << failed
              << " total=" << (passed + failed)
              << " rack_gate=" << (rackGatePass ? "PASS" : "FAIL") << "\n";
    return failed == 0 && (passed + failed) > 0 ? 0 : 1;
}
