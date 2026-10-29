# AI 指导层：约束、层级与可定义化封装 — 方案 v1

状态：**P1 减重 + P2 路文档已落地**（persona 重写为 RP 框架 + 四篇新文档），其余为设计稿。
基线 `8a296b8`（`ws/agent-preset`）。落地部分见 §13–§14，**还需要补什么见 §15**。

姊妹文档：
- `AI_AGENT_KNOWLEDGE.md` —— L0/L1/L2 已经怎么落地的记录（**已裁决的部分不回退**，本文只在其上加约束）。
- `AGENT_DOC_AUTHORING.md` —— 怎么写一篇文档（四类、命名、frontmatter、校验）。

本文回答一个具体抱怨：**"AI 太傻了"** —— 给的音色没个性、不像用户要的、路径选择靠感觉。以及三条新要求：
路径要成体系；效果阶段要能混用；path 3 后面要按乐器/音乐种类、skill、wasm 模块扩张。

---

## 0. 结论（三句）

1. **三条路径现在是"散文菜单"不是"决策器"。** persona 第 10–25 行、共 **806 字符**写了三条路，
   但没有：考虑顺序、判据的证据来源、退出条件、完成判据。模型只能凭先验选，而它的先验是
   "合成器助手 → 从头合成" ⇒ 输出 generic。**"先看用户库"这件事目前没有任何一句话要求它做。**
2. **persona 预算已经用满：body 5950 / 6000，余 50 字符。** 所以"加约束"的第一步是**腾预算**，
   不是加字：把路径细节搬进 L1 路文档（索引常驻成本随**篇数**走，不随长度），persona 只留路由器。
3. **效果阶段与 riff 阶段现在根本不存在**，要新建；而 **path 3 的 wasm 扩展卡在一个前置**：
   模块对 AI 完全不可见（`user_mod_*` 不在控制表、没有任何 `module_*` 工具），
   但宿主已有完整自省 API —— 接一根线就能用，**不是从零做**。

---

## 1. 评估：为什么"傻"（8 条根因，每条带证据）

| # | 现象 | 根因 | 证据（可核对） |
|---|---|---|---|
| 1 | 音色 generic、不像用户要的 | 路径是**菜单**不是**决策器**：没有顺序、没有判据、没有退出条件 | `prompts/system.md` body 行 10–25，806 字符，全是"什么情况下用它"的形容词 |
| 2 | 不看用户已有的库 | **"先看库"不是义务**。`preset_list` / `library_preset_read` 存在，但只作为路径 ① 的说明出现，没有任何一句把它排到最前 | 同上一处；`preset_list` 在 persona 里只出现 1 次 |
| 3 | 想加约束加不进去 | **persona 预算耗尽**：body 5950/6000，余 50 | `tools/validate_agent_docs.py:87` `MAX_PERSONA_CHARS = 6000` |
| 4 | 音色"差一口气"、不会用效果塑形 | **没有"塑形"阶段**。10 个效果模块只在 `globals` 的参数表里出现，没有任何一篇讲"什么时候上什么效果"的文档，persona 也一字未提 | `Source/ai/skills/` 只有 4 篇：`oscillators` / `globals` / `make_a_pad` / `modulation` |
| 5 | 生成完就结束，不会想到钢琴窗 | **没有"riff 阶段"**。`pattern_set` 上一轮刚放权（36 工具之一），persona 里零提及 | `AiPage.h` 工具表 36 项；`grep pattern system.md` = 0 命中 |
| 6 | path 3 无处扩张 | **`recipe` 这一类目录不存在** —— manifest 设计了，落地时没建。所以"一组具体数值"（按乐器/音乐种类的配方）没有家 | `ls Source/ai/skills/` → `explanation/ howto/ reference/`，**无 `recipe/`** |
| 7 | wasm 模块 AI 碰不到 | 模块参数**不是引擎控制**：`user_mod_<k>_param_<j>` 只在宿主内部命名，`synth_parameters` 里零命中；也没有 `module_*` 工具 | `grep -rn user_mod_ Source/` → 只有 `ErraSynthEditor.cpp` / `UserModulesPage.h` / `wasm_module_chain.h` |
| 8 | 三条路被当成三选一 | 散文读起来互斥；实际上它们**是可串的**（borrow 的预设 + build 的调制 + sample 的纹理 + 效果的塑形） | 同 #1 |

**唯一常驻的触发器是索引的 `when` 行。** `AgentKnowledge.h:296 formatIndex()` 每次只拼
`- id: when`，并附一句义务句："Load the matching one before you start setting parameters"。
这句话在**索引前言**里（注入的），**不在 persona 里** —— 所以它是可以改的，而且改它不影响
persona 预算。这是本方案最便宜的一个杠杆。

---

## 2. 思考路线图

七个阶段，每个阶段有**入口条件 / 允许的工具 / 出口判据**。顺序是硬约束：
**先排 ① → 再问 ② → 都不是才 ③**，因为 ① 最便宜、最贴用户品味；② 是唯一"出合成器"的路。

```
用户说一句话
  │
  ├─ 0  分类 ── 要"新音色" / 改"现有音色" / 只是"问问题"
  │      问问题 → 直接答，不碰控制
  │      改现有 → 从当前值出发，**不换路**
  │
  ├─ 1  定路径（必须一条，且必须先 load_skill 那条路文档）
  │      ① 借用  borrow  用户库里有贴合的
  │             preset_list → library_preset_read（看它怎么做的）→ preset_load（听）
  │             → 往目标改（模仿 / 直接用，由差距决定）
  │      ② 采样  sample  声音来自**真实世界**或合成做不到
  │             generate_sample → 掏空合成器（振子关、滤波让路）→ **干声入库**
  │      ③ 构建  build   其余一切
  │             先选波表（表不合 = generic 最常见的原因）→ 振子/滤波/包络
  │
  ├─ 2  主体 ── 照那条路的剧本走：一步一验（`list` 核对范围 → `set`）
  │
  ├─ 3  塑形 ── **横切三条路**，不是第三条路
  │      判据先问："这个声音还缺哪一段（频率/时间/空间）" → 再选效果
  │      ② 出来的干声 → 按**情绪**挂 FX；①③ 的 FX 是塑形的最后一段，不是"加点味"
  │
  ├─ 4  交付 ── 报"改了什么 + 现在听起来怎样"
  │      riff：音色已成立 且 用户想要 → **先征询**，得到同意才写钢琴窗
  │            （写前必须 pattern_get：pattern_set 是**替换整卷**）
  │
  └─ 5  记一笔 ── 用户纠正过的工作方式，write_note 一句
```

**换路边**（散文里现在没有，必须补）：任一路径试过 N 次仍不像 ⇒ 降级到相邻路径，**并且说出来**。
②→③ 是最常见的一次（生成的干声不够，改用合成），必须显式承认而不是默默重做。

配图见对话（五阶段主脊 + 三路分叉）。

---

## 3. 规则：9 条硬约束

"约束"= 可机检，或至少有一条**明确的载体句子**。载体列写清它落在哪个文件 —— 这是本方案
能审的前提。

| # | 规则 | 载体 | 机检 |
|---|---|---|---|
| **R1** | 动手前必须定一条路径，且必须 `load_skill` 那条路文档 | persona 一句（路由器）+ 索引 `when` | ⚙️ 新增：persona 必须点名 manifest `routes` 里每一条 |
| **R2** | **先看用户库**：borrow 的入口是 `preset_list`，不是"想一想" | persona 一句 | — |
| **R3** | ② 采样只在"合成做不到"时。判据是**声音的来源**（真实物体/房间/人声/录音），不是"听起来复杂" | persona + `route_sample.md` | — |
| **R4** | ② 的干声要把**合成器掏空**，但 FX 是**另行按情绪加**的，不是关掉就完 | `route_sample.md`（**修正 persona 现文**，见 §5.5） | — |
| **R5** | 主体成立后必须过一遍"塑形"：至少判定一次是否需要 FX | persona 一句 + `shape_with_fx.md` | — |
| **R6** | riff 只在**用户要**、或音色已完成且**征询得到同意**时写；写前必须 `pattern_get` | persona 一句 + `write_a_riff.md` | — |
| **R7** | 参数名必须来自 `list` / 文档反引号；enum 用标签不用数字 | 已有（persona）+ 已有 | ✅ 漂移检测已有 |
| **R8** | 新文档按四类归位；**路文档必须声明 `tools:`，且其中的工具必须真实存在** | manifest + 校验器 | ⚙️ 新增 |
| **R9** | **Serum 2 的预设不可用**（其导入尚未完善），取预设只取 Serum 1；Serum 2 的**波表**不受此限 | 工具层硬过滤：`preset_list` 恒带 `exclude`、`library_preset_read` 对 serum2 直接拒；persona 两句 + `route_borrow.md` 一节 | ⚙️ 新增：**过滤发生在模型看到之前**，看不到名字就选不到 |

