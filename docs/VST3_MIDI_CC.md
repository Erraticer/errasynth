# VST3 的 MIDI CC：为什么必须映射成参数，以及白名单怎么用

## 一句话

VST3 **没有"弯音"这种事件**。弯音轮、channel pressure、延音踏板和一切 CC，
只能通过 `IMidiMapping::getMidiControllerAssignment` 映射成一个参数送进来；
插件不提供这个映射，宿主就只能丢弃。`noteOn` / `noteOff` 是唯一不依赖它的东西。

## 我们踩过的坑（2026-10-19）

`CMakeLists.txt` 里曾经写着：

```cmake
JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=0
```

注释给的理由是"MIDI CC 仍会走普通 MIDI 输入路径"。**这句话对 VST2 成立，对 VST3 不成立。**
后果是 VST3 版在**所有** VST3 宿主（Live / Cubase / Studio One / Bitwig）里：
音高弯不了、压力滑不动、踏板不响应、panic 无效 —— 只有音符能响。

排除过程记在这里，因为下次看到"某个插件在 FL 里好、在 Live 里坏"会先怀疑宿主：

| 证据 | 值 |
|---|---|
| `Live 12.3.7/Preferences/Log.txt` | `VST3: plugin processor successfully loaded: Erraticer 'ErraSynth' v0.4.0` |
| 同一份日志下一行 | `VST3: parameter count is 851` —— 全是自己的参数，**一条控制器都没有** |
| 对照：同日志另一个插件 | `2081` = 2080 CC + 1，那个才是有通路的 |
| FL 为什么正常 | FL 装的是 **VST2**（`Plugin database/Installed/Generators/VST/`），原始 MIDI 字节直达 |

## 为什么不能简单设成 1

`=1` 会让 JUCE 为 **每个通道 × 每个控制器** 建参数：16 × 130 = **2080 条**
`MIDI CC ch|cc`，全部涌进 DAW 的自动化列表（实测 2095 条参数、只有 15 条可自动化）。
当初关掉它就是为了这个。

## 现在的做法：白名单 + "永远说 yes"

JUCE fork 加了两笔 patch。**下面两个 hash 属于 JUCE 仓，不在本库**——在本库里
`git show` 解析不了；改动本身以 `patches/juce-errasynth.patch` 的形式随本库发布，
把它打到自己的 JUCE 树上就能复现：

1. `976eeac` —— 新宏 `JUCE_VST3_EMULATE_MIDI_CC_WHITELIST`，值是逗号分隔的
   `Vst::CtrlNumber`；只给列表里的控制器建参数。宏不定义时行为等于原版 JUCE
   （全部 130 个），对 fork 的其他使用者无影响。
2. `9f6c1ec` —— **不再对非白名单控制器返回 `kResultFalse`**（见下一节"第二次翻车"）。
   它们全部指向一个共享的 sink 参数 `MIDI CC (unused)`，所以每个
   `getMidiControllerAssignment` 都回 `kResultTrue`。

名单定义在 `CMakeLists.txt`：

| 值 | 控制器 | 用途 |
|---|---|---|
| 129 | `kPitchBend` | 弯音（MPE 成员通道弯音走这里）；JUCE 会转成真正的 `pitchWheel` 消息 |
| 128 | `kAfterTouch` | channel pressure → `channelPressureChange`；MPE 逐音压力 |
| 74 | CC74 | MPE 逐音 slide（也是 GM 的 brightness） |
| 64 | CC64 | 延音踏板 |
| 65 | CC65 | portamento on/off |
| 1 | CC1 | 调制轮 |
| 7 | CC7 | 通道音量 |
| 11 | CC11 | expression |
| 123 | CC123 | all notes off（宿主 panic / 停止） |

合计 16 × 9 = **144** 条，加 1 条 sink，VST3 参数总数 **851 → 996**。

`addParameterChangeToMidiBuffer` 里 JUCE 已经处理了 128/129 的转换
（`channelPressureChange` / `pitchWheel`），所以白名单里的值进来就是标准 MIDI 消息，
引擎侧不需要任何改动。sink 参数的索引落在映射表之外，`getMidiControllerForParameter`
返回 false，所以写给 sink 的值**永远不会**变成 MIDI 消息。

