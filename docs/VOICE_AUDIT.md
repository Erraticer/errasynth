# VOICE 页审查 · milestone-10

> 参照：`_ws/_fin_VOICE.png`（2103×1508 纯窗口，物理 = 逻辑 × 1.5）
> 几何基准（探针实测，逻辑坐标）：
> ```
> main_bounds   = 88 48 1312 524      ← 四个页面共用的矩形
> osc0/1/2      = 0 0 325 524 / 329 0 325 524 / 658 0 325 524
> filter1       = 1047 0 265 137      ← 只占 26% 高度
> header        = 0 0 1400 48
> knob row      = 88 582 1312 71
> mod band      = 0 663 1400 231
> keyboard      = 0 894 1400 49
> 皮肤：widget_margin=5.5  knob_section_height=71  label_bg_height=18
>       title_width=32  slider_width=24  padding=4
> ```

VOICE 页 = 6 个模块。下列按模块分组，每条给**现象 → 证据 → 根因（文件:行）**。

---

## M1 · 左侧 MAC 调制条（`extra_mod_section_`）

**尺寸**：逻辑 `10 48 68 519`（宽 68）。

| # | 现象 | 证据 | 根因 |
|---|---|---|---|
| M1-1 | **`MAC1/2/3/4` 标签被截断成 `MAC`** | 4 个面板每个只显示 `MAC`，数字被下一个面板盖住 | `SynthSection::paintHeadingText` 用 `kTitleWidth`(32) 定标签宽，但 MAC 面板是**竖排**的：标题带横跨整个宽度，数字被挤到右边界外 |
| M1-2 | 每个 MAC 面板**下半是大片空白** | 旋钮下方约 50% 区域无内容 | 面板高度 = `main_height/4`，但内容（旋钮 + 标签 + 调制指派按钮）只用到上半 |
| M1-3 | 最顶部有一个**畸形紫色梯形** | 是选中指示器被裁剪成不规则多边形 | 选中态绘制用了圆角矩形，在 68 宽的窄条上 `rounding` 溢出 |
| M1-4 | 面板间距不均匀 | 4 个面板有贴边有的分离 | 高度除以 4 有余数，余分到最后一个 |

---

## M2 · 三个 OSC 列（`oscillators_[0..2]`）

**尺寸**：逻辑各 `325 × 524`（已填满，milestone-9 的成果）。

### M2-A 簇面板阶梯错位（**新发现，真 bug**）

三个簇的背景框宽度用了**两种不同算法**，导致 PITCH 框向左溢出：

```cpp
// oscillator_section.cpp ~575 (paint)
int level_pan_x = title_width;                                    // 固定 32
int pitch_width  = tune_->getRight() - (level_pan_x + widget_margin);   // ← 从固定 x 起算
int unison_width = unison_detune_power_->getRight() - unison_x;          // ← 从控件 x 起算
int phase_width  = random_phase_->getRight() - phase_x;                  // ← 从控件 x 起算
...
paintJointControl(g, level_pan_x + widget_margin, pitch_y, pitch_width, ...);   // PITCH
paintJointControl(g, unison_x, unison_y, unison_width, ...);                    // UNISON
paintJointControl(g, phase_x, phase_y, phase_width, ...);                       // PHASE
```

而 `placeOscillatorCluster`（`oscillator_section.cpp:611`）把旋钮**居中**放：
```cpp
int pair_x = x + jmax(0, (width - pair_width) / 2);
```
三个簇的 `pair_width` 不同（UNISON 多一个 `unison_viewer`），于是：
- **PITCH**：框从 `32+5.5=37.5` 起算（远在旋钮左侧）→ 框向左溢出
- **UNISON / PHASE**：框从旋钮实际 x 起算 → 贴合

**结果**：三个框宽窄不一，视觉阶梯状。截图 `_a_osc1full.png` 可见。

### M2-B 数值文本溢出框外

