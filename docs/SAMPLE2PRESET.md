# 采样 → 预设

`MATCH` 页那条线。这份文档记两件事：每一步做了什么、凭什么认为它对了；
以及 **ErraSynth 对 `D:/vital` 的偏离**——那个目录不是 git 仓库，改动只存在于
文件系统上，重新解压一份 vital 就会丢，所以偏离必须记在这里。

## 现状

| 步 | 内容 | 状态 |
|---|---|---|
| S1 | 分析器与 `sample` 命令：f0 / periodicity / 逐帧周期 / 描述符 | **已落地** |
| S2 | MATCH 页接上读数 | **已落地** |
| S3 | BUILD 切表 + BANDS 双轨对比 | **已落地**，但读数不可重复，见 S5 |
| S4 | SAVE 成预设 | **已落地** |
| S5 | 学 Synplant 2 的生长式匹配（21 基因 + 四枝） | **见本文末** |
| S6 | 前置：一次渲染必须等于一个声音 | **卡在这** |

## S1：凭什么认为 f0 可信

### Vital 自带的检测器有一个上限 bug

`src/common/wavetable/pitch_detector.cpp` 原来从 `kMinLength = 300` 开始扫周期，
配 `max_period = 2048`，覆盖范围只有 **21.5–147 Hz @44.1k**。任何更高的基频都会
锁到次谐波。实测（复刻 `getPeriodError + findYinPeriod`，喂 220 Hz 锯齿）：

```
start=23761  win=8096  →  period=400.90  →  f0=110.00 Hz
                          真值 220 Hz，需 period=200.45     ← 正好 2.000 倍
```

### 改法与它的边界

`kMinLength 300 → 32`。实测覆盖：

| 真值 | 改前 | 改后 |
|---|---|---|
| 55 / 110 Hz | 对 | 对 |
| 200 / 220 / 300 / 440 / 640 / 800 / 1000 Hz | **全错** | 全对（最差 1004.56，0.46%） |
| 1200 Hz 锯齿 | 错 | **仍错**（锁到 1/4 次谐波） |
| 1200 Hz 正弦 | 错 | 对 |

1200 Hz 锯齿修不了：`getPeriodError` 把 `kNumPoints` 按整周期数摊平，短周期
每周期只剩 10 个采样点。这是差分法的分辨率极限，不是常数的错。**ErraSynth 的
分析器不受此限**——它用 FFT 自相关，任何 lag 的分辨率都一样。

### 为什么分析器不用 Vital 的检测器

它只回答"一个周期多长"，而这条线需要三样它没有的东西：置信度（决定 L1/L0
分支）、逐帧周期（滑音和长衰减）、以及不受限的频率范围。

## 偏离清单（`D:/vital`，无版本控制）

| 文件 | 改动 | 为什么 |
|---|---|---|
| `src/common/wavetable/pitch_detector.cpp` | `kMinLength` 300 → 32 | 见上：147 Hz 的上限让 220 Hz 读成 110 Hz，波表低一个八度 |

要还原：把 `constexpr float kMinLength = 32.0f;` 改回 `300.0f` 即可，只有这一处。
**但不要还原**——它连 `analyze` 之外的 `PITCH` 拖放路径一起修好了。

## 两份实现必须给出同一批数字

`Source/SampleAnalyzer.cpp` 是基准，`tools/sample2preset/analyze.py` 是它的另一种
写法，用来对拍。对拍脚本（`_scratch/diff_parity.py`）在同一批素材上比 7 个标量
加 8 个频带，全部收敛到舍入级：

```
probe_late330.wav      f0 差 0.047 Hz   centroid 0.026 Hz   attack 0.002 ms
                       rms 0.004 dB    peak 0.002 dB        bands 0.004 dB
```

对齐过程中修掉的三处漏抄，都是"看着一样、量出来不一样"的那类：

1. **谱窗口起点**：C++ 从样本 0 开始找最响窗，`analyze` 命令和 Python 都从
   settle 之后开始。短促打击素材上差 3.7 dB（attack 抢到了"最响窗"）。
2. **attack 用 RMS 还是峰值**：`analyze` 用每 hop 的 RMS，C++ 一开始写成了峰值，
   差一个 hop。
