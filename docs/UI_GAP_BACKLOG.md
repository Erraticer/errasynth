# UI 缺口台账 —— 自研 UI vs vital 原生

> 来源：`_ws/ALL_MODULE_AUDIT.md`（2026-10-03，`main @ 14cace5`）、`_ws/FX_VS_VITAL_AUDIT.md`
> 口径：**在线权威普查**（standalone 同进程起控制端口 `cmd:list`）—— **850** 个真实控件 / **872** 个引擎参数。
> ⚠ **计数基数换过一次，本文正文里出现的 786 / 808 都是那之前的数，勿当现状**：`3be20f8`
> （2026-10-01，模块 API 线并入 main 的「S4 参数槽」）之后两处各 **+64** —— S4.1 往 `parameter_list`
> 末尾追加「8 个链位 × 8 参数」= 64 个引擎参数（808 → **872**），S4.2 让 `UserModuleRack` 为这 64 个
> 名字逐个 `createBaseModControl()`（786 → **850**）。**两边的缺口 22 条不变**（872−850 = 808−786）。
> 判据以运行期为准，别读本文的数字：`scripts/_acceptance.py` 里 `WANT_CONTROLS = 850` /
> `WANT_ENGINE_PARAMS = 872` 就是这两个数。
> 离线工具（`tools/param_coverage.py`）会虚报约 20 条，**以在线数为准**。
> 用法：做完一项把「状态」改成 `✅ 已修 <commit>`。新增缺口直接在对应模块下追加，ID 用 `<模块字母>-<序号>`。

## 结论一句话

**接线层面已满分**：850 个控件零遗漏、零幽灵（`named-but-absent = 0`）。
差距全在**「看得见」和「够得着」**。

| | 数值 |
|---|---|
| 在线控件 | 850 |
| 引擎参数 | 872（在线控件是运行期活 map，比静态表少 22 —— 表里的名字未必有模块去实例化它） |
| layout 点名的幽灵参数 | 0 |
| 引擎 138 个 DSP 槽里的死槽 | 2（`vocal_tract` 的 kTongueHeight / kTonguePosition） |
| 调制器数量（ENV/LFO/RND/MACRO/MATRIX） | 6/8/4/4/64，与 vital 逐个相等 |

---

## UI 语汇收口（2026-10-11，`5a1dd32`）—— 方案甲第一批：四种「选一个」→ 一种、三种「开/关」→ 一种

erra 的口径是「语言太不简并」。量化后的现状（逐行深色像素扫描真实帧，见 `_ws/_r_cmp_osc.png`）：
说「选一个」有 **4 种画法**（填充药丸 / 描边药丸 / 平面段 / 只有文字），说「开/关」有 **3 种**
（`On` 药丸 / 6 点阵 `QUANT` / 纯文字 `MIDI TRACK`）。neu 是有光照模型的语汇，预算支持不了七种说法
—— C6 已定案「**颜色=分区、状态=形状**」，本轮把它贯彻到这两个控件族。

**落地四处（`Source/ui/ControlCells.h` + `Source/ui/ModuleTrain.h`，2 files，+118/−32）**：

| 处 | 位置 | 改前 | 改后 |
|---|---|---|---|
| 开关 | `ControlCells.h:1228` `SwitchCell::paintOverChildren` | 占满格的 accent 色块 + `On`/`Off` 文字（实测 35×25 逻辑） | 居中**方块 + 白勾**；边长 `jlimit(14, 26, side×0.62)` 与格子解耦 ⇒ 列里/组行里/dock 里读作同一个控件 |
| 组行 | `ModuleTrain.h:586` `paintGroups` | accent 10% 平面 wash + 30% 平面段（`WAVETABLE` 选中段 82×33） | `neu::inset` 槽 + `neu::raised` 块 |
| 双 pill | `ModuleTrain.h:478` `PairTabs::paintPill` | 描边药丸，选中 = 填充 + 0.80 描边 | 同一对原语（槽 + 块），两组 pill 不再各自漂移 |
| chip | `ModuleTrain.h:113` `train::Chip::paint` | 选中 = 填充 + 0.80 描边 | `raised` 块，**描边去掉** —— neu 语言里没有线（`NeuStyle.h` 只有 fill + rim） |

**为什么先打这四处**：它们的共同病是「形状承载了本该由颜色承载的分区信息、反之亦然」。
`MIDI TRACK` 与 `QUANT` 相邻时两者读作同一族 —— 而**方块+勾是选择器永远不是的那两样东西**，
两种语义从此不用比宽度来区分。

**全部在 neu 分支上收口，flat 一行未动** ⇒「flat 逐像素零差异」判据继续成立
（`NeuStyle.h` 的 `neu::on()==false` 一律走 `fillRoundedRectangle` 平面路径）。

**验证（真帧，同一窗口区域，PrintWindow；改前 `shots_skin/oscraw.png` vs 改后 `shots_skin/vocab1.png`）**：

| 判据 | 值 |
|---|---|
| 全帧差异 | **93460 px / 1741149（5.4%）**，`bbox (9,133,1581,901)` |
| 变化带 | **5 条，全部命中被改控件，没有第六处**：<br>· y 133..160 x 1185..1406 —— FILTER 的 `FILTER 1/FILTER 2` tab 行（`paintPill`）<br>· y 363..383 x 1188..1281 —— FILTER 的路由 chips `OSC1/OSC2/OSC3/SMP`（`paintPill`）<br>· y 391..441 x 9..1580 —— 四列的 `WAVETABLE\|UNISON\|MORPH` 组行（`paintGroups`；跨度=全宽，因三列 + FILTER 都有）<br>· y 454..491 x 328..1564 —— 各列第一行开关（`SwitchCell`；**不含 x<328**，PITCH 列没有开关）<br>· y 874..899 x 801..1561 —— dock 的开关（`SwitchCell`，dock 复用同一个类） |
| 槽外表面 | **逐点相同** —— frame bar 等其它凹槽未受影响 |
| 槽内取色 | `(232,236,244)` = 槽外表面色 ⇒ 新凹槽只是 rim，不再是一块蓝（⚠ 采样点必须落在**未选中**段：`x=420` 会落到 OSC 2 的 lit `WAVETABLE` 上报 `(187,208,244)`，那是选中块不是槽） |
| 语法 | `_ws/_syntax_check_tu.py` **2/2 OK**（`ErraSynthEditor.cpp` + `PluginProcessor.cpp` —— 唯二同时覆盖这两个头的 TU） |
| 构建 | 三目标 20.2s / 5.2s / 4.6s，`errorC=0 errorLNK=0` |
| 安装点 | `sync-build.sh` 末行 `all destinations match`；安装点帧 vs 构建树帧 **y≥100 零差异**（3311 px 全是顶栏 `control :976N` 端口读数，每次启动不同，属已知噪声） |
| 包 | `ErraSynth_v0.4.0_5a1dd32_2026-10-11`，70 MB，**无 `_dirty`**（`19f3b08` 已把 `site/` 从 dirty 判据里豁免） |

**方案甲还剩两项（本轮未做 —— 都会大面积改 flat 外观，等 erra 点头）**：

- **② 读数框**：`ControlKnob` 的 `setTextBoxStyle(TextBoxBelow, …)`（`ControlWidgets.h:275`）→ 值不常驻
  （拖动/悬停浮出；dock 的 `setCompact` 已有 `NoTextBox` 先例，`ControlWidgets.h:391-400`），行高 67 → 约 55。
  ✅ **已落**：`0295965` 先做 OSC 那条 train（行高 67→34，把这 12px 还给行高）；
  `aa23efb`（2026-10-11）把 **`ParamPanel` 这条路**也接上（**dock 的 ENV/LFO/RND + 标签页**），
  **默认 on、不做成调用方的开关**（漏一个 panel 就会读成不一致）。dock 的高度是固定的 ⇒ 这 12px
  进的是**旋钮**：`dial` 变大（`NoTextBox` 把整个格子交给旋钮，直径 = `jmin(格宽, 格高, 94)`）。
  验收：`_ws/_dock_readout_probe.py`（行为，改前 0 条 `readout` / 改后 ENV 六个参数都有）+
  `_ws/_page_readout_shot.py`（像素，SAMPLE 页 `changed>24: 22337 px`），图 `_ws/shots_dock/pair_sample_page.png`。
  · `FxPedals.h:1054` 自己 new 的 `KnobCell` 是**另一条路**（不经过 `ParamPanel`）。
  ✅ **`2f3023b`（2026-10-11）补上这最后一处**：`buildCell()` 里对 `KnobCell` 调
  `setFloatingReadout (true)`，十个踏板共用这一条路 ⇒ **全编辑器不再有常驻读数框**。
  详情带的理由和前面两处都不同：那行**有 room**，读数框花掉的是**旋钮自己的尺寸**
  （`NoTextBox` 把整个格子交给旋钮）⇒ 行高 60 = 11 caption + 12 读数框 + 37 dial
  变成 11 + 49，**dial 37 → 49**（红弧横向跨度实测 37 → 49 px）。最窄的 COMP
  （11 列、格子压到 78 宽）仍 > 49 ⇒ 没有一格被宽度卡住，全部踏板一致。
  验收：`_ws/_fx_band_readout_probe.py`（行为，瞄 FX 页自己发布的
  `detail screen … pedal N cells C cols K view …`）—— 改前 DIST 扫 206 点 `readout 0 条`；
  改后 DIST **5/5**（DRIVE / FILTER BLEND / FILTER CUTOFF / FILTER RESO / MIX，两个选择框
  本来不出气泡）、COMP **18/18**；像素 `_ws/_page_readout_shot.py`（SAMPLE_TAB=FX）——
  **踏板条 0 px / dock 0 px / 键盘 0 px**，差异只在详情带内且右界 x 706 < 图中左边缘 735
  ⇒ 右边那块响应图逐像素未变；几何 `view (448,0,586,125)` 与 `(950,0,84,125)` 改前=改后。
  图 `_ws/shots_dock/pair_fx_band.png`。
  ⚠ **两个读数的正则都踩过同一个坑**：`traceReadout` 把参数名和读数**原样拼进 trace**，
  两者都含空格（`DELAY TIME`、`8.00 st`），而 `\S+` 只吃一个词 ⇒ **静默漏报**。实测影响面：
  LFO 面板 **6 个只数出 2 个**（丢掉的正是四个带空格的），FX 的 DIST **5 个只数出 1 个**
  （只剩 MIX）。改用非贪婪 `(.+?)` 并以 `  value ` / `  screen ` 为锚。**改读者之后，
  对照的另一侧必须用同一个读者重跑** —— 否则两侧读者不同。
- **③ 波表下空槽 → 读数行**（`PanelLayouts.h` 的 `oscColumn` 值槽 + `ModuleTrain.h` 列组装）。

⚠ **做了这两项，「flat 逐像素零差异」判据必失效**（它们改的就是 flat 也会走的布局/字号）
⇒ 流程须换成「**冻结新参考帧 + 逐改动 A/B 对照**」，需 erra 明示同意后再动。

---

## OSC 页（源列车）

现状：4 列 —— OSC1/2/3 + 合并 FILTER 列，列宽 `{246,246,246,266}`（`Source/ui/PanelLayouts.h:296-299`，实测每列落到 258）。
每列 = 一张 `WaveView`（3D / 2D / SP 三视图 + 拖拽 scrub + 帧条）+ 主旋钮行 + chip 切换的次级旋钮组。

| ID | 缺口 | vital 参照 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| O-0 | ~~**重复控件 bug**：`filter_1/2_model`、`filter_1/2_style` 同时出现在 OSC 页滤波器图的名条 **和** SETTINGS→MORE 的 4 个下拉里 —— 编辑器没 claim 这 4 个名字~~ | — | 4 行 | P0（是 bug 不是设计） | ✅ **已修**（`ErraSynthEditor.cpp:1852-1864`；实测 MORE 7 → 0） |
| O-1 | **没有波表编辑器**（vital 有整套：`wavetable_edit_section.cpp` 808 行 + `WaveSourceEditor` 手绘波形 + 谐波幅值/相位两个 `BarRenderer` + `WavetableOrganizer` 160 行 + component list + playhead） | `src/interface/editor_sections/wavetable_edit_section.*`、`src/interface/wavetable/**` | 独立立项 | P1 | ✅ **方案 A 已验证可行** —— 渲染实测 900+ 帧无 fault，见下 |
| O-1b | ✅ **波表编辑器已接入 OSC 页**：**双击**任一振荡器的波表图打开（单击/拖拽仍是「scrub 帧」，Serum 的手势），**ESC 或再双击**关闭；编辑的是**被双击的那个 OSC**（不再硬编码 0）。仍要自接的：`Save to Wavetables`、6 个弹出菜单 helper、overlay 迷你控制面板与配色 | `Visualisers.h`(`WaveView`)、`ModuleTrain.h`(`ModuleColumn`/`ModuleTrainPage`)、`ErraSynthEditor.{h,cpp}`、`WavetableEditorOverlay.{h,cpp}` | 见下 | P1 | ✅ **已实现** |
| O-1c | **覆盖层里那一份**「未接的边角」（**不是** O-4）。实测后的真实清单是 **3 个死控件 + 1 处菜单耦合 + 2 处配色**，不是原先写的「2 项 + 6 helper」：① `saveAsWavetable()` 找 `FullInterface`，无则**静默**；② `exit_button_`（✕）**台账漏记**，同样找 `FullInterface`；③ `resynthesizeToWavetable()` 找 `SynthGuiInterface`（本产品的 `ErraSynthAudioProcessorEditor` **本身**就是 `SynthGuiInterface`，所以它靠树就能走通 —— 但宿主改为**直接交 synth**，因为宿主手上那个才是权威）；④ **`SynthSection::showPopupSelector` 也找 `FullInterface`** —— 这才是 ①②③ **点都点不到**的原因（菜单按钮点了什么都不弹，静默）；⑤⑥ 两处 overlay 配色守卫（`wavetable_component_overlay.cpp:27`、`wave_source_overlay.cpp:112`）。⚠ 与 O-4 是**两处不同的菜单**：O-4 是自研 OSC 页波表图的右键菜单（已做），这里是 vital 编辑器**内部**那条按钮链 | `/d/vital/src/interface/editor_sections/wavetable_edit_section.cpp:86-97/408-419/688-713`、`synth_section.cpp:116-160`、`wavetable/overlays/*.cpp` | 中 | P3 | ✅ **已修**（两个新钩子 `SynthSection::hostPopupSelector` + `WavetableEditSection::setHostSynth/setHostSaveWavetableCallback/setHostCloseCallback`；宿主用原生 `juce::PopupMenu` 弹在按钮旁 —— 与 O-4 同一套观感。**实测 3/3 PASS**，见下） |
| O-1d | **整页自绘波表编辑器**（不再托管 vital 的 `WavetableEditSection`）。2026-10-07 实测认定托管的代价已超过收益：① 两条频谱 `BarRenderer` 取不到皮肤色 ⇒ 纯白 `#ffffff`，且 1025 bin 画在 1030px 上柱宽 4px/槽位 1px ⇒ 幅值糊成实心白板、相位糊成 12px 条码（详见上「更正」）；② 底部三分之一（元件列表 / 帧网格 / playhead）没有可辨识内容；③ GL 关掉组件绘制（`setComponentPaintingEnabled(false)`）⇒ 连 ✕ 都放不了，**没有任何可见关闭控件**。**示意图 + 8 区域 y/h 规格**：`_ws/wt_editor_mockup.html`（生成器 `_ws/_wt_mockup.py`，改常量重跑即出图；⚠ 已同步成 **1060×701** —— 旧记录的 742 是错的，见右列）。引擎侧数据（`getWavetable()->getBuffer(i)` / `frequency_domain` / 9 类元件 + 关键帧）全部复用，只重画 | `Source/ui/WavetableEditorOverlay.*`（**保留不删**）、新增 `Source/ui/WavetableEditorPage.h`（header-only） | 大 | P1 | ✅ **第一期（只读骨架）已落、已装机：`1f4b5b3`（2026-10-07）** —— erra 定 A。新页 `Source/ui/WavetableEditorPage.h`（**header-only，CMake 不动**，纯 JUCE 绘制 ⇒ **PrintWindow 能拍真像素**，旧覆盖层是 GL 只能整屏抓）：8 区域 **44+22+270+68+66+6+66+22 = 564**、时间轴 = `metrics::kHeight − 564` = **137**（**余额不是第九个常量**）；三处真数据 = min/max 波形包络 + 竖向帧滑条 / **1024 复 bin → 64 柱**幅相频谱（峰值保持、对数轴）/ 组件列表 + 80 格帧网格 + 关键帧记号；**全页唯一写口 = `osc_N_wave_frame`**。⚠ **编辑器真实高度是 701 不是 742**（`ErraSynthTheme.h` 的算术 34+24+311+256+76）—— 第一版按 742 写，被页面自己的 `static_assert` 拦下。⚠ 老覆盖层**不删**：它是全树唯一走 vital `open_gl_component.cpp` 那条路的东西 = fork 补丁的**回归测试**，仍由 `ERRA_SYNTH_WT_EDIT` 驱动 |

| O-1e | **自绘波表编辑器·第二期（编辑能力）**：第一期只读，页内直书 `READ-ONLY - COMPONENT CONTROLS LAND NEXT`。三块待做：① **组件列表编辑** —— 增删（`+ ADD COMPONENT` 的 9 类选单，`WavetableComponentFactory` 给名，`kNumSourceTypes = 3` 是源/修饰分界）、重排、行右键菜单；⚠ **vital 没有"逐元件启用"字段** —— section 菜单里的 Power 是 **Power Scale**（振幅轴开关），别假装有 enable ② **上下文条右半 ~20 个参数旋钮**（`ControlKnob`/`ControlSwitch`/`AmountBar` 都在，缺的是绑定） ③ **波形画布上的 9 类元件手柄**（vital 在 `wavetable/overlays/*` 每类一套） | `/d/vital/src/interface/wavetable/overlays/*`、`common/wavetable/wavetable_component_factory.cpp` | 大 | P1 | 🟡 **部分已落**：**画布第一块 `4046811`（2026-10-11）** —— 选中 Wave Source 时可直接在波形区拖画（写 `time_domain` → `toFrequencyDomain()` → 拖动 `render(position)` 单帧 / 松手 `render()` 全表，粒度同 `wavetable_edit_section.cpp:469-478`），右键 Clear / Flip vertical / Flip horizontal；不是 Wave Source 就不响应并写明原因；上下文条由 READ-ONLY 改为 `DRAWING KEYFRAME <n> OF N`。验收 `python _ws/_wt_draw_probe.py`（`wtpaint 449..1048`、33 采样点 12 个移动）。**画布第二块 `a686c44`（2026-10-11）** —— 改画**离当前帧最近的那个关键帧**（`editKeyframeIndex()`：1 个直接取 0；多个按 `\|keyframe->position() - frame_\|` 取最小、等距取**低位**；`frame_` 用**驱动后**的值 ⇒ LFO 扫 `osc_N_wave_frame` 时被编辑的关键帧跟着走），上下文条印**真实序号**（原来写死 1）；顺手修 `publishGeometry()` 去重 stamp 漏 `frame_`（帧一动、表没动时会把上一帧的答案当新答案发出去）。验收 `python _ws/_wt_kf_probe.py` —— 默认 patch 只有 1 个关键帧、这条分支走不到，所以探针自造 3 关键帧（position 0/4/8）预设经控制口 import：frame 0/4/6/8 → `kfi` 1/2/2/3、`kfpos` 0/4/4/8（6 等距取低位），且在 frame 4 拖一笔后第 2 个关键帧 13/32 采样点变化、**第 1 个 32/32 逐点未变**（写入没泄漏到第 0 个）。ⓘ **原条目的口径要修**：vital 波表侧**没有**画笔按钮（`togglePaintMode` 空实现，只能 Ctrl+拖），顶层时域画布本来也只读、可编辑的是 overlay 自造的那一份 ⇒ 画布必须**按元件类型分别实例化**；且原条目**漏了关键帧层（organizer）**，四层应写作：结构 / **关键帧** / 参数条 / 画布。剩余：① 结构 ② 参数条 ③ 其余元件的画布 ④ 关键帧层 |

| O-2 | ~~**`transpose_quantize` 表达不了取值**：参数表里它是 `0..8191` 且 `string_lookup == nullptr`（`synth_parameters.cpp:519`），而 `isSwitch`/`isChoice` 都要求有字符串表（`ControlWidgets.h:173-181`）⇒ 落进 `KnobCell`，成了「0..8191 的旋钮」~~ | `src/interface/editor_components/transpose_quantize.*` | 新控件 | P1 | ✅ **已修**（`QuantizeCell`/`QuantizeCallOut`，几何照搬 vital、类不搬；实测点 0/4/7 + Global Snap 写到 **4241**） |
| O-3 | ~~**没有 Text to Wavetable**（vital：`ttwt_` 文本输入 + `ttwt_settings_` 语言菜单 + `ttwt_error_text_`，`oscillator_section.cpp:465-492`）。`grep -rni "ttwt" Source/ui/` 零命中。**它需要联网**（错误文案就是 "Check internet connection"）⇒ 要不要搬是产品决定~~ ⚠ **"需要联网"只对 vital 那份实现成立，不是这个功能的性质**：上游的 URL 前缀与 Firebase 凭据**本身就是空串**（`oscillator_section.cpp:137`、`authentication.h:59-61`）⇒ 它**发布版也永远只回那句错误文案**。本产品改用 **Windows 自带的 SAPI**（`ISpVoice` + `ISpStream`）在本地渲染句子，不联网、不加第三方库、不增安装包体积（`sapi.lib` 只带进 GUID 数据，见下「无新增 DLL 依赖」） | `src/interface/editor_sections/oscillator_section.cpp:465-492`；自研落点 `Source/ui/SapiSpeech.{h,cpp}` + `Visualisers.h`(`WaveView`) | 独立立项 | P2 | ✅ **已修**（`a22145c`；入口于 `f3a7ae6` 改为右键菜单浮层）—— 波表图右键 → **Text to Wavetable...** → 浮层输入 → 回车 → 后台线程合成 → `initFromAudioFile(..., kTtwt, ...)`。**真手势 + 两条独立量测实测 PASS**，见下 |
| O-4 | ~~**没有波表文件操作，也没有波表图右键菜单**~~ | `src/interface/editor_components/wavetable_3d.cpp:273`（右键菜单）| 中 | P2 | ✅ **已修**（`WaveView` 右键 → Load Wavetable File… / Save to Wavetables / Synthesize Preset to Table / Browse Library；实测三项） |
| O-5 | ~~**滤波器 model/style 只能逐级步进，没有跳转菜单**：名条 ◀▶ 走 `step()`（跨 model 回绕），vital 有 `FilterSection::setFilterSelected(menu_id)` 的 model+style 子菜单。是 O-0 的另一半——补 claim 只去掉重复，不给出「直接选」~~ | `src/interface/editor_sections/filter_section.cpp:502` | 小 | P2 | ✅ **已修**（名条 `onBrowse` → `chooseModel()`，model 一级 / style 二级；实测点选写到 (2,1)） |
| **O-6** | **波表图没有拖放导入**（2026-10-04 复查**新发现**，旧审计只字未提）。vital 的 `Wavetable3d` **自己是 `FileDragAndDropTarget`**：拖 `.wav` 到图上 → `fileDragEnter/Move` → `updateDraggingPosition(x,y)` 按 y 划**三个投放区**（上 3/8 = `kWavetableSplice`、中 = `kVocoded`、下 3/8 = `kPitched`），落下时 `audioFileLoaded` → `listener->loadAudioAsWavetable(name, stream, drag_load_style_)`，并渲染 `import_overlay_` + 三段文字。我们只有**编辑器级**的 `ErraSynthEditor::filesDropped`，而它把音频文件送进 **sample 槽**（`proc_.loadSampleFile`，是 `SampleViewer` 的行为）⇒ **丢到 OSC 波表图上不会变成波表**。⚠ 波表**编辑器**里补不了：`WaveSourceEditor::audioFileLoaded` 只写 `dragging_audio_file_ = false;`，什么都不导 | `src/interface/editor_components/wavetable_3d.{h,cpp}:129/261-300/700-720`、`wavetable_creator.h`（`AudioFileLoadStyle`）| 中 | P2 | ✅ **已修**（`690140c`）—— `WaveView` 自己实现 `FileDragAndDropTarget`，按 `plot_` 的 y 划三区。**真 OLE 拖放实测 PASS**，见下 |
| **O-7** | **波表右键没有 Copy / Paste / Initialize**（vital 右键 7 项，我们 4 项）。旧审计把这 3 项**主动判为「属编辑不属文件操作」而排除**；按「零遗漏」口径它们是缺口。`respondToMenuCallback` 侧：`kCopy` → `stateToJson()` 进**系统剪贴板**；`kPaste` → 从剪贴板读回（`hasMatchingSystemClipboard()` 校验）；`kInit` → `loadDefaultWavetable()`。`grep -rn '"Copy"\|"Paste"\|"Initialize"' src/interface/wavetable/` **零命中** ⇒ vital 的编辑器里也补不了，只有 OSC 页右键一条路。⚠ 部分绕行：`kInit` 的等价物能从波表库浏览里选 `Init.vitaltable`；Copy/Paste 没有等价物 | `src/interface/editor_components/wavetable_3d.cpp:261-278`、`:618-660` | 小 | P3 | ✅ **已修**（`690140c`）—— 右键加 Copy / Paste（有匹配才出现）/ Initialize。**5 轴实测 PASS**，见下 |
| **O-8** | **`distortion_phase` 常显**（旧审计已记为「形态差异」，仍未修）。vital：构造即 `setVisible(false)`，再由 `setDistortionPhaseVisible(SynthOscillator::usesDistortionPhase(type))` 按**失真类型**开关 —— 只有 `kSync / kFormant / kQuantize / kBend / kSqueeze / kPulseWidth` 6 型需要它。我们是 `PanelLayouts.h:158` 的**静态条目**（MORPH 组 7 项、其余组 6 项）⇒ 对不需要的类型是个**转了没反应**的旋钮。修法要动 MORPH 网格：**跳过隐藏格**而不是留空 | `src/interface/editor_sections/oscillator_section.cpp:356-361/982/1087/1302`、`src/synthesis/producers/synth_oscillator.cpp:1198` | 中 | P2 | ✅ **已修**（`690140c`）—— `ModuleTrain` 按 `distortion_type` 条件显隐，**13/13 类型实测 PASS**，见下。⚠ 只留空位不重排（`layoutRow` 按 `size()` 计数） |

已对齐（别再当缺口）：`osc_N_view_2d` 徽章、UNISON 六参数、MORPH、HI-RES 开关、NOTRACK、**波表库浏览（帧条 ◀▶ + 点名单弹分组菜单）**、**双击波表图开编辑器**、**`destination` 的滤波列 chips**、**滤波器 model/style 的逐级步进 + 点名单弹 model/style 两级菜单**（O-5 已补）、**`transpose_quantize` 的 12 键音阶键盘 + Global Snap**（O-2 已补）、**波表图右键的文件菜单**（O-4 已补）、**波表图的拖放导入三分区**（O-6 已补）、**波表右键的 Copy / Paste / Initialize**（O-7 已补）、**`distortion_phase` 按失真类型条件显隐**（O-8 已补）、**波表图右键菜单的 Text to Wavetable 浮层（本地 SAPI，不联网）**（O-3 已补）、**vital 的两个纯视觉件 `UnisonViewer`/`SpreadVisualizer`**（vital 自己就 `setInterceptsMouseClicks(false,false)`，才算视觉缺口不算交互缺口）。

### ★★ 2026-10-04 二次复查：「OSC 交互完全没遗漏了吗」→ **不是**

口径必须分开，混起来就会答错：

| 口径 | 结论 |
|---|---|
| **参数覆盖** | ✅ **29/29 完整**。重跑 `python tools/param_coverage.py`：`DRAWN IN 'MORE' 22`，**22 条全是 `compressor`(1) / `filter`(13) / `sub`(8)，一条 `osc_*` 都没有** |
| **可交互功能** | ✅ **已闭合**：O-6（拖放导入）、O-7（Copy/Paste/Initialize）、O-8（`distortion_phase` 常显）于 `690140c`，O-3（Text to Wavetable）于 `a22145c`、入口改为菜单浮层于 `f3a7ae6` —— 全部真手势实测（见下节）。⚠ 复查时那句「O-3 需联网、是产品决定」**作废**：需联网的是 vital 的实现（且上游凭据为空 ⇒ 它自己也做不到），本产品用系统 SAPI 本地合成，联网这一条不成立 |

复查方法：**从 vital 源码正向枚举**（`oscillator_section.cpp` 构造的 34 处 `add*` +
`oscillator_advanced_section.cpp` + `wavetable_3d.cpp`），逐个对照，**不信 12:45 那份旧表** ——
那份写在 `4b9d893`，早于 O-1c（`143fcbf`），且表里根本没有「编辑器内部按钮链」这一维。

复查中被重新钉死的两件事（**别再当缺口**）：

- **`dimension_button_` 不是缺的参数**。它是 `SynthButton("osc_N_dimension")` —— 一个**文字标签**
  （点击时只 `setText(kWavetableDimensionNames[...])`），真正写参数的是
  `dimension_value_ = SynthSlider("osc_N_view_2d")`，而且 `setVisible(false)`。
  所以 vital 的视图切换 = 会循环的文字按钮 → `osc_N_view_2d`；我们的徽章写同一参数 ⇒ 对等。
  旧审计结论对，但只说「指的是不存在的控制」不够精确：**标签 + 隐藏载体是两个对象**。
- **`unison_viewer_` / `spread_visualizer_` 仍是纯视觉**，vital 自己就
  `setInterceptsMouseClicks(false, false)` ⇒ 算视觉缺口不算交互缺口。

> **O-2 的两条纪律**（否则会白干）：① **不能搬 vital 的 `TransposeQuantizeCallOut`/`TransposeQuantizeButton`**
> —— 它们继承 `SynthSection`，构造里 `setSkinOverride(Skin::kOscillator)`、`paint` 走
> `parent_->findColour(...)`，搬进自研宿主会重演 O-1 那个 FullInterface 耦合。**只抄几何常量**
> （`transpose_quantize.cpp:24-59`：7 白 5 黑、`kPaddingRatio=0.03`、`kOuterPaddingRatio=0.11`、
> 黑键抬高 `0.866`）。② 分派按**名字后缀**判断（`endsWith("transpose_quantize")`），
> 一次覆盖 `osc_N_` / `sample_` / `sub_` 三处；两处建 cell 的地方
> （`ModuleTrain::buildRow` 与 `ParamPanel`）都要加，否则 SAMPLE 页仍是旧旋钮。
>
> **O-4 的两条纪律**：① `Save to Wavetables` **不覆盖同名文件**（本处没有命名框也没有覆盖确认，
> 静默替换掉别人库里的文件是不可撤销的），撞名取 ` 2`/` 3`；② `Synthesize Preset to Table`
> **不要去找 `SynthGuiInterface`**（`HeadlessSynth::getGuiInterface()` 恒返回 `nullptr`），
> 直接调 `proc_.engine().renderAudioForResynthesis()` —— `VitalEngine : HeadlessSynth : SynthBase`
> 本来就有这个公开方法（`synth_base.h:87`）。

> **三条名条现在共用一个弹层件**：`showBarMenu()`（`Visualisers.h:158-204`）。波表名条、SAMPLE 名条、滤波器名条各只剩「菜单怎么拼」，`showMenuAsync` + `SafePointer` + 每 30 项断列的纪律收在一处 —— 那两条此前**各错过一次**（`showMenu` 丢结果、回调活得比宿主长），不该再各错一遍。

> **参数覆盖不是功能覆盖 —— 复查请分两套口径。** `_ws/OSC_VS_VITAL_AUDIT.md`（2026-10-04）
> 逐条对过：引擎 `osc_parameter_list` 的 **29 个 `osc_N_*` 全部有落点（29/29，零缺口）**，
> 但可交互件当时仍差 O-2/O-3/O-4（**四件现已全部补齐**）。
>
> ✅ **`tools/param_coverage.py` 的假阳性已治本**（2026-10-04，随 O-0 一起）。它此前
> **定义了 `EDITOR` 却从未使用**，看不见编辑器在 `ErraSynthEditor.cpp` 里手写的 claim，
> 于是把 `osc_N_view_2d`（画在图片上的徽章）和 filter 的 model/style 全报成「在 MORE 里」
> —— 一个号称"诚实分母"的工具，对唯一要它查的那件事持续说谎，也恰好让它无法验收 O-0。
> 现在它解析那两处循环（`editor_claim()`，只认实际用到的两种写法：字面量 + `1..N` 计数循环）。
> `--live` 实测 **MORE 7 → 0**；`named by layouts` 443 → 451（+8 = 3 个徽章 + 4 个 filter
> + `sample_on`，最后这个本就同时算在面板开关里，所以配平关系不变）。⚠ 这一句记的是
> **2026-10-04 那一刻**，基数当时是 786；后来因 S4 变成 850，与这次改写无关。
> 2026-10-06 复量离线读数（配平用）：`engine control set 872`、`named by layouts 451`、
> `panel on/off switches 16`、`modulation matrix 320`、`DRAWN IN 'MORE' 86`（其中 64 条是 `user_mod_*`）。
> **往后新增手工 claim 会自动被算进去；这张表里的状态可以信 `--live` 的数字了。**
> ⚠ **2026-10-10 更正：上面这句只对两种写法成立** —— 裸字面量，和
> `for (int i = …) { claimed.insert ("stem" + std::to_string (i) + "tail"); }`。
> **第三种写法它看不见**：嵌套循环 + 函数拼名（`claimed.insert (osui::userModSlotName (pos, slot))`）。
> 后果不是崩溃而是**静默说谎** —— 64 个**确实被认领**的用户模块槽被一直报成"MORE 里的"，而报告
> 恰恰是"实测 MORE 7 → 0"这条结论的出处，谁也没再去核。现已在 `user_mod_claim()` 里补上：命名格式
> 从 `userModSlotName` 的函数体正则读、两个计数从 `kMaxModules` / `kUserModSlotsPerPosition` 读，
> **一个字符都不复制**；形状变了它会往 `unknown` 里写一条，而不是给个更小的假总数。见 SETTINGS 章节 S-2b。

### O-1 结论（方案 A = 复用 vital 的 `WavetableEditSection`）—— ✅ 已验证

报告：`_ws/WT_EDITOR_PROBE.md`（完整实测日志、耦合面普查表、补丁代码、复现步骤）。
复现：`python _ws/_wt_verify.py`（`--log-only` 不抢前台）。画面：`_ws/shots_wt/mode1_screen.png`。

| 问题 | 答案 |
|---|---|
| 能跑起来吗 | 构造 ✅ / Skin ✅ / GL 3.2 (GLSL 1.50) ✅ / 全部 shader ✅ / 全树 `initOpenGlComponents` ✅ / **渲染 ✅** |
| 实测 | 补丁前：**第 1 帧崩** `0xC0000005`。补丁后：**900+ 帧无 fault**，画面是 vital 波表编辑器本体（波形显示 + `In1` 名条 + `WaveSource` 列表），坐标无错位 |
| 崩在哪 | `OpenGlComponent::setViewPort` 里写死的 `FullInterface` 祖先假设（`open_gl_component.cpp:57`），紧接 `:100` 的 `setScissorBounds` 同一写法。全树 `findParentComponentOfClass<FullInterface>` 共 32 处，其中**无 null 保护的 7 处**，子树里只有这 2 处 |
| 补丁面 | **1 个文件 / 4 个函数**（`open_gl_component.cpp`：两个函数各 2 处 + 两个匿名 ns helper 加 `anchor` 形参）——已进 `patches/vital-errasynth.patch` |
| 补丁锚点 | `OpenGLContext::getTargetComponent()`（**不是** `getTopLevelComponent()`，后者仍带窗口屏幕坐标）。对 vital 正常路径**逐位不变**，因为 `full_interface.cpp:253` 就是 `attachTo(*this)`；且 fork 早已把 `display_scale_` 钉成 1.0 / `resized_width_` 钉成 `width_`（`full_interface.cpp:448`/`:462`），正是无 FullInterface 时用的那一对值 |

> ⚠ **2026-10-07 更正：那张画面里没有键盘。** 上表原来记的是「波形显示 + `In1` 名条 + **键盘** +
> `WaveSource` 列表」，而 `WavetableEditSection` 的成员里**没有任何键盘类**
> （`wavetable_edit_section.h:189-199`，11 个成员逐个查过）。实测那一带
> （`_ws/shots_wt/entry_post.png`，1593×1093）：**63 段等宽 12 物理像素的纯白/纯黑交替条纹、周期 24px
> = 相位频谱柱状图**；它上面一块是**幅值频谱**（1121+204+189 px 连续近白 = 一块实心板）。
> 成因可算：原生 bin 数 `kNumRealComplex = (1<<11)/2 + 1 = 1025`（`kWaveformBits=11`，
> `synthesis/lookups/wave_frame.h:27-29`），柱宽 `= max(4/width, 2/num_points)`
> （`bar_renderer.cpp:138-139`）⇒ **4px 柱 / 1.005px 槽位，四倍重叠**，必然糊。
> ⚠ 这个错描述**自我加固过一次**：6 天后的会话把同一片像素又读成键盘、并判定"验收过、本来就这样"。
> 已在技能里立成陷阱 **6.108**（数出来的是现象，常量才是定义）。

### ⚠ O-1 落地前置（两条都已办）

1. ✅ **`src/interface/**` 不再是 dead code —— banner 已改。** `scripts/regen-vital-patch.sh` 的 heredoc
   与 `patches/README.md` 都已重写：删掉"ErraSynth never draws that editor … dead code"那句，
   改成"marked 的是真行为，其中 `open_gl_component.cpp` 就在自研编辑器的活路径上"。
   ⚠ 顺带发现 **README 早就失真**：它写着"14 patches / no functional changes"，而实际是
   **44 文件（52 个 `--- ` 头 = 44 改 + 8 新）**、且含 `frequency_shifter`（新效果器）、
   `user_module_rack`（新模块）这类**改音频**的东西。
   已一并改正并明确标注"engine is not untouched"。
2. ✅ **改 `D:/vital` 必须回写 patch —— 已按流程走。** `D:/vital` = `vital-src` 快照 +
   `patches/vital-errasynth.patch`；`scripts/setup-vital.sh --force` 会 `rm -rf D:/vital` 重建。
   本次：改树 → 打 `// OpenSynth fork patch` 标记 → `regen-vital-patch.sh` → `setup-vital.sh --check`
   （`all 40 files patch cleanly`）。
   ⚠ `--check` 在 WorkBuddy 的 agent shell 里**退出码是 1**：`rm` 被沙箱 shim 拦（`mktemp -d` 返回
   `C:\...\Temp/tmp.xxx` 混合路径，shim 报 `embedded drive prefix`），trap 里的清理失败污染了退出码。
   **脚本没改**（那是 agent 环境的事，你自己终端里是 0）；但用它做 `&&` 串联时要当心。
3. **A 不白拿的东西**：入口见下面的 O-1b。仍需自接："Save to Wavetables"、
   6 个弹出菜单 helper、overlay 的迷你控制面板与 overlay 配色。

### O-1b 实现（双击 OSC 页的波表图）—— ✅ 已实测

复现：`python _ws/_wt_entry.py --real`（`--close-via double|escape` 顺带测关闭；
默认的 post 模式**不抢前台**，但 PostMessage 送不进 JUCE —— 见下）。画面：`_ws/shots_wt/entry_real.png`。

回调链：`WaveView::onEditRequest`（带自己的 0-based 振荡器号）→ `ModuleColumn` 转发
→ `ModuleTrainPage::setWavetableEditHandler` → `ErraSynthEditor::openWavetableEditor(osc)`
→ `WavetableEditorOverlay`。**打开是运行时的**（不再只在构造期由 env 起），关闭走
`onClose` → `callAsync` → `closeWavetableEditor()`。

四个不写下来就会重踩的点：

1. **手势只能取双击。** `WaveView` 的单击/拖拽已经是"scrub 帧"（Serum 与 vital 的既定手势），
   抢不得。双击顺手消掉了它自己的副作用：`mouseDown` 里 `if (e.getNumberOfClicks() >= 2) return;`
   —— 否则双击的**第二下**也会 scrub 一次，画面会先跳一下才被覆盖层盖住。
2. **覆盖层上放不了 JUCE 按钮。** GL 宿主是 `setComponentPaintingEnabled(false)`
   （`full_interface.cpp:250`），整棵组件树的软件绘制被跳过，而 `renderOpenGlComponents`
   只在 `renderOpenGL()` 里后画 —— 任何非 vital 的 JUCE 子组件都会被 GL 输出盖住。
   所以关闭走 **ESC + 再双击**，不做 CLOSE 按钮。
3. **鼠标事件不冒泡**，必须监听整棵子树。`section_` 是一棵组件树，双击落在它的子组件上
   时 `WavetableEditorOverlay::mouseDoubleClick` 根本不会响（实测：第一版双击开得起来、
   关不掉）。修法是 `section_->addMouseListener (this, true)` —— 旁听不拦截，section 自己的
   控件照常工作。
4. **`onClose` 不能同步删除自己。** 它从 overlay 自己的 mouse/key 回调里进来，而 JUCE
   在那之后还要用这个组件（listener 扇出、mouse-up 处理）。所以 `callAsync` + `SafePointer`
   回到消息队列再 `closeWavetableEditor()`。
5. **`Component::keyPressed` 返回 `bool`**（不是 `void`）；另外 `PostMessage(WM_LBUTTONDOWN)`
   送不进 JUCE（列表控件与这里都是），驱动 GUI 手势**必须**真实鼠标事件
   （`SetForegroundWindow` + `SetCursorPos` + `mouse_event`），即会短暂抢前台。

### O-1c 实现（vital 编辑器内部那条按钮链）—— ✅ 3/3 实测 PASS

复现：`python _ws/_wt_menu.py`（`--item save|resynth|exit` 分开跑）。画面：
`_ws/shots_wtmenu/`（`menu_open_save.png` 里原生菜单与 5 项俱全）、配色 A/B
`colour_BEFORE_guards.png` / `colour_AFTER_guards.png`，基线 `_ws/shots_wt/BASELINE_preO1c_mode1_*.png`。

验收输出（真鼠标点按钮 → 键盘选菜单项 → 从**引擎侧**读数）：

```
save     PASS   wteditsave osc 1 file Init 5.vitaltable / 文件回读 11153 B，name 'Init' 与 section 一致
resynth  PASS   engine wavetables before [('Init',1),...] → after [('Resynthesize',2),...]
exit     PASS   mousedown 1179,139 on Exit + probe overlay destroyed
```

**修法**：vital 侧 2 个新钩子（都不设值时与上游逐位一致）——
`SynthSection::hostPopupSelector`（`SynthSection::showPopupSelector` 走不到 `FullInterface` 时改问宿主）
与 `WavetableEditSection::setHostSynth / setHostSaveWavetableCallback / setHostCloseCallback`。
宿主侧用**原生 `juce::PopupMenu`** 弹在菜单按钮旁，与 O-4 同一套观感。

七个不写下来就会重踩的点：

1. **★★ 控制端口必须自发现，绝不能写死 9765。** 这台机器上 **FL Studio（`FL64.exe`）挂着两个
   ErraSynth VST3 实例，长期占着 9765 与 9766**，于是被测的 standalone 落到 9767。写死 9765
   的读数会**全部答在 FL 里那个实例上**，读到的是「改动之前」的状态 —— 与「功能坏了」长得一模一样。
   本轮就被这条骗了一整轮：`resynth FAIL` 是假的。真判据是 `{"cmd":"hello"}` 回的 `pid` 必须等于
   本次 launch 的 pid（`_wt_menu.py` 的 `port_for()`），并且 `taskkill /IM ErraSynth.exe`
   **杀不掉 FL**（映像名不同），所以「sweep 干净」不能当作端口也干净。
2. **宿主发布的是逻辑坐标**，应用非 per-monitor DPI aware（自认 1060×727，DPI aware 读作 1593×1093）。
   直接把发布值喂给 `SetCursorPos` 会落在窗口外，而且**静默**（点击根本没送达）。
   所以 `publishButtonGeometry()` 连 `origin` 与 `scale` 一起发，探针换算后再点。
   同理：`resized()` 里 `getScreenPosition()` 还是 `(0,0)`，必须**上屏后重发**（`timerCallback`）。
3. **键盘驱动 JUCE 菜单要用 `PostMessageW` 直投菜单窗，`keybd_event` 不行。** 菜单窗拿不到前台
   （`SetForegroundWindow` 被拒），键会落到主窗，而「键落在被 modal 挡住的窗口」= JUCE 的
   `inputAttemptWhenModal` → `dismissMenu`。实测菜单活到第一次按键为止。
4. **`MenuWindow::selectNextItem` 在无高亮时从 `items[0]` 起**（`juce_PopupMenu.cpp:1248-1257`），
   且菜单弹在按钮下方、光标不落在菜单上 ⇒ 选第 i 项要按 **i+1** 次 ↓。
5. **vital 自己的菜单不是原生窗口** —— `FullInterface::popupSelector` 用的是
   `SinglePopupSelector : public SynthSection`，画在 FullInterface **内部**。所以「`EnumWindows` 求差
   判菜单」在真 vital 里原理上测不到；只有宿主改用真 `PopupMenu` 之后这套检测才成立。
6. **`PopupItems` 的 id 0 就是 `kCancelled`**，而 `juce::PopupMenu` 回调的 0 也是「没选」——
   两条语义撞车，必须重编号再映射回去，否则某一项与「取消」不可区分（又一种静默失败）。
7. **库的「不覆盖同名」规则改的是文件名不是表名**：第二次保存落成 `Init 3.vitaltable`，表内
   `name` 仍是 `Init`。拿文件名比表名会报假 FAIL。真判据是文件内 `name` 与 **section 当场持有的表名**
   （宿主日志 `after item 1: section table X`）一致。

### O-2 / O-4 实现（2026-10-04）—— 都是实测，不是推断

复现：`python _ws/_quant_probe.py --pick 0 4 7 --global-snap`、
`python _ws/_tablemenu_probe.py --click-frac 0.315`（`0.113` = Load、`0.610` = Synthesize）。
画面：`_ws/shots_quant/`、`_ws/shots_table/`。

| 项 | 落点 | 验收数据 |
|---|---|---|
| O-2 控件 | `ControlCells.h` `QuantizeCell` + `QuantizeCallOut` + `layoutQuantizeKeys()` | 点键 0/4/7 + Global Snap → **控制端口读回 4241**（= bit0+bit4+bit7+bit12；图上亮的正是 1/3/5 号白键 = C 大三和弦） |
| O-2 分派 | `ModuleTrain.h::buildRow` + `ParamPanel.h`（按名字后缀，两处都要加） | SAMPLE 页 PITCH 行第三个也变成键盘（`_ws/shots_table/sample_page.png`） |
| O-4 菜单 | `Visualisers.h` `WaveView::showTableMenu()` + 三个 action | 右键弹 350×168 菜单（4 项 + 2 分隔） |
| O-4 保存 | `saveToWavetables()` | trace `wtsave osc 1 file Init.vitaltable`；文件真的落盘且是合法 JSON（`groups`/`name`/`version` 齐全，1 组） |
| O-4 重合成 | `resynthesizeToTable()` | trace `wtresynth osc 1 samples 192000`（4s@48k）；引擎表由 `Init`/1 帧 → **`Resynthesize`/257 帧** |
| O-4 载入 | `chooseTableFile()` | 弹出原生 `#32770` 对话框，标题正是 **"Load a wavetable"** |

**两条只能靠真鼠标才能验的事实**：① 量化控件是「小预览 + 点开弹出」两层，
弹出层是 `CallOutBox`（自己的顶层窗口，`PrintWindow` 看不见），判定要 `EnumWindows` 按 pid 求差；
② `CallOutBox` 有 LookAndFeel 边框，**窗口矩形推不出键的位置**，所以键心由程序自己发布
（`quantkey`/`quantglobal`，从 `paint()` 发而不是 `resized()` —— 后者跑的时候盒子还没摆位）。

> 顺带排掉两条错路，别再试：**插一个空 `FullInterface` 祖先**——`getResizingScale()`
> 全树只有一个声明且**非虚**（`full_interface.h:157`），默认构造不给 `width_`/`resized_width_`
> 赋值 ⇒ 除零。**旧草案"退到 `getTopLevelComponent()`"**——会带进窗口屏幕坐标，已作废。
>
> 另：`wavetable_3d.cpp:202/659` 看起来像下一个崩点，但 **`WavetableEditSection` 不持有
> `Wavetable3d`**（那个 3D 视图属 `OscillatorSection`）。将来若搬 `OscillatorSection`，
> `:659` 会变成新的必补项。

### O-6 / O-7 / O-8 实现（2026-10-04，`690140c`）—— 三件都是**真手势**实测

复现：`python _ws/_osc_o8.py`（拖旋钮 + 像素判定）／`python _ws/_osc_o7.py`（右键菜单 + 系统剪贴板）／
`python _ws/_osc_o6.py`（真 OLE 拖放）。画面：`_ws/shots_morph/`、`_ws/shots_o7/`、
`_ws/shots_o6/`（含 `compare_overlay.png`，拖动中三分区高亮）。

| 项 | 落点 | 验收数据（真手势 → 从引擎/系统观测面读数） |
|---|---|---|
| O-8 显隐 | `ModuleTrain.h` `cellShown()` + `syncDistortionPhase()` | 13 个失真类型逐个数**格内亮点**：6 个需要它的（`Sync/Formant/Quantize/Bend/Squeeze/Pulse`）全 **416**；7 个不需要的全 **0** |
| O-8 是活控件 | — | 拖动轴：`type=0` 不动（`+0.5000 → +0.5000`）、`type=1` 动（`+0.5000 → +0.6600`）|
| O-7 Copy | `Visualisers.h` `copyTable()` | 系统剪贴板得 **11153 B** 合法 JSON（`name=Init`、1 组、`version=99999.9.9`）|
| O-7 Paste 条件 | `hasMatchingClipboard()` 守卫 | 剪贴板为空/不匹配时菜单**矮 33px**（264 → 297，正好一个 item）⇒ 条件项真的按内容出现 |
| O-7 Paste | `pasteTable()` | 贴手写 line-generator 表后 Copy 报 `name=probe-line`，且像素变了 |
| O-7 round-trip | — | 贴回原 JSON → **逐字节相同** |
| O-7 Initialize | `initializeTable()` | 回到 `Init`，且与**启动态逐字节相同** |
| O-6 三分区 | `WaveView : FileDragAndDropTarget` + `importAudioFile()` | 三轮放手带与实到分区逐轮对上：`[421,475,367] → wavetable splice`、`[367,475,421] → vocode`、`[367,421,475] → pitch splice` |
| O-6 切法 | `creator->initFromAudioFile(..., style, FileSource::kFreqInterpolate)` | 三表**内容互不相同**（判据 `len(set(json)) == 3`）⇒ 三种 `AudioFileLoadStyle` 真的走了不同分支。⚠ **别拿字节数当判据** —— 两次复跑字节数是 `44255/44266/44265` 与 `44255/44266/44266`，长度会撞，内容不会 |

trace：`wtdrop osc 1 file <name> zone <zone> samples <n>` / `wtcopy osc 1 bytes 11153` /
`wtpaste osc 1 name 'probe-line'` / `wtinit osc 1 name 'Init'`。

**O-8 的两条纪律（都在验收侧，"实现是对的但测不出来"）**：

1. **★ 拖动旋钮要落在 cell 高的 `0.30`，不能落中心。** `ControlKnob` 是 `juce::Slider`
   配 `setTextBoxStyle(TextBoxBelow, …)`（`ControlWidgets.h:247-249`）⇒ **cell 上半是旋钮表盘、
   下半是可编辑读数框**。按在读数框上会**开始文本编辑并吞掉拖动**。同一格实测：
   `0.30 → MOVED`、`0.50 → unchanged`、`0.85 → unchanged`。
   诊断脚本 `_ws/_o8_drag_probe.py --fracs 0.30 0.50 0.70 0.85`。
2. **`SetForegroundWindow` 要先 ALT 点按解锁**，否则对不拥有前台的脚本进程必被拒
   （`focus() -> False` 是常态）。正确写法在 `_ws/_click_probe.py` 的 `force_foreground`
   （`keybd_event(VK_MENU,0,0,0)` + `(…,2,0)` → `BringWindowToTop` → `SetForegroundWindow`），
   本轮并入了共享的 `_filter_menu.focus()`。按下前再补一次 `MOUSEEVENTF_MOVE` 微动
   —— JUCE 要有一次 move 才建 drag。

**O-7 的两条纪律**：

1. **`copyTable()` 与 vital 的 `kCopy` 逐字同源** —— 都是
   `stateToJson().dump()`（vital 侧是 `wavetable_edit_section.h:146` 的 `getWavetableJson()`）。
   vital 的 `kPaste` 是 `clear() → jsonToState() → reset()`，而 `jsonToState` 两个分支
   **内部各自先 `clear()`**（line 分支走 `initFromLineGenerator`，其第一句就是 `clear()`，
   `wavetable_creator.cpp:288`）⇒ 我们**不加**显式 `clear()` 与 vital 等价。
2. **没有「读当前波表 JSON」的控制命令** ⇒ 观测面只能用**系统剪贴板**
   （`CF_UNICODETEXT`，Python 直读直写）。菜单项索引：Copy=2 / Paste=3 / Initialize=4。

**O-6 的三条纪律**：

1. **判定按 `plot_` 的 y，不是 cell 的 y。** `WaveView::resized`（`Visualisers.h:772+`）=
   `getLocalBounds().reduced(3)` → 取 `kBarH=17` 的选择条（`:1942`）→ 2px → 若
   `captionVisible_ && caption_.isNotEmpty()` 取 `kCaptionH=11.0f`（`:150`）。
   **`WaveView` 恒有 caption**（`setCaption(position)`，`:767`）⇒ `py = vy+3+17+2+11`、
   `ph = vh-2*3-17-2-11`。三分界就是 `plot_` 高的 3/8 与 5/8。
2. **不能用 `fxp2vital::wavetableToJson`**（`FxpVitalConverter.h:182`）—— 它**不带 style**，
   而 O-6 的全部意义就是三种切法。必须调 `WavetableCreator::initFromAudioFile(buf, n, sr, style, fade)`
   （`wavetable_creator.h:61/:195` 是 public）。另：`AudioFormatReader::read` 是**四参**
   （`read(dest, startSample, numSamples, readerIndex)` —— 第 2 参不是 `numSamples`）。
3. **我们的编辑器级 `filesDropped` 是有意设计**（`ErraSynthEditor.cpp:2337` 把音频送进 sample 槽），
   别去改它；O-6 是**另开**一个投放目标。`WaveSourceEditor::audioFileLoaded`
   （`wavetable/editors/wave_source_editor.cpp:292`）只写 `dragging_audio_file_ = false;`
   ⇒ 波表**编辑器**里补不了，只在 OSC 页。

**O-6 验收侧清单（真 OLE 拖放 —— 不写下来下次要从零重推）**：

- (a) 剪贴板放真 `CF_HDROP`（`DROPFILES` 头 + UTF-16 文件列表 + 空名，`fWide=True`）；
- (b) `ole32.OleGetClipboard` 拿剪贴板自己的 `IDataObject`；
- (c) 自写 `IDropSource`（ctypes vtable），`QueryContinueDrag` 在 `STATE["mode"]=="drop"` 时返回
  `DRAGDROP_S_DROP (0x00040100)`。`DoDragDrop` 是**模态循环**，跑在**子进程**里，父进程读它的 stdout。
- **★ 前提：调用线程必须拥有前台窗口。** 否则 OLE 拖放窗口的 `SetCapture` 被拒 → 消息队列空转 →
  `QueryContinueDrag` **一次不被调**、`DoDragDrop` **永不返回**。解法：子进程先
  `CreateWindowExW` 造 260×160 的 `WS_POPUP|WS_EX_TOOLWINDOW` 窗口并置前台，
  **且 LEFTDOWN 必须落在该窗口内**（否则编辑器夺回前台，`capture=0`）。
  成功后第一行日志就是 `[qcd] #2 keys=0x1 (MK_LBUTTON) mode=drag`。
- **`qi {0000012B-…}` 不是错误** —— 那是 `IDropSourceNotify`（Win8+ 可选，`oleidl.h:3835`），
  不是 `IDropSource` `{00000121-…}`（`oleidl.h:3567`）。拒绝它不影响流程。
- **截图时序**：`hover …` 必须**停稳后**再打印，否则父进程抓到的是上一档，overlay 上的标签会"反"。

> 施工面很小：O-6/O-7 全在 `Source/ui/Visualisers.h`，O-8 全在 `Source/ui/ModuleTrain.h`。
> **不在 Muse 线冲突面**（那条线改 `AiPage.h` / `ErraSynthEditor.{h,cpp}` / `CMakeLists.txt`），
> 所以这三件不加深后续合并冲突。

### O-3 实现（2026-10-04，`a22145c` → 入口 `f3a7ae6`）—— 系统语音，真手势实测

复现：`python _ws/_osc_o3.py`（右键菜单 → 浮层 → 合成 → 波表）／
`python _ws/_osc_o3_frame.py`（同一入口 + 在波表图上真点击 scrub 帧 + 两条独立量测）／
`python _ws/_vst3_load.py`（**装机 VST3** 的可加载性与依赖面）。
画面：`_ws/shots_o3/`（含 `o3_pair.png` 四格：菜单 / 空浮层 / 有字浮层 / 换表后）、
`_ws/shots_o3frame/`。

| 项 | 落点 | 验收数据（真手势 → 从引擎/系统观测面读数） |
|---|---|---|
| 入口在菜单里 | 右键波表图 → `WaveView::mouseDown` 的 `isPopupMenu()` 分支 → `showTableMenu()` | 菜单弹出（`350x297`，7 行）；`Text to Wavetable...` 在 `Initialize` 与 `Synthesize Preset to Table` 之间 |
| 浮层按需出现 | 菜单项 → `showTextToWavetable()` → `TtwtPrompt` 覆盖 `plot_` | `ttwtprompt  screen x y w h  field x y w h` trace；OSC1 的 field 落在 `(158, 264, 230, 22)`（逻辑） |
| 字符进框 | 真点击落焦（浮层自带 focus）+ 逐字符 `WM_CHAR` | 框内亮度 `153.97 → 165.87`（空框 vs 有字，**同框相比**）⇒「你好世界」在框里 |
| 全链通 | `erraSapiSynthesizeWav`（后台）→ `importWavBytes` → `initFromAudioFile(..., kTtwt, ...)` | `wtttw  osc 1  bytes 75640  name TTWT`；名条 `Init`→`TTWT`；caption `FRAME 1 / 257` |
| **表里有内容** | 在图上真点击 scrub 帧（`scrubTo`：`rel = (x-plot_.getX())/plot_.getWidth()`）| 帧 0/128/220 的**墨迹 y 标准差** = `0.82 / 4.20 / 0.82` px |
| **两条量测一致** | 同一次运行 dump 出 `spoken.wav`，逐 100ms RMS 独立算一遍 | 帧 0 ↔ bucket 0 `rms 1`（静音）、帧 128 ↔ bucket 8 `rms 1558`（有声）、帧 220 ↔ bucket 14 `rms 0`（尾静音）—— 三点全「agree」 |
| 浮层会收掉 | 回车提交后自收；Esc 收；点别处收 | 换表后的截图里浮层已不在，波形区恢复且已是 TTWT 的帧 |
| 等价性 | C++ 桥 vs 上一轮已验证的 **Python 探针**输出 | 同一句话、同一台机器 ⇒ `md5 9575b5d611ea0a6e4ac0f5807548815f`，`cmp` **逐字节相同**（75640 B，含 44 B RIFF 头 + 75594 B data）|
| 装机 VST3 | `_vst3_load.py` 加载**已装机** bundle + 问工厂 | 加载成功、`GetPluginFactory` 导出、`countClasses = 3`、`release()` 归零；4 个 SAPI GUID 与 `CoInitializeEx`/`CoCreateInstance` **都在镜像里** |
| **无新增依赖** | 与 `sync-build.sh` 安装前的备份比**导入表** | 41 → 41 个 DLL，**对称差为空**；`sapi.dll` **不是**导入项（GUID 由 `sapi.lib` 作数据带进、COM 运行期查注册表）⇒ 改这条链接**不会**让 DAW 少一个能加载的理由 |
| 描述符未变 | 与备份的 `moduleinfo.json` 比 | 1414 B、Version 0.4.0、3 个类；**`f3a7ae6` 装机后重验：与改动前逐字节相同**（本轮 `CMakeLists.txt` 另有他人改动，故这条重跑过）|

**★ 入口修订（`f3a7ae6`）—— 从常驻文本框改成菜单浮层**

第一版（`a22145c`）在每个振荡器的选择条下放了一条**常驻**的 16px 文本框，等于把波表图
131px 里的 16px 永久让给一个绝大多数时候是空的控件。erra 的判断是「这个不算常用功能」——
于是改成**只有菜单要它的时候才出现**的浮层，右键菜单成为唯一入口（顺带把 `plot_` 从 79px
还给 95px，`kTtwtH` 与 `topInset_` 里那一段一起删掉）。

**为什么是自绘浮层，不是 `juce::CallOutBox` / `AlertWindow`**：那两个作为桌面浮动窗口时
**没有 target component ⇒ 不继承编辑器的 LookAndFeel**（`ErraSynthEditor.cpp:1625` 是
`setLookAndFeel(&laf_)` 设在编辑器自身、不是全局；JUCE 的 LF 查找链只有「自身 → parent 链 →
default」，**没有 parent 的就继承不到**），会以 juce 默认的 V4 浅色皮肤出现在一片近黑的面板上。
自绘的 `paint()` 没有这个问题，而且作为子组件它随视图一起销毁、不会活过视图。

> ⚠ **2026-10-04 复核修正**：这里原写「旁证：右键菜单实测为浅色」——**那是错的**，
> 当时看图误判、没采样。实际采样（`shots_o3/10_menu.png`，(300,540)/(400,700)/(240,505)
> 同值）菜单体是 `(50, 62, 68)` **深色**：`Visualisers.h:232` 的
> `showMenuAsync (Options().withTargetComponent (&bar))` 会让 `MenuWindow` 对 target 组件
> `setLookAndFeel` ⇒ **带 target 的 `PopupMenu` 跟主题**。所以「菜单深色」不是反例，
> 恰恰是「有 target 就继承、无 target 才落到默认」的**对照证据**。
> 另注：`CallOutBox`/`AlertWindow` 落 V4 浅色这条是**代码推断、本轮未实测**（我们选了自绘，
> 没去触发它们）。教训：**判颜色要采样像素，别靠肉眼**。

**两个坑（第一个只在运行时暴露，第二个编译期就报）**：

1. **`visibilityChanged()` 是在 `setVisible()` 内部同步调用的**，此时组件还没经由 peer
   变成 "showing"，直接 `grabKeyboardFocus()` 是**空操作** —— 浮层会起来却没有光标，
   看起来像「输入框坏了」。⇒ 聚焦必须**延后一个消息**（`MessageManager::callAsync` +
   `Component::SafePointer`）。这也是为什么"回车能出表"这条链里，焦点这一步不能省。
2. **`juce::Component` 没有 `hide()`**（那是别的框架的写法），是 `setVisible(false)`。
   编译器直接报 `C2039: "hide": 不是 ... 的成员`，不会静默。

**三处交互细节（都写在代码注释里了）**：右键弹菜单前先收掉浮层；浮层可见时点别处
**只收浮层、不 scrub 帧**（否则会移动用户看不见的那张表）；Esc 关闭、回车提交后自收，
调用方不必管。

**验收脚本的一个自省**：`_osc_o3.py` 原来把「before」截图放在**右键之前**，于是
「字段像素变化」比的其实是**波表图的一角 vs 输入框**——结论对（字符确实进框了），
但推理不成立。改成在**浮层出现后、打字前**拍空框，同框相比才是那条判据该有的样子。

**菜单项定位为什么不写死比例**：菜单项高、分隔高、总高都由 juce 的 LookAndFeel 与显示器
缩放决定，写死一个比例在换机器/换 DPI 后必错。脚本改成**从截图的文字行剖面量**（菜单是
深底浅字，一行文字就是一段连续的亮像素），并且**从底部数第 3 行**取目标 —— 这样剪贴板里
恰好有波表、菜单多出一个 `Paste` 项时，索引自动跟着走，不需要分支。

**架构纪律（与 O-1c 同源）**：SAPI 走 **plain-C++ seam + 独立 TU**（`SapiSpeech.{h,cpp}`），
理由与既有的 `WavetableFaultTrap` 一模一样 —— `<sapi.h>` 会拖进 `<windows.h>`，其 GDI `Rectangle`
与 vital 头的 `using namespace juce` 落进同一 TU 会把**每个** `juce::Rectangle<int>` 变成 C2872
歧义（60+ 错，没有一条是真正在编的东西）。头文件两侧都不含 JUCE。
`CMakeLists.txt` 只在**主目标** `ErraSynth` 上加源文件与 `sapi` 链接，**没碰**
`erra_add_engine_library` 的模块宏 —— 构建日志只有 **5 步**、7 个引擎 archive **零重编**。
合成跑在 `juce::Thread::launch` 的 worker 里（自持 COM apartment），回 `MessageManager::callAsync`，
用 `Component::SafePointer` 防「编辑器关掉了语音还在说」。

**★ 写 WAV 的两个坑（各耗掉一轮构建；与上一轮 Python 探针同一处，C++ 侧又踩一遍）**：

1. **`ISpStream::SetBaseStream` + `SPDFID_WaveFormatEx` 写的是裸 PCM，不套 RIFF 壳。**
   那个 format id 的意思只是「流里的字节是这种格式」，**不是**「套一个 WAV 容器」。
   实测写出 **75594 字节、文件头全是 `\x00`**，`AudioFormatReader` 报 `0 samples`。
   ⇒ 必须用 `ISpStream::BindToFile(tempFile, SPFM_CREATE_ALWAYS, ...)` + 读回 + `DeleteFileW`。
   （旁证：75594 正是今天真 RIFF 里的 `data` 尺寸 —— 当时缺的恰好是那 46 字节容器。）
2. **`BindToFile` 的格式参数不能为 `null`。** `null` 意为「从**已存在的**文件读格式」，
   对新建文件无效 —— 而且 SAPI **不在 `BindToFile` 报错，会一路拖到一步之后的 `Speak`**
   才回 `SPERR_UNSUPPORTED_FORMAT (0x80045003)`（`sperror.h:38`），读起来像「这个机器不支持这个格式」。
   ⇒ 必须显式给 `WAVEFORMATEX`（22050 Hz / 16-bit / mono）。

**★ 验收侧的三个坑（"实现是对的但会测错"）**：

1. **`FRAME 1 / 257` 不构成内容证据。** 257 是 `kNumOscillatorWaveFrames`
   （`synth_constants.h:27`）这个**常数** —— `initFromVocodedAudioFile` 无条件往 0 与 256 两个位置插关键帧，
   **静音缓冲同样得到 257**。（`getFirstNonZeroSample` 在全零时返回 0 而不是 `num_samples`，
   所以「全静音 ⇒ 帧数坍缩」这条推理也不成立。）本轮差点拿它当证据，写到一半查源才发现。
2. **「逐列墨迹跨度」是错的指标。** 曲线是细线，无论幅度多大，单列里它都只占 2–4 行 ⇒
   平线与元音帧都报「约 4px」，指标看不见它要看见的东西。**正确的是墨迹 y 的标准差**
   （平线每列同一行 ⇒ 1.1px；振荡帧铺开 ⇒ 4.7px）。
3. **`_acceptance.py` 的「检3 构建洁净」要求日志里出现过 `Linking`** ⇒ `ninja: no work to do`
   的日志会被判 FAIL。本轮提交后源码字节未变、产物已最新，于是 `touch Source/ui/SapiSpeech.cpp`
   （**只改 mtime、内容不变 ⇒ `git status` 仍干净**）逼一次真重链，拿到诚实的日志。

**与 Muse 线的冲突面**：O-1c 已经把 `ErraSynthEditor.{h,cpp}` 与 `CMakeLists.txt` 放进冲突面，
**O-3 又落在 `CMakeLists.txt`**（`target_sources` + `target_link_libraries` 各一行）。
下次合 Muse **必须 `merge`**，别用 `git checkout main -- CMakeLists.txt`。

---

## FX 页（踏板板）

现状：10 个踏板，顶栏是真实信号顺序（读 `effect_chain_order`，拖拽改写），每踏板一个 LED 开关。
面是**一张图 + 一条 MIX**（168px，见下面那一节），下面的**细节带**（125px）装选中踏板的整个 Layout（`c608a44`）；
十张卡**各有自己的色相**、EQ 那条 MIX 是**固定 100%**（两者同属 `9ef728c`，2026-10-07，见下面「三个色相 + 一条假条 + 一个字号」那一节）；
带图的踏板（`view != none`，见 F-1a/F-1b/F-1e/F-1f/F-1g/F-1d-1/F-1d-2）先按 `kCellMaxW = 96` 封顶格宽，
右侧让出的宽度**不是常数**：`viewW = 988 − gridW − 6`，`gridW = capped × cols + 4 × (cols − 1)`，
`cw = (988 − 4 × (cols − 1)) / cols`（`FxPedals.h:795-835`，`988` 是 1036 扣掉 44px 名牌再左右各让 2，
且 `cw` 是 **C++ 整除**）。于是 4 列 ⇒ 586px（DIST）、5 列 ⇒ 486（FLAN）、6 列 ⇒ 386（PHAS/EQ/SHIFT）、
7 列 ⇒ 286（CHOR/DELAY/REV/**F.FX**，实测 `view 748 0 286 125`）；这些列的 `cw` 本来就在 96 以下，
**一趟封顶就够，实测宽度一个都没动**（`_fx_views3.py` 回归：586/386/286 全等）——
**封顶是上限，不是每一列都会赶上它**。
**11 列 ⇒ 986 格宽 ⇒ viewW = −4**，封顶救不了（COMP 的 `cw = 86 < 96`），所以加了第二道下探：
`while (capped > kCellMinW=37 && viewW < kViewMinW=80) --capped` —— 逐格往下让，直到够画或触底。
COMP 走 86 → **78** ⇒ `gridW = 78×11 + 40 = 898` ⇒ **viewW = 84**，而
`dial = min(cw, rh − 11 − 12) = min(78, 37) = 37` —— **和 86 时一模一样**（高度先触底，横向让 8px 不疼），
所以这条窄化是**零成本**的，而且**对任何"cols 多到一张图都塞不下"的踏板通用**（不是给 COMP 硬编码 78）。
⚠ 触底 37 仍不够就**不画**：`view_->setBounds(..., 0, height)`，view 仍被拥有、仍每帧同步，只是没像素。
⚠ 「没图」有**两态**、别和上面触底那支混：剩下三个没图的踏板是 `PedalView::none`
（`FxPedals.h:111` 的默认值 —— `PedalSpec` 里没写的都取它），
**根本不建 view**，它自报的 `view 0 0 0 0` 是"没有 view"的空矩形 —— 不是 0 宽那一支
（那一支要 `view_ != nullptr`，且会印成 `view <right> <y> 0 <h>`）。

⚠ **`cols` 是"每组分别取 ceil(n/2) 再求和"，不是 `ceil(总格数/2)`**
（`FxPedals.h:696-702` 对 `groups_` 逐组调 `columnsFor`，`:875` 是 `(n + kRows − 1) / kRows`）。
用总数算会把 FLAN 算成 4 列 ⇒ 586，实际 `[3,4,1]` ⇒ `ceil(3/2)+ceil(4/2)+ceil(1/2)` = `2+2+1` = **5** 列 ⇒ **486**。
按组求和能一次对上全部 6 个实测值（DIST 4⇒586、EQ 6⇒386、REV 7⇒286、CHOR 7⇒286、
DELAY 7⇒286、COMP 11⇒−4），**这是这条式子唯一的验证方式**（COMP 那个 −4 是"封顶前"的读数；加上下探 ⇒ **84**）。

⚠ **COMP 的 −4 已修（`1513613`）**：窄化不是"只对 COMP 硬编码 78"，而是上面那条通用的
`while (capped > kCellMinW) --capped`；COMP 恰好落在 86 → **78** ⇒ `viewW = 84`，而
`dial = min(cw, rh − 11 − 12) = min(78, 60 − 23 = 37) = 37`，**与 86 时一模一样**
（高度先触底，横向让 8px 一格都不疼；86→78 之间每一档 `dial` 都是 37）。
图是三段**上下堆**（vital 那张是"三段并排 + 实时电平表"，我们这块 84×125 是**竖长**的），
每帧自报 `fxcomp band N lower L lower_ratio LR upper U upper_ratio UR on O running R` 一行；
**不含 band 的 `gain`**（它在音频路上确实活着 —— `dbToMagnitude`，`compressor.cpp:123-138,291-294`
—— 但那是**电平不是形状**，vital 自己的编辑器也不画它）。
验收 `_ws/_fx_comp_check.py` PASS：三段最差 **1.67 / 1.15 / 1.40 dB**，六个膝点 ≤ **0.63 dB**。

### ★★ 2026-10-07 卡内改成「一张图 + 一条 MIX」（`3c11aad`）—— 面不再放参数

**改了什么。** 十张卡的面从「2×2 四个旋钮格」换成「一张效果图 + 一条 MIX 横条」。
井区 124 = 图 **84** + 间隔 6 + 横条 **34**；**EQ 没有 mix**（`equalizerLayout()` 三段增益
本身即 mix）⇒ 它的井由图占满 124，是这页上最大的一张图。条带 168 / 井 124 / 细节带 125 /
细节带拨盘 37 **一个像素没动**。

**为什么。** 原来那四个旋钮是**全应用最小**的（拨盘 37），题头 10px 缩写（`DRIVE` / `F.CUT`），
而且**和细节带是同一批参数** —— 它们是"免选中的快捷方式"，不是唯一入口（`fullCells_` 里
全都在）。在屏参数 40 → **9**，换来的是十张一眼能认出是哪个效果的图 + 一条
"要不要听得见"的条。⚠ 顺带：`CHOR / F.FX / FLAN / PHAS / SHIFT` 五个共用
`kAccentFx = #ffd740`，**靠颜色分不出来，图能** —— 这本身就是"用图代替颜色"的论据。

**168 不是随手定的。** `20 + 124 + 24`，而 `124 = 2×60 = 2×(kKnobLabel 11 + kKnobValue 12 + dial 37)` ——
「面 = 细节带同拨盘」这条不变量原先**靠 2×2 撑起来**；改成图 + 条之后它由井高 124 与
细节带格高 60 各自独立成立。反过来说：**拨盘 = 条带高/2 − 45**（带数字），
每砍 2px 条带掉 1px 拨盘，三个门限 37（面=带不变量）/ 30（主题最小可瞄准）/ 22（调制外圈）。

**★ 两个视图实例，不是借来借去。** 以前 `FxPedal` 只建一个 view，细节带**借走**它 ——
选中那张卡上就会留个洞。现在 `buildView(editable)` 建两份：`view_` 给卡片
（`setEditable(false)`、`setCaptionVisible(false)`），`detailView_` 给细节带（`setEditable(true)`）。
`viewComponent()` 返回的是**后者**。CPU 代价 ≈ 0：卡的图每帧都轮询，细节带那份只在
**它是选中踏板时**才轮询（`if (detailView_ != nullptr && selected_)`），另外 `setSelected(true)`
时补一次同步，否则带会先空一帧。

**★ 为什么卡里的图必须"不拦截鼠标"（本轮的承重推理）。**
`PedalStrip` 用 `ped->addMouseListener(this, false)` —— 第二个参数 false 表示**不监听子控件**，
所以任何拦截鼠标的子控件都会把"点卡选中"吃掉（旧注释原话 "swallowed here by design"）。
卡里的图来自 `EngineView`：构造时就 `setInterceptsMouseClicks(false,false)`，
而 `setEditable(true)` 才是那唯一的开关（`Pull::setEditable` → `host.setInterceptsMouseClicks(on, false)`）。
只对**细节带那份**调 true ⇒ 卡里那份不拦截 ⇒ **70% 的卡面积是可点区而不是死区**。
实测（`_ws/_fx_picture_click.py`，四条全 PASS）：先点 DIST 名牌（选中 3），
再点 CHOR 的**图中心** ⇒ 选中 **0**；同一块图区拖一格 ⇒ `effect_chain_order 0 → 1814400`。

**★ `FxMixBar` 的读数复用旋钮那套换算。** `toDisplayed` + `shortenUnits`
⇒ `distortion_mix`/`compressor_mix` 显示 `0.00-1.00`、九个 `*_dry_wet` 显示百分比、
**flanger 的到 200%**（`display_multiply 200`）—— 全是引擎 `ValueDetails` 自己定的，
横条**没有自己的算术**。值域 `{0,1}` ⇒ 单极、无中线（和 `AmountBar` 相反：
那个是调制量、零在中点、两边长）。条本身是 `moddrag::ModDropTarget` ⇒ 有落点提示
（`dropHot`/`dropHint`，和旋钮同两种记号）、能接调制、右键开调制菜单。
⚠ 拨盘在 34px 条里只剩 **11px**（34 − 11 − 12），远低于主题的 30 ⇒ 这一格**只能**是横条。

**★ 整卡 `setAlpha(0.55)` 删了。** 它把图和条一起压暗，十种效果全关时整条带是一片灰，
读起来是"这页是灰的"而不是"这十个效果是关的"。现在"关"由**名牌**承担：
开 = accent 淡底 + 亮字，关 = 素底 + 灰字；边框 alpha 三段（选中 0.95 / 开 0.35 / 关 0.14）。
LED 14 → 16（`kLedTop 3 + 16 = 19 ≤ kWellTop 20`，17 就顶到底了）；名牌 11 → **16**
（牌内可用高 20，17 是上限）。⚠ 真机默认**十种效果全关** ⇒ 不打开几个是验不出状态表达的
（`_ws/_fx_mix_probe.py` 会把 CHOR/FLAN/SHIFT/DIST 打开再抓第二张）。

**验收。** 三目标串行 `exit=0 errorC=0 errorLNK=0 Linking=2/1/1`；三份二进制里
`FxMixBar / FxLed / FilterResponseView / FxCompressorView / KnobCell` 计数各为 1、三份一致。
实拍 `_ws/shots_fx/fx_mix.png` + `fx_mix_states.png`。

| ID | 缺口 | vital 参照 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| F-1 | 10/10 个效果**都没有专属可视化**（自研 `FxPedals.h` 781 行全文无曲线绘制，唯一图形是 LED） | DIST 454+136 / CHOR 249+201 / FLAN 135 / PHAS 144 / **COMP 172（可拖拽三频段）** / **EQ 162+87** / DELAY·REV 420 | 大 | P1 | ✅ **10/10 已有**（F-1a、F-1b、F-1e、F-1f、F-1g、F-1d-1、F-1d-2、**F-1d-3**）。★ 这一格原先写「7/10 / 只剩 3 个」，是旧账：`8e12696` 把 FLAN/PHAS 做完后没回写台账，`3308ed0` 把 SHIFT 做完后也漏了一拍（本次一起补上）。逐一数过 `FxPedals.h:139-169` 的十行 `PedalSpec`（`FLAN`→`PedalView::comb` `:148`、`PHAS`→`PedalView::phaser` `:151`、`SHIFT`→`PedalView::shift` `:164-165`）⇒ 十个全有 view 字段。另加 DIST 的滤波响应（F-1c，与踏板本身无关） |
| F-1a | **F.FX 的滤波响应曲线**：286×125（F.FX = 7 列，实测 `view 748 0 286 125`），落在细节带右侧，可直接拖（横 cutoff / 竖 resonance） | `distortion_section.h:42-54` | 中 | P1 | ✅ `861226c` 曲线 + `e68165a` 手势 |
| F-1b | **DELAY / CHOR 的通带**：286×125，可直接拖（横 cutoff / 竖 spread）。两者共用 vital 的 `DelayFilterViewer`，所以一个 `FxBandResponseView` 供两个踏板 | `delay_section.h:64-93`、`delay.h:35-37` | 中 | P1 | ✅ `2b14747`（`_ws/_fx_band_view.py` 两踏板全绿） |
| F-1c | **DIST 的滤波响应**（**不是**它的整形曲线 —— 那条是 F-1e）：图形同 F-1a，但形状不在参数里 —— `distortion_section.cpp:218-235` 的 `mix` 写死 1.0、形状来自 `filter_state_.style`（GLSL shader） | 同 F-1a | 中 | P2 | 🔶 **堵点已解开，只差接线**：原先记「要画就得把 shader 算式重写成软件版」，而那份重写**已经做完了** —— `filterdraw::combResponseDb` / `phaserResponseDb` 连同复数工具在 `Visualisers.h`（`8e12696` 搬进来、`68d1163` 把滤波器路径那套 uniform 也补齐）。DIST 的形状走的是**同一份** `kFilterResponseVertexShader`（`shaders.cpp:239-270`、`:472-496`），所以现在只差把它接进一个 DIST 用的视图，不需要再移植一次 |
| F-1d | FLAN / PHAS / SHIFT 的专属可视化 | FLAN 135 / PHAS 144；2 列（下） | 大 | P2 | ✅ **三个全做完**：FLAN / PHAS 是 `PedalView::comb` / `PedalView::phaser`（`FxPedals.h:148`/`:151`，`8e12696`，驱动它们的着色器移植见 F-1d-2）；SHIFT 是 `PedalView::shift`（`FxPedals.h:164-165`，`3308ed0`，方案 A，见 F-1d-3） |
| F-1d-1 | ✅ **COMP 已做**：`FxCompressorView` 三段**上下堆**、可直接拖。vital 的 `CompressorEditor` 本是**纯 CPU 算术**（quad + `getCompressedDb` 四行，`compressor_editor.cpp:705-712`），**没有 GLSL**，所以是**照抄**不是移植 | `compressor_editor.cpp:294-362`、`:705-712` | 中 | P1 | ✅ `1513613` —— 版面的堵点由上面那条**通用下探**解开（86→**78** ⇒ viewW **84**、`dial` 仍 **37**），验收 `_ws/_fx_comp_check.py` PASS（三段最差 **1.67 / 1.15 / 1.40 dB**，膝点 ≤ **0.63 dB**）。图要自己定形（vital 那张是"三段并排 + 实时电平表"，我们要的 84×125 是**竖长**的，三段**上下堆**比并排合适；电平表要 `compressor_low_input` 这类 statusOutput，可以不画） |
| F-1d-2 | **FLAN / PHAS**：两个"shader"是**闭式复数算式**，不是逐像素着色 —— `FlangerResponse`/`PhaserResponse` 都是 `OpenGlLineRenderer`（`flanger_section.h:30`），曲线由**顶点着色器**在 `kResolution` 个点上求值后经 transform feedback 读回（`flanger_section.cpp:172-192`）。**无像素级效果、无迭代状态**，只是把同一个算式算 512 次 | `shaders.cpp:239-270`（comb）、`:472-496`（phaser）；uniform 源：**滤波器路径**是 `filter_response.cpp:429-445`（comb）/ `:528-538`（phaser），**效果器路径**是 `comb_filter.cpp:142-196` + `comb_filter.h:77-81` / `phaser_filter.cpp:59-73` + `phaser_filter.h:49-53` —— 两条路径给的数**不一样**，别混用 | 中 | P1 | ✅ `8e12696`（FLAN/PHAS 两个踏板）+ `68d1163`（把**滤波器**路径的 uniform 也补齐，供 F-1h 用）。两条路径的差别已写进 `filterdraw::combFilterUniforms` / `phaserFilterUniforms` 的注释，验收 `_ws/_fx_comb_phas_shot.py` / `_ws/_fh_filter_model_shot.py` 全绿 |
| F-1d-3 | **SHIFT**：vital **没有**频移器的响应图，得自己设计 | 无 | 中 | P2 | ✅ **`3308ed0` 已落 = 方案 A「两个声道的偏移对」**（`PedalView::shift`，`FxPedals.h:164-165`；地方 386px 用上）。⚠ **本行旧账的算式是错的**（把存储值 log2 与端口 Hz 混用）：`frequency_shifter_range` 在**参数面 / 控制口 / 我们 UI 上都存 log2(Hz)** —— `kExponential` ⇒ `ExponentialScale(min,max,2.0f)` 把 `pow(2,·)` 接到端口（`synth_module.cpp:130-134` + `operators.h:622`），显示层同样 `powf(2,·)`（`value_bridge.h:143`、`synth_slider.cpp:183,455`）；而模块的 `kRange` **端口**才是 Hz（`frequency_shifter.h:69-70` "Hz of shift at \|kShift\| = 1"）⇒ **整条链只换算一次**。正确式子：`shift_hz = clamp(shift,−1,1) × 2^clamp(range_stored, −3.321928, 14.287712)`（min/max/default 恰是 log2(0.1 Hz / 20 kHz / 1024 Hz)，`list` 实测）。`width`/`direction` 决定右声道被拉向镜像那侧多少：`mirrored = shift_hz × (1 − 2·width)`，`direction > 0.5` 时 L/R 对调（`frequency_shifter.cpp:255-259`）。**erra 定了方案 A**：**不画**那条"频谱平移"的谐波梳（引擎里没有频谱，那是自编的理想图，违背"图与声音同源"），改画**双声道那一对**（`L = shift_hz` / `R = mirrored`），正好把 width/direction 这两个"从标签看不出含义"的旋钮摊开。**★ 承重读数（探针实测）**：width **0.5** ⇒ `L +512.00 Hz / R 0.00 Hz`（被拉的那路是**没移的**那路，不是"变窄"）；width 1 ⇒ 严格镜像；direction 1 ⇒ 两路交换；关电源 ⇒ 仍画偏移、变暗（`running 0`）。容差是推出来的（`2·5e-5·full + 0.01`），不是试出来的。验收 `_ws/_fx_shift_shot.py` **51 项 0 失败 0 跳过**。⚠ 全树没有可抄的频移界面（`/d/vital/src/interface/` 零命中）⇒「参照 vital」只能理解成参照它的**视觉语言**（响应曲线 + `OpenGlLineRenderer` 那一套） |
| F-1e | **DIST 的传递曲线**：586×125，可直接拖（竖直 = drive，且**只有**这一根轴，因为图的横轴是波形而不是参数）。六个整形器逐行照抄 vital 的 `getDrivenValue`，**驱动器标度**也照抄 `getDriveValue` —— bitCrush 的 drive 是步长、downSample 是周期，各自刻度不同，所以画的是 shaper 本身而不是它的近似 | `synthesis/effects/distortion.cpp:78-93`、`distortion.h:44-85` | 中 | P1 | ✅ `80168ce`（`_ws/_fx_views3.py` DIST 全绿：type 0→4 重画 5122px / 同 type 写两次 0px；横拖 0 条手势行、画面 0px；竖拖 6 事件逐条对上） |
| F-1f | **EQ 的三段堆栈**：386×125，可直接拖（按**最近手柄**取段，横 cutoff / 竖 gain）。mode 开关的语义按 vital 挂按钮的位置取：低段 ⇒ 12dB 高通、中段 ⇒ **notch**、高段 ⇒ 12dB 低通 | `equalizer_section.cpp:45-64,280-289` | 中 | P1 | ✅ `80168ce`（三条 band 自报 hz 与参数逐个一致；mode 0→1 重画 1176px；按在 band 1 上抓的就是 band 1） |
| F-1g | **REV 的两条 shelf**：286×125，同样可拖。vital 交给 `EqualizerResponse` 的**只有**两条 shelf（`reverb_pre_*` 不进图），所以是两条对角、不是四个角；两个 shelf 增益都是 −6..0（只衰减） | `reverb_section.cpp:81-82` | 中 | P1 | ✅ `80168ce` |
| F-1h | ⚠ **不在 FX 页，但同一份算式**：OSC 的合并 FILTER 列把滤波器设成 **Comb** 或 **Phase** 时，画出来的曲线是**错的**（不是近似） | 见右 | 小 | P1 | ✅ `68d1163`（原缺陷：`filterdraw::magnitudeDb`（`Visualisers.h:4123-4146`）里 `case Kind::comb: num = abs(sin(pi·w/2))` 是**编出来的**，不是 vital 的梳状反馈网络；而 **`phaser` 连分支都没有** ⇒ 落到 `default: num = 1.0` ⇒ 一个谐振低通峰，而相位器其实是一排**陷波**。可达：`kindFor` 在 model 6/7 返回这两个 Kind，`numModels() = 8` 对上 `vital::constants::kNumFilterModels`）。**两处手绘已删，改由 `filterdraw::combResponseDb`/`phaserResponseDb` 求值**。★ 顺带修掉一个更宽的 bug：合并列的 `FilterResponseView(p, int)` 从不初始化 `secondParam_` ⇒ 拼出 `filter_1_`（引擎不认识的名字）⇒ **所有模型、所有风格的 resonance 一直在按 0 画**，不只是 Comb/Phase。验收 `_ws/_fh_filter_model_shot.py` 7 用例 ALL PASS（uniform 容差 5e-3；可分辨列中位误差 0.14–0.86 dB；升 24 半音预测 +77.3px / 实测 +77px） |
| F-2 | 116 个参数里 **76 个在 UI 上完全没有入口** | vital 每踏板全参数可及 | 中 | P1 | ✅ `c608a44` 细节带上屏，借 `addChildComponent` 复用 `fullCells_` ⇒ **116 个全部可达**（最宽的 COMP 19 参数 = 11 列，容量 22，无需分段选择器） |

已对齐：116 个参数**逐个存在**，`named-but-absent: 0`。DIST 的 `amount/phase/spread` vital 自己也不摆；COMP 的 `low_band_unused`、DELAY 的 `delay_time` 是废弃/迁移名，本 build 不创建。

> 便宜的点：`fullCells_` 已经建好了，F-2 只差一个"展开"开关 + 重排。

**图的形状也验过，不只是"图会变"**：`_ws/_fx_views3.py` 证的是**接线**（参数一动就重画）——画噪声的图也能全绿。
`_ws/_fx_shape_check.py` 把**开着效果**拍下的那三张图的笔画从像素里读回来，逐列对**本仓库自己重抄的**
`filterdraw::shelfDb`/`peakDb`（`Visualisers.h:4159,4172`）与 `FxDistortionView::shape`（`Visualisers.h:5749`）：
EQ 最差 **0.8px**（533/571 列）、REV **0.7px**（395/421）、DIST **1.7px = 满量程 0.020**（869/872）；
再加两组地标 —— "shelf 到端点必须到自己的增益""每个手柄点必须落在它旋钮的 (hz, gain) 上"（`Visualisers.h:5304-5320` 原话是
"the marker and the number cannot come apart"），五个手柄中心实测都在 **0.61px / 0.62dB** 以内。
两条标尺纪律（都被骗过，记下来别再踩）：**x 必须用图自己画的十进网格线来标定** —— 截图比 app 公布的矩形**左偏 ~2.3px**，
在钟形 Q≈4.75 的斜坡上就是 1.8dB；**y 反过来不能**用画出来的 0dB 线，因为 `drawHorizontalLine((int) yForDb(...))`
是**先取整到逻辑像素再乘 DPI**（`Visualisers.h:5272`）—— 真 0dB 在 64.1 物理 px，取整后落 63.1，
**实测在 62–63**（高约 1.5px），拿它标定会把对的曲线判成错的。

---

### ★★ 2026-10-07 三个色相 + 一条假条 + 一个字号（`9ef728c`，erra 逐项拍板）

三件事都是 erra 看图提出来的，都落在同一张条带上。**决策是 erra 做的**：EQ 那条要「满强度但拖不动」（不是压暗），配色要「连 `ErraSynthTheme.h` 的表一起改」（全应用一致），BYPASSED 要「十张都画统一字」。

#### 1 配色：五张卡共用一个黄 → 十个色相

`kAccentFx` = `oslaf::kFlanger` = **`#ffd740`**，被 **5 张**卡共用（CHOR / FLAN / PHAS / SHIFT / F.FX）。
根因不是配错：vital **每模块家族只给一个颜色**，而 chorus / flanger / phaser / frequency_shifter 在它那里同属一族，所以四张卡进来时就是 flanger 的黄。灯（16px）、名牌底、边框、MIX 条**四处都带这个色** ⇒ 16px 上分不出谁是谁。

| 卡 | 旧 | 新 | 依据 |
|---|---|---|---|
| DIST | `#ff8a65` 橙 | **`#ef5350` 红** | 削波=红；把橙位腾出来 |
| F.FX | `#ffd740` 黄 | **`#ffb74d` 琥珀**（= `kAccentFilter`） | **顺手修掉一处已有不一致**：`accentForName` 表里 `filter_fx_` 一直给橙、卡上却是黄 |
| FLAN | `#ffd740` | **保留黄** | 它就是这个颜色的来源（上游 flanger） |
| CHOR | `#ffd740` | `#66bb6a` 绿 | |
| PHAS | `#ffd740` | `#ba68c8` 兰紫 | ⚠ 与 `kAccentMatrix` 的 base 同值（巧合）。两者不同屏（矩阵不在 FX 页），先留着 |
| SHIFT | `#ffd740` | `#29b6f6` 天蓝 | |
| COMP / EQ / DELAY / REV | — | 不变 | 棕 / 青 / 粉 / 蓝紫本来就唯一 |

**★ 拆在 `ErraSynthTheme.h` 而不是 `FxPedals` 的 spec 表里，是这次的关键决定**：`accentForName()`（`ErraSynthTheme.h:56`）是**共享解析器**，源列车（`ModuleTrain.h:788`）与调制源取色（`ErraSynthEditor.cpp:1821`）都走它。只改卡上的表 ⇒ 同一个效果「FX 页一个色、列车里另一个色」。一张表，一个答案。

**★ 顺手修掉一个静默兜底**：`accentForName` 的表里**根本没有 `frequency_shifter_` 这一行**（而 `ErraSynthEditor.cpp:1271` 把它当调制源列着，标签 "Freq Shifter"），于是它落到 `best = kAccentOsc` 的兜底分支 ⇒ **频移器这个源在列车和调制点上一直画成振荡器的青色**。加一行即修好（最长前缀规则接管）。**兜底不报错，只给错答案** —— 这张表以后再加模块时记得同一次改两处。

#### 2 EQ 的固定 MIX 条：让它的脸和另外九张一样切

均衡器没有 mix 参数（三个 band gain 就是它的 mix），此前它的**图独占井里 124px**，是十张里唯一切法不同的一张。一张切法不同的卡看起来是**另一种卡**，而不是「一张图更大的卡」——器主原话是「这样样式可以和其他的保持一致」。

做法：`FxMixBar` 加**第二个构造函数**（`FxMixBar(proc, accent)`）而不是新写一个类 ——
值锁 `1.0`、读数 `"100%"`、**`setInterceptsMouseClicks(false,false)`**（所以按压穿过去给踏板选中，和上面那张图一样，井仍然整块可点）、不给拖拽光标。
`apply()` 是**所有手势唯一的写口**，固定那条在这里挡一次就够（不在每个调用点各挡一次）；`syncFromEngine()` 直接 return（它连参数名都是空的）。

**画满强度而不是压暗，是 erra 选的（B 案）**，理由也记在这儿：一条比谁都淡的条读起来像 *disabled*，而它不是 disabled，它只是**不是输入**。区别写在 tooltip 里（`"EQ has no mix - its three band gains are the mix"`）。数字本身是真的 —— 100% wet 就是一个均衡器，没有东西可以拿来和它混。

⚠ **`mix == nullptr` 的语义变了**：以前是「没有条」，现在是「**条是固定的**」。`PedalSpec::mix` 的注释、`buildMixCell(nullptr)`、`resized()` 的注释都跟着改了。
⚠ **它不是调制目标**（名字是空串 ⇒ `isDestination()` 恒假），所以 `Cell` 加了 `modulatable` 标记，**drop hint 与 show-in-matrix 两条遍历都跳过它** —— 否则拖一个源在空中会让均衡器这条亮起来，许一个它兑现不了的愿。

#### 3 BYPASSED 的字号原来靠**继承**：四个字号加一个缺席

| 卡 | 视图 | 改前 | 改后 |
|---|---|---|---|
| CHOR / DELAY | `FxBandResponseView` | 字 ~15px（继承） | 11.1px |
| **COMP** | `FxCompressorView` | **字 9px bold（自己设的）** | 11.1px |
| DIST | `FxDistortionView` | ~15px（继承） | 11.1px |
| EQ / REV | `FxSectionStackView` | ~15px（继承） | 11.1px |
| F.FX | `FilterResponseView` | ~15px（继承） | 11.1px |
| **FLAN / PHAS / SHIFT** | `FxCombView` / `FxPhaserView` / `FxShiftView` | **没有字** | 11.1px |

**根因一条**：`EngineView::paint` 只在 `if (captionVisible_ && caption_.isNotEmpty())` **分支内**才 `setFont(FontOptions(9.0f, bold))`（`Visualisers.h:120`），然后才 `drawPlot(g, plot_)`。
⇒ 卡里那份视图 `setCaptionVisible(false)`（89px 放不下 caption，丙 的改动）⇒ **分支不走** ⇒ 那个字画在 `Graphics` 的默认 ~15px 上；
⇒ 详情带那份 caption 开着 ⇒ 9px —— **同一张图，选中前后字会变大小**；
⇒ `FxCompressorView` 自己 `setFont(9px bold)`（`Visualisers.h:6099`），于是它是条带上唯一"小一号"的那张。

**修法**：加 `fxview::drawBypassed(g, r)`（`Visualisers.h`，紧跟 `fxview::running`）—— **显式设色（`kOffText` α 0.60）与字号，不再继承**，并按框缩放：

```
size = jlimit(9, 15, jmin(r.getWidth() * 0.125, r.getHeight() * 0.20))
```

卡 89×84 ⇒ **11.1px**（原来的 ~15px 占卡宽 **83%**，几乎是撑满的）；详情带（586 宽）⇒ 封顶 15px。
**宽度项领跑**是因为这个字是八个大写字母，宽度才是它要装进去的量；高度项是"宽而扁"的框的天花板。
八个视图（覆盖全部十张卡）都换成它；FLAN/PHAS/SHIFT 在**曲线与网格之后**补画。
⚠ SHIFT 那条**居中在整块上、不是轴上**：轴是 78px 读数栏左边那条窄缝（89−78=11px），字放那儿会被压没；居中落在两个字道（30% 与 72% 高）之间，**既不碰条也不碰两个读数**（算过再画，不是试出来的）。

**验收**（三个都记下来，因为都是"看像素"的判据）：
- 全关一张（控制口把十个 `*_on` 全写 0，20/20 `ok: True`）：**十张卡都有 BYPASSED，且一样大**；EQ 底下是**满条 + `MIX 100%`**，井不再独占 124。
- 全开一张（十个 `*_on` 全写 1）：**十个色相两两可分**，灯 / 名牌底 / 边框 / MIX 条四处同色。
- `_ws/_fx_bp2_probe.py` 出图；`_bp2_strip_alloff.png` / `_bp2_strip_allon.png` / `_bp2_eq_card.png` / `_bp2_comp_delay.png` 在 `_ws/shots_fx/`。

**四步**：单 TU 语法检查 `ErraSynthEditor` exit=0 / errorC=0（不占构建树）；三目标串行 `exit=0 errorC=0 errorLNK=0` 且三份都有 `Linking`；sync `exit=0`（放后台，2m29s —— 前台 120s 会被 SIGTERM，技能 6.113）三目的地与构建树**逐字节一致**、`INSTALLED.json` = `head 9ef728c / dirty false`；pack `releases/ErraSynth_v0.4.0_9ef728c_2026-10-07`；`_acceptance.py --skip-fxp` **PASS (2/2) controls=850 engineParams=872**（controls 数与上一版相同 —— 没加参数，符合预期）。
⚠ 行尾按字节查过：三个改动文件 CRLF 计数与 HEAD 一致（技能 6.115 的常规动作）。

---

### ★★ 2026-10-07 SHIFT 卡的 BYPASSED 被它自己的读数列裁掉了（`05e21c7`）

erra 报：「这里 bypass 状态下没有 bypass 字样」—— 同一屏上 REV 有 `BYPASSED`、SHIFT 没有。

**根因**（`FxShiftView::drawPlot`）：`r.removeFromRight (kReadoutW)` 是**原地修改** ——
`with*` 返回副本，`removeFrom*` 吃掉的是**调用它的那个矩形**。切出 78px 读数列之后，
**同一个 `r`** 又被传给了 `fxview::drawBypassed()` ⇒ 89px 宽的卡只剩 **11px**；
而 `drawBypassed` 的字号宽度项是 `r.getWidth() * 0.125f` ⇒ 1.375，撞
`jlimit(9, 15, …)` 的 **9px 下限** ⇒ 八个粗体大写字母在 11px 宽的框里不是「挤」，
是**什么都画不出来**。上一版（`9ef728c`）给 SHIFT 补 BYPASSED 时，call site 注释写的是
"centred on the whole rect rather than on the axis"，而代码传进去的**正是那条轴**。

**修法**：切割前 `const auto whole = r;`，调用点传 `whole`。**全树只此一处** ——
`grep -n "r\.removeFrom" Source/ui/Visualisers.h` 的 13 处命中里**只有 1 处在
`drawPlot`/`paint` 内**（6649，就是 SHIFT），其余全在 `resized()`，与「十张卡只有
SHIFT 缺字」逐字对上。

**判据**（`_ws/_fx_shift_bypass_probe.py` —— 看**视图自己打的** `fxshift … running N`，
不靠肉眼判 16px 的 LED；那个布尔量就是 `paint` 里 `if (! shown_.running)` 用的那一个）：

| 状态 | `frequency_shifter_on` | `running` | 卡上 |
|---|---|---|---|
| 默认（冷启动） | 0 | 0 | **有** BYPASSED |
| `set 0` | 0 | 0 | **有** |
| `set 1` | 1 | 1 | 无（正确） |

修复前 `default` 与 `off` **逐像素相同**（0 px）、卡上无字 ⇒ 复现了 erra 的报告；
修复后 `off vs on` 差异 **6657 → 7076 px**（+419 ≈ 那行字）。
装机产物上的逐张确认：`_ws/shots_page_check/p1.png`（十张卡**全部**已显示 BYPASSED，含 SHIFT）。

**顺带两条**：① `engineRawValue()` 对**不存在**的参数返回 `0.0f` ⇒「`frequency_shifter_on`
没进引擎，所以 `running()` 恒真」这个假设会推出**相反**的结论（那样反而**会**画字），
可当场排除 —— **假设的推论与观测相反时，它是被证伪而不是被证实**；② SHIFT 的
`frequency_shifter_on` **默认就是 0**（开箱即 off），所以这不是「用户看错状态」。

**四步**：三目标串行 `exit=0 errorC=0 errorLNK=0`（`Linking` 2/1/1）；sync `exit=0`
（后台 3m25s，前台会被 SIGTERM），`all destinations match`、`slot 'shared' now holds:
main (main @ 05e21c7)`；pack `releases/ErraSynth_v0.4.0_05e21c7_2026-10-07`（无 `_dirty`）；
`_acceptance.py --skip-fxp` **PASS (2/2) controls=850 engineParams=872**。

⚠ **验收教训（技能 6.123）**：上一版我是靠**一张整页截图**宣布「十张都有 BYPASSED」的，
而 99px 宽的卡在 1593px 的整页里只占 **1/16** —— 少一行 16px 的灰字根本看不出来。
**验收粒度必须对齐「报告的最小单位」**：说「**某一张**卡没有」就要**逐卡裁切 + 每卡一个
机器判据**（`_ws/_fx_all_cards_bypass.py` 用中央带 44%~57% 的非主色像素数）。
⚠ 同一次探针还暴露一件**我连着判错两次、最后才查清**的事：那张 `MODULES` 页**既不是
`ERRA_SYNTH_TAB` 落空，也不是"抓到别的窗口"** —— 变量是好的（`FX` / `MATRIX` 两种值、
plain 与 `DETACHED_PROCESS` 两种启动标志，按 pid 认领的抓图都落在目标页），
`cap.window(title, pid=)` 也**真的**按 pid 过滤（`scripts/_win_capture.py:80`），
而探针那张整页右上角写着 `control :9766` —— 正是它给自己认领的端口 ⇒ 照片就是它自己的进程。
**确定的事实是"页面会在启动之后离开目标页签"**：探针自带 pid 认领、slot dump 也拿到 10/10
（该 dump 只在 FX 显示时才发），却拍到了 MODULES；A/B 里旧包（`05e21c7`）的页面在
**20–24s 之间自己换了**（帧差 24%），装机那份 24s 内没变 ⇒ **时有时无，机制未查明**
（已排除：全树无 `getCurrentTabIndex` 读点、`setCurrentTabIndex` 只有 env 与 `showPage("MATRIX")`
两处、MODULES 页自身无 tab 代码）。
⇒ 纪律：**抓图前当场判据、抓完当场验页面**（最省事 = 两次"必须不同"的抓图若逐像素相同就报错），
**窗口按 pid 认领**。另：原 band 判据取卡高 44%~57% 而字落在 **~37%**（井 124 = 图 84 + 缝 6 + 条 34，
图中心 = 20+42 ⇒ 62/168）⇒ **带根本没盖住字**，已换成逐卡 off/on 图区差
（`DIST 1745 CHOR 10473 FLAN 1479 PHAS 2297 SHIFT 1743 COMP 2578 EQ 10382 DELAY 10438 REV 10192 F.FX 7077` ⇒ **10/10**）。

---

## MATRIX 页

现状（`29d5bf1` 版）：槽位仍是 64 行 × 5 控件（amount / power / bipolar / stereo / bypass），
但**版面照 vital 重排过**（`modulation_matrix.cpp:379-414`）：
列序 `# / SOURCE / BIPOLAR / STEREO / BYPASS / POWER / AMOUNT / DESTINATION`，
源与目标各占固定 **20%**（实测 1060 逻辑宽下各 209px），**amount 拿中间剩下的全部**
（434px）并且是**条形不是旋钮** —— 一格旋钮要 11px 标题 + 12px 读数才轮到表盘
（`ErraSynthTheme.h:204-221`），在 34px 的行里放不下，读数会溢到下一行去。
表头与每一行共用同一个 `columnsFor` lambda，两者不可能对不上；行里的 `→` 列删掉了
（源在行头、目标在行尾，箭头指向的地方什么都没有）。

行数按 vital 的 `checkNumModulationsShown`（`:976-994`）：空表 1 行，否则最后一条连接 +2，
其余 `setVisible(false)` 而不是画短 —— 原先铺满 64 行，13 条 `--  empty` 堆在几条真连接下面。
实测：空表 1 行、6 条连接的表 7 行。

三个开关各有记号（`ControlSwitch` 的 `SwitchMark`）：bipolar 是箭头图形
（`paths.h:577-599`）、stereo 是 `L/R`、bypass 是描边圆+斜杠。三种记号在两种状态下都画，
状态只由颜色表示。★ bypass 的记号改过一版：第一版直接画 U+2298 字符，实测 on 状态只有
**6** 个 accent 像素，而 bipolar 箭头有 **112** —— 一行里最不显眼的偏偏是正开着的开关；
改成同粗细描边后是 **372**，三个记号墨量才拉平。

| ID | 缺口 | vital 参照 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| M-1 | 行内**不能指派**源与目标 —— `src`/`dst` 是只读 `juce::Label`（`ErraSynthEditor.cpp:565-568`），建线唯一途径是从 dock 拖到目标控件 | `modulation_matrix.cpp:328/336` 两个 `ModulationSelector` 下拉（vital 的主要建线方式） | 小~中 | P1 | ✅ **`e07c931` 已做**：行内 `src`/`dst` 从只读 `juce::Label` 换成 `osui::MenuCell`（`ControlWidgets.h`，**把 Label 当子组件**画字 ⇒ 静息时就是原来那个 label，字体/1px 内缩/压缩比都不重推）。空行选源后**自动接着问目标**；**有连接的行就地改名**（`reassignModulation` —— `createConnection` 取首个空槽会把行**跳走** ⇒ 不能重建；槽留着 ⇒ amount/power/bipolar/stereo/bypass 全留）。**顺带修掉** `refreshCaptions()` 拿队列**位置**当槽号的 bug。验收 `_ws/_matrix_menu.py` **23 项 0 失败 0 跳过**；**静息时整张客户区与改前逐像素相同** |
| M-2 | 没有 **modulated remap 曲线**编辑（vital 有 `grid_size_x/y` + 涂改曲线 + `MOD REMAP n`）—— 这些不是引擎参数而是引擎状态，**引擎支持**（`synthesis/modules/modulation_connection_processor.h:48-50` `processAudioRateRemapped`） | `modulation_matrix.cpp` | 中 | P1 | ✅ **`2f6da0d` 已做**：**点行号**就地打开**该连接自己**的 remap 曲线编辑器（曲线是引擎 state 不是参数 ⇒ 读 `mod action=curve op=get slot=N`、写 `op=set`，与参数面两条路由；`refreshCaptions()` 的缓存键含 `curveRow_` ⇒ 换行会重画标题）。**顺带逼出一个真缺陷**：`curveForSlot` 的空槽守卫**不可达** —— `ModulationConnectionBank` 构造时把 64 条连接**连 `modulation_processor` 一起预分配**（`synth_types.cpp:50-56`）⇒「有 processor」恒真，空槽读曲线会**答一条线性曲线 + 一个真 revision 而不是拒绝**；已改按 `source_name`/`destination_name` 非空判（`modulationLinks()` 用的同一条）。验收 `_ws/_matrix_curves.py` **50 项 0 失败 0 跳过**（含**静息 0px 差** vs M-2 前基线 = 没变丑；`A5` 六选五、`linear`/`saw_up` 恰撞一对；`B5` 断开后恰好 1 行） |
| M-3 | 没有实时调制读数（vital `ModulationMeterReadouts` + 每行 meter） | `modulation_manager.cpp:403/511` | 小 | P2 | ⬜ **仍未做**（按 erra 说的顺序排在 M-2 之后）。地基已在：`AmountBar` 会显示被驱动值 + 画 base 刻度；`drivenControlValue`/`readout` 是「调制之后的值」的现成 oracle。⚠ 注意控制率/音频率两套语义（见技能 6.102） |

已对齐：320 个控件全接（64 行 × 5）；旋钮上的调制环有（`ControlWidgets.h:345`）。
⚠ 但**只有 `KnobCell` 调用了** `paintModulationRing` / `makeModRing` / `setCollarHandlers`
⇒ 下拉 / 开关 / 量化格被调制后在屏上是**没有记号**的（见技能「交互层现状」）。

---

## 调制器（ENV / LFO / RANDOM）+ dock

**结论：参数层对等（96/96）；渲染层**曾经**不是 —— 20 个参数实例被 tier 规则吞掉（P-5），2026-10-05 全部补上（P-5 → ✅）。** ENV/LFO/RND/MACRO = 6/8/4/4，与 vital 逐个相等。`ModDock.h:29-39` 论证的「三族同屏可对比」仍优于 vital。
参数层：引擎 `lfo_N_*` 共 **96 个 = 12 × 8**，12 个尾名与 `PanelLayouts.h:354` 的 `lfoLayout` **逐字一致**，实测 **MORE 0**（`_ws/_coverage_out.txt`）。
⚠ **但 `MORE 0` 只证明「被 layout 提名过」，不证明「真的画出来了」**（判据盲区，见 P-5）。2026-10-05 实拍 dock 后，交互/渲染层共 **2 条真缺口**：P-4 ✅、P-5 ✅（同日修完）。

| ID | 缺口 | vital 参照 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| P-3 | ★ **`sync` 决定谁有效，而三组参数全都常驻**：`sync = Seconds` 时只有 `frequency` 有效；`Tempo / Tempo Dotted / Tempo Triplets` 时轮到 `tempo`（**引擎此时完全丢弃 `frequency`**，`operators.cpp:337-343`）；`Keytrack` 时是 `keytrack_transpose` + `keytrack_tune`。vital 做成**一格三用**（`TempoSelector::setValue` 对三组分别 `setVisible`，`tempo_selector.cpp:56-62`），我们这边是 **4 个常驻格**（`FREQ` 主行 / `KEYTRK TUNE` 主行 / `TEMPO` 暗行 / `KEYTRK TRANS` 暗行）⇒ 在 **Tempo 模式（引擎默认）**下 `FREQ` 是死格，`KEYTRK` 两格也是死格。⚠ **原描述（2026-10-05 前）写的是「三格」并断言「选 Seconds 后 tempo 格仍可写」—— 前提是错的，那时 `tempo` 格根本不存在（P-5）** | `tempo_selector.cpp:56-62`（5 模式枚举，选中后隐藏不相干滑块）、`operators.cpp:337-343` | 中 | P3 | ⬜ 未做（P-5 已解阻；这一项问的是「谁**该**显示」，不是「谁没有格」） |
| P-4 | **LFO 曲线没有 smooth 开关**：`LineGenerator::setSmooth()` 改的是引擎 `render()` 出来的曲线**本身**，且写进 preset 的 `smooth` 字段（`data["smooth"] = smooth_`）⇒ 别人的 patch 里带 smooth，我们的编辑器**看得见、改不了**（自研只在 caption 里**读** `line_->smooth()`，全树零 `setSmooth`）。vital 在 LFO 面板标题栏放了个半正弦图标的 `OpenGlShapeButton`（`lfo_section.cpp:167-173`） | `src/interface/editor_sections/lfo_section.cpp:167-173/334-335`、`src/common/line_generator.h:41`、`line_generator.cpp:183-184/128` | 小 | **P0（丢的是能力，不是便利）** | ✅ **已修**（`93a101a`），见下 |
| P-5 | ★★ **`lfo_N_tempo` ×8 + `random_N_tempo` ×4 + `random_N_style` ×4 + `random_N_stereo` ×4 = 20 个实例根本没有格**（原记录只列了 LFO `tempo` 与 RND `style`；实拍补齐了 RND 的 `tempo` / `stereo`）—— 参数**被两条 tier 规则同时拒收**：主行轮 `accepts`（不是连续量）否决它，暗行轮 `wanted()` 又因为它在 `primaryTails` 里而返回 false ⇒ **两个 tier 都不要它**。不是形态差异、是**无 UI** | `tempo_selector.cpp:36-70`（一格里画 sync 图标 + tempo 数值）、`lfo_module.cpp:42`、`random_lfo_module.cpp:31-33` | 中 | **P0（丢能力）** | ✅ **已修**（2026-10-05），见下 |
| P-6 | ★ **LFO 曲线编辑器整条上下反了**：自研把引擎点空间的 `point.y` 当成「高度」用（`r.getBottom() - r.getHeight() * v`），而 vital 的点空间 y 是**「从顶往下量」**的（`point.y = 1` 在**底边**）⇒ 曲线连同三个手柄一起上下镜像，默认 Triangle 画成 **V**（vital 是 **∧**），**初始状态就是反的**。`readCurve()` 的 `curve_ = 1 - buffer = point.y` 与 `points_.second` 同语义、内部自洽 —— 错的不是数据，是最后一步屏幕映射 | `line_editor.cpp:745`（`padY` 是恒等缩放的 padding）/`:964`（`y = 1 - padY(h*point.y)*2/h` ⇒ `point.y=1` 落底边）/`:1025`,`:1060`（显示给用户的数 = `1 - point.y`）；`line_generator.cpp:189`（`buffer_[i+1] = 1-y` 才是「从底往上量的高度」）；参考图 `_ws/shots_lfo_panel/ref_vital_panel.png` | 小 | P1 | ✅ **已修**（`e4e89e5`），见下 |

### P-6 实现（2026-10-11，`e4e89e5`）—— 只翻显示映射，逻辑一个字节都没动

vital 的三条独立证据同向：`LineEditor::padY()`（`:745`）是**恒等缩放**的 padding，所以 `setPointPositions()`（`:964`）的 `y = 1 - padY(height * point.y) * 2 / height` 把 `point.y = 1` 映到 GL 的 `y ≈ -1`，即**底边**；同一个面板显示给用户的数 = `1 - point.y`（`:1025`/`:1060`），Triangle 两端读出 0、顶点读出 1；参考图里 Triangle 是 **∧**。⇒ 引擎 `render()` 写的 `buffer_[i + 1] = 1 - y` 才是「从底往上量的高度」（GL y-up 直接用），**点空间的 y 是「从顶往下量」**。

改 **5 处**、全在 `Source/ui/Visualisers.h`、**纯显示层**：`yAt` / `pointCentre` / `segmentCentre` 三处 `r.getBottom() - r.getHeight() * v` → `r.getY() + r.getHeight() * v`；`mouseDoubleClick` / `mouseDrag` 两处 `(plot_.getBottom() - pos.y)/h` → `(pos.y - plot_.getY())/h`。**前 3 处是「画在哪」、后 2 处是「点在哪」，必须成对翻** —— 只改一边会让手柄和它的倒影分家。`hitPoint()` / `hitPower()` 走的就是那两个 centre 函数，自动跟着对。

**没动**：`LfoShapeView::drawPlot`（用**没翻**的 buffer，配 `bottom - h*v` 本来就画 ∧；且它在 `Source/` 里**没有任何实例化点** = 死代码 —— ✅ 2026-10-12 `a7c9b0d` 已整体删掉）、`RandomShapeView`（自建值序列，值空间，对）、`readCurve()` 的 `1.0f - buffer[i]`（**保留** —— 它是上面 5 处能一起翻的前提，只把注释里说反的理由改对）、smooth 开关图标。右键 `Flip vertical`（`line_->flipVertical()`）是**引擎级**翻转（改 `points_`、进预设、音频听得见），与显示轴是两件事，未碰。

**验收 = 行为前后对照**（`python _ws/_lfo_axis_pair.py`）：同一动作跑 `D:\errasynth\ErraSynth.exe`（12:12:56 = `6620147`）与 `C:\osb\...\Standalone\ErraSynth.exe`（12:50:16），只启动 / 等 dock 发布 `curve screen` 矩形 / 抓图 / 关掉，**不点击、不改参数**。按列取「最靠下的曲线像素」（整列都是曲线像素的列按 playhead 丢弃），比左端列与中间列：

| tag | left | mid | right | 形状 |
|---|---|---|---|---|
| before `6620147` | 33 | **104** | 33 | **V**（中间更低） |
| after `e4e89e5` | 86 | **33** | 87 | **∧**（中间更高） |

整窗并排 `_ws/shots_lfo_axis/{before,after}_window.png`：OSC / ENV / RANDOMS / FILTER / 旋钮行**逐像素一致**，只有 LFO 那条曲线翻了 ⇒ 外科手术式。`scripts/_acceptance.py`：**PASS (3/3)**。

⚠ **两个判据陷阱（本轮真踩了）**：① `cap.rect_in_client(hwnd, box)` 的 `box` 是 **(x, y, w, h)**、不是 `(l, t, r, b)`（对照 `_lfo_panel_shot.py` 的 `(0, 0, 1060, 742)`）—— 传错会裁出**整窗**，判据因此报 `平 / 无法区分`，**先怀疑测量、别怀疑改动**；② 曲线区顶部 ~11 逻辑 px 是 caption 行（写青色文字）⇒ 列扫描必须从 `y0 ≈ 22~30%` 起，否则文字混进曲线像素。

### P-4 实现（2026-10-05，`93a101a`）—— 真鼠标 + 引擎侧读回

落点：**曲线视图自己的 caption 行右端**（11px 高、整行可点），左半仍是 `N PT`。这行是**从 `plot_` 里切出来**的、不是盖上去的 —— saw 的最后一个点就在右上角，盖上去正好压住它，**抓不到的 handle 等于形状再也改不了**。代价是 plot 61px（原 72），比留一个死角划算。

图标画的就是开关选的那条插值：**关 = 直线，开 = 引擎真正用的抬余弦**（`LineGenerator::smoothTransition`），所以 11px 里不需要文字标签。`commit()` 里把「`render()` + 回读 + caption + 轨迹」抽成 `afterEdit(tag)`，切换走 `setSmooth()`（它自己 render）→ `afterEdit("smooth")`，**一次手势一次 render**。

| 观测面 | 结果 |
|---|---|
| 控件存在且可定位 | 切换前 dock 发布 `curveswitch screen 808 527 30 11  smooth 0  renders 6` |
| 一次真点击 | `smooth 1`、`renders 7`（**正好 +1** ⇒ `setSmooth` 真的跑了，不是只重画） |
| 形状**为何**变 | 画面变 **5214/46184 px（11.29%）**，而引擎报的 3 个点、2 个 power **逐字节未变** ⇒ 变的是插值，不是 handle 动了 |
| 可逆 | 再点一次 → `smooth 0`、`renders 8`，画面与初始**逐像素相同**（0/46184，mean 0.00）。**单向 latch 也能骗过上面两条，这条防它** |
| 引擎完整性 | `_acceptance.py --skip-fxp` → `PASS (2/2)` `controls=786 engineParams=808 version=0.4.0`（开关不是参数，计数不变，符合预期）。⚠ **786/808 是 S4 之前的基数**，现在这两项是 **850/872**（见文首「计数基数」注）；结论（开关不改变计数）不随基数变 |
| 三产物 | 特征串 `curveswitch` 1/1/1；O-3 的 `ttwtprompt` 仍 1/1/1 |

复现 `python _ws/_lfo_smooth.py`；画面 `_ws/shots_lfo_smooth/lfo_smooth_sheet.png`（四格：直线 → 空的开关 → 同点变 S 曲线 → 点亮的开关）。

⚠ **判据陷阱（我第一版就写错）**：trace 是**追加**的，`findall` 拿到的是全部历史行，前后长度必然不同 ⇒ 会报「点变了」的**假 FAIL**。要比的是**每个点索引的最新值**（`_lfo_smooth.engine_shape()`）。

### ★★ P-5 证据与机制（2026-10-05）—— 实拍 dock，不是推断；**同日已修**

erra 拿 vital 的 LFO 面板截图问「**这个地方（`Trigger` / MODE + `1/4` ♪ / TEMPO）我们有吗**」。
答案：**MODE 那一格有（且显示同一个值），TEMPO 那一格没有** —— 而这不是排版差异，是 `tempo` 参数**压根没有控件**。

复现：`python _ws/_lfo_panel_shot.py` → `_ws/shots_lfo_panel/00_window.png`；对比图 `_ws/shots_lfo_panel/tempo_pair.png`。

**自研 LFO block 实拍（8 个 LFO 都一样）**

| tier | 格数 | 逐格 | 对应参数 |
|---|---|---|---|
| 主行（旋钮） | 6 | `FREQ` / `PHASE` / `SMOOTH TIME` / `DELAY TIME` / `FADE TIME` / `KEYTRK TUNE` | frequency / phase / smooth_time / delay_time / fade_time / keytrack_tune |
| 暗行（dim） | 5 | `SYNC TYPE`(Trig▾) / `SYNC`(Te▾) / `SMOOTH MODE`(On) / `STEREO` / `KEYTRK TRANS` | sync_type / sync / smooth_mode / stereo / keytrack_transpose |

12 个参数里只有 **11 个**上了屏 —— 缺的正是 **`tempo`**。

**机制：`PanelLayouts.h` 的两条规则打架，参数掉进缝里**

```cpp
// :398  primaryTails("LFO") —— 「谁该上主行」
lfo { "frequency", "tempo", "phase", "smooth_time",
      "delay_time", "fade_time", "keytrack_tune" };      // ← tempo 在里面
// :437  limit = primary ? kDockMainColumns(=6) : 无限
// :440  wanted()：尾名 ∈ tails ⇒ return primary
//              （即：主行轮「要」，暗行轮「不要」）
// :457  && (accepts == nullptr || accepts (name))
// :1036 accepts = isContinuous = 不是 choice、不是 switch
//            isChoice = lookup != nullptr && (max - min) > 1
```

- `lfo_N_tempo` 的 `string_lookup = kSyncedFrequencyNames`（`Freeze/32/1/…/1/4/…/1/64`，max−min = 12）⇒ **是 choice**
  ⇒ 主行轮 `accepts` **否决**它（设计意图：56px 的下拉只显示首字母，放主行没意义，代码注释在 `:1029-1035`）；
- 但它的尾名**在** `primaryTails` 里 ⇒ 暗行轮 `wanted()` 返回 `!primary` = **false**，**也不收**；
- ⇒ **两个 tier 都不要它** ⇒ 没有格。

`primaryTails("LFO")` 有 **7** 个尾名而 `kDockMainColumns = 6`，本来就会挤掉一个 —— 但挤掉的是「最后一名」，`tempo` 不是被挤掉的，它是**被 `accepts` 判出局、又被 tails 挡在暗行外**。`PanelLayouts.h:423-425` 那句「a parameter can be dim but it **cannot be absent**」被这条组合违反了。

**两处交叉验证（同一机制，不同家族）**

| block | primaryTails | 主行实拍 | 暗行实拍 | 缺谁 |
|---|---|---|---|---|
| `LFO 1` | 7 个（含 tempo） | 6 格 | 5 格 | **`tempo`** |
| `RANDOMs` | 6 个（含 tempo / style / stereo） | 3 格（FREQ / KEYTRK TRANS / KEYTRK TUNE） | 2 格（SYNC TYPE / SYNC） | **`style`**（+`tempo`；`stereo` 是 2 值 switch，同判） |

两个 block 的主/暗行逐格都能被同一套规则推出来（顺序、`accepts`、`limit` 全对得上），所以这是机制、不是我看走眼。

**影响（是能力，不是便利）**

- LFO 的 `sync` 选 **Tempo / Tempo Dotted / Tempo Triplets** 后，速度由 **`tempo`**（音符时值）决定 —— 而 `tempo` 无格 ⇒ **这三种模式下速度调不了**（只有 preset 带进来的值有效）。
- RANDOM 的 **`style`** 无格 ⇒ **波形风格（Perlin / S&H / Sine …）选不了**，只能吃默认。

**★★ 而且引擎默认就在 Tempo 模式 —— 所以是「开箱速率不可调」，不只是「某个模式下调不了」**（2026-10-05 补，源码链）

```cpp
// synth_module.cpp:253  createTempoSyncSwitch 里 sync 的初值就是 1
cr::Value* sync = new cr::Value(1.0f);      // kFrequencySyncNames[1] = "Tempo"
// lfo_module.cpp:42/49   速率先过这层选择器，才接到 LFO
Output* frequency = createTempoSyncSwitch(prefix_, free_frequency->owner,
                                          beats_per_second_, true, input(kMidi));
lfo_->plug(frequency, SynthLfo::kFrequency);
// operators.cpp:337-343  TempoChooser::process —— 二选一，互斥
poly_mask frequency_mask = poly_float::equal(sync, kFrequencyMode);     // 仅 Seconds
poly_float tempo_adjusted = triplet_mult * dotted_mult * tempo_value;   // 时值 × BPM
poly_float result = utils::maskLoad(tempo_adjusted, input(kFrequency)->at(0), frequency_mask);
```

⇒ 默认 `sync = Tempo` ⇒ LFO 速率 = `tempo` × BPM，`lfo_N_frequency` **被完全丢弃**；而 `tempo` 没有格、
`FREQ` 格却仍常驻且可写（P-3）⇒ **默认状态下 LFO 速度是调不了的**，除非先去 `SYNC` 格把模式切成 Seconds
（那已经是换一种同步模式，不是「调速度」）。实拍佐证：`_ws/shots_lfo_panel/00_window.png` 里
`SYNC` 显示 `Te…`(Tempo)、`FREQ` 显示 `0.5 s`（冷启动零点击）。

**整块面板的逐件对照**（顶栏那 6 个件、`phase` 条的形态差异、5 件取舍的判据）见
`_ws/LFO_PANEL_VS_VITAL.md`，实拍对照图 `_ws/shots_lfo_panel/panel_pair.png`。

**⚠ 这条也暴露了 `param_coverage.py` 的判据盲区**：它的口径是「参数是否被某个 layout 提名」，`tempo` / `style` 都在 `lfoLayout` / `randomLayout` 里 ⇒ 报 **MORE 0**。**提名 ≠ 渲染**（后面还有 `primaryTails` / `accepts` / `limit` 三道筛）。以后拿 `MORE 0` 当「UI 全覆盖」的证据时，要补一句「不含 tier 规则吞掉的」。

### ✅ P-5 实现（2026-10-05）—— 修规则，不删数据

改的是那两条规则的**接缝**，不是把 `tempo` / `style` 从 `primaryTails` 里划掉。划掉也能修，但那样「这些参数值得上主行」这条信息就永久丢了 —— 而它是对的：`tempo` 确实该在主行，只是主行**收不下**它（不是连续量，一个 56px 的下拉只会显示首字母）。所以让 veto **降档**而不是**抹除**：

```cpp
// PanelLayouts.h  splitSourceTier  —— 主行轮不变，暗行轮接住被否决的白名单成员
for (const auto& t : tails)
    if (t == tail)
        return primary || (accepts != nullptr && ! accepts (param));
// 收选过滤只在主行生效（暗行不按类型筛）
&& (! primary || accepts == nullptr || accepts (name))
```

```cpp
// ErraSynthEditor.cpp  同一个 veto 传给暗行轮，否则暗行无从知道谁被主行拒了
const Layout rest = splitSourceTier (source, kind, layout, false, isContinuous);
```

**为什么不是「放行 choice 上主行」**：主行是**旋钮**的语言（连续量），暗行是**模式/选择**的语言（caption + 胶囊下拉）。`sync` / `sync_type` / `smooth_mode` / `stereo` 本来就在暗行，把 `tempo` / `style` 放到它们旁边才是自洽的；放主行还会挤掉一个真正的旋钮。

**改前 / 改后（实拍，`ERRA_SYNTH_DOCK` 冷启动零点击）**

| block | 改前 | 改后 |
|---|---|---|
| LFO 1 主行 | 6 格 FREQ / PHASE / SMOOTH TIME / DELAY TIME / FADE TIME / KEYTRK TUNE | **不变** |
| LFO 1 暗行 | 5 格 SYNC TYPE / SYNC / SMOOTH MODE / STEREO / KEYTRK TRANS | **6 格**，`TEMPO`(1/2) 插在 SYNC 后 |
| RANDOM 1 主行 | 3 格 FREQ / KEYTRK TRANS / KEYTRK TUNE | **不变**（留 3 个空位，见 P-3） |
| RANDOM 1 暗行 | 2 格 SYNC TYPE / SYNC | **5 格**，`TEMPO`(1/4) / `STYLE`(Perl…) / `STEREO`(Off) 补入 |
| ENV 1 | 6 + 3 | **不变**（回归对照） |

**验收（不只截图）**

| 观测面 | 结果 |
|---|---|
| 三个产物同源 | `Standalone` 16:19:10 / `VST3` 16:19:15 / `VST` 16:19:20，`error C` = 0、`LNK` = 0 |
| 单 TU 语法 | `_ws/_syntax_check_tu.py Source/ui/ErraSynthEditor.cpp` → `1/1 OK` |
| 格子在屏上 | `_ws/_dock_shot.py` 实拍，逐格点名（上表） |
| 暗行格**能改引擎**（switch） | `_ws/_dock_tier.py`：点 RANDOM 暗行 `STEREO` 格 → `random_1_stereo` 0 → 1，**再点一次 → 0**（防单向 latch） |
| 暗行格**能改引擎**（choice） | 同脚本：点 LFO 暗行 `TEMPO` 格 → 弹出 13 项音符时值菜单（'menu' 窗口 +132 高），当前选中 `1/2` 与引擎 `lfo_1_tempo = 7` 一致 |
| 证据图 | `_ws/shots_gap/tier_pair.png`（改前 LFO 暗行 / 改后 LFO / 改后 RANDOM / 弹出的 tempo 表）+ `tempo_menu.png` |

⚠ 探针两个坐标坑（已修，见技能 6.38）：trace 的 `screen` 是**屏幕逻辑坐标**（×scale 即可，**不能**再加 `client_origin`，否则整体偏出目标 ~200px）；`ERRA_SYNTH_DOCK` 的成员号是 **0-based**（`setSelected(member - 1)`），而 RANDOM 家族的第 0 个成员是 **`ALL`**——它没有自己的参数，"RND 1" 会打开一个空暗行，要点 RND 1 得传 `RND 2`。

**修法（三选一，等 erra 定）**

- **A**：`primaryTails` 里删掉 `tempo` / `style` ⇒ 它们落到暗行，与 `sync` 相邻（最贴 vital 的语义：`TempoSelector` 就是把 sync+tempo 画在一起）。改动 2 行。
- **B**：`accepts` 放行「在 tails 里但放得下」的 choice ⇒ 但主行 6 列已被 7 个 tails 中的连续项占满，等于换个人掉缝里，不解决。
- **C**：把 `sync` + `tempo` 合成一个 `ChoiceCell` 那样的复合格（照 vital）⇒ 最贴参考实现，但要新写控件。

---

## SETTINGS 覆盖层 + 全局区

现状：6 个 ParamPanel（VOICE / PORTAMENTO / WHEELS / GLOBAL / DISPLAY / MIX）+ MORE 兜底 + ANALYSIS（示波器 + 频谱）+ LIBRARY 三目录框。

| ID | 缺口 | vital 参照 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| S-1 | 没有输出电平表（自研全 UI 零电平表，grep `levelMeter\|PeakMeter\|getMagnitude` 在 `Source/ui/` 全空） | `volume_section.cpp:55-60` `PeakMeterViewer` 左右各一 | 小 | P2 | ⬜ |
| S-2 | 预设浏览器深度：单目录弹窗列表 vs vital 全屏浏览器（分类/搜索/收藏，1075+1401 行） | `preset_browser.cpp`、`popup_browser.cpp` | 大 | P2 | ⬜ |
| **S-2b** | ~~**MORE 兜底里 64 个恒零空旋钮**（erra 2026-10-09 截图发现：一整列 `MOD 1 PARAM 1…`）。那是用户模块机架的调制槽 `user_mod_<k>_param_1..8`，**8 个链位 × 8 个槽 = 64 个**。引擎**无条件**注册它们（`D:/vital/src/common/synth_parameters.cpp:423-550`，理由写在 :417-419：`load_save` 会丢弃目标找不到的调制连接，所以名字必须常驻），而 MODULES 页只在链位上**真的坐着模块**时才把槽画成卡片上的旋钮（`UserModulesPage.h:1684-1718` 走 `chain()->modules()`）⇒ **空机架时没有任何控件认领这 64 个名字**，全部落进 SETTINGS 的 MORE，读数恒 0、拧了也没作用，正是用户打开 SETTINGS 会去找的那个面板~~ | 引擎参数表 → 编辑器 claim | 3 行 | P2（是 bug 不是设计） | ✅ **已修**（2026-10-10）—— 在算 `leftover` 之前整组认领（`ErraSynthEditor.cpp` `buildPages()` 里 MATRIX 段之后、SETTINGS 段之前，`for pos × for slot`）；槽数提成命名常量 `kUserModSlotsPerPosition`（`UserModulesPage.h`，紧挨 `userModSlotName` —— 那里已是"引擎拼写"的单一真源）。**判据**：`tools/param_coverage.py --live` 实测 **64 → 0**、离线 86 → 22（那 22 条是引擎从不创建的 name，与本条无关）、`named by layouts` 451 → 515（+64）。⚠ 顺带治本了工具的第三种盲区，见 OSC 章节 |

已对齐（曾误判成缺口）：屏幕键盘（`ErraSynthEditor.h:518` `MidiKeyboardComponent`）、预设条（点名弹列表 / `‹ ›` 挨着名字 / SAVE 三格式 / 导入报告 / 控制端口显示；名字的**字段外观**是 2026-10-08 补的，见下一节「预设条」）、分析视图（示波器 + 频谱，位置不同能力相同）。
`tuning` / `frequency_display` / `skin` 本 fork 引擎表里根本没有 → 不适用。

---

## SAMPLE 页波形编辑器（自研独有，第一期）

vital 的 `SampleViewer` 是**只读**的：它画峰值、画播放提亮，没有任何编辑手势，也没有把采样倒出插件的路。这里加的是一层编辑手势 + 一条导出通路，`Source/ui/SampleEdit.h`（编辑模型 + bake + 写 wav，纯头）持有唯一真源，`SampleView` 只负责画和接手势。

八个抓手，全部几何从 `waveArea()` 推（不是各画各的）：出点/入点竖线、两个淡变圆点（停靠在**天花板高度 + `kParkOffset` 偏移**，所以零长度的淡变不会躲在裁剪线上）、电平菱形、RESET 字形（**有编辑才画**）、右上角十字标（**有源文件才画**）。手势：拖 = 改；**Alt 拖**裁剪线 = 不吸零交叉；**双击** 电平/入点/出点 = 单项归零（第一期唯一的撤销）；**右键淡变** = 选曲线（linear / exp / S）；**右键 RESET** = 全清；**拖十字标出去** = 写 `Generated/<stem>_edit.wav`（24 bit，裁切 + 包络 + 电平，顶到满刻度就**整体缩放而不是逐样削波**）并交给 OLE 拖放。名称去掉尾部 `_edit` 再拼，重复导出不会长出 `_edit_edit`。

判据（`_ws/_sampleedit_probe.py`，九项全 PASS）：抓手矩形由 App 自己发（`fxedit ... screen x y w h`，**别在 Python 里重算**）；导出文件 **21349 帧 = 0.8068 × 26460 精确相等**、峰值 `min(1.0, 0.89996 × 3.162) = 1.00000`、淡变按「导出 ÷ 原文件同窗口」的**比值**量（原素材自带窗形，绝对峰值会把"没写淡变"读成"有淡变"），16 个点最差 0.018 = 440 Hz 半个周期的量测分辨率；原文件 md5 不变。

**第九项是唯一读像素的一项**（`check_picture()`），因为它要挡的那类 bug 在**所有数字里都看不出来**：2026-10-07 erra 截图发现屏上多了一条横穿采样的对称线，而八项判据全绿 —— `fxedit state` 说的就是它该说的、抓手矩形就在抓手的真实位置、导出的文件分毫不差。所以这一项**不看 App 的话，只看图**：逐行问"这一行比它上下各 5px 亮多少、能亮多长"，一条横线就是"亮很久"的行。允许长横线的只有四处 —— 包络平顶 / 天花板（都在 `plateauY`，用 App 自己的 `jlimit(0,1,10^(db/20))` 算，且是**高度比例**所以不用换算逻辑↔物理）、采样自身在波形顶底的平段（**从图里量**填充区边界，不预测，因为素材形状不是这个文件该管的事）、中心线。其余一律失败并报出行号与它距波形区顶的距离。

**它抓不到什么，也写在注释里**：非水平的杂散笔画（镜像的*斜坡*每像素爬 3px，永远填不满一行），以及恰好落在采样边缘上的杂散。这两类这个模型不管，说清楚比假装管得住好。

**自证能力**（判据必须能抓到旧 bug，否则只是被教成 PASS）：`python _ws/_sampleedit_probe.py --image-only _ws/shots_sampleedit/sample_edited_buggy.png` —— 对 `d38d032` 那张**带着旧 bug** 的留档截图，报 `STRAY row 309/310 … 0% explained` 并 FAIL；把那条线用填充色抹掉再跑同一张图（`_ws/_unmirror.py`）→ `strokes with no reason: 0` 并 PASS。两端都验过才写进这里。

| ID | 缺口 | 说明 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| S-3 | **编辑听不到**：引擎里跑的仍是未编辑的采样，编辑只活在导出文件里 | 要把 bake 结果送回 `Sample::loadSample` 才有 A/B。第一期没做（用户口径：「拖出去的是编辑后的版本」） | 中 | P2 | ⬜ |
| S-4 | ~~编辑**不进预设**~~ | **已做**（erra 定「要进」，2026-10-08）。落点选在 `vital::Sample` 而**不是** `LoadSave`：`settings_data["sample"]` 是三条保存路径（`getStateInformation` / `.errasynth` / `.vital`）的**唯一汇合点**，加一个 `edit` 字段三条自动全覆盖，保存/加载逻辑一行不动。引擎侧只在**非默认**时写键（旧预设字节不变），读时**先清零再读**（否则继承上一次采样的编辑）。新增 `Sample::getVersion()` 作「预设换了采样」的信号 —— 预设加载替换音频却**不命名文件**，只靠路径会让连续两个预设都读到空路径、旧编辑留在屏上 ⇒ `SampleView` 用 **version + path 双信号**。「抓手是这文件的」是**加载**这件事的事实而不是两条路径之差 ⇒ `loadSampleFile` 里显式清零。判据 `_ws/_s4_probe.py` **7/7**（含两条边界：无编辑时**不写** `edit` 键 / 再 import 无编辑的 state 编辑**不残留**） | 小 | P3 | ✅ |
| S-5 | 没有多级撤销 | 用户明确「一期只给 RESET」 | 中 | P3 | ⬜ |
| S-6 | 曲线只有右键菜单，屏上没有记号 | 淡变圆点不表示自己是什么曲线 | 小 | P3 | ⬜ |
| S-7 | ~~包络的镜像副本画在错误的轴上（波形上方多出一条横穿采样的对称线）~~ | **已修（`d38d032` 之后）**：`juce::AffineTransform::verticalFlip` 的参数是**高度不是轴**（矩阵 `{1,0,0, 0,-1,h}` ⇒ 绕 `h/2` 反射），代码却把 `w.getCentreY()`（一条线）当高度传 ⇒ 镜像轴落在 `waveArea` 高度的 1/4 处（实测 = 波形区顶下 21 逻辑 px），而不是中线。这条笔画**从来就不是信息**（天花板 + 带形填充已经说明被削掉多少），所以按 erra 的决定**删掉副本**，而不是改成 `2*w.getCentreY()` 保留对称。技能 `errasynth-ui-capture` 6.130 | 小 | — | ✅ |

已确认的非问题（别再当 bug 修）：

- **波形画成椭圆不是画错**：测试素材 `Samples/zztst_sine_440.wav` 本身带窗（峰值包络就是椭圆）。`peaks_` 是逐列 max-abs（`Visualisers.h:3486-3495`），原文件 md5 前后不变 ⇒ 与编辑器无关。
- **拖十字标落到插件窗口上会把导出文件当采样载入**：编辑器本来就是 `FileDragAndDropTarget`（`ErraSynthEditor::filesDropped`），"丢进来的文件就是采样"是既有语义。探针记的「拖动不自我导入」是**往标题栏放**的结果。
- **OSC 列车 58px 的 SMP 页签没有抓手**：被 `plot ≥ 240×150`（`kEditMinWidth`/`kEditMinHeight`）挡掉的；那里是读数位不是编辑位，有意为之。

---

## REC 页（自研独有，第一期，2026-10-08）

新增**最后一个页签** `REC`（`Source/ui/RecordingPage.h`，header-only，由 `ErraSynthEditor.cpp` include ⇒ **CMake 不用改**）。它做的事情只有一句：**把合成器正在出的声音录下来，交给 SAMPLE 页那同一个编辑器，然后要么拖出去、要么一键变成振荡器的采样。**

**一期口径（= erra 选的 A + C + E）**：只录**引擎自身输出**（OUT）；档位 **3 / 5 / 10 s**（10 s 是上限）；随时可 STOP；录完可编辑；两个出口 = **拖十字标出去**（走 `SampleView` 既有的那条 OLE 拖放）+ **TO SAMPLE**（bake 后写 `Generated/`，再走 `loadSampleFile` 那唯一一道门进引擎）。**不碰音频总线** ⇒ VST3 / VST 行为**零变化**，也就不存在 `processBlockBypassed` 那条啸叫路径。麦克风输入（IN）与跨 tab 拖拽明确留**二期**；IN 按钮**照画**、按下把原因写在行下方 —— `setEnabled(false)` 会同时吞掉点击和可测性，「按钮在那儿」和「按钮说自己为什么不干活」不是同一个断言。

**录制引擎（`Source/TakeRecorder.h`，新文件）的硬纪律**：音频线程**不 allocate / 不 lock / 不做文件 IO** —— 预分配 `10 s × 采样率 × 声道` 的 float 区 + 原子写指针 + `std::atomic_flag` 门（音频线程 `try_lock` 失败**即丢块，绝不等待**），到点自己停；只有消息线程的 `settle()` 会自旋等音频线程离开缓冲区。`processBlock` 末尾只是一个**只读 tap**（通道索引不变，`prepareToPlay` 末尾 `recorder_.prepare(...)`）。⚠ `JUCE_DECLARE_NON_COPYABLE` 会声明构造函数因而**抑制隐式默认构造** ⇒ 必须显式写 `TakeRecorder() = default;`。

**编辑器是复用不是重写**：给 `SampleView` 加 take 模式（`setTake/clearTake/hasTake/edit()/takeAudio()/takeRate()/takeName()`），**四处门控**：`syncFromEngine()` 直接 return / `ensurePcm()` 直接 return / `resized()` 的 `showBar` 加 `! takeMode_` / `canExport()` 改判 `takeMode_ ? pcm_.ok() : File(...).existsAsFile()`。`peaksOf(src,len,out)` 抽成 static 供 `syncFromEngine` 与新的 `buildPeaks(buffer)`（take 用，两声道取 max）共用；`editChanged()` 回写引擎（take 模式除外）。**两个实现「淡变是什么意思」就是图和文件开始不一致的方式**，所以 bake / 命名 / 拖出全是同一份代码。

**版面**：页 311 高 ⇒ `kPagePadY 6 + kBarH 40 + kGap 6 + kInfoH 22 + kGap 6 = 74`，编辑器得 **225** > `SampleView` 的 `kEditMinHeight 150` ⇒ **八个抓手真的开启**（不是只画）。行内从左到右：REC/STOP（86）· OUT/IN（50+50）· 3s/5s/10s（44×3）· 进度灯 · 读数 · TO SAMPLE（100）。限档存 `UiSettings::recLimitSeconds()`，与 `uiScale` 同类：它说编辑器**怎么表现**，导入别人的 patch 不该改它。

**判据** `_ws/_rec_probe.py`（**18 项**，端到端、纯靠 App 自报）：行与**大**编辑器都发布（`recctl` 只可能来自本页，而 `fxedit rect` 会被 OSC 列车 58px 那列污染 ⇒ 要求宽度 ≥ 400）；限档按钮真的改到 limit；IN 拒绝并**说出来**（`recsrc in refused`）；REC 启动（`recstart src=out limit= rate= ch=`）；**限档自己停：`samples == limit × rate` 精确相等，不是「大约」**；`peak −20.91 dBFS > −60`（录到的是音频不是静音）；STOP 早停（`auto=0` 且更短）；拖 trim-out 后 **文件帧数 72917 == `round(0.8347 × 87360)` 精确相等**（把屏和盘钉在一起的那个数）；TO SAMPLE 写出并载入（`recload ok=1 file=…Take 2_edit.wav`）、文件 24 bit / 48000 Hz / 峰值 `file=0.0953` vs `take=0.0954`。

**★ 这一轮的两条实测教训**（写在这里因为它们是**判据本身**的问题，不是产品的问题）：

1. **「这个视图归谁 tick」和「它会不会发自己的矩形」是两个独立的问题。** take 模式下 `SampleView::syncFromEngine()` 在 `publishEditRects()` **之前**就 return，而 REC 页从不 tick 它的编辑器 ⇒ **take 编辑器的抓手一个写者都没有**（SAMPLE 页有，REC 页没有；现象是 `recctl` 全发了、`fxedit` **一条都没有**）。修法 = 把 `publishEditRects()` 提到 take 早退**之前**（它自带 250ms 节流 + `isShowing()` 门，代价可忽略），并让 `RecordingPage::syncFromEngine()` 顺手 tick 自己的 `view_`。**`resized()` 里那次 `interactive_` 由 false→true 的转移只发一次**，而那一刻窗口往往还没上屏（`! isShowing()` 直接吃掉）⇒ **定时路径才是唯一可靠的写者**。
2. **逻辑屏幕坐标 × scale = 物理像素，不加 client origin。** `moddrag::trace` 发的是 `getScreenBounds()` 已除以 DPI 的值。实测 App 自报 `rec screen (549,189)`、`client origin (805,142)`、`scale 1.5028` —— 不乘 scale 就落不到按钮上（六个判据齐报「点了没反应」，看着像六个死按钮）；乘了 scale 又**加** origin 则会右移 200px 下移 130px（`_dock_tier.py:50-61` 早就记过这条）。`SetCursorPos`/`mouse_event` 吃物理像素，所以 `centre()` 的乘法和 `_drag()` 位移的乘法**都不是装饰**。
3. **探针自己的解析也要能装下带空格的值。** take 名是 `Take 2`，`recload ok=1 file=C:\…\Take 2_edit.wav` 按空格切会得到一条被腰斩的路径，然后报 `the file it named exists FAIL` —— **那是在报解析器，不是在报产品**。改成「值取到**下一个 key** 而不是下一个空格」（`FIELD_RE = (\w+)=`），单测 `_ws/_rec_fields_unit.py` 5/5。

---

## UI 缩放（档位制，自研独有，2026-10-08）

vital / Serum 都能整体按百分比缩放，自研这边原来**完全没有缩放这个概念**（全树 `Source/` 搜 `scaleFactor|zoom|uiScale` 是 0 命中），窗口被 `setSize(kWidth, kHeight)` + `setResizeLimits(kW,kH,kW,kH)`（min == max）钉死在 1060 × 701。

**做法**：加一个 `juce::Component body_` 当唯一子容器，**所有可视子组件（bar / dock / tabs / keyboard / 四个 overlay）都挂在它上面**；`body_` 恒为 1060 × 701（逻辑），缩放只是 `body_.setTransform(AffineTransform::scale(s))`，窗口本身 `setSize(round(1060·s), round(701·s))` + limits 跟着改。**389 处 `getWidth()/getHeight()`、69 处 `osui::metrics::k*` 一行都不用动** —— 它们读的是组件自己的局部坐标，`setTransform` 不改这些。

档位 **5 个离散值：75 / 100 / 125 / 150 / 200 %**（`osui::kUiScales`，`UiSettings.h`，**升序 = 菜单顺序**）。离散不是偷懒：11px 的字在 137% 落在半像素上会发虚。

> **2026-10-17 换表**（erra 拍板）：原表 `100 / 125 / 150 / 175 / 200` —— **只有放大，没有缩小**。
> 改法是拿掉在笔记本上恒为死档的 **175%**、补上 **75%**（档数不变，每档都有用）。
> 理由不是"更全"，是**装不下**：`kWidth / kHeight = 1060 × 701` 是**逻辑**尺寸，而这个倍数乘在
> **系统缩放之后** —— 1920×1080 @150%（Windows 给不少笔记本的默认）逻辑可用高约 **693**，
> 100% 开出来比屏幕高 **8px**，而菜单里最小就是 100% ⇒ 用户无解（只能去改整个系统的缩放）。
> 75% 需 526 逻辑，装得下。1366×768 @125% 同样。
> ★ **顺带查出来的事实：上游本来就有这两条保护，是 fork 再造成离散档位时丢的** ——
> `SynthGuiInterface::setGuiSize()`
> （`D:/vital/src/common/synth_gui_interface.cpp:194-215`）= 连续比例 × **自动夹到窗口所在那块屏的可用区**
> （`std::min (…, display_area / kDefaultWindowWidth)`，取 `findDisplayForPoint` 那块屏而非主屏）× 持久化
> （`LoadSave::saveWindowSize`），下限 **`kMinWindowSize = 0.25f`**（`load_save.cpp:1693`）。
> **"按屏把放不下的档置灰"仍未做** —— 记为 Z-4。
> ⚠️ 同一个改动里还改了 `snapUiScale()` 的无效值回退：原来是 `return kUiScales[0]`，
> 表一变（首项不再是 1.0）**"没有值 / NaN / 旧表"就会落到 75%，默认值被悄悄改掉**。
> 现在回退到显式常量 `kDefaultUiScale = 1.0f`，并加了 `static_assert`：
> 表里必须同时有比默认小和比默认大的档，否则 SIZE 菜单救不回一个装不下的窗口。
> 业界参照：Serum 2 官方手册（拖右下角自由缩放 + logo 档位菜单 + "Set x% as Default"，覆盖 50–200%）；
> SynthEdit 官方实现指南建议 **50–200%**，并把"太大 → 窗口超出屏幕且回不去菜单"点名为要避免的事。

入口 = 顶栏 **`SIZE` 按钮**（MASCOT 左边，宽 76 逻辑，是顶栏第二宽的按钮），按钮文字自带当前档（`SIZE 150%`），点开是五档 PopupMenu，当前档打勾。持久化 = `%APPDATA%/ErraSynth/settings.json` 的 **`uiScale`**（**不是预设** —— 预设说的是合成器听起来怎样，这个说的是窗口多大）。`setUiScale()` 会先 `snapUiScale()` 到最近的档，所以手改坏的文件也不会让窗口停在一个菜单点不到的尺寸。

**mascot 没做**（erra 2026-10-08 决定：后续可能把 mascot 独立出去，先做非 mascot 的部分）。所以编辑器缩放后 mascot 窗口**仍是 120 × 120**。

判据（两个探针，都在 `_ws/`，`_scale_probe.py` **12 项全 PASS**、`_scale_button_probe.py` **6 项全 PASS**）：

- 窗口逻辑宽 **1060 / 1590 / 2120**（100/150/200%）逐档精确；
- 显示系数跨档恒定（spread 0.09%）；
- **★ 按钮的逻辑位置跨档一致**：`[48,127,199,690,766,814,836,893]` 与 `[47,127,199,690,767,814,837,893]` / `[47,127,199,691,767,815,837,893]`，最大偏移 **0.5 逻辑 px** —— 这一条才是"整体缩放"而不是"重新排版"的证据（重排会让这些数变）；
- 画面缩回 100% 后与 100% 逐像素平均差 **3.4（150%）/ 4.3（200%）**（残差是文字：JUCE 按 scale 各自光栅化，不是放大位图）；
- 端到端：点 SIZE → 菜单弹出 → 键盘选 150% → 窗口变 1589 逻辑宽 → `settings.json` 写 1.5 → **重启后 1590**。

**两条量测陷阱（都是这轮踩出来的，探针注释里都写了）**：

1. **standalone 自画的标题条在客户区里、而且不缩放**（26 逻辑 = 39 物理恒定）。直接拿整张抓图缩放对比会得到 **12** 的假差异（看着像失败），裁掉它才是 **3.4** —— 判定"图是不是同一个编辑器"必须先 `editor_top()` 找 editor 起始行。
2. **空白图片缩放回去还是空白图片** —— 第一版探针就是这么假通过的：`body_` 漏了 `addAndMakeVisible(body_)`，整棵树没父组件、屏上只有 editor 自己画的背景，而"150% 与 100% 相似"照样 PASS。所以**任何相似度判据前面必须先问"图上有东西吗"**（这里查三种结构色 `kWidgetBg/kPageBg/kHeadingBg` 的像素数）。

**已知通病（不是 bug，所有插件都这样）**：`PopupMenu`、ComboBox 弹出、文件选择器、Tooltip 都是**桌面窗口，永远 100% 大小**，只有位置跟着按钮走。JUCE 8.0.6 的 `DragAndDropContainer::transformOffsetCoordinates()` 显式处理父组件变换，所以调制拖拽不受影响（这是本方案最大的技术风险，已排除）。

| ID | 缺口 | 说明 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| Z-1 | 官方 vital 那半边**也不能缩放** | fork 补丁把 vital 自己的比例逻辑整段换成 `setSizeRatio(1.0f)`（`patches/vital-errasynth.patch`，`full_interface.cpp:499`），所以现在拉大窗口只多出空白。要恢复得把 ratio 传回去 + 修补丁里 6 处硬编码设计值 | 中 | P2 | ⬜ |
| Z-2 | mascot 窗口不跟主档缩放 | erra 定"先不做"，见上 | 小 | P3 | ⬜ |
| Z-3 | 非整数百分比会让小字发虚 | 所以只给五档。若将来要连续滑块，得先解决文字光栅化 | — | — | 有意为之 |
| Z-4 | **放不下的档不置灰** | `PresetBar::showSizeMenu()`（`ErraSynthEditor.cpp:1133-1159`）无条件列全表，超屏的档照样能点。上游那条"夹到窗口所在屏可用区"没补回来。补法：建菜单时按该屏 `userArea` 算上限（项目已有同款先例 `MascotWindow::restoredBounds()`，`ErraSynthEditor.cpp:440-465`，同一个 `Desktop::getDisplays()` 设施） | 小 | P2 | ⬜ |

---

## 预设条：名字字段化 + 导入回执去重（2026-10-08）

erra 报了两条（截图 + 「是不是和右侧的重复了」），查下来是**三条**：

| # | 症状 | 证据 |
|---|---|---|
| ① | **选预设没有按钮外观** | 入口是裸 `juce::Label preset_`：无底色、无 hover（没接 `mouseEnter/Exit`）、无指针变化、无 ▼；`PresetBar::paint` 只画整条背景 + 一条底线 ⇒ 在屏上和静态说明文字同像素 |
| ② | **和右侧状态行重复** | `status_` 显示 `lastImportMessage`，而**名字被烘进消息里**：`"Serum 1  "+名字`、`"Serum 2  "+名字`、`".vital  "+名字`、`"saved  "+文件名` —— 而 `preset_` 显示的就是同一个名字 |
| ③ | **默认值也重复**（③ 是我在查 ② 时发现的） | `lastImportMessage { "Init" }`，而 `preset_` 空名也回退 `"Init"` ⇒ **刚打开什么都没导，两边就都写 "Init"** |

另外 `status_` 为塞进 172px 被 `setMinimumHorizontalScale(0.6f)` 压扁 —— 那是 ② 的代价。

**做法 A（去重）**：四条消息删掉名字拼接 ⇒ 只留"哪来的 + 丢了多少"（`Serum 2  (15 mapping note(s))`）。`lastImportMessage` 默认值改空。**名字的去处是现成的**：AI 回执里本来就单独回 `file`（`ControlServer_Preset.cpp:66/104`），引擎也把文件名当 preset name。
> ⚠ **连带修好官方 vital 那半边**：`PluginEditor.cpp:50` 的 `statusLabel_` 同样是 `"ErraSynth  "+presetName` 与回执并排。

**做法 B（字段化）**：`preset_` 的**底色与 chevron 由 `PresetBar::paint` 画**（label 仍是 label，保住文字样式）；label 的 bounds **等于整个字段**、内边距改用 `BorderSize<int>(0,8,0,16)` ⇒ **点 chevron 也算点名字**（用户要下拉就是去点 chevron 的）。hover = `mouseEnter/Exit` 转发到 `PresetBar`（`eventComponent == &preset_`）+ `presetField_` / `presetHover_` 两个成员，底色 `brighter(0.22)`。**`prev_/next_` 从顶栏最右端挪到名字两侧**（原来离名字约 300px，屏上没人知道那俩箭头是干嘛的）。
顺带把 `preset_` / `status_` 的 `setMinimumHorizontalScale` **0.6 → 0.8**（文本短了，不必再压扁）。

**判据（三个探针，都在 `_ws/`）**：

- `_preset_field_probe.py` **7/7 PASS** —— 顶栏填充带 **8 → 9 个**（字段是第 9 个，因为 paint 给了它底色）；组宽 **19.3 / 219.6 / 19.3**（期望 22/220/22，差的是圆角）；chevron 宽 **11 物理 px、7 行高、上宽下窄 11→1**；字段底色 hover **62 → 96**；**点 chevron 顶层窗口 1 → 6**（菜单弹出）；启动时 receipt 区 **0 亮像素**。
- `_preset_receipt_probe.py` **3/3 PASS** —— 走真实控制端口 `save`：回执 `message='saved'`（改前 `'saved  <文件名>'`）；屏上 receipt **0 → 118 亮像素**、读出来 **25 逻辑 px 宽**（就是 "saved" 这个词，不是一条路径）。
- 回归：`_scale_probe.py` **12/12**（按钮逻辑位置 `[48,127,199,254,379,504,738,814,893]`，与 `resized()` 的算术逐个对上）+ `_scale_button_probe.py` **6/6** + `scripts/_acceptance.py` **PASS (3/3)**。

**两条量测陷阱（这轮踩出来的）**：

1. **`button_bands()` 认不出 hover 态的按钮**：hover 底色比 `kHeadingBg` 亮一档 ⇒ 不匹配。上一次探针误点 IMPORT 后鼠标留在那儿，下一次抓图就少了 IMPORT 这个带（9 → 8），把整个宽度排名挪了一位、SIZE 被读成 REPORT。⇒ **抓图前先把鼠标停到 (2,2)**。
2. **`showBrowser()` 不是立刻弹菜单**：它先做一次全库扫描（源码注释自己写 "~7900 presets, ~750ms"），冷缓存更久。等固定 0.6s 会把一次成功的点击报成"点了没反应"。⇒ **轮询到 25s**，且空库分支（写 receipt 不弹菜单）也算点击生效。
3. 附带的：探针按**宽度**找 SIZE 会失效（IMPORT 被圆角吃掉后是 77.2 逻辑，比 SIZE 实测的 71.2 更接近 76）⇒ `_scale_button_probe.py` 改成**先把字段（>150 逻辑）剔出排名**。

| ID | 缺口 | 说明 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|---|
| Y-1 | 回执行信息太薄 | 现在只剩"哪来的 + 丢了多少"，"上次导入的是哪个文件"这条线索要靠 preset 名反推（`.fxp` 内部另有名字时两者可能不同） | 小 | P3 | 有意为之 |
| Y-2 | 回执**永不消失** | 导一次挂一辈子，直到下次导入 | 小 | P3 | ⬜ |
| Y-3 | 方案 C 没做 | 把 receipt 缩成小徽章（`SERUM2 · 15⚠`）或并入已有 `! 15` 的 REPORT 按钮，能再腾出 ~170px | 小-中 | P3 | ⬜ |

---

## 皮肤：自建私有格式 `.erratheme`（2026-10-08，**设计已定，实现未开始**）

**决策（erra）**：走**自建私有格式**，不对齐 vital 的 `.vitalskin` 键名。理由是我们自己的功能拓展
比 vital 多（AI / SAMPLE / REC / MODULES / MATRIX + dock + train + pedal 条带），且希望出现
**风格化**的皮肤 —— 风格化得能命名我们自己的东西。完整规格见 **`docs/SKIN_FORMAT.md`**。

**这一轮只做两件（都是它的前置）**：

1. **修 fork 里 `"Vial"` 的全局替换残留（7 处）**。上游 vital 的 `"Vital"` 被换成无意义的
   `"Vial"`，落在 `load_save.cpp`（3 处 `applicationName` + `getDataDirectory()` 的
   `Documents/Vial` / `Music/Vial` / xdg `vial`）与 `download_section.cpp`（2 处）。
   后果是"用户按文档把皮肤放进内容目录"根本读不到。改成品牌名 **`ErraSynth` / `errasynth`** 之后，
   `getDataDirectory()` 指向 `Documents/ErraSynth` —— **与 `erraSynthContentDir()` 成了同一个目录**。
   **零迁移风险**：`Documents/Vial` 在磁盘上从不存在，`%APPDATA%\errasynth\` 里也没有任何 `Vial.*`。
   验收：三个二进制的 `Vial` 计数 **1 → 0**。
   ⚠ 引擎改动只活在 `patches/vital-errasynth.patch`（`/d/vital` 不是 git 仓库）；补丁 **46 → 47 文件**。

2. **主题外的颜色散点收编**。原本 **21 行 / 23 处** hex 字面量散在 7 个文件里
   （`AiPage.h` 7 · `ErraSynthEditor.cpp` 6 · `PluginEditor.cpp` 4 · `UserModulesPage.h` 2 ·
   `WavetableEditorPage.h` 1 · `Visualisers.h` 2 · `ImportReportPanel.h` 1 · `ModDrag.h` 1）。
   现在**主题文件之外一个字面量都没有**；新增 13 个键（`kFieldBg` / `kFieldBgDeep` / `kPlotBg` /
   `kMinor` / `kWarning` / `kRemove` / `kKeyWhite` / `kKeyBlack` / `kKeyLabel` / `kAccentEngine`），
   能复用的直接复用（`0xff2c3033→kTextBg`、`0xffdfdfdf→kHeadingText`、`0xff1de9b6→kOsc`、
   `0xffff8180→kFilter2`）。
   验收：`python _ws/_hex_collect_check.py` **PASS** —— 15 条"被删字面量 vs 取代它的常量的值"
   逐条相等，且再无残留。**为什么用脚本而不是特征串**：这次改动没加任何新字符串字面量，
   纯颜色改动只能靠"值相等"来证，`git diff` 只看得出形状。

**键名总表**（机器抽出，改完重跑 `python _ws/_theme_keys.py`）：

| 项 | 数 |
|---|---|
| 真源文件 | 2（`ErraSynthLookAndFeel.h` / `ui/ErraSynthTheme.h`） |
| C++ 颜色常量名 | 72（38 单独 + 17 个 `Accent`×2） |
| 引用点 | 658 |
| **皮肤条目 / 颜色槽** | **41 / 58**（palette 12 + editor 12 + accents 17 条色对） |

> 72 个 C++ 名字 ≠ 72 个键：多出的 14 个是 `oslaf::kOsc … kMaster2`，它们就是 7 个 accent 的
> **别名槽**，在皮肤文件里合成了 7 条色对。

**机制（`ThemeColour` 句柄，已**真编译**验证，不是推理）**：`probe.cpp`（33 处混合三元 + 各种
调用形态，全部按 `file:line` 抄自真实代码）**编译通过**；`probe_neg_literal.cpp` 得 **C2440**；
`probe_amb_min.cpp`（真歧义）得 **C2668**。⇒ 658 处引用点不用改，**9 行必须改**
（`ErraSynthTheme.h` 里用匿名字面量初始化的 9 个 `Accent`）。⚠ 上一轮的两条说法是**错的**，别照做：
"加 `operator uint32` 会二选一歧义"（`Graphics::setColour` 只有一个重载）、"加 from-Colour 构造会
让三元歧义"（MSVC 不诊断，负控实测通过）。

| ID | 项 | 规模 | 优先级 | 状态 |
|---|---|---|---|---|
| S-8 | `ui/Theme.h`：`ThemeColour` 句柄 + `Theme` 表（默认值 = 今天的常量）+ 改 9 处匿名 `Accent` | 中 | P2 | ✅ **已落**（2026-10-09，见 §皮肤-实现） |
| S-9 | `.erratheme` 文件 IO + `UiSettings.themeName` + 顶栏 `SKIN` 按钮 | 中 | P2 | ✅ **已落**（2026-10-09） |
| S-10 | `resources/skins/default.erratheme`（从 C++ 表生成，示例 + 文档） | 小 | P3 | ⬜ |
| S-11 | 皮肤面板（SkinDesigner 式） | 中 | P3 | ✅ **已落**（2026-10-09/10：58 槽网格 + 内嵌 `ColourSelector` + 形状控件 + `SAVE`/`SAVE AS`/`REVERT`，**含即时生效**，见 §皮肤-第三轮） |
| S-12 | 可选：读 `.vitalskin` 当基础色板（社区皮肤基础色直接可用） | 中 | P3 | ⬜ |
| S-13 | `metrics`（尺寸/圆角/字体）可调 | 大 | P3 | ⬜ 独立立项 |
| S-14 | **新拟态（neu）光照模型**：`ui/NeuStyle.h` 原语 + 全部绘制点的 neu 分支 + `styles.depth` 字段 | 大 | P2 | ✅ **已落**（2026-10-09） |
| S-15 | 皮肤 `style` 段文档（`docs/SKIN_FORMAT.md` §3.3） | 小 | P3 | ✅ **已落**（2026-10-09） |
| S-16 | **neu 第二轮**：`insetBehind` / `areaAlpha` 两个原语 + `fillTextEditorBackground`/`drawTextEditorOutline` 两个 L&F override + AI / REC / MODULES / OSC 四页补分支 | 中 | P2 | ✅ **已落**（2026-10-09，`de6ff65`，见 §皮肤-第二轮） |
| S-17 | neu：`ui/WavetableEditorPage.h`（波表编辑页，8 区域全是描边盒）、`ui/ImportReportPanel.h`、`ui/RemapCurvePanel.h`、`ui/SampleEdit.h`、`ui/ModDrag.h` 尚未铺 neu 分支 | 中 | P3 | ⬜ |
| S-18 | **即时生效收口**：accent 由「已解析 `juce::Colour` 成员/形参」全改成 `ostheme::ThemeColour` **槽句柄**（17 个 accent 名 / 9 个文件 / 41 处），让设计器改一格能真的动全窗；并把「读数框字号取决于控件**什么时候**被造」这件事一次性除掉（构造末尾一次 `sendLookAndFeelChange`） | 中 | P2 | ✅ **已落**（2026-10-10，见 §皮肤-第三轮） |

### §皮肤-实现（2026-10-09 补写：设计已实现，含与设计的两处偏离）

**一句话**：flat 是原路径，neu 是每条绘制函数里的一个前置分支；皮肤文件多一个 `style` 段
（形状半边）。**默认（`themeName = "Default"`）逐像素等于改动前** —— 见下「验收」。

**落地文件**：新增 `Source/ui/Theme.h`（色槽表 + 句柄 + `.erratheme` 读入）、`Source/ui/NeuStyle.h`
（`raised`/`inset`/`raisedDisc`/`insetDisc`/`raisedBehind` + `corner`、`resolveCorner`、`depth`）、
`Source/ui/NeuKeyboard.h`（键盘）；改 `ErraSynthLookAndFeel.h`、`ui/ErraSynthTheme.h`、
`ui/ParamPanel.h`、`ui/SubTabs.h`、`ui/ControlCells.h`、`ui/ControlWidgets.h`、`ui/FxPedals.h`、
`ui/ModDock.h`、`ui/Visualisers.h`（`EngineView::paint` —— **一处覆盖全部曲线/可视化**）、
`ui/ErraSynthEditor.{h,cpp}`（`SKIN` 按钮 + `ErraSynthSkinBootstrap` + dock 背景/卡片）、`ui/UiSettings.h`。

**与设计的两处偏离（都是实测逼出来的，别按原设计改回去）**：

1. **`corner()` 从「返回皮肤 radius」改成「`min(radius, 短边 × 0.30)`」**。JUCE 把圆角钳到短边
   的一半，所以定值 11 把所有短于 22px 的控件变成胶囊——实测受害的是**黑键**（16×30）、dock
   家族页签（39×18）、dock 的 chip，整排像糖果。参考图守的是**比例**。
2. **新增 `style.depth`（强度倍率），与 `style.shadow`（层数=铺多远）正交**。实测锚点：卡片边缘
   在 depth 1.0 时 240→215（Δ25）；参考图同位置量级是 Δ 数十。**写成皮肤字段而不是常量**，
   因为调它靠眼睛 —— 数据化后「改 JSON → 重开」即可迭代，不必重编三个目标。

**验收（本轮真跑，判据与命令）**：

- **flat 逐像素**：`_ws/_flat_diff.py base_flat.png <新装版截图>`。基线 `base_flat.png` = 改动前
  的装机版（`D:/errasynth/ErraSynth.exe`），新图 = 新构建，同一 1593×1093 / scale 1.5028。
  ⚠ **`SKIN` 按钮是新增控件，它自己那 90×36 物理像素必然不同**，所以判据是
  `--exclude <SKIN 按钮矩形>` 之后 **差异像素 = 0**（实测：3199 全在框内，框外 0，
  `diff bbox outside the box = None`）。
  ⚠ 中途踩过：SKIN 按钮一版宽 **96** 会把预设名从 220 挤到 208 ⇒ `▾` 与 `>` **左移 12 逻辑像素**
  （实测 18 物理像素），**那是改了既有布局，不是"只多了一个按钮"**。降到 **60** 后零位移。
- **neu 目视 + 量化**：`SHOT_TABS=OSC,MATRIX,FX,MODULES,SAMPLE,REC` 一跑六张（脚本
  `_ws/_skin_shot.py`，每页一个进程，因为页面用 `ERRA_SYNTH_TAB` 请求而**不能用 posted
  WM_LBUTTONDOWN 点页签**）。阴影深度用**剖面**量（单像素受 JPEG 振铃骗，要按列/行平均）。
- **每次绘制改动都复验 flat** —— 这是「原来的是要保留的」唯一客观证据。

**⚠ 新踩到的坑（新增 `resources/` 下的文件时必读）**：`CMakeLists.txt:265` 的
`file(GLOB ERRA_SYNTH_RESOURCES …)` **没有 `CONFIGURE_DEPENDS`** ⇒ 往 `resources/skins/`
放一个新文件（S-10 的 `NeuLight.erratheme`）**不会**进 `BinaryData`，`ninja` 也不会重生成
`BinaryData.h`，症状是 **`error C2039: "NeuLight_erratheme": 不是 "BinaryData" 的成员`**。
必须**先重跑 configure**。而 `cmake` **不在 PATH 上** —— 本机这份来自 pip 安装：
`C:\Users\weixi\.workbuddy\binaries\python\envs\default\Lib\site-packages\cmake\data\bin\cmake.exe`
（`CMakeCache.txt` 第 3 行的注释里有它的来源）。`ninja` 本身在 PATH 上，所以
`build-line.ps1` 平时看不出这个区别。


**"即时生效"已做**（2026-10-10 口径，取代 2026-10-08 的"先不做"）：P4 带上了即时生效，落地形状见
`docs/SKIN_FORMAT.md` §6.1（`skinColour` 记槽 + `refreshSkinTree` 走树 + **一次性 LAF 通过**）。
判据是**完备性**而不是"看起来变了"：`ERRA_SYNTH_SKIN=C5Red` 与
`ERRA_SYNTH_SKIN=C5AllGreen + ERRA_SYNTH_SKIN_EDIT=<17 对全红>` 逐像素相等（**PASS 0 px**，
噪声底 0）。它同时还证明了一件事：**accent 只是"记住值"是不够的**，必须记住"它来自哪个槽"
（S-18 之后的收口）。

### §皮肤-第三轮（2026-10-10：即时生效收口 —— accent 全走槽句柄 + 一次性 LAF 通过）

**一句话**：上一轮把 accent 从"已解析值"改成句柄只做了一半 —— **跟随槽的一半还是把值冻在构造期**
（`juce::Colour accent_`），所以设计器改一格，那一格在画面上**不动**。这一轮把剩下的改造完，
并顺手除掉一个"字号取决于控件什么时候被造"的旧不一致。

**规模（可复跑的量法，别改口径）**：`juce::Colour accent` 现存 **0** 处 →
`ostheme::ThemeColour accent` 形参 **46** 处；**9 个文件、41 处成员/形参**。
⚠ 别用 `git diff` 里 `setColour`/`skinColour` 的行数当量（行尾括号会把计数读错）。改动文件：
`ui/ControlWidgets.h`（`ControlKnob`/`ControlChoice`/`ControlSwitch`/`AmountBar`/`MenuCell`）、
`ui/ControlCells.h`（8 处）、`ui/FxPedals.h`（`FxLed`/`FxMixBar`/弹出面板）、`ui/ModDrag.h`
（`accentHandleForSource` 出句柄，`colourForSource` 给需要即时值的调用者）、`ui/ModDock.h`、
`ui/ModuleTrain.h`、`ui/Visualisers.h`、`ui/SubTabs.h`、`ui/UserModulesPage.h`、
`ui/AiPage.h`、`ui/RecordingPage.h`、`ui/ImportReportPanel.h`、`ui/RemapCurvePanel.h`、`ui/Theme.h`、
`ui/ErraSynthEditor.{h,cpp}`。

**三条不变量（这一轮真正学到的东西）**：

1. **句柄不是"更省事的颜色"，是"谁拥有它"**。持 `Accent`（句柄）⇒ 自动跟随；持 `juce::Colour`
   ⇒ 冻在构造期。**只有把后者全清成 0，"即时生效"才不是一句口号。**
2. **`skinColour` 写颜色会顺带重建读数框**（JUCE `Slider::colourChanged → lookAndFeelChanged →
   valueBox.reset(createSliderTextBox)`，`juce_Slider.cpp:1498/566`）⇒ **在 Slider 上写颜色有
   颜色以外的副作用**，而 `Slider` 没有 `parentHierarchyChanged()` ⇒ 读数框只在构造那一刻定字体。
   于是"`dock_` 是成员、在 `setLookAndFeel(&laf_)` 之前造"这件事本身就变成了 **dock 的读数是
   14 物理行高、页面是 9** 的观感差（出厂观感、无 flag 实测）。
3. **一次 live 改 accent 因此会改字体**（4896 px，不带任何 accent）⇒ 判据必须**同时**检查
   「差异像素里有多少带新 accent」；带 0 个就说明问题不在颜色，去别处找。修法 = 构造末尾对
   `body_` 做**一次** `sendLookAndFeelChange()`（每个进程都走、只走一次 ⇒ 不可能造成两臂差异）。

**验收**（全在 `docs/SKIN_FORMAT.md` §6.1，含命令与坑）：三目标 `exit=0`、feature-string **13/13**、
完备性 **PASS 0 px**（噪声底 0，17 对全改与单对两版都过）、出厂观感逐像素差异 **= 那 4896 px 本身**
（全部落在 dock 读数行）。

### §皮肤-第二轮（2026-10-09，`de6ff65`：把"看着像"的地方按数据改对）

第一轮把 neu 铺开之后跑了一轮截图复盘，挑出**三处"看着不对但说不清哪不对"**，都量了数据
才动手。三条都不是调参，是**概念错了**：

1. **曲线板是"更暗的盒子"，不是凹槽。** `drawWave2d` 那层 `accent 0.10` 的 `fillRect` 覆盖
   绘图矩形的**每一个像素，包括凹槽自己的边** ⇒ 槽的阴影被它自己里面的东西擦掉了。实测：
   板 `(206,217,237)` vs 卡片 `(216,226,244)` —— **板比卡片暗**，那是 flat 的读法。
   修：neu 下不画 wash；并且把 `EngineView::paint` 的槽从 `inset` 换成新的 **`insetBehind`**
   （只画边、不填色）。
   **为什么非要新原语**：`inset` 要填色 ⇒ 每个调用点必须说出它切进去的那个面是谁。而
   `EngineView` 是全编辑器所有绘图板的唯一出口，**同一行代码既在抬起卡片里**（dock 的
   包络/LFO/随机磁贴）**又在页面底上**（采样/录音编辑器、各 Fx 响应）—— 给它 `kTextBg`
   对卡片错，给它 `kWidgetBg` 对磁贴错（页面底色不等于卡片色）。**不填 = 两个上下文都对**，
   而且这正是参考图的读法：参考图的振荡器板 `(227,232,238)` vs 卡片 `(223,228,234)`，
   **就是同一个面**。
2. **面积填充的 alpha 是按"深色底板"调的。** 十几处绘图面积填充用的 0.14–0.30，每一个都是
   为了在 `kTextBg` 那块**故意更暗的板**上还能看见才选的。neu 的板就是卡片的颜色 ⇒ 同一个
   数落到浅面上就成了色块。修：新增 **`neu::areaAlpha(flat)`**（neu 下 `×0.60`，flat 下原值
   不动），10 处面积填充统一接上 —— 与 `layers()` 同一个道理：差异是**系统性**的，修正也该
   是系统性的，不是手挑十个数。
3. **OSC 模块卡与 Fx 踏板用彩色描边表示开/关与选中。** 本皮肤语言里**没有描边**。
   修：改成形状 —— 模块卡 开 = `raised` / 关 = `inset`（"关"本来就是被按进面里）；
   Fx 选中 = 名字 plate 加宽 + 2px 短下划线（原来那圈红环是描边）。

**另一处高杠杆的漏网**：`fillTextEditorBackground` / `drawTextEditorOutline` **此前两个都没被
override** ⇒ 全 app 的输入框（AI 页七个、预设名、采样名、波表名、所有搜索框）都是
`LookAndFeel_V4` 的 **平填 + 1px 描边**。这是**描边**，正是本皮肤唯一不用的东西，AI 页整页
都是输入框所以最难看。修：新增两个 override —— 文本框 = `inset` 槽，下拉框改 `raised`
（参考图里每个下拉都是抬起的，"按的"与"往里输的"两种读法正好把这对控件分开）。

**新增的运行时诊断钩子（也是本轮的验收字面量）**：`ErraSynthSkinBootstrap` 现在写一行
`moddrag::trace`，内容是**这个进程实际解析出的**皮肤名 + `shape` + radius/depth/shadow +
条目数。理由：能回答近似问题的有三个文件（`settings.json` 说上次要什么、`.erratheme` 说读得到
会怎样、装机版自带的那份说打包时以为什么是当前），**没有一个记录的是"跑起来的是什么"**，
而这个误读已经发生过一次。实测输出：
`skin        "NeuLight"  ok=1 shape=neu  radius=11.0 depth=3.0 shadow=7.0  58 colours applied`
⚠ 它只在 `ERRA_SYNTH_TRACE_DRAG=1` 时落盘（`%APPDATA%/ErraSynth/drag_trace_<pid>.log`），
但字面量**无论如何都编进二进制**，所以能当特征串用。

**⚠ 一个会反复踩的探针坑**：`shape=neu` 在二进制里搜到 **0 次**。因为 `" shape="` 与 `"neu"`
是两个独立字面量，**运行时拼出来的字符串不是编译期字面量** —— 拿"运行时才会出现的那串"当
特征串永远搜不到。要么搜组件字面量，要么去 trace 文件里看（本轮就是后者）。

**验收（第二轮，全部真跑）**：三目标 `errorC=0 errorLNK=0`；`_acceptance.py` PASS (3/3)
`controls=850 engineParams=872 version=0.4.0`；`_ws/_rec_strings_check.py` **5/5**；
flat 逐像素仍**零差异**（3199 全在 SKIN 按钮 90×36 框内，框外 0）。
⚠ `_rec_strings_check.py` 的 `WANT` 已改成**按条目声明期望计数**（不再是假定的"恰好 1"）：
`'lightBias'` 的 2 是确定的 —— MSVC 把 `hasProperty("lightBias")` 与同一行的
`getProperty("lightBias")` **池化成一个字面量**，再加内嵌皮肤 JSON 里的那一份。

---

## 自研独有（vital 无对立面，不算缺口）

- **MODULES 页**：wasm 用户模块台（load / collect / 每模块卡 + 旋钮 + 说明），运行在效果链之后、输出抽取之前。净增能力。
- **AI 页**：3833 行，默认落地页 + 首个 tab，工具调用卡 + 毛玻璃抽屉 + 本地库目录。工作归 Muse 线（`ws/agent-preset`）。
- **SAMPLE 页波形编辑器**：见上一节。编辑模型 + 导出通路 vital 都没有（vital 只有只读 viewer）。

---

## 下一轮别再重扫（白名单）

| 项 | 为什么不是缺口 |
|---|---|
| `sub_*` 8 个参数（看着像"整个 SUB 模块没 UI"） | legacy：vital 0.5.0 起 sub 即 OSC 3，引擎只做迁移读取（`load_save.cpp:736-737` 把 `sub_on` 迁到 `osc_3_on`），合成侧零引用 |
| `compressor_low_band_unused` / `delay_time` / 12 个 `filter_N_*_input` / `filter_fx_filter_input` | 参数表里有、本 build 不创建（共 22 条），在线报告已单列 |
| `osc_N_view_2d` ×3 | 由 `WaveView` 的 2D/3D/SP 徽章拥有，`ErraSynthEditor.cpp:1830` 运行时已 claim（离线工具看不到这段簿记，故虚报） |
| FX 116 参数接线 | `named-but-absent: 0` |
| 调制器 / 宏数量 | 与 vital 逐个相等。⚠ **但「数量相等」≠「每个都有格」** —— `lfo_N_tempo` ×8 与 `random_N_style` ×4 在 dock 上**没有控件**（P-5，参数被 tier 规则吞掉）。数格数才对，别只数参数 |
| 键盘 / 预设条 / 示波器+频谱 / 调制拖拽 / 右键调制菜单 / 效果链拖拽重排 | 全都在 |
| 引擎未接线能力 | 138 个槽里只有 2 个死槽 |
| `FullInterface` / `SynthGuiInterface` 祖先耦合（`open_gl_component.cpp:57`/`:100`，2026-10-04 已修；O-1c 又修 4 处） | 已补丁。全树 32 处引用里**无 null 保护的只有 7 处**，`WavetableEditSection` 子树里只有那 2 处（那 2 处是**崩**）。⚠ **但「有 `if (parent)` 保护」≠「没问题」：** 其余那些写的是「没有祖先就什么都不做」，也就是**哑**。O-1c 就在这一档里认出了真问题 —— `SynthSection::showPopupSelector` 的 `if (parent)` 让编辑器的菜单按钮**点了什么都不弹**，而 3 个控件全挂在这个菜单后面。**别再重扫这 32 处**；要重扫的是「哑掉的那几处还有没有别的影响面」 |

---

## 顺手要清的（P3）

| ID | 事项 | 位置 |
|---|---|---|
| C-1 | ~~零引用死代码：`LfoShapeView`、`MacroBarView`~~ | ✅ **已修 `a7c9b0d`**（2026-10-12）—— 两个类连同各自的 banner 一并删掉，`−136/+4` 行；同时改写 `LfoCurveEditor` 头部那句指向 `LfoShapeView` 的**悬空注释**。⚠ 行号 `1629`/`:2864` 已腐烂两轮，真删时在 `2897`/`:6022`；细节见文末《死代码清理》 |
| C-2 | 密集格里的下拉标签截断（`OVERSAMP` / `SPECTROG` / dock 里的 `Te ▾` = "Tempo"） | `Source/ui/ControlWidgets.h:533` 有既有注释，属可读性。⚠ `Te ▾` 那格的**邻居 `tempo` 连格都没有**（P-5）—— 别把这块当纯可读性问题 |
| C-3 | `UI_LAYOUT_MAP.md` 已过时且方向错误（待办全是 vital 线的） | 建议改名或标注废弃 |
| C-4 | `Source/ui/ErraSynthEditor.cpp:1900-1903` 注释断言 "scope needs nothing" 与事实不符（组件不会自发重绘） | 要么补 `scope_.repaint()`，要么改注释 |
| C-5 | ~~旋钮读数丢单位~~：`ControlKnob` 的字符预算来自 `getWidth()`（`charsFitting`），而构造函数里那次 `updateText()` 跑在宽度 **0** ⇒ `jlimit` 把预算压到下限 3 ⇒ `fitToCell` 走「保数字、丢单位」那条分支。表现是**同一个格式化器两个答案**：未选中、没被动过的 EQ `BAND CUTOFF` 显示 `80.00`，而每 tick 被轮询的 DIST `DRIVE` 显示 `8.00 st` | ✅ **已修**（`4da3934`，2026-10-07）—— `ControlKnob` 加 `resized()` override 重跑 `updateText()`。判据：同一格 `80.00` → **`80.00 st`**。⚠ **凡依赖 `getWidth()`/`getHeight()` 的派生量都不能只算一次在构造函数里**（技能 6.112）。⚠ C-2 那种**下拉标签**截断是另一条路（`ComboCell` 自己的字号/预算），本轮没碰 |
| C-6 | ~~**运行期不可达**（≠零引用）：`ErraSynthEditor.cpp:2702` 的 `else → PerfGlyphView` ⇒ 那个 `else` 永不执行~~ **⚠ 判反了，2026-10-13 `28204bd` 更正**：裸名 `random` 的 `index` 就是 0，那条 `else` **可达**（就是 RANDOMS 的 ALL 那格），现在已被改造成走 `RandomShapeView`；`PerfGlyphView` 只剩兜底意义、其 live 分支从未跑过。详见文末《更正：`C-6` 判错了》| `Source/ui/Visualisers.h:5998`（类）/ `Source/ui/ErraSynthEditor.cpp:2693-2704`（分派） |

## 已确认的非问题（别再当 bug 修）

- FX 卡上下留白是**设计语言**（`FxPedals.h:188-191`）；`fullCells_` **有意封存**（`:230-234` "留给下次改版"）。
- 4 处零调用函数全是**备用 API**（都有注释）：`ParamPanel::setHeaderView`、`FilterResponseView::activeFilter`/`setShowsOtherFilter`、`FxPedal::selectedEffect`。
- PORTAMENTO 的 SCALE/FORCE/LEGATO 灰圆盘是**开关**（`isSwitch()` 判定 → `ParamPanel.h:82` 交 `SwitchCell`），不是没接线的旋钮。
- SETTINGS 的 OUTPUT 示波器是零幅值直线：`oscilloscope_memory_` 只在新音符按下或触发周期到点才 copy（`/d/vital/src/common/synth_base.cpp:645/671`），**上游行为**。
- `PedalStrip` 选中"无消费者"是错的：`FxPedals.h:675-676` → `:733-735` 点亮 FILTER-FX 提示条 + 跳转按钮。

---

## ★★ 2026-10-11 FX 详情带：旋钮出框（本次改出来的）+ 增益类曲线的 dB 窗口（老问题）

erra 报：「详情带的旋钮太大、都超出边框了」「各个曲线的设置值很多也不合理」。审计全文 = `docs/FX_AUDIT_REPORT_20261011.md`。
**两条都改了**（纯显示层，不碰引擎/预设），判据全部是像素实测（探针 `_ws/_fx_fix_verify.py`，三个二进制同一条量法）。

| # | 症状 | 根因 | 修法 |
|---|---|---|---|
| ① | 详情带旋钮出框 | **本次改出来的**：`2f3023b` 让读数框的 12px 归了 dial（37→49），而带子**纵向零内缩**（`FxPedals.h:1325` 的 `reduced (2, 0)`，注释还写着 "vertically there is not"）⇒ 上排圆环压在带子边框上 | `KnobCell::setDialInset(4)`（`ControlCells.h`，只由 `FxPedals::buildCell` 申请；cell 高不够时**拒绝**执行，所以 train 的 34px 行不受影响）⇒ dial 41 |
| ② | 增益类曲线被压扁 / 0dB 不在中线 | **老问题**：`fxview` 的 dB 窗口整页共用一个 `+24/-48`（旧 `Visualisers.h:5830`），而 EQ 增益是 **±15**（`digital_svf.h:29-30`）、REV shelf 只有 **−6..0**（`synth_parameters.cpp:148-155`）⇒ 0dB 落在 1/3 高处、满量程只动画面 8% | `fxview::DbWindow`（`filterMagnitude()` / `gain(min,max)`）；`FxSectionStackView` 在 `buildBands` 里从**它自己那几段的 gain 参数**推窗口，三段共用一把尺 |

**判据（前后 / 装机 vs 本次）**：

| 量 | installed（旧） | fixed（本次） | 理论 |
|---|---|---|---|
| EQ 0dB 线在视图高度里的位置 | **0.341** | **0.499** | 0.500 |
| `eq_band_gain +15` 该段中心频率那一列上的曲线 | 0.141..0.155 | **0.021..0.048** | 0.00（顶边） |
| `eq_band_gain −15` | 0.531..0.541 | **0.952..0.976** | 1.00（底边） |
| DIST 上排 dial 直径（逻辑 px） | 48.7 | **40.7** | 41（旧版 37） |

`ACCEPTANCE: PASS (3/3) controls=850 engineParams=872 version=0.4.0`。

### 本轮踩到的三个坑（都值得复用）

- ⚠ **判据陷阱：量「曲线在哪一行」必须按该段中心频率那一列量，不能扫行取极值。** EQ 中间段是 `peakDb`
  （钟形），顶是**尖的**、底是**宽的** —— 扫行时"一行里绿色像素超过阈值"在峰顶那一行只有一两个像素，
  于是只测到那条**没动过**的 0 dB 平台，得出「改了没生效」的假结论（白跑一轮）。按列量则与形状无关。
- ⚠ **探针陷阱：`window screen` 属于编辑器的「一次性布局 dump」，比 FX 页自己的 `detail` / `pedal slot`
  发布得晚** ⇒ 只等 `detail` 就可能在 window 行落盘前读走。实测三个二进制里第三个就因此读到空列表直接崩。
  判据里必须一起等（`_fx_fix_verify.py` 已改）。
- ⚠ **裸 `python` = 托管 3.13，没有 PIL**（症状是 `cap.capture()` 里 `ModuleNotFoundError: PIL`）。
  今天又踩一次，白跑两轮 —— 探针一律用 `…/Python314/python.exe` 全路径。

### 顺手量到、**本轮未动**（等 erra 定）

- 详情带里 `ChoiceCell` 的**框贴顶、标签贴底**（与 `KnobCell` 的「dial 在下、caption 贴身」不是一套），
  EQ 的 `LOW/BAND/HIGH MODE` 三格最明显 —— 即 `ControlCells.h:848/869` 的 `removeFromTop + centredLeft`
  vs `removeFromBottom + centred`。
- 「mod（下方调制）的值和旋钮的值打架」：代码里一台控件上确实有三个量（base / live / amount，
  `ControlWidgets.h:350-367`、`ControlCells.h:314-318`），但**没能独立复现** erra 说的那一种，等指认。

---

## ★★ 2026-10-11 FX 详情带第二批：comb/phaser 图窗口 + 调制读数停在最后值

erra 报（截图 = FLANGER 详情带，梳状曲线只占上半、下面全空）：「图线没办法向下，整体图像
应该往下些」；以及「FX 挂上控制后，演奏时走 LFO，**停了不回到按钮初始位置**，OSC 界面那些
按钮看上去没这个问题，这块好像是打架的」。**两条都改了**（显示 / 读数层，不碰音频与预设）。
探针 `_ws/_fx_comb_probe.py` / `_ws/_fx_mod_home.py`，前后同一条量法。

| # | 症状 | 根因 | 修法 |
|---|---|---|---|
| ① | comb / phaser 图只占上半、下面空 | 图一直画在 **shader 的着色窗口 -30..+20 dB** 上（0 dB 落 0.40）。实测 `flanger_feedback` 0.50..0.99：**谷底稳定在 -4.7..-5.6 dB**，只有峰在动（+3.9 dB @0.50 → 超 +20 被截平） | `fxview::kPlotMinDb / kPlotMaxDb = -6 / +30`（0 dB → 0.833）；`yForShaderDb` / `drawShaderGrid` 改用它；`filterdraw::kShaderMinDb / MaxDb` 保留 shader 原值不动 |
| ② | 挂了调制的 FX 旋钮停手后不回 base | `drivenControlValue` 无 voice 时返回 `mono`。per-voice 参数（osc/filter）的调制在 **poly** 分量里、voice 归零就没了 ⇒ `mono` 正是 base；**全局 effect 参数在 mono 链上，调制量就加在 `mono` 里**，最后一个 voice 放开后这条链不再重算 ⇒ buffer 永远停在 LFO 最后一个取值 | `voices <= 0` 时 `return fallback`（用户拨的那个值），不再 `return mono` |

**判据（同一量法，改前 / 改后）**：

| 量 | 改前 | 改后 | 理论 |
|---|---|---|---|
| comb 曲线竖直占用（fb 0.50..0.99） | 0.02..0.51（49%） | **0.07..0.965（90%）** | — |
| comb 谷底高度 | 0.493..0.512 | **0.941..0.965** | -4.7 dB → 0.964 |
| comb 0 dB 线高度 | 0.40 | **0.833** | 30 / 36 |
| `distortion_drive` 松开后 driven（lfo_1, amount 0.6, base 12） | **32.77 冻结不回** | **12.0 = raw ✓** | = raw |
| `osc_1_transpose` 松开后 driven（同一 LFO, base 7） | 7.0 = raw | 7.0 = raw（**未受影响**） | = raw |

`ACCEPTANCE: PASS (3/3) controls=850 engineParams=872 version=0.4.0`。对照图 `_ws/shots_fxaudit/ab_comb_window.png`。

### 本轮判据坑（都可复用）

- ⚠ **颜色判据要先量再信**：第一版用「高饱和 or 深灰」认曲线，把视图边框与旋钮的**琥珀色圆环**
  都算了进去，五档 feedback 给出同一个 `top=0.052` —— **又是假绿**。收紧成「明显偏黄
  （`r-b>60` 且 `r>130` 且 `r-g>10`）」才有分辨力。
- ⚠ **`detail … view x y w h` 的 x/y 是相对详情带的，不是屏幕坐标**。按屏幕坐标算，会把扫描
  窗口落到左边那排旋钮上 —— 而它们**恰好也是琥珀色**，所以错得"更像对的"。
- ⚠ **`ninja: no work to do.` 可能只是 VST3 段复用 obj 只重链**。判「有没有真编」看 Unity TU 的
  obj mtime（`PluginProcessor.cpp.obj` / `ErraSynthEditor.cpp.obj`），别看那一行日志。

### 仍未动

- `ChoiceCell` 的框贴顶 / 标签贴底（与 `KnobCell` 的 dial+caption 不是一套，EQ 的
  `LOW/BAND/HIGH MODE` 最明显）；
- `FxBandResponseView`（`Visualisers.h:6900`）仍用 `filterMagnitude()` 的 +24/-48 —— 它是
  另一张图，本轮**未动**，要改需单独确认它画的是什么。

---

## ★ 2026-10-11 FX 踏板：双击开关 + 灯的命中区横向加宽

erra：「点上方效果块 → 下方显示对应模块；开关只能点那颗小圆灯，用着不爽，能不能双击开关？」
评估后按 **方案 B** 落地（双击 + 加宽命中区），纯 UI，一个文件。

| 改动 | 位置 | 说明 |
|---|---|---|
| 双击踏板 = 开关该模块 | `PedalStrip::mouseDoubleClick` → `FxPedal::togglePower()` → `FxLed::toggle()` | 卡的鼠标事件本来就走 `addMouseListener(this, false)` 进 PedalStrip（选中/换序都在那里），双击是**把手势还回去**，不是新开路径 |
| 灯的命中区 16 → **28 宽**（高不变） | `FxPedal::kLedHitW`、`FxLed::hitTest`（椭圆） | 纵向没空间：`kLedTop 3` + `kWellTop 20` = 17px 顶带就是上限（原注释写着 "this is the ceiling"）⇒ 多出的目标面积花在横向。`FxLed::paint` 改为按 `kLampSize` **居中画**，不再铺满 bounds |

**判据**：

| 量 | 结果 |
|---|---|
| 真鼠标双击踏板中心，`flanger_on` | 1.0 → **0.0（关）** → **1.0（开回）** |
| trace | `pedal dbl  at 686, 464  on FLAN` ×2 |
| 灯的命中矩形（28×16）像素差（prev f0dd3e1 官方包 vs 本次） | **0 / 1008** |
| 卡顶部带 y91..112 整宽像素差 | **0 / 4768** |
| 噪声底（同版本跑两遍） | 7 samples |

`ACCEPTANCE: PASS (3/3) controls=850 engineParams=872 version=0.4.0`。

**行为说明（不是 bug，是 JUCE 的事件序）**：双击被拆成 `down/up/down/doubleClick/up`，
第一次 `up` 已经跑了「没拖 → 选中」那一支 ⇒ **未选中的卡双击 = 选中 + 开关**；
**已选中的卡（常见情形）= 纯 bypass**。不打算"撤销选中"：那会让手势变成
「开关一个你看不见参数的模块」。

⚠ **探针坑**：`pedal slot … screen` 是**绝对屏幕坐标**，而 `window screen` 是窗口**当前**
位置 —— 两者在不同次运行里不能直接相减当"窗口内坐标"（窗口可能被重摆，实测 `sx-wx`
在两次间差了 198px）。要比对卡片像素，必须用**同一次布局**的两份 trace，或改用图像对齐。

---

## ★ 2026-10-11 LFO 曲线：斜率手柄在**上升段**上反着走（下降段正常）

erra：「如果是上升曲线，调整斜率的话，和我们要调制的方向是反着的，但是下降的曲线就没这个问题」。
默认 LFO 的初始形状就是 `initLinear` 之外的那份 Triangle（点空间 `(0,1) (0.5,0) (1,1)`，屏幕上 ∧），
前一段上升、后一段下降 —— 所以这个毛病一上手就能撞上。

**根因**：`LfoCurveEditor::mouseDrag` 的 power 分支只抄了 vital 的**倍率 9**，没抄它的**逐段符号**。
`vital::LineGenerator::render`（`common/line_generator.cpp:186-188`）里
`t = futils::powerScale(t_lin, power)`、`y = from + t * (to - from)`：
power 变大 ⇒ t 变小 ⇒ 段的**中点**在 `to > from`（屏幕上往下走）时升高、在 `to < from`（往上走）时降低。
vital 的 `LineEditor::movePower` 为此带了 `alternate_mult`（`line_editor.cpp:245-246`，
shift 分支 `:257-258` 再来一次）。少了这一半，拖拽方向就在上升段上被镜像 ——
**手柄往远离指针的方向走**，而下降段恰好是对的，看起来就像某个符号写反了。

**判据**（`_ws/_lfo_power_dir.py`，真鼠标；默认 Triangle，把每个斜率手柄往上拖 6 逻辑 px，
读 **`handle pw i screen y`（手柄自己）** 与 engine 里的 power）：

| 段 | 改前 Δy / power | 改后 Δy / power |
|---|---|---|
| pw0 **上升段** | **+7（往上拖、它往下走）** / **+0.885** | **−7** / **−0.885** |
| pw1 **下降段** | −7 / +0.885 | −7 / +0.885 |

注意改前**两段拿到同一个 power 符号**（+0.885）却画出相反的弯曲 —— 同一份数值、两种视觉含义。
`ACCEPTANCE: PASS (3/3) controls=850 engineParams=872 version=0.4.0`。
判别方向不必依赖"哪个符号才对"：**手柄跟指针**是拖拽这件手势的定义，用它当判据，两种方向都得满足。

### 顺手记：本仓库里同一个文件被多条线同时在改时的提交办法
`Source/ui/Visualisers.h` 这次同时有别线（SampleView 的文件拖放）在途改动。
按「提交只 add 自己那几个」的规矩，整文件 `git add` 会把别人的在途工作一起提交掉 ⇒
用 `_ws/_stage_hunk.py <file> <needle>`（`git diff -U3` 拆 hunk → 挑含 needle 的那一个 →
`git apply --cached --recount`），只把自己的 hunk 送进 index。代价：发布包会带 `_dirty`
（`Source/` 里仍有别人的未提交改动）—— 合法，申报即可。

---

## ★ 2026-10-11 FILTER 头部：一条横条分两半（灯 + 居中标题）

erra（截图）：「filter1 filter2 是不是格格不入，能不能和左侧的 osc 对齐一下，也是同样的样式，
只不过是分成两个在一个横条里」。看过示意图后定为**一个横条分两半**。

**改前的三处不一致**（源码 + 截图像素实测，截图是 1.5 倍缩放）：

| | OSC 列头部 | FILTER 列头部（改前） |
|---|---|---|
| 控件 | `ControlSwitch` + `train::Chip` | `train::PairTabs` |
| 圆点 | **在左**，直径 `jmin(15, h-6) = 15`，`x+2` | **在右**，直径 **7**（`paintPill`） |
| 标题 | 10pt，居中，无底 | 10pt，**左对齐**，活动项带**药丸** |

根子更硬：`ModuleColumn::onSwitch()` 在 `paired_` 时返回 nullptr ⇒ FILTER 列**根本没有左侧那个大圆点**，
开关被塞进药丸右端的小点里。左边是「一个大圆点 + 一个名字」，右边是「两个小药丸」—— 两种语言。

**改法**（两个文件，纯绘制 + 布局）：

- `ControlSwitch::paintLamp`（`ControlWidgets.h`，**static**）：把 dot 分支的那盏灯抽出来，供两处共用 ——
  `paintButton` 改为调用它。第二份抄写必然漂移，这是本仓库反复吃过亏的地方。
- `PairTabs::setLampDots(true)`（`ModuleTrain.h`）：每个 tab 占**半个条**（等分、不留缝、无分隔线），
  半条内 = **左端一盏 `paintLamp` 灯（15px、`x+2`、与 `layoutStrip` 给 OSC 开关的同一条公式）**
  + **灯右侧的 chip 区**（`withTrimmedLeft(2+d+3)`，同一条 inset 算术）+ **标题居中于该 chip 区**；
  活动那半再画一个**标签大小的 `neu::raised` 块**（`train::Chip::selected_` 的同一原语与同一数值）。
  命中：灯的 15×15 方块 → `onToggle`，其余 → `onSelect`（与 name strip 的接法一致）。
  `setLampDots` 默认关 ⇒ group 选择器与任何列内 tab 的语言不变。

**判据**（`_ws/_filter_head_probe.py`，真鼠标 + 同一次布局的 trace；`C:/osb` 新构建）：

| 量 | 结果 |
|---|---|
| 两个半条矩形 | `(790,376 132x24)` / `(922,376 132x24)` —— 等分、无缝隙、合起来 264 = 列宽 266 − 2 |
| 点左灯 | `filter_1_on` 1 → 0 → 1；`filter_2_on` 全程 1（互不干扰） |
| 点右灯 | `filter_2_on` → 0 |
| 点左半标题（已激活） | 无变化 |
| 点右半标题 | 切换成功（`pairtab` 2 → 6 行 = 两次有效切换；`dest` 末行回到 `filter_1_*` 说明最后切回） |
| **活动块跟着走**（半条内 ink，同一张图内比两半） | mean **225.0/232.7 → 232.8/224.9 → 225.0/232.7**（切回逐位相同）；dark 165/149 → 142/170 → 165/149 |

`ACCEPTANCE: PASS (3/3) controls=850 engineParams=872 version=0.4.0`。
图 `_ws/shots_flt/head_after_tab1.png` / `head_after_tab2.png`。

### 顺带修的一个真 bug

`selectTab` 重建了整列的行（`buildRows()` → `cells_.clear()`，旧组件被 delete），却没调
`invalidateDests()` ⇒ `publishDests()` 早先写下的 `dest` / `pairtab` 矩形**指向已销毁的组件**。
`selectGroup` 早就这么做了，selectTab 漏了。补上。

### 本轮判据坑（都可复用）

- ⚠ **`pairtab` 不能当「切没切」的判据** —— 它只在 `dumpedDests_` 为假时发布。第一版据此得出
  「点标题没反应」的**假结论**（白跑一轮）。修掉上面那个 bug 后它才重新发布。
- ⚠ **`dark`（luma<160 的计数）会饱和**：活动项与非活动项的文字色差不足以让计数变化。
  有分辨力的是**平均亮度**，而且必须在**同一张图内**比两半（跨图比会被窗口重摆的噪声淹掉）。
- ⚠ **光靠标题色差不够，必须有形状级标记**：heading 与 body 色在这么宽的半条上差 <1 luma 步，
  用户根本读不出「我在编辑哪个」。最终落成标签大小的 `neu::raised` 块 —— 它不是装饰，是判据的一部分。

### 追加（同日 19:46，`1c0d8ef`）：两半各占满整条 + 灯入块内 + 去掉上下死区

erra（截图）：「这俩能不能再宽一点，最好两个加起来占满这个格子，那个颜色区包裹住那个点，
就是不要有空区域点到不跳转，就像 osc 那边一样，一个大横条，点哪个位置都是可以跳的」。
两个选项里定了 **①A（灯单击 = 开关，块内其余 = 跳转）+ ②未激活半画淡底**。

**根因**（源码 + `_ws/_filter_edge_probe.py` 实测）：`tabRects()` 的 lamps 分支给的是
`h = jmin (getHeight(), kTabStripH - kGroupLineH - kTabGap)` = **16**、y 居中，而组件高 **24**
⇒ **上下各 4pt 不属于任何矩形**，`hit()` 返回 −1、`mouseUp` 直接 `return`：按下去既不切也不选，
而那条带子既看不见、也躲不开。四个位置（x 都取半条中心，避开左端灯）：

| 位置 | 旧版 `c62ef11` | 新版 `1c0d8ef` |
|---|---|---|
| 中 `y+12` | 切成功 | 切成功 |
| **上 `y+2`** | **NO EFFECT** | 切成功 |
| **下 `y+21`** | **NO EFFECT** | 切成功 |
| 右端 `x+128` | 切成功 | 切成功 |
| 合计 | **2/4** | **4/4 ALL SPOTS LIVE** |

判据 = **黄度**（半条内 `mean(r-b)`，灯列与描边排除），同一张图内比两半：旧版激活 0.4 /
未激活 12.5（小块），新版**激活 +28.2 / 未激活 −12.7**（整块 vs 凹陷槽）。
每步先点另一半把状态摆好再点目标 —— 否则「点了已激活的那半」会被误读成「没效」。

**改法**（`Source/ui/ModuleTrain.h`，`PairTabs` 的 lamps 分支，纯绘制 + 布局）：

- `tabRects()`：`h = getHeight()`、`y = 0`。该分支是 `! hasGroups()`，没有 group 行要让，
  所以**半条就是整条**。
- `paint()`：每半各画一整块（`row.toFloat().reduced (0.5f, 0.5f)`，边到边）。激活 =
  `neu::raised` accent 0.22（与 `train::Chip::selected_`、`paintPill`、`paintGroups` 同原语同数值）；
  未激活 = `neu::inset` `osui::kWidgetBg`（同一条的另一截，不是空档）。灯画在块**内**左端 ——
  原先块只有标签宽（约 86 / 132）且在灯右边，读起来是「一个按钮 + 一个圆点」。
  块画在 `tabRects()` 自己的矩形上 ⇒ **画出来的和回应按下的现在是同一块面积**。
- 灯仍 `onToggle`、其余仍 `onSelect`。⚠ 灯的 15×15 方块是 `filter_1_on / filter_2_on`
  **唯一入口**（`ModuleColumn::onSwitch()` 在 `paired_` 时返回 nullptr），不能删。

图 `_ws/shots_flt/head_new_filter.png`（FILTER 列放大 6×，`head_cur_tab*.png` 是旧版对照）、
`_ws/shots_flt/edge_before_*.png` / `edge_after_*.png`。
`ACCEPTANCE: PASS (3/3) controls=850 engineParams=872 version=0.4.0`。

**可复用判据**：⚠ **`h = jmin(getHeight(), <常量>)` 再垂直居中 = 死区** —— 只要布局矩形比组件
高度小而又居中，就一定有两条谁也点不到的带子。凡遇到「点了没反应」，先把该控件自己的
`xxxRects()` 和 `getBounds()` 叠在一起看一眼，别先从事件分发查起。

## ★ 2026-10-11 波表编辑器：画布实时跟手 + 两条频谱可编辑（`2c1ca6f`）

erra（截图）：「osc 绘制这块我们的功能做的很缺失」——① 上面画的曲线不能实时显示；
② 下方的条不能交互，应该可以交互；③ 最底下那堆波形是不是应该可以点亮和绘制。
评估后开工 **①+②**（③ 的"点亮"其实已实现，细节见文末）。

### ① 曲线不跟手 —— 真 bug

`paintTo()`（`WavetableEditorPage.h:1412`）写引擎是对的（`time_domain` → `toFrequencyDomain()`
→ `creator->render(当前帧)`，末尾也有 `repaint()`）。问题在**画面读的是另一份缓存**：
`paintWaveform()` 画的是成员 `wave_`，而它只在 `syncFromEngine()` 里、且**只有帧号变了**才重读
（`:148` `if (frame != shownFrame_)`）。拖动不改帧号 ⇒ 画布一直重绘手势之前那份，
只有 `mouseUp()` 把 `shownFrame_` 置 −1 才交给下一次 poll。

**改法**：新增 `refreshFramePreview(bool rebuildBars)` —— 每次写入后重读引擎已渲染的那一帧，
`paintTo` / `paintSpectrumTo` / `mouseUp` 都走它。

### ② 两条频谱只读 —— 功能缺失，vital 自己有可编辑的先例

`mouseDown` 里 `ampR_` / `phaseR_` **没有任何分支**；`rebuildSpectra()` 从时域 FFT 出 64 柱只作显示。

vital **同一个程序里两套做法**，这决定了该跟谁走：

| vital 的位置 | 控件 | 可编辑？ |
|---|---|---|
| 整页波表编辑器 `wavetable_edit_section.cpp:141,145` | `BarRenderer` | 只读 |
| osc 上的波源浮层 `wave_source_overlay.h:74,75` | **`BarEditor`** | **可编辑** |

本页跟浮层走（`wave_source_overlay.cpp:194-220` 是那条往返的原文）：

- `applyBarsToFrame()`：柱 → `polar(amp, phase)` → `toTimeDomain()` → `normalize()` →
  `toFrequencyDomain()`，逆变换用 `WaveFrame` 自己的（`wave_frame.h:47,48`）。
- `barAt()` / `barValueAt()`：命中与取值都是**绘制算术的逆**，⚠ 含 **power scale**：画面花掉了
  那个根号，取值时要还原，否则越响的柱拖起来越往上飘。
- 拖动按斜率填两端之间（同 `paintTo`，也同 `BarEditor::changeValues`）。
- 右键菜单照抄 `BarEditor`：Clear / Clear Left / Right / Odd / Even / Randomize
  （⚠ vital 的 `randomize()` **排除 DC bin**）。
- ⚠ **编辑后不从引擎回读柱**：写回是「相对形状 × normalize 的全局缩放」，回读会把刚画的形状
  换成同一个形状的缩放版，看起来是「所有柱子都跳了」。vital 的 bars 同样不回读。
- hover 高亮那一列 + PointingHand 光标（可编辑要说出来）。
- ⚠ `normalize()` 只在峰值 > 1 时缩（`max(1, max)`），所以"拖小"不会把波形放大回来。

### 顺带修的第二个 bug：`publishGeometry()` 的去重 stamp 漏采样

它印 32 个采样，stamp 里却只有 `version_/frames_/frame_/rows/sel` ⇒ 拖动中每个采样都在变、
那一行却不重发（旧版全程只发 2 行）。这与技能 **6.156** 记录的是同一类问题：
**去重键必须是行内容的函数**。stamp 现由 `curveDigest()` 派生。

### 判据（`_ws/_wt_spectrum_probe.py`，真鼠标 posted 消息 + trace）

| 量 | 旧版 `c62ef11` | 新版 |
|---|---|---|
| 按住不动时曲线变化 | **0/32** | **17/32** |
| 松手后 vs 按住时 | 17/32（**松手才变**） | **0**（拖动中已到位） |
| `wtcurve` 全程重发次数 | **2** | **49** |
| amp 拖动（`wtbars` 行 / 面板像素） | 0 / 0 | 31 / 20790 |
| phase 拖动 | 0 / 0 | 31 / 88379 |

图 `_ws/shots_wt/{before2,after}_window.png`、`{before2,after}_amp_*.png`。

### 两个探针坑（都可复用）

- ⚠ **`wteditbox` 是页面局部坐标，而 `cap.rect_in_client()` 吃的是逻辑屏幕坐标** ——
  必须加**页面自己的屏幕原点**（`wtedit` 行的 `screen x y`）。把它当成 client 偏移加进去，
  等于把窗口原点减了两次，消息全落到窗口外且**静默全 0**（本轮白跑两轮）。判据：
  一次 `wtpaint` 都没有 = 消息没到控件，先怀疑坐标而不是"页面坏了"。
- ⚠ **拖动中抓图不可用**：旧版与新版都报 **1451** 个像素变化（数字完全相同），
  `PrintWindow` 在拖动中拍到的是重绘中的帧 ⇒ 这条判据分辨不了两个实现。
  判 live 只能用 `wtcurve`（且它必须先修好 stamp 才可读）。

### ③ 帧网格的真相（未改）

「点亮」**已经实现**：`mouseDown` → `cellAt` → `applyCell` → `writeFrame` 写 `osc_N_wave_frame`，
当前帧有专门标记（`:1827` accent 描边 1.6px + 0.10 填充）。点不动是因为
**`frames_ = data->num_frames`，而 `wavetable_creator.cpp:102` 是
`setNumFrames(last_waveframe + 1)`** —— Init 波表只有 1 个关键帧 ⇒ `frames_ = 1` ⇒
`frameForCell()` 里 `frames <= 1` 返回 0 ⇒ 80 格全指向第 0 帧。
（网格是 **16 列 × 5 行**，`kGridCols = 16`。）

缺的是 **新建关键帧**（vital 在 `wavetable_organizer.cpp:523` 双击/右键建，属 `O-1e` 的 ④，**L**）
与**格内绘制**（**S**，但 vital 与 Serum 都不做，建议延后）。

---

## 波表编辑器 ③ 关键帧层（2026-10-11，`O-1e` 的 ④，已落）

帧网格此前只能切帧，而单帧表上 80 格全指向第 0 帧 ⇒「点哪都一样」。本轮把
**关键帧层**（新建/删除）落进 `WavetableEditorPage` 的帧网格。

### ★ 地基：格子 → 位置必须是**固定**映射

新增 `kMaxFrames = vital::kNumOscillatorWaveFrames`（257），`positionForCell()` /
`cellForPosition()` 一对互逆映射。原来是 `cell * (frames-1) / 79`（按表长缩放）。

⚠ **为什么必须固定**：双击要能说「**在这**建一个」。映射若随表长缩放，同一个格子
在建帧前后指的是不同位置 —— 单帧表里 80 格全 = 第 0 帧，于是"在此建帧"只能产出
**已经存在的**那一帧，表一次只能长一帧、且与点哪一格无关（要点 79 次才能铺开）。
坐标系不能依赖它自己的结果。vital 的 `WavetableOrganizer::resized()` 就是固定刻度
（`frame_width_ = width / (max_frames_ - 1)`），手柄/播放头/命中全读那一个刻度。

**推论**：`frameForCell()` 变成「固定位置 + 按表长裁剪」（读越界由
`Wavetable::clampFrame` 兜底），并新增 `cellBeyondTable()` —— 轴到 256，表不一定到，
右侧那些格子明确画成「这里还没有帧」（更淡的描边与波形）。

### 交互

- **双击格子** = `toggleKeyframeAtCell()`：该格已有键帧 → 删；无 → 在
  `positionForCell(cell)` 建。语义照抄 `wavetable_organizer.cpp:510` 的
  `mouseDoubleClick`（有则删、无则建）。⚠ **禁删最后一个键帧**：组件没有键帧就渲染
  不出东西，而整条链至少有一个（`Wavetable::loadDefaultWavetable`）。vital 允许删空，
  这一页拒绝。
- **右键菜单**：Create / Remove Keyframe（vital 同名两项）+ 说明项。
- **新键帧落地后把当前帧移过去**（否则画布编辑的还是原来那个键帧）。⚠ 创建后的写入
  必须放在 `syncFromEngine()` **之后**：位置只有表长先更新后才可达，写在前面会被旧
  长度 `jlimit` 掉。
- hover 非键帧格画淡「+」，把「这里可以双击建帧」在点击前说出来。

### ★ 键帧标记 = **选中组件自己的**键帧，不是全链并集

原来的并集（所有组件 position 的并）会在「双击删不掉东西」的格子上画标记，也会把
点击**正要删掉**的那个键帧藏起来。现改为只收 `selectedComponent()` 的，并预计算
`keyframeCells_`（排序去重）——**画出来的标记**与**点得掉的键帧**是同一个判据
（`cellForPosition(position) == cell`），两套定义必然出现"有标记但删不掉"。

### ★★ `commitKeyframeEdit()` 手工置 `version_ = -1`

**表长不变时 `Wavetable::setNumFrames` 会 early return**（`wavetable.cpp:38-40`）⇒
`version` 不动。在两个键帧之间插一个键帧**不会改表长**，但每一帧都重渲染过了；
`syncFromEngine()` 用 `version != version_` 决定要不要重读缩略图 ⇒ 不置 -1 网格就
停在旧内容上。这是本轮唯一需要"绕过引擎语义"的一行。

### 判据（`_ws/_wt_keyframe_probe.py`，真鼠标双击 + trace）

| 步骤 | 旧版 `e812cfc` | 新版 |
|---|---|---|
| 1 双击 cell40 | `frames=1 marks=1 pos=[0]` **无变化** | `frames=**131** frame=130 pos=[0,**130**]` |
| 2 再双击 cell40 | （无变化） | `frames=1 pos=[0]` **复原** |
| 3 双击 cell8 | 无变化 | `frames=**27** pos=[0,**26**]` |
| 4 只剩 1 帧时双击 cell0 | 无变化 | **拒绝删除**（表未被清空） |
| 5 单击 cell8（表 131 帧） | — | `frame=**26**` |
| 合计 | **0/5** | **5/5** |

- 旧版**根本不发 `wtkeys` 行**（键帧层不存在）⇒ 探针在报告里直接点名。
- ⚠ **判据②④必须挂在①③成功之上**：旧版"什么都不做"同样满足"与初始一致"，那是最
  典型的假绿 —— 一对状态先被看见分开、再回到起点，才算数。
- 流程走完回到初始态，首尾截图**逐像素差 0** ⇒ 「删干净 + 表内容原样恢复」的旁证。

### 可复用判据

- ⚠ **真双击必须用真输入**（`SetCursorPos` + `mouse_event`，且窗口要先置顶 —— 技能
  6.153）：JUCE 的 `mouseDoubleClick` 由 `getNumberOfMultipleClicks() >= 2` 触发
  （`juce_MouseInputSource.cpp:392` / `juce_Component.cpp:2478`），判据是两次按下间隔
  < 300ms 且无位移。**posted 消息走不通这条路**（拿不到双击计数）。单击仍可用
  posted，且**探针要避免"快单击"紧跟在双击之后**（会被计入双击链）。
- ⚠ **坐标系不能依赖它自己要改的状态** —— 本轮所有麻烦的根源。凡"点这里建一个"的
  交互，先问：定位所用的映射会不会被这次操作本身改变？
- ⚠ **判断"操作完成"要比较一对状态**（建→删→复原），不能只比较"和初始一样"。

---

## train 列竖向预算：tab 条 34 → 22，两行旋钮 34 → 49（`ModuleTrain.h`）

eras 看 OSC/FILTER 两列时说的原话是「**先把这一横行高度减小，然后把位置留给下方旋钮**」，
指向的是图下那条 `WAVETABLE | UNISON | MORPH` / `TYPE | FORMANT`。它是**四列共享**的一行。

**那一行为什么虚胖** —— `kTrainGroupH = 34`，而 34 = `label 16 + gap 4 + group line 14`，
这是 **`hasGroups()` 那条路**（一条 strip 同时画标签行和组线）的账。而现在**所有** group 条
都走 `setGroupsExternal(true)`（`ModuleTrain.h:1946/1995`）⇒ `hasGroups()` **恒 false** ⇒
`PairTabs::preferredHeight()` 对这种条只报 **`kGroupLineH` = 14**（`:407-409`）。
**widget 从来没要过另外那 20px。** `:1023-1031` 那段"34 是因为要装两行"的注释**已陈旧**，
别再拿它当"不能缩"的依据。

真正填满这行的是 `paintGroups()` 的**一条 track**，而它是按交给它的矩形画的
（`:731` 圆角 = 高度一半、段高 = `row.getHeight()`、`labelFont(10)` 居中），所以
**行高就是 track 高**，里面没有任何东西需要 34；护栏只有 `row.getHeight() < 6`（`:727`）。
命中也不受影响：外部条的选组是 `e.x / (getWidth()/n)`（`:825-830`），**与 y 无关**。

**高度是零和的**：列固定 309，图下那串行是唯一能动的部分。四个常量：

| 常量 | 旧 | 新 |
|---|---|---|
| `kTrainGroupH` | 34 | **22** |
| `kTrainPrimaryH` | 34 | **49** |
| `kTrainSecondaryH` | 34 | **49** |
| `kTrainSecondaryBaseH` | 38 | **49** |

账：两行各 +15（共 30）= 本行让出的 **12** + 列底原本空着的 **18**。
`kTrainSecondaryBaseH` 必须**同步重设基线**，否则 `paid`（`:1298`）会把 12 里的 11
**从波形图里扣走**（图对 secondary 行的增长按 1:1 赔付）—— 重设后 `paid = 0`，图保持 131。
`30 + 131 + 3 + 16 + 3 + 22 + 3 + 49 + 3 + 49 = 309`，一像素不剩。

### 判据（启动真二进制 + 读 App 自发布的几何）

`_ws/_train_rows_probe.py` 只负责启动与抓图；几何读 trace（`grouptabs … screen`、`dest … screen`）：

| 控件 | 旧版 `72e7dd5` | 新版 |
|---|---|---|
| `grouptabs OSC 1` | `6 559 254 × 34` | `6 559 254 × **22**` |
| `grouptabs FILTER` | `792 559 262 × 34` | `792 559 262 × **22**` |
| `osc_1_wave_frame`（tab 行）| `6 596 42 × 34` | `6 584 42 × **49**` |
| `osc_1_transpose`（常驻行）| `6 633 42 × 34` | `6 636 42 × **49**` |
| `filter_1_cutoff`（FILTER 列）| `792 633 52 × 34` | `792 636 52 × **49**` |
| `wave osc_1_wave_frame` | h **131** | h **131（未动）** |

tab 行上移 12、常驻行下移 3（两行净 +30 − 本行 12）—— 两处位移都和工作簿吻合。
**拨盘 = 格高 − `kKnobLabel`(11)：23 → 38**；调制环带宽从 ~2px 涨到 **17px**
（`moddrag::kCollarMinDialSize` 只要 22，改前只高出 1px，环几乎是一条线 —— 这一轮买到的
其实是**手势**，不只是更大的圆）。

### 三个探针坑（本轮白跑两次的代价）

1. ⚠ **环境变量名写错**：`_train_rows_probe.py` 里写的是 `ERRA_TRACE_DRAG`，
   真名是 **`ERRA_SYNTH_TRACE_DRAG`**（`ModDrag.h:87`）⇒ trace **从来没被写出来**，
   而"从 trace 取几何"的判据**全空且静默**。凡 trace 读不到东西，先回 `ModDrag.h` 核名字。
2. ⚠ **`drag_trace_<pid>.log` 会被 append**：文件名带 pid，但 Windows **会复用 pid** ⇒
   新进程是 **append 到旧进程留下的同名文件**。本轮因此把两份几何读成一份，看到 46/38 那套
   旧值，**误判"改动没生效"**。读日志前**清空单跑**。
3. ⚠ **"行填充底色"在这个主题下分不开行**：页面底、旋钮行、行间空档全在 1–2 个 luma 步内，
   按颜色跳变扫描只会扫到文字（输出一串 11px 的碎带，看着像行高）。**要行边界就读 App 自己
   发布的矩形**，别做像素考古。

⚠ 另记：`kTrainSecondaryBaseH` 的注释（"`kPictureMaxH` 制定时 secondary 行的高度"）说明它
是一个**必须随行高一起搬的基线**，不是可以放着不管的历史值 —— 任何改 `kTrainSecondaryH`
的改动都要连它一起想。

---

## ★★ 2026-10-12 调制器三块：扫过阴影 + RANDOMS 实时轨迹（`5666cba`）

erra：「random 能不能有实时图线显示，就是**随着时间的变化**」+「这三块目前走的是有时间轴，
能不能改成**扫过阴影**，就像 vital 以及目前我们 sample 那里一样」。

### 改前的三种画法（三块压根不是一套）

| 块 | 类 | 画什么 | 播放头 |
|---|---|---|---|
| ENVELOPES | `EnvCurveView` | 曲线 + 曲线下填充 + sustain 横线 | `drawTimeCursor` 白细线（源 `envPhase`）|
| LFOs | `LfoCurveEditor` | 曲线 + 4 竖网格 + 中线 + 5 手柄 | 同上（源 `lfoPhase`）|
| RANDOMS | `RandomShapeView` | **静态风格图例**（固定序列的 Perlin/S&H/Sin/Lorenz 示意）| **没有** |

⚠ 顺带记：**`LfoShapeView` 是死代码** —— 全树只有它自己的定义与一句注释提到它，从未被实例化
（dock 走 `LfoCurveEditor`）。台账 `C-1` 早就点过名，行号已过时（当时在 `Visualisers.h:2702`）。
✅ **2026-10-12 `a7c9b0d` 已连同 `MacroBarView` 一起删掉**（`C-1` 收口）。

### 现在是一套：`SweepTrail`（`Visualisers.h`，三块共用）

图宽切 48 列；每 tick 全部乘 `jlimit(kDecay, 1, 1 - delta*kSpeedDecayMult)`，播放头这一 tick
跨过的列设回 1.0。**机制与两个常量逐字取自 `SampleView::advanceTrail`**（那套数字来自 vital 的
`SampleViewer`：`kDecay 0.9` / `kSpeedDecayMult 5.0` / `kFloor 0.02`）⇒ 两页不可能各调各的。
相位回绕时尾迹分给图的**两端**，不给中间从未播放过的那一段。
`drawTimeCursor` 由 1px 线改成**三层嵌套光带 + 亮芯**（1px 线在阴影最亮的那一刻看不见，而那正是
播放头最要紧的时刻）；顺带改用 `fillRect`——x 是小数，`drawVerticalLine` 取整会把慢速播放头量化
成可见台阶。

### ★★ 必须让引擎真的跑这个调制器 —— 否则整个特性是假的

引擎关掉所有**没被路由**的调制源（`SynthVoiceHandler::disableUnnecessaryModSources`），
它们的 status output 之后一直报**停机前写的最后一个值**：

| 量（默认 patch，按住音符 3 s）| 只改显示、不 enable | 加上 enable |
|---|---|---|
| `lfo_1 lit`（48 列里的点亮数）| 恒 **1**（相位冻住，只有它落在的那一列亮）| **48** |
| `lfo_1` distinct phase | **1** | **82** |
| `random_1` distinct value | **1** | **80** |

vital 自己的调制按钮就是这么办的（`modulation_button.cpp:325` → `SynthBase::forceShowModulation`），
所以 `Block::buildDetail()` 在显示 ENV/LFO/RND 时发同一个请求（`ErraSynthAudioProcessor::showModulator`）。
⚠ **只对这三族按名字调用**：`SoundEngine::enableModSource` 查表后**直接解引用、没有守卫**
（`sound_engine.cpp:299`）⇒ 未知名字是崩，不是 no-op。MACRO/PERF 不走这条路。

### RANDOMS：静态图例 → 引擎实时轨迹

读数走 **`random_N` 这个 status output**（引擎早就发布，`synth_voice_handler.cpp:108-113`；
值域 **0..1**，`random_lfo.cpp:160` 的 `result*0.5+0.5`），与 `lfoPhase()`/`envPhase()` 同一条路
（新增 `ErraSynthAudioProcessor::randomValue`）。30Hz 采样进 **180 点环**（=6 s），最新在右端，
**亮度就是年龄**。风格图例留成背后一条淡影（α 0.16）：读数只在有音符时才有，空闲时不留 ghost
这块就是空槽；而且风格本身是下面那个菜单，菜单能说"Perlin"却画不出 Perlin。
空闲时**冻结 + 变淡**（0.6 s 内降到 0.40 并保持），**不清空** —— 那串历史正是停手之后回头看它的理由。

⚠ 诚实代价：30Hz 采样 ⇒ **高于 ~15Hz 的 random 会混叠**（画出来的比听起来的慢）。默认 1/4 同步没问题。

### 判据（`_ws/_mod_sweep_probe.py`：控制口发音符 + 读 App 自己发的 `modsweep` 行）

演奏中的截图**不能**当判据 —— 上一轮实测两版给出**同一个 1451** 个像素变化。所以给三个视图各加一条
trace（`modsweep <source> lit <n> phase <f>`；随机那行还有 `hist / value / live / idle`），
它们是"阴影点亮了几列"这个唯一可问的东西。

| 量 | 旧 `5001d3f` | 新 `5666cba` |
|---|---|---|
| `modsweep` 行 | **一行都没有** | 三族各一行 |
| 静默 | — | lit 全 0、hist 0、live 0 |
| 按住 `lfo_1 lit` | — | **48**（整幅扫满）|
| 按住 random distinct value | — | **80** |
| 松开 `lfo_1 lit` | — | **衰减到 0**（是熄灭，不是冻住）|
| 冷却后 random | — | hist 仍 **180**、value **0.4419**、live **0**、idle 18 |
| 合计 | **0/6** | **6/6 ALL PASS** |

图：`_ws/shots_modsweep/{before,after}_{idle,held,cooled}.png`（`_ws/_mod_sweep_shot.py`）。
剖面（LFO 图内同一条横线，11 个采样点）：旧版 **237 恒定**，新版 235 → 226 → 220 → **214** 的渐变。

### 本轮三个坑（都可复用）

1. ⚠ **`kMaxAlpha` 0.20 时"太淡看不见"与"根本没画"在源码上长得一样**。实测全亮一列只比底色
   暗 **10 级**（237→227）⇒ 提到 **0.45**（215）。**阴影的强度必须按像素量，不能按 alpha 值信**。
2. ⚠ **探针把 caption 当 family key**：布局 dump 发的是 `block **ENV** screen …`，
   不是画在画面上的 `ENVELOPES` ⇒ 对着截图念名字去查 trace，会得到空读然后怪 App。
3. ⚠ **`silent_zero` 的谓词给 random 要了一个它从不发布的字段**（`lit`）：缺 key 读回 **-1**，
   不是 0 ⇒ 判定**把探针的 bug 算到代码头上**。**每个视图只报它真有的东西**，判据也得按此分派。
4. ⚠ **`live_` 一旦置真就再没置回**：初版只在"有读数"分支里写 `live_ = true`，"没读数"分支只推
   一个冷却计数 ⇒ 松手后 trace 还在报 `live 1`。**状态标志的翻转要在两个分支里都写**，
   光靠一个派生计数器掩盖不了。

### 仍未做

- ~~**ENV 的阴影只在有"会走的阶段"时可见**：默认 patch 的 attack 是瞬时的，播放头跳进 sustain
  就停了 ⇒ 阴影按设计迅速熄灭（这正是"尾迹会冷"的意思）。要长 attack/release 才看得到扫过。
  三个视图共用同一个 `SweepTrail`，所以这是数据的事、不是画法的事。~~
  ❌ **这条解释是错的，2026-10-12 查清并已修（`33896c0`，见文末《ENV 游标错位》）**：
  ENV 的阴影之所以"几乎看不见"，根因是 `stageTime` 把游标整体画超前一个阶段、
  且 release 段从来不画 —— 跟数据无关。当时把 bug 读成了设计。
- **ghost 的 α 是 0.16**，空闲时风格图例比改前的粗线淡 —— 若嫌淡，改这一个数即可
  （`RandomShapeView::drawPlot` 里那个 `withAlpha (0.16f)`）。
- ~~`LfoShapeView` / `MacroBarView` 两个死代码未删（台账 `C-1`）。~~ → ✅ **2026-10-12 `a7c9b0d` 已删**（`C-1` 收口）。

---

## 死代码清理：两个零引用类（2026-10-12，`a7c9b0d`，`C-1` 收口）

删掉 `Source/ui/Visualisers.h` 里的 `LfoShapeView`（原 `2897` 起）与 `MacroBarView`（原 `6022` 起），
连同各自的 7 行 banner，并改写 `LfoCurveEditor` 头部那句指向 `LfoShapeView` 的**悬空注释**。
`−136/+4` 行，只动这一个文件。

### 它们是死的，以及为什么

| 类 | 全树引用 | 为什么剩下来 |
|---|---|---|
| `LfoShapeView` | 只有自己的定义 + `LfoCurveEditor` 头部一句散注释 | LFO 那格换成了**可编辑**的 `LfoCurveEditor`（它头部的原话：*"a 110px tile is a preview, this is the editor"*）⇒ 预览块丢了调用点 |
| `MacroBarView` | 只有自己的定义 | MACRO/PERF 在 dock 里是 **chip** 不是 **Block**（`kBlockOrder = {ENV,LFO,RND}` / `kChipOrder = {MACRO,PERF}`，`ErraSynthEditor.cpp:2481-2482`）⇒ 宏值从来没有过图 |

**零独有依赖**（这是它值得删的前提）：两者用到的 `EngineView` / `kAccentLfo` / `kAccentVoice` /
`proc_.lfoPhase()` / `drawTimeCursor()` 全部另有使用者（`LfoCurveEditor:3000,3082,3240`、
`EnvCurveView:2829`、`ModDrag.h:173`）⇒ 删完没有别的符号变孤儿，别的文件一行都不用改。

### ★ 这个改动实测改变了二进制的哪些字节：**4 个，全是链接时间戳**

而且这**不是**"没重编"：三产物 mtime（`20:32:19` / `:28` / `:41`）全部晚于 `Visualisers.h`（`20:31:20`），
`_ws/_orch.log` 里三目标 `exit=0 errorC=0 errorLNK=0 Linking=2/1/1`。

**逐字节比对**两个发布包的 VST3（删前 `345ee11` 包 vs 删后 `a7c9b0d` 包，都 23,382,528 B）：

| 观测 | 值 |
|---|---|
| 文件尺寸 | **完全相同** |
| 全文件差异字节 | **4**，落在 2 处、每处 2 字节 |
| 位置 1 | `0x00000138` —— **PE 的 COFF 头 `TimeDateStamp`**（`e_lfanew=0x130`）|
| 位置 2 | `0x1491DD4` —— **`.rdata` 里的一个元数据记录**，同一个 32 位戳的副本（`73 5b cc 6a` → `5c d3 cc 6a`）|
| `.text`（17,977,355 B 代码）+ `.rdata` 字符串池 | **零差异** |

⇒ **md5 变了，但代码段与数据段一个字节没变**（PE 每次链接都会重写这个时间戳）。
⚠ 所以"**md5 变了**"既不能证明代码变了、也不能证明没变 —— 这里必须**逐字节比对 + 定位偏移所属的节**
才能说清楚（`0x138` 落在节表之外 = PE 头；`0x1491DD4` 落在 `.rdata` 的元数据尾部，不是字符串池）。

真相是 **从未被实例化的类，其内联成员函数根本不会被发射**：`C:/osb` 下 **407 个 obj 里含
`MacroBarView` 独有字面量 `Turn it below; drag the tile to connect it` 的有 0 个**，上一版装机
二进制里也是 **0 次** —— 它本来就没进过任何一个 obj。
⇒ **技能 6.4「删死代码要加反向哨兵、数二进制字符串」对「死**类**」不适用**（已补 6.4b）。
⚠ 这条也能反向用：**如果删掉一段死代码后二进制"该少的串没少"，先别急着说没重编** ——
它可能一开始就没进过 obj。

### 验收（`_ws/_deadcode_family_probe.py`，5/5 PASS）

`ModSourceDock::Block` 在**构造时**就 `buildDetail()`（`ErraSynthEditor.cpp:2629`），dock 一建就把
三条**可达**分支的曲线视图全造出来 ⇒ 「三个 `block X screen` 都发布 + 进程没崩」
≡「`LfoCurveEditor` / `EnvCurveView` / `RandomShapeView` 三个都构造成功」。
ENV/LFO/RND 三次运行均 `blocks=['ENV','LFO','RND']`，块裁图非空白（distinct **1892 / 1864 / 573**）；
`curve       screen … renders N` 与 `handle pt …` 只出自 `LfoCurveEditor::dumpHandles`（类专属），
但它**不是族专属**的 —— LFO 块一直都在，五次运行里都有（ENV 那次也有，第一版探针把这条当成
「LFO 专属证据」是**错的**，已就地改对）。MACRO/PERF 两族 `families=5`、`chips=9`。
`acceptance: PASS (3/3) controls=850 engineParams=872 version=0.4.0`。

### 顺手发现的分类问题 → `C-6`（⚠ **下一条是错的，见 2026-10-13 更正**）

`ErraSynthEditor.cpp:2702` 那个 `else → PerfGlyphView` 是**运行期不可达**（Block 只可能是 ENV/LFO/RND），
但它**不是零引用**（`else` 那行构造了它，所以它会编进去）⇒ `C-1` 那套 grep 判据抓不到它。
**没删** —— 清它要动分派链结构，属改防御姿态，等定调。

### ★★ 更正（2026-10-13，`28204bd`）：`C-6` 判错了 —— 那条 `else` 是**可达**的

上面那句"运行期不可达"的理由是"这三族的成员 index 都 > 0"。**错在裸名 `random`**：
引擎在 `random_1..random_4` 之外还有**第五个** random 源，名字就叫 `random`
（`synth_voice_handler.cpp:115`），而 `sourceIndex()` 靠"最后一个下划线后的数字"取号
（`ModDock.h:59`）⇒ 裸名取到 **0**。于是选中 RANDOMS 的 `ALL` chip 时
`kind == "RND"` 且 `index == 0` ⇒ **正是落到那条 `else` → `PerfGlyphView`**。
连带两条结论：

- `PerfGlyphView` 的 **live 分支（画竖条，`live_ = detailsFor(source) != nullptr`）从未跑过** ——
  能进 `else` 的只有 `random`，它没有参数；
- 那句注释 *"a source that only exists while a key is held"* 对 `random` 也不贴（它是 per-voice，
  有实时值，只是没有参数）。

**可复用判据**：判"可达性"时，**"该族成员编号都 ≥ 1"这类假设必须先用引擎的源清单证一遍** ——
"家族前缀 + 数字"不是全集的假设，`random` 就是反例。这条与 `C-6` 一起记：**判死代码的两层
（① 零引用 ② 可达性）里，第 ② 层最容易因为"我以为的取值域"而判反。**

### 后续：ALL 那格改画实时轨迹（`28204bd`）
见文末《RANDOMS 的 ALL 那格》一节。

### 可复用判据

判"某个类是不是死的"要分**两层**，两层会给出不同答案：

| 层 | 问什么 | 例子 |
|---|---|---|
| ① **零引用** | grep 有没有 `new` / `make_unique` / 测试 / 工具引用它 | `LfoShapeView`、`MacroBarView`（C-1）|
| ② **可达性** | 引用它的那行**自己跑不跑得到** | `PerfGlyphView`（C-6，**当轮就判反了**）|

⚠ 只做 ① 会漏掉 ②；只做 ② 会漏掉"被引用但其实没人调用"。两个都要过。
⚠ 删**死类**时那两条"防手抖"的观测点：**三目标 `errorLNK=0`**（真被引用就会 LNK2019）
+ **模型挂上不崩**（构造即建视图的类，构造失败会当场崩，不会静默）。




---

## ★★ ENV 曲线的时间游标错位一个阶段、release 段完全不画（2026-10-12，`33896c0`）

erra 贴了一张 ENV 1 的截图问"扫描这块有没有问题"。静帧里没有任何游标与阴影，所以先量清楚
**那一帧到底是什么**：左半逐像素等于背景（232,236,244）；右半那条带 Δ=(−16,−6,−10)、
**三通道都低于背景** ⇒ 是 base accent 的 alpha≈0.09 混合（= 曲线下填充）；
x265 那根竖线是 (59,169,143) = 曲线的描边色。**没有白芯** ⇒ 那一帧是空闲态，
按设计不画游标、阴影已冷。**问题不在截图里，一测才出来。**

### 根因：阶段编号错了一档，且两端都错

引擎 `envelope.cpp:117` 发 `output(kPhase)->buffer[0] = poly_state_ + position_`，而
`poly_state_` 取 `framework/common.h:72` 的
`enum VoiceEvent { kInvalid, kVoiceIdle, kVoiceOn, kVoiceHold, kVoiceDecay, kVoiceOff, kVoiceKill }`
⇒ **真实数值 1=Idle(delay) 2=On(attack) 3=Hold 4=Decay 5=Off(release) 6=Kill**
（`envelope.cpp:49` 的 `delay_mask = equal(poly_state_, kVoiceIdle)` 证明 delay 段就是 1.x）。
（vital 侧对照物：`EnvelopeEditor::getPosition()` 用 `phase < vital::kVoiceOn || phase >= vital::kVoiceKill`，
并按 `kVoiceOn/Hold/Decay/Off` 分别算时间。）

| 位置 | 改前 | 改后 |
|---|---|---|
| `PluginProcessor.cpp:810` `envPhase` 窗口 | `phase < 1.0f \|\| phase >= 5.0f` ⇒ **接受 1.x(delay)、拒绝 5.x(release)** | `phase < 2.0f \|\| phase >= 6.0f` = **[2,6)**（= vital 那条；`33896c0` 先落成 `[1,6)`，见下节）|
| `Visualisers.h:2863` `stageTime` | case1..4 → `delay+·attack` / `+·hold` / `+·decay` / `+·release`（整体超前一档，release 无 case） | 2→`delay+f·attack`、3→`+f·hold`、4→`+f·decay`、default→`+f·release`（**stage 1 没有 case 是故意的**：上游已丢）|
| `Visualisers.h:147` `SweepTrail::advance` | `decay = jlimit(kDecay, 1, 1 - delta*kSpeedDecayMult)`；相位停住（`delta == 0`）时 `decay = 1.0` ⇒ **尾迹定格在最亮** | `delta <= 0` 时回落到基础 `kDecay`，且不点亮任何列 |

### 行为前后对照（`_ws/_env_playhead_probe.py`，读 App 自己发的 `modsweep env_1 lit N phase T`）

"改前"一列用旧装机版 `D:/errasynth/ErraSynth.exe` 跑同一脚本。

| 场景 | 应该 | 改前 | 改后 |
|---|---|---|---|
| 默认 patch（attack 0.5ms / decay 1.0s / sus 1.0 / rel 0.09s）按住 3.5s | decay 扫 **0.000→0.918** | 只扫 **0.9332→0.9843**（最右 8% = release 段），1s 后 phase **−1** | 扫 **0.193→0.9175**；`lit` 0→9→18→26→36→44 **平滑爬升** |
| 同上再加 `delay=1.0s` | delay 0→0.478、decay 0.479→0.957 | 前 1s 游标**钉死 0.4784**；decay 只扫 0.9586→0.9934；`lit` **1→25 一跳** | **0.0909→0.3827**（delay）→ **0.4796→0.9570**（decay），然后停在 0.9570 |
| `release=1.0s` 后松手 | release 扫 0.5→1.0 | **整段 −1**（20 个采样全 −1），游标不画 | **0.6051→0.7251→0.8250→0.9290** ✓ |
| sustain 期间 | 阴影冷掉 | 歪打正着（`4+1.0 = 5.0` 撞上 `>= 5.0` 判 −1 才冷）| `lit` **44→41→32→23→14→5→0** ✓ |

图 `_ws/shots_envsweep/{before,after}_decay_b.png`（同一时刻 0.55s、同一块）：改前阴影只有
最右一小条（8% ≈ 42px），改后阴影铺满已扫过的半张图、**右缘正好落在游标上**（t=0.53）。

### ★ 后续：那处"有意偏离"已撤掉，窗口现在与 vital 逐字一致（`58e6d6b`）

`33896c0` 当时留了一处**明知**的偏离 —— 窗口取 `[1,6)`，让 **delay 段也画游标**（vital 的
`EnvelopeEditor::getPosition` 用 `phase < kVoiceOn` 把它丢掉）。erra 定**对齐 vital**，于是：

| 位置 | `33896c0` | `58e6d6b` |
|---|---|---|
| `envPhase` 窗口 | `[1,6)` | **`[2,6)`** = vital 那条，一模一样 |
| `stageTime` | 有 `case 1: f*delay` | **去掉 case 1**（上游已丢 ⇒ 不可达）|
| `EnvCurveView::syncFromEngine` | `stage >= 1.0f` | `stage >= 2.0f`（与窗口对齐）|

**行为前后对照**（同脚本，"改前"= `33896c0` = 装机版 `D:/errasynth/ErraSynth.exe`；
patch: delay 1.0s / attack 0.5ms / decay 1.0s / release 0.09s ⇒ decay 段应扫 0.479→0.957）：

| 时刻 | `33896c0` | `58e6d6b` |
|---|---|---|
| **delay 段（0.00–0.87s）** | phase **0.0026→0.4914 在扫**，`lit` 0→24 | **phase 全 = −1，`lit` 全 = 0**（不画）|
| 进 decay 后 | 0.5897→0.9570，`lit` 24→43 | 0.5010→0.9570，`lit` 2→23 |
| sustain | 0.9570 停住，`lit` 43→0 | 0.9570 停住，`lit` 23→0 |
| 默认 patch（无 delay） | 0.1742→0.9175 | **0.1742→0.9175（逐值相同 ⇒ 没被波及）** |
| `release=1.0s` 松手 | 0.5→1.0 在扫 | **0.5001→0.5978→0.7001→0.8000→0.9050 在扫**（没被波及）|

**像素判据**（`_ws/_env_sweep_shots.py` + `ESS_DELAY=1.0`）：只取**绘图区的行**
（y∈[120,340]）、**delay 段**（x∈[15,500]），逐列与**同一份二进制**的 idle 帧比：

- `33896c0`：485 列里 **369 列与 idle 不同**（阴影 + 游标把 delay 铺满了）；
- `58e6d6b`：**0/485 列不同** ⇒ 按住音符、时间落在 delay 段时那块画面与空闲帧**逐列完全相同**。

图 `_ws/shots_envsweep/{before,after}_delay_delay_b.png`。

⚠ **这里的判据我第一版写错了**（又是一次"假绿"）：按整块裁图逐列统计，**文字标签与旋钮绿弧
都在裁图里** ⇒ 每张图都得 1030 列、且七张全一样 —— **空判据**。两条修正：① 判据必须**限定在
绘图区的行范围**；② 量的必须是 **accent 专属量（g−r）**，不能用"近白"（白色是文字的颜色）。


### 仍与 vital 不同（未做，属另一件事）

**提前松手**时 vital 用 `EnvelopeEditor::getBackupPhase` 把相位沿时间轴倒推回释放真正
开始的位置；我们直接跳进 release 段 ⇒ 游标会跳一下（0.9175 → 1.0 那一段）。

### 可复用判据

⚠ **别照抄注释里的枚举编号** —— 这次的注释（`PluginProcessor.h:414`）和实现（`envPhase` 的
窗口）**一起**把 `VoiceEvent` 记成了"1 attack, 2 hold, 3 decay, 4 release, 0 idle, 5 kill"，
于是两处"互相印证"，谁都不像 bug。**唯一真源是枚举定义本身**（`common.h:72`），
而且要看**声明顺序**（`kInvalid` 是 0，`kVoiceIdle` 才是 1）。
⚠ 引擎型"相位"读数的窗口边界要对着**引擎自己**的那条判据（vital 用 `kVoiceOn..kVoiceKill`），
不要凭"哪几个阶段该显示"反推数字。

---

## ★ RANDOMS 的 `ALL` 那格：从"占位字形"改成"读自己的数"（2026-10-13，`28204bd`）

erra 贴了两张图问"这个 RAND ALL 还有底下这个图标是干什么的、什么意思"，然后问"那是不是可以
删掉，有什么建议"。**结论：chip 不能删（它是真功能），该改的是那格"没有图形"。**

### 先弄清那格的两个元素是什么

| 元素 | 是什么 | 依据 |
|---|---|---|
| 块头右上灰字 `RND ALL` | **当前选中源的显示名**，不是控件。左边是族 caption（`RANDOMS`），右边是 `moddrag::sourceLabel(选中源)` | `familyCaption()` `ErraSynthEditor.cpp:2486`；画字 `:2896`；`{"random","RND ALL"}` `ModDrag.h:198` |
| `ALL` chip | 引擎里**裸名 `random`** 的源 = **`TriggerRandom`**：**每次触键抽一个 0…1 值、整段音符保持**，**零参数** | 注册 `synth_voice_handler.cpp:115`、`new` `:185`、行为 `trigger_random.cpp:27-36` |
| 中间那个字形 | **`PerfGlyphView` 的占位字形**（"箭头插进一条线"），**不是 random 的形状、也不是曲线** | 见下（像素级证明） |

`1..4` = `random_1..random_4` = `RandomLfoModule`（参数 `style`/`stereo`/`sync_type`/`frequency`），
是"随时间连续乱走"的那种。⇒ **`ALL` 不是"四个一起调"，是第五个 random 源**
（`tabLabel()` 注释原话："one of the five random sources without being one of the four"）。

### 字形归属：像素级证明（不是"看着像"）

截图（`Clipboard_Screenshot.png`）里那个图形：

| 量 | 实测 | `PerfGlyphView::drawPlot` 的 arrow 路径预期 |
|---|---|---|
| bbox | 97 × 96 ⇒ 宽/高 **1.010** | 五个点构成 1.1h × 1.1h ⇒ **1.000** |
| 填充 | **(191, 207, 225)** | `accent 30%` 混底色 (232,236,244) = **(191, 206, 225)** |
| 描边 | **(95, 136, 180)** | `accent` 原色 = `kAccentEngine` = **(95, 136, 180)** |

三处独立吻合。（同时这也**推翻**了上一轮 `C-6` 的"不可达"判断 —— 见上。）

### 改了什么（4 文件，+88/−26）

| 文件 | 改动 |
|---|---|
| `PluginProcessor.cpp/.h` | `randomValue` 的参数从 **index 改成源名** —— 裸名 `random` 与 `random_1..4` 都能取；命名规则只留在调用方一处 |
| `ErraSynthEditor.cpp:2699` | 曲线分派 `kind == "RND" && (index > 0 \|\| source == "random")` → `RandomShapeView` |
| `Visualisers.h` `RandomShapeView` | 加"无 style"这条路：`source_`/`param_` 由 index 生成、`hasStyle()`；style 那一整块（读 style、建 ghost 图例、`setCaption`）在无 style 时**跳过**；无 style 时画一条**中性中线**（`kBody`，不是 accent —— 是网格不是读数）；tooltip 两种说法；trace 行改印**源名** |

⚠ **为什么必须给无 style 的情形补一条中线**：没有 style 就没有 ghost 图例，而改之前那格还有
占位字形；只把字形换成"什么都没有"会让 tile 在空闲时**全空** —— 而"空白图"是最容易被读成
"视图坏了"的那种假绿（也是本项目反复踩过的坑）。补的中线用的是 ENV/LFO 那格同款惯例
（`osui::kBody.withAlpha(0.35f)` 的 `drawHorizontalLine (centreY)`），并且**不是 accent 色**，
所以它在像素上不会被误读成一条读数。

### 验证（"改前" = 装机版 `D:/errasynth/ErraSynth.exe` = `58e6d6b`；探针 `_ws/_rnd_all_probe.py`）

探针用 `ERRA_SYNTH_DOCK="RND 1"` 选中该成员（RND 族第 1 个成员就是裸名 `random`）。

| 项 | 改前 | 改后 |
|---|---|---|
| `modsweep random` 行数 | **0**（`PerfGlyphView` 不发布任何东西）| **156** |
| 按住期间 `value` | —（无行）| **0.0975 恒定**（6 个采样一模一样），`live=1` |
| **按住期间帧间像素差** | — | **0（逐像素完全相同）** |
| 换一个音符 | — | 0.0975 → **0.4305**，差异只落在 x 959..1021 |
| 松手 | — | `live` 1→0，`idle` 3→18，轨迹变暗 |
| 同一时刻改前/改后 | — | 差异 17924 px（idle）/ 25409 px（按住）|

★★ **值→行映射逐像素对过账**（这条才是"它画的是真值"的硬证据）：

| 值 | 预期行（由代码几何算）| 实测行 |
|---|---|---|
| 0.0975 | 583.9 | 583.5 |
| 0.4305 | 416.0 | 415.5 |
| idle 中线 | 381 | 381–382 |
| **反推绘图区高度** | 168 逻辑 × 3.0 缩放 = **504** | **504.5** |

代码几何口径：block 218 高，`pad 4 + title 15 + tab 18 + gap 3` ⇒ curve 174，plot 再
`reduced(3.0f)` = **168 逻辑**；`EngineView` 的 `plot_ = getLocalBounds().reduced(3.0f)`
（`Visualisers.h:292`）。另：idle 那格绘图区**绿像素 = 0** ⇒ 中线确实是中性的。

⚠ 又踩了一次"判据范围"：第一版按**整块裁图**逐列统计，七张图全部 1030 列、完全一样 ——
因为**文字标签与旋钮绿弧都在裁图里**（今天上午同一类错误的第二次）。
这次的修正是三层：① 限定**绘图区**行范围；② 用 **accent 专属量（g−r）**，不用"近白"
（白是文字色）；③ 更狠的一条 —— **拿代码几何去对账**，把"线在那儿"变成"线在它该在的那一行"。

### 仍待定（等 erra 定）

那格画的是**6 秒滚动历史**，所以换音符时只有**最右端 5%** 变（新样本从右端进入），
旧音符那一段留在左边 —— 对"每音符一个值"的源，读起来是**最近几个音符的台阶**。
这是与 `random_1..4` 一致的语义（同一个 6 秒窗口）。若想要"整条线每次触键一起跳"，
那是另一种画法（等于对这个源关掉历史窗）。**先按一致的做法落，等 erra 看过再定。**

---

## ★★ 哪些 caption 放不下、会被压扁 —— 实测清单（2026-10-14）

一位用户的 UI 反馈里写着"有些字体存在拉伸情况，可以简写其内容，同时取消拉伸"。把机制和
**具体清单**都核出来了，全部是实测。

### 机制

`Label` 比自己的文字窄时，JUCE 把文字**横向压扁**，一直压到 `setMinimumHorizontalScale`
（本界面用 0.5f）。实测最坏只压到 **0.60** ⇒ 那个 0.5 **从来没被用满**。

⚠ 与它相邻的另一个机制**不是**压缩：`Graphics::drawText (…, useEllipsesIfTooBig=false)`
走的是 `GlyphArrangement::addCurtailedLineOfText`（JUCE `juce_GraphicsContext.cpp:427`），
**只截断、不压缩**。所以 pedal 上那些用 `g.drawText` 画的字（如 `BYPASSED`，
`Visualisers.h:6671`）**不在"拉伸"范围内** —— 它们会溢出/截断。

### 怎么量的（可复现）

`moddrag::traceFit`（`ModDrag.h`）在三个 cell（Knob / Choice / Switch）的 `resized()`
与 FX 模块名的 `setBounds` 之后各写一行，开关沿用 `ERRA_SYNTH_TRACE_DRAG`：

```
caption  key <param>  text <CAPTION>  w <labelWidth>  tw <textWidth>  need <tw/w>  shown <…>  min <…>  fs <size>
```

`need > 1` 就是要压缩；`shown` 是实际画出来的横向比例。两个数都是**逻辑单位**，所以结论
**与 SIZE 档位无关**（等比缩放把两者乘同一个系数，约掉）。探针 `_ws/_caption_fit_probe.py`
（每个 TAB 起一次进程，读**增量** trace）。

### 结果

| 项 | 值 |
|---|---|
| 唯一 caption | **109** 处 |
| 需要横向压缩 | **16 处（15%）** |
| 压到 0.5 下限的 | **0 处** |
| 最坏 | `OVERSAMPLING` need **1.667** ⇒ 只画到 **60%** |
| 字号 | 10.0 px × 99 处（压缩全在这里）、16.0 px × 10 处（**0 处压缩**）|

★ `buildPages()` 一次把全部页面都建了：6 次 TAB 运行的数字**完全一致**（119 行 / 109 key /
16 处），所以一份数据就是全界面。

16 处，按压缩后的实际比例升序：

| shown | text | key | 在哪 |
|---|---|---|---|
| 0.600 | OVERSAMPLING | `oversampling` | SETTINGS |
| 0.620 | RANDOM PHASE | `osc_{1,2,3}_random_phase` | OSC |
| 0.630 | SPECTROGRAM | `view_spectrogram` | SETTINGS |
| 0.650 | FRAME SPREAD | `osc_{1,2,3}_frame_spread` | OSC |
| 0.672 | CHAIN ORDER | `effect_chain_order` | SETTINGS |
| 0.760 | WAVE FRAME | `osc_{1,2,3}_wave_frame` | OSC |
| 0.775 | PER MINUTE | `beats_per_minute` | SETTINGS |
| 0.865 | KEYTRK TRANS | `lfo_1_keytrack_transpose` | **LFO（用户红框那格）** |
| 0.915 | SMOOTH TIME | `lfo_1_smooth_time` | **LFO（用户红框那格）** |
| 0.952 | KEYTRK TUNE | `lfo_1_keytrack_tune` | **LFO（用户红框那格）** |

★ 用户红框圈的就是 LFO 1 那格 —— 它**恰好命中 3 处**，与反馈完全对上。

### 覆盖边界（说清楚，别当成"全 UI 都测了"）

| 对象 | 状态 |
|---|---|
| 三类 cell 的 caption（99 个参数）+ FX 卡片模块名（10 个）| ✅ 实测 |
| FX 详情带的其他 pedal | ✅ **不需要实测**：band 固定 **11 列**（按最宽的 compressor 定，`FxPedals.h:1272-1276`），988 宽 ⇒ 每格 ≥ 90；实测 `distortion_drive` w = **96**。而全 UI 最长的 caption 文本只有 **67.7**（`RANDOM PHASE`）⇒ **结构上不可能压缩** |
| `g.drawText` 直接绘制的文字 | ⛔ 不属于"拉伸"（见上，只截断）；**未测** |

### 可复用判据

- **把"感觉挤"变成清单**：在 `resized()` 里报 `textWidth / labelWidth`，不要靠截图目测。
- ⚠ **读 trace 必须取增量**：文件是 append 的、Windows 复用 pid、被占用时删不掉 ⇒ 第一版探针
  把 OSC 的 caption 读成了"AI 页也有"。改成"运行前后比对文件长度"即可
  （`_caption_fit_probe.py` 的 `snapshot()` / `appended()`）。
- ⚠ **"要压缩"与"压到下限"是两件事**：本例 16 处要压缩、**0 处**压到 0.5
  ⇒ **调高 `minimumHorizontalScale` 解决不了问题**，只会把那 16 处从"变窄"变成"截断/省略号"。
  **正解是缩短文案** —— 用户自己说的就是这句。
- 顺带：想重测（例如 P1 改完文案之后），跑 `_ws/_caption_fit_probe.py` 即可；期望是
  "需要压缩 0 处"。

### ✅ 已修（2026-10-14，`7126414`）—— 10 条文案缩短，需要压缩归零

做法：**不动共享词表**（`abbreviateWord`）。这 10 条的词根（random / phase / frame /
spread / order / minute / smooth）还散在十多个**本来放得下**的 caption 里，改词表会波及它们。
所以改在 `shortParamName`（`Source/ui/ControlCells.h`）最前面加一张**逐参数 `endsWith` 覆盖表**，
10 条各钉一行（`endsWith` 自动带上 `osc_{1,2,3}_` / `lfo_{1..8}_` / `sample_` 的副本）。

| 参数（后缀） | 旧 caption | 新 caption |
|---|---|---|
| `oversampling` | OVERSAMPLING | **OVSMPL** |
| `spectrogram`（`view_`）| SPECTROGRAM | **SPECTR** |
| `chain_order`（`effect_`）| CHAIN ORDER | **CHAIN** |
| `beats_per_minute` | PER MINUTE | **PER MIN** |
| `random_phase`（`osc_{1,2,3}_` / `sample_`）| RANDOM PHASE | **RND PHS** |
| `frame_spread`（`osc_{1,2,3}_`）| FRAME SPREAD | **SPREAD** |
| `wave_frame`（`osc_{1,2,3}_`）| WAVE FRAME | **FRAME** |
| `keytrack_transpose`（`lfo_{1..8}_`）| KEYTRK TRANS | **KTRK TRANS** |
| `keytrack_tune`（`lfo_{1..8}_`）| KEYTRK TUNE | **KTRK TUNE** |
| `smooth_time`（`lfo_{1..8}_`）| SMOOTH TIME | **SMTH TIME** |

**验收**（判据全落在二进制 / 实数上，不是"看着变短了"）：

| 判据 | 结果 |
|---|---|
| 三二进制搜新字面量（`_ws/_capfit_strcheck.py`）| `OVSMPL` / `KTRK TRANS` / `KTRK TUNE` / `SMTH TIME` / `RND PHS` / `PER MIN` —— **各 1 次 × 3 个二进制** |
| 三二进制搜旧字面量 | `OVERSAMPLING` / `SPECTROGRAM` / `CHAIN ORDER` / `KEYTRK TRANS` / `KEYTRK TUNE` / `SMOOTH TIME` / `RANDOM PHASE` —— **全 0** |
| 重跑 `_ws/_caption_fit_probe.py` | **7/7 TAB 全是"需要压缩 0 处"**（旧：109 中 16 处）；最坏 need **0.969**（`KTRK TRANS`，旧 1.155）|
| `scripts/_acceptance.py` | `ACCEPTANCE: PASS (3/3) controls=850 engineParams=872 version=0.4.0` |

实测新 `need`：`CHAIN` 0.679 · `FRAME` 0.672 · `SPREAD` 0.797 · `SPECTR` 0.808 · `OVSMPL` 0.855 ·
`SMTH TIME` 0.861 · `KTRK TUNE` 0.864 · `PER MIN` 0.883 · `RND PHS` 0.902 · `KTRK TRANS` 0.969。

**★ 新判据（可复用）：改文案前先离线外推宽度，别靠多轮构建试错** ——
`_ws/_capfit_forecast.py`：拿 `caption_fit.json` 的实测 `(text, tw)` 对，用 PIL 载同族字体
（segoeui）量宽，取**中位数比值** `k = tw_measured / tw_offline` 做校准（本次 k = 0.942），
再预测 `need' = k · w_offline(新文本) / w`。预测 vs 实测：10 条误差 ≤ 0.03
（最紧 `KTRK TRANS` 预测 0.942 / 实测 0.969）。
⚠ 校准**必须取中位数**：同族字体不是等比的，`tw/tw_offline` 的 p10–p90 展宽有 **13.8%**，
拿单点或均值拟合会偏出判据。

**⚠ 前提检查（本次真做了，不做会白改一轮）：caption 未必都来自 `shortParamName`** ——
`KnobCell::setCaptionFollowsEnum`（`ControlCells.h:279`）会把 caption 换成**枚举值文本**，
那种 caption 改 `shortParamName` **无效**。本次这 10 条走的是 `shortParamName`，是**查过**才动的
（全仓库只有 `ModuleTrain.h:2240` 一处用 followsEnum）。任何"按参数名缩 caption"的改动，
动手前先 `grep setCaptionFollowsEnum` + `grep "<参数 id>"` 确认 caption 的来源。

## ★ 字号盘点 —— 为"字体控制 3–4 种、同级同一种"做的判据（2026-10-14）

用户反馈第 2 条要"字体种类控制在 3–4 种、同级用同一种"。先量清现状（**只查，未改**）。

### 范围界定（别把官方 UI 算进来）

`juce::FontOptions (<数字>)` 全仓库 **29 处**，其中 **5 处属于 vital 官方 UI**（`Source/PluginEditor.cpp`
2 处、`Source/ErraSynthLookAndFeel.h` 3 处）。**自研 UI 的范围 = 24 处 / 10 个文件**。下面只算这 24 处。

### 现状 A：两个命名接口（`ErraSynthTheme.h`），各自档位比接口本身还多

| 接口 | 在用档位 | 调用次数 |
|---|---|---|
| `labelFont(n)` | **11 档**：8.5 / 9.0 / 9.5 / **10.0** / 10.5 / 11.0 / 11.5 / 12.0 / 13.0 / 15.5 / 16.0 | 102 |
| `valueFont(n)` | **7 档**：10.0 / 10.5 / 11.0 / 11.5 / 12.0 / 12.5 / 13.0 | 23 |

`labelFont` 的分布（降序）：**10.0 ×24** · 9.5 ×15 · 9.0 ×15 · 10.5 ×14 · 11.0 ×9 · 12.0 ×7 ·
11.5 ×7 · 13.0 ×6 · 8.5 ×3 · 16.0 ×1 · 15.5 ×1。
`valueFont`：11.0 ×8 · 12.5 ×4 · 13.0 ×3 · 10.5 ×3 · 11.5 ×2 · 10.0 ×2 · 12.0 ×1。

### 现状 B：24 处绕过接口的硬编码（逐处用途）

| 文件:行 | 字号 | 画的是什么 |
|---|---|---|
| `visualisers/Visualisers.h:337` | 9.0 bold | 视图 caption（左上角那行）|
| `visualisers/Visualisers.h:2984` | 9.0 bold | 视图 caption（`captionText()`）|
| `visualisers/Visualisers.h:8412` | 8.0 bold | 卡片里的名字（topLeft）|
| `SubTabs.h:94` / `:126` | 10.5（选中加粗）| 子页签文字 |
| `SampleZoneOverlay.h:1884` | 12.0 bold | `ZONE MAP` 带标题 |
| `SampleZoneOverlay.h:1978` | 11.5 bold | strip 标题 |
| `RemapCurvePanel.h:176` | 9.5 bold | `MOD REMAP n` 标题 |
| `ParamPanel.h:497` / `:540` | 11.5 bold | 面板标题（neu / flat 两条路径）|
| `ModuleTrain.h:1560` | 8.0 bold | 括号 caption（如 `PITCH`）|
| `ModDock.h:251` | 10.0（选中加粗）| dock 源 chip 名 |
| `ModDock.h:334` | 9.5 bold | dock 块标题 |
| `ErraSynthEditor.cpp:3041` | 10.0 bold | 族 caption（如 `OSC 1`）|
| `AiPage.h:579` / `:581` | 15.0（bold / plain）| AI 卡片正文（`Kind::ai`）|
| `AiPage.h:583` | 12.5 | note 行 |
| `AiPage.h:584` | 13.5 | error 行 |
| `AiPage.h:616` | 10.5 | 工具行 label |
| `AiPage.h:618` | 11.0 | 工具行 body |
| `AiPage.h:634` / `:638` | 11.5 | 工具名 |
| `AiPage.h:643` | 10.5 | 耗时小字 |
| `AiPage.h:652` | 11.5 | 状态文本 |

⇒ 硬编码落点：8.0 / 9.0 / 9.5 / 10.0 / 10.5 / 11.0 / 11.5 / 12.0 / 12.5 / 13.5 / 15.0（**11 档**）。
其中 **`AiPage.h` 一个文件占 10 处**，是最大的一块。

### ★★ 收敛前必须知道的一条硬约束

**`cell` 的 caption 全部走 `labelFont (10.0f)`**（`ControlCells.h` 四处）。而 `10.0` 恰好是
`labelFont` 用得最多的一档（24 次）。

⇒ **任何把 `10.0` 并掉或改动的方案，都会改变每一条 caption 的字宽** ⇒ 刚刚归零的
caption fit（109+14 处，最坏 need **0.969**）**必须整个重跑**。这是选档位时的第一约束：
**要么把 10.0 保留为其中一档，要么接受重跑一遍 caption 探针。**

### 候选与影响（**待 erra 定，未改**）

| 候选 5 档 | 会吸收 | 代价 |
|---|---|---|
| **{8 · 9 · 10 · 11.5 · 16}** | 8.5→8、9.5→9 或 10、10.5→10、11.0→11.5、12.0/12.5/13.0/13.5→11.5 或 16 | **10.0 保住** ⇒ caption 判据不动；但 12–13.5 那批要往上或往下走，观感变 |
| **{8 · 9 · 10.5 · 11.5 · 16}** | 8.5→8、9.0/9.5→9、10.0→10.5、11.0→11.5、12–13.5→11.5 或 16 | ⚠ **24 处 caption 从 10.0 变 10.5** ⇒ caption fit 必须重跑 |
| **{8 · 9 · 10.5 · 11.5 · 13 · 16}**（6 档）| 同上 | 多留一档给 AI 卡片那批大字；仍要重跑 caption fit |

⚠ 另：**字号收敛本身也会动观感**（字宽变了 ⇒ 换行/居中位置都在动），与 P1-③ 一样需要
「冻结新参考帧 + 逐改动 A/B」，不能一次改完再看。

### ✅ 已落（2026-10-14，`50e2a98` + `800613e`）—— 定了 B-5：`{9 · 10 · 11.5 · 13 · 16}`

**机制（一处可回退）**：`ErraSynthTheme.h` 里定义 5 档常量 + `snapFontSize()`，`labelFont` / `valueFont`
的返回**先吸附再建 Font** ⇒ 约 150 个调用点**一行不改**，视觉已经是 5 档。

```cpp
constexpr float kFontTiny = 9.0f;  kFontCaption = 10.0f;  kFontTitle = 11.5f;
constexpr float kFontEmphasis = 13.0f;  kFontDisplay = 16.0f;

inline float snapFontSize (float size)
{
    if (size <  9.75f) return metrics::kFontTiny;       // 8.0 8.5 9.0 9.5
    if (size < 10.75f) return metrics::kFontCaption;    // 10.0 10.5
    if (size < 11.75f) return metrics::kFontTitle;      // 11.0 11.5
    if (size < 14.25f) return metrics::kFontEmphasis;   // 12.0 12.5 13.0 13.5
    return metrics::kFontDisplay;                       // 15.0 15.5 16.0
}
```

★ **区间边界是照"用途"划的，不是照距离**：`12.0` 离 `11.5` 更近，但它和 `13.0` 同属"强调"层，
所以往上走。纯就近取值会把 12.0 归到标题层。

**另外收编 24 处绕过接口的硬编码**（`juce::FontOptions (<数字>)`）⇒ 现在 `Source/ui/` 下**一个
裸数字字号都不剩**（`grep "FontOptions *([0-9]"` 为空）。值变化的：8.0/8.5/9.5→9、10.5→10、
11.0→11.5、12.0/12.5/13.5→13、15.0/15.5→16；11.5 与 13.0 只是换成常量名。

**验收**：

| 判据 | 结果 |
|---|---|
| **caption fit 回归**（最强） | 123 处仍 **0 处需要压缩**；字号分布仍是 **16.0×10 + 10.0×113** ⇒ **与改前逐字一致**（`10.0` 保住了，caption 完全没被波及）|
| A/B 逐像素（`_ws/_font_ab_diff.py`，1593×1093）| OSC **0.30%** · AI **0.36%** · MODULES **0.92%**；差异**只落在 7–11 个行带**上（噪声会散布）⇒ 是真实变化而非渲染抖动 |
| 变化最集中的地方 | AI 卡片正文带（`15.0→16.0`）单带 **3297 px**；MODULES 主区四带合计 **10849 px**（`9.0/9.5/12.0` 三个档一起动）|

⚠ **两条申报**：
1. **A/B 不纯**：`before_*` 抓的是 `8b5a7d8` 的构建，`after_*` 是 `800613e` —— 中间夹了另一条线的
   `cb38025`（control port diagnostics / SETTINGS 页导出）。所以差分行带里 **y 54–81 那 576px（三页相同）
   很可能不是字号造成的**，是常驻区。要纯 A/B 得在 `cb38025` 上重抓一次基线。
2. **包是并发生成的**：`pack-release.sh` 报 `REFUSING to overwrite existing release folder`
   —— 另一条线在 01:54 已用**同一个 HEAD** 打了包（`releases/ErraSynth_v0.4.0_800613e_2026-10-14`，
   另有 `ErraSynth_Setup_v0.4.0_800613e.exe`）。**已核对包内 VST3 的 md5 与我的构建树完全一致**
   （`6f8b21d38c9a9d…`）⇒ 那个包**就是**含本次改动的构建，不需要重打。保护机制按设计生效。

---

## P1-③ 间距盘点（2026-10-14，**只读，未改动任何代码**）

探针：`_ws/_gap_inventory.py` → `_ws/_gap_inventory.txt`（可重跑）。

### ① 规模：**352 行**带数字实参的边距调用 / 20 个文件

口径 = `reduced(a[,b])` / `removeFrom*` / `withTrimmed*` 里**带数字实参**的行（整行注释已排除）。
其中 **206 处**的值 ≤12 = 真正的"间距"；其余 ~146 行是大数字 —— 那些是**几何尺寸分配**
（如 `close_.setBounds (foot.removeFromRight (78)…)` 给某块内容留宽），**不属于间距**。

★ **间距的表达 87% 是裸数字**：常量层只有 **31 处 / 11 个常量**，其余全是字面量。

| 文件 | 处 | 文件 | 处 |
|---|---|---|---|
| `ErraSynthEditor.cpp` | **69** | `SubTabs.h` / `ParamPanel.h` | 7 / 7 |
| `AiPage.h` | **48** | `ControlCells.h` | 6 |
| `SkinDesigner.h` | **42** | `ControlWidgets.h` / `NeuKeyboard.h` | 4 / 6 |
| `UserModulesPage.h` | **33** | `ImportReportPanel.h` | 6 |
| `Visualisers.h` | **29** | `ModDock.h` | 5 |
| `SampleZoneOverlay.h` / `WavetableEditorPage.h` | 22 / 22 | `RemapCurvePanel.h` | 3 |
| `FxPedals.h` / `ModuleTrain.h` | 15 / 15 | `ModDrag.h` / `ValueBubble.h` | 1 / 1 |
| `RecordingPage.h` | 11 | | |

### ② 数值谱：**13 个不同的值**，但只有 7 个是"间距"

| 值 | 处数 | 实际角色 | 进三级？ |
|---|---|---|---|
| **0** | 36 | **贴合**（`reduced(x,0)` 的水平 0、`reduced(2,0)`）| ❌ 不是间距 |
| **1** | 19 | **描边内缩**（`reduced(1)` 让边框不被盖住）| ❌ 不是间距 |
| 2 | 29 | 微间距（cell 内、相邻控件）| ✅ |
| 3 | 24 | 紧凑间距（行内、子页签）| ✅ |
| 4 | 14 | 块内间距 | ✅ |
| 5 | 3 | — | ✅ |
| **6** | **38** | 容器内边距 / 行间距（**最大宗**）| ✅ |
| 7 | 5 | — | ✅ |
| 8 | 17 | 卡片内边距 | ✅ |
| 9 · 10 · 11 · 12 | 21 | **局部几何**（卡片自定义缩进，如 `card_.reduced(14,10)`）| ❌ 局部 |

⇒ **三级化的战场 = 2/3/4/5/6/7/8 —— 7 个值 / 130 处**。
0/1 的 55 处表达"贴合"（吞并它们会把描边挤没），9–12 的 21 处是局部几何。**这两类不该被三级收编。**

### ③ "同级不统一"的三处硬证据（反馈第 3 条的直接命中）

**(a) 同名不同值** —— 同一个名字，两个值：

| 名字 | 主题里的值 | 被遮蔽处 | 局部值 |
|---|---|---|---|
| `kViewGap` | 3 | `FxPedals.h:1312` | **6** |
| `kCellPad` | 4 | `UserModulesPage.h:1484` | **5** |

**(b) 页面外沿：9 个页面 9 组值（跨 8 倍）** ← **"过窄"的样本全部在这里**

| 页面 / 容器 | 外沿 (h, v) | 形式 |
|---|---|---|
| `ModuleTrain` 列容器 | **2, 1** · 3, 0 | 裸字面量 ← **最窄** |
| `FxPedals` 条带（描边）| 1 | 裸字面量 |
| `AiPage` | 8 | 裸字面量 |
| `FxPedals` strip | 8, 6 | 裸字面量 |
| `RecordingPage` | 8, 6 | **局部常量** `kPagePadX/Y` |
| `UserModulesPage` | 10, 6 · 8, 6 | 裸字面量 |
| `Visualisers` | 9, 7 | 裸字面量 |
| `SkinDesigner` | 10 | 裸字面量 |
| `ImportReportPanel` | **16, 12** | **局部常量** `kCardPadX/Y` |

⇒ 有人**已经在自己文件里**用局部常量统一过（RecordingPage / UserModulesPage / ImportReportPanel）
—— 说明这个诉求是共识，只是缺一层全局的落点。

**(c) 11 个常量本身也落在 5 个值上**：2（`kDockDimGap`）· 3（`kDockBlockTabGap`/`kDockChipGap`/`kViewGap`）·
4（`kCellPad`/`kDockBlockPad`/`kDockBlockGap`）· 5（`kDockGap`/`kSubTabGap`）· 6（`kPanelGap`/`kDockPad`）

### ④ 竖向零和预算（★ 核心约束）

`kHeight = bar 34 + tabs 24 + page 311 + dock 256 + kb 76 = 701`

**dock 的 256 里有 29px 是间距**（8 个槽，全部来自常量）：
```
kDockBlockH = 块pad 4 + title 15 + tabs 18 + tabGap 3 + curve 78 + blockGap 4
            + main 56 + dimGap 2 + dim 34 + 块pad 4 = 218
kDockHeight = 块pad 4 + 218 + blockGap 4 + chips 26 + 块pad 4 = 256
      间距槽 = (4+3+4+2+4) 块内 + (4+4+4) 块外 = 29
```

**page 的 311 里有 ≥20px 是间距**（OSC train 最密）：
```
name 26 + gap 3+4 + pad 2+2 + picture 123 + gap 3 + chips 24 + gap 3
+ secondary 38 + gap 3 + primary 46 = 314      ← 已 > 311，靠滚动兜底
      间距槽 = 3+4+2+2+3+3+3 = 20
```

⇒ ★ **一级间距 +1px ⇒ dock 段 +8px（槽位 8 个）、page 段 +7px ⇒ 窗口 701 → 716**。
"放宽间距"的真实代价是**窗口变高**，不是零和 —— 因为两段高度都由内容决定。
⚠ 但 page 段 311 vs 需求 314 **本身已矛盾** ⇒ page 侧多出来的间距会被滚动条吞掉，
观感上不会"更松"，只会多一根滚动条。**动 page 侧的间距要连 `kPageHeight` 一起谈。**

### ⑤ 三级候选（**待 erra 定，未改**）

前提：**0/1（贴合）与 9–12（局部几何）不进三级**，三级只收编节奏类的 130 处。

| 方案 | 三档 | 吸收 | 代价 |
|---|---|---|---|
| **A 统一不放大** | `{2 · 4 · 6}` | 3→2 · 5→4 · 7/8→6 | **变紧** ~21 个槽位像素 ⇒ 与"过窄"相反；零布局风险 |
| **B 统一 + 放宽①** | `{3 · 5 · 8}` | 2→3 · 4→5 · 6/7→8 | dock ≈ +13px、page ≈ +13px ⇒ **窗口 701→727**；page 侧出滚动条 |
| **C 分级放宽（推荐）** | `{2 · 4 · 8}`，**只放外沿** | 内层保持 2/4，把**页面外沿**从 1~16 统一提到 8 | ★ 直击"过窄"：`ModuleTrain` 的 2,1 → 8,6；代价只落在几个页面容器，**dock 完全不动 ⇒ 窗口高不变** |

**为什么推荐 C**：用户两句诉求是"**过窄**"+"**不统一**"，而**过窄的样本全部落在页面外沿**
（2/1、3/0），不是块内。C 用最小改动面同时关掉两句，且**不碰 dock**（零和最紧的地方）。

### ⑥ 工程化：分三阶段，每阶段独立可验收

| 阶段 | 做什么 | 改动面 | 风险 | 判据 |
|---|---|---|---|---|
| **1** | 常量层 11 → 3（`kGapTight / kGapNormal / kGapLoose`），旧名留别名 | 31 处 + 定义 | **极低**（等价替换）| 字符串（新名进二进制）+ 逐像素零差 |
| **2** | 把 130 处节奏类字面量换成新常量（**逐处判定语义**）| ~130 处 / 20 文件 | 中（要逐处看它到底是 gap 还是 size）| 逐像素零差 |
| **3** | 调值（按选定方案放宽）| 常量定义处 | **高**（动观感）| 冻结参考帧 + 逐改动 A/B |

★ **阶段 1 可单独发布**：纯等价重命名 + 让两处"同名不同值"消失，**观感零变化**。

### ⑦ 风险与判据

- **会动 flat 的逐像素观感** ⇒ 参考帧 `_ws/shots_skin/_r_osc_3way.png` / `_m_popup_pair.png` /
  `_ws/shots_dock/pair_fx_band.png`；按"元素特征"对齐（非等比缩放时用颜色 mask 定位）。
- **阶段 1/2 用字符串 + 逐像素零差**；**阶段 3 只能用逐像素 A/B**（没有特征串可数）。
- ⚠ **判据纪律**：不是每一行都该三级化。判据是"它表达的是**两个元素之间的空隙**，
  还是**某个元素自己的尺寸**" —— 后者（146 行大数字）必须原样保留。

### ⑧ ✅ 已落：方案 C（2026-10-14，`2170760`，10 文件 +56/−26）

**改的是什么**：只动"容器与它内部内容之间"那一层，即**外沿**。新增两个常量：

```cpp
constexpr int kPageEdgeX = 8;   // 横向
constexpr int kPageEdgeY = 6;   // 竖向
```

★ **为什么必须分两个数、不能是一个**：**宽度有余、高度零和**。页面恒 1060 宽，横向内缩
可以按眼睛定；而 `kPageHeight 311` 已被最密的 OSC train 顶满（算式要 314，靠滚动兜底），
竖向每 1px 都是从一行旋钮里扣的 ⇒ 取 6 而不是 8。

**逐处**：

| 文件 | 改前 | 改后 |
|---|---|---|
| `ModuleTrain.h` 列容器 | `(2, 1)` | `(8, 6)` ← 最窄的一处 |
| `ModuleTrain.h` train 三处同基坐标 | `(3, 0)` | `(8, 0)` ⚠ **三处必须一起改**（同一个坐标系，注释里早写明"两套坐标差一个 header 高"是踩过的坑）|
| `RecordingPage.h` | `(kPagePadX 8, kPagePadY 6)` | 新常量，**局部常量删掉** |
| `UserModulesPage.h` 页面 / 卡片 ×2 | `(10,6)` · `(8,4)` · `(8,6)` | 新常量，**局部常量删掉** |
| `ImportReportPanel.h` 卡片 | `(16, 12)` | `(8, 6)` ← 最宽的一处 |
| `Visualisers.h` | `(9, 7)` | 新常量 |
| `FxPedals.h` / `AiPage.h` / `SkinDesigner.h` | `(8,6)` · `(8)` · `(10)` | 新常量 |
| `ErraSynthEditor.cpp` PresetBar | `(7, 5)` | 新常量 |

⇒ **顺手消掉 3 组局部常量**（`kPagePadX/Y`、`kCardPadX/Y` ×2）—— 那是"同一件事各文件
自己定"的物证，现在只剩主题里一处。

**验收（判据落在实数上）**：

| 判据 | 结果 |
|---|---|
| **内容左缘位移**（`_ws/_p13_edge_measure.py`，同页底色做基准）| OSC **6→13（+7）** = +4.7 逻辑 ≈ **5**，与 `3→8` 一致 ✓ · MODULES **18→15（−3）** = −2 逻辑，与 `10→8` 一致 ✓ · AI **0** ✓ · REC **0** ✓ ⇒ 方向与幅度**逐页对上代码** |
| **caption fit 回归** | 123 处全部仍**需压缩 0 处**；最坏 need **0.969 → 0.99**（微升，正是 train 变窄的证据）|
| **有没有元素被挤出页面** | OSC 页底的 `ENVELOPES` 行**逐像素相同**（都是 64 个暗像素 @y634）⇒ 无裁切、无新增滚动条 ✓ |
| 目视对照（`_ws/shots_fx/p13_OSC_*.png` 上下叠图）| 列整体右移、构图完整、无重叠 |

⚠ **判据教训**：OSC 的逐像素差异率是 **10.44%** —— 看着像"改了很多"，其实只是**一次 5px
平移让整幅图重新落像素**。差异率回答不了"改了多少"；要回答"外沿动了几像素"只能量
**特征边缘的位置**。已进技能 6.178。

**⚠ 一个必须申报的代价**：`ModuleTrain` 列的竖向 padding `1→6` ⇒ 列内内容下移约 5 逻辑 px。
实测底部那一行没有位移（被弹性的波形图吸收掉了），但**观感上"图变矮了一点"**。
要退回竖向，只改 `ModuleTrain.h:1221` 一处即可（那是唯一的竖向加码点）。

**桌上剩下的（C 没覆盖）**：C 的立场是"内层保持 2/4"，所以**"同容器内元素之间"那一层
（130 处 / 2·3·4·5·6·7·8）一个字没动**。要继续走，就是上面的**阶段 1（常量层 11→3）
+ 阶段 2（130 处换常量）** —— 两步都是等价重命名、观感零变化，可单独发。

### ⑨ ✅ 收口：间隔命名化 + 竖向退回（2026-10-14，`c9fe2b6`，9 文件 +122/−84）

**改前先纠正自己**：⑧ 里我把"阶段 1（常量层 11→3）"写成"等价重命名"——**不严谨**。
那 11 个常量的值落在 **5 个数**上（2·3·4·5·6），**真收成 3 档必然改值、也就必然动观感**。
所以这一步只做**命名化**，不做三级化。

#### 1. 82 处裸数字 → 9 个常量，**值一个没动**

新增 `kGapHair 2 / kGapChip 3 / kGap 4 / kGapRow 6 / kGapRowWide 7 / kGapGroup 8 /
kGapField 10 / kGapSection 12 / kGapBand 14`（`ErraSynthTheme.h`，注释里写明了
"这是一套**尺度**不是九个角色"）。

★ **判据边界（这一步真正的技术内容）**：只有 **return 值被丢掉**的
`removeFromXxx` 才是间隔 ——

| 形态 | 是什么 | 数 | 处理 |
|---|---|---|---|
| `X.removeFromLeft (6);`（整行只有它） | **元素之间** | **82** | ✅ 命名 |
| `setBounds (X.removeFromLeft (80))` | 那个元素自己的**宽度** | 98 | ❌ 一处没动 |

把第二种叫 gap，下一个人改常量就会**悄悄改掉一列的版式**。
分类器 `_ws/_spacing_classify.py`，替换器 `_ws/_spacing_rewrite.py`
（**file + 行号 + 期望子串三元断言，对不上就报错**；dry-run 82/82，残留 0）。

⚠ 收尾时 `Source/ui/` 下**独立语句式的裸数字 spacer = 0**；`reduced()` 一层没动
（它是"容器与内容之间"，不是"元素之间"）。

#### 2. `ModuleTrain` 列的竖向内缩 `6 → 1`

⑧ 申报的那个代价（列高由 train 固定 ⇒ 竖向多出的 5px 从波形图里扣 ⇒ "图矮了"）
按 erra 的决定撤回，只保留横向：`reduced (kPageEdgeX, 1)`，注释里写明这一处
为什么与 `kPageEdgeY` 不同。

#### 验收（两个判据各管一件事）

| 判据 | 结果 |
|---|---|
| **逐像素零差**（`2170760` vs `c9fe2b6`）| MODULES/AI/REC 各 **170 px** —— 但**同构建抓两遍的噪声底 = 135 px、同一角落**（x 1513..1574 = 控制端口读数 `control :<port>` + 窗口按钮，每次启动端口都不同）⇒ **实质逐像素相同**，命名化确实没动观感 |
| **竖向** | OSC 的 caption 行 y：`416`（改前）→ `423`（⑧）→ **`416`**（现在）⇒ **完全退回** |
| **横向** | OSC 左缘 `6 → 13`（**+7**）⇒ 保留 |
| **caption fit** | 123 处 **0 处需压缩**，最坏 need **0.99**（与 ⑧ 一致 ⇒ 横向没变，自洽）|
| `scripts/_acceptance.py` | `PASS (3/3) controls=850 engineParams=872 version=0.4.0` |
| 三目标 | exit=0，零错误 |

#### ⚠ 并发申报（本轮踩到的新形态）

**共享构建树会在"你构建"与"你打包"之间被别人重建**：

| 时刻 | 事件 |
|---|---|
| 22:37:58–22:38:41 | 我在 `C:/osb` 构建 `c9fe2b6` |
| 22:41 前后 | **另一条线重建 `C:/osb`**（同一 commit）⇒ 二进制 `687e54f23bcc` |
| 22:42:11 | 他们打出**干净包** `releases/ErraSynth_v0.4.0_c9fe2b6_2026-10-14`（+ `ErraSynth_Setup_*.exe`）|
| 22:44:13 | 他们改 `Source/ui/Visualisers.h`（+140/−18，**未提交**）|
| 22:44:29 | 我打包 ⇒ 树里还是 `687e…`（**不含**他们的改动 ✓），但因 Source 脏 ⇒ 标签 **`_dirty`** |
| 22:45:06 | 他们**再建** `C:/osb` ⇒ 现在是 `a454e18afdf4`（含他们的在途改动）|

⇒ 三条结论：

1. **包是对的**：`687e54f23bcc` = 我那个 commit 的构建，`D:/errasynth` 与
   `Common/VST3` 两个目的地也是它 ⇒ **装的就是这一版**。
2. **我那个 `_dirty` 包是干净包的字节级重复**（两者 md5 同为 `687e…`、目录清单相同），
   名字有误导 —— 建议删掉，只留干净包 + Setup exe。
3. **现在别 sync**：`C:/osb` 里是别人的 `a454…`，sync 会把别人的在途改动装上。
   （本轮 sync 报 `MISMATCH` 正因如此，且**零写入** —— 目的地仍是 `687e…` ✓）

★ **可复用的判据**：`_dirty` 标签只反映 **git 工作树**，**不反映二进制**；
"我装的是哪一版"只能拿**目的地的 md5** 去和包/构建树比。这条进技能。

---

## ★★ 2026-10-14 OSC 列的 3D 堆叠：帧轴和它下面那条帧条**反向**（`3c84e86`）

用户报告：**osc 列底部的拖动方向和图示（3D 视图）是反的**。这是真问题，且根因不在
帧条上 —— **反的是图**。

### 实测（`_ws/_osc3d_probe.py` + `_ws/_osc3d_measure.py`，**同一次启动、同一列**）

一次启动里把 OSC 1 切 3D（`set osc_1_view_2d 0`）、导入一张 9 帧表
（`_ws/_kf3.errasynth`）、再把帧写到 0 / 4 / 8 各抓一张，用**中间那帧做仲裁**把
"动过的像素"切成三堆（属于 frame 0 / 属于 frame 8 / 读数文字）：

| 区域 | frame 0 | frame 8 |
|---|---|---|
| 3D 图里的高亮线（y 256..316）| x 中心 **319**（右）| x 中心 **89**（左）|
| 底部帧条的手柄（y 378..392）| x 中心 **33**（左）| x 中心 **375**（右）|

⇒ 同一列上两个控件**指向相反**。帧条是常规的"左 = 第 0 帧"，拖它向右时图里的高亮
向左跑 —— 正是用户说的"反的"。

### 根因

`WaveView::drawWave3d`（`Source/ui/Visualisers.h`）里帧轴取了负号：

```cpp
const float frameRangeX = -std::sin (horizontal) * drawWidth;   // ← 帧号增大往左
const float frameRangeY = -frameRangeX * std::sin (vertical);
```

而同一段注释早就写着「frame 0 … **sits at the left** where the frame axis starts」——
**代码和它自己的注释不一致**。Vital 的 `setDimensionValues()` 里
`frame_range_x_ = -sinf(horizontal_angle_)`，在它的默认角 `-0.28` 下是**正**的
（帧往右退），所以负号这一步是抄岔了，不是设计。

### 改法：只镜像帧轴（`3c84e86`，+29/−16，一个文件）

```cpp
const float frameRangeX =  std::sin (horizontal) * drawWidth;   // + = 往右
const float frameRangeY =  frameRangeX * std::sin (vertical);
```

y 那一项改成**与波轴同一条规则**（各自 x 乘 `sin(vertical)`），所以：

- 整个外接框 **0.016..0.984**、竖向位置 `startY`、波轴倾斜、深度淡出、
  "frame 0 = 最亮 = 画在最后" 全部**没变**，只是沿帧轴镜像；
- 帧条、`scrubTo()` 的鼠标映射、2D/SP 两支、拖放三带**一行没动**。

### 验收

| 判据 | 结果 |
|---|---|
| 高亮 x 区间 | frame 0 `265..373 → 35..143`、frame 8 `35..143 → 265..373` —— **精确互换**（89.1 vs 89.4 / 319.5 vs 319.3）|
| 帧条手柄 | `33 / 375` **没动** ⇒ 两者现在**同向** |
| 堆叠竖边格点 | before/after 都在 `90,118,147,176,204,233,262,291,320`（步长 28.75）⇒ **没改版式** |
| 阶梯剖面（9 根格点柱的顶端 y）| before `258→285` 递增、after `285→258` 递减，步长同为 3–4px ⇒ **逐列精确镜像** |
| `scripts/_acceptance.py` | `PASS (3/3) controls=850 engineParams=872 version=0.4.0` |
| 观感 | `_ws/shots_osc3d/_ab_3d.png`（before/after）、`_cmp_same_frame.png` |

### ★ 两条判据教训（进技能）

1. **仲裁分类的标签会写反**：一个像素只在**一帧**里是高亮，另两帧都是底色 ⇒
   "中间那帧和第一帧一致"意味着**两者都是底色** ⇒ 那个像素属于**最后**那一帧。
   我第一版把它读成"属于第一帧"，于是把方向报成了**正好相反**。
2. **同列两个控件方向不一致时，测的必须是"同一块区域里的两个东西"**（这里是
   图里的高亮线和帧条的手柄），而且**两者都得从像素里量出来**，不能拿一个量、
   另一个按代码推 —— 否则"到底谁反了"就变成主观判断。

### 顺带：与另一条线**共用同一个文件**时怎么只提交自己的改动

`Visualisers.h` 当时同时压着别线的在途改动（SampleView，~4400 行），
`git commit -- <path>` 会把他们的半成品一起提交。做法是
`_ws/_stage_my_hunks.py --path … --below 2000 --apply`：按 `@@ -<n>` 的行号把
**自己那几段 hunks** 过滤成补丁，`git apply --cached --recount` 只打进索引，
`git commit`（不带 pathspec）只提交索引 ⇒ 对方的改动原地不动、继续未提交。
（本轮它 3 分钟后自己提交了，所以最后没踩到，但手法留下来了。）


## ★★ 2026-10-14 FX 条带：拖动换序后点击打开的是**别的**模块（`9d68d9e`）

**症状**（用户报）：把 FX 模块拖到新位置后，点击某个模块，详情带显示的不是它。

### 根因：一个"槽位"被当成了"引擎索引"

条带同时持两个顺序，而它们**只在恒等排列下恰好相等**：

| 名字 | 含义 |
|---|---|
| `chain_[i]` | 槽位 i 上显示的是**哪个** effect（位置 → 效果） |
| `pedals_` | 按 effect index 排列的固定数组；`pedalAt(effectIndex)` 在里面找 |

`mouseDown` 里 `dragFrom_ = positionOf (ped->effectIndex())` ⇒ **槽位**。
而 `mouseUp` 把它直接交给 `pedalAt()`，后者要的是 **effect index**：

    FxPedal& ped = pedalAt ((size_t) dragFrom_);   // ← 槽位当成索引（错）
    FxPedal& ped = pedalAt (chain_[(size_t) dragFrom_]);  // ← 正解

`chain_` 是恒等排列时（每个新会话都是）两者相等，所以**没换过序就永远看不出来**；
换过一次之后 slot i 装的就不再是 effect i，于是点击选中"编号相同"的那个模块。
`mouseDrag` 里那句 `pedalAt (dragFrom_).draggable()` 是同一个错（可拖判定）。

### 复现不需要手工拖拽 —— 直接用引擎参数

`_ws/_fx_reorder_select.py`：用控制端口写 `effect_chain_order`（Lehmer code 1 =
最后两格换位），再点 slot 8：

    改前  chain [0..7,9,8]；点 slot 8（装 effect 9 SHIFT）
          trace「pedal down ... on class osui::FxPedal  SHIFT」  ← 事件确实落在 SHIFT
          trace「pedal up -> selected 8」                        ← 选中 effect 8
          VERDICT: MISMATCH
    改后  同样点 slot 8  ->  「selected 9」                      VERDICT: MATCH

### 验收

| 判据 | 结果 |
|---|---|
| `_ws/_fx_reorder_select.py` 改前/改后 | **MISMATCH → MATCH** |
| `scripts/_acceptance.py` | `PASS (3/3) controls=850 engineParams=872 version=0.4.0` |

`9d68d9e`（`FxPedals.h` +11/−2）；戳 = HEAD；三目的地 md5 全 `8088dd9058d7`；
包 `releases/ErraSynth_v0.4.0_9d68d9e_2026-10-14`（无 `_dirty`）。

### ★ 判据教训（进技能 6.183）

**"位置"与"索引"在 UI 里是两种东西，而恒等排列会把它们伪装成一种。**
任何"槽位 → 数据"的转换都必须经那张映射数组；测这类代码**必须先把它弄成非恒等**
（换一次序），否则测的是一个"两边恰好相等"的巧合。

### 顺带：`_ws/` 与 `releases/` 的清理（同一天）

- `_ws/`：删中间产物目录（`_relstage 68M` / `_zt_verify 66M` / `_syntax_obj 36M` /
  `_mascot_obj 23M` / `_ai_provider_obj 5.5M`）+ `_exe_ref_*.exe 23M` + 全部 `.log` +
  提交草稿（74）+ 构建/检查输出（93）+ `_zz*` ⇒ **399M → 179M**。
  ⚠ **探针 `.py` / 审计 `.md` / `shots_*` 证据 / `*.json` 数据一律保留**。
- `releases/`：删 17 个 `*_dirty` 包目录 + `ErraSynth_Setup_v0.4.0_dirty.exe`
  ⇒ **7.2G → 6.0G**。85 个干净历史包**没动**（正式发布，等 erra 定要不要清）。
- ⚠ 批量删除 >50 个对象会被安全阀拦（`SAFE_DELETE_BULK_CONFIRM_REQUIRED`，
  `scope: turn` = 按**本轮累计**），需显式确认。

## ★★ 2026-10-15 FX 的 mix：详情带那个旋钮去掉，卡面那条 bar 学会显示调制范围

erra 的原话：「我们现在 fx 不是有 mix 旋钮吗，感觉这个旋钮没必要，因为已经有可以
直接调制的地方了，就是上方小模块那里的 mix 条，是不是可以把旋钮去掉，然后可以在
那个横条拖拽自动化，以及调制量可以是一个横条显示的」。分两步走：**A 去旋钮**
（`d5a528e`）、**B 让 bar 显示调制范围**（`4e56e4b`）。

### 先纠正诉求里的一个前提

「可以在那个横条拖拽」**不是要新增的能力**：bar 早就能拖（改值）、双击（回默认）、
右键（调制的重定向 / 断开），而且它**已经是调制拖放目标**（`FxMixBar` 继承
`ModDropTarget`）。真正缺的是第三点 —— 它**不显示调制**：只有一条单向填充（左=干、
满=湿）说明当前值，有没有东西在驱动它、能摆到哪，条上没有任何表示。

### A：9 个 pedal 的 layout 去掉 mix（`d5a528e`）

同一个参数本来有两个 UI：卡面那条 bar + 详情带里的一个旋钮。详情带是窄的那个 ——
一组一个参数就占掉**一整列**网格，而相邻八个控件只能挤在剩下的列里。

| pedal | 改前 cells/cols | 改后 | 动了哪一组 |
|---|---|---|---|
| CHOR | 11 / 7 | **10 / 6** | 少一整组 `MIX` |
| REV | 13 / 7 | **12 / 6** | 少一整组 `MIX` |
| DIST | 7 / 4 | **6 / 3** | 少一整组 `MIX` |
| FLAN | 8 / 5 | **7 / 4** | 少一整组 `MIX` |
| PHAS | 9 / 6 | **8 / 5** | 少一整组 `MIX` |
| DELAY | 12 / 7 | **11 / 7** | `STYLE / MIX` → `STYLE`（2→1 个参数仍是 1 列）|
| SHIFT | 11 / 6 | **10 / 6** | `OUTPUT` 只剩 `level`（同上）|
| F.FX | 14 / 7 | **13 / 7** | `OUTPUT` 只剩 `drive`（同上）|
| COMP | 19 / 11 | **18 / 11** | `GLOBAL` 4→3（`ceil(3/2)` 与 `ceil(4/2)` 同为 2 列）|
| EQ | 12 / 6 | 12 / 6 | **没有 mix 参数**，不动（固定 100% 那条）|
| **合计** | **116 / 66** | **107 / 61** | |

★ 判据是**先写死的预测值**，再拿探针实测对账：**10/10 逐格命中**（含"哪几个 pedal
的列数不该动"）。`cols` 只掉了 5 个 —— 因为 `columnsFor(n) = ceil(n/2)`，**1 个和 2 个
参数同样占 1 列**，所以 DELAY / SHIFT / F.FX / COMP 少了控件但列数不变，拨盘宽度不动。
掉列的那 5 个则拨盘变宽、图也拿到更多宽度（DIST 的图 586→686、FLAN 486→586）。

### ⚠★ 认领账本是从 layout 生成的 —— 删 layout 必须自己补

`ErraSynthEditor.cpp` 用 `fxpedals::claimedParams()` 收「本页声称了哪些参数」，好让
SETTINGS 的 MORE 兜底页**不再重复提供一个**。它原来**完全由 layout 生成** ⇒ layout 不再
列 mix 之后，那个参数就掉出账本，MORE 页会**多出 9 个重复旋钮**（参数可达性没变，只是
账本漏了）。⇒ 在 `claimedParams()` 里补 `if (spec.mix != nullptr) out.push_back (spec.mix);`。

**★ 连带：离线工具出现了第四种盲区。** `tools/param_coverage.py` 只读
`PanelLayouts.h` 与 `ErraSynthEditor.cpp`，**看不见一张表里的名字**（`pedalSpecs()` 的
`spec.mix`）⇒ 不加处理它会把这 9 个报成 MORE。按该工具自己既有的行文体例加了
`pedal_face_claim()` + 一段 "A FOURTH BLIND SPOT" 说明。

| 判据 | 结果 |
|---|---|
| 离线 `python tools/param_coverage.py` | `named by layouts 515` · `DRAWN IN 'MORE' 22` · 22 条全是 compressor(1)/filter(13)/sub(8) —— **与台账 :132 记的基线逐字一致** |
| **这条判据能失败吗**（把读取的行数期望改成 11 复验）| `named 515 → 506`（正好是那 9 个）且打出 `fxpedals::pedalSpecs: read 10 rows, expected 11 …` 警告 ⇒ **不是空判据** |
| 详情带实测（`_ws/_fx_band_probe.py`，读 app 自己发布的 `detail … cells/cols/view`）| 见上表，10/10 命中 |

### B：bar 把调制范围画出来（`4e56e4b`，+137 行）

- 连接**来源与拨盘完全同一个**：`proc_.modulationLinks()` 按 `destination` 过滤，再过
  `moddrag::makeModRing(颜色, 锚点, 量, 双极, 旁通)`。锚点用 `anchor01()`（**base 位置**）
  —— 跟着当前值画的带会追着调制器跑。
- **画在轨道下方那条空白里**，不压在填充上（槽是值、带是范围，两者不互相遮）。这跟
  拨盘的取法一致：拨盘把连接画在旋钮的 **collar** 里，也就是值不占用的那条环带。
- 三种状态沿用拨盘的措辞：**旁通**降饱和不隐藏、**拖动中的预览**更淡（`hasIncoming()`
  ⇒ 把调制源拖到 bar 上能看见它会落在哪）。最多 **3 条 lane**，与 collar 上限同一个数。
- 读连接放在 value 变化的**早退之前**：LFO 停在扫程顶端时值不动，那正是带是这条 bar 上
  唯一在变的东西的时候。
- 新增 `mixbar` 轨迹行（矩形 + value/base + 每条带的 from/to/颜色）—— 判据要能**瞄到**
  bar，也要能**读到**范围，而不是只看图。

| 判据（`_ws/_fx_mixbar_probe.py`，`mod connect` 直接建连接，不靠拖拽落地）| 结果 |
|---|---|
| **没有调制时**：A 版 vs B 版同一块 bar 裁图 | **逐像素相同**（CHOR/REV/DIST/F.FX 四个全 `identical`）⇒ 十个 card 一个都没被牵连 |
| **有调制时**：LFO 1 → mix 量 0.50 | 带像素 **0 → 252 / 253 / 122 / 122**；带宽度与范围成正比（50% 范围 ≈252px、25% 范围 ≈122px）|
| 轨迹行 | `mixbar  chorus_dry_wet  … mods 1  band 0.2500 0.7500 2F9CB8`（`2F9CB8` = LFO 那一族的水色）|
| `scripts/_acceptance.py` | `PASS (3/3) controls=850 engineParams=872 version=0.4.0` |

★ **做法上的可取之处**：一个"只在有东西驱动时才画"的可视增量，正确判据是**两面的** ——
**关掉它时逐像素不变**（证明没牵连别的），**打开它时出现**（证明真的画了）。只测后者会
漏掉"顺手改了十个 card"这类副作用。

### 交付

- `d5a528e`（`PanelLayouts.h` + `FxPedals.h` + `tools/param_coverage.py` + `guides/CONTEXT.md`，+77/−14）
  · `4e56e4b`（`FxPedals.h`，+137）
- 构建戳 = HEAD；三目标 `exit=0` / `errorC=0` / `errorLNK=0`
- A：`sync-build.sh` → `all destinations match`（main @ `d5a528e`），包
  `releases/ErraSynth_v0.4.0_d5a528e_2026-10-15`（无 `_dirty`），三目的地 md5 全 = `61d605e10514`
- B：同样同步 + 打包 `releases/ErraSynth_v0.4.0_4e56e4b_2026-10-15`（无 `_dirty`），
  三目的地 md5 全 = `abc0ffd8cacf`
- 探针：`_ws/_fx_band_probe.py`（详情带 cells/cols）
  · `_ws/_fx_mixbar_probe.py`（bar 的调制带，含几何兜底 ⇒ 新旧两版都能裁同一块）
- 证据图：`_ws/shots_fx/band/{before,after}_sheet.png` + `ab_band_A.png`
  · `_ws/shots_fx/mixbar/ab_mixbar_B.png`

## ★★ 2026-10-15 FX 的 mix：调制带可以直接抓（`d15e05d`）—— 等价 collar 的手势

接上一段（`d5a528e` / `4e56e4b` 之后）。erra 追问「fx 的 mix 的调制量怎么改变啊」——
查清后 bar 上改深度只有两条路：**拖源落下时的位移**、**右键菜单里的 Amount 档位**；
拨盘上那条最顺手的「按住调制环带拖」它没有。补上，另有三处一并定案。

### 三处定案（我给了 A/B/C 三选一，erra 选 A）

1. **抓取按 x，不按 lane 序号**。strip 实测只有 **3.5px** 高（`head 13 + 4 + track 11 + 4 = 32`），
   三条连接时一条 lane ≈ 1px ⇒ 按序号抓等于让人瞄 1px。而带的 `[from,to]` 就是它在值轴上的
   位置，那才是能瞄的轴（collar 对应的是"按角度"）。`±2px` 容差让 **amount=0 的连接也抓得住**
   —— 它是从零回升的唯一入口，collar 有同样的注解。
2. **手势逐条对齐 collar**（`ControlWidgets.h:464-497`）：垂直拖、**100px 一个单位**
   （= `ControlKnob::kCollarPixelsPerUnit`，**不是 drop 的 40** —— 那个只有半格可用、必须花得快）、
   向上加深、拖动中 `notify=false` 写本地副本让带子跟手、松手 `commit=true`、
   **双击落在带上吞掉**（不去重置 mix）。另加 hover 高亮。
3. **顺手修一个真缺陷**：原 `laneH` 下限 1.4 + 固定 0.8 间隔 ⇒ 三条连接要 **5.8px**，而 strip
   只有 3.5px ⇒ 第三条落在 **481.1**、超出 bar 底 481 被裁掉（既看不见也摸不到）。改成自适应
   铺满（laneH 下限 1.0、间隔吃剩余）⇒ 三条 `laneH 1.0 / laneStep 1.5`，实测 laneY
   **476.5 / 478.0 / 479.5** 全在框内。⚠ **视觉变化只在 ≥3 条时**（1 条完全不变、2 条亚像素）。

### 结构改动：bar 从"存图"改成"存连接"

`syncRings()` 原来只存 `ModRing`（颜色 + from/to + 标志），**丢了 slot** —— 而改 amount 要写
`modulation_<slot>_amount`，根本拿不到。⇒ 新增 `moddrag::ModConnection`（在 `ModDrag.h`，与
`ModRing` 相邻），bar 存连接本身、rings 在 `paint` 里派生，**与拨盘的 `paintOverChildren` 同构**。
这同时消掉了上一轮申报的那个隐患（「显示顺序数组 + 数据数组并存」）。

几何抽成 `belowHead / trackFor / bandsFor / ringFor / bandAt`，**绘制与命中共用 `bandsFor`**。

| 判据（`_ws/_fx_mixgrab_probe.py`，真实光标注入；数字全部取自 app 自发布的 `mixbar` 行）| 结果 |
|---|---|
| A 抓取 | `grab chorus_dry_wet band 0 slot 1 amount 0.400` —— **改前根本不存在这一行** |
| A 深度 | `0.4000 → 0.7000`，期望 `0.7000` ⇒ 正好 **30px ÷ 100** |
| **A 值冻结** | `mix value 0.500000 → 0.500000` ⇒ **一字不动**（改前必然改值：mouseDown 无条件 `setFromX`）|
| C 悬停 | `hover = 0` |
| B 反向（不倒退） | 轨道上拖 ⇒ `value 0.5 → 0.2414` 且 `amount 0.7 → 0.7` |
| D 三条 lane | `lanes 3 laneH 1.000 laneStep 1.500`，laneY 476.5 / 478.0 / **479.5** < 481 |
| D 按 x 定位 | 在只有最宽那条覆盖的 x=145.4 按下 ⇒ `took slot 1`（**正确那条**，不是序号最小的）|
| 语法检查（借 `C:/osb` 的命令行，只写 `_ws` scratch，不碰构建树）| `exit=0 errorC=0 object=True`；反证插 `#error` ⇒ `FxPedals.h(1) fatal error C1189` + `object=False` |
| `scripts/_acceptance.py` | `PASS (3/3) controls=850 engineParams=872 version=0.4.0` |

### 交付与未竟

- `d15e05d`（`FxPedals.h` + `ModDrag.h`，+394/−75）。构建戳 = HEAD；三目标
  `exit=0` / `errorC=0` / `errorLNK=0` / `warningC=0`，日志里确有
  `Building …ui\ErraSynthEditor.cpp.obj` + `Linking …Standalone\ErraSynth.exe`。
- ⚠ **sync / pack 未做**：`sync-build.sh` 报 shared slot 被 **`ws/serum-import`** 占
  （它 01:31-01:32 还在活跃构建、`D:/vital` 也是它构建树依赖的），同时 HEAD 已前进到
  `374a944`（含 `patches/vital-errasynth.patch` ⇒ **引擎侧**）⇒ 戳 `d15e05d` ≠ HEAD ⇒
  `pack-release.sh` 会 REFUSING。erra 选「等那条线收工再一次性补齐」。
  ⇒ **恢复清单**：`sync-build.sh` + 重新 configure（戳刷新）/+ 增量构建 + `pack-release.sh`。
- ⚠ **记一条**：构建戳只记 git commit，**不记 `D:/vital` 的实际状态** ⇒「戳 == HEAD」并不保证
  引擎是最新的；且 `setup-vital.sh --check` 现在是 **52** 个文件（不是记忆里的 47 —— 补丁又长了）。
- ⚠ **trace 行插字段会静默打破 `$` 锚定的解析器**：我在 `mods` 之后插了新字段，
  `_ws/_fx_mixbar_probe.py` 的 `MIXBAR_RE` 当场失配，而它会**回落到"用卡片矩形算 bar"**，
  裁图看着仍然合理 —— 最贵的那种假绿。已把尾部改成一坨捕获 + 加 `BANDX_RE`。

## ★★ 2026-10-15 PRESETS 页：preset 的检索与归类（`32df2d3`，ws/serum-import）

erra 的原话：「开一个和 ai/osc/sample 这种的同级的 tab，单独用来检索和归类 preset」。

### 为什么是"页"而不是"顶栏那个菜单做大一点"

顶栏的两级 `PopupMenu`（`PresetBar::showBrowser`）**不是设计，是"放不下"的结果**，
它自己在注释里说了：列一个根的 preset 按 20 条一列，Serum 2 库要 **209 列**，而
`PopupMenu` 把列数截到显示器宽度（本机 ~85）—— 多出来的**不是跑到屏幕外，是根本点
不到**。按文件夹分两级是把这个上限压到每个菜单九列的办法，不是这个功能该有的样子。

页有真实面积：一个会滚的列表 + 搜索框 + 一条按文件夹归类的 rail，这才叫"检索和归类"。

### 形态裁决的一轮更正（同一天，值得记）

10-14 我推 tab 方案时引用了 `ErraSynthTheme.h:345` 的注释
（`34+24+311+270+76 = 714`）算出"tab 页可用高 581"、"overlay 卡片 584"，并据此说
"差 3px 等于没有差距"。**那两个数字都错**：`kDockHeight` 实测 **256**（`:230-231`
`4+218+4+26+4`，`kDockBlockH` 218），`kHeight` 实测 **701**；`:345` 是**过期注释**
（写于 dock 还带 14px 标题栏的年代，`:200-207` 自承已删）。正确值：**tab 页 567、
overlay 卡片 1020×652**。

⇒ "差 3px" 这个论据作废，但**结论没变**，而且新论据更硬：overlay 一律
`body_.getLocalBounds()` **全窗覆盖**（`:4150` / `:4155` / `:4159` / `:4166` 四行），
会盖掉**键盘和顶栏** —— 而浏览 preset 必须能弹音试听、必须看得见自己选了哪一个。
**教训：不要引用 Theme 里的算术注释，要由常量现算。**（同类事故第二次。）

### 落了什么（8 处接线 → 实际 7 处，因为 ROLL 已经先把同一套做了一遍）

| # | 文件 | 改动 |
|---|---|---|
| 1 | `Source/ui/PresetBrowserPage.h` | **新增**，644 行，header-only |
| 2 | `Theme.h:180` | `SectionId` 尾部加 `presets`（`rec, roll, presets`）|
| 3 | `Theme.h:206` | `sectionKeys` 加 `{ "presets", SectionId::presets }` |
| 4 | `ErraSynthEditor.h:34` | 前向声明 |
| 5 | `ErraSynthEditor.h:996-1001` | 成员 `presetsPage_`（构造函数里 `new` 后交给 tabs 持有）|
| 6 | `ErraSynthEditor.cpp:11` | `#include` |
| 7 | `ErraSynthEditor.cpp:4407-4422` | ROLL 之后 `tagSection` + `addTab ("PRESETS", …)` |
| 8 | `ErraSynthEditor.cpp:4503-4507` | 定时器 sync（只为"当前载入了哪个"）|
| 9 | `ErraSynthEditor.cpp:4535-4548` | `dockAppliesToCurrentPage` 三条集合判据 |

**★ 撤回设计稿里的一处**：我 10-15 的再评估件写"新建 `PresetBrowserPage.h/.cpp`"。
**错**。这个代码库的页面是**一个 `.h` 文件即整页**（`AiPage.h` 198K / `RecordingPage.h`
28K / `UserModulesPage.h` 112K / `WavetableEditorPage.h` 120K / `PianoRollPage.h`
788 行，**全都没有配套 .cpp**）。⇒ 只新建 1 个 `.h`，`CMakeLists.txt` **不用动**
（它只列 `.cpp`：`ErraSynthEditor.cpp` / `WavetableEditorOverlay.cpp` /
`WavetableFaultTrap.cpp` / `SapiSpeech.cpp`）。

### 六条设计决定（每条都写在页面的 banner 里）

1. **数据只从 `scanPresetLibrary()` 来** —— 与 `preset list` / `preset load` / 顶栏
   菜单 / AI 的库命令同一扇门，页面不可能对"库是什么"给出另一个答案。
2. **载入就是 `importPreset(file)`**，与 `<`/`>` 同一条路，没有第二条（也就没有第二套
   "sample 槽和波表会发生什么"的规则）。
3. **扫描（~750 ms）在页面被打开时付，不挂定时器**。挂定时器要么每五秒卡一次消息
   线程，要么每五秒拷四千条再扔掉（`scanPresetLibrary` 是静态的、5 s 缓存）。
   判据用 `visibilityChanged()` + `isShowing()`：切 tab 会让内容组件 hide/show，所以
   "回到这一页"正好是重扫的时刻，也是用户能看见"为什么慢了一拍"的时刻。
4. **dock 让位 256px**，与 AI / ROLL 同一条理由（无落点手势），567 高 24 行 vs 311 高 13 行。
5. **theme section 同步注册**，漏了皮肤改不动这一页的颜色
   （`sectionIdFromKey` 未命中返回 `SectionId::count`，被静默丢弃）。
6. **追加在 strip 末尾**（第 9 个 tab）：移动已有 tab 会打乱用户已知的位置，
   是 REC / ROLL 立下的规矩。

### ★ 并发：这一页与 ROLL 在同一批文件上正面撞车，靠"让 ROLL 先提交"化解

开工时 main 上有另一个会话正在做**钢琴卷帘页**（未提交），而且用的**就是同一套接线**：

| 我要改的 | ROLL 会话当时已改的 | 判定 |
|---|---|---|
| `Theme.h:180` 枚举加一项 | **同一行**加了 `roll` | 同一行，必冲突 |
| `Theme.h:205` `sectionKeys` | 加 `{ "roll", … }` | 相邻行 |
| `ErraSynthEditor.cpp` REC 后 `addTab` | **同一位置**加了 ROLL tab | 同一处 |
| `dockAppliesToCurrentPage` 单判据→集合 | **已改成** `current != aiPage_ && current != rollPage_` | 同一函数同一行 |

**8 处里 6 处正面相撞。** 处置：等 ROLL（`9050a2e` "钢琴窗"）提交进 main，再
`sync-workspaces.sh down` 把 main 取到本线，然后在含 ROLL 的树上接线 —— **零冲突**。
（`down` 在本线被连 SKIP 过一次，因为 worktree 里有未跟踪的新文件；把它挪进
gitignored 的 `_ws/` 才放行。**这是脚本 `dirty_count` 的正确行为，不是故障。**）

★ 交叉印证：ROLL 会话**独立得出了和我一样的 256/701**，并写了同一句更正
（"`kDockBlockH` is 218 and `kDockHeight` is 4 + 218 + 4 + 26 + 4 = 256 once the 14px
header that was deleted came off"）。两个会话各自算对，说明常量现算这条路是对的。

### 验证：只做了**编译**验证，**没有**构建与运行验证

构建树 `C:/osb` 是全局锁且当时归 main 线，所以按
`single-tu-syntax-check-without-build-tree` 的路子**借它现成的编译命令行**（
`ninja -t commands`，只读），把源指到本 worktree、`/Fo` 重定向到 `_ws/_syntax_obj/`，
**一个字节都没写进共享构建树**。

| 判据 | 结果 |
|---|---|
| 单 TU 编译（接线前，探针 TU 只 include 该头）| `exit=0` / `error C=0` / `object=True` |
| **反证**：头里临时插 `#error` | `PresetBrowserPage.h(2): fatal error C1189` —— 路径是**本 worktree** ⇒ 编的确实是我的文件（撤掉后复跑回 `exit=0`）|
| 单 TU 编译（接线后，编的是真的 `ErraSynthEditor.cpp`）| `exit=0` / `error C=0` / `object=True` / **warning 0** |
| 脚本 `_ws/syntax_check_presetbrowser.py` | 两种模式自动切换：探针在就用探针，接线后就用真 TU |

⚠ **未做**：`ninja` 全量构建、链接、`moduleinfo.json`、装机、
`scripts/_acceptance.py`、任何抓图与交互实测。上面的"通过"只证明**能编过**，
不证明**跑得对**。构建与验收按规矩归**拥有构建树的那一方**。

### 交付与未做

- `32df2d3`（`Source/ui/PresetBrowserPage.h` 新增 644 行 + `Theme.h` +2
  + `ErraSynthEditor.h` +7 + `ErraSynthEditor.cpp` +33/−4）
- 本线 `ws/serum-import` @ `32df2d3`；**尚未合入 main**
- **未做**：顶栏"点预设名 → `showPage("PRESETS")`"（第 8 处接线，等页面验收后再定：
  也可以只在 `PresetBar::showBrowser` 的菜单里加一个 "BROWSE…" 项，避免改顶栏那个
  已经排满 9 个按钮 + 3 个 label 的行）
- **未做**：老 PopupMenu 是否退役（它自承 unreachable，但页面的 750 ms 打开成本意味着
  "离目标只有一两个 preset"时菜单仍是快路径 —— 我倾向**留着**）
- 已知上游问题（不属本线）：`scanPresetLibrary()` 的 `findChildFiles` 未传
  `followSymlinks`（`PluginProcessor.cpp:1469`）⇒ 自引用 junction 会挂死；本机
  `Serum 2 Presets\Presets\S1 Presets` 是 junction ⇒ 列 7915、唯一 4362、**重复 3553**。
  **浏览页会把这些重复原样显示出来** —— 它只反映库，不掩盖库的问题。

## ★★ 2026-10-15 补记：PRESETS 页已构建 + 装机 + 实机跑通（`c31a9bb`）

上一节写"未做构建/装机/验收"。这一节把它做完，并记下**两条只有实机才会暴露的事**。

### 一、构建（本线独立树 `D:/osb-ws_serum-import`，首次全量）

`scripts/build-line.ps1` 给 `ws/*` 线的默认落点不是 `C:/osb`，所以本线是**首次从零
configure**。踩了三个坑，全部与**新线第一次构建**绑定，不是本页引入的：

| # | 卡点 | 根因 | 处置 |
|---|---|---|---|
| 1 | `CMake Error: unable to find a build program corresponding to "Ninja"` | `build-line.ps1:41` 拼 PATH 时只加了 MSVC/SDK 的 bin，**漏了 `$tools`**（ninja 就在那儿）。`:43` 定义了 `$ninja` 却从没进过 PATH。main 没暴露是因为 `C:/osb` 早 configure 过了 | 脚本与 main md5 一致**不能改**，改在调用前补 PATH |
| 2 | `fatal error C1083: 无法打开包括文件 pluginterfaces/vst2.x/aeffect.h` | 本线 `third_party/vst2sdk/` 只有 `.gitignore` + `README.md`，**SDK 本体没跟过来**；`sync-workspaces.sh:108` 的 `prereqs()` **只补 `wasmtime.lib`**，不管 VST2 SDK；而 `.gitignore:5` 又有意把 SDK 挡在版本控制外 ⇒ `down` 不带、`prereqs` 不补，**每条新线都得自己放一份** | 从 main 复制 `pluginterfaces/`（同机同仓的既有前置件）。**`module-api` 线同样缺**，下次构建会踩同一个坑 |
| 3 | 日志里**看不到错误正文**（满屏 `???`） | 中文 Windows 的 MSVC 输出中文诊断，`build-line.ps1:108` 用 `Out-File -Encoding ascii` 写日志，中文全变 `?` | `VSLANG=1033` 强制英文诊断 |

**进程交错会误导读日志**：ninja 的 `FAILED:` 行指向 `juce_gui_basics.cpp.obj`，但真正的
错误来自 `juce_audio_plugin_client_VST2.cpp` —— 并行编译时输出会交错。**别从 `FAILED:`
那一行推根因，要 grep 错误正文。**

### 二、装机（强占共享槽）

- 命令：`ERRA_BUILD_TREE=D:/osb-ws_serum-import ERRA_OVERWRITE_FOREIGN=1 bash sync-build.sh`
- 覆盖前先备份 main 那份 → `D:/errasynth-archive/installed-backups/20261015-012549/`（8 文件，可整份回滚）
- 写完 20 个目标，**全部 md5 与构建输出逐字节一致**（含 4 个 factory modules）
- `--who` 复核：occupant `ws/serum-import @ 794ce74`，`took_over_from: main`

★ **差分证据**（证明装进去的确实是新页，不是"装了个旧文件还说成功"）：

| 符号 | 新构建 | 装机前那份(main) |
|---|---|---|
| `PRESETS` | **1** | **0** |
| `PresetBrowserPage` | **3** | **0** |
| `ROLL` | 1 | 1（对照）|
| `PianoRollPage` | 3 | 3（对照）|

### 三、实机跑通 —— 抓出一个**编译期看不见的** bug（`c31a9bb`）

`ERRA_SYNTH_TAB=PRESETS` 起 standalone，**页面永远停在 `opening the library...`**。
两张相隔 6 秒的截图 **md5 完全相同**（`2c8ba6e9…`，42,823 B）⇒ 不是"库大还在扫"。

根因：`rescan()` 只由 `visibilityChanged()` 在 `isShowing() && stale_` 时触发。页开在
**窗口上屏之前**（`ERRA_SYNTH_TAB` 在构造期就切了 tab）时，那一刻 `isShowing()` 还是
false；之后再没有第二次调用 —— 后来变的是**祖先**的可见性，不是这一页自己的。而
`syncFromEngine()` 当时只比 `loadedName_`，`return` 得比这早，兜不住。

修法：把 `visibilityChanged()` 用的**同一个判据**在 `syncFromEngine()` 里再问一次。
一个 bool 一次 tick；`rescan()` 清掉 `stale_` 之后后续 tick 都是空转，扫描仍只付一次。

> ⚠ **教训**：这个 bug 编译期 100% 干净、单 TU 检查也干净、装机也干净。**"能编过"和
> "跑得对"之间隔着的是"这一页有没有被真的显示过"。** 症状还很会骗人 —— 屏幕上那行字
> 是"opening the library..."，读起来像正常中间态，不像坏掉。

修后：`385eac63…`，128,871 B —— `7916 of 7916` 条渲染、rail 有文件夹、中列是 preset 名、
右列是所属库（`Serum 2`/`ErraSynth`）、**当前载入项加粗**、顶栏同步显示同一个名字、
**键盘仍在、dock 已让位**。

### 四、两条待办

- **顶栏入口**（第 8 处接线，仍未做）：点预设名 → `showPage("PRESETS")`。也可以只在
  `PresetBar::showBrowser` 的菜单里加 "BROWSE…"，不动顶栏那已经排满的一行。
- ★ **宿主层隐患**：`Common/VST3/` 下现在并排躺着 `ErraSynth.vst3`（本线刚装）和
  `ErraSynth-muse.vst3`（agent-preset 线 10-11 留的），两者 `moduleinfo.json` 的
  `Name` 都是 `ErraSynth`、`CID` 都是 `ABCDEF019182FAEB457272614F70736E`，内容也近乎
  相同（23,607,808 B vs 23,328,256 B）。**同 CID 的两个 bundle 会让宿主只认其中一个，
  且认哪个取决于扫描顺序。** 技能里记过 FL 曾因重复目录把插件列成两个。**未处置，
  需要决定是移除 muse 那份还是保留。**

### 五、本节断言的可复现命令

```bash
# 差分证据（新构建 vs 已装机）
grep -a -c -o PRESETS /d/osb-ws_serum-import/ErraSynth_artefacts/Release/VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3
# 实机：起页并抓图（技能 scripts/launch_our_standalone.py 必须挂后台，命令一返回进程就被回收）
ERRA_SYNTH_TAB=PRESETS python .../launch_our_standalone.py D:/errasynth/ErraSynth.exe   # background
python _ws/shot_presets.py <pid> _ws/presets_fixed.png
```

## ★★ 2026-10-15 补记：PRESETS 页第一轮优化（`fd4e78f`）—— 两处"将就"的清算

对 658 行的初版做了一轮自查（离线复刻扫描实测 + 读代码），修掉两处、**作废一条**：

| # | 判定 | 处置 |
|---|---|---|
| 1 | **loadRow() 末尾的 markLibraryStale() 无依据**。它假设 import 会写回用户预设树，但 importSerum2/importFxp/importVital 都只填引擎状态（grep `createFile\|copyFileTo\|replaceWithText` 三处全空；真正的写者是 factory 播种、mascot readme、savePreset）。代价真实：5s 缓存一过，点击后 33ms（30Hz 轮询下一拍）= 7916 文件全量重扫 = 750ms 消息线程卡顿 + refilter 可能挪走滚动位置 | **已删**。库失效只剩 REFRESH 一个入口 |
| 2 | chips `connectedEdges (i>0 && i<4 ? 3:0)`：ALL 右缘、Vital 左缘不连，五钮两条缝 | **已修** `i==0?2:(i==4?1:3)`，五 chip 成一个分段控件 |
| 3 | ~~"搜索测不到 folder/library"~~ | **作废**：`PresetEntry::name = root.name + "/" + relPath`（PluginProcessor.cpp:1555）本身就含库与路径，搜 name 已覆盖三列。上一节第 3 条是我查错了 |

**实测基线**（离线复刻 `os.walk(followlinks=True)`，与 findChildFiles 默认同行为）：合计 **7916 条，与页面状态栏逐字吻合** ⇒ 该复刻可当实测用。`folder` 第一段 `Presets` 占 **97%**（7732/7916）；`Presets/Factory` 只占 **7%** —— 从截图猜"重复前缀"是错的；`Presets/S1 Presets/…` 占 **44%**（3553 条）= junction 重复索引，同一条 preset 以 `Serum` 和 `Serum 2` 两个库名各出现一次（上游 R2 的界面形态）。`folder` 字符数 median 40 / p90 73 / max 122，而 folder 列 190px @ 9px 字体 ≈ 38 字符 ⇒ **过半被省略号吃掉**；名字列 543px 但最长名字只占 240px ⇒ 约 300px 纯浪费（列宽倒挂，未处置）。

**验证**：单 TU `exit=0/errorC=0`；增量构建 `exit=0/FAILED=0`；装机 md5 `2f4caecc…` 逐字节一致、槽 `took_over_from: main`（10:52:27）；实机抓图 chips 已连体、列表 7916/7916 照常。**点击行为未做鼠标注入实测**，依据是"三个 import 都不写文件"的 grep 证据。

**遗留（未处置，挂账）**：列宽倒挂（名字列让 ~300px 给 folder 列）；无列头；截断无全文（最省的方案是 hover 时把状态栏换成完整路径）；REFRESH 位置；44% junction 重复的去留（上游 R2）。

---

## ★★ 2026-10-15 补记：collar 全环可抓 + FX mix 读数整数百分比（`3bf2d1a` / `b994c4c` / `6ad41b2` / `1d7e3c1`）

**erra 两条要求**：① 旋钮的调制量判定"只有画了带子的弧段才有"，要**整个内圈**都能抓；② FX 十条 mix 读数格式不统一（`distortion_mix` / `compressor_mix` 显示 `0.8` / `0.7`，其余 `51.3%`），统一成**整数百分比**；另问"调制量不能交互"。

### 一、定了什么

| 项 | 定案 |
|---|---|
| ① 命中 | `collarProbe` 删掉 `collarAimRadians` 的角度容差拒绝段：有连接时**任何角度**按下都抓角度上最近的一条（最近选择逻辑本来就在）。`ControlCells.h` 与 `UserModulesPage.h` **两处同体副本同改**。 |
| ① 代价 | **已确认接受**：有连接的旋钮，环带空白处不再拖值；拖值只剩中心圆盘（环=amount、盘=value 一面一个手势） |
| ① 无连接 | 环带照旧回落给拨盘（判据 D 两面验过） |
| ② 读数 | `FxMixBar::readout()`：`display_units` 为空（那两条 0-1 线性参数）×100 补 `%`；所有 bar 一律 `roundToInt` |
| ③ "不能交互" | **不是缺陷**：安装版（当时 head `54372d9`）含画带 `4e56e4b` 但不含抓取手势 `d15e05d` ⇒ 手势本来就没装上。本轮 sync 后已生效 |

**引擎表实查**（`synth_parameters.cpp` + `filter_parameter_list[]`）：八条 `*_dry_wet` 与 `filter_fx_mix` ×100 `%`、`flanger_dry_wet` ×200（raw 上限 0.5）、`compressor_mix` / `distortion_mix` ×1 无单位。⚠ **`filter_fx_mix` 不在主参数表**，它是 `filter_parameter_list[]` 的第一条 `"mix"` 经 `filter_fx_` 前缀注册的 —— **别用"主表 grep 不到"判断参数不存在**。

### 二、顺手抓出并修掉的两个真缺陷（本轮的主要发现）

1. **`6ad41b2`：mixbar 的 trace 只在事件发生时发布，且首轮名额被构造期吃掉。**
   `syncConnections()` 无条件 `dumpedRings_ = true`，而 `publishRings()` 在 `!isShowing()` 时早退——构造期那一次正落在"页面还没起"上，名额已被记走；连接集不变 ⇒ **整轮一个会话都不发布**。
   证据：**所有历史 trace 里 `mixbar` 都是 0 行**，只有"建过调制连接"的那一次能读到（上一轮 8/8 判据正是探针自己连了一条调制才拿到的——判据依赖探针的副作用，这是假绿）。
   修法：`publishRings()` 返回 `bool`，只有真写了行才记账。
2. **`1d7e3c1`：trace 停在首轮快照。**
   发布条件只有"连接集变了"，于是控制端口 `set`（回执 `get` 已是 `0.423`）或调制器扫过 mix 时，face 上画对了而 trace 还写 `value 1.0000 / readout "100%"` —— **判据读的是过去**。
   修法：值变化分支也发布。

### 三、判据（全部可失败，数字取自 app 自己发布的行）

| 面 | 实测 |
|---|---|
| mix 读数 R1 | 10/10 逐参数 `readout == round(value × mult) + "%"` |
| R2 格式 | 发布的 bar 全部 `^\d+%$`，无小数、无缺单位 |
| R3 取整 | 进位 `delay 0.797 → "80%"`、舍位 `compressor 0.423 → "42%"`（两方向都验，防"只会 floor"） |
| collar A | 带子上按：`0.5000 → 0.7000`（20px÷100），值冻结 |
| collar B | **带子正对面** `sweep 0.071`（带子 0.707）按下 ⇒ `hit 0` 抓住、`0.7000 → 1.0000`、值冻结 ← **旧规则这里必 `hit -1`** |
| collar C/D | 圆盘中心：值动 amount 不动；无连接时环带回落给拨盘（`hit -1`） |
| mixbar 回归 | 8/8（含 3 条 lane 全在框内 + 按 x 抓最宽那条） |
| 门禁 | `_acceptance.py` **PASS (3/3)** controls=850 engineParams=872 version=0.4.0 |

**装机**：`all destinations match the build output`，槽 `shared` 由 **main** 持有（`took_over_from: ws/serum-import`），三目的地 md5 `e854010d34ec`（flat/build 同一 exe）/ `dacca7429b05`（VST3）；包 `releases/ErraSynth_v0.4.0_1d7e3c1_2026-10-15` —— **无 `_dirty`**（`site/` 唯一豁免项正好是别线的在途）。

### 四、手法备注（下次直接照用）

- **合成 TU**：别线在途文件编不过（`PianoRollPage.h` 一度 16 个 `error C`）时，造 `Source/ui/_synth_tu_check.cpp` 只 include 自己的头 + `_ws/_synth_tu_check_driver.py` 借 `ErraSynthEditor.cpp` 的编译命令换源文件 ⇒ 自己的头照样验到 `exit=0/errorC=0/object=True`（含 `#error` 反证）。用完即删。
- **探针的前置条件别借道别的交互**：`_mod_amount_probe.py` 的 `[B]` 拖放这一轮 `no drop line`（ModDrag 的拖拽路径，与本次改动无关），旧探针当场中止。collar 判据改用控制端口建连接（`_collar_ring_probe.py`），独立于那条路径。
- ⚠ `_ws/_fx_readout_probe.py` 是 10-07 的旧探针（未选中卡的读数格式），**别覆盖**；本轮新的是 `_ws/_fx_mixpct_probe.py`。

## ★★ 2026-10-15 补记（第二轮）：上一节挂账的 A 档 + B1 全部做掉，并首次拿到点击级实测

提交 `c2eed54`（页面 `PresetBrowserPage.h` + 接线 `ErraSynthEditor.h/.cpp`）。上一节的
「遗留」五条里 A 档四条 + B1 一条本轮结清：

| 挂账项 | 处置 | 实测依据 |
|---|---|---|
| 列宽倒挂 | folder 列 190 → ~470，名字列 543 → 260；几何抽成 `columnsOf()`，列头与行共用 | 截图：`Presets/S1 Presets/ICE_P…` 可读 |
| 无列头 | 加 `NAME / FOLDER / LIBRARY` 一行 | 截图 |
| 截断无全文 | hover 某行 → 状态行改显该条完整路径 | 实测状态行出现 `C:\Users\weixi\Documents\Xfer\Serum Presets\Noises\ICE_PRESETS\ICE_BASS_3.fxp` |
| REFRESH 位置 | 工具行加 REFRESH 按钮（库只在首开扫一次，~750ms，这是按需重扫） | 截图 |
| 44% junction 重复 | 加 `hide dups` 开关（默认开）+ 状态行写明折叠条数 | 见下表 |

另外把 `hide dups` 的判重做在 `(realpath(目录), 叶子名)` 上、**按目录记忆化**：实测
7916 次逐文件解析 = **4119ms**（不可接受），257 个去重目录 = **51ms**（比值 30.8），
两种键不一致 **0/7916**。

### 一、计数对账 —— 离线复刻与页面状态栏逐字吻合

`_ws/verify_counts.py` 按 C++ 同规则复刻（四根 + 扩展名 + realpath 折叠 + 保留非
"S1 Presets" 那条），与装机后实机状态栏对照：

| 量 | 离线复刻 | 实机状态栏 |
|---|---|---|
| 总条目 | 7916 | `7916` |
| 重复（`dupCount_`） | 3553 | `3553 dups hidden` |
| 折叠后 ALL | 4363 | `4363 of 7916 · 3553 dups hidden` |
| **Serum 库折叠后** | **3617** | **`3617 of 7916 · 3553 dups hidden`** |
| 关掉开关 | 7916 | `7916 of 7916 · 3553 dups shown` |

★ **四个库根的真实路径**（这次踩到）：`ErraSynth=Documents/ErraSynth/Presets`、
`Serum=Documents/Xfer/Serum Presets`、**`Serum 2=Documents/Xfer/Serum 2 Presets`**、
`Vital=Documents/Vital`。`Serum 2` 不在 `Documents/Serum 2 Presets`（我按旧记忆写错，
`serum2PresetsDir()` 的候选是 `Documents/Xfer/Serum 2 Presets`，且要求其下有 `Tables/`）。

### 二、B1：preset 字段拆两个命中区 —— 两侧都实测过

- 名字区（位图 x < 706）→ `showPage("PRESETS")`。实测：AI 页点名字，标签行切回 PRESETS。
- chevron 区（≥ 706）→ 仍开两级菜单。实测：点 719（字形正中）弹出 `menu` 顶层窗
  （进程可见顶层窗 1 → 6）；点 730 也弹；点 700 不弹（落名字区）。

几何实测：chevron 字形在位图 **x 715..724**，字段右缘 **733**，命中分界 **706**
（= 733 − 18×1.5028）⇒ 字形稳稳落在区内，无回归。

### 三、★ 点击坐标：`click_client.py` 把 `rect.topleft` 也乘进了 scale（本轮最大发现，另记进技能）

`click_client.py` 算 `screen = (rect.top + design) * scale` 再 `SetCursorPos`。**本机实测
`SetCursorPos`/`GetCursorPos` 与 `GetWindowRect` 同一个空间**（都是逻辑）：单显示器、
逻辑桌面 1707×1067、`GetClientRect` = **1062×728**；把光标设到 (880,353) 再回读仍是
(880,353)（恒等），且 `dpi=144`（scale 1.5）。于是真正的映射是

```
image = scale^2 * design + rect * scale * (scale - 1)
```

—— 也就是「`rect.topleft` 被多乘了一次 scale」。**症状**：照截图位图 ÷1.5 当 design 传，
落点会低约 185px，**窗口顶部约 185px 根本点不到**（要传负的 design y，本线实测 ALL chip
需 `dy = -11.9`）。

三个落点已知的点击拟合（design 50/73/176 → 位图 296/359/579，即第 3/5/12 行，行高
31px）残差 **< 8px**；按此反算点 ALL chip 第一次就命中。绕法二选一：

- `_ws/click_img.py`：**直接传位图坐标**，自己反算 design（本线全程用它）；
- 或 `click_client.py --scale 1.0` + design = 位图 ÷ 1.5（数学上等价）。

★ **并且单次点击会被静默丢弃**（本轮 13 次点击里有 2 次无反应；技能陷阱 6.188 记过
"约 1/3 会丢"）⇒ **判据必须回读 App 的状态、不能只看"我以为点到了"**。本轮就是靠
「沿 chip 行每 40px 点一次、每次从像素里读哪个 chip 是深色」横扫出来的命中区间，
与绘制位置逐段吻合：1080–1160→ALL / 1200–1240→ErraSynth / 1280–1360→Serum /
1400–1440→Serum 2 / 1480–1560→Vital。

> 这也解释了技能里 `ERRA_SYNTH_TAB` 为什么存在 —— 与其盲点标签行，不如按名开页。

### 四、装机与三方对齐

装机槽 `ws/serum-import`（`took_over_from: main`，13:10:17）。产物 md5 == 装机目录
md5 == `aa1192706fe85e6e2eb8ab1e3975c761`，特征串 `PRESETS` 两边都 = 1。**构建
（13:08:59）晚于最后一个源改动（13:08:13）⇒ 装机那份就是本轮源码，无需重装。**

★★ **但装机不是一次性的：13:33–13:37 别线（main）又装了新版并把共享槽盖掉**（
`D:/errasynth/*` 与 `Common/VST3/ErraSynth.vst3` 的 mtime 都成 13:36:50–13:37:54，
md5 `dacca742…`），而 `INSTALLED.json` **仍写着我 13:10 那笔**（无声明覆盖）。13:40
用 `ERRA_BUILD_TREE=D:/osb-ws_serum-import ERRA_OVERWRITE_FOREIGN=1 bash sync-build.sh`
夺回，`took_over_from: main`、backup `20261015-133856`，14 项制品 md5 全 `OK`。

⚠⚠ **`Common/VST3/` 下同时存在三个 bundle，三者 `moduleinfo.json` 的
`Name`=`ErraSynth`、`Vendor`=`Erraticer`、`CID`= `ABCDEF019182FAEB457272614F70736E`
**完全相同** ⇒ 宿主只会认其中一个、认哪个看扫描顺序：

| bundle | 二进制 md5 | 时间 | 是谁 |
|---|---|---|---|
| `ErraSynth.vst3`（共享槽） | `aa1192706fe8…` | 13:39:02 | **本线（本轮）** |
| `ErraSynth-main.vst3` | `dacca7429b05…` | 13:33 | main 自己的分槽 |
| `ErraSynth-muse.vst3` | `df873898b885…`（无 PRESETS） | 10-04 | agent-preset 线遗留 |

**未处置，需要 erra 拍板**（删别人装的东西不擅自做）：至少要把 10-04 那份
`ErraSynth-muse.vst3` 清掉，否则"我装的到底被不被 DAW 认"仍是掷硬币。

**仍未处置**：`Common/VST3/` 下同 CID 的 `ErraSynth-muse.vst3`（上一节已记）；
本线 `11 ahead / 3 behind`，`down` 会 SKIP（main 把键盘让位抽成
`keyboardAppliesToCurrentPage()`，撞我改的那行）。

---

## ★★ 2026-10-16 补记：OSC 列的旋钮删减 + SETTINGS 的 OSC N ADV 面板（`b13bfb8` / `a2e00c2`）

**erra 的要求**：OSC 页"太挤太多"，减旋钮；顺带确认 `wave_frame` 贴到波表图上。

### 一、先量，再动手（数字全来自 app 自己）

| 量 | 值 |
|---|---|
| 单列控件 | **25**（`oscColumn`：主行 6 + WAVETABLE 6 + UNISON 6 + MORPH 7） |
| 同屏旋钮 | **11/列**（活动组 6 + 主行 5），三列 + 滤波器 ⇒ **≈38 个旋钮同屏** |
| 标签是否被截 | **没有**：42 个 caption 全 `shown=1.00`，最紧 `RND PHS` 用掉格宽 97% ⇒ 问题在**数量**，不在可读性 |

### 二、分界是 **vital 自己的**，不是我们的口味

vital 把振荡器做成两套 UI：`oscillator_section`（主视图）与 **`oscillator_advanced_section`（点开才见）**。
逐项比对后，**9 个参数是 vital 自己藏进 advanced 的**：

```
frame_spread  midi_track  detune_range  stack_style  unison_blend
stereo_spread spectral_unison spectral_morph_spread distortion_spread
```

⇒ 我们此前把"vital 自己藏起来的那半"平铺在 OSC 页上了。

### 三、怎么改

- `oscColumn`：**主行 6 → 4**（`unison_voices`/`unison_detune` 收回 UNISON 组——不收的话那个组被搬空到只剩 1 格）；**WAVETABLE 6 → 3**；**UNISON 6 → 3**；**MORPH 7 → 5**。单列 **25 → 15**，同屏 11 → 7，格宽 27px → **59/79px**。
- **`wave_frame` 不用做——早就做好了**：`ModuleTrain` 给每个振荡器建一条 **`WaveFrameBar`（239×14，横放在图片下方那条带上）**，由 `osc_N_wave_frame` 驱动、调制器能带动它。列里那个 FRAME 旋钮是**重复**，撤掉；参数改由帧条独占（手工 `claim`，否则它在 SETTINGS 上原样长回来）。
- **新面板 `OSC 1/2/3 ADV`**（`oscAdvancedLayout(i)`，SETTINGS 浮层，三列网格正好一行）：9 个参数按族分三组，各自拿 **`osc_N_on` 当面板头开关**（ParamPanel 会把它从格子里抽走）。浮层本来就是"一个可滚动的 `ParamPage` + 面板"，加面板 = **写 layout + addPanel + claim**，先例就是当初 SAMPLE 从 OSC 第四列搬出去。

### 四、判据（`_ws/_osc_adv_probe.py`，可失败）

| 面 | 实测 |
|---|---|
| 帧条仍在 | `framebar` 每列一条（108~192 行/run） |
| 面板真建了 | `caption key row:WAVETABLE/UNISON/MORPH` **各 ×3** |
| 格子是真的 | 7/7 旋钮 caption（另 2 个是开关：**开关单元格根本不发 caption**） |
| 不重复 | 每个搬走的名字全 trace 只出现 **1** 次 |
| ★ **反证** | 把 `claim (oscAdvancedLayout(i))` 注释掉重建 ⇒ **`row:MORE` 出现、7 个名字变成出现 2 次** ⇒ 判据确实会红 |
| 标签余量 | ADV 的 UNISON 组 5 列（40px）时三个标签被压（`shown` 0.725/0.718/**0.574**）⇒ 改 **3 列（67px）** 后 1.000/1.000/**0.962** |
| 门禁 | `_acceptance.py` **PASS (3/3)**；`sync` `all destinations match`，槽 main @ `a2e00c2` |

### 五、两个坑（都进了技能）

1. **`smooth_interpolation` 我一度重复放了**：它本来就在 **DISPLAY 面板**（`displayLayout`，每振荡器一行 "SMOOTH INTERP"）。⚠ **claim 账本（`std::set`）和 `param_coverage` 的 "named by layouts" 计数都会吞掉这种重复**，两者都报不出 —— 是**读浮层截图**看出来的。⇒ 查重复只能 grep 布局里的名字，或看屏幕。
2. **`param_coverage.py --live` 仍报 `MORE 27`，是它自己的盲区**：它解析不了 `p + "..."` 拼名（于是把那 10 个名字报成"不在控件表里"）和带循环变量的 `claim`。运行时真值 = `row:MORE` 是否出现 + 同名 caption 计数。
   ⚠ **流程**：`b13bfb8` 的 release/installer/桌面包打早了，改完列数又出了 `a2e00c2` 的包 ⇒ 桌面上同功能多留了一份 `b13bfb8` 发布包（待处置）。

### 六、产物

`releases/ErraSynth_v0.4.0_a2e00c2_2026-10-16`（**无 `_dirty`**）+ `ErraSynth_Setup_v0.4.0_a2e00c2.exe`；
桌面 `ErraSynth_v0.4.0_a2e00c2_2026-10-16_发布包/`（installer + 便携目录 + zip 27.8MB，52 项 `ALL CHECKS PASS`）。

---

## 2026-10-16 21:4x：页签顺序改成末尾「写出来的一个列表」

**诉求**：erra 指出 tab 顺序不合理，指定 **AI · OSC · SAMPLE · FX · MODULES · MATRIX · ROLL · REC · PRESETS**。

**改前的顺序 = 构造顺序**，即「谁先在代码里被写出来谁在前」——`ErraSynthEditor.cpp::buildPages()`
里 addTab 的行号：AI(4138) ／ OSC(4153) ／ SAMPLE(4282) ／ FX(4303) ／ MATRIX(4314) ／
MODULES(4430) ／ REC(4441) ／ ROLL(4451) ／ PRESETS(4467)。**2–5 是从 Vital 继承的**
（`D:/vital/src/interface/editor_sections/header_section.cpp:166` = VOICE/SAMPLE/EFFECTS/MATRIX/ADVANCED，
恰好符合信号流），**6–9 是后加的、只能往末尾贴** —— 代码注释自己写着
"the strip is ordered by when a page arrived, because moving one would move every tab after it"。

**改法**：`addTab` 从各页构造处**收拢到 `buildPages()` 末尾一处**，用 `place (name, page)`
按写出的顺序摆。构造位置与屏幕位置从此不是同一件事（OSC / FX 的页指针原本在局部作用域里，
现提到函数开头的 `oscPage` / `fxPage`）。`addTab (..., true)` 仍是所有权移交点，位置只是从
「构造时」推迟到「buildPages 末尾」，仍在同一个函数内、仍早于结尾那次
`body_.sendLookAndFeelChange()`（`:4504`），所以 LookAndFeel 那一遍覆盖的树没变。

**两处语义按 erra 的话对齐**：`MODULES` 从 MATRIX 之后移到 **FX 之后、MATRIX 之前**；
`ROLL` 从 REC 之后移到 **REC 之前**（先写后录）。

**验过的不变量**（改前逐条查过，改后仍成立）：
- 默认落点 = `TabbedComponent` 选 index 0 ⇒ 第一个 addTab 仍是 AI，**默认页不变**（无 control server 时第一个是 OSC，与改前相同）；
- `ERRA_SYNTH_TAB` 按**名字** `equalsIgnoreCase` 匹配（`:3970`，`showPage` 在 `:4825`），与顺序无关；
- `changeListenerCallback` 只做 `resized()`（`:4630`），集中 addTab 触发 9 次无副作用；
- 无数字快捷键（全文只有 Escape）。

**⚠ 被取代的记录**：`WS_NOTE_muse.md:641`「本文件约定：函数内的书写顺序 = 屏幕上的页签顺序，
不用 insertIndex 魔数」以及 `:879` 已裁决表里同一句 —— 机制已换成「末尾一处写出名字」。
**「AI 在最前」这条裁决没变**，只是理由那一句过时（muse 文件已加补记）。
⚠ 该文件尾部还记着一条**与顺序无关但要注意**的实测：`ERRA_SYNTH_TAB` 不设时实测落点在 OSC
而不是 AI 页；本轮没有改到这条路径，**没验**，别把它算成这轮的回归。

**待办（都不是本轮）**：`site/README.md:39` 引的 `ErraSynthEditor.cpp:3400` 行号早已陈旧；
`site/assets/shot-*.png` 是带 tab strip 的真机截图，顺序变了要重抓 —— **site 有并发会话的
未提交改动，本轮没碰**；桌面还有一份 `b13bfb8` 旧发布包待处置（上一节记的）。

---

## ★★ 2026-10-16 库 chip 顺序改由用户指定（`9592838`）

erra 指定：`Serum 2` 排最后，前面依次 `ErraSynth` / `Vital` / `Serum`。

改法是 `PresetBrowserPage.h:256` 的 `kLibraryNames` 数组换序 —— 五个 chip 是
一个单选组，`setLibraryFilter()` 按**按钮文字**匹配 `PresetEntry::library`，所以
顺序变了不影响过滤逻辑。实机（standalone + `ERRA_SYNTH_TAB=PRESETS`）位图读标签
确认渲染顺序 = `ALL | ErraSynth | Vital | Serum | Serum 2`。

★ **chip 顺序从此与 `presetRoots()` 的返回顺序不同**：roots 是扫描顺序
（ErraSynth, Serum, Serum 2, Vital），chip 是给人看的顺序。两者不再同源，
以后加库要同时想两处。

★ 库名字符串经控制端口核对（`{"cmd":"preset","action":"list"}` 的 `roots[]`）：
`ErraSynth` / `Serum` / `Serum 2` / `Vital`，与 chip 标签逐字一致；每库条数
（未折叠）= 2 / 3617 / 4179 / 118，`total` = 7916。注意 `roots[].count` 是
**折叠前**的，页面 chip 的计数是折叠**后**的（Serum 2 会从 4179 掉到 626）。

### 本轮环境问题（不是代码）

- 装机脚本 `sync-build.sh` 三次都被 **SIGTERM** 打断在收尾阶段（Modules 拷贝之后、
  校验循环之前）。二进制已就位且 md5 三方对齐，但 `INSTALLED.json` 要重跑一次才
  落盘。原因未查明（非沙箱：关沙箱同样 SIGTERM）。
- 这一晚 standalone **不稳定**：一次扫描中途 hang（626 里 163 条超时），一次起完
  ~10 秒后整个进程消失。`tools/` 里本就有 `watch_hang.py` / `read_hang_capture.py`
  ⇒ 是既有问题，不是本轮引入。
- ★ **点击坐标之外还有一层干扰：光标会被别的东西挪走**。同一 design x 连续四次
  调用，落点 x 是 271/491/565/593 —— 不是任何线性映射能产生的。后果是点击会落到
  没预期的地方（本轮把页面从 PRESETS 误切到 MODULES 一次，还莫名选中 rail 里一个
  文件夹）。**判据必须回读 App 状态，且要在截图里确认还在目标页。**

---

## ★ 2026-10-16 包络曲线可拖（`b02b833`）

**这是补上一处"参考实现有、我们没有"的功能，不是新发明。** 那段曾被当作依据的注释
（`ErraSynthEditor.cpp` 的 dock 段）写着"vital 自己的包络面板也不画可编辑曲线" ——
核实后发现是错的：`EnvelopeSection` 的构造里建了 `EnvelopeEditor` 并把九个滑块全
接上去（`envelope_section.cpp:116-127`）。注释已改正，理由写在原地。

`EnvCurveView` 从纯显示变成可写：8 个手柄（5 个时间角 + 3 个段中点 power 手柄），
映射照抄 vital（八个手柄的枚举、3px 可见性门控、`kPowerMouseMultiplier = 0.06`），
形状就是那九个参数 ⇒ 写回走 `setControlValue`，与旋钮同一条路，两边自动同步
（LFO 那条相反：形状是 `LineGenerator` 的 buffer，没有参数到得了）。

### 结构上的决定

- **一套几何**：`timeOf`/`valueOf` → `handleCentre`，绘制、命中、公布的普查表都走它，
  `drawPlot` 也改成走同一个 `segmentValue` ⇒ "画一套、判一套"这条假绿不可能发生。
- **x 轴自归一化**（绘图区宽 = 该包络自己的 span）⇒ 代价写进注释：release 末端恒在
  右边沿，同一个式子在它身上退化成"这次拖拽的位移"。span 在**按下那一刻冻结**。
- **sustain 的 y 用 `valueAt()`**，是 `yAt()` 的精确逆（含画那 1px 内缩）；否则按下
  瞬间跳 0.014 且手柄永不严格贴指针。详见技能 **6.195**。

### 验收（见技能 6.195 / 6.196 的数字）

默认包络 4 个手柄、富包络 8 个；每个手柄的 `t`/`v` 与独立重算五位小数全等；屏幕
矩形 ≤0.5px；四个手势按预测值精确移动（attack 0.0005→0.0849、sustain 电平
1.0000→0.6429、release_power −2.0000→−0.4400）；反证（绘图区外）一条都不动。
`scripts/_acceptance.py` **PASS (4/4)**，`controls=850 engineParams=872` 未变。

### ⚠ 留下两件没做完的（都不是本功能的问题）

1. **"OS 消息 → `mouseDown`"这一段没有实测。** 本构建里 real（`mouse_event`）与
   post（`PostMessageW`）两条路线都送不到 press（各 0 条 `envgrab`），而同时
   `WindowFromPoint` 证明光标就在编辑器上、前台也是它、静置 6 秒零漂移。
   上面的手势是用**临时**启动钩子驱动的（`TEMPMEASURE`，测完已删；`envgrab` 的
   `editable` 字段证明开关是开的）。**下次输入通道恢复时，第一件事应是把真鼠标
   这一路补测掉**（`_ws/_env_grab_probe.py` 的 `--drive` 之外那两条路线可直接跑）。
2. **没有打包。** 提交的只是我这两个文件（`_ws/_stage_my_hunks.py` 按行号区间暂存，
   详见技能 **6.197**）；工作树里别线的 `ErraSynthEditor.h` / `SampleZoneOverlay.h` /
   `Visualisers.h`(zone 段) / `docs/SAMPLER_ZONE_PLAN.md` 仍未提交 ⇒ 此刻出包会带
   别人的半成品，且名字会带 `_dirty`。`Source/` 一干净我就走 ③configure→④三目标→
   ⑤sync→⑥pack。

---

## ★★ 2026-10-16 晚 振荡器引擎判定修复 + 两个离线工具入库（`4e246eb` / `6abbc85` / `fd673ff`）

> 本轮记录的东西一半不是 UI（是 Serum 2 转换器与验证工具），但按惯例仍落在这里 ——
> 本线只维护这一个台账。

### 开工前置：先同步 main（erra 2026-10-16 定的规矩）

`bash scripts/sync-workspaces.sh down` → 本线到 `d155c35`。当时 main 已领先 **55 个
提交**，而且它**早已把我的提交 merge 进去**（`f513bde Merge ws/serum-import: preset
library chip order…`），所以这次同步是纯增益、零冲突。**以后每次开工先跑这一步。**

### 缺陷与修复

`Source/Serum2Importer.h` 的 `oscType()` 原按"哪个引擎子块 `plainParams` 非空"猜引擎。
**根因不是"块为空"而是"块有残留 + 检查顺序"**：子块保留被切走的引擎的参数，而
`WTOscN` 第一个被检查，任何一处残留都把答案钉在 wavetable。真值是振荡器自己的
`plainParams.kParamType`（缺键 = 缺省 = wavetable，1559 个启用槽里从没出现过
`kOsc_Wavetable` 这个值 ⇒ 回退规则可验证，块启发式**不需要**保留）。

实测（1559 启用槽 / 626 预设）：判错 155 槽，影响 **106 个预设** —— 真漏报 57 槽（42 预设，
一句 note 都不发）、假告警 19 槽（18 预设，报了不存在的损失）、错名 8 槽（7 预设）。
note 是用户判断"这预设被改了多少"的唯一来源（`ImportReport.h` → `!N` 徽标 → 红按钮），
**错在两个方向都会误导**。顺带把 note 措辞从 `kOsc_MultiSample` 改成 `MultiSample`
（比较用的 token 拼写不变）。

### 验收（都可复现）

- 编译期指纹：`kOsc_MultiSample` 字面量在新产物 **0** 处、旧装机那份 1 处。
- 实机点位：8 个代表性预设（三类各取代表 + 对照组）走控制端口 → **8/8 PASS**。
- 全量回归：`tools/verify_serum2_osc_engine.py --notes`（文件真值 ↔ 插件实报）→
  **0 分歧 / 626**，exit 0。
- 全量重扫：**626/626 导入成功**、0 失败 0 重启、163.6s（修复前 623/626、657s）。

### ★ 本轮最贵的坑：harness 必须绑定自己拉起的实例

第一次带 pid 绑定的重扫仍报 5 处分歧。逐条判定后确认**这 5 条全部符合旧块规则、无一
符合新规则** ⇒ 不是同一个进程答的。原因：harness 每条 import 都重新 `connect()`（无
pid），会重新发现实例，而**宿主（FL）里加载的插件同样注册卡片、同样应答控制端口**，
用的是 DAW 里那份旧构建。修法：全程绑定自己的 pid（镜像路径
`QueryFullProcessImageNameW` 核对）+ 卡片时间戳早于 exe 就重拉。已写进 `tools/README.md`。

> 副作用提醒：**erra 的 FL 里当时载着旧版 ErraSynth**（DAW 不会自动换二进制），
> 要看到新行为需在 FL 里移除再加载插件。

### 未决 / 交接

- **main 需要 pull 本线这三个提交**：`4e246eb`（修复）、`6abbc85`（两个工具 + README）、
  `fd673ff`（工具框架修正）。
- 扫描 harness（`_ws/scan_s2_gaps.py`，含实例自愈与 pid 绑定）**仍未入库** —— 本轮的
  B 档只入两个离线脚本；等它再稳跑一两次再提。
- `.SerumPreset` 库的 `KParamType` 值域目前只见过 4 个非 wavetable 值；修复对未知引擎名
  是"原样透传"，所以将来新引擎会**照出 note**而不是被静默吞掉。

---

## ★★ 2026-10-16 深夜 SAMPLE 页「七处丑」的 A 档收口（`0fb3f5a`）

> 只动 `Source/ui/Visualisers.h` 一个文件（+434 / −138）。第 5/6 处（PLAYBACK 死区、
> QUANT 补标签）在通用参数面板布局里、会牵动所有页面，等 erra 拍板；第 7 处（波形峰值
> 实心填充 + 零轴）查下来是有据设计，建议不动。

### 三处各自的改法

**2) trim 手柄：从"横线 + 顶边旗"改成与波形同高的竖向把手。** 旧状是压在波形顶边上的一条
1.5px 线加一个顶边三角旗，页面上读起来像网格线掉了个标记 —— 两根虚线穿过波形却不说明
自己是谁。新把手 `kTrimW = 6`，**中心线仍与旧线重合** ⇒ 命中范围没变，只换了墨。两个细节：

- `kTrimBand = 7`（按下接受的半宽）与 `kTrimW = 6`（画出来的宽）**刻意不同**：墨落在靶内。
- 把握手 `jlimit` 顶回画面内。trim 为 0 时边缘正落在边框上，居中会有一半被裁掉，于是
  **左右两个手柄看起来不一样粗** —— 这是"细线"版本不会暴露、换成实体把手后必然暴露的。

**3) `+`（重置）与导出十字：从波形顶端的 24px `kActionStrip` 搬进名字条。** 那条 strip 是为
"零长 fade 的抓手正好停在画面顶角"付的代价：不空出来，抓手就会和顶角的重置字形、导出十字
叠在一起。

- **`waveArea()` 实测 199 → 223px**（+24；独立于视觉判断的数字）。合成器页面本来就是 opt-in。
- 重置字形沿用旧规则**不可见**（`resetArmed_ && actionsVisible_`）；导出十字**相反** ——
  始终画出、只变灰（`dim`）。道理写进代码注释了：**"为什么拖不动"必须看得见**，灰是回答
  而不是禁用。中途我把导出也做成隐藏，截图 `_fx1_bar.png` 里名字条右侧只剩 `>`，与设计
  相反，改回灰显后 `_fx2_bar.png` 能看到那颗十字。
- 导出改**拖拽**触发（`onDragOut`），过 **6px** 阈值才算 —— 一次抖动的按下不该烤出文件。
  导出把文件交给 OS 后**收不到 mouseUp**，所以用 `dragFired_` 去重。
- `ErraSynthEditor.cpp` 的 `setEditActionsVisible (true)` 接线**已在 `f83bee9` 入库**
  （别的线把我的半成品一起提交了）⇒ 本提交只有 `Visualisers.h` 一个文件。

**4) `<` `>`：从裸字形改成有边控件。** 夹在 pill 与计数之间的裸 `>` 像标点，不像有命中区的
东西。给它们 pill 已有的语汇：带描边的圆角矩形，让"这是按钮"在指针到达前就看得见。
**wash 只铺在字形下、不到整槽高** —— 15px 是槽不是面板，画满会挤。

### 删掉的东西（一个都没留活代码）

`kActionStrip` / `kExportSize` / `kResetSize`；`SampleView::resetRect()` / `exportRect()`；
`Grip::reset` / `Grip::exportDrag`，以及它们在 `gripName` / `cursorFor` / `tooltipFor` /
`gripAt` / `paint` / `mouseDown` / `mouseDrag` 里的全部分支。`publishEditRects()` 改为
**从名字条取几何**，但 **trace 名 `reset` / `crosshair` 保持不变** ⇒ 既有探针一行都不用改。
旧符号在文件里还剩 4 处提及，**全在解释性注释里**。

### 验收

- 单 TU 语法检查 **8/8 `exit=0`**（`tools/_zt_out/_syntax_check.ps1`）。
- 全构建 `exit=0` / 0 个 `error C`、`error LNK`。
- 验收四件套 **4/4**：`controls=850 engineParams=872` / 预设往返 22/22 DIFF=0 / 构建洁净 /
  控制口就绪。
- `_zone_refs_check` **硬失败 0**；"可疑"从改动前 **28** 条变成 **27** 条。
  **用负对照量的**：在 `efa1cea`（本提交的父提交）开临时 worktree 跑同一个检查器，
  两份可疑清单做 `comm` ——「只在改动后可疑」**为空** ⇒ 本轮**一条都没顶歪**；
  「只在改动前可疑」有 **1** 条，见下。
- ★ **那条"变通过"的是假通过，要记住**。它是 `SAMPLER_ZONE_PLAN.md:131` 里的
  `Visualisers.h:3384-3417`「那一对翻译函数」。启发式在窗口里找的名字是 `setEdit`，
  而新文件 3398 行恰好是 **`setEditable`** —— **子串命中**，检查器就放行了。
  这一对翻译函数的真身是 `fromEngineEdit`（新 **4807**）/ `toEngineEdit`（新 **4820**），
  改动前在 **4509 / 4522** ⇒ **这条引用在 2026-10-16 本轮之前就已经是错的**，我的插入只是
  把 `setEditable` 挪进了那个窗口。**没有改文档**（改了反而会变成假可疑，因为那几行里
  本来就不含 `setEdit` 这个词）—— 留着待单独修，修法是让 doc 明写
  `toEngineEdit` / `fromEngineEdit` 并指到 4807-4832。
- 真实鼠标探针 `_editarm_probe.py`：拖 trim-in 右移后 **reset 手柄出现并发布几何**
  `reset (105, 364, 18, 17)` / `crosshair (671, 364, 18, 17)`，**两个不相交**；同时
  `fxedit state` 的 `in` 从 `0.00000` → `0.09772`。

### ★ 两个既有探针的 flaky，以及"不是几何回归"的判据

`_gainaxis_probe.py` / `_curvegrip_probe.py` 本轮报 FAIL，但**签名是"零位移"**
（例：`db=0.0 grip y=506.0 (was 506.0)`、`curve 1.0 -> 1.0`），且**失败点三次运行会换位置**。
判定为仓库已知的 **click-to-focus 吞掉首个真实按下**，不是几何回归。旁证：修好的探针打出
`scale 1.5028  wave area=(90, 394, 614, 223)` —— **223 = 原 199 + 24**，与"波形拿回 24px"
独立吻合。两个探针里的 `ERRA_SYNTH_ZONE_EDIT` 已删掉：B 方案（`9649c01`）之后那个旗标是把
波形格**翻面**成 zone 表、`interactive_` 关掉，于是图上没有 `fxedit` 可测；而 SAMPLE 页
**打开时本来**就是 noise 层的 White Noise（`in=0 out=1 db=0.00`），与原 seed 的样本相同，
不需要那个旗标。

### 交付时要说清的副作用

波形多出 24px 是**拿回**、不是新加；但键盘上方那排右上角的动作（重置 / 导出）换了位置，
erra 要重新熟悉一次。

---

## 2026-10-17 SAMPLE 面板头上两个圆点合成一个

### 问题：同一个问题被回答了两遍

`SAMPLE` 面板的 header 上有两颗点。左边一颗是 `ParamPanel::paint()` 里**纯画的**装饰灯
（7px，`accent_.base.withAlpha(moduleOn_ ? 1 : 0.32)`）；右边一颗是**真的** `ControlSwitch`，
由 `resized()` 摆到 `header.getRight() - 4 - d/2`。两颗都表示 `sample_on` 一个状态，
而且**只有右边那颗能按** —— 画在最容易看见的位置的那颗，恰恰是死的。

### 改法：让活的那颗去坐死的那颗的位置

- `resized()`：`onSwitch_` 从右端搬到 `header.getX() + kSwitchCentreX`（新常量 **15**，
  即旧灯圆心：面板内缩 10 + 7px 圆的一半 + 1.5px 底板内缩）。尺寸仍
  `jmin(header.getHeight() - 6, 15)`，不缩水，可点性不变。
- `paint()`（neu 分支）：装饰灯只在 **`onSwitch_ == nullptr`** 时画。没有开关的面板保持原样。
- `paint()`（flat 分支）：同一位置的 3px accent 竖条同理，有开关就不画。
- 新 `titleIndent(float withoutSwitch)`：无开关时仍是 23（neu）/ 8（flat）；有开关时统一 **26**，
  让开 `paintLamp` 点亮时画在圆外 2.5px 的那圈光环。

**影响面**：全仓库只有 SAMPLE 面板传了 `onParam`（`ErraSynthEditor.cpp:4311` 的
`"sample_on"`）；`ParamPage::addPanel` 的其余 6 个调用、dock 的 `addTier`、以及
`addModule`（未被调用的预留口）都不传 ⇒ 其他页面的标题与灯**一个像素都没动**。

### 验证：`tools/_zt_out/_onlamp_probe.py` 三项全 PASS

| 项 | 读数 |
|---|---|
| 画的是开关而不是装饰灯 | 圆心 **`(206,214,226)`** = `kArcUnselect`；旧灯是 `(181,205,245)` = 0.32 alpha accent |
| 按下去真的翻状态 | 点到 client `(33,153)`，控制口 `sample_on` **0.000 → 1.000** |
| 灯回报新状态 | 圆心变成 **`(76,141,246)`** = accent + 外光环 |
| 右端不再有第二颗 | `_dot1.png` 右端 header 带内非背景像素 **0** |

### 这个探针踩的四个坑（都有长期价值）

1. **DPI 虚拟化**。Python 进程不声明 DPI 感知时，`GetWindowRect` 返回 **1062x729**（150% 下的
   逻辑值），而 `ClientToScreen` / `PostMessage` / 屏幕抓图讲的是物理像素 ⇒ 搜索框和截图
   落在窗口的不同部位。**必须先 `SetProcessDpiAwareness(2)`**，之后 `GetWindowRect` 回到
   1593x1093，和 `shoot-editor.py` 拍出来的完全一致。
2. **`DwmGetWindowAttribute` 在本进程里返回 0x0**，于是 DIB 是空的，报出来是 Pillow 的
   `tile cannot extend outside image` —— 那条错误指向编码器，真凶却是窗口矩形。
   `GetWindowRect` 能答，所以捕获改走它。
3. **`ImageGrab` 抓的是屏幕，不是窗口**。窗口在后台时抓到的是盖在它上面的编辑器。
   要窗口自己画到内存 DC 就用 `PrintWindow(hwnd, memDC, PW_RENDERFULLCONTENT)`，
   与前台/遮挡/最小化无关。
4. **别用 bbox 中心当圆心**。那颗圆周围有零散的同色像素，bbox 中心落到 `(37,152)`，
   距真圆心 `(33,153)` 边缘 8.3px —— **在 15px 靶子之外**，于是"颜色全对、点击全不生效"。
   改用匹配点的**中位数**。这一条和"用整体统计量代理局部量"是同一类错误。


---

## 10-17 zone 入口放大 + `closeZoneView` 漏复位（P，已做）

### 症状

erra：「我们现在进入 zone 的那个地方太小了，也不明显」。名字条左端那个圆点
（`Source/ui/Visualisers.h:923`）是 **6px 实心圆 + 0.22 alpha** —— 比 pill 自己的
1px 边框还淡，所以"告诉过他在哪"和"他能看见"是两件事。

### 改法：一颗图标，不是一颗灯

- `dotRect()` 6 → **10px**，圆 → **圆角方**（`Visualisers.h:923`）。10 是 15px 高的
  pill 里上下各留 2px 的最大边长；再大就贴边了。
- 未激活：1px accent@0.55 描边 + 10% 底，内部 **2x2 四格**（accent@0.55）。
  四格就是上面那张 zone 表的形状，在图标尺度上唯一还认得出的版本。
- 激活：整块填 accent，四格**反白**成 `osui::kWidgetBg`，读起来是挖空而不是第二种颜色。
- `label` 缩进 14 → 18（`Visualisers.h:1003`），文字仍居中。

### 顺手发现并修掉的真 bug：zone map 只能打开一次

`ErraSynthEditor::closeZoneView()`（`ErraSynthEditor.cpp:5326`）原来只做
`setZoneView(nullptr)` + `zoneOverlay_.reset()`，**没有调 `setZoneViewOn(false)`**
⇒ `zoneViewOn_` 永远停在 true：

1. dot 一直亮着，压在已经不在的表上；
2. `SampleView::resized()` 里 `canEdit = ... && ! zoneViewOn_` 一直为假 ⇒ 波形的
   八个抓手永远不回来；
3. `toggleZoneView()` 读到这个陈旧的 true，**每次都走 close 分支**（而 overlay 已经
   是 null，直接 return）⇒ **第二次点开、之后就再也打不开**。

修复：在 overlay 还活着的时候先 `setZoneViewOn(false)`（`ErraSynthEditor.cpp:5341`），
它会 `zoneView_->setVisible(false)` 并同步 dot，然后才 `setZoneView(nullptr)`。

**证据**：修复前第三次点击与波形图的差异 = **3453 px**（只有 dot 变了，表没回来）；
修复后 = **329255 px**（表回来了）。

### 验证：`tools/_zt_out/_zonedot_probe.py`

| 项 | 读数 |
|---|---|
| 方框画出来了 | bbox **15x14 物理像素**（= 10x10 逻辑 @150%），旧点只有 9x9 |
| 点击到达控件 | trace `zonedot press` 计数 **0 → 1** |
| 打开的是表 | `zoneoverlay open ... zones=1 lo=0 hi=127 rows=5` |
| ESC 回来 | 与波形差异 **2311 px**（只剩 dot） |
| 修好之后能重开 | 329255 px |

### 还没证实的一条：点 dot 关闭

**"点 dot 把表关掉"在这个探针里不稳定**：同一个探针连跑 4 次，有一次 press2 生效
（回到波形，差异 176 px），另外几次 `zoneoverlay` 行数不变、`zonedot press` 计数
也没涨 —— 即**第二次点击根本没到控件**。`SendMessage` 同步发送同样如此，所以不是
队列延迟。

ESC（`zoneoverlay_->onClose` → `closeZoneView`）100% 可靠，说明关闭路径本身没问题。
剩下的差别只有一个：窗口不是前台窗口，而 Windows 对非前台窗口的合成点击有自己的
规则。**这条留给真实鼠标实测**，不拿探针的失败当产品缺陷，也不拿它当通过。

### 与"加很多个 zone"的关系（调研结论，未改代码）

- 引擎侧**每个 zone 有自己的 PCM**（`sample_source.h:157` 的 `Bank::data` 与
  `zones` 平行），`loadSampleFile(file, stem, zoneIndex)` 已经支持装进指定 zone
  （`PluginProcessor.cpp:2424` → `Sample::setZoneSample`），波形区的拖放用的是
  `zoneSelected()`（`Visualisers.h:6252`）。
- 所以"多个波形"是**已经能做到**的，只是路径不明显：dot → `+` 加行 → `AUTO` 均分
  → 关表 → 拖 wav（装进当前选中行）→ 再开表选下一行。
- 真正缺的是入口和反馈，不是能力：`+` 加出来的行默认落在"第一个 12 键空位"，
  全被占时**叠成全宽**而不是切分邻居（`SampleZoneOverlay.h:1514` 的注释写了这是
  M2a 的刻意选择）；zone 表里也只有 AUDIO 时长，没有文件名。

### 同轮补上：compact 模式下 `+ / - / AUTO` 回来了

调研"怎么加很多波形"时发现真正的答案不是"步骤藏得深"，是**按钮根本不存在**：
`titleH()` 在 compact 下返回 **0**，而 `+`/`-`/`AUTO`/`x` 全部从 `titleBand()` 右侧切
（`SampleZoneOverlay.h:368-401`）⇒ SAMPLE 页这张表**没有任何入口能加第二个 zone**。
`hitTest` 那条 `if (titleBand().contains(p))` 因此永远为假。

- 新增 `kCompactTitleH = 24`（`SampleZoneOverlay.h:1320`），`titleH()` 改为
  `compact_ ? kCompactTitleH : kTitleH`。compact 不再把带子压成 0，而是**只留按钮**：
  没有 "ZONE MAP" 标题、没有说明文字、**没有 x**（点 dot 和 ESC 都是"回去"，一个
  不是窗口的表不需要 x）。
- 新增 `buttonH()`（`jmin(kTitleH, titleH())`）：在 24px 带子上 `removeFromRight(26)`
  会连表格第一行切走 2px。
- `closeRect()` 在 compact 下返回空矩形；`plusRect()` / `minusRect()` 在 compact 下
  **不跳过 x 槽位**（本来就没有 x），`autoMapRect()` 跳过 2 个而不是 3 个。
- 新增 `paintActions()`（`SampleZoneOverlay.h:2570`）：只画三个圆盘 + 底部 hairline，
  与 `paintTitle` 共用 `paintRoundButton` 和同一批矩形函数。

**代价**：表格少 24px 高 = 满表时少一行。换来的是"能不能加 zone"从"不能"变成"能"。

### 验证：`tools/_zt_out/_zoneadd.py`

| 项 | 读数 |
|---|---|
| 带子画出来了 | 截图里 AUTO / − / + 三个圆盘，`+` 在 capture `(935,234)`，26px 直径 |
| `+` 能点 | 合成点击一次即 `zoneoverlay add`（`zones 1 → 2`） |
| 表里多了一行 | 第二行 root `D#3`、range `C-2..G8`、AUDIO **`no audio`** |
| 计数 pill 自己亮起 | 名字条右端出现 **`[2/2]`** |

新行的 `no audio` 就是这套流程剩下的那半个答案：**`+` 加出来的行是静音的**，
要让它有声音得把 wav 拖到波形区（装进当前选中行），而波形区在表打开时被盖住 ⇒
必须先把表翻回去。这条链路是通的，但要走五步，中间没有任何提示。

### 两个探针坑（写在这里省下一个人半小时）

1. **合成点击在这个窗口上约一半会被丢**：同一个 `_zoneadd.py` 里，点 dot 第一次
   被丢、第二次成功；点 `+` 一次成功。被丢的时候连 `zonedot press` trace 都不会有，
   所以只能**按 trace 判据重试**，不能按"点一次看结果"。
2. **press 返回 ≠ 窗口重绘完**。第一版 `_zoneadd.py` 在 press 后立刻 `PrintWindow`，
   截到的是单击前的画面，于是从图上读出来的坐标全错，6 次点击全落在空白处。
   `sleep 2.0` 再截，一次就对。

### 同轮补：zone 入口从「图标」改成「有字的 chip」

erra 的第二次反馈是同一句话：「进入 zone 的按钮还是不明显」。到这为止这个入口已经换过三次：
`Z` 字母按钮 → 6px 圆点（accent 0.22）→ 10px 四格方。三次都往「多一点墨」的方向改，
每次都被同一句反馈打回来 —— 说明改错了轴：**图标要先被认出来才能被按下，字不用**。

现在是名字条左端的一个 chip（`Visualisers.h` 的 `Zone::entryWidth()` / `dotRect()`）：

| | 改前 | 改后 |
|---|---|---|
| 尺寸 | 10×10 | **51×15**（`wtdot screen` 实测） |
| 内容 | 2×2 四格 | 四格 glyph + 文字 **`ZONES`** |
| 关 | 1px 描边 + 10% 底 | 13% 底 + accent@0.72 描边 + accent@0.85 文字 |
| 悬停 | — | 22% 底 + accent 描边 |
| 开 | 整块 accent + 四格反白 | 整块 accent + **白字**（四格同时反白） |

几何仍然是**一处定义**：`dotRect()` 同时喂 paint、`overDot()` 命中测试和 `wtdot` trace
（这条规矩本仓已经吃过三次亏）。名字的缩进从 `18` 改成 `chipRight + 8`，仍居中。

**代价（要记住）**：chip 变宽后，名字条左端 51×15 的区域点下去是**开 zone 表**，
其余部分仍是 wavetable 列表。也就是说原来「点名字条任意处 = 浏览采样」的规则让出了一条边。
换的是这个入口终于能自己说明自己干什么。

### 同轮补：名字条重排（ZONES 最左、箭头夹名称、拖拽最右）

上一版把 chip 塞进**名字胶囊的左角**，erra 第三次反馈的已经不是"再明显点"，而是给了顺序：

> 「这个 zoon 是不是应该在最左边，然后采样名称两边是箭头，那个拖拽在最右边，
> 以及那个 reset 也是在左箭头左边」

外加一条实现约束：「reset 隐藏时不要占位」。

| | 顺序（左→右） |
|---|---|
| 改前 | `<` [reset] 名称 [n/m] [✥] `>` |
| 改后 | **[ZONES]** [reset?] `<` 名称 `>` [n/m] [✥?] |

原来那版读起来乱的原因不是"少墨"，是**分组错了**：箭头是最外侧的两个东西 ⇒ 读成条的
两端/标点，而两个编辑 glyph（reset、拖拽）挤在名称和计数**中间**。改后箭头紧贴它要移动的
名称，条的两端留给"不是'哪一段音频'的东西"——ZONES 与拖拽。

实现上三件：

- chip 从"名字胶囊左角内嵌"改成 `zonesBtn_` **自己的槽位**。宽度只在
  `Zone::zonesChipWidth()` 一处定义；`paintGlyph` 用它自己的 bounds 画 ⇒ **画的=能点的**
  是构造出来的，不是两处算对。
- `zones_[i]` 下标全换成具名指针（`zonesBtn_ / prev_ / next_`）：新槽一插进去，原来那三个
  下标全指向隔壁。
- 隐藏的控件**不占位**（ZONES / reset / 拖拽 / `[n/m]` 都按 `isVisible()` 决定要不要
  `removeFromLeft/Right`）。erra 点名的就是 reset，但另三个是同一个规则。

验证 `tools/_zt_out/_zonesentry_probe.py`（**8/8 PASS**）：

| 项 | 读数 |
|---|---|
| chip 发布的矩形 | `wtdot screen 92 258 57 17`（**逻辑** px，见坑 1） |
| 点得到 | `zonedot press` 1 条 |
| 翻到表 | 截图差 **330,070 px**；`zoneoverlay` trace 0 → 5 行 |
| 再点回去 | 差 **3,121 px**（回到波形） |
| 名称条在 chip 右边 | chip 右 148 < 名称左 169 |
| OSC 页没有 chip | 无 `wtdot` 行（该页整条 strip 从列边缘起，见坑 3） |

**坑 1（新，值得记）：这台机器是 150% 缩放。** trace 里的 `screen` 矩形是 JUCE
**逻辑**坐标，`PrintWindow` 截图是**物理**像素：`window screen 78 140 1062 729` vs 截图
`1593×1093` ⇒ 比例 **1.500**。拿两者直接相减去点，偏 30–50px —— 探针"点了 chip"，
实际落到旁边的 `<` 上，**采样从 White Noise 变成 Pink Noise**，而 trace 里还留着上一次的
`zonedot press`。修法：`scale = 截图宽 / 逻辑窗宽`，不要假设 1.0。

**坑 2（新）：`Rectangle<int>::toString()` 是 `x y w h`，不是 l/t/r/b。** 按后者读，探针
报出一个 `-34×-240` 的 chip——那个负数就是"你读错了一对数"的自证，但它长得像个布局 bug。

**坑 3**：OSC 页 strip 的左端在"列"里，App 只发布名称胶囊、不发布 strip 原点，所以
"chip 的槽位还回去了"这一条**没有**从 App 自己的 trace 里可测的判据。不硬造一个用我自己
算术的断言（那会随布局怎么变都通过）；证据是 `_zonesentry_osc.png`：胶囊贴着列边缘，
SAMPLE 页那片 61px 的槽位在 OSC 页不存在。

**坑 4（老坑复现）**：非前台窗口的**第一次**按下仍会被 click-to-focus 吞掉（本次第一下
`zonedot press` = 0）。探针先点一次 App 自己的标题带预热，再对 chip 重试最多 3 次。


---

## ★★ 2026-10-24 全编辑器：窗口按逻辑像素开、内容按物理像素画，每页右侧约 1/3 在窗口外

**这一条不是在 MATCH 页发现的，是在给 MATCH 页截图时撞上的。** 装机旧版
（`D:/errasynth/ErraSynth.exe`）在同样窗口尺寸下 AI 页右侧同样被裁
（`model deepsee…`、`seed-au…` 都在窗口外），所以**不是哪一轮引入的回归**，
是从 `uiScale` 落地起就存在的。

### 症状

- 窗口 `getScreenBounds()` 报 **1060 × 701**（逻辑），`PrintWindow` 截出来
  **1593 × 1052**（物理，150%）。
- 每个页面自己的布局宽度是 **1060 逻辑**，但屏幕上一行只能显示到第 ~1060 **物理**像素
  ⇒ 每页右边约 1/3 画到了窗口边界之外，截图上直接看不到。

### 判据（别看窗口，看组件自己）

`PrintWindow` 对 JUCE 窗口返回全黑（`PW_RENDERFULLCONTENT` 也黑），所以这条
**只能**用组件自己的渲染器量：

```
{"cmd":"page","name":"MATCH","snapshot":"C://...//pluck16.png"}
```

出图 **1060 × 567** —— 五张卡完整、BANDS 八带全在。也就是说**布局是对的，
是窗口没跟着缩放**。

### 待办

`setSize (kWidth, kHeight)` 与 `setResizeLimits (kW, kH, kW, kH)`（min == max，
见本文 1058 行那条）都写的是**逻辑**尺寸，没有乘 `uiScale`。要么在 `resized()` 里按
`uiScale` 反算物理尺寸，要么让 `Desktop::getInstance().getDisplays()` 的缩放参与
`setSize`。**两条都要重测五档 `SIZE`**，所以没塞进 MATCH 那一轮。

## ★★ 2026-10-24 SAMPLE 页：按住波形 = 干净试听（不进 patch）

erra 原话：

> 「长按的时候播放这个功能好做吗，评估一下」→ 选 A1 后又补了一句
> 「希望这个不过效果，相当于一个小预览那种，希望只点击波形那块的区域生效」

「不过效果」这一句把方案从"发一个 note"推到另一条路上：note 一定过 envelope /
filter / 效果 / master，而他要的是**文件本身的声音**。

| | 走的路径 | 听到什么 |
|---|---|---|
| note（原计划） | `MidiKeyboardState::noteOn` → voice | patch 的声音：envelope 的 attack、filter、效果、master 全在 |
| 现在 | 直接读 PCM，在 `processBlock` 末尾叠加 | 干声，原速，原调 |

### 三处改动

1. `Source/SamplePreview.h`（新）—— 一个 mix 进输出块的播放器。两条淡变自己做
   （进 2 ms / 出 6 ms），因为没有 envelope 可以躲在后面。锁的形状照抄
   `TakeRecorder`：音频线程 `test_and_set` 失败就丢一块，message thread 才等。
2. `PluginProcessor::startSamplePreview()` —— 决定**播哪一段**：选中 zone 的
   `[play_start, play_end)`，就是音频线程播的那两个整数，所以刚拖过 trim 再按住听到的是
   拖完的结果。zone 的 level/gain **不套**：那是配器决策，试听不是混音。
3. `SampleView::mouseDown` 的 `Grip::none` 分支 —— 只有"一个手柄都没抓到"且
   `waveArea().contains()` 才触发；右键让开（留给以后的菜单）。结束预览有三条路
   （松手 / 页面走开 / zone 表接管），都走同一个 `stopPreview()`。

### ★ 一个真实的 bug：`upsampleLength()` 的名字骗人

第一版按 SampleSource 的算术写：`total = upsampleLength()`、`play_start * 2`、
码率 `× 2`。**读越界了**，读到未初始化内存，peak 报 **3.4e38（FLT_MAX）**。

根因在层的排列：

- 加载时上采样层是 `insert(destination.begin(), ...)` 插到 **vector 头部**
  （`D:/vital/src/synthesis/producers/sample_source.cpp:222`）；
- 所以 `kUpsampleTimes = 1` 时，`left_buffers[1]` 是**原始层**，`left_buffers[0]` 才是
  2× 层；
- `buffer()` 返回 `left_buffers[kUpsampleTimes]` ⇒ 它指向**原始层**，长度是
  `originalLength()`；
- 上游自己的用法就是这么用的：`sample_viewer.cpp:59-60` 拿 `buffer()` 配
  `originalLength()`。

⇒ 预览用 `originalLength()` + 不乘任何因子 + 文件自己的采样率。修完
source peak **0.89998**、播放 peak **0.62846** = 0.9 × 0.7（`kGain`）分毫不差。

**这个 bug 是被"再加一条上限"抓出来的，不是被"大于零"抓出来的**：探针原来那条
`peak > 0.01` 面对 FLT_MAX 是绿灯 —— 又一次"沉默/垃圾都算满足"的老坑，这次换成
"无穷大也算满足"。

### 验证：`tools/_zt_out/_preview_probe.py`（13/13 PASS）

| 项 | 读数 |
|---|---|
| 阳性对照（trim 手柄） | `fxedit press trimIn` 1 条 |
| 复制的源峰值 | **0.89998**（是采样，不是内存垃圾） |
| 按住波形 | `samplepreview on at 310,207` |
| 播放峰值 | **0.62846（−4.0 dBFS）** |
| 松开 | `samplepreview off` |
| 右键 / 图案下方的刻度带 | 不触发（`refused` 各 1 条） |
| 按 trim 手柄 | `fxedit press trimIn`，**不**试听 |
| `volume = 0`（master 拉到底） | 仍播，peak 0.62846 |
| `sample_on = 0`（采样振荡器整个关掉） | 仍播，peak 0.62846 |

最后两条是这个功能的**全部意义**：master 归零时 patch 的每一条声道路都是哑的，
采样振荡器关掉时连 voice 都不存在 —— 换成一个 note，两条都会安静。

### 三个探针坑（都不便宜）

1. **合成按下（`SendMessage WM_LBUTTONDOWN`）在这台机器上不可靠**：同一个坐标、
   同一个 harness，一次能出 `fxedit press`、下一次什么都不出
   （`_dbg_press.py` 连打四次，零条）。改用 `SetCursorPos` + `mouse_event` 之后
   每次都准。代价是**会移动用户的鼠标**。
2. **右键的 up 码不是 `down + 2`**：左键 0x02→0x04 恰好成立，右键 0x08+2 = **0x0A**
   不是任何释放事件 ⇒ 右键按了一整轮，之后所有点击的 `e.mods.isPopupMenu()` 都是真，
   于是"预览全部被拒"。trace 里那串 `refused ... popup 1` 就是这么来的。
3. 因此探针第一条必须是**阳性对照**（先打一个早就存在的靶子），否则"没有 press 行"
   分不清"鼠标没到"和"控件坏了"。

### 一个已知的空白：按住时波形上没有播放头

播放头读的是 `proc_.samplePhase()`，而那来自 **voice**（`sample_phase` status output）。
预览不走 voice，所以按下去有声音、画面上的播放头不动。

→ **已经在下一节补上了**，只不过补的不是"另画一条播放头"，而是把波形本来就有、
按 note 播放时会亮的那套 `boost_` 亮光接给了试听。

## ★★ 2026-10-24 下午 试听要有亮光 + REC 页也能按住听（本轮）

### 需求（erra 原话）
> 「我们点击选段播放的时候那个波形能不能也有亮光，以及我们record那个tab能不能也加入这个逻辑」

追加三条拍板：REC 试听**套 trim/fade/level**；亮光**跟正常播放一致**（不额外加竖线）；
起播位置 = **"我们画曲线的那个"**（trim 划出来的编辑区间，没拉过就是整条）。

### 一、亮光：灯是现成的，只是没接电
波形里早有一套"已播区点亮"，和 Vital 同款，按 **note 播放时就在亮**：

- `SampleView::advanceTrail()`（`Visualisers.h:6881`）每 tick 把 `boost_` 按播放进度点亮、不播时衰减；
- `drawPlot` 按 `boost_` 把那段波形 `brighter(0.85) × 0.60` 提亮。

唯一入口是 `syncFromEngine()` 里那一句读 **引擎** 的 `proc_.samplePhase()`。试听刻意不走引擎
⇒ 那里恒为 −1 ⇒ 一个像素都不亮。改法不是新画法，而是**换电源**：

| 位置 | 改前 | 改后 |
|---|---|---|
| `syncFromEngine()` | `advanceTrail (proc_.samplePhase())` | 先读 `proc_.samplePreviewPhase()`（`:6484`），**试听优先**，没在试听才回落到引擎（`:6504`） |
| take 模式 | `return` —— take 的亮光**从来没有过** | `advanceTrail (audition)` 再 return |
| `SamplePreview` | 只有 `active`/`peak` | 新增原子 `progress`（每块写一次 `position_/length_`） |
| processor | —— | `samplePreviewPhase()`（`PluginProcessor.cpp:1179`）把切片进度映射回**整张图**的分位，或 -1 |

映射放在 processor 而不是 view，是因为只有选窗口的那段代码知道"切片的 0..1 在整条文件里是哪一段"。

### 二、REC 页：不但能加，原来按住还播错了
`interactive_` 的门槛是 `plot 够大 && !live() && !zoneViewOn_`（不是"是不是 take 模式"），
所以 **录完的 take 照样是 true**，而 `mouseDown` 用的是同一个门槛 ⇒ 旧版在 REC 页按住波形会调
`startSamplePreview()`，播的是 **SAMPLE 页那个 zone 的引擎采样**（负对照实测：`src zone 0 from 0 to 44100`，
峰值 0.62846 —— 正是 noise 层那个 1 秒采样）。真 bug，不是"少个功能"。

现在按 `takeMode_ && hasTake()` 分流：take 走 `startTakePreview()`（`PluginProcessor.cpp:1129`），
PCM 用 view 自己那份 `pcm_.buffer`，形状用 view 正在画的 `edit_`，经 `osui::sampleedit::envelopeAt()`
逐样本套（**同一个包络函数**，画的和听的不可能是两条曲线）。每块只算一次 `levelGain()`，不是每样本。

### 三、16 项探针（`tools/_zt_out/_light_probe.py`，gitignored）
像素证据 + trace 读数，两页各一套，各带阳性对照（trim 手柄的 `fxedit press trimIn`）。

| # | 判据 | 读数 |
|---|---|---|
| A0 | harness 能按到这张图 | `fxedit press trimIn` 1 条 |
| A2 | SAMPLE 按住时波形亮起 | 峰值 **827 px**（阈值 6 luma） |
| A3 | 亮区在按住期间**前进** | frontier `0.00 → 0.99` |
| A4 | 松手后亮光退掉 | **0 px**（逐像素等于静置） |
| A5 | 试听仍有声 | 0.62846（−4.0 dBFS） |
| B1/B2 | take 录成并上屏 | `samples=144000 rate=48000`（3 s） |
| B4/B5 | 按住播的是 **take** 不是 zone | `src take samples 144000 …`，无 `src zone` |
| B6 | 走的是编辑器形状 | `in 0.0000 out 1.0000 gain 1.0000` |
| B7 | take 试听有声 | 0.06313（−24.0 dBFS） |
| B8 | take 波形亮起 | 峰值 **783 px** |
| B9 | 亮区前进 | frontier `0.03 → 0.68` |
| B10 | 松手退掉 | 0 px |

**16 checks, 0 failed.**

### 四、负对照（把两处临时改回旧行为，重建，再跑）
把 `advanceTrail` 换回只吃 `samplePhase()`、把 take 分流去掉 ⇒ **恰好 6 条红**：
A2/A3（SAMPLE 亮光 **0 px**）、B5/B6（变成 `src zone`）、B8/B9（REC 亮光 **0 px**）；
其余 10 条照旧绿，其中包括 A5/B7（**照样有声音**）—— 这就把"红的是亮光与来源"与
"探针根本没按到"分开了。改回后 `md5` 与备份一致再重建。

### 五、这次的三个校准坑（都会让探针"以错误的理由失败"）
1. **浅色皮肤上提亮幅度只有 ~33 luma**，不是 100。第一版阈值取 18、面积门槛 200 px，
   在只有 84 px 超阈值的画面上判"没有亮光"。`SweepTrail::kMaxAlpha` 的注释里其实写着这件事
   （0.20 alpha 只差 10 级）。**阈值 18 → 6**。
2. **栈采样只有 1.0 秒**（trace：`from 0 to 44100 rate 44100`）。第一版在按下后 0.45s 与 1.35s
   各拍一张：第二张拍到的是亮光**正在衰减**（0.9^n），读成"没有亮光、而且更少"。
   改成**按住期间连拍 6–8 帧**，看整条序列。
3. **`samplepreview off` 那行是松手之后才写的**。松手立刻读 trace 会少一行 ⇒ 峰值读成 `None`
   （B7 就是这么红过一次）。读之前先等 1.8 s。

### 六、已知的边界（没做，写清楚）
- **REC 录音中（live）不试听**：缓冲正在被音频线程写，`interactive_` 已经把它挡在外面；
- take 拉过 trim 时，亮光从 **0** 开始扫（因为音频位置就是整条文件的 0..1，`in` 之前那段是静音的），
  不假装从 trim 左端开始 —— 亮光表示"播到哪了"，不是"哪里有声"。
