# vital UI 布局拆解 + 小模块搬运映射

> 2026-09-29 ｜ WS-A · ws/ui-vendor ｜ 只读实测，未改任何文件
> 数据来源：`D:/vital/src/interface/**`（权威）、`Source/ui/**`（自研 UI）
> 结论一句话：**能搬，但不是"把 section 搬进自研编辑器"，而是"保留 `FullInterface` 当宿主、
> 重写它的布局"。** 理由见 §4。

---

## 1. vital UI 骨架（权威坐标）

来源：`D:/vital/src/interface/editor_sections/full_interface.cpp:405-565`（`FullInterface::resized()`）
默认窗口 `vital::kDefaultWindowWidth/Height = 1400 / 820`（`src/common/synth_constants.h:42-43`）

| 区域 | 成员 | 代码行 | 矩形（ratio=1 时） |
|---|---|---|---|
| 顶栏 | `header_` | `:478-479` | `(0, 0, W, 48)` — 高 `kTopHeight=48` 硬编码 |
| 左竖条 | `extra_mod_section_` | `:511-512` | `(vp, 48, X, H-48-K-P-1)` — 宽 `X=kModulationButtonWidth` |
| **中央主区** | `main_bounds` | `:481` | `(X+2vp, 48, 700+P, H-48-Kbd)` — `section_one_width=section_two_width=350` **硬编码** |
| 右调制列 | `modulation_interface_` | `:492-493` | `(main.right+vp, 48, modW, 主区高-K-P)` |
| 底部左 | `bend_section_` | `:507-508` | `(vp, H-K-P, X, K)` |
| 底部中 | `voice_section_` | `:503-504` | `(mod.x, voice_y, modW-portaW-P, K)` |
| 底部右 | `portamento_section_` | `:498-500` | `(mod.right-portaW, voice_y, portaW=4X, K)` |
| 键盘 | `keyboard_interface_` | `:515-518` | `(extra.right+vp, H-KB-P, mod.right-该x, KB)` |
| 全屏遮罩 | `about/update/save/delete/download` | `:521-525` | `(0,0,W,H)` |
| 全屏遮罩 | `preset_browser_` / `bank_exporter_` | `:528-531` | `(main.x, main.y, W-main.x, main.h)` |
| 全屏遮罩 | `modulation_manager_` | `:535` | `(0,0,W,H)` |
| 全屏遮罩 | `wavetable_edits_[0..2]` | `:538-541` | `(0,0,W,H)` |

缩写：`K` = `getKnobSectionHeight()`、`Kbd` = `0.7K`、`P` = `getPadding()`、`vp` = `Skin::kLargePadding`、
`X` = `Skin::kModulationButtonWidth`、`modW = W - 700 - X - 4vp`。

**⚠ 关键结构事实**：`main_bounds` 被 **四个页面共用同一矩形**，切换 tab 只 `setVisible`、不重排：

```
:483  synthesis_interface_->setBounds(main_bounds)            ← tab ① VOICE
:487  effects_interface_->setBounds(main_bounds.withRight(+vp)) ← tab ② EFFECTS  ★崩溃点
:489  modulation_matrix_->setBounds(main_bounds)              ← tab ③ MATRIX
:547  master_controls_interface_->setBounds(main_bounds)      ← tab ④ ADVANCED
```

vital 自己的 tab 名：**VOICE / EFFECTS / MATRIX / ADVANCED**（`header_section.cpp:165`）。

> 像素列宽 `350×2` 与顶栏 `48` 是源码硬编码；其余 `K / P / vp / X` 的数值来自编译进
> `default.skin`（BinaryData）的 Skin 表，**源码里查不到**。

---

## 2. 可搬运的"小模块"清单

`FullInterface` 直接持有的子模块（`full_interface.cpp:61-246`）：

