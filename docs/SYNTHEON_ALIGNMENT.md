# Syntheon 原生引擎 vs 我们的实现：对齐审计与返工指导

> 写于 2026-10-24。**这份文档替代之前所有关于「Syntheon 链路已验收」的说法** ——
> ADSR 确实对齐了，但**预设整体没有对齐**。这份文档给出原生引擎的事实、我们四处偏差的
> 实测证据、以及返工的可执行清单。新任务按第 7 节做，判据按第 6 节。

---

## 1. 一句话结论

**原生引擎的波表不是网络预测出来的，也是「切一个周期」；网络只出 ADSR。**
我们把这条链路移植对了 —— 除了一处：我们**改掉了上游的 P0 那一行**，而这一行决定了
切到录音的哪一段。于是同一素材，原生切在第 12 个样本，我们切在第 1452 个，两张表
相关性 **0.07**（`abstract_comb` 是 **−0.44**，二次谐波差 **14 dB**）。此外预设骨架
还有三处偏差（模板、波表容器、`decay_power`），其中 `decay_power` 对电平的影响
比波表还大（−2 dB）。

---

## 2. 原生引擎到底是什么

| 项 | 值 |
|---|---|
| 包 | `syntheon 0.1.0`（PyPI wheel，10.9 MB） |
| 本地副本 | `D:\synth-eval\wheels\syntheon-0.1.0-py3-none-any.whl`，已解包到 `D:\synth-eval\pkg_wheel\` |
| 上游仓库 | `gudgud96/syntheon`（`fetch_repo.py` 走 api.github.com 拉的，github.com 直连被墙） |
| 权重 | `syntheon/inferencer/vital/checkpoints/model.pt`，**11,665,013 字节** |
| 预设模板 | `syntheon/inferencer/vital/init.vital`，**252,889 字节**（Vital 1.0.7 完整 patch） |
| 配置 | `inferencer/vital/config.yaml`：sr 16000 / block 160 / duration 4 s / hidden 256 / n_harmonic 100 / n_bands 65 / **n_wavetables 10（训练）** |
| 实际导出 | `converter/vital/vital_constants.py`：**`N_WAVETABLES = 1`** |
| 入口 | `syntheon/main.py:16` `infer_params(audio, "vital")` → `inferencer.convert()` → `converter.parseToPluginFile()` |

### 2.1 原生链路，逐行

```
librosa.load(sr=16000)                          preprocessor.py:127
  ├─ 截断/补零到 4 s（64000）                    preprocessor.py:131-138
  ├─ onset_detect + sanitize_onsets（>50 ms）    preprocessor.py:143-148
  ├─ ONNXTorchCrepe（viterbi, center, step 10 ms）→ 400 帧 f0   utils/pitch_extractor.py:22-33
  ├─ extract_loudness（DDSP 口径，A 加权）        models/core.py:106
  ├─ monotonize_pitch（每段取 10 Hz 桶众数）      preprocessor.py:76-123
  └─ nnAudio MFCC 30                             preprocessor.py:172
WTSv2.forward                                   models/model.py:210
  ├─ MFCC → GRU → 16 维；pitch/loudness → MLP → GRU    model.py:213-228
  ├─ **preload_wt=True ⇒ 调 infer_wavetables() 切一个周期**  model.py:239-247
  │     period = 1/pitch*16000；连读 >10 帧的稳定段；窗口 1600 求 argmin
  │     wavelet = y[min_idx : min_idx+period]   ← **注意：min_idx 是窗口内下标**
  │     upsample 到 512 → min-max 归一到 [-1,1]  model.py:57-118
  ├─ 可微波表合成器 WavetableSynthV2（训练用）   model.py:264
  ├─ 噪声层（65 带包络 → 滤波噪声，训练用）      model.py:266-279
  └─ ADSR 三个 GRU 头（loudness 输入）→ attack/decay/sustain   model.py:282-302
VitalInferencer.inference                       vital_inferencer.py:106-137
  └─ 512 → 2048（np.interp, endpoint=False）    vital_inferencer.py:118-129
VitalConverter.parseToPluginFile                vital_converter.py:66-112
  ├─ wave_data = base64(float32 × 2048)，type="Wave Source"   :78-81
  ├─ env_1_attack = attack^0.25（kQuartic）      :93
  ├─ env_1_attack_power = 0                      :95  ← 显式写 0
  ├─ env_1_decay  = decay^0.25                   :97
  ├─ env_1_decay_power  = **0**                  :99  ← 显式写 0
  ├─ env_1_sustain = sustain（kLinear）          :101
  └─ osc_2_on = osc_3_on = 0；其余全部来自 init.vital  :84-88
