# 钢琴窗 / 音符音序器 —— 实施方案与操作指导

这份文档给**接手的 agent**读。它回答三个问题：这东西加在哪、加的时候会撞到什么、怎么证明没撞坏。

本方案按**档 A** 写：① 内部音序器出声并与宿主时钟对齐 + ③ 一键导出 `.mid` 拖进 DAW。
②「MIDI out 把事件打给宿主」单列在 §2.9，作为**可选阶段**，默认不做 —— 理由见 §6 的 ADR-2。

诊断包那套（`osui::diagnostics`）不是本任务的一部分，别顺手改它。

---

## 0 速览

| 问题 | 答案 | 细节 |
|---|---|---|
| 这是什么 | 第 8 个顶层 tab：一个写音符的网格，音符由内部音序器按宿主 ppq 推给引擎 | §2.1 §2.3 |
| 关键路径在哪 | UI `Source/ui/`、处理器 `Source/PluginProcessor.*`、端口 `Source/ControlServer*` | §1.1 |
| 加功能改哪 | 新页面 6 处接线 + 状态 blob 加一段 + 端口一族 + 三个 python 工具 | §2.0 总表 |
| 什么不能动 | `vital` 源码、宿主参数表、`kWidth` / `kPageHeight` 布局常量、音频线程三条纪律 | §1.4 §3 |
| 怎么证明没坏 | `python scripts/_acceptance.py` → `PASS (3/3)`，其中检1 仍是 850 / 872 | §4 |
| 最大的坑 | standalone 下 `uiBpm() == 0`（没有宿主时钟）；停播时内部秒表仍在走 | §7 |

---

## 1 地图

### 1.1 三层，改动落在哪一层

```
Source/ui/PianoRollPage.h         ← 新页面（本任务的 UI 全部在这里）
        │  只读写 NotePattern，不碰音频线程
Source/PluginProcessor.*          ← 持有 NotePattern（消息线程）
        │                          与 NoteSequencer（音频线程），负责两者之间的快照发布
Source/NoteSequencer.h            ← 新：音频线程调度器，往同一块 MidiBuffer 写事件
        │
vital 引擎（不在本仓）             ← 不改。见 §1.4
```

音符**只有一个注入点**：`Source/PluginProcessor.cpp:2844` 的
`vital->processMidi (midi, offset, offset + numSamples)`。

这块 `midi` buffer 上**已经有第二个写入者**了 —— 屏幕键盘：
`Source/PluginProcessor.cpp:2834` 调 `vital->processKeyboardEvents (midi, totalSamples)`，
它落到 `vital` 的 `midi_manager_->replaceKeyboardMessages (buffer, num_samples)`
（`patches/vital-errasynth.patch` 里可 grep 到 `replaceKeyboardMessages`）。

⇒ **音序器只是第三个写入者**，形状和键盘那条完全一样。这让引擎侧的工作量接近于零。

### 1.2 自己的代码清单

| 文件 | 行数 | 本任务要不要动 |
|---|---|---|
| `Source/PluginProcessor.cpp` | 3217 | ✅ 注入 + 状态 blob |
| `Source/PluginProcessor.h` | 679 | ✅ 持有点 + 能力声明 |
| `Source/ui/ErraSynthEditor.cpp` | 5196 | ✅ 接线（6 处） |
| `Source/ui/ErraSynthEditor.h` | 1047 | ✅ 页面指针 + 声明 |
| `Source/ui/Theme.h` | 1090 | ✅ 新 `SectionId` |
| `Source/ui/ErraSynthTheme.h` | 470 | ⬜ 只读（尺寸常量） |
| `Source/ui/RecordingPage.h` | 607 | 📖 **照抄这个形状**，不改 |
| `Source/TakeRecorder.h` | 253 | 📖 音频线程交换的范式，不改 |
| `Source/ControlServer_Note.cpp` | 107 | 📖 `note` 命令族的写法，不改 |
| `CMakeLists.txt` | 881 | ✅ 新 `.cpp` 必须手工登记 |
| `scripts/_acceptance.py` | 331 | ⬜ 不改（除非加了预设往返项，见 §3.3） |
| `tools/errasynth_mcp.py` | 712 | ✅ 工具表 |

