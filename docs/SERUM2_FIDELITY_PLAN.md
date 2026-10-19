# Serum 2 预设保真度 —— 任务指导文档

> 读者：接手这条线的 agent。
> 目标不是"再多修几个参数"，而是把 **626 份原生 Serum 2 预设**从「能导入」推到「导进来是对的」，
> 终点是一件具体的事：**撤掉预设浏览器里那个默认关闭的开关**（`4f4a904`，理由写在提交里：
> *"The 626 native Serum 2 presets are still coming in wrong"*）。
>
> 本文所有数字都是 2026-10-19 20:46 在 `main` @ `a612c90` 上实测的，不是估计。命令在 §2。

---

## 0 速览

| 问题 | 答案 | 细节 |
|---|---|---|
| 差距有多大 | **626 份全部可导入、0 失败，但没有一份是干净的**：每份平均 **20.9** 条提示（中位 20，最少 2，最多 54） | §1.2 |
| 最大的一块 | **宏 5-8 的调制被丢** —— 613 份（**98%**），它们是**非零量**的真路由，不是模板噪声 | §3 W1 |
| 第二块 | **调制目标表太窄** —— 库里用到 214 个目标，其中 **2671/8080（33%）** 在表里没有对应，涉及 597 份（95%） | §3 W2 |
| 第三块 | **副振荡器（Serum 的 Oscillator4）没有位置** —— 470 份（75%），其中 184 份与振荡器 3 抢位后直接丢 | §3 W3 |
| 能纯查表修的有多少 | W2 / W8 / W11 三条 —— 不碰引擎、不重生成补丁 | §4 Tier 1 |
| 必须动引擎的有多少 | W1 八宏 · W3 副振荡器 · W4 琶音器 · W5 FX 总线 · W6 第二 warp 槽 —— 全在 `D:/vital`，要补丁 | §4 Tier 2 |
| 最贵的一块 | 非波表引擎（多采样/颗粒/频谱）226 份（36%），得挂在采样器 zone 那条线上 | §3 W7 |
| 怎么量 | 三个脚本，全离线，两三分钟，**不用开插件也能量一半** | §2 |
| 验收 | 每个包：它对应的"受影响预设数"归零；全库中位提示数从 20 往下走；`0 failed` 不许退 | §5 |

---

## 1 现状：差距不是"还有一点"，是"还没及格"

### 1.1 已经做到了什么（不要重做）

转换管线是能跑通的，而且工程上并不粗糙：

| 已经有的 | 在哪 |
|---|---|
| `.SerumPreset` 容器解析（XferJson → zstd → CBOR） | `Source/Serum2Importer.h`（264 行） |
| 模块级转换：振荡器 / 包络 / LFO / 滤波器 / 调制矩阵 / FX 架 | `Source/Serum2Converter.h`（813 行） |
| FX 十三个模块的逐参数换算 | `Source/FxpVitalFx2.h`（1025 行） |
| 映射表：调制源 39 个 id、调制目标 45 条、warp 29 条、滤波器 **84** 条 | `Source/SerumTables.h`（3188 行） |
| 导入回执（notes / dropped / missing）与控制口 | `Source/ImportReport.h`、`ControlServer_Preset.cpp` |
| 离线语料统计、引擎校验、缺口扫描 | `tools/serum2_corpus_stats.py`、`tools/verify_serum2_osc_engine.py`、`tools/scan_conversion_gaps.py` |

所以这条线**不是从零写转换器**，是**把已有表填满、把引擎缺的位置补上**。

### 1.2 六个数字（全库 626 份，`main` @ `a612c90`）

