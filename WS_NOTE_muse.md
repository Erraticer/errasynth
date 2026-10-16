# WS_NOTE · ErraSynth·Muse（ws/agent-preset）

> 分支 `ws/agent-preset` ｜ worktree `D:\errasynth-ws\agent-preset` ｜ 合并顺序 2
> 基线 `baseline-20260929` = `1d1419d`（worktree 开工时 HEAD，`git status` 干净）
> 开工日期：2026-09-29

## 本线目标（任务卡 WS-B，含原 WS-D）

一个对话 agent 调两类工具：**控制参数**（generate_preset）／**调音频模型**
（import_wavetable、generate_wavetable）。AI 走 **BYOK 云端 API**，验证闭环纯本地。

| # | 交付物 | 状态 |
|---|---|---|
| 1 | `AIProviderLayer`（BYOK；OpenAI 兼容 + Anthropic + Gemini + DeepSeek + 用户自存地址） | 🟢 **含 P0 易用性补齐 + L3 反馈层 + 连接选择器，四层验证全绿**；Muse 线已并入 main（`0980eb0`） |
| 1b | **连接选择器**（4 个等分按钮 → 1 个下拉 + 方言徽章 + SAVE，连接成为用户数据） | 🟢 2026-10-02 本轮，见下节 |
| 2 | `generate_preset`（文字→预设 JSON，活参数白名单） | ⬜ 未开工 |
| 3 | `import_wavetable`（任意音频→波表，MVP 零 API） | ⬜ 未开工 |
| 4 | `generate_wavetable`（文生音频云 API→波表，后挂） | ⬜ 未开工 |
| 5 | headless 渲染→音频分析→自动修正闭环 | ⬜ 未开工 |

## 当前状态

🟢 **2026-10-02** — Muse 线**已并入 main**（`0980eb0 merge: 合入 Muse 线…`），
本线 HEAD 快进至 `0980eb0`。本轮新增**连接选择器**（见下节），三目标构建 + 装机 + 四张抓图已验证。
（此前状态：交付物① + P0 + L3 + L4 + agent 知识层（L0 人格 / L1 领域文档 + 校验器 + `load_skill`）代码完成。）

## 体验分层的推进顺序（学博已确认按此顺序做）

| 层 | 内容 | 状态 |
|---|---|---|
| L1 连接层 | baseURL / model / key 填得进去 | 🟢 已提交（`d15eb91`） |
| L3 反馈层 | 错误说人话 + 流式输出 | 🟢 已提交（`2fd6855`） |
| **L4 可信层** | **撤销（`generate_preset` 的前置条件）** | 🟢 **本轮完成** |
| L3 第二半 | 本轮改动汇总（"这次改了这 5 个"） | ⬜ |
| L2 信任层 | 对话落盘、key 存放说明 | ⬜ |
| L5 成果层 | 交付物②③④ | ⬜ |

排序理由：**下面的层不成立，上面的层就没意义** —— 连不上的人用不到 `generate_preset`。
而 L3 排在最前是因为它最便宜且立刻能被感知；L4 必须和②一起做，否则 AI 一次改十几个参数、
用户按下去难听却没有撤销，第二次就不敢按了。

## L3：从"会填"到"看得懂"（本轮）

两件小事，都落在协议层（纯逻辑、可离线断言），`AiPage.h` 只加薄接线。

### 1. 错误翻译（`describeFailure` / `describeUnreachable` / `describeNonJson`）

原来直接把服务端原话甩给用户：

```
HTTP 401: {"error":{"message":"Incorrect API key provided: sk-...","type":"..."}}
```

问题不是难听，是**它指错了嫌疑人**：`Incorrect API key provided` 对过期 key、对别的服务的 key、
对尾随换行的 key 都会出现，三种情况它都在指控用户。而且用户分不清哪半是诊断、哪半是管道。

现在拆成三段，按人读的顺序拼：**发生了什么（用用户的词）→ 服务端自己的那句话 → 该做什么**。

| 状态 | 用户看到的 |
|---|---|
| 401（付费地址） | `the key was rejected (401): Incorrect API key provided: sk-x` + `check the key for api.openai.com, or switch to a local server` |
| 401（**本地**地址） | `this service wants a key (401)` + `paste a key for 127.0.0.1:8080` ← 本地不该指控用户 |
| 404 | 报**实际请求的地址**（`.../v1/chat/completions`），因为补路径是 404 的常见原因 |
| 429 | `too many requests, or the quota is used up (429)` + 指向 host 的套餐 |
| 5xx | `the service failed (500)` + `this is on their side` |
| 连不上 | 本地地址问"本地服务起了吗"，远程问"网络/地址" |
| 200 非 JSON | `the address answered, but not like an API (not JSON)` + 指向代理/网页 |

三个方言的 `error.message` 形状不同但位置相同，`serverMessage()` 统一挖；`detail`/`message`
兜底那些不这么包的转发服务。**不搬错误类型串**（`invalid_request_error`）：那是服务端的词汇表，
不是用户的；状态码保留，因为支持工单会问它。

### 2. 流式输出（`feedStream` + `StreamState`）

一次补全要几秒到几十秒，期间页面只能显示 `waiting for the model [...]...` ——
**和"请求已经死了"长得一模一样**，唯一的分辨办法是再等更久，而那恰好是人最不擅长的。
流式把这个歧义直接消掉：答案在被写出来的过程中就能读。

解码器放协议层的理由和出门翻译一样：**纯逻辑，而且它错起来只在换成 Gemini 那天才看得见**。

三个方言的差异，每一条都是坑：

| 方言 | 坑 |
|---|---|
| OpenAI | 工具调用**分片**到达（按 index），`arguments` 是一段字符串，**必须拼完才是合法 JSON** |
| Anthropic | 事件式；id/name 在 `content_block_start` 里只announce一次；arguments 走 `input_json_delta` 分片 |
| Gemini | 整块 `parts` 到达 ⇒ arguments **必须赋值而不是追加**，否则重复一块就翻倍 |

`StreamState::callAt(slot)` 按**provider 自己的 index** 索引，不按 vector 位置 ——
Anthropic 的 index 数的是 *content block*，前面有个 text block 时工具调用是 block 1，
按位置索引会把它塞到 slot 0 而顶掉文字。

结束方式三家也不同：OpenAI `data: [DONE]`、Anthropic `message_stop`、Gemini 直接断。

**非 SSE 回退**：服务器忽略 `stream: true` 时回一个普通 JSON 对象。此时 `sawEvent == false`，
`AIProvider` 把整段 body 当普通回复重新解析 —— 所以「加了流式」不会让任何一台服务器丢答案。

`AIProvider` 侧：`complete()` / `completeStreaming()` 都转发给私有的 `send(...)`，
逐行读、按 `\n` 切帧、残行带到下一次读。`[DONE]`/`message_stop` 一到就主动结束，
不等 socket close（否则每次回复白等一个往返）。

UI 侧：`AiLog::extendLast()` —— **续写最后一行而不是新起一行**，否则逐词到达的答案会变成一列单词。
队列的 `Line` 加了 `append` 标记走同一条消息线程通道。每轮 `sawDelta_` 清零，
避免"流式 + 工具调用"时下一轮的文字被追加到上一轮已经显示的那段后面。

## L4：撤销（本轮）

### 两个已拍板的决定，和它们换来了什么

| 决定 | 含义 | 换来什么 |
|---|---|---|
| **A2 粒度** | 一个用户请求 = 一步（不是每个 `set` 一步） | 一次预设十几个参数，用户按一次就回到原处；符合"我刚才让它做的事"的心智 |
| **B2 结构** | 存**整份**参数快照 + 整份调制接线（不是"只记被改的前值"） | 才敢保证"撤销后和之前一模一样"——而这正是用户敢按按钮的唯一理由 |

### 一个必须说清的语义：撤销回到"这一轮开始前"

**不是**"只撤销模型自己写的那几个值"。用户在模型的这一轮之后手拧了一个旋钮，撤销会把它一起还原。
这是全量快照的必然形状，也是 B2 的价格；换来的是"你不喜欢的那个预设不留一点自痕迹"。
已写成断言（`undo: a control changed after the turn is put back too`），不是口头约定。

### 覆盖边界（诚实清单）

| 能还原 | 说明 |
|---|---|
| 控制表全部条目 | 走 `setMany`，**和 AI 写参数完全同一条路**（钳位、听觉保护、参数表都在里面） |
| 调制接线（source→destination + 每条的 depth/bipolar/stereo/bypass/power） | 走 `mod disconnect` / `connect` / `set` |

| 不能还原 | 为什么 | 怎么处理 |
|---|---|---|
| `library_wavetable_load` 载入的样本 | 样本存在引擎里，**没有任何控制名指向它** | `toolLeavesTrace()` 点名，撤销条显示 `(partial)`，日志里明说"那个波表还载着" |
| `preset_load` 带进来的波表 | 同上（`importPreset` 会换波表） | 同上 |
| `generate_sample` 生成的样本 | 同上 | 同上 |

**为什么不用现成的 `getStateInformation` 全量 blob**：它带全部波表的采样数据，
一份就几 MB（本方案几 KB），必须在消息线程取，而且是**整体替换**——它没法在动手前告诉你"我准备改 12 个值"，
而那正是撤销条上那行字的用途。预设扫描用它是对的（要的就是"原封不动还原"），撤销不是同一个问题。

### 一条最容易写错、也最贵的规则：接线按**名**还原，不按槽号

槽号在矩阵被重接之后**就不代表同一个连接了**——`modulation_3_amount` 换个接线就是另一条。
所以每条链接靠 `source`/`destination` 还原（`mod set` 接受成对寻址），而 `modulation_<n>_*`
**只在重建后仍代表同一条时才按值写**。

具体规则：重建把矩阵自下而上填满，所以它占用的槽是 `1..n`；这 `n` 个槽的旋钮交给 `mod set`，
**n 以上**的槽保持空着、照常按值还原——顺手把"某个 connect 在空槽上留下的旋钮值"清掉。
`_ws/_ai_provider_test.cpp` 里有个 `FakeEngine` 专门证明这条：**快照→改动→还原→逐字段比对相等**，
三种场景（加链接 / 重接链接 / 清空矩阵）全部精确回到原样。

### 快照是惰性的，所以"只问不做"的一轮不留按钮

在**本轮第一个会改状态的工具**执行前才取快照（`toolMutates()` 分类 19 个工具）。
只读的一轮从不取快照 ⇒ 不会因为问了一句"你能做什么"就冒出一个按下去没反应的撤销条。
`run()` 收尾时与当前状态比对，**没有差异就不压栈**。

### UI：`undoBar_`

只在栈非空时出现（`addChildComponent`，和 `genBar_` 同一范式），所以它**在不在**本身就回答了
"刚才那轮到底改了没有"。文案 `undo: 12 controls, 1 mod link`；模型还在跑时**禁用**
（正在写的这一步还没写完，撤一半不是撤销）。栈上限 20 步。

### ⚠ 本轮顺手抓到的**严重缺陷**：AI 页在第一次"纯文字回答"之后就死了

不是我本轮引入的逻辑，是**我在 P0 那轮写的**。查 `stopping_` 时发现：

`setStopping(false)` 只出现在 `run()` 的**尾部**，而 `run()` 有**两个 `return`**——
其中一个正是"模型直接给文字、没有工具调用"这条**最常见的路径**。于是：

```
stopping_ 永远为真
  → 按钮一直显示 STOP（哪怕线程早已结束）
  → 下一次点击走 stopWork() 而不是 send()
  → stopWork() 里 send_.setEnabled(false)
  → 之后没有任何代码会重新启用它 ⇒ 页面永久不可用，直到重建插件窗口
```

而 `setStopping(false)` 上方原来的注释恰好写着"the button never stays on STOP"——**意图如此，实现没做到**。
那些跳过清理的出口，正是没人会想到去测的那些。

**修法**：把收尾（`abort()` / `setStopping(false)` / 定案撤销步）收进 `run()` 顶部的 RAII 守卫
（局部结构体 `OnExit`），**四个出口一次覆盖**；控件那半边改走 `callAsync` 回消息线程
（原来那句"能在工作线程里直接动控件"只是因为它几乎从不执行）。顺带把撤销条的启用状态也绑上。

> 这个缺陷四层离线验证**全都测不到**——它们都不跑 UI。它落在主控的构建/装机/验收那一步。
> 建议验收里加一条：**连续发两条纯文字消息**（不触发工具），确认按钮回到 SEND 且仍可发。

## P0：让①从"能用"到"用户会填"

评估①的**用户路径**后补的 4 件事（都在 `AiPage.h` + `AiProviderProtocol.h` 内）：

