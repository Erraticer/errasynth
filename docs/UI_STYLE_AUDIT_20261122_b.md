# UI 样式评估 第二轮 —— 亮色定为主 + 字体/文字层

> 续 `docs/UI_STYLE_AUDIT_20261122.md`（下称"第一轮"）。那一份是对十页的横向普查，
> 这一份做两件事：**把"亮色为主"当成已定事实重排优先级**，以及**补上第一轮没碰的字体层（D8）**。
> 评的仍是装机版 `b2633d0`（`D:/errasynth/INSTALLED.json`）。图沿用 `_zt_scratch/shots/a1_*`，
> 新增 `a1lato_*`（同一页换 Lato）与三张放大对比图。

---

## 0 结论（三行）

1. **"亮色为主"不是要改的决定，代码里已经是了** —— `UiSettings.h:952` 的初始值就是 `"NeuLight"`，`PluginProcessor.cpp:3795-3815` 在首次运行时把这份皮肤写成文件。暗色 `builtin` 只是"文件缺失"的兜底表。第一轮把它当成"默认值"来排工期，方向错了，现已更正（§1.1）。
2. **亮色主色下，可读性欠账比第一轮报的更严重**：令牌级算出的 2.18 只是下限，实际绘制时大量文字带 alpha，**控件标签 4.75 → 3.27、单位 4.75 → 2.99、音名 2.98 → 2.46**（§2）。所以 P1 不是"改一个 hex"，是"改一套 alpha 纪律"。
3. **字体系统本身做得好，用法有两处硬伤**：25 处代码在请求 6.0–8.5px 的字，全部被 `snapFontSize` 静默画成 9.0（标签/数值的层级塌成只剩颜色）；`TRANSCRIBE` 整页 + `MODULES` 一处共 **18 个文字落点绕过字体系统**，画的是 Arial（§3）。

---

## 1 前提变更：亮色为主

### 1.1 一处必须更正的事实

第一轮（以及 `PLAN §3`）把暗色 `builtin` 记成"默认值"。实际：

| 事实 | 证据 |
|---|---|
| 启动皮肤是 `NeuLight`（亮） | `UiSettings.h:952` `juce::String themeName_ { "NeuLight" };` |
| 首次运行会把 `NeuLight.erratheme` 落到皮肤目录 | `PluginProcessor.cpp:3791-3815` |
| 暗色只是"皮肤文件缺失"时的兜底表 | `PluginProcessor.cpp:3796-3802` 的注释："a default that can be absent is not a default" |

**所以"亮色为主"与代码现状一致，不需要迁移。** 第一轮 §7 第 1 条（"亮/暗哪个是主"）可以销掉；`PLAN §9` 第 4 条同理。

### 1.2 这对三项量化意味着什么

| 项 | 亮色（主） | 暗色（兜底） | 处理 |
|---|---|---|---|
| 文字不达标 | **7 项** | 5 项 | 亮色全部进排期；暗色只保证"不是僵尸皮肤"（不崩、不糊），不做 4.5 预算 |
| 表面过弱 | **6 项** | 3 项 | 同上 |
| 强调色 34 槽 | 29 个 < 3.0 | 最低 1.62 | 亮色要重解 34 个值；暗色已有 1.62 的底，不必跟着改 |

一句话：**暗色皮肤的账可以整笔挂起，但挂起 ≠ 可以删**——它是缺文件时的兜底，删了就退化成 Arial + 平台默认色。

---

## 2 令牌级 → 实际绘制级

第一轮所有对比度都是**令牌对令牌**（`offText` × `pageBg`）。但真正画到屏上的大量文字是带 alpha 的。逐条复算（合成后再算 WCAG）：

| 实际画出来的组合 | 令牌值 | 带 alpha 后 | 差 |
|---|---|---|---|
| 控件数值（`headingText` / `fieldBg`） | 7.57 | 7.57 | — |
| 控件标签（`bodyText` × 0.80 / `fieldBg`） | **4.75（合格）** | **3.27（不合格）** | −1.48 |
| 数值单位（`bodyText` × 0.75 / `fieldBg`） | 4.75 | **2.99** | −1.76 |
| 堆叠式标签（`bodyText` × 0.85 / `cardBg`） | 5.76 | **4.15** | −1.61 |
| 空状态 / 说明（`offText` × 1.0 / `pageBg`） | 2.18 | 2.18 | — |
| 音名（`keyLabel` × 0.85 / `keyWhite`） | 2.98 | **2.46** | −0.52 |

**四条结论：**

