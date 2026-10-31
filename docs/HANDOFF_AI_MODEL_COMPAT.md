# AI 页：模型兼容与 400 报错（作业单，2026-10-31）

> 一句话：**"不支持 OpenAI" 是错判 —— 支持，而且预设里就有；真问题是我们把所有 400 压成一句
> `the request was refused (400)`，用户拿着 OpenAI 自相矛盾的原文不知道该改什么。**
>
> 这份是**作业单**，不是现状总结。开工流程、构建、装机一律看 `docs/AGENT_START_HERE.md`，
> 控制口的坑看 `docs/AGENT_PITFALLS.md`，AI 层的一般设计看 `docs/AI_GUIDANCE_DESIGN.md`。
> 写这份时 `main @ 9e67d8e`，工作区干净，`C:\osb` 构建戳 = `9e67d8e`，`D:\errasynth` 装的也是它。
> **行号全部以 `9e67d8e` 为准**，动手前先对齐 main 再重读。
>
> **2026-10-31 22:10 起源码已改（§5.1 / §5.2 已落地，见 §11）**：本单里的行号是改之前的。
> 现状是 `describeFailure` 在 `AiProviderProtocol.h:1180`、`looksLikeReasoningModel` 在 `:932`、
> `testRequestBody` 在 `:961`；`AiPage.h:5985` 的 `postChat` 签名没动，但 `temperature` 已经变成
> 条件发送。§5.3「不做 Responses」在"自己要用推理模型"这个目标下必须翻案，路线在 §11.3。

---

## 0. 现场：两条报错，一条已修一条没动

### 0.1 已修（不要重复劳动）

客户截图里这两条，是 10-25 的 `143dad7` 的老账：

```
get reverb_mix            → unknown control
mod_set destination=...    → no such connection
```

`cbebd2e`（10-29 23:35 进 main）修掉了三套名字（引擎名 `reverb_dry_wet` / 显示名 `Reverb Mix` /
模型按标识符拼的 `reverb_mix` 都能解析）、`mod` 家族走同一个解析器、拒绝时带
`did you mean: ...` 候选。**在 `9e67d8e` 上实测 15/15 通过**
（`LIVE_EXE=D:/errasynth/ErraSynth.exe` 跑 `tools/errasynth_name_probe.py`）。
客户再报这两条，只需换新包，不需要改代码。

### 0.2 没修（本作业单的范围）

客户把模型填成 `gpt-6-astra` 之后，页面上出现两个 400，**内容自相矛盾**（当时抄录，原文以客户截图为准）：

```
① Function tools with reasoning_effort are not supported for gpt-6-astra ... 
   set reasoning_effort to 'none'
② （照着设之后）'reasoning_effort' does not support 'none' with this model.
   Supported values are: 'low', 'medium', 'high', and 'xhigh'
```

**先排除一个误判**：这两句里的 `none` **不是 `tool_choice`**。我们从来不发 `tool_choice: "none"`
—— 收尾轮是**整段不发 `tools` / `tool_choice`**，`AiPage.h:5979-5982` 的注释写明了原因（忽略 `none`
的服务会让这一轮没东西可看）。所以「我们的 tool_choice 写错了」这个方向不成立，别去改它。

---

## 1. 请求体现在长什么样（已逐行核对，这一节不要重新猜）

`AiPage::postChat()`，`Source/ui/AiPage.h:5985` 起：

```cpp
Json body = { { "model", model },
              { "messages", messages },
              { "temperature", 0.4 } };        // :5995  ← 硬编码，无条件发

if (withTools)
{
    body["tools"] = toolsForRequest();          // :5999
    body["tool_choice"] = "auto";               // :6000
}
```

然后交给 `chatProvider_.completeStreaming (body, ...)`（`:6016`）。**canonical 里没有
`max_tokens`、没有 `top_p`、没有 `stream`**。`stream` 是 `planFor()` 按调用方式加/删的
（`AiProviderProtocol.h:657-658`），加进去的那句注释解释了为什么必须由它管：
body 上写了 `stream` 但 URL 忘了切的调用，会从一个根本没收到消息的服务那儿拿到整段回复。

