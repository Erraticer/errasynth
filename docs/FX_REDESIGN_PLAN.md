# FX 页重设计 —— 任务指导文档

这份文档给**接手 FX 专线的 agent**读。它回答三个问题：这一页现在是什么形状、哪些能动哪些钉死、怎么证明没撞坏。

它**不是已经拍板的方案**。设计取向要 erra 逐条定（§8 列了他必须答的那几问）；本文只负责把事实、约束和验收手段摆齐，让接手的人不必从零量一遍。

**这条线为什么单独开**：ReFace（`ws/ui-vendor`，任务代号 ErraSynth·ReFace）管的是全 UI 版面，FX 页在它那里只是十个页面之一，而 FX 页自己已经长到 2423 行、六个类、十个效果、116 个参数。**一个需要重画信息结构的页面，和一个需要推进里程碑的版面线，是两种节奏**，混在一条线里两边都变慢。

---

## 0 速览

| 问题 | 答案 | 细节 |
|---|---|---|
| 这是什么页 | 第 4 个顶层 tab：一排十只踏板（真实信号链顺序）+ 一条详情带（选中踏板的全部旋钮） | §2.1 |
| 全部代码在哪 | `Source/ui/FxPedals.h` 一个文件、六个类、2423 行 | §2.1 |
| 可用的垂直空间 | **299 逻辑 px，且这一页没有 Viewport** ⇒ 超了只能裁，不能滚 | §3.1 |
| 什么绝对不能动 | 旋钮三重门限 37/30/22、`flat`/`neu` 两套风格都要成立、卡上的图不许拦鼠标、参数 claim 不许重复 | §3 |
| 怎么证明没坏 | `python scripts/_acceptance.py` → `PASS (3/3)`，其中检1 仍是 **850 / 872** | §6.2 |
| 最大的坑 | 详情带的 125 是**上限不是结果** —— 窗口变高，多出来的高度全给踏板，详情带一格都不长 | §3.2 |
| 现成的验收器具 | 13 个 FX 专用探针 + 抓图脚本，全在 `_ws/` 下（gitignored） | §6.4 |

---

## 1 与 ReFace 的分工，以及共享文件的纪律

### 1.1 谁拥有什么

| 线 | 分支 / worktree | 拥有 |
|---|---|---|
| ReFace | `ws/ui-vendor` / `D:\errasynth-ws\ui-vendor`，构建树 `C:\osb_uv` | 全编辑器版面、新页面、里程碑 |
| **FX 专线（本任务）** | 建议 `ws/fx-ui` / `D:\errasynth-ws\fx-ui`，构建树自动落 `D:\osb-fx-ui` | **只有 FX 页**：`Source/ui/FxPedals.h` 与它自己的探针 |

`BRANCHES.md` 是这张表的真源，新线建好后**去那里登记**（主控维护，各线只读——向主控报，别自己改）。

### 1.2 共享文件：只许加开关，不许改语义

FX 页不是自足的。它站在这些文件上，而这些文件**同时是 ReFace 的地盘**：

| 共享文件 | FX 页用了它的什么 | 纪律 |
|---|---|---|
| `Source/ui/ControlCells.h` | `KnobCell` / `ChoiceCell`（`Source/ui/ControlCells.h:182`、`Source/ui/ControlCells.h:901`）、`setDialInset`（`Source/ui/ControlCells.h:270`）、`setCompact`（`Source/ui/ControlCells.h:282`）、`setFloatingReadout`（`Source/ui/ControlCells.h:339`） | 可以**加**一个默认关闭的开关；不许改既有开关的含义 |
| `Source/ui/Visualisers.h` | 六种效果图视图、`fxview::DbWindow`（`Source/ui/Visualisers.h:8333`）、`kPlotMinDb` / `kPlotMaxDb`（`Source/ui/Visualisers.h:8470`、`Source/ui/Visualisers.h:8471`） | 同上。改 dB 窗口 = 全 app 的曲线一起变 |
| `Source/ui/PanelLayouts.h` | 十个 `*Layout()`（`Source/ui/PanelLayouts.h:327`、`Source/ui/PanelLayouts.h:573`、`Source/ui/PanelLayouts.h:584`、`Source/ui/PanelLayouts.h:595`、`Source/ui/PanelLayouts.h:617`、`Source/ui/PanelLayouts.h:628`、`Source/ui/PanelLayouts.h:638`、`Source/ui/PanelLayouts.h:648`、`Source/ui/PanelLayouts.h:657`、`Source/ui/PanelLayouts.h:675`）、`GroupSpec`（`Source/ui/PanelLayouts.h:27`）、`Layout`（`Source/ui/PanelLayouts.h:34`） | 这一张表是 **FX 页与 dock / 矩阵共用的参数分组**。FX 页改分组 = 别的页面看到的组也变 |
| `Source/ui/ErraSynthTheme.h` | 十个 `Accent`、`accentForName()` 解析器、字号级、`kPageHeight` | `accentForName` 是**共享解析器**：源列车（`ModuleTrain.h`）与调制源取色都走它。只改 FX 卡上的表 ⇒ 同一个效果「FX 页一个色、列车里另一个色」 |
| `Source/ErraSynthLookAndFeel.h` | `drawRotarySlider`（`Source/ErraSynthLookAndFeel.h:112`），环的最外沿 = `size/2`（`Source/ErraSynthLookAndFeel.h:139`） | 改它 = 全 app 每个旋钮一起变。**修「出框」优先在 cell 里留白，不在这里改** |

