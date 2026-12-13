# AI 这块的坑

**给改代码的人看。** 给**运行时的模型**看的知识在 `Source/ai/skills/`，是另一个东西——
两边的读者不同，别混。

这份文件之所以存在：`AiPage.h` 里有一条注释写着"see the pitfalls file"，而那个文件
从来不存在。知识写在注释里然后丢掉，是这套东西最开始要解决的问题。

每条都附了症状和最小复现。没有复现的条目不要往这里加——那就是写注释然后丢掉。

---

## 1. `namespace agent` 不能套 `namespace agent`

**这是本目录最贵的一个坑。** 撞一次大概损失半天。

### 症状

```
AgentKnowledge.h(453): error C3861: "embeddedDocs": 找不到标识符
_probe.cpp(8):         error C2039: "embeddedDocs": 不是 "agent" 的成员
AgentKnowledge.h(43):  note: 参见"agent"的声明
```

- 声明本身**编译零错**，也不报任何关于它的错；
- 报错位置在**调用处**，而且 note 指向的是**外层**那个 `namespace agent`（第 43 行）；
- 用 `cl /P` 预处理出来，声明**明明在**输出里，结构和括号完全平衡；
- `-showIncludes` 显示那个头**确实被包含**了；
- 只有调用方看不见它。

### 根因

**MSVC 把写在 `namespace agent { ... }` 内部的同名 `namespace agent { ... }` 当作
`::agent::agent`，而不是重开 `::agent`。**

最小复现（MSVC 19.44 实测）：

```cpp
namespace a { struct S {}; namespace a { int f (); } }
int main() { return a::f(); }        // a::f 不是 a 的成员
```

### 踩坑的确切位置

`Source/ai/AgentKnowledge_embedded.h` 由 `tools/gen_agent_embedded.py` 生成。它原本
被 `AgentKnowledge.h` 从**中间**包含——那时 `namespace agent` 还是开着的——而它自己
又以 `namespace agent { ... }` 开头。于是表被建到了 `agent::agent` 里。

### 修法

生成表改从 `AgentKnowledge.h` 的**末尾**包含，在 `namespace agent` **关闭之后**：

```cpp
}   // namespace agent      ← 先关

#if __has_include("AgentKnowledge_embedded.h")
    #include "AgentKnowledge_embedded.h"    ← 全局作用域，namespace 正常重开
#else
    ...
#endif
```

`docs()` 之前留了一句前置声明，两条路径（生成表 / 空兜底）都满足它。

**改 `AgentKnowledge.h` 结尾那段之前，先读这一节。**

---

## 2. 同一个坑的第二层：`#include "BinaryData.h"` 也会中招

和 §1 同源，但症状完全不同，而且**编译期完全静默**。

### 症状

只在链接期炸，而且看起来像构建配置问题：

```
error LNK2019: 无法解析的外部符号
  "char const * const agent::BinaryData::system_md"
                     ^^^^^^^^^^^^^^^^^^^^^^^
函数 "agent::embeddedDocs" 中引用了该符号
```

注意 `agent::BinaryData::system_md`。库里导出的是 `BinaryData::system_md`。

### 根因

生成表在 `namespace agent` 内部包含 `BinaryData.h`，于是 JUCE 的
`namespace BinaryData { ... }` 变成了 `::agent::BinaryData`。所有资源符号整体深了一层。

### 修法

同一个修法覆盖两个问题：在**全局作用域**包含生成表，`BinaryData.h` 由它在全局作用域
引入，`::BinaryData` 就是对的。

`BinaryData.h` 本身是自包含的（无 include、不依赖 JUCE），所以这一步没有连带成本。

---

## 3. `__has_include` 不是嫌疑人

排查 §1 的时候，第一直觉是 `__has_include` 判了 YES 但包含没生效。**那是错的**，代价是
绕了一圈。

`__has_include` 在这里一直是可靠的。当时真正发生的是：生成表里那句
`#include "AgentKnowledge.h"` 解析失败——

```
AgentKnowledge_embedded.h(12): fatal error C1083: 无法打开包括文件: "AgentKnowledge.h"
```

——然后这个 C1083 在输出被截断时不显眼，`embeddedDocs` 的声明随之消失，三百行之后
只表现为一个 C3861。

**引号包含的解析顺序**：先相对**包含它的那个文件所在目录**，再走 `-I` 列表。本项目的
`-I` 列表里有 `Source`，**没有** `Source/ai`。所以从 `agent_knowledge/` 出发的两个方向
都找不到 `Source/ai/AgentKnowledge.h`。

后来的做法是生成表**不再回头包含** `AgentKnowledge.h`（它总是从那里被包含的，
`RawDoc` 那时已经声明了）。

**推论**：在这个目录里遇到"符号找不到"，先看完整诊断，别只看最后一行。

---

## 4. `juce_add_binary_data` 的符号名规则

符号名 = 文件 basename，空格和 `.` 换成 `_`，**删掉**其余不在 `[A-Za-z0-9_]` 里的字符。
命名空间是 `BinaryData`，每个符号配一个 `xxxSize`。

| 文件名 | 符号 |
|---|---|
| `Lato-Light.ttf` | `LatoLight_ttf` |
| `modulation-cookbook.md` | `modulationcookbook_md` |

