// KinoLens v2.0.0 — Alternating paired v1/v2 benchmark and Markdown ledger writer.
//
// Usage:
//   bench_render --v1 <instrumented_v1_cli> --v2 <kinolens_cli_render> [options]
//
// Defaults follow work/v2_architecture.md: 640x360 Standard, 2 warmups, 10 timed
// frames, auto worker cap, alternating v1/v2 order. File I/O is never inside the
// CLI's per-frame render timer. Required gates: 02 AND 03 each >=30x paired AND
// <500 ms; typical (i)/(ii)/(iii) each <100 ms. Overall PASS requires every planned
// pair measured on both binaries for every round, plus sample budgets matching
// --quality in parsed stats. Other supplied scenes report >=30x targets
// individually (use --strict-targets to fail on those too).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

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

// Minimal self-contained SHA-256 for immutable binary provenance in the ledger.
std::string sha256File(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "unavailable";
    std::vector<uint8_t> msg((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    static const uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    auto rotr = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    uint64_t bitLen = static_cast<uint64_t>(msg.size()) * 8u;
    msg.push_back(0x80u);
    while (msg.size() % 64 != 56) msg.push_back(0);
    for (int i = 7; i >= 0; --i) msg.push_back(static_cast<uint8_t>((bitLen >> (i * 8)) & 0xFF));

    uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                     0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    for (size_t off = 0; off < msg.size(); off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            const size_t p = off + static_cast<size_t>(i) * 4;
            w[i] = (uint32_t(msg[p]) << 24) | (uint32_t(msg[p + 1]) << 16) |
                   (uint32_t(msg[p + 2]) << 8) | uint32_t(msg[p + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    std::ostringstream os;
    os << std::hex << std::setfill('0');
    for (uint32_t x : h) os << std::setw(8) << x;
    return os.str();
}

struct Options {
    std::filesystem::path v1, v2;
    std::filesystem::path out = "work/v2_bench/kinolens_v2_bench_ledger.md";
    int width = 640, height = 360;
    std::string quality = "standard";
    int warmup = 2, repeat = 10, rounds = 1;
    std::vector<int> threadCaps{0};  // 0 = auto
    std::vector<std::string> cases = {
        "02_round", "03_hex_blades", "04_heart", "05_petzval",
        "06_coma_positive", "08_astig", "09_anamorphic",
        "typical_i", "typical_ii", "typical_iii"
    };
    bool strictTargets = false;
    bool reportOnly = false;
};

void printUsage(const char* argv0) {
    std::cout
        << "Usage: " << argv0 << " --v1 <v1_cli> --v2 <v2_cli> [options]\n"
        << "Options:\n"
        << "  --v1 <path>            v1 CLI (use scripts/build_v1_harness.sh for full support)\n"
        << "  --v2 <path>            v2 kinolens_cli_render binary\n"
        << "  --out <md>             Markdown ledger path (default: work/v2_bench/kinolens_v2_bench_ledger.md)\n"
        << "  --width W --height H   Benchmark dimensions (default: 640 x 360)\n"
        << "  --quality Q            draft|preview|standard|final (default: standard)\n"
        << "  --warmup K             Warmups per process (default: 2)\n"
        << "  --repeat N             Timed frames per process (default: 10)\n"
        << "  --rounds R             Alternating process pairs per case (default: 1)\n"
        << "  --thread-caps a,b      Comma list containing auto and/or 1,4,8 (default: auto)\n"
        << "  --cases a,b            Override case selectors\n"
        << "  --strict-targets       Also fail exit status on other-scene >=30x target misses\n"
        << "  --report-only          Write ledger and return 0 regardless of gate outcome\n"
        << "  -h, --help             Show help\n";
}

std::vector<std::string> split(const std::string& s, char delim) {
    std::vector<std::string> out;
    std::stringstream ss(s);
    std::string x;
    while (std::getline(ss, x, delim)) if (!x.empty()) out.push_back(x);
    return out;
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
        } else if (a == "--v1") { const char* v = val(); if (!v) return false; o.v1 = v;
        } else if (a == "--v2") { const char* v = val(); if (!v) return false; o.v2 = v;
        } else if (a == "--out") { const char* v = val(); if (!v) return false; o.out = v;
        } else if (a == "--width") { const char* v = val(); if (!v) return false; o.width = std::atoi(v);
        } else if (a == "--height") { const char* v = val(); if (!v) return false; o.height = std::atoi(v);
        } else if (a == "--quality") { const char* v = val(); if (!v) return false; o.quality = v;
        } else if (a == "--warmup") { const char* v = val(); if (!v) return false; o.warmup = std::max(0, std::atoi(v));
        } else if (a == "--repeat") { const char* v = val(); if (!v) return false; o.repeat = std::max(1, std::atoi(v));
        } else if (a == "--rounds") { const char* v = val(); if (!v) return false; o.rounds = std::max(1, std::atoi(v));
        } else if (a == "--thread-caps") {
            const char* v = val(); if (!v) return false;
            o.threadCaps.clear();
            for (const auto& t : split(v, ',')) {
                if (t == "auto" || t == "0") o.threadCaps.push_back(0);
                else o.threadCaps.push_back(std::max(1, std::atoi(t.c_str())));
            }
            if (o.threadCaps.empty()) o.threadCaps.push_back(0);
        } else if (a == "--cases") {
            const char* v = val(); if (!v) return false;
            o.cases = split(v, ',');
        } else if (a == "--strict-targets") {
            o.strictTargets = true;
        } else if (a == "--report-only") {
            o.reportOnly = true;
        } else {
            std::cerr << "Unknown argument: " << a << "\n";
            return false;
        }
    }
    return !o.v1.empty() && !o.v2.empty();
}

struct ProcResult {
    int exitCode = -1;
    double coldWallMs = 0.0;
    double userCpuMs = 0.0;
    double sysCpuMs = 0.0;
    std::string log;
    std::vector<std::string> command;
};

ProcResult runProcess(const std::vector<std::string>& args, const std::filesystem::path& logPath) {
    ProcResult r;
    r.command = args;
    const auto t0 = std::chrono::steady_clock::now();
#ifdef _WIN32
    std::string cmd;
    for (const auto& a : args) cmd += "\"" + a + "\" ";
    cmd += "> \"" + logPath.string() + "\" 2>&1";
    const int rc = std::system(cmd.c_str());
    r.exitCode = (rc == 0) ? 0 : (rc / 256);
    const auto t1 = std::chrono::steady_clock::now();
    r.coldWallMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
#else
    const int fd = open(logPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        r.log = "could not open log file";
        return r;
    }
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);

    const pid_t pid = fork();
    if (pid == 0) {
        dup2(fd, STDOUT_FILENO);
        dup2(fd, STDERR_FILENO);
        close(fd);
        execvp(argv[0], argv.data());
        std::perror("execvp");
        _exit(127);
    }
    close(fd);
    if (pid < 0) {
        r.log = "fork failed";
        return r;
    }
    int status = 0;
    rusage ru{};
    while (wait4(pid, &status, 0, &ru) < 0) {
        if (errno != EINTR) break;
    }
    if (WIFEXITED(status)) r.exitCode = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) r.exitCode = 128 + WTERMSIG(status);
    r.userCpuMs = ru.ru_utime.tv_sec * 1000.0 + ru.ru_utime.tv_usec / 1000.0;
    r.sysCpuMs = ru.ru_stime.tv_sec * 1000.0 + ru.ru_stime.tv_usec / 1000.0;
    const auto t1 = std::chrono::steady_clock::now();
    r.coldWallMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
#endif
    std::ifstream in(logPath);
    r.log.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return r;
}

struct ChildRun {
    bool ok = false;
    bool modernStats = false;
    std::string error;
    double medianMs = 0.0, p95Ms = 0.0, internalMs = 0.0;
    double depthMs = 0.0, pupilMs = 0.0, gatherMs = 0.0, finishMs = 0.0;
    double activeFrac = 0.0, changedFrac = 0.0, coldWallMs = 0.0, userCpuMs = 0.0, sysCpuMs = 0.0;
    int samplesUsed = 0, qualitySamples = 0;
    bool uniform = false;
    std::vector<double> framesMs;
};

std::map<std::string, std::string> parseKvBlock(const std::string& text) {
    std::map<std::string, std::string> kv;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto pos = line.find('=');
        if (pos != std::string::npos) kv[line.substr(0, pos)] = line.substr(pos + 1);
    }
    return kv;
}