| 指标 | 实测 | 来源 |
|---|---|---|
| 导入失败 | **0 / 626** | 扫描 CSV |
| 每份预设的提示数 | 均值 **20.9** · 中位 **20** · 最少 **2** · 最多 **54** | 扫描 CSV |
| **零提示（完全干净）的预设** | **0** | 扫描 CSV |
| 提示分布 | 1–3：1 · 4–10：27 · 11–25：**452** · 26–50：145 · >50：1 | 扫描 CSV |
| 引擎位置写错/丢弃的参数（`dropped`） | **0** | 扫描 CSV |
| 引用了但找不到的采样文件 | **1 个**（`XFMellostrings G3.flac`，1 份） | 扫描 CSV |

> **「0 份干净」是这条线的出发点。** 现有提示不是偶发 bug，是系统性的：每份预设都至少踩中两个已知缺位。

### 1.3 按"涉及多少份预设"排序的提示（去重后）

| # | 提示 | 份数 | 占比 |
|---|---|---|---|
| 1 | `unsupported: modulations from Serum 2 macros 5-8 dropped` | **613** | 98% |
| 2 | `unsupported: Serum 2 macros 5-8 have no Vital counterpart and were dropped` | **555** | 89% |
| 3 | `approximation: delay filter width` | 328 | 52% |
| 4 | `conflict: Serum 2 sub`（副振荡器与振荡器 3 抢位） | 184 | 29% |
| 5 | `unsupported: FX bus 1` | 169 | 27% |
| 6 | `approximation: aux source 'Macro…` | 162 | 26% |
| 7 | `unsupported: Serum 2 LFOs 9-10` | 149 | 24% |
| 8 | `note: resource-conflict: EQ high`（Vital 链里只有一个 EQ） | 144 | 23% |
| 9 | `unsupported: oscillator 1 uses … engine` | 142 | 23% |
| 10 | `conflict: oscillator 1 second warp slot dropped` | 134 | 21% |
| 11 | `unsupported: modulation destination VoiceFilter.kParamLevelOut` | 100 | 16% |
| 12 | `unsupported: FX bus 2` | 104 | 17% |

---

## 2 怎么量（三个脚本，全部只读）

```bash
cd <repo>            # main 工作树，不是 C:/osb
PY=<managed python>  # …/python/envs/default/Scripts/python.exe

# ① 库本身用了什么（离线，2 秒，不开插件）
$PY tools/serum2_corpus_stats.py

# ② 转换器认不认这些值（离线，~8 秒；表是从 SerumTables.h 里现场解析的）
$PY tools/serum2_coverage.py

# ②b 每个候选工作包会影响多少份（离线，~8 秒）
$PY tools/serum2_packages.py

# ③ 每份预设真正导入时喊了什么（要 exe，626 份约 2 分半）
$PY tools/scan_conversion_gaps.py --library serum2 --out _ws/gap_<日期>
```

**读扫描报告时的一个陷阱**：`conversion_gaps.md` 的列头写的是 `presets`，但它是**提示出现次数**，
不是去重后的预设数（`scan_conversion_gaps.py` 在 `for note in reply["notes"]` 里 `+= 1`）。
§1.3 那张表是我从 `conversion_gaps.csv` 的 `detail` 列重新按预设去重算的。
**引用数字前先确认用的是哪一种口径。**

---

## 3 差距清单（按影响排序）

每一条都写成：现象 → 实测 → 根因 → 修法 → 代价 → 验收。

### W1 · 宏 5-8 没有位置（613 份，98%）

- **现象**：Serum 2 有 8 个宏，Vital 引擎只有 4 个。凡是用宏 5-8 驱动的调制，导进来就没了。
- **实测**：非零量、源为宏 5-8 的调制槽共 **3682 个**，分布在 **613 份**预设里（每份 1.5 个左右）；
  宏 5-8 的**值**本身在 555 份里被丢。**不是模板噪声** —— 我专门量过：量正好为 0 的只有 **9 个槽**。
- **根因**：`kS2SourceNames` 29–32 映射成空串（`Source/SerumTables.h:2449`），
  转换器在 `Serum2Converter.h:587` 打一条 `unsupported` 然后 `continue`；宏值在 `:519` 丢弃。
