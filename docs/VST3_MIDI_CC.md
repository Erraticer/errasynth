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

## 现在的做法：白名单

JUCE fork 加了一个 patch（`JUCE/` 仓 `976eeac`
`OpenSynth fork patch: VST3 MIDI CC whitelist instead of all-or-nothing`）：

- 新宏 `JUCE_VST3_EMULATE_MIDI_CC_WHITELIST`，值是逗号分隔的 `Vst::CtrlNumber`；
- 只给列表里的控制器建参数，其余 `getMidiControllerAssignment` 返回 `kResultFalse`；
- 未映射的槽位初始化成 `Vst::kNoParamId`（**不是 0** —— 0 是真实存在的第一个参数，
  回 `kResultTrue` 并给 0 会把一条 CC 交叉接到第一个参数上）；
- 宏不定义时行为等于原版 JUCE（全部 130 个），所以对 fork 的其他使用者无影响。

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

合计 16 × 9 = **144** 条，VST3 参数总数 **851 → 995**。

`addParameterChangeToMidiBuffer` 里 JUCE 已经处理了 128/129 的转换
（`channelPressureChange` / `pitchWheel`），所以白名单里的值进来就是标准 MIDI 消息，
引擎侧不需要任何改动。

### 要加一个控制器

只改 `CMakeLists.txt` 那一行，值按 `Vst::CtrlNumber` 填（`pluginterfaces/vst/ivstmidicontrollers.h`），
**不需要再动 JUCE**。加完重编，参数总数 = 995 + 16 × 新增个数。

## 怎么验（不要只数参数）

数参数只能证明参数存在，证明不了它真的驱动了合成器。用
`tools/vst3_cc_probe/`：它像宿主一样加载 .vst3，数控制器，**然后弹一个音、
写弯音参数、测基频**。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\vst3_cc_probe\build.ps1
powershell ... -File tools\vst3_cc_probe\build.ps1 -Bundle "C:\osb\ErraSynth_artefacts\Release\VST3\ErraSynth.vst3"
```

2026-10-19 实测（同一支探针，同一个默认音色）：

| | 修之前（`D:/errasynth` 旧版） | 修之后 |
|---|---|---|
| 参数总数 | 851 | **995** |
| 控制器 | 0 | **9 × 16 = 144** |
| 非白名单 CC3 / CC120 | 0 | **0**（确认没回到 `=1`） |
| 弯音参数 | 根本不存在，无从驱动 | `MIDI CC 0\|129` 存在 |
| 端到端音高 | — | 130.82 Hz → **146.84 Hz（+200.0 音分）** → 回中 130.82（+0.0） |

`+200 音分` 就是音色里 `pitch_bend_range` 的默认 2 个半音。

## 仍然没解决的（与本文无关，但相关）

MPE 打开后**成员通道**弯音满量程是 ±48 半音（MPE 规范默认值），而**主通道**广播
仍乘音色里的 `pitch_bend_range`（默认 ±2）。这是 vital 引擎的语义，要统一得改
`D:/vital` 的 `midi_manager.cpp`，属于另一次改动。
