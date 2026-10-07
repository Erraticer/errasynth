# AI Agent 知识库（L0/L1/L2）落地方案 — v2

状态：**设计稿，但 L0/L1/L2 三层都已落地**（本文保留的是裁决理由与落地记录，不是待办）。
- L0 + L1（§8/§9/§10）→ `0d0b064`，已在 `main`。
- L2 用户覆盖层（§2.1）→ `main`，2026-10-05，落地记录在 §13 P3。
- 原始适用线：`ws/agent-preset`（worktree `D:/errasynth-ws/agent-preset`）；**L1/L2 现在随 `main`**。
- ⚠️ 那条线另有一个并存设计：**"记忆"（notes）**，路径 `Documents/ErraSynth/agent-notes/mine.md`，
  与 L2 的 `Agent/skills` 拼法不一致 —— 合并前的统一建议见 §2.1 末尾。

基线：`Source/ui/AiPage.h` @ `945db2d`（2425 行）。
v1 存档：`git log -- docs/AI_AGENT_KNOWLEDGE.md`。

**v2 相对 v1 的变更**（v1 已裁决的部分一律保留，未回退）：

| 新增 | 触发 |
|---|---|
| §1 社区方案对照（借什么、不能借什么） | 用户提问 |
| §2 三层之外补一个"快于发版"的层 | 用户要"更灵活" |
| §3 文档分四类 + **各自什么会强制它更新** | 用户要"更新很多调制文档 / 模块更新说明要跟上" |
| §4 `agent_manifest.json` + 表自动生成 | 同上 |
| §6 **漂移检测**（scope / 参数引用 / 覆盖率） | 用户要"模块更新说明也要跟上" |
| §7 写作循环（含 v1 漏掉的缓存失效） | 用户要日常能改 |

---

## 0. 要解决什么

现在 agent 的全部知识（人格 + 领域规则 + 工具用法）硬编码在
`Source/ui/AiPage.h:2112` 的 `systemPrompt()` 里，约 1500 字。后果：

1. 改一个字要重编译整个插件 —— **沉淀不下来**；
2. 无法单独版本化、无法随 release 分发、无法让用户叠加自己的配方；
3. 知识只能一直长在 prompt 里，**上限就是上下文预算**。

用户已明确的三个具体诉求，本方案必须直接回答：

| 诉求 | 本方案的回答 |
|---|---|
| 后面要更新**很多调制类说明文档** | §3 分类 + §4 一文一文件 + §9 索引按需加载（知识量无限、常驻成本按条数走） |
| **模块更新了，说明也要跟上** | §6 漂移检测：`scope` 前缀 + 参数引用 + 覆盖率报告，把"该改哪篇"变成脚本输出 |
| 常见音色的**思路和制作流程**也要补 | §3 的 `howto/` 与 `recipe/` 两类，各自有明确的更新触发条件 |

**非目标（本期不做）**：跨 session 记忆、反馈落盘、微调。本方案只保证它们有地方挂。

---

## 1. 社区已有方案：借什么，不能借什么

这一节是选型依据，不是文献综述。每条都写明"我们环境不同在哪"。

| 来源 | 可借鉴 | 不能照搬（我们的环境不同） |
|---|---|---|
| **Anthropic Agent Skills**（2025-10 发布，2025-12-18 成为开放标准，由 Agentic AI Foundation 托管，`agentskills.io`） | 目录式 skill + 入口文件；**三级渐进披露**：元数据常驻（每条约 100 token）→ 正文按需（<5k token）→ 附件零成本；`name` + `description` 是**唯一的触发面**；正文保持 <500 行，靠引用文件扩展 | 它的第三级靠 **bash + 文件系统**读文件。我们的 agent 跑在插件进程里，**没有 shell、没有文件系统授权** → 第三级必须做成**工具**（`load_skill`，将来再要更细就加 `read_doc`）。这是最根本的一处改造。 |
| **AGENTS.md**（Linux Foundation 托管，60k+ 仓库，24+ 工具原生读） | 优先级模型：**离得近的赢**，用户显式指令覆盖一切；纯 Markdown、无 schema、无必填字段 | 它是"给写代码的 agent 看仓库"，我们是"给产品里的 agent 看合成器"。载体完全不同，但**优先级模型原样可用**（→ §2 的 L2 > L1）。 |
| **Cursor `.mdc` rules**（4 种激活模式） | 四种激活模式：`alwaysApply` / 按 **glob** 自动附着 / 按 **description** 交由 agent 判断 / `@` 手动调用；规则 <500 行；团队 > 项目 > 用户的优先级 | 我们**没有"正在编辑的文件"**，glob 无从谈起。→ **把 glob 换成参数前缀**：`osc_1_*`、`filter_1_*`。这是我们特有的对应物，也是 §5 `scope` 字段和 §6 漂移检测的由来。 |
| **Diátaxis**（文档四分类） | tutorial / how-to / reference / explanation 四分法：不同目的的文字不要混在一个文件里 | 直接可用，但要**按"谁强制它更新"重排**（→ §3），否则分类只是标签，不产生维护动力。 |
| **docs-as-code**（Swimm smart tokens / Sphinx doctest / oasdiff breaking / Spectral） | 文档与代码同一个 PR；**可机检的耦合**（token 绑定代码符号、示例在构建期真的执行）；把"文档 review"从通读全文变成**读 diff** | 我们没有 OpenAPI / 函数签名这种天然契约。**但我们有一张参数表** —— 它就是我们的契约（→ §6）。 |

### 三条研究结论（用来定设计，不是装饰）

1. **不能把文档全塞进 prompt，也不能靠模型自动生成文档。**
   Gloaguen et al.（2026，138 个真实仓库）测得：LLM 自动生成的 context 文件会**降低**任务成功率、并让推理成本上涨 20% 以上；人手写的仅 +4%，**且只有在足够精简精确时才成立**。→ 支持"索引 + 按需加载"，反对"全量注入"。
2. **结构合规 ≠ 内容正确，所以必须有校验。**
   对 238 份真实 SKILL.md 的系统研究发现 **>99% 至少含一个 "skill smell"**，且这类缺陷**很少随迭代自行消失**。→ 支持 §14 的校验器，反对"靠自觉维护"。
