# SETTINGS 页重设计 —— 任务指导文档

这份文档给**接手 SETTINGS 专线的 agent** 读。它回答三个问题：这一页现在是什么形状、哪些能动哪些钉死、怎么证明没撞坏。

它**不是已经拍板的方案**。erra 2026-11-13 的原话是「setting 界面感觉太丑了」，取向要他自己定（§8 列了必须答的五问）；本文只负责把诊断、约束和验收手段摆齐，让接手的人不必从零量一遍。

**为什么值得单独开一条线**：这一页是全 app 唯一「用一次就不再看」的界面，所以它的丑不会被日常使用磨掉，只会一直摆在那儿；同时它又是全 app 唯一把**十一段互不相干的内容**塞进一张 1020×652 卡片的界面——参数表、可视化、五个文件夹路径、两个 AI 开关、诊断导出。**结构问题**和**视觉问题**在这一页是同一个问题的两面，混在别的线里改，只会改到一半。

---

## 0 速览

| 问题 | 答案 | 细节 |
|---|---|---|
| 这是什么 | `SETTINGS` 按钮打开的**覆盖层**（不是 tab 页），一张 1020×652 的卡片盖住整个 body | §1.1 |
| 全部代码在哪 | 类声明 `Source/ui/ErraSynthEditor.h:474`，实现散在 `Source/ui/ErraSynthEditor.cpp:1735`–`:2815` 的十二个成员函数里（**不是连续一段**：`NotesOverlay` 的实现在 `:2105` 插在中间） | §1.1 |
| 屏上有几段内容 | **11 段**，只有前 8 段属于参数表，后 3 段（可视化 / 库 / 诊断）绕过了 tab strip | §1.3 |
| 空得有多厉害 | 第 1 页只用掉 **263 / 366 px**，第 2 页只用掉 **184 / 366 px**（**50% 是空的**） | §2.1 |
| 什么绝对不能动 | 卡片 1020×652 的几何、不许用桌面窗口、颜色只能走皮肤槽、`neu`/`flat` 两条路径都要成立、分区表 `kPageOfPanel` 与 tab 数必须同步、`bundleMode_` 复用同一张卡 | §3 |
| 怎么抓这一页的图 | `ERRA_SYNTH_SETUP=1` 起进程再抓客户区；**4 个分区现在截不全**，要先补一个 `ERRA_SYNTH_SETUP_TAB` | §6.1 |
| 最大的坑 | 底部的库/诊断是**通栏**，参数区只有 **654** 宽 —— 这两件事在同一张卡里不对称，是「丑」的结构来源 | §2.5 |

---

## 1 现状地图

### 1.1 一个类，两个文件，十二个函数

```
osui::SettingsOverlay                      (:474 声明, :1735 构造)
   ├─ ParamPage page_                      参数网格（自带 Viewport，可滚）
   │    └─ ParamPanel ×10                  VOICE / PORTAMENTO / WHEELS / GLOBAL /
   │                                       DISPLAY / ROUTING / OSC 1-3 ADV / MORE
   ├─ SubTabStrip setupTabs_               四个标签，只切 page_
   ├─ AnalysisScopeView scope_             ┐ 右列，两半
   ├─ AnalysisSpectrumView spectrum_       ┘
   ├─ 5 × (Label tag + TextEditor + Label verdict)      LIBRARY 的五行路径
   ├─ 2 × (ToggleButton + Label note)                   AI 的两个开关
   └─ DIAGNOSTICS：1 路径 + 2 按钮 + 1 行构建戳
```

| 东西 | 位置 |
|---|---|
| 类声明 / 成员 | `Source/ui/ErraSynthEditor.h:474`–`658` |
| 构造（所有子控件 + 接线） | `Source/ui/ErraSynthEditor.cpp:1735` |
| 六个面板的登记 | `Source/ui/ErraSynthEditor.cpp:1747`–`1754`，`setGridColumns (3)` |
| 四个 tab | `Source/ui/ErraSynthEditor.cpp:1769`–`1772` |
| 分区表 | `Source/ui/ErraSynthEditor.cpp:2081`–`2083`（`kPageOfPanel`） |
| `paint` / `resized` | `Source/ui/ErraSynthEditor.cpp:2419` / `:2457` |
| 挂载 + 每帧同步分析视图 | `Source/ui/ErraSynthEditor.cpp:5678`、`:6134`、`:6446` |
| 打开 / 关闭 | `Source/ui/ErraSynthEditor.cpp:6593` / `:6612` |
| 抓图开关 | `Source/ui/ErraSynthEditor.cpp:5178`–`5181`（`ERRA_SYNTH_SETUP`） |

