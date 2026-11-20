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
