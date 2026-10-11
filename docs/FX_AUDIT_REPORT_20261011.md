# FX 页审计报告 —— 旋钮出框 / 曲线取值 / mod 与旋钮的值

**日期**：2026-10-11
**被审对象**：装机点 `D:/errasynth/ErraSynth.exe`（`55858f0`，15:04 构建，dirty）与 A/B 对照二进制 `_ws/_exe_ref_c5461c8.exe`（10-09）
**取证手段**：git 取证 + 源码 file:line + 新探针 `_ws/_fx_audit_shot.py`（逐踏板真实点选、整窗 PrintWindow 截图、控制口 `mod connect` / `readout`、逐像素测量）
**产物**：`_ws/shots_fxaudit/`（10 张整窗图 + 各踏板详情带裁剪 + A/B 对照图 + `installed_trace.txt`）
**结论一句话**：你报的三件事里，**「旋钮出框」是我今天那次改动造成的，成立**；**「曲线取值不合理」是真的、但早就存在，不是这次改的**（0 dB 画在视图 1/3 高度处）；**「mod 的值和旋钮的值打架」我在代码里看到一台控件上确实有三个量，但没能独立复现你说的那一种，需要你点一下**。

---

## 1 我在 FX 那边到底改了什么

### 1.1 今天（2026-10-11）只改了一条

| commit | 时间 | 改了什么 |
|---|---|---|
| `2f3023b` | 10-11 15:00 | **一行**：`Source/ui/FxPedals.h` 的 `buildCell()` 里给旋钮加 `c->setFloatingReadout (true)`；外加 `ModuleTrain.h` 一处**已经变假**的注释修正 |

实际后果（我提交里就写了）：详情带每个旋钮**常驻的数字消失**，那 12px 归旋钮 ⇒ **dial 37 → 49**。

这不是新发明，是同一件事的第三处、也是最后一处：

| commit | 页面 | 效果 |
|---|---|---|
| `0295965` | OSC 那条 train | 12px 还给行高，**67 → 34** |
| `aa23efb` | `ParamPanel`（dock 的 ENV/LFO/RND + 各标签页） | 旋钮读数改为 hover/drag 浮出，**全局默认 on** |
| `2f3023b` | **FX 详情带** | dial **37 → 49** |

### 1.2 FX 页现在的样子，是 10-06 / 10-07 那一批定下来的（不是今天）

`861226c` `e68165a` `2b14747` `80168ce` `1513613` `8e12696` `3308ed0`（十张图）→ `3c11aad`（踏板面收成「一张图 + 一条 MIX」）→ `9ef728c`（配色家族、EQ 固定 100% MIX、BYPASSED 统一字号）→ `05e21c7`（SHIFT 卡的 BYPASSED 被读数列裁掉）。

**所以：今天我只碰了「详情带旋钮的读数框」，一处一行；十个踏板共用那一条路，所以十个全变了。**

---

## 2 症状①：旋钮太大、超出边框 —— ✅ 成立，就是我这次改的

### 2.1 算术

详情带每行高 60（`FxDetail::kRows = 2`，band 高 125、`kCellGap = 4` ⇒ `rh = 60`，`FxPedals.h:1334`）：

```
改前：60 = 11（caption）+ 12（读数框）+ 37（dial）
改后：60 = 11（caption）+ 49（dial）      ← 读数框没了，dial 吃掉那 12px
```

而带子**纵向没有任何内缩** —— `FxPedals.h:1325` 写的是 `r.reduced (2, 0)`，注释还专门说了 "vertically there is not"。

⇒ **第一行的 dial 圆环正好落在带子的上边缘**（旧版 dial 37 时有 6px 上下余量）。数值上：dial 49 占满整个旋钮区高度（60 − 11 = 49），环的最外沿 = 半径 R = size/2（`ErraSynthLookAndFeel.h:139-141`），**没有余量**。

### 2.2 A/B 实拍（同一台机器、同一只踏板、同一块区域）

`_ws/shots_fxaudit/ab_DIST.png`：**上=旧（c5461c8）／下=新（装机 55858f0）**，
红线 = 带子上边缘（logical y=0），蓝线 = neu 外框线（logical y=2）。

- 旧：每个旋钮下面有 `8.00 st / 50.0% / 1.00 / 0 dB / 0` 常驻读数，旋钮离上边缘有肉眼可见的余量；
- 新：读数没了，旋钮明显变大，**上排 FILTER RESO / MIX 的环顶越过红线**（压在框上），下排旋钮也贴到 caption。

