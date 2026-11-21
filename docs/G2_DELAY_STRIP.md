# G2 — DELAY 右侧的滤波曲线，以及 damping 第一次真的进了环

2026-11-20。A+B 之后这张图已经能说「什么时候到、多大」，但抽屉里的三个滤波旋钮
仍然只能靠耳朵。这一版把它们画出来，可拖，并且顺手把一个死参数修活。

## 一、起因：三个旋钮，和一个撒谎的亮度

DELAY 的 14 个参数里 11 个已经可视化。没覆盖的正好是 FILTER 那三个：

| 参数 | 之前 |
|---|---|
| `delay_filter_cutoff` | 抽屉里的旋钮，图上没有 |
| `delay_filter_spread` | 同上 |
| `delay_damping` | 旋钮 + **被拿来调 repeat 点的亮度** |

第三条是问题所在。`delay.cpp` 里读 `kDamping` 的只有 `case kClampedDampened`
这一路，而 `delay_style` 在界面上只有 0..3，没有任何模块把 style 设到 5 ——
也就是说这个旋钮**在四个 style 下不参与声音**，而图却在用它给后面的点调暗
（`dim = 1 - 0.35*damping*(1-level)`）。一个不影响声音的参数在改画面，
这是图在替引擎撒谎。

## 二、引擎侧（`D:/vital`，不在本仓库）

改动三处 `tick`：`tick` / `tickPingPong` / `tickMonoPingPong` —— 也就是四个
style 全部 —— 在**写回环之前**串一个独立的 one-pole：

```cpp
poly_float band = low_pass_result - second_pass_result;
memory_->push (damping_pass_.tickBasic (band, damping_coefficient));
```

放在写回而不是读出口，是因为「每个 repeat 被滤一次」才是 damping 的意思：
第 n 个 repeat 就是这个响应的 n 次方。

映射方向也翻正了。Vital 原来是 `interpolate (60, 136, damping)`，damping 越大
越亮；改成 `interpolate (136, 60, damping)`，damping 越大越闷，与 Serum 的
Damp 一致。**中点不动**：0.5 在两个方向上都是 note 98，所以「插值的形状」没变，
变的只是它终于接上了。

`hardReset()` 里把系数初始化成 1.0（直通），否则第一块会从成员里的垃圾值插值。

### 代价，必须写明

`delay_damping` 的默认值是 0.5，而 0.5 = note 98 = **2.35kHz**。也就是说
从这一版起，任何没有动过 DAMPING 的音色，它的每个 repeat 都会过一次 2.35kHz
低通。实测（damping 0.5、spread 0.35）：1kHz 处 −1.7dB，8kHz 处 −23.9dB。

不想要这个变化的，把 DAMPING 拧到 1.0（19.9kHz，等于直通）即可。要不要把默认值
改成 1.0，等 erra 定 —— 那会让新工程默认「无阻尼」，与 Serum 不一致。

## 三、视图侧

### 布局

图右侧切 210px，**抽屉开不开都在**（erra：`抽屉开不开这个 filter 都显示`）。
时间轴让出 210 + 8 的间隙，并保底 300px。

| 状态 | 时间轴 |
|---|---|
| 抽屉关 | 744 |
| 抽屉开 | 432 |
| 卡片（89px） | 不画 |

读数（`262 Hz  8.0 oct`）叠在曲线顶部 18px 内，**不另占一行** —— 曲线与时间轴
必须同顶同底，否则整条 band 会读成「一张图 + 一个说明书托盘」。

抽屉打开后 432px 仍放得下四段 style 芯片（实测 `fxdelyhead row 3 3 432 18`，
四个 box 都在），所以没有触发「退回单 chip」的降级。

### 算术

曲线画的是**引擎实际会做的事**，不是「滤波器一般长什么样」：

```
H(f) = gain · LP(f, cutoff+radius) · (1 − LP(f, cutoff−radius)) · D(f)
```

- `LP(x, fc) = 1 / sqrt(1 + (x/fc)²)`，一阶；
- 第二项是「同一个信号再滤一遍，然后减掉」，它的模是 `x2/sqrt(1+x2²)`，不是低通的
  `1/sqrt(1+x2²)` —— 写成后者，图上会是 12dB/oct 的裙边，而引擎是 6；
- `D(f)` 是新增的 damping one-pole，`fd = note(136 − 76·damping)`；
- `radius = spread × 8 个八度 × 12`（`delay.h:28-37` 的 kSpreadOctaveRange）。

两条线：

- **实线** = 一次绕回；
- **虚线** = `lapsFor()` 次绕回，`laps = log(0.05)/log(feedback)`，2..24 —— 尾巴
  掉 26dB 需要几圈。feedback 小的时候虚线与实线几乎重合，这正是「尾巴短所以
  听不出变化」的样子。

### 手柄

两个，都在曲线上：

- **峰**（= cutoff，因为 `cutoff±radius` 在 note 上对称，几何平均就是 cutoff）
  横拖 = cutoff；