```

**两个必须记住的事实**：

1. **波表是切的，不是算的。** `preload_wt=True` 时网络根本没参与波表生成，只是把
   切出来的这一段喂给可微合成器去算 loss。`infer_wavetables()` 自己的注释就写着
   `TODO: VERY BUGGY CODE`。
2. **预设 = init.vital + 4 个字段**。除了 `wave_data`、`env_1_attack/decay/sustain`、
   `osc_1_level`，其余 700 多个参数原封不动来自模板。**模板本身就是音色的一半。**

---

## 3. 我们的实现，对应到哪一行

| 原生 | 我们 | 状态 |
|---|---|---|
| `librosa.load(sr=16000)` | `Source/MatchInput.h` 自写重采样（193 taps / cutoff 0.48） | 等价（44.1k 路径 attack 差 +0.6%） |
| CREPE ONNX | `PitchTrack.cpp`（同一张 `crepe_model.onnx`） | **逐位一致** |
| onset + monotonize | `OnsetTrack.cpp` | **逐位一致**（onsets 0,3,64 相同） |
| loudness | `Loudness.cpp` | 一致 |
| `infer_wavetables()` | `WavetablePick.cpp` | **偏差 D1** |
| ADSR 三个 GRU 头 | `wtsv2_tail.onnx` + `OrtSession.cpp` | 一致（Δ≤6e-6） |
| 512→2048 + 归一 | `WavetablePick.cpp:206-230`（`torchLinear`） | 一致 |
| 写 `.vital` | `MatchTable.h` + 引擎的 preset 序列化 | **偏差 D2/D3/D4** |
| init.vital 模板 | 用我们 fork 自己的默认 patch | **偏差 D2** |

---

## 4. 对齐实测（三个参考素材，两边同一输入）

### 4.1 ADSR：已对齐

| 字段 | 原生 | 我们 | Δ |
|---|---|---|---|
| `env_1_attack` | 0.3375045547 | 0.3375107646 | 6.2e-06 |
| `env_1_decay` | 0.4525537152 | 0.4525510073 | 2.7e-06 |
| `env_1_sustain` | 0.0003599152 | 0.0003598928 | 2.2e-08 |

换算成秒：attack 0.0129753 vs 0.0129764（Δ 1.1e-6 s）。**这一块不用再动。**

### 4.2 波表：没有对齐（三个素材都一样）

用原生 Python 引擎跑一遍 `preprocess` + `infer_wavetables`，把切法拆成两种，
分别与原生写出的 `.vital` 比：

| 切法 | 与原生 `.vital` 相关 | max\|d\| | rms |
|---|---|---|---|
| 上游原样 `y[min_idx]` | **1.00000** | 3.0e-08 | 0.5157 |
| 我们 P0「修正」`y[offset+min_idx]` | **0.07239** | 1.65 | 0.5446 |

而我们 `.vital` 里那张表与「P0 修正」**完全一致**（corr 1.00000，max|d| 3.1e-05 = int16 量化）。
**⇒ 波表偏差 100% 来自 D1，没有第二个原因。**

三个参考素材的预设文件直接对比（`_ws/scratch/preset_diff.py`）：

| 素材 | 波表相关 | max\|d\| | 最差谐波（1–12） | 第 8 次 |
|---|---|---|---|---|
| pluck16 | 0.072 | 1.654 | −2.10 dB @ h12 | −1.03 dB |
| abstract_comb | **−0.444** | 1.392 | **−13.99 dB @ h2** | −7.40 dB |
| abstract_spark | −0.301 | 1.998 | −13.20 dB @ h11 | −3.57 dB |

`abstract_comb` 的二次谐波差 **14 dB** —— 已经不是「闷一点」，是**换了个音色**。切点不同
意味着取到的是完全不同的波形段落，而 comb 的波形在 4 秒里一直在变。

谐波层面的后果（相位无关，指数 1–24 次）：

| 谐波 | 原生 | 我们 | 差 |
|---|---|---|---|
| 1 | 0.00 | 0.00 | 0 |
| 4 | −12.05 | −12.67 | −0.62 dB |
| 8 | −18.57 | −19.60 | **−1.03 dB** |
| 12 | −22.23 | −24.33 | **−2.10 dB** |

**我们的表更闷**：因为我们切在 90 ms 处，pluck 的高频那时已经衰掉一截；原生切在文件开头。

### 4.3 预设字段：三个素材都是同 10 处，其中 1 处真的能听到

用 `_ws/scratch/preset_diff.py <a.vital> <b.vital>` 直接比文件，三个素材的标量差异
**完全同构**（772 个共有数值字段里 10 个不同，另外 80 个键只在我们的文件里）：

| 字段 | 原生 | 我们 | 可听？ |
|---|---|---|---|
| **`env_1_decay_power`** | **0.0** | **−2.0** | **是**（见 4.5，−2 dB、频谱 0.9855） |
| `env_1_attack` / `env_1_decay` | — | — | 否（Δ≤1e-6 s，测量残差） |
| `mpe_enabled` | 0.0 | 1.0 | 否（只影响 MPE 输入） |
| `osc_2_level` / `osc_3_level` | 0.318 / 0.317 | 0.707 / 0.707 | 否（`osc_2_on=osc_3_on=0`） |
| `modulation_1_amount` / `_2_amount` | 0.753 / 0.843 | 0 / 0 | 否（`modulations` 64 条全空，无 source/target） |
| `mod_wheel` / `macro_control_2` | 0.0056 / 0.0042 | 0 | 否（控制器初值） |

> `preset_diff.py` 的可听/无影响分类是按「所属模块 `*_on` 是否为 0」算的，不是靠字段名
> 猜。`osc_2_level` 差 0.39 但 `osc_2_on=0`，所以归无影响 —— 这一条第一版写错过，
> 把 `osc_2_level` 判成了可听。

三个素材的判定：

| 素材 | 可听字段 | 包络 Δ（秒） | 波表 max\|d\| |
|---|---|---|---|
| pluck16 | 1（`decay_power`） | ≤1.0e-06 ✓ | 1.654 ✗ |
| abstract_comb | 2（+ attack 4.4e-05） | 4.4e-05 | 1.392 ✗ |
| abstract_spark | 2（+ attack 1.2e-04） | **1.2e-04** | 1.998 ✗ |

comb / spark 的 attack 偏大是 **D5**（我们自己的重采样）造成的，见第 5 节。

我们的 `settings` 有 **856** 个键，原生 **776** —— 我们 fork 的 Vital 更新（多出
`frequency_shifter_*`、`eq_mix`、`delay_damping` 等 80 个），这些在 off 状态下与非零
默认值（1.0/0.5）都无影响。

### 4.4 波表容器格式不同

| | 原生 | 我们 |
|---|---|---|
| `type` | `"Wave Source"` | **`"Audio File Source"`** |
| 数据 | `keyframes[0].wave_data` = base64(**float32** × 2048) | `audio_file` = base64(**int16 PCM** × 2048) @ 44100 |
| 其他 | `interpolation: 1`, `interpolation_style: 1` | `window_size: 2048`, `fade_style`, `phase_style: 0`, `random_seed`, `keyframes: []` |

同一个引擎能读两种，量化差 96 dB 也听不出，但**格式不同就意味着任何按 native 格式
校验的工具（包括我们的 CI）都验不了**，而且 Vital 官方把 Audio File Source 当「导入
音频再切帧」用，语义不是「一个周期」。

### 4.5 端到端：把两份预设塞进同一个引擎渲染

命令：`import` → `export`（2 s / note 60 / vel 0.8），同一个 standalone 二进制。

| 预设 | RMS | 波形相关 | 频谱相关 |
|---|---|---|---|
| 原生 vs 我们 | 0.01615 / 0.01632（−0.09 dB） | 0.1497（**无效指标**） | **0.98066** |
| 原生 vs 原生（逐字节副本） | −0.11 dB | **−0.3929** | 0.99937 |

**波形相关不能当判据**：同一个文件、同一个引擎，渲染出来的波形相关性是 **−0.39**
（振荡器相位随机）。这一条必须写进任何验收脚本，否则会得出「连基准都跑不通」的假结论。

归因（都以原生 `.vital` 为底，只改一个字段）：

| 变体 | RMS 差 | 频谱相关 |
|---|---|---|
| v0 逐字节副本 | −0.11 dB | 0.99937（**噪声上限**） |
| v1 只换我们的波表 | +0.41 dB | 0.99879 |
| v2 只把 `decay_power` 改 −2 | **−2.02 dB** | **0.98553** |
| v3 两者都改 | −1.55 dB | 0.98468 |

**⇒ 预设层面最大的错不是波表，是 `decay_power`。** 波表只花了 0.0006 的频谱相关，
`decay_power` 花了 0.014，还带 2 dB 电平差。

---

## 5. 五处偏差

### D1（根因）切表起点：`offset + relMin` vs `relMin`

- **位置**：`Source/SynthMatch/WavetablePick.cpp:186`
  ```cpp
  const int start = offset + relMin;   //  ← 上游这里是 relMin
  ```
- **上游代码**：`model.py:94` `min_idx = torch.argmin(cur).item()`，
  `model.py:98` `wavelet = y[min_idx : min_idx + period]`。`cur` 是
  `y[offset:offset+1600]`，所以 `min_idx` 是**窗口内**下标，上游把它当文件下标用了。
- **我们为什么改**：为了让「前导静音修剪」不影响结果（lead0160/0960/1600 三个素材
  表逐点相同）。实测确实做到了，但**代价是与原生不再一致**。
- **影响**：pluck16 切点 12 → 1452（差 90 ms），8 次以上谐波低 1–2 dB。
- **怎么修**：改回 `relMin`。若仍想要抗前导静音，做成显式开关并单独记入
  「与上游的已知偏差」，**默认必须是上游行为**。

### D2 模板：用我们 fork 的默认 patch，不是 `init.vital`

- 后果：`env_1_decay_power` 落到 Vital 默认值 **−2.0**（原生显式写 0）。
  这是 4.5 里最大的一项。
- **怎么修**：把 `syntheon/inferencer/vital/init.vital`（252,889 B）作为模板资源随包
  分发；在其上只覆盖 `wavetables[0]` 与 `env_1_*`。这样「音色另一半」天然一致。

### D3 波表容器：`FileSource` 而不是 `WaveSource`

- **位置**：`Source/MatchTable.h:61` `auto* source = new FileSource();`
  （文件里的注释已经承认 `FileSource::stateToJson` 会 base64 成 int16 PCM）
- **怎么修**：改用 `WaveSource` + 单个 `WaveSourceKeyframe`（`/d/vital/src/common/wavetable/wave_source.h`），
  序列化出 `keyframes[0].wave_data`（float32）。

### D4 `preset_name`

- 原生写入模板里的 `test_power_2`（显然是上游遗留，不是设计），我们写素材名。
- 纯展示，**不修**，但 CI 比较时要忽略该字段。

### D5 重采样：44.1k 输入时 attack 偏到 1.2e-04

- 原生走 `librosa.load(sr=16000)`（soxr_hq），我们用自写的 193-tap 核
  （`Source/MatchInput.h`，cutoff 0.48）。
- 实测：16k 输入 Δ≤1e-6；44.1k 输入 pluck16 +0.04%、comb +0.12%、**spark +0.61%
  （1.2e-04 s）**。所以第 6 节那条 1e-5 的包络判据，**只有在喂 16k 素材时才是可比的**。
- 两条路：(a) 判据按输入采样率分档（16k 用 1e-5，44.1k 用 1e-3）；
  (b) 换一个与 soxr_hq 同级的重采样核（成本高，收益是 0.6%→0.04%）。

---

## 6. 验收判据（照这个写脚本，别自己发明）

**第一层就是直接比文件**，一条命令：

```bash
/d/synth-eval/venv/Scripts/python.exe _ws/scratch/preset_diff.py \
    D:/synth-eval/as-presets/syntheon_pluck16.vital <我们生成的>.vital