**引用面极小**：全仓只有上面这几处引用 `SettingsOverlay`。⇒ 重画这一页**可以在类内部完成**，不必动编辑器接线。这是这条线能独立开的前提。

### 1.2 卡片几何：1020×652 是从 1060×701 里抠出来的

```cpp
// Source/ui/ErraSynthEditor.cpp:2460-2462
card_ = juce::Rectangle<int> (juce::jmin (1020, area.getWidth() - 40),
                              juce::jmin (area.getHeight() - 40, 652))
            .withCentre (area.getCentre());
```

`area` 是 `body_.getLocalBounds()`（`:6447`），而 `body_` 的逻辑尺寸**永远是 1060×701**。所以：

```
1020 = 1060 - 2×20      652 = 701 - 2×24.5
body  1020×652  reduced(14,10) → 992×632
  header            22
  gap                6
  ────────────────────────────────────────────────
  LIBRARY          154   (5×26 + 4×6 = 154)      ← 从底部
  gap                7
  DIAGNOSTICS       42   (24 + 14 + 4)
  gap                7
  ────────────────────────────────────────────────
  ANALYSIS         330   (= min(330, 992/3))      ← 从右侧
  gap                8
  ────────────────────────────────────────────────
  tab strip         22
  gap                6
  参数网格        654 × 366                      ← 剩下的全给它
```

⇒ **参数列 654 宽、分析列 330 宽，但底部两段是 992 通栏**。三条不同的宽度带叠在一张卡里，这是 §2.5 那条「不对称」的算术来源，不是感觉。

★ 652 这个数不是随便写的：`uiScaleThatFits()` 的上界判据是 `28 + 676·s ≤ 可用高度(DIP)`（见 `docs/AGENT_PITFALLS.md`），676 = 652 + 上下各 12 的余量。**改 652 就要重算这条**，否则 200% 档在 1080p 桌面上会被裁。

### 1.3 屏上的十一段内容

| # | 段 | 内容 | 所属分区 | 出处 |
|---|---|---|---|---|
| 1 | VOICE | VOICES(4) + TUNING(5) + STEREO(2) = 11 | 0 | `Source/ui/PanelLayouts.h:925` |
| 2 | PORTAMENTO | GLIDE(5) | 0 | `Source/ui/PanelLayouts.h:939` |
| 3 | WHEELS | pitch / mod = 2 | 0 | `Source/ui/PanelLayouts.h:953` |
| 4 | GLOBAL | OUTPUT(2) + SYSTEM(4) = 6 | 1 | `Source/ui/PanelLayouts.h:958` |
| 5 | DISPLAY | OSC 1-3 各一个平滑开关 | 1 | `Source/ui/PanelLayouts.h:91` |
| 6 | ROUTING | OSC 1-3 去向 + sample 去向 = 4 | 1 | `Source/ui/PanelLayouts.h:489` |
| 7 | OSC 1/2/3 ADV | `oscAdvancedLayout(i)`，每块约 10 个，顶层带 `osc_N_on` 开关 | 2 | `Source/ui/ErraSynthEditor.cpp:5709` |
| 8 | MORE | **16 个**兜底参数（12 多段压缩 + 4 个没被任何 layout 命名的滤波器参数） | 3 | `Source/ui/ErraSynthEditor.cpp:5718`–`5738` |
| 9 | ANALYSIS | scope + spectrum，读引擎自己的历史缓冲 | **不属于任何 tab** | `Source/ui/Visualisers.h` `AnalysisScopeView` / `AnalysisSpectrumView` |
| 10 | LIBRARY + AI | 5 条路径（VITAL / SERUM / SERUM2 / CONTENT / GEN）+ 2 个布尔（audition / deep think） | **不属于任何 tab** | `:1823`–`1896`，`:2517` |
| 11 | DIAGNOSTICS | 日志目录（只读可选）+ OPEN FOLDER + SAVE BUNDLE… + 构建戳一行 | **不属于任何 tab** | `:2525` |

### 1.4 四页分区表

```cpp
// Source/ui/ErraSynthEditor.cpp:2081-2083
static constexpr int kPageOfPanel[] = { 0, 0, 0,    // voice, portamento, wheels
                                        1, 1, 1,    // global, display, routing
                                        2, 2, 2,    // osc 1/2/3 advanced
                                        3 };        // the MORE catch-all
```