- **右脚**（峰值右侧掉 6dB 的落点）横拖 = spread。

右脚而不是 `cutoff+radius`：spread=1 时引擎的上边沿被推到 20kHz 以外，clamp 之后
手柄会贴在图的右框上，读起来像缩放把手。右脚永远在斜坡上。

拖动率不按 note 换算 —— 右脚对 spread 是非线性的，实测式取当前值附近的斜率
（`footPoint` 采样两次），否则宽带时点比手快、窄带时落在后面。

### trace

```
fxdelayfilter  cut 60.0  spread 0.350  f 261.6  high 1822.1  db1k -1.70  db8k -23.90  laps 4  foot 587  strip 210
```

`db1k`/`db8k` 是一次绕回的响应，`foot` 是右脚像素位置 —— 「曲线画对了没有」
可以只用这一行核对，不必截图。

### 顺手改掉的那条谎

点的亮度不再乘 `damping`。damping 现在做的是频谱上的事，而频谱在右边那条曲线上
读；一个点只说「什么时候、还剩多少电平」。

## 四、实测

### 曲线随参数

| cut | spread | damp | 1kHz | 8kHz | foot(开抽屉) |
|---|---|---|---|---|---|
| 60 | 1.00 | 0.5 | −0.73 | −11.64 | 607 |
| 60 | 0.35 | 0.5 | −1.70 | −23.90 | 587 |
| 96 | 0.12 | 0.5 | −2.28 | −15.91 | 607 |
| 60 | 0.35 | 0.0 | −0.98 | −13.54 | 597 |
| 60 | 0.35 | 1.0 | −12.91 | −42.61 | 544 |

（dB 是**一次绕回**的值，`laps` 都是 4。）

### damping 在四个 style 上都生效

同一段渲染（2s、note 60、dry/wet 全湿、feedback 0.6），只改 damping：

| style | damping 1.0（无阻尼） | damping 0.0（最闷） |
|---|---|---|
| MONO | 288 Hz | 879 Hz |
| STEREO | 317 Hz | 851 Hz |
| PING PONG | 280 Hz | 479 Hz |
| MID PING PONG | 326 Hz | 668 Hz |

（谱质心。四个 style 走的是三个不同的 tick 函数，所以这一列才需要四行。）

### 布局

```
fxgrab  4 handles  plot 3 21 432 107  [time 60.75,68.5] [feedback 113.5,68.5] [cutoff 521.166,56.7] [spread 607.062,66.7]
```

抽屉开：时间轴 432，曲线 210，抽屉 312，三者不重叠。

![抽屉打开](G2_DELAY_STRIP_OPEN.png)
![抽屉关闭](G2_DELAY_STRIP_SHUT.png)
![曲线](G2_DELAY_STRIP_BAND.png)

## 五、没做 / 已知

- **spread=1 时曲线几乎是平的**：这是引擎事实（半径 8 个八度就是全通），不是画错。
  想看见山丘，把 SPREAD 拧到 0.6 以下。
- **默认 damping 让音色变闷**（上面「代价」一节）。
- 曲线不随时间滚动，也不参与动画 —— 它是设定值的图；背后的频谱是信号，
  曲线本身不动。
- STEREO 的右轨仍然只有点没有光标（既有，未动）。
- 横向拖动仍然是「按 log 轴 1:1」，没有做按 dB 的吸附。

## 六、2026-11-20 补：整条曲线可拖，背后画出信号

erra：*"那个曲线要支持拖动的，并且要显示波形（可以看一下 eq，filter，rev 都有类似的做法）"*。

### 6.1 拖动：从两个点，到整条

上一版只有两个 12px 的手柄圆点能抓。实测过这件事：同一个手势从点上拖，cutoff
走 36 个半音；从曲线中间拖，`grabout hit` 根本没有这行 —— 什么都没发生。图的
主体比目标大两个数量级，手自然会落在曲线上。

现在 `grabAt` 先问基类（点仍优先，12px），没中且落点在 `curve_` 里就返回
`cutGrab_`：

```cpp
const int h = EngineView::grabAt (p);
if (h >= 0) return h;                                   // 点优先
if (curveShown_ && cutGrab_ >= 0 && curve_.contains (p)) return cutGrab_;
return -1;
```

`cutGrab_` 不是常量 —— 时间线的手柄数是随 track 变的（MONO + feedback 0 时
只有一个），所以它在 `rebuildGrabs` 里记下压入时的下标。

**只限 strip，不含时间线**：两个 repeat 之间的空白仍然是空白。否则整张图变成
一个控件，那正是旧的"整块矩形都能拖"从侧门回来。

### 6.2 竖直方向 = 带宽

峰的第二个轴接了 `filter_spread`（上宽下窄），与 `FxBandResponseView`、以及
Vital 的 `delay_section` 一致。横向扫时手会下垂几个像素，所以竖直轴有 **8px
死区**（F.FX 在 125px 图上用 12px，这里按 96px 缩过来），而且**只有手柄是
cutoff 时**才生效 —— 时间线上的反馈点仍是一像素一像素。

