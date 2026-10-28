# 采样器拓展 —— 任务说明（未开工）

> **这份文档解决什么**：把 SAMPLE 从「一个带循环开关的采样播放器」变成「一个能用的采样器」。
> 它写的是**为什么做、今天差什么、接缝在哪、分几期、每期判据、开工前必须拍板的四件事**，
> 不是格式规格。多采样的容器格式（暂名 `SAMPLER_FORMAT.md`）等 §9 的决策拍完再写 ——
> **现在不存在，别去找**。
>
> **状态：未开工。** 今天的采样器 = `SampleSource`：全局一个实例、11 个参数、整文件循环、
> 编辑（trim/fade/level）**只影响导出不影响发声**。实测日期 2026-10-11，HEAD `056d693`。
> 本文每个数字在 §附 的复现命令里都能重跑。

---

## 1 结论

| 判断 | 依据 |
|---|---|
| **该做，而且它是「Serum 预设导入」的一部分** | `Serum2Converter.h:19` 自己写着 Serum 2 有五个振荡器槽（**granular / multisample** / spectral / noise / sub）。我们只把 noise 那一个采样映射进来了（`:769-790`），**multisample 槽整个丢掉**，只留一条 note。导入保真度的天花板就是采样器的能力上限 |
| **做得动，但必须切成两半** | 一半在现有结构里，**不碰任何格式**（编辑发声 / 循环点 / 起播偏移 / 反向）；另一半（zone 映射 + 多采样）**必须动预设格式**，是破坏性变更 |
| **真正的风险不是算法，是内存与载入卡顿** | 引擎给每个采样建带限 mip 金字塔，**RAM ≈ 4 × 采样点数 × 声道**（= 16 bit 立体声文件体积的 **8 倍**）；重建在消息线程上做，还会自旋等音频线程放手 |
| **有一条现存缺陷，与做不做无关** | 40 s 以上的文件被**静默砍掉**（§2 第 3 条） |

---

## 2 今天是什么（五条反直觉的事实）

**1. 全场只有一个采样器实例，一个采样缓冲。**
`ProducersModule` 构造里 `new SampleModule()`（`producers_module.cpp:32`），`SoundEngine::getSample()`
（`synthesis/synth_engine/sound_engine.cpp:432`，一路转手到 `synth_voice_handler.h:59` 的 `getSample()` —— 全引擎
**只有 VoiceHandler 那一份 `producers_`**，所以只有那一个 `Sample`）就是那个 `Sample`。它的输出两个去向：① 作为 *sample output* 喂给三个振荡器
（`producers_module.cpp:60` `setSampleOutput`）；② `kLevelled` 按 `sample_destination` 混进
raw / filter1 / filter2 / direct（`producers_module.cpp:125-138`）。
⇒ **没有「每个振荡器一个采样器」这回事**，也没有第二个采样槽。

**2. 播放是「每声部一个读指针」，但采样是全局一份。**
`sample_index_` 是 `poly_float`（4 宽 SIMD，`sample_source.h:211`）⇒ 复音是现成的。但读的是同一个
`sample_`。**「每个音符读同一个采样的不同位置」可以，「不同音符读不同采样」现在不行** —— 这是 zone 那条线的全部难度所在。

**3. 超过 40 秒的文件会被静默砍掉。**
`Sample::loadSample` 里 `static constexpr int kMaxSize = 1764000`（`sample_source.cpp:271`），
**= 40.0 s @44.1 k / 36.75 s @48 k**，而且 `size = std::min(size, kMaxSize)` 之后**没有任何提示**。
入口 `PluginProcessor::loadSampleFile` 用的上限是 `kMaxGeneratedSamples = 17640000`
（`PluginProcessor.cpp:2260`）—— **整整 10 倍（400 s）**。
⇒ 今天丢一个 60 秒的 wav 进去，会听到 40 秒然后没了，界面不报错。
**这是现存缺陷，不管做不做采样器都该修。**

**4. 界面上的 trim / fade / level 不发声。**
`Sample::Edit` 的注释写死了：*"Nothing reads these for audio. The engine still plays the untouched
sample; the edit describes the file that leaves the synth."*（`sample_source.h:44-45`）。
`SampleView` 上八根抓手、淡变曲线、电平推子，**全部只改「导出成 wav 时写成什么」**
（`SampleEdit.h:261 bakeToFile`）。在插件里听，永远是原始未编辑的文件。
⇒ 这是所有"采样器"直觉里最反常识的一条。

