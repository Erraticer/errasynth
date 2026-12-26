# 冷知识（DID YOU KNOW）写作与维护手册

> **当前行为**：启动卡在每个宿主进程第一次符合条件的编辑器打开时显示，两种语言的文件在缺失时播种。
> 语言设置在下一进程生效。空文件或只有注释的文件隐藏提示区。“换一条”仅在有多条时显示，
> 每次避开正在显示的提示。
>
> 已有文件的字节原样保留。完整匹配 0.4.21 或前三个内置文案版本的文件，显示本版本的内置池；
> 修改、删除或重排过内容的文件继续以文件为准。若要把可编辑的新版池写到磁盘，可先将旧文件改名留存，
> 下次启动会为缺失的语言文件生成当前版本。中英文条目在 `Source/ui/Facts.h` 中逐条配对。
>
> 下文记录旧版的内容、测量和决策。文件为空的行为、旧版种子处理、文案条数、编码启发式和源码行号以当前实现为准。


这份文件写给要改那一行冷知识的人。**主角是那一句话的内容**——它从哪来、怎么改、显示时有什么限制、怎么证明改对了。
启动卡片、更新检查、SETTINGS 开关是它赖以出现的载体，只在影响冷知识时才会提到；它们的完整说明在 `docs/UPDATES.md:1`。

设计理由（为什么是外挂文本而不是编进 exe）在 `Source/ui/Facts.h:3` 的文件头注释里；这里只有操作。

---

## 0. 三十秒版本

```bash
# 1. 改内容：编辑用户机器上的文件，不用重编译、不用碰源码
#    %APPDATA%\ErraSynth\facts.txt（可被 ERRA_SYNTH_SETTINGS_DIR 改位置）
#    一行一条；'#' 开头是注释；空行忽略

# 2. 改内置兜底表（只有从没写过 facts.txt 的机器才看到）：改源码，要重编
$EDITOR Source/ui/Facts.h          # builtIn()，第 50 行起（产品事实在前，业界趣闻在后）

# 3. 验收：独立启动拍五个场景，不联网（判据取自像素，不碰用户偏好）
python tools/errasynth_startup_probe.py --out <截图目录>

# 4. 想看某一条的显示效果，把探针指到你的构建产物
LIVE_EXE=<Standalone/ErraSynth.exe> python tools/errasynth_startup_probe.py --out <截图目录>
```

改内容只碰一个文本文件；改机制才碰源码。**内置 78 条**（16 产品事实 + 12 业界趣闻 +
34 音频/DSP 科普 + 16 DAW 机制）——见 §8，扩充方向见 §10。

## 0.1 语言（2026-12-06 起）

SETTINGS 里 `FACTS 中文` 开关决定冷知识读哪个池：关 = 英文池 `facts.txt`，开 = 中文池
`facts.zh.txt`（键 `factLanguage`，`Source/ui/UiSettings.h`）。两个池结构相同：内置 78 条 +
对应语言的外挂文件，首次播种、从不覆盖（ADR-2 不变）。**切换下次启动生效**（卡片一进程
读一次，ADR-5）。中文渲染走系统字体回退——UI 字体是拉丁子集，CJK 字形交给 Windows
（`Source/ui/UiFont.h:45` 注释里的既定决定），验收时要看截图确认没有豆腐块。

---

## 1. 地图：东西分别在哪

### 1.1 数据层（内容本身）

| 东西 | 位置 | 说明 |
| --- | --- | --- |
| 用户可编辑的文件 | `Source/ui/Facts.h` | `facts::file(lang)` = `UiSettings::folder()` 下的 `facts.txt`（en）或 `facts.zh.txt`（zh） |
| 目录解析（含探针覆盖） | `Source/ui/UiSettings.h:154` | `folder()`：`ERRA_SYNTH_SETTINGS_DIR` 优先，否则 userApplicationDataDirectory/ErraSynth |
| 内置兜底表（78 条 ×2 语言） | `Source/ui/Facts.h:82` | `builtIn(lang)`；只有对应语言文件不存在时才用；中文池是英文池的忠实改写，非逐字翻译。池内顺序：本构建 → 业界趣闻 → 音频/DSP 科普 → DAW 内部 |
| 读盘（不缓存） | `Source/ui/Facts.h` | `load(lang)`：去注释、去空行；文件空则回退该语言的 `builtIn(lang)` |
| 首次播种 | `Source/ui/Facts.h` | `ensureFile()`：两个语言文件不存在时各写一份内置表 + 说明头，**从不覆盖** |
| 随机挑一条 + 取下标 | `Source/ui/Facts.h` | `pickIndex()`；`pick()` 没有调用者，别以为改它就能改显示 |
| 语言键 | `Source/ui/UiSettings.h` | `factLanguage`（"en"/"zh"，默认 zh，2026-12-06 erra 定）；SETTINGS 绑定 `factsChinese_`（`Source/ui/ErraSynthEditor.cpp`） |

### 1.2 展示层（卡片怎么把它画出来）

