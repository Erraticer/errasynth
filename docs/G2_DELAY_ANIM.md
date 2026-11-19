# G2 — DELAY 图上的到达时钟

2026-11-19。图上原来没有时间，只有参数：30 Hz 轮询一直在问，但 `syncFromEngine`
在参数没变时 `return`（`s.sameAs (shown_)`），所以整张图是静的。这一版给它一条
自己的时钟，repeat 每到一个，图上的那个点亮一下，并且有一条光标一格一格地走。

## 一、时钟从哪来

不是墙钟，也不是宿主位置。DELAY 在引擎里是自由运行的环形缓冲：

| 位置 | 事实 |
|---|---|
| `memory.h:56-57` | `push()` 每来一个样本把写头 `offset_` 推一格 |
| `memory.h:84-87` | `hardReset()` 只 `memset` 内容，不动写头 |
| `delay.cpp:46-49` | 唯一重建缓冲的是 `setMaxSamples`，只在采样率/过采样变化时 |

所以「下一拍什么时候到」= 已处理样本数 ÷ 采样率，对周期取模。

`ErraSynthAudioProcessor` 因此多了一个 `audioSampleClock_`：

- `processBlock` 里一次 `relaxed` 累加 `totalSamples`（`PluginProcessor.cpp` 取
  `totalSamples` 之后，与 `countAudioBlock()` 同一处）；
- `prepareToPlay` 里归零 —— 同一时刻引擎会 `setSampleRate` 重建缓冲，两边的相位
  一起回到 0；
- `audioSampleClock()` 给视图读。

累计的是**输出**样本。链路可能过采样，但计数与周期都以输出样本为单位，
倍数在取模里抵消，所以这张图不需要知道 oversample，也不需要改 `/d/vital`。

## 二、视图怎么用

`FxDelayView::animate()` 每 tick 做三件事：

```
animSec_ = (clock - base) / rate
beat     = floor (animSec_ / period)
head    += 这一 tick 跨过的拍数
```

`head` 在绘制时对「站位」取模，得到「刚到达的那一个」。PING PONG 下站位就是锯齿链，
所以光标是沿 L/R 交替走的 —— 看起来像球在两条轨之间弹。

两处视觉：

- **光标**：主 path 的 head 位置立一条 `drawTimeCursor`（带 + 光晕 + 白芯），
  LFO 与包络已经在用同一套语言；
- **点**：head 的点按 `(1 - phase)²` 放大（最多 2.05×），并加一圈比手柄外圈大的淡光晕。
  光晕是为了手柄：三个可拖手柄是白圆盘 + 描边、画在点之后，放大单独用会被盖住
  （实测两帧相减只差 17 个像素，就是因为 head 正好落在手柄上）。

## 三、三个门限

1. **周期 < 100 ms 不动**。30 Hz 一帧 33 ms，1/32 @ 140 BPM 是 54 ms —— 一个周期
   不到两帧，动起来是与轮询频率打架的频闪，比静止更糟。
2. **站位上限 8 个**（且 `level ≥ 0.04`）。图上有二十四五个点，尾部是 2 px、间隔
   60 px，光标一半周期耗在那里读起来像边框闪。
3. **卡片不动**（`plot_.getWidth() < 200`）：卡片那张 83 px 的图与这张是同一个类，
   十四张卡 30 Hz 重绘换不到任何能看见的东西。

另外 `getSampleRate() == 0`（设备还没起来）时把 `animating_` 清掉 —— 否则上一帧的
`true` 会留下，30 Hz 空转，且轨迹行报一个不走的时钟。

## 四、实测

`_ws/_g2_delay_anim.py` 用 155 端口那套控制口设参数，逐帧只读 trace 的**增量**，
所以「启动瞬间那几行」不会被当成当前值。

```
250 ms   fxdelayanim  sec 2.680  beat 10  head 10  phase 0.720
         fxdelayanim  sec 2.860  beat 11  head 11  phase 0.440
         fxdelayanim  sec 2.970  beat 11  head 11  phase 0.880
         fxdelayanim  sec 3.080  beat 12  head 12  phase 0.320

110 ms   fxdelayanim  sec 2.680  beat 24  head 24  phase 0.364
         fxdelayanim  sec 2.910  beat 26  head 26  phase 0.455
         fxdelayanim  sec 3.030  beat 27  head 27  phase 0.545

 50 ms   设置之后 8 帧全部 no fxdelayanim —— 门限生效
```

`beat = floor(sec / period)` 每一行都对得上（2.680 / 0.25 = 10.72 → 10；
2.910 / 0.11 = 26.45 → 26），`phase` 是该帧在一个周期里的位置。

## 五、没做

- **点的直径仍是算出来的电平**（`feedback^n`），不是引擎实测的 wet 包络。
  要真电平得在 `delay_module.cpp` / `sound_engine.cpp` 发布一条包络 status output；
  只碰 `.cpp`，不会踩「改 `/d/vital` 的 `.h` 后增量不重建」那个坑，但那是第二步。
- **窗口不滚动**：图上仍然是「从输入算起的 4 个多周期」，动画是「最近几次到达」
  在这张静态梳子上循环。滚窗口会把三个手柄一起推着走，代价与收益不成比例。
- **STEREO 的右轨没有光标**：两条独立梳子各跑一个全高光带就是网格，不是位置；
  右声道保留点放大。
