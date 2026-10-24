# MATCH 预设对齐 —— 交接书

> 给接手这个任务的会话/人的单一入口。读完这份就能干活，不需要翻对话记录。
> 上一轮的工作日志在 `docs/SYNTHEON_ALIGNMENT.md`（审计）与
> `docs/PRESET_ALIGNMENT_PLAN.md`（执行方案），本文是它们的**结论态**。

---

## 0. 一句话

**`.vital` 文件层已经对齐到底了**（float32 数值地板 + 频谱相关 1.00000 + 电平差 0.01 dB）。
剩下的问题只有一个：44.1 kHz 输入我们自己的重采样核会污染结果。

> **2026-10-24 补（`b8711af`）**：对齐这件事没变，但页面已经不再只跑对齐口径。
> 实测发现「2 秒素材」在这条链上会被系统性判死（同一波形 2/3/4 s 的 sustain
> 0.00041 / 0.00047 / 0.50857），而 `_ws/scratch/src` 全部素材恰好都是 2.000 s。
> 现在有两条口径：`raw`（= 对齐上游，本文件 §1 的判据全按它）和**产品口径**
> （三个 opt-in 修复，见 §2.4）。两条门互不重叠，都不许拿对方的数字下结论。

---

## 1. 目标与判据

目标不是"听起来像"，是**产出与原生 Syntheon 相同的 `.vital`**。
声音差异归引擎，不归预设 —— 这是产品决策，已定。

原生 Syntheon（`syntheon==0.1.0`）的全部工作量就是：**读 `init.vital`，改 7 处，写盘**。
网络只出 ADSR（三个 GRU 头），波表也是**切一个周期**，不是生成的。

### 判据分三层，不许混用

| 层 | 判据 | 门槛 | 谁算 |
|---|---|---|---|
| L1 结构 | settings 键集合 + 值 | 776 键，只有 4 个键值可不同 | `check_alignment.py` 判据 2 |
| L2 数值 | 波表 `max|d|` | **≤ 1e-6**（float32 地板 2.384e-07） | `check_alignment.py` 判据 3 |
| L3 声音 | 谱相关 + 电平 | **≥ 噪声地板**（同文件两次渲染自比） | `render_compare.py` |

### ★ 波形相关永远不是判据

实测过三次，同一个文件用同一个引擎渲染两次：

```
−0.3929   （2026-10-23，逐字节副本 vs 自己）
+0.9088   （2026-10-24，逐字节副本 vs 自己）
+0.7702 / −0.2534 / +0.4624   （2026-10-24，三组不同素材）
```

振荡器起相位随机，**噪声地板是负的**。任何用波形相关打分的脚本都会得出
"连基准都跑不通"的假结论。`render_compare.py` 会打印它，但只作参考，不参与判定。

---

## 2. 现在的状态（2026-10-24 10:29 装机，全部实测）

### 2.1 文件层

```
=== pluck16 : PASS ===            === abstract_comb : PASS ===     === abstract_spark : PASS ===
1 provenance PASS                 1 provenance PASS                 1 provenance PASS
2 structure PASS - 776 keys       2 structure PASS - 776 keys       2 structure PASS - 776 keys
3 table PASS - max|d| 2.384e-07   3 table PASS - max|d| 2.384e-07   3 table PASS - 2.384e-07
4 audibility PASS - 0 audible     4 audibility PASS - 0 audible     4 audibility PASS - 0 audible
```

776 个键里实际只有 **4 个**值不同：

- `env_1_attack` / `env_1_decay` / `env_1_sustain` —— 模型标量，差 1e-5 级
- `wavetables` —— 表本身，差 2.4e-07

`osc_1_level` = 1.0、`osc_2_on` = 0、`osc_3_on` = 0、三个表槽（1/8/1 帧，8192/65536/8192 字节）
全部逐项相同。

### 2.2 声音层（对齐后首次实测，2026-10-24 11:01）

同一个引擎（`D:\errasynth\ErraSynth.exe`）分别 import 两边预设，渲染 2 s / note 60 / vel 0.8：

```
noise floor (same file, two renders)    flat 0.99989   frame-mean 0.99999

pluck16           SAME   ref −34.30 dBFS  ours −34.31   Δ −0.01 dB   0.99999 / 1.00000
abstract_comb     SAME   ref −35.17 dBFS  ours −35.18   Δ −0.01 dB   0.99999 / 1.00000
abstract_spark    SAME   ref −32.55 dBFS  ours −32.54   Δ +0.01 dB   0.99999 / 1.00000
```

