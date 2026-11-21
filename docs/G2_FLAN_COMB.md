# G2 FLAN —— 梳状图：尺、刻度、频谱、右声道、头部两格

> 视图 `FxCombView`（`Source/ui/Visualisers.h`，按类名搜）。
> 前一篇是 `G2_DELAY_STRIP.md`（DELAY 的曲线竖栏），这一篇是 FLAN 自己的。

erra 的诉求只有一句：*"看一下 flan，有什么修改方式"*。量完发现 DELAY 那套不能照搬 ——
**FLAN 的图已经在随 LFO 扫动**（`delay_hz` 476 → 453 → 436 → 416 → 398 → 385 → 370，
`midi` 70.4 → 66.0），它缺的是另外四件东西。

![改前](G2_FLAN_COMB_BEFORE.png)

## 一、改动前量到的事实

| 项 | 数值 |
|---|---|
| 图（抽屉开 / 关） | 662×131 / 968×131（抽屉里那两格删掉后 744×131，见第六节末） |
| 抽屉 | 7 格：SOURCE / FREQ / TEMPO / CENTER / FEEDBACK / DEPTH / OFFSET |
| 图上手势 | CENTER（横）、DEPTH（竖）、OFFSET（横尺）、FEEDBACK（滚轮） |
| 没有手势的旋钮 | `flanger_frequency`（LFO 速率，图上不出现，在头部第一格读数里） |
| 图上的数字 | **0 个**（只有 `drawShaderGrid` 三条水平线 +30 / 0 / −6 dB） |
| 背景 | 没有频谱（EQ / F.FX / REV / PHAS / DELAY 都有） |
| 横轴 | **不是**页面轴 |

## 二、横轴的尺：这张图走的是 shader 的轴

`combResponseDb` 的 `cutoffRatio(x, midiCutoff)` 把 x ∈ [−1, 1] 线性映射到 midi 8..137
（`shaders.cpp:78-82`），也就是 12.98 Hz..22.35 kHz。而这一页所有其它频率图 —— EQ、
PHAS、DELAY、REV、F.FX —— 画在 **20 Hz..20 kHz** 上（`fxview::kFMin/kFMax`）。

FLAN 之前这么写：

```cpp
auto shaderX = [&] (double p) { return 2.0 * p / (double) r.getWidth() - midi / 64.0 - 1.0; };
combResponseDb (shaderX (px), 0.5, /*midiCutoff*/ 0.0, ...);
```

把 delay 折进 x、把 `midiCutoff` 留 0，是 **shader 自己的约定**（`flanger_section.cpp:181-189`
的顶点公式），算得出对的形状，但落在这张 662px 的图上就是另一把尺：
100 Hz 偏 4.1%（26px）、1 kHz 偏 1.7%、20 kHz 偏 −1.5%。

对一个"齿落在哪"就是全部信息的图，26px 是"这个 notch 在 500Hz"和"在 600Hz"的差别。

改法是把两件事分开：

```cpp
double combDbAt (rect, xPix, midiCutoff)     // midiCutoff = 1/delay 的音高
{
    const double hz = fxview::hzForX (area, xPix);
    return filterdraw::combResponseDb (filterdraw::shaderXForHz (hz), 0.5, midiCutoff, ...);
}
```

`shaderXForHz` 就躺在 `combResponseDb` 旁边，注释写的正是这件事（"ours fits inside it,
so nothing is clamped and the whole width of the plot is real curve"）——filter 页的
comb 模型（`filterdraw::kindFor` 的 `Kind::comb`）一直是这么用的，只有这只踏板没走。

## 三、刻度与频谱

- 底下 11px 给 `100 / 1k / 10k` 三个字和三条竖线，和 PHAS / EQ 同一套画法（`kAxisH`）。
  曲线画在 `body = r.withTrimmedBottom(11)` 上，所以标签永远不会压在齿上。
- 背景挂 `fxview::SpectrumScope`，读 master bus。它是这一页**第五个** SpectrumScope
  （EQ / F.FX / REV / DELAY 的竖栏 / FLAN），安全性依赖同一条性质：FX 页一次只显示
  一只踏板的 detail，所以任意时刻只有一个 `live` 为真。

![抽屉开](G2_FLAN_COMB_OPEN.png)
![抽屉关](G2_FLAN_COMB_SHUT.png)

频谱在图上偏淡是事实而不是没画：实测 `combspec fs 48000 peakbar 94 hz 256 v 0.314`
—— 峰值在 256 Hz，高度占图的三分之一，而那里正好压着一根齿。

## 四、右声道：第二根曲线

这是这一页最实质的一处错：**`flanger_delay_frequency` 是两 lane 的，之前只读了 lane 0。**

`StatusOutput::value()` 给回的是 `poly_float`（`framework/synth_module.h:35`），
`flanger_module.cpp:70-73` 把 delay 当 `poly_float` 算完**整条**写进 `kFrequencyOutput`，
所以 lane 0 / lane 1 是左右两声道此刻的 `1/delay` —— **它们的差就是
`flanger_phase_offset`**。只画一根线，等于把一只立体声 flanger 画成单声道。