### 6.3 信号：和 EQ / F.FX / 混响同一个 SpectrumScope

```cpp
spectrum_.update (proc_, isShowing() && curveShown_ && curve_.getWidth() >= 200, "dlyspec");
spectrum_.draw (g, curve_, curve_.getBottom() - 10, accent_.base, 2.6f);
```

- 读 master bus（delay 自己的输出没有缓冲区），对数横轴 20Hz..20kHz，+6..-78dBFS
  与 EQ 完全同一把尺，所以两张图的高度可以直接比；
- `update` 在 `syncFromEngine` 的 `sameAs` 早退**之前**调用 —— 设置不变、声音在变；
- 210px 的 strip 上 256 列是 0.82px 一列，对数轴上每列只够到一个 bin，相邻列在
  "有能量/空"之间交替 ⇒ 第一版画出来是一排一像素尖刺。`draw` 加了 `minPitch`
  （默认 0，其它三张图逐字节不变），低于它就按组取最大值。2.6px 一列之后才
  读得出"这是个频谱"。

![曲线与信号](G2_DELAY_CURVE_LIVE.png)
![放大](G2_DELAY_CURVE_ZOOM.png)

### 6.4 实测

视图内自证（`ERRA_FX_SELFTEST=1`，这台机器的鼠标注入只能用于粗测，读回要靠它）：

```
dlycurve  probes 15 hits 15  timeline -1  x moved 60.0->73.7  y moved 1.000->0.869
```

15 个散布在 strip 上的点全部落到 cutoff 手柄；时间线中间那个点仍然落空（-1）；
横拖走 13.7 个半音；竖拖把 spread 从 1.0 拉到 0.869，随后复位。

真实鼠标（`SetCursorPos` + `mouse_event`，客户端坐标换算 = local × 1.126 + (67,332)）：

| 手势 | 起点 | 结果 |
|---|---|---|
| 横拖 45px（曲线中间，离最近的圆点 52px） | (968,433) | cut 60 → 82.8（261Hz → 975Hz），`grabdown hit 2 of 4` |
| 竖拖 −40px | (968,420) | spread 1.000 → 0.748 |
| 竖拖 +40px | (968,430) | spread 0.748 → 0.991 |

频谱（`dlyspec`）：

| 状态 | fs | peakbar | hz | v |
|---|---|---|---|---|
| 没有音 | 48000 | 0 | 20.3 | 0.000 |
| 和弦按下（48/55/60/64） | 48000 | 82 | 185.3 | 0.801 |
| 松开 2s 后 | 48000 | 82 | 185.3 | 0.316 |

fs 是 48k 而不是模块的 96k —— 与 EQ 那条注释同一个坑：master bus 是降采样
之后的总线。

## 七、2026-11-20 补：第三个旋钮上滚轮（DAMPING）

第六节把整条 strip 变成了抓取面，但曲线上只有两处能放手：峰（cutoff）和
右脚（spread）。**DAMPING 一个手势都没有**，它只能靠抽屉里那个旋钮 —— 而
它又恰恰是唯一一个在图上"看得见却摸不到"的量：曲线画出了它的落差，手却够
不着。

不给它点的理由：它不是位置。cutoff 是带的中心、spread 是带的宽度，两者都
能落在曲线上；damping 是反馈环里多出来的一级低通，在图上的全部痕迹就是整条
曲线坐得更低、每绕一圈掉得更多。没有位置的东西没有点可以放。

所以给它一个手势 —— 滚轮，和混响 strip 的第三个旋钮同一处、同一个理由
（`FxReverbView::mouseWheelMove` 调的是 `reverb_chorus_frequency`，注释原话
"the third knob of the strip, on the wheel"）。

没走基类的 `wheelGrab`：那个只递一个 −1/0/+1 的刻度、连坐标都没有。触控板
每事件只报三分之一档，步长会取决于手有多快。这里读 `deltaY`：

```cpp
bool wheelDamping (float deltaY)
{
    if (! editable() || deltaY == 0.0f) return false;
    return fxview::nudge (proc_, gatePrefix_ + "damping", deltaY * kDampPerNotch);
}
static constexpr float kDampPerNotch = 0.25f;
```

一档 ≈ 0.233（混响 2026-11-20 量的数），乘 0.25 得 **0.058**，全程十七档。

落在 strip 任意处都算，含两个圆点 —— 上一版刚把整条 strip 交给曲线，滚轮
在最该有用的那两个标记上失效会是个洞。

![整条 band](G2_DELAY_WHEEL.png)
![三档 damping](G2_DELAY_WHEEL_DAMP.png)

### 7.1 实测

自证（`ERRA_FX_SELFTEST=1`）：

```
dlywheel  up yes 0.500->0.675  down yes->0.325  top 1.000  in 1 out 1
```

三档 = `0.7` 的 deltaY，六档 = `-1.4`；连转四十二档停在 1.000（钳位在参数
自己的端点上，不是"写进去了但参数拒绝"）；点在曲线内回 `1`、点落在时间线上
回 `0`。