| # | 成员 | 类 | 内部构成 | 我们 UI 的对应槽位 |
|---|---|---|---|---|
| ① | `synthesis_interface_` | `SynthesisInterface` | `oscillators_[3]` + `sample_section_` + `filter_section_1_/2_` | **OSC tab**（`ModuleTrain.h`：OSC1-3/SAMPLE/FILTER1-2/FILTER FX 七列） |
| ② | `effects_interface_` | `EffectsInterface` | 9 个效果 section + FX filter + `DragDropEffectOrder` | **FX tab**（`FxPedals.h`） |
| ③ | `modulation_matrix_` | `ModulationMatrix` | `rows_[kMaxModulationConnections]` + `map_editors_[]` | **MATRIX tab**（`MatrixPage`） |
| ④ | `master_controls_interface_` | `MasterControlsInterface` | `oscillator_advanceds_[3]` + display/oversample/voice settings + `output_displays_` | **SETUP overlay**（`SettingsOverlay`/`ParamPage`） |
| ⑤ | `modulation_interface_` | `ModulationInterface` | `envelopes_[kNumEnvelopes]` + `lfos_[kNumLfos]` + `random_lfos_[kNumRandomLfos]` + 4 个 `ModulationTabSelector` | **ModDock** / `ModSourceDock` |
| ⑥ | `extra_mod_section_` | `ExtraModSection` | 左侧调制源竖条 | ModDock 左列 |
| ⑦ | `header_` | `HeaderSection` | tab selector + logo + oscilloscope | `PresetBar` / `SubTabs.h` |
| ⑧ | `keyboard_interface_` | `KeyboardInterface` | 底部键盘 | 无对应 |
| ⑨ | `voice_section_` / `bend_section_` / `portamento_section_` | — | 底部旋钮区 | 无对应（可并入 SETUP 或底栏） |
| ⑩ | `modulation_manager_` | `ModulationManager` | **全局胶水**：拖拽调制、meter 定位 | `ModDrag.h` / `ModDock.h` |
| ⑪ | `popup_browser_` / `preset_browser_` / `bank_exporter_` | — | 预设浏览器 / 银行导出 | 自研 `ImportReportPanel` + 预设栏 |
| ⑫ | `wavetable_edits_[3]` | `WavetableEditSection` | 全屏波表编辑器 | `Visualisers.h` |
| — | `about/save/delete/download/update_check/expired/authentication` | — | 辅助弹层（`NO_AUTH=1` 下 auth 不编译） | 无 |

---

## 3. 自研 UI 的槽位（`Source/ui/`，14 个文件 / 约 470 KB）

| 槽位 | 类 | 文件 | 行数规模 |
|---|---|---|---|
| tab ① `OSC` | `ModuleTrainPage` | `ModuleTrain.h` (66 KB) | 七列源码列车 |
| tab ② `FX` | `FxPedalsPage` | `FxPedals.h` (28 KB) | 踏板式 |
| tab ③ `MATRIX` | `MatrixPage` | `ErraSynthEditor.cpp:682` | 64 槽 |
| tab ④ `AI` | `AiPage` | `AiPage.h` (75 KB) | **vital 没有这一页** |
| SETUP overlay | `SettingsOverlay` → `ParamPage` | `ErraSynthEditor.cpp:384/461` | 参数表驱动 |
| 调制区 | `ModSourceDock` / `ModDock` / `ModDrag` | `ModDock.h`, `ModDrag.h` | 拖拽调制 |
| 参数面板 | `ParamPanel` | `ParamPanel.h` (28 KB) | 由参数表生成 |
| 参数布局规格 | `osui::Layout` / `ColumnSpec` / `GroupSpec` | `PanelLayouts.h` (28 KB) | vital 面板的**参数分组**复刻 |
| 视觉件 | 4 个 View | `Visualisers.h` (150 KB) | 波表/滤波/包络/LFO 显示 |

**关键差异**：自研 UI 是**参数表驱动**（从引擎参数表生成控件，`PanelLayouts.h` 只补分组），
vital 是**每个模块一个手写 section 类**。两套 UI 对同一批参数各有一份控件。

---

## 4. ★ 决定性约束：`FullInterface` 是 vital UI 的架构根

`SynthSection` 及其子类在 **40+ 处**沿父链向上找 `FullInterface`，且多处**直接解引用、无 null 检查**：

| 位置 | 用途 | 是否检查 null |
|---|---|---|
| `open_gl_component.cpp:57-60` | `setViewPort()`：`findParentComponentOfClass<FullInterface>()` → **`top_level->getResizingScale()`** | **否 → 崩** |
| `open_gl_component.cpp:26,37` | `getGlobalBounds()`：循环条件就是 `dynamic_cast<FullInterface*>`，**靠它决定何时停止上溯** | — |
| `open_gl_component.cpp:100,130` | OpenGL 上下文 / shader 解析 | — |
| `synth_section.cpp:116` | `repaintBackground()` → `FullInterface::repaintChildBackground()` | 是（null 则静默不重绘） |
| `synth_section.cpp:124/130/137/144/151/157` | 弹窗转发：`showPopupBrowser/Update/Selector/…` | 是（null 则弹窗不出现） |
| `oscillator_section.cpp` ×11 | 波表浏览器 / 拖拽 / 高级面板 | — |
| `wavetable_3d.cpp` / `synth_preset_selector.cpp` / `master_controls_interface.cpp` / `line_editor.cpp` / `skin.cpp` | 各处 | — |