同批还有 `ab_EQ.png`、`ab_COMP.png`。整窗图：`installed_*.png`、`ref_*.png`。

### 2.3 修法

| 方案 | 做法 | 代价 | 备注 |
|---|---|---|---|
| **A** | 撤掉详情带的浮出读数，还原 dial 37 | 一行回退 | 但你要的就是「数值别常驻」⇒ 等于把这次改进扔掉 |
| **B（推荐）** | 保留浮出读数，**给详情带的旋钮显式留白**：cell 高 ≥56 时上下各留 3px ⇒ dial 49→43，环回到 6px 余量 | 只动详情带这一条路（`FxPedals::buildCell`），不碰 train / dock / 页签 | 与旧版视觉余量一致 |
| **C** | 把环 + live 光晕的整体绘制内缩进 cell | 要改 `ErraSynthLookAndFeel::drawRotarySlider`，**全 app 生效** | 顺带修掉所有页面同类的「光晕出框」，风险最大 |

---

## 3 症状②：各曲线的取值不合理 —— ✅ 成立，**但不是这次改的**（真·老问题）

### 3.1 根因：所有图片共用一个 dB 窗口，而它是为「滤波器幅频」挑的

```cpp
// Source/ui/Visualisers.h:5829-5830
static constexpr double kFMin = 20.0, kFMax = 20000.0;
static constexpr double kDbTop = 24.0, kDbBottom = -48.0;
```

`yForDb` 是**整页共用**的（`:5839`），于是：

- **0 dB 落在 `(24 − 0) / 72 = 33.3%` 高度处，不是中线**；
- 实测（逐像素找那条 0 dB 平线，视图高 125 logical）：**0.343**，与算术相符；
- 而且**新旧二进制完全一致**（都是 y=164..165）⇒ 这条**早就有**，跟今天的改动无关。

### 3.2 后果：增益类曲线被压扁

| 参数 | 真实量程 | 在 72 dB 窗口里占的高度 |
|---|---|---|
| `reverb_low_shelf_gain` / `high` | **−6 … 0 dB**（`synth_parameters.cpp:148/152`） | **6 / 72 = 8%** |
| `eq_*_gain` | `DigitalSvf::kMinGain…kMaxGain` | 同上量级，远小于窗口 |
| F.FX / DELAY / CHOR 的滤波器响应 | 幅频 −48…0 dB | ✅ 这个窗口是**为它挑的**，合理 |

⇒ REV 的 shelf 拧到满量程，曲线只动 8% 的高度，读数上「明明动了」、画面上「像没动」；EQ 同理。**这就是"取值不合理"的硬证据。**

（对照组：压缩曲线有自己一套轴，`Visualisers.h:7521` 的独立 `yForDb` + `kMinDb/kMaxDb`，不受影响 —— 说明"每张图该有自己的窗口"这件事项目里已经有先例。）

### 3.3 修法

把窗口从**全局常量**变成**每张图的参数**：
- 增益类（EQ / REV shelf）用 **±15 dB 且 0 dB 落在中线**（或按参数真实量程自动定，从 `detailsFor()` 直接读 min/max，不用手写）；
- 滤波器幅频类（F.FX / DELAY / CHOR 通带）保留 −48…+24。

**最省事且不会再错的做法**：`kDbTop/kDbBottom` 由该图片所绑参数的 `min/max` 推出（`ControlWidgets.h` 的 `detailsFor()` 已经能拿到），这样以后加一张图不会又踩同一个坑。

---

## 4 症状③：mod（下方调制）的值和旋钮的值在打架 —— ⚠️ 需你点一下是哪两个

三个症状里只有这条**我没能独立复现**。代码里一台控件上确实同时挂着**三个量**，三种可能：

### (a) 同一个旋钮上：base / live 两个值

`ControlWidgets.h:350-367`：
- `baseValue()` = 引擎真正持有的值（**collar 环**就是按它量的 —— `ControlCells.h:314-318` 注释写明「锚点是 base，不是这一瞬的值」）；
- `live` = 被调制后的值 ⇒ **指针位置和浮出气泡都跟着它走**（`:352-361` 里 `setValue(shown)`）。

⇒ 一旦有调制，**环锚在 base、指针指向 live、气泡显示 live**。这是有意为之（vital 也这样），但屏幕上看上去就像"两个值在打架"。如果你说的是这个，那它不是 bug，而是要不要**改成环也跟 live**、或**气泡同时显示 base→live**。

### (b) FX 详情带 vs 下方 dock：两个开关是两条路

