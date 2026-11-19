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
- 曲线不随时间滚动，也不参与动画 —— 它是设定值的图，不是信号。
- STEREO 的右轨仍然只有点没有光标（既有，未动）。
- 横向拖动仍然是「按 log 轴 1:1」，没有做按 dB 的吸附。