**判断法**：如果一处改动会让「FX 页之外」的像素或行为变，它就不属于本线。真要改，先跟 ReFace 那条线打招呼，或者只加默认关闭的开关、由 FX 页自己打开。

### 1.3 本线不许做

- 不许改 `vital` 源码（`D:/vital` 非 git，补丁是唯一记录、唯一 undo 途径）；
- 不许改宿主参数表：加一个参数就动 850 / 872，而这两个数字被网站、README、验收脚本三方引用；
- **不许自行装机、不许自行跑验收**：`sync-build.sh` 与 `_acceptance.py` 会杀 / 占用 `ErraSynth.exe`，全局串行，由主控统一做（`BRANCHES.md`「全局锁」一节）。自测用本线构建树里的 standalone；
- 设计取向不许自己定 —— 见 §8。

---

## 2 现状地图

### 2.1 六个类，一个文件

`Source/ui/FxPedals.h`，2423 行，`namespace osui::fxpedals`。从下往上是**三层合成**：

```
FxPedalsPage  (:2380)           页面；只做一件事 —— 把 PedalStrip 铺进 reduced(8,6) 的框里
   └─ PedalStrip (:2007)        垂直切三段：踏板带 168 / 缝隙 6 / 详情带 125
        ├─ FxPedal ×10 (:1116)  一张卡：LED 20 + 井 124 + 名牌 24
        │    ├─ FxLed   (:247)        电源灯 = 效果的 on/off，16px 圆 + 28×16 椭圆命中区
        │    └─ FxMixBar(:389)        卡上唯一的参数条（MIX / DRY-WET），34px
        └─ FxDetail    (:1742)  选中踏板的整个 Layout：2 行 × (若干组) 格阵 + 可选的效果图
```

| 东西 | 位置 |
|---|---|
| 十只踏板的规格表 | `PedalSpec`（`Source/ui/FxPedals.h:115`）、`pedalSpecs()`（`Source/ui/FxPedals.h:162`） |
| 图种枚举 | `PedalView`（`Source/ui/FxPedals.h:99`），九种：`response` / `band` / `sections` / `shape` / `compressor` / `comb` / `phaser` / `shift` / `none` |
| 本页 claim 的参数 | `claimedParams()`（`Source/ui/FxPedals.h:209`）；编辑器在 `Source/ui/ErraSynthEditor.cpp:4363` 收 |
| 挂载点 | `Source/ui/ErraSynthEditor.cpp:4357`（`new osui::FxPedalsPage`）；前置声明 `Source/ui/ErraSynthEditor.h:31`；指针表 `Source/ui/ErraSynthEditor.h:1001` |
| 自报 trace（验收用） | `traceDetail()`（`Source/ui/FxPedals.h:2330`）印 `detail screen … pedal N cells C cols K view …` |

**引用面极小**：全仓只有上面那 4 处引用 `FxPedalsPage`。这意味着**重画这一页可以在文件内部完成**，不必动编辑器接线 —— 这是本条线能独立开的前提。

### 2.2 垂直预算：299 是硬的

