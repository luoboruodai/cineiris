# KinoLens 完整参数手册 / Complete Parameter Reference

> **KinoLens 电影光学镜头 v2.0.0** — Adobe After Effects 电影光学镜头与景深插件
> AE 效果匹配名 / Effect matchName: `KinoLens_CinemaLens` · Bundle ID: `com.luoboruodai.kinolens`

本手册列出 KinoLens v2.0.0 在 After Effects「效果控件（Effect Controls）」中注册的**全部 89 个显式参数注册项**（ID `1`–`89`；数组上界 `PARAM_COUNT = 90`，含 `params[0]` 隐式输入），所有名称、类型、数值范围、默认值与置灰条件均逐条核对自源码。v1 的 ID `1`–`67`（类型、磁盘 ID、顺序）保持不变。

This manual documents **all 89 explicit parameter registrations** (IDs `1`–`89`; array bound `PARAM_COUNT = 90`, plus `params[0]` implicit input) for KinoLens v2.0.0. IDs `1`–`67` keep their v1 types, disk IDs, and order.

> **v1 工程迁移提示 / v1 project migration:** v2 的 matchName 改为 `KinoLens_CinemaLens`（v1 为 `CineIris_OpticalDoF`）。仅靠不变的磁盘 ID **不会**把旧工程中的 CineIris 实例自动改接到 KinoLens。打开旧工程时仍需保留 `CineIris.plugin`；如需使用 v2，请手动在新图层/原图层上重新施加 `KinoLens 电影光学镜头` 并迁移参数与关键帧。

### 事实来源 / Sources of Truth

| 内容 / Content | 文件 / File |
|---|---|
| 参数 ID 顺序、弹出菜单选项、采样档位、镜头预设数值 / Param IDs, popup strings, sample counts, preset values | `src/core/iris_param_spec.h` |
| `IrisParams` 字段默认值 / Struct defaults | `src/core/iris_types.h` |
| AE 注册的有效范围、滑杆范围、小数位、回读钳制 / AE valid & slider ranges, precision, read-back clamps | `src/ae/ae_params.h` (`registerIrisParams`, `readIrisParamsFromAE`) |
| 三语参数名（`kParamNames`）与动态置灰规则（`isParamDisabled`） / Trilingual names & graying rules | `src/ae/bilingual_ui.cpp` |
| 光学行为 / Optical behavior | `src/core/depth_focus.cpp`, `aperture_iris.cpp`, `aberrations.cpp`, `breathing.cpp`, `bokeh_finish.cpp`, `gather_uniform.cpp`, `lens_optics.cpp`, `film_finish.cpp`, `render_pipeline.cpp` |

### 列说明 / Column Legend