- 详情带：`setFloatingReadout(true)`（今天新加）；
- dock 的暗档：`setCompact(true)`（`ModDock.h:283`，早就存在）；
- 两者**必须是两个不同的 flag**（`ControlWidgets.h:402-418` 写死了理由：dock 说"格子太小放不下数"，train/详情带说"数搬到浮出读数去了"）。

⇒ 如果某处把这两个语义弄混，就会出现"有气泡但没数"或"数和指针不一致"。需要你确认看到的是哪一种。

### (c) 卡上的 MIX 条 vs 详情带的 MIX 旋钮（同一个参数、同屏两处）

同屏可见：踏板条上 DIST 卡的 MIX 条 + 详情带里的 MIX 旋钮，**是同一个参数**。
- 条用的是 **live**（`FxPedals.h:418-421` 注释写死「The live position, not the engine's」）；
- 旋钮也用 live。
⇒ 这两个**应当一致**。**如果你看到的正是这两个数字不一样，那是真 bug**，我按这个方向查。

### 我实测到的

```
mod connect lfo_1 -> distortion_drive amount 0.6   -> {'created': True, 'index': 0}
readout distortion_drive -> {'raw': 0.0, 'driven': 0.0,
                             'state': 'audio buf=0.000000 trig=0.000000'}
```

连接建起来了，但那一刻 **LFO 输出是 0**（没在跑），所以 raw 与 driven 都是 0、看不出差异。要复现"两个值不一样"，得先 `note on` 让 LFO 跑起来再读同一对值 —— **你说一声我就跑这条对照**（几十秒的事）。

---

## 5 顺手量到的第 4 条：详情带里枚举格的「框」和「标签」分居两端

详情带里 `ChoiceCell` 的框贴顶、标签贴底，而 `KnobCell` 是「旋钮在下、caption 贴身」：
- EQ 的 `LOW MODE / BAND MODE / HIGH MODE` 三格最明显（框在上、字在下，中间一大片空）；
- 我上一轮那份视觉审计里记过这条：`ControlCells.h:848/869` 的 `removeFromTop + centredLeft` 与 `KnobCell` 的 `removeFromBottom + centred` 不一致。

建议：让枚举格的框与旋钮**落在同一条基线**上。

---

## 6 建议的动手顺序

1. **B**（详情带旋钮留白）—— 视觉最刺眼、改动最小、纯显示层；
2. **曲线窗口参数化** —— 每张图自己的 dB 窗口，增益类 0 dB 落中线；
3. **枚举格基线对齐**；
4. **mod 那条**等你一句确认（或截图）后再动。

四条都**只碰显示层**：不动引擎参数、不进预设、LFO/音频一个字节不变。验收按老规矩：三目标构建 → 行为前后对照 + 逐像素包含性 + 几何不变式（app 自己发布的 `detail …` / `pedal slot …`）。

---

## 7 需要你给的两句话

1. **「mod 的值和旋钮的值打架」具体是哪两个值？**（截图圈一下最好；对照上面 (a)/(b)/(c)）
2. **「各曲线的设置值不合理」是不是就是第 3 节那条**（0 dB 不在中线 + 增益被压扁）？还是你另有所指（比如某张图的**形状**不对）？

---

## 8 已修（2026-10-11，同日）

症状①②已按第 2 节的 **B** 与第 3 节的「窗口按参数推」落地，纯显示层。探针 `_ws/_fx_fix_verify.py`
用**同一条量法**跑三个二进制（`ref` c5461c8 / `installed` 55858f0 / `fixed` C:/osb）：

| 量 | ref | installed | **fixed** | 理论 |
|---|---|---|---|---|
| DIST 上排 dial 直径（逻辑 px） | 37.0 | 48.7 | **40.7** | 41 |
| EQ 0 dB 线在视图高度里的位置 | 0.341 | 0.341 | **0.499** | 0.500 |
| `eq_band_gain +15`：该段中心频率那一列的曲线 | — | 0.141..0.155 | **0.021..0.048** | 0.00（顶边） |
| `eq_band_gain −15` | — | 0.531..0.541 | **0.952..0.976** | 1.00（底边） |

`ACCEPTANCE: PASS (3/3) controls=850 engineParams=872 version=0.4.0`。

**改动**：
- `Source/ui/ControlCells.h` — `KnobCell::setDialInset(int)`（cell 高不够时拒绝执行）+ `resized()` 里用它；
- `Source/ui/FxPedals.h` — `buildCell()` 里 `c->setDialInset(4)`；
- `Source/ui/Visualisers.h` — `fxview::DbWindow`（`filterMagnitude()` / `gain(min,max)`），`yForDb` 改为要求显式窗口；
  `FxSectionStackView::buildBands` 从自己那几段的 `gain` 参数推窗口，`buildCurve`/`buildBand` 把窗口透传。

