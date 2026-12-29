# CineIris 完整参数手册 / Complete Parameter Reference

> **CineIris（电影光学景深）** — Adobe After Effects 光学镜头景深插件
> AE 效果匹配名 / Effect matchName: `CineIris_OpticalDoF`

本手册列出插件在 After Effects「效果控件（Effect Controls）」中注册的**全部 67 个参数槽位**（ID `1`–`67`），所有名称、类型、数值范围、默认值与置灰条件均逐条核对自源码。

This manual documents **all 67 registered parameter slots** (IDs `1`–`67`) in the After Effects Effect Controls panel. Every name, type, range, default, and graying condition below is taken directly from the source tree.

### 事实来源 / Sources of Truth

| 内容 / Content | 文件 / File |
|---|---|
| 参数 ID 顺序、弹出菜单选项、采样档位、镜头预设数值 / Param IDs, popup strings, sample counts, preset values | `src/core/iris_param_spec.h` |
| `IrisParams` 字段默认值 / Struct defaults | `src/core/iris_types.h` |
| AE 注册的有效范围、滑杆范围、小数位、回读钳制 / AE valid & slider ranges, precision, read-back clamps | `src/ae/ae_params.h` (`registerIrisParams`, `readIrisParamsFromAE`) |
| 三语参数名（`kParamNames`）与动态置灰规则（`isParamDisabled`） / Trilingual names & graying rules | `src/ae/bilingual_ui.cpp` |
| 光学行为 / Optical behavior | `src/core/depth_focus.cpp`, `aperture_iris.cpp`, `aberrations.cpp`, `breathing.cpp`, `bokeh_finish.cpp`, `render_pipeline.cpp` |

### 列说明 / Column Legend

- **有效范围 / Valid**：AE 允许输入的完整数值区间（可直接在数值框键入超出滑杆范围的值），同时也是回读时的钳制区间。 / The full range AE accepts in the numeric field, also used as the read-back clamp.
- **滑杆范围 / Slider**：拖动效果控件面板滑杆时覆盖的区间。 / The range covered by dragging the slider.
- **置灰条件 / Grayed out when**：来自 `aliris_ui::isParamDisabled()`。条件成立时参数变灰不可编辑——此时改变该参数也不会影响当前帧。 / From `aliris_ui::isParamDisabled()`. A grayed control cannot affect the current frame.
- **分辨率无关 / Resolution-independent**：`虚化半径 (9)` 与 `倍率色差 (36)` 以全分辨率像素为单位，插件会按 AE 当前下采样倍率自动缩放，1/2、1/4 预览与全分辨率渲染的观感一致。 / `Blur Radius (9)` and `Lateral CA (36)` are full-resolution pixel values scaled by AE's downsample factor so Half/Quarter previews match Full renders.

---

## 目录 / Table of Contents