**三份全部落在噪声地板上。**

★ **地板本身会浮**：同一份文件同一天两次跑，flat 地板测到 0.99989 和 0.99997。
所以判定是「与本次跑出的地板比」，不是「与 0.99999 比」。
`frame-mean` 那一栏在一致时几乎总是饱和到 1.00000，没有分辨力；**有分辨力的是 flat**
（地板 0.9999，对齐后 0.99999）。两个一起看，判 SAME 用 mean ≥ floor − 0.001。

作为对照：对齐之前测的是 **0.98066 / −0.09 dB**（`SYNTHEON_ALIGNMENT.md` 4.5 节），
那时的差距来自 `decay_power −2.0` 和 `Audio File Source` 容器。但**那两个数字不能与上面
逐位比较** —— 4.5 用的是另一份实现，它的噪声地板是 0.99937，本脚本是 0.99989。
只能说方向：0.98 量级 → 落到地板。要严格对照就得用同一个脚本重跑旧形态，没必要。

### 2.3 ★ 这个测试能证明什么、不能证明什么

能证明：**两份预设在这个引擎里听起来是同一个东西**，预设层没有可听差异了。

不能证明：**ErraSynth 的引擎和 Vital 官方引擎一样**。同一份 `.vital` 在同一个引擎里
渲染两次当然一致；引擎本身的偏差在这里是共模的，测不出来。要测那一层，得拿
Vital 官方插件（或 Serum）交叉渲染 —— 目前手上没有，这是明确的能力边界，不要含糊过去。

### 2.4 产品口径（`b8711af`，与 §1 的判据不混用）

页面为一个真人打开三个修复，每个都对应一处实测为坏的上游行为。三个都由
`MatchOptions` 控制，**默认全关**（所以 `MatchOptions{}` 仍然是"对齐上游"），
页面 `setProductInputShaping(true)` 一起打开，控制口 `match ... raw=1` 一起关掉。

| 开关 | 修的是什么 | 实测 |
|---|---|---|
| `trimLeadingSilence` | 带前导静音的素材不该算坏素材 | 修前 `lead0960` / `lead1600` 直接报 `no pitch`，`trimmedSamples` 恒为 0 —— 这个修复从没上过产品路径 |
| `extendToWindowLength` | 2 秒音频不是 4 秒音频（尾部循环延展，5 ms 接缝淡化；不补零） | 同一 220 Hz 正弦 2/3/4 s：sustain 修前 0.00041/0.00047/0.50857，修后 0.50857/0.50858/0.50857。衰减 pluck 仍低（0.0079/0.0023），没被误变成 pad |
| `cutAtAbsoluteMinimum` | 上游切点用窗口相对下标当绝对下标；trim 一开，切点被拽回文件开头 | `lead0160` 表 rms 0.0000 → **0.5403**（素材自身一个周期 0.5446，差 0.8%）；三份 lead 修后结果完全相同 ⇒ 前导长度不再影响输出 |

另修一处**假成功**：切到静音的周期不再装 2048 个零并报 "built 1 cycle"，
而是明确失败（`MatchResult::tableSilent` + `describeFailure` 专门分支）。
旧行为在屏幕上说成功了，耳朵什么也听不到。

⚠ **不要用产品口径的数字去对 §1 的 L2/L3 判据。** 三个开关一开，波表必然平移
（实测 `max|d|` 0.072，那是切点相位不同，不是质量差）。判产品口径用
`tools/check_duration_invariance.py`（6/6 PASS），判对齐用 `check_alignment.py`
（3/3 PASS，`max|d|` 2.384e-07）。

---

## 3. 唯一没对齐的：D5 输入重采样

| 输入 | 波表 `max|d|` | attack 偏差 |
|---|---|---|
| **16 kHz 素材** | **2.384e-07** | 1e-6 级 |
| 44.1 kHz 素材 | 8.4e-4 / 1.4e-2 / 2.9e-2 | 最大 1.2e-4 s（0.61 %） |

根源：原生走 `librosa.load(sr=16000)`（soxr_hq），我们走 `Source/MatchInput.h`
自写的 193-tap 核（cutoff 0.48）。pitch 差千分之几 ⇒ `int(16000/pitch)`
差 1 个样本 ⇒ 整表错位。

**证据链**：同一份代码，只换输入文件的采样率，数字从 2.9e-2 掉到 2.4e-07 —— 差异
全在输入端，不在写出这一层。

