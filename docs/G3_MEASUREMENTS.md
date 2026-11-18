# G3 实测：F.FX · REV · CHOR · EQ

量于 2026-11-17 夜，装着的 `main` 构建（源码与 `d0b7526` 一致，中间十笔只改 docs）。
四只踏板的抽屉全部打开（`ERRA_FX_DRAWER=1`），逐只按 pedal 号取数，不看截图猜。

工具：`_ws/_g3_measure.py --pedal <name>`（本组新写的，放在 `_ws/`，不入库）。
它做的三件事：起进程前用 `ERRA_SYNTH_FX_PEDAL` 定住踏板（不碰鼠标）、按 **pedal 号**取
`detail screen` 行（`newest_detail` 会拿到最后画的 EQ，不能用）、存整页图 + 带区 3x 裁图。

## 一、四个抽屉的实测数字

带区的布局空间是 **1036×131**，屏幕渲染 777×99（×0.75；窗口在 150% DPI）。
抽屉格 72×63，格间 4，组间 10。

| 踏板 | 格数 | 列数 | 抽屉宽 | 图宽 | 抽屉占带区 |
|---|---|---|---|---|---|
| F.FX（Analog 等七种模型） | 8 | 4 | 312 | **656** | 30% |
| F.FX（Formant） | 13 | 7 | 546 | **422** | 53% |
| REV | 12 | 6 | 476 | 492 | 46% |
| EQ | 12 | 6 | 464 | 504 | 45% |
| CHOR | 10 | 6 | 470 | 498 | 45% |

`drawercells placed N of M` 四只全部 `N == M`，**没有一格叠在另一格上**。
`ffxbar` 出现 **0 次** —— F.FX 顶部那条模式显示确实删干净了。

## 二、四条第一手问题

### 1. REV：最右两格的题注比格子宽，压过组缝（→ 公共层，已提）
`LOW SHELF CUTOFF` / `HIGH SHELF CUTOFF` 是 17 个字符，72px 的格放不下。
`FxPedals.h:2438` 那句「72 是十套布局里最宽的题注加边距」是按旧名字 `HIGH SHELF G`
（12 字符 ≈ 66px）算的。溢出约 21px：左边那条压过组缝进到邻列，右边那条顶到面板圆角边。

根因不是格宽，是 **REV 五个组却没有组标题行**：`bandShowsGroupHeaders()` 只认
`"compressor"`，所以 REV 每个题注都必须自带组名。加上 `"reverb"` 之后
`applyGates()` 里的 `shortenCaptions()` 会自动把五组的公共首词摘掉
（`SHELF CUTOFF` / `SHELF GAIN`，12 字符 ≈ 66px，正好回来），宽度一像素不用改。
已写入 `docs/SHARED_REQUESTS.md` G3 小节，状态待处理。

### 2. EQ：三个模式格是空心的方块（→ 公共层，已提）
`LOW MODE` / `BAND MODE` / `HIGH MODE` 画成一个没有勾、没有字的圆角方块。
参数表里它们的取值都是词（`Shelf` / `High Pass` / `Notch`），`SwitchCell::paint()` 的
第一行 `if (! chip_) return;` 让抽屉形态把词丢了。详见 `SHARED_REQUESTS.md`。

### 3. CHOR：刻度画在图的顶边，压在 `depth 0-30 ms` 上（→ 本组已修）
`FxChorusView::drawPlot` 里 `auto foot = r; foot.removeFromBottom (13.0f);` **丢掉了返回值**，
于是 `foot` 实际是「去掉底部 13px 后剩下的上半部分」：刻度画在顶边，
`depthArea()` 已经为它留出的底部 13px 反而空着（图上能看见一条没有内容的横带），
头一个刻度「2」正好落在 `depth 0-30 ms` 这行字上。

修法：留住返回值，刻度落回底部条；`depth 0-30 ms` 移到图顶那 9px 内缩里 ——
它说的是竖轴（三条横线），和底部那排横轴数字不是一回事。
提交 `f252cc7`，只动 `FxChorusView::drawPlot`，几何一像素没改。

### 4. F.FX：切到 Formant，图一帧之内少 234px（→ 要 erra 拍板）
| | 格数 | 列数 | 抽屉 | 图 |
|---|---|---|---|---|
| 切换前 | 8 | 4 | 312 | 656 |
| 切换后 | 13 | 7 | 546 | 422 |