| 页 | tab 文字 | 面板 | 面板高度（代码自己量的，cw 210） | 页高 | **空余** |
|---|---|---|---|---|---|
| 0 | VOICE & GLIDE | VOICE / PORTAMENTO / WHEELS | 263 / 105 / 105 | 366 | **103 px（28%）** |
| 1 | OUTPUT & ROUTING | GLOBAL / DISPLAY / ROUTING | 184 / 158 / 114 | 366 | **182 px（50%）** |
| 2 | OSC ADV | OSC 1-3 ADV | 330 ×3（同一行） | 366 | 36 px |
| 3 | MORE | MORE | 1040 | 366 | 滚动 |

高度出自 `Source/ui/ErraSynthEditor.cpp:1756`–`1758` 的注释（当时实测）。

⇒ **四页里只有 MORE 页是满的。** 参数网格的 `setFillHeight` 默认关（`Source/ui/ErraSynthEditor.h:417`，理由写在注释里：拉伸会把组与组之间拉开），所以那 103 / 182 px 就真的空在那里。

### 1.5 两套皮肤，两套风格

| 维度 | 现状 | 影响 |
|---|---|---|
| 皮肤（配色） | `resources/skins/` 下实有 2 套：`default.vitalskin`、`NeuLight.erratheme`。类实现 `ostheme::SkinAware`，`refreshSkinColours()` 在 `:2253` | 任何裸 hex 在换皮肤时会「不跟着变」 |
| 风格（`shape: neu\|flat`） | `neu::on()`（`Source/ui/NeuStyle.h:49`）读的是皮肤属性，不是常量 | 每一处绘制都要在两条路径下成立。本页自己 **0 处** `neu::` 分支，风格切换全靠三处已有的：`barButtonFace()`（`Source/ui/ErraSynthEditor.cpp:741`，CLOSE 等五个按钮的脸）、`ParamPanel::paint`（`Source/ui/ParamPanel.h:496`）、`SubTabStrip::paint`（`Source/ui/SubTabs.h:63`） |
| 字体 | 唯一出口 `osui::uifont::font` / `osui::labelFont` / `valueFont`（`Source/ui/UiFont.h`） | 不许直接构造 `FontOptions` |

---

## 2 视觉诊断：「丑」具体是什么

这一节只讲**能指出位置、能量出来**的东西。「感觉不好看」不在里面。

### 2.1 三分之一的页面是空的

- 页 0 空 103px×654 ≈ **67 000 px²**，页 1 空 182px×654 ≈ **119 000 px²**。
- 右列 330×394 里，上半是 scope（无信号时只有**三条 `kBorder@0.5` 横线 + 一条 accent 直线**，`:15015` 起），下半 spectrum 全空。
- 结果：整张卡上有**两块大面积浅色无内容区**（参数区下方、右列），而它们都没有「这是有意留白」的信号（没有边框、没有分隔、没有底注）。

**根因**：这张卡是为「十块面板一条 3000px 长条」设计的，后来用分页解决了太高，但没人回头看**每一页现在只剩 1/3 ~ 1/2 的内容**（`Source/ui/ErraSynthEditor.cpp:1756` 那段注释只算了「不再需要滚动」，没算「剩下多少」）。

### 2.2 四种控件语汇同屏

| 控件 | 现在长什么样 | 和谁打架 |
|---|---|---|
| 旋钮 / 枚举格 | neu 软阴影、圆角、有厚度（`ParamPanel` + `ControlCells`） | — |
| `juce::ToggleButton` | **方形勾选框**，直角、硬边 | 圆角语言 |
| `juce::TextButton` | 浅灰填充 + 1px 硬边框，直角 | 同上；三个按钮（CLOSE / OPEN FOLDER / SAVE BUNDLE…）**长得完全一样**，没有主次 |
| `juce::TextEditor` | 浅灰填充、无描边，和卡片底**几乎同色** | 读起来像「禁用」，而不是「可输入」 |

同一张卡上四种语言，其中三种是 Win32 默认风格。这是「丑」的第二来源，而且它**跟留白无关**——把空白填满也还是丑。

### 2.3 对比度：可读文本被压到 0.3 alpha

| 位置 | 现在 | 结果 |
|---|---|---|
| 5 个路径框的占位符 | `kBodyText.withAlpha (0.3f)`（`:1823`–`:1833`） | 浅紫白底上**基本看不见** |
| 两个开关的说明 | `0.5f`（`:1865`、`:1891`） | 勉强 |
| 卡片右上那句副标题 | `0.6f`（`:2438`） | 78 个字符挤在 CLOSE 左边，读不下去 |
| 五行 verdict（`121 presets` 等） | 未设 alpha（默认） | 反而比说明更亮，层级倒了 |

**判据**：这一页所有「要读的字」都在 10.5px 以下，alpha 低于 0.45 就不可读；0.30 只适合边框和分隔线。