两条路：
- (a) 判据按采样率分档（16k 用 1e-6，44.1k 用 1e-2）—— 便宜，但等于承认不齐
- (b) 换与 soxr_hq 同级的核，或直接嵌 soxr —— 能让 44.1k 也到 1e-6 量级

`check_alignment.py` 现在默认喂 `src/<case>_16k.wav`，`ERRA_ALIGN_44K=1` 跑原始文件。

---

## 4. 代码地图（改哪行、为什么）

| 位置 | 作用 |
|---|---|
| `Source/SynthMatch/PresetWriter.h:79` `writeMatchedVital()` | **核心**：读 `init.vital` → 覆盖 7 处 → 写盘 |
| `Source/SynthMatch/PresetWriter.h:174` `doc.dump(2)` | 9 KB 体积差来源（见 §6.8） |
| `Source/SynthMatch/WavetablePick.cpp:204` `const int start = relMin;` | 切点。**上游就是 relMin**（把窗口内下标当文件下标用，是它的 bug，复刻它才对齐） |
| `Source/SynthMatch/MatchEngine.h:92` `trimLeadingSilence = false` | 与切点互斥，见 §6.5 |
| `Source/ui/MatchPage.h` `writeBundle()` | `.vital` 分支走 `PresetWriter`；`.errasynth` / `.fxp` 仍走原序列化器 |
| `Source/SynthMatch/MatchEngine.cpp` | 主链路：CREPE 音高 → 稳定段 → 切表 → WTSv2 出 ADSR |
| `Source/ControlServer_Match.cpp` | CLI `match file= build= force= wait= save=<path>` |
| `resources/syntheon/init.vital`（252,889 B，md5 `07daa93e…`） | 模板，编进 BinaryData 符号 `init_vital` |
| `CMakeLists.txt` `ERRA_SYNTH_RESOURCES` | GLOB 已含 `resources/syntheon/*` |
| `tools/check_alignment.py` | 文件层验收（4 判据，见 §5） |
| `tools/render_compare.py` | 声音层验收（频谱相关 + 自带噪声地板） |
| `tools/preset_diff.py` | 单文件逐字段 + 可听性分类 |
| `tools/errasynth_client.py` | 控制口客户端，上面三个都用它 |

### 模板是什么

`init.vital` = Vital Audio 发行物里的空预设，776 个键。原生输出的全部差异就是
`env_1_attack/decay/sustain` + `osc_1_level`(0.3643→**1.0**) + `osc_2_on` + `osc_3_on` + `wavetables[0].groups`。
**其余 769 个键原样继承** —— 包括上游遗留的 `preset_name "test_power_2"`、
`synth_version "1.0.7"`、三个表槽名 `Litmus WT 1/2/3`。

已批准模板随包分发（2026-10-24），来源记在 `NOTICE.md`。

### ADSR 的编码

Vital 的调制图里包络控制插了一个 `Quart()`（x⁴），所以存进去必须是**四分之一次方**：

```cpp
settings["env_1_attack"] = pow(clamp(attackSec, 0, 2), 0.25);   // max_attack_secs = 2.0
```

这也是 provenance 判据的依据：`env_1_attack == pow(attackMs/1000, 0.25)`。

---

## 5. 四条验证命令（照抄即可）

四个脚本都在 `tools/`（**已入库**，用项目自己的 `tools/errasynth_client.py`，
不依赖任何个人目录）。需要一个带 `numpy` + `soundfile` 的解释器：

```bash
PY=/d/synth-eval/venv/Scripts/python.exe      # 或任何装好 numpy/soundfile 的 python
cd /d/errasynth-ws/sample2preset

# 1) 文件层：三素材、四判据、一条命令（约 50 s）—— 对齐口径（内部传 raw=1）
$PY tools/check_alignment.py                  # 只跑一个：check_alignment.py pluck16

# 2) 声音层：同一个引擎渲染两边预设，比频谱，自带噪声地板（约 10 s）
$PY tools/render_compare.py \
   D:/synth-eval/as-presets/syntheon_pluck16.vital \
   "$TEMP/erra-align/ours_pluck16.vital"

# 3) 单文件逐字段（可听性分类器）
$PY tools/preset_diff.py <ref.vital> <ours.vital> [--json report.json]

# 4) 产品口径：时长无关 + 前导静音不再致命（约 90 s，9 个 case）
$PY tools/check_duration_invariance.py
```