真实滚轮（图像坐标 + `client_origin` 就是屏幕坐标，中间没有缩放因子 ——
老脚本里那个 1.126 来自 `detail` 的逻辑像素，是编辑器自己的 0.75 步长）：

| 手势 | 位置 | damp |
|---|---|---|
| 起点 | — | 0.500 |
| 向上 3 档 | 曲线中心 (1052,380) | 0.676 |
| 向下 6 档 | 同上 | 0.324 |
| 向下 6 档 | 时间线 (333,380) | 0.324（没变） |

最后一行是重点：滚轮在时间线上什么都不做，和拖动一样只属于 strip。

三档的参数与曲线，同一时刻读的两头：

| damp | db1k | db8k | foot（峰右 −6dB 的像素） |
|---|---|---|---|
| 0.0 | −0.02 | −1.29 | 965 |
| 0.5 | −0.73 | −11.64 | 919 |
| 1.0 | −11.94 | −30.35 | 853 |

`foot` 跟着走了 112px：手柄按"峰的右侧 −6dB"摆，曲线掉得快，那个点就向左
移 —— 图上看得见它贴着曲线一起爬。

### 7.2 一个读回的坑

`fxdelayfilter` 的 `damp` 在滚轮后 1 秒**还停在上一次的值**（两轮都差一拍：
"3 档上"读到 0.5、"6 档下"读到 0.676）。以为是滚轮没生效，其实是读得太早。
脚本改成轮询到值变了为止（`settled()`），别等固定时长。

## 八、2026-11-20 补：右脚那个点是死的、strip 太窄、LFO 推不动图

erra 一次报了四件事：

1. *"看起来不能双向移动（上和下，只能单次上和单次下）"*
2. *"两个点右侧那个点好像交互无效"*
3. *"这个曲线的占位（展开时是不是可以大一些，而不是展开那么多左侧 delay 那里）"*
4. *"我挂了 lfo，自动化控制的时候，旋钮值变化，但是图没变化"*

第 4 件是同一类 bug 第二次出现在一个上午（11:58 的 CHOR，12:31 的 DELAY）。
第 2 件是真坏了，而且坏得"看起来很能打"。第 1 件量下来是**别的**东西在骗手。

### 8.1 右脚：不是"感觉无效"，是恒等无效

旧手势按**斜率**换算：把 spread 挪 0.02，量一脚落在哪，据此算 px/单位。
问题是 `footPoint` 找 −6dB 交点靠**采样**（`kScan = 64`），210px 的 strip 上
一格就是 3.3px，而 0.02 的 spread 只把交点推 **不到一格**。于是

```cpp
const float slope = (x1 - x0) / (probe.filterSpread - spread);
if (std::abs (slope) < 0.05f)
    return false;                       // ← 一半以上的时候走这里
```

斜率**恰好为 0** 就成了什么也不做；不为 0 时也被量化成一格（≈165px/单位），
速率翻倍地错。而且纯竖直拖在更早一行就被拒了：

```cpp
if (delta.x == 0) return false;         // 竖着拖右脚：从定义上没门
```

自证里量到的（`ERRA_FX_SELFTEST=1`，四笔 8px）：

```
修前  foot-right hit3 0.500 0.500 0.500 0.500 0.500     ← 按到了（hit 3），一动不动
修后  foot-right hit3 0.500 0.607 0.727 0.847 0.967
      foot-up    hit3 0.500 0.620 0.740 0.860 0.980
      foot-left  hit3 0.500 0.428 0.385 0.346 0.311
```

`hit3` 是重点：**按是能按到的，图上也有反馈（手型、圈亮），就是不动** ——
这比没按到更难受，因为它看起来在工作。

改法不是"把斜率调大"，而是**把率换成位置**：手说的是"把这条边挪到那儿"，
那就解出"落在那个像素上的 spread"。`footXFor` 与 `spreadForFootX`（八步二分，
分辨率 0.004 ≈ 半个像素）互为反函数，没有魔法数字，也不会退化成 0。

两个轴都算，因为这张图上"更宽"是**右**也是**上**（横轴是频率、高度是通得过多少）：
一整个宽度和一整个高度在旋钮上是同一个距离，所以竖向先换算成横向再一起解。

三条护栏，都是量出来的：

- **出就是出**：过了约 0.55 之后任何 spread 都把边画在右框上，二分返回平台的
  左端（0.998），右拖在顶上会变成"往回一点点"。所以加一句单调判断 ——
  一个会自己反向的手势比一个会停的手势难用。
- **单笔上限 0.12**：平台里映射被压得极扁，一笔 8px 曾经等于半个旋钮
  （`foot-up 0.500 -> 0.998`，一笔）。点上没地方去是"带子已经平了"的事实，
  但旋钮还该按手的速度走。
- **顶上照旧是钳位**：`top-up 1.000 1.000 1.000`、`top-right 1.000 1.000 1.000`
  —— 到顶就是到顶。