**5. 采样是**内嵌进预设**的，不是引用文件。**
`Sample::stateToJson` 把 PCM 转 int16 再 base64 成 `samples` / `samples_stereo` 写进预设
（`sample_source.cpp:311-330`），读回走 `jsonToState`（`:344`）+ `LoadSave::loadSample`（`load_save.cpp:199`）。
引擎上限那 40 s 立体声 ⇒ **PCM 7,056,000 B ⇒ base64 ≈ 8.97 MiB / 每个预设**。
⇒ 一个采样还能这么活；**一个采样库不可能**。这是本任务的分水岭。

**内存账**（换算公式，可复算）：mip 金字塔 = 升采样 ×2 + 原尺寸 + 逐八度减半到 4 点
（`sample_source.cpp:199-264`）= **4 × 采样点数**，再乘声道与 4 字节/浮点：

| 素材 | 16 bit PCM 文件 | 引擎 RAM |
|---|---|---|
| 5 s 立体声 @44.1 k | 0.84 MiB | **6.7 MB** |
| 10 s 立体声 @44.1 k | 1.68 MiB | **13.5 MB** |
| 40 s 立体声 @44.1 k（引擎上限） | 6.73 MiB | **53.8 MB** |

即 **RAM ≈ 16 bit 立体声文件体积的 8 倍**。

---

## 3 缺口清单

按「能不能在不碰格式的前提下交付」分两栏。

### A 栏：不碰格式（现有结构里能做完）

| # | 缺什么 | 现状证据 | 改哪里 | 量 |
|---|---|---|---|---|
| **G1** | **编辑不发声** | `sample_source.h:44` 注释；引擎仍播未编辑的原始缓冲 | `Sample::loadSample` 的带限重建路径（`sample_source.cpp:270/286`） | 小，但**连带 G2** |
| **G2** | **没有循环点** | 11 个 `sample_*` 参数里只有 `sample_loop`（整文件开关）+ `sample_bounce`（乒乓）；`process` 里 `current_index - audio_length`（`sample_source.cpp:512-514`）就是全部循环逻辑 | `Edit` 加 loopStart/loopEnd/crossfade + `process` 读它们 | 中 |
| **G3** | **没有起播偏移 / 反向 / one-shot** | 起播只由 `reset_value`（0 或随机相位）决定（`sample_source.cpp:431`） | `Edit` 加 start / reverse + 起播取值 | 小 |
| **G6** | **1.764 M 静默截断** | `sample_source.cpp:271` vs `PluginProcessor.cpp:2260` 差 10 倍 | 抬上限 **或** 至少在界面上报错 | 极小 |

### B 栏：必须动格式（破坏性）

| # | 缺什么 | 现状证据 | 为什么必须动格式 |
|---|---|---|---|
| **G4** | **没有 zone**：根音 / 键区 / 力度层 / round robin | 全局一个 `Sample`；`SampleSource` 只有 `kMidi` + `kNoteCount` 两路输入（`sample_module.cpp:41-42`），**没有 velocity** | 一个 zone 是一组「采样 + 映射」，装不进现在这个"一个名字 + 一段 PCM"的槽 |
| **G5** | **多采样装不进预设** | 预设 base64 内嵌 PCM，40 s 就 8.97 MiB（§2 第 5 条） | 多采样必须改成**文件引用 + 库目录**，并回答"预设还自包含吗" |
| **G7** | **没有切片**（瞬态检测 → 每键触发一片） | 全仓库无 slice / transient 相关命名 | 切片表要跟着采样一起存 |

**明确不做（这一期）**：时间/音高独立（time-stretch）。`SampleSource` 本质是一个变速重采样器
（`phase_inc_`，`sample_source.cpp:421`），独立走时是另一套算法，不在本任务边界内。

---

## 4 接缝在哪（本任务可行的根据）

绘制/播放的接缝**是集中的**，这是它可行而不是"要动 400 处"的原因：

