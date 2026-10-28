# HISE 能不能融进我们的采样器 —— 评估

> 2026-10-28。era 提的问题：「能不能把 HISE 融进我们的采样器，HISE 是开源的」。
> 这份文档是**决议用**的：先给结论，再给可复核的证据，最后是三个可选档位。
> 所有外部事实都带 URL 或 GitHub API 字段；所有内部事实都带 `文件:行`，
> 可以用 `python scripts/_zone_refs_check.py docs/HISE_EVAL.md` 校验。

---

## 0 结论（三句）

1. **整体"融"不可行**。HISE 是一套**完整的乐器制作框架**，不是采样器 SDK：仓库 241 MB，
   自带一份**改过的 JUCE**，构建走 Projucer 的 `.jucer` 工程，状态是 XML samplemap，
   声部是自己的 `SynthesiserVoice` 体系。把它塞进一个 Vital fork 里，等于在一个插件里
   并存两套 JUCE、两套声部分配、两套预设格式、两套调制系统 —— 这不是工作量问题，是
   架构上互相抵消。
2. **但有一块可以借**：HISE 里有一个**明确设计成可脱离框架使用**的模块 `hi_streaming`
   （磁盘流式播放采样）。核心 10 个源文件、144 KB 源码，
   `BEGIN_JUCE_MODULE_DECLARATION` 里写着 `dependencies: hi_lac`，
   头注释写着 `STANDALONE_STREAMING`「Set this to true if you add this module to your
   existing C++ project and don't embed it into a HISE Project」。它自带一个
   `setPitchValues(const float* pitchDataForBlock)` 的接缝，**正好对上我们每 block 一个
   相位增量**的现状（`sample_source.cpp:1008`）。
3. **但借它也买不到"大库"**。能装大音源库要四件事：流式读盘、力度分层、round robin、
   库格式/导入生态。`hi_streaming` 只负责第一件；后三件在 `hi_core` 的
   `ModulatorSampler` 里，跟着整套框架。而我们的 `Zone` 今天连力度字段都没有
   （`sample_source.h:120-143`：只有 `low_key` / `high_key` / `root` / `gain` / `edit`），
   一键最多一个 zone（`sample_source.h:41` 的 `kMaxZones` 注释写死了"一个键最多一个 zone"）。

**推荐：走 C 档 —— 读它的算法，写我们的实现**（GPLv3 对 GPLv3，可以合法抄，带署名即可），
把"流式读盘"长在 `vital::Sample` 自己的 COW Bank 上，保住我们的 mip 金字塔。理由见 §5、§8。

---

## 1 "融"的三种含义，三种可行性

| 档 | 做法 | 能不能做 | 一句话 |
|---|---|---|---|
| **A** | 把 HISE 的运行时/播放器整个装进来（子插件宿主式，或搬 `hi_core`） | **不能** | 双 JUCE + 双声部 + 双状态，四条硬冲突（§3） |
| **B** | 只 vendor `hi_streaming` + `hi_lac` + `timestretch`，我们的声部调它的 `StreamingSamplerVoice` | **能**，成本中等 | 拿到流式 + 内置 time-stretch + release-start；赔掉 mip 金字塔（§5） |
| **C** | 只借**算法与设计**，实现落在 `vital::Sample` 里 | **能**，成本中等 | 保住架构与音质；磁盘那套并发/预读要自己写并对（§8） |

---

## 2 事实核验（全部可复核）