R1/R8 是新增的机检项；**R9 比它们更硬 —— 它不是"检查模型有没有守规矩"，而是让违规的选项
根本不出现在返回里**（这是全案唯一一条"从供给端掐断"的规则）。R2–R6 只能靠"载体句子存在"
来审（人读），但如果把 §5.1 的 `routes` 块做出来，R1 就能自动查。

---

## 4. 层级：放什么在哪

**沿用现有 L0/L1/L2，只加一个 L3（模块文档）。**不新造层级。

| 层 | 放什么 | 落点 | 谁写 | 常驻成本 |
|---|---|---|---|---|
| **L0** | **只放"决策器"**：三路径的判定顺序 + 一句话判据 + R1/R2/R5/R6 四条硬约束句。**不放任何配方、不放参数名** | `Source/ai/prompts/system.md`（≤6000） | 开发者 | 恒定 |
| **L1 路** | 三条路的**剧本**：判据 / 工具序列 / 失败模式 / 完成判据 / 何时换路 | `skills/howto/route_{borrow,sample,build}.md` | 开发者 | 索引一行/篇 |
| **L1 阶段** | 塑形阶段、riff 阶段（横切） | `skills/howto/shape_with_fx.md`、`skills/howto/write_a_riff.md` | 开发者 | 索引一行/篇 |
| **L1 参考** | 参数表（已有） | `skills/reference/*.md` | 开发者 | 索引一行/篇 |
| **L1 配方** | 一组具体值（**按乐器/音乐种类扩张的落点**） | `skills/recipe/*.md` ← **目录要新建** | 开发者 | 索引一行/篇 |
| **L2** | 用户覆盖 / 自己写的（按 id 覆盖同名） | `Documents/ErraSynth/Agent/skills/**/*.md` | 用户 | 索引一行/篇 |
| **L3** | **每个 wasm 模块自带一份** | `Documents/ErraSynth/Modules/<mod>/agent.md` | 模块作者 | 需要新工具才可见 |

### 预算账（这是本方案能做的前提）

| 动作 | 字符 |
|---|---|
| persona body 现状 | 5950 / 6000（余 **50**） |
| 砍掉路径三块散文（body 行 10–25，含 LFO 那句） | **−806** |
| 加回路由器（三条路各一句判据 + 顺序） | +150 |
| 加 R2 "先看库" | +45 |
| 加 R5 "塑形阶段" | +60 |
| 加 R6 "riff 先征询" | +75 |
| **净** | **−476** ⇒ 余 **≈ 526** |

腾出来的 526 字符就是后续所有新约束的预算。**加约束之前必须先做这一笔减法**，
否则第一篇路文档还没写就撞上限。

---

## 5. 可定义化的封装

"可定义化" = 加一条路径 / 一个阶段 / 一个模块文档，是**加一个文件 + 一行清单**，
不是改 C++、不是重写 persona。这正是 `agent_manifest.json` 已经在做的事，本方案把它扩到路径与阶段。

### 5.1 manifest 扩一个 `routes` 块

```json
{
  "version": 1,
  "routes": [
    { "id": "borrow", "order": 1, "doc": "howto/route_borrow.md",
      "when": "用户库里有贴合的预设 —— 永远先看一眼",
      "needs": ["preset_list", "library_preset_read", "preset_load", "set", "mod_connect"] },
    { "id": "sample", "order": 2, "doc": "howto/route_sample.md",
      "when": "声音来自真实世界，合成做不到",
      "needs": ["generate_sample", "set", "mod_connect"] },
    { "id": "build",  "order": 3, "doc": "howto/route_build.md",
      "when": "其余一切；先选波表",
      "needs": ["library_wavetables", "library_wavetable_load", "set", "mod_connect"] }
  ],
  "stages": [
    { "id": "shape", "doc": "howto/shape_with_fx.md",  "when": "音色主体已成立，要塑形" },
    { "id": "riff",  "doc": "howto/write_a_riff.md",   "when": "音色完成，用户想要一段能听出它的乐句" }
  ],
  "docs": [ ... 现有不动 ... ]
}
```

**为什么不能只靠路文档的 `when`**（这是必须回答的一问）：

- `when` 说"什么时候该加载我"，**不说**"三条路的先后"。顺序是策略，策略需要单一真源；
  写在三篇文档里就是三处各写一半，改的时候必然漏一处。
- `needs` 让"这条路用哪些工具"变成可校验的：**工具改名/删除时，能直接指出哪条路断了**。
  这和 `scope` 对参数做的是同一件事。
- 它让 R1（persona 必须点名每条路）从"人读"变成"脚本比"。

**顺序放 manifest 不放 frontmatter**：frontmatter 的字段集是被校验器固定住的
（`name`/`type`/`scope`/`when`/`tools`/`version`），加一个 `route:` 会牵动解析器与校验器两处。
manifest 是现成的机器可读清单，且**加块不加字段**。

### 5.2 路文档的 schema（frontmatter 不变，正文五段固定）

```markdown
---
name: route_sample
type: howto
when: 用户描述的声音来自真实世界（物体、房间、人声、录音），合成做不到
tools: generate_sample, list, set, mod_connect, note_on
version: 1
---

## 判据         —— 什么算"合成做不到"（给可观察的特征，不给形容词）
## 序列         —— 有序动作，带具体值和核对动作
## 失败模式     —— 已知会怎么错，错了怎么办
## 完成判据     —— 满足什么才算这条路做完了
## 何时换路     —— 什么情况下承认这条路不行、换到哪条
```

五段是**审稿清单**：缺哪一段，写的时候就看得出来。不下场校验（正文质量不可机检，这是
`howto` 的固有性质，见 `AI_AGENT_KNOWLEDGE.md` §3）。

### 5.3 校验器新增三条检查（`tools/validate_agent_docs.py`）

| 检查 | 级别 | 理由 |
|---|---|---|
| `routes[].doc` 指向的文件存在、且 `id` 与文件名一致 | FATAL | 同 manifest ↔ 文件双向比对的既有做法 |
| `routes[].needs` / 文档 `tools:` 里的工具名，必须在**真实工具表**里 | WARN（`--strict` 升 FATAL） | 工具改名时直接指出哪条路断了 |
| persona 正文必须点名 `routes` 里每个 `id` | FATAL | R1 的机检；persona 与清单不许各说各话 |

第三条正是既有风格："manifest 与 header 的 `type`/`scope` 一致性"就是同一类检查。

### 5.4 L3：wasm 模块文档（path 3 的扩展面）

**前置（今天没有，必须先补一根线）**：模块对 AI 不可见。补法很轻——宿主已经有全部信息：

- `Source/usermod/user_module_host.h:40-51` 的 `UserParamInfo` 已经带
  `address`（`"/user_fx/drive"`，**稳定标识**）、`label`、`min`、`max`、`init`、`is_bool`、`is_int`；
- `UserModuleHost::parameters()` 一次拿全；`Documents/ErraSynth/Modules/<mod>/<mod>.json` 的 `ui`
  块是同一份描述（离线可读）。

⇒ 加一个控制命令就够：

```json
{"cmd":"modules"}
→ {"rack":[{"slot":1,"module":"saturator",
            "params":[{"address":"/user_fx/drive","label":"drive",
                       "min":1,"max":20,"init":2,"kind":"float"}, ...]}],
   "available":["auto_wah","bad_symbol","color_motion","color_resonator",
                "gain_delay","n1_self_lfo","saturator","user_fx"]}
```

`rack` 来自宿主自省，`available` 来自扫描 `Documents/ErraSynth/Modules/`。
然后三个工具（`modules` 列、`module_doc` 读文档、`module_set` 按 `address` 设值）——
读侧两个是薄壳，写侧一个。**`module_set` 要进 `toolMutates()`**（会改声音）。

**模块文档的形态**：`Documents/ErraSynth/Modules/<mod>/agent.md`，沿用同一套 frontmatter，
但 `scope` 写**模块自己的 address**（`/user_fx/*`），因为它不是引擎控制、没有槽号。

**"每次出新模块都配一份文档"怎么落地**：

| 步 | 谁做 | 怎么保证不漏 |
|---|---|---|
| 1 骨架 | 脚本 | `tools/gen_module_doc.py` 读 `<mod>.json` 的 `ui`，生成 frontmatter + 参数表（名字/范围/初值/类型）。**机器写机器能写的那半** |
| 2 内容 | 人 | 填"什么时候该用它 / 怎么听 / 失败模式"三节（不可机检的那半） |
| 3 校验 | 校验器 | 文档里的 address 与 `.json` 比对 ⇒ **模块改了参数、文档没跟上，直接报出来**（把 §6 漂移检测那套原样搬到模块上） |

