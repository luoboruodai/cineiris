<div align="center">

<img src="docs/images/hero-banner.png" width="100%" alt="CineIris 电影光学景深">

# CineIris 电影光学景深

**Shape the highlights. Pull focus. Give a shot its own lens in After Effects.**

[![v1.0.0](https://img.shields.io/badge/release-v1.0.0-b67a38)](https://github.com/luoboruodai/cineiris/releases/tag/v1.0.0)
![macOS universal arm64 + x86_64](https://img.shields.io/badge/macOS-arm64%20%2B%20x86__64-262c38)
[![AE 2022+ target](https://img.shields.io/badge/AE%20target-2022%2B-6554c0)](docs/INSTALL.md)
[![MIT](https://img.shields.io/badge/license-MIT-24796c)](LICENSE)
![C++17](https://img.shields.io/badge/C%2B%2B-17-315789)
![8/16/32-bpc](https://img.shields.io/badge/color-8%2F16%2F32--bpc-315789)
![MFR](https://img.shields.io/badge/CPU-MFR-24796c)
[![Core CI](https://github.com/luoboruodai/cineiris/actions/workflows/ci.yml/badge.svg)](https://github.com/luoboruodai/cineiris/actions/workflows/ci.yml)

**English** · [简体中文](README.zh-CN.md) · [Download v1.0.0](https://github.com/luoboruodai/cineiris/releases/tag/v1.0.0) · [Parameter guide](docs/PARAMETERS.md)

</div>

Turn distant streetlights into soft discs or a swirl of polygonal highlights. CineIris is a native After Effects plug-in that works on a single layer or the entire composite. Start with automatic depth, then bring in a depth pass for precise focus pulls.

## Highlights

| Lens control | What to try |
| --- | --- |
| Focus | Choose automatic, external, alpha, radial or flat depth. Inspect the circle of confusion (CoC) before rendering. |
| Aperture | Dial in blade count and roundness, choose a heart or star, or supply a custom map. |
| Aberrations | Combine Petzval swirl, coma and cat-eye clipping to change the edges of the frame. |
| Breathing | Animate the focus pull and tune the accompanying change in framing. |
| Workflow | Switch between English, Chinese and bilingual labels. Preview at 32 samples and finish at up to 768. |

## Visual gallery

![CineIris Aperture shapes](docs/images/gallery-bokeh-shapes.png)

**Aperture shapes** · Compare the outline of each defocused light as the iris changes.

![CineIris Swirl and aberrations](docs/images/gallery-swirl-aberration.png)

**Swirl and aberrations** · Follow the highlights from the center out to see how their orientation changes.

![CineIris Breathing and anamorphic bokeh](docs/images/gallery-breathing-anamorphic.png)

**Breathing and anamorphic bokeh** · Watch the framing during a focus pull and compare the proportions of the highlights.

![CineIris Adjustment layer](docs/images/adjustment-layer-demo.png)

**Adjustment layer** · One effect above the stack processes the visible layers beneath it.

## Quick start

1. Quit AE, unzip the [macOS release](https://github.com/luoboruodai/cineiris/releases/tag/v1.0.0) and copy `CineIris.plugin` to one [MediaCore folder](docs/INSTALL.md).
2. Restart AE. Create an **Adjustment Layer** above your footage and select it.
3. Choose **Effect > CineIris > CineIris 电影光学景深** or drag the effect onto the adjustment layer.
4. Try **Petzval 85**. Adjust **Blur Radius** and **Rack Focus**. Switch **Display** from **CoC** back to **Beauty** before export.

## How it works

~~~text
Depth + focus → signed CoC → aperture sampling + aberrations → bokeh finish → mix
~~~

The sign distinguishes foreground from background. The magnitude sets the blur radius. Breathing changes the framing as focus moves.

## Build from source

With CMake 3.21+ and a C++17 compiler, build the core, tests and renderer without the Adobe SDK.

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCINEIRIS_BUILD_AE_PLUGIN=OFF -DBUILD_TESTING=ON
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
./build/cineiris_cli_render --out-dir build/renders
python3 scripts/check_render_stats.py build/renders
~~~

For the full plug-in, set `AE_SDK_ROOT` and follow the [macOS build guide](docs/INSTALL.md).

## Project layout

- [src/core](src/core) · `cineiris_core` optics and rendering
- [src/ae](src/ae) · AE integration, controls and resources
- [tests](tests) · CTest suites, CLI renderer and AE harness
- [scripts](scripts) · Build, packaging and image checks

## Documentation

[Installation and troubleshooting](docs/INSTALL.md) · [All 67 parameter slots](docs/PARAMETERS.md) · [Release notes](docs/RELEASE_NOTES_v1.0.0.md)

## Verification status

| Scope | Evidence |
| --- | --- |
| Verified offline | Universal macOS build (arm64 + x86_64), 9/9 CTest suites (incl. ASan/UBSan/TSan-clean stress & 1/4/8-thread determinism suite), 12/12 offline CLI renders, GitHub Actions `Core CI` on `macos-latest` + `ubuntu-latest`. |
| Verified in AE 2026 (26.5.4) | Final `CineIris.plugin` v1.0.0 (`CineIris_OpticalDoF`): 22/22 harness steps, 37 renders, 101 host checks, 0 failures — adjustment layer (incl. pixel parity with a regular layer), external depth layer, live 55/55 parameter-name switching across 中文 / English / Bilingual, 8/16/32-bpc, keyframed breathing, and a 19-parameter effectivity sweep. |
| Unverified | AE 2022+ is the target range. Other versions, including an interactive AE 2027 GUI session, and Premiere Pro remain unverified. Windows has a resource file (`.rc`) only as source support. No Windows binary was shipped or tested. |

## Acknowledgements

Inspired by the Nuke gizmo **AL_Iris 2.1** by [阿雷A_Lei](https://www.bilibili.com/video/BV1kimSzmEYs/). CineIris is an independent C++ reimplementation for After Effects with no affiliation to the original author.

## License

[MIT](LICENSE) · Copyright (c) 2026 CineIris Contributors
