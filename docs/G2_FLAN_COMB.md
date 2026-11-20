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
| 图（抽屉开 / 关） | 662×131 / 968×131 |
| 抽屉 | 7 格：SOURCE / FREQ / TEMPO / CENTER / FEEDBACK / DEPTH / OFFSET |
| 图上手势 | CENTER（横）、DEPTH（竖）、FEEDBACK（滚轮） |
| 没有手势的旋钮 | `flanger_frequency`、`flanger_phase_offset` |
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

## 五、OFFSET 为什么不做成拖拽

`flanger_phase_offset` 是唯一没有手势的旋钮之一，但它在图上**没有位置**可拖：

offset 让右声道的 LFO 相位差 0..360°，而相位走完一圈时 delay 是**来回**走的
（`triangleWave`）。把"右梳应该落在哪个像素"当成一个位置去解，绝大多数取值上会
有**两个答案** —— 一个手能拖的东西不能有两个答案。

所以它挂在滚轮上，`Shift + 滚轮`：

```
combwheel  0.333 -> 0.508 -> 0.158   top 1.000
           ↑ +0.7 dy           ↑ −1.4 dy        ↑ 到顶是钳位，不是回绕
```

一档（dy 0.7）是 0.175，也就是 63 度。`handleTip` 里写着 "shift + wheel for the
stereo phase"。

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

## 八、还没做的

- **左端 13–300 Hz 那段几乎是平的**，因为 `ratio < 1` 时本来就没有齿。这是物理事实，
  不是漏画。
- **齿密处没做降采样**：370 Hz 的齿在 20 kHz 处还有 10px/齿，没糊。真糊了再照
  `SpectrumScope::minPitch` 那套做。
- **OFFSET 仍然只能在滚轮和抽屉里改**，见第五节。