| 东西 | 位置 | 说明 |
| --- | --- | --- |
| 卡片组件 | `Source/ui/StartupCard.h:50` | `osui::StartupCard`，成员 `fact_` / `factIndex_` 在 `Source/ui/StartupCard.h:91` |
| 挑词时机 | `Source/ui/StartupCard.cpp:50` | `begin()`：`ensureFile` → `load` → `pickIndex`（第 59-64 行），卡片显示时调一次 |
| 布局分区 | `Source/ui/StartupCard.cpp:148` | `resized()`：`factTitleArea_` 第 183 行、`factArea_` 第 185 行 |
| 标题绘制 | `Source/ui/StartupCard.cpp:253` | 只有左侧一个标题：`DID YOU KNOW` / 中文语境「冷知识」（右侧计数已于 2026-12-08 移除） |
| 正文绘制 | `Source/ui/StartupCard.cpp:268` | `TextLayout` 按词换行，字号固定（`kFontEmphasis`），**裁尾不缩字** |
| 几何常量 | `Source/ui/StartupCard.cpp:11` | 卡片 720×344、内边距 26、页眉 96，均固定 |
| 字号阶梯 | `Source/ui/ErraSynthTheme.h:531` | Tiny 9 / Caption 10 / Title 11.5 / Emphasis 13 / Display 16 |

### 1.3 载体边界（会决定冷知识看不看得见，但不属于本文）

- 一次性判定（`Source/ui/ErraSynthEditor.cpp:7106`）：`shownThisProcess` 静态标志，每个宿主进程只弹一次；`ERRA_SYNTH_SPLASH` 在 `Source/ui/ErraSynthEditor.cpp:7109` 强制开/关。
- 已有覆盖层时不弹（`Source/ui/ErraSynthEditor.cpp:7112` 的 `overlayOpen`）：`SETTINGS` 等已打开时卡片让路——**冷知识此时也看不见**。
- 开关持久化（`Source/ui/UiSettings.h:140`）：`startupCard` 写入 `settings.json`（读写在 `Source/ui/UiSettings.h:734` / `Source/ui/UiSettings.h:891`）；SETTINGS 里的绑定在 `Source/ui/ErraSynthEditor.cpp:3383`。
- 显示/隐藏方法：`Source/ui/ErraSynthEditor.cpp:8636`（`openStartupCard`）与 `Source/ui/ErraSynthEditor.cpp:8655`（`closeStartupCard`）。

### 1.4 构建与验收脚本

| 文件 | 作用 |
| --- | --- |
| `CMakeLists.txt:156` | 把 `StartupCard.cpp` / `UpdateCheck.cpp` 编进目标 |
| `CMakeLists.txt:434` | 把 `resources/branding/ErraSynth.png` 收进 BinaryData（启动页 logo） |
| `tools/errasynth_startup_probe.py:115` | `run()`：启动、等待窗口、抓图、结束进程 |
| `tools/errasynth_startup_probe.py:162` | `card_present()`：像素判据（卡片亮度 − 遮罩外亮度） |
| `docs/UPDATES.md:52` | 更新检查与 facts 的维护手册（邻居文档） |

---

## 2. ★ 加功能 / 改内容：改哪里

总表。成本档：**低** = 只改文本、不重编；**中** = 改一个函数、重编一次；**高** = 跨层。

| 想做的事 | 改哪里 | 成本 | 层 | 最小改动 |
| --- | --- | --- | --- | --- |
| 加 / 删 / 改一条冷知识（对用户生效） | 用户机器上的 `%APPDATA%\ErraSynth\facts.txt` | 低 | 数据 | 一行一条；删掉不要的那行即可 |
| 改默认种子（对新机器生效） | `Source/ui/Facts.h:82`（`builtIn()` 数组，三个分段注释：本构建 / 业界趣闻 / 科普） | 中 | 数据 | 改字符串；**要重编** |
| 改挑选规则（不再纯随机 / 按分类 / 不重复） | `Source/ui/Facts.h:238`（`pickIndex`）、调用处 `Source/ui/StartupCard.cpp:64` | 中 | 数据+展示 | 下标从 `pickIndex` 出；`factIndex_` 只用于从 `lines` 取 `fact_` |
| 改标题文案 | `Source/ui/StartupCard.cpp:253` | 低 | 展示 | 左侧单标题：`DID YOU KNOW` / 中文语境「冷知识」；没有编号 |
| 改冷知识区的位置 / 留白 | `Source/ui/StartupCard.cpp:145` | 中 | 展示 | `factTitleArea_` 12px、间隔 8px、正文占满 `factArea_` |
| 改字号 / 颜色 | `Source/ui/StartupCard.cpp:245` | 中 | 展示 | 用 `labelFont`/`valueFont` + `metrics::kFont*`，不要写死数字 |
| 让正文支持更长文本（换行策略） | `Source/ui/StartupCard.cpp:248` | 高 | 展示 | 现在是 `TextLayout` 按词换行 + 裁尾；改成缩字要动 ADR-3 |
| 改文件路径 / 文件名 | `Source/ui/Facts.h:33` + `Source/ui/UiSettings.h:154` | 高 | 数据+设置 | 两处一起改；探针的 `ERRA_SYNTH_SETTINGS_DIR` 依赖 `folder()` 语义 |