```
body_ 逻辑 1060 × 701   (= kBarHeight 34 + kTabHeight 24 + kPageHeight 311 + kDockHeight 256 + kKeyboardHeight 76)
    bar        34
    tabs       24
    ┌ FX 页 311 ────────────────────────────────┐
    │ reduced(8, 6) → 1044 × 299                │
    │   ├ 踏板带   168   20 LED + 124 井 + 24 名牌
    │   ├ 缝隙       6
    │   └ 详情带   125   2 行 × 60 + 4 = 124（纵向零内缩）
    └───────────────────────────────────────────┘
    dock      256   (倒推：4 + 218 + 4 + 26 + 4)
    keyboard   76
```

常量出处：`kBarHeight` / `kTabHeight` / `kKeyboardHeight`（`Source/ui/ErraSynthTheme.h:172`、`Source/ui/ErraSynthTheme.h:173`、`Source/ui/ErraSynthTheme.h:174`）、`kDockHeight`（`Source/ui/ErraSynthTheme.h:237`）、`kPageEdgeX` / `kPageEdgeY`（`Source/ui/ErraSynthTheme.h:326`、`Source/ui/ErraSynthTheme.h:327`）、`kPageHeight`（`Source/ui/ErraSynthTheme.h:403`）、`kWidth` / `kHeight`（`Source/ui/ErraSynthTheme.h:429`、`Source/ui/ErraSynthTheme.h:430`）；FX 页自己的三段：`kPedalBandH` / `kDetailGapH` / `kDetailBandH`（`Source/ui/FxPedals.h:2361`、`Source/ui/FxPedals.h:2362`、`Source/ui/FxPedals.h:2363`）。

★ **168 + 6 + 125 = 299**，一个像素都不余。这不是凑的：`kPedalBandH` 的注释（`Source/ui/FxPedals.h:2345` 起）写明 `168 = 20 + 124 + 24`、`124 = 84 图 + 6 + 34 条`，而 `124 = 2×60` 与详情带格高 60 各自独立成立 ⇒ 「卡上的图区 = 详情带两行」这条不变量**靠两处独立算术同时成立**，不是一处对齐。

### 2.3 十只踏板

`pedalSpecs()`（`Source/ui/FxPedals.h:162`）是十行结构体，顺序 = 引擎里 `effect_chain_order` 的默认顺序，卡上印的顺序是**运行时读出来的真实链序**，不是这张表的顺序。

| 卡 | vital 名 | 图种 | MIX 参数 | 详情带列数 |
|---|---|---|---|---|
| DIST | `distortion` | `shape` | `distortion_mix` | 4 |
| CHOR | `chorus` | `band` | `chorus_dry_wet` | 7 |
| FLAN | `flanger` | `comb` | `flanger_dry_wet` | 5 |
| PHAS | `phaser` | `phaser` | `phaser_dry_wet` | 6 |
| COMP | `compressor` | `compressor` | `compressor_mix` | **11** |
| EQ | `eq` | `sections` | **无**（固定 100% 条） | 6 |
| DELAY | `delay` | `band` | `delay_dry_wet` | 7 |
| REV | `reverb` | `sections`(shelves) | `reverb_dry_wet` | 7 |
| SHIFT | `frequency_shifter` | `shift` | `frequency_shifter_dry_wet` | 6 |
| F.FX | `filter_fx` | `response` | `filter_fx_mix` | 7 |

EQ 的 `mix` 是 `nullptr`，语义是「**条是固定的**」，不是「没有条」——`FxMixBar` 的第二个构造函数造一条值锁 1.0、读数 100%、不拦鼠标的条，理由是「一张切法不同的卡看起来是另一种卡」。这条推理在重设计时同样适用：**十张卡长得一样，是有代价换来的**。

### 2.4 详情带的列宽算法（会踩的三处）