```cpp
inline float statusValueLane (proc, name, lane)      // fxview 里，statusValue 转发到 lane 0
```

实测（offset 0.5，depth 0.6）：

```
midi 70.709  midi_r 59.177        ← 11.5 个半音，两根梳相差一个多八度
midi 72.023  midi_r 58.539
midi 75.405  midi_r 57.183
```

右声道画在前面、0.42 alpha、1.0pt（左声道 1.6pt），并且只在两声道真的分开
（`|midiR − midiL| > 0.03`）时画 —— offset = 0 时两条曲线是同一批像素，多画一遍只会
让前面的线看起来变粗。

**扫动范围那条线也顺手修了。** 原来按 `±12·log2(mod) midi × w/128` 算，那是 shader
的像素/半音（128 到八度）；页面轴同一宽度是 119.6 个半音，所以线比实际窄 7%
（662px 图上 depth 0.3 差 3px、0.9 差 9px）。现在两端直接走 `xForHz(f0/(1±depth))`。

## 五、OFFSET：相位不能当落点，所以换成一把尺

`flanger_phase_offset` 是这只踏板上唯一一个"效果只能靠第二声道看见"的旋钮：
引擎给左声道 `phase − offset/2`、右声道 `phase + offset/2`
（`flanger_module.cpp:66-68`），offset 就是两条梳的相对相位。

**它不能抓在右梳上。** 相位走完一圈时 delay 是**来回**走的（`triangleWave`），
所以"右梳应该落在哪个像素"在绝大多数取值上有**两个答案** —— 一个手能拖的东西
不能有两个答案。这条现在仍然成立，这就是为什么图上一直没有它的位置。

**2026-11-20 换的不是映射，是手抓的东西**（erra：*OFFSET 就是想要能拖*）。
图顶部让出 13px 做一条横尺：

```
   offset 0            0.5 反相              offset 1
   |---------------------||---------------------|
   ↑ 手柄按参数定位       ↑ 长刻度（唯一的无标注地标）
```

线性、单解、一个像素一个值。0 和 1 处两条梳重合、图上分不出，尺还能说出你在哪
一头 —— 这是梳状图给不了的信息。

- 手柄每帧按参数定位（`railXFor (engineRawValue (proc_, "flanger_phase_offset"))`），
  拖 1px = 1/trackW，所以它不会离开指针；**没有拖拽状态**，调制写进这个 control
  和手拖出来落在同一像素。
- 整条尺都可抓：`grabAt` 在 `railShown()` 时把尺矩形返回 1（点优先，主手柄在
  尺上时仍是主手柄）。
- 只有一条轴（`down` 留空）。给尺两个方向的话，手抖一像素会把相位改两次。
- `Shift + 滚轮` 保留，两条路写同一个数。

自证（`ERRA_FX_SELFTEST=1`）：

```
combphaseset  0.333 -> 0.426 -> 0.333  top 1.000  w 648  x0 223.0  x2 223.0  hit 1/-1  rail 3 21 656 13
```

| 读数 | 它证明的事 |
|---|---|
| `0.333 -> 0.426` | 60px ÷ 648 = 0.0926，像素与值真的是这个比例 |
| `-> 0.333` | 一进一退回到同一个数 |
| `x0 == x2 == 223.0` | 同一个值落在同一个像素 —— 带拖拽状态的实现会在这里漂 |
| `top 1.000` | 到顶是钳位，不是回绕 |
| `hit 1/-1` | 尺上命中 1 号手柄，尺下方 40px 什么都没命中。`grabAt` 是 `mouseDown` 唯一问的东西，所以这就是"按下会不会抓到尺"的真答案 |
| `rail 3 21 656 13` | 尺就是那一行 13px，不是猜的 |

三张对比图（`G2_FLAN_PHASE_RAIL.png`，LFO 停在 0.031Hz 拍的）：手柄在左端 / 中间 /
右端，0.5 处两条梳错得最开。

⚠ 0 和 1 处两条梳**几乎**重合，不是完全 —— 一根读 lane 0、一根读 lane 1，两个 status
差一个音频块，LFO 在这一个块里仍然走了一点点。`|midiR − midiL| > 0.03` 这个阈值卡得住
真正的同相，卡不住这一块的滞后。

**代价**：13px 是从曲线身上让的（body 96 → 83）。`body()` 和 `drawPlot` 里的
局部 `body` 加的是同一处裁剪，改一处必须改两处，否则手柄会离开它画的线。


## 六、头部两格：SOURCE / TEMPO

照 DELAY 的模板搬到图上（`fxview::ChipRow`，新写的共用件 —— DELAY 和 DIST 各有一份
自己的副本，两只都需要不同的第二组规则，FLAN 两个组都不需要，所以用共用版）。
图高 131 → 113（header 18px）。

```
combrow  row 3 3 656 18  need 89   [flanger_sync 'TEMPO'] [flanger_tempo '1/4']
combrow  row 3 3 962 18  need 99   [flanger_sync 'FREE']  [ '250 ms']
```

`need` 是这一行自然宽度，`656 / 962` 是抽屉开关两种宽度 —— 都远远够，不存在
DELAY 那行"四格放不下就退回一格"的问题。