| 层 | 文件 | 管什么 |
|---|---|---|
| 播放器本体 | `D:/vital/src/synthesis/producers/sample_source.{h,cpp}`（223 + 564 行） | `Sample`（缓冲 + edit + 序列化）与 `SampleSource`（读指针 + 循环 + 音高） |
| **参数注册** | `D:/vital/src/common/synth_parameters.cpp:230-251` | **新增任何 `sample_*` 控制名只能加在这里** —— 不加，UI / AI / 宿主 / 预设全都看不见它 |
| 参数接线 | `D:/vital/src/synthesis/modules/sample_module.cpp:29-51` | controller → 处理器输入 |
| 混音去向 | `D:/vital/src/synthesis/modules/producers_module.cpp:125-138` | `sample_destination` 决定进哪条总线 |
| 序列化 | `sample_source.cpp:311/344` + `load_save.cpp:100/199` | 预设里"采样 + edit"的存与读 |
| 加载入口 | `Source/PluginProcessor.cpp:2237 loadSampleFile` | 文件 → 引擎的唯一通道（UI 浏览器、REC 的 TO SAMPLE、AI 生成链都走它） |
| UI 模型 | `Source/ui/SampleEdit.h`（328 行，纯头） | `Edit` 模型 + `envelopeAt()` + `bakeToFile()`；**编辑模型唯一真源** |
| UI 绘制/手势 | `Source/ui/Visualisers.h:3424 class SampleView` | 波形 + 播放提亮 + 8 根抓手 + 平铺浏览器 + take 模式 |
| UI 旋钮表 | `Source/ui/PanelLayouts.h:183 samplePageLayout()` | PLAYBACK / PITCH / OUTPUT 三组 |
| AI 参数表 | `Source/ai/skills/reference/oscillators.md:74` | AI 读的 `sample_*` 文档，**加了参数不加这里，AI 就不知道** |
| 计数断言 | `scripts/_acceptance.py:88-89` | `WANT_CONTROLS=850` / `WANT_ENGINE_PARAMS=872` —— **加参数这个数就变** |

⇒ **引擎侧只有 3 个咽喉（`sample_source` / `synth_parameters` / `sample_module`），
UI 侧只有 2 个（`SampleEdit` 模型 / `SampleView` 绘制）。** zone 那条线多一个格式层。

---

## 5 真正的难点（诚实清单）

**1. G1 和 G2 是同一件事，别当成两件。**
要让 trim/fade/level 发声，就得在**重新生成带限缓冲的那一刻**把包络乘进去；而循环点本来就该
是 `Edit` 的一部分（"这段是循环区"和"这段是要播的"是同一种描述）。
⇒ 一次改对两个缺口；分开做会写两遍同一个重建路径。

**2. 重建路径会卡界面，而且随采样变大而变痛。**
`createBandLimitedBuffers`（`sample_source.cpp:199`）在**消息线程**跑，末尾还有
`while (active_audio_data_.load()) std::this_thread::yield();`（`:282`）自旋等音频线程放手。
40 s 立体声要建 22 层缓冲。今天只在"换文件"时付这个代价；做成"拖一次抓手就重建"会立刻变成拖不动。
⇒ **必须回答：编辑是实时重建，还是松手才重建，还是后台线程重建。**

**3. 内存 ×4 是硬账，多采样库会被它挡住。**
§2 的换算表。一个 8 键区 × 3 力度层 = 24 个采样，每个 5 秒 ⇒ **160 MB**，还没算预设。
⇒ **必须回答：单库上限多少、载入是整库还是按需、要不要流式（流式=又一套新机制）。**

**4. zone 要新接一路 velocity。**
`SampleSource` 现在收 `kMidi` + `kNoteCount`（`sample_module.cpp:41-42`）。力度分层需要
**第三路输入**，而"这个声部的力度是多少"要由 `ProducersModule` / `SoundEngine` 侧提供 ——
**这条链比 zone 数据结构本身更容易出错**，因为它横切复音架构。

**5. 预设从「自包含」变「引用文件」是破坏性决策。**
跟皮肤从单文件变文件夹同型。后果是连锁的：预设不再能单独发人（要连库走）、
库改名/移动会让预设失效、`.errasynth` 要不要升版本号、旧预设（内嵌 PCM）怎么共存。

**6. 补丁纪律：改 `D:/vital` 任何文件都要同步补丁。**
引擎源码横跨两棵树（`opensynth/` + `D:/vital`）。`GLOB_RECURSE` 会自动收编新增源文件，
但**上游补丁必须一起更新**，否则下一次同步上游会丢。

**7. 数字会变，公开数字必须重取。**
加控制名 ⇒ `_acceptance.py` 的 `WANT_CONTROLS / WANT_ENGINE_PARAMS` 要改；
网站/README 的数字**必须跑 `scripts/_acceptance.py` 拿，不许手打**。

---

## 6 与既有契约的关系

