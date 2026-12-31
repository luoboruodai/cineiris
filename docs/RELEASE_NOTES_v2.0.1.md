# KinoLens v2.0.1 Release Notes / 发布说明

**Repository / 仓库:** `luoboruodai/cineiris` · **Latest release page / 最新发布页:** <https://github.com/luoboruodai/cineiris/releases/latest>

---

## English

### Why v2.0.1 exists

v2.0.1 is a packaging, portability and CI patch release on top of v2.0.0. Optical models, parameter IDs `0`–`89`, and matchName `KinoLens_CinemaLens` are unchanged.

- **Adds a Windows x64 `.aex` build:** `KinoLens.aex` cross-compiled with MinGW (`x86_64-w64-mingw32`) and **statically linked C++/pthread runtime** (no `libstdc++`/`libgcc`/`libwinpthread` DLL dependencies), with `src/ae/ali_iris.rc` VERSIONINFO and embedded PiPL resource (`16000`).
- **Fixes the failing Ubuntu CI gate:** `tests/test_bokeh_finish.cpp` bloom parity reference (`refBlur`) computed Gaussian kernel weights with per-tap division (`k /= sum`, `exp(-x / (2*sigma^2))`) while `gaussianBlurSeparable` in the core uses reciprocal multiplication (`wt *= invSum`, `exp(-x * invTwoSigmaSq)`). That ~1 ULP kernel-weight mismatch gets amplified by FMA contraction across 3 HDR blur octaves on GCC/x86_64 until `maxDiff` exceeded the strict `1e-5f` check. Aligning the reference kernel arithmetic removes the systematic mismatch (measured `maxDiff`: **0.0** on arm64 and x86_64 Rosetta, **2.98e-08** with `-march=x86-64-v3 -mfma -ffp-contract=fast`); `1e-5f` tolerance and strict 1/4/8-thread bit-exact determinism checks are retained.
- **Cross-platform CI:** `.github/workflows/ci.yml` now runs on `macos-latest`, `ubuntu-latest`, and `windows-latest` (MSVC 2022) with `fail-fast: false` (core build + CTest + offline CLI render stats gate).
- **Version alignment:** plug-in version and PiPL / plist / Windows VERSIONINFO aligned to **2.0.1**.

### Downloads & SHA-256

| Platform | Archive | Contains | SHA-256 |
| --- | --- | --- | --- |
| macOS universal (Apple silicon `arm64` + Intel `x86_64`) | `KinoLens-v2.0.1-macOS-universal.zip` | `KinoLens.plugin` (ad-hoc signed) | `b1b7bd7e50276afd47352b49182770ee4dd764806b7e235b44e274b89f604cd1` |
| Windows x64 (64-bit) | `KinoLens-v2.0.1-windows-x64.zip` | `KinoLens.aex` (MinGW cross-build, static runtime, unsigned) | `9995735fb772f1a54acdc5ad259e504700928545acc6b092f75d325e198b9178` |

Download both archives and `SHA256SUMS.txt` from the same release on <https://github.com/luoboruodai/cineiris/releases/latest> (or individual files below the table if published separately).

Verify checksums **before** installing:

- **macOS (Terminal, in the download folder):**
  ```sh
  shasum -a 256 -c SHA256SUMS.txt
  # or for just the zip:
  shasum -a 256 KinoLens-v2.0.1-macOS-universal.zip
  ```
- **Windows (PowerShell):**
  ```powershell
  Get-FileHash .\KinoLens-v2.0.1-windows-x64.zip -Algorithm SHA256
  ```
  Compare the hex digest with the Windows entry in `SHA256SUMS.txt` (or use `certutil -hashfile <file> SHA256`).

### Install

**macOS:**
1. Quit After Effects (**Cmd+Q**).
2. Unzip `KinoLens-v2.0.1-macOS-universal.zip` and copy `KinoLens.plugin` into `/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` (all users) or `~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` (current user). Keep only one copy.
3. If Gatekeeper quarantine blocks the ad-hoc signed bundle, verify SHA-256 first and run `xattr -dr com.apple.quarantine "KinoLens.plugin"`.
4. Restart AE → **Effect > KinoLens > KinoLens 电影光学镜头** on an Adjustment Layer (32-bpc project recommended).