**两条硬约束**（校验器 `tools/validate_agent_docs.py` 在构建期 `FATAL_ERROR`）：

1. 文件名只允许 `[a-z0-9_]`——连字符被删掉，`a-b` 和 `ab` 撞车。
2. basename 全局唯一——`reference/filters.md` 和 `howto/filters.md` 都生成 `filters_md`。
   子目录只用来分类，不参与命名。

---

## 5. nlohmann 是 3.1.2（vital 里那份），没有 `contains()`

```cpp
// 错：3.1.2 没有这个接口
if (obj.contains ("key"))

// 对
if (obj.count ("key") != 0)
```

`AiPage.h` 里的 `hasKey()` 就是为这个存在的，写新代码用它，别绕过。

另外：nlohmann 用 `std::map` 存对象，所以**构造顺序就是序列化顺序**。逐字段构造
（`property` → `properties` → `parameters` → `function` → `tool`）能拿到稳定的输出顺序；
一次性花括号嵌套在括号不配对时给的报错极难读——那个教训换来了现在 `loadSkillTool()`
的写法。

---

## 6. `list` 报的是**原始值**，UI 显示的是乘过的

`display_multiply` 只作用于界面。模型通过 `list` 拿到的是引擎里的原始值。

写文档、写配方时一律用 `list` 的值，并在正文里点明这一点，否则模型会把 UI 上读到的
数字当成参数值。

enum 同理：`list` 报 label 字符串（`Soft Clip`、`Notch Blend`、`Bit Crush`），
**带空格**，不是 `softclip` 这种自造拼写。

---

## 7. `ERRA_SYNTH_OFFICIAL_UI` 决定你看到的是哪套编辑器

`PluginProcessor.cpp` 里是二选一：

```cpp
#if ERRA_SYNTH_OFFICIAL_UI
    new ErraSynthAudioProcessorEditor     // vital 原版界面，没有 AI 页
#else
    new ErraSynthEditor                   // 自研界面，AI 页在这里
#endif
```

默认 OFF（`CMakeLists.txt`）。

**推论**：在开着这个宏的构建树里找 AI 页，永远找不到。`ERRA_SYNTH_TAB=AI` 也不会有效果
——页签根本不存在。确认某一棵树是哪种，`grep ERRA_SYNTH_OFFICIAL_UI <build>/CMakeCache.txt`。

顺带：两套编辑器各有自己的 tab 名数组（`PluginEditor.h` 的 `kTabNames` 与
`ErraSynthEditor.cpp` 的 `addTab`），改页签时别只看一处。

---

## 8. 三条离线验证路径，能看到的范围不一样

| 脚本 | 编译什么 | 能看到生成表吗 | 证明什么 |
|---|---|---|---|
| `tools/ai_provider_test.ps1` | `ai_provider_test.cpp` | ❌ | 协议层的全部决策 + **出货文档的正文**（`ERRA_SYNTH_AGENT_DIR` 钩子直读 `Source/ai`，绕过生成表）。**424 项断言** |
| `_ws/_syntax_check_tu.py` | `ControlServer_Read.cpp` / `_Write.cpp` / `ErraSynthEditor.cpp` | ❌ | 真 include 了 `ui/AiPage.h` 的 TU 编得过 |
| `_ws/_probe_embedded.ps1` + `_check_generated.ps1` | 真实 TU，用一次性构建树 | ✅ | **文档真的到达了一个翻译单元**（生成表这条链路本身） |

第 1 条**能看到文档正文但看不到生成表**，第 3 条反过来：只有第 3 条能证明
"CMake 把 `.md` 变成了编译进 exe 的符号"。两者不可互相替代。

⚠️ **别再用 `_ws/_syntax_check_aiPage.py`**：它编的那个 TU 根本不含 `AiPage.h`，走的是
`#else` 分支，**是假通过**。真实的单 TU 检查走上面的 `_syntax_check_tu.py`，且必须传
**真正 `#include "ui/AiPage.h"` 的 TU**（`ErraSynthEditor.cpp` 单独编也不含它）。
§1 之所以潜伏了那么久，部分原因就是离线断言全绿而它测的是另一条分支。

⚠️ **断言的数字要当真验收据**：第 1 条印 `checks=N pass=N fail=0`，**判据是 `N`，不是
`RESULT: PASS`**。用陈旧 obj（相对路径编的、`__FILE__` 上溯落空的）跑，`repoAgentDir()`
返回空 → **跳过全部出货文档断言** → 照样印 PASS 而 `N` 少了 19。`tools/ai_provider_test.ps1`
现在编译前先断言 `Source/ai/prompts/system.md` 存在，且把源路径 **Resolve-Path 成绝对路径**，
从源头堵掉这一类。

---

## 9. 从 bash 跑 ninja 会死于 `<algorithm>`

```
juce_StandardHeader.h(62): fatal error C1083: 无法打开包括文件: "algorithm"
```

`cl.exe` 需要 `INCLUDE` / `LIB` 环境变量，ninja 直接调 `cl.exe` 不会自己找。bash 里
设一个分号分隔的 Windows 路径列表会被 MSYS 改写。→ 用 PowerShell 设，见
`_ws/_build_probe.ps1`。