抽屉不是变宽一点，是 312 → 546（+75%），而且它的左边界从 722 跳到 488，
**向左长**；曲线从 656 压到 422，一帧到位，没有过渡。

可选的三种收场：
- **接受**：换模型本来就是一次大变化，曲线形状也一起变了，宽度的跳变跟在它后面读。
- **给过渡**：让抽屉宽度在 ~150ms 内从 312 走到 546。这活在 `FxDetail`（公共层）里，
  要主会话做，且 `resized()` 每帧都要重排格子，得确认不抖。
- **预占**：F.FX 的抽屉永远按 7 列给宽度，另七种模型下也不缩回 4 列。不跳了，
  但另七种模型白白少 234px 图 —— 不建议。

## 三、F.FX 三条待办的答复

1. **8 → 13 跳变**：数字见上（−234px 图 / +234px 抽屉）。
2. **`MODEL` 组放最前是否合理**：它已经独占一列。`{ "MODEL", { model, style }, 2 }` 在
   `gcols = (n + 1) / 2` 下算 1 列，两个下拉上下叠放，x 相同（722 / 722），四条旋钮列里
   没有混进下拉。所以「下拉和旋钮混排」这件事在横向上并不存在；剩下可争的只是**顺序**
   （最前 / 最后）。现有代码里有理由：`style` 的标签表跟着 `model` 走
   （`getNumStyles()` 按模型给列表，Formant 两个、Comb 四个），倒过来读就是「先挑风格、
   再挑它属于哪个模型」，所以 MODEL 在 STYLE 前面；而 MODEL 组在最前，是它读起来像这一列的头。
   要改顺序是一行的事，等 erra 一句话。
3. **`filter_fx_mix` 不在抽屉里 —— 是的，不是漏了**：它在 `pedalSpecs()` 里作为该踏板的
   mix 参数声明（`FxPedals.h:305`），画成卡片正面的 mix 条；`fxpedals::claimedParams()`
   把它算进去，正是为了不让兜底页再给一份。十只踏板同一套（`distortion_mix` /
   `compressor_mix` / `eq_mix` / `reverb_dry_wet` …）。

## 四、任务单里两处需要更正

- **EQ 的视图不是 `FxBandResponseView`**，是 `FxSectionStackView`（`Visualisers.h:13098`，
  `PedalView::sections` 建它）。`FxBandResponseView`（12426）现在**没有任何踏板在用** ——
  `PedalView::band` 在 `pedalSpecs()` 里一次都没出现，12652 行的注释说它原本画
  `chorus_cutoff`。所以「改 EQ 前先问 G2」这条不成立，EQ 这只没有共用面。
- **`eqLayout()` 的真名是 `equalizerLayout()`**（`PanelLayouts.h:986`）。

`FilterResponseView` 那条共用关系是对的：`FxPedals.h:2094`（F.FX）和
`ModuleTrain.h:3586`（OSC 页 FILTER 列）都在建它。本组到这一轮为止没有改过 F.FX，
所以 OSC 页没有受影响的可能；下一轮动 F.FX 时按任务单验。

## 五、另外看到、但没动的

- **EQ 的中间那段，图里叫 `MID`，抽屉里叫 `BAND`**（`drawBandLabels` 按前缀挑词：
  `eq_band_` → `MID`；抽屉题注来自参数名 `band_*` → `BAND MODE` / `BAND CUTOFF`）。
  布局的组名其实也是 `MID`，所以不一致只在题注这一层。
- **五格组在 2 行的抽屉里会留一个洞**：CHOR 的 `VOICES`（3 格 2 列）右下角、
  F.FX 的 `FORMANT`（5 格 3 列）都空一格。是 2 行网格的算术结果，不是漏排。
- **抽屉开着时没有组标题行**，组与组之间只有一道缝（`kHeaderH` 11px 在 2 行 131px 里放不下）。
  这正是 REV 题注必须自带组名的原因，也说明第二件事（加标题行）能一并解决它。

---

## 六、2026-11-18：F.FX 的 Q + EQ 关着不画把手