这与 `gen_agent_embedded.py` 是同一个模式：**清单 → 生成器 → 表**，人手只填真正需要人写的那部分。

### 5.5 一个样本：`route_sample.md`（修正 persona 现文的那条）

现文（persona 行 11–14）说：`sample it` 之后 "**strip the synth back so the clip is the sound:
oscillators down, effects off**"。这与新要求冲突 —— 效果不该是"关掉"，而是"**另行按情绪加**"。
样本给出修正后的写法（正文 ~700 字符，远低于 4000 上限）：

```markdown
---
name: route_sample
type: howto
when: 用户描述的声音来自真实世界（物体、房间、人声、录音），合成做不到
tools: generate_sample, list, set, mod_connect, note_on
version: 1
---

## 判据
用这条路的信号只有一个:**声音的来源在录音里**,不在振荡器里。物体敲击、房间、人声、
环境底噪、具体乐器的实录 —— 合成这些要么做不到,要么要假装。反过来的信号是
"听起来复杂/厚/脏":那通常是振荡器 + 调制的事,走 build。

## 序列
1. `generate_sample` :prompt 写**声音本身**(物体 + 动作 + 空间),不写情绪形容词
   —— 情绪是下一步效果的事。seconds 用短的,cap 会兜住。
2. `list` 看 `sample_` 那族,确认采样器的参数范围再动。
3. 掏空合成器:振子输出关到 0、滤波让路(`filter_1_cutoff` 开高、reso 低)。
   这一步是为了让 clip **成为**那个声音,而不是叠在合成音上。
4. 干声落地。**不要**在这一步挂效果 —— 效果属于塑形阶段,按情绪单独做。

## 失败模式
- 生成的声音"不像":prompt 里的情绪词太多,改成更具体的物理描述(什么物体、怎么发声、在哪)。
- 采进来还是"有两层":振子没关干净,`list` 核对 `osc_*_level` 是不是真的 0。
- 生成服务没配:返回会明确说 endpoint 没填 —— 换成 build 并告诉用户。

## 完成判据
单独按一个键,**听到的就是那个录音**,没有合成层;`sample_` 族的控制值都已 `list` 核对过。

## 何时换路
两次 prompt 仍不像 ⇒ 换 build,并把"生成不出来"直说,不要默默改成合成。
```

---

## 6. 落地清单（文件级）

| 动作 | 文件 |
|---|---|
| 改 | `Source/ai/prompts/system.md` —— 路由三块删掉，换成路由器 + R1/R2/R5/R6（净 −476 字符） |
| 新增 | `Source/ai/skills/howto/route_borrow.md`、`route_sample.md`、`route_build.md` |
| 新增 | `Source/ai/skills/howto/shape_with_fx.md`（塑形阶段）、`write_a_riff.md`（riff 阶段） |
| 新增 | `Source/ai/skills/explanation/routes.md` —— 为什么是这三条、为什么不问模型要不要换路（**写得慢写得少**） |
| 新建目录 | `Source/ai/skills/recipe/`（path 3 按乐器/音乐种类扩张的落点，本期可以只有 1 篇示范） |
| 改 | `Source/ai/agent_manifest.json` —— 加 `routes` / `stages` 两块 + 新文档进 `docs` |
| 改 | `AgentKnowledge.h` 的 `formatIndex()` 前言句 —— 把"Load the matching one"改成"**先选一条路**"的义务句（不占 persona 预算） |
| 改 | `tools/validate_agent_docs.py` —— §5.3 三条检查 |
| 改 | `tools/ai_provider_test.cpp` —— 索引前言、路由清单一致性的断言 |
| **后续阶段** | `Source/usermod/*` 的 `modules` 命令 + 三个工具 + `tools/gen_module_doc.py`（§5.4） |
| 用户侧 | `Documents/ErraSynth/Agent/skills/`（已存在、当前为空）—— L2 覆盖/新增，**不需要任何改动就能用** |

---

## 7. 分阶段顺序

**顺序理由：先腾预算，再写路文档，最后才接线。** 反过来的话，第一篇路文档还没写就撞上限。

| 阶段 | 做什么 | 为什么这个顺序 |
|---|---|---|
| **P1 减重** | persona 路由块 → 路由器（净 −476）；索引前言改义务句 | 之后的每一步都要花这 476 |
| **P2 路文档** | 3 篇 `route_*.md` + manifest `routes` + 校验器三条检查 | 文档与清单同一次提交，校验器立刻开始跑 |
| **P3 两个阶段** | `shape_with_fx.md`、`write_a_riff.md` + persona 的 R5/R6 两句 | 效果和 riff 是横切的，放最后接不会和路径打架 |
| **P4 用户层示范** | 往 `Documents/ErraSynth/Agent/skills/` 放一篇覆盖样本，验证 L2 真能用 | 用户可写是这套设计的卖点，早验早暴露 |
| **P5 模块面** | `modules` 命令 + `module_doc` / `module_set` + `gen_module_doc.py` | 前置最多，且要动 `Source/usermod/`，独立成阶段 |

验证沿用本线四关（增量构建 0 warning / 0 error、`tools/ai_provider_test.ps1` 的 `checks` 数、
命令级真机、端到端），外加：

- **预算关**：每次改 persona 后跑 `validate_agent_docs.py`，body 必须 ≤6000（P1 后应 ≈5474）；
- **热加载关**：`ERRA_SYNTH_AGENT_DIR` 下改路文档 → 不重编译 → 插件里看到（专治"文档改不动"）；
- **换路关**（只在真机暴露）：给一个"合成做不到"的请求，看它是否走 ② 且**说出来**；
  给一个"合成能做"的请求，看它是否**没有**滥用 ②。这是这轮最该测的一条。

---

## 8. 未决（需要你定）

| # | 问题 | 选项 |
|---|---|---|
| 1 | 路径的**名字**用英文还是中文 | A `borrow/sample/build`（与 persona 现文一致，改字少）；B `借用/采样/构建`（可读，但要改词表） |
| 2 | `explanation/routes.md` 要不要现在写 | A 写（解释"为什么三选一是有序的"，写得少但稳）；B 先不写（省一篇索引行） |
| 3 | riff 是**征询**还是**默认做** | A 先征询（R6，尊重用户）；B 音色完成后默认给一小段（更大胆，但会多做功） |
| 4 | `recipe/` 本期是否开 | A 开、只放 1 篇示范；B 只建目录不写文档 |
| 5 | path 3 按**乐器**还是**音乐种类**先分 | 建议先乐器（判据更客观：用户会说"像长笛"，不会说"像 city pop"） |

---

## 9. 文件地图：环节 → 文件 → 归属 → 可扩展性

配图三张见对话。下面是同一份内容的可检索版本，所有路径与行为都核到了行。

### 9.1 每个环节，AI 要调什么文件

| 环节 | 文件 | 层 | 怎么到手 | 现状 |
|---|---|---|---|---|
| — **常驻**（不属于任何环节，每轮都在） | `prompts/system.md` | L0 | 自动，全文 | ✅ |
| | `agent-notes/mine.md` | 用户 | 自动，全文 | ✅ |
| | 索引（每篇一行 `- id: when`） | L1+L2 | 自动 | ✅ 4 行 |
| **1 定路径** | `skills/howto/route_{borrow,sample,build}.md` | L1 | `load_skill` | ❌ 待写 |
| | 顺序：`agent_manifest.json` 的 `routes` | — | **不直接给模型** —— persona 点名 | ❌ 待加 |
| **2 主体** | `skills/reference/oscillators.md`、`globals.md` | L1 | `load_skill` | ✅ |
| | `skills/explanation/modulation.md` | L1 | `load_skill` | ✅ |
| | `skills/recipe/*.md` | L1 | `load_skill` | ❌ 目录待建 |
| **3 塑形** | `skills/howto/shape_with_fx.md` | L1 | `load_skill` | ❌ 待写 |
| | `Modules/<mod>/agent.md` | L3 | `module_doc`（新工具） | ❌ 待接线 |
| **4 交付** | `skills/howto/write_a_riff.md` | L1 | `load_skill` | ❌ 待写 |
| | `pattern_get` / `pattern_set` | 工具 | 直接调（不是文档） | ✅ 36 工具之一 |
| **5 记一笔** | `write_note` → `agent-notes/mine.md` | 工具 | 直接调 | ✅ |

### 9.2 四层归属与物理位置