| 补的东西 | 解决的用户问题 |
|---|---|
| `ConnectionHint` 空态引导面板 | 打开 AI 页看到一片空白输入框，不知道该填什么 |
| `PresetRow`：4 个 provider 一键填充（local / openai / anthropic / gemini） | 要手打 baseURL + model + 前缀，四个都记不住 |
| `TEST` 按钮（复用 `provider.complete()` 发一句 `hi`） | 填完不知道对不对，只能发一条真消息试错 |
| `SEND` → `SEND/STOP` 双态按钮 | 模型慢的时候整个页面卡死，只能关窗口 |

**关键设计**：presets 结构体**故意没有 key 字段**——一键填充只填地址和模型名，
key 必须用户自己粘。省得"一键"把一个共享 key 填进别人的机器。

### ⚠ P0 期间抓到并修掉的真实缺陷（STOP 不生效）

`abort()` 第一版**真的不工作**，是新增的真实 socket 测试抓到的。排查过程与结论：

| 步骤 | 观察 | 结论 |
|---|---|---|
| 1 | 新 live check：`abort()` 后仍等 8.5 s | 复现 |
| 2 | 加时间戳探测 `createInputStream` | 阻塞 **30 s 全在这里**，`read()` 只用 0 ms |
| 3 | 查 stub：`/slow` 把**响应头也拖到最后才发** | **stub 错了，不是代码错了** —— 真实 LLM 是"头立刻发、body 慢慢流" |
| 4 | 修 stub（头先发），重测 | `createInputStream` **59 ms 返回**，阻塞确实在 `read()` |
| 5 | 再测 `cancel()` | **104 ms 解除阻塞** —— JUCE 头文件没骗人 |

**根因**：原来的"阻塞在 connect"是**测试桩的失真**。代码本身的 `cancel()` 机制从一开始就是对的。
同时发现我一度引入的"分块读"改动**是错的方向**（`read()` 会返回 0，被当成 EOF 提前退出），
已回退为 `readBody()`：分块读 + 块间查 `aborted_` 标志 + 收尾再查一次
（避免"取消落在最后一个块"时把残缺 body 当完整回复交出去）。

**留下来当资产的东西**：`_ws/_cancel_probe.cpp` —— 单独隔离验证
"`createInputStream` 快不快 / `cancel()` 灵不灵"的探针。下次再怀疑停止机制，直接跑它，不用猜。

## L0/L1：agent 的知识从 C++ 字符串搬到文档（2026-10-01 本轮）

**问题**：`AiPage::systemPrompt()` 是一段 C++ 字符串字面量。写一段话没问题，写"调制规则 +
每个振荡器的参数表 + 常见音色怎么做"就错了 —— 那句话**每次请求都要付费**（问不问它都要付）、
改它要动两个人都在编的头文件、长过一屏之后没人分得清哪句还成立。`AiPage.h` 里那条指向
"pitfalls 文件"的悬空注释就是活例：**知识写进注释，然后丢掉**。

**方案**：知识搬到文件，问题变成"什么留在 prompt 里"。答案：**人格 + 索引**。

| 层 | 内容 | 何时进 prompt |
|---|---|---|
| **L0 人格** | 模型**是**什么：工具词汇、单位、控制族 | 永远 |
| **L1 领域文档** | 参数表 / 怎么做 / 音色配方 / 原理 | 模型**按名字要**的时候（`load_skill`） |

常驻 prompt 的开销因此只随文档**条数**增长，**不随正文长度增长** —— 第十篇便宜，第一百篇也便宜。
**不用向量检索**：模型读一份标题列表然后点名，是一个能被追责的决定；相似度检索的失败是无声的。

四类文档，因为它们的**坏法不同**：

| 类型 | 是什么 | 能机检到哪一步 |
|---|---|---|
| `reference` | 参数是什么（**必带 `scope`**） | **全文**：正文里反引号的参数名不在引擎参数表里就是 typo（`--params`） |
| `howto` | 有序动作 | 结构可检，数值必须真实 |
| `recipe` | 音色＝一组设定 | 值可校验 ⇒ 可回放 |
| `explanation` | 原理 | **完全不能机检** ⇒ 最该少写的一类 |

外加第五种 `prompt`＝人格，全树唯一一份。

`Source/ai/agent_manifest.json` 是**单一真源**（文件、类型、scope）；`tools/gen_agent_embedded.py`
按 JUCE 的符号规则**算出**符号（不手写）生成编进 exe 的表；`tools/validate_agent_docs.py` 是门禁，
挂在构建里（`ErraSynthAgentDocs` 目标，`ErraSynth` 依赖它）——文档写错＝**构建期**报错并点名文件和原因，
而不是运行期给个错答案。`load_skill` 在**本地**解析（不经过引擎）⇒ 只读、不进撤销栈；
找不到时的错误信息里**列出真实存在的名字**（模型猜第二次时需要被告知）。

### 顺带订正的三处事实错误（老 prompt 里本来就是错的）

| 老写法 | 实际 |
|---|---|
| `distortion_type` 的 enum 写成 `bitcrush`/`hardclip`/`downsample`/`tube` | 真标签是 `Soft Clip` / `Hard Clip` / `Linear Fold` / `Sine Fold` / `Bit Crush` / `Down Sample`（**带空格**） |
| `lfo_1_rate` | **`lfo_1_frequency`** |
| "Levels are in dB" 一概而论 | `osc_1_level` 是 0..1、`filter_1_cutoff` 是半音（8..136）、**`filter_1_drive` 才是 dB** |

> 还有一条容易搞错、写进 `reference` 里了：**`list` 报的是原始值**，UI 显示的是乘过的值
> （`display_multiply`）。按 UI 看到的数字去写 `set` 会差一个系数。

### ⚠ 本轮踩到的两个坑（都很贵，已写进 `docs/AGENT_PITFALLS.md`）

1. **同名命名空间嵌套**：MSVC 把写在 `namespace a` **内部**的 `namespace a` 读作 `::a::a`，
   **不是重开 `::a`**。生成表原来从 `AgentKnowledge.h` 的**中间**被包含（那时 `namespace agent`
   还开着），整张表因此建到了 `agent::agent` 里 —— **编译零错，对 `docs()` 完全不可见**
   （症状是调用处 `C3861`、`agent::embeddedDocs` 报 `C2039`）。**同一个坑第二次触发**：
   在那个位置再包含 `BinaryData.h`，JUCE 的 `namespace BinaryData` 变成 `agent::BinaryData`，
   **编译过、链接期才炸**。修法一处覆盖两个：生成表移到文件**末尾、`namespace agent` 之外**包含，
   并在 `docs()` 前留前置声明。
   > 排查中被三层假象带偏过：`cl /P` 的输出里声明**在**且括号完全平衡、`-showIncludes` 显示
   > 头**确实被包含**、`__has_include` 一直报 YES（**它从来不是嫌疑人**）。真凶是被输出截断的
   > 那条 `C1083`。

2. **离线协议测试只编了 `#else` 分支**：协议测试的包含路径上**没有**生成表，所以它只走
   降级分支 —— **340 条断言全绿，真实构建却一路 `C3861`**。两条路径必须**分别**有脚本覆盖，
   这就是 `_ws/_probe_embedded.ps1` 存在的理由。

### 自验（全绿）

| 检查 | 结果 |
|---|---|
| 校验器（真实树，`--params`） | exit=0，`3 documents + persona` |
| **校验器自身的 16 个坏 fixture** | **16/16 PASS**（`tools/verify_agent_docs.py`） |
| 协议测试（离线） | **340/340 PASS**（原 254，本轮 +86） |
| 真实 TU `ControlServer_Read.cpp` | exit=0，**看得见生成表** |
| 内嵌文档探针 | 4 篇文档、persona 2758 字符、索引 619 字符，中文 UTF-8 正确 |
| **全量构建**（`_ws/_cmake_probe`，本线自建一次性树） | **152 步，`ErraSynth_SharedCode.lib` 链接成功，exit=0** |

> **fixture 测试第一跑就抓到它自己两个 fixture 在"因错误的原因通过"**：一个被 manifest 规则先
> 拦下、从没走到它瞄的符号撞车检查；一个把可选字段整行删了而不是填个坏值。两条都显示为 PASS。
> 教训写进了那个文件的头部：**断言报文的措辞，不只断言退出码**。

## 构建/打包脚本对齐主线（2026-10-01 本轮，第二次提交）

本线这三个脚本**自 fork 点 `835ee89` 起从未改动**（`git log 835ee89..HEAD -- <三个文件>` 为空），
是**纯落后** —— 而主线那边有 **6 个提交**改过它们。所以同步 = 直接拿主线版，**不丢任何本线改动**。

| 文件 | 本线旧 | 主线新 | 补上的东西 |
|---|---|---|---|
| `pack-release.sh` | 2479 B | 3818 B | `ERRA_BUILD_TREE` / `ERRA_SOURCE_TREE`；`_dirty` 与 `_officialui` 目录标记；版本戳记下来源树与产物树 |
| `sync-build.sh` | 2540 B | 5021 B | 删掉重复的扁平安装目录；同步 `moduleinfo.json`；装机前按时间戳备份；MSVC 环境提示 |
| `scripts/build-line.ps1` | 3157 B | 4476 B | SDK `bin` 进 `PATH`（`rc.exe`/`mt.exe` 在那里）；修 `*&1` → `*>&1`；显式先跑 `ErraSynthBinaryData` |

三个文件与 `main` **逐字节一致**（`git hash-object` = `main` 的 blob id），工作树仍全 LF，
`bash -n` 两个 shell 脚本通过、`build-line.ps1` PowerShell 解析通过（427 tokens）。

> ⚠ **旧版 `sync-build.sh` 会带回一个已经修好的 bug**：它的 `FLAT_DIRS` 里还留着
> `D:/Plugins/Erraticer/ErraSynth`。主线注释写明那是 **byte-identical 重复** ⇒
> **FL Studio 会把插件列两次**（`ErraSynth` + `ErraSynth_2`）。主线已删并注明"不要加回来"。
> 本线跑旧脚本会**原样复现**这个问题。

> ⚠ **旧版 `pack-release.sh` 的版本戳陷阱**：产物路径**写死**成 `C:/osb`（主 checkout 的产物），
> 但版本戳算的是**本线**的 `git rev-parse HEAD` ⇒ 会打出一个"**标签写着 `0d0b064`、内容却来自
> 主 checkout**"的包，**而且不报错**。新版用 `ERRA_BUILD_TREE` / `ERRA_SOURCE_TREE` 把这两件事分开。

按线构建入口：`build-line.ps1` 对 `ws/*` 分支会自动映射到
`D:\osb-ws_agent-preset`（分支名 `/` → `_`），本线**尚未**用它出过 Release 树。

## 环境侦察结论

| 项 | 实测 |
|---|---|
| worktree HEAD | `0d0b064`（知识层）+ 本轮构建脚本同步，分支 `ws/agent-preset` |
| JUCE | `D:\errasynth-ws\JUCE`（**8.0.6**）存在 ⇒ worktree 的 `${src}/../JUCE` 能解析，配置不会挂 |
| `D:\vital` | 存在，非 git（本线不碰） |
| 构建树 `C:\osb` | 存在，**当前配置指向主 checkout**（`-I` 里是 `...\2026-09-23-20-46-20\...`） |
| 装机位置 | ⚠ **订正**：早先记的 `D:/Plugins/Erraticer/ErraSynth/` 是主线**已删掉**的字节级重复目录（会让 FL 列两次）。现在只有 `D:/errasynth`（扁平，dll/vst3/exe 并排）+ `%LOCALAPPDATA%\Programs\Common\VST3\ErraSynth.vst3`（bundle 形态） |
| 构建/验收脚本 | ⚠ **订正**：早先记"不在 git 里"**不成立**。`pack-release.sh` / `sync-build.sh` / `scripts/build-line.ps1` 一直在 git 里（本线这三个**已对齐主线**，见上一节）；本线自建的 `_ws/` 才是脚手架（见下） |

### ⚠ 本线实际动过的文件（务必只提交这些）

**本轮（构建脚本对齐主线，2026-10-01 第二次提交）：**

```
 M  pack-release.sh                   `ERRA_BUILD_TREE` / `ERRA_SOURCE_TREE` / `_dirty` / `_officialui`
 M  sync-build.sh                     删重复安装目录 + 同步 moduleinfo.json + 装机前按时间戳备份
 M  scripts/build-line.ps1            SDK bin 进 PATH + 修 `*&1` 重定向 + 显式先跑 ErraSynthBinaryData
 M  WS_NOTE.md                        本笔记
```

三个文件与 `main` **逐字节一致**，本线无独有改动（不是"我们的版本"，纯粹是滞后）。

**上一轮（agent 知识层，2026-10-01，已提交 `0d0b064`）：**

