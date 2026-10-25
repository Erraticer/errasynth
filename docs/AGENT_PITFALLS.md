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

**正确形状**：探针不隔离目录，改为**前后快照**——跑之前记下目录里已有的文件名集合，
跑完 diff 出新增/改动的文件，断言它们只在预期范围内，最后 `finally` 复原 `last.json`
（以及删掉自己造出来的那些）。断言"新会话生成"之前先删 `last.json`，否则 standalone
会忠实恢复上一次的会话，run A 根本不新建文件。

### 12.3 探针有**副作用**，别在别人正在用的机器上裸跑

`ai_session_probe.py` 会真的写 `last.json`，于是**下一次手动打开插件**会恢复成探针造出来的
那轮对话。跑完必须还原；跑之前确认没有另一个实例正在写同一个目录。

同理，`_shot_ai.py` 这类截图脚本会留下 `_ws/*.png`，属临时产物，别提交。
