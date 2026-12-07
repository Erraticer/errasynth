# 冷知识（DID YOU KNOW）写作与维护手册

这份文件是给「专门做冷知识」的任务读的交接文档。**主角是那一句话的内容**——它从哪来、怎么改、显示时有什么限制、怎么证明改对了。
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

改内容只碰一个文本文件；改机制才碰源码。**内置 25 条已定稿**（16 产品事实 + 9 业界趣闻）——见 §8。

## 0.1 语言（2026-12-06 起）

SETTINGS 里 `FACTS 中文` 开关决定冷知识读哪个池：关 = 英文池 `facts.txt`，开 = 中文池
`facts.zh.txt`（键 `factLanguage`，`Source/ui/UiSettings.h`）。两个池结构相同：内置 25 条 +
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
| 内置兜底表（25 条 ×2 语言） | `Source/ui/Facts.h` | `builtIn(lang)`；只有对应语言文件不存在时才用；中文池是英文池的忠实改写，非逐字翻译 |
| 读盘（不缓存） | `Source/ui/Facts.h` | `load(lang)`：去注释、去空行；文件空则回退该语言的 `builtIn(lang)` |
| 首次播种 | `Source/ui/Facts.h` | `ensureFile()`：两个语言文件不存在时各写一份内置表 + 说明头，**从不覆盖** |
| 随机挑一条 + 取下标 | `Source/ui/Facts.h` | `pickIndex()`；`pick()` 没有调用者，别以为改它就能改显示 |
| 语言键 | `Source/ui/UiSettings.h` | `factLanguage`（"en"/"zh"，默认 zh，2026-12-06 erra 定）；SETTINGS 绑定 `factsChinese_`（`Source/ui/ErraSynthEditor.cpp`） |

### 1.2 展示层（卡片怎么把它画出来）

| 东西 | 位置 | 说明 |
| --- | --- | --- |
| 卡片组件 | `Source/ui/StartupCard.h:50` | `osui::StartupCard`，成员 `fact_` / `factIndex_` / `factCount_` 在 `Source/ui/StartupCard.h:86` |
| 挑词时机 | `Source/ui/StartupCard.cpp:50` | `begin()`：`ensureFile` → `load` → `pickIndex`（第 58-63 行），卡片显示时调一次 |
| 布局分区 | `Source/ui/StartupCard.cpp:114` | `resized()`：`factTitleArea_` 第 145 行、`factArea_` 第 147 行 |
| 标题与编号绘制 | `Source/ui/StartupCard.cpp:219` | `DID YOU KNOW` + 右侧 `NN / NN` 计数（第 228-235 行） |
| 正文绘制 | `Source/ui/StartupCard.cpp:238` | `TextLayout` 按词换行，字号固定（`kFontEmphasis`），**裁尾不缩字** |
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
| 改默认种子（对新机器生效） | `Source/ui/Facts.h:45`（`builtIn()` 数组） | 中 | 数据 | 改字符串；编号分母是实际条数（ADR-4）；**要重编** |
| 改挑选规则（不再纯随机 / 按分类 / 不重复） | `Source/ui/Facts.h:83`（`pickIndex`）、调用处 `Source/ui/StartupCard.cpp:61` | 中 | 数据+展示 | 下标从 `pickIndex` 出；改它需要同时看 `factIndex_` / `factCount_` |
| 加编号 / 改编号样式 | `Source/ui/StartupCard.cpp:228` | 中 | 展示 | 现在左标题 `DID YOU KNOW`、右 `NN / NN`，同一矩形两侧 |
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
| 卡片尺寸 | 720×344，固定 | 展示：`Source/ui/StartupCard.cpp:11` | 这是整页不是气泡，内容长短不能改变卡片高度和 CONTINUE 位置。要更多空间先改布局常量，连带验 §4 |
| 字号 | 最大 16px（`kFontDisplay`） | 展示：`Source/ui/ErraSynthTheme.h:535` | 卡片不应自造比全应用更大的字号；用现有阶梯 |
| 编号分母 | 实际读到的条数 | 数据 → 展示：`Source/ui/StartupCard.cpp:62`、`Source/ui/StartupCard.cpp:231` | 内置 25 条，但用户文件可能更多 / 更少；`NN / NN` 会跟着变，别把 16 写死在 UI |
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

