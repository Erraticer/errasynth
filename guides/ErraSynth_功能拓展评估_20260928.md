# ErraSynth 功能拓展 × 拆模块 · 评估（修正版）
> 📌 文档标注 · 适用任务：ErraSynth·Muse / Forge 参考；三个拓展面成本分析

> 日期：2026-09-28
> 用户澄清：**"因为我功能要做拓展，所以算是功能完整性的保证，在对应的小功能上做拓展"**
> 方法：只读核查源码里的**注册表结构**
> 结论：**拆模块的真正理由成立，而且比"开发速度"更硬 —— 是"拓展能力"。**
> 但评估结果与上轮不同：**拓展点已经存在，拆模块要做的是【保护并放大】它们。**

---

## 0. 我上轮判断错在哪

| 上轮我说的 | 修正 |
|---|---|
| "拆模块的目标是开发速度+并行，**不是**功能完整性" | ❌ **说反了**。你的目标是**拓展**，而拓展**需要**接缝 ⇒ 拆模块**正是为完整性服务** |
| "MORE 兜底保证了不漏，所以完整性已解决" | ⚠️ **只对一半**。`MORE` 保证**不丢**（可见），但**不保证"可拓展"** |

**关键区分**：

```
MORE 兜底   →  【不丢】—— 已有控件一定可见            ← 完整性的一半
接缝/注册表 →  【可加】—— 新增功能有地方挂            ← 完整性的另一半 ★你要的
```

> **你要的不是"别弄丢 vital 的功能"，是"在对应的小功能上继续加东西"。**
> 这两件事需要不同的机制。**前者已有（MORE），后者需要接缝。**

---

## 1. ★ 好消息：你的拓展点**已经是声明式注册表**

我把三个主要拓展面都查了 —— **结构都已经存在**，不用发明：

### ① 效果链：`PedalSpec` 注册表（`FxPedals.h:80-93`）

```cpp
struct PedalSpec
{
    const char* title;              // 显示名，如 "DIST"
    const char* vitalName;          // 引擎名，如 "distortion"
    const char* prefix;             // 参数前缀，如 "distortion_"
    Accent accent;                  // 配色
    Layout (*layout)();             // 布局函数指针 ★
    bool onOscPage;                 // FILTER FX 在 OSC 页编辑
    std::vector<const char*> face;  // 未选中时显示的 2×2
};

inline const std::vector<PedalSpec>& pedalSpecs()
{
    static const std::vector<PedalSpec> specs = {
        { "DIST",  "distortion", "distortion_", kAccentDistort, distortionLayout, false, {...} },
        { "CHOR",  "chorus",     "chorus_",     kAccentFx,      chorusLayout,     false, {...} },
        ...
    };
    return specs;
}
```

> ★ **这就是"在对应的小功能上做拓展"的入口**：
> **加一个效果 = 在 `specs` 里加一行 + 写一个 `Layout` 函数。** 其余全自动。

### ② OSC 页列车：`ColumnSpec`（`PanelLayouts.h:106-122`）

```cpp
struct ColumnSpec
{
    juce::String title;
    std::string onParam;
    std::vector<std::string> primary;          // 固定旋钮行
    std::vector<SecondarySpec> secondary;      // chip 切换的次行
    std::vector<std::pair<juce::String, std::string>> inputToggles;
    std::vector<std::pair<juce::String, std::string>> tabs;   // 双 tab（FILTER 1/2 用）
};
```

> **加一个声源列 = 加一个 `ColumnSpec`**。`ModuleTrain.h` 消费它。

### ③ AI 工具：`tool(...)` 声明（`AiPage.h:643+`）

```cpp
tools_ = Json::array ({
    tool ("list", "List controls matching a prefix...", Json{...}),
    tool ("set",  "Write one control...",              Json{...}, Json{"name"}),
    ...
});
```

> **加一个 AI 能力 = 加一个 `tool(...)` + 在 `executeTool` 里加一个分支。**

