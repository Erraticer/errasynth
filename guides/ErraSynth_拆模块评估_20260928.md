# ErraSynth 重构拆模块 · 评估
> 📌 文档标注 · 适用任务：ErraSynth·Forge 主读；模块拆分与并行可行性

> 日期：2026-09-28
> 用户三条约束：**① 要拆模块开发 ② 要开源 ③ 不要漏掉 vital 的功能**
> 方法：只读核查 + 跑 `tools/param_coverage.py`（这是项目自带的覆盖率工具）
> 结论：**三条约束里，第 ③ 条已经解决了（有完备的兜底机制），真正的工作量在第 ① 条。**

---

## 0. 结论速览

| 约束 | 判定 | 依据 |
|---|---|---|
| ③ **不漏 vital 功能** | ✅ **架构上已经保证了** | `buildPages()` 的 `claimed` 集合 + MORE 兜底 ⇒ **不可能漏** |
| ② **开源** | ✅ GPLv3 正确 | 见 `ErraSynth_开源发布就绪度_20260928.md` |
| ① **拆模块** | ⚠️ **可拆，但要按"宽重构"排** | 见下文 |

> **一句话**：`filter_1_on` 那个坑、`MORE` 那些参数、`vital` 的功能覆盖 —— 这些**都不是靠拆模块解决的**，而是靠一个**已有的兜底设计**。**拆模块是为了开发速度和并行，不是为了功能完整性。**

---

## 1. ★ 先回答最要紧的：会不会漏 vital 的功能？

**不会。而且这不是"要小心"，是"机制上做不到"。**

### 机制：`claim` 集合 + MORE 兜底

`ErraSynthEditor.cpp:1719-1727`：

```cpp
void ErraSynthEditor::buildPages()
{
    std::set<std::string> claimed;
    auto claim = [&claimed] (const osui::Layout& layout)
    {
        for (const auto& group : layout)
            for (const auto& name : group.params)
                claimed.insert (name);
    };
    ...
```

逻辑是：

```
引擎参数表（全量）
      ↓
各布局通过 claim() 认领自己负责的名字
      ↓
【没被认领的】→ 自动落进最后一页的 MORE 组
```

`ParamPanel.h` 的注释写得极清楚：

> "Anything the layouts do not name still gets a cell, in a trailing **MORE** group, **so a layout change can never lose a control.**"

> ★ **这是"默认可见"（default-visible）设计**：
> 新加一个控件而忘了把它放进任何布局 → **它自动出现在 MORE**，不会消失。
> **要漏掉一个 vital 功能，你必须主动做一件事，而不是忘记做一件事。**

### 实测数字（`tools/param_coverage.py`）

```
engine control set      808      ← 引擎参数表全量
named by layouts        319      ← 已认领
panel on/off switches    16      ← 模块开关
modulation matrix       320      ← 调制矩阵
----
DRAWN IN 'MORE'         153
```

`MORE` 里的 153 个，按族分布：

| 族 | 数量 | 典型 |
|---|---:|---|
| **filter** | **57** | `filter_1_cutoff` / `filter_2_*` / `filter_fx_*`（含 formant ×5、输入路由 ×4） |
| **osc** | **78** | `osc_N_level` / `_pan` / `_tune` / `_unison_*` / `_distortion_*` / `_spectral_morph_*` |
| sample | 9 | `sample_level` / `_loop` / `_bounce` … |
| sub | 8 | `sub_on` / `_level` / `_waveform` … |
| compressor | 1 | `compressor_low_band_unused` |

> **注意**：这 153 个**不是"漏了"**，是"**还没被安排到好看的布局里**"。
> 它们在 MORE 组里**可见、可调、可自动化**。这就是兜底的作用。

### ★ 但这个工具自己声明了一个 20 个的误差

`param_coverage.py` 文档里主动坦白：

> "The engine's parameter **table** is not its **control map**. Measured on 0.4.0: the table holds **807** names and a running engine has **785** controls... **twenty of the twenty-one names below are never created**, so the group they would land in is empty on screen and the report says otherwise."

**这解释了我上轮说的"幽灵参数"**：

| 数字 | 含义 |
|---:|---|
| **808** | 离线工具数的表条目（工具自己说 807，差 1 是版本差异） |
| **785** | 运行期真实 control 数 |
| **772** | 实际注册进宿主的（`README.md:14`） |

**⇒ 离线报告会虚高约 20 个。** 要拿准数，必须跑 `--live`（需要插件开着）。

> **对拆模块的意义**：**别信离线数字**。任何"我们覆盖了多少参数"的结论，**必须 `--live` 核实**。

---

## 2. 三条约束的**真实冲突**（这是评估的核心）

用户的三条约束并不矛盾，但**优先级需要澄清**：

```
③ 不漏 vital 功能   →  已由 MORE 兜底保证     →  拆模块时要【保护】它，不是靠它
② 开源              →  GPLv3，文本工作 P0      →  与拆模块正交，可并行
① 拆模块            →  真正的工作量            →  目标是【开发速度 + 并行】，不是完整性
```