- **修法**（两条路，代价差一个量级）：
  1. **引擎加到 8 个宏**：`macro_control_5..8` 要进 `Parameters`、`ModulationSource` 枚举、
     `modulation_sources` 表，还要同步 `D:/vital` 补丁 + 自研 UI 的宏条 + 预设格式。**重，但一次到位。**
  2. **降级映射**：宏 5-8 落到 `mod_wheel` / 4 个宏的备用位上 —— 语义错，不建议，只作为临时止血。
- **代价**：路线 1 属 Tier 2，跨 `D:/vital`，要做补丁同步与全量回归。
- **验收**：`unsupported: modulations from Serum 2 macros 5-8 dropped` 计数归 **0**；
  `Serum 2 macros` 那条归 0；「受影响预设」从 613 → 0。

### W2 · 调制目标表太窄（597 份，95%）

- **现象**：`kS2DestTargets` 只有 45 条，覆盖 Env / Oscillator / VoiceFilter / WTOsc / LFO / Macro /
  Global / FXBode / FXChorus / FXDelay / FXDistortion / FXFilter / FXReverb 的一部分参数。
  库里实际用到 **214 个不同目标**，**2671 / 8080 次（33%）** 在表里没有对应。
- **实测 top（按份数）**，右列是我核过的 Vital 对应参数（`/d/vital/src/common/synth_parameters.cpp`）：

  | Serum 2 目标 | 份数 | Vital 有没有 |
  |---|---|---|
  | `WTOsc.kParamWarp2` | 150 | 没有（第二 warp 槽，见 W6） |
  | `FXEQ.kParamGain2 / Gain1 / Freq1 / Freq2 / Reso1` | 140 / 89 / 95 / 41 / 29 | **有**：`eq_band_gain / eq_low_gain / eq_low_cutoff / eq_band_cutoff / eq_band_resonance` |
  | `VoiceFilter.kParamLevelOut` | 124 | 没有（滤波器级输出电平，Vital 无此参数） |
  | `FXConv.kParamWet` | 113 | **有**：`convolution_dry_wet` |
  | `FXPhaser.kParamWet` | 76 | **有**：`phaser_dry_wet` |
  | `RoutingSlot.kParamFXBus1Level / 2Level` | 75 / 43 | 视 W5 而定 |
  | `FXHyperD.kParamDimEWet / kParamWet` | 56 / 51 | **有**：`distortion_*`（HyperD 落在 distortion） |
  | `FXComp.kParamMakeup / kParamWet` | 51 / 43 | **有**：`compressor_*` |
  | `NoiseOsc.kParamColor` | 47 | 视噪声源的着色参数而定 |
  | `Global.kParamVoiceAmp` | 42 | 有 `volume`，但语义是主音量 —— **别硬套** |
  | `FXUtils.kParamWidth` | 41 | **有**：`utility_width` |
  | `FXFlanger.kParamWet` | 34 | **有**：`flanger_dry_wet` |
  | `FXReverb.kParamDelay / kParamSize` | 30 / 30 | 有 `reverb_delay`，size 需查 |

- **修法**：纯查表 —— 往 `kS2DestTargets` 加行。加行的门槛只有两条：
  ① 目标参数真的存在（`serum_tables::vitalRange()` 是现成的闸门，`Serum2Converter.h:638`）；
  ② 量的读法要写进 `kS2AmountScales`（Serum 的百分比 vs Vital 的工程单位）。
- **代价**：**最低**。改一个头文件、重编、重扫。可以按主题分批提交（EQ 一批、FX wet 一批）。
- **验收**：`modulation destination … has no Vital equivalent` 覆盖的预设数从 597 往下走；
  每加一批就把 `tools/serum2_coverage.py` 的 `unmapped` 比例记一次。

### W3 · 副振荡器没有位置（470 份，75%；其中 184 份被丢）