### 2.4 左边缘三条基线

```
body 左 0 ─────────────────────────────────────────
  区标题（DIAGNOSTICS / LIBRARY）      x = 0     宽 62
  行标签（VITAL / SERUM / GEN …）      x = 70    宽 54
  开关                                  x = 128
```

三段内容、三条左基线（`resized()` `:2553` / `:2584` / `:2609`）。肉眼看是**毛边**，说不出哪里错但就是不齐。

⚠ 另外 62px 装不下 "DIAGNOSTICS"（10.5px 下约 69px）；`juce::Label` 会**静默横向压缩**到 `minimumHorizontalScale`（默认 0.7）才塞下，不报警。量一下 `diagTitle_.getWidth()` 与 `getTextWidth()` 就能确认——这一条要实测，别照抄。

### 2.5 导航在说谎

`setupTabs_` 只覆盖 `page_`（654 宽），而右列的分析区、底部的库和诊断**不在任何 tab 里**，永远在屏上。看图的第一反应是「四个 tab 切整页」，点了才发现**只切了左边三分之二**。

而且 tab strip 在 654 里等分 → 每格 163px（`SubTabStrip::tabWidth()` 是等分的），四个短词各自居中在 163px 里，**字与字之间空得离谱**，看着像一行散落的标签而不是一组选项。

### 2.6 卡片没有深度

`paint()` 只有三笔（`:2421`–`:2426`）：0.58 黑遮罩 + `kWidgetBg` 圆角填充 + `kBorder@0.9` 描边。**没有阴影**。所以这张卡是「贴在遮罩上的一张纸」而不是「浮起来的一个面板」，和底下那一页（有 neu 阴影的）不是同一套物理。

### 2.7 吉祥物窗口压着卡片右下角

`MascotWindow` 是 `juce::DocumentWindow`（`Source/ui/ErraSynthEditor.h:353`）——**独立顶层窗口**，不在 `body_` 的 Z 序里。`openSettings()` 里的 `toFront()` 对它无效，所以它停在哪就压在卡片哪。默认落点在右下角，正好盖住 LIBRARY 第五行与 verdict 的右半。

这一条**不是覆盖层能修的**（见 §8 第 5 问）。

---

## 3 硬约束（动了就炸）

### 3.1 几何：652 是上界，不是起点

`28 + 676·s ≤ 可用高度(DIP)` 是 `uiScaleThatFits()` 的判据。676 = 652 + 24。**卡片变高 ⇒ 200% 档在 1080p 桌面上会被裁**（真机验证过，见 `3e105cb`）。

⇒ 想让内容更高的方向（§4-C）必须同时给出「内容高 ≤ 652」的保证，或者改这条判据并重测五档缩放。

### 3.2 不许用桌面窗口

`CallOutBox`、`DialogWindow`、`AlertWindow` 都是**顶层窗口，不跟编辑器的缩放**。这一页已经为此付过一次代价：`bundleMode_` 的预览被做成**同一张卡换内容**（`:643` 的注释），而不是另开一个窗口。

⇒ 任何「弹个小窗」的想法都要改成「卡片内换内容」或「卡片内加一层」。

### 3.3 颜色只能来自皮肤槽

`ostheme::skinColour()` / `osui::kXxx` 全部是 `ThemeColour` 槽（`Source/ui/ErraSynthTheme.h:31`–`123`）。裸 `juce::Colour (0xff...)` 在换皮肤时不跟着变，而这一页有 2 套皮肤、将来还会有皮肤包（`docs/SKIN_FORMAT.md`）。

自检：`grep -n "0x[0-9a-f]\{6\}" Source/ui/ErraSynthEditor.cpp` 里属于 `SettingsOverlay` 的命中应该是 0（现在卡片区是 0，但别在重画时破例）。

### 3.4 `neu` 与 `flat` 两条绘制路径

`ParamPanel::paint`（`Source/ui/ParamPanel.h:489`）与 `SubTabStrip::paint`（`Source/ui/SubTabs.h:63`）都是 `if (neu::on()) { ... } return;` 两段式。**新画的任何东西都要在两条路径下各自成立**；只在 neu 下好看 = 没做完。

### 3.5 分区表与 tab 数必须同步

`kPageOfPanel` 的长度写死 10（`static_assert` 在 `:2089`），tab 数写死 4（`:1769`–`1772`），`setupTabs_.onChange` 里还有一段 clamp：`index >= pages` 时退回 `pages-1`（`:1779`–`1785`，因为「没有 leftover 参数的构建没有 MORE 面板」）。

⇒ 加减 tab、重排面板顺序，**这三处必须一起改**，否则选项卡会指向一个不存在的页（会静默退回上一页，不报错）。