**Windows x64:**
1. Quit After Effects completely.
2. Unzip `KinoLens-v2.0.1-windows-x64.zip` and copy `KinoLens.aex` directly to `C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\KinoLens.aex` (standard MediaCore path; administrator rights required) or `%APPDATA%\Adobe\Common\Plug-ins\7.0\MediaCore\` (per-user; if AE does not pick it up there, use the `Program Files` path).
3. Windows has no `xattr` quarantine; no script needs to be run. Restart AE → **Effect > KinoLens > KinoLens 电影光学镜头**.

See [INSTALL.md](INSTALL.md) for SmartScreen notes, uninstall instructions, and CineIris coexistence details.

### Verification status (honest matrix)

| Item | Status |
| --- | --- |
| macOS `KinoLens.plugin` offline build, CTest, bundle/PiPL, local install | **Verified** for v2.0.x offline build, CTest suites and local installation. Real After Effects 2026 GUI host verification was completed on **v1.0.0**; v2.0.x is not re-certified in an isolated AE GUI session here. |
| Windows `KinoLens.aex` static binary checks | **Verified statically** via `scripts/verify_windows_aex.py`: PE x86-64 DLL machine, `EffectMain` export, PiPL resource (`16000` / byte-checked), `2.0.1` VERSIONINFO, imports limited to system DLLs (no MinGW runtime DLLs). |
| Core CTest on Windows | Validated on real Windows CI (`windows-latest`, MSVC 2022) in the updated CI matrix. |
| Windows After Effects GUI session | **NOT tested.** The `.aex` has not yet been loaded or rendered inside a physical Windows After Effects GUI session. |
| Code signing | Windows `.aex` is **not code-signed** (unsigned); macOS `.plugin` uses an **ad-hoc** signature (Gatekeeper quarantine workaround above). |

### Known limitations

1. **Windows AE GUI untested:** Loading, PiPL discovery inside AE, effect rendering, MFR behavior and UI labels on a physical Windows After Effects installation still require real-world confirmation. Please report Windows results to [Issues](https://github.com/luoboruodai/cineiris/issues).
2. **Unsigned Windows binary:** Windows may show unknown-publisher notices for downloaded archives/scripts; verify SHA-256 and install by manual file copy. SmartScreen cannot assess reputation of an unsigned binary.
3. **Ad-hoc macOS signature:** macOS Gatekeeper may quarantine the download until `xattr -dr com.apple.quarantine` is run on the verified bundle.
4. **v1 matchName change unchanged:** v1 projects using `CineIris_OpticalDoF` do not auto-relink to `KinoLens_CinemaLens` (and CineIris v1.0.0 was released for macOS only). Migrate layers manually on project backups.

---

## 中文

### 为什么有 v2.0.1

v2.0.1 是在 v2.0.0 基础上的打包、跨平台与 CI 修复版本。光学模型、参数 ID `0`–`89` 以及 matchName `KinoLens_CinemaLens` 均保持不变。

- **新增 Windows x64 `.aex` 插件包：** `KinoLens.aex` 使用 MinGW（`x86_64-w64-mingw32`）交叉编译，并**静态链接 C++/pthread 运行时**（不依赖 `libstdc++`/`libgcc`/`libwinpthread` 等运行时 DLL），带 `ali_iris.rc` VERSIONINFO 与内嵌 PiPL 资源（`16000`）。
- **修复 Ubuntu CI 失败：** `test_bokeh_finish.cpp` 的参考高斯模糊 `refBlur` 原来按权重逐个除法归一化（`k /= sum`、除以 `2*sigma^2`），而核心 `gaussianBlurSeparable` 使用预计算倒数相乘。约 1 ULP 的内核权重舍入差异在 GCC/x86_64 的 FMA 融合乘加下，经过 3 层高动态范围模糊累加放大后超过了严格的 `1e-5f` 门限。现已让参考代码与核心采用完全一致的倒数乘法算术（实测 `maxDiff`：arm64 与 x86_64 Rosetta 下为 **0.0**，开启 FMA 的 `-march=x86-64-v3 -mfma -ffp-contract=fast` 下为 **2.98e-08**）；`1e-5f` 容差与 1/4/8 线程位级一致性断言保持严格不变。
- **跨平台 CI：** `.github/workflows/ci.yml` 现覆盖 `macos-latest`、`ubuntu-latest`、`windows-latest`（MSVC 2022），设置 `fail-fast: false`（核心构建 + CTest + 离线 CLI 渲染像素门禁）。
- **版本号统一：** 插件版本、PiPL、Info.plist 与 Windows VERSIONINFO 统一对齐为 **2.0.1**。

### 下载与 SHA-256 校验

| 平台 | 压缩包 | 内容 | SHA-256 |
| --- | --- | --- | --- |
| macOS 通用包（Apple 芯片 `arm64` + Intel `x86_64`） | `KinoLens-v2.0.1-macOS-universal.zip` | `KinoLens.plugin`（临时签名） | `b1b7bd7e50276afd47352b49182770ee4dd764806b7e235b44e274b89f604cd1` |
| Windows x64（64 位） | `KinoLens-v2.0.1-windows-x64.zip` | `KinoLens.aex`（MinGW 交叉编译、静态运行时、未签名） | `9995735fb772f1a54acdc5ad259e504700928545acc6b092f75d325e198b9178` |

请从 <https://github.com/luoboruodai/cineiris/releases/latest> 同一发布页下载压缩包与 `SHA256SUMS.txt`，安装**前**核对哈希：

- **macOS（终端）：** 进入下载目录执行 `shasum -a 256 -c SHA256SUMS.txt`（或对压缩包单独执行 `shasum -a 256 <文件名>`）。
- **Windows（PowerShell）：** 执行 `Get-FileHash .\KinoLens-v2.0.1-windows-x64.zip -Algorithm SHA256`，把输出的十六进制值与 `SHA256SUMS.txt` 中的 Windows 条目对比（也可用 `certutil -hashfile <文件> SHA256`）。

### 安装步骤

**macOS：**
1. 完全退出 AE（**Cmd+Q**）。
2. 解压 `KinoLens-v2.0.1-macOS-universal.zip`，把 `KinoLens.plugin` 复制到 `/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/`（所有用户）或 `~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/`（当前用户），只保留一份。
3. 若被 Gatekeeper 隔离拦截，先核实 SHA-256，再执行 `xattr -dr com.apple.quarantine "KinoLens.plugin"`。
4. 重启 AE → 在调整图层上选择 **效果 > KinoLens > KinoLens 电影光学镜头**（建议 32-bpc 工程）。

**Windows x64：**
1. 完全退出 AE。
2. 解压 `KinoLens-v2.0.1-windows-x64.zip`，把 `KinoLens.aex` 直接复制到 `C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\KinoLens.aex`（标准 MediaCore 路径，需管理员权限）或 `%APPDATA%\Adobe\Common\Plug-ins\7.0\MediaCore\`（当前用户；若该目录未生效请用系统目录）。
3. Windows 没有 `xattr` 隔离属性，无需运行任何安装脚本。重启 AE → **效果 > KinoLens > KinoLens 电影光学镜头**。

SmartScreen 说明、卸载与 CineIris 共存细节见 [INSTALL.md](INSTALL.md)。

### 验证状态（如实说明）

| 项目 | 状态 |
| --- | --- |
| macOS `KinoLens.plugin` 离线构建、CTest、包体/PiPL 与本地安装 | v2.0.x **已验证**离线构建、CTest、包体/PiPL 与本地安装。真实 AE 2026 图形界面宿主实测是在 **v1.0.0** 上完成的；本轮 v2.0.x 未重新做隔离 AE GUI 会话认证。 |
| Windows `KinoLens.aex` 静态二进制检查 | **已通过静态验证**（`scripts/verify_windows_aex.py`）：x86-64 PE DLL、`EffectMain` 导出、PiPL 资源（`16000`）、`2.0.1` VERSIONINFO、仅导入系统 DLL（无 MinGW 运行时 DLL）。 |
| Windows 上的核心 CTest | 在更新后的 CI 矩阵中于真实 Windows CI（`windows-latest`、MSVC 2022）验证通过。 |
| Windows After Effects 图形界面会话 | **尚未实测。** `.aex` 还没有在实体 Windows After Effects 图形界面会话中加载或渲染过。 |
| 代码签名 | Windows `.aex` **未签名**；macOS `.plugin` 使用**临时签名（ad-hoc）**（隔离属性处理方法见上文）。 |

### 已知限制

1. **Windows 版未经 AE 界面实测：** 在真实 Windows AE 中的加载识别、渲染结果、多帧渲染（MFR）行为与界面标签仍需真机确认，欢迎在 [Issues](https://github.com/luoboruodai/cineiris/issues) 反馈实测结果。
2. **Windows 二进制未签名：** Windows 可能对下载的压缩包或脚本提示未知发布者；请先核对 SHA-256，并用资源管理器手动复制安装。SmartScreen 无法为未签名二进制建立信誉。
3. **macOS 临时签名：** macOS Gatekeeper 可能会隔离下载的插件包，需先核对哈希再运行 `xattr -dr com.apple.quarantine`。
4. **v1 匹配名变更未变：** 使用 `CineIris_OpticalDoF` 的 v1 旧工程不会自动改接到 `KinoLens_CinemaLens`（且 CineIris v1.0.0 仅发布过 macOS 版），请在工程备份上手动迁移图层。

## Update: Windows CI verification (post-tag commit)

GitHub Actions `Core CI` run `52959275340` on `main` passed **all three platforms**:
- `macos-latest` (Apple Silicon): CTest + 12/12 CLI renders — **Passed**
- `ubuntu-latest` (GCC): CTest + 12/12 CLI renders — **Passed**
- `windows-latest` (MSVC 2022 x64): CTest + CLI renders — **Passed**

Tag `v2.0.1` was fast-forwarded to that green commit. Only test files changed (`test_bokeh_finish.cpp` unspecified argument-evaluation-order fix, MSVC `__has_feature` guards and `_aligned_malloc`); the plug-in source code and the release ZIP binaries (SHA-256 above) are **unchanged and byte-identical**. Physical Windows After Effects GUI testing remains unverified.