两条规则和 DELAY 一致，都来自引擎：

- **只有在 Sync 时才有 division**。Seconds 模式下速率是一个频率，第二个 chip 变成
  **读数**（无框、不可点）：`2.83 s` / `250 ms`。
- **free 时选 division 会切到 Tempo**，否则点了听不出变化。
  自证里 `free->tempo 0->1`。

自证（`ERRA_FX_SELFTEST=1`）：

```
combchips  chips 2  live 2  hits 2  free->tempo 0->1
```

`hits 2` = 两个可点的 chip 各自在自己中心命中自己（`ChipRow::at`）。

### 补：抽屉里那两格删掉了（2026-11-20）

erra 看图就说了一句：*"红框的部分是重复的，不需要右侧那两个了"*。

头部两格和抽屉里的 SOURCE / TEMPO 是同一件事 —— `flanger_sync` 和 `flanger_tempo`
在 `flangerLayout()` 里还各占一个 cell，抽屉拉开就在图的右边两百多像素处再画一遍
（`Tempo Dotted` 一格里两行字，`4/1` 一格）。DELAY 的五格和 PHAS 的两格早就是从
grid 里拿掉的、只留在图上的 chip 行，FLAN 是漏了这一步。

改成 `flangerLayout()` 只留 `frequency` 起头的五格，并且并成一个组（五格铺两行就是
三列；拆成 1 + 4 会让 free rate 独占一列、脚下一个洞 —— `phaserLayout()` 里同一个
理由）。量到的差：

```
改前  detail ... cells 7  cols 4  drawer 1  view 46 0 662 131
       [0]728 0  [1]728 67   ← SOURCE / TEMPO
改后  detail ... cells 5  cols 3  drawer 1  view 46 0 744 131
```

抽屉 306 → 224 宽，图 662 → **744**（+82），抽屉关着时仍是 968 —— 少两格就是把
它让出来的宽度还给了图。`combchips chips 2 live 2 hits 2` 不变：那两个 chip 现在是
改 sync / division 的**唯一**入口，所以这条自证比之前更要紧。

![抽屉里那两格](G2_FLAN_DRAWER_DUP.png)

上：抽屉里 SOURCE 和 TEMPO 各一格，说的是图上那两片 chip 已经说过的话；下：五格，
全是图上没有位置的旋钮，图宽了 82px。

## 七、坑

1. **`statusValue` 只读第一个 lane。** `out->value()[0]` 看着像"读一个数"，其实是
   "读左声道"。第二 lane 存着右声道，而这只 flanger 的立体声全在那里。
2. **`combResponseDb` 的第三个参数是 `midiCutoff`，不是占位。** 传 0 并把 delay 折进
   x 是 shader 的约定，只在 shader 的坐标系里成立。
3. **`hzForMidiNote` 在 `filterdraw` 里，不在 `fxview` 里** —— 两个命名空间的换算函数
   挨得很近，报错只有 C2039。
4. **自证里 `syncBefore` 读到的是"设 0 之前"的值**，第一次跑打印 `free->tempo 1->1`
   看着像没生效，其实测的是 Tempo→Tempo。现在标签写死成 `0->`。
5. **查 trace 别 grep 探针的 stdout。** 探针只打印 `COMB_RE` 匹配到的行（14 条），
   `combdiag` / `combspec` 在 trace 文件里 —— 我 grep 了 `/tmp/*.txt`，白白追了一轮。
   trace 文件在 `%APPDATA%\ErraSynth\drag_trace_<pid>.log`。
6. **`accent_.base` 是 `ostheme::ThemeColour`，不是 `juce::Colour`** —— 它没有
   `toDisplayString`。要打十六进制得用 `ostheme::hexOf`（Theme.h:1366）。写错这一次
   把 main 编挂了（`PluginProcessor.cpp` 报 C2039），而且单 TU 语法检查当时给的是绿灯
   —— 头文件改动还是要以真构建为准。
7. **`detail` 报的图区矩形是屏幕坐标**，拿它去 crop `cap.capture(hwnd)` 会落到图像外面，
   PIL 补黑边 ⇒ 两帧恒等 ⇒ "frames differ by 0 levels" 是假的（曲线一直在走，
   trace 里 `delay_hz` 242→340）。整窗比较才是对的。
8. **看手柄画没画，别用"扫一圈琥珀像素"下结论。** 8px 的胶囊在 offset 0/0.5/1 分别落在
   69-75 / 434-443 / 802-810，我扫的区间是 90..780，两次都恰好把它排除在外，于是得出
   "手柄没画"的错误结论。现在有 `combdrawrail` 一行一次性 trace 直接说 slot/off/hx。

## 八、走廊：让 RATE 第一次有位置（2026-11-20）

erra：*"我们的 flan 有什么优化的图形化方向方案吗，能做回音壁那种吗还是什么"*。

### 8.1 缺的是什么

这张图一直画的是**这一瞬**的 delay —— 齿在哪它有，齿在走它没有。

| 旋钮 | 图上的位置 |
|---|---|
| CENTER | 那个点（横向） |
| DEPTH | 点旁的跨度线、纵向 |
| FEEDBACK | 滚轮、齿的深浅 |
| OFFSET | 顶部的相位尺 |
| **RATE** | **只有 chips 上那两个字** |

