# 预设对齐执行方案（.vital 文件层）

> 本文取代 `SYNTHEON_ALIGNMENT.md` 第 7 节的 T1–T5，是那份审计的**执行版**：
> 每个改动落到文件与函数，每步都有可跑的判据。
> 判据以「预设文件解析后逐字段相等」为准，不以「听起来像」为准。

---

## 状态（2026-10-24 实测）

| 项 | 状态 | 实测 |
|---|---|---|
| W1 切点回退 | **已完成** | `WavetablePick.cpp` 用 `relMin`；`trimLeadingSilence` 默认 false |
| W1b 产品口径 | **已完成**（`b8711af`） | 三个 opt-in 开关，`raw` 关回对齐口径；`check_duration_invariance.py` 6/6 PASS |
| W2 独立 preset writer | **已完成** | `Source/SynthMatch/PresetWriter.h` + `resources/syntheon/init.vital`（编进 BinaryData，`init_vital` 252,889 B） |
| W3 BUILD 换 WaveSource | **未做**（不阻塞对齐，见 W3 一节） | 试听仍走 `FileSource`（int16 只在序列化时出现，表本身是 float） |
| 验收 | **3/3 PASS**（16k 输入） | 见下表 |

```
=== pluck16 : PASS ===
   1 provenance PASS - attack 0.012976 s -> 0.337511537
   2 structure PASS - 776 keys, only the six model scalars differ
   3 table PASS - max|d| 2.384e-07, rms 0.5157 vs 0.5157
   4 audibility PASS - 0 audible differences
=== abstract_comb : PASS ===   max|d| 2.384e-07, 0 audible
=== abstract_spark : PASS ===  max|d| 2.384e-07, 0 audible
```

`2.384e-07` 是 float32 的最小可分辨率（2⁻²²），也就是**已经到数值地板**，不是「差一点」。

装机版（`D:\errasynth\ErraSynth.exe`，head 7eb72fc）复跑同一套验收，同样 3/3 PASS；
写出的 `.vital` 用 `import` 读回本机引擎得 `imported: true, ambiguous: [], missing: []`——
存盘与重载走的是同一个文档，不存在「只有编辑器里能听」的第二种状态。

### 唯一剩下的偏差：输入重采样（D5），不在预设写出这一层

同一套代码喂 **44.1 kHz 原始素材**，结果是：

| 素材 | 波表 max\|d\| | `env_1_attack` Δ |
|---|---|---|
| pluck16 | 8.4e-04 | 6e-06 |
| abstract_comb | 1.4e-02 | 1.3e-04 |
| abstract_spark | 2.9e-02 | 5.7e-04（quarter-power 域） |

原因：原生走 `librosa.load(sr=16000)`（soxr_hq），我们走 `Source/MatchInput.h` 的
193-tap 核。pitch 差千分之几 ⇒ `int(16000/pitch)` 可能差 1 个样本 ⇒ 整表错位。
**这是「喂给引擎的样本不同」，不是「写出文件的方式不同」**，也解释了为什么
16 kHz 输入一进来就立刻落到 2.4e-07。

要收掉它只有一条路：换一个与 soxr_hq 等价的核（或直接嵌 soxr）。属独立任务。

---

## 0. 一句话

**能对齐，而且不需要改任何算法。**
原生引擎的全部工作就是「拿 `init.vital` 当模板，改 7 处」——
我们现在偏掉的不是网络输出，是**导出器把结果写歪了**。

---

## 1. 判据：什么算对齐

三层，机器可判。**第 3 层只作参考，不作门槛**（理由见 1.3）。

| 层 | 判据 | 工具 | 当前 |
|---|---|---|---|
| L1 文件结构 | 解析后 `settings` 776 键 + `wavetables[0..2]` 与原生逐字段相等 | `preset_diff.py` | ✗ |
| L2 波表数值 | `wave_data` 解出 2048 点，与原生 `max\|d\| ≤ 1e-6` | `preset_diff.py` 报告段 | ✗ |
| L3 渲染频谱 | 同一引擎渲染，频谱相关 ≥ 0.9990（噪声上限 0.99937） | `preset_align.py` | 参考项 |

