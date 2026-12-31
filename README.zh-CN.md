<div align="center">

<img src="docs/images/hero-banner.png" width="100%" alt="KinoLens 电影光学镜头">

# KinoLens 电影光学镜头 v2.0.1

**塑造焦外光斑、精准拉焦，在 After Effects 中叠加电影光学与胶片质感。**

[![release-v2.0.1](https://img.shields.io/badge/release-v2.0.1-b67a38)](https://github.com/luoboruodai/cineiris/releases/latest)
![macOS universal arm64 + x86_64](https://img.shields.io/badge/macOS-arm64%20%2B%20x86__64-262c38)
![Windows x64](https://img.shields.io/badge/Windows-x64%20.aex-0078d6)
[![AE 2022+ target](https://img.shields.io/badge/AE%20target-2022%2B-6554c0)](docs/INSTALL.md)
[![MIT](https://img.shields.io/badge/license-MIT-24796c)](LICENSE)
![C++17](https://img.shields.io/badge/C%2B%2B-17-315789)
![8/16/32-bpc](https://img.shields.io/badge/color-8%2F16%2F32--bpc-315789)
![MFR](https://img.shields.io/badge/CPU-MFR-24796c)
[![Core CI](https://github.com/luoboruodai/cineiris/actions/workflows/ci.yml/badge.svg)](https://github.com/luoboruodai/cineiris/actions/workflows/ci.yml)

[English](README.md) · **简体中文** · [下载 v2.0.1 / 发布页 Releases](https://github.com/luoboruodai/cineiris/releases/latest) · [参数手册（ID 0–89）](docs/PARAMETERS.md)

</div>

KinoLens 电影光学镜头 是一款原生 After Effects 插件，集镜头景深、光斑性格、电影光学（横向光芒、鬼影、雾状眩光、暗角）与胶片画幅（光晕、颗粒、影调、遮幅）于一体。既可作用于单个素材图层，也能通过顶部调整图层处理整个合成。没有 Z 通道的素材可直接使用自动景深，三维合成也可接入外部深度层精确移焦。

> **v2.0.1 身份信息：** macOS 插件包 `KinoLens.plugin` / Windows 插件 `KinoLens.aex`、菜单/分类 **KinoLens**、显示名 **KinoLens 电影光学镜头**、matchName **`KinoLens_CinemaLens`**、macOS Bundle ID **`com.luoboruodai.kinolens`**、版本 **2.0.1**。GitHub 仓库仍为 `luoboruodai/cineiris`，C++ 命名空间仍为 `aliris`。

## 核心特性

| 镜头与电影感控制项 | 可以试试什么 |
| --- | --- |
| 对焦与深度 | 自动亮度/梯度景深、外部深度层、Alpha、径向或平面深度；渲染前用弥散圆视图确认焦点。 |
| 光圈结构 | 叶片数、圆度、收缩旋转、心形/星形/五瓣花/猫眼或自定义光圈贴图，焦前光斑自动翻转 180°。 |
| 像差与呼吸 | Petzval 旋焦、彗差、像散、口径蚀、焦外/倍率色差、镜头畸变、对焦呼吸、洋葱圈与边缘亮环。 |
| 光瞳分布（新 ID 69） | 原始 Native、**柔心 Soft**（`1−0.85r²`）或**环形 Ring**（`0.15+1.85r⁴`）瞳孔能量分布，前后焦均生效。 |
| 电影光学（新 ID 70–76） | HDR 横向**光芒 Streak**、三个放大倍率的**镜片鬼影 Ghosts**、大尺度**雾状眩光 Veil**、眩光阈值、只染反射光的**镀膜颜色**，以及最远角精确达到指定 EV 的 cos⁴ **暗角**。 |
| 胶片与画幅（新 ID 78–89） | 亮核外缘的红暖**胶片光晕**、手动**黑场基准**、保色相的**高光压缩**、随亮度变化的**胶片颗粒**（色度混合 + 可动画整数种子）、精确边缘覆盖率的**画幅遮幅**（1.85 / 2.00 / 2.39 / 2.76 / 自定义）。 |
| CinemaScope 预设（ID 2 = 6） | 采用 Anamorphic40 配置并写入 Soft 光瞳、光芒 0.35（长度 0.22）、鬼影 0.08、雾状眩光 0.04、阈值 0.8、镀膜 `(128,191,255)` 与暗角 0.7 EV。选择预设 1–4 会把 ID 69–76 复位为中性默认；Custom 与胶片组互不干扰。 |
| 工作流与三语界面 | **中英双语 / 中文 / English** 一键切换：**8 个可折叠分组、73 个数值/颜色/弹窗控件、89 个显式注册项**（`PARAM_COUNT = 90`，共 9 个静态下拉菜单）。参数置灰时保留数值与关键帧。 |

## 成像管线

~~~text
深度与弥散圆 CoC → 归一化光瞳（Native/Soft/Ring）→ 景深收集（均匀或通用路径）→ 畸变与横向色差
→ 对焦呼吸 → v1 焦外润饰（Deakinizer / 弧光 / 彩色光环 / 柔光 Bloom）
→ applyLensOptics（横向光芒 / 鬼影 / 雾状眩光 / 镀膜色 / 曝光暗角）
→ applyFilmFinish（光晕 / 黑场 / 高光压缩 / 颗粒 / 画幅遮幅）
→ 预乘感知的效果混合 Mix % 与数值清洗
~~~

弥散圆正负号区分前景与背景。**Mix = 0** 和三个诊断显示视图会绕过全部 v2 新效果。新数值控件要求 **显示模式 = 最终成像 Beauty**；深度图、CoC、光圈预览不受新参数影响。即使 **虚化半径 = 0**，只要开启了光效或胶片参数，后处理阶段依然会执行（仅打开光瞳分布本身不会触发零模糊后处理）。

## 身份变更与 v1 工程迁移

**KinoLens v2.x 使用了新的 AE 匹配名：`KinoLens_CinemaLens`（v1 为 `CineIris_OpticalDoF`）。**

- After Effects 按 **matchName** 关联工程中的效果实例，而不只是看显示名称或数字参数磁盘 ID。虽然 v2 完整保留了 v1 的磁盘 ID `1`–`67` 及其类型与顺序，**旧工程中的 CineIris 实例不会自动变成 KinoLens**。
- **继续正常打开 v1 工程：** 在 macOS 上同时保留 `CineIris.plugin` 与 `KinoLens.plugin`（Windows 上安装 `KinoLens.aex` 也不会删除或覆盖 CineIris）。两者的插件包名、Bundle ID 与 matchName 都不同，可以在 MediaCore 目录中共存。凡是要继续渲染 v1 工程的机器，都不要删除 CineIris。
- **手动迁移镜头：** 为图层施加 **效果 > KinoLens > KinoLens 电影光学镜头**（或新建调整图层），手动搬移参数与关键帧（包括外部深度层、光圈贴图层引用），确认无误后再关闭或移除旧的 CineIris 实例。确认某台机器不再打开 v1 工程后，退出 AE 并从 MediaCore 目录移出旧版 CineIris 插件文件（以及旧版 `ALIris`）。
- 详细步骤与校验见 [docs/INSTALL.md](docs/INSTALL.md)。

## 效果图廊

以下已换用 KinoLens 品牌图版的图片展示底层光学核心的光斑形状、像差、呼吸与调整图层效果；v2 专属的光芒、光晕、颗粒与遮幅效果可用 CLI 加 `--v2-scenes` 离线渲染。

![KinoLens 光圈形状](docs/images/gallery-bokeh-shapes.png)

**光圈形状** · 观察同一颗失焦灯点的轮廓如何随光圈形状改变。

![KinoLens 旋焦与像差](docs/images/gallery-swirl-aberration.png)

**旋焦与像差** · 从中心看到四角，留意边缘光斑朝向的变化。

![KinoLens 镜头呼吸与宽银幕光斑](docs/images/gallery-breathing-anamorphic.png)

**镜头呼吸与宽银幕光斑** · 对比移焦前后的取景范围与光斑长宽比例。

![KinoLens 调整图层](docs/images/adjustment-layer-demo.png)

**调整图层** · 把效果放在图层堆栈上方的调整图层，统一处理下方可见图层的合成结果。

## 快速上手

1. 从 [Releases 最新发布页](https://github.com/luoboruodai/cineiris/releases/latest) 下载对应系统压缩包，完全退出 AE 后安装（完整步骤与卸载说明见 [docs/INSTALL.md](docs/INSTALL.md)）：
   - **macOS** — 解压 `KinoLens-v2.0.1-macOS-universal.zip`，用 `shasum -a 256 -c SHA256SUMS.txt` 核对哈希，把 `KinoLens.plugin` 复制到 `/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/`（所有用户）或 `~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/`（当前用户）。包体为临时签名（ad-hoc）；若被 Gatekeeper 隔离拦截，先核实 SHA-256，再在解压目录执行 `xattr -dr com.apple.quarantine "KinoLens.plugin"`。
   - **Windows x64** — 解压 `KinoLens-v2.0.1-windows-x64.zip`，对照 `SHA256SUMS.txt` 核对 SHA-256，把 `KinoLens.aex` 复制到 `C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore\KinoLens.aex`（标准路径，需管理员权限）或 `%APPDATA%\Adobe\Common\Plug-ins\7.0\MediaCore\`（当前用户）。Windows 没有 `xattr` 隔离概念；`.aex` 未做代码签名（见 [Windows 安装说明](docs/INSTALL.md#install-on-windows)）。
2. 重启 AE，在素材上方新建并选中**调整图层**。
3. 选择 **效果 > KinoLens > KinoLens 电影光学镜头**（英文菜单：**Effect > KinoLens > KinoLens 电影光学镜头**）。
4. 试试 **Petzval 85 旋焦** 或 **CinemaScope 电影宽幅**，调节**虚化半径**与**焦点位置**，再打开**电影光学**和**胶片与画幅**体验光芒、光晕、颗粒与遮幅。导出前记得把显示模式从弥散圆切回**最终成像**。

## 性能与基准测试账本

目标列是冻结的 v2 架构门槛；实测列来自最终 `KinoLens.plugin` 在本机 Apple M5 Pro **高后台负载**（用户同时运行 AE 2026/2027 及其他任务，负载均值约 267）下的 `bench_render` v1/v2 交替配对实测（每例 1 次预热 / 3 帧计时，640×360 Standard 256 采样）。整套 12 场景 CPU 总耗时降低 **10.7×**（63.44s → 5.95s）。严格的「全场景 30×」门槛**未全部达成**，未达标项已逐项如实列出。

| 指标 | 契约目标 / 门槛 | v2 实测值 |
| --- | --- | --- |
| 场景 `02` Round，640×360 Standard，自动线程 | 配对加速 ≥30× 且中位数 <500 ms | v1 3,694.6 ms → v2 中位数 **193.7 ms（19.1×）**，<500 ms 达标；干净窗口最佳 48.9 ms（56.3×）；负载下未达 30× |
| 其余六个给定场景（03、04、05、06、08、09） | 目标各 ≥30×；09 目标 <333 ms | 03 **95.5 ms（58.4×）** 达标；04 1,451 ms（4.4×）、05 849 ms（5.5×）、06 424 ms（9.2×）、08 439 ms（10.1×）、09 934 ms（9.0×）——未达目标，如实列出 |
| 典型镜头 (i)：CLI 合成颜色 + AutoLumaGradient，其余为 `IrisParams{}` | 中位数 <100 ms | 实测中位数 **282.6 ms**（较 v1 提升 14.2×）——高负载下高于目标 |
| 典型镜头 (ii)：CLI 04 外部深度渐变 / 前景 | 单项中位数 <100 ms | 实测中位数 **296.5 ms**（较 v1 提升 16.1×）——高负载下高于目标 |
| 典型镜头 (iii)：CLI 03 仅改为 8 px 半径 | 单项中位数 <100 ms | 实测中位数 **49.0 ms**（**70.8×**）——**达标** |
| 独立电影光效预算（光芒+鬼影+雾光+暗角组合） | 模块目标 ≤10 ms | 最小 **4.8–6.1 ms**（干净中位 5.9–7.1 ms）——**达标** |
| 胶片与画幅模块预算 | 模块目标 ≤12 ms | 批次最小 **2.7–2.8 ms**——**达标** |
| AE 2026/2027 宿主无缓存重复渲染与 MFR 吞吐 | 宿主典型镜头 <100 ms，MFR 开关双向、图层类型与色深记录 | 待隔离宿主会话实测（见版本说明） |

运行配对基准测试并生成 Markdown 账本（包含中位数、最近秩 p95、加速比、各阶段耗时、活动像素比例、二进制 SHA-256、冷启动与用户态 CPU 时间）：

~~~sh
./build/bench_render \
  --v1 work/v2_bench/v1_cli_kinoharness \
  --v2 build/kinolens_cli_render \
  --thread-caps auto,1,4,8 \
  --out work/v2_bench/kinolens_v2_bench_ledger.md
~~~

## 从源码构建

安装 CMake 3.21+ 与支持 C++17 的编译器后，无需 Adobe SDK 即可构建核心库、测试、基准程序和离线渲染器（无 SDK 时 `AUTO` 自动跳过插件目标）：

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DKINOLENS_BUILD_AE_PLUGIN=OFF -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/kinolens_cli_render --out-dir build/renders
python3 scripts/check_render_stats.py build/renders
~~~

CMake 目标与二进制名称：

- `kinolens_core` — 静态 C++17 光学核心库（包含 `gather_uniform`、`lens_optics`、`film_finish`）。
- `kinolens_cli_render` → `./build/kinolens_cli_render` — 默认无参数运行渲染原 12 张 PPM 场景；`--dump-raw <dir>` 在计时之外写出 PPM 之前的 float32 `.kraw` 数据；加 `--v2-scenes` 才会追加 23 号之后的 v2 展示场景。
- `bench_render` → `./build/bench_render` — 独立基准测试可执行文件（特意不注册为 CTest 测试）。
- `test_gather_uniform`、`test_lens_optics`、`test_film_finish`、`test_v2_parity` — v2 测试套件。`test_v2_parity` 只有在传入 `-DKINOLENS_V1_GOLDEN_DIR=<目录>` 时才注册进 CTest，否则直接用 `--ref <v1原始数据目录>` 运行。
- 插件开关：`-DKINOLENS_BUILD_AE_PLUGIN=ON|OFF|AUTO`（同时保留旧别名 `-DCINEIRIS_BUILD_AE_PLUGIN=...`）。绝不全局开启 `-mavx2` 或 `-ffast-math`；x86_64 AVX2 内核通过独立编译单元或函数级 target 属性隔离，并在运行前检测 CPU 支持。

完整插件（macOS arm64 + x86_64 通用包 `KinoLens.plugin`，或 Windows `KinoLens.aex`）需设置 `AE_SDK_ROOT`；Windows 也可用 `./scripts/build_windows_mingw.sh` 交叉编译 `.aex`，步骤见 [docs/INSTALL.md](docs/INSTALL.md)。

## 项目结构

- [src/core](src/core) · `kinolens_core` 光学核心、gather、镜片元件与胶片收尾
- [src/ae](src/ae) · AE 宿主桥接、三语控件、PiPL / Rez / plist 身份信息
- [tests](tests) · CTest 测试套件、CLI 渲染与取数器、一致性门禁与 `bench_render`
- [scripts](scripts) · 构建、v1 测试桩编译、包体与 PiPL 校验、带隐私门禁的可复现打包与图片检查

## 文档

[安装、与 CineIris 共存及迁移说明](docs/INSTALL.md) · [全部 89 项参数（ID 0–89）](docs/PARAMETERS.md) · [v2.0.1 发布说明](docs/RELEASE_NOTES_v2.0.1.md) · [v2.0.0 发布说明](docs/RELEASE_NOTES_v2.0.0.md) · [历史 v1.0.0 发布说明](docs/RELEASE_NOTES_v1.0.0.md)

## 验证范围

| 范围 | 验证状态 |
| --- | --- |
| macOS `KinoLens.plugin`（通用包） | 同一 C++17 核心构建，通过本机 CTest 套件与离线 CLI 渲染像素门禁，包体/PiPL 校验通过并已本地安装验证。**真实 After Effects 2026 宿主实测是在 v1.0.0 上完成的**；v2.0.x 未在本轮重新做隔离 AE 图形界面宿主认证（v2 已完成离线验证与安装验证）。临时签名（ad-hoc）。 |
| Windows `KinoLens.aex`（x64） | 用 MinGW 交叉编译并静态链接运行时（libgcc/libstdc++/winpthread 均静态链接），由 `scripts/verify_windows_aex.py` 静态核验（PE 架构与 `EffectMain` 导出、PiPL 资源、`2.0.1` VERSIONINFO、仅依赖系统 DLL）。核心 CTest 在真实 Windows CI（`windows-latest`、MSVC 2022）上验证通过。**尚未在实体 Windows After Effects 图形界面会话中实测。** |
| CI | `.github/workflows/ci.yml` 在 `macos-latest`、`ubuntu-latest`、`windows-latest` 上执行核心构建 + CTest + 离线渲染检查（`fail-fast: false`）。 |
| 历史 v1.0.0 基线 | 完整保留在 [docs/RELEASE_NOTES_v1.0.0.md](docs/RELEASE_NOTES_v1.0.0.md)。v1 的宿主实测结果**不能**用来证明 Windows 版 AE 内表现或 v2 在 AE 内的宿主渲染表现。 |

## 致谢

灵感来自 [阿雷A_Lei](https://www.bilibili.com/video/BV1kimSzmEYs/) 的 Nuke 工具 **AL_Iris 2.1**。KinoLens 面向 After Effects 以 C++ 独立实现，与原作者无隶属或合作关系。电影光学与胶片画幅模型为原创图像空间模型，不宣称实测匹配某款 ARRI 胶片底片响应。

## 许可证

[MIT](LICENSE) · Copyright (c) 2026 KinoLens Contributors（仓库 `luoboruodai/cineiris`）
