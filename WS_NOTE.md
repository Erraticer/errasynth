# WS_NOTE · ErraSynth·ReFace（ws/ui-vendor）

> 分支 `ws/ui-vendor` ｜ worktree `D:\errasynth-ws\ui-vendor` ｜ 合并顺序 1（枢纽）
> 基线 `baseline-20260929` = `1d1419d`（worktree 现 HEAD，`git status` 干净）
> 开工日期：2026-09-29

## 本线目标（任务卡 WS-A）

1. **先修启动崩溃**：`-DERRA_SYNTH_OFFICIAL_UI=ON` 构建 → Standalone `0xC0000005`。
   已定位到函数级：崩在 `ErraSynthAudioProcessorEditor::resized()` 内（标记 `R` 之后、
   `R2` 之前），首选嫌疑 `gui_->setBounds()` → `FullInterface::resized()`
   （`D:/vital/src/interface/editor_sections/full_interface.cpp:391`）首行
   `checkShouldReposition(false)`（同文件 `:381`）。
2. **一次一个文件搬运**：搬出 unity（`D:/vital/src/unity_build/interface_*.cpp`）+
   搬进仓库 `Source/vital_ui/` 是同一动作。
3. **第 5 个 tab 接缝**（给 AiPage 预留）：`header_section.cpp:163/165` + `full_interface.cpp:650`。
4. **B/C 的 UI 入口补挂**：本线只留接缝，不实现别人功能。

## 当前状态

🟢 **milestone-12 定案（2026-10-01）** — **UI 走自研 `Source/ui/ErraSynthEditor`，
vital 分叉 UI 停止投入**。开关与默认值已全部核对指向自研（`OFF`）。
详见文末 milestone-12（含判据、根因、工具、遗留）。**此后每次改动都要提交。**

🟢 **milestone-3 完成（2026-09-30）** — **SAMPLE 独立 tab + 四列一行（OSC1|OSC2|OSC3|FILTER）
+ 调制带三竖列 + OSC 内部波形在上/三组旋钮堆叠**，验收四数字仍全绿。

| 项 | 结果 |
|---|---|
| 检1 引擎完整性 | `controls=786 engineParams=808` PASS |
| 检2 预设往返 | `RESULT:PASS 项数=22 DIFF=0` PASS（milestone-3 期间跑过一次） |
| 检3 构建洁净 | `末行='exit=0' errorC=0 errorLNK=0 Linking=有` PASS |
| 探针 | 全部撤除（`grep -n "ERRA_SYNTH_GEOM\|fstream" full_interface.cpp` ⟹ clean） |

### 本段布局定案（milestone-3）

用户目标（逐条落定）：
1. **SAMPLE 拆成独立 tab**（原来是 synthesis 页里的一块）⟹ `SampleInterface` 新页，
   tab 顺序 `VOICE / SAMPLE / EFFECTS / MATRIX / ADVANCED`（`header_section.cpp:163-165`）。
2. **OSC1 | OSC2 | OSC3 | FILTER 四列一行**（原版是三个 OSC 竖排 + 下面 FILTER 两开）。
3. **FILTER 带 tab 切 F1/F2**（同屏问题用户后续自行处理）。
4. **调制带 380 宽**（解法 A：`jlimit(320, 380, width/4)`，主区 936→952、四列各 235）。
5. **OSC 内部：波形在上（钉 2.56:1），三组旋钮（PITCH/UNISON/PHASE）在波形下方纵向堆叠**。

**为什么三组必须堆叠而不是横排**：列宽 235 时，波形下方可用宽 ~179，三簇各需 `2×71=142` ⟹
**横排放不下**（实测标签被截成 "PITC"/"UNI"）。改成三行纵向堆叠后，每行占满宽度，标签完整。

**关键实现点**：
- `oscillatorBounds()` / `filterBounds()` 移到 `SynthesisInterface`（新增），四列公式
  `column_width = (getWidth() - 3 * padding) / 4`。
- **OSC section 高度改为"内容自适应"**（不再是 `getHeight()` 撑满）：`tall` 公式
  `margin + wave_h(2.56:1) + slider_extra + 3*knob_h + 2*margin + margin + knob_h + label_h + margin`
  ⟹ 列宽 235 时 **OSC 高 ≈ 407**（实测探针 `osc0 x=0 w=235 h=406`）。
- 新增 `OscillatorSection::placeOscillatorCluster`：**旋钮尺寸取自簇宽而非簇高**，且有 widget 时
  两旋钮"靠拢居中"，绕开 `placeJointControls` 的 `width_control = height` 坑。
- `paint()` 三行标签分别从各自控件 bounds 推导（不再假定同一行）。
- SAMPLE 桥接：`synthesis_interface_->on_sample_input_toggled` → `sample_interface_->getSampleSection()
  ->toggleFilterInput(...)`（因为 SAMPLE 页现在不在 `synthesis_interface_` 下了）。

### milestone-2 状态（面板比例）

🟢 **milestone-2 完成（2026-09-30 凌晨）** — 面板比例已定案，四页截图复验通过，探针全清，
补丁同步，**验收四数字全绿**。

| 验收项 | 结果 |
|---|---|
| 检1 引擎完整性 | `controls=786 engineParams=808` PASS |
| 检2 预设往返 | `RESULT:PASS 项数=22 DIFF=0` PASS |
| 检3 构建洁净 | `末行='exit=0' errorC=0 errorLNK=0 Linking=有` PASS |
| 合计 | **ACCEPTANCE: PASS (3/3)** |

### ★ 面板比例定案：`ratio` 钉死 1.0（这是本线最关键的结论）

**症状**：切到 OFFICIAL_UI 后界面被放大、溢出窗口、右侧被顶出边界；改一版后又变成整体缩小 +
左右留白，用户反馈"交互受影响"。

**根因（两个叠加）**：

1. `FullInterface::resized()` 原式 `ratio = (getWidth()/1400) × display_scale_`。而
   `getDisplayScale()`（`synth_section.cpp:735-743`）= **`显示器scale × global/local`**。
   本机 **Windows 150%** ⟹ `显示器scale = 1.5`；ErraSynth 又已按 DPI-aware 工作区定过 editor
   逻辑尺寸 ⟹ **显示器 scale 被算了两次**，`ratio` 虚高，每页宽出 1.5×、界面被顶出右边界。
2. 若改用高宽比 letterbox（`ratio = height_ratio`）：窗口 1400×943 vs 设计 1400×1060 ⟹
   `ratio = 0.8896`，**整体缩到 89% + 左右各 77px 留白** —— 就是"变小了"的观感。
   注意 vital 的 section 内部尺寸、命中区、旋钮半径全由 `ratio` 派生，**动 ratio = 间接拉伸一切**。

**定案**：`ratio` 直接钉 **1.0**（vital 自身设计基准），不参与任何推导。
`PluginEditor` 把窗口逻辑宽定为 **`kDefaultWindowWidth` = 1400**，于是 `ratio` 自然就是 1.0。
高度装不下（设计 1060 vs 工作区 943）时，**从带高让位**（键盘带 → 调制带），不让宽度跟着缩。

**实测几何（探针，已撤）**：
```
ratio=1.0000 size=1400x943 gw=1400 gh=943 top=48 knob=71 kb=49 dock=240
main=88,48 1302x535 | knob_y=587 | dock_y=658 | kb_y=898 h=45
```
各带高全为设计值（48/71/240/49），主区 1302×535，**无溢出、无缩放**。

### milestone-3 增量（字体 + tab 钩子修复）

**字体（`resources/skins/default.vitalskin`）**——注意 skin **不在补丁覆盖范围内**
（补丁只 diff `$SRC/src` vs `$DST/src`；skin 在仓库根，`D:/vital` 里根本没有它）。
改法：直接改 worktree 的 `resources/skins/default.vitalskin`（CMake:215 用它做
`juce_add_binary_data`），**必须重编译**才生效（`skin.cpp:212` 读 `BinaryData::default_vitalskin`）。

