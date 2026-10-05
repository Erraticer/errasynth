# ErraSynth 拆分重构：现状体检报告
> 📌 文档标注 · 适用任务：全部背景阅读；注意其中部分结论已被 0929 的 git 实况超越

> 生成时间 2026-09-28 22:30 · 只读扫描，未改任何文件
> 仓库 `serum-synth/opensynth` (git, 66 commits) · 工作区 `2026-09-24-09-08-58`

---

## 0. 结论先行

**同意拆分，但不同意"先重构代码"。** 理由：

1. **有一个真实的破口正在流血** —— vital fork 补丁的**恢复路径已经断了**（改名遗留），
   现在 `D:/vital` 一丢，引擎就重建不出来。这是 P0，且和拆分无关，**应该先修**。
2. 四个痛点里有**两个不是"结构问题"而是"缺约束"** —— 控制名拼错静默失效、
   坐标系不统一。**换目录结构治不了这两种病**，拆完照样复发。
3. 代码体量其实不大（Source 2.3M / 42k 行，其中 10k 是 zstd 三方）。
   **真正失控的是"测试脚本 140 个"和"父目录堆积"**，不在 `Source/` 里。

所以我的建议排序是：**先修破口 → 再立规矩（用 Matt Pocock 那套）→ 最后才搬家**。

---

## 1. vital 上游：备份现状（你点名要的）

### 好消息：补丁**有**备份，且设计是对的

| 资产 | 位置 | 状态 |
|---|---|---|
| 未经修改的 vital 快照 | `serum-synth/vital-src/` | ✅ 完整 checkout（src/fonts/icons/tunings/skin） |
| fork 补丁（14 个） | `opensynth/patches/vital-errasynth.patch` | ✅ 1369 行 / 50 文件条目 / 25 处 `OpenSynth fork patch` 标记 |
| 重建脚本 | `opensynth/scripts/setup-vital.sh` | ❌ **指向错的文件名** |
| 补丁再生成 | `opensynth/scripts/regen-vital-patch.sh` | ✅ 写的是正确名字 |
| 活的编译源 | `D:/vital`（172M，**非 git 仓库**） | ⚠️ 是当前构建真正编译的东西 |

### 坏消息：恢复路径断了

```
$ ./scripts/setup-vital.sh --check
ERROR: missing patch file .../patches/vital-opensynth.patch
```

`setup-vital.sh:24` 找的是 `vital-opensynth.patch`，
但 `regen-vital-patch.sh:23` 写的是 `vital-errasynth.patch`。

**这是 9-25 那次 OpenSynth→ErraSynth 全量改名漏掉的一处。**
后果：`patches/README.md` 里写的恢复流程 `scripts/setup-vital.sh` **跑不通**。
`D:/vital` 一旦丢失/换机/重装系统 ⇒ **14 个补丁找不回来** ⇒ 构建报约 200 个
`glEnable` 未声明错误（README 自己描述的惨状）。

补丁内容本身是好的（1369 行都在），**只是脚本读不到它**。一行改名的修复量。

### 补丁的性质（决定拆分策略）

README 明确写了两组，**都不改音频行为**：

| 组 | 文件数 | 内容 |
|---|---|---|
| 构建修复 | 6 | unity-build 隐藏的 include（ErraSynth 按文件编译，vital 按 unity） |
| JUCE 8 迁移 | 8 | `xxx.extensions.glX(` → `juce::gl::glX(`、去掉消失的 `override`、删 `getGlyphPositions` 预热 |

★ **注意**：另有一处**不是补丁**——约 200 个 GL 符号靠
`Source/vital_compat/JuceHeader.h` 里的 `using namespace juce::gl;` 解析。
这个文件只有 **43 行**，是引擎与 JUCE 8 之间唯一的适配层，
**是拆分时最该保住的东西**。

LICENSE 事实：vital 是 GPLv3，ErraSynth 也是 ⇒ 补丁可随仓库分发；
但**闭源发布 ErraSynth 不合法**（引擎和编辑器都是 vital 代码）。这条在拆分成多仓/多许可时要先想清楚。

---

## 2. 代码体量：真实分布

```
Source/          2.3M   42,638 行
├── ui/                 14,240 行   ← 全部是头文件
├── （根）              13,387 行
├── third_party/zstd     ~10,000 行 （三方，别动）
└── vital_compat/           43 行   ← 关键适配层
```