**命名陷阱**：函数叫 `facts::load()` / `facts::pick()`，但卡片实际调用的是 `facts::load()`（`Source/ui/StartupCard.cpp:60`）和 `facts::pickIndex()`（`Source/ui/StartupCard.cpp:61`）——`pick()` 目前没有调用者，别以为改它就能改显示。

---

## 3. ★ 硬上限：撞了要换方案，不是改数字

| 上限 | 数值 | 跨哪几层 | 撞了怎么办 |
| --- | --- | --- | --- |
| 每条长度 | 约两行卡片宽度 | 数据 → 展示：`Source/ui/Facts.h:39`、`Source/ui/StartupCard.cpp:240` | 超长**裁尾、不缩字**。要显示长文，改的是文案本身（拆句 / 缩短），或改造 ADR-3 的绘制策略——不是把字号调小 |

**★ 一行到底装多少（2026-12-08 实测，别再按 668 px 算）**：facts 区逻辑宽 668 px、
字号 13 px、字体 Microsoft YaHei，但 **PIL(msyh 13px) 量到 890 px 左右的文字才刚好换行** ——
PIL 与 JUCE 的 DirectWrite 路径在同一字体上差约 25%，卡片的 `paint` 又跑在 UI 缩放里。实测锚点：

| PIL 量宽 | 屏幕行数 | 例子 |
| --- | --- | --- |
| 823 px | 1 行 | zv 产品条「MPE…范围可以在 1 到 96 之间调」 |
| 913 px | 2 行，但第二行只剩「挑错。」两个字（孤行） | Standalone 不自动开 MIDI |
| 1088 px | 2 行，第二行约 1/4 | 852 控制项 |
| 1225 px | 2 行，第二行约 40% | Bobo/Pip 文件夹 |
| 1326 px | 2 行，第二行约 50% | 852 控制项加长版 |

⇒ **安全区间 1150–1350**；1000–1150 偏薄（第二行 <25%），890–1000 是孤行高发区，别停在这里。

**英文是另一套账（2026-12-08 实测）**：旧版使用 MiSans 时，一行约 105 字符 / 雅黑 700 px，
两行上限约 **1330 px**。275 字符（雅黑 1745）实测折成 **3 行**并被裁尾；220 字符（1353）
贴着上限，词边界一换就可能越界。这是旧版的参考区间 **1180–1300**。改用 Lato 后请复核启动页实际折行。别把中文的 890 套到英文上。
量法：`.probe/_measure_facts.py`（PIL + msyh 13px，668 px 折行 —— 它报的 `L2` 是**乐观**的，
真实一行能装到 890，所以要按上表把目标抬到 1150+ 才算数）。
| 卡片尺寸 | 720×344，固定 | 展示：`Source/ui/StartupCard.cpp:11` | 这是整页不是气泡，内容长短不能改变卡片高度和 CONTINUE 位置。要更多空间先改布局常量，连带验 §4 |
| 字号 | 最大 16px（`kFontDisplay`） | 展示：`Source/ui/ErraSynthTheme.h:535` | 卡片不应自造比全应用更大的字号；用现有阶梯 |
| 弹卡次数 | 每次宿主进程一次 | 载体：`Source/ui/ErraSynthEditor.cpp:7106` | 想每开窗口都看冷知识，改的是载体的进程级判定，不是 facts；注意与「关掉再开不烦人」的取舍 |
| 读盘时机 | 每次卡片 `begin()` 一次 | 数据：`Source/ui/Facts.h:91` | 不缓存是故意的；但进程内只弹一次，所以**改文件要在下次启动的新进程里才看得到** |

---

## 4. 验收：一条命令 + 期望值 + 为什么

### 4.1 内容改动的验收（不重编也要跑）

```
python tools/errasynth_startup_probe.py --out <截图目录>
```

期望：标准输出末尾 5 行判定，分别是 `uptodate / newer / failed / off / settings`，每行以 `ok` 结尾，`MISMATCH` 出现 **0** 次。
`card_present` 的 delta 应显著 > 60（有卡的三态）或 ≈ 0（`off` / `settings` 两态）——判据在 `tools/errasynth_startup_probe.py:256`。

**为什么要这五场**：冷知识长在启动卡片上，卡片不弹 = 冷知识没被验证。五场覆盖「卡片在/不在」的所有入口（新装、有关卡开关、有覆盖层），漏一场就可能做出「内容对了但用户看不到」的改动。

**内容本身目前没有自动判据**——探针只验「卡片在不在」和「状态行的颜色」，不 OCR 那一句冷知识。要验某一条的排版（有没有裁尾），靠 `ViewImage` 看 `splash_uptodate.png`（卡片上那条是随机挑的，多跑几次或临时把 `facts.txt` 只留一条来决定性验收）。见 §8。

### 4.2 改了源码（内置表 / 展示）的验收

