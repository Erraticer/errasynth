# ErraSynth 重拆交接指引 · 已实现的功能 与 已知的坑
> 📌 文档标注 · 适用任务：全部必读；ReFace 主读 §2 §10，Forge 主读 §5，全部主读 §7（并行锁）

> 面向：接手 ErraSynth「重拆 vital / 多工作区并行」的**任何 AI 会话或工作区**。
> 定位一句话：**vital 引擎 + Serum 预设导入 + 外部 AI agent 可驱动的接口**（GPLv3，免费开源）。
> 这份文档只写**结论**与**坐标**；详细坐标版见工作区根的 `CONTEXT.md`（335 行，56 条 `文件:行` 引用）。
> 全部结论均在 2026-09-29 实测过，未核实的会明确标「未查」。

---

## 0. 先看这三条 —— 它们各自推翻一个常见假设

| 常见假设 | 实测事实 | 证据 |
|---|---|---|
| 「要把 vital 重新拆一遍」 | **引擎侧已经拆完了**（T0–T4 的产物），重复做是纯浪费 | `CMakeLists.txt:261-300` |
| 「切个开关就能跑 vital 的原生 UI」 | **切到 `OFFICIAL_UI=ON` 后启动即崩**（`0xC0000005`），已定位到函数级 | 见 §2 |
| 「现在看到的界面就是 vital 的」 | **跑的是自研 UI**（`Source/ui/` 14,240 行）；vital 那 203 个文件也在编，但从没被挂上去 | `Source/PluginProcessor.cpp:1582-1591` |

**所以「重新拆 vital」的正确起点不是 vital，是 §2 那条崩溃。** 不修它，搬过来也跑不起来。

---

## 1. 引擎拆分已经完成，别重做

`CMakeLists.txt:261-300` 里已经按**依赖**分层（不是按功能）：

```
ErraSynthData   = framework/ + lookups/ + utilities/
     ^        ^         ^
  Filters  Producers  Modulators    三个独立 DSP 叶子
     ^
ErraSynthDsp    = effects/          ← 唯一依赖 filters/ 的 DSP 目录
     ^
ErraSynth       = common/ + modules/ + effects_engine/ + synth_engine/ + Source/
```

- 拆的位置是**实测接缝**，不是拍的：整个 DSP 层只有**一条**跨族 include（`effects/*.h → filters/{linkwitz_riley,one_pole,phaser}_filter.h`）。
- 分层靠 **linker 强制** —— 上层往下伸手直接链接失败，不靠注释保证。
- vital 源码**不 vendor 在仓库里**：活编译源是 `D:/vital`（172M，**非 git 仓库**），仓库里 `serum-synth/vital-src/` 只是快照。
- `Source/vital_compat/JuceHeader.h`（43 行）是引擎 ↔ JUCE 8 的**唯一适配层**：约 200 个 GL 符号靠它的 `using namespace juce::gl;` 解析。**拆模块时最该保住的就是它。**

★ 要动 `D:/vital` 就必须同步补丁：`patches/vital-errasynth.patch`（21 个文件条目，25 处 `OpenSynth fork patch` 标记串），改完跑 `scripts/regen-vital-patch.sh`。**那 25 处标记串绝对不能改** —— 改了补丁就与 `D:/vital` 不匹配、重放失败。

---

## 2. ★★ vital 原生 UI 在本项目上启动即崩（本轮最重要的一条）

**现象**：`-DERRA_SYNTH_OFFICIAL_UI=ON` 构建 → Standalone 启动 → `0xC0000005`（ACCESS_VIOLATION），无任何输出、无 WER 报告。

**定位过程**（可复用）：崩溃无 stderr，所以在 `Source/PluginEditor.cpp` 的构造路径上插了 9 个「写文件即落盘」的标记，逐个收窄：

```
T1 T2              toolbar 构造完成
A                  ErraSynthAudioProcessorEditor 构造体进入（基类+m 成员已构造）
B C D E F G        look and feel / gui_->reset() / 内存 / animate / 子组件 全部成功
R resized entered  ← 最后一个标记
（R2 从未出现）
```

**结论：编辑器构造完全成功，崩在第一次 `resized()` 里。**