1. `bodyText`（#556072）单独看是达标的（4.75），**但没有任何一处是纯 `bodyText` 画的**——全部 0.75/0.80/0.85。所以"正文合格"这个结论在屏上不成立。
2. **alpha 是隐式的"调淡"，且没有集中入口。** grep 到的 alpha 值至少四档（0.75 / 0.80 / 0.85 / 1.0），散落在各 paint() 里，改一处皮肤改不动它们。
3. 最讽刺的一条：`headingText`（数值）**不带 alpha**，7.57 达标；也就是说这套界面里"数字比标签清楚"不是设计，是 alpha 用完剩下的结果。
4. `style_probe.py` 目前只做令牌对，**这一层它看不见**。建议加一段 `[合成后对比度]`（要改 alpha 值就得先知道它们）。

---

## 3 D8 字体与文字层（第一轮没做的维度）

### 3.1 系统本身：三个做对的地方

先说清哪些不用动，省得下一轮又去重做。

| 做对的 | 证据 |
|---|---|
| **单一入口 + 表驱动**：家族由皮肤的 `style.font` 决定，不认的名字退回默认而不是退化成空 | `UiFont.h:88-115` |
| **高度补偿是量出来的，不是填表**：用 `Typeface::getMetrics().heightToPoints` 反解，以 Arial 1.1172 为参考；换家族不用重算算术 | `UiFont.h:157-179` |
| **CJK 走回退链**：MiSans Latin / Lato 都是 Latin 子集（23MB vs 10–19MB），中文交给 `setPreferredFallbackFamilies`（雅黑 UI → 雅黑 → 苹方 → Noto → 黑体），且写明"名字不是承重墙，只为了让 Windows 别用衬线答中文" | `UiFont.h:40-47, 196-206` |

另有一条合规事实：MiSans 非 OFL，要求"软件里必须写明使用了 MiSans"，代码用 `notice` 字段 + Diagnostics 页承担了这半句（`UiFont.h:99-104`）。这条别在重构时丢掉。

### 3.2 字号：259 处调用确实折进五档

| 入口 | 调用数 | 说明 |
|---|---|---|
| `labelFont(size)` | **198** | 普通文字，内部 `snapFontSize` |
| `valueFont(size)` | **61** | 加粗数字（MiSans **Heavy**） |
| `uifont::font(size)` | 40 | 直传，不 snap（多数传的已是档位常量，无害） |
| 原始 `juce::Font/FontOptions` | 22 | **18 处是漏的**，见 §3.4 |

请求的字号分布（labelFont 实参）折叠后：`9.0 ← 8.0/8.5/9.0/9.5`、`10.0 ← 10.0/10.5`、`11.5 ← 11.0/11.5`、`13.0 ← 12.0/12.5`、`16.0 ← 15/16`。**五档成立**，`PLAN §8.1` 在这一层是对的。

但要补一句它没说的：**最常用的一档就是最小的那一档**。折进 9.0 的请求有 60 处，占 labelFont 的 30%，而 9.0 是全项目字号下限。也就是说这个界面的主力文字尺寸 = 下限尺寸，没有余量可退。

### 3.3 ★ 25 处请求小于 9px，全部被静默画成 9.0

`snapFontSize` 的返回值最小是 `kFontTiny = 9.0`（`ErraSynthTheme.h:505-512`）。而代码里有 25 处在请求更小的字：

```
6.0f × 2    6.5f × 4    7.0f × 2    7.5f × 1    8.0f × 7    8.5f × 9
```

分布：`Visualisers.h` 16、`ControlCells.h` 7、`ModDock.h` 1、`UserModulesPage.h` 1。

**后果不是"字小了点"，是层级没了。** 取 `ControlCells.h:1056-1068` 这一处（最典型的数值 chip）：

```cpp
g.setFont (osui::labelFont (7.0f));    // 标签，想要 7px
g.drawText (labelText, labelPart, ...);
g.setFont (osui::labelFont (8.0f));    // 数值，想要 8px
g.drawText (value, valuePart, ...);
```

两个都在画成 **9.0**。放大 3 倍的 `a1_cardhead_zoom.png` 里可以直接看出来：`SEM` 和 `0` 字高相同，区别只剩颜色（3.27 vs 7.57）。**设计意图是"标签小、数值大"，实际是"标签淡、数值浓"。**

而紧挨着这段代码的注释还在按 7pt 算账：

> `"CEN" is 18px at 7pt and "-100" is 26px at 8.5pt bold, while inner is 50px`