```
 M  CMakeLists.txt                    文档 GLOB 进 BinaryData + 生成/校验两个目标
 M  Source/ai/AiProviderProtocol.h    load_skill 的 schema 与两种回复
 M  Source/ui/AiPage.h                systemPrompt() 三段拼装 + executeTool 的本地分支
 A  Source/ai/AgentKnowledge.h        解析/索引/overlay/缓存（零 JUCE，用 std::string）
 A  Source/ai/agent_manifest.json     单一真源（文件、类型、scope）
 A  Source/ai/prompts/system.md       L0 人格
 A  Source/ai/skills/{reference,howto,explanation}/*.md    L1 三篇
 A  tools/gen_agent_embedded.py       manifest → 编译进 exe 的表
 A  tools/validate_agent_docs.py      门禁（构建期自动跑）+ --params
 A  tools/verify_agent_docs.py        门禁自身的 16 个坏 fixture（人工跑）
 A  docs/AI_AGENT_KNOWLEDGE.md        方案 / 当前状态
 A  docs/AGENT_DOC_AUTHORING.md       怎么加下一篇文档
 A  docs/AGENT_PITFALLS.md            坑清单（补上 AiPage.h 那条悬空引用）
 M  WS_NOTE.md                        本笔记（学博已裁决一起进库）
```

**前几轮（已提交）：** `Source/ui/AiPage.h`（P0 面板/按钮 + L3 流式 + L4 撤销条与快照）、
`Source/ai/AiProviderProtocol.h`（P0 presets/guard/hint + L3 错误翻译 + 流式解码器 + L4 快照/差分/还原计划）、
`Source/ai/AIProvider.h`（流式传输 + 错误翻译接线，`2fd6855`）。

> ⚠ **订正**：本笔记早先写"`.gitignore` 未挡 `_ws/`"——**不成立**。`_ws/` 在第 38 行、
> `releases/` 在第 4 行，**都已挡住**，`git add -A` 吃不进去。本次提交仍然逐个点名文件，
> 不依赖这一点。

`_ws/` 里的东西（本轮新增标 ★）：`_ai_provider_test.cpp/.ps1`（协议层 + **`FakeEngine` 端到端往返**）、
`_ai_provider_juce_check.cpp/.ps1`、
`_ai_live_check.cpp/.ps1`（**真实 socket**）、`_ai_stub_server.py`（OpenAI 兼容桩，含 **SSE chunked** 模式）、
`_build_live_check.ps1`（不启停桩的纯编译版，便于迭代）、
`_cancel_probe.cpp/.ps1`（**隔离探针**：查 connect 耗时 / cancel 是否真解除阻塞）、
`_syntax_check_aiPage.py`，
★ `_cmake_probe/`（**本线自建的一次性构建树**：`configure` + 全量 `ninja`，不碰 `C:\osb`）、
★ `_build_probe.ps1`（带 MSVC 环境跑 `ninja`，从 bash 起会因为没设 `INCLUDE` 连 `<algorithm>` 都找不到）、
★ `_probe_embedded.ps1`（**生成表真的到达 TU**：编一个含 `ai/AgentKnowledge.h` 的 TU 并**运行**它）、
★ `_check_generated.ps1`（用构建树的真实命令行编一个真实 TU）、
★ `_check_with_generated.py` / `_braces.py` / `_hasinc/`（排查命名空间坑时的一次性探针），
以及它们的 log/obj/exe 产物。

## 交付物① 做了什么（AIProviderLayer）

现状：`AiPage::postChat()` 硬编码 OpenAI 兼容形态，无 Anthropic/Gemini。

改动原则：**内部只保留一种形状**（OpenAI chat-completions，本来就是全项目最大公约数），
Provider 层负责出去时翻译、回来时归一。

| 文件 | 角色 |
|---|---|
| `Source/ai/AiProviderProtocol.h` | **纯逻辑，零 JUCE**：方言判定 / URL 拼接 / 请求翻译 / 回复归一。全三方言可离线测 |
| `Source/ai/AIProvider.h` | 只有 JUCE 那半边：POST + 错误上报。一个 `AIProvider` 结构体，无虚函数 |
| `Source/ui/AiPage.h` | `postChat()` 改为调 `provider.complete(body)`；`settingsSummary()` 显示识别到的方言 |

要点：
- **方言由地址决定，不加下拉框** —— 与既有 `AiPage::protocol()`（音频侧 SeedAudio/OpenAI 双方言）同一套规则，避免"同一事实两处可错"。
- **key 一律走 header，绝不进 URL**（Anthropic `x-api-key`、Gemini `x-goog-api-key`）。
  Gemini 本可用 `?key=`，故意不用：URL 是会被贴进日志和截图的那一半。
- **model 只解析一次**再写进请求 —— 否则 body 与 Gemini 的路径可能不一致（那是伪装成拼写错误的 404）。
- **默认端点行为逐字节不变**：`planFor` 的 OpenAI 分支复刻了原 `endpointUrl()` 的补后缀规则。
  改这里会看起来像本地服务器的锅。
  > ⚠ **例外（本轮起的例外，属有意）**：错误文案**不再是**逐字节的
  > `could not reach <base>` / `HTTP <n>: <hint>`，已换成 `describeFailure` 的三段式。
  > 这是学博拍板的 L3 改动，不是回退。请求本身（URL、header、body）仍然逐字节不变。

## 自验证据（四层，全部通过）

| 层 | 手段 | 结果 | 日志 |
|---|---|---|---|
| 协议层 | `_ws/_ai_provider_test.ps1`（cl 编译 + 运行，零网络零 key） | **RESULT: PASS (254/254)** | `_ws/_ai_provider_test.txt` |
| 传输层 | `_ws/_ai_provider_juce_check.ps1`（`/c` 只编译，含 JUCE） | **exit=0，obj 已生成** | `_ws/_ai_provider_juce_check.txt` |
| 集成层 | `_ws/_syntax_check_aiPage.py`（**借用 C:\osb 现成命令行**编译 `ErraSynthEditor.cpp`，输出到本地 scratch） | **exit=0，errorC=0，obj 已生成** | `_ws/_syntax_check_aiPage.txt` |
| **真实 socket 层** | `_ws/_ai_live_check.ps1`（真链接 juce_core + 真 wininet，打 `_ai_stub_server.py`） | **PASS (19/19)**，4.5 s | `_ws/_ai_live_check.txt` |

**L4 为什么只能在协议层证明**：撤销走的是 `ControlServer::dispatchLocal`（TCP JSON 行协议），
不是 HTTP，所以 HTTP 桩碰不到它。协议层用 `FakeEngine` 把这条链路整段模拟出来
——快照→改动→还原→**逐字段比对**，三种场景精确相等。离线测得到的到此为止；
剩下没被覆盖的只有 `dispatchLocal` 本身（**和 AI 现有工具走的是同一个入口**）和 UI 接线，
两者都要真实插件实例 ⇒ 属主控的构建/装机/验收。

真实 socket 层测什么（这是唯一能推翻前三条的一层）：
正常回复归一化 / 401 带出服务端原话 / 200 非 JSON 被识别为 JSON 错误 /
空 key 打付费地址**在开 socket 前**就被拦 / **`abort()` 真的切断正在读的请求** /
**abort 之后的下一个请求仍然正常**（停止标志不残留）/
**流式回复分 3 片到达，且第一片落在 body 还在写的时候** /
**服务器无视 `stream: true` 时整段回复仍被正确解析**。

> 流式那条断言刻意不是"分了几片"—— 把整个 body 缓冲下来再解码同样会是 3 片。
> 真正能区分"流式"和"缓冲"的是**第一片到达的时刻**，所以量的是它相对总耗时的位置。
> 桩在帧之间 sleep 350 ms，两端相距够远，不是判断题。
>
> 桩按 **HTTP/1.1 chunked** 发 SSE（不是 Content-Length）—— 带 Content-Length 的响应，
> 客户端有权等整个 body 到手再交付，WinINet 正是这么做的：那样桩就成了"最后一起到达"，
> 测试也就测不出客户端到底有没有在流式读。

> 这一层是**故意**写的：它一跑起来就抓到 `abort()` 不生效。详见上面 P0 那节。

集成层两个必须知道的细节：
1. **不写 `C:\osb` 一个字节** —— 只通过 `ninja -t commands` 读命令数据库，源指本 worktree、输出到 `_ws/_syntax_obj/`。
2. **反证过**：在 `AiPage.h` 埋 `#error` → 检查确实报 `D:\errasynth-ws\agent-preset\Source\ui\AiPage.h(3) fatal error C1189`，
   证明它读的是本 worktree 的文件，不是主 checkout 的。
3. 唯一告警 `PanelLayouts.h(1) warning C4819` 是**既有**告警（该文件本线未碰）。

### 手工跑真实桩（给主控或后续自查用）

```
# 1. 起桩（/slow 模式：头先发、body 一秒一字节）
C:\Users\weixi\.workbuddy\binaries\python\envs\default\Scripts\python.exe -u _ws/_ai_stub_server.py 8099 slow

# 2. 跑（stub 常驻时用纯编译脚本重编，不用每次启停桩）
_ws/_build_live_check.ps1      # 只编译
_ws/_ai_live_check.exe          # 只运行
```

桩的模式按路径分：`/v1/chat/completions` 正常、`/stream/...` **SSE chunked**（散文 3 帧 + 工具调用分 2 帧）、
`/slow/...` 流式慢回、`/fail/...` 401、`/notjson/...` 200 HTML。
`_cancel_probe.exe <timeout_ms> <path>` 可单独量 connect 耗时与 cancel 生效时间。

> ⚠ 本线**没有**跑 `_acceptance.py`（786/808/22-22/exit=0）—— 那要构建+装机+占用实例，
> 属主控串行职责。**合并前请主控跑**。

## 待主控裁决 / 需要主控做的事

1. **构建+装机+验收**：本线只写代码与离线验证，构建/装机/验收全局串行。
   验收建议**加一条**，因为下面第 4 条的缺陷四层离线验证全都测不到：
   **连续发两条纯文字消息**（不触发任何工具，例如"你能做什么"），确认按钮回到 SEND 且仍能发送。
2. ~~**`_ws/` 别提交**~~ → **已核销，不用主控做**：`.gitignore` 第 38 行本来就有 `_ws/`（`releases/` 在第 4 行）。
   早先这条笔记写的"没有 `_ws/` 规则"是错的。本次提交逐个点名文件，不依赖 `add -A`。
3. **`C:\osb` 当前指向主 checkout**：构建本线前必须重新 configure 到 `D:\errasynth-ws\agent-preset`，
   否则编的是 main 的源码（WS-A 的 `_configure.ps1` 已示范这个坑）。
   > 本线这轮**没有**动 `C:\osb`：另建了一次性树 `_ws/_cmake_probe` 配到本 worktree，全量编过（152 步，
   > lib 链接成功）。`C:\osb` 的状况没变，第 3 条仍然成立。
4. **装机后手测撤销**（离线测不到的部分）：让 AI 改几个参数 → 撤销条应出现并显示数量 →
   按下去参数回到原处；再发一条**纯提问**的消息 → 撤销条**不应**出现（那一轮没改东西）。
5. **装机后手测知识层**（同样是离线测不到的，`docs/AI_AGENT_KNOWLEDGE.md` §14 定的两条）：
   - 让 AI 请求一个**不存在**的文档名，确认错误信息里**列出了真实可用的名字**；
   - 设 `ERRA_SYNTH_AGENT_DIR` 指向 `Source/ai`，改一篇文档里的一个字符 → **不重编译** → 插件里看到变化。
     （这条专治"文档到底能不能改得动"的怀疑。）

## 待挂 UI 入口清单（给 WS-A 合并后补挂）

| 入口 | 现状 |
|---|---|
| AiPage → vital 第 5 tab | 等 WS-A 接缝（`header_section.cpp:163/165` + `full_interface.cpp:650`） |
| 设置页（base URL / model / key） | 已存在于自研 UI；切到 vital UI 后需重挂 |
| **P0 易用性面板**（空态引导 / 4 preset / TEST / SEND-STOP） | 已加在 `AiPage` 内，自研 UI 下立即可见；vital UI 下需随设置页一起重挂 |
| **L4 撤销条**（`undoBar_`，仅在有可撤销步时出现） | 同上 |
| **方言提示（`[anthropic]` 等）** | 已加在 `settingsSummary()`，自研 UI 下立即可见；vital UI 下需随设置页一起重挂 |

## 本线遗留 / 未决