3. **策划过的知识库有实测收益。**
   SkillsBench（47,150 份 skill）显示，经过策划的 skill 库平均把任务通过率抬高 **16.2 个百分点**。→ 这是"人工写 + 机器查"这条路的正收益证据。

### RAG 要不要用（必然会被问）

**不用向量检索。** 理由：

- 我们的语料是**几十份、每份几 KB 的结构化文档**，不是几千份 PDF。向量检索解决的是"规模"，我们没有规模问题。
- 渐进披露与 RAG 回答的是不同问题：RAG 回答"我知道什么"，skill 回答"**这一步具体怎么做**"。我们要后者。
- 对"参数名写错就 `unknown control`"这种领域，RAG 把**过时片段**注入上下文的风险特别高（毒化）。
- 唯一该做的"检索"是**确定性前缀匹配**：`list_skills(keyword)`（§9.4），当 skill 数量超过 20、索引一行一条都撑不住时再上。

---

## 2. 三层 + 一个"快于发版"的层

| 层 | 内容 | 落点 | 谁改 | 更新节奏 |
|---|---|---|---|---|
| L0 | 人格与硬规则 | `Source/ai/prompts/system.md` | 开发者 | 随发版 |
| **L1** | 领域文档（四类，见 §3） | `Source/ai/skills/**/*.md` | 开发者 | **随发版，编入 exe** ← 已裁决 |
| **L2** | 用户 / 团队覆盖层 | `Documents/ErraSynth/Agent/skills/**/*.md` | 用户 | 随时，不入库 ← **已落地**（§2.1） |

### 2.1 L2 已实现（2026-10-05）

`Source/ai/AgentKnowledge.h` 的 `docs()` 现在把三个来源合成一个集合：

| 来源 | 作用 |
|---|---|
| 编入的 `AgentKnowledge_embedded.h` | 出厂集 |
| `ERRA_SYNTH_AGENT_DIR` | **整体替换**出厂集（开发钩子，§7） |
| `Documents/ErraSynth/Agent/skills/**/*.md` | **按 id 合并**到前两者之上（`mergeById`） |

四条实现规则，每条都对应一个"不这么做就会静默出错"的场景：

1. **文件名即 id。** 官方文档有 `validate_agent_docs.py` 强制 `name:` 等于文件名（§5），
   用户目录**没有任何校验器**。所以运行时读取的文件名**覆盖** `name:` 字段 ——
   否则一个叫 `notes.md` 的文件可以声明自己是 `oscillators`，悄悄替换一篇参考文档；
   而且两个文件声明同一个名字时，谁赢取决于目录遍历顺序，那不是一条能讲清的规则。
2. **`type: prompt` 被跳过，且用户文档不能顶替人格。** 人格是开发者的声音，编在二进制里。
   文档可以增加助手知道的东西，不能决定它是谁。第二句是必要的：id 就是文件名，
   所以一个内容目录里名为 `system.md` 的普通文档本来会把整个人格换成自己
   ——`mergeById` 里那条 `fromUser` 守卫拦的正是这个。
3. **递归扫描。** 用户可以用子目录整理。
4. **热重载按 文件数 + 最新 mtime + 名字指纹(XOR)** 判断。第三个是必需的：
   **改名既不改变文件数也不改变任何时间戳**，而这一层里文件名就是 id ⇒
   改名是用户最可能做的编辑，也是"计数 + 时间"指纹唯一看不见的一种。

一个会话里每次请求都会重新指纹两个目录（每次 readdir + 每个文档一次 stat，
几十个文件的量级），相对同一次调用要去发的那个 HTTP 请求可以忽略。

**还有一个命名冲突要处理**：`ws/agent-preset` 那条线实现了"记忆"（notes），
路径是 `Documents/ErraSynth/agent-notes/mine.md`。和本节的 `Agent/skills` 放一起，
用户的目录树里会同时出现 `agent-notes` 和 `Agent` 两个同义不同拼法的顶层目录。
建议统一到 `Agent\`（与 `Presets`/`Wavetables`/`Skins`/`Modules`/`Generated` 同为
首字母大写）：技能在 `Agent\skills\`，记忆在 `Agent\notes.md`。
那条线合并前改动成本最低（文件夹还没随任何版本发出去）。

### "编入 exe" 为什么不等于"不灵活"

用户要的灵活**不是**"把文件放到 exe 外面"（那只是把问题推给用户），而是**改起来快**。这由三件事提供，与文件在哪无关：

1. **一文一文件 + manifest**（§4）：加/改一篇文档 = 加/改一个文件 + 一行清单，**不用动任何 C++**。
2. **`ERRA_SYNTH_AGENT_DIR` 热加载**（§7）：开发期把知识目录指向源码，**改完存盘就生效，不重编译**。
3. **`tools/validate_agent_docs.py`**（§6）：秒级离线校验，写完立刻知道有没有引用了不存在的参数。

### P4 可选层：「知识包」（官方补丁，非用户层）

L1 编入 exe 的唯一代价是**文档的更新粒度被发版粒度锁住**。如果一个模块发了版、两周后才发现说明写错了，用户得等下一个版本。

→ P4：把 `skills/` 打成带版本号 + 内容 hash 的 zip，允许**发版后单独下发**。它不是 L2（不是用户自己写的），是**官方补丁包**，优先级低于 L2（用户显式覆盖 > 官方补丁）。

需要托管 + 信任链，所以放最后，且**不是"灵活"的必要条件** —— 前面三件事已经解决了 95% 的日常痛点。

---

## 3. 文档分四类：各自什么会强制它更新

分类不是为了整齐，是为了回答"**模块改了，哪几篇必须跟着改**"。

| 类型 | 目录 | 例子 | 内容形态 | **什么会强制它更新** | 能否机检 |
|---|---|---|---|---|---|
| `reference` | `skills/reference/` | `oscillators.md`、`filters.md`、`effects.md`、`envelopes.md`、`lfo.md`、`matrix.md` | 参数表：名字 + 范围 + enum 取值 + 单位 | 模块**增删改参数** | ✅ `scope` 前缀 + 参数名，**全自动** |
| `howto` | `skills/howto/` | `make_a_pad.md`、`make_a_pluck.md`、`make_it_move.md` | 有序动作序列（工具调用顺序 + 预期听感） | 序列里引用的参数或工具变了 | ⚠️ 参数名可机检；"步骤是否仍是最优"靠人 |
| `recipe` | `skills/recipe/` | `warm_pad.md`、`hard_pluck.md`、`wide_lead.md` | 一组**具体值** + 试听目标 | 参数**默认值/范围**变了，值可能越界 | ✅ 值可对照范围校验 |
| `explanation` | `skills/explanation/` | `modulation.md`、`envelopes.md` | 散文：为什么这样设计、什么时候该用 | 引擎**结构**变化 | ❌ 只能靠人 |

**为什么这个分法值得**：

- `reference` 与 `recipe` 是**可以被脚本逼着更新**的 —— 因为参数表就是契约。
- `explanation` 只能靠人，所以它应该**写得慢、写得少**，只在设计意图真的变了时才动；它的价值不在"全"，在"稳"。
- `howto` 是中间态：**结构可机检、质量不可机检**。它是用户最常读的一类，也是"积累调试方法"最该落的地方。

---

## 4. 目录结构与清单

```
Source/ai/
  AiProviderProtocol.h          （已有，纯协议，零 JUCE）
  AIProvider.h                  （已有，JUCE 传输层）
  AgentKnowledge.h              ← 新增，header-only，与上面两个同构
  agent_manifest.json           ← 新增：文档清单（索引与校验的单一真源）
  prompts/
    system.md                   ← L0
  skills/
    reference/oscillators.md  filters.md  effects.md  envelopes.md  lfo.md  matrix.md
    howto/make_a_pad.md       make_a_pluck.md  make_it_move.md
    recipe/warm_pad.md        hard_pluck.md   wide_lead.md
    explanation/modulation.md
