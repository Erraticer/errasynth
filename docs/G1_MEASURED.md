# G1 实测（DIST · PHAS · SHIFT）

`ws/fx-g1`，2026-11-17。数字全部来自装好的**独立版**（`D:/errasynth/ErraSynth.exe`），
用 `ERRA_SYNTH_TAB=FX` / `ERRA_SYNTH_FX_PEDAL=<vital 名>` / `ERRA_FX_DRAWER` 在窗口出现
之前选定踏板与抽屉状态，再读应用自己发布的 trace 与像素。

---

## 0. 先纠正两个会算出相反结论的坑

**① 窗口不满宽时，页面按 0.75 画。** FX 页的设计尺寸是固定的 1062×311，整页被一个变换
缩放，所以 `detail screen … 777x99` 并不是"带子被压成 99"，而是 1036×131 的带子在
0.75 下的投影。把窗口拉到 1062 宽，`drawercells placed 4 of 4 drawer 886 0 148 131`
与 0.75 那次的 886/148 一模一样 —— 说明**布局从来没变，变的只有画多大**。

**② trace 里的 screen 矩形会冻在发布时的那次变换上。** `strip resize` 只在 strip 的
**local** bounds 变化时发，而缩放不改 local bounds；`detail screen …` 更是由
`traceDetail()` 发一次就锁（`dumpedSlots_`）。所以裁图不能按 trace 的 screen 矩形算，
要按像素找：带子上下各有一条铺满整行的 gutter（`(224,230,239)`），带子就在两条之间。

测量脚本在 `_ws/`：`_g1_band.py`（定位 + 裁图 + 抓 trace）、`_g1_size.py`（窗口尺寸）、
`_chip_measure2.py`（chip 文字）、`_cap_measure.py`（抽屉题注）。

---

## 1. DIST：33px 的取舍（需 erra 拍板）

带子 131px 的分配，实测与源码一致：

```
头行 kHeaderH 18  +  曲线 80  +  缝 kFreqGap 3  +  频响条 kFreqH 30  =  131
```

- 滤波器在 **OFF**（默认）时，那 33px 是一条几乎空的格线 —— 响应曲线是平的，
  只有两条极淡的虚线。33px 换来的是"没有东西"。
- 滤波器在 **PRE/POST** 时才有内容（`band_dist_pre_d1.png`）。
- 抽屉开着时曲线宽 814（`fxhead row 3 3 814 18  … order 697 3 116 18`），
  关着时 962。

**两个方案**（对比图 `_ws/shots_g1/dist_33px_options.png`，真像素合成）：

| | 曲线 | 频响条 | 代价 |
|---|---|---|---|
| **A 都留**（现状） | 80px | 独立 30px 条 + 3px 缝 | 曲线只有 80px；OFF 时 33px 空着 |
| **B 并进曲线底部** | **113px**（+41%） | 同一矩形内，底部 30px 压成半透明 | 两条曲线共用一个矩形，靠深浅区分 |

任务单里还列了第三种「只留频响条」。按字面理解是去掉转移曲线 —— 那是 DIST 的身份所在，
所以没有画进对比图；如果 erra 的意思是「只在滤波器开着时才占这 33px」（即 OFF 时曲线
自动拿回 113px），那它是 B 的一个变体，比 B 更省事、也不会有两条曲线重叠的读图问题。

---

## 2. DIST：type chip 的六个名字

chip 设计尺寸 **142×18**（`type 3 3 142 18`），两端各 18px 步进箭头，中段
**106×18**（`mid 21 3 106 18`），名字画在中段再内缩 3px 的 100px 框里居中。

六个名字逐个上屏（`distortion_type` 0..5）按墨迹量宽：

| type | 名字 | 实测宽 |
|---|---|---|
| 0 | Soft Clip | 39.9 |
| 1 | Hard Clip | 42.5 |
| 2 | Linear Fold | 50.5 |
| 3 | Sine Fold | 41.9 |
| 4 | Bit Crush | 41.9 |
| 5 | **Down Sample** | **63.8** |