这个错误看起来像源码问题，不是。另外 `rc.exe` 不在 `INCLUDE`/`LIB` 里，CMake 的
`TryCompile` 需要它——`$sdk\bin\$sdkv\x64` 要显式进 `PATH`，否则 configure 阶段就挂。

---

## 10. 校验器的 `--params` 会豁免三类写法

比对反引号里的 token 与真实参数表时，下面三类不是参数名，硬比对会误报：

| 类别 | 例 | 规则 |
|---|---|---|
| 工具名 | `list`、`set`、`mod_connect` | 不在参数表里属正常 |
| 调制源 | `env_1`、`lfo_2`、`random_1`、`macro_control_1` | `^(env\|lfo\|random\|macro_control)_\d+$` |
| 占位写法 | `lfo_N_fade_time` | `^([a-z0-9_]+)_N_([a-z0-9_]+)$`，按 slot 1 去查 |

要加豁免，改 `tools/validate_agent_docs.py` 里的 `source_name` / `placeholder`，并**同时**
给它一条负例测试——豁免规则写宽了会把真错误一起吞掉。

---

## 11. 速查：改完跑什么

```bash
python tools/validate_agent_docs.py --params     # 文档，秒级
python tools/verify_agent_docs.py                # 校验器自身：16 个坏 fixture，秒级
powershell -NoProfile -ExecutionPolicy Bypass -File tools/ai_provider_test.ps1   # 协议层 + 出货文档，秒级
powershell -NoProfile -ExecutionPolicy Bypass -File _ws/_probe_embedded.ps1      # 文档到达 TU，秒级（需 _cmake_probe 已配好）
powershell -NoProfile -ExecutionPolicy Bypass -File _ws/_build_probe.ps1 ErraSynth   # 全量，分钟级
python tools/ai_tool_probe.py                    # 工具真机可达性，需插件已构建
python tools/ai_session_probe.py                 # 会话跨重启存活，需插件已构建（有副作用，见 §12.3）
```

第一条是平时的门；**第二条只在改 `tools/validate_agent_docs.py` 时必须跑**——改了检查规则却
只跑第一条，会得到一个"通过"而完全不知道规则是否还在生效；第三条改协议层或 `Source/ai/**`
的文档时跑（也可用构建树里的 `cmake --build <dir> --target ErraSynthAgentTests`）；第四条只在动
了 `AgentKnowledge.h`、生成器或 CMake 接线时跑；第五条是动完这整块之后的最终门。

第二条值得单独说：它把一棵真实 `Source/ai` 复制到临时目录、按 fixture 改坏、走**真实命令行**
（`--root <tmp>`），断言退出码**和报文措辞**。这套东西第一次跑就抓出两个自己写的 fixture
在"因错误的原因通过"——一个被 manifest 规则先拦下、从没走到符号撞车检查，一个删掉了
可选字段而不是填了个非整数。**校验器不测就等于没有**。

---

## 12. 会话存活的三个坑

`Source/ai/AiSession.h` 引入后，"关窗不丢聊天"这条链上有三处会**静默失效**——没有崩溃、
没有断言，只是行为悄悄退回改动前。

### 12.1 `claimed_` 必须在 `resumeLast()` 之后置位

**症状**：standalone 冷启动后永远是新会话，`<id>.json` 一份份往外长，旧的从不复用。
trace（`ERRA_AI_SESSION_TRACE=<file>`）里 `resuming` 一次都不出现。

⚠ 别拿 `refused` 这行当判据：**健康运行里也有它**。standalone 冷启动的实际顺序是
`setStateInformation` → `adoptId`（认领并 resume）→ `createEditor` 的 `resumeLast`
（此时已被认领，正确拒绝）。于是健康 trace 长这样：

```
adoptId: project=(none) preferLast=1 claimed=0
resumeLast: resuming <id>
load: <id> messages=6
resumeLast: refused, a project already claimed this instance   <- 冗余调用，正常
```

判据只有一条：**有没有 `resuming`**。只有"`adoptId` 之后紧跟 `refused`、且全程没有
`resuming`"才是这个坑。

**成因**：`adoptId()` 先 `claimed_ = true`（表示"会话归属已定"），随后才调
`resumeLast()`；而 `resumeLast()` 的第一道门就是 `if (claimed_) return false`——
自己把自己拦住了。

**正确形状**：`claimed_` 是"已经认领"的标志，只有真正认领成功的分支才置位。
`resumeLast()` 成功、`adoptId()` 拿到非空 id、`startFresh()` 新建——三个分支各自置位，
顺序上 resume 必须在 adopt 之前完成。

**最小复现**：删掉 `%APPDATA%/ErraSynth/ai/sessions/last.json`，跑 `tools/ai_session_probe.py`，
看 run B 的 trace 有没有 `resuming`。没有就是在这一步退化了。

### 12.2 改 `%APPDATA%` 环境变量隔离不了落盘目录

**症状**：探针里 `os.environ['APPDATA'] = tmpdir` 然后启动插件，`sessions written` 仍是
`none`，但真实 `%APPDATA%\ErraSynth\ai\sessions` 里多出了被污染的会话文件。