一个 flanger 最有辨识度的听觉特征，是它**在扫**。这是图上唯一说不出的事。

### 8.2 为什么两条横轴里选了"自己的"

走廊要画"球在两面墙之间弹"：`delay = 1/f0 · (1 ± depth)`，三角波推着它来回。
墙放哪，有两种说法，都量了（草图 `G2_FLAN_CORRIDOR_SKETCH.png`）：

**共轴**（横轴仍是上面那把 20Hz..20kHz 的五倍频程对数轴）：扫动宽度是
`log2((1+d)/(1-d))/log2(1000)`，默认 `depth 0.5` 就是 **16%** —— 744px 里的
**118px**，右边六分之五空着，球每帧走过全宽的两百分之一。好处是"球压着齿"，
球的位置就是当前 delay 的频率位置。

**自有轴**（本条采用的）：扫动铺满整条轨，两端各自写毫秒。球醒目得多，代价是
位置不再等于频率 —— 与 DELAY 的时间轴是同一笔交易。

### 8.3 画了什么

```
┌ TEMPO  4/1 ─────────────────────────────────────────┐  18  header
│ ▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁●▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁ │  13  rail
│            （梳状曲线）                              │  67  curve
│ ├─────────────────●───────○────────────────┤        │  22  corridor
│ 1.9ms                                   5.8ms       │
│                                          100    1k   │  11  axis
└─────────────────────────────────────────────────────┘
```

- **轨**是行程，**两面墙**是 `depth` 的两端，**实心球**左声道、**空心球**右声道
  （和上面两条梳同一套权重），**墙下**是两端各多少毫秒。
- `depth` 0 时两端重合，两个数字并成一个、球也只有一个。
- 曲线从 89 让到 67。
- 不上手：走廊里没有手势。它说的是 DEPTH 已经决定了的事，拖它等于拖 DEPTH 的
  第二个入口 —— 而那个入口在点上（纵向），已经有。

### 8.4 坐标

```
delay 的两端   lo = 1000/f0 · (1-d)      hi = 1000/f0 · (1+d)      [ms]
球的位置       p  = (1000/hz - lo) / (hi - lo)                     [0..1]
```

线性而不是对数：三角波推的是 delay 本身，不是它的 log。`corrSpan()` 与
`corrXFor()` 两个函数就是这两行，绘制与自证都走它们。

## 十、走廊转 90°，旁边并一条回路（2026-11-21）

⚠ 第八节描述的是**旧**走廊（横轴＝行程、一个球在两面墙之间）。本节把它作废。

erra 看过三个方案后选了「合体版」：*"把 RATE 画出来、把回路单独做成一块可看的图"*。

### 10.1 第八节错在哪

走廊把行程铺满一条横轴，读得出的只有**此刻在哪**。可"扫得快不快"和
"这一趟扫到哪"根本不是同一个量 —— 一个是时间，一个是位置。一条只表示
位置的空间轴，无论怎么画都不含时间。

### 10.2 三个方案

| | 做法 | 代价 |
|---|---|---|
| 甲 | 走廊横轴改成**最近一秒**，纵轴是延迟；轨迹的疏密就是 rate | 需要历史缓冲（但采样可以从已有的 30Hz 帧里拿） |
| 乙 | 走廊两端写"4 Hz · 每趟 0.25 s" | 零成本，但仍然是字不是图形 |
| 丙 | 让梳齿跟着延迟左右滑 | 静态截图看不出；4 Hz 时整块图抖成一片；信息与甲重复 |

选**甲**，并且**不新增高度**：走廊本来就是一行，改成"时间×延迟"之后
同一行里同时说三件事。回路则并到这一行的右端（252px）。

### 10.3 画了什么

```
┌ TEMPO  1/4 ─────────────────────────────────────────────┐ 18  header
│ ▁▁▁▁▁▁●▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁ │ 13  rail
│              （梳状曲线）                                │ 59  curve
│ ╲    ╱╲    ╱╲    ╱╲    ●  │▁▂▃▄▅▆▇                    │ 30  travel│loop
│ ╱╲__╱  ╲__╱  ╲__╱      ○  │                          │
│                                        100    1k       │ 11  axis
└─────────────────────────────────────────────────────────┘
```

**左半（travel）**

- 横轴 = 最近 1 秒（右端是"现在"），纵轴 = 延迟（上＝长）。
- 上下两条淡线是**满行程**（depth 100% 的参考）。depth 变成轨迹的**振幅**：
  50% 的轨迹只摆到两条线中间。所以 depth 从此没有自己的像素了 —— 它就是波幅。
- 实心球＝左声道此刻，空心球＝右声道（分离超过 2% 才画）。
- 1 秒窗口是**固定**的，这不是省事：窗口自适应会让每条轨迹都一样密，
  而"疏密"正是 rate 唯一的表达。

**右半（loop）**

- 12 根柱，第 n 根高 = `|feedback|^n`，横轴是往返趟数。
- `+50%` 第 5 根就没了（`0.5^7 ≈ 1%`，7 趟到 −40dB）；`+92%` 12 根几乎不降
  （55 趟）—— 后者一眼就是"要自振了"。