- `cols` 是**每组分别取 `ceil(n/2)` 再求和**，不是 `ceil(总格数/2)`。用总数算会把 FLAN 算成 4 列，实际是 `ceil(3/2)+ceil(4/2)+ceil(1/2) = 2+2+1 = 5`。（见 `docs/UI_GAP_BACKLOG.md:542`）
- 带图的踏板先按 `kCellMaxW = 96` 封顶格宽（`Source/ui/FxPedals.h:1765`），把让出的宽度给图；
- COMP 的 11 列封顶也救不了（`viewW` 会算成 −4），所以有第二道下探 `while (capped > kCellMinW=37 && viewW < kViewMinW=80) --capped`（上界在 `Source/ui/FxPedals.h:1772`、`Source/ui/FxPedals.h:1774`）。COMP 走 86 → 78，而 `dial = min(cw, rh-11-12) = min(78, 37) = 37` ⇒ **一格旋钮都没变小**，横向让 8px 不疼。
- 触底仍不够就**不画图**：`view_->setBounds(..., 0, height)`，图仍被拥有、仍每帧同步，只是没像素。⚠ 这和「这个踏板本来就没图」（`PedalView::none`，根本不建 view、自报 `view 0 0 0 0`）是**两个不同的状态**，别混。

### 2.5 详情带的几何

```cpp
// Source/ui/FxPedals.h:1754-1756
static constexpr int kRows    = 2;    // what 125px affords at dial 37
static constexpr int kPlateW  = 44;   // the selected pedal's name plate
static constexpr int kCellGap = 4;
```

`FxDetail::resized()` 里写的是 `r.reduced (2, 0)`（`Source/ui/FxPedals.h:1855`）—— **纵向没有内缩**，注释专门说了理由：两行要 `2*60 + 4 = 124`，125 只余 1px，内缩 1px 就把行压到 59、旋钮缩到 36。

⇒ 2026-10-11 那次「旋钮出框」正是撞在这条上：详情带旋钮改成浮出读数后 `dial 37 → 49`，而 49 占满 `60 − 11`，**环的最外沿正好落在带子上边缘**。当时的修法是给 cell 加 `setDialInset(4)`（`Source/ui/FxPedals.h:1596`），把 dial 压回 41 左右。**这个坑还在原地**：任何让详情带旋钮变大的改动都会撞它。

### 2.6 两套视觉风格

`ostheme::style().neu`（`Source/ui/Theme.h:326`）是一个**皮肤属性**（`shape: neu|flat`），不是主题常量；`neu::on()` 是它的读口（`Source/ui/NeuStyle.h:49`）。FX 页里有 **11 处** `neu::` 分支。

⇒ **FX 页的每一处绘制都必须在 `flat` 与 `neu` 下各自成立**。重设计时「只在 neu 下好看」等于没做完。全仓统计：`ModuleTrain.h` 15 处、`Visualisers.h` 13 处、`ErraSynthLookAndFeel.h` 12 处、`FxPedals.h` 11 处 —— FX 页是第四个重依赖 neu 的文件。

---

## 3 硬约束（动了就炸）

### 3.1 这一页不能滚

`Source/ui/ErraSynthEditor.cpp:4776` 那句注释说「every page is a Viewport that scrolls」—— **这句话现在是错的**。`tabs_` 是 `juce::TabbedComponent`，`addTab(name, colour, page, true)` 直接把页面当内容挂上（`Source/ui/ErraSynthEditor.cpp:4805` 只给它 `setBounds`）；`FxPedals.h` 里一个 `Viewport` 都没有（`grep -c Viewport Source/ui/FxPedals.h` = 0）。

| 页面 | Viewport 数 |
|---|---|
| `ModuleTrain.h` / `RecordingPage.h` | 0 |
| `FxPedals.h` | **0** |
| `AiPage.h` | 3 |
| `UserModulesPage.h` | 1 |
| `PresetBrowserPage.h` | 2 |
| `PianoRollPage.h` | 10 |

⇒ **FX 页拿到多高就多高，超出的部分被裁掉，没有滚动条兜底**。窗口变矮时它跟着变矮（`layoutPedals()` 会先压踏板再丢详情带，见 §3.2），窗口变高时多出来的高度**全给踏板**。

想让 FX 页可滚，得自己在页面里套一层 Viewport（`PianoRollPage.h` 有十个现成例子），**那是结构改动，不是样式改动**，要按 §8 的问题先问 erra。

### 3.2 详情带的 125 是上限，不是结果

```cpp
// Source/ui/FxPedals.h:2225-2227
const int detailH = juce::jlimit (0, kDetailBandH,
                                  getHeight() - kPedalBandH - kDetailGapH);
const int pedalH  = getHeight() - detailH - (detailH > 0 ? kDetailGapH : 0);
```

读法：**踏板带先拿 168，详情带只拿「剩下的、但不超过 125」**。所以：