| 事实 | 值 | 来源 |
|---|---|---|
| HISE 许可 | **GPLv3 + 商业双许可**（闭源要买；INDIE 600 €/年、PRO 3600 €/年） | <https://hise.dev/> 的 Open Source / Commercial FAQ |
| 我们自己的许可 | **GPLv3** | `LICENSE:1`、`NOTICE.md` |
| ⇒ 许可结论 | **兼容**。两边都是 GPLv3，链接进来不改我们的许可性质；也**不需要**买商业许可（商业许可只是"允许闭源"，我们本来就不闭源） | — |
| HISE 主仓规模 | `size: 246882` KB ≈ **241 MB**（含它自带的、**改过的** JUCE 源码） | GitHub API `repos/christophhart/HISE` |
| HISE 活跃度 | `pushed_at: 2026-10-28`（今天）、`open_issues: 383`、1440 星 | 同上 |
| `hi_streaming` 是不是独立模块 | 是。`BEGIN_JUCE_MODULE_DECLARATION ... dependencies: hi_lac`；`STANDALONE_STREAMING` 的注释原文即"加到已有 C++ 工程里" | `HISE/hi_streaming/hi_streaming.h` |
| `hi_streaming` 体积 | 10 个源文件、**144,022 B**（≈ 4.8k 行，按 30 B/行估）；另含 `lockfree_fifo/`（cameron314 concurrentqueue，MIT/BSD） | GitHub API `git/trees/df2c5f2...` |
| 它的依赖 | `hi_lac`（HLAC 无损编解码，`hi_lac.h` 14 KB + `hlac/` 子目录）、`timestretch/time_stretcher`（**Signalsmith Stretch，MIT**）、JUCE（`juce_core / audio_basics / data_structures / gui_extra / dsp`） | `hi_streaming.h` 的 `#include` 段 |
| 声部类是什么 | `class StreamingSamplerVoice : public SynthesiserVoice`（纯 JUCE 基类，**不继承 HISE 任何东西**） | `StreamingSamplerVoice.h` |
| 它的音高接缝 | `setDynamicPitchFactor(double)`（每 block）+ `setPitchValues(const float*)`（**每采样**的相位增量，注释原文"You can pass a pointer with float values containing pitch information for each sample"） | 同上 |
| 离线渲染 | `SampleLoader::setIsNonRealtime(bool)`，注释点明"offline render context" | 同上 |
| 它的重采样质量 | 单层线性插值：`USE_SAMPLE_ACCURATE_RESAMPLING 0`、`HISE_SAMPLER_CUBIC_INTERPOLATION 0`，且转调被 `MAX_SAMPLER_PITCH 8`（三个八度）钳住 | `StreamingSampler.h` 的宏段 |
| "当 JUCE 模块用"的官方示例 | `christophhart/streaming_example`：`pushed_at 2021-11-04`、7 星、`size 17 KB`（不含 HISE/JUCE 源码） | GitHub API `repos/christophhart/streaming_example` |
| 论坛上的实战结论 | 有人用 JUCE 6 建工程接这套模块，先撞上 `JUCE_STRICT_REFCOUNTER` 的 1200 条编译错误；作者回帖给了绕法并说已修但当时**未推** | <https://forum.hise.audio/topic/4872/building-develop-for-c-api> |
| 官方对"能不能塞进 JUCE 工程"的说法 | d.healey（HISE 核心贡献者）原话：「**HISE is built with JUCE so you would import JUCE code into HISE not HISE code into JUCE.** However... you can also just use HISE's sampler engine as a JUCE module」 | <https://vi-control.net/community/threads/any-suggested-samper-frameworks-for-developing-large-orch-library-using-juce.143765/> |

---

## 3 为什么 A 档（整体融）不行：四条硬冲突

**1. 双 JUCE。** HISE「also includes the (slightly modified) JUCE source code」，
且模块里的 include 是**相对路径**（`#include "../JUCE/modules/juce_core/juce_core.h"`）。
我们用的是自己的 JUCE（`juce_audio_formats` 已在构建里，证据是代码里到处在用
`juce::AudioFormatManager`，如 `PluginProcessor.cpp:3616`）。两份 `juce::String` / `juce::Component`
在同一个二进制里 = ODR 灾难。要消掉，就得把它的 include 改成我们的、并验证它依赖的那些
"轻微修改"在我们的 JUCE 上仍然成立 —— 这是**永久性的移植债**，每次升级 JUCE 都要重做一遍。

**2. 双声部架构。** 我们这边：`ProducersModule` 里挂一个 `SampleModule`
（`sample_module.cpp:21`），而 `ProducersModule` 是**每个声部一个**，所以
`SampleSource` 是"Vital 声部里的一个振荡器"，音高来自 Vital 的每声部调制链
（`sample_source.cpp:1008` 从 `kTranspose` / `kTune` 算 `phase_inc_`）。
HISE 那边：`StreamingSamplerVoice` 是**自己分配声部、自己接 MIDI 的合成器声部**。
两者叠加只有两种结果 —— 要么并存两套声部分配器（内存/CPU 双份，且"哪个键归谁"要写死），
要么把 `SampleSource` 拆掉、改成"每个 Vital 声部手动驱动一个 HISE voice"。
后者是 B 档，能做，但那是**换掉我们的播放器**，不是"融进来"。