0. ~~**`_ws/_ai_provider_test.cpp` 仍在 gitignored 目录**（本线唯一的 provider 回归网，
   worktree 重建即丢失）~~ → ✅ **2026-10-07 已搬进 `tools/ai_provider_test.{cpp,ps1}`**
   （受跟踪）。两个必须点：① `repoAgentDir()` 靠 `__FILE__` 上溯两级，`tools/` 与 `_ws/`
   同深度所以**算术没动**（以后挪更深一层会静默失手）；② `.ps1` 编译前先断言
   `Source/ai/prompts/system.md` 存在，把原来的**静默降级**（跳过全部出货文档断言、
   照样印 PASS）变成 `ABORT`。挂了手动 target `ErraSynthAgentTests`，不进 `ALL`。
   详见 `docs/AI_AGENT_KNOWLEDGE.md` §13 P2 与 `docs/AGENT_PITFALLS.md` §8。
0b. **`sync-workspaces.sh prereqs` 只补 `wasmtime.lib`**，没补
   `third_party/vst2sdk/pluginterfaces/`（有意 gitignore，VST2 SDK 不可再分发）
   ⇒ 新 ws 线编不出 VST 目标。改脚本属冻结范围，**须 main 侧落地**。
1. **L3 还剩"改动汇总"**：AI 通过 `set`/`set_many` 改了十几个参数，界面旋钮会动，
   但没有"本轮改了这 5 个"的汇总。撤消条已经知道改了几个（`undoCounts`），
   这一步基本是把它显示出来，成本很低。
2. **L4 的"暂存对比"没做**：本轮只做了撤销（学博拍板的是 A2+B2，问的都是撤销的粒度与结构）。
   暂存 = "AI 提议、用户接受后才落地"，机制上就是同一套快照 + 一个待应用状态，
   排在交付物②之后更自然。
3. **L2 对话不落盘**：`convo_` 是内存 `std::array<Json,128>`（只保最近 `kKeepMessages` 条），
   关窗口即失，用户调半小时的音色重开全丢。key 明文存 `%APPDATA%/ErraSynth/settings.json`。
4. **撤销栈是会话内的**：不落盘，重开插件即清空。符合"撤销我刚才那一下"的心智，但如果
   用户想跨会话回退到一个更早的状态，那是另一件事（预设/历史，属 L5）。
5. **知识层：`load_skill` 的端到端往返没测**（本轮唯一没做的一条，记在方案 §13 P1 尾巴）。
   现在验到的是"工具声明正确、本地执行正确、表真的到了编译单元"，
   **没验的是"模型请求一篇文档 → 那篇文档回到对话里"**。需要桩里加一条脚本化 tool_call 响应，
   属 P2 开头第一件。
6. **知识层：`load_skill` 不进撤销栈这条没有回归**（方案 §14 的"L4 接线"行）。
   机制上必然成立（它走的是 `executeTool` 里 `Json req;` **之前**的分支，根本不碰 `dispatchLocal`），
   但"必然成立"和"测过"是两件事 —— 值得一条断言把它钉住。
7. **知识层：漂移检测还没做**（方案 §6，属 P2）：删掉/改名一个引擎参数后，引用它的文档应被标出来。
   现在只有 `--params` 这一半（正文里的名字必须存在于参数表）；
   另一半是**反向**的：参数表变了，哪些文档的 `scope` 跟着失效。校验器已经留了 `scope` 字段，没接。
8. 见面时的完整度：① 约 95%（含 P0+L3+L4）→ ②③④ 仍 0%，⑤ 仅 10%（工具循环已通，缺渲染闭环）。
   **另有 agent 知识层（L0/L1）代码完成**，但它不改变"见面完整度"——见面的那台机器装的是旧二进制，
   文档编在里面这件事**只有装过才成立**。

## 连接选择器：4 个等分按钮 → 1 个下拉（2026-10-02 本轮，提交 `70b27ad`）

学博原话：「这个是不是太不通用了，而且这么多 tab，我之前弄的 deepseek 的咋没了，再出一个方案」。
**三个抱怨同一个根因**，都在 `Source/ai/AiProviderProtocol.h:745` `connectionPresets()` 与
`Source/ui/AiPage.h` 的 `PresetRow`：

| 抱怨 | 根因 |
|---|---|
| 不通用 | `connectionPresets()` 是**写死的常量数组**，就 4 条；加厂商 = 改 C++ 重编重装 |
| 这么多 tab | `PresetRow::resized()` 把按钮**等分整行**（`each = (w-(n-1)*4)/n`），源码注释自己写着"固定宽度要么溢出窄窗口、要么留空" ⇒ **每加一个预设，四个一起变窄** |
| deepseek 没了 | **它从来没进过那个列表**。代码里只有为它写的兼容注释（`AiPage.h:1449` `"content": null` 归一化、`AiPage.h:2242` tool_calls 边界裁剪会让 DeepSeek 整条拒绝），说明确实调通过 —— 靠的是「选 openai + 手填 `api.deepseek.com`」 |

**关键事实（方案的立足点）**：`dialectForUrl()`（`AiProviderProtocol.h:70`）**按地址自动判方言** ——
含 `anthropic`/`claude` → Anthropic；含 `googleapis`/`gemini` → Gemini；**其余一律 `OpenAiCompat`**。
DeepSeek 走的就是最后一条 ⇒ **加它一行协议代码都不用写**，缺的只是一个"位置"。
预设本来也只是"填地址的快捷方式"（原注释：*"A named address the user can click instead of typing one"*），
却被做成了 4 个独占按钮。

### 改了什么（3 文件，+491/−56）

| 文件 | 改动 |
|---|---|
| `Source/ai/AiProviderProtocol.h` | ① `connectionPresets()` 加 **deepseek** 一条（4→5，纯数据）；② 新增纯函数 **`connectionLabelForUrl()`**（从地址推短名，供 SAVE 用；含 scheme/path/`www.`/`api.`/userinfo 剥除，**literal IP 与 localhost 保留端口**）；③ 订正过期注释（原文"Two of these are paid services"其实早就该是三条）；④ first-run 提示 "Pick a button above" → "Pick a connection above" |
| `Source/ui/UiSettings.h` | 新增 `struct AiConnection{label,baseUrl,model}` + `aiConnections()/addAiConnection()/removeAiConnection()`，落盘 `settings.json` 的 `aiConnections` 数组；地址相同 = **替换**（一个地址就是一个连接）；**不存 key**（这是 profile 目录里的明文 JSON，连接是"地点"不是"凭据"） |
| `Source/ui/AiPage.h` | `PresetRow` 重写：4 个等分 `TextButton` → **固定宽 `ComboBox`** + `DialectBadge` + `SAVE` + `TEST`；新增 `ConnectionBox`（ComboBox 子类，右键上报）；条目 = **内置 5 条 + 用户自存 N 条**；右键点列表 → 遗忘已存连接；AiPage 侧新增 `refreshConnections()` / `saveCurrentConnection()` |

**四个细节值得记**：
1. **"custom" 是列表第 1 项**，且在地址不匹配任何条目时被选中 —— 手打的地址读作它自己，
   而不是"上次选的那个"。
2. **徽章补的是折叠态的缺口**：折叠时 `settingsSummary()` 早就打 `[anthropic]` 这类方言标记
   （见「已裁决」表），但**展开时 summary 是隐藏的** —— 而展开正是用户在改地址的时候。
   徽章在这里，两者不重复。
3. **右边那句 note 改成跟随选择**（原来是选的瞬间才写一次，启动时是空的，
   一整条空档看着像布局坏了）。副作用正好是对的：**改地址会清掉上一次的 TEST 结论**
   —— 那个结论本来就是关于旧地址的。
4. **SAVE 不弹输入框**：名字从地址主机名推出来（`api.deepseek.com` → `deepseek.com`），
   因为地址是用户唯一必然已经打过的东西；再要一个名字来描述同一件事，就是把存档做成表单。

### 验证（四层，全部实测）

| # | 验证 | 结果 |
|---|---|---|
| 1 | 离线协议测试 `_ws/_ai_provider_test.ps1` | **377/377 PASS**（原 340，本次 +37）。新增：5 条预设做**集合**断言（id 唯一、地址唯一）、`connectionLabelForUrl` 的 11 个 case、`keyIsRequiredFor("https://api.deepseek.com")` |
| 2 | 单 TU 语法检查 `_ws/_syntax_check_aiPage.py` | `compile exit=0 errorC=0 object=True` |
| 3 | **本线自建构建树冷启动**（`D:/osb-ws_agent-preset`，此前**不存在**） | 三目标 `ErraSynth_Standalone` / `_VST3` / `_VST` **全部 exit=0、error C 0**；`moduleinfo.json` **1414 B**（正常）；三产物新特征计数**完全一致**（`custom - type an address below` / `deepseek-chat` / `right-click the list to forget it` 各 1） |
| 4 | 装机 + 抓图 | `sync-build.sh` 全目标 `OK` + `all destinations match`（备份 `D:/errasynth-archive/installed-backups/20261002-133833`）；**三张 PrintWindow 抓图**：`_ws/_ai_shot_local.png`（local + openai-compatible）、`_ai_shot_deepseek.png`（**deepseek + "DeepSeek - OpenAI-compatible…"**）、`_ai_shot_saved.png`（**`openrouter.ai  (saved)`** + "saved on this machine - right-click…"） |

**抓图用的是自建树的 Standalone**（`PROBE_EXE=…`），不是 `C:/osb` 的产物 —— 见得是本次改动。

### 本轮新发现（要给 main 侧）

**★ `third_party/vst2sdk/pluginterfaces/` 是第二个"gitignore 的构建前置件"，而
`sync-workspaces.sh prereqs` 只补 `wasmtime.lib`。**

- 现象：本线冷构建 `-Target ErraSynth_VST` 直接失败
  `juce_audio_plugin_client_VST2.cpp(98): fatal error C1083: pluginterfaces/vst2.x/aeffect.h`
- 根因：`third_party/vst2sdk/.gitignore` **有意**挡掉 `pluginterfaces/`
  （注释写明：VST2 SDK 头不得再分发，ErraSynth 是 GPLv3，发布它等于再分发 VST2 SDK；
  只有编译出来的 `ErraSynth.dll` 可以发布）。所以它**永远不会进 git**。
- ⇒ 一条**从没编过 VST2 的 ws 线**，`prereqs` 之后仍编不出 VST 目标 ⇒ 装不出完整包，
  而 `sync-build.sh` 会因缺 `VST/ErraSynth.dll` 直接报 `missing build artefact`。
- 本地规避（不改任何被跟踪文件）：从 main 的 worktree `cp -r` 过来（5 文件 97 KB）。
- **建议给 `prereqs` 加第二项**（与 wasmtime.lib 同样对待：缺则从 main 拷，只在本地，不进 git）。

**★ 本次的测试断言写在 gitignored 的 `_ws/_ai_provider_test.cpp` 里**，因此**不进这个提交**。
上一轮已把文档校验器从 `_ws/` 搬到 `tools/verify_agent_docs.py`，本文件却一直留在 `_ws/`
（1500 行、377 条断言、纯离线、不需要构建树）。**它是本线唯一覆盖 provider 决策的回归网**，
worktree 一旦重建就没了。搬不搬由学博定（见文末选项）。

### 一处需要报备的操作

抓 `_ai_shot_saved.png` 要一个"settings.json 里有自存连接"的状态。做法是
**备份 → 种入 → 抓图 → 逐字节还原**：

```
备份：%APPDATA%/ErraSynth/settings.json → _ws/_settings_backup.json（md5 e7d9c3c96b99a01f675830e4c84848f2）
种入：_ws/_settings_probe_saved.json（两条自存连接，key 留空）
还原：md5 与备份前**完全相同** ✔
```

Seeding 的 `aiConnections` 是 `openrouter.ai/api/v1` 与 `127.0.0.1:11434`，**没有复制学博的 key**。

## AI 页去掉 dock；AI 成为第一个页签（2026-10-02 本轮）

学博的观察：AI 页底部那三块（ENVELOPES / LFOs / RANDOMS）在这一页没用，**钢琴留下**，
并且 **AI 要做第一个 tab**。

### 依据（为什么这判断是对的，不是口味）

- dock 在这个编辑器里的**唯一职责是"被拖的来源"** —— 曲线或芯片拖到参数格子上
  （`ModSourceDock` 里 `blocks_` + `chips_`，后者就是 `MAC 1…VEL` 那排）。
  AI 页**一个可落点的参数格子都没有**，所以那个手势在 AI 页无处落地。
- dock 的代价是 **256px = 整窗 36.5%**（`kDockHeight` 常数推导，非目测），
  而 AI 页的可用高度本来就是全部页面里最紧的（按 `AiPage::resized()` 逐行减，
  对话记录只剩 ~160px，比 dock 还矮）。
- 钢琴留下是因为性质不同：**键盘是"输入"，dock 是"乐器"**。去 AI 页就是为了听它做了什么。

### 落地（2 文件 +71/−14）