- **现象**：Serum 2 的 `Oscillator4` 是副振荡器（sub），`Oscillator3` 是噪声源。
  Vital 只有 3 个振荡器 + 1 个采样 + 1 个噪声，**没有 sub 这个位置**。
- **实测**：`Oscillator4` 非空 470 份（75%）；转换器把它塞进振荡器 3（`osc_3_*`），
  但**振荡器 3 已被占用时就直接丢** —— 184 份（29%）落到这条。
- **根因**：`convertSubAndNoise()`，`Source/Serum2Converter.h:325-330`（`c.get("osc_3_on") < 0.5f` 才用）。
- **修法**：三档，从便宜到贵 ——
  1. 现在这版（占位 + 冲突就丢）；
  2. 让 sub 优先于噪声源（噪声频率内容可用滤波器近似），把 184 份的冲突转移；
  3. 真正加一个 `sub` 振荡器槽（引擎 + 页面 + 格式）—— 与 W7 的采样器工作一起做更省。
- **验收**：`conflict: Serum 2 sub` 从 184 降；`unsupported` 归零要等第 3 档。

### W4 · 琶音器不存在（237 份，38%）

- **现象 / 根因**：全树 `grep -ril arpeggiat Source/` **零命中** —— 我们没有琶音器，一点都没有。
  Serum 2 的 `Arp0` 在 237 份预设里非空（38%）。
- **修法**：新模块（音符调度 + 时钟 + 页面 + 参数 + 预设格式）。**这不是转换器的活，是产品缺口。**
  排序上它应该排在 W1/W2 之后：琶音器不做，那 237 份至少还能当静态音色听；宏丢了是**听感直接错**。
- **验收**：`Arp0` 从"忽略"变成"导入 + 至少 8 个常见参数"。

### W5 · FX 总线没有位置（193 份，31%）

- **现象**：Serum 2 是 **3 个 FX 架**（主架 + 总线 1 + 总线 2），每个振荡器按 `RoutingSlot` 决定送哪条；
  Vital 引擎**只有一条效果链**（`/d/vital/src/common/synth_constants.h`，`kNumEffects` 一个枚举、一条 `effect_chain_order`）。
- **实测**：总线 1 非空 169 份、总线 2 非空 104 份（并集 193 份）；
  另外 75 份把调制打到 `RoutingSlot.kParamFXBus1Level`、43 份打到总线 2 电平 —— 这两组今天一起丢。
- **根因**：`s2fx::convertFxRacks()`（`Source/FxpVitalFx2.h:977-1022`）只转 `FXRack0`，
  总线的模块名拼成一句话就完了（`:1011-1022`）；`routing()` 只在"源电平为 0 但总线有量"时借用总线量当电平
  （`Serum2Converter.h:197-217`，这是 approximation 的来源）。
- **修法**：Vital 引擎里有一条链，但**每个源可以选入口** —— `destination` 的取值域是
  `kNumSourceDestinations + kNumEffects`（`/d/vital/src/common/synth_constants.h:75`：
  `kFilter1 / kFilter2 / kDualFilters / kEffects / kDirectOut` + **每个效果的索引**）。
  所以不必先加链也能做一版近似：把两条总线的模块按顺序接在主链尾巴上，再让各源 `destination`
  指到自己那条的第一个效果 —— 代价是**两条总线会在链上串味**（后一条能听见前一条）。
  真要并行，引擎还是得加两条链，且会牵动 FX 页（十只踏板显示的是哪条链？）。**Tier 2 里最重的一块。**
- **验收**：`unsupported: FX bus 1 / 2` 归 0；先做"总线模块串到主链尾部 + 记一条 approximation"也能让 169 份从
  `unsupported` 降成 `approximation`，但那只是换个词，**不算修好**。

### W6 · 第二 warp 槽被丢（183–236 份）