| 键 | 原 | 现 |
|---|---|---|
| `Button Font Size`（顶层） | 11.0 | **10.0** |
| `Modulation Font Size` | 11.0 | **9.0** |
| `Text Component Font Size`（顶层） | 15.0 | **12.0** |
| Oscillator `Button Font Size` | 14.0 | **11.0** |
| Oscillator `Text Component Font Size` | 13.0 | **11.0** |
| Sample `Button Font Size` | 14.0 | **12.0** |
| Sample `Text Component Font Size` | 13.0 | **12.0** |
| Modulation Matrix `Button Font Size` | 14.0 | **12.0** |
| Preset Browser `Button Font Size` | 14.0 | **12.0** |

`Label Height`（11.0）**未改** —— 它同时被代码用作布局尺寸（`getLabelBackgroundBounds` 等），
改它会有布局位移风险。字号改完后 PITCH/UNISON/PHASE、OSC1/OSC3、ENV1/LFO1/RANDOM1
全部完整可读。

**★ `PluginEditor.cpp` tab 钩子漏了 SAMPLE（本轮修）**——加 SAMPLE tab 时漏改这个测试钩子，
导致 `ERRA_SYNTH_TAB=EFFECTS` 实际打开了 SAMPLE、`ADVANCED` 打开了 MATRIX。
`PluginEditor.cpp:171` 的 `kTabNames[]` 从 4 项补到 5 项。**这是个教训**：
加 tab 时要同步改的清单 = `header_section.cpp` 的 `setRange/setNames` + 这个 `kTabNames`。

**新增 `_ws/_check_baks.py`**——校验 `_bak_*.orig` 是上游基线而不是被误 `cp` 成改后版本。
本轮**两次**踩到"整理时把 .orig 覆盖成改后版"的坑（第一次我手工发现，第二次靠这个脚本抓出），
现在每次 regen 补丁前跑一遍。

### milestone-3 已确认的"不是 bug"项（别再查一遍）

- **EFFECTS 页左侧 10 个效果名 + 右侧空**：vital 正常设计。左侧是效果链顺序条
  （`kEffectOrderWidthPercent = 0.2f`），Init Preset 下效果全关闭所以右侧不渲染控件。
  已与 milestone-2 的 `_c_effects.png` 逐项对比确认。
- **SAMPLE 页控件稀疏**：`SampleViewer::render`（`sample_viewer.cpp:111-116`）在
  `sample_ == nullptr` 或 `sample_length == 0` 时**直接 return**，所以没加载采样时波形区是空的。
  放大截图确认 `White Noise` 预设选择器 + PITCH 标签 + `‹` 按钮 + 波形基线**都已渲染**，
  只是 `SampleSection::resized()` 按原版紧凑尺寸排布，放到 952×775 里集中在上方。

### milestone-3 剩余待改

| 问题 | 位置 | 性质 |
|---|---|---|
| **VOICE 页 LEVEL/SPECTRAL 标签重叠** | `oscillator_section.cpp` 底部带 | 底部区（level/pan + spectral/distortion）仍按 `getHeight()` 底部锚定，与堆叠三行挤 |
| **ADVANCED 页 OSC OPTIONS / UNISON 拉成竖条** | `oscillator_options_section` / `oscillator_unison_section` | 与 OSC 同款"内部按 `getHeight()` 自适应"问题，需内容自适应定高；`Unison` 标签还被裁成 `Uniso` |

### 已完成（milestone-3 增量）

- **新增** `src/interface/editor_sections/sample_interface.{h,cpp}`（`SampleInterface` 独立页，
  实现 `SampleSection::Listener`；登记进 `unity_build/interface_editor_sections2.cpp:21`）。
- `synthesis_interface.{h,cpp}`：移除内嵌 `SampleSection`；新增 `oscillatorBounds` / `filterBounds` /
  `setFilterTab` / `getFilterTab` / `on_sample_input_toggled` / `sampleInputToggled`；`resized()` 四列排布。
- `oscillator_section.{h,cpp}`：波形钉 2.56:1、三组旋钮堆叠、`placeOscillatorCluster`、`paint()` 三行标签。
- `modulation_interface.cpp`：`resized()` 改 ENV / LFO / RANDOM 三竖列 + 键盘调制占列底。
- `header_section.cpp`：tab 范围 0..4、名称含 SAMPLE。
- `full_interface.cpp`：SAMPLE 页构造 + 桥接 + `tabSelected` 索引后移 + `repaintSampleSection()`；
  **临时 GEOM 探针（含 `#include <fstream>`）已撤除**。
- `patches/vital-errasynth.patch` 重生成：**39 files / 39 headers / 51 marks**；
  `scripts/setup-vital.sh --check` ⟹ `OK: all 33 files patch cleanly.`
- `_ws/_acceptance.py`：检3 构建日志**回退查找 `_build_uv.txt`**（本 worktree 用 `_build_uv.ps1`）。
- 截图：`_ws/_m_voice.png`（最终 VOICE 页）。

### 已完成（milestone-2 增量）

- `full_interface.cpp`：`resized()` 里 `ratio` 钉 1.0；带高改设计常量；短高让位逻辑（键盘 → 调制带）；
  `selectTab(int)`。
- `PluginEditor.{h,cpp}`：`getDesignWidth()`（= 1400，capped to 屏幕）/ `getDesignHeight()`
  （= 工作区高 − toolbar，逻辑像素）；`resized()` 用 `s_sized_once` 一次性纠正窗口尺寸；
  **18 个 WSMARK 探针 + RSZ/AREA 尺寸探针全部撤除**。
- `patches/vital-errasynth.patch` 重生成：**33 files / 33 headers / 36 marks**；
  `scripts/setup-vital.sh --check` ⟹ `OK: all 29 files patch cleanly.`
- 四页截图（`_ws/_c_{voice,effects,matrix,advanced}.png`）复验：模块无遗漏、控件原生大小、
  EFFECTS 页含第 10 个 Frequency Shifter 且零崩溃。
- 探针清除后复跑：`exit=0` + `ALIVE after 30.1s` + 无标记文件。

### 已完成（milestone-1）

- 建本线工作区 `_ws/`：`_build_uv.ps1` / `_configure_uv.ps1` / `_acceptance.py` /
  `_fxp_save_test.py` / `_win_capture.py` / `_shot_vital.py` / `_shot_uv.py` / `_probe_crash.py`。