### 单文件 Top（去掉三方）

| 文件 | 行数 | 性质 |
|---|---|---|
| `ui/Visualisers.h` | 3,268 | 视图绘制 |
| `SerumTables.h` | 3,185 | 查表数据（可能是生成物） |
| `ui/ErraSynthEditor.cpp` | 2,139 | 编辑器骨架 |
| `ControlServer.cpp` | 1,751 | **协议 + 18 工具 + 引擎读写** |
| `ui/AiPage.h` | 1,678 | **UI + 线程 + 工具 schema + 协议 + JSON** |
| `PluginProcessor.cpp` | 1,568 | 处理器 |
| `ui/ModuleTrain.h` | 1,474 | OSC 页 |

**你感觉"改不动"的具体位置**：`AiPage.h` 确实一个文件塞了 5 种职责。
`ControlServer.cpp` 同理（1,751 行里协议、工具注册、引擎访问混着）。

但要诚实说：**只有这两个文件真的到了"该拆"的程度**。
其余大文件（Visualisers / SerumTables）是**数据和绘制，本来就该大**，拆了反而碎。

### 编译单元现状

`CMakeLists.txt` 只显式列了 **4 个 .cpp**：
`PluginProcessor` / `PluginEditor` / `ControlServer` / `ui/ErraSynthEditor`。
**14,240 行 ui 代码全在头文件里** ⇒ 改 `AiPage.h` 就重编 `ErraSynthEditor.cpp`，
而它拖着整个 vital 引擎。这就是"增量 2 TU ≈ 40s"变慢的机制。

---

## 3. 测试脚本：真正的失控区

```
工作区根 _*.py：140 个
```

| 类别 | 数量 | 判断 |
|---|---|---|
| `_probe*` | 29 | **一次性探针**，早该删 |
| `_diag*` | 13 | **一次性诊断**，早该删 |
| `_shot*` | 7 | 截图工具，留 2–3 个即可 |
| `_gen*` `_ai*` | 14 | 生成/AI 功能测试，**留** |
| 其余 `_xxx_test.py` | ~20 | 功能测试，**留** |

### 依赖结构（关键发现）

只有 **3 个基础设施** + 少数 mock：

| 基础设施 | 行数 | 被引用次数 |
|---|---|---|
| `_win_capture.py` | 245 | **46** |
| `_dock_test.py` | 408 | **21** |
| `_trace.py` | 141 | **12** |
| `_mock_audio.py` / `_mock_gen_llm.py` | — | 3 / 1 |

**好消息**：这 140 个脚本**已经有清晰的依赖中心**，不是散沙。
`_win_capture` → `_trace` → `_dock_test` 三层，其余都是叶子。
所以"测试一团乱"**不是架构乱，是垃圾没清 + 命名无规矩**。

★ 另外：`_dock_test.py` 被 import 21 次，它 **408 行里混了基础设施和它自己的测试逻辑**。
这是唯一真正需要拆的测试文件。

---

## 4. 四个痛点的**真实根因**

| 你说的痛点 | 真根因 | 搬家能治吗 | 治它的手段 |
|---|---|---|---|
| 单文件太大改不动 | 只有 2 个文件真超标；且 ui 全在 .h 里 | ⚠️ 部分 | 拆 `AiPage.h`/`ControlServer.cpp` + 把 .h 拆出 .cpp |
| 和上游 vital 混在一起 | **其实没混**——vital 在 `D:/vital`，仓库不 vendor | ❌ 已经隔离 | 修断掉的补丁恢复路径 |
| 测试脚本一团乱 | 垃圾没清（42 个探针/诊断）+ 命名无规矩 | ⚠️ 部分 | 删 + 定规矩；拆 `_dock_test` |
| 想把功能拆出来分任务 | 缺**可执行的规格**和**任务切分** | ❌ 无关 | Matt Pocock 那套：CONTEXT.md + ADR + spec + ticket |

**"和上游 vital 混在一起"这条要修正**：仓库其实**已经**把 vital 隔离在外部了，
`patches/` 里只有补丁。你感觉到混，我猜是因为——
**`Source/ui/*.h` 里那些 `interface_*` 的 vital UI 引用**，以及
`ErraSynthLookAndFeel.h` 继承 vital 的 look-and-feel。这是真耦合，但它是
**UI 层耦合**，不是引擎耦合。