**⇒ 三个拓展面都有注册表。这说明你之前的架构判断是对的 —— 已经把可拓展性设计进去了。**

---

## 2. ★ 但有两个**硬天花板**（这才是拆模块要解决的）

### 天花板 1：效果链 **10 个已满，加第 11 个需要新编码**

`SerumTables.h:1373-1378` 的注释是决定性的：

```cpp
// 10! - 1.  effect_chain_order is a Lehmer code over kNumVitalEffects, and
// this constant has to track that count: it was 362879 (9! - 1) while the
// chain held nine effects.  Note the *value* is not just a bigger number,
// it is a different encoding - see the 9 -> 10 migration in vital's
// load_save.cpp.  Also note 10! fits a float's 24-bit mantissa exactly and
// 11! does not, so an eleventh effect needs a new encoding, not a new bound.
```

| 事实 | 数字 |
|---|---|
| 效果链可加数 | **10**（`kNumVitalEffects = 10`） |
| `10! - 1` | 3,628,799 ← **刚好装进 float 的 24 位尾数** |
| `11!` | 39,916,800 ← **超出，装不进** |

**⇒ 想加第 11 个效果，不是"改个上限"，是"换一套编码"。**

`FxPedals.h:33` 也确认了这一点：

> "The order codec below mirrors `vital::utils::encodeOrderToFloat` / `decodeFloatToOrder` **exactly**... **this side has to agree to the bit**."

> ★ **这是"功能拓展"最先撞到的墙。** 而且它是**跨层**的：
> 编码器在 vital（`D:/vital`）· 镜像实现在 `FxPedals.h` · 边界值在 `SerumTables.h` · 迁移在 vital 的 `load_save.cpp`。

### 天花板 2：没有专门的"拓展点"位置

现在加功能，你得知道**改哪几个文件**：

| 加什么 | 要改 |
|---|---|
| 一个新效果 | `SerumTables.h`（参数）+ `PanelLayouts.h`（Layout）+ `FxPedals.h`（specs）+ 补丁（如果引擎没有） |
| 一个新声源列 | `PanelLayouts.h`（ColumnSpec）+ `ModuleTrain.h`（如果需要新控件类型）+ `ErraSynthEditor.cpp`（claim） |
| 一个新 AI 工具 | `AiPage.h`（tool + executeTool 分支） |

**没有一个地方写着"这是拓展点"** ⇒ 新人要读 4 个文件才知道怎么加。

---

## 3. 三个拓展面的**真实成本**（实测）

| 拓展面 | 加一个要动 | 层数 | 风险 |
|---|---|---:|---|
| **FX 效果** | `specs` 一行 + `Layout` 函数 + 参数表 + **可能补丁引擎** | 4 | 🔴 高（10 上限 + 跨 vital 层） |
| **OSC 声源列** | `ColumnSpec` + 可能新控件 + `claim` | 3 | 🟡 中 |
| **AI 工具** | `tool(...)` + `executeTool` 分支 | 1 | 🟢 低 |
| **布局调整**（MORE 153 个） | `PanelLayouts.h` 一处 | 1 | 🟢 低 |

**⇒ 结论：AI 工具和布局调整已经很好拓展。效果链是最难的。**

---

## 4. 拆模块：**修正后的目标**

上轮我说"目标是开发速度"，**现在修正为**：

> **拆模块的目标是：让"加一个新功能"变成"在一个地方加一行"，而不是"在 4 个文件里各改一处"。**

### 按这个目标重排拆点

| 拆点 | 上轮理由 | **修正后理由** | 优先级 |
|---|---|---|---|
| `ControlServer.cpp` | 边界清晰 | 边界清晰 | **P1** |
| `ui/AiPage.h` | 解除并行冲突 | ★ **AI 工具是可拓展面** —— 拆出来才能独立加工具 | **P1** |
| `ui/Visualisers.h` | view 低耦合 | 加新可视化有地方放 | P2 |
| **`ui/ErraSynthEditor.cpp`** | 解除并行冲突 | ★ **`claim` 在这里** —— 拓展声源列必须改这 | **P1** ⬆ |
| **`Source/SerumTables.h`** | 不动（数据表） | ⚠️ **但参数表是拓展面** —— 加效果/参数要改这 | **评估** ⬆ |