- **现象**：Serum 2 每个振荡器有 **两个** warp 槽（`kParamWarpMenu` / `kParamWarpMenu2`），Vital 一个。
- **实测**：warp 槽 1 有 573 份在用；**第二槽 236 份（38%）** 有值，全部丢弃；
  此外还有 150 份把调制打到 `WTOsc.kParamWarp2`（→ 目标表里也没有）。
- **根因**：`Serum2Converter.h:318-320` 直接打 `conflict` 扔掉。
- **修法**：引擎加第二个 warp 槽 = 加一级失真（Vital 的 `distortion_*` 是一组参数，不是数组）。
  **Tier 2，且改动面比看上去大**（音频路径、预设格式、OSC 页 UI 都要多一排）。
- **验收**：`second warp slot … dropped` 归 0（或明确降级为"只取第一槽"并写进已知限制）。

### W7 · 非波表引擎（226 份，36%）

- **现象**：Serum 2 的振荡器有 5 种引擎：波表 / 多采样 / 采样 / 颗粒 / 频谱。我们只有波表 + 采样。
- **实测**（626 份的振荡器槽位）：
  | 槽 | 波表 | 多采样 | 采样 | 颗粒 | 频谱 |
  |---|---|---|---|---|---|
  | osc 1（619 槽） | 448（72%） | 101（16%） | 29（5%） | 21（3%） | 20（3%） |
  | osc 2（553 槽） | 422（76%） | 66（12%） | 33（6%） | 16（3%） | 16（3%） |
  | osc 3（387 槽） | 224（58%） | 74（19%） | 45（12%） | 27（7%） | 17（4%） |

  **259 份（41%）** 至少有一个非波表引擎；按转换器自己的规则（`kOsc_Sample` 不报）算，**226 份（36%）** 会喊。
- **根因**：`convertOscillators()` 只读 `WTOsc{n}` 子块（`Serum2Converter.h:263-321`），
  多采样/颗粒/频谱的采样文件根本不读。空波表引用会落到 `defaultWavetable("Init")`
  （`Source/FxpVitalConverter.h:490`）—— 也就是说**这些槽位是"Init 波表"，与源预设无关**。
- **修法**：挂到采样器 zone 线（`docs/SAMPLER_PLAN.md` / `docs/SAMPLER_ZONE_PLAN.md`，M1/M2 已落、M3 容器未落）。
  多采样 = 一文件多 zone + 力度层，正好是 zone 工作的下一期。**Tier 3。**
- **验收**：`oscillator N uses Serum 2's X engine` 从 226 降；每种引擎单独量。

### W8 · warp 模式表只有一半（115 份，18%）

- **现象**：`kS2Warps` 29 条，库里用到 **52 个不同 warp**，其中 **26 个没有表项** → 直接关闭失真。
- **实测 top 未映射**：`kDistTube`(37) · `kDistSoftSat`(13) · `kDistSoftClip`(6) · `kSelfPD`(6) ·
  `kDistDiode1`(6) · `kDistDiode2`(6) · `kEvenOdd`(5) · `kFilterLPF`(5) · `kDLM`(5) · `kFMX_NOISE`(5)
  · `kFilterHPF`(4) …… 共影响 **115 份（18%）**。
- **根因**：`serum_tables::s2Warp()`（`Source/SerumTables.h:2606`）找不到就 `distortion_type = 0`，
  并在 `Serum2Converter.h:298-302` 打 `unsupported`。
- **修法**：分两类 ——
  ① Vital 的 13 种失真里能对上的（Tube/SoftSat/HardClip/折叠类）→ **纯加表**；
  ② 对不上的（`kSelfPD`、`kDLM`、`kEvenOdd`、`kFilterLPF/HPF`、`kRemap_*`）→ 要么加 DSP，要么明确记为已知差异。
- **验收**：未映射 warp 影响份数从 115 降；`tools/serum2_coverage.py` 的 `unmapped` 行数下降。

### W9 · FX Split 被拍平（74 份，12%）

