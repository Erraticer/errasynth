# ErraSynth 重构扫描报告
> 📌 文档标注 · 适用任务：ErraSynth·ReFace 参考（AiPage/ControlServer/Visualisers 三大拆点，部分已被后续 commit 完成）

> 生成日期：2026-09-28
> 扫描方式：只读（未改动任何源文件）
> 判据：Matt Pocock `improve-codebase-architecture` 的 **deep module** 标准 —— *接口小、实现深、边界清晰、可独立验证*
> 配套文档：`ErraSynth_现状体检报告_20260928.md`（体检）、本文件（**切分候选清单**）

---

## 0. 先说结论

用户问 **「按功能拆 vs 按职责拆有什么不同」**，扫描给出了一个明确的答案：

> **按功能拆，边界会随需求漂移；按职责拆，边界是稳定的。**

本项目的真实可拆点一共 **7 个**（3 个大 + 4 个小），下面全部基于实测行数。**没有一个**是"按功能"能干净切开的 —— 全部是职责切分。

---

## 1. 实测体量账本

### 1.1 编译单元（CMakeLists.txt 只显式列 4 个）

| 文件 | 行数 | 说明 |
|---|---:|---|
| `Source/PluginProcessor.cpp` | 1,568 | 引擎桥 + 参数桥 |
| `Source/PluginEditor.cpp` | ~50 | 只有 createEditor |
| `Source/ControlServer.cpp` | **1,751** | ★ 超大 |
| `Source/ui/ErraSynthEditor.cpp` | **2,139** | ★ 超大 |

**后果**：`ui/*.h` 全是 header-only，改任何一个 `.h` 都会让 `ErraSynthEditor.cpp` 整个重编 ——
而它链接整个 vital 引擎。**这就是"改一行 AI 页要等 40 秒"的物理原因。**

### 1.2 源文件规模 TOP 20（Source/，已排除 zstd 三方）

| 排名 | 文件 | 行数 | 判定 |
|---:|---|---:|---|
| 1 | `ui/Visualisers.h` | **3,268** | ★★★ 拆 |
| 2 | `SerumTables.h` | 3,185 | 数据表，不动 |
| 3 | `ui/ErraSynthEditor.cpp` | **2,139** | ★★ 拆 |
| 4 | `ControlServer.cpp` | **1,751** | ★★★ 拆 |
| 5 | `ui/AiPage.h` | **1,678** | ★★★ 拆 |
| 6 | `PluginProcessor.cpp` | 1,568 | ★ 留意 |
| 7 | `ui/ModuleTrain.h` | 1,474 | ★ 留意 |
| 8 | `FxpVitalFx2.h` | 1,025 | 转换器，不动 |
| 9 | `FxpExporter.h` | 966 | 不动 |
| 10 | `FxpVitalConverter.h` | 814 | 不动 |
| 11 | `Serum2Converter.h` | 812 | 不动 |
| 12 | `ui/ModDrag.h` | 758 | 不动 |
| 13 | `ui/FxPedals.h` | 743 | 不动 |
| 14 | `FxpVitalFx.h` | 695 | 不动 |
| 15 | `ui/ParamPanel.h` | 607 | 不动 |
| 16 | `ui/PanelLayouts.h` | 580 | 布局单一真源，不动 |
| 17 | `FxBridge.h` | 522 | 不动 |
| 18 | `ui/ControlCells.h` | 509 | 不动 |
| 19 | `ui/ControlWidgets.h` | 508 | 不动 |
| 20 | `ui/ErraSynthEditor.h` | 505 | 不动 |

**总账**：`Source/` 13,387 行（19 文件）+ `Source/ui/` 14,240 行（16 文件）+ `vital_compat/` 43 行 = **27,670 行**。

> **关键发现**：`ui/` 14,240 行**全是 `.h`**。这不是"文件太大"的问题，是**"没有编译边界"**的问题 —— header-only 意味着任何改动都全额重编。