那句测量是对的，但**被量的字体已经不是屏幕上的字体了**。5/12 : 7/12 这个分割是为 7pt 的标签解出来的，现在标签是 9pt（宽 28%），只能靠 `compactLabel_` 兜底。这类"测量算术依赖一个已被夹走的字号"的地方，在全项目 25 处里都存在同样风险。

**这不算 `PLAN §8.1` 说的"非问题"。** 它说"看到 8.5 / 12.5 不必报警，那是历史调用被夹过的结果"——对 12.5 成立（往上折一档），但对 <9 的一律是**往下请求、往上画**，方向反了，且差值到 50%。

修法有两条，选一条：
- **A（推荐）**：把下限放到 8.0，`snapFontSize` 加一档，25 处里 16 处（8.0/8.5）自然生效；6.0–7.5 的 9 处按 8.0 重排。
- **B**：保留 9.0 下限，把这 25 处全部改成 9.0，并把依赖小字号宽度的算术（`5/12`、`unitW`）重测一遍。

A 更省，但会让 8px 字出现在 0.75 缩放下（= 6px），要配合 §7 第 3 条一起定。

### 3.4 ★ 18 个文字落点绕过字体系统，画的是 Arial

| 文件 | 处数 | 具体 |
|---|---|---|
| `TranscribePage.cpp` | **17** | 全部是 `juce::Font (juce::FontOptions (11/12/13/14/16.0f))`，无家族、无 snap、无高度补偿 |
| `UserModulesPage.h:2652` | 1 | `juce::Font (juce::FontOptions (9.5f))` |

`UiFont.h` 头部历史写着"Until 2026-10-17 每一条字符串都画在平台默认 sans 上……the first fix swept all of it through a single `font()` call"。**TRANSCRIBE 整页没被扫到。**

三个后果叠在一起：

1. 字族是 Arial（DirectWrite 的 `<Sans-Serif>`），和另外九页的 MiSans 不是同一个字。
2. 字号是 11 / 12 / 14，**三个都不在五档里**（snap 从没经过）。
3. 高度没做补偿。Arial 恰好是参考值 1.1172，所以这页的字**看起来是对的尺寸**——但只是因为它正好是参考字体，不是因为被修过。

有个反讽值得写下来：**十页里唯一有页面标题的是 `TRANSCRIBE`，唯一不认字体系统的也是它。** 第一轮的 §4.9 夸了这页的结构，这一轮得补一句：它的排版是另一个时代留下的。

`UserModulesPage.h:2652` 那一处更冤——MODULES 页是全项目空状态最糟的一页（§第一轮 4.5），它的某一行文字还画在 Arial 上。

### 3.5 字重：`valueFont` = MiSans **Heavy**

`UiFont.h:78-86` 写明选择：MiSans 的 Bold 是 630，比 OS 上通行的 700 轻一档，所以取 **Heavy（700）+ Regular（330）** 作两档。

笔画差 330 → 700 = **2.1 倍**。在 11.5px 上是好事（数值一眼跳出来）；在 9.0–10.0px 上就偏重：

| 落点 | 处数 | 判读 |
|---|---|---|
| `valueFont(9.0f/9.5f/10.0f)` | 14 | `ControlCells.h:1014/2111/2900`、`PianoRollPage.h:2362/2690/2740/3830`、`PianoRollParts.h:473/541/557`、`UserModulesPage.h:2817/2853` |

`PianoRollPage.h:2690,2740` 的 9.0 Heavy 是 ROLL 页网格里的音名/时值——那一页本来就只有 9px 可选，再上 2.1 倍笔画，等于把"小"和"重"叠在一起。建议：**9.0/9.5 档一律退回 Regular + `headingText`**，靠颜色而不是笔画拉开层级；Heavy 只留给 ≥11.5。

### 3.6 全大写 14 处，字距零控制

- `toUpperCase()` 14 处（`grep -roh`）。三段式 CHORUS/COMP/DELAY…、SEM/CEN/PHS/RND、GRID/SNAP/STAMP 全是。
- **字距（tracking）在整个主界面是 0**：`withExtraKerningFactor` 只出现在 `SkinDesigner.h` 五处（0.04–0.16）。主 UI 一处都没有。

全大写在小字号下本来就吃亏（没有 ascender/descender 的轮廓差异，全靠字间空隙分字），而这一套恰好不给空隙。放大图 `a1_cell_zoom.png` 里 `ATTACK` 六个大写字母在 9px 上已经靠字间自然留白撑着，再挤一点就会连成 `ATTACK` 一团。

