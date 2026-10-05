# ErraSynth UI 主线决策与迁移方案
> 📌 文档标注 · 适用任务：ErraSynth·ReFace 主读；两套编辑器关系与 OFFICIAL_UI 切换步骤

> 2026-09-29 · 状态：**待决策** · 读者：项目所有者 + 接手本项目的 AI agent
>
> 本文所有 `文件:行` 引用已机器校验（`~/.workbuddy/skills/agent-context-doc/scripts/verify_citations.py`）。
> 配套文档：`CONTEXT.md`（仓库上下文 / 拓展面 / 硬上限）、`ErraSynth_功能拓展评估_20260928.md`。

---

## 0 速览

| 问题 | 结论 | 依据 |
|---|---|---|
| 工程里有几套编辑器 | **两套，用一个 CMake option 切换** | `CMakeLists.txt:440-447` |
| 当前生效的是哪套 | **自研编辑器**（vital 那套在编但没被用） | `C:/osb/CMakeCache.txt` 中 `ERRA_SYNTH_OFFICIAL_UI:BOOL=OFF` |
| 补丁头说"ErraSynth 从不绘制 vital 编辑器" | **与代码矛盾**，该说法已过时 | `patches/vital-errasynth.patch:15` vs `Source/PluginEditor.cpp:119-125` |
| 切到 vital 界面后 AI 页还要不要得起 | **要得起**，AI 页依赖干净，可直接挂 | `Source/ui/AiPage.h:3-16` + `Source/PluginProcessor.h:234` |
| "把 vital UI 整块搬进仓库" | **功能收益为 0**；正确粒度是**按需搬** | §4 |
| 建议的三步 | 切 ON 看清 → 挂 AI 页 → 按需搬 section | §5 |

---

## 1 现状核实

### 1.1 两套编辑器并存

| | vital 的界面 | 自研界面 |
|---|---|---|
| 位置 | `D:/vital/src/interface/` | `Source/ui/` |
| 文件数 | 99 `.cpp` + 104 `.h` = **203** | **16** |
| 行数 | **51,256** | **14,240** |
| 体积 | **2.3 MB** | — |
| 结构 | `editor_sections/` 42 个（一功能一文件）+ `editor_components/` 40 个 | 6 个 Page 类 |
| 渲染 | OpenGL（`D:/vital/src/interface/editor_components/synth_slider.h:45` 的 `OpenGlSlider : Slider`） | CPU（`Component::paint`） |
| 编译 | 5 个 unity，用 `#include "x.cpp"` 聚合 | 1 个 TU 包含全部头 |

自研界面的 6 个 Page：`ParamPage` `Source/ui/ErraSynthEditor.h:115`、`ModulePage` `Source/ui/ErraSynthEditor.h:223`、`MatrixPage` `Source/ui/ErraSynthEditor.h:384`、`ModuleTrainPage` `Source/ui/ModuleTrain.h:1264`、`FxPedalsPage` `Source/ui/FxPedals.h:670`、`AiPage` `Source/ui/AiPage.h:220`。

### 1.2 切换开关

`CMakeLists.txt:440-447`：

```cmake
option(ERRA_SYNTH_OFFICIAL_UI "Build vital's stock editor instead of the ErraSynth editor" OFF)
if(ERRA_SYNTH_OFFICIAL_UI)
    target_compile_definitions(ErraSynth PRIVATE ERRA_SYNTH_OFFICIAL_UI=1)
endif()
```

`Source/PluginProcessor.cpp:1582` 起的分派：

```cpp
juce::AudioProcessorEditor* ErraSynthAudioProcessor::createEditor()
{
    ensureVitalReady();
    ensureControlServer();                              // ← 分支之前，两个分支都受益
#if ERRA_SYNTH_OFFICIAL_UI
    return new ErraSynthAudioProcessorEditor (*this);   // 包 vital 的 FullInterface
#else
    return new ErraSynthEditor (*this);                 // 自研
#endif
}
```

★ **`ensureControlServer()` 在分支之前**（`Source/PluginProcessor.cpp:1585`，`#if` 在 `Source/PluginProcessor.cpp:1587`）——这一点是 §3 成立的前提。

### 1.3 需要更正的两处说法

**① 补丁头说 "ErraSynth never draws that editor - it has its own"。**

`patches/vital-errasynth.patch:12-16` 的原话是早期阶段写的。但 `Source/PluginEditor.cpp:117-125` 明写：