**1 和 4 不能互相替代。** 1 问「引擎是否等于上游」，4 问「人拿 2 秒素材能不能出预设」；
4 的数字因为三个修复必然与真值不同（波表平移 0.072），拿它去比 §1 的 L2 会得出错误结论。

环境变量可覆盖默认路径：`ERRA_ALIGN_EXE`（默认 `D:\errasynth\ErraSynth.exe`）、
`ERRA_ALIGN_REF`（真值目录）、`ERRA_ALIGN_OUT`、`ERRA_RENDER_EXE` 等。

真值在 `D:/synth-eval/as-presets/syntheon_{pluck16,abstract_comb,abstract_spark}.vital`。
素材在 `_ws/scratch/src/`（**注意 `_16k` 后缀**，见 §6.7）—— 那目录是 gitignored，
换机器要重新准备。

---

## 6. 坑（每条都付过代价）

**6.1 波形相关不是判据。** 见 §1。噪声地板可以是负的。

**6.2 CLI `match` 不带 `save=` 时不写文件，比的是上一次留下的文件。**
`applyEnvelope()` 只在 UI 的 BUILD 里跑。所以任何"跑 match 再比文件"的自动验收，
第一步必须验 provenance（`env_1_attack == pow(attackMs/1000, .25)`），否则后面的数字全是假的。
`probe_out/*.vital`（10-23 那批）就是这种产物，不能代表引擎。

**6.3 不要用 `processor.savePreset()` 写 `.vital`。** 它输出 856 键 / `synth_version 99999.9.9` /
`Audio File Source` / int16×51721 / `decay_power −2.0`，每一样都在偏离模板，补不完。
`.vital` 走 `PresetWriter`，`.errasynth`/`.fxp` 才走它。

**6.4 vitals vendored 的 nlohmann 早于 3.6，没有 `.contains()`**（编译报 C2039）。
用 `count()`。

**6.5 `trimLeadingSilence` 与切点对齐互斥。** trim 平移整个坐标系（pitch 网格、响度帧、
切点都从 trim 后的起点算），开了 trim 就算改了切点也测不出对齐。
默认必须是 `false`。~~抗前导静音要在**引擎之前**（音频 buffer 上）做。~~
**后半句 2026-10-24 被实测推翻，见 6.11。**

**6.6 `resources/` 是 `file(GLOB)` 且没有 `CONFIGURE_DEPENDS`。** 往里加文件必须 reconfigure
一次，否则 `init_vital` 符号根本不生成，运行时静默退回"模板没编进来"。

**6.7 44.1k 素材会把自己重采样核的误差算进波表。** 手试时选 `src/*_16k.wav`，
否则看到 1e-2 级差异会以为是写出层坏了。

**6.8 我们的产物比原生大 9,182 字节 —— 只是缩进。** 原生紧凑单行（0 换行，252,908 B；
`init.vital` 是 252,889 B），我们 `dump(2)`（1296 换行，262,090 B）。语义零差别。
改成紧凑后两份文件除那 4 个键外可**逐字节相同**，回归能直接 `diff`。

**6.9 装机 12 个落点，VST3 有两个位置。** 共享的才是正式落点
（`%LOCALAPPDATA%\Programs\Common\VST3\ErraSynth.vst3\Contents\x86_64-win\ErraSynth.vst3`）；
`D:\errasynth\ErraSynth.vst3` 是旧装法的单体文件。模型与 `onnxruntime.dll` 必须随每个模块走。
装机前确认 DAW（`FL64`）没锁 DLL；抓图/验收前先读 `D:\errasynth\INSTALLED.json` 的
`build_tree` 字段 —— 用错构建树会得出互相矛盾的结论。

**6.10 `git commit -m` 里的反引号会被 shell 执行。** 用 `git commit -F -` + 引号化 heredoc。

**6.11 ★ 「2 秒素材」在这条链上会被系统性判死，而且 trim 之后切点必落静音。**
两个坑叠在一起，都不在上一版文档里，是 2026-10-24 用控制口 `match` 跑真实引擎测出来的
（探针：`_ws/scratch/probe_coupling.py`）。

1. ADSR 头吃的是**固定 4 秒**的 A 加权响度曲线，短素材后半段补零 → 响度必然衰减到 0 →
   模型判"打击型无延音"。同一 220 Hz 稳态正弦，只改长度：2 s 0.00041 / 3 s 0.00047 /
   4 s 0.50857。`_ws/scratch/src` **全部 23 个素材都是 2.000 s**，所以整个 golden 集
   都坐在曲线的坏区里 —— 看到 sustain≈0.0004 不要以为模型坏了，先看素材时长。