**成因**：JUCE 的 `userApplicationDataDirectory` 走
`SHGetKnownFolderPath(FOLDERID_RoamingAppData)`，由 shell 现算，**不读 `%APPDATA%`
环境变量**。改了环境变量只影响子进程自己的 `getenv`，影响不到 JUCE。

**正确形状**（2026-10-28 改）：**在插件里开一个目录钩子，探针用自己的文件夹。**
`AiSession::directory()` 认 `ERRA_AI_SESSION_DIR`，和 `ERRA_SYNTH_TAB` /
`ERRA_SYNTH_AI_NOTES` 同一个约定 —— 只改测试写到哪，不改出货行为。探针因此不再碰真实目录，
也不用再"快照 + 复原"。

★ **中间那版"删 last.json 就能造出冷启动"是错的**，这是本次踩到的第二个坑：standalone
自己会 `savePluginState`，把**带第四段会话 id 的 state** 存下来，下次启动
`reloadPluginState` → `setStateInformation` 就把它交回来了。于是 `adoptId()` 拿到一个**非空**
id，`resumeLast()` 根本轮不到，`last.json` 删没删都不影响。症状是 `ai_session_probe.py`
**第一次跑全绿、之后每次 6 项红**（`new=[]`，但 run B 明明把上一轮的 10 条消息接回来了 ——
trace 里是 `adoptId: project=<id>` 而不是 `resumeLast: resuming`）。更糟的是它每跑一次都往
**你真实的会话文件**里追加两条消息，而清理逻辑只删"自己新建的"文件，那份不是。

### 12.3 探针的副作用（2026-10-28 起已消除，但要记住它曾经有过）

`ai_session_probe.py` 现在写 `ERRA_AI_SESSION_DIR` 指向的临时目录，跑完把目录留在 `%TEMP%`
下给人排查，真实会话不再被碰。

在此之前它会**真的写** `%APPDATA%\ErraSynth\ai\sessions\last.json`，于是下一次手动打开插件会
恢复成探针造出来的那轮对话；而且当 standalone 的 state 带回了 id 时，它还**往你已有的会话里
追加消息**。所以那段历史里的规矩是"跑完必须还原、别在别人正在用的机器上裸跑" ——
**这条规矩本身说明的是"用真实目录做测试"这个做法不对，不是"跑探针要小心"。**

教训：需要临时状态时，第一反应应该是"给它一个自己的目录"，而不是"用完擦干净"。
擦干净的逻辑永远会有漏网的那一份。

同理，`_shot_ai.py` 这类截图脚本会留下 `_ws/*.png`，属临时产物，别提交。

---

## 13. 未完成的一轮被掐断时，worker 停在哪里

2026-10-28 erra 报："AI 工作流未完成期间关闭又打开窗体，卡死 + 报错，严重时闪退，最小化同样
有问题。" 三处独立的机制，症状同一族。按确定性排序。

### 13.1 `callAsync` 捕获引用，再加一个提前退出口，就等于悬挂

**症状**：跑着 `generate_sample`（或任何一轮还没收尾）时关窗/最小化 → 闪退。日志里往往什么都
没有，因为崩在消息线程执行一个早就该作废的回调。

**成因**：`AiPage.h` 的 `runGeneration` 里原来是

```cpp
std::atomic<bool> done { false };
juce::MessageManager::callAsync ([this, &r, &stem, &failed, &done] { ... });
for (int i = 0; i < 600 && ! done.load() && ! threadShouldExit(); ++i)
    juce::Thread::sleep (50);
```

`threadShouldExit()` 是关窗/按 STOP 时被置的，所以这个循环**会提前 break**，函数随即返回，
`r` / `stem` / `done` / `failed` 全部析构 —— 而已经排队的 lambda 稍后在消息线程醒来，读
`r.file`、写 `done`、经死掉的 `this` 取 `processor_`。

**为什么没被发现**：同一个文件里有 8 处 `callAsync`，**7 处都用 `safe = SafePointer(this)`**，
其中一处（连接测试）还专门写了注释说"waiting for a thread is not the same as cancelling what
it has already sent"。错的那一行夹在七个对的中间。

**正确形状**：结果用 `shared_ptr` 值捕获，页面走 `SafePointer`，并且 `done` 在**每条路径**
上都置位（包括"页面已经没了"）：

```cpp
auto landing = std::make_shared<Landing>();      // done / failed / why
juce::MessageManager::callAsync (
    [safe = juce::Component::SafePointer<AiPage> (this), landing, file = r.file, name = stem]
    {
        if (safe == nullptr) { landing->why = "..."; landing->done.store (true); return; }
        landing->failed.store (safe->processor_.loadSampleFile (file, name).isNotEmpty());
        landing->done.store (true);
    });
```

顺带修掉一个**静默错报**：原来 `done` 为 false 时（被 stop 掐掉）`failed` 也是 0，于是函数
落到 `b["ok"] = true` —— 报告一个**根本没进 sample slot** 的片段，下一轮 `measure` 静默无声。

**读 `why` 的时机**：`why` 只有回调写，所以只能在 `done == true` 之后读。`!done` 分支里读它
是数据竞争（`juce::String` 不是原子的），这一点在改的时候差点又踩一次。

**最小复现**：