**允许的已知偏差**（写进白名单，不参与 PASS/FAIL）：

| 字段 | 原因 |
|---|---|
| `preset_name` | 原生写模板遗留的 `test_power_2`，我们写素材名。纯展示 |
| 44.1k 输入时的 `env_1_attack` | 重采样核不同，Δ ≤ 1.2e-4 s。16k 输入无此偏差 |

### 1.3 为什么 L3 不作门槛

原生文件**逐字节复制**、同一引擎渲染，波形相关只有 **−0.39** —— 振荡器起相位随机。
任何「波形对上」的判据都是假的。频谱上限是实测噪声地板 0.99937，不是 1.0。

---

## 2. 现状：只差 4 类，且已有真源可比

### 2.1 `init.vital` 就是真源：776 键只差 7 处

```
D:/synth-eval/pkg_wheel/syntheon/inferencer/vital/init.vital      (252,889 B)
D:/synth-eval/as-presets/syntheon_pluck16.vital                   原生引擎产出
```

两者 `settings` 都是 **776 键**，逐字段对比只差：

| # | 字段 | init.vital | 原生输出 |
|---|---|---|---|
| 1 | `env_1_attack` | 0.14950 | 0.33750 |
| 2 | `env_1_decay` | 1.0 | 0.45255 |
| 3 | `env_1_sustain` | 1.0 | 0.000360 |
| 4 | `osc_1_level` | 0.36432 | **1.0** |
| 5 | `osc_2_on` | 1.0 | 0.0 |
| 6 | `osc_3_on` | 1.0 | 0.0 |
| 7 | `wavetables[0].groups` | Litmus 表 | 切出的周期 |

`env_1_decay_power` **在两边都是 0.0** —— 我们之前把它当成「最大错项」，
是因为我们在自己的序列化器上比对，而我们的默认值是 −2.0。换模板即消失。

`wavetables` 是 **3 个槽**。原生保持 `Litmus WT 1/2/3`，只换第 0 个的 `groups`；
`name / author / version / remove_all_dc / full_normalize` 全部沿用模板
（`version: "1.0.7"`，`remove_all_dc/full_normalize: true`）。

### 2.2 我们的产物差在哪

对照一份 2026-10-23 22:42 的历史产物（`_ws/scratch/probe_out/pluck16.vital`）：

| # | 差异 | 原生 | 我们 | 性质 |
|---|---|---|---|---|
| A | 波表容器 | `Wave Source`，4 键，`keyframes[0].wave_data` float32 × 2048 | `Audio File Source`，11 键，`audio_file` **int16 × 51721** | **形状都不对** |
| B | 表槽名 | `Litmus WT 1/2/3` | `pluck16 / Init / Init` | 元字段 |
| C | `synth_version` | `1.0.7` | `99999.9.9` | 触发不同迁移路径 |
| D | `env_1_*` / `osc_1_level` / `osc_2.3_on` | 网络值 / 1.0 / 0 | **模板默认值** / 0.7071 / — | 见 2.3 |

A 里最刺眼的是长度：**51721 个 int16，不是 2048**。这份产物的表槽里装的
不是那一个周期。所以它的波表相关只有 0.0098 —— 不能拿它代表「我们的引擎算错了」。

### 2.3 一条必须先记住的路由事实

`applyEnvelope()`（`Source/ui/MatchPage.h:737`）**只在 UI 的 BUILD 里跑**：

```
BUILD → loadInitPreset() → installSingleFrameTable() → applyEnvelope() → SAVE
```

而 CLI 的 `match` 只做 `setSource` + `buildPreset`，**不做 save**
（`Source/ControlServer_Match.cpp:246-258`）。所以：

- 手点 SAVE 得到的 `.vital` 带 ADSR；
- 任何「脚本跑 match 然后比文件」的自动验收，**比的都是别人上一次留下的文件**。