## 第二次翻车：返回 `kResultFalse` 会让宿主"不再问了"

第一版白名单对 121 个不要的控制器如实回 `kResultFalse`，注释还写着"诚实地告诉宿主没有"。
结果：**在 Live 里弯音依然是死的**，而在我们自己写的 JUCE 探针里一切正常。

原因写在 `getMidiControllerAssignment` 的老注释里，被忽略了：

```cpp
return kResultTrue; // Returning false makes some hosts stop asking for further MIDI Controller Assignments
```

宿主是按 `CtrlNumber` 从小到大遍历的。**Live 在第一个 false 就停**——而白名单里
CC0 有、CC1 有、**CC2 没有**。于是 Live 问完 CC0、CC1 就走了，
74 / 128 / 129 一个都没问过。JUCE 自己的宿主实现（`StoredMidiMapping::storeControllers`）
会把 130 个全问一遍、把 false 记成 `kNoParamId` 继续走，所以探针永远是 PASS。

⇒ **教训：探针验证的是"插件答得对"，不是"宿主问得全"。**
用"少建参数"换列表干净，唯一的合法姿势是**照样回答 yes、但指到一个什么都不做的参数**，
不能让宿主听见 no。

同一份 Live 日志里能直接看到补丁在位、却依然没声：
`VST3: parameter count is 995` —— 参数枚举和 `IMidiMapping` 是两条完全独立的路。

## 怎么验（不要只数参数）