| 层 | 物理位置 | 源在仓库哪里 | 谁写 | 进索引 | 用户能扩展 |
|---|---|---|---|---|---|
| **L0** persona | 编译进 exe | `Source/ai/prompts/system.md`（5996 字节） | 开发者 | 全文常驻 | ❌ **覆盖不了** |
| **L1** 文档 | 编译进 exe | `Source/ai/skills/**/*.md`（现有 4 篇） | 开发者 | 每篇一行 | ⚠️ 只能被同名 L2 覆盖 |
| **清单** | 编译进 exe | `Source/ai/agent_manifest.json`（2031 字节） | 开发者 | 不进（机器读） | ❌ |
| **L2** 用户文档 | `Documents/ErraSynth/Agent/skills/**` | — | **用户** | 每篇一行 | ✅ **零改动可用** |
| **笔记** | `Documents/ErraSynth/agent-notes/mine.md` | — | 用户 + AI | 全文常驻 | ✅ |
| **L3** 模块文档 | `Documents/ErraSynth/Modules/<mod>/agent.md` | — | 模块作者 | 不进 | ✅（需新工具） |
| **authoring** | `ERRA_SYNTH_AGENT_DIR` 指向的目录 | — | 开发者 | 替换整表 | ✅（开发/实测用） |

三种来源的叠加（`AgentKnowledge.h` 头部注释）：编译表 → `ERRA_SYNTH_AGENT_DIR` **整体替换** →
`Documents/ErraSynth/Agent/skills` **按 id 合并**。

### 9.3 用户能扩展什么：今天就能用的 vs 要接线的

#### 今天就能用，零改动

`Documents/ErraSynth/Agent/skills/` —— 目录由 `PluginProcessor.cpp:138` 建成，
**当前是空的**（已核：0 文件）。往里放一篇 `.md`，文件名即 `id`，带同一套 frontmatter：

- **新 id** ⇒ 追加进索引；
- **与内置同名** ⇒ 覆盖内置（`mergeById`）；
- **覆盖不了 persona** —— 这是 `mergeById` 的注释里明写的边界，persona 不在合并范围。

热重载按目录 mtime 检测，改完下一轮生效，不需要重编译。

#### 要接线才能用：模块文档

用户问的"以后每个新 wasm 模块配一份文档"，有两条路，代价不同：

| | 放哪 | 立刻可用 | 代价 |
|---|---|---|---|
| **A 当普通技能** | `Agent/skills/<mod>.md` | ✅ **今天** | 文档与模块分离（模块换目录/重装就丢）；索引多一行 |
| **B 随模块走** | `Modules/<mod>/agent.md` | ❌ 要 `module_doc` | 模块自包含，拷贝即带走 |

§5.4 选 B，理由是"模块自带文档、作者负责"。**A 是零成本做法，且它同时验证 L2 通道** ——
建议 P4 就拿 A 先验一次，再决定 B 是否值得那根线。

### 9.4 成本模型（为什么"加文档"不会撑爆 prompt）

每轮 system = persona（全文）+ notes（全文）+ index（每篇一行）+ liveState + 语言行，
顺序见 `AiPage.h:5528-5551`。

⇒ **加一篇文档，改的是索引的一行，不是 prompt 的一大段。** 固定开销随**篇数**走，不随每篇**长度**走。
所以 4000 字符上限是"每篇别写太长"，而"篇数"只值一行。

唯一的例外是 persona：它全文常驻，且已经 5950/6000。**任何要它承担的新句子，都必须先从别处腾出等量字符**
（§4 的预算账做的就是这个）。

---

## 10. 非目标（本期不做）

- **不做向量检索 / RAG**：理由见 `AI_AGENT_KNOWLEDGE.md` §1，语料规模不成立。
- **不做"AI 自己决定要不要换路然后静默换"**：换路必须说出来（§2 换路边）。
- **不改 L2 的机制**：用户层已经能用（按 id 覆盖、文件名即 id、热重载），本方案只是**用**它。
- **不把路径做成 C++ 枚举**：路径是知识不是代码，加一条路不该要重编译。

---

## 11. 用户层：能放多少篇、怎么放、能不能分文件夹

### 11.1 事实（每条核到行）

| 问题 | 答案 | 依据 |
|---|---|---|
| 可以多个吗 | **是，无数量上限**。同 id 替换、新 id 追加 | `mergeById`，`AgentKnowledge.h:342-368` |
| 可以分文件夹吗 | **是，递归任意深度** | `collect()` 用 `recursive_directory_iterator`，`:425` |
| 收哪些文件 | **只有 `.md`**，别的扩展名一律跳过 | `:432` |
| 文档的 id 是什么 | **文件名（去掉 `.md`）** | `:440` `path().stem()`；`:566` 拿文件名**覆盖**header 里的 `name:` |
| 文件夹名进 id 吗 | **不进**。`stem()` 只取路径最后一段 | `:440` |
| 改完要重编译吗 | **不要**，下一轮对话生效 | `userStampOf` 指纹 = 文件数 + 文件名 FNV-1a 的 XOR + 最新 mtime（`:573-579`、`:396-406`） |
| 能改 "它是谁" 吗 | **不能**。`type: prompt` 被丢掉 | `:563-564` 跳过 + `:359` 合并时再 skip 一次，两道闸 |
| 能覆盖某一篇内置文档吗 | **能**，用同一个 id | `mergeById:362-365`：同 id ⇒ 替换，`fromUser = true` |
| 非 ASCII 路径行吗 | **行**，且必须先 `u8path` | `:550` 与 `:459-463` 的注释：走 `.string()` 会在非 ASCII 用户名下静默读不到任何文档 |

### 11.2 一个真实陷阱：文件夹不是命名空间

`id` 只是文件名 ⇒ `my/pad.md` 和 `vendor/pad.md` 是**同一个 id**，
谁赢取决于 `recursive_directory_iterator` 的返回顺序，而**它不保证顺序**。

⇒ **文件夹是组织工具，不是命名空间。文件名必须唯一。**

内置层这条是硬校验的：`tools/validate_agent_docs.py:11` 明写
"base name collide even when they sit in different folders"，因为 `juce_add_binary_data`
会把目录丢掉。用户层没有校验器，但**运行时的 id 规则一模一样** —— 所以是同一个坑。

### 11.3 建议的目录形状

```
Documents/ErraSynth/Agent/skills/
├── my/                        自己写的
│   ├── my_bass_vocabulary.md
│   └── favorite_fx_chain.md
├── vendor/                    别人给的包，整包拷进来
│   └── some_pack.md
└── route_build.md             覆盖内置同名（放根目录也行，id 只看文件名）
```

三条规矩：

1. **文件名唯一** —— 文件夹不参与命名，撞名的赢家不确定；
2. **想覆盖内置就用内置的 id** —— 从 `Source/ai/skills/` 拷一份出来直接改内容即可，
   `name:` 已经等于文件名，不用动（`:537-539` 的注释就是为这个而写）；
3. **想改人设不行** —— `type: prompt` 的文件会被跳过。

### 11.4 内置层的文件夹有含义，用户层没有

| type | 内置**必须**放 | 用户层 |
|---|---|---|
| `reference` | `skills/reference/` | 任意位置 |
| `howto` | `skills/howto/` | 任意位置 |
| `recipe` | `skills/recipe/` | 任意位置 |
| `explanation` | `skills/explanation/` | 任意位置 |

映射在 `validate_agent_docs.py:66-72`（`TYPE_DIRS`），**只对内置层强制** ——
校验器扫的是 `Source/ai/`。用户层没有任何校验，文件夹纯属自用。

但**沿用同一套目录名最省心**：从内置拷出来的文档位置天然就对。

附一条内置层的硬规矩：`reference` 与 `recipe` **必须声明 `scope`**
（`validate_agent_docs.py:77` `TYPES_NEEDING_SCOPE`），这是参数漂移检测的基础。
用户写的文档不声明也不会报错，但声明了才会被漂移检测覆盖到。

---

## 12. 每环节的依赖（图 B 的可检索版）

这一节是**补充清单**：按环节看缺什么，就在那一行补。

| 环节 | 要加载的知识 | 要用到的工具 | 现状 |
|---|---|---|---|
| **常驻**（不属任何环节） | `prompts/system.md` + `agent-notes/mine.md` + 索引 | 自动注入，无需调用 | ✅ |
| **0 分类** | 不需要文档 | — | ✅ |
| **1 定路径** | `howto/route_borrow.md`、`route_sample.md`、`route_build.md` | `preset_list`、`generate_sample` | ✅ 三篇已落地（本轮） |
| **2 主体** | `reference/oscillators.md`、`globals.md`、`controls.md`、`explanation/modulation.md`、`recipe/*.md` | `set`、`list`、`mod_connect` | ⚠️ 前四篇有（`controls` 本轮新增），`recipe/` 目录待建 |
| **3 塑形** | `howto/shape_with_fx.md`（✅ 本轮；`Modules/<mod>/agent.md` ⏸） | `set`（效果族）、`module_set`（新，⏸） | ✅ 本轮落地 |
| **4 交付** | `howto/write_a_riff.md`（✅ 本轮） | `pattern_get`、`pattern_set`、`note_chord` | ✅ 本轮落地 |
| **5 记一笔** | 不需要文档 | `write_note` | ✅ |