### 3.6 `bundleMode_` 复用同一张卡

`resized()` 里 `if (bundleMode_) { ... return; }`（`:2473`–`:2502`）——导出的预览页和主页面**共用 `card_`**，只有内部布局不同。改主布局时**必须同时确认那条早退分支**还用得上（它自己有 6 个控件）。

### 3.7 分析区必须在 `page_.setBounds` 之前挖掉

`resized()` `:2533` 从右边挖 330 再 `:2546` `page_.setBounds (body)`。顺序反了，MORE 那个 1040px 的兜底面板会长到分析视图下面去。

### 3.8 `header_.withWidth (96)` 不是 `removeFromLeft`

`paint()` `:2435` 用的是 `withWidth`，注释（`:2430`）写明：曾经用 `removeFromLeft`，因为 `header_` 是成员，**每帧被砍掉 80px**，标题于是每次都往右挪一点，看久了跑到 x=318。

⇒ 重画标题区时，**paint 里不许改成员矩形**。

### 3.9 布局全是手算，在 `resized()` 里

没有 FlexBox、没有 Grid、没有 `Layout` 对象。`resized()` 是 165 行 `removeFromBottom/removeFromRight/removeFromLeft`，间距来自 `osui::metrics`（`kGap 4` / `kGapRow 6` / `kGapRowWide 7` / `kGapGroup 8` / `kGapField 10` / `kGapSection 12` / `kGapBand 14`，`Source/ui/ErraSynthTheme.h:373`–`381`），但里面还混着一批裸数：`154`（库块高）、`42`（诊断块高）、`62`（区标题宽）、`54`（行标签宽）、`74`（verdict 宽）、`330`（分析列宽）、`1020` / `652`。

⇒ 重设计时**把这些裸数命名成常量**（放类里或 `metrics` 里），否则下一轮改的人还得再推一遍。

### 3.10 不许动的东西

- **参数语义**：任何 `set` / 绑定 / `UiSettings` 键名都不许改。这一页是 `aiAudition` / `aiDeepThink` / 五个路径的**唯一写入口**。
- **`UiSettings` 磁盘格式**：改键名 = 用户已有的设置全部失效。
- **字体族**：只能经 `uifont::font`，不许为了「好看」引新字族。
- **1060×701 基准**：`body_` 尺寸是全局不变量，页面里所有坐标都按它算。
- **诊断包内容**：`writeDiagnostics()` / `bundleOptions()` 是 `Source/ui/Diagnostics.h` 的语义，本线只改它的**脸**。

---

## 4 三个方向（代价都标了，选哪个由 erra 定）

### A. 只做视觉层，不动结构

修 §2.2 / §2.3 / §2.4 / §2.6：换掉三种默认控件、统一 alpha、拉齐左基线、给卡片加阴影。

- **要动**：`paint()` + `resized()` 的留白，新增两个本页私有的小控件（`SettingsSwitch` / `SettingsButton`，各约 60 行）。
- **不解决**：§2.1 的空洞、§2.5 的「导航只切一半」。
- **代价**：S（≈300–400 行，一个文件）。
- **收益**：丑去掉一半。适合「先要一个不丢人的版本」。

### B. 两列重组：右列吃下库与诊断（**推荐**）

取消底部两条通栏与两条分隔线，改成**两个纵列各自到底**：

```
┌ 1020×652 ─────────────────────────────────────────────┐
│ SETTINGS                                       CLOSE  │
├────────────────────────────┬──────────────────────────┤
│ [VOICE & GLIDE][OUTPUT…]…  │  ANALYSIS                │
│ ┌────────┬────────┬──────┐ │  ┌────────────────────┐  │
│ │ VOICE  │PORTA…  │WHEELS│ │  │  scope（带栅格）    │  │
│ └────────┴────────┴──────┘ │  └────────────────────┘  │
│                            │  ┌────────────────────┐  │
│  （空白 → 由 footer 收尾）  │  │  spectrum          │  │
│                            │  └────────────────────┘  │
│                            │  LIBRARY  5 行 + 2 开关  │
│                            │  DIAGNOSTICS 1 行       │
├────────────────────────────┴──────────────────────────┤
│ commit 4a5cb5f · built 11-13 00:22 · 改动即时保存      │
└───────────────────────────────────────────────────────┘
```

