# KinoLens Installation & Migration Guide (安装与迁移指南)

| Identity item | KinoLens v2.0.1 | Legacy v1.0.0 |
| --- | --- | --- |
| Plug-in file | macOS `KinoLens.plugin` / Windows `KinoLens.aex` | `CineIris.plugin` (macOS only release) |
| Bundle ID | `com.luoboruodai.kinolens` (macOS) | `com.luoboruodai.cineiris` |
| AE matchName | `KinoLens_CinemaLens` | `CineIris_OpticalDoF` |
| Category / menu | `KinoLens` → `KinoLens 电影光学镜头` | `CineIris` → `CineIris 电影光学景深` |
| Release archives (expected) | `KinoLens-v2.0.1-macOS-universal.zip` · `KinoLens-v2.0.1-windows-x64.zip` | `CineIris-v1.0.0-macOS-universal.zip` |

Release downloads and `SHA256SUMS.txt`: <https://github.com/luoboruodai/cineiris/releases/latest>

---

## English

### Before installing: keep or remove CineIris?

KinoLens v2.x is a **separate After Effects identity**, not an in-place matchName replacement:

1. **Old projects need CineIris.** After Effects looks up saved effect instances by `matchName`. KinoLens's matchName (`KinoLens_CinemaLens`) differs from CineIris's (`CineIris_OpticalDoF`), so v1 layers on the timeline stay bound to CineIris. Unchanged disk IDs `1`–`67` do **not** relink them.
2. **Safe side-by-side installation.** Because file name, Bundle ID, PiPL name and matchName all differ, `CineIris.plugin` and `KinoLens.plugin` can coexist in the same macOS MediaCore folder. (The published v1.0.0 CineIris release is macOS-only; on Windows there is no legacy CineIris binary in this release series.)
3. **Manual migration when you want v2 features.** Open a backup of the project, apply **Effect > KinoLens > KinoLens 电影光学镜头** to the desired layer (or a new adjustment layer), manually copy parameter values and keyframes (and reconnect any external Depth Layer / Aperture Map layer pickers), verify the look and render, then disable or delete the old CineIris effect. Save as a new project version.
4. **Only remove CineIris after checking old projects.** Once you are certain no project opened on this machine still uses CineIris, quit AE and move `CineIris.plugin` (and legacy `ALIris.plugin`, if present) out of **both** MediaCore folders. Removing CineIris while old projects still reference it makes those layers lose their effect (AE shows a missing-effect warning); it does not convert them to KinoLens.

### Install on macOS

The universal bundle targets macOS 11+ on Apple silicon (`arm64`) and Intel (`x86_64`). The AE target range is AE 2022+. Real AE 2026 host GUI verification was run on v1.0.0; for v2.0.x offline builds, CTest suites, bundle/PiPL checks and local installation have been verified (see [v2.0.1 release notes](RELEASE_NOTES_v2.0.1.md)).

1. Quit After Effects completely (**Cmd+Q**) and other Adobe video apps.
2. Download and unzip `KinoLens-v2.0.1-macOS-universal.zip`. Verify `SHA256SUMS.txt` in Terminal from the download folder (or the extracted folder, matching how it was published):
   ```sh
   shasum -a 256 -c SHA256SUMS.txt
   ```
3. Press **Shift–Command–G** in Finder and open **one** of these MediaCore folders (create missing folders if needed; the system folder asks for administrator rights):

| Scope / 安装范围 | MediaCore path |
| --- | --- |
| All users / 所有用户 | `/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` |
| Current user / 当前用户 | `~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` |

4. Copy the intact `KinoLens.plugin` bundle into that folder. Keep **only one** copy of `KinoLens.plugin` across both folders.
5. Or run `./install_macos.sh` from the extracted release folder (if included in your package; system-wide) or `./install_macos.sh --user` (per-user). Manual copy works with or without the script.
6. Restart AE, select an adjustment layer above your footage and choose **Effect > KinoLens > KinoLens 电影光学镜头**. Recommended: apply on an **Adjustment Layer**, use **32-bpc** project color depth for HDR bokeh, streaks and halation.