⇒ 验收脚本必须自己触发 save，并且**用 `env_1_attack` 是否等于
`pow(attackSec, 0.25)` 判断「这次 build 真的落盘了」**，否则数字没有意义。

---

## 3. 方案：三个改动

### W1 切点回退（1 行）

| 项 | 内容 |
|---|---|
| 位置 | `Source/SynthMatch/WavetablePick.cpp:191` |
| 现在 | `const int start = offset + relMin;` |
| 改成 | `const int start = relMin;` |
| 理由 | 上游 `model.py:94` 的 `min_idx` 是窗口内下标，`model.py:98` 直接拿它索引整个 `y`。这是上游的 bug，但**对齐就是复刻它** |

**连带影响（必须同一次提交处理）**：

1. `MatchOptions::trimLeadingSilence` 默认值改 **false**。
   trim 会把 window 起点整体平移，`relMin` 的坐标系随之改变 —— 修了 W1 还开 trim，
   等于没修。上游不 trim。
   > 你已明确「抗前导静音先不用管」。这里按上游行为走，把开关留着但默认关，
   > 以后要补就在 UI 层切音频、不动引擎坐标系，这样 W1 不会被再次推翻。
2. `docs/SAMPLE2PRESET.md` 19.5 节「三个 lead 素材表逐点相同」的结论**失效**，
   同提交改掉（这条本来就不该存在 —— 上游不抗前导静音）。

**判据**：三参考素材波表与原生 `max|d| ≤ 1e-6`。

#### W1 落地记录（2026-10-24，commit `b8711af`）

W1 本身**没有被动过**：`WavetablePick` 默认仍是 `start = relMin`，
`trimLeadingSilence` 默认仍是 false，对齐门 3/3 PASS 且 `max|d|` 仍是 2.384e-07。

改的是上面那条预言的结论 —— 「以后要补就在 UI 层切音频、不动引擎坐标系」
**不成立**。原因就是 W1 自己修的那个错位：切点用的是窗口相对下标，一旦
window 的起点被平移，`relMin` 就把切点拽回**新 window 的开头**。实测
`pluck16_lead0960`（2.06 s，前导 960 样本）：trim 裁掉 800，而信号从 940 起，
于是切出来的 72 样本周期全是 0，`WavetablePick::silent` 为真，装进去 2048 个零，
界面还报 "built 1 cycle"。在 UI 层切音频救不了这个，切点会跟着新的开头走。

所以补的是**引擎内另一个 opt-in 分支**，两个分支并存：

| 开关 | 默认 | 产品路径 | 作用 |
|---|---|---|---|
| `cutAtAbsoluteMinimum` | false（上游） | **true** | `start = offset + relMin`，切到搜索结果真正所在的周期 |
| `trimLeadingSilence` | false | **true** | 裁前导静音 |
| `extendToWindowLength` | false | **true** | 尾部循环延展到 4 s，不补零 |

`raw` 参数一次关掉三个（控制口 `match ... raw=1`），`check_alignment.py` 用它。
产品口径由新门 `tools/check_duration_invariance.py` 覆盖（6/6 PASS），两条门
互不重叠：一条问「引擎是否等于上游」，一条问「人拿 2 秒素材能不能出预设」。

实测（同一 220 Hz 稳态正弦）：

| | 2 s | 3 s | 4 s |
|---|---|---|---|
| 修前 sustain | 0.00041 | 0.00047 | 0.50857 |
| 修后 sustain | 0.50857 | 0.50858 | 0.50857 |

三个 lead 素材（前导 160 / 960 / 1600 样本）修后结果**完全相同**
（attack 10.76 ms、decay 65.60 ms、sustain 0.01439、表 rms 0.5403），
即前导静音长度不再影响输出。

---

### W2 独立 preset writer（本方案的主体）

**不再让我们的序列化器写 `.vital`。** 它是 856 键、`version 99999.9.9`、
`Audio File Source`、`pluck16/Init/Init` —— 每一样都在偏离模板。补不完。

改成：**读模板 → 覆盖 7 处 → 写盘**，结构上和原生 `model.py` 的写法同构。