- 负反馈隔一根翻到中线另一侧：那正是"峰谷对调"的同一个事实。

### 10.4 depth 的语义换了一次

| | 旧走廊 | 新走廊 |
|---|---|---|
| depth | 两面墙之间的**水平距离** | 轨迹的**纵向振幅** |
| 两端毫秒 | 写在墙下 | 不写了（墙没了） |

绝对毫秒没丢：抽屉里 CENTER 旋钮印的就是中心延迟（默认 64 → 3.03 ms）。

### 10.5 采样：走廊自己开 60Hz（第一版想省掉，没省成）

第一版的想法是搭 `syncFromEngine()` 的便车：编辑器本来就每帧调它（`delayHz` 一直
在动，`sameAs` 一直为假，所以一直在重绘），轨迹只是在同一帧里多存一个 `(pos, t)`。

**这条路上撞了墙**：那个 poll 实测是 ~10Hz 不是 60。一秒只落 9 个样本 ——
`combtraveldraw` 里就是这么写的：

```
samples 9   win 1.00s
```

对参数够用（旋钮走一格，10Hz 跟得上），对**时间**完全不够：4Hz 的扫频一个周期
只分到两个点，画出来是一根平线。而"疏密＝rate"正是这条带子的核心读数，抹平了
它就只剩一个上下抖的红点。所以第一版截图里轨迹是直的，不是代码没跑，是采样率
把信号吃了。

改成 `FxCombView` 自己继承 `juce::Timer`：

- 只在 `corrShown() && shown_.running && isShowing()` 时 `startTimerHz(60)`，
  否则 `stopTimer()` —— 面板收起、效果 bypass、这个 view 不在屏上，都不烧定时器。
- `timerCallback()` 只 `repaint(corrRect())`，不重绘整块。
- `drawPlot()` 加了一条**走廊专用早退**：`g.getClipBounds()` 从走廊上沿或更低
  开始，就只画 `drawTravel`/`drawLoop` 然后 return。定时帧因此不付频谱和三遍
  744 点梳状曲线的代价 —— 60Hz 下这是"能看"和"风扇"的区别。
- 仍然只在 `syncFromEngine` 里做全书重绘（抽屉开合、参数变化）。

存的东西没变：

- 存**行程的百分比**而不是像素 —— 改深度、改窗口宽度都不用重写历史。
- 断档超过 0.35 s（bypass、隐藏、编辑器睡着）就丢回一个点，免得把跳变连成
  一次没发生过的扫频。
- `kTravelN = 128` ≈ 2.1 秒 @60Hz，画 1 秒。

### 10.6 自证

```
combtravel      w 472.0  h 30.0  loop 238.0  corr 738.0  gap 20.0  top 89.0  bot 115.0  win 1.00
combtraveldraw  w 472.0  h 30.0  top 89.0  bot 115.0  samples 9  pos 0.500  posR 0.462  nowY 102.0  win 1.00s
combloop        fb 0.500  mag 0.500  barH 25.0  h1 25.0  h4 3.13  h8 0.20  trips 7
```

- `samples 9` 是加定时器**之前**的数，也正是加定时器的理由；60Hz 版这一行应该
  在 55–60（重拍后核对）。
- `h1/h4 = 25/3.13 = 8.0`，正好 `0.5^-3` —— 柱子确实按 |feedback| 每趟乘一次。
- `trips 7` 与 `0.5^7 = 0.78% < 1%` 对得上。

### 10.7 坑

- **`kCorrH` 22 → 30**：22px 里 depth 50% 只有 7px 峰峰，画出来是一根略斜的
  线不是波。抬到 30（曲线让给 8px，67 → 59）后同一档有 13px。
- **回路柱最小高度 1 → 2**：`|fb|^n` 在 n≥7 已经掉到半个像素，十二根里只
  看得见五六根，"几趟才衰完"这个数就丢了。
- **不要用 `kBody` 画这条轨迹**：它是面板底色。这个坑在这一页踩过三次
  （F.FX 尺、上一版走廊、这次）。
- 抽屉打开时 plot 只有约 650 宽，轨迹区因此只有 388px —— 这是正常的，
  回路那条 252px 是固定的（柱子要 20px 一根才数得清）。

## 九、还没做的

- **左端 13–300 Hz 那段几乎是平的**，因为 `ratio < 1` 时本来就没有齿。这是物理事实，
  不是漏画。
- **齿密处没做降采样**：370 Hz 的齿在 20 kHz 处还有 10px/齿，没糊。真糊了再照
  `SpectrumScope::minPitch` 那套做。
- **尺在卡片副本上不出现**（83px 宽，`editable()` 为假）—— 和头部两格同一条规则。
- **`flanger_sync` / `flanger_tempo` 现在只有图上那一行**：`layoutChips()` 在
  `header_` 窄于 120px 时不画，那时这两个参数在页面上就没有控件了（引擎里还在，自动化
  和宿主面板仍能改）。这是 `delayLayout()` 早就接受的同一笔交易 —— 抽屉关着时它也只有
  图上那一行。