| 事实 | 坐标 |
|---|---|
| ON 分支创建的类 | `Source/PluginProcessor.cpp:1582-1591` |
| 崩在 `ErraSynthAudioProcessorEditor::resized()` → `gui_->setBounds()` | `Source/PluginEditor.cpp:151-157` |
| 即 `FullInterface::resized()`（首选嫌疑：它第一行就调 `checkShouldReposition(false)`） | `D:/vital/src/interface/editor_sections/full_interface.cpp:391`（`checkShouldReposition` 在 `D:/vital/src/interface/editor_sections/full_interface.cpp:381`） |
| `FullInterface` 构造里挂了 OpenGL 3.2 上下文并 attach | `D:/vital/src/interface/editor_sections/full_interface.cpp:232-237` |
| `SynthGuiInterface` 在这里 new 出 `FullInterface` | `D:/vital/src/common/synth_gui_interface.cpp:58-64` |

**已排除的假设**（都验证过，别重走）：
- `HEADLESS` 宏未被定义（`build.ninja` 里 0 处）——`D:/vital/src/common/synth_gui_interface.h:22` 那个空实现分支没生效
- `getGuiInterface()` 返回 nullptr 不是原因 —— 三个调用点都有 `if (gui_interface)` 保护（`D:/vital/src/common/synth_base.cpp:101`、`D:/vital/src/common/synth_base.cpp:374`、`D:/vital/src/common/synth_base.cpp:558`），且 `VitalEngine` 已经 override 了它（`Source/PluginProcessor.h:53`）
- `setAllValues()` 不会因参数缺失崩 —— 它用 `controls.count()` 查（`D:/vital/src/interface/editor_sections/synth_section.cpp:845`、`D:/vital/src/interface/editor_sections/synth_section.cpp:852`）
- `wavetable_creators_` / `keyboard_state_` / `oscilloscope_memory_` 均非空 —— `SynthBase` 构造里全初始化了（`D:/vital/src/common/synth_base.cpp:39-54`）

**下一步要怎么做**：给 `FullInterface::resized()` 内部插标记。但那要改 `D:/vital`，**必须同步补丁**（见 §1）。

**附带发现（同样影响 WS-A）**：`_win_capture.py` 的截图靠 `PrintWindow(PW_RENDERFULLCONTENT)`（`_win_capture.py:173`），它**只对 CPU 绘制的窗口有效**。vital UI 是 OpenGL 渲染 ⇒ 整套自动截图链路对它失效（实测 `PrintWindow failed`）。要自动化验证 vital UI，得改用屏幕 DC（`_win_capture.py:215` 的 `grab_screen_rect`），代价是抓的瞬间窗口必须置顶。

---

## 3. 已实现的功能（重做前先看这张表 —— 大部分不用重做）

| 模块 | 实现内容 | 关键坐标 |
|---|---|---|
| **引擎内核** | vital，4 组静态库分层 | `CMakeLists.txt:261-300` |
| **参数桥** | **不是 APVTS**，走 `ValueBridge`；唯一写入口 `setControlValue(name,value)`；同步是单向 20Hz 轮询 | `Source/PluginProcessor.h:154` |
| **控制口** | TCP `ControlServer`，**9 个命令族**（introspect/read/write/mod/preset/analyze/library/generate/note），已从单文件 1850 行拆成 10 个 TU | `Source/ControlServer.h:84-96` |
| **AI 页** | `AiPage`：聊天 + **19 个工具** + 回复语言跟随用户 + 顶部连接设置可折叠 | `Source/ui/AiPage.h:643`（`buildTools()`） |
| **AI 生成音频** | `generate_sample` 走**同意闸门**（`genPending_` + `WaitableEvent`）；Seed-Audio 1.0 协议，时长写进 `text_prompt` 自然语言 | `Source/FxBridge.h` |
| **自研 UI** | 4 页签 OSC / FX / MATRIX / AI；`Source/ui/` 14,240 行**全是 .h** | `Source/ui/ErraSynthEditor.cpp:1719`（`buildPages()`） |
| **Serum 导入** | `.fxp` / `.SerumPreset`；工具栏「IMPORT」+ 全窗口拖放 | `Source/PluginEditor.cpp:67-106` |
| **MORE 兜底** | 没被布局认领的参数**自动**进最后一页的 MORE 组 —— "布局改动永远丢不了控件" | `Source/ui/ErraSynthEditor.cpp:1719-1727` |
| **多实例** | 端口自动避让 + `instances/<pid>.json` 发现文件，环境变量 `ERRA_SYNTH_PORT` 可覆盖 | `Source/ControlServer.h:50-56` |

---

## 4. 三个拓展面：加功能改哪（这是「功能能不能加」的核心）