### Gatekeeper and macOS troubleshooting

- **Security warning** — Release bundles built locally use ad-hoc code signing and are checked with `codesign --verify --strict`. Gatekeeper may still quarantine downloaded bundles. Verify the SHA-256 and source first. If you trust the download and quarantine blocks it, run from the **extracted folder** before or after copying (adjust the destination path if after):
  ```sh
  xattr -dr com.apple.quarantine "KinoLens.plugin"
  ```
  Leave system security settings enabled. Do not run `sudo` with copied scripts you have not read.
- **Missing effect** — Confirm `KinoLens.plugin` is directly inside MediaCore (not nested inside another folder), quit AE and restart. Search Effects & Presets for `KinoLens`. If the per-user folder is not picked up, install into the system MediaCore folder instead.

### Install on Windows

The Windows package `KinoLens-v2.0.1-windows-x64.zip` contains `KinoLens.aex` (Windows x64, 64-bit) built with MinGW and statically linked C++/pthread runtimes, so it does **not** require installing MinGW or redistributable DLL packages.

**Verification status (read first):** `KinoLens.aex` is statically verified (`EffectMain` export, embedded PiPL resource, `2.0.1` VERSIONINFO, system-only DLL imports), and the KinoLens core CTest suites run on real Windows CI (`windows-latest`, MSVC 2022). It is **NOT yet tested inside a physical Windows After Effects GUI session**.

1. Quit After Effects completely (and Premiere Pro / Media Encoder).
2. Unzip `KinoLens-v2.0.1-windows-x64.zip`. Check SHA-256 against `SHA256SUMS.txt` in PowerShell from the download folder:
   ```powershell
   Get-FileHash .\KinoLens-v2.0.1-windows-x64.zip -Algorithm SHA256
   # or for the extracted file:
   certutil -hashfile .\KinoLens.aex SHA256
   ```
3. Copy `KinoLens.aex` into **one** of these MediaCore folders (create the folder if it does not exist):

