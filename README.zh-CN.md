<div align="center">

<img src="docs/images/hero-banner.png" width="100%" alt="CineIris 电影光学景深">

# CineIris 电影光学景深

**在 After Effects 里塑造焦外光斑，让焦点随镜头呼吸。**

[![v1.0.0](https://img.shields.io/badge/release-v1.0.0-b67a38)](https://github.com/luoboruodai/cineiris/releases/tag/v1.0.0)
![macOS universal arm64 + x86_64](https://img.shields.io/badge/macOS-arm64%20%2B%20x86__64-262c38)
[![AE 2022+ target](https://img.shields.io/badge/AE%20target-2022%2B-6554c0)](docs/INSTALL.md)
[![MIT](https://img.shields.io/badge/license-MIT-24796c)](LICENSE)
![C++17](https://img.shields.io/badge/C%2B%2B-17-315789)
![8/16/32-bpc](https://img.shields.io/badge/color-8%2F16%2F32--bpc-315789)
![MFR](https://img.shields.io/badge/CPU-MFR-24796c)
[![Core CI](https://github.com/luoboruodai/cineiris/actions/workflows/ci.yml/badge.svg)](https://github.com/luoboruodai/cineiris/actions/workflows/ci.yml)

[English](README.md) · **简体中文** · [下载 v1.0.0](https://github.com/luoboruodai/cineiris/releases/tag/v1.0.0) · [参数手册](docs/PARAMETERS.md)

</div>

远处的街灯可以化成柔和的光斑，也可以沿画面边缘旋出一圈多边形。CineIris 是一款原生 AE 插件，既能单独处理素材，也能通过调整图层作用于整个合成。先用自动景深试镜，再接入深度图精确控制移焦。

## 核心特性

| 控制项 | 试试这样调 |
| --- | --- |
| 对焦 | 可用自动景深、外部深度层、Alpha、径向或平面深度。先看弥散圆（CoC），再判断哪里需要虚化。 |
| 光圈 | 调叶片数和圆度，切换心形、星形，或用自己的贴图定义光斑。 |
| 像差 | 叠加 Petzval 旋焦、彗差和猫眼效果，观察画面边缘的光斑如何变化。 |
| 呼吸效应 | 给移焦打上关键帧，再调节构图随焦点变化的幅度。 |
| 工作流程 | 参数名可切换中文、英文或中英双语。草稿用 32 次采样，最终成像最高可选 768 次。 |

## 效果图廊

![CineIris 光圈形状](docs/images/gallery-bokeh-shapes.png)

**光圈形状** · 看同一颗失焦灯点的轮廓如何随光圈形状改变。

![CineIris 旋焦与像差](docs/images/gallery-swirl-aberration.png)

**旋焦与像差** · 从中心看到四角，留意边缘光斑的朝向。

![CineIris 镜头呼吸与宽银幕光斑](docs/images/gallery-breathing-anamorphic.png)

**镜头呼吸与宽银幕光斑** · 对比移焦前后的取景范围，再看光斑的长宽比例。

![CineIris 调整图层](docs/images/adjustment-layer-demo.png)

**调整图层** · 把效果放在上方的调整图层，统一处理下方可见图层的合成结果。

## 快速上手

1. 退出 AE，解压 [macOS 发布包](https://github.com/luoboruodai/cineiris/releases/tag/v1.0.0)，将 `CineIris.plugin` 复制到一个 [MediaCore 目录](docs/INSTALL.md)。
2. 重启 AE，在素材上方新建并选中**调整图层**。
3. 选择 **效果 > CineIris > CineIris 电影光学景深**，也可以把效果拖到调整图层上。
4. 试试 **Petzval 85 旋焦**，调整**虚化半径**和**焦点位置**。用**弥散圆**检查焦点，导出前把显示模式切回**最终成像**。

## 成像原理

~~~text
深度与焦点 → 带正负号的弥散圆 → 光圈采样与像差 → 光斑与质感 → 效果混合
~~~

弥散圆的正负号区分前景和背景，绝对值决定虚化半径。开启呼吸效应后，取景范围会随焦点移动而变化。

## 从源码构建

安装 CMake 3.21 及以上版本和支持 C++17 的编译器后，无需 Adobe SDK 即可构建核心库、测试和离线渲染器。

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCINEIRIS_BUILD_AE_PLUGIN=OFF -DBUILD_TESTING=ON
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
./build/cineiris_cli_render --out-dir build/renders
python3 scripts/check_render_stats.py build/renders
~~~

如需构建完整插件，请设置 `AE_SDK_ROOT` 并参阅 [macOS 构建指南](docs/INSTALL.md)。

## 项目结构

- [src/core](src/core) · `cineiris_core` 光学模型与渲染管线
- [src/ae](src/ae) · AE 接口、参数和资源
- [tests](tests) · CTest 测试、离线渲染器与 AE 验证脚本
- [scripts](scripts) · 构建、打包与图像检查

## 文档

[安装与排错](docs/INSTALL.md) · [全部 67 个参数槽位](docs/PARAMETERS.md) · [版本说明](docs/RELEASE_NOTES_v1.0.0.md)

## 验证范围

| 范围 | 验证结果 |
| --- | --- |
| 离线验证通过 | macOS 通用构建（arm64 + x86_64）、CTest 9/9（含 ASan/UBSan/TSan 零报错的压力测试与 1/4/8 线程逐位一致性测试）、CLI 离线渲染 12/12、GitHub Actions `Core CI`（`macos-latest` + `ubuntu-latest`）双平台通过。 |
| AE 2026（26.5.4）宿主实测通过 | 最终版 `CineIris.plugin` v1.0.0（`CineIris_OpticalDoF`）：验收脚本 22/22 步、37 张渲染、101 项宿主检查全部零失败——涵盖调整图层（含与普通图层逐像素一致性）、外部深度图层、55/55 参数名在中文 / English / 双语间实时切换并还原、8/16/32 位色深、呼吸效应关键帧与 19 项参数有效性扫描。 |
| 尚未验证 | AE 2022 及以上为目标范围。其他版本（包括 AE 2027 图形界面交互）及 Premiere Pro 尚未实测。源码含 Windows 资源文件（`.rc`），未发布或测试 Windows 二进制包。 |

## 致谢

灵感来自 [阿雷A_Lei](https://www.bilibili.com/video/BV1kimSzmEYs/) 的 Nuke 工具 **AL_Iris 2.1**。CineIris 面向 After Effects，以 C++ 独立重新实现，与原作者无隶属或合作关系。

## 许可证

[MIT](LICENSE) · Copyright (c) 2026 CineIris Contributors