| 想加什么 | 改几处 | 层数 | 说明 |
|---|---|---|---|
| 一个 **AI 工具** | 1 处 | 🟢 | `Source/ui/AiPage.h:645` 的数组里加一条 `tool(...)` |
| 调整**布局 / 分组** | 1 处 | 🟢 | `Source/ui/PanelLayouts.h` |
| 一个 **OSC 声源列** | 2 处 | 🟡 | `Source/ui/PanelLayouts.h` 加 `ColumnSpec` **＋** `Source/ui/ErraSynthEditor.cpp` 里 `claim` 它（漏了 claim，整列掉进 MORE） |
| 一个 **FX 效果**（引擎已有） | 1–2 处 | 🟡 | `Source/ui/FxPedals.h` 的 `pedalSpecs()` 加一行；**但要先过 §5 的 10 上限** |

三个注册表（都是声明式的，加功能＝加一行）：

- **效果链** `PedalSpec` —— `Source/ui/FxPedals.h:80-93`，注册表 `pedalSpecs()`
- **OSC 列** `ColumnSpec` —— `Source/ui/PanelLayouts.h:103-124`
- **AI 工具** `tool(...)` —— `Source/ui/AiPage.h:643+`

---

## 5. 硬上限（撞过墙的，别再撞）

1. **效果链 10 个已满。** `effect_chain_order` 是 Lehmer code 编码，`10!-1 = 3,628,799` 刚好装满 float 的 24 位尾数，`11!` 装不下。⇒ **加第 11 个效果要换编码，不是改上限**，且跨 4 层（编码器在 `D:/vital`、镜像在 `Source/ui/FxPedals.h:33`、边界在 `Source/SerumTables.h:1373-1378`、迁移在 vital `load_save.cpp`）。重构解决不了。
2. **效果槽只能末尾追加** —— 枚举顺序就是存档格式（补丁原话 "Appended, never inserted"）。
3. **幽灵参数**：离线参数表 807 条，运行期活控件 **785** 个 ⇒ 约 22 个名字**永不存在**。点名一个幽灵参数 = **静默少一格**，不报错。任何覆盖率结论必须用 `--live` 核实。
4. **调制矩阵上限 64 连接**（`vital::kMaxModulationConnections`）。超了要**干净拒绝**，不要静默丢弃。
5. **路由只有两条**：`osc_N_destination` + `sample_destination`。

---

## 6. 坑清单（现象 → 后果 → 防法）

| # | 坑 | 后果 | 防法 |
|---|---|---|---|
| 1 | `synthesis/synth_engine/sound_engine.{h,cpp}` 才是**实际链接**的那份 | 改别处 ⇒ 编译链接全过、零警告，但 live controls 掉到 **684** | 改引擎前先确认动的是这份 |
| 2 | 构建判据不能看 PowerShell 的退出码 | 看不出真失败 | **`tail -1 _build.txt` 必须是 `exit=0`**，且无 `error C`/`LNK` |
| 3 | `_build.ps1` 会**强杀** ErraSynth 进程 | A 构建时把 B 正在测的实例杀了 | 构建前先关插件实例 |
| 4 | 装机路径 3 处硬编码 | A 装机后 B 测到 A 的二进制 | 见 §7 |
| 5 | `.fxp` 存的是**整个 patch**（含效果开关） | 效果关着时读 wet 拿到的是内部默认值 ⇒ 误判「丢值」 | 测试时先打开效果开关 |
| 6 | `analyze` / `render` 命令被禁用 | 离线渲染跑在消息线程会**冻 UI** | 别为了测试放开它 |
| 7 | 控制口 `setMany` 曾把 `null`/`{}`/`[]`/`"abc"` 全变成 0 写入 | 静默错值 | 已修（提交 `8c22c42`），别再改回去 |
| 8 | mod connect 不带 amount 时 amount=0 | 线连上了但**听不出效果** | 控制口已抬到 0.25（vital 编辑器层的 `kDefaultModulationRatio`） |
| 9 | `_win_capture.py` 的 `PrintWindow` 对 OpenGL 窗口无效 | vital UI 截不到图 | 用 `grab_screen_rect`（见 §2 末） |
| 10 | 改 `AiPage.h` 会重编整个引擎 | 迭代慢 | `CMakeLists.txt` 只显式列 4 个 .cpp，改头文件牵连大 |
| 11 | vital 界面是 **unity build**（`#include "x.cpp"` 当**头文件**） | 想单独搬走一个文件，不同时从 unity 列表删那行 ⇒ 重复定义 | `D:/vital/src/unity_build/interface_*.cpp`（**不在补丁里，改它安全**） |
| 12 | 补丁里 9 个界面文件（含 `full_interface.h`、`filter_response.cpp`） | 搬它们必须同步补丁 | 见 §1 |

