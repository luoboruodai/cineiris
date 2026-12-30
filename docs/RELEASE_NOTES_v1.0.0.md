# CineIris 电影光学景深 v1.0.0

Native optical depth-of-field plug-in for Adobe After Effects on macOS (Universal: Apple Silicon `arm64` + Intel `x86_64`, macOS 11.0+).
适用于 macOS 的 Adobe After Effects 原生光学景深插件（通用二进制：Apple Silicon `arm64` + Intel `x86_64`，需 macOS 11.0 及以上）。

## Highlights · 功能亮点

- **Depth-driven focus** — built-in depth modes for single-layer or Adjustment Layer workflows, plus an external depth-layer input for true Z-depth rack focus.
  **深度驱动对焦** — 内置深度模式可直接用于单图层或调整图层，也可接入外部深度图层实现真实 Z 深度拉焦。
- **Lens & bokeh shaping** — aperture blade count/rotation, Petzval swirl, anamorphic squeeze, cat's-eye, onion-ring, soap-bubble bright ring, chromatic aberration, and bokeh finish controls.
  **镜头与焦外塑形** — 光圈叶片数与旋转、旋焦（Petzval）、变形宽银幕挤压、猫眼、洋葱圈、肥皂泡亮环、色差与焦外质感调节。
- **Keyframable optical breathing** — focus-distance-driven field-of-view shift that animates smoothly with keyframes.
  **可打关键帧的镜头呼吸** — 随对焦距离变化的真实视场呼吸，支持关键帧平滑动画。
- **Trilingual UI** — switch parameter labels between 中英双语 Bilingual / 中文 / English.
  **三语界面** — 参数名称可在「中英双语 Bilingual / 中文 / English」之间切换。
- **Modern AE pipeline** — 8 / 16 / 32-bpc float color, SmartFX + Multi-Frame Rendering (MFR), Adjustment Layer safe (non-in-place).
  **现代 AE 管线** — 支持 8 / 16 / 32-bpc 浮点色深、SmartFX 与多帧渲染（MFR），可安全用于调整图层。

## What's in the box · 安装包内容

`CineIris-v1.0.0-macOS-universal.zip` extracts to `CineIris-v1.0.0-macOS-universal/` containing:
解压后目录 `CineIris-v1.0.0-macOS-universal/` 内含：

| File / 文件 | Description / 说明 |
| --- | --- |
| `CineIris.plugin` | Universal After Effects effect bundle (`com.luoboruodai.cineiris`, v1.0.0, ad-hoc signed) / 通用 AE 效果插件包（临时签名） |
| `INSTALL.txt` | Concise bilingual install & uninstall guide / 简明中英双语安装与卸载说明 |
| `install_macos.sh` | Optional one-command MediaCore installer (`--user` for per-user install) / 可选的一键安装脚本（`--user` 安装到当前用户） |
| `LICENSE` | MIT License / MIT 许可证 |

GitHub's automatic "Source code (zip/tar.gz)" archives require compiling from source.
GitHub 自动生成的源码压缩包需要自行编译，不含已构建的插件。

## Download and verify · 下载与校验