| 位置 | 改动 |
|---|---|
| `ErraSynthEditor.h` | 基类加 `private juce::ChangeListener`；声明 `changeListenerCallback` / `dockAppliesToCurrentPage` |
| `ErraSynthEditor.cpp` | 构造里 `tabs_.getTabbedButtonBar().addChangeListener(this)`（**在 buildPages 之前**，这样 `ERRA_SYNTH_TAB` 选的页也算数）；析构 remove；`resized()` 只在需要时 `removeFromBottom(kDockHeight)` + `setVisible`；`buildPages()` 把 AI 段**移到最前** |

**为什么用 ChangeListener**：`tabs_` 是裸 `juce::TabbedComponent` 而非子类，
没有 `currentTabChanged` 可 override；但它的 `TabbedButtonBar` 继承 `ChangeBroadcaster`
（JUCE `juce_TabbedButtonBar.h:162`），于是变更广播就是现成钩子。
`sendChangeMessage` 是**异步**的，所以构造期不会在成员就绪前回调。

**为什么移动代码而不是 `addTab(..., insertIndex=0)`**：本文件约定
**函数内的书写顺序 = 屏幕上的页签顺序**；用魔数索引会把顺序藏起来，下一个改页签的人会踩。
AI 段**不 claim 任何参数**（`claimed` 集合与它无关），所以移动零语义风险。
AI 页**不在任何 sync 循环里**（`aiPage_` 只被创建，不 push 进 `pages_`/`modulePages_`… ），也无关。

**为何"在最前"还顺带变成默认落点**：`TabbedComponent` 默认选 index 0 ⇒ 打开就是 AI。
这正是"第一个 tab"的自然结果，不是额外加的行为。**若想开在 OSC，一行即可（未做，等学博定）。**
AI 页是**有条件**的（无 control server 就没有它）——排在最前反而干净：没有它时第一个就是 OSC，
不会留一个空位。

### 验证

| # | 判据 | 结果 |
|---|---|---|
| 1 | `_ws/_syntax_check_aiPage.py`（借 `C:/osb` 的 ninja 命令行编 `ErraSynthEditor.cpp`） | `exit=0 errorC=0 object=True` ✔ |
| 2 | `D:/osb-ws_agent-preset` 增量构建三目标 | `sa=0 vst3=0 vst=0`，三日志 `errorC=0 LNK=0` ✔ |
| 3 | AI 页抓图（默认落点） | AI 页签在最左且选中；**三块曲线全无**；钢琴在；对话区 ~160 → **~440px** ✔ |
| 4 | OSC 页抓图（对照） | dock 完整（含 `MAC 1…VEL` 芯片行），键盘在 ⇒ **其它页零影响** ✔ |
| 5 | `sync-build.sh` 装机 | 5 项 `OK` + `all destinations match`；备份 `20261002-135959` ✔ |

### 未做 / 留给下轮
- **没做折叠**。学博要的是"AI 页不需要"，做成"AI 页不出现、其它页原样"就够了；
  折叠（可展开的把手）是更大的改动，且会引入"可见但我不需要"的中间态。
- 音频生成那行（`openspeech.bytedance.com` + `seed-audio-1.0`）**按学博指示先不动**。

## 方言徽章改为"只在例外时出现"（2026-10-02 本轮）

### 起因（学博看图后提问）
`openai-compatible` 徽章和它右边的说明文字在说同一件事：徽章是
`dialectName(dialectForUrl(url))`，note 是 preset 手写的
`DeepSeek - OpenAI-compatible, so it needs no separate protocol`。同一行里同一信息
出现两次，其中一次还是常量。

### 依据（为什么这是判断不是口味）
- `openai-compatible` 是 5 个内置 preset 里 3 个的取值、全部自存连接的取值、
  也是 `dialectForUrl` 的兜底 —— 占绝大多数的恒定值不承载信息，却常驻 128px。
- 反过来 `anthropic` / `gemini` 是真差异（auth 头、tool schema、`max_tokens` 必填，
  `AiProviderProtocol.h:140-152` 列了 4 条），而它们的 preset note
  （"Anthropic's Claude models" / "Google's Gemini models"）**完全没提方言** ——
  徽章恰好在这两处补位。
- 结论：例外显示，常态隐藏；隐藏时宽度归说明文字。

### 落地（1 文件，3 处）
| 位置 | 改动 |
|---|---|
| `PresetRow` 构造 | `badge_.setVisible (false)` —— 判定之前不显示 |
| `setCurrentUrl()` | 判一次 `dialectForUrl`，`setVisible (d != OpenAiCompat)`，末尾 `resized()`（`setVisible` 自己不动布局） |
| `resized()` | 徽章可见时才 `removeFromLeft(128)` + 间隔 6，否则这 134px 直接归 note |

### 验证（四层，全部实测）
| 层 | 手段 | 结果 |
|---|---|---|
| 1 | `_ws/_syntax_check_tu.py Source/ControlServer_Read.cpp Source/ControlServer_Write.cpp Source/ui/ErraSynthEditor.cpp` | `3/3 OK`（`exit=0 errorC=0 object=True`） |
| 2 | `D:/osb-ws_agent-preset` 增量构建 | 17 步 `exit=0`，三目标全链接（`ErraSynth_All`） |
| 3 | 抓图 `_ws/_probe_badge.py`，**两条独立路线**：种文件（`_c_deepseek/_c_gemini/_c_anthropic.png`）与 `hook:` 环境变量（`_h_deepseek/_h_gemini.png`），对比图 `_c_final.png` | deepseek：**徽章消失**，note 左移 134px；gemini / anthropic：徽章出现 ✔ 两路线结论一致 |
| 4 | `_ws/_ai_provider_test.exe` | `377/377 PASS`（协议层未被触碰） |

### ⚠ 本轮踩到的四个坑（都写进下面的坑表）
1. **单 TU 检查找错了 TU**：`_syntax_check_aiPage.py` 编的是 `ErraSynthEditor.cpp`，
   而它**不包含 `AiPage.h`**（头链止于 `SubTabs.h`）⇒ 改 `AiPage.h` 后它是**假通过**。
   真包含 `AiPage.h` 的是 `ControlServer_*.cpp`（各自为 `withDurationClause` 的措辞而 include）。
   已写 `_ws/_syntax_check_tu.py`，接受 TU 列表。
2. **bash 传正斜杠路径 ⇒ "source argument not found"**：ninja 借用行里是反斜杠，脚本必须先 `normpath`。
3. **`Popen` 放在 `try` 之外 ⇒ 种入的 settings 不会被还原**（EXE 路径写错时暴露）。
   "只在顺利时才跑的还原不是还原"，已把 launch 移进 `try`，`proc` 先置 None。
   本次所幸种子值与学博真实配置逐字节相同，md5 仍 `054bae9b…`，无损失（已双次核对）。
   **更好的结论**：这条路线本身就该少走 —— 脚本新增 `hook:<url>` 模式走
   `ERRA_SYNTH_AI_ENDPOINT`（`AiPage.h:746`），**只改显示、不碰磁盘**，本次最终证据即用钩子抓的
   （`settings untouched  md5 054bae9b…` 恒定）。文件路线留给钩子表达不了的状态。
4. **抓图解释器必须带 PIL**：`binaries/python/versions/3.13.12` 没有 PIL，
   用 `envs/default/Scripts/python.exe`（PIL 12.3.0 / 3.13.14）。

### 未做 / 待裁决
- **摘要行的 `[dialect]` 标记未动**：那是上一轮的裁决项。但展开态徽章现在只在例外时
  出现，折叠态摘要反倒总带 `[openai-compatible]` —— 两处语义不再一致。
  是否同样改成"只在例外时标"，等学博定。→ **已定：删**（见下节）。

## 删掉方言标识；音效行有自己的下拉；SAVE 一次写两个列表（2026-10-02 本轮）

### 起因（学博看 gemini 那张图）
选中 gemini 时同一件事被说了三遍：下拉写 `gemini`、徽章写 `gemini`、note 写
`Google's Gemini models`。学博的判断是那个"标识"不要了，**别的下拉也一并不要**。
同一条消息里还有新要求：音效生成模型也要能自己填、也能接本地，下拉两项（本地 + 一个可填的）就够；
并且聊天行那个 SAVE 也要能保存音效的。

### 三处改动

| # | 改什么 | 位置 |
|---|---|---|
| 1 | 删 `DialectBadge`（类 + `badge_` 成员 + 构造里的可见性 + `setCurrentUrl` 的判定与 resized 调用 + `resized` 的分支），128px 全部还给 note | `AiPage.h` |
| 2 | `settingsSummary()` 去掉 `[dialect]` | `AiPage.h` |
| 3 | 音效行加 `genBox_`（custom / local / 已存项）+ `saveCurrentConnection()` 双存 + 右键遗忘 | `AiPage.h`、`UiSettings.h` |

### 依据：为什么这三件事是同一个判断
- 徽章印的是 `dialectName()`，而下拉里已经是同一个名字、note 里是第三遍。
  **一个取值占绝大多数的东西占了变数的位置，它就是噪声**：`openai-compatible` 是五个内置里
  三个的取值、所有自存项的取值、以及一切未识别地址的兜底。
- 随之失去的那个显示位（手打含 `claude` 的地址被读成 Anthropic，note 却仍说它 OpenAI 兼容）
  **已明确接受**，是学博看图后拍的，不是漏掉。
- 音效行与聊天行**同构**：地址是"地方"，地方应当被选而不是被重打。两行都走
  `ConnectionBox` 形式、同为 196px 固定宽、左边缘对齐。
- 音效的 `local` 填 `http://127.0.0.1:8080`，与聊天行 local 项**同一个地址**（`connectionPresets`）：
  一台机器一套约定。地址不对就改输入框，它就在右边。key 不动（本机服务不认证谁）。

### 音效连接的存储：为什么两个列表，而不是一条记录
`UiSettings` 新增 `genConnections`（结构复用 `AiConnection`），与 `aiConnections` **并列**，
而不是合并成一条"配置档"。理由：聊天模型与音效模型常常是两台机器上的两个服务
（云端聊天 + 本地音效，或反过来），一条记录会让"选一个聊天项"顺带把音效也换掉——
这种问题只在声音出来不对的时候才被发现。
一个 SAVE 按钮同时写两个列表：**一起配置，分开选择**。本机地址不存（它就是 `local`，
存了会让同一台机器以两个名字出现两次）。

### 一处刻意的取舍
音效行**没有 TEST 按钮**。聊天行的 TEST 是"带 token 上限的一次极小请求"；测音效模型意味着
真的让它生成一段音频，代价不是一个量级。学博 2026-10-02 确认不加。

### 验证（四层，全部实测）
1. 单 TU 编译 `ControlServer_Read.cpp` / `ControlServer_Write.cpp` / `ErraSynthEditor.cpp` → `3/3 OK`；
2. `D:/osb-ws_agent-preset` 增量构建 → **0 warning / 0 error**，三目标全链接，exit=0；
3. 抓图三态（**全部走环境钩子，`settings untouched`，md5 始终 `ce31df1e…`**）：
   `_u1_gemini.png`（聊天行无徽章，note 左移 134px）／`_u2_local.png`（音效下拉 = `local`，
   端点被填成 `http://127.0.0.1:8080`）／`_u3_custom.png`（音效下拉 = custom，ByteDance 地址）；
   对比图 `_ws/_u_compare2.png`；
4. `_ws/_ai_provider_test.exe` → `377/377 PASS`。

### ⚠ 本轮踩到的坑（已写进 skill）
`juce::TextEditor::setText` 的第二个参数是 **`bool`**，不是 `NotificationType`。
传 `juce::sendNotificationSync`（枚举值 3）会被截断成 `true` 并报 **C4305**——行为对、警告在。
写 `true`。（`dontSendNotification` = 0 恰好转成 `false` 不报，所以只有非 0 枚举会暴露这条。）

## 折叠条：残留的下拉、叠字、以及"重启后收不起来"（2026-10-02 本轮）

学博看图：`▸` 收起后**该收的没收**——`gemini` 下拉、SAVE/TEST、音效行的 `custom` 下拉都还在
原位，而且 note 与折叠条摘要**叠印在同一行**（`Google's Gemini models` 压在
`audio: https://openspeech.bytedance.com` 上）。磁盘上 `aiSettingsOpen=false`，
所以那张图就是"上次收起 → 重启"的样子。

### 三个根因（都是真缺陷，不是口味）

1. **`applySettingsFold()` 的隐藏列表只写了输入框**（`endpointEditor_` … `genSecondsLabel_`），
   漏掉同一块的 `presets_`（`box_` + `note_` + `save_` + `test_`）与本轮新加的 `genBox_`。
   收起的只是"几个文本框"，下拉/按钮/note 全部留在展开时的 bounds 上 ⇒ 叠字与残留。
   `genBox_` 是本轮加音效下拉时**新引入**的漏项，`presets_` 则一直是漏的。
