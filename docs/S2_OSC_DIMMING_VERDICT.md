# S2 定论（终稿）：OSC2/OSC3 发灰 = vital 上游原生行为，不是 ReFace 的 bug

## 一、决定性证据链

### 证据 1 — 引擎默认值（源头）
`D:/vital/src/common/synth_parameters.cpp:639-641`
```cpp
details_lookup_["osc_1_on"].default_value = 1.0f;   // 只有 OSC1 显式置 1
details_lookup_["osc_2_destination"].default_value = 1.0f;
details_lookup_["osc_3_destination"].default_value = 3.0f;
```
- `osc_2_on` / `osc_3_on` **没有显式默认值** → 落到 `synth_parameters.h:41` 的 `mono_float default_value = 0.0f;`
- ⇒ **OSC2、OSC3 引擎侧默认就是 OFF。**

### 证据 2 — 状态传递链（代码路径）
```
OscillatorSection 构造 (oscillator_section.cpp:494)
  oscillator_on_ = make_unique<SynthButton>("osc_" + number + "_on")
  setActivator(oscillator_on_.get())            // :496
    └─ SynthSection::setActivator (synth_section.cpp:520)
         createOffOverlay()
         setActive(activator_->getToggleStateValue().getValue())   // :527
           └─ setActive(false)  (synth_section.cpp:831)
                off_overlay_->setVisible(!active)  →  visible
```
OffOverlay 颜色 `synth_section.cpp:55`：`findColour(Skin::kBackground).withMultipliedAlpha(0.8f)` —— 0.8 alpha 的页面底色罩。

### 证据 3 — 像素量化（实测 vs 皮肤）
| 采样点 | 实测亮度 | 皮肤理论 | 命中 |
|---|---|---|---|
| OSC1 面板体 | 78.4 | `Body ff4c4f52` = **78.4** | ✅ 精确 |
| OSC2/OSC3 面板体 | 48.4 | Body+OffOverlay(bg@0.8) ≈ 46~53 | ✅ 命中灰罩 |
| 页面底 / OSC3 空场 | 41.1 | `Background ff262a2d` = **41.1** | ✅ 精确 |
| FLT 面板体 | 32.3 | `Widget Background ff1d2125` = **32.3** | ✅ 精确 |

### 证据 4 — vital 原版自己就是这样（对照截图 `_vital_osc_rows.png`）
vital 1.5.5 原版 VOICE 页：**OSC1 亮（power 紫点 + 波形高饱和）**，**OSC2 / OSC3 同样整行发灰、power 灰点、波形暗淡**。
⇒ 灰罩是 vital 的**"未启用"视觉语言**，上游固有。

## 二、结论

| 命题 | 判定 |
|---|---|
| "OSC2/OSC3 整体半透明遮罩" | ✅ 事实成立 |
| "这是 ReFace 引入的 bug" | ❌ **不成立**，是 vital 原生行为 |
| "OSC1 是正确亮度" | ✅ 精确等于皮肤 `Body` |
| 是 `OffOverlay`（非 TTWT overlay） | ✅ 已排除 TTWT（只覆盖 wavetable） |

**根因**：`osc_2_on` / `osc_3_on` 引擎默认 OFF → 各 OSC 的 activator toggle=false → `setActive(false)` → OffOverlay 可见。
**与 ReFace 竖排→横排无关**，横排只是把三行"未启用"并排暴露得更显眼。

## 三、修复选项（等学博定夺）

| 方案 | 做法 | 代价 | 评价 |
|---|---|---|---|
| **A** | 保持原样（跟随引擎开关） | 0 | **符合 vital 语义**。用户只要把 OSC2/OSC3 点亮即变亮 |
| **B** | ReFace 里默认把 OSC2/OSC3 置 on（改 ReFace 的 default preset 或 init state） | 小 | 四列同亮，但改变引擎默认发声结构（3 osc 叠加会变响） |
| **C** | 皮肤把 `overrides.Oscillator."Overlay Screen"` 调浅 / 把 OffOverlay 全局 alpha 0.8 降 | 中 | 全局副作用，影响原版页观感 |
| **D** | OffOverlay 改为只压 wavetable 区，不压整列 | 中 | 需改 `createOffOverlay`→`setBounds`，偏离上游结构 |

**我的建议：A**。因为 OSC1/2/3 的 power 按钮就在各列顶部紫点，用户点亮即刻恢复正常；把它默认全开反而会改变 init preset 的默认音色结构。若学博觉得"四列发灰不好看"，可走 B（ReFace init preset 里默认 osc_2_on=1/osc_3_on=1）。

## 四、附带发现（顺手记录）

- `OffOverlay` 覆盖 `getLocalBounds()` 整个 section，所以**滤波器列**在 filter OFF 时也会被罩（当前 FILTER1 默认关 → 表现为 32.3，虽是 WidgetBg 但视觉更暗）。
- 这与 S2 是同一个机制，**同源问题**；若走方案 B，应一并考虑 filter_1_on。
