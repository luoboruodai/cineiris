# CineIris 电影光学景深 · v1.0.0

[English](#english) · [中文](#中文) · [Download / 下载](https://github.com/luoboruodai/cineiris/releases/tag/v1.0.0)

| Bundle | Bundle ID | AE matchName |
| --- | --- | --- |
| `CineIris.plugin` | `com.luoboruodai.cineiris` | `CineIris_OpticalDoF` |

## English

### Install on macOS

The universal bundle targets macOS 11+ on Apple silicon and Intel. Check the OS requirements of your AE version too. AE 2022+ is the compatibility target. Host testing covered AE 2026 (26.5.4) before the rename. Interactive AE 2027 and Premiere Pro remain unverified. No Windows binary has been shipped or tested.

1. Quit AE and other Adobe video apps. Download and unzip the macOS release. If a checksum is published, compare it with `shasum -a 256` on the ZIP.
2. In Finder press **Shift–Command–G** and open **one** folder below. Create missing directories if necessary. The system folder may require administrator access.
3. Copy the intact `CineIris.plugin` bundle into that folder. Move duplicate copies out of both search paths.
4. Restart AE, select an adjustment layer above your footage and choose **Effect > CineIris > CineIris 电影光学景深**.

| Scope / 安装范围 | MediaCore |
| --- | --- |
| All users / 所有用户 | `/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` |
| Current user / 当前用户 | `~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/` |

### Gatekeeper and troubleshooting

- **Security warning** — Gatekeeper may block unsigned or ad-hoc-signed downloads. Verify the source and checksum first. If you trust the download and quarantine is blocking it, open Terminal **in the extracted folder** and run `xattr -dr com.apple.quarantine "CineIris.plugin"` before copying it. Leave system security settings enabled.
- **Missing effect** — Check the bundle location and spelling, restart AE and search Effects & Presets for `CineIris`. If the per-user copy is missing from the menu, move it to the system folder and restart.
- **Stale frames** — Save the project, then use **Edit > Purge > All Memory & Disk Cache**. AE will rebuild previews.
- **Intermittent render errors** — Temporarily disable Multi-Frame Rendering under **Settings > Memory & Performance** and retry the same frame. Restore your setting and [report](https://github.com/luoboruodai/cineiris/issues/new/choose) both results with AE version, chip, layer type and bit depth.

### Uninstall or upgrade

Back up projects that use the effect. A changed matchName can leave older projects with a missing effect. Quit Adobe apps, move `CineIris.plugin` and any legacy `ALIris.plugin` out of both MediaCore folders, then restart AE. For an upgrade, install one new copy before restarting.

## 中文

### 在 macOS 上安装

通用包面向 macOS 11 及以上的 Apple 芯片和 Intel 机型。请同时核对所用 AE 版本的系统要求。目标版本为 AE 2022 及以上，更名前已在 AE 2026（26.5.4）中实测。AE 2027 图形界面交互和 Premiere Pro 尚未验证。未发布或测试 Windows 二进制包。

1. 退出 AE 和其他 Adobe 视频软件。下载并解压 macOS 发布包。若发布页提供校验值，可用 `shasum -a 256` 核对 ZIP 文件。
2. 在访达按 **Shift–Command–G**，从上表选择一个 MediaCore 目录。缺少的目录可自行新建。为所有用户安装时可能需要管理员权限。
3. 将整个 `CineIris.plugin` 复制进去。两个目录合计只保留一份插件。
4. 重启 AE，选中素材上方的调整图层，选择 **效果 > CineIris > CineIris 电影光学景深**。

### 安全提示与排错

- **系统拦截** — 未签名或仅做临时签名的插件可能被 Gatekeeper 拦截。先核实来源和校验值。仅在确认可信且确实因隔离属性受阻时，在解压目录打开终端，执行 `xattr -dr com.apple.quarantine "CineIris.plugin"` 后再复制插件。保留系统安全设置。
- **找不到效果** — 检查插件名称和目录，重启后在“效果和预设”中搜索 `CineIris`。若当前用户目录未被识别，将插件移到所有用户目录后重启。
- **预览未更新** — 先保存工程，再选择“编辑 > 清理 > 所有内存和磁盘缓存”。AE 会重新生成预览。
- **偶发渲染异常** — 在“设置 > 内存和性能”中暂时关闭多帧渲染，重试同一帧。恢复原设置后，[反馈](https://github.com/luoboruodai/cineiris/issues/new/choose)两次结果，并注明 AE 版本、芯片、图层类型和色深。

### 卸载或升级

先备份用过该效果的工程。匹配名变更后，旧工程可能提示效果缺失。退出 Adobe 软件，检查上表两个目录，移出 `CineIris.plugin` 和旧版 `ALIris.plugin`，然后重启 AE。升级时在重启前放入一份新插件即可。

## Build from source / 从源码构建

Install Xcode Command Line Tools (`xcode-select --install`), CMake 3.21+, Python 3 and the licensed Adobe After Effects SDK. From the repository root, point `AE_SDK_ROOT` at the SDK directory containing `Headers/AE_Effect.h` and `Headers/AE_EffectVers.h`.

准备好 Xcode 命令行工具、CMake 3.21 及以上版本、Python 3 和已获授权的 Adobe After Effects SDK。在仓库根目录执行以下命令，将示例路径换成含上述两个头文件的 `Headers` 目录的上一级目录。

```sh
export AE_SDK_ROOT="/path/to/After Effects SDK/Examples"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCINEIRIS_BUILD_AE_PLUGIN=ON -DAE_SDK_ROOT="$AE_SDK_ROOT"
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
```

Install `build/CineIris.plugin` as above. The default `AUTO` mode skips this target when the SDK is absent. [Core-only instructions](../README.md#build-from-source)

按上文安装 `build/CineIris.plugin`。默认的 `AUTO` 模式在缺少 SDK 时会跳过插件目标。[仅构建核心和测试](../README.zh-CN.md#从源码构建)
