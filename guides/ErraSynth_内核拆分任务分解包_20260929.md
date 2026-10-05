# ErraSynth 内核分层重构 · 任务分解包
> 📌 文档标注 · 适用任务：无（已执行完毕，e3da736~a9796c6 四连 commit 落地）；存档备查

日期：2026-09-29
方案：**按层拆 4 个 target**（不是按目录拆 10 族）
产出：4 个 target 的职能书 + 各模块坑位表 + 主任务评估书

---

# 第 0 部分：给所有人看的共同前提（必读）

## 0.1 方案一句话

把 `synthesis/` 的 151 个文件按**实测依赖层**归进 4 个 CMake target，**第一轮不搬任何文件、不改任何源码**，只改 `CMakeLists.txt` 的归属。

```
errasynth_engine   ← 总装    modules(44) + effects_engine(4) + synth_engine(2)
errasynth_dsp      ← 算法件  producers(5) + modulators(10) + filters(35) + effects(12)
errasynth_data     ← 数据件  lookups(6) + utilities(10)
errasynth_core     ← 底座    framework(23)
```

## 0.2 三条铁律（违反任一条，完整性就没了）

| # | 铁律 | 为什么 |
|---|---|---|
| **1** | **第一轮只改 `CMakeLists.txt`，不搬文件、不改源码** | 二进制行为不变 ⇒ 完整性自动成立；回滚 = 改回 CMake |
| **2** | **验收看 4 个数字，不看编译是否通过** | 参数名是运行时字符串拼接，搬错名字**编译器不报错**，只是旋钮变死 |
| **3** | **任何碰 `D:/vital` 的改动必须串行** | `D:/vital` 是全局单例，A 改了 B 会全量重编；且装机是 3 处全局 |

## 0.3 四个验收数字（拆前必须先跑一次存基线）

```bash
# 在工作区根 C:\Users\weixi\WorkBuddy\2026-09-24-09-08-58
python tools/param_coverage.py
# 期望：engine control set 808 / named by layouts 319 /
#       panel on/off switches 16 / modulation matrix 320 / DRAWN IN 'MORE' 153
```

拆完后**这四个数字必须逐个完全相同**。任何一个变了 = 参数丢了或重了。

## 0.4 构建与验收命令（固定套路）

```bash
# 构建（必须在工作区根，用 PowerShell 工具，run_in_background=true）
_build.ps1
# 判据：tail -1 _build.txt 含 exit=0，且无 "error C" / "error LNK"，且有 "[N/N] Linking"

# 装机（必须在仓库根）
cd /c/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth
./sync-build.sh          # 内部先 taskkill //IM ErraSynth.exe //F

# 功能回归（fxp 22 项）
python _fxp_save_test.py
```

## 0.5 ★★ 已发现的地雷（拆之前必须处理）

### 🔴 地雷 1：`sound_engine` 有两份，其中一份是死代码

```
synthesis/effects_engine/sound_engine.{h,cpp}   384 行  ← ★ 真正被编译的这个
synthesis/synth_engine/sound_engine.{h,cpp}     407 行  ← 死代码，从未被编译
```

**证据链（三步实证）：**

1. `unity_build/synthesis.cpp:81` 写着 `#include "sound_engine.cpp"` —— 但 `unity_build/` 目录下**并没有这个文件**
2. ⇒ 编译器按 include path 找 → CMake `foreach(GLOB VITAL_SYNTH_DIRS)` 按**字典序**加路径，`effects_engine`(索引1) 排在 `synth_engine`(索引8) 前面
3. ⇒ **命中的永远是 `effects_engine/sound_engine.cpp`**

**旁证**：`effects_engine/sound_engine.cpp` 里有 **2 处** `OpenSynth fork patch` 注释（因为按文件编译时缺 include，fork 时手工补过）；`synth_engine` 版只有 1 处。

**★ 为什么这是地雷而不是小事：**
- 两份**内容不同**（384 vs 407 行），`synth_engine` 版多出 `SynthVoiceHandler` 相关代码
- 全工程 14 个文件写 `#include "sound_engine.h"` —— **谁解析到哪一份，取决于 include path 顺序**
- **拆 target 时如果按目录直觉把 `synth_engine/` 放进 `errasynth_engine`，可能改变 include 顺序，静默切换实现** ⇒ 音频行为可能变，而编译器一句话都不说