### 8.2 "上下一共只能各动一次"：峰那个点一直是连续的

不信"拖一次动一次"这种描述，所以做了一支**会重复的探针**：把
`mouseDown` / `mouseDrag` / `mouseUp` 合成 `juce::MouseEvent` 交给视图本身
（见 8.5 为什么不能注入真鼠标），每笔之后读参数。

```
peak-up   hit2 0.500 0.500 0.537 0.593 0.650 0.706
peak-down hit2 0.706 0.706 0.668 0.612 0.556 0.500
```

五笔五个数，来回都连续。第一格是 8px 死区（6px 的一笔全被它吃掉），之后
每 6px 一格。

**那"只能各动一次"是什么？** 峰那个点竖着拖改的是**带宽**，点的 y 是峰的 dB，
几乎不动 —— 手上推着、点上不动，唯一的反馈是带子变宽，而在 210px 的 strip 上
变宽很不显眼。真正"看起来该往上走"的右脚又是死的。**两个现象叠在一起，读起来
就是"只能动一次"。** 现在右脚能动了，峰那侧的反馈问题在 8.3 里也顺便变大。

（死区没有动，仍是 8px。它是给"横着扫时手会下垂"用的，缩它会换回那个毛病。）

### 8.3 strip 的宽度：定值 210 → 40%，210..320

210 是在**抽屉关着**的带宽上定的：那时 plot 约 870，210 是四分之一。抽屉一开，
它自己吃掉 220px，同样的 210 就变成剩下的三分之一 —— 付账的是频率轴：

| 状态 | strip | 时间线 | 每十倍频程 |
|---|---|---|---|
| 抽屉开（修前） | 210 | 432 | 70px |
| 抽屉开（修后） | **260** | 382 | 87px |
| 抽屉关（修前） | 210 | 660 | 70px |
| 抽屉关（修后） | **320** | 634 | 107px |

70px 一个十倍频程，就是 100 / 1k / 10k 三个标签间隔 70px 而彼此贴上（erra 的
截图里正是这样）。改成 `plot 宽 × 0.40`，夹在 210..320；时间线的 300px 地板仍是
硬约束，两个条件冲突时地板赢。三个数都在 `fxdelayfilter` 里能读出来：那行现在
带 `strip` 和 `time` 两个宽度。

**代价量过了**：时间线窄 50px，第一个受影响的是头那行四个 style 格子
（MONO / STEREO / PING PONG / MID PING PONG）—— 放不下就退回"一格轮流点"。
所以补了一行 `delyrow`：

```
delyrow  need 517  have 376     ← 抽屉开（本机窗口），本来就不够：修前是 432
delyrow  need 517  have 628     ← 抽屉关，还剩 111px
```

517 是这一行在 75% 皮肤下的自然宽度。**修前抽屉开也只有 432**，所以小窗口里
四格本来就退回一格；erra 那个窗口大约 1600px 宽，抽屉开时时间线从 685 变成
575，仍然 > 517，四格保住了。介于两者之间的窗口（时间线原 517..600）会丢四格
—— 这条线写在这里，好过下次被当成新 bug 报上来。

![抽屉开](G2_DELAY_STRIP_WIDE_OPEN.png)
![抽屉关](G2_DELAY_STRIP_WIDE_SHUT.png)

### 8.4 LFO：图读的是旋钮，还是参数？

`read()` 七个数里有六个读 `engineRawValue`，注释还写着理由（"a picture answers
for the knob"）。这句话在**有调制器**的时候是错的：旋钮旁边的那个盘
（`ControlKnob::syncFromEngine` → `engineDrivenValue`）画的是**驱动值**，
调制器改的也正是驱动值。两个表盘对两个不同的数字负责，于是旋钮动了、图不动。

同一类错当天上午已经犯过（`0e75e86`，CHOR 的 delay / depth）。所以这次把
**所有能被调制扫过的量**一次改完，不只是 cutoff：

| 读的是 | 现在 |
|---|---|
| `filter_cutoff` / `filter_spread` | 驱动值 |
| `feedback` / `damping` | 驱动值（点的大小、虚线的落差） |
| `delay_frequency` / `aux_frequency`（free 模式） | 驱动值（点的时间位置） |
| `style` / `sync` / `tempo` | 仍是参数 —— 这些是**挑**的，不是**扫**的 |

量（`note` 触发，LFO 1 → `delay_filter_cutoff`，amount 0.6）：

```
readout  raw 62.0   driven 59.6   state cr buf=59.579 own=on
fxdelayfilter cut   87.2  65.7  56.5  28.8  39.8  55.2   ← 每 0.4s 一次
get   delay_filter_cutoff   62.0  62.0  62.0  62.0  62.0  62.0
```

参数一动不动，图在扫。两帧相隔 0.7s，峰从 67 Hz 走到 134 Hz：

![LFO 第一帧](G2_DELAY_LFO_A.png)
![LFO 第二帧](G2_DELAY_LFO_B.png)