---

## 2. 三个大拆点（详细）

### 2.1 `ui/AiPage.h` — 1,678 行 / 5 种职责

实测内部结构（`grep` 出的方法分界）：

| 段落 | 行范围 | 职责 | 可独立验证 |
|---|---|---|---|
| `AiLog` 类 | 40–186 | **聊天记录绘制**（气泡、步骤、滚底） | 截图 |
| `FoldCaret` 类 | 187–219 | 折叠三角（自绘 Button） | 已有 `_ai_fold_test` |
| 构造 + 布局 + 折叠 | 220–642 | **连接设置栏**（3+3 输入框、摘要行、折叠） | `_ai_fold_test` 21/21 |
| `buildTools()` + `executeTool()` | 643–1033 | **工具 schema + 分发**（13 工具） | 需 mock LLM |
| `askToGenerate()` + `resolveGeneration()` | 1034–1431 | **★ 生成闸门**（同意对话框 + 解析） | `_gen_gate_test` 14/14 |
| `systemPrompt()` + 会话裁剪 | 1432–1555 | 提示词组装 | 无 |
| `timerCallback()` + `push/setStatus` | 1556–1678 | 状态轮询与状态行 | 截图 |

**拆法（按职责四条竖切）**：

```
ui/ai/AiLog.h              ← 40-186    记录绘制（纯 UI）
ui/ai/AiSettingsStrip.h    ← 220-642   设置栏 + 折叠（纯 UI）
ui/ai/AiToolRegistry.h     ← 643-1033  工具 schema + 分发（纯逻辑）
ui/ai/GenerationGate.h     ← 1034-1431 同意闸门（纯状态机）
ui/AiPage.h                ← 剩余       只剩装配 + 轮询
```

**为什么不能"按功能"拆**：如果按功能切一个"AI 生成采样"模块，它要横跨
UI(1034-1431) + 工具schema(643-1033) + 闸门 + 协议(ControlServer 的 `generate` 命令) + 引擎 —— 五层，
且**下一次需求变更会重新划一遍边界**。

---

### 2.2 `ControlServer.cpp` — 1,751 行 / 18 条命令

实测命令分派表：

| 命令 | 行 | 职责族 |
|---|---:|---|
| `ping` / `hello` / `info` / `help` | 485–528 | **协议内务** |
| `list` / `schema` / `get` / `readout` | 529–589 | **参数读取** |
| `set` / `setMany` / `reset` | 590–702 | **参数写入** |
| `mod` | 703–828 | **调制连接**（64 上限） |
| `import` | 829–870 | **文件导入** |
| `save` / `preset` | 871–1097 | **预设导出**（3 格式） |
| `analyze` / `render` / `library` | 1098–1385 | **音频渲染** |
| `generate` | 1386–1547 | ★ **AI 生成**（10-15s 长跑） |
| `settings` | 1548–1614 | **偏好读写** |
| `analyze` / `render`（二次分派） | 1615–1683 | 引擎渲染 |
| `note` | 1684–1734 | **进程间通知** |
| `watch` | 1735–1751 | **变更订阅** |

**拆法（按职责）**：

```
ControlServer.cpp           ← 只剩 socket + JSON 收发 + 命令路由表
control/ParamCommands.cpp   ← list/schema/get/readout/set/setMany/reset
control/ModCommands.cpp     ← mod
control/PresetCommands.cpp  ← import/save/preset
control/RenderCommands.cpp  ← analyze/render/library
control/GenCommands.cpp     ← generate（长跑，独立超时策略）
control/InfoCommands.cpp    ← ping/hello/info/help/settings/note/watch
```

**注意**：`analyze`/`render` **出现两次**（1098 和 1615）—— 这是个现存的**分派顺序依赖**，
拆的时候必须保留，否则会出现"命令影子覆盖"。这是拆之前要标红的点。

---

### 2.3 `ui/Visualisers.h` — 3,268 行 / 15 个类