```
python tools/scan_ai_async_captures.py --self-test    # 8 cases, 0 wrong
python tools/scan_ai_async_captures.py                # checks=13 fail=0
```

自测第三例就是原来那一行；它必须报 2 个问题（`this` + 引用）。

**不在这个检查范围内**：`Source/ControlServer_*.cpp` 有 8 处同样的 `[this, &x, &done]`，
但那里是"post 到消息线程再**等到** `done`"，栈帧在回调跑完前不会死，引用捕获是合法的。
判据不同，别混。**值得单独看的是那些 `while` 里有没有 `threadShouldExit()`** —— 有的话就退化成
本节这个形状了。

### 13.2 `stopThread` 超时不是"放弃等待"，是**强杀**

**症状**：关窗时卡住十几秒，然后闪退；或者重新打开窗口时**永久卡死**。

**成因**：`~AiPage` 里 `stopThread (15000)`。超时后 JUCE 不是返回，是
`killThread()`（`JUCE/modules/juce_core/threads/juce_Thread.cpp:245-277`，它自己的注释写着
"very bad karma ... bound to be **locks and events left in silly states**"）。强杀不展开栈、
不释放该线程持有的任何锁。

**什么时候必然超时**：worker 正在 `executeTool` 里。`abort()` 只能砍 socket，砍不到一个正在
跑的工具；`threadShouldExit()` 只在**两个工具之间**检查。所以一个跑 20 秒的工具 = 必超时。

**为什么"重开必卡"是 2026-10-26 之后才有的**：会话搬进 processor 后，`AiSession::convoLock_`
跨页面存活。强杀若落在 `appendMessage` / `toJson` 里，这把锁再也没人放；新页面第一次
`restoreTranscript()` → `messages()` 就**永久等**。改动前会话在页面里，强杀只死一个页面。

**判据**：`ERRA_TRACE` 里出现 `~AiPage chat worker KILLED by force`。看到这行就说明这一轮撞上了
超时，而不是"正常停住了"。

**A 轮只做了缓解**（把退出信号提到析构最前、不再静默吞返回值）；根治是**不让消息线程等**
——worker 自持一份收尸上下文，析构直接返回。见 `docs/AI_GUIDANCE_DESIGN.md` §17.8。

### 13.3 FL Studio 的"最小化"就是 `effEditClose`

**结论**：在 FL 里最小化插件窗口 = 销毁 editor = `~AiPage`，和点 × 完全同一条路。所以
"关窗"和"最小化"不需要当成两个 bug 分别查。

**证据**：`Source/ui/ModuleTrain.h:2599` / `:2629` / `:3156` 三处注释都在写同一件事 ——
`crashed FL on **every** minimise`。那种 100% 复现只有在最小化必然走析构时才成立。

**推论**：测关窗路径时不必单独测最小化；反过来，**只在 standalone 里测过关窗是不够的**，
standalone 的关窗是退出进程，FL 的是销毁 editor 而 processor 继续活着 —— 后者才会暴露
"页面析构了但会话还在"这类问题。

## 14. 按下去的音是**进程级状态**，页面和回合都不管它

**症状**（2026-10-29 用户报）：AI 生成音色时有时候会弹，有时候**一直弹个不停**；关掉窗口也还在响。

**成因**：`note` 命令把音按下后写进 `engine().getKeyboardState()`，也就是 **processor 的引擎**里，
没有任何东西记着"这是 AI 按的"。于是三条路都会漏：

| 漏法 | 后果 |
|---|---|
| 模型 `note_on` 之后没 `note_off` 就作答 | 音一直挂着，直到用户自己弹一个别的音 |
| `runToolCalls` 在第二个工具前被 STOP 打断 | 前一个 `note_chord` 已经按下，后面再没人松 |
| 关窗 / FL 最小化 = `~AiPage` | 引擎活得比页面长，音在页面销毁后继续响 |

长 release 的音色上，"挂住"听起来就是**合成器卡死**，用户不会想到是 AI 松没松手。

**做法**：`ControlServer` 自己记一份**按下去还没松开的 `(channel, note)`**（`heldNotes` +
`heldNotesLock`），`note on/off/chord` 维护它，`allOff` 与新增的 `action:"release"` 清它。
松手一共四个入口：

1. 一轮结束 —— `run()` 里那个 `OnExit` 守卫（它已经是"四种出口都会走到"的地方）；
2. 按 STOP —— `stopWork()`，**立刻**，不等 worker 解开；
3. `~AiPage` 的 `stopThread` **之后** —— 强杀（§13.2）不展开栈，`OnExit` 不会跑，这是唯一覆盖它的地方；
4. 模型自己调 `sound_off`。

**只松 AI 按的**：`releaseHeldNotes()` 只对列表里的音发 `noteOff`，不碰用户手上的音；所以它比
`sound_off`（`allNotesOff`，连用户的音一起掐）更适合当成回合收尾。

**为什么表在 `ControlServer` 不在 `AiPage`**：音在引擎里，引擎归 processor，页面每次开窗重建
—— 表跟着页面走，正好在"页面没了但音还在"这一格失效。

**验收**：`tools/ai_note_probe.py` —— 连控制口按 3 个音，`release` 报 3、再 `release` 报 0；
另跑一轮真模型（stub）留在 `note_chord` 不作答，回合结束后控制口读 `release` 必须是 0。