**⇒ 处置建议：拆之前先确认 `synth_engine/` 是否可删。**（需用户判断：它可能是上游 vital 的遗留目录，也可能是 fork 时误拷）

### 🟡 地雷 2：唯一的环

```
framework -> utilities   （反向边只有 1 条）
精确定位：framework/synth_module.cpp:20-21
    #include "smooth_value.h"
    #include "value_switch.h"
```
**只在 `.cpp` 层，头文件层是干净的** ⇒ 不破环也能拆 target。要破环就把这两个头移进 `framework/`。

### 🟢 已核实无风险的点

| 检查 | 结果 |
|---|---|
| synthesis 内跨族同名头 | **仅 sound_engine 那一对**（= 地雷 1） |
| synthesis ∩ interface 同名 | **无** |
| synthesis ∩ common 同名 | **无** |
| synthesis 向上依赖 | **0 次** |
| `juce::` 类型引用 | **0 处** |

---

# 第 1 部分：四个 Target 的职能书

---

## Target 1 · `errasynth_core` —— 底座

### 职能
提供"一切声音单元"的共同抽象：时间、线程、路由、状态克隆、值传递。**它是整个引擎的地基，所有其他 target 都依赖它。**

### 内容
| 族 | 文件 | 行数 | 关键文件 |
|---|---|---|---|
| `framework/` | 15 .h + 8 .cpp | 7,316 | `processor`(322) · `processor_router`(113) · `synth_module`(137) · `voice_handler`(491) · `utils`(encodeOrderToFloat) · `poly_values` · `operators` · `feedback` · `value` · `matrix` · `futures` |

### ★ 被依赖度：125 次（第二名 filters 只有 20）
**⇒ 这是全工程第一风险点。改它 = 全部重验。**

### 核心机制（新人必须懂的 3 件事）
1. **`Processor` 是一切的根类**：纯虚 `clone()` + `process(int)`。`force_inline` 到处都是（性能关键）
2. **`hasState()` 决定克隆粒度**：`true` → 每声部克隆；`false` → 共享。默认 `true`，只有 `operators.h` 里 4 处覆写
3. **`voice_router_` vs `global_router_`**：`isPolyphonic()` 的唯一判据是 `processor == &voice_router_`（不是类型）

### 坑位表
| # | 坑 | 等级 | 说明 |
|---|---|---|---|
| 1 | `kMaxOrderLength = 10` 在这里（`utils.h:30`） | 🔴 | ★ 效果链天花板，加第 11 个效果要改这里 + `synth_constants.h` + `load_save.cpp` 迁移 |
| 2 | `encodeOrderToFloat` 是 Lehmer code | 🔴 | `10!-1=3,628,799` 刚好装满 float 24 位尾数；11! 装不下 |
| 3 | 反向依赖 `utilities/`（2 行） | 🟡 | `synth_module.cpp:20-21` |
| 4 | `voice_handler.cpp:25` `kParallelVoices = poly_float::kSize/2` | 🟡 | SIMD 宽度影响声部编组，**别硬编码 2** |
| 5 | `poly_values.h` 的 `#elif (MSVC 不定义 __SSE2__)` | 🟡 | CMake 里靠 `__SSE2__=1` 强定义（已在 `CMakeLists.txt:127`） |

### 禁止事项
- ❌ 不许为了"减少依赖"重构 `Processor` 接口 —— 125 个调用点全部要重验
- ❌ 不许改 `kMaxOrderLength`（要改必须先写迁移）

---

## Target 2 · `errasynth_data` —— 数据与工具件

### 职能
提供"数据容器"和"通用处理器件"。**不参与算法，被上层复用。**

### 内容
| 族 | 文件 | 行数 | 关键文件 |
|---|---|---|---|
| `lookups/` | 4 .h + 2 .cpp | 814 | `wavetable` · `wave_frame` · `lookup_table` · `memory` |
| `utilities/` | 5 .h + 5 .cpp | 587 | `smooth_value` · `value_switch` · `portamento_slope` · `legato_filter` · `peak_meter` |