- **有效范围 / Valid**：AE 允许输入的完整数值区间（可直接在数值框键入超出滑杆范围的值），同时也是回读时的钳制区间。 / The full range AE accepts in the numeric field, also used as the read-back clamp.
- **滑杆范围 / Slider**：拖动效果控件面板滑杆时覆盖的区间。 / The range covered by dragging the slider.
- **置灰条件 / Grayed out when**：来自 `aliris_ui::isParamDisabled()`。条件成立时参数变灰不可编辑——此时保留数值与关键帧但不影响当前帧。 / From `aliris_ui::isParamDisabled()`. A grayed control retains its value/keyframes but cannot affect the current frame. NaN 驱动值不会启用子控件（判定写作 `!(x > 阈值)`）。
- **v2 Beauty 前置条件 / Beauty prerequisite for v2 controls**：ID `69`–`76` 与 `79`–`88` 的每个数值控件都要求 `显示模式 = 最终成像 Beauty`（非 Beauty 时全部置灰）；分组主题 `68` 与 `78` 在任何显示模式下都可导航。 / Every new value control additionally requires Beauty; topics 68 and 78 stay navigable.
- **分辨率无关 / Resolution-independent**：`虚化半径 (9)`、`倍率色差 (36)`、v2 的 `光晕半径 (80)` 与 `颗粒大小 (82)` 以全分辨率像素为单位，由宿主桥接按下采样 X 缩放一次（下限 0.25 缓冲像素）。v2 非均匀分辨率几何使用有效像素宽高比 `PAR * dsY / dsX`，等比下采样时保持 PAR 不变。 / IDs `9`, `36`, `80`, and `82` are full-resolution pixel values scaled once by downsample X (0.25 buffer-px floor). v2 geometry uses effective display aspect `PAR*dsY/dsX`; equal downsampling leaves PAR unchanged.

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
9. [分组 7：电影光学（ID 68–77）/ Cinema Optics](#9-分组-7电影光学id-6877--group-7-cinema-optics-id-6877)
10. [分组 8：胶片与画幅（ID 78–89）/ Film & Framing](#10-分组-8胶片与画幅id-7889--group-8-film--framing-id-7889)
11. [动态置灰规则总表 / Dynamic UI Graying Rules](#11-动态置灰规则总表--dynamic-ui-graying-rules)
12. [七套实战配方 / Seven Practical Recipes](#12-七套实战配方--seven-practical-recipes)
13. [参数 ID 总表（0–89）/ Full Param ID Index](#13-参数-id-总表089--full-param-id-index-089)

---

## 1. 参数 ID、三语界面与镜头预设 / Param IDs, Trilingual UI & Lens Presets

### 1.1 参数 ID 契约 / Param ID Contract

- `params[0]`（`PARAM_INPUT = 0`）恒为 AE 隐式输入图层（调整图层时为下方所有可见图层的合成结果）。
- 73 个数值/颜色/弹窗控件与 8 个分组主题（Topic Start）+ 8 个分组结束（Group End）共 **89 个显式注册项**占用 ID `1`–`89`，数组上界 `PARAM_COUNT = 90`（另有 `params[0]` 隐式输入）。非空名称共 81 个（73 个控件 + 8 个主题）。
- ID **永久稳定**：`1`–`67` 的类型、磁盘 ID 与顺序与 v1 完全一致；v2 只在末尾追加 `68`–`89`，其中 `67` 仍是画质分组的 Group End。
- 8 个可折叠分组各由一对 `PARAM_GRP_*_START` / `PARAM_GRP_*_END` 包裹；分组结束标记不显示名称（`∅` 空字符串）。
- 效果匹配名为 `KinoLens_CinemaLens`，工程文件按匹配名 + 数字参数 ID 关联效果，与界面语言无关。v1 匹配名 `CineIris_OpticalDoF` 的旧实例不会自动改接到新匹配名。

`params[0]` is AE's implicit input layer. There are 73 value/color/popup controls, 8 topic starts, and 8 group ends = **89 explicit registrations** across IDs `1`–`89` (`PARAM_COUNT = 90` array bound; 81 non-empty names). IDs `1`–`67` keep their exact v1 types, disk IDs, and order; v2 only appends IDs `68`–`89` (`67` remains the Quality group end). The matchName is `KinoLens_CinemaLens`, independent of UI language; v1 instances bound to `CineIris_OpticalDoF` do not relink automatically.

### 1.2 三语界面 / Trilingual UI

`界面语言 / UI Language` (ID 1) 实时刷新所有参数名与分组标题（受 AE `PF_MAX_EFFECT_PARAM_NAME_LEN = 31` 字节限制，双语模式采用紧凑缩写）：

| 选项 / Option | 值 | 效果控件显示 / Effect Controls Display |
|---|---|---|
| `中英双语 Bilingual` | 1（默认） | `kParamNames[].bilingual`，如 `对焦距离 / Focus Dist` |
| `中文` | 2 | `kParamNames[].chinese`，如 `对焦距离 (m)` |
| `English` | 3 | `kParamNames[].english`，如 `Focus Distance (m)` |

> **弹出菜单不随语言切换**：AE 要求下拉选项在 `PF_Cmd_PARAMS_SETUP` 阶段以静态字符串注册（`popup_choices`），因此 **9 个 Popup** 的选项始终保持紧凑双语或固定格式（ID 69 为 `原始 Native|柔心 Soft|环形 Ring`，ID 87 为 `关闭 Off|1.85:1|2.00:1|2.39:1|2.76:1|自定义 Custom`），切换语言不会改变它们。
>
> Popup items are static strings registered at setup time, so all **9 dropdowns** keep their fixed strings regardless of UI Language. There are 42 static popup items in total (peak item length 27 bytes, within AE's 31-byte limit).

### 1.3 镜头预设应用规则 / How Lens Presets Apply

预设只在**受监督的 ID 2 编辑事件**（`PF_ChangeFlag_CHANGED_VALUE` 回写全部受影响字段，含颜色）中应用；核心 `renderIrisFrame` 不会按文件名或预设标签隐式改参。`1`–`4` 号镜头预设（DoubleGauss / Petzval / Anamorphic40 / Vintage）在写入下表 v1 光学参数的同时，把 ID `69`–`76` 重置为中性默认值（保证旧参考场景如 CLI `09` 的图像契约不变）。`CinemaScope 电影宽幅` (6) 采用 Anamorphic40 的 v1 配置并写入指定的 v2 电影光学参数。无论选择哪个镜头预设，以下设置始终保留不变：`界面语言`、`深度来源`、`深度图层`、`采样精度`、`显示模式`、`效果混合`，以及整个 **Film & Framing（ID 79–88）**。

Presets apply only on supervised ID 2 edits. Selecting presets 1–4 also resets IDs `69`–`76` to their neutral defaults (keeping v1 reference scenes such as CLI `09` unchanged). `CinemaScope` starts from Anamorphic40's v1 settings and writes IDs `69`–`76` as listed below. `Custom` leaves all parameters untouched. UI Language, Depth Source/Layer, Quality, Display Mode, Mix %, and all Film & Framing controls survive every lens selection.

| 参数 / Knob (ID) | `DoubleGauss 50 标准` | `Petzval 85 旋焦` | `Anamorphic 宽银幕` | `Vintage 35 复古` | `CinemaScope 电影宽幅` |
|---|---|---|---|---|---|
| 虚化半径 / Blur Radius (9) | 28.0 | 36.0 | 32.0 | 24.0 | 32.0 |
| 光圈形状 / Iris Shape (18) | 多边形 Polygon | 圆形 Round | 圆形 Round | 多边形 Polygon | 圆形 Round |
| 叶片数量 / Blades (19) | 7 | *(不变 / unchanged)* | *(不变 / unchanged)* | 5 | *(不变 / unchanged)* |
| 叶片圆度 / Roundness (20) | 0.45 | 1.00 | *(不变 / unchanged)* | 0.15 | *(不变 / unchanged)* |
| 变形宽银幕 / Anamorphic (28) | 1.00 | 1.00 | 2.00 | 1.00 | 2.00 |
| 旋焦强度 / Swirl (31) | 0.15 | 1.35 | 0.00 | 0.85 | 0.00 |
| 彗差 / Coma (32) | 2.0 | 12.0 | 6.0 | 18.0 | 6.0 |
| 像散 / Astigmatism (33) | 0.0 | 8.0 | 14.0 | −10.0 | 14.0 |
| 口径蚀 / Cat-Eye (34) | 0.20 | 0.55 | 0.30 | 0.45 | 0.30 |
| 焦外色差 / Bokeh CA (35) | 0.15 | 0.35 | 0.45 | 0.60 | 0.45 |
| 边缘亮环 / Rim Light (50) | 0.35 | 0.85 | 0.60 | 0.95 | 0.60 |
| 洋葱圈 / Onion Rings (53) | 0.12 | 0.05 | 0.00 | 0.30 | 0.00 |
| 边缘形变 / Deakinizer (55) | 0.00 | 0.35 | 0.20 | 0.25 | 0.20 |
| 呼吸强度 / Breath Amt (42) | 0.25 | 0.45 | 0.40 | 0.50 | 0.40 |
| 光纹色彩 / Arcs Color (57) | *(不变 / unchanged)* | *(不变 / unchanged)* | RGB (0.35, 0.72, 1.00) | *(不变 / unchanged)* | RGB (0.35, 0.72, 1.00) |
| 光瞳分布 / Pupil Profile (69) | Native (1) | Native (1) | Native (1) | Native (1) | **Soft (2)** |
| 横向光芒 / Streak Amount (70) | 0 | 0 | 0 | 0 | **0.35** |
| 光芒长度 / Streak Length (71) | 0.15 | 0.15 | 0.15 | 0.15 | **0.22** |
| 镜片鬼影 / Ghost Amount (72) | 0 | 0 | 0 | 0 | **0.08** |
| 雾状眩光 / Veil Amount (73) | 0 | 0 | 0 | 0 | **0.04** |
| 眩光阈值 / Flare Threshold (74) | 0.8 | 0.8 | 0.8 | 0.8 | **0.8** |
| 镀膜颜色 / Coating Tint (75) | (128, 191, 255) | (128, 191, 255) | (128, 191, 255) | (128, 191, 255) | **(128, 191, 255)** |
| 暗角档数 / Vignette EV (76) | 0 | 0 | 0 | 0 | **0.7** |

`Custom 自定义` (5) 不修改任何参数（ID 69–76 与胶片组均保持原值）。

> **新建实例的初始状态 / Fresh-instance state**
> 新施加效果时，各参数取 `IrisParams{}` 结构体默认值：此时 `镜头预设` 显示为 `DoubleGauss 50 标准`，但 `光圈形状` 仍为结构体默认的 `圆形 Round`（`叶片数量 = 6`、`叶片圆度 = 0.0`），而不是上表中的 `多边形 Polygon / 7 / 0.45`。预设值只在**用户切换预设时**写入；若想立即套用完整的 DoubleGauss 50 配置，先切到任意其他预设再切回 `DoubleGauss 50 标准` 即可。
>
> On a freshly applied instance, controls hold the `IrisParams{}` struct defaults: `Lens Preset` reads `DoubleGauss 50 标准` while `Aperture Shape` is still `圆形 Round` (`Blades = 6`, `Roundness = 0.0`). Preset values are written only when you change the preset; switch away and back to `DoubleGauss 50 标准` to load its full table.

---

## 2. 全局参数（ID 1–2）/ Top-Level Globals (ID 1–2)

| ID | 双语 Bilingual | 中文 | English | 类型 Type | 默认 Default |
|---|---|---|---|---|---|
| 1 | `界面语言 / UI Language` | `界面语言` | `UI Language` | Popup (3) | `中英双语 Bilingual` (1) |
| 2 | `镜头预设 / Lens Preset` | `镜头预设` | `Lens Preset` | Popup (6) | `DoubleGauss 50 标准` (1) |

| ID | 行为说明 / Behavior |
|---|---|
| **1** | **选项**：`中英双语 Bilingual` · `中文` · `English`。切换效果控件面板所有参数与分组标题的显示语言，即时生效，不影响渲染结果。活动数值控件（9、65、70、72、73、79、81、87 等）在编辑与时间变化时刷新子控件置灰状态。<br>**EN**: Switches every parameter and group title in Effect Controls between Bilingual, Chinese, and English. Active drivers (IDs 9, 65, 70, 72, 73, 79, 81, 87) refresh dependent UI states on edits and time changes. |
| **2** | **选项**：`DoubleGauss 50 标准` (1) · `Petzval 85 旋焦` (2) · `Anamorphic 宽银幕` (3) · `Vintage 35 复古` (4) · `Custom 自定义` (5) · `CinemaScope 电影宽幅` (6)。切到 1–4 写入对应光学预设并把 ID 69–76 复位；切到 CinemaScope 写入 Anamorphic40 + 电影光效组合；`Custom` 不动任何控件。<br>**EN**: Switching to 1–4 writes its v1 preset and resets IDs 69–76; CinemaScope (6) writes the Anamorphic40 + optics bundle (§1.3); `Custom` (5) leaves every control untouched. |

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

## 9. 分组 7：电影光学（ID 68–77）/ Group 7: Cinema Optics (ID 68–77)

本组在管线中位于 v1 `applyBokehFinish`（含 Bloom）之后、`applyFilmFinish` 之前，即 Beauty 顺序：v1 景深 → 归一化瞳孔 → gather → 畸变/横向色差 → 对焦呼吸 → v1 finish → **`applyLensOptics`** → `applyFilmFinish` → Mix 与清洗。关闭的参数直接返回，不分配临时缓冲；所有计算保持直通 HDR 与原始 Alpha。下方 `Enabled when` 是允许编辑的条件（另外都必须处于 `Beauty`）；其反面即 `isParamDisabled()` 的置灰条件。

This group runs after v1 bokeh finish (including bloom) and before film finish. Disabled stages return in place with zero allocation and preserve alpha exactly. Every value control in Groups 7–8 also requires `Display = Beauty`; the tables give the additional enabled condition (its negation plus `Display ≠ Beauty` is the grayed-out rule).

| ID | 枚举 / Symbol | 双语 Bilingual | 中文 | English | 类型 Type | 有效 = 滑杆范围 Valid/Slider (默认 Default) | 额外启用条件 Enabled when (also Beauty) |
|---|---|---|---|---|---|---|---|
| 68 | `PARAM_GRP_OPTICS_START` | `电影光学 / Cinema Optics` | `电影光学` | `Cinema Optics` | Topic | — | 始终可导航 Always |
| 69 | `PARAM_PUPIL_PROFILE` | `光瞳分布 / Pupil Profile` | `光瞳分布` | `Pupil Profile` | Popup (3) | `Native (1)` / `Soft (2)` / `Ring (3)`，默认 **1** | `blurRadiusPx > 0.01` |
| 70 | `PARAM_STREAK_AMOUNT` | `横向光芒 / Streak` | `横向光芒` | `Streak Amount` | Float (3 位小数) | `0.000 .. 2.000` = **0** | 始终 Always (Beauty) |
| 71 | `PARAM_STREAK_LENGTH` | `光芒长度 / Length` | `光芒长度` | `Streak Length` | Float (3 位小数) | `0.010 .. 0.500` = **0.15** | `streakAmount > 0` |
| 72 | `PARAM_GHOST_AMOUNT` | `镜片鬼影 / Ghosts` | `镜片鬼影` | `Ghost Amount` | Float (3 位小数) | `0.000 .. 1.000` = **0** | 始终 Always (Beauty) |
| 73 | `PARAM_VEIL_AMOUNT` | `雾状眩光 / Veil` | `雾状眩光` | `Veiling Glare` | Float (3 位小数) | `0.000 .. 1.000` = **0** | 始终 Always (Beauty) |
| 74 | `PARAM_FLARE_THRESHOLD` | `眩光阈值 / Threshold` | `眩光阈值` | `Flare Threshold` | Float (3 位小数) | `0.000 .. 8.000` = **0.8** | `L`：70、72 或 73 任一 `> 0` |
| 75 | `PARAM_COATING_TINT` | `镀膜颜色 / Coating` | `镀膜颜色` | `Coating Tint` | RGB Color | `0 .. 255` = **(128, 191, 255)**（核心除以 255） | `L` |
| 76 | `PARAM_VIGNETTE_STOPS` | `暗角档数 / Vignette` | `暗角档数` | `Vignette (EV)` | Float (3 位小数) | `0.000 .. 4.000` = **0** EV | 始终 Always (Beauty) |
| 77 | `PARAM_GRP_OPTICS_END` | `∅`（空名） | `∅` | `∅` | Group End | — | — |

| ID | 行为与光学模型 / Behavior & optical model (EN + 中文) |
|---|---|
| **69** | **EN**: Pupil energy profile multiplier on the normalized shaped pupil: `1` (Native), `1 − 0.85 r²` (Soft), or `0.15 + 1.85 r⁴` (Ring), where `r = sat(hypot(uv))` after aperture squeeze. Normalized over shaped weights before adding the chief ray; both signs keep v1 impression and shape inversion.<br>**中文**：光瞳分布权重：原始（1）、柔心 `1−0.85r²`、环形 `0.15+1.85r⁴`（`r` 为光圈压缩后的归一化半径）。在加入主光线前对已塑形权重归一化，前后焦保留 v1 印象与形状翻转。 |
| **70, 71** | **EN**: Horizontal anamorphic-style streak from thresholded highlights `H = α·C₀·max(0,Y−flareThreshold)/max(Y,1e−6)`. Two horizontal box passes with radius `max(1, round(0.5·W·streakLength))` create a triangular ~`±streakLength·W` support with no vertical bleed. Amount 0 skips the term.<br>**中文**：横向光芒由超过阈值的 HDR 高光经两次水平盒式滤波形成三角支撑，长度约占画面宽度的 `±streakLength`，无纵向渗透；强度为 0 时完全跳过。 |
| **72, 74, 75** | **EN**: Lens ghosts sample `D(max(1,round(0.006·min(W,H))))(H)` at magnifications `m = −0.45, −0.85, +0.30` around optical center `c` (`c + (p−c)/m`, black outside), weighted `.50 / .30 / .20`. Coating Tint tints **reflections only** componentwise (not the base image). Flare Threshold and Coating Tint stay editable whenever `L` holds (`streak > 0` or `ghost > 0` or `veil > 0`).<br>**中文**：鬼影在 `c+(p−c)/m` 处以三个放大倍率采样并加权求和；镀膜颜色只染反射光，不染原图底色。只要 70/72/73 任一为正，阈值与镀膜颜色即可编辑。 |
| **73** | **EN**: Veiling glare uses broad scattered light `U = D(max(1,round(0.08·min(W,H))))(H)`. Output is `V·C₀ + coatingTint·(streakAmount·S + ghostAmount·G + veilAmount·U)`.<br>**中文**：雾状眩光是大尺度散射光，最终表达式为 `V·C₀ + 镀膜色 × (光芒 + 鬼影 + 雾状眩光)`。 |
| **76** | **EN**: Exposure falloff vignette `V = (1 + k·ρ²)^−2`, `k = 2^(stops/2) − 1`, where `ρ` is aspect-corrected normalized corner distance (`a·dx, dy`, `a = PAR·dsY/dsX` for nonuniform downsampling). Reaches exactly `2^−stops` at the farthest corner and is independent of cat-eye pupil clipping.<br>**中文**：按 cos⁴ 模型做曝光暗角，在离光学中心最远角精确衰减至 `2^−档数`，独立于口径蚀瞳孔裁剪。 |

---

## 10. 分组 8：胶片与画幅（ID 78–89）/ Group 8: Film & Framing (ID 78–89)

本组由 `applyFilmFinish` 在 `applyLensOptics` 之后执行，顺序固定为：**胶片光晕 → 黑场基准 → 高光压缩 → 信号相关颗粒 → 画幅遮幅**。遮幅最后作用于已有覆盖范围内的 RGB，不扩大 Alpha、不裁剪画面；`Mix %` 仍然控制整个效果与未处理原图的混合。

`applyFilmFinish` runs after `applyLensOptics` in the fixed order: **halation → black point → highlight rolloff → grain → letterbox**. Letterbox darkens RGB within existing coverage last; it never expands alpha or crops the frame, and Mix % still governs the whole effect.

| ID | 枚举 / Symbol | 双语 Bilingual | 中文 | English | 类型 Type | 有效 = 滑杆范围 Valid/Slider (默认 Default) | 额外启用条件 Enabled when (also Beauty) |
|---|---|---|---|---|---|---|---|
| 78 | `PARAM_GRP_FILM_START` | `胶片与画幅 / Film & Frame` | `胶片与画幅` | `Film & Framing` | Topic | — | 始终可导航 Always |
| 79 | `PARAM_HALATION_AMOUNT` | `胶片光晕 / Halation` | `胶片光晕` | `Halation` | Float (3 位小数) | `0.000 .. 1.000` = **0** | 始终 Always (Beauty) |
| 80 | `PARAM_HALATION_RADIUS` | `光晕半径 / Halo Radius` | `光晕半径` | `Halo Radius (px)` | Float (1 位小数) | `1.0 .. 64.0` = **6.0** px | `halationAmount > 0` |
| 81 | `PARAM_GRAIN_AMOUNT` | `胶片颗粒 / Grain` | `胶片颗粒` | `Grain Amount` | Float (4 位小数) | `0.0000 .. 0.2000` = **0** | 始终 Always (Beauty) |
| 82 | `PARAM_GRAIN_SIZE` | `颗粒大小 / Grain Size` | `颗粒大小` | `Grain Size (px)` | Float (1 位小数) | `1.0 .. 8.0` = **1.5** px | `grainAmount > 0` |
| 83 | `PARAM_GRAIN_CHROMA` | `颗粒色度 / Chroma` | `颗粒色度` | `Grain Chroma` | Float (3 位小数) | `0.000 .. 1.000` = **0.15** | `grainAmount > 0` |
| 84 | `PARAM_GRAIN_SEED` | `颗粒种子 / Seed` | `颗粒种子` | `Grain Seed` | Int | `0 .. 65535` = **1** | `grainAmount > 0` |
| 85 | `PARAM_ROLLOFF` | `高光压缩 / Rolloff` | `高光压缩` | `Highlight Rolloff` | Float (3 位小数) | `0.000 .. 1.000` = **0** | 始终 Always (Beauty) |
| 86 | `PARAM_BLACK_POINT` | `黑场基准 / Black Point` | `黑场基准` | `Black Point` | Float (3 位小数) | `−0.100 .. 0.100` = **0** | 始终 Always (Beauty) |
| 87 | `PARAM_BARS_ASPECT` | `画幅遮幅 / Letterbox` | `画幅遮幅` | `Letterbox` | Popup (6) | `Off (1)` · `Flat185` (2) · `Univisium200` (3) · `Scope239` (4) · `Ultra276` (5) · `Custom` (6)，默认 **1** | 始终 Always (Beauty) |
| 88 | `PARAM_CUSTOM_ASPECT` | `自定宽高比 / Aspect` | `自定宽高比` | `Custom Aspect` | Float (2 位小数) | `1.00 .. 4.00` = **2.39** | `barsAspect = 6` (Custom) |
| 89 | `PARAM_GRP_FILM_END` | `∅`（空名） | `∅` | `∅` | Group End | — | — |

| ID | 行为与算法 / Behavior & algorithm (EN + 中文) |
|---|---|
| **79, 80** | **EN**: Extract `h = α·max(Y − 0.65, 0)` from the post-optics image and compute `halo = max(D(round(halationRadiusPx))(h) − h, 0)`, then add `halationAmount·halo·(1, 0.24, 0.06)` on covered pixels. Radius is rounded to nearest integer with halves up; `D` is two separable box passes (`B(r)` twice). The red fringe falls outside bright cores and is distinct from v1 bloom. Uniform opaque fields produce zero halo.<br>**中文**：从镜头光效之后的图像提取超过亮度 0.65 的部分，经 `2×` 盒式扩散后减去原提取层取正值，按 `(1, .24, .06)` 红暖色加入亮核外缘。均匀不透明画面不会产生光晕，且独立于 v1 柔光。 |
| **81, 82, 83, 84** | **EN**: Signal-dependent grain added after tone mapping. Zero-mean unit-variance noise comes from a fixed uint32 avalanche hash seeded by `ctx.randomSeed`, `grainSeed`, pixel lattice coordinates, and channel; four lattice values are bilinearly interpolated at `(x,y)/grainSizePx` with RMS normalization (`sqrt(sum(w²))`). Chroma `f` mixes common luminance field `0` and channel fields `1..3` via `sqrt(1−f)·N0 + sqrt(f)·Nchannel`. Amplitude is `grainAmount·sqrt(4·l·(1−l))` for `l=sat(Y)`, then RGB is floored at 0. Constant settings remain cacheable (no hidden time input); animate the **integer Grain Seed** with **hold keyframes** for moving grain.<br>**中文**：在影调之后叠加信号相关颗粒（中间调 `l=0.5` 处 RMS 最强），按亮度 `sqrt(4l(1−l))` 加权并在色度权重 `f` 下混合公共场与 RGB 独立场。颗粒不含隐藏时间输入；需要动态颗粒时请用**定格关键帧（Hold Keyframes）**动画 `颗粒种子 (84)`，恒定参数保持不变以保证缓存命中。 |
| **85, 86** | **EN**: Manual input pedestal `b = blackPoint` applied channelwise as `C = max(0, (C−b)/(1−b))` (white stays 1; positive b crushes blacks, negative b lifts). For luminance `Y > 0.75`, `x = Y−0.75`, `T = 0.75 + 0.25·x/(0.25+x)`; RGB scales by `1 + rolloff·(T/Y − 1)`. The shoulder asymptotes to luminance 1 with unit initial slope and preserves hue/HDR when disabled. No automatic reference layer or scene exposure statistic is used.<br>**中文**：先做手动黑场电平映射（正压负抬、白点锚定），再对亮度超过 0.75 的高光做柔和肩部压缩，渐近亮度为 1；不按参考层或全画面曝光统计自动调整。 |
| **87, 88** | **EN**: Letterbox ratios `A`: Off (bypass), 1.85, 2.00, 2.39, 2.76, or Custom (`customAspect`). Active height `h = min(height, W·a/A)`, top `t = (height−h)/2` (display aspect `a = PAR·dsY/dsX`). Row `y` RGB is multiplied by `sat(min(y+1, t+h) − max(y, t))`, giving exact fractional edge coverage (e.g. 640×360 at 2.39 → 46 fully black rows top and bottom plus two partially covered rows). No cropping, alpha expansion, pillarboxing, or film grain on fully black bars.<br>**中文**：按目标宽高比计算上下黑边覆盖率并乘到该行 RGB 上，支持非整数边界行精确覆盖率，无裁剪、无 Alpha 扩张、无 pillarbox；纯黑遮幅行不叠加胶片颗粒。 |

---

## 11. 动态置灰规则总表 / Dynamic UI Graying Rules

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
| `柔光阈值 / Threshold` (60)、`柔光色温 / Warmth` (61) | `高光柔光 ≤ 0.001` 或 NaN | `高光柔光 > 0.001` 且非 NaN |
| `光瞳分布 / Pupil Profile` (69) | `显示 ≠ Beauty` 或 `虚化半径 ≤ 0.01`（含 NaN） | `Beauty` 且 `blurRadius > 0.01` |
| `横向光芒` (70)、`镜片鬼影` (72)、`雾状眩光` (73)、`暗角档数` (76)、`胶片光晕` (79)、`胶片颗粒` (81)、`高光压缩` (85)、`黑场基准` (86)、`画幅遮幅` (87) | `显示模式 ≠ Beauty` | `Beauty`（主驱动本身在 Beauty 下始终可编辑） |
| `光芒长度 / Length` (71) | `非 Beauty` 或 `光芒强度 ≤ 0`（含 NaN） | `Beauty` 且 `streakAmount > 0` |
| `眩光阈值` (74)、`镀膜颜色` (75) | `非 Beauty` 或 `L` 不成立（70、72、73 全为 `≤ 0` 或 NaN） | `Beauty` 且（70 或 72 或 73 `> 0`） |
| `光晕半径 / Halo Radius` (80) | `非 Beauty` 或 `halationAmount ≤ 0`（含 NaN） | `Beauty` 且 `halationAmount > 0` |
| `颗粒大小` (82)、`颗粒色度` (83)、`颗粒种子` (84) | `非 Beauty` 或 `grainAmount ≤ 0`（含 NaN） | `Beauty` 且 `grainAmount > 0` |
| `自定宽高比 / Aspect` (88) | `非 Beauty` 或 `画幅遮幅 ≠ Custom (6)` | `Beauty` 且 `barsAspect = 6` |

> **注意**：`深度模式 / Depth Mode` (6) 对**所有**深度来源保持可编辑。新增值控件在值被置灰时**保留数值与关键帧**（不禁用关键帧本身），切回 Beauty 或打开驱动后原值自动恢复生效。主题 `68` 与 `78` 在所有显示模式下均可展开/导航。未列出的参数（含组 6 的 64–66）均不额外置灰。
>
> `Depth Mode` (6) stays enabled for every depth source. Grayed v2 value controls retain their values and keyframes and become active again as soon as their conditions are satisfied. Topics 68 and 78 remain navigable in every display mode. All other unlisted parameters (including 64–66) are never grayed out.

---

## 12. 七套实战配方 / Seven Practical Recipes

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

### 配方 6：CinemaScope 蓝调横向光芒 / CinemaScope Blue Streak

使用预设一键组合柔心瞳孔、横向光芒、鬼影、雾状眩光与 0.7 EV 暗角，再叠加克制的胶片颗粒与 2.39:1 遮幅。
One-click CinemaScope optics (Soft pupil, blue streak, ghosts, veil, 0.7 EV vignette) plus subtle grain and a 2.39:1 letterbox.

| 参数 / Parameter | 值 / Value |
|---|---|
| `镜头预设 / Lens Preset` (2) | `CinemaScope 电影宽幅`（手动在受监督编辑中切换，载入 Soft + 光效参数） |
| 光效 (69–76) | `Soft` · 光芒 `0.35`（长度 `0.22`）· 鬼影 `0.08` · 雾状眩光 `0.04` · 阈值 `0.8` · 镀膜 `(128,191,255)` · 暗角 `0.7 EV`（预设已写入，可微调） |
| `胶片颗粒` (81) / `颗粒大小` (82) | `0.018` / `1.5 px`（动画颗粒请用 Hold 关键帧驱动种子 84） |
| `画幅遮幅` (87) | `2.39:1`（`Scope239`） |

### 配方 7：胶片高光滚降与红暖光晕 / Film Halation & Highlight Rolloff

把 HDR 超白高光收进柔和肩部，用光晕在外缘补一圈暖红，不依赖 v1 Bloom 的强度。
Compress HDR shoulders and add a warm red fringe outside bright cores without raising v1 bloom.

| 参数 / Parameter | 值 / Value |
|---|---|
| `镜头预设 / Lens Preset` (2) | `Custom 自定义`（光圈 `圆形 Round`，`虚化半径` 按镜头需要） |
| `高光柔光 / Bloom` (59) | `0.05 .. 0.12`（低强度打底，交给光晕塑造边缘） |
| `胶片光晕` (79) / `光晕半径` (80) | `0.35` / `10.0 px` |
| `高光压缩` (85) / `黑场基准` (86) | `0.65` / `0.01` |
| `胶片颗粒` (81) / `颗粒色度` (83) | `0.025` / `0.12` |

---

## 13. 参数 ID 总表（0–89）/ Full Param ID Index (0–89)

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
| 68 | `PARAM_GRP_OPTICS_START` | ▶ `电影光学 / Cinema Optics` |
| 69 | `PARAM_PUPIL_PROFILE` | `光瞳分布 / Pupil Profile` |
| 70 | `PARAM_STREAK_AMOUNT` | `横向光芒 / Streak` |
| 71 | `PARAM_STREAK_LENGTH` | `光芒长度 / Length` |
| 72 | `PARAM_GHOST_AMOUNT` | `镜片鬼影 / Ghosts` |
| 73 | `PARAM_VEIL_AMOUNT` | `雾状眩光 / Veil` |
| 74 | `PARAM_FLARE_THRESHOLD` | `眩光阈值 / Threshold` |
| 75 | `PARAM_COATING_TINT` | `镀膜颜色 / Coating` |
| 76 | `PARAM_VIGNETTE_STOPS` | `暗角档数 / Vignette` |
| 77 | `PARAM_GRP_OPTICS_END` | ◀ *(分组结束 / group end)* |
| 78 | `PARAM_GRP_FILM_START` | ▶ `胶片与画幅 / Film & Frame` |
| 79 | `PARAM_HALATION_AMOUNT` | `胶片光晕 / Halation` |
| 80 | `PARAM_HALATION_RADIUS` | `光晕半径 / Halo Radius` |
| 81 | `PARAM_GRAIN_AMOUNT` | `胶片颗粒 / Grain` |
| 82 | `PARAM_GRAIN_SIZE` | `颗粒大小 / Grain Size` |
| 83 | `PARAM_GRAIN_CHROMA` | `颗粒色度 / Chroma` |
| 84 | `PARAM_GRAIN_SEED` | `颗粒种子 / Seed` |
| 85 | `PARAM_ROLLOFF` | `高光压缩 / Rolloff` |
| 86 | `PARAM_BLACK_POINT` | `黑场基准 / Black Point` |
| 87 | `PARAM_BARS_ASPECT` | `画幅遮幅 / Letterbox` |
| 88 | `PARAM_CUSTOM_ASPECT` | `自定宽高比 / Aspect` |
| 89 | `PARAM_GRP_FILM_END` | ◀ *(分组结束 / group end)* |

---

*相关文档 / See also*: [README.md](../README.md) · [README.zh-CN.md](../README.zh-CN.md) · [安装与卸载 / Installation](INSTALL.md)