```cpp
setLookAndFeel (DefaultLookAndFeel::instance());   // vital 的 LaF
gui_->reset();
gui_->setOscilloscopeMemory (proc_.engine().getOscilloscopeMemory());
gui_->setAudioMemory (proc_.engine().getAudioMemory());
gui_->animate (LoadSave::shouldAnimateWidgets());
addAndMakeVisible (toolbar_);
addAndMakeVisible (gui_.get());                    // ← 画的就是 vital 的 FullInterface
```

⇒ **切到 ON 时画的确实是 vital 完整界面**。那句补丁注释与当前代码不符。

**② "UI 层与 vital 耦合"要分路径看。**

- `OFFICIAL_UI=OFF`（当前）：`Source/ui/` 里**零处** `vital::interface::`，全是 `juce::` 基类（`Source/ui/ControlWidgets.h:190` 的 `ControlKnob : juce::Slider`、`Source/ui/ControlWidgets.h:359`、`Source/ui/ControlWidgets.h:438`）。看着像 vital，是因为调色板**逐色抄**自 `default.vitalskin`——`Source/ErraSynthLookAndFeel.h:9-17` 的注释写着 verbatim。
- `OFFICIAL_UI=ON`：直接复用 vital 的 203 个界面文件。

---

## 2 四个抱怨 → 切 ON 后的变化

| 抱怨 | 切 ON 后 |
|---|---|
| 参数掉进 MORE 找不到 | **消失**。vital UI 覆盖全部 794 控件（`CMakeLists.txt:63-65`），没有 MORE 这个概念 |
| 加功能要先造轮子 | **消失**。vital 一个功能一个 section 文件（42 个） |
| 控件手感差 | **消失**。就是原版 |
| 改 UI 重编太慢 | ⚠️ **待实测，可能变差** —— 见 §4.2 |

★ 另有一笔已知的历史债：自研界面**重写了 vital 已经有的编辑器**。

| 在 `Source/ui/Visualisers.h` 里的 | vital `editor_components/` 里已有的 |
|---|---|
| `EnvCurveView` `Source/ui/Visualisers.h:1400` | `envelope_editor.cpp` — 1,120 行 |
| `LfoCurveEditor` `Source/ui/Visualisers.h:1709` | `line_editor.cpp` — 1,106 行 |
| `WaveView` `Source/ui/Visualisers.h:465` | `wavetable_3d.cpp` — 812 行 |
| `FilterResponseView` `Source/ui/Visualisers.h:2708` | `filter_response.cpp` — 635 行 |

**"手感不如 vital"的根源是重写了一份，不是 vital 的没搬过来。** 整块搬 UI 不解决这个问题。

---

## 3 关键发现：AI 页可以独立挂载

`Source/ui/AiPage.h:3-16` 的 include 清单里**没有任何自研 UI 头**：

```cpp
#include <juce_gui_basics/juce_gui_basics.h>
#include "../ControlServer.h"
#include "../FxBridge.h"
#include "ErraSynthTheme.h"
#include "ModDrag.h"      // 只为 moddrag::trace
#include "UiSettings.h"
```

构造只需要两样东西（`Source/ui/ErraSynthEditor.cpp:1879` 原话："the page talks to the server object the processor already owns"）：

```cpp
if (auto* server = proc_.getControlServer())
    aiPage_ = new osui::AiPage (proc_, *server);
```

- `getControlServer()` 是**公开**访问器：`Source/PluginProcessor.h:234`
- `createEditor()` 在**分支之前**就调了 `ensureControlServer()`：`Source/PluginProcessor.cpp:1585`

⇒ **`OFFICIAL_UI=ON` 时 `getControlServer()` 必然非空**，AI 页可以直接挂到 vital 界面上。

⇒ **不必在"vital 手感"和"AI 驱动"之间取舍。** 这正是项目的定位（vital 没有的两样：Serum 预设导入 + 外部 AI 可驱动）；前者已做成工具栏（`Source/PluginEditor.h:9`），后者挂上去即可。

---

## 4 "移动位置"的收益分析

### 4.1 整块搬 = 收益 0

切 ON 就能跑 vital UI，所以"把 203 个文件搬进仓库"**不产生任何新功能**。它只解决一件事：**能不能自由编辑 vital 的界面源码**。

代价（实测）：