### 坑位表
| # | 坑 | 等级 | 说明 |
|---|---|---|---|
| 1 | **`utils.h`/`futils.h`/`poly_utils.h`/`matrix.h` 不属于这一层** | 🔴 | ★ 它们在 `framework/`。我第一次解析时误判，凭空造出一个环。**别按名字归族** |
| 2 | `wavetable.h` include 了 `JuceHeader.h` 但**零 juce 符号** | 🟢 | 历史惯性，删掉即可（`save` 到 target 层可选） |
| 3 | `utilities/` 只有 3 个是真"工具" | 🟡 | `smooth_value` + `value_switch` 建议移进 `framework/` 破环 |
| 4 | `wavetable` 用 `std::thread/atomic` | 🟢 | 全内核仅 2 个文件用线程 |

### 特殊注意
**这一层是唯一"可选搬迁"的一层** —— 若要做第 0 部分的破环动作，改的就是这里（搬 2 个 .h）。

---

## Target 3 · `errasynth_dsp` —— 算法件 ★ 核心价值层

### 职能
**实现全部声音算法。这一层就是"vital 的功能"本身。**
★ **四族互相零依赖** ⇒ 拆完后可以**四条线并行开发**。

### 内容
| 族 | 文件 | 行数 | 关键文件 |
|---|---|---|---|
| `producers/` | 3 .h + 2 .cpp | **3,011** | `synth_oscillator`(321) · `sample_source`(172) · `spectral_morph`(478) |
| `modulators/` | 5 .h + 5 .cpp | 1,448 | `envelope` · `synth_lfo` · `random_lfo` · `line_map` · `trigger_random` |
| `filters/` | 18 .h + 17 .cpp | **4,250** | `synth_filter` · `comb_filter` · `formant_filter` · 多模型（数字/模拟/梯形/dirty/二极管/sallen-key） |
| `effects/` | 6 .h + 6 .cpp | 2,579 | `compressor` · `delay` · `distortion` · `phaser` · `reverb` · `frequency_shifter` |

### ★ 这一层的并行边界（实测）
```
filters   -> framework:32  lookups:3
producers -> framework:7   lookups:4
modulators-> framework:15
effects   -> framework:14  filters:5  lookups:5
```
**只有 `effects` 依赖 `filters`（5 次）**，其余三族**只依赖下面两层，互相零依赖**。
⇒ **可行并行组合**：`filters ∥ producers ∥ modulators`（三条独立线）；`effects` 要等 `filters`。

### 坑位表（按族）

**`producers/`（你的 OSC 列拓展就在这）**
| # | 坑 | 等级 |
|---|---|---|
| 1 | `synth_oscillator.h` 依赖 `spectral_morph.h` + `wavetable.h` + `wave_frame.h` | 🟡 |
| 2 | 振荡器用 `fourier_transform.h` + `matrix.h`（都是 framework 的） | 🟡 |
| 3 | ★ 参数名在 `modules/producers_module.cpp` 拼，**不在这里** | 🔴 |

**`filters/`（文件最多，35 个）**
| # | 坑 | 等级 |
|---|---|---|
| 1 | 多滤波器模型在**一个 `synth_filter.h` 里**（switch 分支），不是每个模型一个文件 | 🟠 |
| 2 | 全族 include `framework` 32 次 —— **耦合度仅次于 modules** | 🟠 |
| 3 | `filters` 被 `effects` 依赖 5 次（`effects` 里也用了滤波） | 🟡 |

**`effects/`（加第 11 个效果涉及这族）**
| # | 坑 | 等级 |
|---|---|---|
| 1 | ★ 引擎里只有 **6 个算法文件**，但效果链有 **10 个槽位** | 🔴 |
| 2 | 缺的 4 个（chorus/flanger/equalizer/filter_fx）在 `modules/*_module.cpp` 里用既有算法拼 | 🔴 |
| 3 | ★ 加第 11 个效果必须改 `framework/utils.h` 的 `kMaxOrderLength` | 🔴 |

**`modulators/`**
| # | 坑 | 等级 |
|---|---|---|
| 1 | `synth_lfo` 支持 LFO 8 个实例，参数名带 `_N` 后缀 | 🟡 |
| 2 | `envelope` 6 个 / `random_lfo` 4 个 —— 数量在 `synth_constants.h` | 🟡 |

---

## Target 4 · `errasynth_engine` —— 总装层

### 职能
**把算法件"接线"成一台合成器。** 这是唯一知道"vital 长什么样"的一层：
- 哪个振荡器接哪个滤波器
- 效果链的顺序
- 声部怎么分配
- 参数名怎么注册