最长 63.8 落在 106 中段里，**两侧各余 21.4px**（对 100px 文字框是 18.1px），不会截断。
`chipW = jmin(142, row 宽 × 0.46)`，要开始截断得 row 窄到 230 以下；带子这一份最窄也
是 814，够不着。**这一项没有问题，不需要改。**

---

## 3. DIST：BYPASS 态

**不压 30px 条。** `fxview::drawBypassed(g, r)` 收到的 `r` 是 `plot_` 已经扣掉头行与
频响条之后的曲线矩形（`Visualisers.h` 的 `resized()` 先 `removeFromTop`、再
`removeFromBottom`），词是居中画在这 80px 里的，垂直中心离条还有 15px。

**但会压在 drive 竖轨的把手正中**，而且不是偶发：词心 = `r` 的水平中心，竖轨 =
`plot_.getCentreX()`，两者同一个 x。实测放大图 `_ws/shots_g1/_dist_bypass_zoom4.png`
读出来是 `BY⊙ASS` —— 把手把 "P" 盖掉了，竖轨槽从字里穿过去（槽画在词之前，把手画在
之后）。

候选改法（都需要 erra 定，因为这是视觉取舍）：
(a) 关掉时**不画**竖轨和把手（旁通的踏板本来也不该给一个可拖的把手）；
(b) 词往上/下挪半个把手位（本视图局部改，不动公共层）；
(c) 让 `fxview::drawBypassed` 自己避开竖直中线 —— 那要提公共层，且会影响另外九张图。

---

## 4. PHAS：抽屉里的两个列表（**已改**）

`drawercells placed 8 of 8 drawer 652 0 382 131`，八格分两组：
`652`（SOURCE、TEMPO 竖排）、`728`（FREQ）、`810`/`886`/`962`（CENTER、DEPTH /
FEEDBACK、OFFSET / BLEND）。

- **有两处空洞**：`728,67` 和 `962,67`。三格一组排两行必留一个空格，五格一组同理，
  读起来像缺件而不是留白。
- **`SOURCE` 和 `TEMPO` 是列表**（`Tempo ▾` / `8/1 ▾`），正是 DELAY 已经搬上图的那一对。

已按 DELAY 的模板（`delayLayout()` + `FxDelayView` 的 `Chip/layoutChips/drawHeader/
chipAt/openList/applyChoice`）改：

- `phaser_sync` / `phaser_tempo` 变成图上 18px 行里的两个 chip；`phaser_frequency`
  仍是旋钮（连续量），腾空时第二个位置改成读数（`125 ms` / `1.50 s` —— 它是指数型秒数，
  vital 的单位串就是 `" secs"`，不是赫兹）。
- `divisionWord()` 按**值**索引（`delay_tempo` 那次八标签全错的教训）；`applyChoice()`
  写完重跑 `layoutChips()`（`sync` 决定第二个 chip 是分频还是读数，形状会变）。
- `phaserLayout()` 八格变六格，并成一组：`columnsFor(6) = 3` 列 × 2 行，满格，
  两处空洞消失。组名在这个带上本来就不画（`bandShowsGroupHeaders` 只有压缩器），
  所以并组不可见。抽屉 382 → 224 宽，**图从 500 宽涨到 744**。
- 自检（`ERRA_FX_SELFTEST=1`）：`fxphashead chips N live M hits M`（hits 必须等于 live），
  以及 `fxphashead … free+1/4 -> sync 1 tempo 8`（腾空时选分频要真的切到 Tempo）。

---

## 5. SHIFT：没有可搬的列表

`drawercells placed 10 of 10 drawer 564 0 470 131`，四组 `SHIFT(2) / STEREO(3) /
DELAY(4) / OUTPUT(1)`，六列：`564`(2) `646`(2) `722`(1) | `804`(2) `880`(2) `962`(1)。