### 1.3 对外接口（新东西要接进这五条线）

| 接口 | 单一真源 | 现状 |
|---|---|---|
| 端口命令族 | `Source/ControlServer.cpp:538-546` 的注释表 + `Source/ControlServer.h:88-101` 的声明 | 10 族，路由在 `Source/ControlServer.cpp:581-592` |
| 端口自述 | `Source/ControlServer_Introspect.cpp:62-76` 的 `help` 表 | 少一行 agent 就发现不了新命令 |
| MCP | `tools/errasynth_mcp.py:300` 的 `TOOLS` 表 | 19 个工具；`play_note` 在 `tools/errasynth_mcp.py:227` |
| CLI | `tools/errasynth.py:152` 的子命令 + `tools/errasynth.py:243` 的分支 | 与 MCP 共用 `tools/errasynth_client.py:334` 的客户端方法 |
| 状态持久化 | `Source/PluginProcessor.cpp:3148-3160` | **已是多段 length-prefixed 字符串**，见 §2.2 |

`Source/PluginProcessor.cpp:3173-3175` 的注释说明了为什么读侧要 `readString()` 两次而不是
`readEntireStreamAsString()` —— 加第三段时**这个形状必须保持**。

### 1.4 不能改的

| 东西 | 为什么 |
|---|---|
| `vital` 源码（本仓外，靠 `patches/vital-errasynth.patch` 记账） | 改它要重新生成补丁，而补丁是唯一记录、唯一 undo 途径。**本方案一行都不需要改 vital** |
| 宿主参数表 | 加一个参数就改 850 / 872，而这两个数字被网站、README、验收脚本三方引用。pattern **不进**参数表，见 §3.1 |
| `osui::metrics::kWidth` / `kPageHeight` | 见 §3.2 |
| 音频线程三条纪律 | 见 §3.4 |

`CMakeLists.txt` 里源文件是**逐条列出来的，不是 GLOB** —— 漏登记 = `LNK2019`。
ControlServer 那批在 `CMakeLists.txt:86-101`。

---

## 2 ★ 加功能改哪里

### 2.0 总表

| 加什么 | 改几处 | 成本 | 层数 |
|---|---|---|---|
| 新页面（第 8 个 tab） | 6 | 中 | UI |
| 音符数据 + 持久化 | 2 | 小 | 处理器 |
| 音序器接进 `processBlock` | 2 | **小** | 处理器 → 引擎接口（不改引擎） |
| 端口 `pattern` 命令族 | 5 | 小 | 端口 |
| MCP / CLI | 3 | 小 | 工具 |
| 导出 `.mid` + 拖拽 | 2 | 小 | UI（基建已有） |
| 皮肤分区 | 3 | 小 | UI |
| **编辑器交互（拖音符 / 改长度 / 缩放）** | — | **大** | UI |

最后一行是**这个任务真正的成本**，其余都是接线。别被前七行的"小"误导。

### 2.1 新页面（第 8 个 tab）

现有 7 个 tab 的接线点都在 `Source/ui/ErraSynthEditor.cpp`：

| 处 | 位置 | 说明 |
|---|---|---|
| 建页面 + 加 tab | `Source/ui/ErraSynthEditor.cpp:4385-4394` | REC 页就在这里，**照它的注释读一遍**：新页面只能加在条末，否则移动用户已知的位置 |
| padding 给皮肤 | 同上，`ostheme::tagSection ((*page), ostheme::SectionId::xxx)` | 见 §2.7 |
| 成员指针 | `Source/ui/ErraSynthEditor.h:978-990` | `recPage_` 在 `Source/ui/ErraSynthEditor.h:990` |
| `showPage()` | `Source/ui/ErraSynthEditor.cpp:4700` | tab 名 → index 的映射 |
| 每 tick 轮询 | `Source/ui/ErraSynthEditor.cpp:4434`（30 Hz，定时器在 `Source/ui/ErraSynthEditor.cpp:4042` 起） | `recPage_->syncFromEngine();` 在 `Source/ui/ErraSynthEditor.cpp:4480` |
| dock 归属 | `Source/ui/ErraSynthEditor.cpp:4494-4507` | 见下 |

