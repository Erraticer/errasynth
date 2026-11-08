# 给 agent 写文档

这个文件回答一个问题：**要给 ErraSynth 的内置 AI 加一篇知识文档、或者改一篇现有的，怎么做。**

设计理由（为什么是这个形态、为什么不用向量 RAG、为什么编进 exe）在同目录的
`AI_AGENT_KNOWLEDGE.md`。这里只有操作。

写代码时踩到的坑在 `AGENT_PITFALLS.md`——那是另一份文件，服务对象不同。

---

## 1. 三十秒版本

```bash
# 1. 加文件（放在四类目录之一，文件名只用小写字母、数字、下划线）
$EDITOR Source/ai/skills/howto/make_a_bell.md

# 2. 在清单里加一行
$EDITOR Source/ai/agent_manifest.json

# 3. 校验
python tools/validate_agent_docs.py

# 4. 想不重编译就看效果，指向源码目录
export ERRA_SYNTH_AGENT_DIR=$PWD/Source/ai
```

正常构建会自动跑第 3 步。第 4 步见 §7。

---

## 2. 四类文档：选哪一类

选错类型不会报错，但会让你以后不知道该在什么时候更新它——那正是分类存在的理由。

| 类型 | 目录 | 内容形态 | **什么会强制它更新** | 机检程度 |
|---|---|---|---|---|
| `reference` | `skills/reference/` | 参数表：名字、范围、enum 取值、单位 | 模块**增删改参数** | `scope` 前缀 + 参数名，全自动 |
| `howto` | `skills/howto/` | 有序动作序列（工具调用顺序 + 预期听感） | 序列里引用的参数或工具变了 | 参数名可机检，步骤优劣靠人 |
| `recipe` | `skills/recipe/` | 一组**具体值** + 试听目标 | 参数默认值/范围变了，值可能越界 | 值可对照范围校验 |
| `explanation` | `skills/explanation/` | 散文：为什么这样设计 | 引擎**结构**变化 | 只能靠人 |

判断顺序：

1. **是"每个参数多少、什么单位"吗** → `reference`。需要 `scope`。
2. **是"先做什么再做什么"吗** → `howto`。
3. **是"就用这几个数"吗** → `recipe`。需要 `scope`。
4. **都不是**，而是在讲意图、取舍、"什么时候该用" → `explanation`。

`explanation` 要写得**慢、写得少**。它只能靠人维护，所以它的价值在"稳"不在"全"。每次翻它都发现半年前的设计意图已经变了，那它就废了。

`howto` 是用户最常读的一类，也是"沉淀调试方法"最该落的地方。

---

## 3. 两条命名硬约束

两条都会被校验器在构建期 `FATAL_ERROR` 拦下，不需要记。

### (1) 文件名只允许 `[a-z0-9_]`

`juce_add_binary_data` 给每个文件造一个符号：丢掉目录，把空格和 `.` 换成 `_`，**删掉**其余不在 `[A-Za-z0-9_]` 里的字符。

| 文件名 | 生成的符号 |
|---|---|
| `modulation_cookbook.md` | `modulation_cookbook_md` |
| `modulation-cookbook.md` | `modulationcookbook_md` |

两个不同但极易混淆的符号名。所以连字符、中文、大写一律禁掉。

### (2) basename 必须在整个 `skills/` 内全局唯一

`reference/filters.md` 和 `howto/filters.md` 都会生成 `filters_md` → 静默撞车，后一个覆盖前一个。子目录只用来分类，**不参与命名**。

---

## 4. 清单：加一篇文档是两步

`Source/ai/agent_manifest.json` 是索引与校验的单一真源。

```json
{
  "version": 1,
  "docs": [
    { "id": "make_a_bell",
      "file": "skills/howto/make_a_bell.md",
      "type": "howto",
      "scope": [] }
  ]
}
```

`id` 必须等于文件名去掉 `.md`，`file` 是相对 `Source/ai/` 的路径。

**为什么加文件还不够，必须同时加这一行**：校验器做双向比对——文件存在但没进清单是 FATAL，清单列了但文件不在也是 FATAL。半途状态不会漏过去。

---

## 5. frontmatter

手写的 YAML-lite，只认 `---` 之间的 `key: value`。**不引入 yaml 库**，nlohmann 3.1.2 只做 JSON，为这个多一个依赖不值得。