- 2.3 MB / 51,256 行进入仓库
- 补丁 21 个文件里的 **9 个界面文件必须同步**，其中含 `src/interface/editor_sections/full_interface.h`（补丁 `patches/vital-errasynth.patch:352`）—— 那是 UI 的顶层文件
- 补丁里 25 处 `OpenSynth fork patch` 标记串是雷区：改了补丁就与 `D:/vital` 不匹配，重放失败
- 之后与上游 vital 同步变难

### 4.2 "改 UI 重编慢"的正解

**现状慢的根因**：`Source/ui/*.h` 全部被一个 TU 包含——`Source/ui/ErraSynthEditor.cpp:1` 是 `#include "ErraSynthEditor.h"`，而 `Source/PluginProcessor.cpp:3` 也 include 它。改任何界面头就重编那两个 TU（其中一个 2,139 行 + 全套头）。

**vital 侧更粗**：5 个 unity 用 `#include "x.cpp"` 把 99 个 `.cpp` 捆成 5 个 TU：

| unity 文件 | include 行范围 | 聚合的 .cpp 数 |
|---|---|---|
| `D:/vital/src/unity_build/interface_look_and_feel.cpp` | 17-22 | 6 |
| `D:/vital/src/unity_build/interface_editor_components.cpp` | 17-48 | 32 |
| `D:/vital/src/unity_build/interface_editor_sections.cpp` | 17-34 | 18 |
| `D:/vital/src/unity_build/interface_editor_sections2.cpp` | 17-40 | 24 |
| `D:/vital/src/unity_build/interface_wavetable.cpp` | 17-35 | 19 |

⇒ 改 vital 的一个 section，要重编它所在的整个 unity（18~32 个文件）。

**正解：把常改的文件从 unity 里摘出来独立编译。**

```
文件还在 unity 里  →  改它 = 重编整个 unity（18~32 个文件）
搬出 unity          →  它成为独立 TU  →  改它只重编它自己
```

而"搬出 unity"和"搬进仓库"是**同一个动作**（§6）。

### 4.3 正确的粒度：一次搬一个

只有你**确实要改**的 section 才值得搬。搬一个约 10 分钟，收益是"改它不再牵动 32 个文件"。

---

## 5 三步方案

### 步骤 1：切 ON，看清现状

零风险（随时切回）。

**做法 α（推荐）：改现有构建树**

```powershell
powershell -File _configure.ps1 -OfficialUi On        # 只重配置
powershell -File _build.ps1                           # 再构建
```

或一条命令：`powershell -File _configure.ps1 -OfficialUi On -Build`

- `_configure.ps1` = 新增的配置脚本（工作区根）。它存在的理由：`_build.ps1` 只跑 ninja、**从不重跑 CMake**，而改了 cache option 不重配置的话 ninja 还会按旧定义编，开关会静默失效
- 重编范围：**ErraSynth 主目标的全部 TU**（`Source/*.cpp` ~20 个 + 5 个 interface unity）。原因：compile definition 是 `PRIVATE` 的，definition 一变，该目标每条编译命令行都变
- **引擎 archive 不受影响**——它们不继承这个 definition
- 装机：在仓库根跑 `./sync-build.sh`（它会先 taskkill）
- 切回：`powershell -File _configure.ps1 -OfficialUi Off -Build`

**做法 β：独立构建树**（不打扰日常构建）

仿 `_build_sym.ps1:42-53` 建 `C:\osb_official`。代价是多一个构建树 + 装机路径要单独处理。只在你打算长期保留两套时才值得。

★ **构建前先关掉插件实例**：`_build.ps1:16` 会 `Get-Process ErraSynth | Stop-Process -Force`。

### 步骤 2：把 AI 页挂到 vital 界面上

需要先定**挂载方式**（尚未定）：

| 方式 | 落点 |
|---|---|
| (a) 侧栏 | `Source/PluginEditor.cpp:151-157` 的 `resized()` 里从右侧切一块 |
| (b) 弹窗 / 覆盖层 | 工具栏加一个 AI 按钮（工具栏在 `Source/PluginEditor.cpp:124` 挂载） |
| (c) 工具栏开关 | 复用现有工具栏行 |

改动面：`Source/PluginEditor.h:42-57` + `Source/PluginEditor.cpp:109-157`，约 60 行。**AiPage 本身不用改。**

### 步骤 3：按需搬迁

见 §6。只有 §4.2 实测确认"重编确实慢"、且你确实要改某个 section 时才做。

---

## 6 按需搬迁的精确操作

### 6.1 文件三分类

以 `D:/vital/src/interface/` 下的文件为准：