3. **peak 的统计范围**：Python 用全段，C++ 用 settled。衰减音上差 4.3 dB，而
   `crest = peak - rms` 的两项必须来自同一个窗。现在 `peak_db` 是 settled，
   全段另存 `peak_db_full`。

## 验收

```
sample action=selftest        -> pass（55/110/220/440/640/880/1k + 白噪判 L0）
sample action=info path=...   -> 逐素材读数
```

素材与结果（`_scratch/verify_s1.py`）：

| 素材 | f0 | 误差 | 分支 | periodicity |
|---|---|---|---|---|
| saw110 | 109.99 | 0.01% | L1 WAVETABLE | 0.981 |
| saw220 | 220.05 | 0.02% | L1 WAVETABLE | 0.978 |
| saw440 | 440.37 | 0.08% | L1 WAVETABLE | 0.982 |
| saw640 | 639.61 | 0.06% | L1 WAVETABLE | 0.989 |
| saw880 | 880.91 | 0.10% | L1 WAVETABLE | 0.984 |
| noise | — | — | L0 SAMPLER | 0.015 |
| late330（含 300 ms 静音） | 329.82 | 0.05% | L1 WAVETABLE | 0.966 |
| glide220→440 | 307.75 | — | L1 WAVETABLE | 0.586（漂移 15.5%） |

滑音的 15.5% 周期漂移是**预期**：它证明逐帧跟踪在跟，而不是把整段套成第一个
周期。

## 怎么用（S1 阶段可用范围）

一句话：**数字能从两条命令行通道拿到，鼠标还点不通。** S2 之前 MATCH 页只画波形，
读数面板是空的、`BUILD`/`SAVE` 是灰的——不是坏了，是还没接线。

### 一、页面怎么进

`MATCH` 在标签栏第 10 位（`REC` 与 `PRESETS` 之间）。`OPEN WAV` 或把音频拖到页面上，
会解码前 30 s 并把波形和目标频响画出来。仅此。想让页面一打开就带着某个文件：

```bash
ERRA_SYNTH_MATCH_WAV="D:/samples/rhodes_C3.wav" D:/errasynth/ErraSynth.exe
```

### 二、拿数字：离线参考实现（最快，不启动插件）

```bash
# 需要带 numpy 的解释器，系统 python 没装
"C:/Users/weixi/.workbuddy/binaries/python/envs/default/Scripts/python.exe" \
  tools/sample2preset/analyze.py "D:/samples/rhodes_C3.wav"

# 自检（55/110/220/440/640/880/1k + 白噪声 + 包络 + 频段）
.../python.exe tools/sample2preset/analyze.py --selftest
```

输出是 JSON：`f0_hz` `periodicity` `midi_note` `attack_ms` `decay_db_per_s`
`crest_db` `centroid_hz` `bands_db[8]` `branch`（`L1` / `L1-weak` / `L0`）。

### 三、拿数字：应用内分析器（C++，和插件同一份代码）

插件/独立版启动后控制口自动开（端口从 9765 起递增），命令是 `sample`：

```python
import errasynth_client as osx          # tools/errasynth_client.py
with osx.connect(pid=<pid>) as synth:   # 必须绑 pid，见下节
    synth.raw({"cmd": "sample", "action": "selftest"})
    synth.raw({"cmd": "sample", "action": "info", "path": r"D:\samples\rhodes_C3.wav"})
```

返回 `sample` 对象：`f0Hz` `periodicity` `midiNote` `attackMs` `crestDb`
`centroidHz` `targetDb[8]` `branch` `frames` `periodDriftPercent`。

### 四、两条通道的差别（别拿它们的数字互查）

| | Python `analyze.py` | 应用内 `sample info` |
|---|---|---|
| 源 | 重采样到 44100 + 归一化 + 去静音 | 原始文件，不动 |
| 频段 | 归一化后的相对电平 | 文件原始电平 |

人工合成信号（44.1 kHz、无静音）上两者一致到 0.047 Hz / 0.004 dB；换成 22.05 kHz
的语音就分别读 1079 Hz 和 1074 Hz——0.5% 的差来自重采样，不是算法分歧。

### 五、分支判定怎么读