三条读法：

- **只有"常驻"那一行不靠 `load_skill`。** 其余全部是"索引给一行 → 模型自己按名字取正文"。
- **0、5 两行已经完整** —— 分类不需要知识，记一笔只用 `write_note`。
- **`1`、`3`、`4` 三行已完整** —— 本轮把塑形与 riff 两篇补上，persona 也已指向它们；
  **`2` 只缺一个目录**（`recipe/`）；`3` 的模块侧那根线已 ⏸。

---

## 13. 本轮落地：persona 的 RP 框架

persona 现在的形状是**七节**，每节一个职责，节标题就是给人看的维护入口。

| 节 | 职责 | 实测字符 |
|---|---|---|
| 开头两句 | 身份（`a lead sound designer`）+ ErraSynth 是什么 + 工具语义（每次写入立即生效并回显） | 约 470 |
| `## Who you are` | 品味与自我要求：`you have taste`、宁可精确放三个参数也不乱设三十个、预制是起点不是答案 | 约 440 |
| `## How you work` | **路由器**（三路径按顺序、第一条合适的胜出、必须说出走了哪条）+ 指向三篇路文档 + **塑形**阶段 + **riff**阶段 | 约 1200 |
| `## What you always do` | 读后写（`list` 带前缀）、枚举写标签、成组移动（`set_many`）、给运动（包络/LFO 进目标）+ 交叉引用 `controls` / `globals` | 约 800 |
| `## How you write` | 口吻与长度：像刚做完的人而不是日志、一段话、不问反问、按提问深度答 | 约 700 |
| `## The language` | 回复语言跟随（原样保留） | 约 500 |
| `## What you remember` | notes 追加（原样保留） | 约 330 |
| `## Where the sounds live` | 四个库与 `library_*` 工具（原样保留） | 约 640 |

**body 实测 4720 / 6000，余 1280。** 改之前是 5950（余 50）。

### 13.1 为什么必须"先减重"

不是风格选择，是预算：**persona 从 5950 降到 4720 才有位置放路由器之外的东西**。砍掉的两块：

| 砍掉的 | 字符 | 去哪 |
|---|---|---|
| 三路径散文（无顺序、无判据、无退出） | ~806 | 换成 ~400 的路由器 + 三篇路文档 |
| 控制族前缀表、命名规则、单位、枚举、`list` 用法 | ~1200 | 新建 `skills/reference/controls.md` |

**不能塞进 `globals`**：它自己就 3845 / 4000，只剩 155。这是"新开一篇"而不是"并进已有"的原因。

### 13.2 路由器替代散文，差在哪

| | 改前（散文） | 改后（路由器） |
|---|---|---|
| 顺序 | 无 —— 三条并列，谁先读到看运气 | 硬顺序：`borrow` → `sample` → `build`，第一条合适的胜出 |
| 优先级归属 | "已经有一个近的"只是一句说明 | `borrow` 明确第一位，理由是"味道已经在那了" |
| 判据 | 形容词（"合成器到不了的声音"） | 落到可观察：真实房间、人声、被击的物体、带场所感的纹理 |
| 退出/换路 | 无 | 每条路文档有"何时换路"，persona 要求**说出换了哪条** |
| 知识落点 | 全在 persona，占 806 | 索引一行 + 按需取正文 |

### 13.3 两个新阶段

| 阶段 | 改前 | 改后 |
|---|---|---|
| **塑形** | 十个效果模块只在 `globals` 的参数表里出现过，没有任何"该做这个"的话 | 明确是阶段，且**是决定不是默认**；②的干声特别点出：混响/延迟/失真**之后按情绪加** |
| **riff** | 钢琴窗上一轮刚可写（`pattern_set`），persona 里零提及 | 明确在"他们要反复弹而不是只听一次"时**先征询**，`pattern_get` 先看已有内容再写 |

### 13.4 四篇新文档

| 文件 | type | body | 装什么 |
|---|---|---|---|
| `skills/reference/controls.md` | reference（需 `scope`） | 2364 | 控制表的**形状**：带槽号族 / 整名 / 命名规则 / 枚举写标签 / 会意外的单位 / `unknown control` 的排查法 |
| `skills/howto/route_borrow.md` | howto | 1669 | 先读**名字**再加载；比三个而不是一个；不要原封不动转交；不要改到面目全非 |
| `skills/howto/route_sample.md` | howto | 1796 | 判据（身份在"从哪录的"）；生成后**掏空合成器**；再按情绪加效果；干声是起点不是终点 |
| `skills/howto/route_build.md` | howto | 2060 | **波表优先**；振子→滤波→包络→调制→效果；`make_a_pad` 是这条序列的具体数 |

三篇路文档同一套四段：**何时走这条 / 序列 / 会怎么错 / 完成判据**。加第四条路 = 一个文件 + manifest 一行。

### 13.5 附带修掉的一处不一致

`Source/ai/AgentKnowledge.h:741` 有一个**硬编码兜底 persona**（BinaryData 无 persona 且无用户层时用）。
它原本自称 `the AI assistant inside ErraSynth`，与本轮的身份矛盾。这不是死代码 ——
`ERRA_SYNTH_AGENT_DIR` 是"**整体替换**（replaces the table outright）"，指向一个没有 `system.md` 的目录
就真的会走到它。已改为 `the sound designer inside ErraSynth`，且刻意**只留一句身份 + 一条纪律**，
不做第二份完整 persona（两份同文必漂移）。

---

## 14. 本轮验证（四关）

| 关 | 判据 | 结果 |
|---|---|---|
| 文档校验 | `tools/validate_agent_docs.py` | **8 documents + persona，0 FATAL**；`--params` 仅 1 条 WARN（刻意的族前缀示例，已改为裸写） |
| 增量构建 | `scripts/build-line.ps1` | **127 TU / 0 error / exit 0**；唯一 warning 是共享树 `D:/vital` 的既有 C4267，不指向本笔 |
| 离线断言 | `tools/ai_provider_test.ps1` | **508 / 508**（persona 的 5 条硬断言：>500 字符、含 `ErraSynth`、不含 `Current preset` / `lfo_1_rate` 等） |
| **真机端到端** | `_ws/_e2e_persona.py`（桩 provider 抓取实例实际发出的 system message） | **0 failed**：system message 6131 字符，**七节标题 8/8**、三路径名 3/3、三篇路文档名 3/3、`controls`、riff 与塑形措辞、索引前言与 4 条新索引行 —— 全在；对 `route_build` / `route_borrow` / `controls` 各发一次 `load_skill`，**正文真取到**（2060 / 1669 / 2364 字符，各自含特征句）；设置文件前后**字节相同**（该轮只读） |

装机：muse 槽 23 项校验全 OK、`all destinations match the build output`，
备份 `D:/errasynth-archive/installed-backups/20261016-230653`。已装产物 `grep -a` 反查：
新措辞 5/5 命中，旧措辞 3/4 归零（剩的那条就是 §13.5 的兜底，改动后亦归零）。

---

## 15. 还需要补什么（按优先级）

### 归拢：后面每一件事只有三种性质

| 通道 | 是什么 | 清单里 | 代价 |
|---|---|---|---|
| **补知识** | 告诉它"怎么做"（persona / 文档 / recipe） | A1–A3、B1–B7（**10 项**） | 纯写作，不碰构建 |
| **补能力** | 告诉它"能碰什么"（工具 / 可见性） | C1–C4（4 项） | 要碰 C++，重建重装 |
| **补判断** | 只有你能定的取舍 | D1–D4（4 项） | 一句话，但会改 A/B/C 的写法 |

**这不是并列清单，有先后**：

- **C1 → A4**：wasm 模块今天对 AI 完全不可见。C1 不做，A4 那句"模块列可查"就是空话。**（2026-10-16：C1/C2 搁置 ⇒ A4 随之暂缓）**
- **D3 → B4**：`recipe/` 本期开不开，决定 B4 写不写。
- **B1、B2 先于 B3/B4/B5**：塑形与 riff 是三条路都要走的公共阶段，其余都是单条路的补充。
- **C2 依附 C1**：模块文档的漂移检测，没有 C1 的接口就无处挂。

⇒ 结论：这**不是一份无限加东西的开放清单**。今天 AI 的"傻"已经收掉两个大头（工具 27→36；persona 重写为七节 + 4 篇路文档），后来又补上塑形、riff、measure、refine 四篇。16 项里 **10 项是纯写作**（B1/B2/B6/B7 已完成，余 6）；只有 C1 一项是结构性能力缺口（现搁置）。

**⏸ 搁置（2026-10-16 用户决定，留着记得）**：**C1**（wasm 模块对 AI 可见）、**C2**（模块文档漂移检测），以及依赖 C1 的 **A4**。C3（曲线进快照）、C4（调律载入）与 D1–D4 不受影响。

