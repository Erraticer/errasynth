# UI 缺口台账 —— 自研 UI vs vital 原生

> 来源：`_ws/ALL_MODULE_AUDIT.md`（2026-10-03，`main @ 14cace5`）、`_ws/FX_VS_VITAL_AUDIT.md`
> 口径：**在线权威普查**（standalone 同进程起控制端口 `cmd:list`）—— 786 个真实控件。
> 离线工具（`tools/param_coverage.py`）会虚报约 20 条，**以在线数为准**。
> 用法：做完一项把「状态」改成 `✅ 已修 <commit>`。新增缺口直接在对应模块下追加，ID 用 `<模块字母>-<序号>`。

## 结论一句话

**接线层面已满分**：786 个控件零遗漏、零幽灵（`named-but-absent = 0`）。
差距全在**「看得见」和「够得着」**。

| | 数值 |
|---|---|
| 在线控件 | 786 |
| layout 点名的幽灵参数 | 0 |
| 引擎 138 个 DSP 槽里的死槽 | 2（`vocal_tract` 的 kTongueHeight / kTonguePosition） |
| 调制器数量（ENV/LFO/RND/MACRO/MATRIX） | 6/8/4/4/64，与 vital 逐个相等 |

---

## OSC 页（源列车）

现状：4 列 —— OSC1/2/3 + 合并 FILTER 列，列宽 `{246,246,246,266}`（`Source/ui/PanelLayouts.h:296-299`，实测每列落到 258）。
每列 = 一张 `WaveView`（3D / 2D / SP 三视图 + 拖拽 scrub + 帧条）+ 主旋钮行 + chip 切换的次级旋钮组。

| ID | 缺口 | vital 参照 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| O-0 | **重复控件 bug**：`filter_1/2_model`、`filter_1/2_style` 同时出现在 OSC 页滤波器图的名条 **和** SETUP→MORE 的 4 个下拉里 —— 编辑器没 claim 这 4 个名字 | — | 4 行 | P0（是 bug 不是设计） | ⬜ |
| O-1 | **没有波表编辑器**（vital 有整套：`wavetable_edit_section.cpp` 808 行 + `WaveSourceEditor` 手绘波形 + 谐波幅值/相位两个 `BarRenderer` + `WavetableOrganizer` 160 行 + component list + playhead） | `src/interface/editor_sections/wavetable_edit_section.*`、`src/interface/wavetable/**` | 独立立项 | P1 | 🚧 **进行中** —— 方案 A 探针已跑通到「差一处空指针」，见下 |

已对齐（别再当缺口）：`osc_N_view_2d` 徽章、UNISON 六参数、MORPH、HI-RES 开关、NOTRACK、模型/风格切换（滤波器图上的名条 `< Analog : 12dB >` 就是编辑器）。

### O-1 探针结论（方案 A = 复用 vital 的 `WavetableEditSection`）

报告：`_ws/WT_EDITOR_PROBE.md`（含完整实测日志、耦合面普查表、补丁代码、复现步骤）。

| 问题 | 答案 |
|---|---|
| 能跑起来吗 | 构造 ✅ / Skin ✅ / GL 3.2 (GLSL 1.50) ✅ / 全部 shader ✅ / 全树 `initOpenGlComponents` ✅ —— **只有"画"炸** |
| 崩在哪 | `OpenGlComponent::setViewPort` 里写死的 `FullInterface` 祖先假设（`open_gl_component.cpp:57`），紧接 `:100` 的 `setScissorBounds` 同一写法。全树 `findParentComponentOfClass<FullInterface>` 共 32 处，其中**无 null 保护的 7 处**，子树里只有这 2 处 |
| 补丁面 | **1 个文件 / 4 个函数**（`open_gl_component.cpp`：两个函数各 2 处 + 两个匿名 ns helper 加 root 形参） |
| 补丁锚点 | `OpenGLContext::getTargetComponent()`（**不是** `getTopLevelComponent()`，后者仍带窗口屏幕坐标）。对 vital 正常路径**逐位不变**，因为 `full_interface.cpp:253` 就是 `attachTo(*this)` |

### ⚠ O-1 落地前置（不写下来一定会踩）

1. **`src/interface/**` 不再是 dead code。** `patches/vital-errasynth.patch` 的 banner 现写着
   "ErraSynth never draws that editor - it has its own - so those hunks are dead code kept alive
   only to keep the build green"。A 方案落地后这句话就**变成假话**，`patches/README.md:68` 的
   "用 grep 找标记"清单也同时失真。banner 由 `scripts/regen-vital-patch.sh` 的 heredoc 生成
   ⇒ **要改脚本 + README**，否则下一个人会被误导。
