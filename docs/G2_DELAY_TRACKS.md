# DELAY 改画「双轨时间线」（G2，2026-11-19）

改动在 `Source/ui/Visualisers.h` 的 `FxDelayView`，**引擎零改动**。
新代码：`50af790`（画法） + `87fd534`（四段自检） + `15d09fe`（两小修）。

---

## 一、为什么要换画法

不是"不好看"，是**这张图里没有声像这一维**。

改前把 `delay_style` 依次写 0..3、其余参数不动，截四张（2026-11-19 17:41，
`G2_DELAY_BEFORE.png`）：MONO 那张几乎是空的（4 s 的 delay 落在轴的最右端），
STEREO / PING PONG / MID PING PONG 三张**一模一样** —— 一根竖线，一个圆点，
右边几根快看不见的竖线。三种 style 的区别只存在于左上角 chip 的字里。

同一组图还量出第二个问题：横轴是 log 的 2 ms…4 s，1/8 音符（250 ms）落在
**63.5%**，左边 60% 在任何设置下都在画空气；反过来，4 s 的 delay 整条尾巴挤在
最右几十像素里。

## 二、引擎里本来就有两条时间线

| 行 | 事实 |
|---|---|
| `delay.cpp:72-73` | STEREO / PING / MID 下，右声道的频率被 `aux_frequency` 覆盖 ⇒ **两个声道是两条独立时间线** |
| `delay.cpp:86-89` | PING PONG 把右声道 feedback 钉成 **1.0** |
| `delay.cpp:84-85` | MID PING PONG：左声道周期 = main + aux |
| `delay.cpp:363-375` | `tickMonoPingPong` 每 tick 写 `swapStereo(...)`，并把输入先做成单声道和 |

所以空间化不是给图加装饰，是把已经在跑的第二个时间线画出来。

## 三、画法：一个 repeat 一个点，三个轴

| 画面上的 | 即 | 代码 |
|---|---|---|
| 横 | 何时到 | `xFor`（线性） |
| 上下 lane | 哪个声道 | `laneY` |
| 直径 | 还剩多少电平 | `1.5 + 4.3 × level` |

四种 style 是从引擎算出来的，不是套上去的（`Tracks::tracks()`）：

```
MONO           一条轨，n × 一个周期
STEREO         两条轨，n × main 与 n × aux，互不相连（两条独立梳子）
PING PONG      R@aux、L@aux+main、R@2aux+main、L@2aux+2main…
               电平每两跳掉一个 feedback —— 一个来回要过两个声道
MID PING PONG  同一条锯齿，但左声道周期是 main+aux，
               所以每隔一个间隔宽 main，且每跳掉一个 feedback
```

`G2_DELAY_AFTER.png` 是同一组参数（main 250 ms、aux 375 ms、fb 0.62）下的四张，
现在是四张不同的画。

两条链颜色分工：L 用 `accent.base`，R 用 `accent.tip`；点与点之间的连线按
**路径**画（stereo 是两条各自走，ping-pong 是一条来回），所以"两条梳子不相干"
和"一个信号在两边跳"在图上不会混淆。

## 四、横轴：线性 + 自适应窗口

窗口由这个 delay 自己决定（`Tracks::window`）：

```
window = niceCeil( clamp( max(最后一个点 × 1.06, max(主,副) × 4.2), 0.005, 8 ) )
niceCeil 取 1 / 1.25 / 1.5 / 2 / 2.5 / 3 / 4 / 5 / 6 / 8 × 10^k
```

含义：至少给四个 repeat 的位置，且总比最后一个点宽 6%（点不会压在边框上）。
线性是因为**等时间要等距** —— 梳子看起来才是均匀的；轴的刻度也从这个集合里取
（窗口的 1/3 向上取整），所以网格线和数字不会打架。

`kMaxSpan = 8 s`：最长 4 s 的 delay 也还有两个 repeat 可以看。

实测窗口：MONO 3.0 s、STEREO 4.0 s、PING PONG 8.0 s、MID 6.0 s。

## 五、手柄：还是三个，还是一拖一参数

| 手柄 | 位置 | 轴 |
|---|---|---|
| 主时间 | 左轨**自己的头** | `delay_frequency`（横向） |
| 副时间 | 右轨**自己的头** | `delay_aux_frequency`（横向），仅 usesAux 的三种 style |
| 反馈 | 左轨第二个点 | `delay_feedback`（只有纵向） |

★ 用"每条轨自己的头"而不是"第一个 repeat"：ping-pong 下**第一个 repeat 落在
右声道**（右声道读的是 aux），按"第一个"取会给主时间一个不存在的点。

★ feedback = 0 时第二个点仍然保留（不画、但留位置），否则拖到 0 就把拖回来的
手柄一起拖没了。

实测（`fxgrab`，plot 650×107；这一行只在手柄**数量**变化时才打，所以下面的坐标
属于打印它的那一刻，y 才是每个 style 都一样的）：

```
MONO    2 handles  [time 88,68.5]  [feedback 168,68.5]                  ← 都在中线
STEREO  3 handles  [time 48,47.6]  [aux time 68,89.4]  [feedback 88,47.6]
```

`y = 47.6` 是 21 + 95×0.28（L 轨），`89.4` 是 21 + 95×0.72（R 轨），`68.5` 是
单轨的中线（21 + 95/2）。STEREO 那一行的 x 对得上：250 ms 在 4 s 窗口的 6.25%
（8 + 640×0.0625 = 48），375 ms 在 9.4%（68）。