| Scope | MediaCore path |
| --- | --- |
| All users — **standard, recommended** | `C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\KinoLens.aex` |
| Current user | `%APPDATA%\Adobe\Common\Plug-ins\7.0\MediaCore\` (i.e. `C:\Users\<you>\AppData\Roaming\Adobe\Common\Plug-ins\7.0\MediaCore\`) |

   - The `C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\` folder is the standard shared MediaCore location used by After Effects (copying there prompts for administrator elevation). Quick access: press **Win+R** and enter `%ProgramFiles%\Adobe\Common\Plug-ins\7.0\MediaCore\`.
   - Per-user `%APPDATA%\Adobe\Common\Plug-ins\7.0\MediaCore\` works on AE builds that scan user-level MediaCore; if the effect does not appear there, use the system `Program Files` folder instead. Keep **only one** copy of `KinoLens.aex` installed.
   - Make sure `KinoLens.aex` sits **directly** in `MediaCore\` — do not leave it inside an extra nested `KinoLens-v2.0.1-windows-x64\` folder, and confirm Windows is not hiding the real extension (it must not become `KinoLens.aex.aex`).
4. Restart After Effects and choose **Effect > KinoLens > KinoLens 电影光学镜头** (中文界面：**效果 > KinoLens > KinoLens 电影光学镜头**). Recommended: apply to an **Adjustment Layer** with a **32-bpc** project.

### Windows security notes: no quarantine xattr, SmartScreen, unsigned `.aex`

- **Quarantine (`xattr`) does not apply on Windows.** `com.apple.quarantine` and `xattr -dr` are macOS-only; never run them on Windows. Windows's equivalent is the Mark of the Web (`Zone.Identifier` alternate data stream), which applies to downloaded files and does not block AE from loading a local `.aex` placed in MediaCore.
- **SmartScreen and unsigned downloads** — `KinoLens.aex` is **not code-signed** (no Authenticode certificate), so file Properties show no verified publisher, and Windows cannot build reputation for it. `KinoLens.aex` is a DLL plug-in loaded by After Effects, not a program you run by double-clicking. SmartScreen warnings are most likely to appear if you download or run unsigned `.exe`/`.bat` helper scripts; for installation, **manual copy of `KinoLens.aex` in File Explorer** avoids running any installer executable at all. If you download scripts (e.g. PowerShell `.ps1` from a release or repository), verify their source and SHA-256, read them before running, and do not disable SmartScreen or Defender globally.
- **PowerShell execution policy** — if a script you chose to run is blocked by execution policy, do not permanently relax system policy just for a plug-in; use manual File Explorer copy instead.

### Windows troubleshooting and CineIris coexistence

- **Effect not in menu / Effects & Presets** — Confirm the exact path `C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\KinoLens.aex` exists (not nested in a subfolder, extension exactly `.aex`). Fully quit and restart AE. If installed in the per-user `%APPDATA%` path, try the system `Program Files` path instead. Search Effects & Presets for `KinoLens`.
- **Old project says an effect is missing** — This release's Windows package only installs `KinoLens.aex` (`matchName = KinoLens_CinemaLens`). It never removes or replaces `CineIris`. If a project references `CineIris_OpticalDoF` and CineIris was never installed on that Windows machine (v1.0.0 was released for macOS), those layers cannot auto-relink to KinoLens — apply KinoLens manually on a backup project and copy parameters/keyframes.
- **Stale frames / cache** — Save, then **Edit > Purge > All Memory & Disk Cache**.
- **Controls grayed out** — v2 value controls (IDs 69–76, 79–88) require **Display = Beauty** and their parent driver > 0. Switch Display back to **Beauty**.
- **Uninstalling on Windows** — Quit After Effects, then delete `KinoLens.aex` from the MediaCore folder(s) above (administrator rights needed for `C:\Program Files\...`). Nothing else is written by manual installation. This never removes CineIris or other plug-ins.

### Uninstalling KinoLens on macOS

Quit After Effects and move `KinoLens.plugin` out of the MediaCore folder(s). This does not touch `CineIris.plugin` unless you explicitly remove that too.

---

## 中文

### 安装前决定：保留还是移除旧版 CineIris？

KinoLens v2.x 在 After Effects 中是**全新独立身份**，不是沿用旧匹配名的原地替换：

1. **旧工程仍依赖 CineIris。** AE 按 `matchName` 查找工程里保存的效果实例。KinoLens 的匹配名是 `KinoLens_CinemaLens`，而 v1 是 `CineIris_OpticalDoF`。即使磁盘参数 ID `1`–`67` 完全不变，旧图层也不会自动改接到 KinoLens。
2. **可以安全并排共存。** 文件名（`KinoLens.plugin` 与 `CineIris.plugin`）、Bundle ID、PiPL 名称与 matchName 全部不同，可以同时放进同一个 macOS MediaCore 目录。（已发布的 CineIris v1.0.0 仅有 macOS 版本；Windows 版本次发布不包含旧版 CineIris 二进制。）
3. **需要 v2 新功能时手动迁移。** 先备份工程，为原图层（或新建调整图层）施加 **效果 > KinoLens > KinoLens 电影光学镜头**，手动复制参数值与关键帧，并重新指定外部深度层、光圈贴图层引用；对比确认画面与渲染无误后，再关闭或删除旧的 CineIris 效果，另存为新版本工程。
4. **确认旧工程都迁移后再移除 CineIris。** 只有确认这台机器不再打开任何使用 CineIris 的工程时，才退出 AE，把 `CineIris.plugin`（以及可能存在的更早期 `ALIris.plugin`）从 MediaCore 目录移出。若在有旧工程引用时直接删掉 CineIris，旧图层会提示效果缺失——删掉它并不会把它们转换成 KinoLens。

### 在 macOS 上安装

通用包面向 macOS 11 及以上的 Apple 芯片（`arm64`）与 Intel（`x86_64`）。目标 AE 版本为 AE 2022 及以上。真实 AE 2026 图形界面宿主实测在 v1.0.0 上完成；v2.0.x 已完成离线构建、CTest、包体/PiPL 校验与本地安装验证（见 [v2.0.1 发布说明](RELEASE_NOTES_v2.0.1.md)）。

1. 完全退出 After Effects（**Cmd+Q**）及其他 Adobe 视频软件。
2. 解压 `KinoLens-v2.0.1-macOS-universal.zip`。在「终端」进入下载目录（或解压目录，视发布包内 `SHA256SUMS.txt` 记录路径而定）核对：
   ```sh
   shasum -a 256 -c SHA256SUMS.txt
   ```
3. 在访达按 **Shift–Command–G**，打开下表**其中一个** MediaCore 目录（缺少目录可自行新建；所有用户目录需要管理员权限）：

| 范围 | 路径 |
| --- | --- |
| 所有用户 | `/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` |
| 当前用户 | `~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` |

4. 将完整的 `KinoLens.plugin` 包复制进去。两个目录合计只保留**一份** `KinoLens.plugin`。
5. 如果压缩包内附带 `./install_macos.sh`，也可以在解压目录的「终端」运行它（不带参数为所有用户安装，加 `--user` 仅当前用户）。手动复制不依赖任何脚本。
6. 重启 AE，选中素材上方的调整图层，选择 **效果 > KinoLens > KinoLens 电影光学镜头**。建议添加在**调整图层**上使用；光斑高光、横向光芒与胶片光晕场景建议将项目色深设为 **32-bpc**。

### 安全提示与 macOS 排错

- **系统拦截** — 本地构建的插件包使用临时签名（ad-hoc）并通过 `codesign --verify --strict` 自检，但 macOS Gatekeeper 仍可能给下载文件加隔离属性。请先核实来源与 SHA-256；确认可信且确实因隔离受阻时，在**解压目录**的「终端」执行（若已复制到系统目录，把路径换成目标位置）：
  ```sh
  xattr -dr com.apple.quarantine "KinoLens.plugin"
  ```
  请保留系统安全设置开启，不要对未阅读过的脚本使用 `sudo`。
- **找不到效果** — 确认 `KinoLens.plugin` 直接位于 MediaCore 目录下（不要多套一层文件夹），完全退出并重启 AE，在「效果和预设」中搜索 `KinoLens`。若当前用户目录未生效，改装到所有用户目录再重启。

### 在 Windows 上安装

Windows 发行包 `KinoLens-v2.0.1-windows-x64.zip` 内含 `KinoLens.aex`（Windows x64 64 位），由 MinGW 交叉编译并静态链接 C++/pthread 运行时，**无需**在电脑上额外安装 MinGW 或运行时 DLL 包。

**验证状态（请先阅读）：** `KinoLens.aex` 已通过静态核验（`EffectMain` 导出、内嵌 PiPL 资源、`2.0.1` VERSIONINFO、仅导入系统 DLL），KinoLens 核心 CTest 测试也在真实 Windows CI（`windows-latest`、MSVC 2022）上运行通过。**但尚未在实体 Windows After Effects 图形界面会话中进行实测。**

1. 完全退出 After Effects（以及 Premiere Pro / Media Encoder）。
2. 解压 `KinoLens-v2.0.1-windows-x64.zip`，在 PowerShell 中对照 `SHA256SUMS.txt` 核对 SHA-256：
   ```powershell
   Get-FileHash .\KinoLens-v2.0.1-windows-x64.zip -Algorithm SHA256
   # 或对解压出的插件文件：
   certutil -hashfile .\KinoLens.aex SHA256
   ```
3. 把 `KinoLens.aex` 复制到下表**其中一个** MediaCore 目录（目录不存在可手动新建）：

| 范围 | 路径 |
| --- | --- |
| 所有用户 — **标准推荐路径** | `C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\KinoLens.aex` |
| 当前用户 | `%APPDATA%\Adobe\Common\Plug-ins\7.0\MediaCore\`（即 `C:\Users\<你的用户名>\AppData\Roaming\Adobe\Common\Plug-ins\7.0\MediaCore\`） |

   - `C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\` 是 AE 使用的标准公共 MediaCore 目录（复制时资源管理器会请求管理员权限）。快速打开方式：按 **Win+R** 输入 `%ProgramFiles%\Adobe\Common\Plug-ins\7.0\MediaCore\`。
   - 当前用户目录 `%APPDATA%\Adobe\Common\Plug-ins\7.0\MediaCore\` 在扫描用户级 MediaCore 的 AE 版本上可用；若放进去后找不到效果，请改用 `Program Files` 下的系统目录。两台目录合计只保留**一份** `KinoLens.aex`。
   - 确保 `KinoLens.aex` **直接**位于 `MediaCore\` 下，不要多套一层 `KinoLens-v2.0.1-windows-x64\` 子文件夹；并确认文件没有被重命名成 `KinoLens.aex.aex`（资源管理器默认隐藏扩展名）。

4. 重启 AE，选择 **效果 > KinoLens > KinoLens 电影光学镜头**。建议加在**调整图层**上，项目色深设为 **32-bpc**。

### Windows 安全说明：无 xattr 隔离、SmartScreen 与未签名提示

- **Windows 不适用 macOS 隔离属性。** `com.apple.quarantine` 和 `xattr -dr` 只存在于 macOS，Windows 上**不需要也不能**运行它们。Windows 对应概念是网络下载标记（Mark of the Web，`Zone.Identifier`），它不会阻止 AE 从本地 MediaCore 目录加载 `.aex`。
- **SmartScreen 与未签名文件说明** — `KinoLens.aex` **未做代码签名**（没有 Authenticode 证书），文件属性中不会显示经过验证的发布者。`.aex` 是由 AE 加载的动态库插件，**不需要也不应该双击运行**。SmartScreen 警告主要出现在下载或运行未签名的 `.exe` / `.bat` 安装脚本时；建议直接用**资源管理器手动复制 `KinoLens.aex`** 到上述目录，完全不必运行任何安装程序。若下载来源中的辅助脚本（如 `.ps1`），请先核对来源与 SHA-256、阅读脚本内容再执行，不要全局关闭 SmartScreen 或 Defender。
- **PowerShell 执行策略** — 如果运行某个脚本被 PowerShell 执行策略拦截，不建议为此永久放宽系统策略，直接手动复制文件安装即可。

### Windows 排错与 CineIris 共存说明

- **菜单或「效果和预设」里找不到 KinoLens** — 确认 `C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\KinoLens.aex` 路径准确、没有多套子文件夹、扩展名确为 `.aex`，并完全退出重启 AE。若放在 `%APPDATA%` 用户目录无效，改装到 `Program Files` 系统目录。在「效果和预设」中搜索 `KinoLens`。
- **旧工程提示效果缺失 / 与 CineIris 的关系** — 本包只安装 `KinoLens.aex`（`matchName = KinoLens_CinemaLens`），绝不会删除或覆盖任何 CineIris 插件。由于 v1.0.0 官方只发布过 macOS 版，Windows 电脑若原本就没有 CineIris，引用 `CineIris_OpticalDoF` 的旧工程图层不会自动变成 KinoLens；请在备份工程上手动施加 KinoLens 并迁移参数与关键帧。
- **画面未刷新/缓存残留** — 先保存工程，再执行「编辑 > 清理 > 所有内存和磁盘缓存」。
- **新参数变灰不能调** — v2 新增数值控件（69–76、79–88）只在 **显示模式 = 最终成像 Beauty** 且上级驱动值大于 0 时启用。把显示模式切回 **Beauty** 即可，数值和关键帧都会保留。
- **在 Windows 上卸载** — 退出 AE，删除上述 MediaCore 目录中的 `KinoLens.aex`（从 `C:\Program Files\...` 删除需管理员权限）。手动安装不会在其他位置写入文件，也不会影响 CineIris 或其他插件。

### 在 macOS 上卸载 KinoLens

退出 After Effects，把 MediaCore 目录中的 `KinoLens.plugin` 移出即可。卸载 KinoLens 不会影响 `CineIris.plugin`，除非你另外手动移除它。

---

## Build from source / 从源码构建

Install CMake 3.21+, a C++17 compiler (Xcode Command Line Tools on macOS, Visual Studio 2022 on Windows, or MinGW `x86_64-w64-mingw32-g++`), Python 3 and the licensed Adobe After Effects SDK for full plug-in builds. Point `AE_SDK_ROOT` at the SDK root (or Examples directory) containing `Headers/AE_Effect.h` and `Headers/AE_EffectVers.h`.

准备 CMake 3.21+、支持 C++17 的编译器（macOS 用 Xcode 命令行工具，Windows 用 Visual Studio 2022 或 MinGW `x86_64-w64-mingw32-g++`）、Python 3 和已获授权的 Adobe After Effects SDK（构建完整插件时需要）。将 `AE_SDK_ROOT` 指向包含 `Headers/AE_Effect.h` 与 `Headers/AE_EffectVers.h` 的 SDK 目录。

Core-only build (no SDK needed) / 无 SDK 构建核心与测试：

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DKINOLENS_BUILD_AE_PLUGIN=OFF -DBUILD_TESTING=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
./build/kinolens_cli_render --out-dir build/renders
python3 scripts/check_render_stats.py build/renders
```