- 为 `D:\errasynth-ws\` 补两个 junction：`JUCE` → `serum-synth/JUCE`、
  `vital-src` → `serum-synth/vital-src`（`CMakeLists.txt:7` 与 `:341/344` 按 `../JUCE` 找；
  `scripts/regen-vital-patch.sh` 按 `../vital-src` 找。4 个 worktree 共用）。
- **崩溃已定位并修复**：见下方"崩溃根因"。
- **布局已按方案 A 重排**：`FullInterface::resized()` 改成四带结构 + `kDefaultWindowHeight` 820→1060。
  完整说明、坐标、验证结果与待办见 **`UI_LAYOUT_MAP.md` §7**。
- `Source/PluginEditor.cpp` 保留 18 个落盘标记（`C1–C10 / R1–R6 / T1–T2`），
  **合并前需拆除**；另新增 `ERRA_SYNTH_TAB` 测试钩子（ON 版专有，用于切页取证）。

### 崩溃根因（已确证）

`effects_interface.cpp:190` 循环 `vital::constants::kNumEffects`(=10) 索引 `effects_list_[]`，
而构造函数只填了 9 格（`:81-89`）⟹ `effects_list_[9]` 未初始化野指针 ⟹ `0xC0000005`。
`kNumEffects = 10` 是**我们的预留位策略**（`synth_constants.h:117` 追加 `kFrequencyShifter`），
不是 bug。修法：数组值初始化 `= {}` + 两处判空（`:168` 与 `:192`），预留位保持留空。
`effects_interface.cpp:168` 原本还直接索引 `effects_list_[order_index]`，而参数是*顺序*索引
——9 个恒等序时碰巧正确，一并修正为过 `getEffectIndex()`。

### ★ 已发现的两个项目级问题（不只是本线的事）

1. **每个 worktree 必须有自己的构建树。**
   CMake 拒绝在既有 cache 里更换 source dir：
   `CMake Error: The source "D:/errasynth-ws/ui-vendor/CMakeLists.txt" does not match
   the source "...serum-synth/opensynth/CMakeLists.txt" used to generate cache.`
   ⇒ 让所有 worktree 共用 `C:\osb` 做不到；来回切换等于每次全量重编。
   本线用独立树 `C:\osb_uv`，`C:\osb` 保持指向主 checkout 不动（主控零成本）。
2. **`CMakeLists.txt` 缺 `add_dependencies`（全文 0 处）。**
   `erra_add_engine_library:355` 借了 `ErraSynthBinaryData` 的 include 目录，却没声明
   构建顺序 ⇒ 空树首次构建时 ninja 可先编 `ErraSynthData`，报
   `JuceHeader.h: C1083 cannot open include file 'BinaryData.h'`（本轮实测踩到）。
   本线在 `_build_uv.ps1` 里先构建 `ErraSynthBinaryData` 绕过；
   **正式修法是一行 `add_dependencies(${name} ErraSynthBinaryData)`，待主控定。**

### 已排除的假设（本轮实测，别再走）

| 假设 | 为何不成立 |
|---|---|
| `getDisplayForRect()` 返回 nullptr 解引用 | 其实现 `juce_Displays.cpp:48-72` 的初值 `maxArea = -1` 保证「有显示器就必命中」，只有 `displays` 为空才返回 null |
| `getTopLevelComponent()` 返回 nullptr | JUCE 语义是「无父则返回 this」，永不返回 null |
| `display_scale_` / `enable_redo_background_` 未初始化 | `full_interface.cpp:47-52` 初始化列表给了 `1.0f` / `true`；后者为 true ⇒ `resized()` 走完整路径，不 early return |
| `AuthenticationSection` 崩 | 命令行有 `-DNO_AUTH=1` ⇒ `#if NDEBUG && !NO_AUTH` 整块不编译 |
| `effects_interface_` 为 null 就返回 | 它只是让 `resized()` 提前 return；构造里必建（`full_interface.cpp:74`） |


## 环境侦察结论

| 项 | 实测 |
|---|---|
| worktree HEAD | `1d1419d`，分支 `ws/ui-vendor`，`git status` 干净 |
| 构建树 `C:\osb` | 存在，`CMAKE_GENERATOR=Ninja`、`CMAKE_BUILD_TYPE=Release` |
| `ERRA_SYNTH_OFFICIAL_UI` | **`OFF`**（当前装机 = 自研 UI 版） |
| `C:\osb` 的源目录 | `C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth`（**主 checkout，不是本 worktree**） |
| 装机位置 | `D:/Plugins/Erraticer/ErraSynth/{ErraSynth.exe,.dll,.vst3}`（2026-09-29 21:45） |
| `D:/vital` | 存在（`src/` + `third_party/`），**非 git** |
| `D:/vital-snapshots/` | `vital-working-20260928-232418.tar.gz`（唯一兜底） |
| `patches/vital-errasynth.patch` | 24 个文件条目；`synth_section.cpp` / `full_interface.cpp` **不在**补丁里 |

### 构建/验收脚本现状（★ 阻塞点）