- 窗口变高 ⇒ 高度进踏板（井变高、图变高），详情带**一格都不长**；
- 窗口变矮 ⇒ 详情带先被压到 0（`detailH = 0` 时连那条 6px 缝隙一起消失），踏板才跟着缩；
- 想让详情带变高，必须动这个 `jlimit` 的上界，**而且动完之后 §2.5 那套 124/125 的算术要重算**。

### 3.3 旋钮三重门限

| 门限 | 值 | 含义 |
|---|---|---|
| 37 | 面 = 带的不变量 | 详情带格高 60 撑出来的 dial；也是卡面井高 124 = 2×60 的由来 |
| 30 | 主题最小可瞄准 | 低于它就不该做成旋钮（`FxMixBar` 那条 34px 的条正是因为拨盘只剩 11px 而**只能**是横条） |
| 22 | 调制外圈 | 低于它调制环画不出来 |

`dial = min(cell 宽, 行高 − 11 − 12)`（caption 11 + 读数 12）。**任何「把旋钮做大一点」的想法都要先过这三道**，并且在 §2.5 的零内缩下验证环没有出框。

### 3.4 卡上的图不许拦鼠标

`PedalStrip` 用 `ped->addMouseListener(this, false)` —— 第二个参数 `false` 表示**不监听子控件**。所以任何拦鼠标的子控件都会把「点卡选中」吃掉。

图的来源 `EngineView` 构造时就 `setInterceptsMouseClicks(false,false)`，`setEditable(true)` 才是唯一开关。而**同一只踏板建两份 view**：`view_` 给卡（不可编辑、不拦）、`detailView_` 给详情带（可编辑）—— 以前是借来借去，选中那张卡上就会留个洞。

⇒ 70% 的卡面积是**可点区而不是死区**，这是量过的（`_ws/_fx_picture_click.py` 四条全 PASS：点 CHOR 图中心 ⇒ 选中 0；同一块图区拖一格 ⇒ `effect_chain_order` 0 → 1814400）。重设计时**任何新加的卡内子控件都必须不拦鼠标**，否则卡的选中与拖拽改链序同时失效。

### 3.5 所有权：加子件，不搬运

详情带用 `addChildComponent` 把旋钮从踏板手里「借」过来显示 —— 这只改 Z 序与可见性，**不动所有权**（踏板自己的 `OwnedArray` 仍然拥有它，所以它离线时也在同步引擎值）。

⇒ 重设计里凡是「同一个参数在屏上出现两次」的（比如卡上的 MIX 条 + 详情带的 MIX 旋钮），要沿用这条；`removeChild` + `addChildComponent` 的搬运写法会让同步断掉。

### 3.6 参数只许 claim 一次

`claimedParams()`（`Source/ui/FxPedals.h:209`）把本页能到达的每个参数报给编辑器的 claim 台账，台账用来挡住「兜底页」长出第二个副本。它列的是**布局里的全部参数 + 每张卡的 mix + 每个效果的 `on`**。

⚠ 卡上的 MIX 条**故意不在任何 Layout 里**（见 `Source/ui/PanelLayouts.h:566` 的说明），如果漏在 `claimedParams()` 里报一次，兜底页就会为它长出一个重复旋钮。
⚠ EQ 那条固定条**没有参数**，靠 `Cell::modulatable = false` 让 drop hint 与 show-in-matrix 两条遍历跳过它 —— 否则拖一个调制源在空中会让它亮起来，许一个它兑现不了的愿。

验收口径：`named-but-absent: 0`，116 个参数逐个存在。

---

## 4 已知欠账（重设计的输入，不是重设计的全部）

### 4.1 从 `docs/FX_AUDIT_REPORT_20261011.md` 继承下来、**仍然没修**的两条