| 现象 | 证据 |
|---|---|
| PITCH 的 `0`/`0` 落在框外 | 截图 `_a_osc1full.png` |
| UNISON 的 `1v`/`20` 压框线 | 同上 |
| PHASE 的 `18i`/`100` 在框外 | 同上 |

**根因**：`paintJointControlBackground`（`synth_section.cpp:558`）里
```cpp
int side_width = height;                    // ← 两端圆角宽 = 行高 = knob_section_height = 71
g.fillRoundedRectangle(x, y, side_width, height, rounding);
g.fillRoundedRectangle(x + width - side_width, y, side_width, height, rounding);
```
两端各吃掉 **71px**，325 宽的列里只剩 `325 - 142 = 183` 给内容。数值文本是 `SynthSlider` 子类绘制的，超宽时 clip 不缩放。

### M2-C `PITCH`/`UNISON`/`PHASE` 框内下半空白

框高 = `knob_section_height = 71`，但旋钮 `knob_size = jmin((width-2m)/2, 71) = 71`，旋钮占满框高；标签带（`kLabelBackgroundHeight=18`）叠在顶部。**框内没有真正空白**，是标签带上移造成"下半空"的错觉 —— 属 M2-A 的副作用。

### M2-D wavetable 箭头贴边

`<` `>` 两个 preset 箭头几乎贴到 panel 边缘。`preset_selector_` 用了整个 `wavetable_width`，箭头绘制在两端无内缩。

---

## M3 · 滤波器列（`filter_section_1_`）★ 最严重

**尺寸**：逻辑 `1047 0 265 137`。

| # | 现象 | 证据 | 根因 |
|---|---|---|---|
| **M3-1** | **底部控件被拦腰切断** | `OSC1/OSC2/OSC3/SUB` 路由勾选只露上半截；`DRIVE`/`MIX` 旋钮裁成半圆；`FILT`/`DRIVE` 标签糊成一团 | `filter_height = jmin(getHeight(), 2*knob_section_height - margin) = 137`（`synthesis_interface.cpp`），但 `FilterSection` 的实际内容需要 **≈200+**：标题带 + 响应曲线 + 路由勾选行 + 旋钮行 |
| **M3-2** | **整列 74% 是空白** | 高 137 / 页高 524 → 只占 26%；下方 387px 全空 | 同上。这是**让 OSC 填满后新暴露的失衡**：milestone-9 之前 OSC 也是 466 高，落差没这么刺眼 |
| M3-3 | `Analogue · 12dB` 选择器文本被右边缘切 | 截图 `_a_filter3.png`，`12dB` 只剩 `12d` | 选择器宽度 = 列宽，文本超宽 clip |
| M3-4 | 整列是禁用灰 | 默认 Init preset 未启用 filter | 同 S2 机制：`setActive(false)` → `OffOverlay`（`synth_section.cpp:55`） |

**M3-1 是硬 bug**：控件被切不是审美问题，是**不可用**。

---

## M4 · 顶部 header / preset bar

**尺寸**：逻辑 `0 0 1400 48`。

| # | 现象 | 证据 |
|---|---|---|
| M4-1 | `IMPORT` 的绿色下划线**起点偏左**，右侧拖一条贯穿全宽的横线 | `_a_top.png` |
| M4-2 | `ErraSynth` 是当前 tab 但**没有选中指示器** | 同上 |
| M4-3 | `control :9766` 冒号前有多余空格 | 同上 |
| M4-4 | 右上角 `Init` 字号极小、无背景、贴边 | 同上 |

---

## M5 · 旋钮行（`voice_section_` / `bend_section_` / `portamento_section_`）

**尺寸**：逻辑 `88 582 1030 71`（voice）+ `10 582 68 71`（bend）+ `1128 582 272 71`（porta）。

| # | 现象 | 证据 |
|---|---|---|
| M5-1 | `VOICES` / `BEND` 的数值框窄，数字 `8`/`2` 尚可但框偏小 | `_a_env.png` 顶部 |
| M5-2 | `SLOPE` / `OCTAVE` / `LEGATO` 文本被右边缘切 | 全图右上，`OCTAVE SCA` / `LEGATO` 缺字 |
| M5-3 | `ALWAYS GLI` 被切（应为 `ALWAYS GLIDE`） | 同上 |

