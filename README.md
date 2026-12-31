<div align="center">

<img src="docs/images/hero-banner.png" width="100%" alt="KinoLens 电影光学镜头">

# KinoLens 电影光学镜头 v2.0.1

**Shape the highlights. Pull focus. Add cinema optics and film texture in After Effects.**

[![release-v2.0.1](https://img.shields.io/badge/release-v2.0.1-b67a38)](https://github.com/luoboruodai/cineiris/releases/latest)
![macOS universal arm64 + x86_64](https://img.shields.io/badge/macOS-arm64%20%2B%20x86__64-262c38)
![Windows x64](https://img.shields.io/badge/Windows-x64%20.aex-0078d6)
[![AE 2022+ target](https://img.shields.io/badge/AE%20target-2022%2B-6554c0)](docs/INSTALL.md)
[![MIT](https://img.shields.io/badge/license-MIT-24796c)](LICENSE)
![C++17](https://img.shields.io/badge/C%2B%2B-17-315789)
![8/16/32-bpc](https://img.shields.io/badge/color-8%2F16%2F32--bpc-315789)
![MFR](https://img.shields.io/badge/CPU-MFR-24796c)
[![Core CI](https://github.com/luoboruodai/cineiris/actions/workflows/ci.yml/badge.svg)](https://github.com/luoboruodai/cineiris/actions/workflows/ci.yml)

**English** · [简体中文](README.zh-CN.md) · [Download v2.0.1 / Releases](https://github.com/luoboruodai/cineiris/releases/latest) · [Parameter guide (IDs 0–89)](docs/PARAMETERS.md)

</div>

KinoLens 电影光学镜头 is a native After Effects plug-in for lens depth of field, optical character, cinema optics, and film/framing texture. It runs on a single layer or an entire composite through an adjustment layer. Start with automatic depth on footage that has no Z pass, or connect an external depth layer for exact focus pulls.

> **Identity in v2.0.1:** macOS bundle `KinoLens.plugin` / Windows plug-in `KinoLens.aex`, menu/category **KinoLens**, display name **KinoLens 电影光学镜头**, matchName **`KinoLens_CinemaLens`**, macOS bundle ID **`com.luoboruodai.kinolens`**, version **2.0.1**. The GitHub repository and C++ namespace remain `luoboruodai/cineiris` and `aliris`.

## Highlights

| Lens & cinema control | What to try |
| --- | --- |
| Focus & depth | Automatic luminance/gradient depth, external depth layer, alpha, radial or flat plane; inspect CoC before rendering. |
| Aperture | Blade count, roundness, rotation on close, heart/star/flower/cat-eye shapes or a custom aperture map with 180° foreground flip. |
| Aberrations & breathing | Petzval swirl, coma, astigmatism, cat-eye vignetting, bokeh/lateral CA, distortion, focus breathing, onion rings and rim light. |
| Pupil Profile (new ID 69) | Native, **Soft** (`1 − 0.85r²`) or **Ring** (`0.15 + 1.85r⁴`) pupil energy distribution on both focus signs. |
| Cinema Optics (new IDs 70–76) | HDR horizontal **Streak**, **Ghosts** (three magnifications around optical center), broad **Veiling Glare**, threshold, componentwise **Coating Tint** (reflections only), and exact EV **Vignette** falloff. |
| Film & Framing (new IDs 78–89) | Red-warm **Halation** fringe outside bright cores, pedestal **Black Point**, hue-preserving **Highlight Rolloff**, signal-dependent **Film Grain** (chroma mix + animatable integer seed), and exact-coverage **Letterbox** (1.85 / 2.00 / 2.39 / 2.76 / custom). |
| CinemaScope preset (ID 2 = 6) | Anamorphic40 base plus Soft pupil, 0.35 streak (0.22 length), 0.08 ghosts, 0.04 veil, threshold 0.8, `(128,191,255)` coating and 0.7 EV vignette. Presets 1–4 reset IDs 69–76 to neutral; Custom and Film/Framing stay independent. |
| Workflow & UI | English, Chinese, or compact bilingual labels across **8 collapsible groups, 73 value controls, 89 explicit registrations** (`PARAM_COUNT = 90`, 9 static popups). Grayed controls keep values and keyframes. |

## Pipeline

~~~text
Depth & CoC → normalized pupil (Native/Soft/Ring) → depth/uniform gather → lens warp & lateral CA
→ focus breathing → v1 bokeh finish (Deakinizer / arcs / ring glow / bloom)
→ applyLensOptics (streak / ghosts / veil / tint / vignette)
→ applyFilmFinish (halation / black point / rolloff / grain / letterbox)
→ alpha-aware Mix % and sanitization
~~~

The sign of signed CoC distinguishes foreground from background. **Mix = 0** and diagnostic display modes bypass the v2 additions. New value controls require **Display = Beauty** and never modify Depth, CoC, or Aperture previews. Active optics/film post stages also run when **Blur Radius = 0** (pupil preview alone does not activate zero-blur posts).

## Identity change and migrating v1 projects

**KinoLens v2.x uses a new AE matchName: `KinoLens_CinemaLens` (v1 used `CineIris_OpticalDoF`).**

- After Effects binds saved effect instances by **matchName**, not merely by display name or numeric parameter disk IDs. Although disk IDs `1`–`67` and their order are unchanged from v1, **old CineIris layers do not relink to KinoLens automatically**.
- **Keeping v1 projects working:** keep `CineIris.plugin` installed alongside `KinoLens.plugin` (CineIris coexistence applies on macOS; installing `KinoLens.aex` on Windows never removes CineIris). The two bundles have different file names, bundle IDs and matchNames and can coexist in MediaCore. Do not delete CineIris from machines that still render v1 projects.
- **Migrating a shot manually:** apply **Effect > KinoLens > KinoLens 电影光学镜头** to the layer (or a new adjustment layer), transfer settings/keyframes (including external depth/aperture layer picks), then remove or disable the old CineIris instance. Once you no longer open v1 projects on a machine, quit AE and remove the CineIris plug-in files (and legacy `ALIris` if present) from the MediaCore folders.
- Full steps and checksums are in [docs/INSTALL.md](docs/INSTALL.md).

## Visual gallery

These branded plates show the underlying optical core's aperture, aberration, breathing and adjustment-layer behavior; v2-only streak/halation/grain/framing combinations can be rendered from the CLI with `--v2-scenes`.

![KinoLens Aperture shapes](docs/images/gallery-bokeh-shapes.png)

**Aperture shapes** · Compare the outline of each defocused light as the iris changes.

![KinoLens Swirl and aberrations](docs/images/gallery-swirl-aberration.png)

**Swirl and aberrations** · Follow the highlights from the center out to see how their orientation changes.

![KinoLens Breathing and anamorphic bokeh](docs/images/gallery-breathing-anamorphic.png)

**Breathing and anamorphic bokeh** · Watch framing during a focus pull and compare highlight proportions.

![KinoLens Adjustment layer](docs/images/adjustment-layer-demo.png)

**Adjustment layer** · One effect above the stack processes the visible layers beneath it.

## Quick start

1. Download from [Releases (latest)](https://github.com/luoboruodai/cineiris/releases/latest), quit AE, and install for your OS (full details and uninstall steps in [docs/INSTALL.md](docs/INSTALL.md)):
   - **macOS** — unzip `KinoLens-v2.0.1-macOS-universal.zip`, verify with `shasum -a 256 -c SHA256SUMS.txt`, and copy `KinoLens.plugin` into `/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` (all users) or `~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` (current user). Ad-hoc signed: if Gatekeeper quarantine blocks it, verify SHA-256 first and run `xattr -dr com.apple.quarantine "KinoLens.plugin"` from the extracted folder.
   - **Windows x64** — unzip `KinoLens-v2.0.1-windows-x64.zip`, check SHA-256 against `SHA256SUMS.txt`, and copy `KinoLens.aex` to `C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\KinoLens.aex` (standard, requires administrator rights) or `%APPDATA%\Adobe\Common\Plug-ins\7.0\MediaCore\` (per-user). Windows quarantine (`xattr`) does not apply; the `.aex` is not code-signed (see [Windows notes](docs/INSTALL.md#install-on-windows)).
2. Restart AE. Create an **Adjustment Layer** above your footage and select it.
3. Choose **Effect > KinoLens > KinoLens 电影光学镜头** (中文菜单：**效果 > KinoLens > KinoLens 电影光学镜头**).
4. Try **Petzval 85 旋焦** or **CinemaScope 电影宽幅**, tune **Blur Radius** and **Rack Focus**, then open **Cinema Optics** and **Film & Framing** for streak, halation, grain and letterbox. Switch **Display** from CoC back to **Beauty** before export.

## Performance and benchmark ledger

Targets are the frozen v2 contract gates; measured values below were measured on this Apple M5 Pro at **high background host load** (user AE 2026 + 2027 sessions and other jobs running, load average ~267) on the final verified `KinoLens.plugin` build (`bench_render` paired v1/v2 alternating runs, `1 warmup / 3 frames` per case, 640×360 Standard 256 spp). Full 12-scene CPU-time reduction: **10.7×** (63.44 s → 5.95 s CPU). Strict all-scene 30× gates are **not** all met — misses are listed honestly below.

| Metric | Contract target / gate | Measured v2 result |
| --- | --- | --- |
| Scene `02` Round Standard 640×360, auto workers | ≥30× paired speedup AND median <500 ms | v1 3,694.6 ms → v2 **193.7 ms median (19.1×)**, <500 ms PASS; clean-window best 48.9 ms median (56.3×); 30× not met under load |
| Other six supplied scenes (03, 04, 05, 06, 08, 09) | Target ≥30× paired each; 09 target <333 ms | 03 **95.5 ms (58.4×)** PASS; 04 1,451 ms (4.4×), 05 849 ms (5.5×), 06 424 ms (9.2×), 08 439 ms (10.1×), 09 934 ms (9.0×) — targets missed, reported as-is |
| Typical shot (i): CLI composite color + AutoLumaGradient, `IrisParams{}` otherwise | Median <100 ms at 640×360 Standard | Measured **282.6 ms** median (14.2× vs v1) — above target under host load |
| Typical shot (ii): CLI 04 external ramp / foreground | Median <100 ms individually | Measured **296.5 ms** median (16.1× vs v1) — above target under host load |
| Typical shot (iii): CLI 03 modified only to 8 px radius | Median <100 ms individually | Measured **49.0 ms** median (**70.8×** vs v1) — **PASS** |
| Standalone cinema optics budget (streak + ghosts + veil + vignette) | Target ≤10 ms (module gate) | **4.8–6.1 ms** min (clean-median 5.9–7.1 ms) — **PASS** |
| Film + framing module budget | Target ≤12 ms (module gate) | **2.7–2.8 ms** batch min — **PASS** |
| AE 2026/2027 host uncached repeats & MFR throughput | Host typical shots <100 ms, MFR both ways, layer/bpc logged | Pending isolated AE host run (see release notes) |

Run the paired benchmark and write the Markdown ledger (includes median, nearest-rank p95, speedup ratios, stage medians, active pixel fraction, binary SHA-256, cold-start and CPU telemetry):

~~~sh
./build/bench_render \
  --v1 work/v2_bench/v1_cli_kinoharness \
  --v2 build/kinolens_cli_render \
  --thread-caps auto,1,4,8 \
  --out work/v2_bench/kinolens_v2_bench_ledger.md
~~~

## Build from source

With CMake 3.21+ and a C++17 compiler, build the pure core, tests, benchmark runner and renderer without the Adobe SDK (`AUTO` skips the AE plug-in when the SDK is absent):

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DKINOLENS_BUILD_AE_PLUGIN=OFF -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/kinolens_cli_render --out-dir build/renders
python3 scripts/check_render_stats.py build/renders
~~~

CMake targets and binaries:

- `kinolens_core` — static C++17 optical core library (includes `gather_uniform`, `lens_optics`, `film_finish`).
- `kinolens_cli_render` → `./build/kinolens_cli_render` — default unfiltered run renders the original 12 PPM scenes; `--dump-raw <dir>` writes pre-PPM float32 `.kraw` fixtures outside the timer; `--v2-scenes` adds showcases 23+.
- `bench_render` → `./build/bench_render` — executable benchmark runner (deliberately not a CTest test).
- `test_gather_uniform`, `test_lens_optics`, `test_film_finish`, `test_v2_parity` — v2 suites. `test_v2_parity` is registered with CTest only when `-DKINOLENS_V1_GOLDEN_DIR=<dir>` is supplied; run it directly with `--ref <v1_raw_dir>` otherwise.
- Plugin option: `-DKINOLENS_BUILD_AE_PLUGIN=ON|OFF|AUTO` (alias `-DCINEIRIS_BUILD_AE_PLUGIN=...` retained). Never uses global `-mavx2` or `-ffast-math`; x86_64 AVX2 kernels are isolated with per-function target / TU guards and CPU dispatch.

For the plug-in binary — `KinoLens.plugin` (universal arm64 + x86_64 on macOS, `kinolens.pipl` PiPL and `KinoLens.rsrc` Rez resource) or `KinoLens.aex` on Windows (MSVC with AE SDK, or MinGW cross-build via `./scripts/build_windows_mingw.sh`) — set `AE_SDK_ROOT` and follow [docs/INSTALL.md](docs/INSTALL.md).

## Project layout

- [src/core](src/core) · `kinolens_core` optics, gather, lens elements and film finish
- [src/ae](src/ae) · AE bridge, bilingual controls, PiPL/Rez/plist identity
- [tests](tests) · CTest suites, CLI fixture renderer, parity gate and `bench_render`
- [scripts](scripts) · Build, v1 harness, bundle/PiPL verification, reproducible privacy-guarded packaging and image checks

## Documentation

[Installation, CineIris coexistence and migration](docs/INSTALL.md) · [All 89 parameter registrations (IDs 0–89)](docs/PARAMETERS.md) · [v2.0.1 release notes](docs/RELEASE_NOTES_v2.0.1.md) · [v2.0.0 release notes](docs/RELEASE_NOTES_v2.0.0.md) · [Historical v1.0.0 release notes](docs/RELEASE_NOTES_v1.0.0.md)

## Verification status

| Scope | Evidence |
| --- | --- |
| macOS `KinoLens.plugin` (universal) | Built from the same C++17 core, passes local CTest suites and offline CLI render stats gate, bundle/PiPL verified and installed locally. **Real After Effects 2026 host verification was performed for v1.0.0**; v2.0.x AE GUI host run is not re-certified here (v2 offline + install verified). Ad-hoc code signature. |
| Windows `KinoLens.aex` (x64) | Cross-compiled with MinGW + static runtime (libgcc/libstdc++/winpthread linked statically) and statically verified by `scripts/verify_windows_aex.py` (PE machine/exports `EffectMain`, PiPL resource, `2.0.1` VERSIONINFO, system-only DLL imports). Core CTest suites validated on real Windows CI (`windows-latest`, MSVC 2022). **NOT yet tested inside a physical Windows After Effects GUI session.** |
| CI | `.github/workflows/ci.yml` runs core build + CTest + offline render stats on `macos-latest`, `ubuntu-latest`, and `windows-latest` (`fail-fast: false`). |
| Historical v1.0.0 baseline | Preserved in [docs/RELEASE_NOTES_v1.0.0.md](docs/RELEASE_NOTES_v1.0.0.md). v1 host results do **not** certify Windows GUI behavior or v2 in-AE host rendering. |

## Acknowledgements

Inspired by the Nuke gizmo **AL_Iris 2.1** by [阿雷A_Lei](https://www.bilibili.com/video/BV1kimSzmEYs/). KinoLens is an independent C++ reimplementation for After Effects with no affiliation to the original author. Cinema optics and film/framing models are original image-space models; no measured camera-film stock response is claimed.

## License

[MIT](LICENSE) · Copyright (c) 2026 KinoLens Contributors (repository `luoboruodai/cineiris`)
