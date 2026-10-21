# 采样 → 预设

`MATCH` 页那条线。这份文档记两件事：每一步做了什么、凭什么认为它对了；
以及 **ErraSynth 对 `D:/vital` 的偏离**——那个目录不是 git 仓库，改动只存在于
文件系统上，重新解压一份 vital 就会丢，所以偏离必须记在这里。

## 现状

| 步 | 内容 | 状态 |
|---|---|---|
| S1 | 分析器与 `sample` 命令：f0 / periodicity / 逐帧周期 / 描述符 | **已落地** |
| S2 | MATCH 页接上读数 | 未开始 |
| S3 | BUILD 切表 + BANDS 双轨对比 | 未开始 |
| S4 | SAVE 成预设、L0 采样器兜底、回归 | 未开始 |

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