**3. 双状态/双容器。** 我们的预设是**一份 JSON document**（`.errasynth` 与 `.vital` 同一份，
`PluginProcessor.cpp:2771`），容器刚在 M3 定成"≥2 个 zone 就落 `<预设名>_samples/*.wav`"。
HISE 的是 **XML samplemap + HLAC 压缩采样文件**。两套并存 = 用户要维护两份音频资产；
迁到它的格式 = M3 昨天刚拍的决定作废，且 HLAC 是它自己的编解码器（要多背一套我们不需要的格式）。

**4. 双调制。** Vital 的调制矩阵作用在 `sample_*` 参数上，每声部、每 block；
HISE 的调制是它自己的 ModulatorChain。**这一条其实没上面三条重**（见 §4），但它是"两套
心智模型"的一部分：用户在我们界面里拧的旋钮，得能翻译成它那边的一次 `setDynamicPitchFactor`
或一条 samplemap 属性，中间每一层都是一次翻译成本。

---

## 4 一个反直觉的窄接缝：它和我们的音高粒度**一样粗**

先看我们这边：`sample_source.cpp:1008`

```cpp
phase_inc_ = utils::centsToRatio(transpose * kCentsPerNote) * sample_rate_ratio * (1 << Sample::kUpsampleTimes);
```

`transpose` 取自 `input(kTranspose)->at(0)` —— **一个 block 一个标量**，不是逐采样。
（对比振荡器：它们走的是逐采样的 `Output` 缓冲。）

⇒ 所以 HISE 的 `setDynamicPitchFactor(double)`（每 block 一个倍数）**不构成音质退步**，
它是同一粒度。而它的 `setPitchValues(const float*)` 反倒是**逐采样**的，将来我们要做
采样精确的颤音，这条路是现成的。

同理，`setIsNonRealtime(true)` 对上我们的离线导出（`bakeToFile` / bounce）——
流式线程在离线渲染里会"跟不上"，它有现成的开关。

**这两条是 B 档真正的价值**：接缝窄，不需要重构我们的声部。

---

## 5 但 B 档会赔掉我们唯一比它强的地方：mip 金字塔

我们的采样在**载入时**就建好了八度金字塔，播放时按 `phase_inc` 选层：

- 建层：`createBandLimitedBuffers`（`sample_source.cpp:201`，末尾 `while (current_size >= Sample::kMinSize)` 一路对半切）
- 选层：`Sample::mipIndex(data, delta)`（`sample_source.h:289`）→ `utils::ilog2(delta)` 钳到层数
- 用层：`sample_source.cpp:1066` `int index = Sample::mipIndex(pcm, phase_inc_[i]);`

HISE 的 streaming voice **没有这一层**：单层数据 + 线性插值
（`USE_SAMPLE_ACCURATE_RESAMPLING 0`、`HISE_SAMPLER_CUBIC_INTERPOLATION 0`），
转调上限 `MAX_SAMPLER_PITCH 8`。

⇒ 拿它的 voice，等于把"升八度不糊"换成"升八度靠线性插值 + 三度上限"。
**这是本评估里最容易被忽略的代价**：它不体现在工作量上，体现在声音上，而且是
我们花了两轮（M1/M2）才做对的东西。

**这也是 C 档的核心论据**：流式要的是"数据从哪来"，不是"怎么读"。把
`SampleData` 换成"预读窗口 + 后台线程"，读的仍然是 mip 金字塔，音质一分不丢。

---

## 6 "大库"叙事的真实缺口，它一行都不管

| 要什么 | 今天有没有 | `hi_streaming` 给不给 |
|---|---|---|
| 流式读盘（不整库进内存） | ✗ 现在**全量进 RAM**：M3 只是把音频挪到文件夹，读回时 `loadZoneTable` 仍然 `readPcm` → `makeSampleData` 全量入内存 | **给** |
| 力度分层 | ✗ `Zone` 里只有键区、根音、增益、edit，没有任何力度字段（`sample_source.h:120-143`） | **不给**（在 `hi_core` 的 `ModulatorSampler` 里） |
| round robin | ✗ 一键一 zone | **不给**（同上） |
| 库格式 / 导入生态（SFZ、它家 samplemap） | ✗ | **不给** |

⇒ **就算 B 档一步到位，也只能说"能装大库了"，不能说"能用库了"。** 后三件是我们自己的
数据模型活，`hi_streaming` 帮不上，这也是为什么它 144 KB 看起来便宜、实际拿到的东西比
想象中少。