double kvDouble(const std::map<std::string, std::string>& kv, const char* k) {
    auto it = kv.find(k);
    return it == kv.end() ? 0.0 : std::atof(it->second.c_str());
}

std::vector<double> parseCsvDoubles(const std::string& s) {
    std::vector<double> out;
    for (const auto& x : split(s, ',')) out.push_back(std::atof(x.c_str()));
    return out;
}

ChildRun invokeCli(const std::filesystem::path& exe, const std::vector<std::string>& baseArgs,
                   const std::filesystem::path& statsPath, const std::filesystem::path& logPath,
                   int expectedSamples, int expectedRepeat, bool requireModernStats) {
    std::vector<std::string> args{exe.string()};
    args.insert(args.end(), baseArgs.begin(), baseArgs.end());
    args.push_back("--stats-file");
    args.push_back(statsPath.string());

    ChildRun out;
    ProcResult p = runProcess(args, logPath);
    out.coldWallMs = p.coldWallMs;
    out.userCpuMs = p.userCpuMs;
    out.sysCpuMs = p.sysCpuMs;

    if (p.exitCode != 0 && p.log.find("Unknown argument: --stats-file") != std::string::npos) {
        if (requireModernStats) {
            out.modernStats = false;
            out.error = "binary lacks --stats-file support; sample budget cannot be verified";
            std::cerr << "[BENCH SAMPLE BUDGET FAIL] " << exe.string() << ": " << out.error << "\n";
            return out;
        }
        // Compatibility path for the prebuilt frozen v1 CLI (no --stats-file support).
        args = std::vector<std::string>{exe.string()};
        args.insert(args.end(), baseArgs.begin(), baseArgs.end());
        p = runProcess(args, logPath);
        out.coldWallMs = p.coldWallMs;
        out.userCpuMs = p.userCpuMs;
        out.sysCpuMs = p.sysCpuMs;
        if (p.exitCode == 0) {
            // Parse `elapsed= <ms> ms` from the single-scene table line.
            const auto pos = p.log.find("elapsed=");
            if (pos != std::string::npos) {
                double ms = std::atof(p.log.c_str() + pos + 8);
                out.medianMs = out.p95Ms = out.internalMs = ms;
                out.framesMs.push_back(ms);
                out.ok = ms >= 0.0;
            }
        }
        out.modernStats = false;
        if (!out.ok) out.error = "legacy v1 CLI failed: " + p.log.substr(0, 300);
        return out;
    }

    out.modernStats = true;
    if (p.exitCode != 0) {
        out.error = "exit " + std::to_string(p.exitCode) + ": " + p.log.substr(0, 300);
        return out;
    }
    std::ifstream sf(statsPath);
    if (!sf) {
        out.error = "stats-file not produced";
        return out;
    }
    const std::string statsText((std::istreambuf_iterator<char>(sf)), std::istreambuf_iterator<char>());
    const auto kv = parseKvBlock(statsText);
    if (!kv.count("wall_median_ms")) {
        out.error = "stats-file missing wall_median_ms";
        return out;
    }
    out.medianMs = kvDouble(kv, "wall_median_ms");
    out.p95Ms = kvDouble(kv, "wall_p95_ms");
    out.internalMs = kvDouble(kv, "internal_median_ms");
    out.depthMs = kvDouble(kv, "depth_median_ms");
    out.pupilMs = kvDouble(kv, "pupil_median_ms");
    out.gatherMs = kvDouble(kv, "gather_median_ms");
    out.finishMs = kvDouble(kv, "finish_median_ms");
    out.activeFrac = kvDouble(kv, "active_pixel_fraction");
    out.changedFrac = kvDouble(kv, "changed_pixel_fraction");
    out.samplesUsed = static_cast<int>(kvDouble(kv, "samples_used"));
    out.qualitySamples = static_cast<int>(kvDouble(kv, "quality_samples"));
    out.uniform = kvDouble(kv, "uniform_gather") > 0.5;
    if (kv.count("wall_samples_ms")) out.framesMs = parseCsvDoubles(kv.at("wall_samples_ms"));
    if (out.framesMs.empty()) out.framesMs.push_back(out.medianMs);

    // Enforce requested sample budget in parsed stats: quality_samples (and quality_level
    // when present) must match the requested quality budget. samples_used reflects actual
    // aperture taps executed and may legitimately be 0 (no-blur bypass, e.g. optics_02_input),
    // 1x budget (active single pass) or 2x budget (active two-pass stitch).
    const bool qualityOk = out.qualitySamples == expectedSamples;
    bool levelOk = true;
    if (kv.count("quality_level")) {
        const int ql = static_cast<int>(kvDouble(kv, "quality_level"));
        levelOk = (ql >= 1 && ql <= 4 &&
                   ((expectedSamples == 32 && ql == 1) || (expectedSamples == 96 && ql == 2) ||
                    (expectedSamples == 256 && ql == 3) || (expectedSamples == 768 && ql == 4)));
    }
    const bool usedOk = (out.samplesUsed == 0) || (out.samplesUsed == expectedSamples) ||
                        (out.samplesUsed == 2 * expectedSamples);
    const bool countOk = static_cast<int>(out.framesMs.size()) == expectedRepeat;
    if (!qualityOk || !levelOk || !usedOk || !countOk) {
        std::ostringstream os;
        os << "sample/timing count mismatch vs requested budget: expected samples="
           << expectedSamples << " repeat=" << expectedRepeat
           << ", got quality_samples=" << out.qualitySamples
           << " quality_level=" << (kv.count("quality_level") ? kv.at("quality_level") : "n/a")
           << " samples_used=" << out.samplesUsed
           << " timed_frames=" << out.framesMs.size();
        out.error = os.str();
        out.ok = false;
        std::cerr << "[BENCH SAMPLE BUDGET FAIL] " << exe.string() << " " << out.error << "\n";
        return out;
    }
    out.ok = true;
    return out;
}