2. **折叠状态在构造函数里应用得太早**。原调用点在构造中段，而 `addAndMakeVisible` 的定义是
   `addChildComponent + setVisible (true)` —— 它把刚设好的隐藏**逐个推翻**：`presets_`、
   三个输入框、`genBox_`、`genSeconds_/_Label` 全在调用点之后。所以"上次退出时是折叠"的页面
   启动后**恒为展开**。
3. 顺带：`if (!open) hint_.setVisible(false)` 写在 `refreshHint()` **之前**，而
   `ConnectionHint::set()` 内部就是 `setVisible (h.shown)` ⇒ 隐藏当场被撤销。学博的 endpoint
   不空、hint 本就不显示，这个洞没被看见。

### 修法（`Source/ui/AiPage.h`，1 文件）

| 位置 | 改动 |
|---|---|
| `applySettingsFold()` | 隐藏列表补 `&presets_`、`&genBox_` —— 这一块的整件都在里面了 |
| `applySettingsFold()` | 改到 `refreshSummary()/refreshHint()` **之后**才 `hint_.setVisible(false)`，注释写明原因 |
| 构造函数 | 删掉中段那次 `applySettingsFold`，移到**末尾**（最后一个 `addAndMakeVisible` 之后、`startTimerHz(15)` 之前），注释写明 `addAndMakeVisible` 会覆盖可见性 |

### 验证（四层，全部实测）

| 层 | 手段 | 结果 |
|---|---|---|
| 1 | `_ws/_syntax_check_tu.py`（三个真包含 `AiPage.h` 的 TU） | `3/3 OK` |
| 2 | `D:/osb-ws_agent-preset` 增量构建 | **0 warning / 0 error**，三目标全链接，`exit=0` |
| 3 | 抓图 `_ws/_f_folded.png`（`fold:0`）/ `_ws/_f_open.png`（`fold:1`），对比图 `_ws/_f_compare.png` | 折叠：只剩 `▸ chat: … audio: …` 一行，**下拉/note/SAVE/TEST 全无、无叠字**，log 收回高度；展开：三行完整 ✔ |
| 4 | `_ws/_ai_provider_test.exe` | `377/377 PASS` |

抓图走 file 路线——**折叠状态没有环境钩子**（`aiSettingsOpen` 只在 settings.json 里），
所以给 `_ws/_probe_badge.py` 加了 `fold:0|1` 参数，它**强制走 file 路线**，依然
备份 → 种入 → 还原，两次 `settings restored md5 MATCH`（学博当前配置 `874782f5…`）。

### 通用教训（给 main 侧与后续）
**"折叠一块 UI"要按块隐藏，不能按控件类型列举**：任何后来加进这块的控件都会默默漏掉，
而症状（残留 + 叠字）离原因很远。判据是"这块由谁组成"，不是"哪些是输入框"。
另外**页面级的 `applySettingsFold` 只能在构造末尾调一次**（见根因 2）。

## 工具调用卡（A 方案）：一行灰字变成一张回执（2026-10-02 本轮）

学博看 AI 页觉得"太朴素、不够科技感"，问开源 agent 有哪些可借鉴的 GUI/UX 模式。
结论先说：**科技感在这个语境里 = 过程可见**（事件流 → 控件），不是装饰。AG-UI 协议的事件
分类法（`RUN_STARTED` / `STEP_STARTED|FINISHED` / `TOOL_CALL_START|ARGS|RESULT|END` /
`TEXT_MESSAGE_*` / `STATE_DELTA` / `INTERRUPT`）是词汇表；而本线**已有的 INTERRUPT（同意条）
与 STATE 撤销（undo 快照）恰好是开源项目里最难做对的两块**。缺的只是中间一层：
`TOOL_CALL` 的呈现。所以这一轮不是"上一套新东西"，是把已有语义从一行灰字里放出来。

### 改了什么（`Source/ui/AiPage.h` 为主，1 文件 +228/−61）

| 位置 | 改动 |
|---|---|
| `AiLog::Row` | 新增 `toolName/Args/Brief/Result`、`millis`、`running/failed/expanded/hover` 与两个明细 `TextLayout`；`heightFor` 改由行自报（`headH/argsH/resultH`） |
| `AiLog::beginTool/finishTool` | 一次工具调用 = **两条队列线、一行卡片**：第二条改第一条建的那一行，不是再加一行（否则"模型请求了"说两遍，中间夹个箭头） |
| 绘制 | 左侧 30px 装三个记号：状态色 caret（`▸/▾`，画的不打字，同 `FoldCaret`）、三态点（running 实心 accent / done 空心灰 / failed 空心红）、展开时 `args`/`result` 两块明细 + 一条左竖线 |
| 展开规则 | running 一律展开；结束时 `failed \|\| millis >= 400ms`（`kStayOpenMs`）才留开；`beginTool` 把上一张收起 ⇒ **最多一张开着**（面板只有 ~440px） |
| `describeResult` | 加 `values` 分支（多值读取原来只会说 "ok"）、`preset` 空名说 "none loaded" |
| 卡片文案 | 空 brief 时**不画悬空箭头**（"→" 后面什么都没有比不说更糟） |
| `UiSettings::aiShowProcess_` | 默认 `false → true`（理由：step 现在是一张带回执的卡，不再是灰色噪声） |

### 为什么是两条队列线
`executeTool` 走 `ControlServer::dispatchLocal`，而它是在**worker 线程**上调的（见
`takeSnapshot`）⇒ 工具运行期间消息线程照常 15Hz 排空队列，running 态是真的看得见的。
绝大多数工具 <1ms，两条线在同一次排空里落地、只以"已完成"被画出来——**running 态零成本**；
真正为它存在的是秒级的那些（生成、扫描）。

### 验证（五层，实测）
1. 单 TU `_syntax_check_tu.py`（`ControlServer_Read/Write.cpp`、`ErraSynthEditor.cpp`）3/3 OK；
2. `D:/osb-ws_agent-preset` 增量构建 **0 warning / 0 error**，三目标链接；
3. 抓图 5 张（`_t_card/_t_cardopen/_t_cardfail/_t_slow_run/_t_slow_done.png`，放大拼接 `_t_cards.png`、`_t_slow.png`）：
   折叠态 `▸ ○ get  0 ms →  osc_1_level=0.707, osc_2_level=0.707`；点击后展开（args + result + 竖线）；
   失败卡红色 + 自动展开；**494ms 自动留开、246ms 自动收起**（阈值规则两侧都验到）；
4. `_ai_provider_test.exe` 377/377 PASS；
5. 装机 5/5 OK。

### 没拍到的：running 态
工具集里没有比"窗口出现所需的 2–3 秒"更慢的工具（vital 库扫描 30ms，serum2 首扫 494ms），
所以截图上永远只看到完成态。**这是抓图手段的限制，不是功能缺失**——duration 那个数字本身
只能来自 begin/finish 两条线。真要看 running，得用秒级的 `generate`。

### 抓图基建（都在 gitignored 的 `_ws/`）
- `_probe_badge.py` 新增 4 个参数：`send:<文本>`（走 `ERRA_SYNTH_AI_SEND`）、`wait:<秒>`、
  `steps:0|1`（`aiShowProcess`，强制 file 路线）、`click:x,y`（**PostMessage**，不抢焦点；
  客户端区与截图同为 1593×1093，截图量到的坐标可直接用）。
- `_ai_stub_server.py` 新增 `card` / `cardfail` / `cardslow` 三种模式（两轮对话：先流式说一句，
  再发一个真工具调用；第二轮靠对话里有没有 `role:"tool"` 判断）+ `STUB_LIBRARY`。
- ⚠ **`send:` 参数必须加引号**：`send:look at the level` 不加引号会被 shell 拆成
  `send:look` `at` `the` `level`，后面两个落进 `[model] [gen]` 位置参数——我因此两次把
  `at` / `the` 种进了 settings（file 路线，已逐字节还原，md5 `6f7d6b14…` MATCH，无损失）。
- 桩脚本原来会把 `Authorization` **原样打进日志**（含学博真 key 前缀）。已改成只打印
  `yes(51 chars)` / `no`：一个被抓图用到"输出重定向到日志文件"的工具，不该是树下最该保密的地方。

## 已裁决（学博拍板，别回退）

| 决策 | 结论 | 理由 |
|---|---|---|
| `settingsSummary()` 的 `[dialect]` 方言标记 | **删**（2026-10-02 学博改主意，原先记的是"留"） | 徽章删了之后再留着同一个标识，只是换了个地方重复；下拉里已经写着选中的名字。失去的是"手改地址被判成哪个方言"的唯一显示位，已明确接受 |
| AI 页展开态的方言徽章 | **删**（2026-10-02） | 与下拉名、note 三重复，占 128px |
| 音效行的测试按钮 | **不加** | 聊天行的 TEST 是一次极小请求；测音效模型要真的生成一段音频，代价不是一个量级 |
| 聊天连接与音效连接 | **两个独立列表，一个 SAVE 写两个** | 常常是两台机器上的两个服务，合成一条记录会让选聊天时顺带换掉音效 |
| AI 页的 dock | **整块不显示，键盘留** | dock 的唯一职责是"被拖的来源"（`blocks_` + `chips_`），AI 页没有可落点的参数格子；256px 给对话记录（~160 → ~440px）。键盘是输入不是乐器，去 AI 页就是为了听 |
| 页签顺序 | **AI 在最前**（也即默认落点） | 学博 2026-10-02 指定。函数内书写顺序 = 屏幕顺序，不用 insertIndex 魔数 |
| 工具调用怎么显示 | **一张卡**（caret + 三态点 + name + 耗时 + 结果），默认折叠，**最多自动开一张** | 一次工具调用是日志里唯一有"开始/结束/时长/自己的内容"的事件；面板只有 ~440px，多张同开会把最新的那张顶下去 |
| 卡片在跑的时候 | **一律展开并显示 args** | 秒级工具（生成、扫描）期间页面不该只是安静 |
| 卡片跑完 | `failed \|\| >= 400ms` 才留开 | 2ms 的钳位卡闪开又合是"没有信息的动"；失败是唯一不需要请求就该给看的 |
| `aiShowProcess` 默认值 | `false → true`（本轮）。**注意学博自己那份 `settings.json` 里存着 `false`**，所以他那台机器上要手动勾一次右下角的 `process` 才能看到卡 | 学博本轮明确要"默认可见"；但已存的值优先于默认值——不替他改配置文件 |

> 一度考虑过删掉它（理由：P0 加了 4 个一键填充后用户已知自己选了什么，
> 且与"信息最小化"偏好可能冲突）。**已否决**：一键填充覆盖不到手改地址的场景。

## 2026-10-02 17:2x：卡片开合成抽屉 + 明细上毛玻璃面板（提交 `a23fba7`）

学博要的是 **AB 都做**（A = 卡片展开/收起加缓动 + 运行态呼吸；B = 明细块上毛玻璃）。

### 动效：`juce_animation`，但**只链主目标**
- `CMakeLists.txt` 两处：`JUCE_MODULE_DIRS` 列表加 `juce_animation`；`target_link_libraries(ErraSynth ...)` 加 `juce::juce_animation`。
- ⚠ **绝不要**往 `erra_add_engine_library()` 的 `JUCE_MODULE_AVAILABLE_*` 里加它——那会改掉引擎的模块配置，
  逼 7 个 vital archive 全量重编，为的只是一个 UI 动画。实测本线构建从 79 个目标降到 17 个。
- 结构：`VBlankAnimatorUpdater updater_ { this };`（**声明在 `rows_` 之前**，行析构时要从它注销）+
  `std::optional<juce::Animator> expand_`。`AnimatorUpdater::update()` 在 `Status::finished` 时调
  `onComplete`，所以 `addAnimator(anim, cb)` 的 cb 就是摘除钩子；cb 按值捕获 animator（强引用）是**故意**的
  （updater 只持 Weak），`~Row` 再 `removeAnimator` 断环。
- **一个数 `expandT` 驱动全部**：行高、caret 转角（`rotation(expandT * halfPi)`）、面板显隐。
  好处：从半途反向是自然的"从当前位置回去"，而不是"跳到终点再回来"。
- `revealed()` = `lround(detailFull() * expandT)`，**行高、裁剪、面板三者共用这一个整数**。

### 两个 bug（都是上一轮 `6ca5ea3` 的代码，靠抓图抓出来的）
1. `build()` 只在 `expanded` 时量明细 ⇒ 收起的**第一帧**就把 args/result 抽走，抽屉往空气里收。
   改成 `expanded || revealed() > 0`。