`planFor()`（`AiProviderProtocol.h:633`）按**地址**选 dialect（`dialectForUrl:72`）：

| 地址包含 | dialect | 路径 | 我们额外加的东西 |
|---|---|---|---|
| `anthropic` / `claude` | Anthropic | `/v1/messages` | `max_tokens: 4096`（`:272`，**它必填**）、`anthropic-version` |
| `googleapis` / `gemini` | Gemini | `/v1beta/models/<m>:streamGenerateContent` | 无 |
| 其余一切 | OpenAI 兼容 | `openAiUrl()`：`/v1` 结尾补 `/chat/completions`，否则补 `/v1/chat/completions` | **无** |

### 关键：OpenAI 兼容分支是**原样转发**

```cpp
case Dialect::OpenAiCompat: default:
    plan.url = openAiUrl (baseUrl);
    if (! apiKey.empty()) plan.headers.push_back ({ "Authorization", "Bearer " + apiKey });
    plan.body = req.dump();          // ← AiProviderProtocol.h:705，只改过 model 与 stream
    break;
```

⇒ **`temperature: 0.4` 一字不改地发给每一个 OpenAI 兼容服务，不管它收不收。**
Anthropic / Gemini 是反过来从 canonical 里"抄"字段（`:289-290`、`:530-531`），canonical 有它才有。

### 预设连接（`connectionPresets()`，`AiProviderProtocol.h:752`）

| id | baseUrl | 默认 model | 要 key |
|---|---|---|---|
| `local` | `http://127.0.0.1:8080` | `local` | 否 |
| `openai` | `https://api.openai.com` | **`gpt-4o-mini`** | 是 |
| `deepseek` | `https://api.deepseek.com` | `deepseek-chat` | 是 |
| `anthropic` | `https://api.anthropic.com` | `claude-sonnet-4-5` | 是 |
| `gemini` | `https://generativelanguage.googleapis.com` | `gemini-2.0-flash` | 是 |

**五个，没有 Astra** —— 客户是手动改的 model 名。用户自己保存的连接只存
label / baseUrl / model，**故意不存 key**（`connectionPresets()` 上方的注释：存别人的 key 是偷窃，存占位符
会给出比空字段更差的错误）。

### 错误怎么变成那句话

`describeFailure()`（`AiProviderProtocol.h:1036`），`case 400:` 只有两行：

```cpp
lead = "the request was refused (400)";
// 然后：lead += ": " + condense (serverMessage (body));
```

**400 与 422 都没有 `advice`**（401/403/404/413/429/5xx 都有，`422` 只有一句
`the service understood the request and refused it`）。这就是客户看到的全部内容 ——
一句通用话 + 服务端原文。最终落到聊天里是 `AiPage.h:4851` 的
`push (AiLog::Kind::error, e.what())`。

---

## 2. 根因（分成三层，别混在一起）

| 层 | 是谁的问题 | 结论 | 证据强度 |
|---|---|---|---|
| ① Astra 在 Chat Completions 上不支持 function calling | OpenAI | 带 `tools` 必然 400（`unsupported_endpoint`） | 三处独立来源一致 + 客户实测 |
| ② OpenAI 的错误消息自相矛盾 | OpenAI | 让你设 `reasoning_effort: none`，设了又说 `none` 不允许 | 客户截图原文 |
| ③ 我们把所有 400 压成一句、不给下一步 | **我们** | 用户只能自己猜，猜错一次就再来一轮（这次就猜了两轮） | 代码可读 |

**③ 是这次唯一该动手的。** ①② 我们改不了，但可以翻译成人话。

### 一条曾标"未验证"的推断 —— 已证实，见 §11.1

「Astra 这类推理模型还拒收 `temperature`」：官方迁移口径确认 **`temperature` / `top_p` /
`logprobs` 一律拒收**，不是"可能多一个 400"，而是"发出去就必 400"。
原文保留在下面，只作为当时的判断过程：

> `o1` / `o3` 系列确实拒收任何非默认 temperature（`Unsupported value: 'temperature' does not support
> 0.4 with this model. Only the default (1) value is supported.`），Astra 是否同样，**必须先用第 4 节
> 的假服务器 + 一次真调用验掉**，不要写进用户可见文案里当事实。