- 抽屉里**一个列表都没有**，全是旋钮和两个两值方块（`DIRECTION`、`MONO INPUT`）。
  按"列表上图、连续量留抽屉"的规则，这一只没有东西要搬。
- 两处空洞：`722,67`、`962,67`。并成一组十格是 5 列 × 2 行满格，但会去掉三条组缝；
  没动 —— 组缝在这一只上是有意义的（SHIFT / STEREO / DELAY / OUTPUT 是四件不同的事），
  要不要合并请 erra 定。
- 图很空：垂直中线加两个小 puck，右上一对 `L 0.00 Hz` / `R 0.00 Hz` 读数。

---

## 6. 三只都适用的检查

**(a) 该搬上图的下拉** —— 只有 PHAS 有（见第 4 节，已改）。DIST 的两个列表
（`type` / `filter_order`）早就在头行上；SHIFT 没有列表。

**(b) 抽屉题注在 72px 格里** —— 三只**全部放得下，无重叠**。按墨迹量：

| 踏板 | 格数 | 最宽题注 | 两侧余量 |
|---|---|---|---|
| DIST | 4 | `RESONANCE` 53.2 | +9.4 |
| PHAS | 8 | `FEEDBACK` 45.2 | +13.4 |
| SHIFT | 10 | `DELAY BALANCE` **61.8** | **+5.1** |

SHIFT 的 `DELAY BALANCE` 是全场最紧的，但仍有 5.1px。对照 G3 的发现：REV 的
`HIGH SHELF CUTOFF` ≈ 93px 压在 72px 格里溢出 21px —— 那才是真溢出，我这三只没有。

**(c) 把手是否都走 `fxview::drawHandle`** —— 三只都走。
`FxPhaserView` / `FxShiftView` 直接调；`FxDistortionView` 的 `drawRailHandle()` 内部也是
调它。DIST 里另有一个 `drawEllipse`（`drawModRing`），那是调制来源的圆环，不是把手。

---

## 7. 还等 erra 拍板的

1. **DIST 的 33px**：A 都留 / B 并进曲线底部 / 或"只在滤波器开着时才占"。
2. **DIST 的 BYPASS 压把手**：三选一（见第 3 节）。
3. **SHIFT 的四条组缝**要不要合并（能消掉两处空洞，但四组是有意义的）。

## 8. 已提公共层（`docs/SHARED_REQUESTS.md` §G1）

`claimedParams()` 要收下搬到图上的列表参数。搬上图之后它们不在 layout 里了，
`ErraSynthEditor.cpp:6953` 的 catch-all 会把它们塞进 SETTINGS 的 MORE 面板 ——
DELAY 五个、PHAS 两个，一共七个参数会多出第二份控件。

---

## 9. 装机后验收（`head=f83abdd`，三目标 23:47:01 / 23:51:32 / 23:54:04）

命令：`python _ws/_g1_phas_accept.py`（`ERRA_FX_SELFTEST=1 ERRA_FX_DRAWER=2 ERRA_SYNTH_FX_PEDAL=phaser`），
窗口先拉到 1062×729 逻辑（缩放 1.5044），否则 `detailH = jlimit(0,131,h-168-6)` 把带子压到 99px。

    strip resize  local 0 0 1044 305  screen 6 48 783 229
    fxphashead chips 2  live 2  hits 2  free+1/4 -> sync 1 tempo 8
    fxphashead row 3 3 962 18  [phaser_sync 'FREE'] 6 4 40.3753 16  [ '125 ms'] 51.3753 4 49.094 16
    fxphashead row 3 3 962 18  [phaser_sync 'TEMPO'] 6 4 51.7292 16  [phaser_tempo '8/1'] 62.7292 4 30.7405 16
    drawercells placed 6 of 6 drawer 810 0 224 131
        [0]810 0 72 63  [1]810 67 72 63
        [2]886 0 72 63  [3]886 67 72 63
        [4]962 0 72 63  [5]962 67 72 63