**dock 要不要留**：`dockAppliesToCurrentPage()`（`Source/ui/ErraSynthEditor.cpp:4494-4507`）
现在只对 AI 页返回假。钢琴窗网格越高越好，`Source/ui/ErraSynthEditor.cpp:4502` 的注释按「256px」
描述 dock 占的高度，而那个高度其实是 `Source/ui/ErraSynthTheme.h:230-231` 一串常量的和
—— **两个数没对过账，要用先自己算**。建议：钢琴窗也隐藏 dock，但**别顺手把键盘也藏了**
（`Source/ui/ErraSynthEditor.cpp:4504-4505` 的注释解释了键盘不属于这个决策）。

页面拿到的尺寸：`Source/ui/ErraSynthTheme.h:422-424`（`kWidth = 1060`，`kHeight` 是五项之和）
与 `Source/ui/ErraSynthTheme.h:396`（`kPageHeight = 311`）；布局入口
`Source/ui/ErraSynthEditor.cpp:4560`，`tabs_.setBounds (r)` 在 `Source/ui/ErraSynthEditor.cpp:4600`。
窗口被宿主拉高时页面会拿到更多高度（页面都是 Viewport），
所以**网格的行数要按实际 `getHeight()` 算，不要写死**。

### 2.2 音符数据与持久化

建议两个新文件，职责分开：

- `Source/NotePattern.h` —— **纯数据 + 纯函数**（步、音高、力度、长度、pattern 长度、swing）。
  不 include juce 音频头，可离线测。
- `Source/NoteSequencer.h` —— **只在音频线程跑**的调度器（§2.3）。

持久化走**第三段 length-prefixed 字符串**：

| 处 | 位置 |
|---|---|
| 写 | `Source/PluginProcessor.cpp:3148-3160`（现在写 `stateToString()` + `userModulesToJson()` 两段） |
| 读 | `Source/PluginProcessor.cpp:3166`，两段在 `Source/PluginProcessor.cpp:3176-3177` |

⇒ **不用改 `vital` 的序列化**。这是本方案能保持"零 vital 改动"的关键。

⚠️ `.fxp`（Serum 1 兼容格式）**装不下** pattern。所以 pattern 只随宿主工程 / `.errasynth` 走。
这是 ADR-3。

### 2.3 音序器接进 `processBlock`

**复用已有的时钟**，不要另起一个：

- `Source/PluginProcessor.cpp:2805-2827` 已经在每块读 `getPlayHead()`：bpm → `setBpm` + `uiBpm_`，
  ppq + playing → `lastSecondsTime`。
- 所以块首的 ppq 可以直接算：`ppq0 = lastSecondsTime * bpm / 60.0`。
  这块的 ppq 线性推进：`ppq(t) = ppq0 + t * bpm / 60 / sampleRate`。
  **bpm 变化只可能落在块边界**，这个假设写进注释里。

调度形状（在 `Source/PluginProcessor.cpp:2834` 调完键盘之后、
`Source/PluginProcessor.cpp:2837` 的块循环之前，把生成的事件合进同一块 `midi`）：

```
1. 取 bpm / ppq0 / playing（上面那三个值）
2. 不 playing ⇒ allNotesOff + 清挂起表，本块不生成任何事件。返回。
3. 连续性检查：|ppq0 - lastPpq| 与「上一块的块长」对不上 ⇒
   判定为跳转 / 循环 / 重新开始 ⇒ allNotesOff + 清挂起 + 本块只发 noteOn
4. start 落在 [ppq0, ppq1) 的音符 ⇒ offset = (start - ppq0) / (ppq1 - ppq0) * numSamples
5. end 落在本区间 ⇒ 在对应 offset 补 noteOff
6. lastPpq = ppq1
```

