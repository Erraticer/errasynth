# AI 层交接

**给接手的人（或下一个 agent 会话）看。** 这一份只讲三件事：这块东西在哪、怎么验、现在剩什么活。
设计理由、写作规范、代码坑**不在这里重复**，第 1 节有导航。

> 写于 2026-10-25。当时 `main = 143dad7`，本线 `ws/agent-preset` 停在 `117974f`（落后 292 笔）。
> 数字会变，判断方法不变。

---

## 1. 先看哪份文档（别从头读，按需查）

| 文件 | 回答什么 | 什么时候读 |
|---|---|---|
| **本文件** | 我在哪、怎么跑、怎么验、还剩什么 | 接手第一天 |
| `docs/AI_GUIDANCE_DESIGN.md` | 设计取舍 + **§15 待办清单**（A/B/C/D 四栏） | 决定下一步做什么 |
| `docs/AGENT_DOC_AUTHORING.md` | 怎么给模型加/改一篇知识文档（操作） | 写 `Source/ai/skills/**` 之前 |
| `docs/AGENT_PITFALLS.md` | 改这块代码踩过的坑（每条带复现） | 改 C++ 之前扫一遍 |
| `docs/AI_AGENT_KNOWLEDGE.md` | 为什么编进 exe、为什么不用向量 RAG | 想推翻现有设计时 |

还有一份技能库：`~/.workbuddy/skills/errasynth-ui-capture/SKILL.md`（4000+ 行），
按**编号** grep（`6.161`、`6.188`…），别按行号。ErraSynth 的实测数字/坐标/端口都在里面。

---

## 2. 环境（先对齐，否则一切结论作废）

| 东西 | 路径 |
|---|---|
| AI 线 worktree | `D:/errasynth-ws/agent-preset`（分支 `ws/agent-preset`，**muse 标签**） |
| 它的构建树 | `D:/osb-ws_agent-preset` |
| 它的装机槽 | `D:/errasynth-muse` |
| main 工作树 | `C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth` |
| main 构建树 | `C:/osb` |
| 共享槽（主槽） | `D:/errasynth` + `%LOCALAPPDATA%/Programs/Common/VST3/ErraSynth.vst3/...` |

⚠️ **构建树不可混用**：`D:/osb-ws_agent-preset` 编的是本线，`C:/osb` 编的是 main。
跑错树会得出互相矛盾的结论，而且不会有任何报错。

⚠️ `D:/vital` 是**全 worktree 共享**的引擎源码。改它要 `touch` 强推重编，
否则 `C:/osb` 的增量构建根本不会重编（斜杠不一致导致依赖失效，产物只有构建戳变了）。

### 摸清现状的三条命令

```bash
cd D:/errasynth-ws/agent-preset
git rev-list --count HEAD..main          # 落后多少
git rev-list --count main..HEAD          # 独有多少
git cherry -v main HEAD                  # 哪些还没进 main
```

**独有 = 0 ⇒ `git merge --ff-only main`；独有 > 0 ⇒ `git rebase main`。永不 `git merge main`。**

---

## 3. 代码地图（AI 层只有这些）