- **现象**：`FXSplit` / `FXSplit3` / `FXSplitMS` 是并行的分支结构（一条信号进、几条不同的效果处理再合），
  Vital 的链是纯串行。
- **实测**：43 + 19 + 14 = **76 份**（去重 74）实例化它们。
- **根因**：`FxpVitalFx2.h:1001-1003` 走 `unsupportedModule()` → `unsupported: … dropped`。
- **修法**：要么把分支内的模块串进主链（只能近似，且顺序会错），要么等 W5 的并行链结构。
- **验收**：至少从 `dropped` 变成 `approximation`，并把"分裂点丢了"写清。

### W10 · LFO 9-10（26 份，4%）

- Serum 2 有 10 个 LFO，Vital 8 个。非零量路由 26 份。**和 W1 是同一类问题，但影响小一个量级** ——
  如果 W1 顺手把"引擎侧可扩展的数量"解决掉，这条几乎免费。

### W11 · 滤波器表（16 份，3%）

- **实测**：833 个滤波器槽位命中 —— **exact 402（48%）· approximation 250（30%）· character 162（19%）· unsupported 19（2%）**。
  `unsupported` 的是 `RM`(15) / `RMT`(2) / `FormantTWB`(1) / `ZDF_A`(1)。
- **修法**：19 个槽位对应 16 份预设，**ROI 最低**。放着。
- 但 **approximation + character 占了 49%**（412 个槽位）—— 这一块的听感差距没有工具能量，
  属于"要用耳朵和 A/B 录音验"的活，见 §6。

---

## 4 分期

| 期 | 内容 | 改动面 | 为什么这个顺序 |
|---|---|---|---|
| **Tier 1（只改表）** | W2 调制目标表 · W8 warp 表 | `Source/SerumTables.h` 一个文件 | 零引擎风险、每加一批立即可量、能在一两天内把 95% 的"目标丢了"降下来 |
| **Tier 2（改引擎）** | W1 八宏 · W6 第二 warp 槽 · W10 LFO 9-10 · W3 副振荡器 · W5 FX 总线 | `D:/vital` + 补丁 + 预设格式 + UI | 98% 的预设踩在 W1 上，但它的代价也是 Tier 2 里最高的 —— 先做设计、一次做完 8 宏，别一轮一轮加 |
| **Tier 3（新能力）** | W4 琶音器 · W7 非波表引擎 · W9 FX split | 新模块 / 采样器线 | W7 已经在 `SAMPLER_ZONE_PLAN.md` 的既定路线上，接着做即可；W4 是纯增量 |
| **不进排期** | W11 滤波器 unsupported（16 份） · `delay filter width` 这类 approximation | — | ROI 太低；先把结构性缺口补完再回头 |

**建议的第一个冲刺**：Tier 1 全部 + W1 的设计稿。
Tier 1 交付后全库中位提示数应该明显下降（W2 涉及 597 份，每份可能掉好几条），而且**不动引擎**，
可以独立验收、独立回滚。

---

## 5 验收

每个包都必须同时满足三条，缺一条不算完成：

1. **该包对应的提示归零**（或降到只剩已知限制），用 `scan_conversion_gaps.py` 的去重预设数比对；
2. **`0 failed` 不许退**（今天 626/626）；
3. **全库中位提示数下降**（今天 20）。这一条是防"把 unsupported 改写成 approximation 冒充修好"的。

基线快照（改之前先把这三个文件留在 `_ws/` 下，别覆盖）：

```
_ws/gap_20261019/conversion_gaps.md    # 扫描报告
_ws/gap_20261019/conversion_gaps.csv   # 逐预设明细（真正的口径）
_ws/_s2_coverage.txt                   # 映射覆盖率
_ws/_s2_packages.txt                   # 每个工作包影响多少份
```

---

## 6 陷阱（都是踩过的）