**注意 2 和 3 不是可选的。** 两个具体理由：

- 停播时 `Source/PluginProcessor.cpp:2847` 的 `lastSecondsTime += numSamples * sampleTime`
  **仍然在走**（只有 playing 才会被 ppq 重置，见 `Source/PluginProcessor.cpp:2814-2817`）
  ⇒ 不加第 2 条，**宿主停了音序器还在播**。
- 不加第 3 条，跳转时挂起的 noteOff 落在新位置之前 ⇒ **残留 note-on 一直响**。

除那块 `midi` 之外**不要**再调一次 `processMidi` —— 那是把同一批音符喂两遍。

### 2.4 端口命令族 `pattern`

按 `Source/ControlServer_Note.cpp`（107 行）的形状新建 `Source/ControlServer_Pattern.cpp`：

| 处 | 位置 |
|---|---|
| 声明 | `Source/ControlServer.h:88-101`（`handleNote` 在 `Source/ControlServer.h:96`，`handleDiagnostics` 在 `Source/ControlServer.h:101`） |
| 路由注释表加一行 | `Source/ControlServer.cpp:538-546` |
| dispatch 加一行 | `Source/ControlServer.cpp:581-592`（`handleDiagnostics` 在 `Source/ControlServer.cpp:591`，`handleNote` 在 `Source/ControlServer.cpp:592`） |
| `help` 表加一行 | `Source/ControlServer_Introspect.cpp:62-76`（`note` 那行在 `Source/ControlServer_Introspect.cpp:76`） |
| CMake 登记 | `CMakeLists.txt:86-101` |

建议的动作集：`get` / `set` / `clear` / `export`（写 `.mid`）。数值一律 `juce::jlimit` 收口 ——
`Source/ControlServer_Diagnostics.cpp` 就是这么做的，照抄。

要点音符听效果时**不要**走引擎，用现成的键盘通路：
`Source/ControlServer_Note.cpp:44` 的 `processor.engine().getKeyboardState()`。

### 2.5 MCP / CLI

| 处 | 位置 |
|---|---|
| 工具函数 | `tools/errasynth_mcp.py`（`tool_play_note` 在 `tools/errasynth_mcp.py:227`，`tool_collect_diagnostics` 在 `tools/errasynth_mcp.py:245`） |
| 工具表 | `tools/errasynth_mcp.py:300` 的 `TOOLS`（加完是 20 个） |
| 客户端 | `tools/errasynth_client.py`（`diagnostics` 在 `tools/errasynth_client.py:334`） |
| CLI | `tools/errasynth.py:152`（子命令）+ `tools/errasynth.py:243`（分支） |

**命名陷阱**：工具参数是 `snake_case`，端口 wire 是 `camelCase`。
映射必须显式写在字典里（`logs_per_family` → `logsPerFamily` 那种），**没有自动转换**。

### 2.6 导出 `.mid` + 拖进 DAW

这条路宿主无关，是"同步到 DAW"最可靠的答案。

| 处 | 位置 |
|---|---|
| 写盘 | `juce::MidiFile`（JUCE 8.0.6，`juce_audio_basics`） |
| 落盘目录 | `ErraSynthAudioProcessor::generatedAudioDir()`（`Source/PluginProcessor.h:177`；REC 页用法见 `Source/ui/RecordingPage.h:480`） |
| 拖出去 | `Source/ui/Visualisers.h:5409` 的 `juce::DragAndDropContainer::performExternalDragDropOfFiles` —— **照抄** |
| 另存对话框 | `Source/ui/ErraSynthEditor.h:482` 的 `diagChooser_` —— FileChooser 的既有用法 |

拖拽前先"写文件再拖"（`Source/ui/Visualisers.h:5386-5410` 的流程），
并且**把拒绝原因记进 `moddrag::trace`** —— 那几行注释解释了为什么"手势没生效"必须留证据。

### 2.7 皮肤分区（新 `SectionId`）