```
powershell -File scripts/build-line.ps1 -BuildTree <构建树> -Target ErraSynth_Standalone -Log <日志名>
tail -1 <日志名>          # 期望：exit=0
grep -c "error C" <日志名>  # 期望：0
```

然后按 §4.1 重跑探针（把 `LIVE_EXE` 指到刚编出的 Standalone exe）。`StartupCard.cpp` 在 `CMakeLists.txt:156`，改它一定进二进制。

### 4.3 决定性地验收某一条

把临时设置目录里的 `facts.txt` 只留一条，然后跑一次，截图里就是那一条。**注意探针会覆盖
`ERRA_SYNTH_SETTINGS_DIR`**（`tools/errasynth_startup_probe.py:203` 的 `env_for` 无条件重设），
直接在命令行前缀里设是无效的；要绕过它，直接调探针的 `run()` 并自带环境变量：

```python
import sys, os
sys.path.insert(0, 'tools')
import errasynth_startup_probe as p
env = dict(os.environ)
env['ERRA_SYNTH_SETTINGS_DIR'] = r'<临时目录>'   # 里面放只含一条的 facts.txt
img, w, h = p.run(p.EXE, env, shot=r'<截图路径>')
```

`p.EXE` 取自 `LIVE_EXE`；`card_present(img)` 应显著 > 60。

探针不碰用户自己的偏好（`tools/errasynth_startup_probe.py:200` 为每个场景建独立目录），所以这样做是安全的。

---

## 5. 术语表（和代码注释用词一致）

| 词 | 含义 |
| --- | --- |
| fact / 冷知识 | 一句话的产品事实，外挂 `facts.txt` 的一条；不是 patch/preset 数据 |
| product fact / 产品事实 | 对当前构建成立的事实（16 条）；**每条以「在 ErraSynth 里，」开口**（英文 `In ErraSynth,`），因为卡片没有分类标题，句子必须自己交代主语；数字对着源码验 |
| industry fact / 业界趣闻 | 更大的音乐软件世界的史实（12 条）；入库前逐条联网核实，来源见 §8.3 |
| science fact / 科普事实 | 音频与 DSP 的通用知识（34 条）：奈奎斯特与混叠、分贝与三把 dB 尺、量化与抖动、滤波器斜率/共振/线性相位、相位调制、波表与插值、谐波配比、PWM 与环形调制、等响与掩蔽、梳状与 RT60、FFT 分辨率与缓冲延迟、平均律。不属于任何一家公司，对任何合成器都成立 |
| built-in / 内置表 | `builtIn()` 的 78 条兜底，只在文件从未写入时出现 |
| seed / 播种 | `ensureFile()` 首次写文件；从不覆盖已存在的文件 |
| pick / 挑词 | `pickIndex()` 取随机下标；卡片按下标取文本并显示 `下标+1 / 条数` |
| DID YOU KNOW | 冷知识区的标题（`Source/ui/StartupCard.cpp:253`），中文语境为「冷知识」，无编号 |
| startup card / 启动卡片 | 承载冷知识的覆盖层，一次/进程；开关名 `startupCard` |
| overlay / 覆盖层 | SETTINGS 等全窗口面板；已打开时启动卡片让路 |

---

## 6. ADR：看起来能改、其实不该改的决定

**ADR-1　冷知识是外挂文本，不编进资源。**
背景：它是编辑内容，按自己的节奏变，改它的人不该需要编译器（`Source/ui/Facts.h:6`）。
决策：`facts.txt` 与 `settings.json` 同目录；内置表只是兜底。
理由：一句话的更新不应触发重编 / 重装。
后果：改内容不重编；改内置表要重编；两者可能不一致——见 §8。

**ADR-2　首次自动播种，而不是留空文件。**
背景：「有个文件在某个地方」不等于「你能编辑它」（`Source/ui/Facts.h:15`）。
决策：文件不存在时写入内置表 + 两行说明（`Source/ui/Facts.h:126`）。
后果：删掉文件会重新播种；用户要删某条，必须删那一行而不是删文件。

**ADR-3　正文裁尾，不缩字。**
背景：`drawFittedText` 会把长文缩到 9px，卡片看起来是坏的而不是满的（`Source/ui/StartupCard.cpp:268`）。
决策：`TextLayout` 按词换行、字号固定、超出裁掉尾部（`Source/ui/StartupCard.cpp:277`）。
后果：每条要控制在约两行内；长内容的正确解法是改文案，不是改字号。

**ADR-4　不显示编号（2026-12-08 起）。**
背景：早期版本在标题右侧显示 `NN / NN`，想让读者能说「第 9 条不对」。实际用起来 erra 决定去掉：数字对读者没有价值，还和标题抢同一行。
决策：只画左侧标题（`Source/ui/StartupCard.cpp:253`）；条数不进 UI。`factIndex_` 保留，但只用于从 `lines` 取 `fact_`。
后果：增删条目不再有「分母」这回事；挑到哪条只体现在正文本身。