⚠ **没有音符在响的时候图不会扫** —— `drivenControlValue` 里写着
`if (voices <= 0) return fallback`（VITAL 的规矩：mono 链不重算时缓冲区里是
上一次的残留值，读它会得到一个冻结的数）。旋钮旁边那个盘也一样。所以"按住音符
才跟"不是新 bug，它是两个表盘共用的那条规则。

### 8.5 工具：真鼠标注入在这台机器上不成立，改用进程内事件

先花了一轮证明这件事：`SetCursorPos` 到位（`GetCursorPos` 读回一致），
`mouse_event(LEFTDOWN/UP)` 也发了，**但应用一个事件都没收到**。原因是窗口被
WorkBuddy 挡着 —— `PrintWindow` 照样能截到它（所以截图里一切正常），而注入的
点击落在最上面那个窗口上。窗口抢不过前台时，`SetForegroundWindow` 的返回值
也不代表它真的在前。

所以手势一律在进程内证：合成 `juce::MouseEvent`（`leftButtonModifier`、
`mouseDownPos`、`mouseWasDragged`）交给 `noteDown` / `mouseDrag` / `noteUp`，
走的是**手走的那条路** —— 命中判定、死区、轴锁、逐事件 delta、拖完的重排。

三个坑，都记在自证里：

1. **每笔都要先把 spread 放回 0.5**。第一版连着跑，第二笔从 0.998 起步，量的
   是钳位，读出来和"死的点"一模一样。
2. **`fxgrab` 原来只在手柄数变化时打印**，所以一次"四个手柄、但 plot 少了
   218px"的重排什么都不发，探针读到的是上一版的坐标 —— 为此绕了两小时。
   现在 plot 矩形也进触发器；`fxdelayfilter` 补了 `time`。
3. **`lfo_1_rate` 这个名字不存在**（真名不是它），猜名字的探针会静默失败；
   `readout` 命令是查"为什么驱动值和滑块不一样"的那把钥匙。

## 九、2026-11-20 补：时间轴上三个点，只有第三个会动

erra（截图，三个点各画一个红框）：*"这三个图上的钮看上去都可以拖动，但是只有右边
第三个可以交互，希望三个都能交互"*。

三个框就是时间轴上仅有的三个 handle，顺序也是它们在 `grabs_` 里的顺序：

```
fxgrab  5 handles  [time 54.5,47.6]  [aux time 54.5,89.4]  [feedback 101,47.6]
                  [cutoff 489.776,…]  [spread 596.125,…]
```

### 9.1 为什么只有第三个会动

前两个 handle 的横向写的都是 `delay_frequency`，而**同步的 tap 根本不读这个参数**：

```
delay_module.cpp:36   createTempoSyncSwitch("delay", free_frequency->owner, beats_per_second_, false)
operators.cpp:316     TempoChooser::process: tempo_value = kSyncedFrequencyRatios[idx] * bps
```

`sync != 0` 时开关走的是 division 那条支路，自由频率站在另一侧 —— 写进去的数字没有
任何东西在读。从外面直接写控制口就能看见（`_ws/_dly_sync_probe.py`）：

```
sync 1   control 2.000 -> 3.400   period 0.2500 -> 0.2500 s
sync 0   control 2.000 -> 3.400   period 0.2500 -> 0.0947 s
```

所以 chips 写着 TEMPO 时，两个时间点拖了等于没拖 —— 只有 `feedback` 那个会响，
因为它写的不是时间（纵向 `delay_feedback`）。"看上去都可以拖"是真的：三个点都画
成同一种空心圆，而"只有第三个能拖"也是真的。

**先量这个再改**，否则最容易的误判是"命中判定坏了"或"手势没到" —— 两样都是好的，
`grabdown` 一直报 `hit0/hit1/hit2`。

### 9.2 改法：同步时拖的是 division

同步的 tap 没有连续时间可写，它只有一段梯子（`delay_tempo` 4..12，每级 2 倍，
`synth_constants.h:149`）。所以 `dragTap(aux, dx)`：

- **free**：照旧走 `fxdrag::apply` 写 `frequency`（一个像素一段连续时间）。
- **synced**：把手上的行程按**秒**存着，落点取最近的 division —— 按 log 时间最近，
  因为梯子是等比的而这幅图的横轴是线性的：1/4→1/8 在 120bpm 是 250ms，1/8→1/16
  只有 125ms，按秒取"最近"会让长 division 比短的容易够到一倍。
- 行程**不能每个事件重新锚**：锚点只在按下时取一次（`tapAnchorTime_`、
  `tapAnchorPerPx_`、`tapTravel_`，`mouseDown` 复位）。每事件重锚会把"还不够一格"
  的行程丢掉，慢拖就永远不动 —— 那是"死的"换了个说法。

顺带把第二个 repeat 的横向也接上同一个 `dragTap`：横向是时间（它和第一个点同步，
位置本来就是时间），纵向是 feedback。一条轴一个参数，不再有一条空轴。

### 9.3 自证