| 处 | 位置 |
|---|---|
| 枚举 | `Source/ui/Theme.h:175-185`（`Source/ui/Theme.h:180` 就是那七个自绘页面） |
| 皮肤文件的名字表 | `Source/ui/Theme.h:191-193` 的 `SectionKey` / `sectionKeys` |
| 打标 | `Source/ui/Theme.h:254` 的 `tagSection` |

⚠️ `sectionKeys` 是**皮肤格式的一部分**：加了 id 就要考虑 `docs/SKIN_FORMAT.md` 里那段列表，
以及"旧皮肤没有这一节"的降级路径。`Source/ui/Theme.h:214-216` 的注释说明了
未知 section 是**计数后继续**而不是拒收文件 —— 别改成拒收。

### 2.8 命名陷阱

| 陷阱 | 说明 |
|---|---|
| `juce::ToggleButton` **没有 `setFont()`** | 编译报 `C2039`。字体只能走 LookAndFeel |
| 新 `.cpp` 不在 `CMakeLists.txt` | 三格式一起 `LNK2019` + `LNK1120`，退出码看着像崩溃 |
| 页面类名与 `SectionId` 名不一致 | 皮肤调试时会认不出谁是谁 |
| 端口动作名用 `snake_case` | wire 上其他族全是 `camelCase` |

### 2.9 ② MIDI out（可选阶段，默认不做）

真要做，是两处**开关**加一处写入：

| 处 | 现值 → 要改成 |
|---|---|
| `CMakeLists.txt:55` | `NEEDS_MIDI_OUTPUT FALSE` → `TRUE` |
| `Source/PluginProcessor.h:79` | `producesMidi() { return false; }` → `return true;` |

前者经 JUCE 的 `JUCE_NEEDS_MIDI_OUTPUT` 属性变成编译期宏 `JucePlugin_ProducesMidiOutput`
（`../JUCE/extras/Build/CMake/JUCEUtils.cmake:1544`），而 VST3 的推送点正被这个宏守着
（`../JUCE/modules/juce_audio_plugin_client/juce_audio_plugin_client_VST3.cpp:3751`）；
VST2 侧见 `../JUCE/modules/juce_audio_plugin_client/juce_audio_plugin_client_VST2.cpp:2127`
的 `supportsMidiOut = processor->isMidiEffect() || processor->producesMidi()`。

**改了这两处之后的三条硬约束**：

1. **必须重新 configure**，否则宏不会重生成。
2. 写入位置必须在 `vital->processMidi(...)` **之后** —— 在之前写会把自己的音符同时喂给引擎，
   等于每块弹两遍。
3. **这套东西的因果要说清楚**：开了它只是"插件愿意把事件交出去"，**宿主不一定给路由**。
   而且任何格式都**没有**让插件往宿主钢琴窗/编排里写字的 API（ADR-1）。
   要宣传"能同步到 DAW"，请用 §2.6 那条。

---

## 3 ★ 硬上限

每条的重点是**撞了要换什么**，不是改哪个数字。

### 3.1 宿主参数 850 / 872

`scripts/_acceptance.py:97-98`（`WANT_CONTROLS = 850` / `WANT_ENGINE_PARAMS = 872`）。

⚠️ 这两个数是**运行期真值**，别抄 `README.md`（里面的 `772 host parameters` 是错的）。

**撞了怎么办**：pattern **不要**做成宿主参数。它是状态 blob 里的一段（§2.2），不是参数。
理由：它一旦进参数表，你要同时改 `scripts/_acceptance.py:97-98`、`README.md`、`site/` 的
现算逻辑和验收交叉核对，四处一起漂 —— 而收益只是"能做宿主自动化"，档 A 不需要。

### 3.2 编辑器尺寸

`Source/ui/ErraSynthTheme.h:422-424`：宽固定 1060，高是 `kBarHeight` + `kTabHeight` +
`kPageHeight` + `kDockHeight` + `kKeyboardHeight`
（各项在 `Source/ui/ErraSynthTheme.h:165-167`、`Source/ui/ErraSynthTheme.h:396`、
`Source/ui/ErraSynthTheme.h:230-231`）。