---

## 3. 目标与非目标

**做**
1. 400 / 422 的文案能认出**三类**服务端子句，各给一句人话 + 下一步；
2. （建议）识别推理模型时**不发 `temperature`**，让"换掉工具继续用 Astra"这条路也能走通；
3. 上面两条都要有**离线断言**，不需要 key、不需要网络。

**不做**
- **不做 Responses API**。理由见 §5.3。
- 不改 `tool_choice` 的现状（收尾轮整段不发 tools 是对的）。
- 不改 `openAiUrl()` 的字节级行为。
- 不加 `max_tokens`（见 §6 陷阱 3）。
- 不做中英文分叉：页面文案全是英文，中文只在 `docs/` 里。

---

## 4. 动手前第一步：先证明我们到底发了什么

**别先改代码。** 先起一个会回 400 的假服务器，把客户那段 body 抓下来 —— 这一步能同时回答
「temperature 到底发没发」「tools 的形状对不对」「400 进来之后页面显示什么」，而且**不花钱、不联网**。

建议新增 `tools/ai_400_probe.py`：

```
python tools/ai_400_probe.py --port 8099 --body tools/_400_bodies/astra.json
```

- 对任何 `POST` 回 400，body 用 `--body` 指定的文件（把客户那两段原文各存一份）；
- **同时把收到的请求体原样落到 `tools/_400_bodies/received.json`** —— 这是"我们发了什么"的物证；
- 然后把 AI 页的地址填成 `http://127.0.0.1:8099`，模型填 `gpt-6-astra`，发一句话。

预期（改之前）：页面只有 `the request was refused (400): <原文>`；
`received.json` 里能看到 `temperature: 0.4`、`tools: [...]`、`tool_choice: "auto"`。

这个探针做完**留在仓库里**（`tools/` 是 tracked，`_ws/` 是 gitignored，别放 `_ws`），
以后每条 AI 分支都能拿它验文案。

---

## 5. 方案

### 5.1 方案 A（必做）：400 / 422 认出子句，给下一步

改 `describeFailure()` 的两个分支。设计要点：

```cpp
// 伪代码，形状不要照抄
if (status == 400 || status == 422)
{
    const std::string said = serverMessage (body);         // 命中判据只看这里
    if (looksLikeToolsUnsupported (said))   // "unsupported_endpoint" / "not supported for" + 工具词
        advice = "this model does not take tool calls on /v1/chat/completions - "
                 "pick gpt-4o-mini or deepseek-chat, or switch the tools off";
    else if (looksLikeSamplingRejected (said))   // "'temperature' does not support" / "unsupported_value"
        advice = "this model refuses sampling parameters; the plugin sends temperature 0.4";
    else if (looksLikeReasoningContradiction (said))  // "reasoning_effort"
        advice = "the service is contradicting itself here - its own advice is not settable; "
                 "switch model rather than following it";
}
```

**必须遵守的三条：**

1. **判据只能看 body 文本，不能看状态码。** 400 同时也是"消息太长""schema 不合法"的码，
   按码分档必然误伤。
2. **`describeFailure` 是纯函数**：不许联网、不许读 `UiSettings`、不许读全局。模型名/地址
   需要的话以参数传进去（现在是 `(status, body, url)`）。
3. **服务端原文必须保留**。`condense(serverMessage(body))` 那一段不能删 —— 用户贴给我们看的
   就是它，删了他没法转述给服务商。我们的 advice 追加在后面（现在的写法是先 lead 再 `\n` + advice）。

**文案风格**：跟现有几条一致 —— 小写开头、一句话、说明"下一步做什么"而不是"哪里错了"。
现有例子：`"check the key for api.openai.com, or switch to a local server"`。

### 5.2 方案 B（建议做）：推理模型不发 `temperature`

**改在哪：`AiPage::postChat`（`AiPage.h:5995`），不要在 `planFor` 里删。**