struct BenchResult {
    std::vector<double> framesMs;
    std::vector<double> coldWallsMs, userCpusMs, sysCpusMs;
    double depthMs = 0.0, pupilMs = 0.0, gatherMs = 0.0, finishMs = 0.0, internalMs = 0.0;
    double activeFrac = 0.0;
    int samplesUsed = 0, qualitySamples = 0, runsOk = 0;
    bool uniform = false;
    bool measured = false;
    std::string errors;

    double medianMs() const { return medianOf(framesMs); }
    double p95Ms() const { return nearestRankP95(framesMs); }
    double coldMedianMs() const { return medianOf(coldWallsMs); }
    double userMedianMs() const { return medianOf(userCpusMs); }
};

BenchResult mergeRuns(const std::vector<BenchResult>& runs) {
    BenchResult b;
    std::vector<double> d, p, g, f, in, af;
    for (const BenchResult& r : runs) {
        b.coldWallsMs.insert(b.coldWallsMs.end(), r.coldWallsMs.begin(), r.coldWallsMs.end());
        b.userCpusMs.insert(b.userCpusMs.end(), r.userCpusMs.begin(), r.userCpusMs.end());
        b.sysCpusMs.insert(b.sysCpusMs.end(), r.sysCpusMs.begin(), r.sysCpusMs.end());
        if (!r.measured) {
            if (!r.errors.empty()) b.errors += (b.errors.empty() ? "" : " | ") + r.errors;
            continue;
        }
        ++b.runsOk;
        b.framesMs.insert(b.framesMs.end(), r.framesMs.begin(), r.framesMs.end());
        d.push_back(r.depthMs); p.push_back(r.pupilMs); g.push_back(r.gatherMs); f.push_back(r.finishMs);
        in.push_back(r.internalMs); af.push_back(r.activeFrac);
        b.samplesUsed = r.samplesUsed;
        b.qualitySamples = r.qualitySamples;
        b.uniform = b.uniform || r.uniform;
    }
    b.measured = b.runsOk > 0 && !b.framesMs.empty();
    b.depthMs = medianOf(d); b.pupilMs = medianOf(p); b.gatherMs = medianOf(g); b.finishMs = medianOf(f);
    b.internalMs = medianOf(in); b.activeFrac = medianOf(af);
    return b;
}