`_build.ps1` / `_configure.ps1` / `_acceptance.py` / `_fxp_save_test.py` / `_win_capture.py`
**只存在于旧工作区 `C:\Users\weixi\WorkBuddy\2026-09-24-09-08-58\`，都不在 git 里**
（worktree 只有 `sync-build.sh` / `pack-release.sh`）。后果：

1. `_configure.ps1:33` 硬编码 `$src = ...\2026-09-23-20-46-20\serum-synth\opensynth`（**主 checkout**）
   ⇒ 直接跑它会把 **main 分支的源码**配进 `C:\osb`，本 worktree 的改动**根本不进构建**。
2. `_acceptance.py:45` `REPO_TOOLS` 同样指向主 checkout 的 `tools/`。
3. `scripts/regen-vital-patch.sh` 的 `SRC` 默认 `$ROOT/../vital-src`；在本 worktree 下解析为
   `D:/errasynth-ws/vital-src`（**不存在**）⇒ 必须用 `VITAL_SRC=` 显式覆盖。
4. `.gitignore` 未放行这些脚本 ⇒ 不能靠「复制进 worktree 再提交」长期解决。

## 待挂 UI 入口清单（WS-A 合并后补挂用）

| 来源线 | 入口 | 现状 |
|---|---|---|
| WS-B · Muse | AiPage → vital 第 5 tab | 待 WS-B 提交；本线只留接缝 |
| WS-B · Muse | 设置页（base URL / model / key） | 待 WS-B 提交 |
| WS-C · Bridge | 工具栏 IMPORT + 全窗口拖放 | 已存在（`Source/PluginEditor.cpp:67-106`），切 ON 后需确认与新界面共存 |
| WS-E · Forge | FX 轨道「自定义模块」类别 | 等 WS-A 合并后才启动 |

## 关键约束（本线必守）

- **`D:/vital` 是全局串行资源**：动它之前必须在 BRANCHES.md 登记（由主控记），改完必跑
  `scripts/regen-vital-patch.sh`；25 处 `OpenSynth fork patch` 标记串**绝对不能改**。
- **构建/装机/验收全局串行**：`_build.ps1:16` 会强杀 ErraSynth 进程，构建前须确认无实例在跑。
- 装机由**主控**统一做，本线不自行装机。
- `AiPage.h` 等大头文件一改就重编整个引擎（`CMakeLists.txt` 只显式列 4 个 .cpp）。

## ★ vital 原版的四层布局硬约束（2026-09-30 实测确证）

这一节是本线**最重要的认知**。"vital 的原版 UI 有其他布局不按预期" 的根因在这里 —— vital
**没有布局系统，只有整体缩放系数**，任何改内部结构的尝试都会撞上下面四条。

| # | 约束 | 位置 | 后果 |
|---|---|---|---|
| 1 | **单一缩放标量 `window_size`** | `standalone/synth_editor.cpp:70-74`、`synth_gui_interface.cpp:207-212`；`load_save.cpp:1687` 默认 `1.0f`（下限 `0.25f`） | 窗口尺寸 = `window_size × kDefaultWindowWidth(1400) × kDefaultWindowHeight(1060)` ⟹ **宽高比锁死 1400:1060，不能独立调宽或调高** |
| 2 | **`kDefaultWindowHeight` 是布局基准** | `_backup_full_interface.cpp.orig:414-422` | `height_ratio = getHeight() / kDefaultWindowHeight`，改它 = 全局比例漂移 |
| 3 | **各 section 内部按 `getHeight()` 自适应** | `oscillator_section.cpp:636` `wave_section_height = getHeight() - 2 * widget_margin` | **section 给高了，它内部的 wavetable 就被拉成竖条**（已实测崩坏） |
| 4 | **窗口尺寸存盘** | `border_bounds_constrainer.cpp:63` 归一化写、`load_save.cpp:1687` 读回 | 手动改窗口大小会被下次启动还原 |

**推论**：
- `kDefaultWindowHeight = 820 + 240 = 1060` 里的 `+240` 是 ReFace 改造时加的（`synth_constants.h:43-50`
  有注释），**污染了所有依赖 `kDefaultWindowWidth/Height` 的 8 处比例计算**。
- 四列 OSC 想各给 331 宽（解法 B）**不可行**：1400 总宽下主区扣掉调制列后每列只有 ~207-235。
- 想单独把窗口加宽到 1680 **也不可行**：约束 1 会把高度一起放大到 1272，超出屏幕。

**与 `placeJointControls` 的坑**（`synth_section.cpp:588-598`）：
```cpp
int width_control = height;   // ← 旋钮宽度 = 传入高度
```
它是给**扁横条**（高 ≈ 旋钮尺寸 71）设计的。**给它一个大的 height，旋钮会变成 width×height 的
巨方块**，直接爆掉布局。所以"把旋钮区撑满剩余高度"这条路是死的。

## UI 布局拆解（2026-09-29，只读）

详见 **`UI_LAYOUT_MAP.md`**（同目录）。三条要点：

1. **`FullInterface` 是 vital UI 的架构根，section 无法脱离它独立存活。**
   `open_gl_component.cpp:57-60` 取 `findParentComponentOfClass<FullInterface>()` 后**直接解引用
   `getResizingScale()`，无 null 检查**；另有 40+ 处同类依赖（`synth_section.cpp:116-157` 的重绘与
   弹窗转发、`oscillator_section.cpp` 11 处、`wavetable_3d.cpp`、`synth_preset_selector.cpp` 等）。
   `OpenGLContext` 也是 `FullInterface` 自己 `attachTo(*this)`（`full_interface.cpp:246-251`）。
   ⇒ **"把小模块搬进自研编辑器"= 先造一个 `FullInterface` 替身**，代价远超收益。
2. **正确做法是"改布局"而不是"搬模块"**：保留 `FullInterface` 当宿主，重写它的 `resized()`
   （`full_interface.cpp:405-565`），把各 section 摆到我们 UI 的槽位。改动面集中在一处。
3. **vital 骨架**：顶栏 48px / 左 `extra_mod` 竖条 / 中央 `main_bounds`（≈702px，**四页共用同一矩形**，
   切 tab 只 `setVisible`）/ 右 `modulation_interface_` / 底部 voice + portamento + bend + keyboard。
   自研侧已有 1:1 槽位：OSC ↔ `synthesis_interface_`、FX ↔ `effects_interface_`、
   MATRIX ↔ `modulation_matrix_`、SETUP ↔ `master_controls_interface_`、ModDock ↔ `modulation_interface_`。

## milestone-4：调制带横排（2026-09-30）

**目标**：ENV / LFO / RANDOM 从"右侧 380 宽竖列、三组上下堆叠"改为**整宽横幅、三列横排**，
位置在旋钮行与键盘带之间（= vital 原版位置）。用户确认"理解 A"。

**改动**（3 个文件）：

| 文件 | 改动 |
|---|---|
| `modulation_interface.cpp` `resized()` | 三竖列 → 三横行 + 第四列键盘调制网格（上下各半） |
| `modulation_interface.cpp` `paintBackground()` | body/border 从"按三竖列推导"重写为按列推导 |
| `full_interface.cpp` `resized()` | 调制带从右侧竖列 → 底部整横幅；主区宽度回收 380 |

**关键数值**（实测 `_geom.txt`，window 1400×943）：

| 带 | y 范围 | 高 |
|---|---|---|
| header | 0 → 48 | 48 |
| main_bounds | 48 → 572 | 524 |
| knob row | 582 → 653 | 71 |
| **modulation band** | **663 → 894** | **231** |
| keyboard | 894 → 943 | 49 |

主区宽 **1312**（原 952，+360）；列宽 328（原 235，+93）。OSC 波形宽 328−18.5−32−5.5 = 272，
2.56:1 ⟹ 高 109（原 ~70）。

**三个坑（都踩了）**：

1. **调制带与键盘带 y 重合**（都是 894，171 高越出窗口）。
   根因：`knob_y = keyboard_y - voice_padding - knob_section_height` 是**从下往上倒推**，
   窗口矮时 `knob_y` 又被 `main_bounds.getBottom()` 顶高，两套锚定打架。
   **修法**：改成**从上往下推** —— `knob_y = main_bounds.getBottom() + kb_gap`，
   `modulation_y = knob_y + knob_section_height + kb_gap`，并加 `over_bottom` 兜底压缩。
2. **调制带高度拍脑袋**：初版 `2.5 × knob_section_height = 178` 不够，ENV 的
   `ATTACK/…/RELEASE` 与 LFO 的 `SMOOTH` 标签被切。
   根因：曲线编辑器把旋钮行**锚定到自己下边缘**（`knob_y = getHeight() - knob_section_height`），
   178 高时波形只剩 ~35px 且标签溢出。
   **修法**：改成**按内容推导** ——
   `title_width + slider_width + 2 × label_height + knob_section_height + 68`。
3. **section 拿到满带高时标签仍被切**：`ModulationInterface::resized()` 里给 section 的高度
   要**减去一个 `kLabelBackgroundHeight`**（标签由 `getLabelBackgroundBounds` 画在旋钮区
   下边缘内，`background_y = bounds.getBottom() - label_height + label_offset`）。
   注意：**`getLabelBackgroundBounds` 里旋钮标注是内嵌的，不是溢出的** ——
   早先判断"标签溢出到父容器"是错的。

**遗留（不在本次范围）**：LFO 的 `SMOOTH` 标签用 `kTextComponentLabelOffset`，
比常规 `kLabelOffset` 更靠下，在 231 高下仍被切一半。属 LFO 既存问题，竖列方案下同样存在。

**验收**：`controls=786 engineParams=808` ✅ / 预设往返 `22/22 DIFF=0` ✅ /
`exit=0 errorC=0 errorLNK=0` ✅ / 探针全撤 ✅ → **PASS 3/3**。
补丁重生成 33 文件 all cleanly applies。

---

## milestone-5 · 全五页布局排查（只读，2026-09-30）

**方法**：不再靠截图肉眼判断 —— 加一个**只读几何探针**（临时头文件 `_survey_probe.h`，
`ERRA_SYNTH_GEOM=1` 时把每个组件 bounds 按 parent 空间打到 txt），再写
`_audit_layout2.py` **自动**检测越界 / 独立控件重叠 / 底部空置。跑一次拿到
`_survey_inst.txt`（8728 行，15 个顶层块），把**五页全部**灌进来。

**探针要项**（重要）：探针只 dump，不改任何布局；末尾顺手加了 `ERRA_SYNTH_TAB`
（接受页名或索引）让 `_shot_uv.py --tab NAME` 真正能到 SAMPLE..ADVANCED ——
脚本注释说"a click cannot be posted to a JUCE component"，此前这个变量在源码里
**并不存在**（脚本一直在空转）。排查完**探针全删**，`ERRA_SYNTH_TAB` 保留为正式实现。

**自动化比人眼多找到的**：

| # | 页 | 问题 | 根因 | 严重度 | 归属 |
|---|---|---|---|---|---|
| S1 | SAMPLE | `tune_` 落在 **x=-215**（屏外，完全不可见）；`transpose_` 被拉成 491×491 | `placeJointControls` 的 **`int width_control = height;`**：`sample_section.cpp:228` 传了 height=491 给一个 249 宽的容器 | **高** | 上游既存 |
| A1 | ADVANCED | `DISPLAY`/`ANALYSIS` 面板底=624 > 524，**溢出 100px**（只剩标题条） | `master_controls_interface.cpp:625-630` `display_height` 未按剩余高度夹紧 | **高** | 上游既存 |
| E2 | EFFECTS | 列表第 10 项 `Frequency` 被底部旋钮行截断 | 列表按固定行数铺，未减底部旋钮行高度 | 中 | 上游既存 |
| P1 | VOICE | OSC 列高 466 vs FILTER 524 → 前三列矮 58px | `synthesis_interface.cpp:88` `jmin(tall, getHeight())` 与 filter 的"撑满"策略不一致 | 中 | **本次引入** |
| P5 | 全局 | `MacroKnobSection` 高 560 > 父 519，宏 4+ 被切 | extra_mod 高度未约束 | 中 | 上游既存 |
| P2/P3/P4/P6 | VOICE | LFO `phase_` 压旋钮 9px / filter `resonance_` 溢 4px / `cutoff_` 压旋钮 9px / preset 条超宽 4px | 详见 `_VOICE_LAYOUT_AUDIT.md` | 低 | 上游既存（P6 本次） |

**判为「非缺陷」并白名单化的**：`OffOverlay` 全盖（section 关闭遮罩）、标签内嵌旋钮、
VU 叠推子、波表背景叠按钮、tab 条叠 section、`InvisibleSlider` 叠 `UnisonViewer`、
**MATRIX 页 24 行超 524**（在 `ModulationViewport` 内滚动，800+ 条最初误报全部剔除）。

**截图复核**（`_shot_uv.py --tab NAME`，五页全套）：S1、A1、E2 全部**肉眼证实**；
OSC2/OSC3 的"空白"实为 OffOverlay（仅 OSC1 开启）；MATRIX 空白是 Init 预设无路由。

**收尾**：探针 + dump 块全删（`grep _survey_probe` clean），`ERRA_SYNTH_TAB` 保留。
验收 `controls=786 engineParams=808` / `exit=0 errorC=0 errorLNK=0` → **PASS 2/2（--skip-fxp）**；
补丁重生 **33 文件 all cleanly applies**；`_check_baks.py` → **7 个备份全 PASS**。

**产出**：`_ws/_ALLPAGE_LAYOUT_AUDIT.md`（五页总表）、`_ws/_VOICE_LAYOUT_AUDIT.md`（VOICE 详版）、
`_ws/_survey_inst.txt`（全量几何）、`_ws/_audit_layout2.py`（viewport-aware 审计器）。

---

## milestone-6 · P0 布局修复（S1 + A1，2026-09-30）

用户圈定先修 P0（两个"控件失踪/被切"级问题）。

### S1 · SAMPLE 页 tune_ 跑出屏幕

**两处改动**（治本 + 治标）：

1. **治本** `synth_section.cpp::placeJointControls`：
   `int width_control = height;` → `int width_control = juce::jmin(height, width / 2);`
   两方块并排，边长不可能超过容器一半。widget 宽度一并 `jmax(0, ...)`。
   **这是本项目最大的布局地雷**，从此所有调用点都受保护。
2. **治标** `sample_section.cpp::resized`：传给它的 height 从"容器剩余全部高"（491）
   改为 `jmin(text_component_height, knob_section_height)`（= 71，一个标准旋钮行高）。
   上游 SampleSection 只有一行高，两者本是同一个数；ReFab 拉成整页高后才分家。

### A1 · ADVANCED 页 DISPLAY/ANALYSIS 溢出 100px

**根因链比初判更深**：
1. `full_interface.cpp:659` 让 ADVANCED 页 3 个 `OscillatorAdvancedSection`
   **复用 VOICE 页 OSC 的 bounds**（325×466）。
2. `settings_top = 466 + 10 = 476`，页面高 524 → **只剩 48px** 给下方四个设置面板。
3. 上游给 `DisplaySettings` 固定 144 高、从不校验 → 溢出 100px。

**改法**：
- `master_controls_interface.h` 加 `kMinSettingsRowHeight = 160` +
  静态 `getSettingsRowBounds(page_height)`。
- `full_interface.cpp::resized`：用该值反推 OSC 列的高度上限
  （`page_height - 160 - large_padding`），把 466 压下来再交给 ADVANCED 页。
- `master_controls_interface.cpp::resized`：`settings_top` 取
  `jmin(under_columns, jmax(padding, page_height - kMinSettingsRowHeight))` 双保险；
  `display_height` 用 `jlimit(0, 剩余高, 理想高)` 夹紧。

### 验证

| 项 | 结果 |
|---|---|
| S1 截图 | transpose/tune/量化按钮完整并排在 PITCH 下方 ✅ |
| A1 截图 | VOICE TUNING / DISPLAY / ANALYSIS 全部展开无溢出 ✅ |
| VOICE 回归 | 像素差异 bbox 仅 1px、均值差 **0.000** ✅ |
| 引擎 | `controls=786 engineParams=808` ✅ |
| 构建 | `exit=0 errorC=0 errorLNK=0` ✅ |
| 补丁 | **33 文件 all cleanly applies** ✅ |
| 备份 | 7 个 `_bak_*.orig` 全为上游基线 ✅ |

### 新记录（不在 P0）

- **S2**：SAMPLE 页整页背景比 VOICE 暗约 11%，transpose/tune 呈半透明灰。
  `SampleSection` 的 `active_` 默认 true、无人调 `setActive`，理论上不该有遮罩 —— **待查**。
- **S3**：ADVANCED 页左上 `tune_` 数值与 TRANSPOSE 标签视觉重叠（列变矮后更明显），
  属 `placeJointControls` 家族，留待 P1。

---

## milestone-7 · VOICE 页对照 vital 原版 + 调制带/滤波修复（2026-09-30）

### 抓到 vital 原版截图

`_shot_vital.py` 一直报 "no window appeared within 45s"，不是环境问题：
脚本里 `cap.window("ErraSynth", pid=...)` 的**窗口标题写死成 ErraSynth**，
而 vital 原版 standalone 的标题是 `Vital`。加 `--title`（默认 "Vital"）后一次抓到。

第二个坑：**从 PowerShell 一次性启动的 GUI 进程会随该会话结束被回收**，
"先启动、再抓图"分两条命令做只会拍到空桌面。新脚本 `_shot_exe.py` 在同一进程内
完成「启动 → 等主窗口（按最小尺寸过滤掉 splash）→ 置顶 → 抓图」。

| 文件 | 内容 |
|---|---|
| `_vital_orig.png` | vital 1.5.5 原版 VOICE 页（1637×959 物理） |
| `_shot_exe.py` | 任意 exe 启动+抓图（`--exe --title --out --minw --minh`） |
| `_VOICE_VITAL_VS_OURS.md` | 逐项差异表 |

### 版面差异（结构级，非 bug）

| | vital 原版 | 我们的 ReFace |
|---|---|---|
| OSC | 全宽竖叠 3 行 + SAMPLER 一条 | 四等宽横排（OSC1/2/3 + 滤波器列） |
| OSC 尺寸 | 全宽 ≈1336 × 每行 ≈133 | 每列 ≈325 × 466 |
| 调制区 | 页面**右侧整列** | 页面**下方全宽横带** |
| FILTER 1/2 | SAMPLER 之下半宽并排，各 137 高 | 第 4 列，单列切换，原撑满全页 |

这是 ReFace 的有意改造（`full_interface.cpp` 注释写明：放右侧会让页面窄 380）。

### 真正修的（内部排布没跟上新容器）

| # | 问题 | 根因 | 改法 |
|---|---|---|---|
| V4/V5 | 调制带三列错位：LFO 的 MODE 文字（"Trigger"）压在 tab 标签上 | `modulation_interface.cpp` 把曲线编辑器的 x 放在 0，**和 tab 条（0..68）完全重叠**；上游是 `x = mod_width` | 编辑器让开 tab 条宽度（`x = mod_width, w = column_width - mod_width`），并把三条 tab 条 `toFront(false)` |
| V7 | 滤波器列撑满 524 高 → 曲线过大、CUTOFF/DRIVE 旋钮行被挤出可见区 | `filterBounds()` 返回 `getHeight()` | 限高到上游值 `2 * knob_section_height - margin` = **137** |
| — | `oscillatorBounds()` 末尾**重复 return** 死代码 | — | 删 |

### 验证

| 项 | 结果 |
|---|---|
| 编译 | `exit=0 errorC=0 errorLNK=0` ✅ |
| 验收 | `controls=786 engineParams=808`，PASS 2/2 ✅ |
| 调制带截图 | ENV1/2/3、LFO1-4、RANDOM1/2 tab 与旋钮全部清晰不重叠 ✅ |
| 滤波器截图 | 列高 137（原 524），曲线+旋钮行完整 ✅ |
| 补丁 | **43 文件 all cleanly applies** ✅ |
| 备份 | 全部 `_bak_*.orig` 为上游基线 ✅ |

### 顺手清掉的隐患

`regen-vital-patch.sh` 一度产出 **45 文件**，多出的两个是
`src/interface/editor_sections/_bak_master_controls_interface.cpp.orig`
和 `_bak_synth_section.cpp.orig` —— 上一轮做 S1/A1 备份时**误 cp 进了 vital 源码树**，
被补丁当成正常源码收进去。已移到 `_ws/`（`_ws` 里原本缺这两个），vital 树现 0 残留。

另外给 `master_controls_interface.{h,cpp}`、`sample_section.cpp` 补上了
`OpenSynth fork patch` 标记 —— 它们之前只有说明性注释，`regen` 的 unmarked 检查
会把它们列出来（现在剩下的 unmarked 全是 banner 里声明的机械 JUCE 8 适配文件）。

### 待办

- **S2**：滤波器列/OSC 列整体**半透明发灰**（比其它元素暗），原因待查。
- **OSC 列下方空白**：OSC 高 466 < 页高 524，差 58px 空着。
- **V1/V2**：OSC 横排四列 vs vital 竖叠三行 —— 版面取舍，未动。

---

## milestone-8 · S2 定性 + S3 修复（2026-09-30）

commit：`d1b0ce2`（S3）。S2 判定为**上游行为**，不改代码。

### S2 结案：OSC2/OSC3 发灰**不是 ReFace 的 bug**，是 vital 原生的"未启用"标记

一开始以为是 ReFace 横排引入的半透明遮罩。查下来是 vital 自己的设计语言，
证据链四条，全部可复现：

**证据 1 — 引擎默认值**（`src/common/synth_parameters.cpp:639`）
```cpp
details_lookup_["osc_1_on"].default_value = 1.0f;   // 只有 OSC1 显式置 1
details_lookup_["osc_2_destination"].default_value = 1.0f;
details_lookup_["osc_3_destination"].default_value = 3.0f;
```
`osc_2_on` / `osc_3_on` **没有显式默认值**，落到 `synth_parameters.h:41` 的
`mono_float default_value = 0.0f` —— OSC2/OSC3 引擎侧默认 OFF。

**证据 2 — 状态链**
```
OscillatorSection 构造 (oscillator_section.cpp:494)
  oscillator_on_ = make_unique<SynthButton>("osc_" + number + "_on")
  setActivator(oscillator_on_.get())                       // :496
    └─ SynthSection::setActivator (synth_section.cpp:520)
         createOffOverlay()
         setActive(activator_->getToggleStateValue().getValue())    // :527
           └─ setActive(false) (synth_section.cpp:831)
                off_overlay_->setVisible(!active)  → visible