| branch | 条件（`SampleAnalyzer.cpp:596`） | 该走的路 |
|---|---|---|
| `L1 WAVETABLE` | periodicity ≥ 0.45 | 切表，`WavetableCreator` 有现成路径 |
| `L1 WEAK` | 0.30 ≤ periodicity < 0.45 | 可切表但音高会漂，人耳要复核 |
| `L0 SAMPLER` | periodicity < 0.30，或稳定帧数不足 | 别切表，直接当采样播 |

## 踩到的环境坑

`%APPDATA%/ErraSynth/instances` 在这台机器上堆了 200+ 个陈旧的 discovery 卡片，
`connect()` 按"最新"挑会连到别的构建（表现为 `unknown cmd: sample`）。验收脚本
一律用 `connect(pid=<刚启动的 pid>)` 绑定。

## 已装机（2026-10-22 01:10）

`ws/sample2preset` 五笔以 `--no-ff` 合进 main（merge commit `9f1d3ad`），从 main
全量重建 `C:/osb`，三个目标 `exit=0`，四件套验收 4/4 全过（`controls=852
engineParams=874`、预设往返 22/22、构建洁净、控制口就绪）。

装机落点与校验：

| 落点 | md5 |
|---|---|
| `.../Common/VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3` | `6d0ddbe1084d` |
| `D:/errasynth/ErraSynth.vst3` | `6d0ddbe1084d`（同源，一致） |
| `D:/errasynth/ErraSynth.dll` | `406a99589425` |
| `D:/errasynth/ErraSynth.exe` | `9c2f230f7f48` |

`INSTALLED.json` 现在记 `line: main @ 9f1d3ad, took_over_from: ws/fx-ui`。接管是
安全的：`main..ws/fx-ui` 独有 0 笔，fx-ui 装的 `8f019d4` 本身就在 main 的祖先链
上，所以新装的是它的超集，没有丢掉任何东西。

旧文件除脚本自己的 archive（`D:/errasynth-archive/installed-backups/20261022-010856`，
6 个文件）外，另在 `D:/errasynth` 留了 `.bak-0108` 三份加公共 VST3 一份。

`factory_modules` 从 4 涨到 7 —— 不是异常：`faust/out` 现在有 7 个模块
（module-api 那三笔带来的），装机按目录实际数量拷。

---

# S5：学 Synplant 2 —— 从"一次切表"到"可迭代生长"

这一节回答一个问题：**为什么我们的 MATCH 感觉"对应关系不对"，而 Synplant 2
那种做法值得抄什么。** 结论先写在这里：Genopatch 的核心不是遗传算法，是
**基因空间被人为设计过**，加上**目标是一段定长定音高的片段**，加上**渲染确定**。
我们三条都还没有。

## 一、它到底在做什么

Genopatch 的操作序列（官网说明 + 三家实测一致，MusicTech / MusicRadar / CDM）：

1. 丢一段采样进去，**框出最多 2 秒**当目标；
2. 点 start，画面上长出**四条枝**，每条枝一路往外生节点（circle）；
3. **一个节点 = 一组完整参数**，越晚长出来的节点越接近目标；
4. 全程**实时**、本机跑、不联网，CPU 吃满；
5. 点任一节点 → 装成 patch；把喜欢的枝 **replant** 成新种子，继续往外长。

| 概念 | 是什么 | 规模 |
|---|---|---|
| DNA | 一组"基因"。**是合成器参数，但重新设计并缩放过** | **48 个**（评测实测口径） |
| 枝 | 从种子出发的**一条方向射线**，离中心越远改动越大 | 4 条 |
| 节点 | 射线上的一点 = 一个完整 patch | 每条枝若干 |
| 适应度 | 与 2 秒目标的相似度 | 机器隐式打分，人挑枝 |

Magnus Lidström 在 CDM 访谈里的原话，DNA 是"the set of parameters from which the
branches semi-randomly morph"，基因"are basically synth parameters, but they are
**designed and scaled to sound good with random changes**"。

**这句话是整件事的核心，不是遗传算法。** 在一个 852 控制、随机改必炸的引擎上跑
GA，得到的只会是噪声里挑运气。

## 二、能搬的四条，搬不动的两条

**能搬：**

1. **把 852 个控制压成 ~20 个基因。** 48 是他们压完的结果，已经比同代合成器少
   一个数量级——他们的卖点恰恰是"参数少到可以无脑探索"。