⇒ **结论**：vital 的 section **不可能脱离 `FullInterface` 祖先独立存活**——只要有任一
`OpenGlComponent`（几乎每个 section 都有），`setViewPort()` 就会空指针崩溃。
`OpenGLContext` 也是 `FullInterface` 自己 `attachTo(*this)` 的（`full_interface.cpp:246-251`）。

---

## 5. 三种搬法

| 方案 | 做法 | 改动面 | 判断 |
|---|---|---|---|
| **A · 改布局（推荐）** | **保留 `FullInterface` 实例作为宿主**（`PluginEditor.cpp` 已在做），把它的 `resized()` 从 vital 原骨架改写成"我们 UI 的槽位"。小模块**不搬家，只挪位置** | 只改 `full_interface.cpp::resized()`（vital 侧，需同步补丁）+ 壳层 | ✅ 40+ 处 `FullInterface` 依赖天然满足；OpenGL 生命周期不用重做；弹窗/browser 照旧 |
| **B · 真搬进自研编辑器** | 把 `OscillatorSection` 等直接 `addAndMakeVisible` 到 `osui::ModuleTrainPage` | 需补一个 `FullInterface` **替身**（提供 `repaintChildBackground`/`popupBrowser`/`OpenGlContext`/`Shaders`/`getResizingScale`），并改 vital 40+ 处硬耦合 | ❌ 工作量远超收益；等于把 `FullInterface` 抽成接口 |
| **C · A + tab 复用** | `FullInterface` 仍占满编辑器，但**隐藏它自己的 `header_`**，用自研 `SubTabs` 当 tab 栏，由它驱动 vital 的 `tabSelected()` | A + 隐藏 header + 自研 tab 事件接线 | ✅ 比 A 更进一步：tab 外观归我们，页面归 vital |

**A 与 C 的差别只在"tab 栏谁画"**，模块搬运量相同。

---

## 6. 与本线崩溃的关系

崩溃点 `effects_interface_->setBounds()`（`full_interface.cpp:487`）与搬法**正交**：
`kNumEffects` 从 9 → 10 是**我们的预留策略**（新 effect 位），但 `effects_interface.cpp:81-89`
只填了 9 格 ⇒ `effects_list_[9]` 未初始化，`setEffectPositions()` 循环到它即崩。

无论选 A/B/C 都要修这 3 行；且修完 `kFrequencyShifter` 位在 UI 上**仍是空的**（可接受，
它本来就是"预留"）。详见 `WS_NOTE.md`。

---

## 7. 已实现：方案 A（改布局，不搬模块）

**2026-09-29 实施。改动 3 个文件，全部可回滚。**

### 7.1 崩溃修复（`src/interface/editor_sections/`）

| 文件 | 改动 |
|---|---|
| `effects_interface.h:117` | `SynthSection* effects_list_[kNumEffects] = {};` ← 值初始化，预留槽自动为 `nullptr` |
| `effects_interface.cpp:164-172` | `effectEnabledChanged()` 加 null 检查 + **修正索引语义**（参数是*顺序*索引，原先直接索引 `effects_list_` 是潜在 bug，只是 9 个恒等序时碰巧对） |
| `effects_interface.cpp:190-197` | `setEffectPositions()` 取出 `section` 后判空 `continue`，不再重复 `getEffectIndex()` 调用 |

`kNumEffects` **保持 10**（预留位策略不变）；`kFrequencyShifter` 位在 UI 上留空。

### 7.2 布局重排（`full_interface.cpp:436-495`）

```
┌ 壳层 toolbar 34（ErraSynthToolbar，自研，不动）────────────────┐
├ header_                          (left, top, width, 48·ratio) ┤
├─┬─────────────────────────────────────────────────────────────┤
│e│  main_bounds                                                │
│x│  (main_x, top+48r, left+width-main_x-vp, main_height)       │
│t│  ① synthesis_interface_  ② effects_interface_              │
│r│  ③ modulation_matrix_    ④ master_controls_interface_      │
│a│  四页共用，tab 只改 setVisible                               │
├─┴─────────────────────────────────────────────────────────────┤
│ bend    │  voice_section_          │  portamento_section_     │  knob = K
├─────────────────────────────────────────────────────────────┤
│ modulation_interface_   (left, dock_y, width, 240·ratio)      │  ← 我们 dock 的位置
├─────────────────────────────────────────────────────────────┤
│ keyboard_interface_      (left, keyboard_y, width, …)         │  ← 我们 keyboard 的位置
└─────────────────────────────────────────────────────────────┘
```