| # | 症状 | 为什么算欠账 | 出处 |
|---|---|---|---|
| 1 | 详情带里 `ChoiceCell` 的**框贴顶、标签贴底**，而 `KnobCell` 是「旋钮在下、caption 贴身」⇒ 枚举格框与字分居两端 | `ControlCells.h` 的 `removeFromTop + centredLeft` 与 `KnobCell` 的 `removeFromBottom + centred` 不一致；EQ 的 `LOW MODE / BAND MODE / HIGH MODE` 三格最明显 | `docs/FX_AUDIT_REPORT_20261011.md:149`、`docs/FX_AUDIT_REPORT_20261011.md:203` |
| 2 | 「mod 的值和旋钮的值打架」 | 审计时无法独立复现，等 erra 指认是哪两个量。**已修的那一支**是「松开最后一个音后 effect 的调制值冻结在最后取值」（`drivenControlValue` 无 voice 时改回 base，见 `docs/FX_AUDIT_REPORT_20261011.md:236`），**另一支**（base / live / 气泡三个值同屏）当时留着 | `docs/FX_AUDIT_REPORT_20261011.md:110` |

### 4.2 台账里明确「未接完」的

- **F-1c：DIST 的滤波响应曲线** —— 堵点已解开（`filterdraw::combResponseDb` / `phaserResponseDb` 已经在 `Visualisers.h` 里），**只差接进一个 DIST 用的视图**，不需要再移植一次。见 `docs/UI_GAP_BACKLOG.md:616`。

### 4.3 重设计时值得当作「症状」重读的几条

- **十种效果全关时，整条踏板带是一片灰**：`setAlpha(0.55)` 已经删了（它把图和条一起压暗，读起来是「这页是灰的」而不是「这十个效果是关的」），现在「关」由名牌承担（开 = accent 淡底 + 亮字，关 = 素底 + 灰字；边框 alpha 三段 0.95 / 0.35 / 0.14）。⚠ **真机默认十种效果全关**，不打开几个是验不出状态表达的（`_ws/_fx_mix_probe.py` 会把几个打开再抓第二张）。
- **五张卡曾共用一个黄**（`kAccentFx = #ffd740`），根因是 vital 每模块家族只给一个颜色。已按 erra 拍板拆成十个色相（`Source/ui/ErraSynthTheme.h:94` 起）。这条留下的教训比结果重要：**靠颜色分不出谁是谁，图才能** —— 这本身就是「用图代替颜色」的论据。
- **同一个效果的色相只能在 `ErraSynthTheme.h` 的 `accentForName()` 里定一次**，否则源列车与 FX 页会给出两个答案。

---

## 5 可动的方向（是可能性不是方案，代价都标了）

这一节只用来**给 erra 提供选项**，不代表推荐。每条都标了「要动什么 / 会撞什么」。

### A. 只修细节，不换结构

修 §4.1 的两条 + §4.2 的 F-1c，卡与带的比例不动。
**要动**：`ControlCells.h` 的枚举格基线（共享文件，可能影响 dock 与各页）、一个 DIST 视图。
**代价**：最小；**收益**：也最小 —— 这一页的信息结构（一条链 + 一条带）不变。

### B. 卡面加重：把 1–2 个最常调的旋钮搬回卡上

现在卡面是「一张图 + 一条 MIX」，屏上参数从 40 降到 9。
**要动**：`FxPedal` 的井区切分（124 = 84 图 + 6 + 34 条）、`kWellPad` 系列、`claimedParams()` 不必改（还是同一批参数，只是多一处显示）。
**会撞**：§3.3 的三重门限 —— 井里塞旋钮，dial 只剩 `34` 那一档可用，也就是**必须**再做一条横条或小旋钮；§3.4 新控件不拦鼠标。
**代价**：中；**风险**：重蹈 10-07 之前那版覆辙（四个 `dial 37` 的旋钮 + 10px 缩写题头，全 app 最小、最难读）。

### C. 换掉「一条链 + 一条带」的信息结构

例如：选中卡变宽（现在的十张卡等宽 99px，`kPedalW = 80` 只是下限，`layoutPedals()` 按宽度均分）；或者详情带改成侧栏；或者按「信号链分组」（调制类 / 时间类 / 滤波类）折成两三段。
**要动**：`PedalStrip::layoutPedals()`（`Source/ui/FxPedals.h:2214`）、`FxDetail` 的列宽算法、`traceDetail()` 的自报格式（验收器具全按这个格式瞄，改了要同步改探针）。
**会撞**：§3.2 的 `jlimit` 上限、§3.1 的「不能滚」。
**代价**：大；**收益**：唯一能真正改掉「页面上有 116 个参数而屏上只看得见 22 格」这类结构问题的方向。

### D. 让这一页可滚，换取垂直空间