内存账（决定"要不要流式"的那个数）：`SampleData` 每帧 4 份 mono_float
（L/R × 播放/循环：`sample_source.h:100-110`）= **16 B/帧**，加上 mip 金字塔
（对半切的和 ≈ 再翻一倍）≈ **32 B/帧**。
一个 5 s @48 kHz 单声道采样 ≈ 3.8–7.7 MB；30 个 zone ≈ **115–230 MB**，还没算预设与
编辑重建时的临时拷贝。`SAMPLER_PLAN.md:135` 记的 160 MB 是同量级。

---

## 7 三档对比

| | A 整体融 | B vendor `hi_streaming` | **C 借算法自研** |
|---|---|---|---|
| 工作量 | 月级，且不收敛 | 1–2 周接线 + 适配，之后长期跟一个外部模块 | 2–3 周，全在熟悉的两棵树里 |
| 主要风险 | 双 JUCE / 双声部 / 双状态互相抵消 | 外来代码进音频线程；`hlac::HiseSampleBuffer` 必须一起背；要 fork 一个 4.9.7 快照 | 并发/预读要自己写对（离线渲染、voice 饿死、buffer 交换时序） |
| 拿到什么 | 整套 HISE 能力（但我们用不上它的 UI/脚本/模块树） | 流式 + 内置 time-stretch + release-start + monolith | 流式（+ 需要时再抄它那三样） |
| 丢掉什么 | 我们的 UI / 调制 / 预设 / M3 容器 | **mip 金字塔**（§5）、M3 的 WAV 容器（要加 HLAC） | 短期内没有现成的 disk-usage 统计、monolith |
| 与现有资产的关系 | 推翻 | 部分推翻（容器、播放器） | 叠加（`Sample` 加一层，`unfold()` 之外再开一个"流式"开关） |

---

## 8 建议：C 档，按四个可借点分步

按"先能跑、再有质量、最后才谈库"的顺序：

1. **`SampleData` 增加"预读窗口"形态**：保留 mip 金字塔，只让最低层（或全部层）按窗口
   懒加载；接口不变（`zoneBuffer()` 拿到的是一个能按 index 取样的东西）。
2. **抄它的并发骨架**（`SampleLoader` 那一套，`hi_streaming/StreamingSamplerVoice.h` 里
   `b1 / b2` 双缓冲 + `swapBuffers()` + `advanceReadIndex()` 返回"饿死"信号）：
   双缓冲交替、后台线程填、音频线程只读，饿死就杀声部（它的 `KILL_VOICES_WHEN_STREAMING_IS_BLOCKED`）。
   —— **算法可以照抄，代码自己写**：两边都是 GPLv3，抄了带署名即可；照抄的好处是
   踩过的坑（交换时序、播放头越过窗口）都已经在注释里。
3. **离线渲染要短路**：导出/bounce 时直接同步读盘（对应它的 `setIsNonRealtime`）。
   这条不写，导出会间歇性掉音 —— 这是这类引擎最典型的上线事故。
4. **最后才谈力度层/RR**：那是 `Zone` 的数据模型改动（加 `low_vel/high_vel/rr_group`，
   `key_to_zone` 从"一键一 zone"变成"一键一列表"），跟 HISE 无关，但**它才是"能用库"的门槛**。
   `SAMPLER_PLAN.md:138` 已经把"zone 要新接一路 velocity"标成本任务最容易出错的一条。

**什么时候改主意走 B**：如果目标不是"做好"，而是"三个月内能装 2 GB 的商业库并开卖"，
那 B 的现成度（time-stretch、release-start、monolith、disk-usage 统计）值这个代价，
**但那时也应该把 voice 换成"它读、我们播"** —— 只借 `SampleLoader`，不借
`StreamingSamplerVoice`，这样 mip 金字塔保得住。这是 B 的一个变种（B′），
代价是要把那两个类拆开（它们当前是耦合的：`SampleLoader` 通过 `friend` 直接被 voice 用）。

---

## 9 要 era 拍的两件事

1. **A / B / B′ / C 选哪一个**（我的建议：C；如果时间比质量重要，B′）。
2. **目标到底是哪一个**：
   - 「能装大库」= 流式就够 ⇒ C 的第一、二步做完就能验。
   - 「能用库」= 还要力度层 / RR / 导入 ⇒ 那是一个**比 M3 更大的任务**
     （`Zone` 数据模型 + `key_to_zone` 重写 + 编辑器 UI + 导入器），
     HISE 的代码在这个阶段**帮不上忙**，最多借它的 samplemap 格式当参考。