实测内部类清单：

| 行 | 类 | 说明 |
|---:|---|---|
| 81 | `EngineView` | 基类 |
| 162 | `WavetableBar` | 波表条 |
| 281 | `WaveFrameBar` | 帧条 |
| 465 | `WaveView` | ★ 主波表视图（**843 行**） |
| 1308 | `DimensionBadge` | 角标 |
| 1400 | `EnvCurveView` | ENV 曲线 |
| 1610 | `LfoShapeView` | LFO 形状 |
| 1709 | `LfoCurveEditor` | ★ LFO 曲线编辑（**543 行**） |
| 2252 | `SampleView` | 采样波形 |
| 2363 | `RandomShapeView` | RND 形状 |
| 2477 | `MacroBarView` | 宏条 |
| 2531 | `PerfGlyphView` | PERF 图标 |
| 2708 | `FilterResponseView` | ★ 滤波响应（**379 行**） |
| 3087 | `AnalysisScopeView` | 示波 |
| 3173 | `AnalysisSpectrumView` | 频谱 |

**拆法（这个真的可以按"视图"拆，因为每个 view 是独立组件）**：

```
ui/views/EngineView.h        ← 基类（81-161）
ui/views/WaveView.h          ← 81-1399（含 WavetableBar/WaveFrameBar/DimensionBadge）
ui/views/EnvLfoViews.h       ← 1400-2251（EnvCurveView/LfoShapeView/LfoCurveEditor）
ui/views/SampleRandomViews.h ← 2252-2476
ui/views/MacroPerfViews.h    ← 2477-2530
ui/views/FilterResponseView.h← 2708-3086
ui/views/AnalysisViews.h     ← 3087-3268
```

**这是唯一一个"按功能拆"接近成立的地方** —— 因为 view 之间确实低耦合。
但注意 `WaveView` 占 843 行，单独拆出来仍然超标。

---

## 3. 四个小拆点

| # | 对象 | 现状 | 拆法 | 优先级 |
|---|---|---|---|---|
| 4 | `_dock_test.py` | 408 行，基础设施 + 自身测试混在一起 | 拆出 `_dock_lib.py`（probe/点击/等待），测试文件只留断言 | P1 |
| 5 | `ui/ModuleTrain.h` | 1,474 行 | 主行/次行/名条三块可拆 | P2 |
| 6 | `PluginProcessor.cpp` | 1,568 行 | 参数桥 vs 引擎桥可拆 | P2 |
| 7 | `ui/ErraSynthEditor.cpp` | 2,139 行 | 页签装配 vs SETUP 覆盖层 vs REPORT | P1 |

**`ErraSynthEditor.cpp` 特别说明**：它是**所有 header 的唯一消费者**，所以它是重编风暴的中心。
拆它不能减少重编（.h 改动照样触发），但能**让并行开发不冲突** —— 这正好是多任务并行的前提。

---

## 4. 测试脚本真相（140 个）

| 前缀 | 数量 | 性质 |
|---|---:|---|
| `_probe*` | **29** | ★ 一次性垃圾 |
| `_diag*` | **13** | ★ 一次性垃圾 |
| `_ai*` | 8 | 保留（有基线） |
| `_shot*` | 7 | 保留（截图工具） |
| `_gen*` | 6 | 保留（**22+14+15 全绿**） |
| `_mock*` | 4 | 保留（mock LLM 基础设施） |
| 其他 | 73 | 混杂 |

**核心资产**（有绿基线，必须保护）：

| 脚本 | 基线 | 覆盖 |
|---|---|---|
| `_ai_fold_test.py` | **21/21** | 折叠栏位（本轮新增） |
| `_gen_test.py` | **22/22** | 生成协议 |
| `_gen_gate_test.py` | **14/14** | 同意闸门 |
| `_gen_real_test.py` | **15/15** | 真实端到端 |
| `_fxp_save_test.py` | PASS | fxp 往返 |