```markdown
---
name: make_a_bell
type: howto
when: 用户要一个铃/钟/金属敲击类音色，或者问怎么把起音做得很尖
tools: list, set, mod_connect
version: 1
---

（正文）
```

| 字段 | 必填 | 说明 |
|---|---|---|
| `name` | ✅ | 必须等于文件名去 `.md`；加载时用它做 key |
| `type` | ✅ | 四类之一，且必须与其所在目录一致 |
| `scope` | `reference`/`recipe` 必填 | 本文件负责的**参数前缀**列表，漂移检测的输入 |
| `when` | ✅ | 一句话说"什么时候该加载我"。**这段进索引、进常驻 system prompt** |
| `tools` | ⬜ | 涉及的工具，纯提示，不参与校验 |
| `preset` | `recipe` 必填 | 这篇配方是**哪个预设**的数（`preset: Pad - Slow Bloom`）。"预设 ↔ 配方"一一对应的另一半，由 `tools/preset_pack_check.py` 查 |
| `version` | ⬜ | 整数，排查"这个 release 带的是哪版"时有用 |

`scope` 写法：`scope: osc_1_*, osc_2_*, sample_*`，也接受 `scope: []`。

**`when` 是这套设计里唯一花钱的字段**。索引常驻 prompt，成本随**条数**增长、不随正文长度增长，而 `when` 的长度直接进那个常驻预算。写"用户要改振荡器参数"就够，不要写"用户想要修改振荡器的参数，比如说音高、音量、声像……"——后半段是正文的活。

---

## 6. 正文写法

- **写可执行的动作，不写形容词。**
  - 反例：让音色更有冲击力。
  - 正例：`` `env_1_attack` 降到 0.005，`env_1_decay` 0.12，`mod_connect` 把 `env_1` 挂到 `filter_1_cutoff`，amount 0.3，然后 `list osc_1_` 核对范围再 `set`。``
- **参数名一律用反引号包全名**。模型看得到，校验器也靠它抽取（§8）。
- **写进已知的失败模式**。例：`set` 返回 `unknown control` 说明名字错了，用更短的前缀 `list` 去找真名。
- **数值必须来自权威参数表**，不要凭印象。`list` 报的是**原始值**，UI 上显示的是乘过的——写文档时用 `list` 的值，并注明这一点。
- **一个值写成"反引号全名 + 空格 + 裸数值"**：`` `filter_1_cutoff` 90 ``。这是 `recipe` 唯一的机检形状（见 §8）：名字对了而值越界，会 FATAL。带单位的数（`900Hz`、`20%`）不校验，也**别写**——引擎的 cutoff 是音高编号，不是赫兹。
- **正文上限 4000 字符**。单次工具结果超过 `kMaxToolChars = 16000`（`AiPage.h`）会被截断，而一段文档就是作为 tool result 返回的，要留余量。构建期校验，超了报错。
- persona（`prompts/system.md`）上限 6000 字符，因为它进的是 system message。

正文里说"某个参数范围是 X"之前，先去 `tools/param_coverage.py` 的离线参数表里确认。它从 `synth_parameters.cpp` 重建 808 个真实参数名，不需要跑二进制。

---

## 7. 不重编译地迭代

设了这个环境变量，`agent::docs()` 改读磁盘：

```bash
export ERRA_SYNTH_AGENT_DIR=/d/errasynth-ws/agent-preset/Source/ai
```

按目录 mtime 失效，改完文件直接重开 AI 页就能看到。**只有设了它才付出代价**——解析目录、stat 文件——生产路径零开销。

变量名沿用本仓库既有的 `ERRA_SYNTH_*` 范式（`ERRA_SYNTH_PORT`、`ERRA_SYNTH_TAB`、`ERRA_SYNTH_AI_ENDPOINT` 等）。

注意：overlay 模式走的是另一条代码路径（`detail::fromOverlay`），它只读 `prompts/` 和 `skills/` 下的 `.md`，**不看 manifest**。所以 overlay 下漏加 manifest 一行不会有症状，构建时才会报。别把 overlay 当校验替代品。

---

## 8. 校验与漂移检测

```bash
python tools/validate_agent_docs.py            # 结构与清单
python tools/validate_agent_docs.py --params   # 额外比对真实参数表：名字存在 + recipe 的值在范围内
python tools/verify_agent_docs.py              # 校验器自身的 18 个坏 fixture
python tools/preset_pack_check.py --self-test  # 预设包检查器自身的 7 个坏包
```