| 类别 | 文件 | 搬它要做什么 |
|---|---|---|
| **A 可自由搬** | 绝大多数（源文件不在补丁里） | 摘 unity 一行 + 复制 + 改 CMake，不碰补丁 |
| **B 搬则必同步补丁**（9 个，全在 `patches/vital-errasynth.patch`） | `equalizer_response.cpp` → `patches/vital-errasynth.patch:186`<br>`filter_response.cpp` → `patches/vital-errasynth.patch:230`<br>`distortion_section.cpp` → `patches/vital-errasynth.patch:272`<br>`flanger_section.cpp` → `patches/vital-errasynth.patch:311`<br>`full_interface.h` → `patches/vital-errasynth.patch:352`<br>`phaser_section.cpp` → `patches/vital-errasynth.patch:365`<br>`fonts.cpp` → `patches/vital-errasynth.patch:404`<br>`shaders.cpp` → `patches/vital-errasynth.patch:426`<br>`synth_strings.h` → `patches/vital-errasynth.patch:437` | 搬前后都要改补丁并跑 `scripts/regen-vital-patch.sh` |
| **C 动不得** | 补丁里 25 处 `OpenSynth fork patch` 标记串 | 改了补丁就与 `D:/vital` 不匹配，重放失败 |

★ 注意 B 类里 `filter_response.cpp` 正好是 §2 想替换的对象之一——**它已被上游补丁改过，搬它有额外成本**。替换它的成本估计因此要上调。

### 6.2 操作步骤（以搬一个 section 为例）

1. **先确认它不在补丁里**（B 类要额外处理）
2. **复制** `D:/vital/src/interface/<子目录>/<名>.{h,cpp}` → `opensynth/Source/vital_ui/<子目录>/`
3. **从 unity 摘掉那一行**：编辑 `D:/vital/src/unity_build/interface_<组>.cpp`，删掉 `#include "<名>.cpp"`
   - `unity_build/` **不在补丁里**（实测 `grep -c unity_build patches/vital-errasynth.patch` = 0）⇒ 改它安全
   - ⚠️ 但 `D:/vital` **不是 git 仓库**，兜底是 `D:/vital-snapshots/vital-working-20260928-232418.tar.gz`
4. **改 CMake**：把新文件加进 `ErraSynth` 的 `target_sources`
5. **解决 include**：vital 用扁平 include（`CMakeLists.txt:236-238` 有说明：每个 interface 子目录都必须是搜索路径），新文件若 include 兄弟文件，要保证搜索路径还在
6. **构建 + 验收**：`_build.ps1` → 见 §6.3

### 6.3 验收

| 检查 | 命令 | 期望 |
|---|---|---|
| 构建洁净 | `tail -1 _build.txt` | `exit=0`，且日志无 `error C` / `LNK` |
| 引擎完整 | `python _acceptance.py` | live `controls`==786、`engineParams`==808、fxp 22/22 |

---

## 7 风险与回退

| 风险 | 回退 |
|---|---|
| 切 ON 后不满意 | `_configure.ps1 -OfficialUi Off -Build` |
| 搬文件后构建坏 | 把 `#include` 行放回 unity + 删掉复制的文件 + 撤销 CMake（每步只碰 1~2 处，回退很轻） |
| 改坏 `D:/vital` | 从 `D:/vital-snapshots/vital-working-20260928-232418.tar.gz` 恢复 |
| 构建期杀进程 | `_build.ps1:16` 强杀 ErraSynth；构建前先关插件实例 |

---

## 8 未决

1. **步骤 2 的挂载方式**（侧栏 / 弹窗 / 工具栏开关）—— 待定，决定改动面
2. **"改 UI 重编慢"的实际量级** —— 切 ON 后实测记录，再决定要不要走步骤 3
3. **`Source/ui/` 那 14,240 行的最终去向** —— 若走完 §5，其中 `Source/ui/Visualisers.h` 的 4 个 View、`Source/ui/ControlWidgets.h` 的 3 个控件会被 vital 的对应实现替代，需要决定何时删除（建议：替代一个删一个，不批量删）
4. **构建缓存里的旧名 option 残留** `OPEN_SYNTH_OFFICIAL_UI:BOOL=OFF`（9-25 改名前的）可清理
5. **补丁头那句过时注释**（`patches/vital-errasynth.patch:12-16`）应当修正 —— 它误导读者以为 vital 编辑器是死代码，实际上 ON 路径会用到它