四点结论：

1. **六格 3×2 是满的**。抽屉宽 224（原 382），画面因此从 500 涨到 744 宽。
   原来 8 格时 (728,67) 与 (962,67) 两处永久空洞因为分组消失而消失。
2. **两个卡片都可点**：`live 2` 表示两个都有 `param`，`hits 2` 表示各自中心都能被
   `chipAt` 命中。Free 态第二个是**无 param 的纯读数**，`chipAt` 会跳过它 —— 这是
   `chipAt` 只认 `param` 非空的设计，不是漏点。
3. **`applyChoice` 真写进引擎**：`free+1/4 -> sync 1 tempo 8`。把 tempo 从 Free 拨到
   1/4 会顺带把 sync 打开（`phaser_frequency` 是周期，不打开 sync 那个值没意义）。
4. **形状键有效**：控制口写 `phaser_sync` 0↔1，**不碰窗口**，行就重新发布成
   「FREE + 125 ms」/「TEMPO + 8/1」，两次都换了宽度（40.38 / 51.73）。

### 验收抓图抓出的真 bug（已在 `c985d25` 修掉）

第一轮抓图和 trace 打架：trace 说 FREE，画面还画着 TEMPO；再写回 1，画面才变 FREE
—— 正好差一次状态变化。原因在 `FxPhaserView::syncFromEngine` 的提前返回分支：

    if (s.sameAs (shown_)) { if (shapeKey() != rowKey_) layoutChips(); return; }

`layoutChips()` **不重绘**，标签是 `paint` 从 `chips_` 画的，而这个分支在函数底部的
`repaint()` 之前就 return 了。所以只有在别的东西逼一次全量重绘时字才跳过来 ——
用控制口写、读 patch、点卡片三条路全中。

判据：`md5` 四张截图，三张与上一状态逐字节相同；改用「按像素量第一张卡片右边界」
（FREE 56.38 / TEMPO 67.73 design，差 11.4px）复判，才确认是画面滞后而不是命名错。

**DELAY 同一处有一模一样的滞后**（`FxDelayView::syncFromEngine`，`Visualisers.h:13865`），
属 G2 的文件，本单没动，只在这里留证：一行 `repaint()` 即可，与 PHAS 的 `c985d25` 同形。

证据图：`_ws/shots_g1/phas_evidence.png`（三行：Free / Tempo / 抽屉开六格）。

---

## 10. DIST 去掉常显的 drive dB 底板（`a8cf879`，2026-11-18）

用户看片：`Sine Fold` 卡片下面又出现一块带底色的 `30.0 dB`，跟上面 DRIVE 旋钮读的是
同一个数，压在半个曲线族的起点上。

来源：`FxDistortionView::drawPlot` 里**无条件**画的一块底板
（`plate = {r.getX()+4, r.getY()+2, w, 14}`，`kTextBg` 铺 0.80 + `kOffText` 写字）。
已整块删除。**保留**的是 `drawRailHandle()` 里那颗跟 puck 走的气泡 —— 它只在
悬停/拖动时出现，是拖动过程中唯一看得见数的地方，跟常显的那块不是一回事。

复现与验收状态必须对齐，否则会得出"曲线没了"的错误结论：

| 参数 | 值 | 说明 |
|---|---|---|
| `distortion_on` | 1 | 关着时 `drawBypassed` 把曲线画成直线，看起来像功能坏了 |
| `distortion_type` | 3 | Sine Fold |
| `distortion_drive` | **30** | 范围 `-30..30`，用户那张图就是打在最大 |

对比图 `docs/G1_DIST_DB_REMOVED.png`（改前 = 截图，改后 = 装好的二进制现拍）。

---

## 11. 关着时不画把手（erra 选 (a)，`6dba208`，2026-11-18）

**根子在 `rebuildGrabs()`，不在两个绘制点。** 旁通时把手照样生成，于是 DIST 的
rail puck 正落在 `drawBypassed()` 居中的那个词上，4x 读出来是 `BY⊙ASS`。