**撞了怎么办**：**不要**为了塞下钢琴窗去改 `kPageHeight`。
`Source/ui/ErraSynthEditor.cpp:4569-4577` 的注释记着一次教训 ——
改这些常量会在别的页面里开出"159px 的洞"。正确做法是让钢琴窗**横向滚动 + 自适应行高**
（页面已经是 Viewport），需要更多高度就按 §2.1 隐藏 dock。

### 3.3 预设往返 22 项

`scripts/_acceptance.py:101`（`EXPECTED_FXP_CHECKS = 22`）对
`scripts/_fxp_save_test.py:57` 的 `CHECKS` 字典条数。

**撞了怎么办**：如果你**给往返加了新项**，`scripts/_acceptance.py:101` 必须同步改。
只改一边 ⇒ 检2 报"期望 22 项往返，实测 23 项"（判据在 `scripts/_acceptance.py:210-211`）。
pattern 存在 `.fxp` 之外（ADR-3），所以**默认不需要**动这里。

### 3.4 音频线程三条纪律

范式写在 `Source/TakeRecorder.h:1-24`，照它做：

- 音频线程**不分配、不加锁、不碰文件**。缓冲区在 `prepareToPlay` 里一次性开好。
- 音频线程**不被等待**：另一边用 try-lock / 站开（stand-off），抢不到就这一块不管。
- 只有一个地方等，且只等一件事。`Source/TakeRecorder.h:18-24` 说明了为什么。

**撞了怎么办**：消息线程编辑 pattern 时，**不要**把 `std::mutex` 架到音频线程上。
用同一套快照交换：消息线程写一份新的不可变快照，音频线程整块取用。

---

## 4 验收

### 4.1 一条命令

```bash
python scripts/_acceptance.py
```

**期望**：末行 `PASS (3/3)`。三项分别是
（判据在 `scripts/_acceptance.py:22-24`，实现 `scripts/_acceptance.py:129` /
`scripts/_acceptance.py:185` / `scripts/_acceptance.py:216`）：

| 检 | 期望值 | 为什么要这个数 |
|---|---|---|
| 1 引擎完整性 | `controls == 850` 且 `engineParams == 872` | 参数表是宿主与端口共用的契约，少一个就是有人改错了地方 |
| 2 预设往返 | `RESULT: PASS`，22 项 DIFF=0 | 状态 blob 加段/改段是最容易静默破坏的地方 |
| 3 构建洁净 | `_build.txt` 末行含 `exit=0`，全文 0 个 `error C` / `error LNK` | 增量构建失败时 ninja 可能仍返回 0 |

⚠️ `scripts/_acceptance.py` **与正在进行的构建、其他测试互斥**（`scripts/_acceptance.py:48`
的注释），**别并发跑**。快速模式 `--skip-fxp` 见 `scripts/_acceptance.py:6`。

### 4.2 加一次构建

```bash
# 带 MSVC 环境；-Configure 会刷新构建戳
scripts/build-line.ps1 -Configure -BuildTree <构建树>
```

**期望**：日志末行 `exit=0`。`-Configure` 不是可选的：换 commit 而不重配，
打包脚本的一致性守卫会拒包。

### 4.3 本任务特有的三条自检

| 自检 | 怎么做 | 期望 |
|---|---|---|
| pattern 没进参数表 | 跑检1 | 仍是 850 / 872（见 §3.1） |
| 停播不留音 | 宿主停播后听 | 无残留长音。这是 §2.3 第 2 条的验收 |
| 跳转不留音 | 播到一半拉播放头 | 无残留长音。这是 §2.3 第 3 条的验收 |

后两条**必须在真宿主里做**，不能只看代码 —— 它们是时序问题。

---

## 5 术语表

代码注释里当引导词用的词，与注释保持一致：