| 项 | 内容 |
|---|---|
| 新增 | `Source/SynthMatch/PresetWriter.h`（header-only，与 MatchTable.h 同风格） |
| 模板 | `resources/syntheon/init.vital`（252,889 B，从 wheel 原样拷入） |
| 接口 | `bool writeMatchedVital (const juce::File& tmpl, const PresetPatch&, const juce::File& out, juce::String& err)` |
| 入参 | `PresetPatch { std::vector<float> wave; double attackSec, decaySec, sustain, attention; }` |
| 调用点 | `Source/ui/MatchPage.h:975` `writeBundle()` 里，`.vital` 分支改为走它；`.errasynth` / `.fxp` 仍走 `proc_.savePreset` |

写入逻辑（对应 2.1 的 7 处）：

```
settings.env_1_attack   = pow(clamp(attackSec, 0, 2), 0.25)
settings.env_1_decay    = pow(clamp(decaySec , 0, 2), 0.25)
settings.env_1_sustain  = clamp(sustain, 0, 1)
settings.osc_1_level    = attention           // 单表模型 = 1.0
settings.osc_2_on       = 0
settings.osc_3_on       = 0
settings.wavetables[0]  = 模板的 wavetables[0]，仅替换 groups：
    groups[0].components = [{
        "type": "Wave Source",
        "interpolation": 1,              // kFrequency
        "interpolation_style": 1,
        "keyframes": [{ "position": 0, "wave_data": b64(float32[2048]) }]
    }]
其余全部沿用模板：wavetables[1]/[2]、name "Litmus WT 1"、version "1.0.7"、
remove_all_dc/full_normalize、preset_name "test_power_2"、synth_version "1.0.7"
```

`b64` 用 `juce::Base64::toBase64(float*, 2048*4)` —— 和
`/d/vital/src/common/wavetable/wave_source.cpp:194` 的编码完全一致（float32 小端）。

**为什么不用 `WavetableCreator::stateToJson()` 直接产出**：
`wavetable_creator.cpp:474` 写的是 `ProjectInfo::versionString`（我们的版本号），
`name` 取 `Wavetable::getName()`（素材名），`preset_name` 由引擎当前状态决定。
要逐字段对齐就得在序列化之后再改一遍 JSON，不如一开始只写这 7 处。

**代价（明说）**：这份 `.vital` 只含「一个波表 + 一条包络 + 振荡器开关」，
不反映 ErraSynth 的滤波/效果/调制状态。这正是 syntheon 的行为。要完整状态就存
`.errasynth`，两个格式分工清楚。

---

### W3 BUILD 换 `WaveSource`（与 W2 配套，非阻塞）

| 项 | 内容 |
|---|---|
| 位置 | `Source/MatchTable.h:61` `auto* source = new FileSource();` |
| 改成 | `new WaveSource()` + 一个 keyframe，`getWaveFrame(0)->time_domain` 写 2048 点 |
| 理由 | 试听时引擎里装的表和 `.vital` 里存的表**是同一种东西**。现在 BUILD 装 FileSource（int16 PCM 路径）、存盘走 W2（float32），两条路各走一套，下次谁偏了又要重新查 |

不影响 W1/W2 的对齐判据（那是文件层的），但能让「试听 — 存盘 — 再载入」
三步是同一个表。`WaveSource` 同样 `stateToJson` 到 `wave_data`，reload 不丢。

**判据**：BUILD 后 `.errasynth` 里也是 `Wave Source` + `wave_data`。
（`.errasynth` 不在 L1 判据内，属顺带收益。）

---

## 4. 顺序与依赖

```
W1 (1 行 + trim 默认值)  ──┐
                          ├─→ 三素材波表 max|d| ≤ 1e-6
                          │
W2 (PresetWriter + 模板) ─┴─→ preset_diff 可听差异 0 个、L1/L2 全 PASS
                          │
W3 (WaveSource)    并行 ──┘   （不阻塞，不与 W1/W2 冲突）
```