理由：`planFor` 是三个 dialect 共用的，在那儿删会连带掐掉 `claude-sonnet-4-5`
（它收 temperature）。canonical 层删则只影响这一个请求，Anthropic/Gemini 分支自己会判断有没有。

**怎么知道是"推理模型"** —— 两条路一起用，别只走一条：

| 判据 | 好处 | 代价 |
|---|---|---|
| 模型名匹配（`o1` / `o3` / `gpt-5` / `astra` 前缀） | 零成本、立刻生效 | 名单会过时；新模型要补 |
| 收到带 `temperature` 的 400 后记一笔 | 自愈，不需要维护名单 | 每个 model 第一次要失败一轮 |

记录放哪：`UiSettings` 已有 settings.json 机制（`Source/ui/UiSettings.h`，加个键即可，
参考 `generatedDir` 的 load/save 写法）。键按 `<host>/<model>` 存，别按 model 单独存
（同一个模型名在不同服务上行为可能不同）。

**两种都做的话，顺序是**：先按名字判断 → 不发；真撞了 400 且子句命中 → 记下来，下一轮不发。
第一条已经能覆盖 99%，第二条是兜底。

### 5.3 方案 C（明确不做）：支持 Responses API

要让 Astra 带工具能用，得新写一条协议：`/v1/responses` 的请求形状、它自己的流式事件
（`response.output_item.added` 之类，跟 SSE 的 `data: {"delta":...}` 不是一回事）、工具调用的
回填形状（`function_call_output`）、以及一套新的错误映射。

收益：让一个**插件不需要**的推理模型可用 —— 这个 agent 的工作是拧旋钮，`gpt-4o-mini` 和
`deepseek-chat` 都够用。**为它写第四条 dialect 不划算。**

如果以后真有需求（比如某个客户只能用自家部署的 Responses 端点），再单开一份 `docs/HANDOFF_AI_RESPONSES.md`，
不要塞进这次。

---

## 6. 会踩的坑（都是实测过的）

1. **`openAiUrl()` 不能动。** `AiProviderProtocol.h:120-124` 的注释写死了原因：默认端点是本地服务，
   路径悄悄变了会变成"看起来像服务端的问题"的回归。要加路径规则只能加在别的 dialect。
2. **`temperature` 只在 canonical 有 → Anthropic/Gemini 才抄得到。** 在 `planFor` 里删会连带
   掐掉 Claude。见 §5.2。
3. **不要往 body 加 `max_tokens`。** 新的 OpenAI 模型要 `max_completion_tokens`，`max_tokens`
   在部分模型上直接 400 —— 这是在"修 400"的时候新造一个 400。Anthropic 那个 `max_tokens: 4096`
   是它自己必填才加的，别推广。
4. **`tools/ai_provider_test_obj/` 陈旧会静默 PASS。** `ai_provider_test.ps1` 的注释专门警告了：
   用相对路径编译时 `__FILE__` 两跳找不到 `Source/ai`，所有 shipped-document 断言被跳过，
   照样打印 `PASS`。⇒ **看 `PASS (n/n)` 里的 `n`**，加断言之后 n 必须变大。
5. **测试必须放 `tools/`，不能放 `_ws/`。** `_ws/` 是 gitignored，换了 worktree 测试就消失
   （`tools/ai_provider_test.cpp:1-9` 的注释就是为这个写的）。
6. **构建只能走** `& powershell -File scripts/build-line.ps1 -BuildTree C:\osb -Target ErraSynth_All -Log <自起的名字>`。
   bash 里直接 `ninja` 必挂（缺 INCLUDE/LIB）。判据是构建戳 == HEAD，不是 `exit=0`。
7. **`describeFailure` 的断言是子串匹配**（`tools/ai_provider_test.cpp:632-661`）。新文案里的
   关键词要短、要唯一，别用整句 —— 整句一改断言就全红，而这类文案本来就会改。
8. 页面文案进聊天的那一行是 `AiPage.h:4849`（`AiLog::Kind::error`）。改完想看效果就那一行。

---

## 7. 验收