1. [参数 ID、三语界面与镜头预设 / Param IDs, Trilingual UI & Lens Presets](#1-参数-id三语界面与镜头预设--param-ids-trilingual-ui--lens-presets)
2. [全局参数（ID 1–2）/ Top-Level Globals](#2-全局参数id-12--top-level-globals-id-12)
3. [分组 1：镜头与对焦（ID 3–16）/ Lens & Focus](#3-分组-1镜头与对焦id-316--group-1-lens--focus-id-316)
4. [分组 2：光圈与叶片（ID 17–29）/ Aperture & Iris](#4-分组-2光圈与叶片id-1729--group-2-aperture--iris-id-1729)
5. [分组 3：旋焦与像差（ID 30–39）/ Swirl & Aberrations](#5-分组-3旋焦与像差id-3039--group-3-swirl--aberrations-id-3039)
6. [分组 4：对焦呼吸（ID 40–47）/ Focus Breathing](#6-分组-4对焦呼吸id-4047--group-4-focus-breathing-id-4047)
7. [分组 5：光斑与质感（ID 48–62）/ Bokeh & Finish](#7-分组-5光斑与质感id-4862--group-5-bokeh--finish-id-4862)
8. [分组 6：画质与显示（ID 63–67）/ Quality & Display](#8-分组-6画质与显示id-6367--group-6-quality--display-id-6367)
9. [动态置灰规则总表 / Dynamic UI Graying Rules](#9-动态置灰规则总表--dynamic-ui-graying-rules)
10. [五套实战配方 / Five Practical Recipes](#10-五套实战配方--five-practical-recipes)
11. [参数 ID 总表（0–67）/ Full Param ID Index](#11-参数-id-总表067--full-param-id-index-067)

---

## 1. 参数 ID、三语界面与镜头预设 / Param IDs, Trilingual UI & Lens Presets

### 1.1 参数 ID 契约 / Param ID Contract

- `params[0]`（`PARAM_INPUT = 0`）恒为 AE 隐式输入图层（调整图层时为下方所有可见图层的合成结果）。
- 55 个控件和 12 个分组标记占用 ID `1`–`67`，总计 `PARAM_COUNT = 68` 个槽位。ID **永久稳定**，后续版本不会重排或复用，以保证旧工程与动画预设的参数和关键帧不错位。
- 6 个可折叠分组各由一对 `PARAM_GRP_*_START` / `PARAM_GRP_*_END`（AE Topic Start / Group End）包裹；分组结束标记不显示名称。
- 效果匹配名为 `CineIris_OpticalDoF`，工程文件按匹配名 + 数字参数 ID 关联效果，与界面语言无关。

`params[0]` is AE's implicit input layer. The 55 controls and 12 group markers occupy IDs `1`–`67` (`PARAM_COUNT = 68`). IDs are permanently stable so saved projects and presets never shift. The effect matchName is `CineIris_OpticalDoF`; projects bind by matchName + numeric ID, independent of UI language.

### 1.2 三语界面 / Trilingual UI

`界面语言 / UI Language` (ID 1) 实时刷新所有参数名与分组标题（受 AE `PF_MAX_EFFECT_PARAM_NAME_LEN = 31` 字节限制，双语模式采用紧凑缩写）：

| 选项 / Option | 值 | 效果控件显示 / Effect Controls Display |
|---|---|---|
| `中英双语 Bilingual` | 1（默认） | `kParamNames[].bilingual`，如 `对焦距离 / Focus Dist` |
| `中文` | 2 | `kParamNames[].chinese`，如 `对焦距离 (m)` |
| `English` | 3 | `kParamNames[].english`，如 `Focus Distance (m)` |

> **弹出菜单不随语言切换**：AE 要求下拉选项在 `PF_Cmd_PARAMS_SETUP` 阶段以静态字符串注册，因此 7 个 Popup 的选项始终保持紧凑双语（如 `自动景深 Auto`），切换语言不会改变它们。
>
> Popup items are registered as static strings at setup time, so all 7 dropdowns stay bilingual regardless of UI Language.

### 1.3 镜头预设应用规则 / How Lens Presets Apply

当用户把 `镜头预设 / Lens Preset` (ID 2) 切换到非 `Custom 自定义` 选项时，`applyLensPreset()` 覆写下表中的**光学性格参数**，并**保留**以下用户设置不变：`界面语言`、`深度来源`、`深度图层`、`采样精度`、`显示模式`、`效果混合`。

Selecting a non-Custom preset overwrites only the optical-character knobs below and preserves UI Language, Depth Source, Depth Layer, Quality, Display Mode, and Mix %.

| 参数 / Knob (ID) | `DoubleGauss 50 标准` | `Petzval 85 旋焦` | `Anamorphic 宽银幕` | `Vintage 35 复古` |
|---|---|---|---|---|
| 虚化半径 / Blur Radius (9) | 28.0 | 36.0 | 32.0 | 24.0 |
| 光圈形状 / Iris Shape (18) | 多边形 Polygon | 圆形 Round | 圆形 Round | 多边形 Polygon |
| 叶片数量 / Blades (19) | 7 | *(不变 / unchanged)* | *(不变 / unchanged)* | 5 |
| 叶片圆度 / Roundness (20) | 0.45 | 1.00 | *(不变 / unchanged)* | 0.15 |
| 变形宽银幕 / Anamorphic (28) | 1.00 | 1.00 | 2.00 | 1.00 |
| 旋焦强度 / Swirl (31) | 0.15 | 1.35 | 0.00 | 0.85 |
| 彗差 / Coma (32) | 2.0 | 12.0 | 6.0 | 18.0 |
| 像散 / Astigmatism (33) | 0.0 | 8.0 | 14.0 | −10.0 |
| 口径蚀 / Cat-Eye (34) | 0.20 | 0.55 | 0.30 | 0.45 |
| 焦外色差 / Bokeh CA (35) | 0.15 | 0.35 | 0.45 | 0.60 |
| 边缘亮环 / Rim Light (50) | 0.35 | 0.85 | 0.60 | 0.95 |
| 洋葱圈 / Onion Rings (53) | 0.12 | 0.05 | 0.00 | 0.30 |
| 边缘形变 / Deakinizer (55) | 0.00 | 0.35 | 0.20 | 0.25 |
| 呼吸强度 / Breath Amt (42) | 0.25 | 0.45 | 0.40 | 0.50 |
| 光纹色彩 / Arcs Color (57) | *(不变 / unchanged)* | *(不变 / unchanged)* | RGB (0.35, 0.72, 1.00) | *(不变 / unchanged)* |

`Custom 自定义` 不修改任何参数。

> **新建实例的初始状态 / Fresh-instance state**
> 新施加效果时，各参数取 `IrisParams{}` 结构体默认值：此时 `镜头预设` 显示为 `DoubleGauss 50 标准`，但 `光圈形状` 仍为结构体默认的 `圆形 Round`（`叶片数量 = 6`、`叶片圆度 = 0.0`），而不是上表中的 `多边形 Polygon / 7 / 0.45`。预设值只在**用户切换预设时**写入；若想立即套用完整的 DoubleGauss 50 配置，先切到任意其他预设再切回 `DoubleGauss 50 标准` 即可。
>
> On a freshly applied instance, controls hold the `IrisParams{}` struct defaults: `Lens Preset` reads `DoubleGauss 50 标准` while `Aperture Shape` is still `圆形 Round` (`Blades = 6`, `Roundness = 0.0`). Preset values are written only when you change the preset; switch away and back to `DoubleGauss 50 标准` to load its full table.

---

## 2. 全局参数（ID 1–2）/ Top-Level Globals (ID 1–2)

| ID | 双语 Bilingual | 中文 | English | 类型 Type | 默认 Default |
|---|---|---|---|---|---|
| 1 | `界面语言 / UI Language` | `界面语言` | `UI Language` | Popup (3) | `中英双语 Bilingual` (1) |
| 2 | `镜头预设 / Lens Preset` | `镜头预设` | `Lens Preset` | Popup (5) | `DoubleGauss 50 标准` (1) |

| ID | 行为说明 / Behavior |
|---|---|
| **1** | **选项**：`中英双语 Bilingual` · `中文` · `English`。切换效果控件面板所有参数与分组标题的显示语言，即时生效，不影响渲染结果。<br>**EN**: Switches every parameter and group title in Effect Controls between Bilingual, Chinese, and English. Takes effect immediately; does not alter rendering. |
| **2** | **选项**：`DoubleGauss 50 标准` · `Petzval 85 旋焦` · `Anamorphic 宽银幕` · `Vintage 35 复古` · `Custom 自定义`。切换到前四项时写入对应光学预设（见 §1.3）并立即触发重渲染；手动调参后可自行切到 `Custom 自定义` 标记为自定义状态。<br>**EN**: Switching to any of the four named lenses writes its preset values (§1.3) and forces a re-render. `Custom 自定义` leaves every control untouched. |

---

## 3. 分组 1：镜头与对焦（ID 3–16）/ Group 1: Lens & Focus (ID 3–16)

| ID | 双语 Bilingual | 中文 | English | 类型 Type | 有效范围 Valid | 滑杆 Slider | 默认 Default | 置灰条件 Grayed out when |
|---|---|---|---|---|---|---|---|---|
| 4 | `深度来源 / Depth Source` | `深度来源` | `Depth Source` | Popup (5) | — | — | `自动景深 Auto` (1) | 从不 / Never |
| 5 | `深度图层 / Depth Layer` | `深度图层` | `Depth Layer` | Layer | 合成内任意图层或 None | — | `None` | `深度来源 ≠ 外部深度层 Depth Layer` |
| 6 | `深度模式 / Depth Mode` | `深度模式` | `Depth Mode` | Popup (4) | — | — | `PositiveZ 近黑远白` (1) | 从不 / Never |
| 7 | `对焦距离 / Focus Dist` | `对焦距离 (m)` | `Focus Distance (m)` | Float | `0.01 .. 1000` m | `0.1 .. 50` m | `2.50` m | `深度模式 ≠ Linear 米制` |
| 8 | `焦点位置 / Rack Focus` | `焦点位置` | `Rack Focus` | Float | `0 .. 1` | `0 .. 1` | `0.350` | `深度模式 = Linear 米制` |
| 9 | `虚化半径 / Blur Radius` | `虚化半径 (px)` | `Blur Radius (px)` | Float | `0 .. 500` px | `0 .. 150` px | `28.0` px | 从不 / Never |
| 10 | `清晰范围 / Focus Band` | `清晰范围` | `Focus Band` | Float | `0 .. 1` | `0 .. 0.5` | `0.035` | 从不 / Never |
| 11 | `深度增益 / Depth Gain` | `深度增益` | `Depth Gain` | Float | `0 .. 10` | `0 .. 4` | `1.00` | 从不 / Never |
| 12 | `深度偏移 / Depth Bias` | `深度偏移` | `Depth Bias` | Float | `−2 .. 2` | `−1 .. 1` | `0.000` | 从不 / Never |
| 13 | `像场弯曲 / Field Curve` | `像场弯曲` | `Field Curvature` | Float | `−1 .. 1` | `−1 .. 1` | `0.00` | 从不 / Never |
| 14 | `前景扩散 / Spread FG` | `前景扩散` | `Spread Foreground` | Checkbox | On / Off | — | `On` | 从不 / Never |
| 15 | `边缘保护 / Protect Edge` | `边缘保护` | `Protect Edges` | Checkbox | On / Off | — | `On` | 从不 / Never |

| ID | 行为说明 / Behavior |
|---|---|
| **4** | **选项**：`自动景深 Auto`（内置深度估计：`0.68 ×` 垂直梯度「上远下近」+ `0.32 ×` Reinhard 亮度，无需 Z 通道，任意素材或调整图层可直接出景深）· `外部深度层 Depth Layer`（读取 ID 5 图层的 Rec.709 亮度，尺寸不同时双线性重采样）· `Alpha 通道`（以输入图层 Alpha 为深度）· `径向深度 Radial`（以光学中心为近点向四周递增）· `平面 Flat`（均匀平面，用于单独观察像差、畸变与对焦呼吸）。<br>**EN**: `自动景深 Auto` estimates depth from a 0.68 vertical gradient (far at top) + 0.32 Reinhard luminance, so it works on footage with no Z-pass. `外部深度层 Depth Layer` reads Rec.709 luma from layer (5), bilinearly resampled if sizes differ. `Alpha 通道` uses input alpha; `径向深度 Radial` grows outward from Optical Center; `平面 Flat` is uniform for isolating aberrations, distortion, and breathing. |
| **5** | 指定外部 Z-Depth 图层。请**关闭该图层的小眼睛**或设为**参考层（Guide Layer）**，否则灰度深度图会被直接渲染进画面。<br>**EN**: Selects the external Z-depth layer. Hide it (eye icon off) or mark it as a Guide Layer so the grayscale pass is not composited into the frame. |
| **6** | **选项**：`PositiveZ 近黑远白` · `NegativeZ 近白远黑` · `Normalized 0-1` · `Linear 米制`。该参数对**所有深度来源**都生效：`NegativeZ` 会反转任意来源的深度方向；`Linear 米制` 会把焦平面切换为由 `对焦距离 (7)` 控制，并在 `近焦基准 (45)` 与 `远焦基准 (46)` 之间按屈光度（1/z）映射。<br>**EN**: Applies to every depth source: `NegativeZ` inverts any source, and `Linear 米制` switches the focal plane to `Focus Distance (7)` using 1/z (diopter) mapping between `Near Ref (45)` and `Far Ref (46)`. |
| **7** | 物理对焦距离（米）。仅在 `深度模式 = Linear 米制` 时决定焦平面与对焦呼吸位置；其余模式请使用 `焦点位置 (8)`。<br>**EN**: Physical focus distance in meters. Drives the focal plane and focus breathing only when `Depth Mode = Linear 米制`; all other modes use `Rack Focus (8)`. |
| **8** | 归一化焦平面位置（`0` = 最近，`1` = 最远），用于 `PositiveZ`、`NegativeZ`、`Normalized 0-1` 模式。打关键帧即可做前景↔背景拉焦。<br>**EN**: Normalized focal plane (`0` near → `1` far) for `PositiveZ`, `NegativeZ`, and `Normalized 0-1`. Keyframe for rack-focus moves. |
| **9** | 最大弥散圆（CoC）半径（全分辨率像素）。焦平面保持清晰，离焦处光斑半径随此值线性增大；前景光斑比背景光斑额外放大 `1.15×`，模拟真实前后焦放大率差异。<br>**EN**: Maximum Circle of Confusion radius in full-resolution pixels. Foreground discs are magnified 1.15× relative to background discs. |
| **10** | 焦平面附近保持清晰的死区总宽度（归一化深度单位），边界为 C1 平滑过渡。值越大景深越深；`0` 为极薄焦平面。<br>**EN**: Total width of the sharp dead-zone around the focal plane in normalized depth units, with a C1-smooth falloff. Larger values deepen depth of field. |
| **11** | 归一化深度对比度增益（`depth × gain + bias`）。增大可拉开远近层次、让虚化过渡更陡。注意有效范围从 `0` 起（`0` = 深度拉平）。<br>**EN**: Contrast multiplier on normalized depth (`depth × gain + bias`). Minimum is `0` (flattens all depth). |
| **12** | 归一化深度整体偏移，配合 `深度增益` 把外部 Z 通道的分布拉回有效区间。<br>**EN**: Additive offset on normalized depth; pair with `Depth Gain` to remap an external Z-pass. |
| **13** | Petzval 像场弯曲。焦面由平面弯成球面，使画面边缘比中心更早或更晚失焦——老镜头「中心锐、边缘柔」的主要来源。<br>**EN**: Petzval field curvature. Bends the focal surface into a sphere so frame edges fall out of focus earlier or later than the center. |
| **14** | 开启后，模糊前景向邻域扩散覆盖，并在其后方对背景做补全，避免清晰背景「渗」进虚化前景轮廓；关闭时前景仅在自身像素位置模糊。<br>**EN**: When on, blurred foreground spreads over neighboring pixels and the background behind it is inpainted, preventing sharp background bleed along foreground silhouettes. When off, foreground blurs in place. |
| **15** | 深度断崖边缘保护，抑制前后景交界处因跨深度采样产生的光晕与硬边。<br>**EN**: Guards depth discontinuities to suppress halos and hard edges along foreground/background boundaries. |

---

## 4. 分组 2：光圈与叶片（ID 17–29）/ Group 2: Aperture & Iris (ID 17–29)

| ID | 双语 Bilingual | 中文 | English | 类型 Type | 有效范围 Valid | 滑杆 Slider | 默认 Default | 置灰条件 Grayed out when |
|---|---|---|---|---|---|---|---|---|
| 18 | `光圈形状 / Iris Shape` | `光圈形状` | `Aperture Shape` | Popup (7) | — | — | `圆形 Round` (1) | 从不 / Never |
| 19 | `叶片数量 / Blades` | `叶片数量` | `Blade Count` | Int | `3 .. 16` | `3 .. 16` | `6` | `光圈形状 ≠ 多边形 Polygon` |
| 20 | `叶片圆度 / Roundness` | `叶片圆度` | `Blade Roundness` | Float | `0 .. 1` | `0 .. 1` | `0.00` | `光圈形状 ≠ 多边形 Polygon` |
| 21 | `光圈开孔 / Opening` | `光圈开孔` | `Aperture Opening` | Float | `0.1 .. 1.0` | `0.1 .. 1.0` | `0.85` | 从不 / Never |
| 22 | `光圈旋转 / Rotation` | `光圈旋转` | `Aperture Rotation` | Angle | 任意角度（回读钳制 ±36000°） | AE 角度拨盘 | `0.0`° | 从不 / Never |
| 23 | `叶片柔化 / Blade Soft` | `叶片柔化` | `Blade Softness` | Float | `0 .. 0.3` | `0 .. 0.3` | `0.020` | 从不 / Never |
| 24 | `收缩旋转 / Close Twist` | `收缩旋转` | `Rotation on Close` | Float | `−90 .. 90`° | `−90 .. 90`° | `0.0`° | 从不 / Never |
| 25 | `光圈贴图 / Aperture Map` | `光圈贴图` | `Aperture Map Layer` | Layer | 合成内任意图层或 None | — | `None` | `光圈形状 ≠ 外部贴图 Map` |
| 26 | `贴图缩放 / Map Scale` | `贴图缩放` | `Map Scale` | Float | `0.1 .. 3.0` | `0.1 .. 3.0` | `1.00` | `光圈形状 ≠ 外部贴图 Map` |
| 27 | `贴图角度 / Map Angle` | `贴图角度` | `Map Angle` | Angle | 任意角度（回读钳制 ±36000°） | AE 角度拨盘 | `0.0`° | `光圈形状 ≠ 外部贴图 Map` |
| 28 | `变形宽银幕 / Anamorphic` | `变形宽银幕` | `Anamorphic Ratio` | Float | `0.5 .. 2.5` | `0.5 .. 2.5` | `1.00` | 从不 / Never |

| ID | 行为说明 / Behavior |
|---|---|
| **18** | **选项**：`圆形 Round` · `多边形 Polygon` · `心形 Heart` · `星形 Star` · `五瓣花 Flower` · `猫眼 Cat-Eye` · `外部贴图 Map`。所有非对称形状（心形 / 五瓣花 / 猫眼 / 自定义贴图）在**焦前（CoC < 0）自动旋转 180°**，还原真实镜头前后景深瞳孔倒置。<br>**EN**: Pupil shape. Asymmetric shapes (Heart, Flower, Cat-Eye, Custom Map) are automatically flipped 180° for foreground bokeh (CoC < 0), matching real pupil inversion in front of the focal plane. |
| **19** | 多边形光圈叶片数。奇数叶片（5、7、9）在点光源光斑朝向上更有老镜头味道。<br>**EN**: Iris blade count for `多边形 Polygon`. Odd blade counts (5, 7, 9) give classic vintage bokeh orientation. |
| **20** | 叶片弧度：`0` 为笔直叶片（锐利多边形），中间值为弧形叶片，`1` 趋近正圆。<br>**EN**: Blade curvature from straight edges (`0`) through curved blades to a circle (`1`). |
| **21** | 光圈开合比例，`1.0` 为全开。收小后孔径缩小、多边形特征更明显。<br>**EN**: Iris opening fraction; `1.0` is wide open. Smaller values shrink the pupil and sharpen polygonal character. |
| **22** | 光圈整体旋转角度，改变多边形或异形光斑的朝向。实际渲染角度 = `光圈旋转 + 收缩旋转 × (1 − 光圈开孔)`。<br>**EN**: Base pupil rotation. Effective rotation = `Rotation + Rotation on Close × (1 − Aperture Opening)`. |
| **23** | 瞳孔边缘透射羽化程度。`0` 为硬边光斑，增大可模拟球差或衍射造成的柔和边缘。<br>**EN**: Feathers the pupil edge transmission; `0` gives hard-edged discs, higher values mimic spherical/diffraction softening. |
| **24** | 机械光圈收缩时的联动扭转角。给 `光圈开孔` 打关键帧缩小时，光斑会随之自然旋转。<br>**EN**: Couples blade twist to iris closing; animating `Aperture Opening` produces mechanical rotation. |
| **25** | 自定义瞳孔透射贴图（白色透光、黑色遮光，按 `亮度 × Alpha` 采样）。建议用正方形黑底白形预合成并隐藏或设为参考层。未绑定图层时自动回退为 `圆形 Round`。<br>**EN**: Custom pupil transmission layer (white transmits, black blocks; sampled as luminance × alpha). Hide it or set as Guide Layer. Falls back to `圆形 Round` if no layer is bound. |
| **26** | 自定义贴图在归一化瞳孔坐标内的缩放。<br>**EN**: Scales the custom aperture map within the normalized pupil. |
| **27** | 自定义贴图旋转角度（背景光斑朝向；前景光斑在此基础上再翻转 180°）。<br>**EN**: Rotates the custom aperture map (background orientation; foreground is flipped 180° relative to it). |
| **28** | 焦外光斑纵横比。`1.0` 为球面镜头圆形光斑；`> 1`（如 `2.0`）为垂直拉长的经典变形宽银幕椭圆光斑；`< 1` 为横向椭圆。<br>**EN**: Bokeh aspect ratio. `1.0` is spherical; values `> 1` (e.g. `2.0`) give vertically elongated anamorphic ovals; `< 1` stretches horizontally. |

---

## 5. 分组 3：旋焦与像差（ID 30–39）/ Group 3: Swirl & Aberrations (ID 30–39)

本组所有参数均**从不置灰**。

| ID | 双语 Bilingual | 中文 | English | 类型 Type | 有效范围 Valid | 滑杆 Slider | 默认 Default |
|---|---|---|---|---|---|---|---|
| 31 | `旋焦强度 / Swirl` | `旋焦强度` | `Swirl Strength` | Float | `−2 .. 2` | `−2 .. 2` | `0.00` |
| 32 | `彗差 / Coma` | `彗差` | `Coma` | Float | `−50 .. 50` | `−50 .. 50` | `0.0` |
| 33 | `像散 / Astigmatism` | `像散` | `Astigmatism` | Float | `−50 .. 50` | `−50 .. 50` | `0.0` |
| 34 | `口径蚀 / Cat-Eye` | `口径蚀` | `Cat-Eye Vignette` | Float | `0 .. 1` | `0 .. 1` | `0.00` |
| 35 | `焦外色差 / Bokeh CA` | `焦外色差` | `Bokeh CA` | Float | `−2 .. 2` | `−2 .. 2` | `0.00` |
| 36 | `倍率色差 / Lateral CA` | `倍率色差` | `Lateral CA` | Float | `0 .. 20` px | `0 .. 20` px | `0.00` |
| 37 | `镜头畸变 / Distortion` | `镜头畸变` | `Lens Distortion` | Float | `−0.5 .. 0.5` | `−0.5 .. 0.5` | `0.000` |
| 38 | `光学中心 / Optic Center` | `光学中心` | `Optical Center` | Point | 图层内任意像素（归一化 `0 .. 1`） | — | 图层中心 `(50%, 50%)` |

| ID | 行为说明 / Behavior |
|---|---|
| **31** | Petzval 旋焦（随离轴半径约 `r²` 增长）。边缘焦外光斑沿环绕光学中心的切线拉长并产生涡旋扭转，正负号控制旋转方向。<br>**EN**: Petzval swirl (grows ~`r²` off-axis). Stretches peripheral bokeh tangentially around Optical Center with a vortex twist; sign sets direction. |
| **32** | 离轴彗差（随 `r` 增长）。边缘光斑亮度偏向一侧并拖出彗尾，正负号反转彗尾方向。<br>**EN**: Off-axis coma (grows ~`r`). Skews peripheral bokeh into an asymmetric comet tail; sign flips tail direction. |
| **33** | 像散（随 `r²` 增长，面积守恒）。矢状面与子午面焦点分离，边缘光斑沿单轴拉长；正负号使长轴旋转 90°。<br>**EN**: Astigmatism (grows ~`r²`, area-preserving). Splits sagittal and tangential focus, stretching off-axis discs along one axis; flipping the sign rotates the long axis by 90°. |
| **34** | 机械渐晕 / 口径蚀（随 `r²` 增长）。镜筒遮挡斜射光线，使四角光斑被削成柠檬状「猫眼」并伴随亮度衰减。<br>**EN**: Mechanical vignetting (grows ~`r²`). The lens barrel clips oblique pupils into lemon-shaped cat-eyes with brightness falloff toward the corners. |
| **35** | 轴向（焦外）色差。RGB 三通道使用略微不同的弥散圆缩放：正值时焦前光斑偏品红/红边、焦后偏绿/青边，负值反转。<br>**EN**: Longitudinal chromatic aberration via per-channel CoC scaling. Positive values tint foreground fringes magenta/red and background fringes green/cyan; negative inverts. |
| **36** | 横向 / 倍率色差（全分辨率像素，随后期镜头形变一起施加）。RGB 通道绕光学中心按不同比例径向缩放，高对比边缘出现红/青色边。<br>**EN**: Transverse chromatic aberration (full-res pixels, applied in the post lens-warp pass). Radially scales RGB channels around Optical Center, producing red/cyan fringes on high-contrast edges. |
| **37** | 径向几何畸变，绕光学中心施加。负值为桶形畸变（广角感），正值为枕形畸变（长焦感）。<br>**EN**: Radial geometric distortion around Optical Center. Negative = barrel, positive = pincushion. |
| **38** | 镜头光轴在画面中的位置。旋焦、像散、口径蚀、径向深度、镜头畸变、倍率色差与非对称对焦呼吸的构图漂移均围绕此点计算。可直接拖动合成窗口中的十字点对准主体。<br>**EN**: Optical axis position. Swirl, astigmatism, cat-eye, radial depth, distortion, lateral CA, and asymmetric breathing drift are all computed around this point. Drag the crosshair onto your subject. |

---

## 6. 分组 4：对焦呼吸（ID 40–47）/ Group 4: Focus Breathing (ID 40–47)

| ID | 双语 Bilingual | 中文 | English | 类型 Type | 有效范围 Valid | 滑杆 Slider | 默认 Default | 置灰条件 Grayed out when |
|---|---|---|---|---|---|---|---|---|
| 41 | `启用呼吸 / Enable Breath` | `启用对焦呼吸` | `Enable Breathing` | Checkbox | On / Off | — | `Off` | 从不 / Never |
| 42 | `呼吸强度 / Breath Amt` | `呼吸强度` | `Breathing Amount` | Float | `−1 .. 1` | `−1 .. 1` | `0.35` | `启用对焦呼吸 = Off` |
| 43 | `水平呼吸 / Breath X` | `水平呼吸` | `Breathing X` | Float | `−1 .. 1` | `−1 .. 1` | `1.00` | `启用对焦呼吸 = Off` |
| 44 | `垂直呼吸 / Breath Y` | `垂直呼吸` | `Breathing Y` | Float | `−1 .. 1` | `−1 .. 1` | `1.00` | `启用对焦呼吸 = Off` |
| 45 | `近焦基准 / Near Ref(m)` | `近焦基准 (m)` | `Near Ref (m)` | Float | `0.01 .. 100` m | `0.1 .. 10` m | `0.85` m | `启用对焦呼吸 = Off` **且** `深度模式 ≠ Linear 米制` |
| 46 | `远焦基准 / Far Ref(m)` | `远焦基准 (m)` | `Far Ref (m)` | Float | `0.1 .. 10000` m | `1 .. 100` m | `8.00` m | `启用对焦呼吸 = Off` **且** `深度模式 ≠ Linear 米制` |

| ID | 行为说明 / Behavior |
|---|---|
| **41** | 对焦呼吸总开关。关闭时该阶段为恒等变换（零开销），但 `近焦基准`/`远焦基准` 在 `Linear 米制` 模式下仍可用于深度映射。<br>**EN**: Master switch. When off, the breathing pass is an identity transform; `Near Ref` / `Far Ref` remain active for depth mapping in `Linear 米制` mode. |
| **42** | 视场缩放强度。焦点从远焦基准移到近焦基准时（smoothstep 缓动），缩放系数为 `1 + amount × t × X/Y × 0.25`（钳制在 `0.5 .. 2.5`）。正值在推近时画面轻微放大（视场收窄），负值相反；在远焦端严格回到原始构图。<br>**EN**: FOV scale strength. As focus pulls from Far Ref to Near Ref (smoothstep-eased), scale = `1 + amount × t × X/Y × 0.25`, clamped to `0.5 .. 2.5`. Positive values zoom in slightly at near focus; framing is exact at far focus. |
| **43 / 44** | 水平与垂直方向的呼吸倍率。均为 `1.0` 时各向同性；把 `Y` 调小（如 `0.2`）可模拟变形宽银幕以水平为主的非对称呼吸（当光学中心偏离画面中心时会产生轻微构图漂移）。<br>**EN**: Horizontal and vertical breathing multipliers. `1.0 / 1.0` is isotropic; lowering `Y` (e.g. `0.2`) gives anamorphic-style horizontal breathing (with slight framing drift when Optical Center is off-center). |
| **45** | 近焦参考距离：呼吸达到最大（`t = 1`），同时也是 `Linear 米制` 深度映射的近端（内部最小钳制 `0.01` m）。<br>**EN**: Near reference distance where breathing peaks (`t = 1`) and where `Linear 米制` depth mapping begins (internally floored at `0.01` m). |
| **46** | 远焦参考距离：呼吸归零（`t = 0`），同时也是 `Linear 米制` 深度映射的远端（与近端最小跨度 `0.1` m）。<br>**EN**: Far reference distance where breathing vanishes (`t = 0`) and where `Linear 米制` depth mapping ends (minimum span `0.1` m from Near Ref). |

---

## 7. 分组 5：光斑与质感（ID 48–62）/ Group 5: Bokeh & Finish (ID 48–62)

| ID | 双语 Bilingual | 中文 | English | 类型 Type | 有效范围 Valid | 滑杆 Slider | 默认 Default | 置灰条件 Grayed out when |
|---|---|---|---|---|---|---|---|---|
| 49 | `高光增益 / Highlight` | `高光增益` | `Highlight Gain` | Float | `0 .. 8` | `0 .. 8` | `1.50` | 从不 / Never |
| 50 | `边缘亮环 / Rim Light` | `边缘亮环` | `Rim Intensity` | Float | `0 .. 3` | `0 .. 3` | `0.40` | 从不 / Never |
| 51 | `亮环宽度 / Rim Width` | `亮环宽度` | `Rim Width` | Float | `0.01 .. 0.4` | `0.01 .. 0.4` | `0.115` | `边缘亮环 ≤ 0.001` |
| 52 | `前后焦反转 / Impression` | `前后焦反转` | `Front/Back Impression` | Float | `−1 .. 1` | `−1 .. 1` | `0.00` | 从不 / Never |
| 53 | `洋葱圈 / Onion Rings` | `洋葱圈` | `Onion Rings` | Float | `0 .. 1` | `0 .. 1` | `0.00` | 从不 / Never |
| 54 | `圈数 / Ring Count` | `洋葱圈数` | `Ring Count` | Int | `2 .. 32` | `2 .. 32` | `11` | `洋葱圈 ≤ 0.001` |
| 55 | `边缘形变 / Deakinizer` | `边缘形变` | `Deakinizer` | Float | `0 .. 1` | `0 .. 1` | `0.00` | 从不 / Never |
| 56 | `弧形光纹 / Arcs` | `弧形光纹` | `Arcs Intensity` | Float | `0 .. 1` | `0 .. 1` | `0.00` | 从不 / Never |
| 57 | `光纹色彩 / Arcs Color` | `光纹色彩` | `Arcs Color` | Color (RGB) | 每通道 `0 .. 255` | — | RGB `(166, 224, 255)` `#A6E0FF` | `弧形光纹 ≤ 0.001` |
| 58 | `彩色光环 / Ring Glow` | `彩色光环` | `Ring Glow` | Float | `0 .. 1` | `0 .. 1` | `0.00` | 从不 / Never |
| 59 | `高光柔光 / Bloom` | `高光柔光` | `Bloom Amount` | Float | `0 .. 1` | `0 .. 1` | `0.15` | 从不 / Never |
| 60 | `柔光阈值 / Threshold` | `柔光阈值` | `Bloom Threshold` | Float | `0 .. 4` | `0 .. 4` | `0.80` | `高光柔光 ≤ 0.001` |
| 61 | `柔光色温 / Warmth` | `柔光色温` | `Bloom Warmth` | Float | `−1 .. 1` | `−1 .. 1` | `0.00` | `高光柔光 ≤ 0.001` |

| ID | 行为说明 / Behavior |
|---|---|
| **49** | 在光斑收集前提升高亮镜面像素的能量。在 **32-bpc** 工程中配合 `> 1.0` 的超白高光，可让小点光源绽放出明亮通透的焦外光斑。<br>**EN**: Boosts specular highlight energy before the bokeh gather. Best in 32-bpc comps where super-white (`> 1.0`) highlights survive. |
| **50** | 光斑外缘「肥皂泡」亮环强度，模拟欠校正球差或折返镜头在瞳孔边缘的能量聚集。<br>**EN**: Soap-bubble rim brightness at the disc perimeter, mimicking under-corrected spherical aberration or mirror lenses. |
| **51** | 边缘亮环在归一化瞳孔半径上的厚度。<br>**EN**: Radial thickness of the rim in normalized pupil units. |
| **52** | 球差导致的前后景光斑能量分布反转：真实镜头焦前与焦后的「中心实/边缘亮」分布天然相反，此参数控制并翻转该差异。<br>**EN**: Inverts center-vs-edge energy distribution between foreground and background discs, as real spherical aberration does. |
| **53** | 非球面镜片研磨纹路造成的同心「洋葱圈」纹理强度，在现代高解析镜头的大光斑内部尤为明显。<br>**EN**: Concentric onion-ring texture from molded aspherical elements. |
| **54** | 洋葱圈同心环数量。<br>**EN**: Number of concentric onion rings across the pupil. |
| **55** | 外围焦外涂抹拉伸（致敬 Roger Deakins 常用的复古镜头边缘附件），画面中心保持干净，仅拉伸外围焦外。<br>**EN**: Peripheral bokeh smear inspired by Roger Deakins' vintage edge attachments; keeps the center clean while stretching peripheral bokeh. |
| **56** | 镜片组内反射弧形眩光强度，常见于变形宽银幕与复古镀膜镜头的逆光氛围。<br>**EN**: Internal lens-element reflection arcs, characteristic of anamorphic and vintage coatings. |
| **57** | 弧形光纹的染色（AE 色板默认 `#A6E0FF` 浅青蓝；`Anamorphic 宽银幕` 预设写入 `(0.35, 0.72, 1.00)`）。<br>**EN**: Tint of the reflection arcs (AE swatch defaults to pale cyan `#A6E0FF`; the Anamorphic preset writes `(0.35, 0.72, 1.00)`). |
| **58** | 创意彩虹 / 色散光环强度，在焦外区域叠加光谱色环。<br>**EN**: Creative chromatic ring glow layered over out-of-focus regions. |
| **59** | 超过阈值的高光向周围扩散的柔光强度（2× 下采样 + 可分离高斯模糊，HDR 安全滤色混合），模拟镀膜散射或黑柔滤镜。<br>**EN**: Highlight diffusion strength (2× downsample + separable Gaussian, HDR-safe screen blend), emulating coating scatter or diffusion filters. |
| **60** | 触发柔光的亮度阈值。32-bpc HDR 工程中设为 `> 1.0`（如 `1.2`）可仅让超白高光起柔。<br>**EN**: Luminance threshold for bloom. Set `> 1.0` in 32-bpc HDR comps to affect only super-white highlights. |
| **61** | 柔光色温偏移：负值偏冷蓝，正值偏暖金。<br>**EN**: Bloom color temperature: negative = cool, positive = warm. |

---

## 8. 分组 6：画质与显示（ID 63–67）/ Group 6: Quality & Display (ID 63–67)

本组所有参数均**从不置灰**。

| ID | 双语 Bilingual | 中文 | English | 类型 Type | 有效范围 Valid | 滑杆 Slider | 默认 Default |
|---|---|---|---|---|---|---|---|
| 64 | `采样精度 / Quality` | `采样精度` | `Sampling Quality` | Popup (4) | — | — | `预览 Preview 96` (2) |
| 65 | `显示模式 / Display` | `显示模式` | `Display Mode` | Popup (4) | — | — | `最终成像 Beauty` (1) |
| 66 | `效果混合 / Mix %` | `效果混合` | `Mix %` | Float (%) | `0 .. 100` % | `0 .. 100` % | `100.0` % |

| ID | 行为说明 / Behavior |
|---|---|
| **64** | **选项与光圈采样数**：`草稿 Draft 32`（32，拖动时间轴粗调）· `预览 Preview 96`（96，日常调参）· `标准 Standard 256`（256，审片与中等输出）· `最终 Final 768`（768，大半径/高增益成片，消除光斑内部颗粒）。<br>**EN**: Aperture sample counts: `草稿 Draft 32` (scrubbing), `预览 Preview 96` (look-dev), `标准 Standard 256` (review), `最终 Final 768` (final render; removes sampling grain at large radii / high gain). |
| **65** | **选项**：`最终成像 Beauty`（完整光学输出）· `深度图 Depth`（归一化深度，`0` 近 → `1` 远）· `弥散圆 CoC`（有符号弥散圆：前景 `< 0`、清晰 `0`、背景 `> 0`）· `光圈预览 Aperture`（当前瞳孔形状缩略图）。三个诊断视图**不受 `效果混合` 影响**。<br>**EN**: `最终成像 Beauty`, `深度图 Depth` (normalized `0` near → `1` far), `弥散圆 CoC` (signed CoC: foreground `< 0`, sharp `0`, background `> 0`), `光圈预览 Aperture` (pupil thumbnail). Diagnostic views bypass `Mix %`. |
| **66** | 效果输出与原图的混合百分比。`0%` 直接旁通为原图。<br>**EN**: Blends processed output with the original input. `0%` bypasses to the untouched source. |

---

## 9. 动态置灰规则总表 / Dynamic UI Graying Rules

以下规则逐条对应 `aliris_ui::isParamDisabled()`（`src/ae/bilingual_ui.cpp`）。旋钮变灰表示在当前设置下修改它不会改变渲染结果，属于正常的上下文联动。

Each rule matches `aliris_ui::isParamDisabled()` in `src/ae/bilingual_ui.cpp`. A grayed control cannot change the current frame.

| 参数 / Parameter (ID) | 置灰条件 / Grayed out when | 可编辑条件 / Enabled when |
|---|---|---|
| `深度图层 / Depth Layer` (5) | `深度来源 ≠ 外部深度层 Depth Layer` | `深度来源 = 外部深度层 Depth Layer` |
| `对焦距离 / Focus Dist` (7) | `深度模式 ≠ Linear 米制` | `深度模式 = Linear 米制` |
| `焦点位置 / Rack Focus` (8) | `深度模式 = Linear 米制` | `深度模式 ≠ Linear 米制` |
| `叶片数量 / Blades` (19)、`叶片圆度 / Roundness` (20) | `光圈形状 ≠ 多边形 Polygon` | `光圈形状 = 多边形 Polygon` |
| `光圈贴图 / Aperture Map` (25)、`贴图缩放 / Map Scale` (26)、`贴图角度 / Map Angle` (27) | `光圈形状 ≠ 外部贴图 Map` | `光圈形状 = 外部贴图 Map` |
| `呼吸强度 / Breath Amt` (42)、`水平呼吸 / Breath X` (43)、`垂直呼吸 / Breath Y` (44) | `启用对焦呼吸 = Off` | `启用对焦呼吸 = On` |
| `近焦基准 / Near Ref(m)` (45)、`远焦基准 / Far Ref(m)` (46) | `启用对焦呼吸 = Off` **且** `深度模式 ≠ Linear 米制` | `启用对焦呼吸 = On` **或** `深度模式 = Linear 米制` |
| `亮环宽度 / Rim Width` (51) | `边缘亮环 ≤ 0.001` | `边缘亮环 > 0.001` |
| `圈数 / Ring Count` (54) | `洋葱圈 ≤ 0.001` | `洋葱圈 > 0.001` |
| `光纹色彩 / Arcs Color` (57) | `弧形光纹 ≤ 0.001` | `弧形光纹 > 0.001` |
| `柔光阈值 / Threshold` (60)、`柔光色温 / Warmth` (61) | `高光柔光 ≤ 0.001` | `高光柔光 > 0.001` |

> **注意**：`深度模式 / Depth Mode` (6) 对**所有**深度来源保持可编辑——`NegativeZ` 会反转任意来源，`Linear 米制` 会为任意来源切换到米制焦平面。其余未列出的参数均从不置灰。
>
> `Depth Mode` (6) stays enabled for every depth source (`NegativeZ` inverts any source; `Linear 米制` switches any source to meter-based focus). All unlisted parameters are never grayed out.

---

## 10. 五套实战配方 / Five Practical Recipes

以下数值均在插件有效范围内，可直接作为起点按素材微调。
All values lie inside the plugin's valid ranges; treat them as starting points.

### 配方 1：Petzval 人像旋焦 / Petzval Portrait Swirl

复古匹兹伐人像镜：中心锐利、边缘绕主体旋转的涡旋散景与肥皂泡亮边。
Vintage Petzval portrait: sharp center, bokeh swirling around the subject, bright soap-bubble rims.

| 参数 / Parameter | 值 / Value |
|---|---|
| `镜头预设 / Lens Preset` (2) | `Petzval 85 旋焦` |
| `深度来源 / Depth Source` (4) | `自动景深 Auto`（有 Z 通道时改 `外部深度层 Depth Layer`） |
| `焦点位置 / Rack Focus` (8) | `0.35` |
| `清晰范围 / Focus Band` (10) | `0.04` |
| `虚化半径 / Blur Radius` (9) | `36` px |
| `旋焦强度 / Swirl` (31) | `1.35` |
| `口径蚀 / Cat-Eye` (34) | `0.55` |
| `边缘亮环 / Rim Light` (50) / `亮环宽度 / Rim Width` (51) | `0.85` / `0.12` |
| `边缘形变 / Deakinizer` (55) | `0.35` |
| `光学中心 / Optic Center` (38) | 拖到人物面部 / Drag onto the subject's face |

### 配方 2：变形宽银幕科幻 / Anamorphic Sci-Fi

2× 变形宽银幕夜景：竖向椭圆光斑、冷蓝内反射弧光、像散与非对称水平呼吸。
2× anamorphic night exteriors: vertical oval bokeh, cool-blue reflection arcs, astigmatism, horizontal-dominant breathing.

| 参数 / Parameter | 值 / Value |
|---|---|
| `镜头预设 / Lens Preset` (2) | `Anamorphic 宽银幕` |
| `虚化半径 / Blur Radius` (9) | `32` px |
| `变形宽银幕 / Anamorphic` (28) | `2.00` |
| `像散 / Astigmatism` (33) | `14.0` |
| `焦外色差 / Bokeh CA` (35) / `倍率色差 / Lateral CA` (36) | `0.45` / `2.5` px |
| `弧形光纹 / Arcs` (56) / `光纹色彩 / Arcs Color` (57) | `0.45` / `#59B8FF`（RGB `89, 184, 255`） |
| `高光增益 / Highlight` (49) | `2.5`（建议 32-bpc / 32-bpc recommended） |
| `启用对焦呼吸 / Enable Breathing` (41) | `On`，`呼吸强度 (42) = 0.40`，`水平/垂直 (43/44) = 1.00 / 0.25` |

### 配方 3：复古 Helios 老镜头 / Vintage Helios

苏联 Helios 风格：5 叶片直边光圈、明显彗差与旋焦、洋葱圈与色散边。
Soviet Helios character: 5 straight blades, pronounced coma and swirl, onion rings, chromatic fringing.

| 参数 / Parameter | 值 / Value |
|---|---|
| `镜头预设 / Lens Preset` (2) | `Vintage 35 复古` |
| `光圈形状 / Iris Shape` (18) / `叶片数量` (19) / `叶片圆度` (20) | `多边形 Polygon` / `5` / `0.15` |
| `光圈开孔 / Opening` (21) / `收缩旋转 / Close Twist` (24) | `0.80` / `25`° |
| `旋焦强度 / Swirl` (31) / `彗差 / Coma` (32) / `像散` (33) | `0.85` / `18.0` / `−10.0` |
| `焦外色差 / Bokeh CA` (35) | `0.60` |
| `边缘亮环 / Rim Light` (50) / `洋葱圈` (53) / `圈数` (54) | `0.95` / `0.30` / `11` |
| `镜头畸变 / Distortion` (37) | `−0.05`（轻微桶形 / slight barrel） |

### 配方 4：梦幻高光柔光 / Dreamy Bloom

MV / 婚礼 / 广告质感：大半径柔边光斑、超白高光暖色溢光。
MV / wedding / commercial look: large soft-edged discs with warm super-white halation.

| 参数 / Parameter | 值 / Value |
|---|---|
| `镜头预设 / Lens Preset` (2) | `DoubleGauss 50 标准`（切走再切回以载入完整预设 / switch away and back to load full preset） |
| 项目色深 / Project bit depth | **32 bpc**（保留 `> 1.0` 高光 / preserves `> 1.0` highlights） |
| `虚化半径 / Blur Radius` (9) | `45` px |
| `叶片柔化 / Blade Soft` (23) | `0.15` |
| `高光增益 / Highlight` (49) | `3.0` |
| `高光柔光 / Bloom` (59) / `柔光阈值` (60) / `柔光色温` (61) | `0.45` / `1.10` / `0.35` |
| `边缘亮环 / Rim Light` (50) | `0.20` |
| `采样精度 / Quality` (64) | `标准 Standard 256`（成片用 `最终 Final 768`） |

### 配方 5：现代干净定焦 / Clean Modern Prime

现代电影定焦：克制的圆光斑、几乎无像差，只做自然景深分离。
Modern cinema prime: restrained round bokeh, minimal aberration, natural subject separation.

| 参数 / Parameter | 值 / Value |
|---|---|
| `镜头预设 / Lens Preset` (2) | `Custom 自定义` |
| `光圈形状 / Iris Shape` (18) | `圆形 Round` |
| `虚化半径 / Blur Radius` (9) | `20` px |
| `清晰范围 / Focus Band` (10) | `0.05` |
| `前景扩散 / Spread FG` (14) / `边缘保护 / Protect Edge` (15) | `On` / `On` |
| `旋焦 / 彗差 / 像散 / 口径蚀` (31–34) | 全部 `0` / all `0` |
| `焦外色差 / Bokeh CA` (35) / `倍率色差 / Lateral CA` (36) | `0.05` / `0.4` px |
| `高光增益 / Highlight` (49) / `边缘亮环` (50) | `1.2` / `0.15` |
| `洋葱圈` (53) / `边缘形变` (55) / `弧形光纹` (56) / `彩色光环` (58) | 全部 `0` / all `0` |
| `高光柔光 / Bloom` (59) / `柔光阈值` (60) | `0.10` / `1.00` |

---

## 11. 参数 ID 总表（0–67）/ Full Param ID Index (0–67)

| ID | 枚举名 / Enum (`ParamID`) | 双语名称 / Bilingual Name |
|---|---|---|
| 0 | `PARAM_INPUT` | 隐式输入图层 / Implicit input layer |
| 1 | `PARAM_UI_LANGUAGE` | `界面语言 / UI Language` |
| 2 | `PARAM_LENS_PRESET` | `镜头预设 / Lens Preset` |
| 3 | `PARAM_GRP_LENS_START` | ▶ `镜头与对焦 / Lens & Focus` |
| 4 | `PARAM_DEPTH_SOURCE` | `深度来源 / Depth Source` |
| 5 | `PARAM_DEPTH_LAYER` | `深度图层 / Depth Layer` |
| 6 | `PARAM_DEPTH_MODE` | `深度模式 / Depth Mode` |
| 7 | `PARAM_FOCUS_DISTANCE` | `对焦距离 / Focus Dist` |
| 8 | `PARAM_RACK_FOCUS` | `焦点位置 / Rack Focus` |
| 9 | `PARAM_BLUR_RADIUS` | `虚化半径 / Blur Radius` |
| 10 | `PARAM_FOCUS_BAND` | `清晰范围 / Focus Band` |
| 11 | `PARAM_DEPTH_GAIN` | `深度增益 / Depth Gain` |
| 12 | `PARAM_DEPTH_BIAS` | `深度偏移 / Depth Bias` |
| 13 | `PARAM_FIELD_CURVATURE` | `像场弯曲 / Field Curve` |
| 14 | `PARAM_SPREAD_FOREGROUND` | `前景扩散 / Spread FG` |
| 15 | `PARAM_PROTECT_EDGES` | `边缘保护 / Protect Edge` |
| 16 | `PARAM_GRP_LENS_END` | ◀ *(分组结束 / group end)* |
| 17 | `PARAM_GRP_IRIS_START` | ▶ `光圈与叶片 / Aperture` |
| 18 | `PARAM_APERTURE_SHAPE` | `光圈形状 / Iris Shape` |
| 19 | `PARAM_BLADES` | `叶片数量 / Blades` |
| 20 | `PARAM_ROUNDNESS` | `叶片圆度 / Roundness` |
| 21 | `PARAM_BLADE_OPENING` | `光圈开孔 / Opening` |
| 22 | `PARAM_ROTATION` | `光圈旋转 / Rotation` |
| 23 | `PARAM_BLADE_SOFTNESS` | `叶片柔化 / Blade Soft` |
| 24 | `PARAM_ROTATION_ON_CLOSE` | `收缩旋转 / Close Twist` |
| 25 | `PARAM_APERTURE_MAP_LAYER` | `光圈贴图 / Aperture Map` |
| 26 | `PARAM_MAP_SCALE` | `贴图缩放 / Map Scale` |
| 27 | `PARAM_MAP_ANGLE` | `贴图角度 / Map Angle` |
| 28 | `PARAM_ANAMORPHIC_RATIO` | `变形宽银幕 / Anamorphic` |
| 29 | `PARAM_GRP_IRIS_END` | ◀ *(分组结束 / group end)* |
| 30 | `PARAM_GRP_ABERRATION_START` | ▶ `旋焦与像差 / Aberration` |
| 31 | `PARAM_SWIRL` | `旋焦强度 / Swirl` |
| 32 | `PARAM_COMA` | `彗差 / Coma` |
| 33 | `PARAM_ASTIGMATISM` | `像散 / Astigmatism` |
| 34 | `PARAM_CATEYE_VIGNETTE` | `口径蚀 / Cat-Eye` |
| 35 | `PARAM_BOKEH_CA` | `焦外色差 / Bokeh CA` |
| 36 | `PARAM_LATERAL_CA` | `倍率色差 / Lateral CA` |
| 37 | `PARAM_LENS_DISTORTION` | `镜头畸变 / Distortion` |
| 38 | `PARAM_OPTIC_CENTER` | `光学中心 / Optic Center` |
| 39 | `PARAM_GRP_ABERRATION_END` | ◀ *(分组结束 / group end)* |
| 40 | `PARAM_GRP_BREATHING_START` | ▶ `对焦呼吸 / Breathing` |
| 41 | `PARAM_BREATHING_ENABLE` | `启用呼吸 / Enable Breath` |
| 42 | `PARAM_BREATHING_AMOUNT` | `呼吸强度 / Breath Amt` |
| 43 | `PARAM_BREATHING_X` | `水平呼吸 / Breath X` |
| 44 | `PARAM_BREATHING_Y` | `垂直呼吸 / Breath Y` |
| 45 | `PARAM_FOCUS_NEAR_M` | `近焦基准 / Near Ref(m)` |
| 46 | `PARAM_FOCUS_FAR_M` | `远焦基准 / Far Ref(m)` |
| 47 | `PARAM_GRP_BREATHING_END` | ◀ *(分组结束 / group end)* |
| 48 | `PARAM_GRP_FINISH_START` | ▶ `光斑与质感 / Bokeh Finish` |
| 49 | `PARAM_HIGHLIGHT_GAIN` | `高光增益 / Highlight` |
| 50 | `PARAM_RIM_INTENSITY` | `边缘亮环 / Rim Light` |
| 51 | `PARAM_RIM_WIDTH` | `亮环宽度 / Rim Width` |
| 52 | `PARAM_IMPRESSION` | `前后焦反转 / Impression` |
| 53 | `PARAM_ONION_RINGS` | `洋葱圈 / Onion Rings` |
| 54 | `PARAM_RING_COUNT` | `圈数 / Ring Count` |
| 55 | `PARAM_DEAKINIZER` | `边缘形变 / Deakinizer` |
| 56 | `PARAM_ARCS_INTENSITY` | `弧形光纹 / Arcs` |
| 57 | `PARAM_ARCS_COLOR` | `光纹色彩 / Arcs Color` |
| 58 | `PARAM_RING_GLOW` | `彩色光环 / Ring Glow` |
| 59 | `PARAM_BLOOM_AMOUNT` | `高光柔光 / Bloom` |
| 60 | `PARAM_BLOOM_THRESHOLD` | `柔光阈值 / Threshold` |
| 61 | `PARAM_BLOOM_WARMTH` | `柔光色温 / Warmth` |
| 62 | `PARAM_GRP_FINISH_END` | ◀ *(分组结束 / group end)* |
| 63 | `PARAM_GRP_QUALITY_START` | ▶ `画质与显示 / Quality` |
| 64 | `PARAM_QUALITY` | `采样精度 / Quality` |
| 65 | `PARAM_DISPLAY_MODE` | `显示模式 / Display` |
| 66 | `PARAM_MIX` | `效果混合 / Mix %` |
| 67 | `PARAM_GRP_QUALITY_END` | ◀ *(分组结束 / group end)* |

---

*相关文档 / See also*: [README.md](../README.md) · [README.zh-CN.md](../README.zh-CN.md) · [安装与卸载 / Installation](INSTALL.md)