改法（一处，三只踏板）：`rebuildGrabs()` 的提前退出里加旁通条件 ——
DIST `! shown_.on`，PHAS / SHIFT `! shown_.running`。这样

- **不画**：两个绘制点都靠 `! grabs().empty()` 把门，自然都不画了（DIST 旁通分支里那句
  显式调用随之删掉，问题只留一个主人）；
- **也不可点**：`grabAt()` 见空 grabs 直接返回 -1 —— 看不见却还能拖的把手比丑更糟；
- **打得开**：`on` / `running` 本来就在 `sameAs()` 里，重新打开时下一拍 `shown_ = s`
  → `rebuildGrabs()` 走普通路径把把手装回来。

### 实测（装好的二进制，`head=fbd32da`）

同一套鼠标注入、同一个落点（画面中线，纵向拖 40 design px）：

| 状态 | `distortion_drive` | 判定 |
|---|---|---|
| 关（`distortion_on=0`） | 30.0 → **30.0** | 没动 ✓ |
| 开（`distortion_on=1`） | 30.0 → **-11.379** | 动了 ✓ |

第二行是让第一行有意义的对照：同一套注入在开着的画面上确实能拖动，所以"没动"是旁通
规则，不是注入失灵。词的特写见 `docs/G1_BYPASS_NO_HANDLE.png`（改前 `BY⊙ASS` / 关着干净 /
开着有环 + `-11.4 dB` 气泡）。

PHAS 同态复核：`phaser_on=0` 时 `BYPASS` 干净、无点（`_ws/shots_g1/phas_off_word_3x.png`）。

### 没改的

COMB 等另外六张图是同一形状（把手照画、词最后压在上面，`Visualisers.h:15900` 一带），
属别的单子，只在这里记一笔：同一个一行判定的改法适用。

---

## 12. DIST 的滤波器显示：现状为什么不舒服，以及"做成一层"的三个方案（2026-11-18）

用户的意见：`filter 显示不是很舒服`，`希望是不在最底下显示，能不能作为一个层`。
本节只记测量与方案，**代码未动**，方案图 `docs/G1_DIST_FILTER_LAYER_OPTIONS.png`。

### 12.1 现状的三条硬账

| 事实 | 数字 | 出处 |
|---|---|---|
| 带子高度被切成三段 | `131 = 18 (头行) + 80 (曲线) + 3 (缝) + 30 (滤波条)` | `FxDistortionView` 的 `kFreqH = 30` / `kFreqGap = 3` |
| 30px 装 60dB 窗口 | `kRespTop = 26`、`kRespBottom = -34` ⇒ **2 dB/px** | 同上 |
| 拐点在横轴的哪里 | cutoff note 100 = **2.64 kHz**，log 轴上位于 **71%**；右边只剩 29% 的宽度去落 34dB | `fxview::xForHz`（20 Hz–20 kHz） |
| 高 Q 时峰值贴顶 | reso 1.0 ⇒ Q 16 ⇒ **+24.08 dB**，离窗口顶 1.92 dB = **0.96px** | 源码注释已记（`cornerPoint()` 里夹 6px 的原因） |
| 把手尺寸与条高 | `drawHandle` 直径 ~12px，**占 30px 的 40%** | 与 80–110px 的画面共用同一个画法 |

三条合起来就是"不舒服"的来源：**一个自带边框的第二张图、窗口被压到 2dB/px、拐点永远在右边 29% 里、把手比条还大**。
观感上它不是"曲线的一部分"，而是"曲线下面又挂了个控件"。

同时它把 **33px 从转移曲线手里拿走**（曲线只剩 80）。条若消失，`plot` 回到 `131 - 18 = 113`（+41%）。

### 12.2 三个"层"的方案

共同点：底部条连同 3px 缝一起消失，画面回到 113 高。差别只在"层"怎么画。