| 契约 | 关系 |
|---|---|
| `docs/SKIN_ECOSYSTEM.md` D 系列 | 无直接关系；但 **D1「容器形态」的取舍同型**（单文件 vs 文件夹），结论应该一致，别一个走文件夹一个走单文件 |
| `docs/MASCOT_FORMAT.md` | **先例模板**：文件夹 = 资产、json 清单、出厂包播种、删掉不复活。多采样的库目录照这个形状 |
| `docs/SKIN_TEXTURE_PLAN.md` | 同一批任务，**建议排在它后面** —— 它俩都要动"用户内容目录 + 格式"，先做哪个都要把格式纪律定下来 |
| `docs/UI_GAP_BACKLOG.md:959` | 第一期采样编辑器的判据在那里（`_ws/_sampleedit_probe.py` 九项）。本任务是它的第二期，**判据要扩项不是重写** |
| `Source/ai/skills/reference/oscillators.md` + manifest | 加参数要同步；**改 AI 文档是两步**（加文件 + 加清单行，缺一即 FATAL），见 `docs/AGENT_DOC_AUTHORING.md` |
| `scripts/_acceptance.py` | §5 第 7 条 |
| Serum 2 导入 | `Serum2Converter.h` 的 note 从 "multisample dropped" 变成 "mapped" 是本任务**最硬的对外成果** |

---

## 7 分期

| 期 | 做什么 | 判据（能做出来就能验） |
|---|---|---|
| **T0** | 钉现状 + **修 G6** | 1.764 M 上限要么抬、要么在界面上报错；写进文档：**今天编辑不发声** |
| **T1** | **G1 编辑发声** | 拖 trim 之后，插件里听到的**长度真的变了**；level 变化的输出 RMS 比值 == 理论增益 |
| **T2** | **G2 + G3 循环点 / 起播 / 反向** | 循环点落在两个过零点上，**循环接缝处无跳变**（相邻样本差 < 阈值）；反向播出的波形是原波形的镜像 |
| **T3** | **G4 + G5 zone 与容器** | 一个两键区（低音区/高音区）的库：弹 C2 与 C6 分别命中不同采样；预设只存库名 + 映射，体积不随采样增长 |
| **T4** | **G7 切片 / 力度层 / round robin** | 切片表 N 片 → N 个键各触发一片；同一键连击命中不同层 |

**T1 是"一根管子通了"**：它证明「编辑能进音频路径」这件事成立，后面全是往同一条管子里加东西。
**T3 之前不要碰格式** —— 前三期出问题时回退代价是一次 revert，T3 之后要迁移用户数据。

---

## 8 验证

沿用本项目既有器具，不新造轮子：

| 验什么 | 用什么 | 判据 |
|---|---|---|
| 数字 | `scripts/_acceptance.py` | 加参数后改 `WANT_*`，重跑全绿 |
| 音频（发声/长度/电平） | skill `juce-plugin-host-verify` 的离线宿主 | **不看界面看样本**：trim 后长度 == 期望帧数；level 比值 == 理论增益；循环接缝相邻样本差 < 阈值 |
| UI（抓手/手势/导出） | `_ws/_sampleedit_probe.py`（九项） | 既有九项 PASS，按新增手势扩项 |
| 载入卡顿 | 计时 | 重建一次带限缓冲的耗时；**这是 T1 的隐性验收项**，数字要落在文档里 |
| 导入 | Serum 2 的 multisample 预设 | note 从 "dropped" → "mapped"；出声 |
| ⚠ 判据纪律 | 不加 `touch` 逼重链 | 只改 mtime 会让三处二进制平白换 md5，装机点与已打的包当场过期 |

---

## 9 ★ 开工前必须拍板的四件事

**D1 第一期的边界：先做 A 栏还是直接上 B 栏？**
- A 栏（推荐）：G1+G2+G3+G6，**不碰格式**，可独立交付，出问题 revert 一次。
- B 栏：直接做 zone + 容器，一步到位但**要迁移数据**。
- 取舍点：Serum 2 的 multisample 导入**只有 B 栏才能兑现**。若近期要向人展示"采样器更强了"，A 栏够用；若目标是导入保真度，B 栏才对。

**D2 编辑怎么发声：载入期重建，还是后台线程？**
- 载入期重建（推荐先做）：简单，复用现路径；代价是**拖抓手会卡** ⇒ 退化成"松手才重建"。
- 后台线程重建：不卡；代价是要处理"旧的还在放，新的已就绪"的交接（引擎已有
  `active_audio_data_` 自旋那套，但那是**换文件**语义，不是**同文件改参数**语义）。