2. ⚠ **`paintDetail` 用 `expandT > 0.0f` 判定，而行高用 `lround(...)`** ⇒ 缓动曲线在 float 里
   落到 1.0 附近会留一个 ~1e-7 的残值：行高进位是 0（看起来完全收起），但 `paintDetail` 照画，
   于是整个明细块被画出来、再被行边界裁掉，**在看着已收起的卡片下方露出 args/result 的字头**。
   而且**不收敛**——转完 4 秒后那 3px 带还在（`y=403..405`）。统一成 `revealed() > 0` 即消失。
   教训：**浮点状态 + 整数进位 = 必须让"有没有位置"和"该不该画"问同一个数**。

### 毛玻璃：自己写 box blur，**不用 `melatonin_blur`**
- 否决理由（两条都硬）：① 它是 JUCE module ⇒ 同样要 `JUCE_MODULE_AVAILABLE_*` ⇒ 全量重编引擎；
  ② 它的 `CachedBlur` 是 **1:1** 尺寸（缓存整窗），为了读 350×100 的面板付整窗的钱，trade 不对。③ 许可证另说。
- 自实现：`frosted::blur()` 四趟**行和 box blur**（O(pixels) 而非 O(pixels×radius)），
  面板这个尺寸约 3ms。面板 = 越过边界 `kGlassBleed=4` 读一圈底图 + `kGlassBlur=2` 模糊，
  **按最终尺寸建一次、由行边界裁剪**，动画期间永不重建。

### ⚠ 关键物理：细网格**无法**被模糊"看见"
- 底纹是 1px 线 / 13px 间距 / 5% 白 ⇒ 对比度 ~11 级。用同一个 box blur 模拟四趟：
  **半径 1 只留 18%，半径 ≥2 全归零**。所以面板实测纹理 1.0 vs 日志 11.3——模糊是对的，
  但"玻璃后面什么都没有可糊的"，读起来就是一个平的内嵌矩形。
- 对照候选后选定**加一条粗网格**（`kMajor = kPitch*4 = 52`，宽 3px，alpha 0.060）：
  半径 2 时粗线留 ~4 级。实测（`_g_glass_split.py`，按轴向分解）：
  **日志列均值跨度 24.0 → 面板 5.1**，同 52px 间距 ⇒ "外面清晰、里面糊了"才成立。
- 排错用的判据：**按轴向分解**能区分"模糊后的网格"（对比度进 row/col 均值）与"模糊后的颗粒"
  （各向同性斑块，在均值里抵消）。一度以为看到的斑块是颗粒，分解后确认是网格。

### 抓图基建（都在 gitignored 的 `_ws/`）
- `_probe_badge.py` 新增通用 **`env:NAME=value`** 参数，把仅改显示的钩子传给被测进程。
  （名字取通用式，下一个钩子不用再改脚本。）
- 两个新钩子（**只改显示、不写盘**，与 `ERRA_SYNTH_TAB` 同契约）：
  - `ERRA_SYNTH_AI_KEEPOPEN=1` → 跑完的卡一律留开；
  - `ERRA_SYNTH_AI_EXPAND_MS=<ms>` → 拉长开合时长，好让连拍抓到中途帧。
- 新脚本：`_g_crop.py`（裁剪+整数倍放大）、`_g_bands.py`（列文字带）、`_g_motion.py`（连拍轨迹）、
  `_g_glass.py` / `_g_glass_split.py`（面板内外纹理对比）、`_g_dot.py`（状态点亮度/颜色）、
  `_g_blur_sim.py` / `_g_blur_sim2.py`（模糊保留度模拟）。

### ⚠⚠ 这个窗口在本机**不吃任何鼠标输入**（已做对照，别再重复试）
- **PostMessage 的 `WM_LBUTTONDOWN`/`WM_MOUSEMOVE` 无效**（hover 只造成 2 个像素差，本应差 38 级）；
  **真实光标点击也无效**（`SetCursorPos` + `mouse_event`）；用 `AttachThreadInput` 把窗口**提为前台后仍然无效**。
- **对照组**：同一套点击打在上一版装机 exe（`D:/errasynth-archive/installed-backups/20261002-162752/`）
  上表现**完全一致** ⇒ 是环境，不是某次改动的回归。
- 编排结论：**要抓住一个鼠标到不了的状态，就加"仅改显示"的钩子**，别跟输入注入缠。
- 坐标换算：`GetWindowRect`=1593×1093 @ (483,217)，`GetClientRect`=1593×1093，`ClientToScreen` 原点同
  ⇒ **截图坐标 = 客户端坐标，标题栏 0px**（截图上那条"标题栏"是 JUCE 自绘的）。

### 其它踩到的坑
- ⚠ **PIL 只在隔离 venv 里**：`C:/Users/weixi/.workbuddy/binaries/python/envs/default/Scripts/python.exe`（PIL 12.3.0）。
  managed 的 `versions/3.13.12/python.exe` **没有 PIL**，用它跑抓图脚本会 `ModuleNotFoundError`。
- ⚠ **看图的 Read 工具会把 1593×1093 缩到 ~1083 宽**（×0.68）⇒ **图上量到的 y 不是真实像素 y**，
  要 ×1.47 才是。我因此白裁了一次。量真实像素一律用 `_g_bands.py`，不要目测。
- ⚠ `_g_bands.py` 取"最后一条带"会命中 **1~2px 的边框线**（面板描边、viewport 边），
  它们**不随抽屉动** ⇒ 曾让一个正常工作的动画看起来完全静止。**只取高度 ≥8 的文字带**。
- 连拍的 `clickdelay:` **默认 0.8s**，是"点完之后再等这么久才拍"⇒ 想抓动作必须显式给 `clickdelay:0` 或小值。
- `_ai_stub_server.py` 的触发键是 **`"card" in path`**（内部再分 `cardslow` / `cardfail`），
  所以端点不带 `card` 时**不会有工具调用**（走成普通散文回复）。库名可选 `serum` / `serum2` / `vital` / `errasynth`：
  实测 `serum2` 扫 300 项 378ms（最慢）、`vital` 21 项 24ms、`serum` 几乎立刻。

### 未能拍到的一处（诚实记录）
- **运行态呼吸点的"呼吸"没单独拍到**。运行/完成两态**拍到了**（运行 = 紫 `rgb(137,112,202)` luma 150.3；
  完成 = 灰 `rgb(103,107,109)` luma 106.3），但唯一够慢的工具只跑 378ms，
  而它的**起始时刻抖动比窗口本身还宽** ⇒ 一次连拍最多命中 1 帧运行态。呼吸是时钟函数（1100ms 周期、24Hz），
  不是 animator，本轮以"机制 + 两态颜色证据"交付，**没有假装拍到脉冲**。

## 构建基建对齐：`sync-build.sh` 装机归属检查（2026-10-02 本轮，提交 `0d177cf`）

**背景是事故不是假设**：装机点 `D:/errasynth/` + AppData 的 `ErraSynth.vst3` bundle 是五条
worktree **共享**的，而旧脚本末尾的 md5 **只校验它自己刚写过的目标** ⇒ 覆盖了谁都会打印
`all destinations match`，**覆盖 100% 静默**。2026-10-02 **22:05 main 的一次 sync 把本线
17:22 装好的构建盖掉了**，本线的 AI 抽屉 UI 在宿主里消失。（本线是 22:2x 自查发现的：
装机点 exe md5 从 `34a07c56` 变成 `b876cce4` = 主线构建产物。）源码没丢，22:13 已还原装机产物。

**做了什么**：`git checkout main -- sync-build.sh` 取 main `1c6e5ee` 那一份，**逐字节相同**
（md5 `838311d0`，363 行）。**没改内容**（真源冻结在 main），**没 `git merge main`**。

**新脚本的四条行为**：

| 行为 | 说明 |
|---|---|
| 写 `INSTALLED.json` | `line`/`branch`/`head`/`dirty`/`slot`/`source_tree`/`build_tree`/`vst3_md5`/`took_over_from`/`installed_at`；**写在拷贝之后** ⇒ 失败的安装不会声称占住槽 |
| 拒绝异线覆盖 | 槽被**别的线**占着 ⇒ `exit 3` + **零写入**，并打印两条出路 |
| 老槽按内容认人 | 没 manifest 就拿已装的 VST3 二进制 md5 比对每个已知构建树的产物（**只靠 md5，不看 mtime** —— `cp` 不带 `-p`，备份文件的 mtime 是备份时刻） |
| 新用法 | `--who` 只报告；`ERRA_OVERWRITE_FOREIGN=1` 明知故犯接管；`ERRA_INSTALL_SLOT=<名>` 分槽共存 |

**本线实测（两条路都实跑，不是只读代码）**：

- `bash sync-build.sh --who` → `occupant: ws/agent-preset (fingerprinted, no INSTALLED.json)`
  + `build tree D:/osb-ws_agent-preset`；逐线保护状态里本线 = **yes**。
  顺带证明**指纹路线对"构建树名 ≠ worktree 目录名"的本线有效**——`build_tree_for()` 由分支推导
  （`main` → `C:/osb`，其余 → `D:/osb-<分支名 `/`→`_`>`），`ws/agent-preset` → `D:/osb-ws_agent-preset`，
  本线命名正好符合。**这条命名因此从"习惯"变成"依赖"，不能改。**
- **拒绝路径实跑**（伪装调用者即可安全触发 —— 门闸比的是 `LINE_NAME` vs 占用者，
  且它在**任何写入之前**退出）：`ERRA_LINE=probe-foreign bash sync-build.sh` → `exit=3`，
  且槽内三个 md5、备份目录计数（33）、`INSTALLED.json` 的有无、有没有多建槽 —— **全部没变**。
- **还原完整性**：槽内 `ErraSynth.vst3` `f7cd625b` / `.dll` `e6d22a13` / `.exe` `34a07c56` /
  AppData bundle vst3 `f7cd625b`，四项与本线构建树逐字节一致（main 是 `4731c7c8` / `d707289a` /
  `b876cce4`）⇒ 还原的是**三个文件**，不是只还原了 exe。

### ⚠ 给 main 侧的一条：门闸比的是**线名**，装的是 `ERRA_BUILD_TREE` 的内容，两者可以不一致

`LINE_NAME` 取自脚本所在 worktree 的分支；**被装的内容**取自 `${ERRA_BUILD_TREE:-C:/osb}`。
所以在 `ws/*` 线上**漏传 `ERRA_BUILD_TREE` 跑裸 `bash sync-build.sh`** 会这样：

1. 占用者按指纹认出是本线 ⇒ `FOREIGN=false` ⇒ **门闸放行**；
2. 但 `SRC` 落到 `C:/osb` ⇒ **装进去的是 main 的产物**（而且可能是陈的）；
3. `INSTALLED.json` 写 `line: ws/agent-preset` 却 `build_tree: C:/osb` ⇒ **manifest 说谎**，
   之后 `--who` 先读 manifest，会回答"是本线"。**这恰好就是这道检查要防的那类错误，换了个入口。**

**建议**（本线不自行改，脚本冻结在 main）：门闸再加一条 ——
`${ERRA_BUILD_TREE:-C:/osb}` ≠ `build_tree_for "$LINE_BRANCH"` 时拒绝或至少告警；
或让 `--who` 在 manifest 的 `build_tree` 与其 `line` 推导出的树名不一致时显式点出来。

### 以后本线装机（三步）

1. **先判归属**：`bash sync-build.sh --who`；
2. 是自己的槽 → `ERRA_BUILD_TREE="D:/osb-ws_agent-preset" bash sync-build.sh`
   —— **`ERRA_BUILD_TREE` 每次都显式带**，理由见上；
3. 被拒（异线占用）就看输出：要共存用 `ERRA_INSTALL_SLOT=muse`；
   真要接管才 `ERRA_OVERWRITE_FOREIGN=1`（会先备份），**并在汇报里说明盖了谁**。

回滚素材在 `D:/errasynth-archive/installed-backups/<时间戳>/`，按文件名对应回拷，
`moduleinfo.json` 的目标在 `ErraSynth.vst3/Contents/Resources/`（**不在** `x86_64-win/`）。**那个目录别删。**

## 本线必守约束

- **绝不碰 `D:/vital`**（全局串行资源，只有 WS-A 碰）。
- **绝不碰 `Source/Fxp*` `Serum2*` `Import*`**（WS-C 独占）⇒ 交付物③的波表管线走独立模块。
- 改 `AiPage.h` 会重编整个引擎（坑 10，`CMakeLists.txt` 只显式列 4 个 .cpp）——新代码尽量落在
  `Source/ai/` 独立头文件，`AiPage.h` 只加薄接线。
- 既有 AI 工具的行为不改；本线只**新增**工具（本轮 2 个：`read_note` / `write_note`）。

---

## 2026-10-04 · 内置 agent 的"笔记"层（第一版）

**起因**：agent 的知识全部编译进 exe（persona + skills），用户改不了，也没法沉淀
"这个人说 bass 指的是 sub bass" 这类偏好。市面的做法（Claude Code 的 auto memory、`AGENTS.md`）
是**让 agent 自己维护一份 markdown**，本线按同一形态做第一版。