| 词 | 含义 |
|---|---|
| pattern | 本任务新增的音符数据本身（不含声音） |
| step | pattern 里的一格 |
| ppq | 宿主的 song position，单位是四分音符 |
| `lastSecondsTime` | 处理器里那根跟着 ppq 走的秒表（`Source/PluginProcessor.h:661`） |
| `uiPpq()` / `uiBpm()` | 给 UI 看的两个原子量（`Source/PluginProcessor.h:576-577`） |
| dock | 底部那条调制源条（不是键盘） |
| section | 皮肤可以单独配色的区块（`Source/ui/Theme.h:175`） |

---

## 6 ADR

### ADR-1：不承诺"把音符写进宿主的钢琴窗"

**背景**：需求原话是"同步到 daw 里"。
**决策**：只实现「内部也这么播」+「导出 `.mid` 拖进去」；MIDI out 单列为可选阶段。
**理由**：VST3 / VST2 / AU 都没有让插件往宿主工程里写音符的 API。
插件只能往外说。**这条不是我们的实现选择，是格式的边界。**
**后果**：用户想拿到宿主时间线上的音符，得自己拖一次或录一次。文案要这么写。

### ADR-2：默认不开 `NEEDS_MIDI_OUTPUT`

**背景**：改两个开关就能"发出 MIDI"。
**决策**：不改，留在 `FALSE`（`CMakeLists.txt:55`）。
**理由**：宿主对乐器插件 MIDI out 的路由支持差异很大，开了等于对外承诺一件我们无法保证兑现的事；
而且它会污染二进制的能力声明，让 bug 报告变成"到底是谁发的音符"。
**后果**：想用 MIDI out 的人要先跟我们要。真要开，按 §2.9 的三条约束做。

### ADR-3：pattern 不进 `.fxp`

**背景**：本仓的 `.fxp` 是 Serum 1 兼容格式。
**决策**：pattern 只进插件状态 blob（宿主工程 / `.errasynth`）。
**理由**：`.fxp` 的字段是别人的格式，塞私货会让导出物在 Serum 里行为不可预期。
**后果**：用户把音色存成 `.fxp` 发给别人，会**丢 pattern**。这是预期行为，文档要写。

### ADR-4：音序器不新增第二个音频处理入口

**背景**：`processBlock` 里已有两个音符来源。
**决策**：音序器是第三个**写入 `midi` buffer** 的来源，不是新的音频路径。
**理由**：见 §1.1 的三处引用 —— 引擎本来就按块从一块 buffer 收音符。
**后果**：引擎侧零改动；反过来，任何想"让音序器绕过 MIDI 直接推 voice"的设计都是错的。

---

## 7 地雷

| 现象 | 后果 | 防法 |
|---|---|---|
| standalone 里 `uiBpm() == 0` | 没有宿主时钟可用 | 判据在 `Source/ui/ErraSynthEditor.cpp:200-201` 的 `bpm > 0.0 ? … : "no host"`。**standalone 必须走内部时钟兜底**，否则你没法用那个 exe 测 |
| 宿主停播 | 音序器继续播 | §2.3 第 2 条。原因是 `Source/PluginProcessor.cpp:2847` 无条件推进秒表 |
| 跳转 / 循环 | 残留 note-on 一直响 | §2.3 第 3 条 |
| 在 `processMidi` 之前写自己的音符 | 每块弹两遍 | §2.9 约束 2 |
| 新 `.cpp` 没进 `CMakeLists.txt` | `LNK2019` / `LNK1120`，三格式全挂 | §2.8 |
| 改 `kPageHeight` 之类布局常量 | 其他页面开出空洞 | §3.2 |
| 给 `juce::ToggleButton` 调 `setFont` | `C2039` | §2.8 |
| 皮肤分区漏进 `sectionKeys` | 旧皮肤静默降级 | §2.7 |
| 用 `git commit --only <paths>` 提交 | 共享工作树里**夹带并发会话的改动** | 显式 `git add` 后 `git commit -F <msg>`，**不带路径** |
| 从构建树直接装机 / 出包 | 并发重链时做出混合体（exe 新 dll 旧） | 先把产物快照成最小树再动手，见 §9 |

---

## 8 已知未决