数参数只能证明参数存在，证明不了它真的驱动了合成器。用
`tools/vst3_cc_probe/`：它像宿主一样加载 .vst3，数控制器，**然后弹一个音、
写弯音参数、测基频**。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\vst3_cc_probe\build.ps1
powershell ... -File tools\vst3_cc_probe\build.ps1 -Bundle "C:\osb\ErraSynth_artefacts\Release\VST3\ErraSynth.vst3"
```

2026-10-19 实测（同一支探针，同一个默认音色）：

| | 修之前（`D:/errasynth` 旧版） | 白名单版 | 白名单 + 永远说 yes |
|---|---|---|---|
| 参数总数 | 851 | 995 | **996**（144 + 1 sink） |
| 控制器 | 0 | 9 × 16 = 144 | **9 × 16 = 144** |
| 非白名单 CC3 / CC120 | 0 | 0 | **0**（sink 不算控制器） |
| 弯音参数 | 根本不存在 | `MIDI CC 0\|129` | 同左 |
| 写参数 → 音高 | — | +200.0 音分 | **+200.0 音分**，回中 +0.0 |
| MIDI `pitchWheel` 进 buffer（真宿主路径） | — | +200.0 音分 | **+200.0 音分** |
| 成员通道（ch3）弯音 —— Live 钢琴窗 MPE 走这条 | — | — | **+200（MPE 关）/ +4800（MPE 开）** |

`+200 音分` 就是音色里 `pitch_bend_range` 的默认 2 个半音。

> ⚠ 上面「成员通道」那一格在 2026-10-19 记的是 `+200`，**那个数字是错的**：
> 当时的探针从不设置 `mpe_enabled`，ch3 的弯音走的是普通 zoned 路径，压根没进
> MPE 分支。2026-10-20 补上开关后复测，同一支弯音在 MPE 下是 `+4800`。
> 教训：探针判据太松（`> 75 音分` 就算 PASS）时，两种结果都会 PASS，
> 一个 PASS 什么也没证明。

## 真机证据：Ableton Live 12.3.8（2026-10-20）

探针只能证明"插件答得对"，证明不了"宿主问得全" —— 上面那个 `kResultFalse` 的坑
正是这么漏掉的。所以最后是在插件侧加了个一次性抓包（`ERRA_VST3_DUMP` 环境变量或
`D:/errasynth/vst3_dump.enable` 标记文件开启，日常构建不带），用 Live 实跑一次取证。

Live 实跑得到的日志（9731 行）里有四条关键记录：

| 记录 | 内容 | 说明 |
|---|---|---|
| `CCQ` 共 2080 条 | `ch=0..15 cc=74/128/129 -> param …` | 16 个通道的 slide / 压力 / 弯音**全被问到**，没有在第一个 false 处停 |
| `EV` | `NoteOn ch=2 / ch=3 / ch=4` | 音符落到成员通道 —— Live 的 Enable MPE Mode 确实生效了 |
| `PC` | `param=1835232529 value=0.50003 -> ch2 cc129` | 弯音以参数变化的形式下发 |
| `MB` | `PitchWheel ch=2: 8192 → 8189 → 8186 → 8183 → 8180` | 逐音弯音**真的进了引擎**，不是到参数就断了 |

**Live 侧还有一个必做步骤**：VST3 插件的 MPE 模式要手动开（设备链里点插件标题栏
右侧 `…` → Enable MPE Mode，标题栏会显示 `MPE`）。Ableton 官方文档写明：没开 MPE 的
插件，per-note slide / 弯音会被**宿主自己过滤掉**，一个字节都到不了插件；而 VST3 API
没有让插件自报"我支持 MPE"的途径，所以这一步没法自动完成。

另外 Live **只扫** `C:\Program Files\Common Files\VST3`（global）和 `D:\errasynth`
（custom，见 `Preferences\PluginScanner.txt`）。`%LOCALAPPDATA%\Programs\Common\VST3`
是 FL 的路径，往那里拷文件 Live 永远看不见。

### 要加一个控制器

只改 `CMakeLists.txt` 那一行，值按 `Vst::CtrlNumber` 填（`pluginterfaces/vst/ivstmidicontrollers.h`），
**不需要再动 JUCE**。加完重编，参数总数 = 996 + 16 × 新增个数。

## MPE 弯音范围：两条路，各乘自己的（2026-10-20 已修）

打开 MPE 后弯音走两条路，范围各是各的：

| 路径 | 引擎调用 | 乘什么 | 面板上的旋钮 |
|---|---|---|---|
| 主通道 / 非 MPE | `setZonedPitchWheel` | `pitch_bend_range`，默认 2 半音 | TUNING → **BEND** |
| MPE 成员通道 | `setPitchWheel` | `mpe_bend_range`，默认 48 半音（MPE 规范值） | TUNING → **MPE BEND** |

以前成员那条乘的是 `voice_handler.h` 里的常量 `kLocalPitchBendRange = 48.0f`，
面板上的 BEND 对它毫无作用 —— 同一条弯音，非 MPE 是 +200 音分，MPE 是 +4800，
**差 24 倍**。发 ±12 的控制器因此会得到整整一个八度。

48 现在只是 `mpe_bend_range` 的默认值：范围 1..96 半音，能自动化、能进预设。
引擎侧把 `kLocalPitchBendRange` 换成了 `VoiceHandler::local_pitch_bend_range_`
（`setLocalPitchBendRange()` 写，`prepareVoiceValues` 读），
`SynthBase::setMpeBendRange()` → `SoundEngine` → `VoiceHandler` 一路传下去；
ErraSynth 侧在 `syncMpeFromControls()` 里推，和 `mpe_enabled` 同一个时机。

### 顺带修掉的：切模式时的弯音残留

两套弯音各存一个数组（`pitch_wheel_values_` / `zoned_pitch_wheel_values_`），
而 `prepareVoiceValues` **只读 zoned 那套**去喂 `pitch_wheel()`。切到 MPE 之后
zoned 那套再没人写，可它还在参与运算 —— 新音符就带着上一段普通弯音的偏移起音。
实测基准音高从 130.82 Hz 漂到 146.86 Hz，正好 +2 半音。

`MidiManager::setMpeEnabled()` 现在只在**状态真的改变**时调
`VoiceHandler::resetPitchWheelState()`，把两套数组清零，并让所有按住的音放下
`local_pitch_bend`。只在变化时清，是因为这个函数每次参数写入和每次 GUI 刷新都会被调。