### 内容
| 族 | 文件 | 行数 | 关键文件 |
|---|---|---|---|
| `modules/` | 22 .h + 22 .cpp | 4,260 | ★ `producers_module`(路由表) · ★ `reorderable_effect_chain` · `filters_module` · `oscillator_module` · `synth_voice_handler` |
| `effects_engine/` | 2 .h + 2 .cpp | 924 | ★ `sound_engine`（真正被编译的那份）· `effects_modulation_handler` |
| `synth_engine/` | 1 .h + 1 .cpp | 527 | ★ **死代码**（见地雷 1） |

### ★★ 这是全工程最危险的一层

**为什么：参数名是运行时字符串拼接的。**

```cpp
// modules/producers_module.cpp  ProducersModule::init()
oscillator_destinations_[i] = createBaseControl("osc_" + number + "_destination");
sample_destination_  = createBaseControl("sample_destination");
```

**⇒ 拼错一个字母，编译器不报错，宿主里那个参数直接消失**（或掉进 MORE 兜底组）。

**与 ErraSynth 侧的对应关系：**
- 这里 `createBaseControl("osc_1_destination")` ←→ `PluginProcessor.cpp:106-133` 的 `ValueBridge` 注册
- 名字对不上 → `if (control == controls.end()) continue;` **静默跳过**
- 这正是"22 个幽灵参数"的成因

### 坑位表
| # | 坑 | 等级 | 说明 |
|---|---|---|---|
| 1 | `producers_module.cpp` 的 `osc_N_destination` 路由表 | 🔴 | 唯一的 OSC 路由定义处（`sample_destination` 同处） |
| 2 | `reorderable_effect_chain` + `kMaxOrderLength=10` | 🔴 | 效果链顺序的编码中心 |
| 3 | `sound_engine` 有两份（地雷 1） | 🔴 | **拆这个 target 时必须先决定删哪份** |
| 4 | `modules/` 有 22 个模块，**每个都靠字符串名接线** | 🔴 | 搬迁后必须用 `param_coverage.py` 全量比对 |
| 5 | `synth_voice_handler.cpp` 由 `unity_build/synthesis.cpp:82` 编译 | 🟠 | 它属于 `modules/`，但被 unity 文件显式列出 |
| 6 | `modules` 依赖 6 个族（farmework 26 / effects 11 / filters 11 / lookups 6 / modulators 7 / producers 3 / utilities 2） | 🟠 | **它是唯一的"胶水层"，无法再拆** |

### 禁止事项
- ❌ 不许把 `modules/` 再往下拆（它天然是胶水层）
- ❌ 不许在没跑覆盖率比对的情况下改任何参数名字符串

---

# 第 2 部分：主任务（评估与协调）

## ★ 是的，应该有。建议叫 `T0 · 拆分总控`

### 为什么必须有

四个 target 任务**不能并行开工**，原因三条（都不是"慢"，是会互相破坏）：

1. **都改同一个文件** `CMakeLists.txt` ⇒ 文件级冲突
2. **有依赖顺序** ⇒ core → data → dsp → engine，反过来拆会编译不过（找不到头）
3. **验收数字是全局的** ⇒ 四个人同时改，覆盖率数字变化**无法归因给谁**

### T0 的职能（5 项）

| # | 职能 | 产出 |
|---|---|---|
| 1 | **存基线** | 4 个覆盖率数字 + 22 项 fxp 结果 + 一个"拆前"装机 exe |
| 2 | **定顺序** | 排定 4 个 target 的施工顺序 + 每步的验收关卡 |
| 3 | **守验收口** | 每步完成后跑 `param_coverage.py` + `_fxp_save_test.py`，数字比对 |
| 4 | **决策地雷** | 决定 `synth_engine/` 删不删、环破不破 |
| 5 | **归属仲裁** | 有歧义的文件（如 `synth_module.cpp` 那个反向 include）由 T0 裁定放哪层 |

### ★ T0 的第一个任务（必须先做）

**处置地雷 1：`synth_engine/` 死代码**

| 选项 | 做法 | 代价 | 建议 |
|---|---|---|---|
| **A** | 先不动，拆 target 时**把 `synth_engine/` 排除在 GLOB 外** | 低 | ★ 推荐（观察一轮再删） |
| **B** | 直接删掉 `synth_engine/` 目录 | 中 | 需确认非上游 vital 原有目录 |
| **C** | 保持现状（两份都编） | 高 | ✗ 会引入不确定性 |

