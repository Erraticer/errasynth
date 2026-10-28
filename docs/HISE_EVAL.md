# HISE 能不能融进我们的采样器 —— 评估

> 2026-10-28。era 提的问题：「能不能把 HISE 融进我们的采样器，HISE 是开源的」。
> 这份文档是**决议用**的：先给结论，再给可复核的证据，最后是三个可选档位。
> 所有外部事实都带 URL 或 GitHub API 字段；所有内部事实都带 `文件:行`，
> 可以用 `python scripts/_zone_refs_check.py docs/HISE_EVAL.md` 校验。
>
> **§10 是同日深夜的第二次评估**：§1–§9 的**主结论不变**（不整体融、可借一块），
> 但**推荐变了** —— 现在既不该做 B 也不该做 C，因为"能用库"的真正闸门不是内存。
> 只看一节的话看 §10.3。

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
| 它的依赖 | `hi_lac` + `timestretch/` + JUCE（`juce_core / audio_basics / data_structures / gui_extra / dsp`） | `hi_streaming.h` 的 `#include` 段 |
| `hi_lac` 的依赖（**第二次评估补**） | `dependencies: juce_audio_basics, juce_audio_formats, juce_core` —— **纯 JUCE，不含 `hi_core`**。且有 `#if JUCE_MAJOR_VERSION >= 8` 分支（`AUDIO_READ_PTRS int* const*`，专为 JUCE 8 的 const 化写的） | `hi_lac/hi_lac.h` 的 `BEGIN_JUCE_MODULE_DECLARATION` |
| 我们的 JUCE 版本（**第二次评估补**） | **8.0.6**（`juce_core.h` 的 `version:` 字段，第 47 行）⇒ 上面那个 JUCE 8 分支正好落在我们这一档，不是"老代码碰运气" | 仓外文件，机器校验不到，人工可复核 |
| `timestretch/` 到底是什么（**第二次评估补**） | 3 项：`signalsmith_stretch/`（**Signalsmith Stretch 本体**）+ `time_stretcher.{h,cpp}`（15,708 B 的壳）。本体是**独立 MIT 项目** `Signalsmith-Audio/signalsmith-stretch`（574 星、`pushed_at 2026-10-22`、`license.spdx_id MIT`）⇒ **要 time-stretch 直接拿它，不必碰 HISE** | GitHub API `hi_streaming/timestretch`、`repos/Signalsmith-Audio/signalsmith-stretch` |
| `StreamingSamplerSound` 的官方定性（**第二次评估补**） | 头注释原文：「This class is not directly used in HISE... However, **if you roll your own sampler class and just need to reuse the streaming facilities, you can tinker around with this class**」。且这个头文件里**没有任何 `STANDALONE` 分支**（只有 `HISE_SAMPLER_ALLOW_RELEASE_START`） | `hi_streaming/StreamingSamplerSound.h` |
| 它的读盘方式（**第二次评估补**） | **memory mapped file**（头注释 "using memory mapped file access and a preloaded sample start"），之上再叠预读缓冲 + `b1/b2` 双缓冲 + `diskUsage` 统计 + 饿死杀声部 | 同上 + `StreamingSamplerVoice.cpp` 的 `SampleLoader` |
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

内存账（决定"要不要流式"的那个数），逐项算，不估算：

| 项 | 系数 | 依据 |
|---|---|---|
| 金字塔本体 | **4 × 原始长度** | upsample 1 层 = 2×（`kUpsampleTimes = 1`，`sample_source.h:35`）+ 原长 1× + 对半切到 `kMinSize = 4`（`:37`）累计 ≈ 1× |
| 播放 / 循环两份 | **× 2** | `createBandLimitedBuffers` 同时 push 两套（`sample_source.cpp:201-205`），一个 block 只读其中一套（`:1067`） |
| 立体声 | **× 2** | `left_*` / `right_*` 各一套（`sample_source.h:104-107`） |

⇒ **单声道 32 B/帧、立体声 64 B/帧**。5 s @48 kHz（240,000 帧）单声道 = **7.7 MB**、
立体声 = **15.4 MB**。

- 30 个 zone（单声道 5 s）：**230 MB**
- 128 个 zone = 当前上限（单声道）：**983 MB**；立体声：**1.97 GB**
- 这还没算预设与编辑重建时的临时拷贝。`SAMPLER_PLAN.md:135` 记的「8 键区 × 3 力度层 =
  24 个采样，每个 5 秒 ⇒ 160 MB」与此同量级（那边是单声道口径）。