2. **基因必须缩放到"随机改也不难听"的区间。** `filter_1_cutoff` 是 8..136 的
   **MIDI 音高**（`midiNoteToFrequency(60)=261.6 Hz`），不是 0..1；均匀采样必须
   在对数/感知刻度上做。同理 `env_*` 是 0..2.378 秒、`env_*_power` 是 −20..20。
3. **枝 = 方向，节点 = 标量倍数。** 一条枝只探索一个方向，所以"往外拖 → 声音单调
   演化"是可学的。这是**交互模式**，不是算法——Synplant 的 UI 之所以能"长"，是
   因为每条枝被约束成一维。
4. **目标是一段 2 秒的定音高片段**，不是整首歌、也不是一个静态频谱。

**搬不动：**

1. 它的 48 基因 → 声音的映射是 15 年手工调出来的（"designed and scaled"），我们
   拿不到。所以 21 个基因要**自己选、自己定刻度**——这正是"先了解合成器再合成"
   的落点。
2. 它的引擎**默认确定**。我们不是。见第六节。

**反过来还有一条收获**：Synplant 手册自己承认，往上/下弹键盘时"音色追踪不一定
守得住"，建议用户去调 key-tracking 类参数；MusicTech 评测也点名这是它的短板。

⇒ **"对应关系不对"不是我们特有的 bug，是"一段素材 → 一个可弹 patch"这类做法的
结构性短板。** 它的解法不是把采样硬套到全键盘，而是把 **keytrack 做成一个基因，
让搜索去拟合它**。

## 三、落到 ErraSynth：21 个基因

我们比 Synplant 少一件事要做：**表是我们自己从素材切的**，所以基因不用负责频谱
内容，只负责"这段声音怎么演化"。搜索维度因此掉了一大截。

`osc_1_wave_frame` 是**帧号 0..256**（不是 0..1），`frame_spread` 是 ±128。
BUILD 之后 `wave_frame=0` 且**没有任何调制** ⇒ 257 帧的表只播了第 0 帧。

| # | 基因 | 控制 | 区间 | 刻度 |
|---|---|---|---|---|
| g01 | 起帧 | `osc_1_wave_frame` | 0..256 | 线性 |
| g02 | 帧行程 | `env_2` → `osc_1_wave_frame` 的调制深度 | −256..256 | 线性 |
| g03 | 帧时程 | `env_2_attack` + `env_2_decay` | 0.005..4 s | **对数** |
| g04 | 帧曲线 | `env_2_attack_power` / `decay_power` | −20..20 | 线性，0 居中 |
| g05 | 谱变形量 | `osc_1_spectral_morph_amount` | 0..1 | 线性 |
| g06 | 失真量 | `osc_1_distortion_amount` | 0..1 | 线性 |
| g07 | 失真式 | `osc_1_distortion_type` | 0..12（13 档，离散） | 枚举 |
| g08 | unison 数 | `osc_1_unison_voices` | 1..8（离散） | 枚举 |
| g09 | 失谐 | `osc_1_unison_detune` | 0..10 | 线性 |
| g10 | 展宽 | `osc_1_stereo_spread` | 0..1 | 线性 |
| g11 | 谱 unison | `osc_1_spectral_unison` | 0..1 | 线性 |
| g12 | 细调 | `osc_1_tune` | −1..1 半音 | 线性（纠 f0 误差） |
| g13 | attack | `env_1_attack` | 0..2.378 | **对数** |
| g14 | decay | `env_1_decay` | 0..2.378 | **对数** |
| g15 | sustain | `env_1_sustain` | 0..1 | 线性 |
| g16 | release | `env_1_release` | 0..2.378 | **对数** |
| g17 | 包络曲线 | `env_1_{attack,decay,release}_power` | −20..20 | 线性 |
| g18 | 截止 | `filter_1_cutoff` | 8..136 | **MIDI 音高，线性于音高** |
| g19 | Q | `filter_1_resonance` | 0..1 | 线性 |
| g20 | 键跟 | `filter_1_keytrack` | −1..1 | 线性 |
| g21 | 力度 | `velocity_track` | −1..1 | 线性 |

**为什么 g02/g03/g04 用包络而不是 LFO**：素材的演化是**一次性**的（拨弦从亮到暗），
LFO 是**周期**的。用 LFO 扫帧 = 声音会周期性来回，永远不像一个音。LFO 只在
"素材本身有周期性起伏"时才用——那属于另一个基因。