- **抽屉里的 RATE 现在按 sync 出现/消失**（2026-11-21，CellGate）：sync=0 有五格
  带一颗活的 Hz 旋钮，Tempo/Dotted/Triplet 下只有四格 —— 因为 `flanger_frequency`
  在那三档下根本没人读（`TempoChooser::process` 只在 sync==0 时取它）。不往那格塞
  一份 division 列表，是因为头行那颗 chip 本身就是控件（`openList()` 用引擎自己的
  标签表摆出十一档），再摆一份就是 2026-11-20 刚去重掉的东西。
  代价：抽屉开着且 sync≠0 时，"改速度"要去点图左上角那颗 chip，不是抽屉里的旋钮。

## 十二、2026-11-21 晚：等距齿，五层砍到两层

erra：「交互上太别扭了，东西感觉太多了，而且图形跟直觉也不太一样。」
先体检，再改。

### 12.1 体检（改前）

131px 高的带子里 **5 层**：头行两枚 chip / 相位尺 13px / 曲线层 / 走廊 30px /
十进位标。曲线层自己还叠了四件：L/R 两条线、频谱填充、深度跨度线、把手。

**10 个可动对象、4 种手势**：点开列表（2 枚 chip）、二维拖（把手：横=center、
纵=depth）、一维拖（相位胶囊）、滚轮（feedback）、shift+滚轮（phase）、
抽屉里五个旋钮。九种读数对五个参数 —— depth 既是把手高度又是走廊振幅，
feedback 既是柱高又决定齿深。

### 12.2 对数轴永远只在某个 delay 附近像梳子

齿距 = 1/delay（线性 Hz），而横轴是 20Hz–20kHz 对数：

| delay | 齿距 | 第一根齿落在 | 图的样子 |
|---|---|---|---|
| 0.71 ms | 1.4 kHz | 横轴 62% 处 | 左边一个大包 + 右边 38% 挤十几根 |
| 5 ms | 200 Hz | 横轴 33% 处 | 整张图都是齿 |

center 常态跨 0.5–50 ms（100 倍），所以**换轴修不掉**：任何固定频率轴都只在
某一个 delay 附近才好看。这是「图形跟直觉不一样」的根。

### 12.3 画了什么

- 横轴改成**等距齿**：`20000 / delayHz` 根齿平均铺满，**齿数就是 center**
  —— 0.71ms 十四根，5ms 两百根，画到 48 封顶（`kMaxTeeth`）。
- 齿距写在原来十进位标那条 11px 里：`14 teeth · 1.4 kHz`。
- feedback 改成**齿高**（0.55→1.0 的 body 高）；负反馈把整排齿**镜像**（齿尖朝下），
  因为「挪半格」在等距齿上根本看不出来（周期性）—— 镜像才是「峰谷对调」看得见的样子。
- phase 改成**两条梳状线之间的横向错位**（一个周期 = 一根齿），画在它作用的
  那个东西上，不再单占 13px。

### 12.4 删了什么

图形四样：频谱填充、深度跨度线＋端帽、12 根回路柱、相位尺。

手势四个：滚轮（feedback）、shift+滚轮（phase）、二维把手、相位胶囊。
**图上现在没有手**：等距齿之后横轴是序号不是频率，任何拖拽都在骗人；
它们写的数全在抽屉那五个旋钮里。图上只剩两枚 chip。

头行速率从 `707.107 ms`（速率写成周期，还带三位小数）改成 `1.41 Hz`。

### 12.5 自证

```
combteeth  n 14  fits 14  hz 1414.2  step 52.7  peak 61.2  body 738x90  fb 0.50  phase 0.33
```

`n` 是画出来的齿数，`fits` 是 20000/hz 的真值（`fits > n` 时标注带 `+`），
`step` 是齿距像素，`peak` 是一根齿的高度 —— feedback 一动它就该变。

### 12.6 代价（写在这里，免得下次当成 bug）

齿的 x 是**序号**，不是 Hz：一眼看不出「哪个音符被凹了」。齿数按 `center` 算，
不按引擎发布的瞬时延迟 —— 后者在 depth 50% 下于 220–659Hz 之间摆，齿会一张一缩。这是和 e.g.
「保留正确的轴、但没人读得懂」之间选的后一个。要绝对读数只能靠抽屉里的
CENTER 旋钮和 `14 teeth · 1.4 kHz` 这两处。

### 12.7 卡片缩略图要单独限齿数

第一版装完，FLANGER 卡片（83px 宽）里 48 根齿 = 每根 1.7px，画出来是一块实心
橙色方块。`toothCount()` 是读数（不动），另加 `drawnTeeth(width)`：每根至少 6px，
所以卡片画 13 根、带子画满（962px 够 48 根）。读数仍然只由 band 的标注负责。

## 十三、2026-11-21 补：掉头 —— 照 PHASER 画响应曲线，等距齿全删

### 13.1 为什么掉头

等距齿那一版（§12 之前）装上后 erra 的评价是「很一般」，并指名「不如多抄一下
phaser 的，那个又简洁又直观」。

对照实拍，PHAS 一共只有 8 层、**3 个可动对象**：