docs/
  AI_AGENT_KNOWLEDGE.md         ← 本文
  AGENT_DOC_AUTHORING.md        ← 给人看的：怎么加一篇文档、四类怎么选
  AGENT_PITFALLS.md             ← 补上 AiPage.h 里那条悬空注释；服务写代码的人
tools/
  validate_agent_docs.py        ← 校验 + 漂移报告（§6）
  gen_agent_embedded.py         ← manifest → 内嵌符号表（§10）
```

### 为什么 L1 放 `Source/ai/skills/` 而不是 `resources/`

`resources/` 的既有语义是"界面需要的二进制资源"（fonts / icons / tunings / skins，见 `CMakeLists.txt:206-216`）。skill 是文本知识，语义不同，混在一起会让 `resources/` 的含义失效。放 `Source/ai/` 下还有个好处：与代码同子树，PR review 时"改了知识"和"改了工具实现"出现在同一个 diff 里。

### 为什么 `AGENT_PITFALLS.md` 放 `docs/` 而不是 `skills/`

**服务对象不同，不要混**：

- `docs/AGENT_PITFALLS.md` → 给**写代码的人**看（例如 nlohmann 3.1.2 没有 `contains()`，要用 `count()`）。它补上的就是 `AiPage.h` 里 `hasKey()` 上方那条**指向了不存在文件**的注释；现在那条注释点名了这个文件。
- `Source/ai/skills/*.md` → 给**运行时的模型**看。

### 两个文件命名硬约束

**(1) 只允许 `[a-z0-9_]` —— 连字符会被 CMake 删掉。**

`juce_add_binary_data` 的符号名规则（`CMakeLists.txt:207-210` 有原文注释）：

> the symbol name is derived from the filename by *deleting* characters outside
> `[A-Za-z0-9_]` after mapping space and `.` to `_`

| 文件名 | 生成的符号 |
|---|---|
| `Lato-Light.ttf` | `LatoLight_ttf` |
| `modulation_cookbook.md` | `modulation_cookbook_md` |
| `modulation-cookbook.md` | `modulationcookbook_md` ← **与上面不同，但极易混淆** |

**(2) 文件 basename 必须在整个 `skills/` 内全局唯一。**

`reference/filters.md` 与 `howto/filters.md` 会生成**同一个符号**（`filters_md`）→ 静默撞车。→ 硬性规定：**basename 全局唯一**，子目录只用来分类，不参与命名。

两条都由 §6 的校验器在构建期 `FATAL_ERROR`，不靠记性。

### `agent_manifest.json`

```json
{
  "version": 1,
  "docs": [
    { "id": "oscillator_reference",
      "file": "skills/reference/oscillators.md",
      "type": "reference",
      "scope": ["osc_1_*", "osc_2_*", "osc_3_*", "wt_*"] },

    { "id": "make_a_pad",
      "file": "skills/howto/make_a_pad.md",
      "type": "howto",
      "scope": [] },

    { "id": "modulation_explained",
      "file": "skills/explanation/modulation.md",
      "type": "explanation",
      "scope": [] }
  ]
}
```

**为什么要有 manifest，而不是让每个文件自己声明就够**：

- 索引是**每次 `systemPrompt()` 都要拼**的东西，不该每次都去解析全部 frontmatter；
- manifest 是**校验器的输入**：哪些文件必须有、谁负责哪段参数；
- 它让"加一篇文档"变成两步机械动作（加文件、加一行）；
- 它把"内嵌符号表"从手工维护变成**构建期生成**（§10），消除 v1 里唯一的手工同步点。

---

## 5. `frontmatter` 规范（v2）

YAML-lite，**不引入 yaml 库**（nlohmann 3.1.2 只做 JSON，多一个依赖不值得）。解析器手写，只认 `---` 包围的 `key: value` 行。

```markdown
---
name: oscillator_reference
type: reference
scope: osc_1_*, osc_2_*, osc_3_*, wt_*
when: 用户问某个振荡器或波表参数是什么、范围多少，或要改振荡器设置
tools: list, set
version: 1
---
（正文）
```

| 字段 | 必填 | 说明 |
|---|---|---|
| `name` | ✅ | **必须等于文件名去掉 `.md`**；加载时用它做 key |
| `type` | ✅ | `reference` / `howto` / `recipe` / `explanation`；决定归属目录与更新触发 |
| `scope` | `reference`/`recipe` 必填 | 该文档负责的**参数前缀**列表（相当于 Cursor 的 globs）。**是 §6 漂移检测的输入** |
| `when` | ✅ | 一句话说"什么时候该加载我"。这段进索引、进 system prompt |
| `tools` | ⬜ | 涉及的工具，纯提示，不参与校验 |
| `version` | ⬜ | 整数，便于排查"这个 release 带的是哪版配方" |

### 正文写法

- 每条配方给出**可执行的动作序列**，不是形容词。反例："让音色更有冲击力"。正例："`env_1_attack` 降到 0.005s，`env_1_decay` 0.12s，`filter_1_cutoff` 用 `mod_connect` 挂 `env_1`，amount 0.3，然后 `list osc_1_` 核对范围再 set。"
- 已知的**失败模式**要写进去（"`set` 返回 `unknown control` 说明名字错了，用更短的前缀 `list` 找真名"）。
- 参数名一律写**反引号包起来的全名**（`osc_1_pitch`）。这既是给模型看的，也是**给校验器看的**（§6 第 2 步靠它抽取）。
- **长度上限 4000 字符**。理由：单次工具结果超 `kMaxToolChars = 16000`（`AiPage.h:615`）会被截断，而一段文档是作为 tool result 返回的，要留足余量。构建期校验，超了报错。

---

## 6. 漂移检测：模块改了，说明怎么跟上

**这是 v2 的核心，直接回答用户诉求 #2。**

### 6.1 权威参数表从哪来

| 方案 | 做法 | 取舍 |
|---|---|---|
| A. 解析控制表源码 | 从 `Source/ai/ControlServer*.cpp` 抽参数名 | 零额外产物，但依赖源码形态，重构会破 |
| B. 探针 dump | 复用 `_ws/` 模式写 `--dump-params`，输出 JSON | **最权威**（引擎自己报的），需要能跑一次二进制 |
| C. 构建期导出 | 构建时把参数表写进 `Source/ai/params_generated.json` | 一次接线，长期受益 |

**推荐 B + 本地缓存**：校验器首次调用 dump（或用 `params_generated.json` 缓存），CI 里先构建再 dump。这一项是 P2 的 1 小时 spike。

### 6.2 校验三步

**第 1 步 — `scope` 有效性（FATAL）**

每个 `scope` 前缀必须匹配到至少一个真实参数。前缀消失 = 模块被删或改名 → **文档必须更新**。

```
FATAL  oscillator_reference  declares scope "osc_3_*" but no parameter matches.
       did the third oscillator get removed or renamed?
```

**第 2 步 — 正文参数引用（WARN，`--strict` 可升 FATAL）**

正文里所有反引号 token 形如 `osc_1_foo`，与参数表比对：

```
WARN   howto/make_a_pad.md:14   `filter_1_reso` does not exist
       closest: filter_1_resonance
```

带 "closest" 建议（编辑距离）特别有用 —— 模块改名的典型形式就是加长缩写（`reso` → `resonance`），这类漂移光靠人眼极难发现。

**第 3 步 — 覆盖率报告（看板，不失败）**

参数表里哪些前缀**没有任何文档覆盖**：

```
UNCOVERED PREFIXES (13)
  lfo_3_* .. lfo_8_*    no doc
  macro_*               no doc
  voice_* , portamento_* no doc
```

**这条把"还要补哪些文档"从感觉变成清单** —— 模块更新后跑一次，差异直接就是待办列表。

### 6.3 挂在哪

- **pre-commit（快）**：只跑第 1、2 步（纯本地，秒级）。
- **CI（权威）**：三步全跑，外加一条**"改了控制表但没改任何 skill"** 的 PR 注释（参考社区 practice 里的 *"API schema changed but API docs were not updated"*）。不失败，只提示 —— 让更新文档变成**有提示的选择**，而不是靠记性。

---

## 7. 写作循环：一天里你实际怎么改文档

```
1. 起开发钩子  ERRA_SYNTH_AGENT_DIR=<repo>/Source/ai
     → 插件直接读源码目录，跳过内嵌
2. 写 / 改 .md（一文一文件）
3. 跑  python tools/validate_agent_docs.py
     → 参数名 / scope / 长度 / manifest 同步 / basename 唯一，一次全说
4. 回插件 AI 页直接试（不用重编译）
5. commit（文档与代码同 PR）
6. CI 再跑一次校验 + 覆盖率报告
7. release 时 pack-release.sh 打包 + VERSION.txt 记 hash
```

**第 1、3 步是这套东西能不能天天用的分水岭**：没有第 1 步，改一句话要等一次全量构建；没有第 3 步，参数名写错要到运行时才炸。

### v1 漏掉的一处：缓存失效

v1 §6 定了 `skills()` 用函数内 `static`、首次解析后返回引用（`systemPrompt()` 每次都碰它，不能每次读磁盘）。但**开发期热加载需要一个失效开关**，v1 没考虑。

v2 补：**`ERRA_SYNTH_AGENT_DIR` 存在时，每次 `systemPrompt()` 检查目录 mtime，变了就重解析**。prod（走内嵌）零开销 —— 只在开发钩子下开启。

---

## 8. L0：`systemPrompt()` 重构

现状（`AiPage.h:2112`）：一个 `const` 方法，内联了人格 + 库说明 + 参数族列表 + 语言规则 + 读取规则，末尾拼三行动态状态（当前预设名、mod 连接数、生成服务行）。

改为**三段拼装**，动态部分原样搬走（**不许丢**）：

```cpp
juce::String systemPrompt() const
{
    juce::String s = agent::corePersona();   // L0: prompts/system.md
    s += "\n";
    s += agent::skillIndex();                // L1 索引：每行一条 name + when
    s += "\n";
    s += liveState();                        // 原有三行，一行不动
    return s;
}
```

`liveState()` 就是现有 `systemPrompt()` 里那三段（`mod` list / `preset` 查询 / `genLine`），**抽成独立私有方法，行为不变**。这三行是"每次调用重建"的原因，不能被 L0 的静态文本替代。

索引长这样（由 `AgentKnowledge` 生成，模型只看到这些，看不到正文）：

```
Docs you can load with load_skill (load the matching one before you start
setting parameters):
- oscillator_reference: 用户问某个振荡器或波表参数是什么、范围多少
- make_a_pad: 用户要铺底、垫音、氛围类音色
- warm_pad: 用户说"温暖""柔和""像弦乐"的 pad
- modulation_explained: 用户问 LFO / 包络 / 矩阵怎么工作
```

**约束**：索引只出 `name` + `when`，**不出正文**。这是整套设计的支点 —— 常驻成本只随文档**条数**增长（每条约一行），**不随正文长度增长**。

---

## 9. L1：`load_skill` 工具

### 9.1 schema

加进 `buildTools()`（`AiPage.h:1071`，`tools_` 是 `Json::array()` @ `:2417`），沿用现有的 `pStr` / `pNum` 辅助（`AiPage.h:624-625`）：

```cpp
Json { { "type", "function" },
       { "function",
         { { "name", "load_skill" },
           { "description",
             "Load one doc by name and get its full text back. The index in your "
             "instructions lists what each one covers. Load the matching one "
             "before you start setting parameters - it contains the concrete "
             "recipes, the parameter ranges and the failure modes for that family "
             "of sounds." },
           { "parameters",
             { { "type", "object" },
               { "properties", { { "name", pStr ("doc name exactly as it appears "
                                                 "in the index") } } },
               { "required", Json::array ({ "name" }) } } } } } }
```

### 9.2 返回值

成功：

```json
{ "skill": "make_a_pad", "chars": 1832, "text": "……正文……" }
```

失败（**照抄现有 `unknown control` 的自我纠正范式**，让模型能自己改）：

```json
{ "error": "unknown skill: make_pad; available: oscillator_reference, make_a_pad, warm_pad, modulation_explained" }
```

### 9.3 三处必须同步的接线

1. **`executeTool()` 分派**（`AiPage.h`，`name == "set"` 那一串同级）加一个分支，走 `agent::skillText(name)`，**不经过 `server_.dispatchLocal()`** —— 它不碰引擎状态，没有 `ControlServer` 命令。
2. **`describeResult()`**（`AiPage.h`）加一条，让 step 行显示 `load_skill → make_a_pad (1832 chars)` 而不是裸 `ok`。
3. **L4 撤销接线（关键）**：`load_skill` 是**只读**工具。本线已有的 `toolMutates()` / `toolLeavesTrace()`（`Source/ai/AiProviderProtocol.h`）必须把它判为 **false**，否则它会污染撤销栈、让撤销条在没有真实改动时出现。
   → **这是最容易漏的一处**，落地时必须有断言（§14）。

### 9.4 二级检索（P3，文档 >20 篇时才做）

索引一行一条，20 条约 20 行、可接受；再多就吃掉 prompt 预算。届时的做法**不是**加向量库，而是**把索引本身变成工具**：

```json
{ "name": "list_skills", "parameters": { "keyword": "string, optional" } }
```

返回 `name + when` 的过滤结果。模型侧无感（它本来也是靠索引选），常驻成本回到常数。

---

## 10. 资源内嵌（CMake 改动）

`CMakeLists.txt:211-216` 现在是：

```cmake
file(GLOB ERRA_SYNTH_RESOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/*"
    ... )
juce_add_binary_data(ErraSynthBinaryData SOURCES ${ERRA_SYNTH_RESOURCES})
```

改为（**追加一个 GLOB，不动原来那个**）：

```cmake
# ---- agent knowledge: L0 persona + L1 docs ----
# Filenames must match [a-z0-9_] AND be globally unique across skills/:
# juce_add_binary_data DELETES characters outside that set, so "a-b.md" and
# "ab.md" collide, and reference/x.md vs howto/x.md collide on "x_md".
# tools/validate_agent_docs.py enforces both at build time.
file(GLOB_RECURSE ERRA_AGENT_DOCS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/ai/prompts/*.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/ai/skills/*.md")

juce_add_binary_data(ErraSynthBinaryData SOURCES
    ${ERRA_SYNTH_RESOURCES} ${ERRA_AGENT_DOCS})
```

**注意用 `GLOB_RECURSE`**：文档按 §3 分了子目录，非递归的 `GLOB` 只匹配一层，会漏掉 `skills/reference/*.md`。

**为什么加 `CONFIGURE_DEPENDS`**：现有那个 GLOB 没加，往 `resources/` 里新增字体需要手工重新 configure。文档会**经常新增**，不加的话每次都要记得重新 configure，是必然踩的坑。

### 内嵌符号表：构建期生成，不手工维护

v1 提议手写一张 `kEmbedded` 表（`{ "name", BinaryData::xxx_md }`），并承认"这是唯一的手工同步点"。

**v2 取消这个手工点**：`tools/gen_agent_embedded.py` 读 `agent_manifest.json`，按 JUCE 的符号名规则（§4 那条）算出符号，生成 `AgentKnowledge_embedded.h`。CMake 用一条 `add_custom_command` 把它挂在构建前。

```
manifest 是清单 → 生成器算出符号 → 生成表 → 编译
```

好处：加文档只改 JSON，**符号名算错的可能性降为零**；清单与文件不一致时由生成器直接报错。

### 包含位置是一条硬约束（P1 实测追加）

生成表从 `AgentKnowledge.h` 的**末尾**包含，即 `namespace agent` **关闭之后**：

```cpp
}   // namespace agent

#if __has_include("AgentKnowledge_embedded.h")
    #include "AgentKnowledge_embedded.h"    // 全局作用域
#else
namespace agent { ... 空兜底 ... }
#endif
```

**不能放在中间**（`namespace agent` 还开着的地方）。MSVC 把写在 `namespace agent { ... }`
内部的同名 `namespace agent { ... }` 当作 `::agent::agent`，而不是重开 `::agent`：生成表
会编译得干干净净，然后对 `docs()` 完全不可见。同一个陷阱还有第二层——生成表在
`namespace agent` 内部包含 `BinaryData.h`，会把 JUCE 的 `namespace BinaryData` 变成
`::agent::BinaryData`，这一层要到链接期才暴露（`agent::BinaryData::system_md` 对不上库里的
`BinaryData::system_md`）。

两条的完整症状、最小复现和修法写在 `AGENT_PITFALLS.md` §1/§2。改包含位置之前先读那两节。

`docs()` 之前因此留了一句前置声明，生成表路径与空兜底路径都满足它。`AgentKnowledge.h`
本身仍然是 JUCE-free 的：`BinaryData.h` 只在生成表里被引入，离线测试下 `__has_include`
判假，一切照旧。

---

## 11. `AgentKnowledge.h` 接口

header-only，**零 JUCE 依赖**——与 `AiProviderProtocol.h` 同构，所以 frontmatter 解析器和
索引都能在没有插件、没有 socket、没有构建树的情况下断言。全部是 `std::string` 上的字符串
运算，不是 `juce::String`。

```cpp
namespace agent
{
    // 生成表里一行的形态：id + 字节 + 长度。与实际生成顺序解耦。
    struct RawDoc { const char* id; const char* text; std::size_t size; };

    struct Doc
    {
        std::string id, type, when, tools, body;
        std::vector<std::string> scope;    // 参数前缀，供漂移检测
        int version = 1;

        // 合并之后，只有这个标记还能说明一篇文档是从哪一层活下来的。
        // 用户层的文档为 true；UI 想给用户自己的文档做标记也读它。
        bool fromUser = false;

        bool isPersona() const;            // type == "prompt"
    };

    // 生成表 / 空兜底的唯一入口，声明在此，定义在文件末尾
    const RawDoc* embeddedDocs (std::size_t& count);

    // L0+L1(+L2) 的合成结果：出厂/overlay 打底，用户层按 id 合并其上（§2.1）。
    // 每次调用都会重新指纹两个目录，所以用户在插件运行时写文件也立刻生效。
    const std::vector<Doc>& docs();

    // 用户层的目录。由应用侧设置（路径是 JUCE 的问题，这个头文件刻意无 JUCE），
    // 空 = 没有用户层 —— 离线测试就是这一种。
    void setUserDocsDir (const std::string& dir);
    std::string userDocsDir();

    // 两个集合按 id 合成：layer 里 id 已存在的替换，不存在的追加。
    // 用户文档不能顶替人格（§2.1 规则 2）。
    std::vector<Doc> mergeById (std::vector<Doc> base, const std::vector<Doc>& layer);

    // L0
    std::string corePersona();

    // L1 索引（只含 id + when，不出正文）
    std::string skillIndex();

    // 按名取正文；找不到返回空串
    std::string skillText (const std::string& id);

    // 按名查找；供 load_skill 判定命中
    const Doc* findDoc (const std::vector<Doc>&, const std::string&);

    // 供 load_skill 组装错误信息
    std::string availableNames();
}
```

实现要点，三条都不是装饰：

- **`docs()` 的缓存带失效**：两个来源各按自己的证据失效 —— 出厂/overlay 用 `DirStamp`
  比对（一次遍历同时拿到文件集与最新 mtime），用户层除了文件数和 mtime **还要看名字
  指纹**（改名对前两者都不可见，而这一层文件名就是 id，见 §2.1 规则 4）。
  非 overlay 模式只解析一次。`corePersona()` 在完全没有文档时返回一段诚实的短兜底
  —— 工具 schema 仍然把能力描述给模型，它只是没有礼貌。
- **`splitFrontmatter` 对"无头"和"未闭合头"两种情况都把原文当正文**，不丢内容。
  用户目录里丢一个没有头的 `.md` 进去是很正常的事，它应该仍然能被加载。
- **`splitScope` 接受 `scope: []`**（空列表）与 `scope: a_*, b_*` 两种写法，C++ 侧与
  `validate_agent_docs.py` 的 `split_scope` 保持一致。
- **离线测试是 `tools/ai_provider_test.cpp`**（含 L2 的合并、文件名即 id、人格守卫、
  改名热重载四组断言）。✅ **2026-10-07 已从 `_ws/` 挪进 `tools/`**（受跟踪，`tools/` 在根下
  一层，与 `validate_agent_docs.py` 的 `ROOT` 同一约定，所以 `repoAgentDir()` 的上溯级数没动）。
  没挂进 `ALL`：它自带 `cl.exe` 编译、不依赖构建树，是手动 target
  `ErraSynthAgentTests`（见 `CMakeLists.txt`）。

**nlohmann 3.1.2 注意**：本项目 vendor 的是 3.1.2，**没有 `contains()`**，判键用 `count()`
（`AiPage.h` 里 `hasKey()` 的由来，即过去那条悬空注释指向的坑）。`AgentKnowledge.h` 本身
不用 JSON，但同一区域的 `AiProviderProtocol.h` / `AiPage.h` 用。这一类坑统一收在
`docs/AGENT_PITFALLS.md`。

---

## 12. 分发与更新

⚠️ **前置**：本线的 `pack-release.sh` 是**旧版**（2479 字节，`ART="C:/osb/..."` 写死）。`ui-vendor` 线那份（3074 字节）已有 `ERRA_BUILD_TREE` 覆盖和 `UI_TAG`。**先同步新版，再改**，否则多线并行时会把别的线的构建打进 release。

新版之上的改动：

1. **带上文档**（放在拷贝三个 artefact 之后）：

```bash
mkdir -p "$DIR/Agent/prompts" "$DIR/Agent/skills"
cp "$ROOT/Source/ai/prompts/"*.md "$DIR/Agent/prompts/" 2>/dev/null || true
cp -r "$ROOT/Source/ai/skills/." "$DIR/Agent/skills/"    2>/dev/null || true
```

2. **`VERSION.txt` 记知识版本** —— 排查"用户手上这版带哪些文档"时必需：

```bash
DOCS=$(find "$ROOT/Source/ai/skills" -name '*.md' | wc -l)
DOC_HASH=$(find "$ROOT/Source/ai" -name '*.md' -exec cat {} \; | git hash-object --stdin | cut -c1-8)
# 追加到 VERSION.txt：
#   agent docs: $DOCS files, content $DOC_HASH
```

3. **`README.txt` 加一节**（现在的 README 只讲了 endpoint/model/key）：

```
Customising the AI
==================
The AI's reference docs and recipes ship inside the plugin. To override one or
add your own, drop a .md file into:
  Documents\ErraSynth\Agent\skills\
Your files win over the built-in ones of the same name. See Agent\skills\ in
this folder for the format (a small --- header, then the text).
```

---

## 13. 分阶段落地

### P1 — 骨架 + L0 + L1（不动 UI 布局）

> **顺序要点：先写校验器，后写文档。** 首篇文档落地时校验器就已经在跑。

1. `tools/validate_agent_docs.py` + `tools/gen_agent_embedded.py`（§6 第 1 条 + §4 两条命名规则；先只做静态检查，不接参数表）。
2. `Source/ai/agent_manifest.json` + **3 篇初始文档**：
   `reference/oscillators.md`、`howto/make_a_pad.md`、`explanation/modulation.md`（每篇 ≤4000 字符）。
3. `Source/ai/AgentKnowledge.h`：frontmatter 解析 + 索引 + 缓存（含 §7 的 mtime 失效）。
4. 把 `AiPage.h:2112` 的正文搬进 `Source/ai/prompts/system.md`；`systemPrompt()` 改成三段拼装，原动态三行抽成 `liveState()`。
5. `buildTools()` 加 `load_skill`；`executeTool()` / `describeResult()` 接线。
6. `AiProviderProtocol.h` 的 `toolMutates()` / `toolLeavesTrace()` 判 `load_skill` 为 false + 断言。
7. CMake：`GLOB_RECURSE CONFIGURE_DEPENDS` + 生成表挂接 + 校验器挂接（`FATAL_ERROR`）。
8. `docs/AGENT_PITFALLS.md` + `docs/AGENT_DOC_AUTHORING.md`。

#### P1 落地记录

八条全部落地。与上面的计划有三处偏离，都是落地时才看清楚的：

| 偏离 | 原因 |
|---|---|
| `AgentKnowledge.h` 用 `std::string`，不是 §11 原稿写的 `juce::String` | 保持**零 JUCE**，frontmatter 解析器和索引才能在没有插件、没有构建树的情况下断言。§11 已按实现订正 |
| 生成表从 `AgentKnowledge.h` **末尾**（`namespace agent` 之外）包含 | `namespace agent` 套 `namespace agent` 会被 MSVC 读成 `::agent::agent`；连带 `BinaryData.h` 的同一层问题到链接期才炸。§10 已补，完整症状在 `AGENT_PITFALLS.md` §1/§2 |
| 初始文档是 3 篇 + persona，但 `agent_manifest.json` 里 `oscillators` 的 `scope` 落到 `osc_1_*`/`osc_2_*`/`osc_3_*`/`sample_*` | `wt_*` 这类前缀在真实参数表里不存在；`scope` 必须能对上真名，不然漂移检测第一天就误报 |

新增的验证脚本（都在 gitignored 的 `_ws/`，不参与分发）：

| 脚本 | 作用 |
|---|---|
| `_ws/_probe_embedded.ps1` | 编译并**运行**一个真实 TU，打印内嵌文档集、persona、索引，并断言每篇都能被 `skillText` 取回、且都出现在索引里 |
| `_ws/_check_generated.ps1` | 用一次性构建树的 `compile_commands.json` 真编一个含 `AiPage.h` 的 TU，证明生成表到达了翻译单元 |
| `_ws/_build_probe.ps1` | 在 `_ws/_cmake_probe` 里全量编译 `ErraSynth`。**必须从 PowerShell 跑**：`cl.exe` 要 `INCLUDE`/`LIB`，从 bash 设会被 MSYS 改写，症状是所有人都死于 `<algorithm>` 找不到 |
| `_ws/_braces.py` | 括号深度追踪。排查 §1 那个坑时用上的工具，留着 |

### P2 — 漂移闭环（本方案的真正价值）

9. 参数表 dump 探针 + 缓存（§6.1）。
10. 校验器补三步：`scope` 有效性 / 参数引用（含 closest 建议）/ 覆盖率报告（§6.2）。
11. `ERRA_SYNTH_AGENT_DIR` 热加载钩子 + mtime 失效（§7）。
12. pre-commit 与 CI 挂钩，含"改了控制表没改文档"提示（§6.3）。

### P3 — 二级检索 + 覆盖层

13. 文档 >20 篇时加 `list_skills(keyword)`（§9.4）。
14. ~~L2 `Documents/ErraSynth/Agent/skills/`，同名覆盖 L1（按 `id` 比，不按路径）。~~ → **已完成 2026-10-05**，见下方落地记录。

#### 第 14 条落地记录

改动落在四个文件：`Source/ai/AgentKnowledge.h`（`mergeById` / `fromUser` / `userLayerFrom` /
双向失效的 `docs()`）、`Source/PluginProcessor.{h,cpp}`（`erraSynthAgentSkillsDir()` +
构造期 `agent::setUserDocsDir`）、`tools/ai_provider_test.cpp`（+27 断言）。

四条规则（文件名即 id / 用户不能顶替人格 / 递归 / 名字指纹失效）与理由见 §2.1。

**验证**：

| 层 | 结果 |
|---|---|
| 离线 | `tools/ai_provider_test.cpp` **403/403 PASS**（协议层其余部分一并回归） |
| 构建 | 增量构建 `exit=0`，`error C` / `error LNK` / `warning C` 全 0 |
| 运行时 · 目录 | 把整个 `Documents\ErraSynth\Agent` 挪走 → 跑一次插件 → `Agent\skills` 被重建（空） |
| 运行时 · 真到模型 | 放一篇 `user_layer_probe.md` 进该目录 → 用 `_ws/_ai_body_stub.py`（抓请求体的 OpenAI 兼容 stub）+ `ERRA_SYNTH_AI_ENDPOINT` / `ERRA_SYNTH_AI_SEND` 钩子跑装机版 → **请求体的 system message 里，`user_layer_probe` 与三篇出厂文档并列出现** |
| 运行时 · 文件名即 id | 改名成 `renamed_probe.md` 后再跑 → 索引里跟着变成 `renamed_probe` |

✅ **测试文件的归属（2026-10-07 已修）**：`ai_provider_test.cpp` 是这一层唯一的离线回归，
原先放在 `.gitignore` 掉的 `_ws/` 里。这不只是"合并带不上"——`_ws/` 不进任何版本控制，
`git worktree` 重建或清理未跟踪文件会**直接让它蒸发**（1500 行 / 424 断言 / 本线唯一的
provider 回归网）。已挪到受跟踪的 `tools/ai_provider_test.{cpp,ps1}`，并挂上手动的
`ErraSynthAgentTests` target（不进 `ALL`，见 `CMakeLists.txt`）。

搬家的两个必须点，都写进代码注释了：① `repoAgentDir()` 靠 `__FILE__` 上溯两级到 `Source/ai`，
`tools/` 与 `_ws/` 同深度所以**算术没动**——但以后如果换到更深一层就会静默失手；② `.ps1` 现在
**编译前先断言 `Source/ai/prompts/system.md` 存在**，把原来的静默降级（跳过全部文档断言、
照样印 PASS）变成 `ABORT`。

### P4 — 分发（可选）

15. 同步新版 `pack-release.sh` + §12 三处改动。
16. （可选）"知识包"发版后更新（§2）。

---

## 14. 验证方案

沿用本线已有的四层验证，不新造轮子。

| 层 | 验什么 | 怎么验 | P1 状态 |
|---|---|---|---|
| 协议（离线） | frontmatter 解析、索引文本、`unknown skill` 错误串 | `tools/ai_provider_test.cpp` 加一组纯函数断言 | ✅ 340/340 PASS（原 254，本阶段 +86） |
| 工具 schema | `load_skill` 在 `tools_` 里、参数/required 正确 | 同上，直接断言 JSON | ✅ 含 `loadSkillTool()` 逐字段构造的断言 |
| 端到端 | stub 返回 `load_skill` 的 tool_call → tool result 是正文 | `_ws/_ai_stub_server.py` 加一条脚本化响应 | ⬜ 未做（见下） |
| 真实 socket | 同上，走真端口 | `_ws/_ai_live_check.cpp` 加一例 | ⬜ 未做（见下） |
| **L4 接线** | `load_skill` **不进**撤销栈 | 快照前后比对：加载文档后撤销条不应出现 | ⬜ 未做（见下） |
| **文档到达 TU** | 生成表真的进了编译单元 | `_ws/_probe_embedded.ps1` 打印文档集；`_check_generated.ps1` 编真实 TU | ✅ 4 篇文档、persona 2758 字符、索引 619 字符，真实 TU `exit=0` |
| **全量构建** | 整棵目标编得过、链得过 | `_ws/_build_probe.ps1 ErraSynth` | ✅ 152/152，`ErraSynth_SharedCode.lib` 链接成功 |
| **校验器自身** | 坏文档必须被拦：连字符文件名 / basename 撞车 / 超长 / manifest 缺项 / 类型与目录不符 / 无 persona / 重复列出 / version 非整数 / scope 与 header 不一致 | 喂一组故意写坏的 fixture，断言各自的报错文案 | ✅ `tools/verify_agent_docs.py`，**16/16 PASS** |
| **豁免规则的两半** | `--params` 既要抓出 `osc_1_pitc` 这种 typo，又不能把 `env_3`、`modulation_N_amount` 当 typo | 两条互补 fixture，一条要求出 WARN、一条要求不出 | ✅ 同上 |
| **漂移检测** | 删一个参数后，引用它的文档被标出来 | 造一份参数表 fixture，跑三步断言输出 | P2 |

**"文档到达 TU"这一行是 P1 必过项**，而它差点被漏掉：离线协议测试编译这个头时没有生成表在
包含路径上，所以它**只走 `#else` 分支**——300 多个断言全绿，而真实构建一路 C3861。两条路径
必须分别有脚本覆盖，这也是 `_probe_embedded.ps1` 存在的原因。

P1 未完成的一项（记在 P1 尾巴，不挡 P1 验收）：

- **stub / 真实 socket 两条端到端**：`load_skill` 的往返需要一条脚本化响应，本阶段只测了
  "schemas 正确"和"本地执行正确"，没测"模型请求 → 正文回到对话里"。属 P2 开头补。

（校验器 fixture 测试原列在此处，已补完，见上表。）

外加两条**只在真机才暴露**的检查（本线有前车之鉴：四层离线验证都没测出"连发两条纯文字消息页面死掉"）：

- **热加载真的生效**：`ERRA_SYNTH_AGENT_DIR` 下改一个字符 → **不重编译** → 插件里看到变化。这条专治"文档改不动"的怀疑。
- 故意请求一个不存在的 skill，确认错误信息里**列出了可用名字**。

---

## 15. 风险与回退

| 风险 | 缓解 |
|---|---|
| 新增 md 不触发 reconfigure | GLOB 加 `CONFIGURE_DEPENDS`（§10） |
| 非递归 GLOB 漏掉子目录 | 用 `GLOB_RECURSE`（§10） |
| 连字符文件名导致符号与另一个文件撞车 | 文件名白名单 + basename 全局唯一校验（§4、§6） |
| 文档腐烂（引用了不存在的参数） | **§6 漂移检测** —— 本方案存在的主要理由 |
| 文档过长被 `kMaxToolChars` 截断 | 4000 字符上限 + 构建期校验 |
| 文档条数增长让索引撑大 prompt | 超 20 篇改二级检索（§9.4） |
| 抽出 L0 时丢掉动态三行 | `liveState()` 独立 + 单测断言三行仍在（§14） |
| manifest 与文件不同步 | 生成器 + 校验器双向兜住（文件在但没进 manifest / manifest 有但文件不在，都 FATAL） |
| 热加载在 prod 拖慢每轮 prompt | mtime 检查**只在 `ERRA_SYNTH_AGENT_DIR` 存在时**开（§7） |

**回退**：P1 全部改动集中在 `Source/ai/AgentKnowledge.h`（新增）、`Source/ai/prompts/` + `skills/`（新增）、`AiPage.h` 的 `systemPrompt()` 一处、`CMakeLists.txt` 一处。任一环节出问题，把 `systemPrompt()` 还原成内联字符串即可；新增文件不参与编译就不会有事。

---

## 16. 和后续阶段的关系

- 本方案**不碰** L4 撤销（除 §9.3 的接线），但 `load_skill` 一旦存在，"哪篇文档被加载过"就是一条可记录的信号 —— 将来做反馈闭环时用得上。
- **覆盖率报告（§6 第 3 步）天然就是"还需要写什么"的看板**，也是"这个 agent 还有哪些盲区"的量化指标。
- 索引机制（id + when）是**二级检索**的地基：文档多到索引装不下时，把索引本身变成 `list_skills` 工具即可，模型侧无感。
- L0 从 C++ 字符串变成 `system.md` 之后，**提示词才第一次可以被版本管理** —— 这是"继续让它变聪明"（评估集、提示词回归）的前置条件。
