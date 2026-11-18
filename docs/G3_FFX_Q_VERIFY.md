# F.FX 的 Q 映射 —— 核验报告

**对象**：`Visualisers.h:12300`（`FilterResponseView::responseDbAt`）
**起因**：修 EQ 的 Q 时发现同一行写法出现在 F.FX 里，当时记了「另记一笔，先核验」。
**结论**：这一条比记的那一笔严重 —— 不是「一行数字错」，是**一个线性式硬套五种不同映射**。
本轮**只核验，没改**。

---

## 一、引擎侧的真实映射

F.FX 走 vital 的 `filter_module`。八种模型各插自己的滤波器
（`filter_module.cpp:181-188` 的 `enable` 分支）：

| model | 枚举 | 实际滤波器 | reso → Q 映射 | 出处 |
|---|---|---|---|---|
| 0 | Analog | **SallenKeyFilter** | `2.15 · √r` | `sallen_key_filter.cpp:249-250` |
| 1 | Dirty | DirtyFilter | `0.1 + 2.05 r`（+ drive boost） | `dirty_filter.cpp:128` |
| 2 | Ladder | LadderFilter | `0.001 + 4.099 · r`（12dB）<br>`0.001 + 4.099 · sin(rπ/2)`（24dB 起） | `ladder_filter.cpp:105-109` |
| 3 | Digital | DigitalSvf | `0.5 + 15.5 r³` | `digital_svf.cpp:234-235` |
| 4 | Diode | DiodeFilter | `0.7 + 16.3 r³` | `diode_filter.cpp:104-105` |
| 5 | Formant | FormantFilter | **不是 Q**（带宽） | — |
| 6 | Comb | CombFilter | **不是 Q**（feedback 0→1） | `comb_filter.cpp:147` |
| 7 | Phase | PhaserFilter | `0.0 + 1.0 r` | `phaser_filter.cpp:61` |

`Analog` 那条最容易看走眼：枚举叫 Analog，实际接的是 **Sallen-Key**，而且是唯一一个 `sqrt` 映射的。

## 二、绘图侧

`Visualisers.h:12300` 只有一行：

```cpp
const double q = 0.5 + (double) s.reso * 9.5;     // 线性，0.5 → 10
```

它只喂给 `default:` 分支（`magnitudeDb`），也就是 **low / high / band / notch** 四种形状 ——
背后是上表前五个模型。`formant`（12305）、`comb`（12317）、`phaser`（12327）、`peak`（12336）
各走自己的分支，**根本不读 q**。

所以受影响面是：**Analog / Dirty / Ladder / Digital / Diode 五个模型**，
在 12dB / 24dB / notch / band 这几种 style 下的曲线。

## 三、偏差

| reso | Analog | Dirty | Ladder 12dB | Ladder 24dB | Digital | Diode | **绘图** |
|---|---|---|---|---|---|---|---|
| 0 | 0.00 | 0.10 | 0.00 | 0.00 | 0.50 | 0.70 | **0.50** |
| 0.3163（默认） | 1.21 | 0.75 | 1.30 | 1.95 | 0.99 | 1.22 | **3.50** |
| 0.5 | 1.52 | 1.12 | 2.05 | 2.90 | 2.44 | 2.74 | **5.25** |
| 1.0（顶） | 2.15 | 2.15 | 4.10 | 4.10 | 16.00 | 17.00 | **10.00** |

默认 reso 下的倍数：**Dirty 4.7 倍、Digital 3.5 倍、Analog / Diode 2.9 倍、Ladder 1.8–2.7 倍**。

推到顶是反的：Digital / Diode 的引擎 Q 到 16 / 17，绘图却只到 10 —— **绘图的共振峰比真实的矮**。
也就是说这条线不只是「偏大」，它**穿过**了真实曲线，按 reso 位置不同，有时高估、有时低估。

## 四、为什么不能像 EQ 那样改一行

EQ 三个波段全部接 `DigitalSvf`，一个三次方就够。F.FX 是五种映射，形状都不同：

- `√r`（Analog）
- 线性（Dirty / Ladder 12dB / Phaser）
- `sin(rπ/2)`（Ladder 24dB 起）
- `r³` 但**界不同**（Digital 0.5→16 vs Diode 0.7→17）

要改就得在 `kindFor` 之外再分一次 model，或者把 `filterdraw::qFor(model, style, reso)` 立起来。
后者更干净，但 `filterdraw` 是十只踏板共用的命名空间 —— 按规矩要走公共层申请，不是我自己能动的。

## 五、附带发现（两件，都不是 bug，但都值得知道）

1. **Analog 的共振峰只有 +6.7dB**（Q 上限 2.15）。绘图窗口是 `24 / -48`
   （`filterdraw` 的 `filterMagnitude`），+6.7dB 在 72dB 的窗口里只占 9% 高度 ——
   就算映射修对了，Analog 的 resonance 旋钮在图上几乎看不出峰。这是模型本身的特性
   （Sallen-Key 的共振上不去），不是画错。要不要给 Analog 换个窗口，是设计问题。
2. **`Kind::peak` 用的是另一套公式**（`18·reso − 6`，夹在 −12..+18，`12336-12338`），
   跟 Q 无关。也就是说同一个「reso」旋钮，在不同 style 下被画成三种不同的东西
   （Q、峰高、feedback）。这没错 —— 引擎那边本来就是三种东西 —— 但用户看到的是同一个旋钮名。

## 六、等你定

1. 修不修？修的话走公共层（`filterdraw::qFor(model, style, reso)` 一条），我在 G3 提申请。
2. 还是保持现状，只在文档里记一笔（毕竟 F.FX 的主要用途是看形状，不是量共振）？
3. Analog 的窗口要不要单独放宽（另开一件，影响 F.FX 与 OSC 页 FILTER 列两处）。