| 层 | 内容 | 管什么 |
|---|---|---|
| 1 | 频谱填充（曲线之后） | 上下文：削的是哪一段 |
| 2 | 格子 | — |
| 3 | 两条竖 stem + 端块 | `mod_depth`（**可拖**） |
| 4 | 曲线到 0dB 的渐隐 | 给形状体积 |
| 5 | 右声道虚线 + 两道之间的淡色 | `phase_offset` 有多远 |
| 6 | 0dB 基线 | — |
| 7 | 曲线本体 1.6px | `feedback`（**点上下拖**） |
| 8 | 两枚 chip + 十进位 100/1k | 速度的列表、刻度 |

而等距齿那版只有：一排竖齿、一行「48+ teeth · 330 Hz」、一条静止的走廊基线、
两枚 chip —— **图上没有一个可拖的东西**，也不显示形状。

### 13.2 ★ 掉头撞上的第一件事：`combResponseDb` 有 6 周期上限

第一版照 PHAS 结构画完，曲线在 **2kHz 以上变成一条平线**。原因不是画错：

```cpp
// filterdraw::combResponseDb
const double kMaxCycles = 6.0;
const double maxStep = ratio >= kMaxCycles ? 1.0 : 0.0;   // 之后走"退化"分支
```

它是**滤波器模型**的 shader 近似（F.FX 的梳状模型也用它），只在 cutoff 的
6 倍以内有效。中心 330Hz ⇒ 2kHz 以上就没有齿了。而 flanger 的梳子一直到最右。
（旧版 FxCombView 用的就是这个函数，所以那条「右边一片平」的老毛病其实一直在。）

### 13.3 改法：用效果自己的算式

`comb_filter.cpp:37-51` 的 `kComb` 分支（flanger 的状态把 style 写死成 0）：

```
combine = scale * x + feedback * read        // :41
memory.push (result)                         // :50
scale   = 1 - feedback^2 * kInputScale       // :149，kInputScale = 0.5
```

⇒ `H = scale / (1 - fb·e^{-jθ})`，`θ = 2π·f/delayHz`，再叠 dry/wet：

```cpp
const double theta = twoPi * hz / dHz;
const double a = 1.0 - fb * std::cos (theta);
const double b = fb * std::sin (theta);
const double re = mix * scale * a / den + (1.0 - mix);
const double im = mix * scale * (-b) / den;
db = 20 * log10 (sqrt (re*re + im*im));
```

**第一根齿正好落在 delay 频率上**，也就是那个点站的位置 —— 这就是「点在凹口上」
在 flanger 这边的等价物。环内那级 one-pole 倾斜没画：它是固定的低频/高频混合，
不是这张图要表达的东西。

### 13.4 落地：六层 + 三个可动对象

- 频谱（`SpectrumScope`，+6..−78 dBFS 绝对值）→ 网格 → 两根 stem（`mod_depth`）
  → 曲线下渐隐 → 右车道（`phase_offset` 的间距 + 虚线）→ 0dB 线 → 曲线
  → 十进位 / L R → 一个点。
- 点：`{ "flanger_center", "flanger_feedback" }`，横 = 1/delay，竖 = feedback。
- stem：`flanger_mod_depth`，但**不能**用 `fxdrag::apply`（那是「图宽 → 参数全量程」，
  而 depth 是延迟的比例）⇒ 单位取轴自己的：一像素位移 → 对数轴换算成延迟 → 反解
  depth，再 `nudge` 差值。
- 滚轮：点上 = `flanger_phase_offset`（20 格跨 0..1）。
- 60Hz 计时器保留，但只服务「曲线按引擎发布的 delay 扫」这一件事（PHAS 同款）。

### 13.5 轴不抄 —— 退化是物理，不是 bug

PHAS 的凹口间距由引擎的 all-pass 转角决定，永远落在 100Hz–2kHz，画面里总有三四个；
FLANGER 的齿距是 `1/delay`，固定对数轴上两头都会退化（§12.2 的算术）：

| delay | 齿距 | 画面 |
|---|---|---|
| 0.7 ms | 1429 Hz | 左边一路平，齿全挤在右三成 |
| 5 ms | 200 Hz | 5k 以上开始糊 |
| 20 ms | 50 Hz | 3k 以上糊成一块 |

缓解手段是两层描边：3.4px / alpha 0.10 的「晕」+ 1.6px / alpha 0.92 的本体。
密的那端不会变成硬边方块，而是渐隐的带。

### 13.6 删掉的东西

`teethPath` / `toothCount` / `toothHz` / `drawnTeeth` / `spacingText` /
`drawTeethWords` / `kMaxTeeth`、走廊全部（`drawTravel` / `travel*` / `pushTravel` /
`corrRect` / `corrShown` / `kCorrH` / `kTravelSeconds`）、`body()`。

### 13.7 自证

- `combframe  body 962x90  x 15..953  base 57.8  sweep …  grabs 3`（运行态）
- `combcurve  lanes 2  apart 1  L …  R …  res 0.707  …`（`res` 是引擎归一化后的
  feedback，默认参数 0.5 → 0.707）