| | A 遮罩层 | B 混合层（推荐） | C 悬浮层 |
|---|---|---|---|
| 静止时 | 被切掉的那一半染成 accent 10% + 底边一个拐点手柄 | 同 A | **什么都没有**，只有一个 10px 缺口手柄 |
| 指针在画面上 | 不变 | 在那层里淡入响应曲线 + 倍频刻度（100 / 1k / 10k） | 响应 + 刻度临时铺在画面下 45% |
| 能读到 | 哪边被切、拐点在哪 | 同上 + 形状、频率数字 | 同 B，但只在一瞥之内没有 |
| 画面高度 | 113 | 113 | 113 |
| 代价 | 没有 Q 的形状 | 层里同时有一条曲线和一条转移曲线（已把它压到画面下 55%，不交叉） | 静止时**不可一瞥**，截图/评审看不到 |

### 12.3 必须一起决定的两件事

1. **横轴矛盾**。画面的横轴是**输入电平**，滤波响应的横轴是**频率**。任何叠进画面的层都有这个矛盾；
   缓解办法是"层只读区域、不给刻度，刻度只在悬停时出现"（B 的做法）。这不是能靠画法消掉的，只能选一个诚实的说法。
2. **手势冲突**。现在拐点是一次两维拖动（横 = cutoff，纵 = Q，`kResoDragGain = 0.5`），因为它在**自己的框**里。
   一旦进了画面，纵向就是 DRIVE 导轨的地盘（整条中线都能拖）。两条出路：
   - 缺口手柄只做**横向**（cutoff），Q 留给抽屉里的 `filter_resonance` 旋钮（已是完整控制）；
   - 或者手柄保留两维，但 hit test 必须**手柄优先于导轨**，且手柄只有 12px 半径。

   前者更干净，后者更省一次点击。**未定，等 erra 选。**

## 13. 落到代码：DIST 的滤波器变成画面里的一层（erra 三条裁决，2026-11-18）

`5530f47` 实现 → `1c73f3c` selftest 起点 → `234e665` 洗色加深 → `2ee47fe` 梯子收成一个函数。
三条裁决原话：

> 悬停时那条响应曲线，我建议去掉　刻度只在悬停出现　。　BP 那个"洞"的边缘倾向不画

对应到代码，三句话：

| 裁决 | 实现 | 为什么这样最省 |
|---|---|---|
| 悬停也不画响应曲线 | 层里**没有**任何曲线；形状只剩洗色的软硬 | 洗色的软硬本来就由 Q 决定（`respDb` 的峰是 `20log10(Q)`），再画一条曲线是同一件事的第二个说法 |
| 刻度只在悬停出现 | `pointerIn_`（`mouseMove`/`mouseExit` 置位并 `repaint()`），静止时画面上**一个数字都没有** | 静止态因此不是"图表"，这也是它敢和转移曲线共用一个矩形的前提（`resized()` 的旧注释被这条明确推翻，注释里写了理由） |
| BP 的洞不画边 | 不画任何边线；洞是"洗色为零"自然出现的 | 画边就要给一个没有物理对应的边界定位置，而洗色本身就说明了洞在哪 |

### 13.1 实测（装好的二进制，`head=61b8e29+merge`，`exe d4bd0602… / dll c9113ecf… / vst3 1d885e4c…`，两个 VST3 落点同 md5）

`ERRA_FX_SELFTEST=1`，`python _ws/_g1_dist_layer.py`（探针全文见 `_ws/_accept_g1_dist_layer.txt`）：

```
corner-selftest  cut 100.00 -> 107.46   x 682.8 -> 742.8  (moved 60.0 for dx 60)
                 reso 0.500 -> 0.500    (moved 0.000 for dy -20)   y 122.0 -> 122.0
                 view 0 0 968 131   plot 3 21 962 107   layer 3 69 962 59
                 wash 794.0 -> 854.0    (moved 60.0)   peak 7.74 dB   q 2.44
                 hit 1   miss -1   drop-grip distortion_filter_cutoff
```