套一层 Viewport，把 311 放开。
**要动**：`FxPedalsPage`，加上 `layoutPedals()` 里 `getHeight()` 的语义（现在 `getHeight()` 是可视高，套了 Viewport 之后是内容高，**§3.2 的算术会整体变义**）。
**会撞**：`BRANCHES.md` 里「`_acceptance.py` 检测用控制口」不受影响，但**所有抓图与像素探针的坐标基准都会变**。
**代价**：中偏大；**风险**：滚动条本身在这套版面语言里没有先例（现有滚动的页面是列表/网格，不是乐器）。

### E. 视觉语言换向：从 neumorphic 到「单块踏板」的工业风

现在这套是 neu 的软阴影语言。
**要动**：`FxPedals.h` 那 11 处 `neu::` 分支 + 新的绘制；**但 `flat` 那套必须同时成立**（§2.6）。
**代价**：大；**风险**：会与全 app 其他页面脱节 —— 除非它就是 erra 要的「FX 页自己一套」。

---

## 6 验收手段（全部现成，别自己发明）

### 6.1 构建

```
powershell -ExecutionPolicy Bypass -File scripts\build-line.ps1
```

自带 MSVC env，**别调 `vcvars64.bat`**（`reg.exe` 被沙箱拦 ⇒ 全项目一起挂 `crtdbg.h`）。

判据：**`error C` 0 条 + `exit=0`**。
⚠ `warning LNK4006` 会有 40+ 条、全部来自 `sound_engine.cpp.obj`（重复符号）—— **引擎既有现象，不是错误**，别把它当失败信号。

### 6.2 验收脚本

```
python scripts/_acceptance.py     # 491 行，控制口 9765
```

期望 `PASS (3/3)`，其中检1 仍是 **850 / 872**（活控件 / 引擎参数）。
⚠ 全局串行：它会杀 / 占用 `ErraSynth.exe`，**由主控统一做**。

### 6.3 页面自己报的几何（最可靠的锚）

`traceDetail()`（`Source/ui/FxPedals.h:2330`）在 trace 打开时会印：

```
detail      screen <x> <y> <w> <h>  pedal <N>  cells <C>  cols <K>  view <x> <y> <w> <h>
pedal slot  <i> <x> <y> <w> <h>  effect <N>
```

**验收时瞄 rectangles the app wrote，不要自己从截图推。** 「F.FX 被选中」和「F.FX 被选中但它的曲线没地方画」是两个不同状态，`cells` / `cols` 分不开，`view` 才分得开。

### 6.4 现成探针（`_ws/`，gitignored）

| 脚本 | 证什么 |
|---|---|
| `_ws/_fx_views3.py` | 六种图的**接线**：参数一动就重画（画噪声的图也能全绿） |
| `_ws/_fx_shape_check.py` | 图的**形状**：把像素笔画读回来，逐列对仓库自己重抄的算式（EQ 最差 0.8px / REV 0.7px / DIST 1.7px） |
| `_ws/_fx_comp_check.py` | COMP 三段曲线对 `compressor` 的算术（三个频段 + 六个膝点） |
| `_ws/_fx_shift_shot.py` | SHIFT 双声道偏移对（51 项） |
| `_ws/_fx_band_view.py` | DELAY / CHOR 通带 |
| `_ws/_fx_band_readout_probe.py` | 浮出读数：每个旋钮都出气泡、位置不出格 |
| `_ws/_fx_mix_probe.py` | MIX 条与开关状态（会先打开几个效果再抓图） |
| `_ws/_fx_picture_click.py` | 卡上的图不拦鼠标（点图选中 / 图上拖拽改链序） |
| `_ws/_fx_audit_shot.py` | 整窗 + 逐踏板裁剪的审计套件 |
| `_ws/_fx_fix_verify.py` | 同一条量法跑多个二进制做 A/B |
| `_ws/_fx_page_shot.py` / `_ws/_skin_shot.py` | 抓整页 / 按页名抓一张 |
| `_ws/_page_readout_shot.py` | 逐区域像素包含性（`SAMPLE_TAB=FX`） |

抓图用法：`SHOT_TAB=FX SHOT_TAG=<tag>`，输出到 `_ws/shots_skin/<tag>.png`。**一页一进程**（posted mouse 驱不动 tab，tab 是 Button）。`SHOT_SETTLE` 可调等待；`PrintWindow failed` 时加它重试。

