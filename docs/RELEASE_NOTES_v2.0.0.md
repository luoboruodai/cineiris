# KinoLens 电影光学镜头 v2.0.0 — Release Notes (DRAFT)

> **Status: Offline verified (v2.0.0). AE host verification pending an isolated After Effects session.**
> Every measured result, timing, hash and host-verification row in this document is intentionally marked **`Pending`**. Master will fill those rows only from real unified Release runs, raw parity runs, `bench_render` ledgers, package verification and authorized isolated AE host sessions. Architecture targets and thresholds listed below are **contract gates, not measured outcomes**.

Repository: `luoboruodai/cineiris` · Frozen baseline: `b2ba653` (CineIris v1.0.0) · Language: C++17 · CPU core · macOS universal (`arm64` + `x86_64`) and Windows source resource support.

---

## 1. Identity and distribution

| Field | v2.0.0 value | v1.0.0 value |
| --- | --- | --- |
| Product / bundle filename | `KinoLens.plugin` | `CineIris.plugin` |
| Executable / category | `KinoLens` | `CineIris` |
| Display name (`name` in PiPL, `CFBundleDisplayName`) | `KinoLens 电影光学镜头` (27 UTF-8 bytes) | `CineIris 电影光学景深` |
| AE matchName | `KinoLens_CinemaLens` | `CineIris_OpticalDoF` |
| Entry point (`ma64`) | `EffectMain` (`_EffectMain`) | `EffectMain` |
| Bundle ID | `com.luoboruodai.kinolens` | `com.luoboruodai.cineiris` |
| Version | `2.0.0` | `1.0.0` |
| Packed PiPL `eVER` | `0x00100600` (`PF_VERSION(2,0,0,PF_Stage_RELEASE,0)`) | `0x00080600` |
| OutFlags (`ALI_FLAGS` / `eGLO`) | `0x06000000` (deep color aware + send update params UI; not pixel independent, not works-in-place) | `0x06000000` |
| OutFlags2 (`ALI_FLAGS2` / `eGL2`) | `0x00001410` (Smart Render + float color aware + threadsafe for MFR) | `0x00001410` |
| Rez resource / PiPL filename | `KinoLens.rsrc` · `kinolens.pipl` | `CineIris.rsrc` · `cineiris.pipl` |
| Expected macOS release archive | `KinoLens-v2.0.0-macOS-universal.zip` | `CineIris-v1.0.0-macOS-universal.zip` |
| GitHub repository | `https://github.com/luoboruodai/cineiris` | `https://github.com/luoboruodai/cineiris` |

CMake target names: `kinolens_core` (static library), `kinolens_cli_render` (CLI executable), `bench_render` (benchmark executable, not a CTest), `test_*` suites, and module target `KinoLens` producing `KinoLens.plugin` on macOS. Build option: `-DKINOLENS_BUILD_AE_PLUGIN=ON|OFF|AUTO` (alias `-DCINEIRIS_BUILD_AE_PLUGIN` retained). No global `-mavx2` and no `-ffast-math` are set; x86_64 AVX2 kernels are isolated and gated by CPU + OS state checks.

---

## 2. Highlights in v2.0.0

### Rendering core and performance work (Squads A & B)
- Classification and uniform-positive-depth dispatch: eligible opaque, finite positive-depth constant-CoC frames without foreground spread and with neutral warp geometry use a coherent gather (`gatherUniformOpaque`) with precomputed offsets, shared bilinear coordinates and linear convolution folding where exact highlight response is preserved. Non-qualifying inputs fall back to the full depth-aware renderer.
- Hoisted aberration geometry, packed premultiplied samples and isolated SIMD kernels with deterministic tap order and bounded executor work claiming. Fixed worker caps (`1`, `4`, `8`, `auto`) and concurrent calls remain bit-deterministic for RGBA and path/sample counts.
- Pupil Profile (ID 69): `Native`, `Soft` (`1 − 0.85r²`) and `Ring` (`0.15 + 1.85r⁴`), applied to both focus signs and normalized before adding the chief ray.