## 15. 工具清单是**构造时算一次的**，所以开关在运行期永远不生效

**症状**：SETTINGS 里翻掉一个"AI 能不能做某事"的开关，回到 AI 页再发一句话，
模型照旧去调那个工具 —— 好像开关没保存。关掉窗口重开就"好了"，于是很容易被归成
"设置没保存"或"要重启才生效"。

**成因**：`AiPage` 的 `tools_` 是 **成员**，只在构造函数里 `buildTools()` 填一次。
控制它的 `UiSettings` 是**同一个进程里的另一块状态**，SETTINGS 面板改的是它，不是 `tools_`。
两个面板都活在同一个 editor 里，而 editor 关掉之前不会重建 `AiPage`：

| 以为的路径 | 实际路径 |
|---|---|
| 翻开关 → 清单跟着变 | 翻开关 → 只有 `UiSettings` 变 |
| 下一次请求就生效 | 下一次请求仍然发同一份 `tools_` |

**判据**：如果"开关改了没反应、重开就正常"，先看这个值是不是在**构造期**被读进某个成员。
凡是这类"页面级缓存 + 面板级设置"，缓存就必须在**请求时**重建或在请求时过滤，
不能只在构造时读一次。

**做法**（2026-10-29，`AI MAY PLAY THE KEYBOARD` 那一版）：`buildTools()` 保持不动，
新增 `toolsForRequest()`，在 `postChat()` 里按 `UiSettings::get().aiAudition()` 过滤掉
`note_on / note_off / note_chord / sound_off`。**外加**一条执行前的拒绝
（`executeTool()` 开头），因为开关可以在一个回合进行中被翻掉，那一轮的 `tool_calls`
已经发出去了 —— 清单管"不会去试"，拒绝管"试了也不做"。

**顺带一条同类**：凡是这种"读环境/读设置"的函数，测试要能**改**它，否则只能去动用户的
真实文件。这一版给 `UiSettings::file()` 加了 `ERRA_SYNTH_SETTINGS_DIR`，和
`ERRA_AI_SESSION_DIR`（§12）、`ERRA_SYNTH_CONTENT_DIR` 同一个约定。

**验收**：`tools/ai_note_probe.py` 第二段 —— 临时 settings 里 `{"aiAudition": false}`，
跑一轮，断言请求里没有这四个名字、`measure` 还在、硬发的 `note_chord` 被拒成 `error`。

## 16. 同一个词两个数、同一份名字两套规则、拒绝时不带候选

**症状**（2026-10-29 用户报的两条，来自同一个 session）：
`get reverb_mix` → `unknown control: reverb_mix`；`mod_set` → `no such connection`。
读起来像"这个参数不存在""这条连接没了"，实际两者都是**调用方写错了名字，而端口没告诉它对的**。

**坑 1：`index` 与 `slot` 是同一个概念的两种数法。**
`mod_connect` 回 `index`（0 基，引擎口径），`mod_curve` 的 `slot` 是 1 基（页面口径），
而 AI 的 trace 卡片把 `index` 直接印成 `"slot N"`（`AiPage.h` 的 `hasKey(result,"index")`）。
于是模型照卡片填 `slot 4`，改到的是第 5 条连接。实测：`connect` 回 `index: 0`，
`mod_curve slot=1` 命中它，`slot=0` 报 `no connection in slot 0`。**差一，方向固定，静默。**

**坑 2：`mod` 家族不做名字归一，`get`/`set` 做。**
`get` 接受 `filter_1_cutoff` 与 `Filter 1 Cutoff`，`mod_set` 只逐字比对 source/destination，
所以"从控制口读回来的显示名 + 喂给 mod_set"这条路一直断着，报的还是 `no such connection`。
另一半是 `resolveControlName` 本身缺第三种拼法：`reverb_dry_wet` 的 display name 是
`Reverb Mix`，模型把它标识符化成 `reverb_mix` —— 离正确答案只差一个下划线，而前两种拼法
（原名 / 带空格的显示名）都认不出它。

**坑 3：拒绝消息里没有候选，而且有一处会"成功"。**
`unknown control` / `no such connection` / `no such preset` / `no such value label` /
`unknown modulation source` 全都是裸报，调用方只能靠再查一次或再猜一次。最坏的是
`reset`：`prefix` 拼错 → 循环一条都不匹配 → `{"ok":true,"reset":0}`，
**报成功、什么都没改**，用户下一句听到的还是旧音色。全仓库唯一做对的样板是
`page` 的 `no page named 'X'; the strip holds: ...`。

**判据**：一条拒绝消息如果不包含"调用方下一步能直接用的信息"，它就是一个 bug。
三种可用信息：候选名字、当前状态（矩阵里有什么）、参数取值范围。

**做法**（本轮，`ControlServer.cpp` 的四个共享 helper）：
- `foldIdentifier()`：小写 + 去掉所有非字母数字，`reverb_mix` / `Reverb Mix` / `reverbMix`
  折成同一串。`resolveControlName` 用它加第三拼法；**折叠后撞车就不猜**（返回空，让候选去说）。