**ADR-5　一次/进程，不是一次/编辑器。**
背景：宿主恢复 6 个实例会创建 6 个编辑器，6 张卡片是关不掉的闪屏（`Source/ui/StartupCard.h:25`）。
决策：进程级静态标志（`Source/ui/ErraSynthEditor.cpp:7106`）。
后果：关窗重开不再弹；改 `facts.txt` 要下次启动才生效。

---

## 7. 地雷

| 现象 | 后果 | 防法 |
| --- | --- | --- |
| 用户删掉整个 `facts.txt` | 重新播种回内置 78 条，用户自定义全丢 | 文档里只教「删那一行」；不要建议删文件 |
| 一条写得超过两行 | 尾部被裁，用户看不到完整意思 | 写完用 §4.3 单条验收看一眼 |
| 行首加 `//` 或留行内注释 | `load()` 只认 `#` 和空行（`Source/ui/Facts.h:105`），`//` 会当成正文显示 | 注释只用 `#` 开头 |
| 改了内置表但用户机器有 `facts.txt` | 用户看不到任何变化，以为没生效 | 分清「对用户生效」改文件、「对新机器生效」改 `builtIn()` |
| 设了 `ERRA_SYNTH_SPLASH=0` 或有覆盖层打开 | 卡片不弹，冷知识也不显示 | 验收前清掉该环境变量、关掉 SETTINGS（`Source/ui/ErraSynthEditor.cpp:7112`） |
| 用合成鼠标去点卡片验交互 | JUCE 不吃合成鼠标；探针一律用环境变量 + 像素，不用点击 | 见 `tools/errasynth_startup_probe.py:1` 文件头 |
| 把探针截图判据换成 OCR | 引入字体/缩放不确定性，五场判定会飘 | 保留 `card_present()` 的亮度判据（`tools/errasynth_startup_probe.py:162`） |
| 切了语言没反应 | 卡片一进程读一次，切换要下次启动才生效 | ADR-5；SETTINGS 开关的 tooltip 里写明了 |
| 种子文件是乱码 | 2026-12-07 前的构建播种的 zh 文件带 Latin-1 双重编码 | `ensureFile()` 自愈：检出双重编码签名（U+0080..00FF 一片且无 ≥U+2E80 的字）就原位重播种；ADR-2 的例外，只针对这种我们自己的缺陷产物 |
| 中文显示成方块（豆腐块） | UI 字体是拉丁子集，依赖系统回退 | 验收截图确认；若真出现，先查系统字体再看 `Source/ui/UiFont.h:45` |
| 引用本仓库文件时写成绝对路径 | 仓库正在做开源清理，本机路径不能入库 | 一律用仓库相对路径 `Source/ui/...:行` |

---

## 8. 已知未决（不许藏）

1. ~~**冷知识内容待补**~~ **已定稿并三次扩充**：内置 78 条 = 16 产品事实 + 12 业界趣闻 + 34 音频/DSP 科普 + 16 DAW 机制（2026-12-06 首版 25 条；2026-12-08 erra 定「业界加量、加 DSP 科普、产品事实去 AI 味并加主语限定」；同日再定「科普再来 20 条、每条都写详细些」）。产品事实的数字对源码验证；业界趣闻来源见 §8.3；科普事实是教科书级物理，不查厂商源但要能被教科书复核。**查无来源未入库**：Ableton 1999 年拿德国政府创业补助「数万/数十万欧元」（erra 原例，两轮搜索无出处）。
   **产品事实的写法（2026-12-08 定）**：每条以「在 ErraSynth 里，」开口；句子平铺直叙，不写金句、不用破折号转折、不加「故意/才/就是」这类评价，读完只留下数字与行为。旧版「分成两张卡片是故意的」这类句子算反面教材。
2. ~~**两套内容可能不一致**~~ **决定（2026-12-06）：接受「老用户保持原样」**——改内置表不会更新已播种的 `facts.txt`（ADR-2 从不覆盖），不做一次性迁移。理由：迁移 = 覆盖用户编辑过的文件，违反 ADR-2 的初衷；且内容改动走 §1.1 的用户文件即可自查。
   **一次手工对齐的先例（2026-12-08）**：本机英文池还停在 12-06 首次播种的 10 条旧文案（比内置少 15 条），经 erra 明确同意后把旧文件改名为 `facts.txt.bak-<HHMM>`、由 `ensureFile()` 重新播种成 42 条（12-08 晚再扩到 62 条，同一手法再来一次）。**这不算改 ADR-2**：默认仍是不覆盖，重播种只在 erra 点名时手工做，且必须先备份、不要静默删用户文件。
3. **业界趣闻来源清单**（2026-12-06 核实，改这些条目前先重查）：