**D3 多采样的容器：文件夹还是继续内嵌？**
- 文件夹（推荐）：`Documents\ErraSynth\Samplers\<库名>\` + `sampler.json` + 采样文件；
  预设只存**库名 + 映射**。与小人的 `Mascots\<名字>\` 同形，社区化也靠它。
- 继续内嵌：预设自包含，但**装不下一个库**（40 s 就 8.97 MiB）。
- 附带必须回答：**预设还自包含吗**（直接影响分发、改名失效、`.errasynth` 版本号）。

**D4 容量政策：抬到多少、单库几个采样、RAM 天花板多少？**
- 三个数必须一起定，因为它们互相约束（§2 换算表：RAM ≈ 16 bit 立体声体积 ×8）。
- 建议起点：单采样上限抬到 10 分钟级；单库 ≤ 32 个采样；**库 RAM 软上限写进界面**（超了就报，不静默）。

---

## 10 未决（不阻塞开工，可以边做边定）

| # | 事 | 备注 |
|---|---|---|
| 1 | 循环交叉淡化的默认时长与曲线 | 交叉淡化一定会做（不淡就爆音），只是默认值 |
| 2 | one-shot 的 choke 语义 | 同键连击是打断还是叠加 |
| 3 | 切片算法 | 瞬态检测阈值谁说了算；要不要手动切 |
| 4 | zone 编辑 UI 放哪 | 现有 SAMPLE 页（`PanelLayouts.h:183`）放不下键区图，可能要新页或浮层 |
| 5 | 库的搜索 / 收藏 / 标签 | 社区化才需要，第一期不做 |
| 6 | serum 2 multisample 导入是不是同一期 | 只有 D1 选 B 栏才有意义 |
| 7 | 旧的"整文件循环"行为要不要保留为默认 | 向后兼容旧预设；`sample_loop` 默认值是 1（`synth_parameters.cpp:236`） |
| 8 | 采样浏览器的平铺列表 | 现在是**平铺**文件列表（`Visualisers.h:3965 audioFilesIn`），库多了会很长 |
| 9 | **要不要流式、走哪条路** | 已单独评估：`docs/HISE_EVAL.md`（借 HISE 的 `hi_streaming` 还是读它的算法自研）。结论倾向后者，等拍板。动机是 §5 第 3 条的"内存 ×4 是硬账" |

---

## 附 复现命令

```bash
# 播放器本体与全部常量
grep -n "kDefaultSampleLength\|kUpsampleTimes\|kBufferSamples\|kMinSize" \
  /d/vital/src/synthesis/producers/sample_source.h     # 29-32
grep -n "kMaxSize\|createBandLimitedBuffers\|Sample::loadSample\|stateToJson" \
  /d/vital/src/synthesis/producers/sample_source.cpp   # 271 / 199 / 270,286 / 311,344

# 全部 sample_* 控制名（11 个，没有 loop_start / loop_end）
grep -n "\"sample_" /d/vital/src/common/synth_parameters.cpp      # 230-251, 657

# 唯一实例 + 输出两个去向
grep -n "new SampleModule\|setSampleOutput\|kLevelled" \
  /d/vital/src/synthesis/modules/producers_module.cpp   # 32 / 60 / 125

# 入口上限 vs 引擎上限（差 10 倍）
grep -n "kMaxGeneratedSamples" Source/PluginProcessor.cpp          # 2260
grep -n "static constexpr int kMaxSize" /d/vital/src/synthesis/producers/sample_source.cpp  # 271

# 编辑不发声（引擎自己的注释）
sed -n '44,45p' /d/vital/src/synthesis/producers/sample_source.h

# UI 侧两个咽喉
grep -n "struct Edit\|struct Pcm\|bakeToFile" Source/ui/SampleEdit.h   # 37 / 117 / 261
grep -n "class SampleView" Source/ui/Visualisers.h                     # 3424
grep -n "samplePageLayout" Source/ui/PanelLayouts.h                    # 183

# 数字断言（加参数后会变）
grep -n "WANT_CONTROLS\|WANT_ENGINE_PARAMS" scripts/_acceptance.py     # 88-89

# 内存换算（RAM ≈ 4 × 采样点 × 声道 字节）
python3 -c "
def ram(n,ch):
    s=[2*n,n]; x=n
    while x>=4: x=(x+1)//2; s.append(x)
    return sum(s)*ch*4
n=1764000
print('40s 立体声 RAM = %.1f MB' % (ram(n,2)/1048576))
print('预设内嵌 base64 = %.2f MiB' % (n*2*2*4/3/1048576))
"
```

---

*写于 2026-10-11。状态：**未开工**，零代码改动。姊妹文档 `SKIN_TEXTURE_PLAN.md` 是同一批任务里的另一件。*