BenchResult runMeasuredSide(const std::filesystem::path& exe,
                            const std::vector<std::string>& args, int rounds,
                            const std::filesystem::path& tmpDir, const std::string& tag,
                            int expectedSamples, int expectedRepeat, bool requireModernStats) {
    std::vector<BenchResult> runs;
    for (int r = 0; r < rounds; ++r) {
        const std::string id = tag + "_r" + std::to_string(r);
        ChildRun c = invokeCli(exe, args, tmpDir / (id + ".stats"), tmpDir / (id + ".log"),
                               expectedSamples, expectedRepeat, requireModernStats);
        BenchResult one;
        one.coldWallsMs.push_back(c.coldWallMs);
        one.userCpusMs.push_back(c.userCpuMs);
        one.sysCpusMs.push_back(c.sysCpuMs);
        one.measured = c.ok;
        one.errors = c.error;
        if (c.ok) {
            one.framesMs = c.framesMs;
            one.depthMs = c.depthMs; one.pupilMs = c.pupilMs; one.gatherMs = c.gatherMs; one.finishMs = c.finishMs;
            one.internalMs = c.internalMs; one.activeFrac = c.activeFrac;
            one.samplesUsed = c.samplesUsed; one.qualitySamples = c.qualitySamples; one.uniform = c.uniform;
        }
        runs.push_back(std::move(one));
    }
    return mergeRuns(runs);
}

std::string fmtMs(double v) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(2) << v;
    return os.str();
}