---

## M6 · 调制带（`modulation_interface_`）

**尺寸**：逻辑 `0 663 1400 231`。

### M6-A ENV 区

| # | 现象 | 证据 |
|---|---|---|
| M6-A1 | **`FREQ` 标签与数值被包络填充盖住** | `_a_env.png`，`FREQ` 和 `1.5s` 糊在青色填充里 |
| M6-A2 | **`ATTAC`/`SUSTAI`/`RELEAS` 标签被切尾字母** | 应为 `ATTACK`/`SUSTAIN`/`RELEASE` |
| M6-A3 | `ENV1` 标题与曲线框顶边零间距 | 同上 |

**M6-A2 根因**：`FullInterface::resized()` 里注释已自认：
```
// the curve editors anchor their knob row to their own bottom edge and paint a
// label band below it, so the band needs
//     title_width + slider_width + knob_section_height + label + wave
// and anything less clips the ATTACK/RELEASE and SMOOTH labels off the bottom.
// 68 is the smallest the wave area can be and still read as a curve.
```
`modulation_band_height = 231`（= 32+24+2×18+71+68），但窗口只有 943 高，`over > 0` 时**先削键盘再削调制带** —— 实测 `kbdSh=49`（已削到底），`modBand=231`（未削）。**所以 231 是理论下限，实际仍不够 `RELEASE` 全字。**

### M6-B LFO 区

| # | 现象 | 证据 |
|---|---|---|
| M6-B1 | **三角波右端点落在波形框外** | `_a_lfo2.png`，曲线超出框右边 |
| M6-B2 | `LFO 1` 标签带与波形框顶部重叠 | 同上 |
| M6-B3 | `SYN`/`STEP` 文本被右边缘切 | 同上 |

### M6-C RANDOM 区

| # | 现象 |
|---|---|
| M6-C1 | `RANDOM 1` / `RANDOM 2` 的曲线框是**纯黑空框**，无曲线（默认未启用） |
| M6-C2 | `Per` / `1/4` 选择器文本贴边 |

### M6-D NOTE 矩阵

**尺寸**：右侧 4×4 网格（`NOTE VELOCITY LIFT OCTNOTE` / `PRESSURE SLIDE STEREO RANDOM`）。

| # | 现象 |
|---|---|
| M6-D1 | 单元格是**纯色块无边框**，16 个格子挤在一起，可读性差 |
| M6-D2 | 第二行的 `PRESSURE` 等与第一行对比度不一致（启用/未启用无区分） |

---

## 优先级建议

| 级别 | 项 | 理由 |
|---|---|---|
| **P0** | M3-1 filter 控件被切 | **功能不可用** |
| **P0** | M2-A 簇面板阶梯错位 | 真 bug，一行代码修 |
| **P1** | M6-A2 ENV 标签切字母 | 真 bug，影响可读 |
| **P1** | M3-2 filter 高度失衡 | 版面主矛盾 |
| **P1** | M1-1 MAC 标签截断 | 真 bug |
| **P2** | M2-B / M3-3 / M5-2 M6-B3 文本溢出 | 皮肤字号可调 |
| **P2** | M6-B1 LFO 曲线溢出 | 绘制边界 |
| **P3** | M4 / M6-C / M6-D 观感 | 非阻塞 |

**建议重构顺序**（一个小模块一个小模块）：
1. **M2-A** 簇面板对齐（改 3 行，先拿正反馈）
2. **M3** filter 整体重排（高度 + 宽度 + 内部布局）
3. **M1** MAC 条（宽度 + 标签 + 空白区）
4. **M6-A** ENV 区（标签 + 曲线内边距）
5. **M6-B** LFO 区
6. **M4** header
7. **M5 / M6-C / M6-D** 收尾