`ERRA_FX_SELFTEST=1`，走 `mouseDown`/`mouseDrag` 真事件（不直接调 `moveGrab`），
每组八像素一笔、五笔。打出来的数是**画图用的 period**/index，不是拖拽写的那个参数：

```
dlytaps  sync  main   hit0 0.250/9 0.250/9 0.250/9 0.500/8 0.500/8 0.500/8
       | aux    hit1 0.250/9 0.250/9 0.500/8 0.500/8 0.500/8 0.500/8
       | repeat hit2 0.500/8 0.500/8 0.500/8 1.000/7 1.000/7 1.000/7
       | back   hit0 1.000/7 1.000/7 0.500/8 0.500/8 0.250/9 0.125/10
       | free   hit0 2.000 2.230 2.461 2.691 2.921
```

- `hit0/hit1/hit2`：三个点各自在自己位置上被按下（`grabAt` 是 `mouseDown` 唯一问的）。
- `main` 与 `aux`：0.250 → 0.500，division 走了两格的一半（1/8 → 1/4）。
- `repeat`：横向同样把时间推到 1.000（1/4），点本身没动 —— 它动的是时间轴。
- `back`：反向拖回起点并继续（1.000 → 0.125），说明不是单向的。
- `free`：2.000 → 2.921 连续，旧路径没被碰坏。

一笔的长度是 24px 才跨一格（`0.250 → 0.500` 在对数上跨 √2，也就是 0.354 处），
这是"落点跟着手"的代价：格子是离散的，点落地时手已经走过半格。想要更灵敏只能让
点跑到手前面，那条规矩（点在手下面）是这个工程一直在守的。

### 9.4 复用

- `_ws/_dly_sync_probe.py [style]`：只写控制口，回答"这个参数到底影响了哪个数"。
  这台机器上鼠标注入不成立，但"写一个参数、看 period 变没变"永远成立。
- `_ws/_dly_grabs.py [style] [tag]`：手柄清单 + `dlytaps` + 截图。

## 十、2026-11-21 补：卡片里的小图不居中

erra 的截图（红框是那 83×78 的小窗）：两行点贴着上边、右边空一大块。

### 10.1 纵向：标尺的 12px 是给字留的，卡片根本没画字

`axisHeight()` 只看高度（`> 70` 就给 12px），但**刻度字**的判据是宽度
（`> 220`，三个 52px 的字盒在 83px 上会重叠）。于是卡片的这份：

- 扣掉 12px 给一条**一个数字都没有**的标尺；
- `lanes` 矮 12px ⇒ 两条声道线的中点比图的正中高 **6px**；
- 底下那条带子没人用，看上去就是"整张图偏上"。

从改后的几何算回去，也正好是那 6px：`plot 83x78 axis 12` ⇒ `lanes` 高 66，
两行在 `3 + 66×0.28 = 21.5` 与 `3 + 66×0.72 = 50.5`，中点 **36.0**；图的
正中是 **42.0**。

改法是把预留挂到**画字用的同一个判据**上（`kAxisLabelMinW = 220`），
`axisHeight() > 0` 同时就是"这里会写字"。一条规矩只写一次。

### 10.2 横向：没有字，就不必把窗口凑成整数

`tracks()` 的窗口用 `niceCeil` 凑成 1.25 / 1.5 / 2 这种数 —— 是给刻度字
除得开用的。卡片没有字，这步只有代价：0.25s × 50% 的列，最后一个点落在
1.75s，`1.75 × 1.06 = 1.855` 被凑成 **2.0**，最后一个点停在 **87.5%**，
右边空 12.5%（实测那张更极端：左空 10%、右空 25%）。

`drawWindow()`：有刻度就返回 `tracks()` 那个凑整的，没有就返回那条
`last × 1.06` 的尾巴。**一个函数**，因为 trace 报的数和 `xFor()` 除的
必须是同一个数。

### 10.3 自证

```
fxdelayout  plot 83x78  axis 0.0  lane0 24.8  lane1 59.2  mid 42.0  win 1.855  rounded 2.000
```

- `lane0/lane1` 的中点 `(24.8+59.2)/2 = 42.0` **等于** `mid`（图的正中）；
  改前是 `axis 12`、中点 36.0。
- `axis 0.0`：卡片不再给不存在的标尺留高度。
- `win 1.855` 而 `rounded 2.000`：画的是那条尾巴，不是凑整的窗口。
- 展开的带子 `plot` 宽 ~500 > 220 ⇒ `axis 12`、`win 2.000`，刻度字仍是
  `0 / 800 ms / 1.6 s`（截图为证）。同一个函数，两份复制各自拿到对的答案。

### 10.4 坑

- `tracks()` 是 `const`；要在画的时候改窗口，`drawPlot` 里得拷一份
  （`Tracks tr = tracks();`），别去动 `shown_`。
- 判据别写成两处字面量。这次就是"高度 70"和"宽度 220"分在两行，
  才让一条没人看的标尺活了这么久。

## 十一、2026-11-21 补：抽屉六个旋钮从 4 列改 3 列

### 11.1 两个洞是分组数的算术，不是留白