### 6.5 两条标尺纪律（被它骗过，别再踩）

1. **x 必须用图自己画的十进网格线标定** —— 截图的图区比 app 公布的矩形**左偏约 2.3px**，在钟形 Q≈4.75 的斜坡上就是 1.8 dB 的误差。
2. **y 反过来不能用画出来的 0 dB 线标定** —— `drawHorizontalLine((int) yForDb(...))` 是**先取整到逻辑像素再乘 DPI**，真 0 dB 在 64.1 物理 px，取整后落 63.1，拿它标定会把对的曲线判成错的。

出处：`docs/UI_GAP_BACKLOG.md:637`。

### 6.6 「没坏」的三条不变量（每次改动都该跑一遍）

| 不变量 | 怎么量 |
|---|---|
| 116 个参数逐个可达 | `named-but-absent: 0` |
| 详情带 `cells` 总数 = 该踏板 Layout 的参数总数（减去引擎没有的） | trace 的 `cells C` 对照 `pedalSpecs()` + `*Layout()` |
| 卡的图区仍可点、仍可拖 | `_ws/_fx_picture_click.py` 四条 |

---

## 7 新线起手动作（第一小时）

```bash
# 1 建 worktree（分支名与目录名建议而已，按 BRANCHES.md 的命名风格改）
cd C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth
git worktree add D:/errasynth-ws/fx-ui -b ws/fx-ui main

# 2 构建树（脚本会自己 configure，约多占 1 GB）
powershell -ExecutionPolicy Bypass -File scripts\build-line.ps1

# 3 抓一份基线图，存成 _ws/shots_skin/fx_baseline_<HEAD 前 7 位>.png
```

然后按这个顺序读，不要跳：

1. `Source/ui/FxPedals.h` 的头部注释（1–45 行）—— 这一页的设计意图全文在这里，尤其是「no pedal opens」「a board is read across rather than unfolded」这两句，是现在这套结构的理由；
2. `docs/FX_AUDIT_REPORT_20261011.md` —— 上一轮把这一页拆开量过的完整报告，含修法与量测陷阱；
3. `docs/UI_GAP_BACKLOG.md` 的 §「FX 页（踏板板）」（`docs/UI_GAP_BACKLOG.md:519` 起，约 260 行）—— 这一页的账本，F-1 系列每一条都带 `文件:行`；
4. 本文 §3。

**动手前必做**：现量 `git log --oneline main..<你的分支>` / `<分支>..main`，对齐后再改（仓库无 remote，「拉新」= 把各线独有提交合进 main）。

---

## 8 需要 erra 拍的板

这六个问题不回答，重设计就只能做 §5-A（修细节）。**按这个顺序答**，前面的决定后面的：

1. **这一页的信息结构要不要动？** —— 保持「一条链 + 一条带」（§5-A/B），还是允许换（§5-C）？
2. **屏上参数太少是不是问题？** —— 现在卡面 9 个、详情带 22 格，引擎里 116 个。如果 erra 觉得「够用」，那就是 A；如果觉得「选了一只踏板才看见它的旋钮」这件事本身就是问题，那是 B 或 C。
3. **十张卡要不要等宽？** —— 现在等宽 99px（`kPedalW = 80` 是下限，实际按宽度均分）。选中卡变宽是一种可能，代价是链序拖拽的落点算法要改。
4. **能不能滚？** —— 这一页现在**没有 Viewport**（§3.1）。不滚 ⇒ 299 是死的，任何更重的版面都要在这 299 里挤；能滚 ⇒ 结构改动，且所有像素探针的坐标基准要重做。
5. **视觉语言** —— 继续 neu 的软阴影，还是 FX 页要自己一套（§5-E）？这一条会决定改动量是「几百行」还是「整页重画」。
6. **`flat` 那套要不要一起维护？** —— 现在 FX 页 11 处 `neu::` 分支，两套都要成立。如果 erra 说 FX 页可以只保 neu，改动量减一半，但皮肤系统里 `shape: flat` 的皮肤就会在这一页失效。

答完之后，把答案写回本文（或另建一份决议记录），再开工 —— 理由是上一轮 FX 那批改动（10-06 / 10-07 那一批十来个提交）全部是 erra 看图逐项拍板的，一次没拍就动手的两次都返工了。