| 文件 | 管什么 |
|---|---|
| `Source/ui/AiPage.h` | **全部 39 个工具的定义与分发**（`tool(...)` + `executeTool`）；AI 页 UI；`run()` 的 worker 线程；**transcript 由会话重放出来**（`restoreTranscript`） |
| `Source/ai/AiSession.h` | **会话与撤销栈的归属**：由 processor 持有（不是页面），会话落盘到 `%APPDATA%/ErraSynth/ai/sessions/<id>.json`，工程状态里只存 40 字节 id。设计理由见 `AI_GUIDANCE_DESIGN.md` §17 |
| `Source/ai/prompts/system.md` | persona（七节 RP，"顶尖声音设计师"）。**常驻 system，body 上限 6000** |
| `Source/ai/skills/**/*.md` | 13 篇知识文档。**只进索引，正文靠 `load_skill` 拉**，body 上限 4000 |
| `Source/ai/agent_manifest.json` | 单一真源：发哪些文档、每篇`scope`（参数前缀） |
| `Source/ai/AgentKnowledge.h` | 读 manifest 的索引（自动生成，别手改） |
| `tools/validate_agent_docs.py` | 构建前校验文档（`--params` 查反引号里的参数名是否真实存在） |
| `tools/ai_provider_test.cpp` + `.ps1` | **离线断言**（独立 TU，只 include `ai/*.h`） |
| `tools/ai_measure_probe.py` | 真机·命令级：`analyze` 的 12 个字段与可重复性 |
| `tools/ai_tool_probe.py` + `ai_measure_stub.py` | 真机·工具级：测→改→测闭环；stub 兼校验 tools schema |
| `tools/ai_session_probe.py` | 真机·会话级：跑一轮 → 杀掉进程 → 冷启动，读第二次请求的 `messages` 判断会话是否真的回来了（会话目录走 `ERRA_AI_SESSION_DIR`，不碰真实数据） |
| `tools/scan_ai_async_captures.py` | 静态·`callAsync` 捕获检查：`this` 必须走 `SafePointer`、不许引用捕获。`--self-test` 自测 8 例 |
| `Source/ControlServer*.cpp` | 控制端命令。`ControlServer_Analyze.cpp` = `analyze`/`render` |
| `Source/ai/AiProviderProtocol.h` | 各家 provider 的协议差异（OpenAI 兼容 / Anthropic / Gemini） |

### 一轮对话怎么走

```
用户输入
 └─ AiPage::send() → run() 在 worker 线程
     ├─ system = persona → notes → 文档索引 → liveState → 语言行（钉最后）
     ├─ POST 到 provider（带 tools 数组）
     ├─ 返回 tool_calls → executeTool() → 转成控制端命令 JSON
     │    └─ ControlServer::dispatchLocal()  ← 在**调用方线程**直接 dispatch
     ├─ 结果回填成 tool 消息，再 POST
     └─ kMaxRounds = 20，收尾轮不带 tools
```

★ `dispatchLocal()` **不起线程**，就在调用方线程跑。外部客户端 ⇒ socket 线程；
AI 页 ⇒ `run()` 的 worker。两个都不是消息线程 —— 这是 `analyze` 能安全同步渲染的原因。

---

## 4. 验证阶梯（★ 最重要的一节）

四关，**每一关都有盲区**，盲区是踩出来的：

| 关卡 | 命令 | 判据 | **它盲在哪** |
|---|---|---|---|
| 1. 文档校验 | 构建时自动跑 | `19 documents + persona`，0 FATAL 0 WARN | 只查文档，不查代码 |
| 2. 构建 | `scripts/build-line.ps1 -BuildTree <树>` | 日志末行 `exit=0`，0 个 `error C` | 编过 ≠ 行为对 |
| 3. 离线断言 | `tools/ai_provider_test.ps1` | **读 `checks=N pass=N fail=0`**，不是 `RESULT: PASS` | ⚠️ 独立 TU，**碰不到 `AiPage.h`** ⇒ 工具定义/分发全在盲区 |
| 4. 真机 | 见下 | 脚本的 `checks=` 行 | 只在 stub 严格的范围内有效 |

### 真机三个脚本（都在 `tools/`，跟着仓库走）

```bash
# 命令级：analyze 的 12 个字段、可重复性、path 被拒
python tools/ai_measure_probe.py

# 工具层：测 → 改 → 再测，闭环（自带 stub provider，会校验 schema）
python tools/ai_tool_probe.py

# 会话层：跑一轮 → 杀进程 → 冷启动，第二次请求里得有第一次的 messages
python tools/ai_session_probe.py
```

`LIVE_EXE=<路径>` 指哪个 exe 就测哪个，**装完必须重跑**（逻辑改动 `grep` 认不出）。

`tools/ai_measure_stub.py` 是那个 stand-in model，由 probe 自己拉起，不用手动跑。
它**按 provider 的规则校验 tools 数组** —— 这是唯一能离线抓到 schema 非法的关卡。

### ★ 三个"全绿但用户炸了"的教训

这三件事发生时，四关**全是绿的**：

1. **`tool()` 第 4 参数 `required` 必须是数组。** 传 `Json::object()` ⇒ schema 里
   `"required": {}` ⇒ provider 400 `is not of type "array"`。而 **tools 随每次请求发**，
   所以不是"调那个工具才错"，是**每句话全拒**（连"你好"都不行）。
   盲区来源：断言 TU 碰不到 `AiPage.h`；stub 不校验 schema。
   ⇒ 现在 `tool()` 会 `jassertfalse` + 强制纠正；stub 已按 provider 规则校验并写
   `__schema_problem__` 标记，脚本见到就 FAIL。