```
OffOverlay 颜色 `synth_section.cpp:55`：`kBackground.withMultipliedAlpha(0.8f)`。

**证据 3 — 像素量化**（逻辑坐标采样，皮肤理论值由十六进制直接换算）

| 采样点 | 实测亮度 | 皮肤理论 | 判定 |
|---|---|---|---|
| OSC1 面板体 | 78.4 | `Body ff4c4f52` = **78.4** | ✅ 逐位吻合 |
| OSC2 / OSC3 面板体 | 48.4 | Body + OffOverlay(bg@0.8) ≈ 46~53 | ✅ 命中灰罩 |
| 页面底 / OSC3 空场 | 41.1 | `Background ff262a2d` = **41.1** | ✅ 逐位吻合 |
| FLT 面板体 | 32.3 | `Widget Background ff1d2125` = **32.3** | ✅ 逐位吻合 |

排除了 TTWT overlay（`oscillator_section.cpp:840` 只 setBounds 到 wavetable 范围，
盖不住整列）。

**证据 4 — vital 原版自己就长这样**（`_ws/_vital_osc_rows.png`）
vital 1.5.5 原版 VOICE 页：OSC1 亮（power 紫点 + 波形高饱和），OSC2/OSC3
同样整行发灰、power 灰点、波形暗淡。**横排只是把三行"未启用"并排暴露得更显眼。**

**结论**：不修。方案 A（跟随引擎开关，用户点列顶紫点即恢复）建议采纳；
若想让 init preset 四列同亮，应改 ReFace 的默认 preset 把 `osc_2_on`/`osc_3_on`
置 1（方案 B），而不是动绘制层 —— 那会一并影响 vital 原版页观感。

附带发现：`OffOverlay` 覆盖 section 全 bounds，所以 filter 关掉时滤波器列
也会被罩（FILTER1 默认关），与 S2 同源。

### S3 修复：ADVANCED 页 VOICE 面板塌陷（commit `d1b0ce2`）

**症状**：`NOTE PRIORITY` / `VOICE OVERRIDE` 两行叠成一条虚线，
`TUNE 0.000` 被左边缘切掉、`TRANSPOSE` 掉出面板。

**根因**：milestone-6 我定的 `kMinSettingsRowHeight = 160` 是按 **display 面板**
算的，但 ADVANCED 页里最高的其实是 **VoiceSettings**。它在固定高度的三个文本框
下面还挂着 MPE 条 + TUNE/TRANSPOSE 旋钮行，`resized` 把剩下的高度三等分给前三个。
面板 160 时，扣掉 title(32) + MPE(30) + TUNE 行(66) 和各道 margin(widget_margin=5)
之后可分的只剩 **17px**，三等分再减 margin 就归零。

探针实测（160 面板内）：
```
prio=5 37 278 0        <- 0 高
tuning=0 0 0 0         <- 0 高
tune=5 89 136 66       <- 挤到面板外沿
```

**改法**：`kMinSettingsRowHeight` 160 → **248**。
248 = title(32) + 三个文本框(30×3) + MPE(30) + TUNE/TRANSPOSE 行(66) + 各自间距，
即三等分不再塌陷的下限。

改后探针实测：
```
self=0 276 288 248     panel 160 -> 248
prio=5 37 278 30       <- 正常
tune=5 177 136 66      <- 完全在面板内
transpose=146 177 137 66
```

**代价**：ADVANCED 页 OSC 列上限 354 → 274（矮 80px）。VOICE / SAMPLE /
EFFECTS / MATRIX 四页不受影响，已逐页截图确认。

**前后对比**：`_ws/_s3_before_after.png`

### 顺带修的验收脚本 bug

`_acceptance.py` 的 `check_engine` 在两条提前返回路径上返回 **2-tuple**
（`return False, "启动失败: ..."`），但 `main` 里按 `r1[2]` 取第三项 →
`IndexError: tuple index out of range`。这个 bug 会**掩盖真实的检1 失败**：
一旦控制口连不上，脚本不是报"控制口超时"而是崩在取值上。
已补齐第三个元素（`return False, "启动失败: ...", "无法拉起被测二进制"`）。

踩坑记录：`_acceptance.py` 的 `--exe` 要传 **Standalone 的 `.exe`**，
传 VST3 的 `.vst3` 会得到 `WinError 193 不是有效的 Win32 应用程序`。

### 未修（经确认为设计行为或低优先）

- **ADVANCED 页数值文本右端截断**（`Round R…` / `Defau…`）：`TextSelector`
  继承 `SynthSlider` 的绘制，长字符串超框时 clip 不缩放，属上游排版行为。
- **V1/V2**：OSC 横排四列 vs vital 竖叠三行 —— 版面取舍，未动。

> ~~**OSC 列下方 58px 空白**：ReFace 有意为之，不是漏排。~~
> **已作废 —— 见 milestone-9，已按要求改掉。** 原注释说 OSC 按自身内容
> 定高、"the page keeps whatever is left underneath as body background"，
> 这个描述本身没写错，但"有意为之"是当时的推断：实质是上游把三个 OSC
> 竖叠、每行都够矮所以内容正好填满，横排成四列后同一个"内容高"就撑不满
> 524 的页面了。属于版面搬迁的遗留，不是设计意图。

## milestone-9（VOICE 版面收尾：filter 收窄 + OSC 填空 + tab 钩子）

### filter 收窄 325 → 265

`filterBounds()` 原来是 `x = 3*(column_width+padding); width = getWidth()-x`，
即"第四个整列"，和三个振荡器等宽，视觉上像第四个 OSC。

改 `filter_width = 265` 右对齐。依据：上游
（`vital-src/.../synthesis_interface.cpp:75`）给滤波器 `width_left =
(active_width-padding)/2 ≈ 696` —— 几乎独占半页，说明滤波器**本来就该宽**。
265 是在"只有四分之一列"约束下既收得进去、曲线又不糊的点。

高度未动，仍是 `jmin(getHeight(), 2*knob_section_height - margin) = 137`。

### OSC 列填满（去掉底部 ~55px 空白）

`oscillatorBounds()` 原来是"按内容定高"：
```
int tall = ...; int oscillator_height = juce::jmin(tall, getHeight());
```
三列横排 + 页面 524 高时内容实测 469，底下剩 ~55px 没写。

改成 `oscillator_height = getHeight()`。原理：`OscillatorSection::resized()`
开头是
```
shape_height = jmax(getHeight() - kShapeSliderHeight - 2*kWidgetMargin, 0)
```
即 wavetable 吃"shape slider 以上的余量" —— 给满高度它就自己把波形带长上去
填掉洞；波形带是按矩形内绘制而非按尺寸撑开，**不会被拉变形**。
保护：`if (oscillator_height - fixed_content_height < designed_wave_height)`
回退到设计高度（页面矮到固定行都放不下时），行为和以前一致。

探针实测：
```
GEO osc0/1/2 = 0 0 325 524    <- 填满（原 466）
GEO filter   = 1047 0 265 137  <- 收窄（原 x=987 w=325）
```

### tab 钩子 bug（抓图时暴露的真 bug）

`full_interface.cpp` 的 `ERRA_SYNTH_TAB` 钩子抓 ADVANCED 页时**一直渲染
VOICE**。根因：一次性标志在检查可用性之前就被设置：

```cpp
static bool selected = false;
if (!selected) {
  ...
  selected = true;                 // <- 这里就烧掉了
  if (header_ && index >= 0)
    header_->selectTab(...);
}
```
`resized()` 在界面装配期间会跑好几次，**首次跑时 `header_` 还没建好**，
于是这次请求被一次"还做不到"的布局烧掉，之后 `selected` 恒真、不再重试。
修法：把 `selected = true` 移到 `selectTab()` 成功之后，失败就下次再来。

这是个**只影响抓图脚本、不影响产品**的 bug，但它会让人误判版面 —— 本轮
filter/OSC 改完第一次抓图就是被它骗的（以为 ADVANCED 页没生效）。

### 验证

- 编译 `exit=0`
- 验收 **PASS 2/2**：`controls=786 engineParams=808 version=0.4.0`（与基线一致）
- 补丁 **43 文件**（37 改 + 6 新增），`setup-vital.sh --check` 全绿
- 五页截图 `_ws/_fin_{VOICE,SAMPLE,EFFECTS,MATRIX,ADVANCED}.png` 逐页确认

### 提交

- `4852923` VOICE 版面: filter 收窄到 265，OSC 列填满去掉底部空白

**注意补丁工作流的提交粒度**：`patches/vital-errasynth.patch` 是整棵 vital 树
的快照，一次重生成会把所有未落盘的 vital 改动（含 tab 钩子修复）全部带上，
**无法按源码文件拆 commit**。所以本轮 filter + OSC + tab 钩子三项改动进了
同一个 commit，靠 commit 正文和本节区分。

### `_ws/` 不进 git

`.gitignore:38` 忽略 `_ws/`，所以 `_acceptance.py` 的 2-tuple 修复、探针脚本、
抓图都**只存在本地**。这是有意的（工作脚本不外传），代价是换机时要重建。

---

## milestone-11 · VOICE 页 filter 列：从"被拉伸"到"设计尺寸"

用户的问题不是某个像素，是一个感觉：

> 为什么我们现在的模块看起来都会伸缩或者什么，是定义的问题吗，其实我们只是
> 需要平移就可以了，甚至可以有空，但是很多地方比例看起来都不对了

这个感觉是对的，而且根因查清楚了。

### 根因：vital 里没有"尺寸"，只有"从可用空间算出来的尺寸"

vital 的 section 不写死自己的尺寸，它写**公式**。filter 的例子
（`filter_section.cpp:319`）：

```cpp
response_height = getHeight() - 2*slider_width - title_width - knob_section_height
                    + 2*slider_overlap_space + 2*slider_overlap;