- **要动**：`resized()` 整体重写（约 150 行）；`paint()` 去掉两条 rule（`diagRuleY_` / `libRuleY_` 两个成员随之删除）；新增一个 footer `Label`（把现在藏在诊断行里的构建戳挪出来，顺便填上左下角那块空）。
- **解决了什么**：底部通栏消失 ⇒ 三条宽度带变两条；右列从上到下有「可视化 → 路径 → 导出」的**读序**，不再是一块空地；左下角的洞被 footer 收住。
- **会撞**：右列 330 宽塞 5 条路径，每条只剩 `330 - 54 - 4 - 74 - 12 ≈ 186px` 给输入框（现在通栏时有 ~330px）。**长路径会被截断**。缓解：路径改两行（第一行 tag + verdict，第二行整宽输入框）⇒ 5 行变 10 行 ≈ 260px，右列 394 - scope/spectrum 200 = 194 不够 ⇒ 要么缩 scope 到 150，要么让右列自己可滚。
- **代价**：M（≈500–700 行）。**风险**：路径框变短是这一案唯一的实质损失，必须 erra 认。

### C. 左栏导航 + 内容驱动卡片高度

1020 切成 `176 导航 | 20 缝 | 784 内容`，卡片高度由当前段落的内容决定（不再是常数 652）。

- **解决了什么**：§2.1 的空洞**彻底**消失（每段卡多高就多高），§2.5 的「导航说谎」也彻底消失（导航管全部内容）。
- **要动**：新控件 `SettingsRail`（约 120 行，含 neu/flat 两条路径）；`card_` 的来由从常数改成 `contentHeight_`；`bundleMode_` 那条分支也要给高度。
- **会撞**：§3.1 的上界（要保证任何一段 ≤ 652）；§3.5 的三处同步；**点不同段时卡片跳高度**，观感是「窗口在抖」——需要给一个 120ms 的高度动画才不难受。
- **代价**：L（≈900–1100 行）。**风险**：为了一个「一访客」的界面新增一套导航控件，收益/风险比不划算——除非 erra 认为 settings 以后还会继续长（音频/MIDI 设备、主题、快捷键）。

---

## 5 视觉规范（不论走 A / B / C，这一节都必须做）

### 5.1 层级：三档，禁第四档

| 用途 | 字号 | 字色 | 现在 |
|---|---|---|---|
| 卡标题 `SETTINGS` | 12.5 bold | `kHeadingText` | ✅ 已经是 |
| 段标题（LIBRARY / DIAGNOSTICS / ANALYSIS） | 11.5 bold | `kHeadingText` @0.9 | 现在是 10.5 @0.6，**和说明同级** |
| 面板标题（VOICE…） | 11.5 bold | `kHeadingText` | ✅ `kFontTitle` |
| 行标签 / 旋钮 caption | 10.5 | `kBodyText` @0.62 | 现在是 @0.55，偏弱 |
| 值（路径、verdict） | 11 | `kHeadingText` | verdict 现在反而最亮 |
| 说明（note） | 10 | `kBodyText` @0.45 | 现在是 10.5 @0.5 |

**硬下限**：可读文本 alpha ≥ 0.45、字号 ≥ 9.5。占位符 0.30 是**违规**，改成 0.42。
**判据**：把截图转灰度，任何「想让人读」的字都应该和底色差 ≥ 25 级。

### 5.2 表面：三档，别再加第四层

| 层 | 用什么 | 现在 |
|---|---|---|
| 遮罩 | 黑 0.58（**别加深**——底下那一页是「这是在哪」的线索） | ✅ |
| 卡片 | `kCardBg`（比 `kWidgetBg` 高一档，「铺在上面的一张纸」）+ radius 8 + 1px `kBorder`@0.5 + 阴影 `0/16/40 黑 0.30` | 用的是 `kWidgetBg`，**没有阴影** |
| 卡片内 | **不再加第二层板**：段与段之间用「11.5 标题 + 1px `kBody`@0.13 分隔线」，不换底色 | 现在是全宽 `kBorder`@0.45 的横线，孤零零两条 |

理由：面板自己已经带 neu 板（`ParamPanel::paint`），再套一层段容器会出现「板里套板」，那正是 `NeuLight` 那套皮肤要避免的。

### 5.3 三件套：把 JUCE 默认控件换掉

| 现在 | 换成 | 规格 |
|---|---|---|
| `ToggleButton` 方形勾 | **胶囊 switch** | 28×16 轨道（radius 8）+ 12px 圆钮；on = `accent.base`，off = `kBorder`@0.6；标签在右，间距 10 |
| `TextButton` 灰块 | **两级胶囊按钮** | 高 24、radius 4、左右内边距 12；主（SAVE…）= `accent.base`@0.10 底 + `accent.base` 字；次（CLOSE / OPEN FOLDER / BACK）= 透明底 + 1px `kBorder`@0.3 + `kBodyText`@0.75 |
| `TextEditor` 灰块 | **凹陷底** | 底 `kFieldBgDeep`、无描边、1px 底边 `kBorder`@0.25、内边距 7/9；聚焦时底边换 `accent.base` |