On Windows multi-config Visual Studio generator builds, executables land in `./build/Release/kinolens_cli_render.exe` (with `ctest -C Release` as above). CI runs this core flow on `macos-latest`, `ubuntu-latest` and `windows-latest`.

Full plug-in builds / 完整插件构建：

- **macOS** (`KinoLens.plugin` containing `Contents/MacOS/KinoLens`, `Contents/Resources/KinoLens.rsrc`, `Contents/Info.plist`, bundle ID `com.luoboruodai.kinolens`, version `2.0.1`):
  ```sh
  export AE_SDK_ROOT="/path/to/After Effects SDK/Examples"
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    -DKINOLENS_BUILD_AE_PLUGIN=ON -DAE_SDK_ROOT="$AE_SDK_ROOT"
  cmake --build build --parallel
  ctest --test-dir build --output-on-failure
  python3 scripts/verify_bundle.py --bundle build/KinoLens.plugin
  python3 scripts/package_release.py
  # Produces dist/KinoLens-v2.0.1-macOS-universal.zip and dist/SHA256SUMS.txt
  ```
- **Windows `KinoLens.aex` via MinGW cross-compilation** (used for the shipped Windows binary; statically links libgcc/libstdc++/winpthread and embeds the PiPL resource from `src/ae/ali_iris.rc`):
  ```sh
  export AE_SDK_ROOT="/path/to/After Effects SDK"
  ./scripts/build_windows_mingw.sh
  # Output: build-win/module/KinoLens.aex
  # Automatically runs scripts/verify_windows_aex.py (exports, PiPL resource,
  # VERSIONINFO 2.0.1, and system-only DLL imports).
  ```
- **Windows `KinoLens.aex` via native MSVC 2022 + Visual Studio** (with `AE_SDK_ROOT` set and licensed SDK present):
  ```bat
  cmake -S . -B build -DKINOLENS_BUILD_AE_PLUGIN=ON -DAE_SDK_ROOT="C:\path\to\AE_SDK"
  cmake --build build --config Release --target KinoLens
  ```
- Plugin option is `-DKINOLENS_BUILD_AE_PLUGIN=ON|OFF|AUTO` (default `AUTO` skips the plug-in cleanly when the SDK is absent). Legacy `-DCINEIRIS_BUILD_AE_PLUGIN=...` remains a working alias.