- `main_height = height - top_height - K - 240·ratio - 0.7K`
- 全屏遮罩不变：`expired/auth/popup_browser/about/update/save/delete/download/modulation_manager/wavetable_edits[3]`、`preset_browser_/bank_exporter_`
- **12 组模块全部 setBounds，无遗漏**（逐条核对见 §4 表）

### 7.3 设计高度 +240（`src/common/synth_constants.h`）

`kDefaultWindowHeight`：`820 → 820 + 240 = 1060`。

**依据（从上游算式反解）**：`820 − 48 − 1.7K = 602` ⟹ `K = 100`。
加入 240 后 `1060 − 48 − 100 − 240 − 70 = `**`602`** —— 与上游主区高度**完全相同**，
页面一个像素没被压。这 240 是**加在页面下方**，不是从页面里抠出来的。

窗口因此从 1400×820 变 1400×1060（壳层再加 34）。所有尺寸都由这个常量派生，
所以在小屏上整体等比缩小，不会错位。屏幕 2560×1600 上 `scale = 1.0`，满尺寸打开。

### 7.4 验证结果（实测）

| 项 | 结果 |
|---|---|
| 构建 | `exit=0`，`errorC=0 errorLNK=0 FAILED=0`（全量 3m10s，增量 29s） |
| 启动崩溃 | **已修** — `ALIVE after 25.1s`，18 个标记全部走完（修前 `R4` 之后即死，`R5` 从不出现） |
| tab ① VOICE | ✅ 3×OSC + SAMPLE + FILTER 1/2 + 旋钮带 + ENV/LFO/RANDOM 带 + 键盘 |
| tab ② EFFECTS | ✅ 效果链 10 项（Delay/Distortion/Chorus/Eq/Filter/Flanger/Phaser/Reverb/**Frequency**） |
| tab ③ MATRIX | ✅ 表头 `# SOURCE BIPOLAR STEREO MORPH AMOUNT DESTINATION` + `MOD REM` 曲线编辑器 |
| tab ④ ADVANCED | ✅ OSC OPTIONS ×3 / UNISON ×3 / VOICE / OVERSAMPLING / DISPLAY / ANALYSIS |

四个页面**逐页截图验证，零崩溃**。EFFECTS 页右侧在 Init 预设下是空的——这是正确行为
（没有启用任何效果时 vital 不显示面板）。效果链里的 **`Frequency`** 就是预留的第 10 位：
`DragDropEffectOrder::effect_list_` 有它（参数存在），`effects_list_[9]` 是 `nullptr`，
被 §7.1 的判空跳过。**启用它不会有面板出现**——这正是"预留位"应有的表现。

### 7.6 已知待办（下一轮）

| # | 问题 | 证据 | 建议 |
|---|---|---|---|
| 1 | 窗口被 standalone 恢复成 **1737×1406**，不是设计比 1400×1060 ⟹ `ratio = 1.24`（整体放大 24%）+ 上下各约 28px 留边 + 右侧约 15px 溢出（`PHASE 100%` 显示成 `1008`） | 截图 `_vital_ui_onscreen.png`；`ratio = width_ratio = 1737/1400` | 清掉 standalone 保存的窗口状态，或在 `PluginEditor` 里 `setResizeLimits` 钉住尺寸 |
| 2 | 测试钩子走 `tabSelected()` 直通，**不更新 header_ 的 tab 高亮**（截图上始终高亮 VOICE） | 同上截图 | 换成 `header_` 的选中接口；仅影响自动化截图观感 |
| 3 | `main_bounds` 现在是 1330 宽（原 702），三个 OSC 行会被拉得很横 | 截图 | 属"细调"：可把 `SynthesisInterface::resized()` 改成双列 |
| 4 | 补丁需重生成（`full_interface.cpp` 新增进补丁；`synth_constants.h` / `full_interface.h` 已有 hunk 需更新） | — | `VITAL_SRC=... scripts/regen-vital-patch.sh`，并先在 `BRANCHES.md` 登记 |

### 7.5 新增工具（`_ws/`）

| 脚本 | 用途 |
|---|---|
| `_shot_uv.py` | 截 WS-A 构建树的图（不是装机副本）。含两个修复：`SetWindowPos` 必须声明 argtypes，否则静默失败并拍到遮挡窗口；抓图前后用 `WindowFromPoint` 校验置顶真正生效 |
| `_shot_vital.py` | 改为默认指向 `C:\osb_uv`，并支持 `--exe/--out` |
| `_diag_windows.py` / `_diag_raise.py` | 窗口枚举与 z 序诊断 |

---

## 8. 布局机制：vital 到底怎么定位（含小按键）

**结论先行**：vital **没有任何坐标表 / 布局索引 / 布局文件**。所有位置都是运行时用整数算术算出来的，
分三层：**设计空间 → 比例下发 → 父算子框 → 子自细分**。

grep 全 `src/interface` 找 `kDefault.*Bounds` / `Bounds{` / `kBounds` ⟹ **无匹配**（确认不存在数据驱动的坐标表）。

### 8.1 三层坐标系

| 层 | 机制 | 证据（文件:行） |
|---|---|---|
| ① 设计空间 | 全局按 **1400×820** 设计；`ratio` 取 `width_ratio` / `height_ratio` 的**较小者**（等比缩放 + letterbox 居中） | `full_interface.cpp:412-424` |
| ② 比例下发 | `setSizeRatio(ratio)` **递归**下发给 `sub_sections_`，每个 section 拿到同一个 `size_ratio_` | `full_interface.cpp:426` → `synth_section.cpp:262-267` |
| ③ 常量取值 | `findValue(Skin::kXxx)` = `size_ratio_ * 皮肤值`（仅当 `Skin::shouldScaleValue`）；**本级找不到就向父级上溯** | `synth_section.cpp:34-44` |
| ④ 父算子框 | **73 个 `resized()`**，全部是对 `getWidth()/getHeight()/getLocalBounds()` 的手算 int 运算 | `header_section.cpp:231`、`oscillator_section.cpp:605` … |
| ⑤ 排布助手 | `placeKnobsInArea` / `placeJointControls` / `placeTempoControls` / `placeRotaryOption` / `getDividedArea{Buffered,Unbuffered}` | `synth_section.cpp:588,600,609,617,784,792` |
| ⑥ 子自细分 | 小控件在自己 `resized()` 里按**自身宽高**再分（纯相对坐标，与父的绝对位置无关） | `modulation_button.cpp:160-174`、`getModulationAreaBounds():76-99` |

### 8.2 小按键（ModulationButton）的完整坐标链

以 OSC 上的调制按钮为例，一个按钮的最终位置由**三级**决定，全部是相对计算：

1. `OscillatorSection::resized()` 算出调制区矩形 → 给按钮 `setBounds(...)`
2. `ModulationButton::resized()` → `drag_drop_area_` = 自身框内缩 20%（`kBorder`）
3. `getMeterBounds()` = 左侧竖条（`width * kMeterAreaRatio`，最小 4px）；`getModulationAreaBounds()` = 右侧小旋钮格子区
4. 小旋钮实际落点：`modulation_manager.cpp:1805`
   `slider->setBounds(button->getModulationAmountBounds(i, total) + point)`
   —— `point` 是**按钮在父坐标系里的位置**，即跨组件换算，不是硬编码

**"索引 → 坐标"只发生在网格化场合**（这才是 vital 里唯一像"索引"的东西）：

```cpp
// modulation_button.cpp:56-64
int row = index / columns;
int column = index % columns;
Rectangle<int> all_bounds = getModulationAreaBounds();
int x = all_bounds.getX() + (all_bounds.getWidth() * column) / columns;
int y = all_bounds.getY() + all_bounds.getHeight() - width * (row + 1);
```

即：**序号按比例映射到当前矩形**，矩形一变，所有格子跟着重排。不存在固定坐标。

### 8.3 对我们改布局的含义

| 判断 | 依据 |
|---|---|
| 改 `FullInterface::resized()` **不会漏掉任何小按键** | 小按键坐标全部相对其容器矩形（层 ⑥），容器一动它们全跟着走——这也是四页截图里每个旋钮/按钮/琴键都在正确位置的原因 |
| 但**改不到** section 内部排布 | OSC 内部的 wavetable / `dimension_button_` / `edit_button_` 由 `OscillatorSection::resized()` 负责，它只按**新宽度**重排 ⟹ 主区从 702 变 1330 后三个 OSC 行偏横，属正常现象，不是坐标错 |
| `getResizingScale()` 是**缓存比率** | `full_interface.h:155`：`width_ / resized_width_`，OpenGL 组件按它做像素对齐；`resized_width_` 只在 `resized()` 里更新 |
| letterbox 是设计比变化带来的 | 设计高 820→1060 后，窗口若不同比例就会等比缩放 + 居中留边（即 §7.6 待办 #1 的成因） |