★ **实现纪律**：**不许改全局 LookAndFeel 的 `drawToggleButton` / `drawButtonBackground`** —— 那些是全 app 每个页面共用的（`Source/ErraSynthLookAndFeel.h`）。做法：两个只在本页用的小类（`SettingsSwitch` / `SettingsButton`），或者给实例 `setLookAndFeel` 一套本页私有 LAF。

### 5.4 间距：从 `metrics` 取，别再写裸数

| 项 | 值 | 现在 |
|---|---|---|
| 卡内边距 | 20 | 14×10 |
| 段间距 | 20 | 7 |
| 行高 | 28 | 24/26 混用 |
| 行间距 | 8 | 6 |
| 标签列 | **96 右对齐** | 62 / 54 / 74 三套 |
| 控件与说明 | 12 | 6 |

标签右对齐是**这一节唯一的结构性建议**：所有「标签 | 控件」的行共用一条 gutter，§2.4 的三条基线自然只剩一条。

### 5.5 分析区：让它看起来是「一台仪器」而不是「一块没画完的板」

- 加底板 `kPlotBg` + 1px `kBorder`@0.3 + 四边 8 内边距；
- 画 dB / Hz 栅格（1px `kBorder`@0.15）与最小刻度标签（9px @0.4）；
- **无信号时中央写 `NO SIGNAL`**（9.5px @0.35），不要留三条空线 —— 现在那三条是 `kBorder`@0.5 的横线（`Source/ui/Visualisers.h:15015`），读起来像渲染故障；
- scope 与 spectrum 之间给 8px 缝，别共用一条边。

### 5.6 导航

- tab strip 拉通到**分栏线**为止（B 案里是 654，C 案里是 784），别在半空停住；末端画到分栏竖线（1px `kBody`@0.10，全高）上；
- 选中 = pill + 2.5px accent 下划线（现有 neu 路径已经是这样，保留）；
- 未选 0.62 → **0.50**，hover 0.95 → **0.80**（现在 hover 与选中几乎一样亮，分不出「我正指着它」和「我正看着它」）。

---

## 6 验收手段

### 6.1 抓这一页的图（本轮新做的，别人没有）

这一页**没有 tab 可点**（它是覆盖层），所以常规的 `page` 控制口命令抓不到。唯一的入口是环境变量：

```python
env["ERRA_SYNTH_SETUP"] = "1"           # ErraSynthEditor.cpp:5178 → openSettings()
proc = subprocess.Popen([exe], env=env)
# 等控制口就绪 → wp.hwnd_for(pid) → wp.client_box(hwnd) → wp.grab(x0, y0, cw, ch, path)
```

`wp` = `tools/errasynth_wheel_probe.py`（`dpi_aware` / `hwnd_for` / `client_box` / `grab` / `focus` 都是现成的）。

★ **第一件要做的事：补一个 `ERRA_SYNTH_SETUP_TAB=<n>`**（3 行，紧挨 `:5178`）。没有它，四个分区里**只有第 0 页能截到** —— 真实鼠标点击会被中文输入法截走，投递 `WM_LBUTTONDOWN` 打不开 JUCE 按钮，`SetWindowPos` 会被 JUCE 复位（三条都实测过，别再试）。

### 6.2 构建

```
powershell -File scripts\build-line.ps1 -BuildTree C:\osb -Target ErraSynth_All -Configure -Log <自起名>.log
```

判据三条，缺一不可：

1. `error C` 0 条、`error LNK` 0 条（46 条 `LNK4006` 是 vital 的老噪音，不算）；
2. `C:\osb\generated\erra_build_stamp.h` 的 `ERRA_GIT_COMMIT` == `HEAD`；
3. 同一文件的 `ERRA_GIT_DIRTY` == 0。

⚠ **`DIRTY` 现在恒为 1**，因为仓库里有个 0 字节、文件名就是字面量 `*.cpp` 的垃圾文件（`Source/ai/*.cpp`）。它不在任何 CMake GLOB 里、不参与编译，但会让「戳是否干净」这条判据永久失效。**先删掉它**（要 erra 点头），否则第 3 条没法当判据。

### 6.3 机检清单（每轮都跑）