抽屉按列往下填、每列两个。`delayLayout()` 当时是三组：TIME 2 格、AUX 1 格、
FILTER 3 格 —— 每组的列数是 `ceil(n/2)`，所以 1 + 1 + 2 = **4 列装 6 格**：
AUX 那列的底部、FILTER 第二列的底部各空一格。erra 圈出来的正是这两处。

合成一组后 6 = 3 × 2 正好填满，抽屉从 312 降到 224（`kDrawerCellW` 72 没变），
让出来的 88px 全给了画面：

```
drawercells placed 6 of 6 drawer 810 0 224 131
  [0]810 0 72 63  [1]810 67 72 63  [2]886 0 72 63
  [3]886 67 72 63 [4]962 0 72 63   [5]962 67 72 63
detail      screen ... cells 6  cols 3  drawer 1  view 46 0 744 131
```

`view ... 744` 是改后的画面宽（改前 656）。格宽仍是 72 —— 这一改给的是画面，
不是更大的旋钮；要更大的旋钮得抬 `kDrawerCellW`，那是另一笔账。

### 11.2 顺序按 erra 说的挪

`entries 2k 与 2k+1 同列`，所以列表就是两行的交错：

| 列 | 上 | 下 |
|---|---|---|
| 1 | AUX FREQ | FREQ |
| 2 | CUTOFF | SPREAD |
| 3 | DAMPING | FEEDBACK |

两个 tap 的自由时间成了一列（FREQ 挪进原来的第 1 个洞），滤波留一对，
feedback 落到决定它衰减多快的 damping 下面（原来的第 2 个洞）。

### 11.3 坑

- 分组数量是**几何**：`ceil(n/2)` 不共享列，`2 + 1 + 3` 和 `6` 画出来差一整列。
  凡是格数为奇数的小组，都在自己的列底留一个洞 —— FILTER FX 的 FORMANT 组、
  PHASER、FREQUENCY SHIFTER 都栽过同一次（见它们各自注释里的坐标）。
- 别用"看起来空"判断有没有洞，读 `drawercells placed`：它把每一格的矩形都印出来。

## 十二、2026-11-21 补：两个 FREQ 在出厂状态下拧了没反应

### 12.1 缺陷

`delay_sync` 与 `delay_aux_sync` 出厂都是 `1`（Tempo），而
`TempoChooser::process` **只在 `sync == 0` 时**才读 `delay_frequency` /
`delay_aux_frequency`（operators.cpp:318-344，见 §六里同一条引用）。所以全新实例
上，十一节排好的第 1 列那两个旋钮（AUX FREQ / FREQ）转起来什么都没发生 ——
和 FLANGER 那个 free-rate 旋钮是同一个缺陷，那个已经用 `CellGate` 治过了。

### 12.2 改法：跟 FLAN 一样加闸门，不换内容

```cpp
{ "TIME", withPrefix (p, { "aux_frequency", "frequency",
                           "filter_cutoff", "filter_spread",
                           "damping",       "feedback" }), 6,
  {}, {},
  { { "aux_frequency", "delay_aux_sync", { 0 } },
    { "frequency",     "delay_sync",     { 0 } } } },
```

不给这两格换一格"节奏值读数"：抽屉为这件事已经打过一次架（§十一，
"抽屉在右边几百像素处说 Tempo Dotted 和 4/1，跟 chip 说的一样"）。
节奏是 chip，chip 是菜单；旋钮要么活，要么不在。

### 12.3 实测两个态

| sync | traced | 抽屉 | 画面 | 格子 |
|---|---|---|---|---|
| Tempo（出厂） | `cells 4 cols 2` | 148 | 820 | CUTOFF/SPREAD、DAMPING/FEEDBACK |
| Free | `cells 6 cols 3` | 224 | 744 | §11.2 那六格原样回来 |

两个 tap 各自一道闸：一主一辅只切一个会是 4 或 5 格（半闸状态），不是任何一个
出厂态会走到的形状，所以脚本里两个一起设。

### 12.4 ★ 坑：闸门是**后缀**匹配，`aux_frequency` 必须排在前

`FxDetail::buildCell` 的匹配是 `name.endsWith ("_" + gate.param)`，而
**`delay_aux_frequency` 也以 `_frequency` 结尾**。两条闸门顺序反了，
辅助 tap 的旋钮会被主 tap 的 sync 管住 —— 而且两边都是 Tempo 时**完全看不出来**，
只有一边切 Free 才暴露。

`aux_frequency` 排在前面就对了：它是唯一能匹配辅助名的，循环取首个匹配即 break，
主名 `delay_frequency` 匹配不上它，落到第二条。这条已写进 `PanelLayouts.h` 的注释。

### 12.5 副产品：画面白赚 76px

Tempo 是出厂态，也就是绝大多数时候的样子：抽屉 224 → 148，画面 744 → 820，
滤波响应那一半（`262 Hz · 8.0 oct`）从被压着变成完整露出来。旋钮直径不变（仍 72）。