int knob_y = getHeight() - knob_section_height;      // 锚在底边
```

所以 `setBounds()` 给一个 section 的**不是位置，是一套新的比例**。想"只挪一下"
是做不到的：挪完它自己重排一遍。

**更要命的第二层**：分叉里 `FullInterface::resized():499` 是 `setSizeRatio(1.0f)`
（上游是按窗口算 ratio 的）。1.0 是分叉的**有意选择** —— 宽度锁死设计宽
1400，高度不够的部分从下方各 band 里扣。这条决定了 `size_ratio_` 不能拿来
当"把模块改小"的旋钮。

### 一个被自己误导的判断

中途我一度报告"filter 控件区是空白"，探针（`_m3vis.txt`）证明**判断错了**：

```
=== FILTER 2 H=524 W=265 self vis=1 showing=0 ===    ← 只有 FILTER 2 进了 paint
drive      vis=1 showing=0 bounds=106,453,48,66
```

- 两个 filter 都在 `setVisible(true)`，**bounds 完全相同、互相叠着**
- `SynthesisInterface::setFilterTab()` 是**死代码**，全树无人调用
- `showing=0` 说明那次绘制发生在窗口上屏前的离屏渲染里

所以那一列画的是 **FILTER 2**，FILTER 1 从没画过；"空白"其实是
`Body=ff4c4f52` 被 overlay 压到灰度 45 vs 页面背景 41 —— 有 body，只是没有控件。
移窗 / `InvalidateRect` / `UpdateWindow` 都改不动，因为问题不在重绘。

顺带证实了另一件事：**给 filter 加 `resized()` 补丁没用**（`max` 恒 45），
所以那条改动已回滚，`full_interface.cpp` 现在只有分叉原有内容。

### 方案 ②：给 `SynthSection` 加"设计尺寸"

新增（`synth_section.h` / `.cpp`）：

```cpp
enum DesignSizeScope { kFixed, kFit };
Rectangle<int> getDesignSize() const;
void setDesignSize(Rectangle<int> size);
static Rectangle<int> fitDesignSize(Rectangle<int> design, Rectangle<int> available,
                                    DesignSizeScope scope = kFixed);