| 检查 | 怎么量 | 期望 |
|---|---|---|
| 没有裸色值 | `grep -n "0x[0-9a-f]\{6\}"` 在 `SettingsOverlay` 段内 | 0 命中 |
| 可读字 alpha 下限 | `grep -n "withAlpha (0\.[0-3]"` 在同一段内 | 只剩边框/分隔线 |
| 字号下限 | `grep -n "labelFont (\|valueFont ("` | 全部 ≥ 9.5 |
| 分区表与 tab 数一致 | `kPageOfPanel` 长度 vs `setupTabs_.addTab` 次数 vs `kLastPage` | 三者 = 10 / 4 / 3 |
| 十一段内容都还在 | 逐个 `grep` 5 条路径 / 2 个开关 / 2 个分析视图 / 3 个诊断控件 / 10 个面板 | 一个不少 |
| 绑定没断 | 改一个路径 + 拨两个开关，重开窗口看是否还在（写的是 `UiSettings`） | 都保持 |
| 导出那一页还能用 | 进 `bundleMode_` 看 `planView_` 有内容、BACK 能回 | 是 |

### 6.4 人眼清单（截图交付）

| 图 | 看什么 |
|---|---|
| 四个分区各一张（100%） | 每页都不空、每条左边缘齐、层级一眼分得清 |
| 75% 与 200% 各一张 | 字没糊、没被裁、间距比例没崩 |
| 换 `NeuLight.erratheme` 一张 | 没有「换了皮肤还留着旧颜色」的块 |
| `flat` 风格一张 | 第二种绘制路径同样成立 |
| 悬停 / 聚焦状态 | 按钮和输入框的 hover/focus 能看出来 |

### 6.5 量测坑（都被骗过）

1. **窗口 1593×1094 是物理像素**（桌面 2560×1600 @150%），换成 DIP 是 1062×729，**全在屏内**。别按「超屏」处理，也别用 `SetWindowPos` 挪它。
2. **不要用 `PrintWindow`**（黑图），用 `ImageGrab` + `ClientToScreen` 的坐标（`wp.grab` 就是这么做的）。
3. **先 `SetProcessDpiAware()`**，否则截图的 1px 和布局的 1px 不是一个东西。
4. **`client_box` 与实际像素位置可能差几像素**（JUCE 会重设窗口位置）；对不齐时**从截图上反量**，别信 API。

---

## 7 起手动作（第一小时）

```bash
# 1 建 worktree（名字按 BRANCHES.md 的风格改）
cd C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth
git worktree add D:/errasynth-ws/settings-ui -b ws/settings-ui main

# 2 构建树（脚本自己 configure，多占约 1 GB）
powershell -File scripts\build-line.ps1 -BuildTree D:\osb-settings -Target ErraSynth_All -Configure

# 3 先补 ERRA_SYNTH_SETUP_TAB，再抓四张基线图（§6.1）
```

读的顺序，不要跳：

1. `Source/ui/ErraSynthEditor.cpp:2467`–`2521` 的注释 —— 为什么是 652、为什么库块 154、为什么诊断 42，**这套算术的意图全在注释里**；
2. `Source/ui/ErraSynthEditor.cpp:1756`–`1788` —— 分页的由来（「3000px 长条」那段）；
3. 本文 §2 与 §3；
4. `Source/ui/ParamPanel.h:489` 的 `paint` —— 面板的 neu/flat 两条路径长什么样，新绘制要跟它对齐。

**动手前必做**：`git rev-list --count HEAD..main` / `main..HEAD` 对齐（这条仓库有多条并行线，`main` 每天在动）。

---

## 8 需要 erra 拍的板

按这个顺序答，前面的决定后面的。

1. **走 A / B / C？**（§4）—— A 是「不丢人」，B 是「结构也顺一遍」，C 是「彻底重排」。
2. **五个路径框可以变短吗？** 这是 B 案唯一的实质损失（330px → 约 186px，长路径要两行）。如果不接受，B 就不成立，只能 A。
3. **卡片高度能不能跟内容走？** 只有 C 需要。若行，还要定：切段时的高度跳变要不要 120ms 动画。
4. **ANALYSIS 留不留？** 它跟「设置」其实没关系，更像主界面的一部分。留着（独立一段/一列，推荐）还是从这一页撤掉、另找地方放？
5. **吉祥物窗口压住右下角怎么处理？**（§2.7）三个选项：开 settings 时自动隐起吉祥物 / 卡片给它让出一个角 / 不管（现状）。
6. **`Source/ai/*.cpp` 那个垃圾文件删不删？** 删了构建戳才能干净（§6.2 第 3 条判据）。

答完把答案写回本文（或另建一份决议记录）再开工 —— 理由是这一页历史上两次「没拍就动手」都返工了（`bundleMode_` 从独立窗口改回卡片内、MORE 从单列 1040px 改成四列）。