std::string fmtRatio(double v) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(2) << v << "x";
    return os.str();
}

std::string capName(int t) { return t == 0 ? "auto" : std::to_string(t); }

bool isTypical(const std::string& sel) {
    return sel == "typical_i" || sel == "typical_ii" || sel == "typical_iii" ||
           sel.find("typical_i_") == 0 || sel.find("typical_ii_") == 0 || sel.find("typical_iii_") == 0;
}

bool isScene02(const std::string& sel) { return sel.find("02_round") == 0; }

bool isScene03(const std::string& sel) {
    return sel.find("03_") == 0 || sel.rfind("hex", 0) == 0;
}

bool expectedSamplesForQuality(const std::string& q, int& samples) {
    if (q == "draft") { samples = 32; return true; }
    if (q == "preview") { samples = 96; return true; }
    if (q == "standard") { samples = 256; return true; }
    if (q == "final") { samples = 768; return true; }
    return false;
}

std::vector<std::string> buildArgs(const std::string& sel, const Options& o, int threads) {
    std::vector<std::string> args{
        "--width", std::to_string(o.width),
        "--height", std::to_string(o.height),
        "--quality", o.quality,
        "--repeat", std::to_string(o.repeat),
        "--warmup", std::to_string(o.warmup),
        "--threads", std::to_string(threads),
        "--no-ppm"
    };
    if (isTypical(sel)) {
        std::string shortName = sel;
        if (sel.find("typical_i_") == 0) shortName = "typical_i";
        else if (sel.find("typical_ii_") == 0) shortName = "typical_ii";
        else if (sel.find("typical_iii_") == 0) shortName = "typical_iii";
        args.push_back("--bench-case");
        args.push_back(shortName);
    } else {
        // Full exact filename where known so --only cannot select multiple cases.
        std::string token = sel;
        if (sel == "02_round") token = "02_round_bokeh.ppm";
        else if (sel == "03_hex_blades") token = std::string("03_hex_") + "blades.ppm";
        else if (sel == "04_heart") token = "04_heart_foreground_background.ppm";
        else if (sel == "05_petzval") token = "05_petzval_swirl.ppm";
        else if (sel == "06_coma_positive") token = "06_coma_positive.ppm";
        else if (sel == "08_astig") token = "08_astigmatism.ppm";
        else if (sel == "09_anamorphic") token = "09_anamorphic.ppm";
        args.push_back("--only");
        args.push_back(token);
    }
    return args;
}

std::string historicalMsFor(const std::string& sel) {
    // User-supplied historical observations (ms), unpaired — attribution context only.
    if (sel.find("02_round") == 0) return "32956";
    if (sel.find("03_") == 0 || sel.find("hex") != std::string::npos) return "5287";
    if (sel.find("04_") == 0) return "5253";
    if (sel.find("05_") == 0) return "5259";
    if (sel.find("06_coma_positive") == 0) return "5759";
    if (sel.find("08_") == 0) return "5544";
    if (sel.find("09_") == 0) return "9980";
    return "—";
}

}  // namespace