### A. persona 里还缺的（余量 **245**，只够一条）

> 2026-10-17：persona 从 5111 涨到 **5755/6000**（加了 `refine` 与 `measure` 两条
> `load_skill`，以及"你不像他们那样听见，你读"这句）。**A1 已由 `measure` 那句纪律
> 替代**，所以剩下的 A2 若要加，必须先从别处减 —— A 这一栏现在不是"还能塞"，是"要换"。

| # | 缺什么 | 为什么 | 估计 |
|---|---|---|---|
| A1 | ✅ **"改完要确认"这条纪律**（2026-10-17 落地，形式是 `measure`） | "先听"在实现上等于"先测"：persona 现在明说"一个测量在改动前、一个在改动后；两次改动配一次测量分不清是谁干的" | ~400 字符（已付） |
| A2 | **两次没做对时怎么办** | 现在只有 `unknown control`（在 `controls` 里）。"声音还是不对"没有指引 —— 是换路还是继续拧 | ~120 字符（要先减重） |
| A3 | **多请求时的节奏** | 用户一次说三件事时，是逐件做还是问先做哪件 | ~110 字符（要先减重） |
| A4 | ⏸ **模块可用性的一句话**（随 C1 暂缓） | 塑形阶段现在只提效果族。wasm 模块一旦对 AI 开放（见 C1），persona 需要一句"还有一个模块列可查" | ~80 字符 |

### B. 文档层（纯写作，工具都已到位）

| # | 要写的 | 说明 |
|---|---|---|
| B1 | ✅ `howto/shape_with_fx.md`（本轮落地） | 塑形阶段的**判断**：缺哪一段（频率/时间/空间）→ 九个效果按**面板分组**归类 → `effect_chain_order` 写成禁令。参数与范围不重复，归 `globals.md` |
| B2 | ✅ `howto/write_a_riff.md`（本轮落地） | riff 阶段：步/ticks 换算、`pattern_get` 先读（`pattern_set` 替换整卷）、律动与力度、`pattern_export` 出 .mid 的出口 |
| B3 | **三篇路文档的深化** | `route_borrow`：库很大时怎么挑（名字排序/过滤策略）；`route_sample`：`generate_sample` 的 prompt 怎么写（现在只有一句"说它是什么"）；`route_build`：常见音色（bass / lead / pluck / FX）各自的起点 |
| B4 | `recipe/` 目录 + 第一篇 | manifest 已声明 `recipe` 这个 type，但**目录根本没建**。recipe = "一组具体数值"（"一个 90 年代 hoover"、"一个 dub stab"），是 P3 分乐器/音乐种类扩展的地方。`recipe` 类型**必须声明 `scope`** |
| B5 | `explanation/` 再补 | 现在只有 `modulation`。可加"滤波器模型为什么听起来不同""包络形状怎么影响感知" |
| B6 | ✅ `howto/measure.md`（2026-10-17 落地） | 12 个数的读法与三个习惯（前后各测一次、两次测量之间只改一处、小变化不是结果）；8 段边界的真值；`bandsDb` 是**份额不是电平** |
| B7 | ✅ `howto/refine.md`（2026-10-17 落地） | **形容词 → 参数**的映射表（太亮/闷/薄/糊/脏/软/干/远/窄/死），每行给出"改多少"与"哪个数确认"；四步循环以 `measure` 收尾 |

### C. 代码层（要碰 C++）

| # | 要做的 | 现状与代价 |
|---|---|---|
| C1 | ⏸ **让 wasm 模块对 AI 可见**（2026-10-16 搁置） | 今天**完全够不到**：`user_mod_<k>_param_<j>` 不在 `synth_parameters`（不是引擎"控制"），也没有任何 `module_*` 工具。前置已备：宿主有 `UserParamInfo{address, min, max, init, is_bool}`，模块 `.json` 里有 `ui`。估**一条控制端命令 + 三个工具**（list / set / doc），不是新子系统 |
| C2 | ⏸ **模块文档与参数漂移检测**（随 C1 搁置） | 每出一个模块配一份文档（你说的）：骨架可从模块 `.json` 生成，人只填"何时用/怎么听"；校验器把文档里的 address 与 `.json` 比对（把控制端已有的漂移检测搬到模块上） |
| C3 | **`mod_curve` 进 undo 快照** | 上一轮标出的已知边界：曲线有槽号但快照里没它的位置，所以只改曲线的一轮**不会出现撤销按钮**。服务端已备好 `mod curve op=list` |
| C4 | 调律（tuning）无载入代码 | 上轮反向盘点发现的第二个功能缺口 |

**⏸ = 已搁置**（2026-10-16 用户决定先不做）。搁置**不是取消**：C1 的前置（宿主 `UserParamInfo`、模块 `.json` 的 `ui`、控制端漂移检测）都保持原样不动，随时可以捡起来。

### D. 要你定的

| # | 问题 | 我的倾向 |
|---|---|---|
| D1 | 这个设计师**要不要名字**（RP 的强度） | 先不要。名字会让模型在回复里自称，而 pane 很窄。但你若要更强的"人格"，这是最直接的一刀 |
| D2 | riff 是**先征询**还是**默认做** | ✅ **已定（2026-10-16）：先征询** —— 写进用户工程里的事，不该默认发生 |
| D3 | `recipe/` 本期开不开 | 建议开（它是 P3 的落点），但**等 B1/B2 之后**：塑形与 riff 是每条路都要走的，recipe 只是路 3 的补充 |
| D4 | path 3 按**乐器**还是**音乐种类**分 | 先按乐器 —— 判据更客观（"低音"比"techno"好判定） |

---

## 16. 本轮（2026-10-17）：让 AI 有耳朵

模型"傻"的三个缺口里，前两个是文档（`refine` 的形容词表、`measure` 的读数法），第三个是结构性的：**它听不见，也测不到**。这一节记的是第三个怎么补的，因为补法不是新功能，而是把一个早就写好、被一句话关掉的东西打开。

### 16.1 被关掉的是什么

`Source/ControlServer_Analyze.cpp` 原本整族拒绝：

```
if (cmd == "analyze" || cmd == "render" || (cmd == "preset" && … == "scan"))
    return fail ("analysis tools are disabled (they froze the UI; need a worker thread)");
```

而实现整段留在同一个文件的 `#if 0` 里 —— 包括 `processor.analyseLoadedPreset()`，它内部**已经** `suspendProcessing(true)` + `ScopedLock(getCallbackLock())`，自己把引擎借走。`PluginProcessor.cpp` 的 `analysisToJson()` 也一直在产 12 个字段。

⇒ 缺的从来不是渲染能力，是**一个不在消息线程上的调用点**。旧代码用 `MessageManager::callAsync` 把渲染推回消息线程，那才是冻 UI 的原因。

### 16.2 为什么不另起线程

`ControlServer::dispatchLocal()` 在**调用方的线程**上直接 `dispatch()`：

- 外部客户端 ⇒ 控制服务器的 socket 线程；
- AI 页的工具调用 ⇒ AI 页自己的 worker 线程（`AiPage::run()`）。

两条都**不是**消息线程。所以 `handleAnalyze` 里直接调 `analyseLoadedPreset()` 就够了，不需要新线程、不需要队列。这也是把它放在这里而不是 AI 页的原因：一条命令 + 一个工具，两个入口共用同一段代码。

`preset action=scan` 不在此列 —— 它一直是 `handlePreset` 的，且不渲染（只导入预设并 diff 参数），所以这次没动它。

### 16.3 代价（写进文档，不藏）

渲染期间引擎被 suspend、回调锁被持有 ⇒ **宿主音频线程会阻塞，用户听到一次短促的停顿**。离线渲染 1.5 s 音频只花几十毫秒而不是 1.5 秒，所以可用，但不是免费。

⇒ 由此产生一条**纪律**，写进了 persona 与两篇文档：**一个想法测一次**，不是每个 `set` 都测；两次测量之间只改一处，否则分不清是谁干的。

### 16.4 十二个数读什么

| 字段 | 回答什么 | 对应"太…"的判断 |
|---|---|---|
| `rmsDb` / `peakDb` | 多响 | 太吵 / 太轻 |
| `crest` | 峰值比 RMS | 有冲击力 ↔ 被压扁 |
| `attackMs` | 到最响 1 ms 的一半要多久 | 太软 / 太糊 |
| `centroidHz` | 频谱重心 | 太亮 / 太闷 |
| `bandwidthHz` | 围绕重心的展开度 | 单薄 ↔ 噪声化 |
| `bandsDb` × 8 | **份额**（不是电平） | 太薄（0–1 段）/ 太糊（1–3 段）/ 太刺（5–6 段）|
| `sideToMidDb` / `correlation` | 立体声宽度 | 太窄 / 太宽 |
| `zcr` | 每秒过零数 | 太脏 |
| `fingerprint` | 全部量化后的短哈希 | 改完到底动没动 |
| `silent` | 是不是根本没声 | 振荡器关着 / 滤波器关死 |