Download `CineIris-v1.0.0-macOS-universal.zip` and `SHA256SUMS.txt` from the [v1.0.0 release](https://github.com/luoboruodai/cineiris/releases/tag/v1.0.0) into the same folder, then verify before unzipping. Continue only if the ZIP reports `OK`.
从 [v1.0.0 发布页](https://github.com/luoboruodai/cineiris/releases/tag/v1.0.0) 将安装包与校验文件下载到同一目录，解压前先校验；确认显示 `OK` 后再继续。

```sh
shasum -a 256 -c SHA256SUMS.txt
```

## Installation · 安装

1. Quit After Effects completely (`Cmd+Q`). Unzip and drag `CineIris.plugin` into:
   完全退出 After Effects（`Cmd+Q`），解压后把 `CineIris.plugin` 拖入：

   ```text
   /Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/
   ```

   Per-user alternative (no admin rights) / 免管理员权限的当前用户目录：`~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/`. Or run `./install_macos.sh` (add `--user` for per-user). 也可运行 `./install_macos.sh`（加 `--user` 安装到当前用户）。

2. The bundle is ad-hoc signed. If macOS blocks it, remove quarantine after confirming the source and checksum:
   插件采用临时签名（ad-hoc）。若被 macOS 拦截，请在确认来源可信且校验通过后执行：

   ```sh
   xattr -dr com.apple.quarantine "/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/CineIris.plugin"
   ```

3. Restart After Effects and apply **Effect > CineIris > CineIris 电影光学景深** (`效果 > CineIris > CineIris 电影光学景深`). Applying on an **Adjustment Layer** and switching the project to **32-bpc** is recommended for HDR bokeh.
   重启 After Effects，在菜单中选择 **效果 > CineIris > CineIris 电影光学景深**。建议添加到**调整图层**，并将项目切换为 **32-bpc** 以获得 HDR 焦外高光。

## Verification status · 验证状态

All rows below were measured on the **final `CineIris.plugin` v1.0.0 bundle** on macOS 26.4 (Apple Silicon) with real After Effects 2026 v26.5.4 (`26.5.4x3`).
下表全部结果均在**最终 `CineIris.plugin` v1.0.0 发布包**上实测（macOS 26.4 Apple Silicon + 真实 After Effects 2026 v26.5.4 `26.5.4x3`）。

| Check / 检查项 | Status / 状态 |
| --- | --- |
| macOS Universal build (`arm64` + `x86_64`), 304-byte PiPL byte-parity, `_EffectMain` export, `Info.plist` (`com.luoboruodai.cineiris` 1.0.0), ad-hoc `codesign --verify --strict` / 通用构建、PiPL 字节一致、入口导出、签名 | Passed / 已通过 |
| CTest suite (9 suites: core optics, bilingual UI, pixel convert, `test_stress_edge`) / CTest 测试（9 项：核心光学、三语界面、像素转换、压力与边界测试） | Passed — 9/9 in Release build; ASan + UBSan (2.02M+ checks) and TSan runs reported 0 findings (macOS ASan leak detection unsupported) / 已通过 — Release 9/9；ASan+UBSan（202 万+ 检查）与 TSan 零报错 |
| GitHub Actions `Core CI` (`macos-latest` + `ubuntu-latest`) / 云端 CI 双平台 | Passed / 已通过 |
| Offline CLI renders (`cineiris_cli_render`) + pixel-statistics gate (`check_render_stats.py`) / 离线 CLI 渲染与像素统计门禁 | Passed — 12/12 finite renders, 12/12 stats checks / 已通过 — 12/12 渲染有限值，12/12 统计通过 |
| AE 2026 v26.5.4 — full host harness (`tests/ae_host_verify.jsx`): 22/22 steps, `app.effects` registration, 37 renders, 24 pixel pairs, 101 host checks → `total_failures=0` / 完整宿主验收脚本 | Passed / 已通过 |
| AE 2026 v26.5.4 — Adjustment Layer (identity, Petzval/hex/swirl, CoC & aperture debug, parity with regular layer) / 调整图层（含与普通图层逐像素一致性） | Passed / 已通过 |
| AE 2026 v26.5.4 — Regular footage layer + external depth layer + Heart bokeh + keyframed breathing / 普通图层 + 外部深度层 + 心形焦外 + 呼吸关键帧 | Passed / 已通过 |
| AE 2026 v26.5.4 — Trilingual UI live switch: 55/55 parameter names change 中文 → English → Bilingual and restore cleanly, 0 garbled / 三语界面 55/55 参数实时切换并还原，零乱码 | Passed / 已通过 |
| AE 2026 v26.5.4 — 8 / 16 / 32-bpc float rendering (32-bpc verified against an effect-disabled 32-bpc reference, cancelling AE's `saveFrameToPng` 32-bpc 0.1× export scaling) / 8/16/32 位浮点渲染（32 位以同位深关闭效果基准帧对比） | Passed / 已通过 |
| AE 2026 v26.5.4 — 19-parameter effectivity sweep (17 single + 2 paired A/B: roundness, rim light) / 19 项参数有效性扫描 | Passed / 已通过 |

## Known limitations · 已知限制

- **Windows** is not yet built or tested. / **Windows** 版本尚未构建或测试。
- **After Effects 2027** interactive GUI has not been re-verified for this release (the shared MediaCore 7.0 folder is scanned by AE 2027, but interactive behavior is unconfirmed). / **AE 2027** 交互界面本次尚未复验（共用 MediaCore 7.0 目录会被 AE 2027 扫描，但交互行为尚未确认）。
- **Premiere Pro** is untested. / **Premiere Pro** 未测试。
- The plug-in is **ad-hoc signed** (no Apple Developer ID notarization), so the `xattr -dr com.apple.quarantine` step may be required. / 插件为**临时签名**（未经 Apple 公证），可能需要执行上述 `xattr` 命令。

## Building from source · 从源码构建

```sh
# Core library, CLI renderer, and CTest suites (no Adobe SDK required):
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCINEIRIS_BUILD_AE_PLUGIN=AUTO
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/cineiris_cli_render --out-dir build/renders

# Full After Effects plug-in (requires the licensed Adobe After Effects SDK):
AE_SDK_ROOT=/path/to/AfterEffectsSDK ./scripts/build_macos.sh
python3 scripts/package_release.py
```

Without the Adobe AE SDK, CMake (`CINEIRIS_BUILD_AE_PLUGIN=AUTO`) skips `CineIris.plugin` and still builds `cineiris_core`, `cineiris_cli_render`, and all CTest suites.
未安装 Adobe AE SDK 时，CMake 会自动跳过 `CineIris.plugin`，仍可构建核心库、离线渲染器与全部测试。

## Acknowledgements · 致谢

Inspired by **AL_Iris 2.1** for Nuke by **阿雷A_Lei**. Released under the [MIT License](../LICENSE).
灵感来自 **阿雷A_Lei** 的 Nuke 插件 **AL_Iris 2.1**。本项目基于 [MIT 许可证](../LICENSE)发布。