**依赖中心（不是散沙，是星形）**：
```
_win_capture.py (245行) ← 被 46 个引用
    └─ _trace.py (141行) ← 被 12 个引用
        └─ _dock_test.py (408行) ← 被 21 个引用  ← 唯一该拆的
```

> **结论**："测试乱"= **42 个垃圾没清 + 命名无规矩**，**不是架构乱**。

---

## 5. P0 破口（已修）

| 项 | 状态 |
|---|---|
| `scripts/setup-vital.sh:24` 读旧名 `vital-opensynth.patch` | ✅ **已修** → `vital-errasynth.patch`，`--check` ==**21 文件全部干净通过**== |
| 提交 | ✅ `08441c0 OpenSynth fork patch: fix the vital restore script's patch filename after the rename` |
| `D:/vital` 快照 | ✅ `D:/vital-snapshots/vital-working-20260928-232418.tar.gz`（41M 压缩 / 3,068 条目 / 抽查 `synth_base.cpp` + `third_party` 在册） |

**修复前后对比**：

```
修复前：ERROR: missing patch file .../patches/vital-opensynth.patch   ← 恢复路径彻底断
修复后：patch file : .../patches/vital-errasynth.patch  (21 files)
        OK: all 21 files patch cleanly.
```

> 这意味着：**如果现在 `D:/vital` 丢掉，我们能完整重建。** 修之前不能。

---

## 6. 多任务并行的三类雷（重要）

用户提"多任务分区开发"，扫描发现**三个全局单例**会让并行互相踩：

| 雷 | 位置 | 症状 |
|---|---|---|
| **1. `D:/vital` 是全局单例** | 一个物理路径，所有构建共用 | A 任务改了引擎，**B 任务也得全量重编**；且现在补丁路径刚修好，改动需同步回补丁文件 |
| **2. 装机是全局的** | `sync-build.sh` → 3 处 + 7 目标 | A 任务装机后，**B 任务测到的是 A 的二进制** |
| **3. 控制口端口实例绑定** | 9765 起，按 pid 分配 | 多实例互抢；`_trace.resolve` 静默回退会**读到别的进程的 trace** |

**证据**：上一轮 `_ai_fold_test` 三轮失败，全部是"读到别的进程的 trace"（memory 坑 70）。

**结论**：**并行度不能按"任务数"定，要按"是否碰这三个全局资源"定。**

---

## 7. 建议的切分顺序（前置依赖）

```
P0  修 vital 补丁路径 + 打快照                    ✅ 已完成
     │
P1  ┌─ 拆 ControlServer.cpp（7 个命令族）   ← 接口最清晰，风险最低，先行
    ├─ 拆 AiPage.h（4 条竖切）              ← 已有 4 套绿测试接住
    └─ 拆 ErraSynthEditor.cpp（3 块）       ← 解除并行冲突的关键
     │
P2  ┌─ 拆 Visualisers.h（7 个视图）
    ├─ 拆 _dock_test.py（基础设施下沉）
    └─ 清理 42 个 probe/diag 垃圾
     │
P3  CONTEXT.md 术语表（幽灵参数 / published rect / fold gate / consent gate）
```

**为什么 P1 先拆 ControlServer**：它是**唯一一个"命令族之间零共享状态"**的文件 ——
`set` 不需要知道 `analyze` 的存在。边界天然存在，只是没被写下来。

---

## 8. 下一步选项

| 选项 | 内容 | 代价 |
|---|---|---|
| **A** | 拆 `ControlServer.cpp`（P1 第一步） | 中等，接口清晰 |
| **B** | 拆 `AiPage.h`（4 条竖切） | 中等，**已有测试接住** |
| **C** | 先清 42 个垃圾 + 拆 `_dock_test.py` | 低，但收益也低 |
| **D** | 先装 Matt Pocock skill 那套，用它跑一遍 | 需先定装法 |

---

*本报告为只读扫描产物，未改动任何源文件。*