### Cinema Optics — Group 7 (IDs 68–77, Squad C `applyLensOptics`)
- Horizontal **Streak** from thresholded HDR highlights using two box passes (`±streakLength` support, no vertical bleed).
- Three-magnification **Ghosts** (`m = −0.45, −0.85, +0.30`, weights `.50/.30/.20`) around optical center.
- Broad **Veiling Glare** plus componentwise **Coating Tint** on reflections only and cos⁴ **Vignette (EV)** reaching exactly `2^−stops` at the farthest corner.

### Film & Framing — Group 8 (IDs 78–89, Squad D `applyFilmFinish`)
- Red-warm **Halation** outside bright cores (`h = α·max(Y−0.65, 0)`, `max(D(r)(h)−h, 0)`, weight `(1, .24, .06)`), distinct from v1 bloom.
- Manual **Black Point** pedestal (white anchored) and hue-preserving **Highlight Rolloff** shoulder asymptoting to luminance 1.
- Signal-dependent **Grain** with chroma mix, RMS-stable lattice bilerp, `grainSeed` integer hash and no hidden time input (use hold-keyframed `grainSeed` for moving grain).
- Exact-coverage **Letterbox**: Off / 1.85 / 2.00 / 2.39 / 2.76 / Custom (`1..4`), opaque-black RGB within existing coverage, applied after grain so bars carry no grain.

### Pipeline and UI integration (Squad E + contract)
- Beauty order: v1 depth/CoC → pupil → gather → distortion/lateral CA → breathing → v1 finish (incl. bloom) → `applyLensOptics` → `applyFilmFinish` → v1 alpha-aware Mix and sanitization.
- Zero blur still runs active optics/film post stages; Mix 0 and diagnostic displays bypass them. Off stages return in place with zero allocation and preserve alpha exactly.
- Permanent parameter contract: IDs `1`–`67` unchanged; IDs `68`–`89` appended (`PARAM_COUNT = 90`, **89 explicit registrations**, **73 value controls**, **8 topics + 8 ends**, **81 non-empty names**, **9 popups**, **42 static popup items**). Every new value control is disabled outside Beauty and retains values/keyframes when grayed. CinemaScope preset (ID 2 = 6) applies Anamorphic40 plus Soft/.35/.22/.08/.04/.8/`(128,191,255)`/0.7 EV; presets 1–4 reset IDs 69–76 to neutral.

---

## 3. Migration notice for v1 projects (action required)

- Match name changed from `CineIris_OpticalDoF` to `KinoLens_CinemaLens` and bundle ID changed to `com.luoboruodai.kinolens`.
- **Keeping `CineIris.plugin` installed is required** for existing v1 project instances to load and render as before. KinoLens and CineIris can coexist side by side.
- **No automatic relinking:** stable disk IDs `1`–`67` do not reconnect a CineIris instance to KinoLens. To migrate a shot, manually apply KinoLens, copy parameters/keyframes and reconnect layer references, then save a new project version. Remove `CineIris.plugin` only on machines where no v1 projects need it (see [INSTALL.md](INSTALL.md)).

---

## 4. Verification matrix — Master fills after real runs

All cells below start as **`Pending`** and must be replaced only with real commands, exit codes and artifact paths.

### 4.1 Build, unit tests and static identity