| # | 项目 | 判据 |
|---|---|---|
| 1 | 探针 | `tools/ai_400_probe.py` 跑起来，`received.json` 里能看到 `temperature` / `tools` / `tool_choice` |
| 2 | 离线测试 | `powershell -NoProfile -ExecutionPolicy Bypass -File tools\ai_provider_test.ps1` → `RESULT: PASS (n/n)`，**n 比改之前大 ≥3** |
| 3 | 新增断言 ≥3 条 | ① 带 `unsupported_endpoint` 的 400 给出"换模型"建议 ② 带 `'temperature' does not support` 的 400 指出我们发了 0.4 ③ 带 `reasoning_effort` 的 400 说明是服务端自相矛盾；④ 一条**反例**：普通 400（"message too long"）不许被误判成上面三种 |
| 4 | 真机 | 假服务器上页面文案可读、原文没丢；有 key 的话用 deepseek 跑一轮带工具确认没回归 |
| 5 | 构建 | 三目标，构建戳 == HEAD，`error C` / `error LNK` 各 0 |
| 6 | 装机 | 四落点 + 备份 + `INSTALLED.json` 写 `took_over_from`（见 `AGENT_START_HERE.md`） |

**不需要验的**：Astra 全链路（没 key，且方案 C 明确不做）。这条写进报告里，不要假装验过。

---

## 8. 需要 erra 拍板的三件事（开工前问，别自己定）

1. **客户到底非用 Astra 不可吗？** 如果只是"填了个听起来高级的模型名"，让他改回
   `gpt-4o-mini` 就结束了，A 可以只做（甚至只做 A 里第 ① 类）。
   如果他要的就是 Astra，那 B 必须做，而且要先验掉"temperature 到底收不收"。
2. **预设里要不要加一条明确标注的推理模型？** 比如多一个 `openai-gpt5` 条目，
   `note` 写 `"reasoning model: no tool calls on this endpoint"` —— 用预设的 note 栏直接把坑
   写在按钮上，比事后报错便宜。
3. **要不要在 UI 上提前提示？** 比如选了名字像推理模型的题，连接面板下面出一行灰字
   "this model may not accept tools"。做起来小，但会多一处要维护的文案。

---

## 9. 做完报告什么

按 `AGENT_START_HERE.md` 的报告协议，另外必须写清：

1. 探针抓到的 `received.json` 关键几行（证明改前发了什么）；
2. `ai_provider_test.ps1` 的 `PASS (n/n)` 前后两个 n；
3. 假服务器上页面显示的**完整**文案（原文 + 我们的 advice 两段）；
4. 哪些**没验**（Astra 全链路、真 OpenAI key 的 400）；
5. 有没有顺手发现别的问题（比如 `describeFailure` 缺 `advice` 的状态还有哪些）。

---

## 10. 相关文档

| 文档 | 什么时候看 |
|---|---|
| `docs/AGENT_START_HERE.md` | 开工、构建、装机、报告协议 |
| `docs/AI_GUIDANCE_DESIGN.md` | AI 层为什么这么分层（provider / session / page 三块） |
| `docs/AI_AGENT_KNOWLEDGE.md` | agent 的文档体系与 `load_skill`（§13 提到本层的测试策略） |
| `docs/AGENT_PITFALLS.md` | 控制口的坑；§16 是这次已修的两条报错 |
| `tools/ai_provider_test.cpp` | 本层唯一的离线回归，2146 行，`testErrorTranslation()` 在 610 行 |
| `tools/ai_400_probe.py` | 假服务器：选一种拒答回给页面，并把页面真正发出去的请求打出来 |

---

## 11. 状态（2026-10-31 22:10，`c68573a` + `943dffe`）