MONO 那一行是启动时打的（feedback 还是默认 0.5 ⇒ 窗口 2 s），所以 x 是 88/168；
数量 2 与中线 68.5 才是它的结论。

## 六、style：从"一个 chip 开列表"变成四段

四个并排的盒子，一次点击就是选择。行宽实测（`fxdelyhead`，band 650 宽）：

```
[delay_sync 'FREE'] 6..46   ['250 ms'] 51..103
[delay_style 'MONO'] 107..156   ['STEREO'] 161..216
[delay_style 'PING PONG'] 221..294   ['MID PING PONG'] 299..394
                            ['AUX'] 513..549  ['FREE'] 554..594  ['375 ms'] 599..650
```

左组结束 394，右组从 513 开始，中间 119 px 空着；不挤。
放不下时（抽屉打开、band 更窄）**退回原来那一个 chip** —— 宽度是算过再决定，
不是假设：

```cpp
if (wLeft + wSegs + wRight > row.getWidth()) { segs.clear(); segs.push_back (单 chip); }
```

四段同参数不同值，邻座错位在截图里**看不出来**（错的仍然是"一种 style"），
所以加了自检（`ERRA_FX_SELFTEST=1`）：把四个值各写一遍，找到声明该值的盒子，
按它的中心问一次归属，再核对引擎里的值。

```
delychips  chips 6  live 6  hits 6
           free+1/8 -> sync 1 tempo 9
           stereo 6->9 live 8 hits 8
           segs 4 hits 4 wrote 0123 wrong 0
```

`chips 6` = sync + 时间读 + 四段；`stereo 6->9` = 换成 STEREO 后行里多了
AUX 那一组（形状键生效）；`segs 4 hits 4` = 四段各自答自己的中心；
`wrote 0123 wrong 0` = 四个值都写进去了，没有一次写到邻座。

## 七、新增轨迹行 `fxdelaytap`

每个 repeat 一个 `声道@毫秒:电平`，按时间排序 —— 图上画了什么，可以直接对着
参数核，不用截图。

```
MONO        win 3.000  lanes 1  taps 10  L@250:1.00 L@500:0.62 L@750:0.38 L@1000:0.24 …
STEREO      win 4.000  lanes 2  taps 20  L@250:1.00 R@375:1.00 L@500:0.62 L@750:0.38 R@750:0.62 …
PING PONG   win 8.000  lanes 2  taps 20  R@375:1.00 L@625:1.00 R@1000:0.62 L@1250:0.62 …
MID PING    win 6.000  lanes 2  taps 10  R@375:1.00 L@1000:0.62 R@1375:0.38 L@2000:0.24 …
```

PING PONG 那行能读出它和 MID 的差别：PING 的间隔是 250/375 交替（左轨读 main），
MID 是 625/375 交替（左轨读 main+aux = 625）。

## 八、没做 / 做不到

1. **横向拖动不是 1:1**。手柄仍走 `fxdrag::apply`（按参数单位加），跟另外八张图
   一个机制；线性轴上"鼠标走 1px = 点走 1px"要改成按图取绝对时间，而 sync 模式下
   写 `delay_frequency` 引擎根本不读，那条分支得一起处理 —— 本轮没做。
2. **sync 模式下拖头不动**。既有行为，没变（时间由 division 决定，写频率无效）。
3. 卡片那份图（83 px 宽）不画 L/R 字、不画轴标签：首点离左边不足 18 px 时两个字
   会压在点上，三个 52 px 的标签盒在 83 px 上会叠在一起；网格线保留。
4. PING PONG 右声道 feedback 恒为 1 这件事没有单独画一个"被钉住的 1"：那是引擎
   内部实现，用户设的仍然是 feedback 一个值，图上的衰减已经按往返算对了。

## 九、构建与装机

```
ErraSynth_Standalone exit=0 errorC=0 errorLNK=0
ErraSynth_VST3     exit=0 errorC=0 errorLNK=0
ErraSynth_VST      exit=0 errorC=0 errorLNK=0
```

装到四个落点（`install-vst.sh` 的 verify 三份 md5 与构建输出一致，
slot: main @ `76dffc7` —— 这个 head 里同时有 G3 的 REV 背图频谱，
所以装的是"两个人的改动一起编出来的那一份"，不是只含 DELAY 的中间态）：

```
a479c997620d  %LOCALAPPDATA%\Programs\Common\VST3\ErraSynth.vst3\…\ErraSynth.vst3
a479c997620d  D:\errasynth\ErraSynth.vst3
4af5ec2d966e  D:\errasynth\ErraSynth.dll
```

单 TU 校验（`ErraSynthEditor.cpp`，含 `Visualisers.h`）：exit 0 / errorC 0。

装完重跑四 style，`fxdelaytap` / `fxgrab` / `delychips` 三行与构建时逐字一致。

> 中间踩到一次：18:22 那轮构建时 main @ `0f54a31`，装完 18:29；随后 G3 把
> `971d045`（REV 背图频谱，同一个 `Visualisers.h`）合进 main 并只重编了
> Standalone（18:34）。⇒ 整轮从 `76dffc7` 重建再装，避免"装的树不存在"。
> `C:\osb` 的 `CMakeCache.txt` 里 `SOURCE_DIR` 指的就是 main 那份工作树
> （`…/serum-synth/opensynth`），所以在任何 worktree 里跑 `_build3.ps1
> -BuildTree C:\osb` 编的都是 **main 的源码**。