8 段边界是 40 Hz 到 Nyquist 的**对数等分**（每段 ≈1.14 个八度），44.1 kHz 下约 40 / 88 / 194 / 427 / 939 / 2067 / 4551 / 10017 Hz。这组数字写进了 `measure.md`，因为模型最容易犯的错是把 `bandsDb` 当电平读。

### 16.5 它**不是**"能听了"

必须说清楚，否则这条能力会被高估：

- 测量回答"变了多少、往哪个方向变"，**不回答"好不好听"**。好听的判据在用户耳朵里，这是本设计里唯一搬不走的一环。
- 引擎不是位精的：同一 patch 测两次就有小幅散布。所以文档明写"零点几个 dB 不是成果"，并且 `fingerprint` 只在**同 `note`/`seconds`/`velocity`** 的两次调用之间可比。
- 它测的是**一个音**的静止状态。演奏性（连奏、力度分层、释放尾巴在句子里的样子）仍然测不到。

⇒ 正确的说法是：**把"写完靠想象"换成"改完能对账"**，不是"AI 会听了"。

---

## 17. 会话与撤销的寿命（2026-10-26）

### 17.1 问题：关一次窗，忘一个人

`convo_`（`std::array<Json,128>` + `convoIdx_`）原本是 `AiPage` 的成员，而 `AiPage`
是 editor 的子组件（`ErraSynthEditor.cpp:4868` 由 editor `new`，`:5326` 挂 tab）。
editor 在宿主关窗时被析构 ⇒ 会话、transcript、撤销栈一起消失。全文没有一处落盘，
`getStateInformation` 只写三段（引擎状态 / 用户模块 / 钢琴卷），一个字都没留给 AI。

用户看到的是"关掉窗口再打开，聊天记录没了"；实质是**模型的上下文清零**——重开之后
它对自己的上一句话毫无记忆。

### 17.2 两半，两种寿命

| | 存哪 | 活多久 | 为什么 |
|---|---|---|---|
| **会话** `messages_` | processor + 磁盘 | 跨窗口、跨宿主重启、跟工程走 | 它是"这个工程聊过什么"，重开时应该还在 |
| **撤销栈** `undo_` | 只在 processor 内存 | 跨窗口，**不跨重启** | 一步 undo 是某一瞬间的引擎快照；重启后引擎是工程文件说的样子，恢复昨天的快照是在跟工程打架 |

代码在 `Source/ai/AiSession.h`（`osai::AiSession`），由 `ErraSynthAudioProcessor` 持有，
`aiSession()` 暴露给页面。页面只留一个引用 `session_`。

### 17.3 为什么会话不塞进工程状态

照 `notePattern_` 的先例（`getStateInformation` 第三段）再加一段是可行的，但取舍不对：

- 一段对话轻易到 MB 级，宿主每次自动保存都拷一遍；
- 工程文件发给别人 = 把私人对话打包送人；
- 而工程真正需要记住的只有"这是哪次会话"。

⇒ 工程状态里只写**一个 id**（第四段，~40 字节）。会话本身在
`%APPDATA%/ErraSynth/ai/sessions/<id>.json`，保留最近 **20** 份，写入是"先写 .tmp 再替换"，
所以自动保存不会读到半截文件。

★ 第四段为空串 = 这个工程比本功能老（与第三段同一套约定）。**空串与"空会话"必须可区分**，
所以活着的实例永远不会写空 id（构造时就 `startFresh()`）。

### 17.4 standalone 为什么特殊

DAW 里 id 由工程带着走。standalone 没有工程文件——但**它有自己保存的一份状态**（JUCE 的
`StandalonePluginHolder` 在 `init()` 里 `reloadPluginState()`），所以"拿到一个没有 id 的状态"
既可能是旧工程、也可能是 standalone 的旧状态。两种处理必须相反：

| 场景 | 四段为空时 |
|---|---|
| DAW（`isStandaloneApp()` = false） | **新建会话**（这是另一首歌，不许继承） |
| standalone（= true） | **恢复最近一次**（`last.json` 指向的那份） |

`resumeLast()` 只在 `!claimed_` 时工作：一旦 `adoptId()` 被调用过，这个实例就"有主"了，
不会再回头捡别人的会话。★ 顺序是这个机制的全部正确性——`claimed_` 必须在 resume **之后**才置位
（踩过，见 `AGENT_PITFALLS.md` §12）。

### 17.5 transcript 是派生的，不是存下来的

重开时 `AiPage::restoreTranscript()` 从会话重放出气泡与工具卡，走的是**同一条 `Line` 队列**
（`push` / `pushToolStart` / `pushToolDone` ⇒ `drainQueue`），所以恢复出来的样子和现场长的是同一套代码画的。

**不还原**（有意）：`note` / `error` 两类临时行（"last round"、"stopped"、socket 错误——它们说的是
"那一刻"，不是"那次对话"）和每一步的耗时（恢复的卡片传 `millis = -1`，卡片本来就把这个值当"没有时间可显示"）。

### 17.6 一处必须防的残缺

一轮被切断（窗口在"模型要了工具、工具还没回"之间关掉，或者用户按了 STOP）会在会话里留下
**assistant(tool_calls) 的回复条数不够**：要了 2 个工具，只回来 1 个。provider 直接 400 拒掉
整个请求（`an assistant message with 'tool_calls' must be followed by tool messages responding
to each 'tool_call_id'`），而这条错误读起来像密钥或地址写错了 —— 用户完全看不出这是"你上次
按了 STOP"，也看不出问题出在哪一轮。

切点有三个，收口也必须三个（2026-10-29 补）：

| 切在哪 | 谁收 | 怎么收 |
|---|---|---|
| 用户按 STOP，两个工具之间 | `runToolCalls` 自己 | 给没跑到的调用各补一条 `{"error":"not run: ..."}` 的 tool 回复 |
| 关窗/强杀，worker 猝死 | `save()` | 写盘前先清，盘上不留半轮 |
| 盘上的旧文件（这一版之前写的） | `load()` 的两个调用点（`start` / `resumeLast`） | 同上 |
| 打断后没关窗，直接再发 | `send()`，追加新问题**之前** | 同上 —— 这条路径根本不经过 `load` |

`AiSession::dropIncompleteRounds()` 是**全数组**扫描，不是只看尾巴。原因不是性能上的洁癖：
下一条 `user` 会落在半轮**后面**，尾巴就成了一个再正常不过的 `user`，任何"从尾部倒着走"的
检查都看不见它。2026-10-29 那次就是这个形状 —— 会话文件 `10fff319….json` 里
`[18]` 一条 assistant 带 2 个 `tool_calls`、`[19]` 只有 1 条回复、`[20]` 是用户新问的
"怎么样了"，于是**每发一次 400 一次，只有关窗重开才恢复**（重开走了 `load` 那一格）。

同一天还有一件事：`save()` 原来那条注释写着"保存路径没时间做聪明事，清理放加载"。这句在
**强杀**下是错的 —— 强杀的线程不展开栈，`OnExit` 根本不执行，所以"保存路径做不做"也就无所谓；
真正需要它的是**没有被强杀的那条**（正常 STOP、异常退出），而那条恰恰有的是时间。

### 17.7 验收

`tools/ai_session_probe.py`：跑一整轮 → **杀进程**（不是正常退出，这样"存下来的"只可能是
每轮结束时那一次保存）→ 冷启动 → 读第二次请求的 `messages`。判据 16 项，其中三项是关键：
第二次请求里带着第一次的问题、带着 3 条 tool 回复、stub 因此不再要求重跑一轮。

2026-10-29 加了两处，都针对 §17.6：

- **stub 现在会拒**（`tools/ai_measure_stub.py` 的 `pairing_problems`）：一条 assistant 要了 N 个
  工具却少于 N 条回复，或缺一条 `tool_call_id`，一律 400 + 写一行 `__pairing_problem__`。
  在此之前 stub 对消息结构完全不看 —— 于是"会话已经不可能被 provider 接受"这件事，在
  所有离线检查里都是绿的，只有用户能发现。
- **run C**：往会话文件里直接写一个"2 个调用、1 条回复、后面还跟了一句 user"的中间残缺，
  冷启动，看第一次请求。断言的正是这次报错的形状：半轮不在请求里、它的两个 id 不再出现、
  被它埋住的那句 user 还在、之前那 3 条 tool 回复没被连坐丢掉；最后再读一次盘上的文件，
  确认 `save` 收口之后的版本也是干净的。