int main(int argc, char** argv) {
    Options opts;
    if (!parseArgs(argc, argv, opts)) {
        printUsage(argv[0]);
        return 2;
    }
    int expectedSamples = 0;
    if (!expectedSamplesForQuality(opts.quality, expectedSamples)) {
        std::cerr << "Unknown --quality level for sample-budget verification: " << opts.quality << "\n";
        return 2;
    }
    if (opts.cases.empty()) {
        std::cerr << "Benchmark plan is empty (--cases produced no cases)\n";
        return 2;
    }
    const size_t plannedPairs = opts.threadCaps.size() * opts.cases.size();

    std::error_code ec;
    const std::filesystem::path tmpDir =
        std::filesystem::temp_directory_path() /
        ("kinolens_bench_" + std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(tmpDir, ec);

    const std::string v1Hash = sha256File(opts.v1);
    const std::string v2Hash = sha256File(opts.v2);
    std::string sysInfo = "unknown";
#ifdef __APPLE__
    ProcResult sp = runProcess({"/usr/sbin/sysctl", "-n", "machdep.cpu.brand_string"},
                               tmpDir / "sysctl.log");
    if (!sp.log.empty()) {
        sysInfo = sp.log;
        while (!sysInfo.empty() && (sysInfo.back() == '\n' || sysInfo.back() == '\r')) sysInfo.pop_back();
    }
#endif

    struct PairRow {
        std::string sel;
        int cap = 0;
        BenchResult v1, v2;
        double speedup = 0.0;
        bool speedTargetPass = false;
        bool absGateApplies = false;
        bool absGatePass = false;
        bool requiredPass = false;
        std::string order;
    };
    std::vector<PairRow> pairRows;

    for (int cap : opts.threadCaps) {
        for (size_t idx = 0; idx < opts.cases.size(); ++idx) {
            const std::string& sel = opts.cases[idx];
            const std::vector<std::string> baseArgs = buildArgs(sel, opts, cap);

            // Interleave invocation order across rounds/cases to reduce order bias.
            std::vector<BenchResult> runs1, runs2;
            for (int r = 0; r < opts.rounds; ++r) {
                const bool v1First = ((r + static_cast<int>(idx)) % 2 == 0);
                const std::string tag = capName(cap) + "_" + std::to_string(idx) + "_" + std::to_string(r);
                if (v1First) {
                    runs1.push_back(runMeasuredSide(opts.v1, baseArgs, 1, tmpDir, tag + "_v1",
                                                    expectedSamples, opts.repeat, false));
                    runs2.push_back(runMeasuredSide(opts.v2, baseArgs, 1, tmpDir, tag + "_v2",
                                                    expectedSamples, opts.repeat, true));
                } else {
                    runs2.push_back(runMeasuredSide(opts.v2, baseArgs, 1, tmpDir, tag + "_v2",
                                                    expectedSamples, opts.repeat, true));
                    runs1.push_back(runMeasuredSide(opts.v1, baseArgs, 1, tmpDir, tag + "_v1",
                                                    expectedSamples, opts.repeat, false));
                }
            }

            PairRow row;
            row.sel = sel;
            row.cap = cap;
            row.v1 = mergeRuns(runs1);
            row.v2 = mergeRuns(runs2);
            row.order = (opts.rounds == 1 && (idx % 2 == 1)) ? "v2->v1" : "alternating";
            if (row.v1.measured && row.v2.measured && row.v2.medianMs() > 0.0) {
                row.speedup = row.v1.medianMs() / row.v2.medianMs();
            }
            row.speedTargetPass = row.v1.measured && row.v2.measured && row.speedup >= 30.0;
            row.absGateApplies = isScene02(sel) || isScene03(sel);
            row.absGatePass = !row.absGateApplies || (row.v2.measured && row.v2.medianMs() < 500.0);
            // Complete paired measurement on BOTH sides is mandatory for every row,
            // and every planned round must have succeeded (no skipped/failed runs).
            const bool pairedComplete =
                row.v1.measured && row.v2.measured &&
                row.v1.runsOk == opts.rounds && row.v2.runsOk == opts.rounds;
            // Required hard gates: 02 AND 03 >=30x AND <500 ms, and typical <100 ms.
            // Other supplied scenes report >=30x target misses (gated by --strict-targets).
            row.requiredPass = pairedComplete;
            if (row.absGateApplies) {
                row.requiredPass = pairedComplete && row.speedTargetPass && row.absGatePass;
            } else if (isTypical(sel)) {
                row.requiredPass = pairedComplete && row.v2.medianMs() < 100.0;
            }
            pairRows.push_back(std::move(row));
            std::cout << "[" << capName(cap) << "] " << sel << " v1="
                      << (pairRows.back().v1.measured ? fmtMs(pairRows.back().v1.medianMs()) : "N/A")
                      << " ms v2=" << (pairRows.back().v2.measured ? fmtMs(pairRows.back().v2.medianMs()) : "N/A")
                      << " ms speedup=" << fmtRatio(pairRows.back().speedup) << "\n";
        }
    }

    // Standalone v2 optics-on-02-input check (informational full-pipeline measurement;
    // standalone C kernel budget itself belongs to test_lens_optics microbenchmarks).
    BenchResult opticsV2;
    if (std::find(opts.cases.begin(), opts.cases.end(), "02_round") != opts.cases.end()) {
        for (int cap : opts.threadCaps) {
            std::vector<std::string> oargs{
                "--quality", opts.quality, "--repeat", std::to_string(opts.repeat),
                "--warmup", std::to_string(opts.warmup), "--threads", std::to_string(cap),
                "--no-ppm", "--bench-case", "optics_02_input"
            };
            BenchResult b = runMeasuredSide(opts.v2, oargs, opts.rounds, tmpDir,
                                            capName(cap) + "_optics_02_input_v2",
                                            expectedSamples, opts.repeat, true);
            if (b.measured) opticsV2 = b;
        }
    }

    // Build Markdown ledger (create parent directory before opening the file).
    std::error_code parentEc;
    if (opts.out.has_parent_path()) std::filesystem::create_directories(opts.out.parent_path(), parentEc);
    std::ofstream md(opts.out, std::ios::trunc);
    if (!md) {
        std::cerr << "Cannot write ledger: " << opts.out << "\n";
        std::filesystem::remove_all(tmpDir, ec);
        return 2;
    }

    int requiredFails = 0, targetMisses = 0, incompletePairs = 0;
    for (const auto& r : pairRows) {
        if (!r.requiredPass) ++requiredFails;
        const bool pairComplete =
            r.v1.measured && r.v2.measured &&
            r.v1.runsOk == opts.rounds && r.v2.runsOk == opts.rounds;
        if (!pairComplete) ++incompletePairs;
        if (!isTypical(r.sel) && !r.absGateApplies && !r.speedTargetPass) ++targetMisses;
    }
    const bool plannedComplete = (pairRows.size() == plannedPairs && incompletePairs == 0);
    const bool overallPass = (requiredFails == 0 && plannedComplete &&
                              (!opts.strictTargets || targetMisses == 0));

    md << "# KinoLens v2.0.0 Paired Benchmark Ledger\n\n"
       << "Generated by `bench_render` on local hardware. All frame timings are internal CLI "
          "wall-clock medians / nearest-rank p95 excluding PPM and raw file I/O, including "
          "in-core allocation and finishing. Process cold start and CPU times are reported separately.\n\n"
       << "- v1 binary: `" << opts.v1.string() << "`\n"
       << "  - SHA-256: `" << v1Hash << "`\n"
       << "- v2 binary: `" << opts.v2.string() << "`\n"
       << "  - SHA-256: `" << v2Hash << "`\n"
       << "- Resolution: " << opts.width << "x" << opts.height << " · Quality: `" << opts.quality
       << "` (expected sample budget: " << expectedSamples << " samples/frame; verified in stats)"
          " · Warmups: " << opts.warmup << " · Timed frames per process: " << opts.repeat
       << " · Process rounds: " << opts.rounds << "\n"
       << "- Host: " << sysInfo << "\n"
       << "- Planned pairs measured completely: " << (pairRows.size() - static_cast<size_t>(incompletePairs))
       << " / " << plannedPairs << "\n"
       << "- Exit-gate status: **" << (overallPass ? "PASS" : "FAIL") << "** (required gate misses="
       << requiredFails << "; incomplete pairs=" << incompletePairs
       << "; other-scene 30x target misses=" << targetMisses
       << (opts.strictTargets ? ", strict-targets enabled" : ", strict-targets not enabled") << ")\n\n"
       << "## Paired scene and typical-shot results\n\n"
       << "| Cap | Case | v1 median ms | v1 p95 ms | v2 median ms | v2 p95 ms | Paired speedup | >=30x target | <500 ms gate (02/03) | Historical v1 ms (unpaired) | Unpaired hist ratio | Status |\n"
       << "| --- | --- | ---: | ---: | ---: | ---: | ---: | --- | --- | ---: | ---: | --- |\n";
    for (const auto& r : pairRows) {
        const bool typ = isTypical(r.sel);
        const bool pairComplete =
            r.v1.measured && r.v2.measured &&
            r.v1.runsOk == opts.rounds && r.v2.runsOk == opts.rounds;
        std::string status;
        if (!pairComplete) status = "FAIL (incomplete pair)";
        else if (typ) status = (r.v2.medianMs() < 100.0) ? "PASS (<100 ms)" : "MISS (<100 ms)";
        else if (r.absGateApplies) status = r.requiredPass ? "PASS (both gates)" : "MISS (02/03 gate)";
        else status = r.speedTargetPass ? "TARGET PASS" : "TARGET MISS (30x)";
        md << "| " << capName(r.cap) << " | " << r.sel << " | "
           << (r.v1.measured ? fmtMs(r.v1.medianMs()) : "N/A") << " | "
           << (r.v1.measured ? fmtMs(r.v1.p95Ms()) : "N/A") << " | "
           << (r.v2.measured ? fmtMs(r.v2.medianMs()) : "N/A") << " | "
           << (r.v2.measured ? fmtMs(r.v2.p95Ms()) : "N/A") << " | "
           << (r.speedup > 0.0 ? fmtRatio(r.speedup) : "N/A") << " | "
           << (typ ? "n/a" : (r.speedTargetPass ? "PASS" : "MISS")) << " | "
           << (r.absGateApplies ? (r.absGatePass ? "PASS" : "MISS") : "n/a") << " | "
           << historicalMsFor(r.sel) << " | "
           << (r.v2.measured && !historicalMsFor(r.sel).empty() && historicalMsFor(r.sel) != "—"
                   ? fmtRatio(std::atof(historicalMsFor(r.sel).c_str()) / r.v2.medianMs()) : "—") << " | "
           << status << " |\n";
    }

    md << "\n> Historical v1 ms values are the user-supplied observations from the architecture notes "
          "(32.96 s round, 5.29 s hex, etc.), **not paired baseline runs**. Unpaired historical ratios "
          "are context only and never used for the paired >=30x gate. Typical shots are declared proxy "
          "fixtures from the acceptance protocol: (i) CLI composite color with AutoLumaGradient and "
          "`IrisParams{}` otherwise, (ii) CLI 04 external ramp/foreground, (iii) CLI 03 with 8 px radius.\n\n"
       << "## Stage medians, active footprint and cold-process telemetry\n\n"
       << "| Cap | Case | Depth ms | Pupil ms | Gather ms | Finish ms | Active CoC px % | Samples | Uniform gather | v1 cold wall / user CPU ms | v2 cold wall / user CPU ms | Order |\n"
       << "| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | --- | --- | --- | --- |\n";
    for (const auto& r : pairRows) {
        const BenchResult& b = r.v2;
        std::ostringstream af;
        af << std::fixed << std::setprecision(1) << (100.0 * b.activeFrac);
        md << "| " << capName(r.cap) << " | " << r.sel << " | "
           << fmtMs(b.depthMs) << " | " << fmtMs(b.pupilMs) << " | " << fmtMs(b.gatherMs)
           << " | " << fmtMs(b.finishMs) << " | " << af.str() << " | "
           << b.samplesUsed << " (" << b.qualitySamples << " budget) | "
           << (b.uniform ? "yes" : "no") << " | "
           << fmtMs(r.v1.coldMedianMs()) << " / " << fmtMs(r.v1.userMedianMs()) << " | "
           << fmtMs(b.coldMedianMs()) << " / " << fmtMs(b.userMedianMs()) << " | "
           << r.order << " |\n";
    }

    md << "\n## Standalone v2 optics on 02 input (blur zero, legacy posts off)\n\n";
    if (opticsV2.measured) {
        md << "- Measured full-pipeline median: **" << fmtMs(opticsV2.medianMs())
           << " ms**, nearest-rank p95: **" << fmtMs(opticsV2.p95Ms())
           << " ms** (quality " << opts.quality << ", finish-stage median " << fmtMs(opticsV2.finishMs)
           << " ms). This is a full-pipeline end-to-end measurement, not an isolated `applyLensOptics` "
              "microbenchmark; the <=10 ms kernel gate is verified in `test_lens_optics`.\n";
    } else {
        md << "Pending — run against a `KINOLENS_V2` CLI build that includes `--bench-case optics_02_input`.\n";
    }

    md << "\n## Errors and unmeasured scopes\n\n";
    for (const auto& r : pairRows) {
        const bool pairComplete =
            r.v1.measured && r.v2.measured &&
            r.v1.runsOk == opts.rounds && r.v2.runsOk == opts.rounds;
        if (!pairComplete) {
            md << "- `" << r.sel << "` (cap " << capName(r.cap) << "): measured v1="
               << (r.v1.measured ? "yes" : "NO") << " (" << r.v1.runsOk << "/" << opts.rounds
               << " rounds) v2=" << (r.v2.measured ? "yes" : "NO") << " (" << r.v2.runsOk << "/"
               << opts.rounds << " rounds).";
            if (!r.v1.errors.empty()) md << " v1 error: `" << r.v1.errors << "`.";
            if (!r.v2.errors.empty()) md << " v2 error: `" << r.v2.errors << "`.";
            md << " Rebuild v1 with `scripts/build_v1_harness.sh` if using the original prebuilt v1 CLI.\n";
        }
    }
    md << "- AE 2026/2027 host timing, MFR 2/4-frame throughput, and Preview-mode sweeps: **Pending** "
          "(deferred to an authorized isolated host session; never extrapolated from offline CLI).\n";

    md.close();
    std::filesystem::remove_all(tmpDir, ec);

    std::cout << "\nLedger written: " << opts.out.string() << "\n"
              << "Overall benchmark gate: " << (overallPass ? "PASS" : "FAIL")
              << " · Required gate misses: " << requiredFails
              << " · Complete paired measurements: "
              << (pairRows.size() - static_cast<size_t>(incompletePairs)) << "/" << plannedPairs
              << " · Other-scene 30x target misses: " << targetMisses << "\n";
    if (opts.reportOnly) return 0;
    return overallPass ? 0 : 1;
}