- 截图：频谱 + 齿列 + 两根 stem + 点 + `100 / 1k / 10k` 都对得上。
- 卡片 83px：`named=false` 不画频谱和刻度，`editable()=false` 不画点，
  曲线本身仍能看出峰谷（不再是 §12.7 那块实心橙）。

## 十四、2026-11-21 再补：stem 不可拖、0dB 不居中

erra 的原话：「两边的这个线应该是表示depth的，但是不可拖动现在，然后感觉整体上下的
位置不是很居中，无论是上方小框还是底下的大框」。

两件都是真的，各有各的成因。

### 14.1 stem 不可拖 —— 漏抄了 PHAS 的 `grabAt`

重写时照 PHAS 抄了画（`endBlock`、`hotA/hotB`）、抄了 `rebuildGrabs`、抄了
`moveGrab`，**独独没抄 `grabAt`**。基类只给每个把手一个 `kGrabRadius = 12` 的圆，
圆心是把手自己的 `at` —— 而 stem 的 `at` 是 `(stemX, baseY)`，画面中段，也就是
那条线上**唯一什么都没画**的位置（可见的只有上下两端的小方块）。

实测（`fxgrab`）：

```
fxgrab 3 handles  [delay … 395.5,57.75]  [the sweep's long end 348.1,57.75]
                  [the sweep's short end 468.9,57.75]
```

三个把手都在 `y = 57.75`，也就是中点。手在 x 上对准了、y 上偏 20px 就抓不到。

补上 `FxCombView::grabAt`，与 PHAS 同款：点先测（16×13 的框，因为 stem 从点背后
穿过），stem 整条高度、横向 10px。

### 14.2 ★ 补完之后才暴露：左右两端认错了

自证第一次跑出来是

```
depth 0.5000 -> 0.6382 -> 0.4658
```

往左拖（`+30px`，即把左端往里收）**depth 变大**，band 变宽。

`rebuildGrabs` 先推 `xa`，而 `xa = xForHz(1/(c+hw))` —— 长延迟、低频率，在**左边**；
`moveGrab` 却按 `h == 1` 当成短端（`c - hw`）。两端互换，方向整体反了。
原来的自证只问「数字有没有动」，所以那个 build 是"通过"的。

三处改动：
- 端别改由几何判定：`grabs()[h].at.x < grabs()[0].at.x` ⇒ 长端。
- `depth` 改读控制端（`engineRawValue`），不再读 `shown_`：`nudge` 加在原始值上，
  用一份滞后的副本会让连续两次 `moveGrab` 不抵消（往返 0.5 → 0.466 就是它）。
- 自证加方向断言：左端外拉、右端外拉都要变宽，往返要回到原值。

修好之后：

```
combstem  dot 0  [1 top 1 mid 1 bot 1 off -1]  [2 top 2 mid 2 bot 2 off -1]
          depth 0.500 out 0.920 back 0.500 out2 0.638  widen 2 round 1
```

`off -1` 是线外 18px，测不到 —— 10px 的横向reach 是对的。两端变宽的幅度不同
（0.92 / 0.64）不是 bug：depth 是**延迟**的百分比，左端是低频侧，对数轴上本来
就走得少（全量程只有 82px，右端 232px）。

### 14.3 不居中 —— 抄了相位器的 dB 窗口

`kDbTop/kDbBot` 是 `18 / -30`，0dB 在 37.5%，下方空 62.5%。那个窗口是为相位器调的：
它的墨迹在 0dB **下方**（凹口就是形状，默认 -16dB，深的时候 -33dB）。

梳状的墨迹是反的。用本视图自己的算式算：

| feedback | 峰 | 谷 |
|---|---|---|
| 0.5（默认） | +5.0 dB | −2.9 dB |
| 0.75 | +9.0 | −3.5 |
| 1.0 | +28 | −2.4 |

峰才是会长的那一头，谷一直在 0dB 附近。所以 0dB 应该在**正中**，而不是靠近顶部
的一道横梁。改成对称 `±24`：0dB 落在 50%，跨度仍是 48 dB（与 PHAS 同为
2 dB/px，跨踏板可比），谷始终在框内，峰在 feedback 拉满时从顶上溢出（改之前
在 +18 就已经溢出了）。

`body 962x90` 上实测：`base 57.8` → **`69.0`**，即 `(69-24)/90 = 50%`。卡片是
同一个 `Geom`，一起正过来。

### 14.4 顺带：网格画的是另一条 0dB

`fxview::drawShaderGrid (g, body)` 用的是它的默认窗口 `-6..+30`（F.FX **梳状模型**
的窗口），于是网格自己的 0dB 画在 83% 处，而第 5 层的 0dB 在 37.5% —— 同一张图上
两条互相矛盾的「0 dB」。现在把本视图的窗口传进去。

### 14.5 顺带：曲线下的填充是给相位器调的

`0.012 @ baseY → 0.100 @ bottom`，向下渐隐。梳状的峰在 0dB **上方**，正是渐变
已经淡到没有的地方 ⇒ 这层在每种参数下都是隐形的，曲线只剩一根悬空细线。
改成平铺 7%：没有方向可错，峰的形状这才算有点体积。