---

## 7 三档对比

| | A 整体融 | B vendor `hi_streaming` | **C 借算法自研** |
|---|---|---|---|
| 工作量 | 月级，且不收敛 | 1–2 周接线 + 适配，之后长期跟一个外部模块 | 2–3 周，全在熟悉的两棵树里 |
| 主要风险 | 双 JUCE / 双声部 / 双状态互相抵消 | 外来代码进音频线程；`hlac::HiseSampleBuffer` 必须一起背（模块依赖是纯 JUCE、JUCE 8 已有分支，见 §10.1#1；`SampleLoader` 的实现就写在 `StreamingSamplerVoice.cpp` 里，要拆 B′ 就得动那个文件） | 并发/预读要自己写对（离线渲染、voice 饿死、buffer 交换时序） |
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

## 9 要 era 拍的两件事（v1 的问法 —— v2 已改写，直接看 §10）

1. **A / B / B′ / C 选哪一个**（我的建议：C；如果时间比质量重要，B′）。
2. **目标到底是哪一个**：
   - 「能装大库」= 流式就够 ⇒ C 的第一、二步做完就能验。
   - 「能用库」= 还要力度层 / RR / 导入 ⇒ 那是一个**比 M3 更大的任务**
     （`Zone` 数据模型 + `key_to_zone` 重写 + 编辑器 UI + 导入器），
     HISE 的代码在这个阶段**帮不上忙**，最多借它的 samplemap 格式当参考。

---

## 10 第二次评估（同日深夜）：改了什么、结论变成什么

> era 说"再评估一下"。这一节不是把 §1–§9 再说一遍，是**逐条打自己的脸**：
> 哪些断言经不起查、哪些地方漏了东西、以及推荐为什么变了。

### 10.1 我写错了四处（上文已就地改正）

| # | v1 的说法 | 查完的事实 | 影响 |
|---|---|---|---|
| 1 | `hi_lac` 是"必须一起背的负担"，B 要 fork 一个 4.9.7 快照 | `dependencies:` 是**纯 JUCE 三件套**，不含 `hi_core`；且**有 JUCE 8 分支**，而我们正是 JUCE 8.0.6。`StreamingSamplerSound.h` 里连 `STANDALONE` 分支都不需要 | **B 的风险被我高估了** |
| 2 | "每帧 4 份 mono_float = 16 B/帧，金字塔再翻一倍 ≈ 32 B/帧" | 拿立体声的份数（4 份）推出了单声道的结论（32）。正解见 §6 那张表：金字塔 4× × 播放/循环 2× ⇒ 单声道 32、立体声 64 | 数值碰巧对，**过程是错的** |
| 3 | B 能"拿到 time-stretch" | `timestretch/` 里装的是 **Signalsmith Stretch 本体**（MIT，独立仓库，574 星，10-22 还在推），HISE 只加了个 15.7 KB 的壳 | **这条买点本来就不属于 HISE** |
| 4 | B 是"长期跟一个外部模块"，暗指是老代码 | 它 `pushed_at` 是**今天**，`hi_lac` 里专门为 JUCE 8 改了指针 const 性 | 维护活跃度没问题，问题是别的 |

⇒ 这四条全部指向同一个方向：**B 比我说的更容易做**。所以我下面必须给出
"既然更容易，为什么仍然不做"的理由 —— 理由在 10.2，而且是硬的。

### 10.2 一条比内存更硬的闸门：`kMaxZones` 与 `key_to_zone`

`kMaxZones = 128`（`sample_source.h:44`），注释写明依据是**"一个键最多一个 zone"**；
键映射是 `uint8_t key_to_zone[kMidiSize]`（`sample_source.h:159`）—— **一个键存一个下标**。

| 目标音色 | 需要的 zone 数 | 今天 |
|---|---|---|
| 40 键 × 4 力度层，无 RR | **160** | ✗ 超上限 |
| 88 键 × 8 层 × 3 RR | **2112** | ✗ 差一个数量级 |

⇒ **"能用库"不是"给 `Zone` 加两个力度字段"，是 `key_to_zone` 从「一键一 zone」
改成「一键一列表」，上限重定，`Bank` 的越界校验跟着改。** 这条跟 HISE 无关，
也不受流式影响 —— 它在我们自己的数据模型里。