W1 必须先做：W2 的判据里有 `wave_data` 逐点相等，切点没回退时这条永远 FAIL，
分不清是「写错了」还是「切错了」。

---

## 5. 验收脚本规格（`_ws/scratch/check_alignment.py`）

一次命令、三素材、五条 PASS/FAIL：

| # | 检查 | 通过条件 |
|---|---|---|
| 1 | 产物确实来自本次 build | 产物 `env_1_attack == pow(match.attackSec,0.25)`（Δ≤1e-6） |
| 2 | 结构 | 解析后 776 键全等（白名单除外）+ `wavetables` 三个槽全等 |
| 3 | 波表 | `wave_data` 2048 点，`max\|d\| ≤ 1e-6`，rms 差 ≤ 1e-4 |
| 4 | 可听字段 | `preset_diff.py` 的「可听差异」== 0 |
| 5 | 幂等 | 产物 → 载入 → 再存，两次解析结果相同 |

素材与真值：

| 用 | 输入 | 真值 |
|---|---|---|
| 三个参考 | `_ws/scratch/src/{pluck16,abstract_comb,abstract_spark}.wav`（16k） | `D:/synth-eval/as-presets/syntheon_*.vital` |
| 重采样 | 同三个的 44.1k 版本 | 同上，包络放宽到 1e-3 |

---

## 6. 风险与待你决定

| # | 风险 | 说明 | 建议 |
|---|---|---|---|
| R1 | `init.vital` 随包分发 | 252,889 B，Vital Audio 发行物里的空预设 | **已确认可随包分发**（2026-10-24）。已内置 `resources/syntheon/init.vital` 并登记 `NOTICE.md` |
| R2 | `.vital` 不再等于「当前合成器状态」 | W2 的必然结果 | 接受。完整状态用 `.errasynth` |
| R3 | 回退 W1 后带前导静音的素材表现变差 | 上游本来就这样 | 已确认「先不用管」，开关留着默认关 |
| R4 | 3 个表槽：我们只填第 0 个 | 原生也是只填第 0 个，1/2 保持 Litmus | 跟随原生 |

**只需要你回一件事**：R1 的模板能不能随包分发。
其余三项按上表执行，不再问。

---

## 7. 本文新增/修正的实测数字

| 项 | 旧说法 | 本次实测 |
|---|---|---|
| init.vital vs 原生产出 | 「同 10 处字段，1 处能听到」 | **776 键只差 7 处**（6 标量 + wavetables[0]） |
| 最大错项 | `decay_power` | **不成立**。两边都是 0.0；我们看到的 −2.0 是自己序列化器的默认值 |
| 我们的波表长度 | 2048 | 历史产物里 **51721 int16**（表槽装错了东西） |
| 我们的波表相关 | 0.072（`make_ours.py` 构造） | 0.0098（真实 UI 产物，未带 ADSR） |
| ADSR | 已对齐 | 引擎侧 1e-6 确认；文件层**没写进去**（见 2.3） |
| `wavetables` 槽数 | 未记录 | **3 个**，原生保持 Litmus WT 1/2/3 |

---

## 8. 复现

```bash
# 模板与真值
D:/synth-eval/pkg_wheel/syntheon/inferencer/vital/init.vital
D:/synth-eval/as-presets/syntheon_{pluck16,abstract_comb,abstract_spark}.vital

# 文件对比（L1 + L2）
/d/synth-eval/venv/Scripts/python.exe _ws/scratch/preset_diff.py \
    D:/synth-eval/as-presets/syntheon_pluck16.vital <我们这次的产物>.vital

# 7 处差集（本文 2.1 那张表）
/d/synth-eval/venv/Scripts/python.exe -c "
import json
a=json.load(open('D:/synth-eval/pkg_wheel/syntheon/inferencer/vital/init.vital',encoding='utf-8'))['settings']
b=json.load(open('D:/synth-eval/as-presets/syntheon_pluck16.vital',encoding='utf-8'))['settings']
print([k for k in set(a)|set(b) if a.get(k)!=b.get(k)])"
```