---

## 7. 多工作区并行的物理约束（决定「能不能并行」）

并行度**按是否碰这四个全局资源定，不按任务数定**：

| 锁 | 位置 | 后果 |
|---|---|---|
| 构建树 | `_build.ps1:20`（硬编码 `C:\osb`） | 两个工作区同时构建会抢同一份 obj |
| 构建期杀进程 | `_build.ps1:16` | 见坑 3 |
| 装机 3 处 | `sync-build.sh:21-26` | 见坑 4 |
| 引擎源 | `D:/vital`（非 git） | 碰它的任务**必须串行** |

- **能并行**：写代码、写文档、只读分析。
- **不能并行**：构建、装机、跑验收。
- **例外**：控制口**本来就多实例安全**（`ERRA_SYNTH_PORT` + `base+i` 自动避让）—— 只有「跑测试」这一步天然可并行。
- 想让构建/验证也并行，得先把 `_build.ps1` 与 `sync-build.sh` 参数化（每线独立构建树 + 独立装机目录），约 1 小时、每线多占 ~1GB。

---

## 8. 验收基线（改完必须跑）

一条命令（约 13 秒）：

```
python _acceptance.py
```

四件事全绿才算没坏：

| 检查 | 期望值 |
|---|---|
| 运行期活控件 | **786** |
| 引擎参数 | **808** |
| 预设往返 | **22/22 PASS** |
| 构建 | `tail -1 _build.txt` == `exit=0` |

★ 786 这个数不能省：它正是坑 1 的报警器（改错文件会掉到 684）。

---

## 9. 现有文档索引（都在工作区根）

| 文件 | 用途 |
|---|---|
| `CONTEXT.md` | **给 AI agent 的上下文**：架构地图 / 三个拓展面 / 硬上限 / 验收 / 术语表 / ADR / 地雷（56 条坐标，机器校验通过） |
| `ErraSynth_UI主线决策_20260929.md` | 两套编辑器的关系、切 OFFICIAL_UI 的步骤、按需搬迁的精确清单 |
| `ErraSynth_功能拓展评估_20260928.md` | 三个拓展面的成本分析 |
| `ErraSynth_拆模块评估_20260928.md` | 哪些模块该拆、并行可行性 |
| `ErraSynth_重构扫描报告_20260928.md` | 三大拆点（AiPage / ControlServer / Visualisers），「按职责拆而非按功能拆」 |
| `ErraSynth_参数接口审计报告_20260929.md` | 786 参数 + 68 项接口 + 36 组调制的审计结果 |

---

## 10. 给 WS-A（搬 UI）的直接建议

按这个顺序做，否则每一步都会白费：

1. **先修 §2 的崩溃**。不改它，vital UI 永远起不来，「搬」没有意义。（需要给 `D:/vital` 加标记 ⇒ 同步补丁）
2. **搬运的粒度是「一次一个文件」，不是「整块 203 个」**。因为：
   - 文件还在 unity 里 → 改它 = 重编整个 unity（18~32 个文件）
   - 搬出 unity → 它成为独立 TU → 改它只重编它自己
   - ⇒「搬出 unity」和「搬进仓库」是**同一个动作**，且它顺带解决了「改 UI 重编慢」这个问题
3. **注意渲染路径是两套**：vital UI 是 OpenGL（`open_gl_context_` + shaders），自研 UI 是 CPU 绘制（`Component::paint`）。要「vital 的手感」就得接受 GL 那套。
4. **`full_interface.h` 加第 5 个 tab 的接缝已经找到了**（如果要挂 AI 页）：
   - `D:/vital/src/interface/editor_sections/header_section.cpp:163` `setRange(0, 3)` → `(0, 4)`
   - 同文件 `D:/vital/src/interface/editor_sections/header_section.cpp:165` 的 `setNames({...})` 加一项
   - `D:/vital/src/interface/editor_sections/full_interface.cpp:650` 的 `tabSelected()` 加一行可见性
   - `header_section.cpp` **不在补丁里**（改它不用同步补丁）；但 `full_interface.h` **在**