2. **`kMaxBufferSize` 是 128**（`D:/vital/src/synthesis/framework/common.h`）。
   传 256 给它不报错，但读数**完全一致且全是直流**（`crest` = 1.0、`centroid` = 4.7 Hz）。
   数字"齐得可疑"比"乱"更危险。

3. **`VoiceHandler::allSoundsOff()` 只 kill 未在 release 的声部**，
   已进尾音的还在响（C2 会漏进 C4 的测量：重心 69 Hz vs 264）。
   必须先 `allSoundsOff()`，再按 128 块**排空到 -80 dBFS**（上限 3 s）。
   顺带：`SoundEngine` **没有重写 `hardReset()`**，基类空实现，调它等于没调。

### 判断"装的是什么"只能靠字节搜字符串

```bash
python -c "b=open(r'D:/errasynth/ErraSynth.exe','rb').read(); print(b.count(b'0.05 to 30'))"
```

`mtime` 会骗人：**两个 exe 时间都新，一个有一个没有**。
先拿一个必然存在的旧串（`sound_off`）做对照，否则分不清"文本不在"和"我搜错了"。
★ `obj`/`lib` 已有新串但 `exe` 没有 = **构建仍在链接**（198 MB 的 lib 不可能 4 秒链完）。

---

## 5. 硬规矩（违反过，都出过事）

1. **提交信息英文，零 CJK**（`LC_ALL=C grep -nP '[^\x00-\x7F]'`）。文档本身可以中文。
2. **`git rebase main`，永不 `git merge main`**。本线独有 0 时用 `--ff-only`。
3. **★ 交付末步必须并进 main** —— 只留在线分支上等于没交付（用户 2026-10-18 原话：
   "不然丢提交了全是问题"）。顺序：`rebase main` → main 工作树 `merge --ff-only` →
   构建 `C:\osb` → 装共享槽 → 对已装件跑真机。
4. **装机显式带 `ERRA_BUILD_TREE`**，漏传会静默装 main 产物。
   本线 → `ERRA_INSTALL_SLOT=muse`；main → 共享槽（不带 `ERRA_INSTALL_SLOT`）。
5. **装共享槽若被 `REFUSING TO OVERWRITE` 拦**（槽登记了别的线）：
   `ERRA_LINE=main ERRA_OVERWRITE_FOREIGN=1 bash sync-build.sh`。
   `sync-build.sh:59` 是 `LINE_NAME="${ERRA_LINE:-$LINE_BRANCH}"` —— 不必去 main 工作树跑。
6. **persona body ≤ 6000，非 persona ≤ 4000**。超了构建 FATAL。
   persona 已到 **5755**，只剩 245 ⇒ 加东西必须"换"不是"塞"。
7. **persona 里参数名不许单独进反引号**（`--params` 会 WARN）；参数写完整真名。
8. **main 工作树 dirty 时别替用户构建/装机**；dirty 只在 `site/` 可安全 ff，碰到 `Source/` 就先让用户提交。
9. **临时文件写 `_ws/`（gitignored）**；要留存的测试放 `tools/`。
10. **别在 main 工作树 checkout/rebase/build**。

---

## 6. 工具清单（34 个，`grep -c 'tool ("' Source/ui/AiPage.h` 是唯一出处）

| 组 | 工具 |
|---|---|
| 读 | `list` `get` `readout` |
| 写 | `set` `set_many` `reset` |
| 调制 | `mod_list` `mod_connect` `mod_disconnect` `mod_set` `mod_curve` `mod_sources` `mod_destinations` |
| 发声 | `note_on` `note_off` `note_chord` `sound_off` **`measure`** |
| 钢琴卷 | `pattern_get` `pattern_set` `pattern_clear` `pattern_load` `pattern_export` |
| 预设 | `preset` `preset_list` `preset_load` `import_preset` `save` |
| 设置/库 | `settings` `library_list` `library_wavetables` `library_wavetable_load` `library_preset_read` |
| 生成 | `generate_sample` |