2. **改 `D:/vital` 必须回写 patch。** `D:/vital` = `vital-src` 快照 + `patches/vital-errasynth.patch`；
   `scripts/setup-vital.sh --force` 会 `rm -rf D:/vital` 重建。**直接改树而不回写 patch 的编辑
   下次重建就静默蒸发。** 正确流程：改树 → 打 `// OpenSynth fork patch` 标记 →
   `scripts/regen-vital-patch.sh` → `scripts/setup-vital.sh --check`。
3. **A 不白拿的东西**（要自己接，不吹）："Save to Wavetables"、Exit 按钮、
   6 个弹出菜单 helper、overlay 的迷你控制面板与 overlay 配色。

> 顺带排掉两条错路，别再试：**插一个空 `FullInterface` 祖先**——`getResizingScale()`
> 全树只有一个声明且**非虚**（`full_interface.h:157`），默认构造不给 `width_`/`resized_width_`
> 赋值 ⇒ 除零。**旧草案"退到 `getTopLevelComponent()`"**——会带进窗口屏幕坐标，已作废。
>
> 另：`wavetable_3d.cpp:202/659` 看起来像下一个崩点，但 **`WavetableEditSection` 不持有
> `Wavetable3d`**（那个 3D 视图属 `OscillatorSection`）。将来若搬 `OscillatorSection`，
> `:659` 会变成新的必补项。

---

## FX 页（踏板板）

现状：10 个踏板，顶栏是真实信号顺序（读 `effect_chain_order`，拖拽改写），每踏板一个 LED 开关。

| ID | 缺口 | vital 参照 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| F-1 | 10/10 个效果**都没有专属可视化**（自研 `FxPedals.h` 781 行全文无曲线绘制，唯一图形是 LED） | DIST 454+136 / CHOR 249+201 / FLAN 135 / PHAS 144 / **COMP 172（可拖拽三频段）** / **EQ 162+87** / DELAY·REV 420 | 大 | P1 | ⬜ |
| F-2 | 116 个参数里 **76 个在 UI 上完全没有入口**（每踏板只露 `spec.face` 的 4 个旋钮；`fullCells_` 已建好但 `setVisible(false)` 封存，而 `claimedParams()` 又把 116 个名字全登记成"已认领"→ 不会掉进 MORE） | vital 每踏板全参数可及 | 中 | P1 | ⬜ |

已对齐：116 个参数**逐个存在**，`named-but-absent: 0`。DIST 的 `amount/phase/spread` vital 自己也不摆；COMP 的 `low_band_unused`、DELAY 的 `delay_time` 是废弃/迁移名，本 build 不创建。

> 便宜的点：`fullCells_` 已经建好了，F-2 只差一个"展开"开关 + 重排。

---

## MATRIX 页

现状：64 行 × 5 控件（amount / power / bipolar / stereo / bypass），视口滚动，空槽折叠。

| ID | 缺口 | vital 参照 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| M-1 | 行内**不能指派**源与目标 —— `src`/`dst` 是只读 `juce::Label`（`ErraSynthEditor.cpp:565-568`），建线唯一途径是从 dock 拖到目标控件 | `modulation_matrix.cpp:328/336` 两个 `ModulationSelector` 下拉（vital 的主要建线方式） | 小~中 | P1 | ⬜ |
| M-2 | 没有 **modulated remap 曲线**编辑（vital 有 `grid_size_x/y` + 涂改曲线 + `MOD REMAP n`）—— 这些不是引擎参数而是引擎状态，**引擎支持**（`synthesis/modules/modulation_connection_processor.h:48-50` `processAudioRateRemapped`） | `modulation_matrix.cpp` | 中 | P1 | ⬜ |
| M-3 | 没有实时调制读数（vital `ModulationMeterReadouts` + 每行 meter） | `modulation_manager.cpp:403/511` | 小 | P2 | ⬜ |

已对齐：320 个控件全接（64 行 × 5）；旋钮上的调制环有（`ControlWidgets.h:345`）。

---

## 调制器（ENV / LFO / RANDOM）+ dock

**结论：对等，且"三族同屏可对比"优于 vital**（`ModDock.h:29-39` 有论证）。ENV/LFO/RND/MACRO = 6/8/4/4，与 vital 逐个相等。

| ID | 缺口 | vital 参照 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| P-3 | `sync` / `tempo` / `frequency` 三个常驻格没有联动隐藏 —— 选 Seconds 后 tempo 格仍可写，写了没效果 | `tempo_selector.cpp:56-62/89-113`（5 模式枚举，选中后隐藏不相干滑块） | 小 | P3 | ⬜ |

---

## SETUP 覆盖层 + 全局区