两笔都合过 `main`（`857fe2a` / `aea4dd8`），三个目标 `exit=0`，装机版复验过。
落点：`Visualisers.h` 的 `filterdraw::qFor`、`FilterResponseView::responseDbAt`、
`FxSectionStackView::rebuildGrabs / drawPlot / drawBandLabels`。

### 1. F.FX 的 Q：一条线性式换成五条真映射

原来 `0.5 + 9.5 r`。新的是 `filterdraw::qFor(model, style, r)`，每条都在注释里标了
引擎出处（`sallen_key_filter.cpp:249-250` 等，见表 `docs/G3_FFX_Q_VERIFY.md`）。

`resonance = 0.5` 这一档的对照（峰高 = `20 log10 Q`，窗口 24/-48 共 72dB）：

| model | 旧绘图 Q | 新 Q | 旧峰高 | 新峰高 | 峰的图上高度 旧→新 |
|---|---|---|---|---|---|
| Analog（SallenKey） | 5.25 | **1.52** | 14.40dB | **3.64dB** | 20% → **5%** |
| Dirty | 5.25 | **1.13** | 14.40dB | **1.02dB** | 20% → **1.4%** |
| Ladder 12dB | 5.25 | **2.05** | 14.40dB | **6.24dB** | 20% → 8.7% |
| Ladder 24dB | 5.25 | **2.90** | 14.40dB | 9.25dB | 20% → 12.8% |
| Digital（DigitalSvf） | 5.25 | **2.44** | 14.40dB | 7.74dB | 20% → 10.8% |
| Diode | 5.25 | **2.74** | 14.40dB | 8.75dB | 20% → 12.2% |

图：`_ws/shots_g3/ffx_q_analog_{before,after}_*_band3x.png`、
`ffx_q_digital_after_after_band3x.png`。

★ **Analog 修完之后几乎看不出共振**（峰只 3.6dB，占图高 5%）。这不是没修对 ——
Sallen-Key 的 Q 上限就是 2.15，`kMaxVisibleResonance` 自己也写着 2.0。要让它看着
像"有共振"，得给它单独放宽窗口（会同时动 OSC 页 FILTER 列），是另一件事。

### 2. EQ 关着时不画把手

判定放在 `rebuildGrabs`：`! shown_.on` 就 `setGrabs({})`，绘制侧的 off 分支直接返回。
试听/看图：`_ws/shots_g3/eq_off_{check,installed}_before_band3x.png` —— 曲线（细）、
`BYPASS` 词、三个 `LOW/MID/HIGH 0dB` 标签都在，**三个圆点没了**。

★ **标签原本会跟着消失**：`drawBandLabels` 原来从 `grabs()[i].at` 取位置，
grabs 一空，`n = 0`，三个词一起没了。改成用 band 自己的 `hz / gain` 算
（和 `rebuildGrabs` 同一套算术）⇒ 开着时位置逐像素不变，关着时词还在。
词是这三条线彼此的唯一区分，不是可拖的东西。

### 3. 视图类记反了（已更正任务单）

EQ 的视图是 **`FxSectionStackView`**，不是 `FxBandResponseView`。后者是
`PedalView::band`，而 `pedalSpecs()` 里**一个踏板都没用它** —— 本轮第一次改动就落在
这段死代码上，图上一看没变化才发现。判据在 `FxPedals.h` 的 `PedalView` 枚举注释：
`band` = chorus 的 pass band，`sections` = EQ 的三个 band。

### 4. 构建：共用树的撞锁，这一轮撞了三次

`12:57` / `13:02` / `13:14` 三轮，都出现对方的进程插进来：

- `ninja: error: opening build log: Permission denied`（`_build_*.txt` 里 `binarydata exit=1`）；
- `LINK : fatal error LNK1104: 无法打开 CMakeFiles\ErraSynth.dir\Source\PluginProcessor.cpp.obj`。

判据：`.ninja_log` 的 mtime 在变 ⇒ 有人在编，不要去抢。等到**连续 30–36 秒无写入**
再起，最后一轮 VST3 单目标（`scripts\build-line.ps1 -Target ErraSynth_VST3`）才成。
`LNK1104` 报的是 obj 而不是 `.exe`，那是另一个 ninja 在写同一个 obj，不是源码错。