★ 探针**不能**靠改 `%APPDATA%` 隔离：JUCE 走 `SHGetKnownFolderPath`，环境变量被无视
（踩过，见 `AGENT_PITFALLS.md` §12）。它现在的做法是真实目录 + 前后快照 + 结束还原。

### 17.8 一轮没跑完就关窗，worker 会停在哪（2026-10-28）

会话活过窗口之后，"关窗"这件事多了一层：页面死了，**线程可能还活着**，而它够得着的东西
（会话、锁）现在归 processor，比页面活得久。所以关窗路径上要先问的不是"等不等"，而是
"它此刻停在哪种位置"。

| 停在哪 | `abort()` 能否打断 | 退出要多快 |
|---|---|---|
| provider socket 读（等响应体） | 能，砍流即返回 | 毫秒 |
| provider connect 中（等响应头） | 2026-10-07 起能（`send()` 自己建流并提前发布） | 毫秒 |
| **`executeTool` 里** | **不能**：没有 socket，`threadShouldExit()` 只在工具之间读 | **整个工具跑完** |

第三行是 2026-10-28 那次"卡死 + 闪退"的主因：一个跑 20 秒的工具，配 `stopThread(15000)`
的超时，必然走到 JUCE 的 `killThread()` 强杀；强杀的线程不释放锁，而 `AiSession::convoLock_`
现在跨页面存活 —— 于是下一次开窗第一次取会话就永久等。

同一轮里还有第二个、与线程无关的错：`runGeneration` 的 `callAsync` 捕了 `this` 和四个栈对象
的引用，而等它的循环带 `threadShouldExit()` 出口。关窗 → 循环 break → 栈帧销毁 → 回调晚到。
**这两件事共用一个前提**：关窗时栈帧不可以先于已排队的回调消失。详见
`AGENT_PITFALLS.md` §13。

由此得出两条设计约束：

1. **凡是从 worker 发到消息线程的回调，只能拿值和 `SafePointer`。** 引用捕获只有在"一定能
   等到 done"时才成立，而"一定能等到"和 `threadShouldExit()` 天然矛盾。
2. **消息线程不应该等 worker。** 现在的 `stopThread(15000)` 是在消息线程上等一个可能正在跑
   工具的线程，等不到就强杀 —— 强杀是这整族问题的上游。正确形状是 worker 自持一份收尸上下文
   （`FxBridge` 已经这么做了：析构立刻返回，桥自己活到请求结束），析构只负责发信号。

A 轮（2026-10-28）只落了第 1 条，外加把退出信号提到析构最前面、不再静默吞掉 `stopThread`
的返回值。第 2 条要动析构结构，单独一轮做，并且用 `tools/vst2_ai_close_probe.py --mode silent`
实测关窗耗时（那次探针在 2026-10-07 测出的对照组是 `dt=+9062 ms → +16 ms`）。

### 17.9 音也和会话一样，活得比页面久（2026-10-29）

17.2 那句"两半，两种寿命"漏了第三样东西：**按下去的音**。`note_on` 写进的是
`engine().getKeyboardState()`，归 processor；于是它和会话一样跨页面存活，却没有会话那套
"存在文件里 + 加载时修复"的待遇 —— 它连一句"这是我按的"都没有。

用户报的是"有时候会弹，有时候**一直弹**，关窗还在响"：

| 断点 | 谁该松手 | 之前谁松了 |
|---|---|---|
| 模型 `note_on` 后直接作答 | 回合结束 | 没人 |
| STOP 落在两个工具之间 | 停止按钮 | 没人 |
| 关窗 / FL 最小化（§13.3） | 析构 | 没人 |

做法不是"回合结束后 `allNotesOff`"，而是**记一份 AI 自己按下的 `(channel, note)`**，
回合收尾只松这一份。差别在于 `allNotesOff` 会把用户手上正在弹的音一起掐掉 —— 一个后台
动作不应该动用户的手指。表放在 `ControlServer`（它才是按下音的那一端，且和 processor 同寿），
四个松手口见 `AGENT_PITFALLS.md` §14。

模型侧的措辞跟着改了：`note_on` / `note_chord` 的描述直接写明"你的回合结束时会松开"，
否则模型会留下一个和弦再对用户说"你听"，而那句话必然落空。

### 17.10 试音可以关掉（2026-10-29）

17.9 让 AI 按下的音一定会松手，但松手解决不了"我不想让它在我录音的时候出声"。
SETTINGS 里多了一个开关：**AI MAY PLAY THE KEYBOARD**，默认开。

两条闸，不是一条：

| 闸 | 位置 | 挡住什么 |
|---|---|---|
| 工具清单 | `AiPage::toolsForRequest()` | 模型根本看不见那四个工具，所以不会去试 |
| 执行前的拒绝 | `AiPage::executeTool()` 开头 | 已经在线上的那一轮仍然带着工具名，这一闸让它**说不能**而不是**照弹** |

只做第一闸是不够的：工具清单是请求时算的，而开关可以在一个回合进行中被翻掉，
那一轮的 `tool_calls` 已经发出去了。只做第二闸也不行 —— 模型会先花一轮去调一个
它本来就不该有的工具。

三个细节都不是随手定的：

- **清单在请求时算，不在构造时算。** `buildTools()` 只建一次，`tools_` 是死表；
  SETTINGS 是同一个编辑器里的另一个面板，翻开关不会重建 AI 页。把过滤放在
  `postChat()` 里，开关下一次发消息就生效，不用关窗。这条值得单独记，见
  `AGENT_PITFALLS.md` §15。
- **`measure` 不在四者之内。** 它离线渲染、不发声，所以留着 —— 关掉的是"出声"，
  不是"知道自己做出来的东西什么样"。这是 model 唯一不靠猜的验证手段，跟着一起关
  等于把 `17.6` 那套"每改一次测一次"的纪律废掉。
- **提示词补一句。** `howto/` 里好几篇写着"弹一下听"，那是这些年唯一的验证方式。
  开关关掉后那些句子成了模型做不到的指令，所以 `systemPrompt()` 在开关关掉时
  追加一行，说明改用什么。**只在关掉时追加**：默认路径的提示词一个字节都不变，
  这是"不改变默认行为"的另一种说法。

验收是 `tools/ai_note_probe.py` 的第二段（第一段验松手）：同一个 exe 用一份临时
settings（`ERRA_SYNTH_SETTINGS_DIR`）再跑一遍，要求请求里没有那四个名字、`measure`
还在、而替身模型硬发的 `note_chord` 被拒成 `error` 且事后 `release` 报 0。

### 17.11 控制口对模型说的话，决定了它要几轮才能改对（2026-10-29）

用户贴来两条报错：`unknown control: reverb_mix` 和 `mod_set` 的 `no such connection`。
两条都不是故障 —— 都是**模型写错了名字，而端口没有告诉它对的**。这跟 17.6 的残缺是
同一类：一次调用失败之后，模型手里还剩几个回合，取决于错误里给了多少信息。

| 名字规则 | 谁在用 | 现状 |
|---|---|---|
| 引擎名 `filter_1_cutoff` | 全部命令 | 精确命中 |
| 显示名 `Filter 1 Cutoff` | `get` / `set` / `set_many` | 命中（忽略大小写） |
| 标识符化的显示名 `reverb_mix` | 谁都不认 | **本轮补上**（`Reverb Mix` 就是 `reverb_dry_wet`） |

第三种才是模型真正会写的：它从 `get` 的回复里读到 `"display": "Reverb Mix"`，
接着要写一个参数名，于是把空格换成下划线。**给它看一个标签，它就会把那个标签当标识符用** ——
这是标签与标识符共用一套字符串的必然结果，不是模型的失误。

所以规则从"两套拼法"变成"三套"，并且**折叠后撞车就不解析**：猜错一个控制比拒绝更糟，
拒绝还会附候选。`mod_connect / mod_set / mod_curve / mod_disconnect` 的目标现在和
`set` 走同一个解析器 —— 一个名字在端口里只能有一种含义。

另一半是拒绝的形状。三种信息让一次失败可恢复：**候选名字**、**当前状态**、**取值范围**。
`reset` 是最坏的例子：前缀拼错时它一条都不匹配，然后回 `{"ok": true, "reset": 0}` ——
报成功、什么都没改，用户听到的还是旧音色，而模型以为改完了。现在它报错并给前缀候选。

还有一处纯计数问题：`mod_connect` 回的 `index` 从 0 数，`mod_curve` 的 `slot` 从 1 数，
而 trace 卡片把 `index` 印成 `"slot N"`。模型照抄，改的是相邻那条的曲线 ——
差一、方向固定、完全静默。现在两个数都回，卡片印 `slot`，`mod_curve` 两个都收。

验收 `tools/errasynth_name_probe.py`（15 项，只走控制口，不用模型）。