| 条目 | 来源 |
| --- | --- |
| Image-Line FY2025 财报 | 比利时官方年报（2026-01-15 申报）：收入 €46,715,636、净利 €30,440,968、平均 5.0 FTE（databakkes.be / busibee.be，企业号 BE0452440860） |
| Omnivocal / VX-β | vocaloid.com 官方：VX-β 随 VOCALOID6 Editor 免费附赠、VST3、实时合成；Cubase 15 内置 Omnivocal beta（2025-11 发布）；vi-control.net：Yamaha Vocaloid 技术重塑 |
| Ableton Sans / Futura PT | lettersfromsweden.se（字体厂）：专有字体、Push 2 首发、2017 随 Live 10 进软件；ableton.com 字体栈实测 futura-pt 唯一家族 |
| Ableton 拒绝投资 | musictech.com Behles 采访：2021 拒 Diplo / Scooter Braun / Joshua Kushner，Diplo 称 "very anarchic and punk" |
| Auto-Tune 出身 | antarestech.com/about、aapg.org、Washington Post：Hildebrand 在石油行业做地震数据处理近 20 年，1997 发布 |
| FruityLoops 改名 | MusicRadar + Image-Line 官方博客：2003 Kellogg's（Froot Loops）商标挑战后改名 |
| Bitwig 创立 | bitwig.com/about + Wikipedia：2009 柏林、四位前 Ableton 员工、1.0 于 2014-03-26；2022 与 u-he 共推 CLAP |
| FM 合成 / 斯坦福专利 | yamaha.com 官网（2026-02-01 Chowning 获技术格莱美公告）：1975 独家授权、DX7 1983；版税超 $20m、出自音乐系 |
| MIDI 首次演示 | sequential.com 官方 + midi.org：1983-01 NAMM Prophet 600 ↔ Jupiter-6；2013 两位发明人同获技术格莱美 |
| VST 1996 / 1999 | Wikipedia「Virtual Studio Technology」+ 科普中国同条：1996 规范与 SDK 随 Cubase 3.02 首发（首批只有四个效果插件）；1999 年 VST 2.0 才加 MIDI 接收，第一个 VSTi 是 Steinberg Neon |
| Roland TR-808 | Wikipedia「Roland TR-808」+ Lexicon Magazine：1980 上市 1195 美元、约 1.2 万台、1983 停产（半导体停产不可再供）；二手一度低于 100 美元；被 Planet Rock / Sexual Healing 带进嘻哈 |
| Serum 2014 / Vital 2020 | musictech.com「Serum 2 vs Vital」+ xferrecords.com / vital.audio：Serum 2014（Steve Duda/Xfer）；Vital 2020 免费档给完整合成引擎；Serum 2 于 2025-03 重做为多引擎 |
| 插件格式三兄弟（12-08 深夜） | Steinberg 知识库（VST3 于 2008 年发布、随 Cubase 4.5/5 普及）；Apple 的 Mac OS X 10.2 发布记录（Core Audio / AU）；Pro Tools Expert + Avid 官方（AAX 2011 随 Pro Tools 10 取代 RTAS/TDM）。注意 AU 的年份有 2002 与 2003 两种写法，本池取 OS X 10.2（Jaguar）2002 年 8 月 |
| PDC 16383 采样 | Avid HDX 规格页与 Pro Tools Reference Guide：TDM 时代 4096，HDX 下 16383（96 kHz/192 kHz 分别为 32767/65534）。341 ms 是 16383/48000 的算术结果 |
| ASIO 1997 | Steinberg 官方「ASIO 20 年」与 Wikipedia「Audio Stream Input/Output」：1997 年随 Cubase VST 3.0 推出；Windows 之前走 MME/KMixer 属常识性描述 |
| EBU R128 与平台靶子 | EBU Tech 3341/3342（R128 于 2010 年定 -23 LUFS）；Spotify Loudness 文档（-14 LUFS）、YouTube 帮助页（-14）、Apple Music/Apple Digital Masters 文档（-16） |
| MIDI 时钟 24 ppqn | midi.org 规范（24 clocks per quarter note）+ Roland 的 DIN sync 资料：Sync24 由 Roland 在 1980 年前后确立，Korg 同期用 48；MIDI 继承 24。20.8 ms 是 60/120/24 的算术结果 |
| Sound Tools / Pro Tools | Avid 官方历史页与 Mix 杂志回顾：Sound Tools 1989-01-20 发布（两轨、单颗 Motorola 56001、两轨 $1,995 起）；Pro Tools 1991-06 首代四轨、$6,000 |
| Live 1.0 / Live 4 | Ableton 官方「20 年」回顾与 Wikipedia「Ableton Live」：1.0 于 2001-10-30 发布，无 MIDI；MIDI 与 VST 支持在 2004 年的 Live 4 |
| REAPER | Cockos 官方站与 Wikipedia「REAPER」：Justin Frankel（Winamp、Gnutella 作者）、Cockos 2004 成立、2005-12 首次公开发布；授权为 60 天全功能试用 |
| Ableton Link | Ableton 官方 Link 发布说明（2016，随 Live 9.6）与 ableton.com/link：无主时钟、共享拍点与相位、SDK 免费 |