Rectangle<int> resolveBounds(Rectangle<int> available) const;
```

规则：

| scope | 行为 |
|---|---|
| `kFixed` | 保持设计尺寸 1:1，只在容器里**居中**；余量就是留白 |
| `kFit` | 单轴缩放系数（取较紧的一轴），**只缩不放**；仍居中 |

关键点：**同一个系数作用在宽高两个轴上**，所以设计比例永远不破。
这就是"平移 + 允许有空"的机制化 —— 模块保持自己的比例，容器保持自己的形状，
两者不一样的部分成为留白，而不是变成模块内部的拉伸。

第一个使用者是 filter 列（`synthesis_interface.cpp:filterBounds()`），
把 `265 x getHeight()` 记成 `filter_design_size_`，`resized()` 里走
`resolveBounds()` 而不是直接 `setBounds(slot)`。

**当前像素零变化** —— 设计尺寸恰好等于槽位，`resolveBounds()` 是恒等变换。
这是有意的：② 是基础设施，先不改变观感，只把"以后挪模块会不会变形"这件事
从"每个模块单独算术"变成"给对设计尺寸"。

### 验证

- 编译 `exit=0`
- 验收 **PASS 2/2**：`controls=786 engineParams=808 version=0.4.0`（与基线一致）
- `fitDesignSize` 单测 `_ws/_test_designsize.py` **7/7 PASS**：
  等尺寸恒等、宽槽居中留白、高槽垂直居中、kFixed 不压扁、kFit 只缩不放、
  kFit 大槽不长过 1:1、非方形槽取较紧轴保比例
- VOICE 页截图 `_ws/_m4_designsize_VOICE.png` 逐行亮度与改动前一致
- 补丁 **44 文件**（43 → 44：`synth_section.h`/`.cpp` 新增 hunk），
  `setup-vital.sh --check` **OK all 38 files patch cleanly**，反向应用 **RC=0**
- `filter_section.cpp` 与基线 **byte-identical**（探针已全部清除）

## milestone-12 · 定案：走自研 UI，vital 分叉 UI 停止投入（2026-10-01）

### 决定

**本线（以及 ErraSynth 产品）的 UI 走 `Source/ui/ErraSynthEditor`（自研），
不再在 vital 分叉的 `src/interface/**` 上投入。**

这不是偏好，是**架构定义**。补丁自身的头部注释就写死了：

> "ErraSynth never draws that editor - **it has its own**"
> `src/interface/**` 的改动是 "**dead code** kept alive **only to keep the build green**"
> （让被弃用的 vital 编辑器在 JUCE 8 下仍能编译）

### 判据（实测）

| | 自研 UI | vital 分叉 UI |
|---|---|---|
| 代码量 | **14240 行 / 16 文件** | 补丁 44 文件中 `interface/` 占 **40 处标记** |
| 定位 | **产品本体**（`PluginProcessor.cpp:1588-1593` 的 `#else` 分支，默认） | 死代码 / 参考实现 |
| 版面定义 | `PanelLayouts.h` **显式列宽数组**，改数字即换版 | section 的 `resized()` **现算公式**，`setBounds()` = 换一套比例 |
| 已踩坑 | FX 卡高度（1 处，且实为**设计取舍**） | P1–P10 / S1 / A1 / E2 共 **15+ 处** |
| "建了没接线" | **零真 bug**（4 处零调用函数全是备用 API + 有意封存，**都有注释**） | `setFilterTab()` **真死代码**（`:139` 定义 / `:63` 声明 / 全树零调用），filter1/2 切不过来 |
| filter 切换 | **完整接通**（`setActiveFilter` 在 `ModuleTrain.h:808` 被调 + `buildRows()` 重建行） | **坏着**（两 filter 叠同一 rect，只画 FILTER 2） |

### 根因（回答"为什么挪个模块这么难"）

vital 的 section 尺寸是**公式**，不是数据：

```cpp
void FilterSection::positionTopBottom() {
  int knob_y = getHeight() - knob_section_height;   // 锚底边：高度一变，全部位置都变
  ...
}
```
⇒ 给 vital section `setBounds()` **给的不是位置，是一套新比例**。所以"只平移"在 vital 里
**物理上做不到**——milestone-11 折腾 `fitDesignSize` 就是在跟这个公式搏斗。

自研 UI 用 `PanelLayouts.h` 的**显式列宽数组**（`sourceColumnWidths() =
{156,156,156,104,200,132}`）描述版面 ⇒ 改一个数字就换版面。**数据驱动 vs 公式驱动。**

### 开关与默认值（已核对，全部指向自研）

| 位置 | 值 | 说明 |
|---|---|---|
| `CMakeLists.txt:452` | `option(... OFF)` | **默认 OFF = 自研 UI**，无需改 |
| `_ws/_configure_uv.ps1:33` | `$flag = "OFF"` | 默认已指向自研；`-OfficialUi On` 才切 vital |
| `C:\osb_uv\CMakeCache.txt:230` | `OFF` | 已于 2026-10-01 从 `ON` 手动改回，并重建 |
| `pack-release.sh:18` | 读 CMakeCache | 打包按实际构建值打，无需改 |
| 分派点 | `Source/PluginProcessor.cpp:1588-1593` | `#if ERRA_SYNTH_OFFICIAL_UI` |

> ⚠️ **曾经的不一致**：`_ws/_configure_uv_out.txt` 记录上次配置传的是 `ON`，
> 而装机版是自研 —— 说明构建树与装机版一度不一致。现已统一为 `OFF`。

### 成本：milestone-9/11 的部分工作对自研 UI 用不上

`SynthSection::fitDesignSize` / `setDesignSize` / `DesignSizeScope`（commit `cd040aa`）
是为 **vital section** 服务的基础设施，**自研 UI 用不到**。保留（不 revert），
因为：① 代码无害且常驻编译；② 若将来用 vital 面板做参考实现仍需要。

### 抓图/审查工具（自研 UI 专用）

| 工具 | 用途 |
|---|---|
| `_ws/_probe_our_size.py` | **单进程** launch → 测量 → **PrintWindow** 抓图（自研 UI 1060×742 逻辑） |
| `_ws/_OUR_UI_AUDIT.md` | 自研 UI 逐页实测审查（**第一份**针对自研 UI 的，此前所有审计都是 vital 版） |
| `_ws/_DEADCODE_SCAN.md` | "建了没接线"整树扫描 + 假阳性白名单 |
| `_ws/_F1_PLAN.md` | FX 卡高度的定性修正与方案 |

> **抓自研 UI 必须用 `cap.capture()`（PrintWindow）**，不能用 `grab_screen_rect`：
> 1060 逻辑宽 = 1593 物理，屏幕抓图会把屏外部分拍成黑色，会误判成"UI 被切"。
> 且必须**同一进程**内 launch→capture（跨 shell 启动的 GUI 进程随 shell 回收）。

### 遗留

- `setFilterTab()`（vital 线）**不再修**——vital 面板不投入了。要修的是"自研 UI 里
  filter 切换"是否完整，已确认**完整**。
- **F1（FX 卡高度）建议结案**：`FxPedals.h:188-191` 明示 "2x2 face at all times ...
  no room to expand into"，上下留白是设计语言；`fullCells_` 注释明示"留给下次改版"。
- **D4（待确认）**：`PedalStrip` 有选中机制（`refreshSelection()` + `addMouseListener`），
  但**没有任何消费者**读"当前选中是谁"（`selectedEffect()` 零调用）—— 疑似"点击联动"未完成。

### 验证

- 构建 `exit=0`、0 error（切到 `OFF` 后重建，1m46s）
- exe 新时间戳 9,315,328 字节（vital 版为 10,519,040）
- 窗口实测 1593×1114 物理 = **1060×742 逻辑**，与 `osui::metrics::kWidth/kHeight` 一致
- 四页抓图：`_ws/_our_OSC.png` / `_our_FX.png` / `_our_MATRIX.png` / `_our_SETUP.png`

### 遗留（milestone-11，供参考）

- **`setFilterTab()` 仍是死代码**，两个 filter 仍叠在一起。它不影响当前观感
  （FILTER 2 盖住 FILTER 1，型号相同所以看不出），但 filter1/filter2 切换
  这个功能是无法工作的。要做得接上 header 的 filter 按钮。
- `_ws/_shot_win.py` 新增：用 `PrintWindow` 抓**完整客户区**（`_shot_exe.py`
  走屏幕抓图，窗口大于屏幕时右边会被裁掉 —— 2103 宽的窗口在 1707 宽的屏上）。