**离散基因先不参与搜索**：`osc_1_spectral_morph_type`（12 档）、`filter_*_type`
这类先钉死，等连续基因收敛了再逐个试。

## 四、目标特征：2 秒 × 32 带 × 逐帧

```
源：    取最多 2.0 s（与 Genopatch 同长约数）
STFT：  2048 窗 / hop 512  →  约 172 帧
带：    40 Hz .. 16 kHz，32 个对数带，取 dB
归一：  每帧减去该帧的均值  ⇒  只看"形状"，不看响度
包络：  另存一条 dB RMS 包络（同样减均值）
加权：  频谱 1.0，包络 0.5，前 3 帧权重 0.3（起振段是噪声主导的）
距离：  D = 加权 L1 逐帧平均 + 0.5 × 包络 L1
```

**每帧去均值是关键。** 不去均值的话，搜索会把"整体加 6 dB"当成改善，而那是混音
推子的事，不是音色的事。

## 五、生长算法：四枝 × 五节点

一轮（`match action=grow`）：

| 阶段 | 做什么 | 渲染次数 |
|---|---|---|
| 0 播种 | 种子 = 当前补丁（BUILD 的结果） | 1 |
| 1 撒种 | 以种子为中心、σ=各基因量程 30% 随机取 16 点 | 16 |
| 2 抽枝 | 取最好的 4 个当枝头。每条枝**固定一个随机方向**，沿它按 15% / 30% / 50% / 75% / 100% 生 5 个节点；枝头换成该枝最好的节点（允许回拖） | 20 |
| 3 复壮 | 对 top-5 里方差最大的 6 个基因做坐标下降，步长 50% → 25% | ~24 |
| 合计 | | **~61 次渲染** |

按单次渲染约 0.6 s 算，一轮约 40 秒——Genopatch 是几分钟，量级一致。

**人只在枝上做选择**：点一个节点 = 装载；"再长" = 把它 replant 成新种子。
这就是 Synplant 那个 loop，也是"反复迭代"该有的形状。

## 六、前置：一次渲染必须等于一个声音

现在的实测（同一补丁、同一音符 note 45，连渲 6 次）：

| 指标 | 数字 |
|---|---|
| 六次渲染的 RMS 散布 | **14 dB**（−23.7 ～ −41.3 dBFS） |
| 单次渲染内部电平起伏 | **20–30 dB**（先掉再回） |
| 细谱峰 | 110.00 / 109.56 / 110.44 Hz 三峰 |

**单谐波表也照样起伏**（其余谐波 −98 dB）⇒ 不是素材、不是表、不是 BUILD。
已排除：unison 全部参数、`polyphony=1`、滤波器/效果器全关、内部音序器、
`random_phase`、`frame_spread`(=0)、`spectral_unison`、attack、`osc_1_level`。
`mod_list()` 只有一条（我自己接的），`modulation_*_amount` 全 0，`sample_on=0`。

这是 S5 的硬前提：**14 dB 的渲染噪声下，61 次渲染的搜索学到的是运气，不是音色。**
1 dB 的真实改善在 14 dB 噪声里不可见 ⇒ 生长会收敛到"哪次碰巧响"。

## 七、分阶段

| 阶段 | 交付 | 判据 |
|---|---|---|
| **P0** | 让一次渲染 = 一个声音 | 同补丁同音符连渲 3 次，md5 相同或 RMS 差 < 0.1 dB |
| P1 | `match` 命令支持 `genes` 读写（21 个数一条 JSON），帧扫描用 `mod_connect` 建 | 写入后读回一致；`mod_list()` 出现 `env_2 → osc_1_wave_frame` |
| P2 | `match action=feature` 返回 2 s × 32 带的目标/渲染特征 | 与离线 `analyze.py` 对拍 < 0.5 dB |
| P3 | `match action=grow` 跑一轮，返回枝与节点 | 节点间距离随代数单调不增（同一枝内） |
| P4 | MATCH 页把枝画出来，点节点装载 | 手动验收 |

P0 没完成之前，P1–P3 都能写，但写出来的数字不可信。

## 八、和现有 S3 的关系