- `plot 962x107`：转移曲线从 80 回到 **107**（131 − 18 − 6），**当初被底部条拿走的 33px 回来了**。
  这条同时把 §1 那个"33px 取舍"关掉：不用再选，条没了。
- 横拖 60px 拐点走 60.0px（对数轴不再吃掉 7%，因为出去和回来走同一个映射）；
  竖拖 −20px 共振走 **0.000**，y 也不动 —— 选择一（只横拖）成立。
- 洗色的前沿和拐点同 dx 移动（794 → 854），画面没在骗人。
- 三种 blend 各拿走哪一段（与"滤波器 OFF"的同一帧逐列相减，**不是**找颜色）：

| blend | 拿走 | 洞 |
|---|---|---|
| LP 0 | 高那头，从 design **783**（81%）起 | 无 |
| BP 1 | 两头都拿 | design **680..802**，**122.3 px**，占画面 13% |
| HP 2 | 低那头，从 design 1 起（整条左端） | 无 |

- 刻度：底部条带内实测 **233 / 551 / 874**，`xForHz(100/1k/10k)` 预期 **224 / 545 / 866**
  （差 8~9px 是"取的是词的中心、不是那根 1px 线"）。
- 指针在画面外：同一位置三个窗口**全空**，整帧 md5 不同。
- 滤波器移出链路：`OFF → ON → OFF` 回来后画面 **0 px 差异**（层不留痕）。

证据图：`docs/G1_DIST_FILTER_LAYER.png`（五行：三个 blend + 悬停有刻度 + 移出无刻度，
刻度另配三个 2.5x 窗口）。图上所有数字由 `_ws/_g1_dist_layer.py` 写进
`shots_g1/dist_layer_metrics.json`、`_ws/_g1_dist_sheet.py` 读出来，**不是手抄的**。

### 13.2 探针自己踩的五个坑（都会给出看似合理的错误数字）

1. **"第一个不是背景的列"不是洗色的起点**：底板的颜色 `(230,220,227)` 与背景 `(232,236,244)`
   只差两级，加上转移曲线自己的淡填充，探针会报"洗色从 design 1 开始"——三种 blend 和关掉
   滤波器时都一样报，这是坏探针的典型长相。改成**与同状态、滤波器 OFF 的帧逐列相减**。
2. **行必须避开把手**：把手画在 y 95..113，而滤波器 OFF 的帧里没有把手，于是它成了"只有
   开滤波器才有的差异" —— 第一版因此给 LP 和 HP 也报出"洞"。量洗色的行改成 30..90。
3. **坐标要用中线标定，不要用底板**：中线画在 `plot` 的中间（design 484），是帧里唯一一个
   确定位置的暗列；量出来 view 左沿 91.9px。用"背景连续 10 列"会落在画面里 16 design px 处。
4. **悬停计时夹在两条线之间**：0.05+0.15s 拍到的是指针进来**之前**的帧（md5 与未悬停帧完全相同）；
   1.0+0.5s 则把闲置 tooltip（"Drag the centre line up and down…"）拉上来，正好盖住中间的 1k。
   实测可用的是 **0.30+0.20s**：重绘已完成、tooltip 的 700ms 还没到。
5. **OFF 那一步会把 `filter_order` 置 0**：之后的悬停段必须把 order 置回 1，否则整层不画，
   探针会一本正经地报"刻度从未出现"（真因是指令顺序，不是代码）。

### 13.3 没动的

- **洗色 15%** 仍是我按像素定的（10% 时与转移曲线自己的填充同强度：15 vs 12 级绿）。
  erra 没否决，也没确认，列在这里。
- **SHIFT 仍无代码改动**（四处接缝等裁决，见 §5）。
- 刻度是三根 1px 线 + 10px 字，alpha 0.34/0.52，静止态不画；要更亮的话改这两个数字即可。