构建期由 `ErraSynthAgentDocs` 目标自动跑，`ErraSynth` 依赖它。

最后一条不是给你的文档用的，是给**校验器**用的：你把一棵真实 `Source/ai` 复制到临时目录、
按 fixture 改坏、走真实命令行，看它有没有拦下来。**只在你要改 `tools/validate_agent_docs.py`
的检查规则时才跑**，但那时必须跑——改了规则却只跑前两条，得到的"通过"说明不了规则还在生效。

| 检查 | 级别 | 说明 |
|---|---|---|
| 文件 ↔ 清单双向 | FATAL | 存在没进清单、清单指向不存在的文件 |
| 文件名 `[a-z0-9_]`、basename 全局唯一 | FATAL | 见 §3 |
| `id == basename`、`type` 与目录一致 | FATAL | |
| persona 存在、唯一 | FATAL | 没有 persona 就不生成表 |
| 非 persona 必须有 `when`；`reference`/`recipe` 必须有 `scope` | FATAL | 缺了漂移检测就没有输入 |
| 正文字数 ≤ 4000 | FATAL | 见 §6 |
| manifest 与 header 的 `type`/`scope` 一致性 | FATAL | 两处都写，就必须一致 |
| 反引号里的参数名是否真实存在 | WARN | 附最接近的真实名 |
| recipe 里的值越出控制范围 | FATAL | 只认 `` `全名` 42 `` 这一种写法；范围来自参数表 |
| recipe 写出一个等于默认值的数 | WARN | 说了等于没说 |
| `scope` 前缀命中率为 0 | WARN | 说明模块改名了，或 scope 写错了 |

`--params` 比对时会豁免三类写法，因为它们不是参数名：

- 工具名（`list`、`set`、`mod_connect`）
- 调制源（`env_1`、`lfo_2`、`random_1`、`macro_control_1`）
- 占位写法（`lfo_N_fade_time` → 按 slot 1 试）

范围比的是引擎的**显示域**——预设里存的就是这个域，`set` 收的也是——所以不需要任何换算。参数表 874 个名字里 818 个能读成数字范围，剩下 56 个（枚举与少数跨模块计数）的范围写成了表达式，检查器**跳过并报出条数**，不猜。

WARN 不挡构建。它的用途是**给你一份待办清单**：模块改了参数，漂移报告指出来，人决定改文档还是改 scope。

---

## 9. 构建管线：文件怎么进到 exe

两件事分开，别混：

```
Source/ai/prompts/*.md          ─┐
Source/ai/skills/**/*.md         ├─→ juce_add_binary_data ─→ BinaryData.h（符号声明）
                                 │                           + 一个 .lib（字节）
Source/ai/agent_manifest.json   ─→ tools/gen_agent_embedded.py ─→ AgentKnowledge_embedded.h
                                                                   （RawDoc 表：id + 符号 + 长度）
```

`AgentKnowledge.h` 在文件**末尾**、`namespace agent` **之外**包含生成表：

```cpp
#if __has_include("AgentKnowledge_embedded.h")
    #include "AgentKnowledge_embedded.h"
#else
    // 没有生成表：离线协议测试走这条路，解析器照样可测，只是没有文档
#endif
```

这个位置不是风格问题。放中间（`namespace agent` 内部）会连炸两次，两次都是同一个语言陷阱，写在 `AGENT_PITFALLS.md` 的 §2。改这里之前先读那条。

`BinaryData.h` 上不存在时（离线测试），`__has_include` 判假，一切照旧——这是离线协议测试能在没有构建树的情况下编译这个头的原因。

---

## 10. 一次改动的完整清单

改一篇文档，通常只碰两处：

| 改了什么 | 要动的地方 |
|---|---|
| 正文措辞、配方数值 | 只改 `.md` |
| 加一篇文档 | `.md` + `agent_manifest.json` 一行 |
| 文档改名 | 文件名 + manifest 的 `file` 和 `id` + frontmatter 的 `name` |
| 模块加了参数 | 对应 `reference` 的 `scope` 可能不用改（前缀没变），但要补进行 |
| 模块**改名** | `scope` 前缀 + 正文里的参数名 + manifest |

改完跑一次 `python tools/validate_agent_docs.py --params`，比构建快得多。