### 先做的同步：`--ff-only`，不是 `git merge main`

本线 HEAD `21ca484`（10-02）落后 main **19 个提交**；本线**独有提交 = 0**。
于是 `git merge --ff-only main` → 纯快进到 `de299bc`，**零冲突、不产生 merge commit**。
这符合 main 侧"别 merge main（会把 main 的 UI 改动带进你的线）"的约束 ——
这里不是把 main 合进本线，是**把本线的指针前移**，本线独有 = 0 所以"带上 main 的改动"
这件事在 ff 下是空操作。**快进前先验 `git rev-list --count main..HEAD` 必须为 0**，
否则改走别的路（真 merge）要先问 main 侧。

带进来的 5 个新源文件（`WavetableEditorOverlay.cpp` / `WavetableFaultTrap.cpp` / 两个头）与
`CMakeLists.txt +27` 会触发 **reconfigure**，所以本轮构建不是常态的"17 个目标"。

### 结构：三层，按**来源**切（不按深度、不按时间）

| 层 | 谁写 | 位置 | 常驻？ |
|---|---|---|---|
| persona + skills | 官方 | 编译进 exe | persona 常驻 / skills 只进索引 |
| **notes（本轮新增）** | agent 写、用户可改 | `Documents/ErraSynth/agent-notes/mine.md` | **常驻**（前 200 行 / 25 KB） |

**为什么 notes 必须常驻**：`load_skill` 是"模型知道自己要问，才去拿"；笔记是"模型在决定任何事
之前就得知道"。按需加载等于 —— 那条纠正在会话被裁剪的那一刻就没了。

### 改动面（5 个文件；AI 底座两个与 main 零冲突）

- `Source/ai/AgentKnowledge.h`（无 JUCE）：`NoteLimits` / `Notes` / `clipNotes` / `loadNotes` /
  `formatNotes` / `appendNote`；顺带把 `fromOverlay` 里的读文件抽成 `detail::readWholeFile` 复用。
  **路径以 `std::string` 传入**，不在这一层算 —— Documents 在哪是 JUCE 问题；参数化才让截断规则
  可以在离线测试里断言。
- `Source/ai/AiProviderProtocol.h`：`readNoteTool` / `writeNoteTool` / `noteReadReply` /
  `noteWrittenReply` / `noteErrorReply` / `describeNoteResult`。
- `Source/ui/AiPage.h`：工具表注册两个 + `executeTool` 分支（与 `load_skill` 并列，**不走 ControlServer**）
  + `systemPrompt()` 注入（**persona 之后、skills 索引之前** —— 个人偏好要压过通用知识）
  + 设置区第三行（`OPEN` / `CLEAR`）+ `ERRA_SYNTH_AI_NOTES` 环境钩子。
- `Source/ai/prompts/system.md`：persona 补一段"什么时候该写下来"。
- `_ws/_ai_provider_test.cpp`：断言 **377 → 424**。

### 刻意的取舍

- **`write_note` 只追加，不覆盖**。文件是用户和 agent 共用的；能整篇重写的工具，离删掉用户手写
  的内容只差一次糟糕的回合。
- **`write_note` 不进 `toolMutates()`**。它改的是磁盘不是引擎；undo 快照是控制表 + 调制矩阵，
  restore 拿不回一条被删的笔记，**也不该假装能**。测试里为此单列断言并写明理由。
- **两份预算**：常驻注入 200 行 / 25 KB；`read_note` 用 `wholeNotes()`（100 万行 / 64 KB）。
  截断**永远落在行边界**，且**首行超预算时仍保留**（否则用户粘贴一整段 → "有笔记但注入为空"）。
- **`CLEAR` 两次点击**（第一次变 `SURE?`，3 秒后由已有 15 Hz timer 撤销）。项目里没有任何模态确认框
  先例，不为此引入 `AlertWindow`。
- **`OPEN` 用 `revealToUser()` 而不启动编辑器**：关联程序是用户的决定，且 reveal 在没有关联时仍有效。

### 验证链（全部实跑）

| 步骤 | 结果 |
|---|---|
| 单 TU 语法检查 | **3/3 OK**（`ControlServer_Read/Write/Generate.cpp`）|
| 离线断言 | **424/424 PASS**（原 377，本轮 +47）|
| 增量构建 | exit 0，**0 error**。首轮 1 个 `warning C4267` 来自 `D:\vital\...\modulation_manager.cpp`（**不是本线代码**），因快进带入新 vital patch 而重编；**第二次构建 0 warning**（`ninja: no work to do`）|
| 抓图 | 设置区第三行 `notes: empty - the agent writes here when it learns something about you` + `OPEN` / `CLEAR`，与上面两行左对齐 |
| 注入端到端 | 本地探针桩截获请求体：**22 个工具**（含 `read_note`/`write_note`），system prompt 顺序 `persona(0) < notes(3147) < index(3776) < live(4128)`，笔记原文完整出现 |
| 写入端到端 | 桩返回一次 `write_note` 调用 → 文件被创建（内容 `\nZZWROTE the user calls it a wobble bass\n`），UI 同步变成 `notes: 2 lines` |
| 装机 | `ERRA_INSTALL_SLOT=muse` → **5/5 OK**，槽 `muse` = `ws/agent-preset @ 0fe1c11` |

提交 **`0fe1c11`**（5 files, +614 −29）。

### 装机：本轮首次走 muse 槽

装机点当时被 **main 占着**（`INSTALLED.json` 记 `installed_at 2026-10-04T19:00:56`），按新约**分槽共存**：

```
ERRA_INSTALL_SLOT=muse ERRA_BUILD_TREE="D:/osb-ws_agent-preset" bash sync-build.sh
```

落到：

- flat dir：**`D:/errasynth-muse/`** —— main 的 `D:/errasynth` 未被触碰
- bundle：**`.../VST3/ErraSynth-muse.vst3/`** —— main 的 `ErraSynth.vst3` 未被触碰
- `backup -> (nothing installed yet, skipped)`：muse 槽是新建的，没有旧物可备份

**宿主里从此有两个插件**：`ErraSynth`（main）和 `ErraSynth-muse`（本线）。
要接管共享槽才用 `ERRA_OVERWRITE_FOREIGN=1`（会先备份，汇报里要说明盖了谁）。

### 本轮新增的 `_ws` 工具

- `_ws/_notes_probe.py`：一次性 OpenAI 兼容桩，**把请求体写到文件** —— 现成的 `_ai_stub_server.py`
  只记 method / auth / model / tools，看不到 body，而"笔记有没有进 system message"正是一个
  关于 body 的问题。`PROBE_WRITE=1` 时第一轮返回一次 `write_note` 调用，用来验写入闭环。
- `_ws/_notes_fixture.md`：注入验证用的两行假笔记。

### 踩到的坑

- `_ws/_ai_provider_test.ps1` **不能通过 PowerShell 工具直接 `&` 运行**（执行策略拒绝；且工具不回显
  stdout，表现是"exit 1 + 毫无输出 + exe 根本没生成 + 日志还是旧的"）。改用
  `powershell.exe -NoProfile -ExecutionPolicy Bypass -File <脚本> -Log <文件>` 子进程调用。
- 断言 `appendNote` 后的行数写错一次：条目之间会插一个空行，所以两条内容 = **3 行**，不是 2。
  连带把设置区的行数改成走同一个 `agent::loadNotes().lines`，让屏幕上的数字和用户打开文件看到的
  行数一致。

---

## 2026-10-05 流式出字被截断（"切界面才出全"）

### 症状
AI 答案在屏幕上停在半路，切页 / 动窗口之后才补全。

### 根因（实证，非推断）
`AiLog::layout()` 里 `Row::setBounds` 是刷新行的**唯一**触发器，而
`Component::setBounds` 在 x/y/w/h 全不变时**直接 return**
（`juce_Component.cpp:1105`，`if (wasMoved || wasResized)`）。
`extendLast()` 把流式片段追加到**已经在屏幕上的那一行**，行高通常不变
（20 个词的折行和 21 个词一样高）⇒ 不要求重绘 ⇒ 落在当前末行、且在该行建立之后
追加的内容**全部不可见**。
`finishTool` 里有一句显式 `card->repaint();  // same bounds, different text`，
`extendLast` 漏了 —— 同一类 bug，两个调用点只修了一个。

### 修法
`AiLog::layout()` 中 `build()` 之后加 `row->repaint()`（"重新量过 = 文本变了"）。
放**唯一的咽喉点**而非调用点，将来任何就地改行的工具都不会再漏。开销有界：
抽屉动画帧不重建（宽度未变），所以不额外重绘。

### 实证方法（本轮的关键）
**不能用 `PrintWindow`** —— 它要求窗口自我渲染，而被测的正是"窗口会不会自我渲染"。
改用 `_win_capture.grab_screen_rect()`（屏幕 DC 的 BitBlt，人眼看到的就是它）拍 A，
再 `RedrawWindow(hwnd, RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW)` 拍 B。
- 修前：A 停在 `tok063`，其后 6 个片段 + 整个 60 字尾词全丢，**10170 px 不同**
- 修后：**76 px**，且全在 SEND 按钮边框上（修前的实验里它同样存在、被大差异框盖住 ⇒ 与本改动无关）

### 自己给自己挖的三个坑
1. 桩在标记词后多发了一个 `\n`：那会**新增一行**、行高变化、触发重绘，bug 把自己藏起来（A == B 假阴性）。
2. 标记词只发**一片**：若它整片落在未满的行内就正好是 bug 条件，但跨行就会触发重绘。
   改成切 12 片、每片 3 字，保证尾部必有内容落在"未满的一行"上。
3. 抓图前必须等 `client_size > 100` 再解析窗口：standalone 的顶层窗口**先创建后定尺寸**，
   而 `window()` 按面积取最大 —— 全是 0 面积时取到的是枚举顺序第一个。

### 同类的第二例（未处理，报给 main）
第一次实验落错页（当时显示 OSC 而非 AI），顺手拍到 **OSC 页的 `MAC 1` 宏标签
只在强制重绘后出现**（8420 px）。同一类"文本变了没让人重绘"。不在本线修 ——
那段在 `ErraSynthEditor.cpp`，是 main 正在高频改的文件。

### 同步状态：阻塞
本线独有 3 提交（`0fe1c11` / `9a5d2bc` / `5357714`）、main 领先 19 ⇒
**`--ff-only` 用不了**（那是"独有 = 0"时的办法）。
且 main 已自己做了**另一版 L2**（`01f6b6a`：用户在 `Documents/ErraSynth/Agent/skills`
写文档、按 id 合并覆盖内置集、按需 `load_skill` 取），与本线的笔记层
（agent 写、常驻注入、`read_note`/`write_note`）在 `AgentKnowledge.h` **必冲突**：
两边都新增了 `readWholeFile`、都改了 `docs()` 与文件尾部。两者其实互补
（用户自己的资料 vs agent 记的用户偏好），但需要裁决谁留 / 怎么并。

### 本轮新增的 `_ws` 工具
- `_ws/_stream_stale.py`：SSE 桩 + **屏幕 BitBlt 的 A/B 对比**（见上）。
  `PROBE_TAB` 指定落页（默认 AI —— 不加时默认落点不是 AI 页，见下）；
  `PROBE_TOKENS` / `PROBE_PIECES` / `PROBE_MARKER` 控制流量。

### 顺带发现
`ERRA_SYNTH_TAB` 不设时**默认落点不是 AI 页**（`tabs_.addTab("AI", ...)` 确实是第 0 个，
但实测显示 OSC）。抓 AI 页的图要显式 `ERRA_SYNTH_TAB=AI`。

---

## 2026-10-16：页签顺序改由 `buildPages()` 末尾一处写出（取代上文 :641 的机制）

上文「**函数内的书写顺序 = 屏幕上的页签顺序**，用魔数索引会把顺序藏起来」这条**机制**
已被 erra 2026-10-16 的指示替换：九个页签的顺序现在写在
`ErraSynthEditor.cpp::buildPages()` **末尾的 `place (...)` 列表**里，构造位置与屏幕位置分开。

新写法与旧约定**不冲突**：旧约定怕的是用 `insertIndex` 魔数把顺序藏起来，而新写法是
**把顺序明写成一个列表**——仍然看得见，只是不再由代码块的行序来承担。旧的
"moving one would move every tab after it" 那条约束也随之消失：改顺序 = 改列表里一行的位置。

**「AI 在最前」这条裁决不变**（erra 2026-10-02 指定，也仍是默认落点）。
新顺序：**AI · OSC · SAMPLE · FX · MODULES · MATRIX · ROLL · REC · PRESETS**。
改动明细与逐条验过的不变量见 `docs/UI_GAP_BACKLOG.md` 2026-10-16 那节。