**量法上的一个坑（记下来）**：EQ 中间段是钟形（`peakDb`），顶尖底宽 —— 扫行取极值只能测到那条
**没动过的** 0 dB 平台，会得出「改了没生效」的假结论。必须按该段中心频率**那一列**量。

## 9 仍未动

- 第 4 节（mod 值与旋钮值）——等 erra 指认是哪两个值；
- 第 5 节（详情带枚举格的框/标签基线）。

---

## 10 第二批已修（2026-10-11，同日）

erra 看过第一次的改动后报了两件事：FLANGER 详情带的梳状曲线**只占上半、下面全空**；
以及「FX 挂上控制后，演奏时走 LFO，**停了不回到按钮初始位置**，OSC 界面那些按钮看上去
没这个问题，这块好像是打架的」。两条都改了，都是显示 / 读数层，不碰音频与预设。

### 10.1 comb / phaser 图：换掉 shader 的着色窗口

两个视图一直画在 shader 自己的 `-30..+20 dB` 上（`shaders.cpp:51-52`），理由是它们转录
那支 shader 的公式。那个理由对**响应**成立、对**轴**不成立：`-30..+20` 是 shader 把整片
频谱映射成颜色的范围，0 dB 落在三分之一高度，一条单独的曲线用它就只占上半。

实测（装机版，`flanger_feedback` 扫描）：**谷底稳定在 -4.7..-5.6 dB**，只有峰在动
（+3.9 dB @ 0.50 → 超 +20 dB @ 0.95，被 `jlimit` 截平）。

修：`fxview::kPlotMinDb / kPlotMaxDb = -6 / +30`（0 dB → 0.833），`yForShaderDb` 与
`drawShaderGrid` 改用它；`filterdraw::kShaderMinDb / kShaderMaxDb` 保留 shader 原值。

| feedback | 改前 top / bot | 改后 top / bot |
|---|---|---|
| 0.50 | 0.323 / 0.496 | 0.704 / 0.944 |
| 0.70 | 0.264 / 0.512 | 0.624 / 0.965 |
| 0.85 | 0.173 / 0.507 | 0.499 / 0.960 |
| 0.95 | 0.019 / 0.496 | 0.272 / 0.944 |
| 0.99 | 0.019 / 0.493 | 0.069 / 0.941 |

曲线竖直占用 49% → **90%**，谷底从 0.50 落到 0.96（理论 -4.7 dB → 0.964）。
对照图 `_ws/shots_fxaudit/ab_comb_window.png`。

### 10.2 调制读数：无 voice 时回 base

`drivenControlValue` 在没有 voice 时返回 `mono` 分量。对 **per-voice** 参数（osc / filter）
那正好是 base —— 调制量在 poly 分量里，voice 归零就没了。对**全局 effect** 参数不是：
effect 在 mono 链上，LFO 的调制量**就加在 `mono` 里**，最后一个 voice 放开之后这条链不再
重算，buffer 永远停在 LFO 的最后一个取值。

实测（`lfo_1 → distortion_drive` / `osc_1_transpose`，amount 0.6，`distortion_drive` = 12）：

| 阶段 | `distortion_drive` | `osc_1_transpose` |
|---|---|---|
| 静默 | 12.0 = raw | 7.0 = raw |
| 演奏中 | 12.5 → 22.5 | 10.0 → 29.3 |
| 松开后（**改前**） | **32.77 冻结，永不回 12** | 7.0 = raw |
| 松开后（**改后**） | **12.0 = raw ✓** | 7.0 = raw ✓ |

于是旋钮指针停在 32.77、而 collar 画的 base 刻线还在 12 —— 就是「mod 的值和旋钮的值在
打架」。修：`voices <= 0` 时 `return fallback`（用户拨的那个值）。对 per-voice 参数两者
本来就是同一个数，行为不变。

### 10.3 两条探针坑

- **颜色判据要先量再信**：认曲线时用「高饱和 or 深灰」，把视图边框和旋钮的**琥珀色圆环**
  都算了进去，五档 feedback 给出同一个 `top=0.052`（假绿）。收紧成「明显偏黄」才有分辨力。
- **`detail … view x y w h` 的 x/y 相对详情带、不是屏幕坐标** —— 按屏幕坐标算会把扫描窗口
  落到左边那排旋钮上，而它们恰好也是琥珀色。