**业界趣闻地雷**：带年份的数字（财报、销量、售价）写成历史陈述（"closed FY2025 with..."）就永真；不要写成现在时（"earns €46.7m a year"），否则两年后卡片就在说谎。
3. **冷知识正文无自动判据**：现有探针对「那句话」不 OCR、不校验裁尾（`tools/errasynth_startup_probe.py:1`）。要自动化，需新增一个「单条渲染 + 截图 + 人工/图像比对」的验收，目前靠 §4.3 + `ViewImage`。
4. **随机可重复性问题**：`juce::Random rng` 默认构造用系统随机播种（JUCE `Random::Random()` 调 `setSeedRandomly()`），所以每次启动挑哪条不固定。想做确定性验收只能靠 §4.3 的方法，而不是设种子。
5. **对外口径**：内置表里出现「852 controls」（`Source/ui/Facts.h:87`）。README 里的 772、`tools/errasynth.py` 的 ~770 是旧账，**不要**据此改这条；852 是当前运行期真值。

---

## 9. 交付清单（做完后按此自查）

- [ ] `facts.txt` / `facts.zh.txt` 定稿，每条 ≤ 两行、`#` 注释规范、无 `//`
- [ ] 产品事实每条以「在 ErraSynth 里，」开口（英文 `In ErraSynth,`），且没有金句式评论
- [ ] 语言验收：`factLanguage=zh` 时截图确认中文渲染正常（无豆腐块）
- [ ] 如需改种子：`Source/ui/Facts.h:82` 已更新
- [ ] 用 §4.3 单条验收看过排版（无裁尾；长句优先验，如 TR-808 那条）
- [ ] 用 §4.1 跑过五场探针，`MISMATCH` = 0
- [ ] 若改了源码：§4.2 重建 `exit=0`、`error C` = 0，再复跑探针
- [ ] 新增业界趣闻已进 §8.3 来源表；新增科普已能被教科书复核
- [ ] 按项目约定收尾：提交 → merge 进 main → 从 main 重建 → 推送

---

## 10. 可扩充的内容方向（2026-12-08 给 erra 的清单）

每条都写了「要什么证据」，照着找就能直接入库。**产品类**：数字必须能在源码或运行期复现，否则不入库。
**业界类**：先找得到公开源再写，写法按 §8.3 的「历史陈述」规则。**科普类**：教科书级即可，不编造具体数值。

### 10.1 产品事实（现有 16 条，还可扩到 ~25）
| 方向 | 提示 | 要什么证据 |
| --- | --- | --- |
| 调制矩阵的规模 | 多少条路由、多少源/目标 | `Engine`/`ModMatrix` 源码常量 + 运行期控制口列举 |
| 音色/预设数量 | 出厂预设、wavetable 数量 | `resources/` 实际文件计数 |
| 复音数与 voice stealing | 上限多少、怎么 steal | 引擎源码 |
| 过采样档位 | 有没有 2x/factory、在哪张卡片 | 源码 + 截图 |
| 控制口的能力边界 | 不信的参数名返回什么、有没有速率限制 | 控制口源码 |
| AI 页的实际模型 | 端点、可换模型、离线能不能用 | `UiSettings` + AI 页实现 |
| 键盘快捷键 | 一两条最常用的 | 编辑器 `keyPressed` |
| 撤销栈深度 | 多少步 | 源码常量 |
| 主题系统 | 内置几个主题、用户能不能加 | `ErraSynthTheme` |
| 录制/回放限制 | `recLimitSeconds` 等 | `UiSettings` 默认值 |

### 10.2 业界趣闻（现有 12 条，方向按「反差」挑最好用）
| 方向 | 例子（**未核实，入库前必须查源**） |
| --- | --- |
| 格式战争 | AAX/VST3 的授权变化；VST3 SDK 2011 起免费；CLAP 2022 另起一炉（已有 Bitwig 条提到 CLAP，可单列） |
| 硬件失败转经典 | TR-808 已入库；同型还有 TB-303（卖不动→acid）、Linn LM-1（太贵→停产） |
| 商标与改名 | FruityLoops 已入库；Logic 被 Apple 收购（2002）、Emagic 关 Windows 版 |
| 字体与视觉 | Ableton Sans 已入库；Bitwig/Reaper 的开源 UI 取向 |
| 定价与许可 | Serum 终身免费升级、Vital 免费档（已入库）；u-he 的「永不订阅」立场 |
| 学院出身 | 斯坦福 FM 已入库；IRCAM（Max/MSP）、MIT（Csound） |
| 标准组织 | MIDI 已入库；MIDI 2.0（2020）与 MPE 的关系 |
| 一个人的公司 | Xfer、Vital、Valhalla 这类「一人 + 长期更新」的样本 |

### 10.3 音频 / DSP 科普（现有 34 条，最容易扩，也最不容易过期）
**12-08 这一轮已用掉的方向**：采样率 44.1 的来历、FFT 分辨率、缓冲延迟、等响曲线、掩蔽、dBFS/LUFS/dB SPL、峰均比、相干与非相干叠加、白/粉/棕噪声、梳状滤波、RT60、线性相位与预振铃、插值阶数、谐波 vs 互调、对称波整形、傅里叶、PWM 占空比、环形调制、颤音 vs 震音、十二平均律。下表留着当**下一轮**的候选。