```

它输出四段：容器 / 波表数据 / 标量字段（可听 · 测量残差 · 无影响）/ 结论。
`--json <path>` 供 CI 取数。

| 层 | 判据 | 当前 |
|---|---|---|
| 波表 | 与原生 `.vital` 的 `max\|d\| ≤ 1e-6`；`rms` 差 ≤ 1e-4 | **1.39–2.00 ✗** |
| 包络 | 两个 kQuartic 值与 sustain，`\|Δ\| ≤ 1e-5`（16k 输入）/ `≤1e-3`（44.1k，见 D5） | 1e-6 ✓ / 1.2e-4 ✓ |
| 可听字段 | `preset_diff.py` 的「可听差异」必须为 0 个 | **1–2 个 ✗** |
| 容器 | `components[0].type == "Wave Source"` 且 `keyframes[0].wave_data` 存在 | ✗ |
| 端到端 | 同一引擎渲染，**频谱相关 ≥ 0.9990**（噪声上限实测 0.99937）；**禁止用波形相关** | 0.98066 ✗ |

**回归素材**（全部已在本地）：

| 用 | 路径 | 期望 |
|---|---|---|
| 三个参考 | `_ws/scratch/src/{pluck16,abstract_comb,abstract_spark}.wav` | ADSR 对 `reference.json` |
| 前导静音 | `src/pluck16_lead{0160,0960,1600}.wav` | 修 D1 后**会不再逐点相同**，需重新定判据 |
| 真实素材 | `D:\New Packs\chillout\Chillr-wav\instru-*` | 只能验「能跑通」，无真值 |

> ⚠ 修 D1 之后，19.5 节里「三个 lead 素材表逐点相同」这条结论**会失效** —— 上游行为
> 本来就不抗前导静音。文档要一起改，不能留着两套互相矛盾的说法。

---

## 7. 返工任务清单（按顺序，每步都有可验的判据）

> **本节已由 `docs/PRESET_ALIGNMENT_PLAN.md` 取代。** 那份文档把 T1–T5 落到了具体文件与
> 函数，并修正了本文两处结论：`init.vital` 与原生产出只差 **7 处**（不是 10 处），
> `decay_power` 不是错项（两边都是 0.0）。以那份为准。

| # | 任务 | 判据 | 预估 |
|---|---|---|---|
| T1 | 回退 D1：`start = relMin`（保留注释解释上游为何如此），重建 | 三参考素材波表与原生 `max\|d\| ≤ 1e-6` | 0.5 h |
| T2 | 波表写 `WaveSource`（`MatchTable.h`），float32 keyframe | 我们 `.vital` 的 `type=="Wave Source"`，`wave_data` 可解出 2048 点 | 2 h |
| T3 | 引入 `init.vital` 作模板；写 `env_1_decay_power=0`、`osc_1_level`、`osc_2/3_on=0` | 可听字段白名单全等 | 3 h |
| T4 | 建 golden 集（3 份原生 `.vital` + 3 份输入 wav），把 `preset_diff.py` 接成 `_ws/scratch/check_alignment.py`，跑第 6 节五条 | 一次命令给出五条判据的 PASS/FAIL；`preset_diff.py` 的可听差异必须为 0 | 2 h |
| T5 | 改文档：19.4/19.5 的「对齐」改口径，新增「与上游的已知偏差」表；把本次 4.5 的归因数字写进去 | 文档里不再出现与实测冲突的结论 | 1 h |

**注意**：T1 会推翻 19.5 的结论，T3 会推翻 19.9 里关于模板的叙述 —— 这两条要在同一次
提交里改完，否则仓库里会同时存在两种说法。

---

## 8. 不在这次范围内（但已实测确认）

| 项 | 说明 |
|---|---|
| 鼓 / 无音高素材 | 这条路只切一个周期，鼓没有稳态周期。要支持得做**多帧波表**（沿衰减切 8–16 个周期 + position 调制），是新产品功能，不是修 bug |
| B1 低频 30 dB | 与上一条同源：整段共鸣装不进一个周期 |
| DPI 裁切（全编辑器） | 既有缺陷，见 `docs/UI_GAP_BACKLOG.md` |
| 分发封装（Inno Setup） | 等 T1–T5 完成后再做，否则封出去的是没对齐的版本 |

---

## 9. 怎么复现本文所有数字

```bash
# 原生引擎（Python，CPU，约 20 s/素材）
cd D:/synth-eval && ./venv/Scripts/python.exe probe_alignment.py        # 切法 A/B 与原生 .vital 对比
cd D:/synth-eval && ./venv/Scripts/python.exe run_syntheon.py           # 用原生引擎重新生成 .vital