- `nearestNames()` / `unknownName()`：折叠后编辑距离，最多 3 个，且只在真的近时才给
  （`cutoff = max(2, len/3)`）—— 一堆不相干的名字比没有更糟，调用方会去试。
- `filesNear()`：preset / wavetable 的候选（目录里的文件名干），因为这类是**猜路径**，
  报错的正确形状是"这个目录里像它的几个"。
- `slot` 与 `index` 同时回，卡片优先印 `slot`；`mod_curve` 两个都收。
- `reset` 匹配 0 条改为失败；不给名字也不给前缀时回 `"scope": "all"`，让"重置了 16 个"
  和"重置了整份音色"在记录里长得不一样。

**验收**：`tools/errasynth_name_probe.py`，15 项，钉住上面每一条（含"前缀拼错给
`filter_` 而不是空"和"能匹配的前缀仍然正常重置"，后者防止前者靠"把 reset 弄坏"通过）。

## 17. 轮子给谁：JUCE 的 Slider 本来就有，拦不住页面是因为**冒泡**，不是因为没人管

**症状**：以为"旋钮没有滚轮支持"，其实是 `juce::Slider` 一直有
（`scrollWheelEnabled` 默认 true，`juce_Slider.cpp:1281`）——只是它的步长是
**每次一格 3.5% 的行程**（`deltaY 0.234375 × 0.15`，`getMouseWheelDelta:1051`），
在 128 半音的 cutoff 上一格跳 4.5 个半音。

**三条判据，全部实测过，别再按猜想改**：

1. `Component::mouseWheelMove` **会**冒泡给父组件（`juce_Component.cpp:2513`，注释原文
   "the base class just passes this event up to its parent"）。**吞掉滚轮 = 覆写之后
   不调基类**；`juce_Slider.cpp:1058` 的 `if (! (isEnabled() && pimpl->mouseWheelMove(...)))
   Component::mouseWheelMove(...)` 就是这个意思——pimpl 认了，就不再给 Viewport。
   （`PianoRollPage.h` 里那句"does not bubble"是错的，已更正：真正让 Viewport 不滚的是
   `useMouseWheelMoveIfNeeded` 在**滚动条隐藏时不认**，`juce_Viewport.cpp:538`。）
2. **圆盘救不了读数条**。紧凑单元格把 dial 挪到零矩形（`KnobCell::resized`），
   滚轮落在 cell 上，圆盘的 `mouseWheelMove` 根本不会被调到 ⇒ cell 必须自己转发。
3. cell 同时是 dial 的 mouse listener（`ControlWidgets.h` 的
   `knob_.addMouseListener (this, false)`），所以**滚轮打在圆盘上时 cell 会收到第二遍**，
   同一 `eventTime`。靠 `e.eventTime == lastWheelTime_` 去重（JUCE 自己也这么防重复事件，
   `juce_Slider.cpp:1071`），否则一格变两格。

**步长**：`ValueDetails` 没有 step 字段（`vital/src/common/synth_parameters.h:26`），
所以按**范围比例**走：一格 1%（100 格走完），Shift ×0.1，Ctrl ×5。指数参数（如
`delay_frequency`）的 raw 是对数域，1% 的 raw 就是 1% 的八度，比例步长正好。

★ **但 `kIndexed` 参数不能走比例**（`ControlWidgets.h` 的 `wholeUnits` 分支）：
transpose 的量程是 96 个半音，1% = 0.96 个半音，引擎取整后**原地不动** ⇒ 滚轮看起来彻底坏了。
73 个 `kIndexed` 参数（transpose / pitch_bend_range / polyphony / delay_tempo …）
一律**一格 1 个整数单位**，Ctrl ×5，Shift 无可再细因而不起作用。
判据用 `value_scale == kIndexed || string_lookup != nullptr`，不要按参数名硬编码。

**已修**（`ws/wheel-fine`）：此前 `osc_1_transpose` 一格 1.92 个半音、Shift 后 0.19 < 半个
单位所以一动不动（20 格也不动）。现在它走 `wholeUnits`，一格正好 1 个半音。
连续参数（`osc_1_phase`）照旧走比例，Shift 仍然 ×0.1。

**验收**：`tools/errasynth_wheel_probe.py`（真滚轮 + `mouse_event`，**不能**用
PostMessage，JUCE 忽略合成 WM_*MOUSE；坐标按 `客户区宽/1060` 现算，**再减去标题栏** ——
见 §18）。
`--all` 把 852 个参数前后各读一遍，只报变了的，所以"顺手动了别人"这件事骗不过去。

## 18. 客户区原点不是面板原点 —— standalone 的标题栏画在客户区**里面**

探针（`errasynth_wheel_probe.py` / `errasynth_value_entry_probe.py`）的坐标一律是
**面板坐标**（设计稿 1060×701）。但 standalone 窗口把自绘标题栏画在客户区内部，面板
从客户区**顶下约 40 设计像素**才开始：

    客户区 1593×1094 @ scale 1.5028  ⇒  面板 701×1.5028 = 1053.5  ⇒  标题栏 40.5 px
    面板原点 = (客户区原点.x, 客户区原点.y + 客户区高 − 701·scale)