| 项 | 结果 |
|---|---|
| §5.1 400/422 分类 | **已落地**。判据看 body 里的文本（`message` + `type` + `code` + `param`），不看状态码 —— `serverMessage()` 只取 `message`，而 `unsupported_endpoint` 在 `code` 里，只读 message 会漏判 |
| §5.2 推理模型不发 temperature | **已落地**。名单 `o1/o3/o4/gpt-5/gpt-6/astra`，按最后一个 `/` 之后比对，`openai/gpt-6-astra` 这种转写也算 |
| 连接测试 | **顺手修了一条本单没写的**：`testRequestBody()` 发 `max_tokens: 8`，5.x/6.x 直接拒 ⇒ 测试按钮在 Astra 上必然失败。现按模型分叉成 `max_completion_tokens` |
| 离线回归 | `PASS (535/535)`，改前 518（**+17**） |
| 真机 | 构建树 exe + 假服务器：`gpt-6-astra` **不发** temperature、42 个工具照发；`gpt-4o-mini` 照旧发 0.4（无回归） |
| 探针 | `tools/ai_400_probe.py`，六个用例，含两个反例（普通 400 / 我们自己 schema 写错） |
| §5.3 Responses | **仍未做**。目标是"Astra 带工具能用"时它是唯一路，代价见下面 §11.3 |
| 未验 | 页面把那句文案渲染出来的样子（要 GUI 抓图）；Astra 真链路（本机没有 OpenAI key） |

### 11.1 §2 那条"未验证的推断"已证实

官方迁移口径：`temperature` / `top_p` / `logprobs` **一律拒收**；`reasoning_effort` 不支持
`none`/`minimal`（合法值 low/medium/high/xhigh/max）；**Chat Completions 上没有 function
calling**，要工具只能 `/v1/responses`。

### 11.2 §5.1 里那句 advice 是错的

原文写 "or switch the tools off"。代码里**没有关工具的开关**：`toolsForRequest()` 只按
`aiAudition` 滤掉 4 个 note 工具，仍发 42 个。落地时改成了只给"换模型"一条路。

### 11.3 「自己要用推理模型」的技术路线（待立项）

分三层，L0 已完成，L1+L2 未做：

| 层 | 内容 | 状态 |
|---|---|---|
| L0 参数层 | 识别推理模型 → 不发 temperature、连接测试改 `max_completion_tokens` | 已完成 |
| L1 端点路由 | `dialectForUrl()` 是**按地址**判的，而 Responses 与 Chat Completions 共用 `api.openai.com` ⇒ 必须改成按 `host+model` 能力判，撞 400 后缓存自愈 | 未做 |
| L2 Responses 协议 | `responsesBody()` / `feedResponsesStream()` / `parseResponsesReply()`，约 300 行；循环零改动，因为 `parseReplyFor` 已经把它折回 chat-completions 的 `choices[0].message` | 未做 |
| L3 循环语义 | `reasoning` item 只需在**一次 run 内**回填（run 作用域的 `vector<Json>`），不落盘、不改 session 格式 | 未做 |
| L4 观测 | 首 token 慢要提示；effort 先固定 `medium`，`UiSettings` 留键位不给 UI | 未做 |

**硬约束**：本机只有 DeepSeek 的 key，`/v1/responses` 无从实测。L2 做完只能算"离线通过"，
不算"能用"，除非拿到一个能跑 Astra 的 OpenAI key —— 报告里不许把它写成验过。

**但 L1/L2 已经不是唯一路**：见 §11.4 —— `deepseek-reasoner` 支持工具调用，现有 key 就能跑。

### 11.4 2026-10-31 深夜：推理模型**现在就能用**，但不是 OpenAI 那条路

三个实测结论，每一个都推翻了本文档或上一轮报告里的一条假设。提交 `21db500`（超时）、
`c1af014`（探针）。

**① `deepseek-reasoner` 支持 function calling。** 网上三处资料说"reasoner 不支持 tools"，
是旧信息。实测：带 `tools` + `tool_choice: auto` → HTTP 200，真的返回 `tool_calls`；两轮工具
回填（`content: ""` 的 assistant 轮 + `role: "tool"`）→ 200，最终正常回答。
⇒ **本机现有的 key 就能跑推理模型**，§11.3 那条"硬约束"不再是阻塞项。

**② OpenAI 的推理模型会被 10 秒 socket 超时打死 —— 已修。**
推理模型先算后说，在线上就是静默。公开数据：o3 medium 首 token ≈45s、GPT-5 high ≈66s、
o3 high ≈180s。实测旧代码：假服务器一声不响，客户端 **12.0s RST**
（`tools/ai_silent_probe.py`）—— 报的是"连接被重置"，与真实原因毫无关系。
现在按模型分叉：推理模型 180 秒，其余仍 10 秒（`gpt-4o-mini` 复测仍 12.04s RST）。