# 预设文件直接对比（最直接的判据）
cd D:/errasynth-ws/sample2preset
/d/synth-eval/venv/Scripts/python.exe _ws/scratch/make_ours.py          # 三个素材各生成一份我们的 .vital
/d/synth-eval/venv/Scripts/python.exe _ws/scratch/preset_diff.py \
    D:/synth-eval/as-presets/syntheon_pluck16.vital \
    C:/Users/weixi/AppData/Local/Temp/erra-align/ours_pluck16.vital

# 渲染层（同一个引擎跑两份预设）
/d/synth-eval/venv/Scripts/python.exe _ws/scratch/preset_align.py       # 原生 vs 我们
/d/synth-eval/venv/Scripts/python.exe _ws/scratch/preset_attrib.py      # 归因 v0/v1/v2/v3

# 引擎侧
cd D:/errasynth-ws/sample2preset && python _ws/scratch/build.py PluginEditor PluginProcessor
```

产物：`C:\Users\weixi\AppData\Local\Temp\erra-align\{native,ours,v0_untouched,v1_our_table,v2_decay_power,v3_both}.wav`

---

## 10. 待你拍板的两件事

1. **D1 要不要保留一个「抗前导静音」的开关？** 保留 = 多一条代码路径 + 一套文档；
   不保留 = 与上游完全一致，但带前导静音的素材结果会随静音长度变。
2. **模板用 `init.vital` 之后，我们 fork 的默认音色就完全被绕过了。** 如果希望
   ErraSynth 用自己的默认音色，就需要一套「模板映射表」而不是直接套模板 —— 那不是对齐，
   是二次设计，工作量另算。