现状：6 个 ParamPanel（VOICE / PORTAMENTO / WHEELS / GLOBAL / DISPLAY / MIX）+ MORE 兜底 + ANALYSIS（示波器 + 频谱）+ LIBRARY 三目录框。

| ID | 缺口 | vital 参照 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| S-1 | 没有输出电平表（自研全 UI 零电平表，grep `levelMeter\|PeakMeter\|getMagnitude` 在 `Source/ui/` 全空） | `volume_section.cpp:55-60` `PeakMeterViewer` 左右各一 | 小 | P2 | ⬜ |
| S-2 | 预设浏览器深度：单目录弹窗列表 vs vital 全屏浏览器（分类/搜索/收藏，1075+1401 行） | `preset_browser.cpp`、`popup_browser.cpp` | 大 | P2 | ⬜ |

已对齐（曾误判成缺口）：屏幕键盘（`ErraSynthEditor.h:518` `MidiKeyboardComponent`）、预设条（点名弹列表 / `‹ ›` / SAVE 三格式 / 导入报告 / 控制端口显示）、分析视图（示波器 + 频谱，位置不同能力相同）。
`tuning` / `frequency_display` / `skin` 本 fork 引擎表里根本没有 → 不适用。

---

## 自研独有（vital 无对立面，不算缺口）

- **MODULES 页**：wasm 用户模块台（load / collect / 每模块卡 + 旋钮 + 说明），运行在效果链之后、输出抽取之前。净增能力。
- **AI 页**：3833 行，默认落地页 + 首个 tab，工具调用卡 + 毛玻璃抽屉 + 本地库目录。工作归 Muse 线（`ws/agent-preset`）。

---

## 下一轮别再重扫（白名单）

| 项 | 为什么不是缺口 |
|---|---|
| `sub_*` 8 个参数（看着像"整个 SUB 模块没 UI"） | legacy：vital 0.5.0 起 sub 即 OSC 3，引擎只做迁移读取（`load_save.cpp:736-737` 把 `sub_on` 迁到 `osc_3_on`），合成侧零引用 |
| `compressor_low_band_unused` / `delay_time` / 12 个 `filter_N_*_input` / `filter_fx_filter_input` | 参数表里有、本 build 不创建（共 22 条），在线报告已单列 |
| `osc_N_view_2d` ×3 | 由 `WaveView` 的 2D/3D/SP 徽章拥有，`ErraSynthEditor.cpp:1830` 运行时已 claim（离线工具看不到这段簿记，故虚报） |
| FX 116 参数接线 | `named-but-absent: 0` |
| 调制器 / 宏数量 | 与 vital 逐个相等 |
| 键盘 / 预设条 / 示波器+频谱 / 调制拖拽 / 右键调制菜单 / 效果链拖拽重排 | 全都在 |
| 引擎未接线能力 | 138 个槽里只有 2 个死槽 |

---

## 顺手要清的（P3）

| ID | 事项 | 位置 |
|---|---|---|
| C-1 | 零引用死代码：`LfoShapeView`、`MacroBarView` | `Source/ui/Visualisers.h:1629`、`:2864` |
| C-2 | 密集格里的下拉标签截断（`OVERSAMP` / `SPECTROG` / dock 里的 `Te ▾`） | `Source/ui/ControlWidgets.h:533` 有既有注释，属可读性 |
| C-3 | `UI_LAYOUT_MAP.md` 已过时且方向错误（待办全是 vital 线的） | 建议改名或标注废弃 |
| C-4 | `Source/ui/ErraSynthEditor.cpp:1900-1903` 注释断言 "scope needs nothing" 与事实不符（组件不会自发重绘） | 要么补 `scope_.repaint()`，要么改注释 |

## 已确认的非问题（别再当 bug 修）

- FX 卡上下留白是**设计语言**（`FxPedals.h:188-191`）；`fullCells_` **有意封存**（`:230-234` "留给下次改版"）。
- 4 处零调用函数全是**备用 API**（都有注释）：`ParamPanel::setHeaderView`、`FilterResponseView::activeFilter`/`setShowsOtherFilter`、`FxPedal::selectedEffect`。
- PORTAMENTO 的 SCALE/FORCE/LEGATO 灰圆盘是**开关**（`isSwitch()` 判定 → `ParamPanel.h:82` 交 `SwitchCell`），不是没接线的旋钮。
- SETUP 的 OUTPUT 示波器是零幅值直线：`oscilloscope_memory_` 只在新音符按下或触发周期到点才 copy（`/d/vital/src/common/synth_base.cpp:645/671`），**上游行为**。
- `PedalStrip` 选中"无消费者"是错的：`FxPedals.h:675-676` → `:733-735` 点亮 FILTER-FX 提示条 + 跳转按钮。