### 10.3 结论的真正变化：**顺序错了，不是选项错了**

v1 把流式排在第一（C 档 2–3 周）。错在：流式买的是"内存不随库大小涨"，而
**今天的库根本长不到需要流式的尺寸** ——

| 目标 | 第一个工作项 | 为什么 |
|---|---|---|
| 我们自己的乐器，几十个 zone | **什么都不做** | 30 zone 单声道 5 s = 230 MB，64 GB 机器上不是问题 |
| 一套能卖的多层乐器 | **先改数据模型**（10.2） | 128 的上限连 4 层 40 键都装不下，流式在这之上无处发力 |
| 装 2 GB 第三方大库 | 模型 → 导入器 → **最后才量内存** | 模型改完才有真实 zone 数，才有"要不要流式"的实数 |

**在闸门后面修仓库没有意义。** 这是 v2 唯一的实质改动：不是"B 还是 C"，
而是**现在既不该做 B 也不该做 C**。

### 10.4 如果只是想把内存砍一半（半天，不是三周）

播放金字塔和循环金字塔**总是各建一份**（`sample_source.cpp:201-205` 两条 `push_back`），
而一个 block 只读其中一套（`:1067`，`loop` 来自 `kLoop`）。**单发音色永远读不到 loop 那套。**

⇒ 懒建（第一次真的把 loop 打开时再建）能省 **50%**：30 zone 230 → 115 MB，
上限处 1.97 GB → 0.99 GB。代价是用户拧 loop 开关时有一次重建停顿 —— 而这个仓
已经有现成的 COW Bank 换指针握手可以复用（`sample_source.h:145-160` 那段注释）。
**这是"先止血"里性价比最高的一刀，v1 完全没提。**

### 10.5 另外验了一条 v1 没写的路：裸 mmap

思路很诱人：播放只需要一个 `const mono_float*`。把 mip 金字塔**在存盘时算好、
以 float32 落盘**，播放时 mmap 进来，`buffer()` 一行不改 —— 没有流式线程、
没有双缓冲、没有饿死判定。30 zone 的库：磁盘 ≈ 1 GB，常驻 ≈ 你正按着的那一两个 zone。

**但有个反证，而且是决定性的**：HISE 自己就是 mmap（`StreamingSamplerSound` 头注释
原文 "using memory mapped file access and a preloaded sample start"），**而它仍然在上面
叠了**预读缓冲、`b1/b2` 双缓冲、`diskUsage` 统计、饿死杀声部。
说明成熟的实现不认为裸 mmap 够 —— 理由也清楚：**缺页发生在音频线程里是一次不可控停顿**
（Windows 上可达毫秒级）。

⇒ 裸 mmap 适合当**两小时能验的探针**（量"缺页可闻否"），不适合当最终方案。
探针若绿，才值得往 §8 那四条走。

### 10.6 修订后的建议（三句话）

1. **不整体融**（同 v1，四条硬冲突不变）。
2. **不做 B**：它的三样"现成"里，time-stretch 是 MIT 可直接拿（10.1#3），
   monolith 我们不需要（M3 的 WAV 更透明、且是我们自己写的），release-start 是"库音色"
   才用得上的东西 —— 而我们连力度层都还没有。**花 1–2 周背一个外部模块，换来的
   恰好是我们不需要的那三样。**
3. **不现在做 C**：先定目标（10.3）。要用库 → 先做 10.2 的模型；不用库 → 内存不是问题，
   最多做 10.4 那一刀。真要做流式那天，仍按 §8 四步，并先跑 10.5 的探针。

### 10.7 要拍的事：从两件变成一件

**产品目标是哪一个？**

- **(a) 我们自己的多层乐器** ⇒ 下一步是 `key_to_zone` 改列表 + 上限重定（10.2），
  流式押后；顺带可做 10.4。
- **(b) 能装第三方大库并开卖** ⇒ 顺序是 模型 → 导入器 → 量内存 → 才谈流式；
  HISE 在这个序列里只剩"samplemap 格式当参考"一个用处。
- **(c) 都不是**，就是现在这个"一两个采样铺键盘" ⇒ 收工，连 10.4 都可以不做。

（v1 问的"A/B/B′/C 选哪个"其实是个假问题 —— 它默认了"要流式"这个前提，
而那个前提在 10.2 面前站不住。）