**内容本身目前没有自动判据**——探针只验「卡片在不在」和「状态行的颜色」，不 OCR 那一句冷知识。要验某一条的排版（有没有裁尾、编号对不对），靠 `ViewImage` 看 `splash_uptodate.png`（卡片上那条是随机挑的，多跑几次或临时把 `facts.txt` 只留一条来决定性验收）。见 §8。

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
| product fact / 产品事实 | 对当前构建成立的事实（16 条）；每条数字对着源码或 `docs/product_facts.json` |
| industry fact / 业界趣闻 | 更大的音乐软件世界的史实（9 条）；入库前逐条联网核实，来源见 §8.3 |
| built-in / 内置表 | `builtIn()` 的 25 条兜底，只在文件从未写入时出现 |
| seed / 播种 | `ensureFile()` 首次写文件；从不覆盖已存在的文件 |
| pick / 挑词 | `pickIndex()` 取随机下标；卡片按下标取文本并显示 `下标+1 / 条数` |
| DID YOU KNOW | 冷知识区的标题（`Source/ui/StartupCard.cpp:224`），右侧是编号 |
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
背景：`drawFittedText` 会把长文缩到 9px，卡片看起来是坏的而不是满的（`Source/ui/StartupCard.cpp:240`）。
决策：`TextLayout` 按词换行、字号固定、超出裁掉尾部（`Source/ui/StartupCard.cpp:250`）。
后果：每条要控制在约两行内；长内容的正确解法是改文案，不是改字号。

**ADR-4　编号 `NN / NN`。**
背景：单看一条像随机句子，有了序号读者才能说「第 9 条不对」（`Source/ui/Facts.h:80`）。
决策：显示 `factIndex_+1 / 总数`（`Source/ui/StartupCard.cpp:230`）。
后果：分母是实际条数，不是常数 16；增删条目编号会变。

**ADR-5　一次/进程，不是一次/编辑器。**
背景：宿主恢复 6 个实例会创建 6 个编辑器，6 张卡片是关不掉的闪屏（`Source/ui/StartupCard.h:25`）。
决策：进程级静态标志（`Source/ui/ErraSynthEditor.cpp:7106`）。
后果：关窗重开不再弹；改 `facts.txt` 要下次启动才生效。

---

## 7. 地雷

| 现象 | 后果 | 防法 |
| --- | --- | --- |
| 用户删掉整个 `facts.txt` | 重新播种回内置 25 条，用户自定义全丢 | 文档里只教「删那一行」；不要建议删文件 |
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

1. ~~**冷知识内容待补**~~ **已定稿并扩充（2026-12-06）**：内置 25 条 = 16 条产品事实 + 9 条业界趣闻（erra 定方向：混合池；业界趣闻逐条联网核实）。产品事实的数字对源码验证（见前次定稿记录）；业界趣闻来源见 §8.3。**查无来源未入库**：Ableton 1999 年拿德国政府创业补助「数万/数十万欧元」（erra 原例，两轮搜索无出处）。
2. ~~**两套内容可能不一致**~~ **决定（2026-12-06）：接受「老用户保持原样」**——改内置表不会更新已播种的 `facts.txt`（ADR-2 从不覆盖），不做一次性迁移。理由：迁移 = 覆盖用户编辑过的文件，违反 ADR-2 的初衷；且内容改动走 §1.1 的用户文件即可自查。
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

**业界趣闻地雷**：带年份的数字（财报、销量、售价）写成历史陈述（"closed FY2025 with..."）就永真；不要写成现在时（"earns €46.7m a year"），否则两年后卡片就在说谎。
3. **冷知识正文无自动判据**：现有探针对「那句话」不 OCR、不校验裁尾与编号（`tools/errasynth_startup_probe.py:1`）。要自动化，需新增一个「单条渲染 + 截图 + 人工/图像比对」的验收，目前靠 §4.3 + `ViewImage`。
4. **随机可重复性问题**：`juce::Random rng` 默认构造用系统随机播种（JUCE `Random::Random()` 调 `setSeedRandomly()`），所以每次启动挑哪条不固定。想做确定性验收只能靠 §4.3 的方法，而不是设种子。
5. **对外口径**：内置表里出现「852 controls」（`Source/ui/Facts.h:45`）。README 里的 772、`tools/errasynth.py` 的 ~770 是旧账，**不要**据此改这条；852 是当前运行期真值。

---

## 9. 交付清单（做完后按此自查）

- [ ] `facts.txt` / `facts.zh.txt` 定稿，每条 ≤ 两行、`#` 注释规范、无 `//`
- [ ] 语言验收：`factLanguage=zh` 时截图确认中文渲染正常（无豆腐块）、编号分母正确
- [ ] 如需改种子：`Source/ui/Facts.h:45` 已更新，编号分母正确
- [ ] 用 §4.3 单条验收看过排版（无裁尾、编号正确）
- [ ] 用 §4.1 跑过五场探针，`MISMATCH` = 0
- [ ] 若改了源码：§4.2 重建 `exit=0`、`error C` = 0，再复跑探针
- [ ] 按项目约定收尾：提交 → merge 进 main → 从 main 重建 → 推送