★ **`measure` 是这套东西的分水岭**：它让模型能"改完对账"，而不是写完靠想象。
但它是**测量，不是听觉** —— 回答"变了多少、往哪变"，不回答"好不好听"（后者在用户耳朵里）。
噪声底（2 s 窗口，实测）：电平 ≈2 dB、`crest` ≈0.9、重心 <1%；`attackMs` 最多差 25 ms
（**不可精确引用**）；频段 0/1 值太低散布 20+ dB（**不可用**）；
`fingerprint` 是**位相等哈希，不是稳定性检验**（同调用两次也不同）。

---

## 7. 当前状态（2026-10-26）

- **13 篇文档 + persona**；**39** 个工具（多了 5 个 `skin_*`）；断言实测 **518/518**
  （2026-10-26 改动前后都是这个数，一个都没丢）。
- persona body **5999/6000**，只剩 1 个字符 —— A2/A3 想加东西必须先减。
- **会话不再随手关窗就丢**（2026-10-26）：`convo_` 与撤销栈搬进 `osai::AiSession`
  （processor 持有），会话落盘、撤销栈只在内存；AI 页加 `NEW` 按钮。详见 `AI_GUIDANCE_DESIGN.md` §17。
- 主槽登记 `ws/fx-ui @ d8106bb`，muse 槽 `ws/agent-preset @ a4445c1`（rebase 前的旧 hash，
  内容同源）。**两个槽都不是最新 main** —— 接手后先对齐再判断任何现象。
- `analyze`/`render` 已开（§16），`measure` 工具 + `howto/measure.md` + `howto/refine.md` 已落地。

## 8. 还剩什么活（详见 `AI_GUIDANCE_DESIGN.md` §15）

| # | 事 | 性质 |
|---|---|---|
| **A2** | "两次没做对怎么办"（换路还是继续拧） | persona 加 ~120 字符，**但要先从别处减重** |
| **A3** | 多请求时的节奏（逐件做还是问先做哪件） | 同上，~110 字符 |
| **B3** | 三篇路文档深化（`route_borrow` 怎么挑；`route_sample` 的 prompt；`route_build` 常见音色起点） | 纯写作 |
| **B4** | `recipe/` 目录 + 第一篇（manifest 声明了 type，**目录根本没建**）；recipe 必须声明 `scope` | 纯写作 |
| **B5** | `explanation/` 再补（滤波器模型为何不同、包络如何影响感知） | 纯写作 |
| **C3** | `mod_curve` 进 undo 快照（只改曲线的一轮**不出现撤销按钮**） | 要碰 C++ |
| **C4** | 调律（tuning）无载入代码 | 要碰 C++ |

**⏸ 已搁置**（用户 2026-10-16 决定，留着记得）：**C1**（wasm 模块对 AI 可见）、
**C2**（模块文档漂移检测）、以及依赖 C1 的 **A4**。搁置不是取消，前置都还留着。

**待用户拍板**：**D1**（设计师要不要名字）、**D3**（`recipe/` 本期开不开）、
**D4**（路 3 按乐器还是按音乐风格分）。

---

## 9. 接手第一小时

```bash
cd D:/errasynth-ws/agent-preset
git rev-list --count HEAD..main && git rev-list --count main..HEAD   # ① 先看落后多少

git merge --ff-only main          # 独有=0 时
# 或 git rebase main              # 独有>0 时（提交 hash 会变，别用旧 hash 判是否已进 main）

# ② 对齐后重读要改的文件（实测：落后 50 笔那次，要改的文件全被 main 改过，行号内容都变了）

set -e
powershell -File scripts/build-line.ps1 -BuildTree D:\osb-ws_agent-preset   # ③ 构建
powershell -File tools/ai_provider_test.ps1                                # ④ 断言（读 checks=）
python tools/ai_tool_probe.py                                              # ⑤ 真机
```

**四条都过，再动第一行代码。** 任何一条不过，先修环境 —— 在坏环境上改东西，改出来的
结论不能信。

### 一件事别忘

模型是**用户自选的**（现在是 `deepseek-chat`，非推理模型跑 20 轮工具循环）。
所以这块的优化**只在非模型层做**：文档写清楚、工具给够、反馈闭环。
"换个更强的模型就好了"不是这个项目的解法 —— 用户 2026-10-17 已经定过。