S3 现在是"BUILD 完 → 用 8 带差和质心判像不像"。8 带对**总能量归一化**（是占比
dB，不是绝对电平），所以 `rmsDb` 掉 5 dB 但它几乎不动——这是它作为"音色指标"的优点，
也是它分辨率不足的原因：8 个带分不出"第 2 谐波差 4 dB"。

S5 把 8 带换成 32 带 × 172 帧，不是推翻 S3，是给 S3 换一支更细的尺。

## 九、旁证：生成式音频那边能借什么

问的是 Vextra Diffusion 和 ElevenLabs。先把它们是什么说准，因为它们**都不是
"新模型"，也没有解我们这个问题**——但各有一两件零件值得拆。

### 它们是什么

| | 实际是什么 | 底子 |
|---|---|---|
| **Vextra Diffusion** | `diontimmer/sample-diffusion-gui` 的 GUI 工具包，不是模型。卖的是**操作**：模型合并、批量变体、局部重绘、本地微调、模型裁剪、扩展 API | Harmonai `sample-generator` + `sudosilico/sample-diffusion`（Dance Diffusion / stable-audio-tools 那一支） |
| **ElevenLabs** | TTS / 音乐 / 音效的产品层。Music v2（2026-05，文档里已到 v2.5）三件事：**分段作曲 + 局部重绘**、曲中换风格、把非音乐音效嵌进曲子 | 自家模型，`compositionPlan.create({prompt, musicLengthMs})` → 再渲染，**两段式** |

### 借三件

| # | 来源 | 借什么 | 落到哪里 |
|---|---|---|---|
| 1 | 两边都有 | **局部重绘 / 掩码损失**：只让搜索解释"没锁定的那段时间" | 172 帧里把 attack 段锁住，只拟合 body/tail；反过来也能锁 tail 只修 attack |
| 2 | ElevenLabs | **先出计划再渲染**（compositionPlan → render） | 用 LLM 读 `sample info` 的读数，先写一份**基因草案**当种子，而不是纯随机撒种 |
| 3 | ElevenLabs | **快 / 慢两档模型**（Flash 75 ms vs v3 表达力） | 搜索用 0.5 s / 16 带粗评，只有入围者跑 2 s / 32 带精评 —— 直接砍掉第六节那 61 次渲染的预算 |

再借一条弱一点的：**用预训练音频嵌入当距离**（diffusion 那一支的 VAE / CLAP 隐空间）。
它比手工 32 带更接近"人耳觉得像不像"。但它对**合成器特有的缺陷**（混叠、缺泛音、
帧切换的接缝）几乎是瞎的——嵌入是在真实录音上训的，没见过的伪影它不敏感。所以
只能当**次要项加权**，不能当主判据。

### 不借的两件

**一、diffusion 不解反问题。** 它生成"一段合理的声音"，不解"这台合成器该设哪 21 个
数"。要一步出参数，只能训一个逆模型（学界叫 sound matching / synthesizer parameter
estimation），那需要 **(参数, 音频) 成对数据**——而现在同一个参数渲两次差 14 dB，
**数据集在源头就是脏的**。

公允地说一句：**学习对噪声的耐受度确实比搜索高**。网络拟合的是条件期望，零均值噪声
会被平均掉；搜索是拿两个单样本互比，噪声全额进入决策。所以"训逆模型"不是完全被
P0 堵死的路。但它是几万次渲染 + 一晚起步的工程，而且**验证它准不准，仍然要求渲染
可重复**。顺序还是 P0 在前。

**二、它的"音频参考"不是风格迁移。** ElevenLabs 自己写明：audio reference 只引导
音色 / 编曲 / 制作风格，不做混音、不转流派，而且"要求与参考差得越远，结果越不稳"。

**这正是我们撞上的那堵墙**：素材不在"这台合成器能表达的范围内"时，怎么拟合都不像。
他们的处理方式是**降低承诺**（把"复刻"降级成"引导"），不是硬凑。这条值得抄进
产品话术——MATCH 的分支判定里 `L1 WEAK` 和 `L0 SAMPLER` 就是同一件事，只是我们
目前没把它讲成"这是特性"。

### 一条旁支，别混进来

如果目标是**造测试素材**（异音、Rub & Buzz、粉噪、老化前后的对照），而不是反向拟合
参数，那 Vextra 这一支是能直接用的——归到 MOSS-SoundEffect 那条线，跟 MATCH 不是
同一个问题。混在一起会让两边都做不快。