1. **`C:/osb` 是构建树、不是仓库**（在那儿 `git log` 会报 not a git repository）。
   源码主树是 `…/serum-synth/opensynth`；装机记录读 `D:/errasynth/INSTALLED.json`。
2. **扫描用的是 exe，不是刚编的代码**。跑之前先看 `C:/osb/generated/erra_build_stamp.h` 的
   `ERRA_GIT_COMMIT` 和 `ERRA_BUILD_STAMP`；换了 commit 没重编，扫出来的数字属于上一版。
3. **`C:/osb` 多会话共享**，并发构建会报 `failed recompaction: Permission denied`。
   动手前 `ps -W | grep -ci ninja`，装/扫都等它归零。
4. **`scan_conversion_gaps.py` 的 `presets` 列是次数，不是份数**（§2 末尾）。
5. **`plainParams` 可能是字符串 `"default"`**，不是对象 —— 直接 `.get()` 会炸
   （`Serum2Importer.h:67-73` 有正确写法，照它抄）。
6. **振荡器引擎要读 `kParamType`，不要用"哪个子块非空"去猜** —— 子块里留着切换前的参数，
   那个启发式在 1559 个槽位里错了 155 个（`4e246eb`）。缺键 = 波表（默认值），这是确定的。
7. **`kParamTablePos` 是从 1 起的帧序号**，要先除以 `numFrames/2048` 才归一
   （`Serum2Converter.h:280-289`）。
8. **空波表引用不是"保持不变"，是 `defaultWavetable("Init")`**（`FxpVitalConverter.h:490`）。
   所以"这个振荡器听起来像 Init"通常意味着引用没找到，而不是表格算错。
9. **提示是在量的判空之前打的**：源解析（`:583`）和目标解析（`:604`）都先于 `amount` 检查（`:649`）。
   实测影响很小（零量的未映射目标只有 **13 个槽 / 12 份**），但**别把提示条数当成"受影响预设数"**。
10. **approximation / character 那一半听不出来也量不干净**。今天没有"音乐上像不像"的度量手段，
    只能靠成对录音 + 耳朵。**别用提示数下降冒充"听起来对了"。**

---

## 7 需要 erra 拍板的几问

1. **八宏要不要做**（W1）？它一把覆盖 98% 的预设，但要动 `D:/vital` + 自研 UI 的宏区 + 预设格式。
   如果做，是"直接 8 个"还是"先 4 + 4 可切换"？
2. **琶音器做不做**（W4，38% 的预设）？不做的话，这 237 份永远只能是"静态音色"。
3. **FX 总线做不做**（W5，31%）？它会把 FX 页从"一条链"变成"三条链"，UI 结构要重想。
4. **副振荡器**（W3）走"占位 + 冲突丢"（现状）还是等 W7 一起做真正的槽位？
5. **保真度目标定在哪**：全库中位提示数从 20 降到多少算"可以撤掉隐藏开关"？（我建议 **≤5**，
   且不再有"整类东西被丢"的提示。）
6. **要不要先只做 Tier 1**（纯查表，1–2 天量，能把 95% 的"目标丢了"大幅压下去），
   拿一轮数字再决定 Tier 2 怎么排？

---

## 8 开工

```bash
# 拉新：main 是唯一集散点，仓库没有 remote
git log --oneline main..ws/<你的分支>

# 新建线（建议名 ws/s2-fidelity，构建树自动落 D:/osb-s2-fidelity）
git worktree add D:/errasynth-ws/s2-fidelity -b ws/s2-fidelity main

# 改完默认走全链：提交 → 构建 → 装机（装机后独立核对 23 项）
```

**先读**：`docs/SAMPLER_ZONE_PLAN.md`（W7 要接的地方）、`docs/FX_REDESIGN_PLAN.md`（W5 会撞的页面）、
`Source/Serum2Importer.h` 头部注释（容器格式与 `plainParams` 语义）。
**别读**：`serum2vital/`（那是参考用的外部转换器，不是我们的代码路径）。