**症状**：所有 `--at` 都偏低 40 设计像素。它们**不会报错**，因为旋钮格子高（约 50 设计
像素），偏 27 像素仍落在同一个格子里 ⇒ 滚轮验收一路"正常"，直到去点一个 20 像素高的
读数条/浮层内部，就整片落空并表现为"什么都没发生"。2026-11-09 之前两个探针都是这么测的。

**判据**：打印 `panel origin`，与截图里面板上边缘的像素行对齐（浮层上边缘 = 40 + 15）。
**修法**：不要硬编码标题栏高度，用 `客户区高 − 701·scale` 反推 —— 换 UI 缩放档也不用改。

**另**：`hwnd_for` 要按**客户区尺寸**过滤（≥500×350）并取面积最大的那个。进程会短暂开出
一个 192×192 的辅助窗口，它同样可见、有时还带同一个标题，撞上它会让坐标算到屏幕角落。

**还有**：默认页不是 OSC 而是 AI 页 ⇒ 不带 `--page OSC` 去滚 OSC 旋钮，`--all` 报
`changed: 0 of 852`，看起来像"滚轮坏了"。

## 19. 一棵构建树现在装两个产品 —— 两个 `_All` 互不依赖，危险在别处

`C:\osb` 这类共享主树从 2026-11-22 起可能同时配置了合成器与 FX：

```
$ grep -E '^ERRA_FX_' C:/osb/CMakeCache.txt
ERRA_FX_PLUGIN:BOOL=ON
ERRA_FX_PROBE:BOOL=ON
```

**分开的东西**（可以放心）：

| 维度 | 合成器 | FX |
|---|---|---|
| ninja 聚合目标 | `ErraSynth_All` | `ErraSynthFX_All` |
| 产物目录 | `ErraSynth_artefacts` | `ErraSynthFX_artefacts` |
| 引擎静态档案 | `ErraSynthEngine` | `ErraFxEngine`（靠 `ENGINE_HEADER` 分开） |
| 二进制名 | `ErraSynth.exe` / `ErraSynth.vst3` / `ErraSynth.dll` | `ErraSynth FX.exe` / `ErraSynth FX.vst3`（**无 VST2**） |

两个 `_All` 是各自独立的 `phony`，依赖链可自查：

```
$ grep -A1 -E '^build ErraSynth_All:' C:/osb/build.ninja
build ErraSynth_All: phony ErraSynth_artefacts\Release\Standalone\ErraSynth.exe ...
```

⇒ `-Target ErraSynth_All` 永远不会顺手编 FX，反之亦然。

**没分开的是源码**：`Source/PluginProcessor.*`、`Source/ui/ErraSynthEditor.cpp`、
`CMakeLists.txt` 全是一份。于是 **`Source/` 每改一处，两个目标各编一遍** —— 这是双产品树
的真实代价（构建时间约翻倍，不是"多一个产物目录"）。FX 专属逻辑一律用
`#if ERRA_FX_ONLY` / `#if !ERRA_FX_ONLY` 隔开，合成器走原文本，行为不变。

### 三个容易说错/做错的点

**① 翻 `ERRA_FX_*` 不会重编合成器。** 这两个变量在 CMakeLists 里只出现 5 次
（`:861` `:862` 声明，`:865` `:877` `:1177` 建目标），**全是 target 级，没有
`add_compile_definitions` 这类全局开关**。所以 `OFF→ON` 只往图里加目标，合成器的
object 不受影响。OFF 期间 FX 自己的 object 是否被复用取决于 `.ninja_log`/`ninja_deps`
是否还在——**这一条没实测过，别当数字引用**。

**② 大面积重编来自另外两处。** 改 `ERRA_SYNTH_ENGINE_HEADER` 的取值，或改
`VITAL_SYNTH_DIRS` 的 GLOB 字母序 ⇒ 引擎档案的裸 `#include "sound_engine.h"` 命中另一份
头文件、整个档案重编。`84f963a` 就是这一类：实测合成器侧 `operator new` 从 `1C0h`(448)
变 `1C8h`(456)。**动这两个变量前，先确认你要的就是全树重编。**

**③ 真正的危险是「别人在编的时候 reconfigure」。** `-Configure` 会让 cmake 重写
`build.ninja`；撞上正在跑的 ninja 就是 `.ninja_log premature end` / 目标消失，
对方构建会以看不懂的方式失败。**判据**：动手前 `Get-Process ninja,cl,link` 必须为空。

### 动手前的三步自查

```
grep -E '^ERRA_FX_' <buildtree>/CMakeCache.txt        # 这棵树编几个产品
grep -oE '^build (ErraSynth|ErraSynthFX)_All:' build.ninja   # 目标还在不在
Get-Process ninja,cl,link                              # 有没有人在编
```

`scripts/build-line.ps1` 现在会把 cache 里的 `ERRA_FX_*` 与本次 `target` 一起写进日志头，
所以**每个构建日志自己就交代了它编的是哪几个产品**，不用再猜。

**装机/打包端**：`install-vst.sh` 与 `pack-release.sh` 目前只认 `ErraSynth_artefacts`，
FX 产物不会被误装或误打（`pack-release.sh:11` 的 `ART`）。要发 FX 必须先扩这两处，
见 `_notes/docs/FX_PLUGIN_PLAN.md`。