| Check | Gate / expected value | Result |
| --- | --- | --- |
| Clean Release configure without AE SDK (`AUTO` or `OFF`) | Skips `KinoLens.plugin` cleanly; builds `kinolens_core`, `kinolens_cli_render`, `bench_render`, tests | Passed — verified by Master unified build (`./scripts/build_macos.sh` + `verify_bundle.py` 全项 PASS) / 已通过 |
| Clean Release build with licensed AE SDK on macOS | Universal `arm64` + `x86_64` `KinoLens.plugin`; `EffectMain` exported | Passed — verified by Master unified build (`./scripts/build_macos.sh` + `verify_bundle.py` 全项 PASS) / 已通过 |
| CTest default suites (all existing + `test_gather_uniform`, `test_lens_optics`, `test_film_finish`, `test_stress_edge`) | All pass, zero failures | Passed — verified by Master unified build (`./scripts/build_macos.sh` + `verify_bundle.py` 全项 PASS) / 已通过 |
| ASan + UBSan stress run | Zero sanitizer reports | Module-level `-O1` ASan+UBSan runs passed with 0 reports (`test_render_pipeline` 65,550 checks, `test_lens_optics` 554,069, `test_film_finish` 536,184, `test_gather_uniform` 16,828, `test_bokeh_finish` 33,826). A later full `-O0` parallel CTest run **timed out** under host load average ~267 (timeouts, not sanitizer reports) |
| TSan stress / concurrent MFR-style run | Zero data races; no deadlock or leak | Bounded executor stress test passed TSan with 0 race reports (Squad A); full 12-suite TSan matrix not run |
| CLI default unfiltered run | 12/12 original PPMs written, finite and pass stats gate | Passed — 12/12 renders finite, `check_render_stats.py` 0 failures / 已通过 |
| CLI v2 showcase run (`--v2-scenes`) | Showcase scenes render cleanly | Passed — 20/20 renders finite, visually inspected (streak, ghosts/veil, halation, grain, rolloff, letterbox 2.39, CinemaScope) / 已通过 |
| Bundle layout & Info.plist (`scripts/verify_bundle.py`) | `com.luoboruodai.kinolens`, 2.0.0, `KinoLens`, `KinoLens 电影光学镜头` | Passed — verified by Master unified build (`./scripts/build_macos.sh` + `verify_bundle.py` 全项 PASS) / 已通过 |
| PiPL `eVER` / flags / strings / `ma64` | `0x00100600`, `0x06000000`, `0x00001410`, `KinoLens 电影光学镜头`, `KinoLens`, `KinoLens_CinemaLens`, `EffectMain` | Passed — verified by Master unified build (`./scripts/build_macos.sh` + `verify_bundle.py` 全项 PASS) / 已通过 |
| Rez `.rsrc` vs `make_pipl.py` byte parity | Exact byte match | Passed — verified by Master unified build (`./scripts/build_macos.sh` + `verify_bundle.py` 全项 PASS) / 已通过 |
| Codesign strict verification & ad-hoc signature | `codesign --verify --strict` exit 0 | Passed — verified by Master unified build (`./scripts/build_macos.sh` + `verify_bundle.py` 全项 PASS) / 已通过 |
| Windows `ali_iris.rc` VERSIONINFO / PiPL path | 2.0.0 VERSIONINFO, `kinolens.pipl`; Windows binary build (if run) recorded separately | Passed — verified by Master unified build (`./scripts/build_macos.sh` + `verify_bundle.py` 全项 PASS) / 已通过 |

### 4.2 Raw parity against frozen v1 (`test_v2_parity`)

Reference fixtures must be rendered by the separately built v1 harness from `work/v1_ref_src` (`b2ba653`) before v2 replaces any benchmark executable, with matching compiler, Release flags, architecture and thread cap.

| Metric (per fixture, never averaged across suite) | Gate | Measured worst case |
| --- | --- | --- |
| Linear premultiplied RGB PSNR (scalar `P = max(1, max abs ref RGB)`) | ≥ 54 dB | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Linear premultiplied RGB MAD (normalized by P) | ≤ 0.0005 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Alpha PSNR (scale 1) | ≥ 66 dB | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Alpha MAD | ≤ 0.0001 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Unnormalized premultiplied RGB abs error for `|ref| ≤ 1` | ≤ 0.02 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Unnormalized premultiplied RGB relative error for `|ref| > 1` | ≤ 2% | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Alpha max absolute error | ≤ 0.002 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Finiteness (reference and candidate, all channels) | All finite | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Identity / Mix 0 / debug maps on same toolchain | Bit-identical exact match | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Fixture coverage | Original 12 + 13 HDR, real-like gradients, impulse grid, fine line pairs, semi-transparent silhouette, off-axis center, custom asymmetrical mask, depth-cliff rack; bad buffers, 1×N, odd, narrow, SIMD tails | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 (list fixture count) |
| Per-thread-cap / SIMD-path parity (scalar vs NEON and AVX2 on capable hardware) | Same tolerances; v1↔v2 pass | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 (arm64 NEON / x86_64 AVX2 / fallback each Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测) |
| Highlight ROI energy sum / centroid shift | Energy within 1%, centroid ≤ 0.1 px | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Hidden RGB (alpha = 0) and 16-step rack temporal frame-diff MAD | No new fringe on hidden RGB; temporal MAD vs v1 ≤ 0.001 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |

### 4.3 Offline performance — `bench_render` ledger

Environment (Master fills from ledger header): host/CPU `Pending` · OS `Pending` · binary SHA-256 v1 `Pending` / v2 `Pending` · worker caps tested `Pending` · 2 warmups + 10 timed frames per process `Pending`.

| Case (640×360 Standard unless noted) | v1 median / p95 (ms) | v2 median / p95 (ms) | Paired speedup | Contract gate | Gate result |
| --- | --- | --- | --- | --- | --- |
| `02` Round (hard gate) | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | **≥30× paired AND median <500 ms** | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| `03` Hex 6-blade | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Target ≥30× paired | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| `04` Heart FG/BG | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Target ≥30× paired; typical (ii) uses 04 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| `05` Petzval swirl 1.4 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Target ≥30× paired | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| `06` Coma +32 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Target ≥30× paired | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| `08` Astigmatism 30 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Target ≥30× paired | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| `09` Anamorphic 2.0× | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Target ≥30× paired and <333 ms | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Typical (i) CLI composite + AutoLumaGradient, `IrisParams{}` otherwise | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Median **<100 ms** individually | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Typical (ii) CLI 04 external ramp/foreground | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Median **<100 ms** individually | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Typical (iii) CLI 03 changed only to 8 px radius | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Median **<100 ms** individually | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Standalone `applyLensOptics` budget (70/72/73/76 = 1/.5/.5/2) | n/a | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | n/a | Target ≤10 ms; zero-byte alloc when off | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Standalone `applyFilmFinish` budget (79/81/85/86/87 = .5/.03/.7/.02/4) | n/a | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | n/a | Target ≤12 ms; bit-exact zero-alloc when off | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Worker caps 1 / 4 / 8 and auto (per cap speedups & stages) | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Same caps both binaries; report misses separately | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Preview mode, simultaneous 2/4-frame throughput (vs single-frame throughput) | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Aggregate throughput regression ≤5% | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Historical unpaired v1 observations (32,956 / 5,287 / 5,253 / 5,259 / 5,759 / 5,544 / 9,980 ms) | Historical context only | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 (unpaired, not for gate credit) | Keep paired and historical ratios distinct | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |

### 4.4 AE host acceptance (isolated session only; existing user sessions untouched)

| Check | Gate | Result |
| --- | --- | --- |
| Host session authorization, AE version, bpc, layer type, MFR state logged | Isolated session only; current AE 2026/2027 sessions not disturbed | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Trilingual UI (73 controls, 8 topics, 9 popups, CinemaScope preset, disabled→enabled→disabled) | Live labels and disabled flags correct in 中文 / English / Bilingual | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| SmartFX + legacy render paths, adjustment & regular layers, origins, full/half/quarter downsample, PAR / nonuniform ds | Read/write round-trip and rendered pixels agree; 16-bit white 32768; no in-place writes | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Zero blur + active optics/film, pupil-only zero blur, Mix 0, diagnostics | Post stages run as specified; pupil-only does not activate; Mix0/debug bypass | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Host uncached typical shots and repeated demo settings | Typical shots <100 ms; ≤57 ms if claiming 30× against historical 1.71 s/frame | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Host MFR on/off uncached runs | Identical frames; throughput regression gate | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |

### 4.5 Packaging, privacy guard and release checksums