**关键判断**：

> **拆模块不会让 MORE 变小。** MORE 里那 153 个是**布局工作**（把参数安排到好看的组里），
> 不是**架构工作**。拆完 `AiPage.h` 之后，MORE 还是 153 个。

**所以两条线要分开推进**：

| 线 | 内容 | 谁来 |
|---|---|---|
| **架构线** | 拆文件、清测试垃圾、建 `CONTEXT.md` | 我（本轮讨论） |
| **覆盖线** | 把 MORE 里的 153 个安排进布局 | 独立任务，与拆分并行不冲突 |

---

## 3. 拆模块评估：三个大拆点

### 3.1 `ControlServer.cpp`（1,751 行 / 20 条命令）—— **建议第一刀**

| 项 | 判定 |
|---|---|
| **命令族** | 7 族（Param / Mod / Preset / Render / Gen / Info） |
| **共享状态** | **零** —— `set` 不需要知道 `analyze` 存在 |
| **接缝** | 天然存在（`cmd == "..."` 分派表） |
| **风险** | 🟢 **低** —— 边界已存在，只是没写下来 |
| **阻塞** | 无，可立即开始 |

**★ 但它是"宽重构"**（按 Matt Pocock 的判据）：

> 一次机械改动（把命令分派表拆开），爆炸半径 = 所有命令，**没有任何垂直切片能保持绿**。

**⇒ 必须走 `expand → migrate → contract`**：

```
1. expand    ：新文件 control/*.cpp 加进去，旧分派器【转发】给它们（两者并存，全绿）
2. migrate   ：按命令族分批搬（每族一个 ticket，批与批之间保持绿）
3. contract  ：删掉旧分派器里的转发
```

**★ 必须保留的一件事**（memory 里的既定事实）：

```
analyze / render 在分派表里【出现两次】（1098 行与 1615 行）
```

这是**分派顺序依赖**。拆的时候如果打乱顺序 ⇒ **命令影子覆盖**。必须逐字保留。

### 3.2 `ui/AiPage.h`（1,678 行 / 5 种职责）—— **建议第二刀**

| 项 | 判定 |
|---|---|
| **竖切** | 4 条（AiLog / AiSettingsStrip / AiToolRegistry / GenerationGate） |
| **接缝** | 已存在！`generate_sample` **已经**交给 `ControlServer::dispatchLocal` |
| **风险** | 🟡 中 —— 有 4 套绿测试接住（`_ai_fold_test` 21/21 / `_gen_test` 22/22 / `_gen_gate_test` 14/14 / `_gen_real_test` 15/15） |
| **阻塞** | 无 |

**★ 用删除测试复核后的诚实结论**：

| 层 | 能否独立测试 | 说明 |
|---|---|---|
| 同意闸门 | ✅ | `_gen_gate_test` 走接口 |
| 音频服务方言 | ✅ | `_mock_llm.py` 是真 adapter |
| **采样装载** | ⚠️ **降级** | `_gen_audible_test` 只验**名字存在**，验不了行为 |
| **AI 页绘制** | ⚠️ **降级** | `_ai_fold_test` 测**折叠**，不是绘制 |

> 按"**1 个 adapter = 假 seam，2 个 = 真 seam**"：第四层现在只有一个 adapter（真 UI）⇒ **假 seam**。
> 拆它**有价值（解除并行冲突）**，但**别指望拆完就能独立测试**。

### 3.3 `ui/Visualisers.h`（3,268 行 / 15 个类）—— **建议第三刀**

| 项 | 判定 |
|---|---|
| **拆法** | 7 个视图文件 |
| **风险** | 🟢 低 —— **唯一"按功能拆"接近成立**的地方（view 之间低耦合） |
| **注意** | `WaveView` 一个就 843 行，单拆仍超标 |
| **阻塞** | 无 |

### 3.4 其余小拆点

| # | 对象 | 拆法 | 优先级 |
|---|---|---|---|
| 4 | `ui/ErraSynthEditor.cpp`（2,139） | 页签装配 / SETUP 覆盖层 / REPORT | **P1** ★ 解除并行冲突的关键 |
| 5 | `_dock_test.py`（408） | 基础设施下沉 `_dock_lib.py` | P1 |
| 6 | `ui/ModuleTrain.h`（1,474） | 主行/次行/名条 | P2 |
| 7 | `PluginProcessor.cpp`（1,568） | 参数桥 vs 引擎桥 | P2 |

> **★ 拆 3.4 的 #4 不减少重编**（所有 `.h` 仍汇到它），但**让并行开发不冲突**。
> 这正是"多任务分区开发"的**前提**。

---

## 4. ★ 并行可行性评估（回答"多任务分区开发"）

### 三类雷（全局单例，实证过）