> ★ **`ErraSynthEditor.cpp` 的优先级要提升**：它的 `buildPages()` 里有 `claim` 逻辑，
> 而**任何新声源列/新模块都必须在这里认领参数**，否则会掉进 MORE。

---

## 5. 三个拓展场景的**具体路径**（这是你要的"在对应的小功能上拓展"）

### 场景 A：加一个新的 FX 效果（例如 "Bitcrusher"）

**现状需要**：改 4 处，且撞 10 上限。

**评估**：
1. **先确认引擎有没有** —— 若 vital 没有，必须先写 DSP 补丁（碰 `D:/vital`，**必须串行**）
2. **10 上限问题** —— 若已有 10 个启用，**加第 11 个要换编码**
3. 若只是"重新排列现有 10 个的显示" → **很简单**，改 `specs` 顺序即可

> ⚠️ **建议**：加新效果**之前**先确认是"显示拓展"还是"引擎拓展"。前者 1 天，后者是**跨 vital 的项目**。

### 场景 B：加一个新的 OSC 声源列（例如 "NOISE" 独立列）

**现状需要**：`ColumnSpec` + `claim` + 可能新控件类型。

**评估**：🟡 中等。**如果参数已存在**（比如 `noise_*` 已有），只需：
```cpp
// PanelLayouts.h: 加一个 ColumnSpec
// ErraSynthEditor.cpp: 在 buildPages 里 claim 它
```
**2 处改动。**

### 场景 C：加一个新的 AI 工具（例如 "export_wavetable"）

**现状需要**：`AiPage.h` 两处。

**评估**：🟢 最容易。但问题是 `AiPage.h` 1,678 行里混着 5 种职责 ⇒ **拆出来之后，加工具只碰一个文件**。

---

## 6. 修正后的推进顺序

```
阶段 A（P0 文本，与拆分正交）
  └─ LICENSE / README / 改名

阶段 B（★ 为"拓展"服务，优先级最高）
  ├─ [B1] 建 CONTEXT.md + ADR
  │        ★ 记录三个拓展面的注册表 + 10 上限的事实
  │        ★ ADR：为什么 effect_chain_order 不能简单加
  │
  └─ [B2] 拆 ui/AiPage.h（4 竖切）
           ★ 让"加 AI 工具"变成单文件操作

阶段 C（拓展面收拢）
  ├─ [C1] 拆 ui/ErraSynthEditor.cpp
  │        ★ 把 claim 逻辑独立出来，新模块认领参数有明确位置
  ├─ [C2] 拆 ControlServer.cpp（7 命令族）
  └─ [C3] 整理 PanelLayouts.h 为"列/面板目录"
           ★ 让"加一个列"= 加一个条目

阶段 D（引擎拓展，必须串行）
  └─ 评估 10 上限的替代编码（若真要加第 11 个效果）
```

---

## 7. 诚实结论

> ### 可以拆，而且**你的目标（功能拓展）是比"开发速度"更硬的理由**。
>
> **但要先说清三件事**：
>
> **① 拓展点已经存在** —— `PedalSpec` / `ColumnSpec` / `tool(...)` 三个注册表都在。
> **你缺的不是结构，是"让结构显形"** —— 现在它们散在文件中间，没有说明。
>
> **② 拆模块能让拓展变简单，但有一个天花板它解决不了** ——
> **效果链 10 个已满**（`10!` 正好装满 float 尾数，`11!` 装不下）。
> 加第 11 个效果需要**换编码**，这是跨 vital 的项目，不是重构能解决的。
>
> **③ 最该先做的是 `CONTEXT.md` + ADR** ——
> 把三个注册表和 10 上限的事实**写下来**，
> 否则拆完模块，**拓展知识仍然只在你脑子里**。

---

*本报告为只读评估产物，未改动任何源文件。*