---

## 5. Matt Pocock 那套：能解决你哪个问题

我读完了方法论。核心是 **C4 级失败模式** + **21 个小而可组合的 skill**：

| 他的失败模式 | 你项目里的对应 | 对应 skill |
|---|---|---|
| AI 没干你想要的事 | 你说"重构"，我可能做成"搬家" | `/grill-me` `/grill-with-docs` |
| 太啰嗦烧 token | 每轮都要重述项目约定 | `CONTEXT.md` + ADR + 术语表 |
| 写出来的代码不对 | 控制名拼错静默失效、坐标系不统一 | `/tdd`（垂直切片）`/diagnose` |
| 项目变烂泥 | 就是你现在的感觉 | `/to-spec` `/to-tickets` `/improve-codebase-architecture` |

### 对你**直接可用**的三件事

1. **CONTEXT.md（术语表）** —— 他现在项目里一个长概念叫
   `materialization cascade`，一句话代替一长串描述。
   你这边现成的候选：**"幽灵参数"**（807 vs 785 那 22 个）、
   **"published rect"**（trace 发的瞄准矩形）、**"fold gate"**（AI 页折叠）、
   **"consent gate"**（生成同意闸门）。这些词一旦进 CONTEXT.md，
   以后我说"幽灵参数又咬人了"，你我都懂，省掉每次解释。

2. **垂直切片（反"水平切片"）** —— 这条直接命中你的工作方式。
   他的原话：不要"一次写 5 个测试再写 5 个实现"，要
   "1 个测试 → 最小实现 → 全绿 → 下一个"。
   **你的 `_ai_fold_test.py` 21 项其实是水平切片**（一次写完 21 个断言）。
   好消息：本次我实际是**垂直**做的（点一下 → 看一格 → 再点一下），
   所以三个 bug 都被立刻抓到。**把这个习惯固化成 skill**。

3. **`/diagnose` 的 Phase 1 = 先建反馈回路** ——
   他说 90% 精力该花在"稳定复现"，10% 才修。
   本次 `filter_1_on` 那个 bug 就是**没有反馈回路**（离线渲染被禁用），
   我只能证明"控制值写对了"，**永远证明不了"能听见"**。
   这是你项目最大的结构性缺陷：**缺一个可自动跑的"能不能听到"信号**。

### 他的局限（对你要诚实）

他自己承认：**长跑任务 + 跨系统异步返回，这套还不行**。
你的 AI 生成（10~15s 真网络）+ control port 异步，**正好落在他的盲区**。
所以那部分得你自己定规矩，不能照抄。

---

## 6. 我建议的推进顺序（供你选）

### 阶段 0：止血（半天，和拆分无关，建议立刻做）
- 修 `setup-vital.sh` 的补丁文件名 → **恢复 vital 恢复能力**
- 补一次 `--check` 通过的证据
- 给 `D:/vital` 打一个 tar 快照存到仓库外（双保险）

### 阶段 1：立规矩（用 Matt Pocock 那套）
- 建 `CONTEXT.md`（术语表）+ `docs/adr/`（架构决策记录）
- 把本次教训升成 skill：**published rect 规范**、**控制名验证**、**垂直切片**
- 定测试脚本命名规矩 + 删 42 个探针/诊断

### 阶段 2：拆真正超标的两个文件
- `AiPage.h` → UI / 线程+工具循环 / 协议 三层
- `ControlServer.cpp` → 协议 / 工具注册 / 引擎访问 三层
- `_dock_test.py` → 基础设施 / 自身测试 两层

### 阶段 3：才谈"拆仓/拆目录"
到这一步你会发现**要拆的东西少了很多**，因为约束把问题吃掉了一部分。

---

## 7. 需要你拍板的三件事

1. **阶段 0 我现在能做吗？**（一行改名 + 快照，只读扫描已完成）
2. **要不要装 Matt Pocock 那套 skill？**
   （`npx skills@latest add mattpocock/skills`；他的仓库 MIT，21 个 skill 可挑着装）
3. **CONTEXT.md 的术语**——上面我列的四个词（幽灵参数/published rect/fold gate/consent gate）
   你认不认？你日常嘴上怎么叫它们，以你的叫法为准。

---

*本报告只读生成，未修改任何文件。所有数字可用命令复核。*