**判据**：拆完后 `param_coverage.py` 四个数字不变 + `_fxp_save_test.py` 22 项 PASS + **装机版能正常发声**。

### T0 建议的施工顺序

```
T0  存基线（4 数字 + 22 项 + 拆前 exe）           ← 先做，所有人等这个
    处置 synth_engine/ 死代码（建议选 A）
    │
T1  errasynth_core      = framework/             ← 先拆，因为被依赖最多
    │  验收：exit=0 + [N/N] Linking + 4 数字不变
    │
T2  errasynth_data      = lookups/ + utilities/  ← 可含破环动作（可选）
    │  验收：同上
    │
T3  errasynth_dsp       = 四族算法件             ← 拆完这里，四条并行线才成立
    │  验收：同上 + 听感抽查（能出声）
    │
T4  errasynth_engine    = modules/ + effects_engine/
    验收：同上 + 完整功能回归（fxp 22 项 + AI 工具 + 控制口）
```

**每步都是"改 CMake → 构建 → 4 个数字比对 → 装机 → 出声"**，任何一步数字变了就回滚这一步。

### T0 的验收清单（可直接抄）

```markdown
## 拆分第 N 步验收
- [ ] `_build.txt` 末行 = exit=0
- [ ] 无 "error C" / "error LNK"
- [ ] 有 "[N/N] Linking"
- [ ] param_coverage.py: 808 / 319 / 16 / 320 / 153  ← 逐个比对
- [ ] _fxp_save_test.py: 22 项 PASS
- [ ] sync-build.sh 装机成功（3 处）
- [ ] 手动：打开 ErraSynth，能出声，4 个页签都能开
- [ ] 产物大小变化 < 1%
```

---

# 第 3 部分：并行开发指引（拆完之后）

## 拆完后的四大并行线（这是拆分的真正收益）

| 线路 | 可碰的文件 | 不能碰 |
|---|---|---|
| **线 A · UI** | `Source/ui/*` · `Source/ErraSynthEditor.cpp` | 内核任何文件 |
| **线 B · 算法** | `synthesis/producers/` `filters/` `modulators/` `effects/` | `framework/` |
| **线 C · 接线** | `synthesis/modules/` | 参数名（改了要同步参数表） |
| **线 D · 格式转换** | `Source/Fxp*.h` `Source/Serum2*.h` | 引擎 |

## 仍然必须串行的事

| 动作 | 为什么 |
|---|---|
| 改 `framework/` | 被依赖 125 次 ⇒ 全量重编 + 全量重验 |
| 改 `D:/vital` 任何源文件 | 全局单例；且装机 3 处 |
| 改 `CMakeLists.txt` | 单一文件 |
| 加第 11 个效果 | 同时碰 `framework/utils.h` + `synth_constants.h` + `load_save.cpp` + ErraSynth 侧 |
| `sync-build.sh` 装机 | 3 处全局目标 |

## 三类全局雷（拆完依然存在）

1. **`D:/vital` 是全局单例** —— A 改引擎，B 被迫全量重编
2. **装机是 3 处 + 7 个全局目标** —— A 装机后 B 测到的是 A 的二进制
3. **控制口端口按 pid 绑定** —— 多实例同时跑会串线（客户端必须 `osx.connect(pid=...)` 显式选实例）

---

# 第 4 部分：待用户决策清单

| # | 问题 | 选项 | 我的建议 |
|---|---|---|---|
| 1 | `synth_engine/` 死代码怎么处置 | A 先排除 GLOB / B 直接删 / C 保持 | **A**（观察一轮） |
| 2 | 要不要破 `framework↔utilities` 那个环 | 破（搬 2 个 .h）/ 不破 | **不破**（头文件层干净，不破也能拆） |
| 3 | 要不要同时做"重新实现" | 是（指定哪个模块）/ 否 | **否**，先只搬，重新实现留到第 2 轮 |
| 4 | T0 由谁做 | 你 / 我 / 其他人 | 建议**你**（只有你能拍地雷决策） |
| 5 | 施工顺序认可吗 | core→data→dsp→engine | **认可**（按被依赖度从多到少） |

---

*本包全部数字来自 `D:/vital/src/synthesis/` 151 文件的实 include 解析与源码核对。*
*含 1 个新发现的地雷（`sound_engine` 死代码），其证据链在 0.5 节。*
*本轮**未修改任何代码、未运行构建**。*