| 方向 | 一句话角度 |
| --- | --- |
| 采样与重建 | 零阶保持、插值阶数、Sinc 重建、抖动形状（TPDF / noise shaping） |
| 滤波器拓扑 | 状态变量 / 梯形 / Sallen-Key；模拟建模为什么怕自激 |
| 非线性与失真 | 波形整形、软削波、warp 的数学；为什么失真会产生新谐波 |
| 调制 | LFO 与 audio-rate 调制的界线；FM/PM/AM/RM 的频谱差别 |
| 时域效果 | 梳状滤波与延迟的关系；混响的 FDN；合唱为什么是「延迟 + 调制」 |
| 心理声学 | 等响曲线、掩蔽效应、临界带；为什么 20 Hz 以下听不见但能感觉到 |
| 电平与响度 | dBFS / LUFS / true peak；为什么「越响越好」有代价 |
| 钢琴与音高 | 平均律 vs 纯律；A4=440 的历史（1939 伦敦会议，**需查源**） |
| 波表 | 帧插值、mip-map 抗混叠、相位随机化的作用（已有两条，可继续细分） |
| 复音与声像 | unison detune 的相位关系；等功率声像 vs 线性声像 |

**入库纪律不变**：产品类不写评价、业界类不写没源的数字、科普类不写自己算不准的数。写完按 §4.3 验排版。

**12-08 晚补的一轮（长度统一）**：科普池前 14 条是老种子，原先 12 条只有一行、2 条是
「两字孤行」（dither 量宽 669 px、过采样 681 px，第二个行首只放得下 1–2 个字）——卡片
`paint` 里 `layout.draw` 是顶对齐，一行条下方直接空约 50 px，同一张卡上短条看着像没写完。
这 14 条已按新 20 条的力度补上「机制 / 代价 / 怎么用」的后半句，中文落点 1014–1234 px、
英文 1109–1299 px（用微软雅黑 13 px 量 668 px 行宽，偏保守；当时英文使用 MiSans，字宽较窄）。
现池 **78 条全部两行**：产品 16、业界 12、科普 34、DAW 16。中文 1014–1335 px、英文 1020–1305 px。
产品 16 条在 22:15 按 erra 的要求加长——加的是「为什么 / 怎么用」，不是评价，语气仍是陈述句；
业界那条 VST 历史也补了半句。

### 10.4 DAW 机制（12-08 深夜新增 16 条，科普池 34 → 50）
DAW 方向此前是空白：老池讲的是声学和 DSP，几乎不碰「插件怎么装进宿主、延迟怎么补、
导出为什么快」。这 16 条补的是这一层，全部有外部来源或纯算术支撑（§8.3 已补）：

| 组 | 条数 | 内容 |
| --- | --- | --- |
| 格式与驱动 | 4 | VST3 2008 / AU 2002 / AAX 2011；PDC 16383 采样；ASIO 1997；32-bit float 为什么不过载 |
| 采样率与响度 | 3 | 44.1↔48 = 160:147；R128 -23 与平台 -14/-16；真峰值与 -1 dBTP |
| 时间与导出 | 4 | MIDI 时钟 24 ppqn（继承 DIN sync）；离线渲染；自动化块精度 5.3 ms；量化/三连音/swing |
| 宿主行为 | 1 | 插件扫描为什么要独立进程 |
| 历史 | 4 | Sound Tools 1989 / Pro Tools 1991；Live 1.0 没有 MIDI；REAPER 与 Winamp 同一作者；Link 无主时钟 |

落点：中文 1151–1326 px、英文 1184–1293 px。上游候选另有几个方向没进池（插件授权与 iLok、
Ableton 创业补助、Pro Tools 与 EuCon），原因是没有可复核出处或与已有条目重复。

### 10.5 中文语气：什么算「AI 味」（12-08 深夜 erra 提的第三次）
前几轮的科普条目读起来像机器写的，问题不在用词，在**句子的排列方式**。三条可复用的判据，
新写条目先自查：

1. **别每条都用「不是 A，是 B」开口**。一轮 16 条里有 6 条是这个骨架（「不是厂商偷懒」
   「不是新定的」「这不是免费的」「不是每毫秒都在改参数」），连读就是模板。改成从现象、
   数字或年代直接切入，偶尔留一条对偶反而有力。
2. **别用「这叫 X」给每个概念命名**。「这叫延迟补偿」「这叫真峰值」——科普该讲现象，
   名字是顺带给的。名字一多，读起来像词条搬运。
3. **别每条都以一句金句收尾**。16 条全用「所以…才是…」「…不是错觉」收束，节奏就死了。
   让句子在事实处自然停下，或者用一句口语（「先查路径，多半不是插件本身的事」）收。

同时保住信息量：改语气只动**句式和语序**，数字、年份、因果一律不动——这一轮 16 条的数字
一个没改（16:147、16383、341 ms、20.8 ms、5.3 ms、66.7%、54–58% 全部照原）。