| # | 项 | 状态 |
|---|---|---|
| 1 | **dock 的实际高度**与 `Source/ui/ErraSynthEditor.cpp:4502` 注释里的「256px」 | 未对账。注释是叙述，真值在 `Source/ui/ErraSynthTheme.h:230-231` 的和。**用前自己算** |
| 2 | standalone 下 `getPlayHead()` 具体给什么 | 只知道 `uiBpm()` 会停在 0（`Source/ui/ErraSynthEditor.cpp:200-201`）。内部时钟兜底要多少精度，需实测 |
| 3 | 钢琴窗的交互形态（步 vs 连续、是否吸附、pattern 长度上限） | **未定**，属本任务的设计决定，不是既有限制 |
| 4 | ② MIDI out 在具体宿主里的路由可用性 | 未实测。§2.9 说"宿主不一定给路由"，这条只有实测能收口 |
| 5 | `README.md` 的 `772 host parameters` | 已知陈旧（真值 850，见 `scripts/_acceptance.py:97`）。**本任务不要顺手改它**，它归网站/文档那条线 |

---

## 9 开工前的环境前提

**本机具体路径（构建树 / vital 源目录 / 装机点）不写进这份文档** —— 它在仓里，而仓正在做开源
就绪清理。那三个值的真源是**工作区记忆**（`memory/MEMORY-build.md` 与每日日志），或者直接问 erra。

需要知道的形状只有这些：

| 事 | 事实 |
|---|---|
| 构建入口 | `scripts/build-line.ps1`，**自带 MSVC 环境**。别手调 `vcvars64.bat` —— 它在本机不可用 |
| 产物只在一处 | `<构建树>/ErraSynth_artefacts/Release/` 下的三格式 + `moduleinfo.json` |
| 构建树是**全局锁** | 多会话共享。动手前先看有没有别的构建 / 装机在跑 |
| 换 commit 要重配 | 否则打包脚本的一致性守卫拒包 |
| 出包只需 6 个文件 | 打包脚本从构建树只读 4 个产物 + `generated/erra_build_stamp.h` + `CMakeCache.txt` ⇒ **可以先快照成最小树再动手** |
| 装机脚本**不是并发安全的** | 它是"先清目录再拷"，两边同时跑会互相读中间态。装完必须**自己**做一次只读核对，别只信脚本 |
| 想隔离就开快照 worktree | `git worktree add <路径> --detach <commit>`。⚠️ 新 worktree 冷配置缺两个 gitignored 前提：`third_party/wasmtime/lib/wasmtime.lib` 与 tools 目录进 `PATH` |

---

## 10 速查

```bash
# —— 加一个源文件之后必须做的两件事 ——
#   1. CMakeLists.txt 手工登记（源文件不是 GLOB）—— 见 CMakeLists.txt:86-101
#   2. 重配再构建
scripts/build-line.ps1 -Configure -BuildTree <构建树>

# —— 验收（期望末行 PASS (3/3)，检1 仍是 850 / 872）——
python scripts/_acceptance.py

# —— 快速验收（跳过预设往返，不额外起实例）——
python scripts/_acceptance.py --skip-fxp

# —— 端口上手动试 pattern（端口号见工作区记忆）——
#   {"cmd":"help"}                    先看有没有 pattern 这一族
#   {"cmd":"pattern","action":"get"}
#   {"cmd":"note","action":"on","note":60,"velocity":0.8}   听一下键盘通路还通不通

# —— 只编一个 TU 的语法（构建树是共享锁时别整棵编）——
#   见 skill single-tu-syntax-check-without-build-tree
```

### 文档自身的校验

本文所有 `文件:行` 引用可用 `agent-context-doc` 技能自带的 `verify_citations.py` 机器校验：

```bash
python <skill>/scripts/verify_citations.py docs/PIANO_ROLL_PLAN.md .
```

**期望**：`引用 N 条，异常 0 条`，且无「裸缩写」告警。
⚠️ **改了源码就重跑一次** —— 行号会漂，这个脚本是唯一能替你发现漂移的东西。
