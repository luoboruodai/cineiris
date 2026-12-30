# KinoLens 电影光学镜头 · v2.0.0 安装指南 / Installation Guide

[English](#english) · [中文](#中文) · [GitHub Releases](https://github.com/luoboruodai/cineiris/releases) · [Parameter guide / 参数手册](PARAMETERS.md)

| Identity item | KinoLens v2.0.0 | Legacy v1.0.0 |
| --- | --- | --- |
| macOS bundle | `KinoLens.plugin` | `CineIris.plugin` |
| Bundle ID | `com.luoboruodai.kinolens` | `com.luoboruodai.cineiris` |
| AE matchName | `KinoLens_CinemaLens` | `CineIris_OpticalDoF` |
| Category / menu | `KinoLens` → `KinoLens 电影光学镜头` | `CineIris` → `CineIris 电影光学景深` |
| PiPL version (`eVER`) | `0x00100600` (`PF_VERSION(2,0,0,PF_Stage_RELEASE,0)`) | `0x00080600` (1.0.0) |
| Release archive (expected) | `KinoLens-v2.0.0-macOS-universal.zip` | `CineIris-v1.0.0-macOS-universal.zip` |

---

## English

### Before installing: keep or remove CineIris?

KinoLens v2.0.0 is a **separate After Effects identity**, not an in-place matchName replacement:

1. **Old projects need CineIris.** After Effects looks up saved effect instances by `matchName`. KinoLens's matchName (`KinoLens_CinemaLens`) differs from CineIris's (`CineIris_OpticalDoF`), so v1 layers on the timeline stay bound to CineIris. Unchanged disk IDs `1`–`67` do **not** relink them.
2. **Safe side-by-side installation.** Because bundle file name, bundle ID, PiPL name and matchName all differ, `CineIris.plugin` and `KinoLens.plugin` can coexist in the same MediaCore folder. Installing KinoLens with the included `install_macos.sh` script only touches `KinoLens.plugin` and never removes `CineIris.plugin`.
3. **Manual migration when you want v2 features.** Open a backup of the project, apply **Effect > KinoLens > KinoLens 电影光学镜头** to the desired layer (or a new adjustment layer), manually copy parameter values and keyframes (and reconnect any external Depth Layer / Aperture Map layer pickers), verify the look and render, then disable or delete the old CineIris effect. Save as a new project version.
4. **Only remove CineIris after checking old projects.** Once you are certain no project opened on this machine still uses CineIris, quit After Effects and move `CineIris.plugin` (and legacy `ALIris.plugin`, if present) out of **both** MediaCore folders below. Removing CineIris while old projects still reference it makes those layers lose their effect (AE shows a missing-effect warning); it does not convert them to KinoLens.

### Install on macOS

The universal bundle targets macOS 11+ on Apple silicon (`arm64`) and Intel (`x86_64`). The AE target range is AE 2022+. v2.0.0 host verification status is tracked as **Pending** in the [v2.0.0 release notes](RELEASE_NOTES_v2.0.0.md) until Master fills real run results; historical v1 host results are listed only in [v1 release notes](RELEASE_NOTES_v1.0.0.md). No Windows binary has been shipped or tested.

1. Quit After Effects completely (**Cmd+Q**) and other Adobe video apps.
2. Download and unzip `KinoLens-v2.0.0-macOS-universal.zip`. If `SHA256SUMS.txt` is published beside it, verify in Terminal from the download folder:
   ```sh
   shasum -a 256 -c SHA256SUMS.txt
   ```
3. Press **Shift–Command–G** in Finder and open **one** of these MediaCore folders (create missing folders if needed; the system folder asks for administrator rights):

| Scope / 安装范围 | MediaCore path |
| --- | --- |
| All users / 所有用户 | `/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` |
| Current user / 当前用户 | `~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` |

4. Copy the intact `KinoLens.plugin` bundle into that folder. Keep **only one** copy of `KinoLens.plugin` across both folders. To check installed bundles without changing anything, run:
   ```sh
   find "/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore" \
        "$HOME/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore" \
        -maxdepth 1 \( -name 'KinoLens.plugin' -o -name 'CineIris.plugin' -o -name 'ALIris.plugin' \) -print
   ```
5. Or use the helper from the extracted release folder: `./install_macos.sh` (system-wide) or `./install_macos.sh --user` (per-user).
6. Restart AE, select an adjustment layer above your footage and choose **Effect > KinoLens > KinoLens 电影光学镜头**. Recommended: apply on an **Adjustment Layer**, use **32-bpc** project color depth for HDR bokeh, streaks and halation.

### Gatekeeper and troubleshooting

- **Security warning** — Release bundles built locally use ad-hoc code signing and are checked with `codesign --verify --strict`. Gatekeeper may still quarantine downloaded bundles. Verify the SHA-256 and source first. If you trust the download and quarantine blocks it, run from the **extracted folder** before or after copying (adjust the destination path if after):
  ```sh
  xattr -dr com.apple.quarantine "KinoLens.plugin"
  ```
  Leave system security settings enabled. Do not run `sudo` with copied scripts you have not read.
- **Missing effect** — Confirm `KinoLens.plugin` is directly inside MediaCore (not nested inside another folder), quit AE and restart. Search Effects & Presets for `KinoLens`. If the per-user folder is not picked up, install into the system MediaCore folder instead.
- **Old project effect missing after uninstalling CineIris** — Restore `CineIris.plugin` from the v1 archive or Trash, restart AE, then do the manual layer migration described above. Installing KinoLens alone cannot recover a removed CineIris matchName.
- **Stale frames** — Save the project, then choose **Edit > Purge > All Memory & Disk Cache**. Changing Grain Seed (ID 84) intentionally changes the grain pattern; constant settings are cacheable.
- **Dynamic UI graying looks wrong** — New v2 value controls (69–76, 79–88) are enabled only in **Display = Beauty** and when their parent driver is positive. Switch Display from Depth/CoC/Aperture back to **Beauty**; your values and keyframes are retained.
- **Intermittent render issues** — Temporarily disable Multi-Frame Rendering in **Settings > Memory & Performance** and retry the same frame. Restore your setting afterwards and [report an issue](https://github.com/luoboruodai/cineiris/issues/new/choose) with AE version, chip, layer type (adjustment vs regular), bit depth (8/16/32), MFR state, and parameter preset.

### Uninstalling KinoLens

Quit After Effects and move `KinoLens.plugin` out of the MediaCore folder(s). This does not touch `CineIris.plugin` unless you explicitly remove that too.

---

## 中文

### 安装前决定：保留还是移除旧版 CineIris？

KinoLens v2.0.0 在 After Effects 中是**全新独立身份**，不是沿用旧匹配名的原地替换：

1. **旧工程仍依赖 CineIris。** AE 按 `matchName` 查找工程里保存的效果实例。KinoLens 的匹配名是 `KinoLens_CinemaLens`，而 v1 是 `CineIris_OpticalDoF`。即使磁盘参数 ID `1`–`67` 完全不变，旧图层也不会自动改接到 KinoLens。
2. **可以安全并排共存。** 插件包文件名（`KinoLens.plugin` 与 `CineIris.plugin`）、Bundle ID、PiPL 名称与 matchName 全部不同，可以同时放进同一个 MediaCore 目录。随包附带的 `install_macos.sh` 只安装或覆盖 `KinoLens.plugin`，**绝不会删除 `CineIris.plugin`**。
3. **需要 v2 新功能时手动迁移。** 先备份工程，为原图层（或新建调整图层）施加 **效果 > KinoLens > KinoLens 电影光学镜头**，手动复制参数值与关键帧，并重新指定外部深度层、光圈贴图层引用；对比确认画面与渲染无误后，再关闭或删除旧的 CineIris 效果，另存为新版本工程。
4. **确认旧工程都迁移后再移除 CineIris。** 只有确认这台机器不再打开任何使用 CineIris 的工程时，才退出 AE，把 `CineIris.plugin`（以及可能存在的更早期 `ALIris.plugin`）从下面**两个** MediaCore 目录中移出。若在有旧工程引用时直接删掉 CineIris，旧图层会提示效果缺失——删掉它并不会把它们转换成 KinoLens。

### 在 macOS 上安装

通用包面向 macOS 11 及以上的 Apple 芯片（`arm64`）与 Intel（`x86_64`）。目标 AE 版本为 AE 2022 及以上。v2.0.0 的宿主实测状态在[发布说明](RELEASE_NOTES_v2.0.0.md)中以 **Pending** 标注，待主控填入真实运行结果；历史 v1 实测记录见 [v1 发布说明](RELEASE_NOTES_v1.0.0.md)（不代表 v2）。未发布或测试 Windows 二进制包。

1. 完全退出 After Effects（**Cmd+Q**）及其他 Adobe 视频软件。
2. 解压 `KinoLens-v2.0.0-macOS-universal.zip`。若同目录提供了 `SHA256SUMS.txt`，在「终端」进入解压目录核对：
   ```sh
   shasum -a 256 -c SHA256SUMS.txt
   ```
3. 在访达按 **Shift–Command–G**，打开下表**其中一个** MediaCore 目录（缺少目录可自行新建；所有用户目录需要管理员权限）：

| 范围 | 路径 |
| --- | --- |
| 所有用户 | `/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` |
| 当前用户 | `~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` |

4. 将完整的 `KinoLens.plugin` 包复制进去。两个目录合计只保留**一份** `KinoLens.plugin`。可用只读命令查看当前已装的插件副本：
   ```sh
   find "/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore" \
        "$HOME/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore" \
        -maxdepth 1 \( -name 'KinoLens.plugin' -o -name 'CineIris.plugin' -o -name 'ALIris.plugin' \) -print
   ```
5. 也可以运行解压包内附带的脚本：在「终端」进入解压目录后执行 `./install_macos.sh`（安装给所有用户）或 `./install_macos.sh --user`（仅当前用户，无需 sudo）。
6. 重启 AE，选中素材上方的调整图层，选择 **效果 > KinoLens > KinoLens 电影光学镜头**。建议添加在**调整图层**上使用；光斑高光、横向光芒与胶片光晕场景建议将项目色深设为 **32-bpc**。

### 安全提示与排错

- **系统拦截** — 本地构建的插件包使用临时签名（ad-hoc）并通过 `codesign --verify --strict` 自检，但 macOS Gatekeeper 仍可能给下载文件加隔离属性。请先核实来源与 SHA-256；确认可信且确实因隔离受阻时，在**解压目录**的「终端」执行（若已复制到系统目录，把路径换成目标位置）：
  ```sh
  xattr -dr com.apple.quarantine "KinoLens.plugin"
  ```
  请保留系统安全设置开启，不要对未阅读过的脚本使用 `sudo`。
- **找不到效果** — 确认 `KinoLens.plugin` 直接位于 MediaCore 目录下（不要多套一层文件夹），完全退出并重启 AE，在「效果和预设」中搜索 `KinoLens`。若当前用户目录未生效，改装到所有用户目录再重启。
- **卸载 CineIris 后旧工程效果丢失** — 从废纸篓或 v1 压缩包恢复 `CineIris.plugin` 后重启 AE，再按上文手动逐层迁移。只装 KinoLens 无法补回被删掉的 CineIris 匹配名。
- **画面未刷新/缓存残留** — 先保存工程，再执行「编辑 > 清理 > 所有内存和磁盘缓存」。修改 `颗粒种子` (ID 84) 本来就会改变颗粒图案；参数不变时结果可缓存。
- **新参数变灰不能调** — v2 新增数值控件（69–76、79–88）只在 **显示模式 = 最终成像 Beauty** 且上级驱动值大于 0 时启用。把显示模式从深度/弥散圆/光圈预览切回 **Beauty** 即可，原来的数值和关键帧都会保留。
- **偶发渲染异常** — 在「设置 > 内存和性能」中暂时关闭多帧渲染（MFR）重试同一帧。恢复原设置后通过 [GitHub Issues](https://github.com/luoboruodai/cineiris/issues/new/choose) 反馈，并附上 AE 版本、芯片、图层类型（调整图层/普通图层）、色深（8/16/32-bpc）、MFR 开关状态与预设参数。

### 卸载 KinoLens

退出 After Effects，把 MediaCore 目录中的 `KinoLens.plugin` 移出即可。卸载 KinoLens 不会影响 `CineIris.plugin`，除非你另外手动移除它。

---

## Build from source / 从源码构建

Install Xcode Command Line Tools (`xcode-select --install`), CMake 3.21+, Python 3 and the licensed Adobe After Effects SDK. Point `AE_SDK_ROOT` at the SDK root (or Examples directory) containing `Headers/AE_Effect.h` and `Headers/AE_EffectVers.h`.

准备 Xcode 命令行工具、CMake 3.21+、Python 3 和已获授权的 Adobe After Effects SDK。将 `AE_SDK_ROOT` 指向包含 `Headers/AE_Effect.h` 与 `Headers/AE_EffectVers.h` 的 SDK 目录。

```sh
export AE_SDK_ROOT="/path/to/After Effects SDK/Examples"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DKINOLENS_BUILD_AE_PLUGIN=ON -DAE_SDK_ROOT="$AE_SDK_ROOT"
cmake --build build --parallel
ctest --test-dir build --output-on-failure
python3 scripts/verify_bundle.py --bundle build/KinoLens.plugin
```

- macOS output bundle: `build/KinoLens.plugin` containing `Contents/MacOS/KinoLens`, `Contents/Resources/KinoLens.rsrc`, `Contents/Info.plist` (`com.luoboruodai.kinolens`, version `2.0.0`). PiPL is generated as `build/kinolens.pipl` and checked byte-for-byte against the Rez `.rsrc` via `scripts/make_pipl.py --verify-rsrc`.
- Package a verified macOS bundle into a reproducible zip (runs `verify_bundle.py`, strict codesign checks and local-path privacy guard on both staged files and final zip entries):
  ```sh
  python3 scripts/package_release.py
  # Produces dist/KinoLens-v2.0.0-macOS-universal.zip and dist/SHA256SUMS.txt
  ```
- Plugin option is `-DKINOLENS_BUILD_AE_PLUGIN=ON|OFF|AUTO` (default `AUTO` skips the plug-in cleanly when the SDK is absent). Legacy `-DCINEIRIS_BUILD_AE_PLUGIN=...` remains a working alias.
- Windows source support includes `src/ae/ali_iris.rc` (`FILEVERSION` / `PRODUCTVERSION` 2.0.0 and `16000 PiPL "kinolens.pipl"`), producing target `KinoLens` with `.aex` suffix. Windows binaries have not been shipped or verified here.

Core-only build (no SDK needed) / 无 SDK 构建核心与测试：

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DKINOLENS_BUILD_AE_PLUGIN=OFF -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/kinolens_cli_render --out-dir build/renders
python3 scripts/check_render_stats.py build/renders
```