JUCE 的 WinINet 后端**一个值同时设五个超时**（`juce_Network_windows.cpp:337-341`），
做不到"短连接 + 长读"，只能整个值换。代价：服务端接受连接后挂死要 3 分钟才报错；
STOP 不受影响 —— 它 cancel socket，不等超时。

**③ 真跑一轮完整循环通过。** 构建树 exe + 真 `deepseek-reasoner` + 一句话需求：
`library_list` → 参数名写错被拒（我们的文案写着 "list the names rather than guessing again"，
模型照做，改去列表而不是继续猜）→ `note_chord` 参数类型写错（字符串 vs 数字）→ 自己改对
重试 → `sound_off` → 写出结论。
⇒ **工具报错文案确实在引导模型行为**。这是本页设计的核心假设，现在有证据了。

**仍未做**：
- `max_tokens` 截断时 `content` 为空（reasoner 的 reasoning token 也算输出），
  页面会 push 一个空行，不说"被截断"。**这一条还在**，见 §11.5 末尾。

### 11.5 2026-10-31 23:42：名单拆成三问（`7a2b81e`）

§11.4 末尾那两条遗留，一条已修、一条按原方案修是错的。

**① 一个名单在回答三个问题，必须拆。** `looksLikeReasoningModel()` 同时决定了
"不发 temperature""用 `max_completion_tokens`""给 180 秒超时"。前两条对 OpenAI 家族成立，
第三条只是巧合 —— 而 `deepseek-reasoner` 正好是"拒温度但**从不静默**"的那一类
（首字节 0.16s、4184 个 reasoning delta、最长静默 0.38s）。直接把它加进原名单，会让
**当前最快那条路**上的每次卡顿都要 3 分钟才报错。

现在每个调用方问自己的问题：

| 判据 | 回答什么 | 谁在用 |
|---|---|---|
| `looksLikeReasoningModel` | 拒 temperature 吗 | `postChat` 决定发不发 0.4 |
| `thinksBeforeSpeaking` | 会静默思考吗 | `AIProvider` 决定 10s 还是 180s |
| `requiresNewTokenCap` | 拒 `max_tokens` 吗 | `testRequestBody` 决定 cap 用哪个名字 |

`deepseek-reasoner` 只进第一问。加之前实测（真 key）：`max_tokens:8` → 200、
`max_completion_tokens:8` → 200、`temperature:0.4` → 200 且被忽略。
所以 cap 保留旧名（改动更小，中转站也更可能认），超时保留 10 秒。

**② 「收窄 o1 前缀」是错的方向。** `o1-mini` / `o1-preview` 不支持 system 角色，
而这个页面的整个 agent 就是一条 system 消息。把它们从名单里摘掉，只会把报错
从"没有 system 角色"换成"没有 temperature" —— 两个都发不出去，只是换了个症状。
真正缺的是**那条 advice**：现在 400 里出现 system 角色被拒，会说
"this model takes no system message, and the agent is one - pick another model"。
前缀原样保留（它们确实也拒 temperature，留在名单里是对的）。

**验过的（构建树 exe，四个模型各发一次真请求）**：

| 模型 | temperature | 工具 |
|---|---|---|
| `deepseek-reasoner` | **ABSENT** | 42 |
| `deepseek-chat` | 0.4 | 42 |
| `gpt-6-astra` | ABSENT | 42 |
| `gpt-4o-mini` | 0.4 | 42 |

**超时对照**：`deepseek-reasoner` 静默 14s → **12.03s 断开**（短超时没被带偏）；
`gpt-5.6` 静默 20s → 仍连接并收到答案（长超时没坏）。离线 `PASS (546/546)`，改前 535。

**仍未做**：`max_tokens` 截断时 `content` 为空那条。它现在更值得做了 —— reasoner 已经
被正式当作推理模型，而它的 reasoning token 也算进 cap，撞截断的概率比 `deepseek-chat` 高。