| 雷 | 症状 | 影响 |
|---|---|---|
| **① `D:/vital` 全局单例** | A 改引擎 ⇒ **B 也全量重编** | 碰引擎的任务**必须串行** |
| **② 装机是全局的** | A 装机后 **B 测到 A 的二进制** | 每个任务要**独立的构建产物路径** |
| **③ 控制口端口实例绑定** | `_trace.resolve` 静默回退读别进程 trace | 每任务必须**按 pid 选实例**（memory 坑 27） |

### 可安全并行的组合

| 组合 | 为什么不冲突 |
|---|---|
| **拆 ControlServer** ∥ **拆 AiPage** | 文件不重叠、测试不重叠 ✅ |
| **架构线** ∥ **覆盖线（MORE 153 个）** | 前者改 `.cpp`/`.h` 结构，后者改 `PanelLayouts.h` 布局 ⚠️ **有冲突** |

> ⚠️ **注意**：**覆盖线改的是 `PanelLayouts.h`**，而拆 `ErraSynthEditor.cpp` 也可能碰它 ⇒ **这两条要分批**。

**⇒ 并行度结论**：

```
能并行：拆 ControlServer  ∥  拆 AiPage          （2 路安全）
       拆 Visualisers    ∥  清 42 个垃圾脚本     （2 路安全）
必须串行：任何碰 D:/vital 的任务
不能同时：拆分 ErraSynthEditor  ∥  改 PanelLayouts 布局
```

---

## 5. 建议的推进顺序

```
阶段 A（P0，文本，零代码风险，与拆分正交）
  ├─ 加 LICENSE（GPLv3 全文）
  ├─ README 补版权声明 + 修过时 Status 段
  ├─ README 说明 VST2 需自备 SDK
  └─ 改名（17 文件，保留 patches 标记串）
        │
阶段 B（P1，架构，可 2 路并行）
  ├─ [路 1] 拆 ControlServer.cpp（expand→migrate→contract，7 族）
  └─ [路 2] 拆 AiPage.h（4 竖切）
        │
阶段 C（P1/P2）
  ├─ 拆 Visualisers.h（7 视图）
  ├─ 拆 _dock_test.py + 清 42 垃圾
  └─ 拆 ErraSynthEditor.cpp（解除并行冲突）
        │
阶段 D（独立线，与 B/C 并行但有 PanelLayouts 冲突）
  └─ 把 MORE 的 153 个安排进布局（按族：osc 78 / filter 57 / sample 9 / sub 8）
```

---

## 6. 拆模块前的**前置件**（不能跳）

按 Matt Pocock 的方法论，这些技能全部**依赖 `CONTEXT.md` 和 ADR 存在**，否则退化成通用建议：

| 前置件 | 内容 | 为什么必须先有 |
|---|---|---|
| **`CONTEXT.md`** | 术语表：**幽灵参数**（808/785/772 三个数）/ **published rect** / **fold gate** / **consent gate** / **MORE 兜底** | 拆分后新文件需要共同的词 |
| **ADR** | ① 为什么引擎外置不 vendor ② 为什么 `analyze`/`render` 被禁 ③ 为什么 MORE 是默认可见 | 防止拆完后有人"顺手优化"掉这些设计 |

> ★ **`MORE` 兜底应该写进 ADR** —— 因为它是**反直觉的**：
> 新人看到 153 个参数挤在 MORE 里，第一反应是"这是 bug，我来清理"。
> **ADR 要告诉未来的维护者：这是故意的，是"永不丢控件"的保险。**

---

## 7. 风险评估汇总

| 风险 | 等级 | 缓解 |
|---|---|---|
| 分派顺序依赖（`analyze`/`render` 两次） | 🔴 **高** | 逐字保留顺序，加回归测试 |
| 拆完 MORE 变大（误以为漏了） | 🟡 中 | **预期管理**：MORE 是布局问题不是架构问题 |
| 离线数字误导（虚高 20） | 🟡 中 | 所有覆盖率结论必须 `--live` |
| 装机全局导致测试串台 | 🟡 中 | 每任务独立产物路径 + 按 pid 选实例 |
| `D:/vital` 被误改 | 🔴 **高** | 已有 tar 快照；改前确认；改后同步回补丁 |
| UI 层 header-only 引发大重编 | 🟢 低 | 已知代价，接受 |

---

## 8. 一句话回答你的问题

> **可以拆，但要注意三件事**：
>
> **① "不漏 vital 功能"这件事已经解决了** —— `buildPages()` 的 `claim` + MORE 兜底是**机制保证**，
> 不是靠小心。拆模块**不会也不该**改变这个机制。
>
> **② 拆模块的目标是"开发速度 + 并行"，不是"功能完整性"** —— 这两件事要分开推。
> MORE 里那 153 个是**布局工作**，拆完还是 153 个。
>
> **③ 第一刀砍 `ControlServer.cpp`**（7 命令族零共享状态，边界已存在），
> 但它是**宽重构**，必须走 `expand → migrate → contract`，
> 且**必须逐字保留 `analyze`/`render` 的两次分派顺序**。

---

*本报告为只读评估产物，未改动任何源文件。*