2. 切点用 `relMin`（窗口相对下标）当绝对下标（就是 W1 复刻的那个 bug）。offset≠0 时切点
   被拽回 window 开头。三参考素材 offset 小、开头就是音符，所以无害；**trim 一开，
   开头就是静音，切出来的 72 个样本全是 0**，而旧代码照样报 "built 1 cycle"。
   这就是 6.5 那句"要在引擎之前做"为什么不成立：切点会跟着新开头走。
   ⇒ 产品路径必须配 `cutAtAbsoluteMinimum`，只在 buffer 层切音频没用。

**6.12 `match` 命令的 `raw` 参数是两条口径的分界线。** 不传 = 产品口径（trim + 延展 +
绝对切点），传 `raw=1` = 对齐口径。写任何新探针之前先想清楚自己在验哪条，
两条的数字不能混着比。`describe()` 里 `inputShaping` / `extendedSamples` /
`trimmedSamples` 三个字段直接用来看当前是哪条。

---

## 7. 文档索引

| 文档 | 内容 |
|---|---|
| `docs/SYNTHEON_ALIGNMENT.md` | 原生引擎逐行分析、五处偏差 D1–D5、渲染归因（其中 4.5 的数字已被本文 §2.2 取代） |
| `docs/PRESET_ALIGNMENT_PLAN.md` | W1–W3 执行方案、判据规格、风险 |
| `docs/SAMPLE2PRESET.md` | 整条采样→预设链路（4001 行），第 19 章是 MATCH 页 |
| `docs/UI_GAP_BACKLOG.md` | UI 遗留缺陷（含全编辑器 DPI 裁切，既有缺陷非回归） |
| `NOTICE.md` | syntheon / CREPE / onnxruntime / `init.vital` 许可 |

---

## 8. 下一步（按优先级）

| P | 任务 | 判据 |
|---|---|---|
| P0 | `PresetWriter.h:174` `dump(2)` → 紧凑 | 产物 252,90x 字节级；`diff` 只剩那 4 个键 |
| P1 | **D5**：换重采样核（或嵌 soxr） | 44.1k 素材 `max|d|` ≤ 1e-6，不再需要 `_16k` |
| P2 | 扩 golden 集 | 长音 / 强颤音 / 复音 / <100 ms / 极低音各 1 个，全部 PASS |
| P3 | 引擎层交叉验证 | 同一 `.vital` 在 Vital 官方插件渲染，与 ErraSynth 比谱相关（**需要外部资源**） |

### 已拍板并落地（2026-10-24）

- **抗前导静音。** 原记录是"先不用管，要做必须在 `MatchInput` / buffer 层，不能在引擎内"。
  **后半句被实测推翻了**：切点用的是窗口相对下标（见 §2.4 第三条），window 起点一移，
  `relMin` 就把切点拽回新 window 的开头 —— 在 buffer 层切音频救不了，切点会跟着新开头走。
  现在的做法是引擎内多一个 opt-in 分支（`cutAtAbsoluteMinimum`），**不改默认**，
  所以 W1 的 3/3 PASS 不受影响。详见 `PRESET_ALIGNMENT_PLAN.md` W1 落地记录。

### 仍需拍板

- **`C:\osb` 当前编译不过**，与 MATCH 无关：main 工作区那处未提交的 `SamplePreview` 工作
  调用了 `osui::moddrag::{traceEnabled,trace}`，而 `HEAD` 版 `PluginProcessor.cpp` 一处都没有
  （`?? Source/SamplePreview.h` 还没被任何文件 include）。要继续还是回退，需要人定。
  在那之前，`D:\osb-ws_sample2preset` 的产物与 main 已提交内容等价（fast-forward，无差异），
  验收可以照常跑。

---

## 9. 构建与装机（沿用既有流程）

```powershell
# 从 main 全量重建三目标
powershell -File _ws\_build3.ps1 -BuildTree C:\osb
# 12 个落点（含 4 个模型/依赖 + 三处二进制）
python _ws\_install_main.py
```

注意：`C:\osb` = main 的构建树；开发 worktree 的构建树是 `D:\osb-ws_sample2preset`，**两者不可混用**。
改了 `/d/vital` 的 `.h` 之后，`C:\osb` 的增量构建可能根本不重编（斜杠不一致导致依赖失效），
需要 `touch` 全部源文件强推 —— 判据不能只看构建戳，要看行为探针。