**低成本修法**：给全大写的那 14 处统一加 `withExtraKerningFactor (0.06f)`（主界面 9px 一档），宽度多约 3–4%，`5/12 : 7/12` 的分割本来就还有 `compactLabel_` 兜底。

### 3.7 数字：比例宽度 + 位数会跳

两件事叠起来：

1. **没有等宽数字。** `AiPage.h:2270` 自己写了："It is drawn in the value face rather than a monospace one because **the theme has no monospace**"。MiSans Latin 默认是比例数字，`1` 比 `8` 窄。
2. **小数位随量级跳。** `ControlWidgets.h:145-158`：≥10000 取整、≥1000 零位、≥100 一位、≥1 两位、≥0.01 三位、≥0.0005 四位。

于是把一个旋钮从 `9.99` 拧到 `10.0`，字符串从 4 字变成 4 字但每个字宽度不同；从 `0.999` 到 `1.00` 则是**位数变化**。在一个 46px 的读数格里（`ControlWidgets.h:159` 的注释），这类跳动是连续的，而旋钮拖动时每帧都在重算。

这是合成器 UI 里最容易被忽略又最显廉价的一处。修法：给读数单独一个"等宽数字"的 Font（MiSans 有 tnum，或退到 `font.setHorizontalScale` 定宽），成本 O(1)。

### 3.8 行距只在 AI 页

`setLineSpacing` 全项目 3 处，全在 `AiPage.h`（4.0 / 2.0 / 2.0）。其余多行文字（`TranscribePage` 的三行说明、`ImportReportPanel`）用默认行距。

对 11.5px 正文，JUCE 默认约 1.2–1.35 倍行高（≈14–15px），而可读性舒适的区间是 1.4–1.5（≈17px）。AI 页 +4 之后是对的，其它地方偏挤。

### 3.9 键盘：12px 再横向压到 0.8

`NeuKeyboard.h:160-168`：

```cpp
const float fontHeight = juce::jmin (12.0f, getKeyWidth() * 0.9f);
auto font = juce::Font (osui::uifont::font (fontHeight));
font.setHorizontalScale (0.8f);
```

C2–C7 约 37 个白键铺满 1060px ⇒ 每键 ≈28px ⇒ `fontHeight` 取 12，再 ×0.8 横向压缩。**这是全项目唯一一处横向压缩字体**的地方，等于自己造了一个"窄体 MiSans"。

加上 0.85 的 alpha 和 `keyLabel` 本身 2.98 的对比度，音名实际是 **12px 高 × 0.8 宽 × 85% 不透明度 × 2.46:1**。这是整个界面上"最难读的一行字"，而它承担的是"这个键是哪个音"——弹奏时最需要扫一眼的信息。

### 3.10 两套字体的实测对比

用 `ERRA_SYNTH_FONT=lato` 拍同一页（`a1lato_osc_win1.png`），放大 3 倍叠在 `cmp_font_stack.png`：

| 观察 | 结论 |
|---|---|
| 上半（MiSans）与下半（Lato）的 `DELAY / ATTACK / HOLD` 大写高度基本齐平 | **高度补偿成立**，§3.1 那条"量出来而不是填表"是真的 |
| Lato 的字整体更窄，`ATTACK` 短一截 | 宽度不补。`UiFont.h:110-113` 自己记着"同一句 17 字说明，Lato 124px / MiSans 132px"，差 **6%**，与实测一致 |
| `500ms` 数值也对齐 | `valueFont` 走同一套补偿，无遗漏 |

含义：**换家族只影响宽度，不影响高度**。46px 定宽读数格在 Lato 下多 6% 余量、在 MiSans 下最紧——也就是说 **MiSans 是这两套里更接近溢出的那个**，而它是默认。

---

## 4 修正后的打分

| 维度 | 第一轮 | 这一轮 | 变化原因 |
|---|---|---|---|
| D1 可读性 | 不合格（7 项） | **不合格（更差）** | 令牌 7 项之外，2.1 的 §2 又找出 4 类"令牌合格、画出来不合格" |
| D2 表面层次 | 不合格（6 项） | 不合格 | 不变；亮色为主后从"待定"升为"必修" |
| D3 信息密度 | 不合格 | 不合格 | 不变 |
| D4 导航 | 不合格 | 不合格 | 不变 |
| D5 色彩负载 | 不合格 | 不合格 | 亮色为主后从"待定"升为"必修" |
| D6 跨页一致 | 不合格 | 不合格 | 字体层又添一条：18 处 Arial（§3.4） |
| D7 品牌 | 合格（主观） | 合格（主观） | 字体系统本身是加分项（§3.1） |
| **D8 字体与文字层** | 未评 | **不合格** | 3.3 / 3.4 / 3.5 / 3.6 / 3.7 五条均有量 |