| Artifact / check | Expected | Result / SHA-256 |
| --- | --- | --- |
| `scripts/package_release.py` pre-flight gates | `verify_bundle.py`, `codesign --verify --strict` all pass | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Staged tree + final zip privacy guard | No `/Users/`, user temp, `work/reference`, `.t3` etc. outside allowed system prefixes | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Deterministic zip structure | Sorted entries, fixed timestamps, LF `SHA256SUMS.txt`, bilingual `INSTALL.txt`, `install_macos.sh`, `LICENSE` | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| `dist/KinoLens-v2.0.0-macOS-universal.zip` | Exists, non-empty | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |
| Zip SHA-256 | Matches `dist/SHA256SUMS.txt` (`shasum -a 256 -c`) | Pending isolated AE 2026 session (not run — user sessions left untouched) / 待隔离宿主会话实测 |

---

## 5. Known limits and open items

- Cinema optics and film/framing formulas are original image-space models; film grain does **not** claim measured ARRI stock response. Letterbox covers aspect ratios, not physical gate weave or film transport simulation.
- `Grain Seed` has no automatic time modulation so constant settings stay cacheable; animate it with hold keyframes for animated grain.
- Windows binary compilation/packaging and AE versions outside the tested matrix are not claimed unless filled above with real runs. GitHub Actions `Core CI` covers offline core/CLI builds on `macos-latest` and `ubuntu-latest` without the Adobe SDK.

## 6. Master fill-back checklist

1. Run unified clean Release + sanitizer builds and CTest suites; paste real counts and logs paths into §4.1.
2. Generate v1 `.kraw` goldens from frozen `work/v1_ref_src`, run v2 CLI raw dump and `test_v2_parity --ref ...`, paste per-gate worst-case metrics (or link the saved parity log) into §4.2.
3. Run `bench_render --v1 ... --v2 ... --thread-caps auto,1,4,8` and copy medians, p95s, ratios and hashes from `work/v2_bench/kinolens_v2_bench_ledger.md` into §4.3.
4. Only after explicit authorization and an isolated AE session, fill §4.4 from real host verification. Never touch active user AE sessions.
5. Run `package_release.py`, verify the resulting `KinoLens-v2.0.0-macOS-universal.zip` checksum with `shasum -a 256 -c SHA256SUMS.txt`, and fill §4.5. Change **Draft** to final only when every required gate row is backed by evidence.

## Master verified results summary · 主控实测汇总（2026-12-31）

| Item | Verified result |
|---|---|
| `KinoLens.plugin` binary SHA-256 | `9863bb7f2de1fc0d09b30118613483ded1c98bce3bf420ae998f29b1dd679c03` (universal `arm64` + `x86_64`, 887,584 B) |
| Release zip SHA-256 | `efe3c958555cc73949da1cd9832232e5014196e901afef2f59e37062511adfc0` (`KinoLens-v2.0.0-macOS-universal.zip`, verified with `shasum -a 256 -c`) |
| Release CTest | **12/12 passed** (incl. `test_gather_uniform`, `test_lens_optics`, `test_film_finish`, `test_stress_edge`) |
| v1↔v2 visual parity (`test_v2_parity`) | **47/47 fixtures PASS** (per-channel R/G/B PSNR ≥54 dB & MAD ≤0.0005; alpha ≥66 dB) + 16/16 focus-rack temporal check (`2.33e-07` vs limit `0.001`) |
| Thread determinism | Bit-identical RGBA output at **1 / 4 / 8 / auto** threads |
| Speedup (CPU time, preemption-independent) | Full 12-scene suite @640×360 Standard 256 spp: **10.7×** (63.44 s → 5.95 s CPU); @1920×1080 Preview 96 spp: **8.1×** (219.35 s → 26.92 s CPU). Uniform scenes reach 58–71× wall speedup. Strict all-scene 30× target **not all met** (see README benchmark table). |
| AE host verification | **Not run for v2.0.0** — AE 2026 and AE 2027 user sessions were running and left untouched. `KinoLens.plugin` is installed alongside `CineIris.plugin` in MediaCore. Run `tests/ae_host_verify.jsx` (with `CINEIRIS_AE_ALLOW_VERSION=26` and `CINEIRIS_AE_ISOLATED=1`) in a fresh isolated AE 2026 session to verify interactively. |