---

## 5 亮色主色下的修法顺序

第一轮的 P1 说"改一个 hex"。看完 §2 得改成三层，顺序不能反：

| 顺 | 做什么 | 代价 | 为什么排这个位置 |
|---|---|---|---|
| **1** | **先定 alpha 纪律**：把 0.75/0.80/0.85 四档收成两档（例如"标签 1.0 + 更淡的色槽"代替"同色 + alpha"），并把 `offText` 压到 `#586376` | 中（要 grep 全部 `withAlpha`） | 不改这层，改任何 hex 都会被 alpha 稀释；`offText` 单独改只救 3/10 页 |
| **2** | **34 个强调色逐组解明度**（亮色为主，这已是必修） | 中 | 与 alpha 无关，可与 1 并行；`matrix`/`phaser` 顺便拆开 |
| **3** | **字体两处硬伤**：`snapFontSize` 放到 8.0（或 25 处改 9.0）+ `TranscribePage`/`UserModulesPage` 收进 `labelFont/valueFont` | 低 | 改动局部、无跨页风险，但**不做的话 §3.3 的层级塌陷会一直在**，而它正好落在最常用的数值 chip 上 |

`§3.5 / 3.6 / 3.7`（字重、字距、等宽数字）归第四批，它们只影响"精致度"，不影响"读不读得出"。

---

## 6 待拍板

1. **`snapFontSize` 下限：放到 8.0，还是把 25 处统一改成 9.0？**（§3.3 方案 A/B）选 A 要连带定 0.75 缩放还有没有必要。
2. **`offText` 压到 `#586376` 会不会把"次要"压没？** 这是 neumorphic 的核心手段。我的建议是同时把 `bodyText` 提亮一档，保住两级；但这需要你认可"锚点变了"。
3. **读数要不要上等宽数字？** 这是本轮唯一一条"不在 PLAN 任何文档管辖范围内"的发现，也是观感上最容易见效的一条，但它会动 `valueFont` 的公共入口。
4. **`TRANSCRIBE` 那 17 处要不要现在收编？** 收编后它的字号会全部变一档（11→11.5、12→13、14→13），页面视觉会跟着变——那页现在是"唯一结构正确"的一页，动它要谨慎。

---

## 附 复现命令

```bash
cd <repo>

# 字体落点普查
grep -roh "uifont::font" Source/ui/ | wc -l                        # 40（直传，不 snap）
grep -roh "labelFont\s*(" Source/ui/*.h Source/ui/*.cpp | wc -l    # 198
grep -roh "valueFont\s*(" Source/ui/*.h Source/ui/*.cpp | wc -l    # 61
grep -rc "\(label\|value\)Font\s*(\s*[0-8]\.[0-9]f" Source/ui/*.h Source/ui/*.cpp | grep -v ":0"
grep -rn "juce::FontOptions\s*(\|juce::Font\s*(" Source/ui/TranscribePage.cpp | wc -l   # 17

# 字距 / 大写 / 行距 / 等宽数字
grep -rn "withExtraKerningFactor\|setHorizontalScale" Source/ui/ | grep -v SkinDesigner
grep -roh "toUpperCase\s*(" Source/ui/ | wc -l                     # 14
grep -rn "setLineSpacing" Source/ui/                               # 3，全在 AiPage

# 换家族拍同一页（验证高度补偿）
ERRA_SYNTH_FONT=lato python _zt_scratch/shot_win.py --exe "D:/errasynth/ErraSynth.exe" --tag a1lato --page OSC

# 两张对比图
#   _zt_scratch/shots/a1_cell_zoom.png      控件单元 3×
#   _zt_scratch/shots/a1_cardhead_zoom.png  卡片头 + 数值 chip 3×
#   _zt_scratch/shots/cmp_font_stack.png    MiSans / Lato 同位置上下叠放
```

**这一轮的做法提醒**：`§2` 的 alpha 合成不是 `style_probe.py` 的输出，是照着 `withAlpha(0.75/0.80/0.85)` 的调用点逐条手算的（`over(fg,bg,a)` 后再算 WCAG）。要复现得先 grep 出 alpha 值——**工具目前不做这一层**，这也是本报告建议给探针加 `[合成后对比度]` 段的原因。
