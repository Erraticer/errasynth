# G3 实测：F.FX · REV · CHOR · EQ

量于 2026-11-17 夜，装着的 `main` 构建（源码与 `d0b7526` 一致，中间十笔只改 docs）。
四只踏板的抽屉全部打开（`ERRA_FX_DRAWER=1`），逐只按 pedal 号取数，不看截图猜。

工具：`_ws/_g3_measure.py --pedal <name>`（本组新写的，放在 `_ws/`，不入库）。
它做的三件事：起进程前用 `ERRA_SYNTH_FX_PEDAL` 定住踏板（不碰鼠标）、按 **pedal 号**取
`detail screen` 行（`newest_detail` 会拿到最后画的 EQ，不能用）、存整页图 + 带区 3x 裁图。

## 一、四个抽屉的实测数字

带区的布局空间是 **1036×131**，屏幕渲染 777×99（×0.75；窗口在 150% DPI）。
抽屉格 72×63，格间 4，组间 10。

| 踏板 | 格数 | 列数 | 抽屉宽 | 图宽 | 抽屉占带区 |
|---|---|---|---|---|---|
| F.FX（Analog 等七种模型） | 8 | 4 | 312 | **656** | 30% |
| F.FX（Formant） | 13 | 7 | 546 | **422** | 53% |
| REV | 12 | 6 | 476 | 492 | 46% |
| EQ | 12 | 6 | 464 | 504 | 45% |
| CHOR | 10 | 6 | 470 | 498 | 45% |

`drawercells placed N of M` 四只全部 `N == M`，**没有一格叠在另一格上**。
`ffxbar` 出现 **0 次** —— F.FX 顶部那条模式显示确实删干净了。

## 二、四条第一手问题

### 1. REV：最右两格的题注比格子宽，压过组缝（→ 公共层，已提）
`LOW SHELF CUTOFF` / `HIGH SHELF CUTOFF` 是 17 个字符，72px 的格放不下。
`FxPedals.h:2438` 那句「72 是十套布局里最宽的题注加边距」是按旧名字 `HIGH SHELF G`
（12 字符 ≈ 66px）算的。溢出约 21px：左边那条压过组缝进到邻列，右边那条顶到面板圆角边。

根因不是格宽，是 **REV 五个组却没有组标题行**：`bandShowsGroupHeaders()` 只认
`"compressor"`，所以 REV 每个题注都必须自带组名。加上 `"reverb"` 之后
`applyGates()` 里的 `shortenCaptions()` 会自动把五组的公共首词摘掉
（`SHELF CUTOFF` / `SHELF GAIN`，12 字符 ≈ 66px，正好回来），宽度一像素不用改。
已写入 `docs/SHARED_REQUESTS.md` G3 小节，状态待处理。

### 2. EQ：三个模式格是空心的方块（→ 公共层，已提）
`LOW MODE` / `BAND MODE` / `HIGH MODE` 画成一个没有勾、没有字的圆角方块。
参数表里它们的取值都是词（`Shelf` / `High Pass` / `Notch`），`SwitchCell::paint()` 的
第一行 `if (! chip_) return;` 让抽屉形态把词丢了。详见 `SHARED_REQUESTS.md`。

### 3. CHOR：刻度画在图的顶边，压在 `depth 0-30 ms` 上（→ 本组已修）
`FxChorusView::drawPlot` 里 `auto foot = r; foot.removeFromBottom (13.0f);` **丢掉了返回值**，
于是 `foot` 实际是「去掉底部 13px 后剩下的上半部分」：刻度画在顶边，
`depthArea()` 已经为它留出的底部 13px 反而空着（图上能看见一条没有内容的横带），
头一个刻度「2」正好落在 `depth 0-30 ms` 这行字上。

修法：留住返回值，刻度落回底部条；`depth 0-30 ms` 移到图顶那 9px 内缩里 ——
它说的是竖轴（三条横线），和底部那排横轴数字不是一回事。
提交 `f252cc7`，只动 `FxChorusView::drawPlot`，几何一像素没改。

### 4. F.FX：切到 Formant，图一帧之内少 234px（→ 要 erra 拍板）
| | 格数 | 列数 | 抽屉 | 图 |
|---|---|---|---|---|
| 切换前 | 8 | 4 | 312 | 656 |
| 切换后 | 13 | 7 | 546 | 422 |

抽屉不是变宽一点，是 312 → 546（+75%），而且它的左边界从 722 跳到 488，
**向左长**；曲线从 656 压到 422，一帧到位，没有过渡。

可选的三种收场：
- **接受**：换模型本来就是一次大变化，曲线形状也一起变了，宽度的跳变跟在它后面读。
- **给过渡**：让抽屉宽度在 ~150ms 内从 312 走到 546。这活在 `FxDetail`（公共层）里，
  要主会话做，且 `resized()` 每帧都要重排格子，得确认不抖。
- **预占**：F.FX 的抽屉永远按 7 列给宽度，另七种模型下也不缩回 4 列。不跳了，
  但另七种模型白白少 234px 图 —— 不建议。

## 三、F.FX 三条待办的答复

1. **8 → 13 跳变**：数字见上（−234px 图 / +234px 抽屉）。
2. **`MODEL` 组放最前是否合理**：它已经独占一列。`{ "MODEL", { model, style }, 2 }` 在
   `gcols = (n + 1) / 2` 下算 1 列，两个下拉上下叠放，x 相同（722 / 722），四条旋钮列里
   没有混进下拉。所以「下拉和旋钮混排」这件事在横向上并不存在；剩下可争的只是**顺序**
   （最前 / 最后）。现有代码里有理由：`style` 的标签表跟着 `model` 走
   （`getNumStyles()` 按模型给列表，Formant 两个、Comb 四个），倒过来读就是「先挑风格、
   再挑它属于哪个模型」，所以 MODEL 在 STYLE 前面；而 MODEL 组在最前，是它读起来像这一列的头。
   要改顺序是一行的事，等 erra 一句话。
3. **`filter_fx_mix` 不在抽屉里 —— 是的，不是漏了**：它在 `pedalSpecs()` 里作为该踏板的
   mix 参数声明（`FxPedals.h:305`），画成卡片正面的 mix 条；`fxpedals::claimedParams()`
   把它算进去，正是为了不让兜底页再给一份。十只踏板同一套（`distortion_mix` /
   `compressor_mix` / `eq_mix` / `reverb_dry_wet` …）。

## 四、任务单里两处需要更正

- **EQ 的视图不是 `FxBandResponseView`**，是 `FxSectionStackView`（`Visualisers.h:13098`，
  `PedalView::sections` 建它）。`FxBandResponseView`（12426）现在**没有任何踏板在用** ——
  `PedalView::band` 在 `pedalSpecs()` 里一次都没出现，12652 行的注释说它原本画
  `chorus_cutoff`。所以「改 EQ 前先问 G2」这条不成立，EQ 这只没有共用面。
- **`eqLayout()` 的真名是 `equalizerLayout()`**（`PanelLayouts.h:986`）。

`FilterResponseView` 那条共用关系是对的：`FxPedals.h:2094`（F.FX）和
`ModuleTrain.h:3586`（OSC 页 FILTER 列）都在建它。本组到这一轮为止没有改过 F.FX，
所以 OSC 页没有受影响的可能；下一轮动 F.FX 时按任务单验。

## 五、另外看到、但没动的

- **EQ 的中间那段，图里叫 `MID`，抽屉里叫 `BAND`**（`drawBandLabels` 按前缀挑词：
  `eq_band_` → `MID`；抽屉题注来自参数名 `band_*` → `BAND MODE` / `BAND CUTOFF`）。
  布局的组名其实也是 `MID`，所以不一致只在题注这一层。
- **五格组在 2 行的抽屉里会留一个洞**：CHOR 的 `VOICES`（3 格 2 列）右下角、
  F.FX 的 `FORMANT`（5 格 3 列）都空一格。是 2 行网格的算术结果，不是漏排。
- **抽屉开着时没有组标题行**，组与组之间只有一道缝（`kHeaderH` 11px 在 2 行 131px 里放不下）。
  这正是 REV 题注必须自带组名的原因，也说明第二件事（加标题行）能一并解决它。

---

## 六、2026-11-18：F.FX 的 Q + EQ 关着不画把手

两笔都合过 `main`（`857fe2a` / `aea4dd8`），三个目标 `exit=0`，装机版复验过。
落点：`Visualisers.h` 的 `filterdraw::qFor`、`FilterResponseView::responseDbAt`、
`FxSectionStackView::rebuildGrabs / drawPlot / drawBandLabels`。

### 1. F.FX 的 Q：一条线性式换成五条真映射

原来 `0.5 + 9.5 r`。新的是 `filterdraw::qFor(model, style, r)`，每条都在注释里标了
引擎出处（`sallen_key_filter.cpp:249-250` 等，见表 `docs/G3_FFX_Q_VERIFY.md`）。

`resonance = 0.5` 这一档的对照（峰高 = `20 log10 Q`，窗口 24/-48 共 72dB）：

| model | 旧绘图 Q | 新 Q | 旧峰高 | 新峰高 | 峰的图上高度 旧→新 |
|---|---|---|---|---|---|
| Analog（SallenKey） | 5.25 | **1.52** | 14.40dB | **3.64dB** | 20% → **5%** |
| Dirty | 5.25 | **1.13** | 14.40dB | **1.02dB** | 20% → **1.4%** |
| Ladder 12dB | 5.25 | **2.05** | 14.40dB | **6.24dB** | 20% → 8.7% |
| Ladder 24dB | 5.25 | **2.90** | 14.40dB | 9.25dB | 20% → 12.8% |
| Digital（DigitalSvf） | 5.25 | **2.44** | 14.40dB | 7.74dB | 20% → 10.8% |
| Diode | 5.25 | **2.74** | 14.40dB | 8.75dB | 20% → 12.2% |

图：`_ws/shots_g3/ffx_q_analog_{before,after}_*_band3x.png`、
`ffx_q_digital_after_after_band3x.png`。

★ **Analog 修完之后几乎看不出共振**（峰只 3.6dB，占图高 5%）。这不是没修对 ——
Sallen-Key 的 Q 上限就是 2.15，`kMaxVisibleResonance` 自己也写着 2.0。要让它看着
像"有共振"，得给它单独放宽窗口（会同时动 OSC 页 FILTER 列），是另一件事。

### 2. EQ 关着时不画把手

判定放在 `rebuildGrabs`：`! shown_.on` 就 `setGrabs({})`，绘制侧的 off 分支直接返回。
试听/看图：`_ws/shots_g3/eq_off_{check,installed}_before_band3x.png` —— 曲线（细）、
`BYPASS` 词、三个 `LOW/MID/HIGH 0dB` 标签都在，**三个圆点没了**。

★ **标签原本会跟着消失**：`drawBandLabels` 原来从 `grabs()[i].at` 取位置，
grabs 一空，`n = 0`，三个词一起没了。改成用 band 自己的 `hz / gain` 算
（和 `rebuildGrabs` 同一套算术）⇒ 开着时位置逐像素不变，关着时词还在。
词是这三条线彼此的唯一区分，不是可拖的东西。

### 3. 视图类记反了（已更正任务单）

EQ 的视图是 **`FxSectionStackView`**，不是 `FxBandResponseView`。后者是
`PedalView::band`，而 `pedalSpecs()` 里**一个踏板都没用它** —— 本轮第一次改动就落在
这段死代码上，图上一看没变化才发现。判据在 `FxPedals.h` 的 `PedalView` 枚举注释：
`band` = chorus 的 pass band，`sections` = EQ 的三个 band。

### 4. 构建：共用树的撞锁，这一轮撞了三次

`12:57` / `13:02` / `13:14` 三轮，都出现对方的进程插进来：

- `ninja: error: opening build log: Permission denied`（`_build_*.txt` 里 `binarydata exit=1`）；
- `LINK : fatal error LNK1104: 无法打开 CMakeFiles\ErraSynth.dir\Source\PluginProcessor.cpp.obj`。

判据：`.ninja_log` 的 mtime 在变 ⇒ 有人在编，不要去抢。等到**连续 30–36 秒无写入**
再起，最后一轮 VST3 单目标（`scripts\build-line.ps1 -Target ErraSynth_VST3`）才成。
`LNK1104` 报的是 obj 而不是 `.exe`，那是另一个 ninja 在写同一个 obj，不是源码错。

---

## 七、2026-11-18：EQ 曲线背后的实时频谱

erra 的诉求是「背景有个 FFT，能同时看信号」，参照两张 Pro-Q 风格的图。
落点：`Visualisers.h` 的 `FxSectionStackView::updateSpectrum / drawSpectrum`
（+ 成员与常量）。视图类这一页只有 EQ 在用（`FxPedals.h:2112`），别的踏板不受影响。

### 1. 信号取的是哪一条

`proc_.engine().getEqualizerMemory()` —— **EQ 模块自己的输出**，不是主输出。
`EqualizerModule` 自己留了一份 `StereoMemory`，在 mix 之后 push
（`equalizer_module.cpp:177`），vital 自带的 EQ 界面画频谱用的也是这一条
（`equalizer_section.cpp:313`）。所以这张图回答「三个 band 刚做了什么」，
而不是「音色在做什么」——后者是同一页 F.FX 那张图的事。

### 2. ★ 最大的坑：FFT 的采样率不是宿主采样率（整整一个八度）

第一版用 `proc_.engine().getSampleRate()`，图看着完全正常 —— 有柱、随音乐跳、
和曲线同一个轴。**它是错的**：vital 给每个模块的 rate 都乘了过采样倍数
（`framework/processor.h:160-168`），而 `oversampling` 的默认值就是 2x
（控制口实测 `value=1.0`，labels `1x/2x/4x/8x`）⇒ EQ 的缓冲是 **96k**，我按 48k 标 bin。

判据怎么来的（这一步值得留下）：把 LOW MODE 的高通设在 **1kHz**、reso 拉到 **1.0**，
曲线的尖峰和柱子的尖峰都跑到屏幕上，然后**用数字对**：

| | fs | 最响的柱 | 频率 |
|---|---|---|---|
| 修前 | 48000 | bar 24–25 | ≈ 410 Hz（低了一个八度） |
| 修后 | **96000** | bar 32 | **1102 Hz**（1kHz 的高通） |

修后 1102Hz 与 1kHz 相差 0.14 个 bar 宽（一个 bar 是 0.18 倍频程），在分辨率之内。
柱号→频率是这个图**唯一**可能悄悄错的东西，所以留了一行 `eqspec` trace
（`ERRA_SYNTH_TRACE_DRAG=1` 时打印 `fs / host / 最响柱号 / 它的频率 / 电平`）。
它就是这次发现八度错的工具。

修法：`fs = host × 引擎的有效倍数`，倍数照抄 `sound_engine.cpp:268-289` 那段
（44.1k 以上引擎是把倍数减半而不是把 rate 翻倍，UI 跳过这步会「48k 对、96k 错」）。
没有现成的有效倍数访问器 —— `SoundEngine::getOversamplingAmount()` 给的是**请求值**。

### 3. 这张图自己的一套电平窗口

曲线画在 band 的 gain 窗口（±15dB，unity 在中间）；信号电平却是 0dBFS 以下 78dB。
硬塞进 gain 窗口会把每根柱子削在顶上。所以柱子走 **-78..+6 dBFS 铺满整高**：
+6 是留给"最响的柱子别顶到图框"的，跟硬件分析器 0 标记上方那一截同一个道理。

### 4. 状态矩阵（四张图都拍了）

| 状态 | 柱子 | 曲线 | 其它 |
|---|---|---|---|
| 静音（没按音） | 无 | 有 | —— |
| 按住音符 | 有，30Hz 刷新 | 有 | 跟随弹道：涨快落慢 |
| 松开 2s 后 | 无 | 有 | 衰减到 0 后停止重绘 |
| 踏板关闭（`eq_on=0`） | 无 | 细线 + `BYPASS` | 圆点也没有（上一轮的拍板） |

关着不画是有理由的：模块不处理了，那份缓冲就冻住，冻住的柱子会是这一页唯一
对踏板状态说谎的图。卡片上 89px 的缩略图（宽度 < 200px）既不做 FFT 也不画。

### 5. 观感改了两版

第一版是平色柱、柱宽 `pitch-1.5`、顶到图框。看图后改成：每根柱顶亮（0.42）底淡（0.05）
的渐变 + 1px 实色封顶，柱宽 `pitch*0.68`（约 3px 间隙），另加 6dB 顶空。
理由写在 `drawSpectrum` 上：平色的 56 根并排会被读成"曲线下又铺了一层填充"，
而不是"每根一个电平"。

### 6. 构建

`C:/osb` 这一轮又被别的会话占了几次（`ninja.exe` 在跑、`.ninja_log` 的 mtime 在变）。
判据不变：连续 27–30 秒无写入再起。Standalone 单独编了两次（改观感各一次），
最后三目标全量一次。

---

## 八、2026-11-18：频谱改主输出 + 8192 + 装机

erra 拍板三条：① 频谱用主输出 ② 低端台阶上 8192 ③ 装机。
落点仍是 `Visualisers.h` 的 `FxSectionStackView`。

### 1. ★ 最大的坑：主输出与模块缓冲的采样率不一样，且方向相反

上一轮（EQ 模块缓冲）我量出 **96k** 才对；这一轮换成主输出，照搬那套
`fs × oversample` 就**整整错一个八度**。

| 缓冲 | 谁在写 | 采样率 | 依据 |
|---|---|---|---|
| `EqualizerModule::audio_memory_` | 模块自己，在过采样域 | **96k** | `Processor::setSampleRate` 给每个模块乘了倍数 |
| `SynthBase::audio_memory_`（主输出） | `writeAudio` 拷 `engine_->output(0)` | **48k（宿主率）** | `output_total_` 已经把过采样域降回单倍 |

判据都是同一件事：把 LOW MODE 的高通设 1kHz、reso 拉满，看柱峰落在哪。

| | 标称 fs | 柱峰 |
|---|---|---|
| 模块缓冲 + 96k | 96000 | 1102Hz ✓ |
| 主输出 + 96k（错） | 96000 | 220Hz 的锯齿基频画在 440Hz，谐波成一堵齐平的墙，240Hz 以下全空 |
| 主输出 + 48k（对） | 48000 | **1036Hz** ✓ |

`SynthBase::getSampleRate()` 就是 `SoundEngine` 自己的 state，从来没被乘过，
所以主输出**直接用**它。

### 2. 8192 点（`FFT<13>`）

48k 下 bin 从 11.7 → **5.9Hz**。13 阶确认没被别处占用：全树只实例化 11
（音频线程 WaveFrame，不能共用静态 transform）和 9。

### 3. 柱状 → 连续面积 → 256 列（两笔，都有实测理由）

**柱状为什么不行**：对数轴上 20Hz 那根柱宽 1.37 倍频程、440Hz 那根宽 0.13，
低频柱经常**根本不含一个 bin**。实测（220Hz 锯齿 + 1kHz 高通）：
bar 21/22/23/26/27/29/31 高度为 0，18 和 24 满高。谐波间距 220Hz ≈ 37 个 bin，
一根 6-bin 的柱必然落在两根谐波之间。

**面积图之后仍不对**：1kHz 以上是一条平滑斜线。原因不是 FFT，是 56 个桶太宽 ——
1kHz 处一桶 130Hz，跨六个谐波，"取桶内最响 bin"每桶拿到同一个值。
**256 列**时那里一列 14Hz，不到一个谐波间距，梳齿回来。

列数只是绘制密度：~100Hz 以下相邻两列仍共用同一个 bin，那是 8192 点窗的极限。

### 4. 状态矩阵（装机版复验）

| 状态 | 频谱 | 曲线 | 圆点 |
|---|---|---|---|
| 静音 | 无（衰减到 0 后停止重绘） | 有 | 有 |
| 按住音符 | 有，30Hz | 有 | 有 |
| 松开 3s | 无 | 有 | 有 |
| **关踏板** | **有**（新行为） | 细线 + `BYPASS` | 无 |

★ 关踏板时频谱不再消失：原来不画的理由是"模块不处理了，缓冲会冻住"，换主输出后
这条理由不成立了。bypass 恰恰是玩家看频谱判断要不要开的时候。

### 5. 图

`_ws/shots_g3/`：`eqc_v1_classic_*`（构建树，深色）、`eqc_v1_light_*`（浅色）、
`eqb2_on_{on,off,silent}_band3x.png`（三态）、`eqinst_v1_*`（装机版）。

### 6. 装机

main `31f6d29`，15:16:07 装入 `D:/errasynth` + 公共 VST3，三处备份 `.bak-1516`。
md5 三处全对：exe `0079e3…`、dll `43b877…`、vst3 `e160dc…`（D 盘与公共槽一致）。

## 九、2026-11-18：EQ 卡片副本去掉频段文字和频率坐标

### 1. 现象与判据

踏板卡片 89×84，里面装的**就是** `FxSectionStackView` 的第二个实例
（`FxPedals.h:1506` 的 `buildView(false)`，`Visualisers.h:13174` 同一个类），
只是 plot 减 3px 内边距后 **83 宽**。所以卡片上的 `LOW +6dB / MID -6dB /
HIGH +4dB`（`drawBandLabels`）和 `100 1k 10k`（`drawPlot` 里的年代字）不是另一套
缩略图代码，是同一份代码缩到 83px 的结果 —— 三行 8.5pt 字压在 78px 高里，
实测就是糊成一片。

### 2. 一个常量管两件事

`kScopeMinWidth` → **`kDetailMinWidth` = 200**（同一数值，语义扩写）：
低于它 = 卡片副本，既不做 256 列 FFT，也不写字。实测两个尺寸：

| 位置 | plot 宽 | ≥200 |
|---|---|---|
| 卡片副本 | 83 | 否 |
| 细节带 SIZE 75% | 777 | 是 |
| 细节带 SIZE 100% | 956 | 是 |

**卡片保留**：曲线、面积填充、0dB 单位线（曲线的读数基准，去掉就没意义了）、
关踏板时的细线 + `BYPASS`。**去掉**：三条年代竖线、`100/1k/10k` 文字、
三个频段标签。

> 圆点本来就不在卡片上：`buildView(false)` 从不 `setEditable(true)`，
> `rebuildGrabs` 的 `! editable()` 分支早就清空了 grabs。

### 3. 细节带没动

`eq_card_after_held_band3x.png`：三圆点、`LOW +6dB / MID -6dB / HIGH +4dB`、
`100 / 1k / 10k`、频谱全在。

### 4. 坑：`C:/osb` 的源码是 main 的树，不是当前工作树

`C:/osb/CMakeCache.txt` 的 `CMAKE_HOME_DIRECTORY` 写死
`.../serum-synth/opensynth`（main）。**未提交、未合并的改动，用
`_build3.ps1 -BuildTree C:/osb` 构建不出来** —— 这次实测：改完直接建（7 分 28 秒，
三目标 exit=0），截图里卡片文字一个不少，因为编的是旧源码。
提交并 merge 进 main 之后重建（7 分 23 秒，exe 15:40:13）才生效。

判据：exe 字节数变了（26301440 → 26300928）才算进了代码；只看"exit=0 + 时间戳变了"不算。

### 5. 装机（16:05）

head `ba7ef0f`，备份后缀 `.bak-1605`（exe / vst3 / 公共槽 vst3 / dll / INSTALLED.json）。
md5 源与落点三处全对：exe `574116…`、vst3 `a78a7e…`（D 盘 = 公共槽）、dll `025955…`。
装机版复验 `eq_inst1605_*`：卡片只有曲线 + 填充 + 单位线，细节带三圆点 /
三段文字 / `100 1k 10k` / 频谱全在。

## 十、2026-11-18：频谱闪烁 + MODE 开关下的 gain

### 1. "输入显示一直闪"：弹道只有快升 + 纯衰减

旧代码（`updateSpectrum`）：

```cpp
const float now = target > was ? target : was * 0.72f;
```

上升**立即**、下降**无视 target** 只乘常数。编辑器是 30Hz ⇒ 0.72/帧 = **-2.8dB/帧**。
一个稳定音符的 FFT 读数本来就会在两三 dB 内抖，抖上去立刻顶满、下一帧又掉下去
⇒ 同一列在 30Hz 上下跳，看起来就是闪。

新代码：

```cpp
const float now = was + (target - was) * (target > was ? 0.55f : 0.15f);
```

两端都向 target 靠拢（0.15/帧 ≈ 190ms release），与 `AnalysisSpectrumView`
的 `shown * 0.82f + target * 0.18f` 同一形状。上升仍快（0.55/帧 ≈ 60ms）。

**实测**（`_ws/_eq_flicker.py`，14 帧 @90ms，220Hz 音符，阈值 12/255）：

| 版本 | 帧间变化像素（>12） | (>2) |
|---|---|---|
| 旧（装机版 16:05） | 0.80% / 0.75%（两次）| — |
| 新 | **0.00%** | **0.00%** |

0.00% 不等于冻住：静音时频谱仍会消失（`eq_mode3_silent` 无频谱），
按住时有频谱 —— 只是稳态下不再变。

### 2. MODE 打开后 gain 不动：引擎那三支滤波器没接 gain

`equalizer_module.cpp` 的 `init()`：

| 滤波器 | 接了什么 |
|---|---|
| `high_pass_`（LOW MODE） | cutoff、resonance —— **没有 gain** |
| `notch_`（BAND MODE） | cutoff、resonance —— **没有 gain** |
| `low_pass_`（HIGH MODE） | cutoff、resonance —— **没有 gain** |
| `low_shelf_` / `band_shelf_` / `high_shelf_`（MODE 关） | 三者都接 gain |

所以 MODE 开时 gain 对**声音**和**曲线**都不起作用，而 reso 接在同一个滤波器的
`kResonance` 上，所以调 reso 曲线会变 —— erra 看到的就是这个。

顺带一条：`DigitalSvf::setupFilter` 里 `post_multiply_ = gain_amplitude / sqrt(drive)`
在所有风格都会乘，只有 `kShelving` 覆盖成 1.0 ⇒ 真要把 gain 接上去，整条信号会
整体抬降（"整体增益"，不是 band 增益）。erra 选的是**按惯例禁用**。

### 3. 实现（UI-only，引擎没动）

- `rebuildGrabs`：`dead = bs.hasMode && bs.mode` ⇒ 点的 y 落在 unity、
  `axes.down` 置空（`fxdrag::apply` 跳过空名），水平轴保留。
- `drawBandLabels`：`dead` 时打印 `LOW --`，不打印一个没发生的 dB。
- tooltip 写明"开了 MODE 的 band 只能水平拖"。

### 4. 实测（`_ws/_eq_mode_drag.py`，一次按下走 L 形：34px 横向 + 46px 向上）

| 状态 | cutoff | gain |
|---|---|---|
| MODE 关（Shelf） | 45.0 → 52.71 | 7.0 → **15.0** |
| MODE 开（High Pass） | 45.0 → 52.71 | 7.0 → **7.0**（同一笔里的 dy=-32 被丢弃）|

同一笔拖拽、同一个手柄：横向照样改 corner，纵向在 MODE 关时改 gain、MODE 开时
什么也不做。这就是"轴不见了"而不是"手势坏了"。

### 5. 图

`eq_mode_compare.png`（上 MODE off / 下 MODE on）、`eq_mode3_held_band3x.png`、
`flicker_before_frame0.png` / `flicker_after_frame0.png`。

### 6. 装机（16:51）

head `0a273a5`（二进制对应代码提交 `21f4667`，`0a273a5` 只加文档），
备份后缀 `.bak-1650`（exe / vst3 / 公共槽 vst3 / dll / INSTALLED.json）。
md5 源=落点三处全对：exe `182e37…`、vst3 `7b4f0d…`（D 盘 = 公共槽）、dll `862022…`。

> 构建时 `C:/osb` 有别的组在用（16:47:35 起 `ninja -C C:/osb ErraSynth_VST`），
> vst3/dll 在那次里被重链（16:47:29 / 16:50:02）。源仍是 main@`0a273a5`、工作树干净，
> 所以同源；但**装机前必须等 ninja 退出**，否则拷到的是半成品。

装机版复验（全部跑 `D:/errasynth/ErraSynth.exe`）：

| 项 | 结果 |
|---|---|
| 频谱帧间抖动（14 帧 @90ms，220Hz） | >12：**0.00%**；>2：**0.00%** |
| MODE 开，L 形拖 34px 横 + 46px 竖 | cutoff 45.0 → 52.71、gain 7.0 → **7.0**（trace：`dx 30 dy -6 … gain 7.000`）|
| MODE 关，同一笔 | cutoff 45.0 → 52.71、gain 7.0 → **15.0**（trace：`dy -37 … gain 15.000`）|
| 画面 | 三圆点 / `LOW +6dB`·`MID -6dB`·`HIGH +4dB` / `100 1k 10k` / 频谱 |

图：`_ws/shots_g3/eq_inst1650_held_band3x.png`、`flicker_inst1650_frame0.png`、
`mode_drag_inst_*`。

## 十一、2026-11-18：F.FX 拖动被锁成单轴

### 1. 现象与根因

erra："拖动的时候交互好像是单向的，一次拉只能拉 x 或者 y 轴。"

根因不在 F.FX 的 `moveGrab`（它两个轴都写了），在基类 `EngineView::mouseDrag`：

```cpp
juce::Point<int> delta = raw;
if (grabsAnywhere())          // ← F.FX 是唯一返回 true 的视图
{
    if (lockAxis_ == 0) { ... lockAxis_ = |total.x| >= |total.y| ? 1 : 2; }
    if (lockAxis_ == 1) delta.y = 0; else delta.x = 0;
}
```

按下后前 3px 决定锁哪根轴，整个手势另一根轴的 delta 被清零 —— 视图层根本没机会看到它。

判据：`PedalView::response` 只有 F.FX 一只踏板用（`FxPedals.h:304`），
`grabsAnywhere()` 的 override 也全树只有一处（`Visualisers.h:11700` 附近）。
EQ 的 `FxSectionStackView` 不覆盖它 ⇒ 本来就是自由双轴，这就是两只踏板手感不一致的原因。

### 2. 修法：把轴锁从 grabsAnywhere 里拆出来

```cpp
virtual bool locksAxis() const { return grabsAnywhere(); }   // EngineView，默认不变
```

`mouseDrag` 改判 `locksAxis()`；`FilterResponseView` 覆盖成 `false`。
默认值等于旧行为，所以另外八只踏板、OSC 的 FILTER 列、延迟自己的滤波视图一个字节都没变
（它们要么没开 grabsAnywhere，要么不可编辑）。

### 3. 实测（`_ws/_ffx_drag.py`，同一笔按下不松手）

| 手势 | 改前 | 改后 |
|---|---|---|
| A 对角 44 右 + 44 上 | 8 行 trace **全部 `dx 0`**；cutoff 60.00 → **60.00**（一点没动），reso 0.35 → 0.83 | **8/8 行双轴**；cutoff 60.00 → **70.67**，reso 0.35 → 0.83 |
| B 横扫 120 + 下沉 7 | 12 行全部 `dy 0`，reso 不动 | 6 行带 `dy`，reso 0.35 → **0.286**（-0.064）|

A 是 erra 报的那条；B 是轴锁原本存在的理由，现在它的代价被量化出来了：
垂直轴整段行程只有 22px/125px，所以横扫时手下垂 7px 就会写进 reso（约 6.4% 量程）。

### 4. 待 erra 定的三种收尾

1. **就这样**（同 Pro-Q / Vital / 本工程 EQ）：自由优先，横扫会带一点 reso。
2. **Shift = 锁轴**：想精确扫 cutoff 时按住 Shift，平时自由。
3. **纵向 12px 死区**：横扫不动 reso，但故意调 reso 时前 12px 不动（"发黏"）。

### 5. 探针坑：trace 的 box 是屏幕逻辑坐标

`detail screen` 行给的是**逻辑**像素（scale=1.50 时 777 宽的带在屏幕上占 1166 物理像素），
`SetCursorPos` 要的是物理像素。第一次没乘 1.5，按到了窗口别处 ⇒ 0 条 `grabdown`，
输出看起来像"这只踏板根本不能拖"——差点误判成另一个 bug。

图：`ffx_diag_compare.png`（上改前 / 下改后，同一笔对角拖拽）。

### 6. 收尾（erra 定）：Shift 锁轴 + 纵向 12px 死区，18:57 装机

`EngineView` 上多了两个可按视图回答的问题，默认值都等于旧行为，所以只有 F.FX 变了：

| 方法 | 默认 | F.FX | 作用 |
|---|---|---|---|
| `locksAxis()` | `= grabsAnywhere()` | `false` | 默认自由双轴 |
| `shiftLocksAxis()` | `false` | `true` | 按住 Shift 时按前 3px 方向锁一根轴 |
| `axisDeadband(bool vertical)` | `0` | 纵向 `12` | 纵向前 12px 不动，横向 0 |

死区是**消耗**而不是丢弃（`axisTravel`）：攒够 12px 才放行，放行时扣掉这 12px，
所以越过死区后仍然是 1:1，没有跳变；按下与抬起都清零，不会把上一次的手势带进来。

装机版（`D:/errasynth/ErraSynth.exe`，head `02529dc`）四用例实测：

| 用例 | 结果 |
|---|---|
| A 对角 44 右 + 44 上 | 5/5 行 trace 双轴；cutoff 60.0 → **70.7**，reso 0.35 → **0.73** |
| B 横扫 120 + 下沉 7 | reso **0.350 原地不动**（死区挡住了 7px 下沉），cutoff 60 → 89.4 |
| C Shift + 同一笔对角 | 锁在纵向：reso 0.35 → 0.83，cutoff **60.0 不变** |
| D 纯纵向 70 上 | reso 0.35 → **1.00**（12px 抵掉后其余照样 1:1） |
| EQ 回归（`_eq_mode_drag --no-mode`） | cutoff 45 → 52.71、gain 7 → 15，与改前逐位一致 |

**装机**：head `02529dc`，`installed_at` 18:57，备份 `.bak-1856`。
md5 源=落点：exe `6aabc0…`、vst3 `7adbd5…`（D 盘 = 公共槽）、dll `acde75…`。

> 构建时又撞上别组在用 `C:/osb`：第一批三目标里 VST 目标
> `LNK1104: 打不开 formant_filter.cpp.obj`（exit=1104），等 ninja 退出后单编该目标才成
> （18:56:16）。共用构建树**没有锁**，只能靠 `tasklist | grep ninja` 排队。

> `INSTALLED.json` 已被另一条线改成不含 `exe_md5` / `dll_md5` 的写法（18:54:57 那次安装），
> 直接赋值会报"找不到属性"；补字段前先把现有键读进有序字典再写回，别整体重写。

> 皮肤坑：上一次浅色截图把 skin 持久化成了浅色，导致 `_eq_mode_drag` 的白点检测
> （阈值 >200 三通道）在浅色底上把整张图都算成"白"⇒ `no handle found`。
> 跑这类探针时显式带上 `ERRA_SYNTH_SKIN=Classic`。

图：`ffx_inst1856_four.png`（四用例）、`ffx_inst1856_shift.png`、`ffx_inst1856_vert.png`。

#### 6.1 19:06 被 G2 线覆盖重装，20:05 复核

18:57 装完不到十分钟，G2 线在 18:59 那次全量重建（main @ `632a4f4`）之后
19:06 又装了一遍，四个落点全部被覆盖，`INSTALLED.json` 也换成了另一套 schema
（`line` / `slot` / `factory_modules`，没有 `exe_md5` / `dll_md5`）。

**代码没问题**：`git merge-base --is-ancestor 02529dc 632a4f4` 成立，`632a4f4`
正是 G3 的合并提交，F.FX 的双轴 / Shift 锁轴 / 12px 死区全在里面。

但**哈希全变了**（exe `6aabc0` → `e86f50`、vst3 `7adbd5` → `d1f9a4`、
dll `acde75` → `e154a5`）—— 重新链接出来的二进制不逐字节相同，
所以共用装机槽里**不能拿上一次的 md5 当验收判据**，只能跑行为探针。

20:05 用当前装机版重跑四用例（`ERRA_SYNTH_SKIN=Classic`，跑两次补齐被激活吞掉的那个手势）：

| 用例 | 结果 | 哪次 |
|---|---|---|
| A 对角 44 右 + 44 上 | **10/10 行双轴**，cutoff 60.0 → 70.7、reso 0.35 → 0.73 | 第二次 |
| B 横扫 120 + 下沉 7 | reso **0.350 不动**，cutoff 60 → 89.4 | 两次 |
| C Shift + 对角 | 8/8 行只有 `dy`，reso → 0.83、cutoff **60.0 不变** | 两次 |
| D 纯纵向 70 上 | reso 0.35 → **1.00** | 第一次 |

> 每次运行总有一个用例 0 条 trace（0 `grabdown`），换个顺序就有。这是窗口激活吞第一个手势，
> 与功能无关；**判据是\"送达了但是行为不对\"，不是\"这次没送达\"**。

已在 `INSTALLED.json` 补回三个 md5 与 `verified_by`（原文件备份 `.bak-2006`），
保留 G2 写的 `line` / `slot` / `factory_modules` 等键。

## 十二、2026-11-18：F.FX 也接上实时频谱（EQ 的频谱抽成公共组件）

### 1. 需求

erra："我 filter 那里是不是也可以加一个像 eq 那里的那个显示，正在播放的那个音频。"
两条拍板：**信号源用主输出（和 EQ 一致）**；**只在 F.FX 上开，DELAY 的滤波视图不动**。

### 2. 为什么抽公共而不是复制

两处几乎同构：同一个基类 `EngineView`、同一条频率轴（`fxview::kFMin..kFMax` + `xForHz`）、
同一个数据源（`getAudioMemory()` + `getSampleRate()`）、同样 83px 的卡片副本。

真正不同的只有三处，全是参数：

| 参数 | EQ | F.FX |
|---|---|---|
| 基线 `base` | `r.getBottom() - 11`（底下一行是 100/1k/10k） | `r.getBottom()`（网格画满高度，没有字带） |
| 强调色 | `accent_.base` | 同（`kAccentFilter`） |
| 是否启用 | 恒开 | 构造参数，只有 F.FX 传 true |

复制一份的代价是：采样率那条 48k/96k 的注释、弹道 0.55/0.15、256 列的理由，都要写两遍，
以后改一处忘一处。上次就是抄公式抄出了"整图低一个八度"。

所以搬进 `fxview::SpectrumScope`：`update(proc, live, traceTag)` 返回"要不要重绘"，
`draw(g, r, base, accent)` 只画。EQ 侧 225 行 → 12 行，净减 30 行。

### 3. 三处必须自己回答的问题，留给调用方

1. **`live` 判据**：`isShowing() && plot_.getWidth() >= SpectrumScope::kMinWidth`。
   卡片副本 83px 不做 —— 实测卡片里确实没有频谱（`ffx_cards_row.png`）。
2. **`base`**：见上表。
3. **踏板的 on/off 不进 `live`**：关着也要画，这是上一轮为 EQ 定的规则，F.FX 沿用。

### 4. 实测（`_ws/_ffx_spec_shot.py`，按住 A3=220Hz）

| 状态 | 频谱 | 曲线 |
|---|---|---|
| 静音 | 无（衰到 0 停重绘） | 有 |
| 按住 | **有**，梳齿到 261Hz 拐点后迅速衰减（滤波器在削高频） | 有 + 圆点 |
| 松开 2s | 无 | 有 |
| **关踏板（按住中）** | **有**（bypass 是全频段，梳齿一直铺到高频） | 细线 + `BYPASS`，无点 |

帧间抖动（`_eq_flicker.py --pedal filter_fx`，14 帧 @90ms）：

| 踏板 | >12 灰阶 | >2 灰阶 |
|---|---|---|
| F.FX | **0.00%** | **0.00%** |
| EQ（回归） | **0.00%** | **0.00%** |

频谱定位（trace `ffxspec`）：`fs 48000  peakbar 88  hz 217.841` —— 220Hz 的基频落在
217.8Hz，与 EQ 的 `eqspec` 逐位相同（同一份实现、同一个信号、同一列宽 14Hz）。

### 5. 已知限制（都不是 bug，是选择）

1. **频谱是链尾，不是 F.FX 出口。** vital 的 `constants::Effect` 顺序里 F.FX 后面还有
   flanger / phaser / reverb / frequency_shifter，所以 REV 开大时背影会被铺糊。要看干净信号
   得给 `FilterModule` 加 StereoMemory —— 改 `D:/vital` 引擎，本轮没做（erra 选的方案）。
2. **`FFT<13>` 现在有两个使用者**（EQ 与 F.FX 各一个 `SpectrumScope`）。同一阶只有一个静态
   transform，所以靠调用方的 `live` 保证不同时跑：FX 页一次只开一只踏板抽屉。若以后有两个
   频率图能同时可见，这条就破了，要重新设计（共用一个 scope 或换阶）。
3. **`PedalView::response` 全树只有 F.FX 一只**（`FxPedals.h:313`），所以 G2 的 DELAY 不受
   影响。构造参数是**按 prefix 判**的（`spec_.prefix == "filter_fx_"`），不是按视图类型，
   避免以后新增第二只滤波图时悄悄继承。
4. 曲线本身有面积填充（黄色），频谱也是同一强调色，通带内两层叠在一起。EQ 没有曲线填充，
   所以这边比 EQ 更"满"。要不要给 F.FX 单独降 alpha，等 erra 看实际效果再定。

### 6. 图

`ffx_spec_held_band3x.png`（按住）、`ffx_spec_silent_band3x.png`、`ffx_spec_off_band3x.png`、
`ffx_cards_row.png`（卡片行，确认卡片无频谱）、`eq_after_scope_held_band3x.png`（EQ 回归）。

### 7. 装机（22:19，`325e5b5`）

- 先对 main 树重跑一次 `cmake -G Ninja -S <repo> -B C:\osb -DCMAKE_BUILD_TYPE=Release`，
  把构建戳写成 `ErraSynth build stamp: 325e5b5 at 2026-11-18 22:17`。
  **坑**：21:19 那轮产物的戳还是 `97349ae`，看起来像"没编"，其实戳只在 configure 时写。
  所以戳**不能当"这次到底编没编"的判据** —— 它只能证明 configure 的时间点，
  内容要靠 md5 + 行为探针。反过来说，要用戳当验收依据，必须先 `-Configure`。
- `ninja -j8` 三目标 116 秒，`exit=0`，`error C` 0 条；LNK 只有 46 条既有 `LNK4006`
  （`sound_engine.cpp.obj` 重复符号，长期存在，不是本轮引入）。
- 四落点 md5 与源逐位一致：exe `cc276a3a`(26302976)、vst3 `5c8365f7`(26239488)、
  dll `4694104a`(26104832)；`D:\errasynth` 与 `%LOCALAPPDATA%` 两处 vst3 同 md5。
  旧版备份后缀 `.bak-2221`。装前确认 `FL64` / `ErraSynth` / `ninja` 三个进程都没在跑。
- 装机版冒烟（`_ffx_spec_shot.py --exe D:/errasynth/ErraSynth.exe`）：控制口 9765 起，
  `filter_fx_on/model/style/cutoff/resonance/mix` 全部写入成功；静音无柱、按住 220Hz 出梳齿。

## 十三、2026-11-18/19：REV 衰减图改三分区（体 / 曲线 / 读数）

### 1. 为什么改

原来的横轴是**自适应**的（窗口 = 预延迟 + T60），尾巴永远从左上画到右下。四档实拍
（0.25 s / 1 s / 8 s / 64 s）曲线斜度完全相同，只有条纹密度和右上角数字在变
⇒ `reverb_decay_time` 这个旋钮**没有形状反馈**。

改成**固定对数轴 10 ms – 100 s**（四个十进位，`Geo::kAxisMinSecs/kAxisMaxSecs`），
唯一能把 15.6 ms – 64 s 放进同一屏的轴。代价：指数衰减画在对数时间轴上右端必然
收敛成陡降，0.25 s 那档几乎是一道墙 —— 形状物理正确但不如斜线"顺眼"；
另一个方案（线性轴 + 1-2-5 窗口）保持直线但长度只在跨档时跳变，没采用。

### 2. 三分区几何（`zonesOf`，按**比例**算，不是固定像素）

| 区 | 宽度 | 画什么 | 拖什么 |
|---|---|---|---|
| 柱体 `bodyW = min(w*0.32, h*1.45)` | ~156 @968×131 | 旋转体线框：顶部椭圆口 + 半径 = 剩余电平 | 横拖 = SIZE，纵拖 = DECAY |
| 曲线 | 余下到读数前 | 对数轴包络 + 100ms/1s/10s 刻度（带底板） | 左竖线 = 预延迟，右边缘 = DECAY |
| 读数 | 123 | T60 / ECHO SPACING / PRE-DELAY 常驻 | 无（`Part::none`） |

柱体纵轴按**口高内缩**：`yFor(t)` 的映射域是 `[r.getY()+口高, r.getBottom()]`，
否则顶上的口椭圆会被上边缘切掉半个（第一版就是这样，截图可见）。

### 3. 修掉的两个真 bug（都是"抓不到"，看起来像"没反应"）

1. **零预延迟时左竖线废掉**：`preX` 落在柱体右边界上，`hitTest` 先判
   `z.barrel.contains()` 把那一像素吃掉 ⇒ 预延迟能从图上拉下去、**拉不回来**。
2. **decay 最短时右边缘废掉**：16 ms 尾巴在四对数轴上只有 10 px，`endX` 落进
   `preX` 的 ±7 px 内，先判右边缘会让左竖线永远抓不到。

修法：`hitTest` 改成**细句柄（±7 / ±9 px）先判、区域后判**，句柄加 `onRow`
（`|y - 曲线垂直中心| <= 8`）限定在曲线行内，避免整条带上下都触发。

### 4. ★ 事故：三次构建编的都是 main 树的源码

`C:/osb` 的 CMakeCache 写死 main 树。在 `D:/errasynth-ws/fx-g3` 里**未提交**的改动
根本编不进去 —— 证据是我新加的几何 trace 字段一个都没出现在 trace 里，而三次
"修了好像没用"的调查全在查一个没被编译的版本。
⇒ 顺序固定为 **commit → `git merge ws/fx-g3` 进 main → 从 main 重建**。

### 5. 探针踩的三个坑（都写进 `_ws/_rev_body_drag.py` 头部）

- **不能按"全文件行数"切 trace**：30 Hz sync 也会灌行，切点之后混进上一次的 `down`
  行 ⇒ 同一个点报出两个 part（`part` 看起来"错位一格"）。改成**数 `down` 行**
  （只在 `mouseDown` 写），取"第 n0 条"，解析用正则 `part\s+(-?\d+)\s+at\s+(-?\d+),\s*(-?\d+)`。
- **不能用点击去测量分区**：一次扫描 60 次点击会**动参数**（decay 被推到 6.0 oct = 64 s），
  后面所有用例的分区全乱。正确姿势是只悬停、不点击（`mouseMove` 加 hover trace，未做完）。
- **指针离开图区会让整条带重新分栏**：图区 492 → ~890 单位、曲线 163..368 → 190..835，
  所有分区跟着移动。所以扫描不能越过图区右边界（在读数列的 `part 0` 连续 3 次就停）。

### 6. 验收

| 用例 | 期望 | 结果 |
|---|---|---|
| A 柱体对角拖 | SIZE 和 DECAY 同时变 | 通过 |
| B 柱体水平拖 | 只变 SIZE | 通过 |
| C 读数区拖 | 完全不动（`part 0`） | 通过 |
| D 右边缘竖拖 | 只变 DECAY | 通过（revd19：`part 3`、decay −1.61、size 不动） |
| E 左竖线横拖 | 只变预延迟 | 通过（revd13：pre 0 → 0.027，`part 4`） |

D/E 没有在**同一干净批次**里一起过：全量跑时探针自己把 decay 推到 64 s 导致漂移。
要彻底解决得把测量从"点击"改成"悬停"。

### 7. 装机（2026-11-19 00:06，`61b5505`）

- main 树重跑 `cmake -G Ninja -S <repo> -B C:/osb -DCMAKE_BUILD_TYPE=Release`
  ⇒ 戳 `61b5505 at 2026-11-19 00:03`。
- `ninja -j6` 三目标 150 秒 `exit=0`、`error C` 0 条，LNK 仅 46 条既有 `LNK4006`。
- 产物：exe `f58057c4`(26315264) / vst3 `a537eaa4`(26251776) / dll `9682842e`(26116608)，
  三产物各内嵌 `61b5505` 一次、`8037cb7` 与 `325e5b5` 均为 0。
- 四落点 md5 与源逐位一致，旧版备份后缀 `.bak-0006`。装前 `ninja` / `FL64` /
  `ErraSynth` 三个进程均未运行。
- 代码与 23:53 已跑过 revd19（D 用例通过）的 Standalone 是同一提交，本轮只是重新链接，
  没有再做一轮鼠标验收。

## 十四、2026-11-19：REV 去掉读数栏，腔体改成「宽度=SIZE、高度=DECAY」

### 1. 理由（erra 的三条反馈）

1. 右侧那 6 行字（T60 / ECHO SPACING / PRE-DELAY 各一行标签一行数值）**挤成一团**：
   列宽 123 px、高 131 px，三组 `8px 标签 + 12px 数值` 上下叠，实测互相压字，读不出来。
2. 左边那个柱体**太丑**：把 decay 包络绕轴旋转，得到一个"宽口花瓶"——稠密环 + 喇叭口。
3. **"为什么是交互上变深而不是变宽"**：旧实现里半径 = 剩余电平 = decay，`reverb_size`
   只改环的疏密（几像素），所以拖 size 时唯一可见的变化是 hover 高亮（变深）。
   这和"size = 房间大小"的直觉正好相反。

### 2. 改法

- **删掉读数区**：`zonesOf` 只剩 `barrel + curve`，`drawReadouts()` 与曲线右上角两个
  chip 一并删除（`timeText` 在 REV 里也随之无用，一起删）。数值回到各自的旋钮上。
- **腔体换映射**：
  | 参数 | 映射 | 范围 |
  |---|---|---|
  | `reverb_size` | **半径** | `0.20..0.42 × 区宽`（尺寸 0→1 宽度翻倍） |
  | `reverb_decay_time` | **高度** | 12 个八度（15.6 ms..64 s）映射到 `0.34..1.00 × 可用高` |
  | 回声（`spacing`） | 环数 | `clamp(t60/spacing, 3, 16)` |
- 柱体竖边 `taper = 0.88`，口部 `ry = R × 0.17`；口沿拆成 **近侧弧（亮）/ 远侧弧（暗）**，
  底面只画近侧半弧，中间 16 条环按 level 递减透明度。
- 拖拽映射不变：横拖 = size（**宽度立刻变**）、纵拖 = decay（**高度立刻变**）。

### 3. ★ 坑：JUCE 的弧线角度从 12 点开始、顺时针

`Path::addCentredArc(..., fromRadians, toRadians, ...)` 的 0 弧度在**正上方**，角度顺时针增，
不是数学惯例的 3 点方向逆时针。第一版按 `0..π` 画"下半弧"，实际画出来的是**右半边**，
于是底面只剩一条竖弧、腔体看起来像一只断底的碗（00:36 那版截图可见）。
正确角度：近侧半弧 = `π/2 .. 3π/2`，远侧半弧 = `3π/2 .. 5π/2`。

### 4. ★ 坑：填充路径里不要混 `addArc`

第一版把口沿和底面的弧直接 `addArc(..., startAsNewSubPath = true)` 接进轮廓 path 再填色，
结果画出一条从口沿斜穿到左下的长斜线（`startNewSubPath` 断开了子路径）。
现在轮廓只用直线梯形 + `closeSubPath()`，两条弧各自是独立 Path、只 stroke 不 fill。

### 5. 验收（Standalone 00:47，`de895d4`）

`_ws/_rev_room_shot.py` 出 2×3 网格（decay 0.25 s / 8 s × size 0 / 50 / 100）：

- 宽度随 size 单调变宽（size 0 约 63 px 宽，size 100 约 132 px）；
- 高度随 decay 单调变高（0.25 s 约占 1/3，8 s 接近满高）；
- 六格都是"上口椭圆 + 两侧壁 + 底面近侧弧"，无斜线、无断线、无越界；
- 右列读数文字已完全消失，曲线扩展到图的右边缘（decay 手柄落在图右缘）。

## 十五、2026-11-19：REV 腔体去 taper，改直筒

### 1. 理由

erra："左侧那个圆柱不喜欢像陀螺一样的样式，还有别的形式可选吗"。陀螺感来自两处叠加：
侧壁向下收到 `taper = 0.88`，同时环半径 `radiusAt(p)` 跟着 p 一起缩，十几条环聚成一个尖。
任意去掉一处都能破掉锥形。

### 2. 五个候选（画了示意图给 erra 选）

| 形式 | 画法 | 评价 |
|---|---|---|
| **A 直筒** | 侧壁垂直、上下口同径、环等宽 | **选中**。一行参数即可，保留空间感 |
| B 房间盒 | 3/4 视角长方体（正面 + 顶面 + 右侧面） | 最像"房间"，但要重写约 60 行路径，窄卡片上进深偏移要 clamp |
| C 侧剖面 | 矩形剖面 + 直线地板，完全放弃透视 | 最干净、和右侧曲线同族，但丢立体感 |
| D 碗形 | 上窄下宽 | 仍是锥体，只是倒过来，陀螺感还在 |
| E 拱顶 | 半椭圆穹顶 + 垂直墙 | 好看但过于装饰化 |

选 A 的理由是它能在 B 之上叠加（B = A 加两个面），先验证"去锥体"是否就够。

### 3. 改法

- 删掉 `taper` / `botR` / `radiusAt`，`drawBarrel` 里只剩一个 `R`。
- 填充从梯形改矩形柱（`cx±R, topY..botY`）。
- 环：`drawEllipse (cx - R, y - ry, 2R, 2ry)`，半径不随 p 变，只有透明度按 level 衰减。
- 侧壁两条线 x 恒定（`cx±R`）；底面近侧弧的 rx/ry 都用 `R` / `ry`，不再乘 taper。
- **映射表完全不变**：`reverb_size` → 半径 `0.20..0.42 × 区宽`；`reverb_decay_time` →
  高度 `0.34..1.00 × 可用高`（12 个八度）；环数 `clamp(t60/spacing, 3, 16)`。
  拖拽语义因此也不用动。

### 4. 验收（Standalone 10:08，`071f7e8`，main 树构建，`error C` 0 条）

`_ws/_rev_room_shot.py --exe <C:\osb 产物> --tag revcyl`，2×3 网格（decay 0.25 s / 8 s × size 0 / 50 / 100）：

- **壁位 x（设备像素）**：size 0 / 50 / 100 分别是 `107 & 180` / `90 & 203` / `73 & 226`，
  **两个 decay 行完全相同** ⇒ 侧壁严格垂直，宽度只由 size 决定，decay 不偷改宽度。
- 口径 73 / 113 / 153 px，比值 `0.477 / 0.739 / 1.000`，与公式
  `2 × (0.20 + 0.22 × size)` 的 `0.476 / 0.738 / 1.000` 一致 ⇒ 尺寸映射没被打破。
- **柱高**：0.25 s → 73 / 68 / 65，8 s → 108 / 102 / 96。只随 decay 变高；
  size 变大时略降，因为口部椭圆 `ry = R × 0.17` 变大，`hMax` 先减去 `2ry`（预期行为）。
- 六格均为"上口椭圆 + 两条竖壁 + 底面近侧半弧"，无斜线、无缺口、无越界。

### 5. 压密：环数再加一道高度上限（同日 10:26，`959bcd4`）

直筒版把环的收窄去掉之后，短腔体的环距问题暴露出来：size 0 + decay 0.25 s 要求
`0.25 / 0.019 = 13` 条环，挤在 61 px 的柱身里，环距 4.7 px，远看是一圈线圈。
erra："压一下"。

```cpp
const int echoes = (int) std::round (t60 / juce::jmax (1.0e-4f, shown_.spacing));
const int fitAt7 = (int) (h / 7.0f);          // 7 px 一条才分得开
const int rings  = juce::jlimit (3, 16, juce::jmin (echoes, fitAt7));
```

代价：短腔体里环数变成"画得下的数量"而不是"回声数"。腔体够高时（参数范围的大部分）
两个值相同，什么都不变。

验收（Standalone 10:26，`959bcd4`，`error C` 0 条）：

| | size 0 | size 50 | size 100 |
|---|---|---|---|
| decay 0.25 s | 13 → **8** | 3 → 3 | 3 → 3 |
| decay 8 s | 16 → **13** | 16 → **12** | 16 → **11** |

- **几何零变化**：壁位仍是 `107 & 180` / `90 & 203` / `73 & 226`，两个 decay 行完全一致。
- **像素差逐格核对**（新旧网格同格比对，灰度差均值）：只有预期该动的格子非零 ——
  `d0.25 size0 = 0.17`、`d8` 三格 `0.22 / 0.35 / 0.43`，
  而 `d0.25 size50 = 0.00`、`d0.25 size100 = 0.00`（这两格预算前后都是 3 条）。**没误伤**。
- 环距从 4.7 px 变成 ≈7 px，size 0 + 0.25 s 那格的"线圈"感消失。

### 6. 竖直居中（同日 10:41，`5c7d15a`）

erra："能不能让圆柱居中啊"。上一版 `topY = r.getY() + ry` —— 腔体从卡片顶往下长，
decay 短的时候就是一个贴顶的小罐子，底下空一大块。

```cpp
const float topY = r.getY() + ry + (hMax - h) * 0.5f;   // 半格余量给口部
```

`hMax = height - 2·ry`，`h` 是当前 decay 的高度，所以腔体（含口部椭圆与底面弧）
的上下留白恒等，decay 变化时是"围着卡片中心长大"而不是"往下坠"。

实测留白（设备像素，上 / 下）：

| | size 0 | size 50 | size 100 |
|---|---|---|---|
| decay 0.25 s 改前 | 7 / 69 | 11 / 70 | 14 / 70 |
| decay 0.25 s 改后 | **36 / 41** | **38 / 43** | **40 / 45** |
| decay 8 s 改前 | 11 / 30 | 15 / 32 | 18 / 35 |
| decay 8 s 改后 | **22 / 19** | **25 / 22** | **28 / 25** |

剩下的 3~5 px 偏差不是画错：上留白从"壁顶"量起，而口部椭圆还往上凸 `ry`；
下留白量到卡片底，而底面近侧弧还往下鼓 `ry`。两者相抵，**形状本身是居中的**。
横向没动：`cx = r.getCentreX()`，腔体在自己的区段里本来就居中
（实测左右留白对称，且不随 size 变化）。

### 7. 装机（2026-11-19 10:58，`5c9945c`）

- **先 `-Configure`**：`scripts\build-line.ps1 -Configure -BuildTree C:\osb`，且必须用
  **main 树自己的那份脚本**。在工作树里跑会报
  `source "D:/errasynth-ws/fx-g3/CMakeLists.txt" does not match the source ... used to
  generate cache` —— `C:\osb` 的 cache 写死 main 树。
- 戳：`5c9945c at 2026-11-19 10:48`，`ERRA_GIT_DIRTY 0`。
- 三目标串行 `exit=0`，`error C` 0 条：Standalone 10:51 / VST3 10:54 / VST 10:57。
- 三产物各内嵌 `5c9945c` 一次、`5c7d15a` 0 次、戳字符串 1 次。
- 四落点 md5 与源逐位一致：exe `368729e9` / vst3 `476345b6`（两处）/ dll `869f8833`，
  旧版备份后缀 `.bak-1058`。装前 `FL64` / `ErraSynth` 均未运行（无文件锁）。
- `D:\errasynth\INSTALLED.json` 已改写：head `5c9945c`、took_over_from `61b5505`。

### 8. 仍未做

- 若还想更疏，把 7.0 调到 9~10 即可，但 8 条以下短腔体就开始像"几个盘子"了。

## 十六、2026-11-19 12:10：size 的"反向感"结案；卡片小窗改画腔体

### 1. erra 的两问

> "size 的这个显示和给人的理解好像是和实际效果相反的？…是旋钮值的设定错误吗"
> "上方的那个小窗块能不能显示圆柱，而不是那个曲线"

### 2. 结论：旋钮和引擎**没有反**

| 位置 | 事实 |
|---|---|
| `synth_parameters.cpp:160-161` | `reverb_size` 是 **0..1 线性**，显示 `×100 "%"`，默认 0.5 |
| `reverb.cpp:162-163` | `size_mult = 2^(size×4 − 3)` ⇒ **0.125× .. 2.00×** |
| `reverb.cpp:203-206` | 四条反馈延时 `= size_mult × kFeedbackDelays[n]` ⇒ size 越大环越长（19→306 ms） |
| `reverb.cpp:166` | `decay_period = size_mult / decay_samples`，`decays = T60Amp^(delay×decay_period)` ⇒ **T60 与 size 无关**，变大只变"疏" |

所以 0% = 最小房间、100% = 最大房间，数值方向是对的。

**真正反的是"墨水量"**：旧画法里环数 = 回声数 = `t60 / spacing`，而 `spacing ∝ size`，
于是 size 调大反而**环更少、更空**——宽度说"更大"，墨水说"更少"，同一张图自相矛盾。
erra 读的是墨水。

### 3. 改法一：环数改成"尺子"，size 只由宽度表达

```cpp
const int rings = juce::jlimit (3, 16, (int) (h / 7.0f));   // 每 7 px 一条
```

- 高度已经是 decay（`h = hMax × (0.34..1)`），所以**环数只跟 decay 走**；
- size 在整张图上只剩一个表达：**房间有多宽**；
- 7 px 是"两条 1 px 线还分得开"的最小间距（10:08 那版 4.7 px 糊成线圈）。

### 4. 改法二：卡片小窗画腔体

`zonesOf` 里 `r.getWidth() < 340` 的分支原来是 `z.curve = r`（只画曲线）。现在改成
`z.barrel = r`，曲线区留空：

- `paint()` 里给 `drawCurve` 加了 `getWidth() > 1` 的守卫（空矩形会画一条零宽坐标轴）；
- `hitTest()` 的 `onRow` 也加了同样的守卫——空曲线区时 `preX/endX` 都是 0，
  不守会在左边缘 7 px 内误判成 pre-delay 手柄；
- 卡片上整块区域 = `Part::body`，横拖 size、纵拖 decay，和整带一致。

### 5. 验收（Standalone 12:15，`523e9cf`，0 error）

- **整带**：`_ws/_rev_room_shot.py` 2×3 网格，环数在每一行内**恒定**（0.25 s 约 8 条、
  8 s 约 13 条），宽度仍随 size 单调变宽（73 / 113 / 153 设备 px，与公式一致）。
- **卡片**：`_ws/_rev_card_shot.py`（新写）三档 size，柱体口径实测
  74 / 116 / 157（2× 图，即 37 / 58 / 78 设备 px），比值 `0.473 / 0.741 / 1.000`，
  公式 `2×(0.20+0.22·size)` 给 `0.476 / 0.738 / 1.000` —— 卡片和整带同一个映射。
- 卡片窗口内净宽约 93 px，size 100 的房间占 84%，不顶边。

### 6. 仍然"少见"的地方（有意保留）

~~整带右半的曲线上，竖线是回声列……~~ **已被第十七节取代**：右半区的衰减曲线连同回声竖线
一起删掉了。现在那半边画的是音色频响，房间那半张图仍然只讲 size。

### 7. 探针坑

`fxreverb rect screen` 只在 `resized()` 且 `isShowing()` 时打印，**卡片布局下永远不打**
（view 在显示前就 resize 完了），所以 `_rev_card_shot.py` 的卡片矩形是量一次写死的，
脚本会把用到的矩形打印出来，改布局后一眼能看到过期。

## 十七、2026-11-19 12:40：REV 右半区换血 —— 删衰减曲线，改画音色频响

### 1. erra 的判断

> 「右侧这个曲线基本上就是和左侧圆柱一样的，感觉可以删掉了」「我们 dev 的旋钮还有不少，
> 感觉是不是不如一个 filter 的可视化或者别的更有用」

给了三个候选（A 频响 / B 尾长×频率 / C 只删掉空着），**选 A**。

### 2. 证据：那条曲线确实在重复

| 参数 | 圆柱里 | 曲线里 |
|---|---|---|
| `reverb_decay_time` | 柱体高度（log2，12 个八度） | 尾巴长度（log10，4 个数量级） |
| `reverb_size` | 柱体宽度 | 回声竖线间距 |

曲线独有的只有三样：pre-delay 那根左竖线（也是它唯一的手柄）、`100ms/1s/10s` 绝对刻度、
回声竖线。而 decay 的右端手柄与"拖柱体上下"完全等价。

### 3. 为什么换成音色

抽屉里 12 个旋钮（`PanelLayouts.h:854`），**后 6 个在图上一点影子都没有**：

- `reverb.cpp:123-137` pre 滤波 = `LP(pre_low) − LP(pre_high)`，一阶带通，
  参数 0..128 MIDI（8.2 Hz .. 13.3 kHz），默认 8 Hz / 110 st
- `reverb.cpp:283-298` 两个 shelf 是**每圈环路都过一遍**的增益，范围 0..−6 dB，
  默认 low 0 dB（等于没开）、high −1 dB @1.48 kHz

shelf 在这里不是音量而是**阻尼**：−6 dB 会把 1 秒的尾巴压到 0.6 秒（见 §5 表）。
一个"能把尾巴砍一半却什么都不显示"的旋钮，是本页最违反"图回答发生了什么"的一条。

### 4. 改法

- `Zones::curve` → `Zones::tone`；卡片（<340 px）仍只画圆柱
- 删 `drawCurve` / `Geo` / `geometry()`（约 180 行，含固定对数时间轴）
- 新增 `toneWindow()`、`responseDbAt(hz)`、`drawTone()`
- `Part` 暂时只剩 `{ none, body }`：频响**只是读数，还不是控件**，四个手柄是下一步
- 横轴用 `fxview::xForHz`（20 Hz..20 kHz，与 EQ 踏板、DELAY 通过带同一条尺子）
- 纵轴 `+6 .. −36 dB`（42 dB）。不用 `filterMagnitude()`（24/−48）：那样 −6 dB 的 shelf
  只有 8 px，看不出也拖不动；这里 14 px。窗口更深的理由是 pre 的裙边要放得下

### 5. 滤波器直接用引擎的那一支（**关键**）

第一版按模拟原型 `1/(1 + j f/fc)` 画，实测发现右端差 5 dB。查
`src/synthesis/filters/one_pole_filter.h`：

```cpp
// :52-56
delta_phase = cutoff * (kPi / sample_rate);
coefficient = tan(delta_phase / (delta_phase + 1.0f));
// :41-47  tickBasic：state 一个采样里被推两次
delta = c * (in - state); state += delta; current = state; state += delta;
```

⇒ `H = c (1 + z⁻¹) / (1 − A z⁻¹)`，`A = 1 − 2c`。这是**双线性预畸变**的一阶：
拐点正好在 fc（实测 v=1480 Hz 时 |H| = 0.707），**Nyquist 处有零点**，所以高频段比模拟
原型掉得快。改成这一支后 `responseDbAt` 与像素的偏差从 5 dB 降到 ≤1 dB。

代价要写清楚：这一支在高频给的是"更暗"的结论 —— 默认 `pre_high = 110 st` 时，
14 kHz 处 −14.5 dB。也就是说**默认尾巴本来就很暗**，以前那条曲线没让人看出来。

### 6. 验收（Standalone 12:43，`867a740`，0 error）

八种状态各截一格（`_ws/_rev_tone_shot.py`，控制端口设参数、不动鼠标）：

| 状态 | 20 / 56 / 224 / 893 / 3.6k / 14k Hz |
|---|---|
| 默认 | −0.2 0.2 0.2 −0.2 −3.1 −16.8 |
| high −6 @1.5k | −0.2 0.2 0.0 −1.0 −4.6 −12.6 |
| high −6 @260 | −0.2 0.0 −1.7 −4.8 −5.8 −12.6 |
| low −6 @260 | −5.8 −5.1 −1.9 0.0 −0.1 −6.9 |
| pre cut @260 | −0.5 −0.4 −2.8 −11.5 −23.1 −34.0 |
| pre low @260 | −19.4 −12.2 −2.9 −0.2 −0.2 −7.1 |
| band 40–80 | −10.9 −4.9 −1.4 −4.5 −14.3 −31.0 |
| 全开 | −21.0 −13.3 −3.9 −5.6 −15.3 −32.0 |

与模型（同一份代码的 Python 复算）比较：20 Hz..8 kHz 内 ≤0.5 dB；最右半八度 ≤1 dB
（剩余偏差是裁剪框与图区差 6 UI 造成的横向误差，那段斜率约 15 dB/decade）。

形状自检：八格里 flat → 折 → 再折的顺序都对；`pre cut` 从左边就开始掉、`band` 是驼峰；
没有断线、没有斜穿全图。

### 7. 两处视觉修正

- 填充 alpha 0.10 → 0.05：0.10 时填充从曲线一直铺到轴，左边那道硬边紧贴圆柱，
  读起来像**第二张卡片**而不是同一条带
- 刻度字不再垫灰块（旧曲线那两个灰块正是 erra 说"这一整块不要"的东西）

### 8. 未决 / 下一步

1. **四个手柄**：pre low / pre high / low shelf / high shelf
   - 坑：默认 `pre_low = 0` 与 `low_shelf_cutoff = 0` **都是 8.2 Hz**，
     两个手柄会落在同一个像素上（x 贴左边缘）。得先定消歧：给 pre 一对"底部车道"的
     方形手柄，还是让 pre-low 只在拉到 20 Hz 以上时才画
2. **窗口要不要收紧**：`+6..−36` 下 shelf 的 6 dB 是 14 px；收到 `+6..−24` 变 26 px，
   代价是 pre 的裙边（−30 dB 以下）直接贴底
3. 卡片小窗仍是圆柱（`z.tone` 为空），确认保持
4. `_ws/_rev_tone_shot.py` 的裁剪要减去 `plot_` 的 3px 内边距，否则最右半八度量不准

### 9. 装机（ecaa4f7，12:58）

- 顺序照旧：工作树与 main 已同步（0/0，无待提交）→ **main 树**脚本 `-Configure`
  → 三目标串行 → 四落点。
- 戳 `ecaa4f7 at 2026-11-19 12:48`、`dirty 0`；Standalone 12:51 / VST3 12:54 / VST 12:58，
  三目标 exit=0、`error C` 0 条。
- 三产物各内嵌 `ecaa4f7` **一次**、旧戳 `867a740` **0 次**。
- md5：exe `22c6d264` / vst3 `11dc4e00`（D: 与 LOCALAPPDATA 两处）/ dll `52266e01`，
  四落点与源逐位一致，备份 `.bak-1258`。`INSTALLED.json` 已更新（took_over_from `5c9945c`）。
- 本版内容：REV 右半区由衰减曲线改为音色频响，滤波器用 vital 真实一阶
  （bilinear 预畸变 + Nyquist 零点）。

## 十八、2026-11-19 16:0x：REV 音色区加四个手柄 + 输入带通画成一条带

erra：「继续 REV，给 pre 一对底部车道的方形手柄（和 shelf 的圆点分开），顺便把
"输入带通"表达成一条淡淡的带」。

### 1. 形状与分工

| 手柄 | 形状 | 位置 | 横向 | 纵向 |
|---|---|---|---|---|
| `pre_low_cutoff` | 方形（6px，白底 + accent 环） | 底部车道 `laneY = axisY - 4.5` | 切点 | 无 |
| `pre_high_cutoff` | 同上 | 同上 | 切点 | 无 |
| `low_shelf_cutoff/gain` | 圆点（复用 `fxview::drawHandle`） | 曲线上 | 转角 | 增益 |
| `high_shelf_cutoff/gain` | 同上 | 曲线上 | 转角 | 增益 |

- 方与圆是**两种数**，悬停前就该分得开：方块是"门的两侧"，只有横轴；圆点是
  "这里开始压、压多少"，两轴都有。光标也跟着分：方块 `LeftRightResize`，
  圆点 `UpDownLeftRightResize`。
- **pre 为什么要一条自己的车道**：两个角默认都是 `note 0` = 8.2 Hz，在 `kFMin`(20 Hz)
  之外。画在曲线上会贴在窗口底部（那里本来就 −30 dB），读起来像"输入被切没了"，
  实际只是**角在画面外**。车道在每档设置下说的都是同一句话：这是门，这是两侧。
- **shelf 圆点画在 gain、不画在曲线上**：一阶搁架在自己的转角处只走了增益的一半，
  再叠上前置滤波，曲线在那儿的位置跟增益不是 1:1；钉在线上会让纵向拖动时圆点只走
  一半速度、甩开手。画在 gain 上，拖动正好跟手。

### 2. 那条带

- 位置：`laneY ± 4`（8px 高），从 `min(preLow.x, preHigh.x)` 到 `max(...)`；
  填 0.10 alpha（悬停 0.16），顶上一条 1px 线（0.20 / 悬停 0.34）。
- ★ **第一版画在曲线填充之下，等于没画**：10 个状态在 13:47 拍回来，1:1 下看不到带——
  14% 的 accent 被 5% 的同色填充一盖，只剩"背景的另一种深浅"。现在画在填充之上、
  描线之下，带在上面、曲线仍然最上层。
- `pre_low > pre_high` 也照画（取 min/max）：引擎这时是"宽的低通减窄的低通"，
  幅度不变、相位反了，画面不该在那一刻消失。
- 贴边内缩 8px：`note 0`/`note 128` 都落在 `kFMin`/`kFMax` 之外，不缩的话方块有一半
  在图区外，按不到。

### 3. 命中测试顺序

细的先判：两个方块（±7px 方框）→ 两个圆点（±10px）→ 腔体矩形。上一次的两个 bug
（零 pre-delay 的左竖线、最短 decay 的右边缘）都是"细手柄输给了外面的矩形"。

### 4. 双击

`resetPart`：shelf 同时复位**转角与增益**（只复位转角会留下一根弯着的曲线），
pre 只复位自己那一个数。`nudgeToDefault` 走 `detailsFor()->default_value`。

### 5. 实测（八例，同一批次，Standalone 16:0x）

| 用例 | 目标 | 手势 | 结果 |
|---|---|---|---|
| P1 | pre 低切方块 | 横 +70px | `part preLow`，`pre_low_cutoff` **+26.117** |
| P2 | pre 高切方块 | 横 −70px | `part preHigh`，`pre_high_cutoff` **−25.703** |
| L1 | 低架圆点 | 纵 +50px | `part lowShelf`，`low_shelf_gain` **−2.112** |
| H1 | 高架圆点 | 纵 +50px | `part highShelf`，`high_shelf_gain` **−2.112** |
| N1 | 带中段（无手柄） | 横 +60px | `part none`，**零变化** |
| N2 | 图区空白 | 纵 −40px | `part none`，**零变化** |
| R1 | 低架圆点 | 双击 | 转角 60→**0**，增益 −6→**0** |
| R2 | pre 低切方块 | 双击 | 转角 60→**0** |

- `+70px` 物理 → 26.1 半音与手算一致：`70/1.504 = 46.5` 逻辑，`/0.752 = 61.9` 本地，
  `128 × 61.9 / 309（tone 宽） = 25.6`。纵向同理：`6 × 44.2/131 = 2.02`。
- 每次按下的 `at` 与 trace 发布的手柄坐标差 ≤1，等于**坐标换算本身也被证过**。
- L1 第一版写的是"向上拖"，结果零变化——低架默认就在 0 dB，是范围上限，往上只能被
  夹住。改成向下拖才动。这不是 bug，是默认值位置。

### 6. 探针踩的三个坑（都记在这，别再踩）

1. **`resized()` 在窗口显示之前跑**，`isShowing()` 恒为 false ⇒ 那行 `fxreverb rect`
   从来没出现在任何 trace 里（之前几次读不到坐标就是这个）。改到**首帧绘制**里发。
2. **手柄跟着值走**：探针先设 `low_shelf_cutoff=60`、`gain=-6` 再点"trace 里的位置"，
   点的是圆点**原来**的地方，`hitTest` 返回 `none`，看起来像双击坏了。几何现在在
   六个值变化时**重发布**（六个比较，值不动就一行不发）。
3. **窗口会被移走**：trace 里的绝对屏幕坐标之后失效（实测偏了 66px，方块按成了圆点）。
   探针改用"视图相对窗口的偏移"（同一份 trace 里两个矩形的差，对移动不变）
   + 当前 `client_origin`，并在每个用例前重新抢一次前台
   （`AttachThreadInput` + `SetForegroundWindow`，光 `SetForegroundWindow` 会被拒）。
   另外 `local` 是**变换前**坐标（492），`screen` 是变换后（370），比值 0.752 才是缩放。

### 7. 仍未做

- `CHORUS AMT/FREQ` 还没有图（要"缓慢转圈"得 30Hz 持续重绘，要单独评估功耗）。
- 卡片小窗仍只画圆柱（`z.tone` 为空），未受影响。

---

## 十九、REV 交互三处修补（2026-11-19 17:0x）

erra 三条：① 手柄 hover 是"禁止"图标；② 曲线图拖起来很不跟手；③ 圆柱能不能加
stereo width 交互，并整体评估圆柱手势。

### 1. 「不跟手」是两个独立原因，都不是"灵敏度设小了"

**（a）纵轴比例错了 7 倍。** `fxdrag::apply` 的换算是「参数全范围 ÷ 区域像素」，
只有参数填满区域时才是 1:1。REV 音色区的纵窗是 `+6..-36`（42 dB），两个 shelf 的
gain 只有 `-6..0`（6 dB）：拖 131 px，圆点只走 19 px。

**（b）横轴有一段死区。** 四个 cutoff 是 MIDI note 0..128，note 0 = 8.175 Hz，
而全页的轴是 20 Hz..20 kHz —— 默认值（preLow / lowCut）全在轴外，`xOf` 把它夹在内缩
边上。往右拖要先把参数从 note 0 拖到 note 15.5（= 20 Hz）圆点才会离开那条边，按每
像素 0.35 note 算，**前 43 px 手在动、点不动**。8 px 的内缩还额外吃掉 5 px。

修法：

- 音色区改用自己的轴 `kToneFMin = 8.175798915643707` .. `20000`，note 0 落在左边缘；
  十进刻度仍按真实频率画（走同一个映射），只是轴的左端不再切掉半个八度。
- 内缩 8 px → **3 px**（= 手柄半径），方块外沿正好压在区边上，一像素死区都不留。
- 点手柄改**绝对映射**：`e.position + grabOff_` 经 `xForHzTone` / 新增的
  `fxview::dbForY` 反算参数（`nudgeTo`），1 px 拖动 = 1 px 点。
  `grabOff_` 是按下点与手柄中心的差 —— 圆点可抓半径 10 px，没有它按下就会先"跳"
  到手指上。
- 房间（面积手柄）保留增量，但换成它自己的映射：横向 `1/(0.22*W)` of size
  （R 的 0.20..0.42 区间），纵向 `12/(0.66*hMax)` of log2 秒。原算法纵向**快 1.7 倍**
  （decay 范围 12 / 131 px，而柱体只占 66% 高度）。
- 房间横向的"哪边是变大"按**按下点**决定（`pressPos_`），不按当前指针 —— 拖过中轴
  会翻符号，房间倒着走。

### 2. 「禁止」光标

代码里从来没有 `NotAllowedCursor`。视图级光标是 `Pull::setEditable` 设的
`UpDownLeftRightResizeCursor`，Windows 上映射 `IDC_SIZEALL`（四向箭头）—— 在 erra 的
自定义指针方案里被画成了禁止符号。而"禁止"恰恰是拖拽控件最不该给的暗示。

改：`setEditable` 之后显式 `NormalCursor`；`updateCursor(Part)` 按部件给 ——
body / 两个 shelf 用 `DraggingHandCursor`（抓手），pre / width 用
`LeftRightResizeCursor`（只横拖），`mouseExit` 与 `mouseUp` 都复位。

### 3. 圆柱的 stereo width

`reverb_stereo_width`（0..2，默认 1）此前既无图形也无手势。现在：

- 腔体轴上左右**两条淡竖线**，`x = cx ± R * width/2`：
  0 = 并到中轴（单声道就是这么画的）、1 = 半宽、2 = 贴壁。
- 拖任一条改宽度，**绝对**（线就是位置，`|x-cx|/R*2`），双击回 1。
- 放在最后画，避免被环与口部填充压住；`width=0` 两条重合，读作一条中轴。
- 命中排在 body 之前（4 px 半宽），否则永远抓不到 —— 这是这张图历史上所有 bug 的
  同一种形状：细手柄输给它外面的矩形。
- 顺带：**房间双击现在 size 与 decay 一起复位**。它拖的是两个参数，之前只回一个，
  是半个 undo。

几何抽成 `barrelGeo()`，paint 与 hitTest 共用（`width` 是 body 矩形内部的一块命中区，
两处算法一分家就会"画一处、抓一处"）。

### 4. 构建

- `8d2aaa6` 三目标第一次构建 Standalone/VST3 都 exit=2：
  `Visualisers.h(15277) error C2061: 语法错误: 标识符 Part` —— `updateCursor(Part)`
  的**签名**写在枚举声明之前。C++ 允许函数体引用后声明的成员，不允许参数类型未声明。
- `4029bb7` 把 `Part` 提到 `class` 首部的 public 区；merge 后 `ba0f1bc` 重编，
  三目标 exit=0、error C 0 / LNK 0（195.5s / 199.9s / 192.9s）。
- 戳 `ba0f1bc at 2026-11-19 17:20` dirty=0；三产物各内嵌一次、旧戳 0 次。
  md5：exe `41c30502` / vst3 `c61ac3c9` / dll `bbe2a6bd`。**未装机**。

### 5. 验收（2026-11-19 17:4x，`_ws/_rev_follow_drag.py`）

量的是**像素**：点在屏幕上走了多少 px，对手走了多少 px（比值 1.00 才是 1:1）。
比值而不是绝对数，因为视图在缩放变换下（local 492 / screen 370，0.752）。

| 例 | 手势 | 结果 |
|---|---|---|
| F1 | 高架圆点横拖 60 px | 点走 **61.3 px**，ratio **1.02**，cutoff 90→116.8 |
| F2 | 高架圆点下拖 8 px（gain −3 起） | 点走 **8.0 px**，ratio **1.00**，gain −4.92 |
| F3 | pre-low 方块横拖 30 px（默认 0 起） | 点走 **30.7 px**，ratio **1.02**，note 0→14.7 |
| F4 | width 线拖到贴壁 | `reverb_stereo_width` = **1.989** |
| F5 | 房间右壁右拖 8 px | size 0.500→**0.726**，预期 0.726 |

**5/5 PASS**。F3 是旧版最有说服力的一条：同一手势在 `ecaa4f7` 上点位移是 0
（43 px 死区），现在是 30.7 px。

宽度三态（`_ws/_rev_width_shot.py`）目视确认：0 = 一条中轴线、1 = 两条在中间、
2 = 两条贴内壁。

### 6. 装机

`30706ec`，四落点 md5 `4f2310e3` / `b5996823` ×2 / `1d2c4300`，备份 `.bak-1745`。
装前 FL64 与 ErraSynth 均未运行。

## 二十、2026-11-19 18:3x：REV 音色曲线背后加实时频谱

erra：「能不能也像 eq，filter 那样可以有一个波形显示之类的」。

用的是 EQ 页和 F.FX 踏板背图那**一个** `fxview::SpectrumScope`，没有第二份 FFT。

### 1. 直接接上去会错两处，都不是"调一下就行"

`SpectrumScope` 把两件事写死了，而 REV 的曲线两处都跟它不一样：

| | SpectrScope 默认 | REV 音色区 | 照搬的后果 |
|---|---|---|---|
| 频率轴 | 20 Hz .. 20 kHz | note 0（8.1758 Hz）.. 20 kHz | 20 Hz 落在 11.5% 处，整条谱右移**五分之一个八度**：1 kHz 的峰画在 1.15 kHz |
| 纵窗 | +6 .. −78 dBFS（84 dB） | +6 .. −24（30 dB） | 响于 −24 dBFS 的列全部被 clamp 削平贴顶，图成白块 |

所以给 `SpectrumScope` 加了 `setAxis(fLo, fHi)` / `setWindow(top, floor)`，默认值保持原样（EQ 与 F.FX 的行为逐位不变），REV 在构造函数里设成自己的轴与窗。两个 setter 都清空列数据：**一个轴上的读数不是另一个轴上的读数**。

轴的验证不靠看：按 note 57（A3 = 220 Hz），trace 报 `peakbar 107 hz 216.489`，偏 **−1.6%**（一列 = 轴宽 1/256 = 0.39%，等于不到五列）。若还留在默认 20 Hz 轴上，同一个峰会报 ~249 Hz。

### 2. 接入点

- **`syncFromEngine`**：`spectrum_.update` 放在 `s.sameAs(shown_)` 早退**之前** —— 参数一个都没动时频谱照样在动，放后面就再也不刷新了（F.FX 那边同一个理由）。
- **`live` 条件用 `zonesOf(plot_).tone` 的宽度**，不用视图宽度：这个视图在页面上存在两份，详情带画圆柱+曲线，卡片副本只画圆柱（340 px 分界）。卡片宽 77 px 报 live 的话，会把 8192 点的变换花在一个根本不画的矩形上，也会让共享的 `vital::FFT<13>` 被两个视图同时驱动（那是 `juce::dsp::FFT` 内部的数据竞争，见 `SpectrumScope::update` 的 ⚠）。
- **`drawTone`**：画在 decade 网格**之前**（信号是形状的背景，不是另一个形状），底边收到 `axisY` 而不是区域底边 —— 否则列会长进刻度词里。

### 3. 实测（Standalone，`76dffc7`，48000 Hz，0 error）

`_ws/_rev_spec_shot.py`（新，改自 `_eq_spec_shot.py`；音符走控制端口，不动鼠标）。

| 状态 | trace | 判定 |
|---|---|---|
| 静音 | `peakbar 0 hz 8.30 v 0.000` | 不画 ✓ |
| A3（note 57） | `peakbar 107 hz 216.489 v 0.315` | 峰位 −1.6% ✓ |
| 松开 2.2 s 后 | `v 0.000` | 归零 ✓ |
| high shelf −6 dB @ 1.5 k | `v 0.315 → 0.273` | 跟着踏板动 ✓ |
| 和弦 45/57/64/69/76 | `v 0.411`，梳齿 5 根 | 形态可读 ✓ |

截图：`shots_g3/rev_spec_{silent,held,released}_band2x.png`、`rev_spec_hs_held_band2x.png`、`rev_spec_chord_held_band2x.png`。
单音只有基频 + 一根弱三次谐波（混响把偶次抹平了），**和弦**才出 F.FX 那种梳齿 —— 这是信号本身，不是画法。

### 4. 取舍：读的是 master bus，即链路末端

这是**过了这个踏板之后**的声音，与 EQ / F.FX 同一个缓冲（全编辑器只有一个）。对 shelf 正合适：拉 −6 dB 就能看那一段掉下去（上表第四行）。对 pre 带通要留个心眼 —— 把截止拖到全切的位置，曲线的右边本来就已经没有信号了，频谱沉默不是故障。

### 5. 构建：撞上 G2 组

第一次 `_build3.ps1`：Standalone exit=0，VST3 **exit=1104**（`LNK1104` 打不开 `interface_look_and_feel.cpp.obj`），VST **exit=1**（`ninja: error: opening build log: Permission denied`）。
查进程：`D:/errasynth-ws/fx-g2/scripts/build-line.ps1 -BuildTree C:/osb` 正在跑，**同一棵树被两组同时写**。没杀它，等它 18:43:00 三目标全 exit=0 后直接验收 —— 双方读的都是 main 头，产物本就是同一份源码，不必重编。
★ 教训：`C:/osb` 是**三方共用的全局锁**，起构建前先 `Get-CimInstance Win32_Process -Filter "Name='ninja.exe'"` 看一眼，不然 LNK1104 会被误读成"代码坏了"。

代号 `76dffc7`（含 G2 的 DELAY 文档 merge），三产物各内嵌一次、旧戳 `30706ec` 零次：exe `2d95c978` / vst3 `a479c997` / dll `4af5ec2d`。**未装机**。

## 二十一、2026-11-19 20:1x：频谱纵窗的教训 + 圆柱四处（宽度/decay 反向/width 外侧/横向正相关）

erra 一次提了五件事，第一件「没有 eq 那里显示的波形更正确」是上一版留下的**真错**，其余四件是圆柱。

### 1. 频谱「不如 EQ 正确」的真因：纵窗 30 dB，不是轴

上一版（二十节）给 REV 配了自己的 `+6..-24` 窗口去贴合它的 30 dB 频响曲线。后果量化：

| | 窗口 | 同一根 −40 dBFS 的谐波 |
|---|---|---|
| EQ / F.FX | +6 .. −78（84 dB） | `(−40+78)/84 = 45%` 高，看得见 |
| REV 上一版 | +6 .. −24（30 dB） | `(−40+24)/30 < 0`，**clamp 到 0**，不存在 |

所以带十几根谐波的一个音，在 REV 上只剩最强的一两根针，而 EQ 上是一整条梳齿。**电平就是电平** —— 同一个音在这一页的任何图上都该到同一个高度，否则两张图没法比。这条压倒了「与曲线共用纵窗」的整齐。

修法：删掉 `setWindow`（`SpectrumScope` 只保留 `setAxis`，纵窗固定为页面共用的 84 dB）。实测同一个五音和弦：上一版 `v 0.411`（30 dB 窗），本版 **`v 0.794`**（84 dB 窗），柱子从 31% 长到 79%，与 EQ 页同一种观感。

副作用一条：释放后 2.2 s 仍有 `v 0.055`（−73 dBFS 的尾巴），不再像 30 dB 窗那样立刻归零 —— 那是混响尾巴的真实电平，视觉上不可见。

### 2. 圆柱横向：真正卡住它的是高度项，不是宽度比例

`zonesOf` 里 `bodyW = min(W*0.34, H*1.35)`。详情带实测 view 486×125，plot 480×119：

```
0.34 * 480 = 163        1.35 * 119 = 161
```

两项只差 2 px —— 房间其实一直是被**高度**卡住的，改宽度系数毫无效果。改成 `0.42 / 1.9` 后 bodyW = 204（+23%），曲线区仍有 270 px（> `kMinWidth` 200，频谱照常）。

半径同时从 `0.20+0.22*size` 收到 `0.19+0.19*size`：外侧要留出 width 线的活路（见 3）。

### 3. STEREO WIDTH 的线移到圆柱外侧，中点推到 1.14 R

`x = 1.5 R (width/2)^0.4`：

| width | 位置 | 读法 |
|---|---|---|
| 0 | 0 | 中轴一条线（单声道就是一根线） |
| 1（默认） | 1.14 R | 柱外一个半径的八分之一 |
| 2 | 1.50 R（clamp 到 band 边 −3 px） | 贴区边 |

指数第一版用 0.5（sqrt），实测（20:13 build）默认落在 **1.06 R** —— size 50 时离壁只有 3 px，读起来是「墙描了第二遍」而不是「房间外的场」。改 0.4 后 1.14 R，间隙 8 px 一眼可见。反解相应是 `width = 2 (off/1.5R)^2.5`。

线的 alpha 0.34 → 0.44：柱外没有形状可依，三分之一的 accent 压在 3% 的底上会被眼睛跳过。

### 4. DECAY 与高度改成负相关（erra 定）

`h = hMax * (1 − 0.66u)`：0.0156 s 画满高，64 s 是一枚矮盘。拖拽方向同步取反（向上拖 = 变高 = decay 变小）。环数注释一并改 —— 环是高度的尺子，现在是「短 decay 拿环」。

### 5. 横向拖拽改成 SIZE 正相关

删掉「抓左壁往左拖变大」的 `side` 逻辑：一个从左往右读数的旋钮，手往右就该变大，抓哪面墙都一样。`pressPos_` 因此没有读者，连同赋值一起删。

映射系数同步 0.22 → 0.19。

### 6. 实测（`05d8acd`，Standalone 20:2x，0 error）

`_rev_follow_drag.py` 六例，同一批次：

| 用例 | 结果 |
|---|---|
| F1 shelf 横拖 60 px | 点 61.4 px，比值 **1.02** |
| F2 shelf 纵拖 8 px | 点 8.0 px，比值 **1.00** |
| F3 pre 横拖 30 px | 点 32.0 px，比值 **1.07** |
| F4 width 线拖到区边 | 1.000 → **2.000** |
| F5 房间右拖 8 px | size 0.500 → **0.737**（预期 0.710） |
| F6 房间上拖 10 px | decay 0.00 → **−1.72**（变小 = 变高） |

★ F4 第一次 FAIL（width 仍是 1.000）：探针按 sqrt 算线位置，代码已经是 0.4 次方，4.3 px 的偏差刚好越过 ±4 px 的命中窗，落到 body 上变成了拖 size。**几何改一个指数，探针里那份复制品就得跟着改** —— 这也是 hitTest 与 paint 共用 `barrelGeo` 的同一个理由。

截图：`rev_room2_rooms2x.png`（size×decay 六格）、`rev_width3_rooms2x.png`（width 三态）、`rev_spec3_held_band2x.png`（和弦频谱）。

产物：戳 `05d8acd at 2026-11-19 20:22`，三产物各内嵌一次、旧戳 `ded2c02` 零次。
md5：exe `f7706d15` / vst3 `c3fb1c60` / dll `164d8fb9`。**未装机。**

## 二十二、2026-11-19 21:5x：REV 左侧时间轴（PRE-DELAY + CHORUS）+ 曲线手感两处

### 22.1 为什么是「第三个区」

REV 页 12 个旋钮里，三个到这一刻还没有任何图形反馈：

| 旋钮 | 参数 | 范围 / 默认 |
|---|---|---|
| PRE-DELAY | `reverb_delay` | 0 – 0.3 s，默认 0 |
| CHORUS AMT | `reverb_chorus_amount` | 0 – 1，默认 0.2236 |
| CHORUS FREQ | `reverb_chorus_frequency` | 参数 −8..3（log2 Hz），默认 −2，即 0.25 Hz |

它们共同点是**都不是频率**，所以音色曲线（只能画频响）永远吃不到；也**都不是腔体的尺寸**，所以圆柱没有位置放。圆柱此刻已经承载 size / decay / stereo width 三个读数，再加波纹会和 rings 打架（第二十一节的方案在纸面阶段被 erra 否掉：圆柱那边已经很多信息，基本满交互）。

于是给「时间」一个独立位置，**放在最左**：`strip | barrel | tone`。erra 明确过不要插在圆柱与曲线之间——那会把圆柱推到最左，反而是这次要修掉的构图（2026-11-19：位置不是圆柱和曲线之间插入，希望圆柱是要在中间的）。

### 22.2 三段宽度（plot 486 × 125 实测）

```
strip   clamp(30, 48, 125 * 0.36) = 45   → 内宽 43
barrel  min(486 * 0.42, 125 * 1.9) = 204 → 内宽 200（仍从整幅宽算，不因 strip 缩水）
tone    486 − 45 − 204 = 237 → reduced 5 → 227
```

曲线从 270 → 227 px，每 decade **90 → 75.7 px**；频谱 256 列从 1.05 px/列 → **0.89 px/列**。227 仍高于 `SpectrumScope::kMinWidth = 200`，实时频谱不会自己关掉。

★ **严格居中算过，做不了**：要让圆柱中心落在 486 的中线上，左右各剩 `(486 − 204) / 2 = 141`，曲线 141 px < 200，频谱会直接停画；每 decade 也只有 47 px。所以「中间」是**次序上的中间**（左边有时间轴托着、右边是曲线），不是几何中心的中间。

### 22.3 条带画什么

```
顶部小三角        输入进入
虚线（可长可短）  PRE-DELAY：在门外等的那段，长度 ∝ delay/0.3，最多占 0.55 轴高
下方双正弦        CHORUS：amount 是幅度，freq 是疏密，两条线反相（左右声道分开抖）
底部短横线        轴的收尾（放在波形下方 4 px，否则 amount=1 时和波形末端糊成一处）
```

- 幅度 `amp = (W/2 − 2) * 0.85 * amount`，W=43 时最大 16.6 px，**封在条带内**（三态截图核对过不越界）。
- 疏密 `cycles = 1 + clamp((log2(hz) + 8) / 11) * 5`，即 1/256 Hz 画 1 个周期、8 Hz 画 6 个。上限 6 而不是更多：这是**速率的示意图**，超过 6 个周期就成了纹理、数不出来。
- amount = 0 时两条线塌回中轴，整条带子退化成一把尺 —— 和当初 stereo hairlines 的处理同源，一眼能看出 chorus 关着。

三态（`_rev_strip_shot.py`，走 control port，不动鼠标）：

| 状态 | 参数 | 画面 |
|---|---|---|
| flat | amount 0 / delay 0 | 只有中轴 + 顶部三角，底部刻度独立可见 |
| wait | delay 0.18 / amount 0.35 | 上方约 3 成是虚线，下方 4 道菱链 |
| wild | delay 0 / amount 1.0 / 2 Hz | 满幅 5 道菱链，不越出条带 |

### 22.4 条带的交互（一块三参数，两轴 + 滚轮）

| 手势 | 写什么 | 换算 |
|---|---|---|
| 横拖 | `reverb_chorus_amount` | 1 px = 1/(1.8 × 43) = 0.0129，全量约 77 px |
| 纵拖 | `reverb_delay` | 1 px = 0.3 / 110 = 0.0027 s，全量 110 px |
| Shift + 纵拖 | `reverb_chorus_frequency` | 1 px = 5.5 / 110 = 0.05 八度，反向（往下更密） |
| 滚轮 | `reverb_chorus_frequency` | 1 格 0.35 八度（实测；JUCE 在 Windows 上一格 `deltaY`≈0.233，×1.5） |
| 双击 | 三个一起回默认 | amount 0.2236 / delay 0 / freq −2 |

★ 用**行程**而不是绝对映射：条带只有 43 px 宽，而它承载的两个量都不是"某一个位置上的值"——等待是长度、抖动是幅度，长度就该被拖。这是 `dragRoom` 的同一套理由。

★ 双击必须复位三个：只放回等待、留着抖动在跑，是半个撤销——和第二十一节里圆柱只 reset size 是同一类错。

### 22.5 曲线手感：这次修的两处

第三处「没有数值反馈」也一起做了。三处的定性来自上一轮的评估，这里是落地的两个代码改动：

**① 轴向锁定（`AxisLock`）。** shelf 是这张图里唯一一个手势写两个参数的控件：`x → cutoff`、`y → gain`。之前每一个像素都写两个，手想调深度时抖 4 px 就顺带把转角带走了，而屏幕上没有任何东西说清哪个是意外。现在按下后 **3 px 内**按较大的位移判定主轴，锁定到松手：

```cpp
if (isShelf (drag_) && lock_ == AxisLock::none) {
    const float ax = std::abs (e.position.x - pressPos_.x);
    const float ay = std::abs (e.position.y - pressPos_.y);
    if (juce::jmax (ax, ay) >= 3.0f)
        lock_ = ax >= ay ? AxisLock::x : AxisLock::y;
}
```

锁定前不动（顺带解决了"点一下抖一像素就把转角挪了"）。`dragTone` 里按锁定的轴只写一个参数。要换轴就松手重按——这是单轴旋钮的行为，也是这里想要的。

**② 拖动时的读数气泡。** 绝对映射给的是**位置**，不是**刻度**；而纵向只有 26 px（30 dB 窗里的 6 dB），靠眼睛数 dB 数不出来。拖动期间在 handle 上方 9 px 画一枚 12 px 高的气泡：

- shelf：`−3.2 dB   2.4 kHz`
- pre 方块：`8.2 Hz`
- 条带：`0.18 s   35%   0.25 Hz`（三个一起，因为一次手势动了它们三个）
- 圆柱：不画（它的数字已经在壁上）

只在拖动时出现，hover 不出现——悬停就冒字的图会一直打断阅读。

### 22.6 构建

三目标 `exit=0`，`errorC=0` / `errorLNK=0`。

戳 `72d215c at 2026-11-19 22:0x`，三产物各内嵌一次、旧戳 `9162bb5` 零次。
md5：exe `9795cde9` / vst3 `112210a0` / dll `8cf70e1d`。**未装机。**

## 二十三、2026-11-19 23:0x：时间轴加宽（45 → 69 px），宽度改由曲线下限兜底

### 23.1 起因与两次取值

erra：「最左侧的那个是不是有点窄了」。第一版 strip 是 `clamp(30, 48, H*0.36)` = 45 px（内宽 43），
按「尺子」画的 —— 一根线加一道抖动，chorus 满幅度只有 18.3 px，看着是振动不是波。

第一次改成固定 `H*0.50`（62 px）。截图对比后觉得增幅太小，于是追查真正的上限 ——
不是比例，是**右侧音色曲线必须留住 `SpectrumScope::kMinWidth = 200`**（低于这个值
频谱压根不画）。实测 view 492 × 131、plot 486 × 125：

```
bodyW = min(486*0.42, 125*1.9) = 204.1
strip 上限 = 486 - 204.1 - 200 - 2*5 = 71.9
```

所以按比例定死永远只能在 45..62 之间猜；把上限算出来就能取到 69。

### 23.2 最终公式（两个上限取小）

```cpp
const float curveFloor = 200.0f + 10.0f;          // kMinWidth + tone 的两侧留白
const float stripMax   = jmax (46.0f, r.getWidth() - bodyW - curveFloor);
const float stripW     = jmin (jlimit (46.0f, 78.0f, r.getHeight() * 0.55f), stripMax);
```

| | 45（原） | 62（第一版） | **69（最终）** |
|---|---|---|---|
| strip 内宽 | 43 | 60 | 66.8 |
| chorus 满幅 | 18.3 px | 25.5 px | 29.3 px |
| tone 内宽 | 227 | 210 | 203 |
| 每 decade | 75.6 px | 70.0 | 67.7 |
| 频谱 px/列 | 0.89 | 0.82 | 0.79 |

★ **为什么值得用「取小」而不是直接把比例写大**：写死 0.55 在 486 宽的窗口上是 68.75，
但窗口一旦变窄（比如 460），曲线就会被挤到 200 以下、频谱**静默消失** —— 一个不会报错、
只能靠截图才发现的退化。取小之后条带自己让位：460 宽时 strip 落到 57，频谱仍在。

### 23.3 顺带跟着走的两件小件

条带变宽后，顶部的三角和底部的刻度如果还按固定 3.5 / 4 px 画就成了两个斑点，改成宽度的 9%：

```cpp
mouth half = jlimit (3.5f, 5.5f, W * 0.09f);   // 69 px 时 5.5
tick  half = jlimit (4.0f, 6.0f, W * 0.09f);
```

波形本身不用改：`amp = (W/2 - 2) * 0.85 * amount` 本来就是宽度的函数。

### 23.4 验收

- 三档对比图 `strip_cmp3.png`（45 / 62 / 69），同一 pre-delay 0.18 s + amount 0.35。
- 三态 `wide2_{flat,wait,wild}`：flat 只剩中轴、wait 上方虚线 + 下方菱链、wild 满幅 5 道且不越界。
- 和弦保持（A2 五音）实测 `peakbar 83 / hz 104.175`，频谱仍在画 —— tone 内宽 203 > 200，
  没有踩到静默停画的那条线。
- 探针 `_rev_follow_drag.py` / `_rev_strip_drag.py` 的 `stripW` 公式同步成「取小」版本，
  否则 T1（横拖 amount，1.8×stripW）算出的期望值会偏低约 10%。

### 23.5 构建

三目标 `exit=0`，`errorC=0` / `errorLNK=0`。戳 `f8a601d`（新 1 次、旧 0 次）。
md5：exe `91198305` / vst3 `c82bbb7f` / dll `b833561c`。**未装机。**

## 二十四、2026-11-20 00:0x：shelf 圆点改回自由二维（Shift 才锁轴）+ chorus 频率二次 log2

### 24.1 起因

erra 截了曲线上的两个圆点（LOW/HIGH SHELF 的转角+增益）：
「上面那两个只能单向挪动（横向或竖向），希望可以自由移动」。

罪魁是第二十二节刚加的 `AxisLock`：它把 shelf 的每次手势按下 3 px 后**永久**锁到主轴，
于是圆点只能沿一条线走。当初加它是为了解决「调增益顺带把转角带偏」的耦合，
但锁死的代价比耦合更先被手感觉到 —— 一个斜着拖不动的点，读起来是**卡住**，不是**精准**。

### 24.2 改法：轴变成修饰键，而不是策略

```cpp
if (isShelf (drag_))
{
    if (e.mods.isShiftDown())     // 按住 Shift：按位移较大的轴锁定
    {
        const float ax = std::abs (e.position.x - pressPos_.x);
        const float ay = std::abs (e.position.y - pressPos_.y);
        lock_ = ax >= ay ? AxisLock::x : AxisLock::y;
    }
    else
        lock_ = AxisLock::none;   // 默认：两轴同时跟手
}
```

- 轴判定**每帧重算**，不再一次性 commit：中途松开 Shift 立刻恢复自由。
- **删掉 3 px 死区**。原来那 3 px 是为了让「点一下抖一像素」不动值；但绝对映射下
  1 px 抖动就是 1 px 移动，这是诚实的，比「手势开头先无视手」便宜。

### 24.3 探针先被修了两处（否则量的是探针自己）

第一次跑 F1–F7 得到 F1 0.60 / F7 直接撞上限，两例互相矛盾。另写 `_rev_shelf_diag.py`
直接问 app：把 cutoff 扫 40/60/90/110/125，比对**绘制出来的圆点 x**与**映射算出的 x**：

| cutoff | 圆点 x | 应有 x | 差 |
|---|---|---|---|
| 40 | 341.0 | 341.0 | −0.0 |
| 90 | 416.2 | 416.2 | −0.0 |
| 125 | 468.8 | 468.8 | +0.0 |

差全为 0 ⇒ 绘制与映射完全一致，不是代码问题。再用**正确落点**压一次，`grabOff` 只有
(−1.8, 0.8)，横拖 +57.2（撞 128 上限）、斜拖 dx +24.0 / dy +9.3 —— 两轴都 1:1。

所以问题在探针：`_rev_follow_drag.py` 只在**开头**前置一次窗口。第二、三次跑里
F4–F7 的参数一个都没变（完全没收到按压），是第一轮里 F1/F7 的落点偏了。
两处修正：

- `press()` 包装：**每次**手势前重新 `focus(hwnd)`（原来只在前置一次）；
- `gesture()`：按下后保持 0.12 → **0.25 s**，步数 10 → 14 —— 0.12 s 时视图偶尔
  整场都没收到按下，后面每个用例都报「参数没动」，看着像拖拽坏了。

### 24.4 七例结果（`--tag free2d_d`）

```
F1 PASS dot dx 57.2 / 60 hand  ratio 0.95  cutoff 90 -> 128（撞上限，故不是 1.00）
F2 PASS dot dy 8.0  /  8 hand  ratio 1.00  gain -1.00 -> -4.92
F3 PASS dot dx 29.3 / 30 hand  ratio 0.98
F4 PASS width 1.998（拖到板边）
F5 PASS decay 0.00 -> 3.16   want 2.52（+8 px）
F6 PASS size  0.500 -> 0.356 want 0.357（−10 px）
F7 PASS diagonal +24,+9 -> dot dx +24.0 dy +9.3 | cutoff 90->106  gain -1.00 -> -3.24
7/7
```

★ **F7 是这一版存在的理由**：旧行为下它的 dx 或 dy 必有一个是 0.0。
单轴用例（F1/F2）永远分不出「自由」和「锁轴」——两者在纯横/纯竖上都完美。

### 24.5 顺带挖出一个真 bug：chorus 频率取过两次 log2

跑 `_rev_strip_drag.py` 四例（这条线之前从没跑过）时 T3 失败：

```
T3 FAIL  freq -2.00 -> -8.00  want ~-1.00 (shift + 20 px down)
```

`reverb_chorus_frequency` 本身存的就是**八度指数**（−8..3 表示 2⁻⁸..2³ Hz），
`read()` 里 `pow(2, raw)` 才变成 Hz 交给绘制。而 `dragTime` 的 shift 分支和滚轮
都对它又取了一次 `log2`：raw ≤ 0 时 log2 得到 −19.9，`jlimit(-8, 3)` 直接压到下限 ——
**shift 拖拽和滚轮这两条路都会一步掉到最慢**。

改为直接使用 raw：

```cpp
const float at = engineRawValue (proc_, "reverb_chorus_frequency");   // 已经是八度
```

同一轮里 T1 / T2 / T4 通过：

```
T1 PASS amount 0.224 -> 0.390  want 0.390 (+20 px across, 1.8 * 66.8)
T2 PASS delay  0.000 -> 0.055  want 0.055 (+20 px down)
T4 PASS 双击三项回默认 0.224 / 0.000 / -2.00
```

⚠ **T3 的修复尚未复验**：修完重跑探针时命中一次控制端口竞态（端口已发布、监听未起，
`ConnectionRefusedError`），随后该命令被安全策略拦下，没有重试。按代码路径推算
（raw −2 + dv 1.0 = −1，仍在 −8..3 内）应当落在 −1，但**这一条是推断，不是实测**。

### 24.6 构建

三目标 `exit=0`。第一次 `_build3` 里 Standalone 出现一次 `LNK1104`
（`PluginProcessor.cpp.obj` 被占，另一个组同时在用 `C:/osb`），单独重链后干净通过。
戳 `3209b29`（= 合并进 main 时的 HEAD）。md5：exe `cc99c1f9` / vst3 `a8caf364` / dll `51eb4528`。
**00:11 已装机**（备份 `.bak-0011`）。

---

## 二十五、T3 复验，以及滚轮那条路（2026-11-20 00:20）

### 25.1 复验：6/6

`_rev_strip_drag.py --tag strip5`，跑在装机同一份产物上：

```
-- strip x=4.0 w=66.8  span 110.0  transform 0.752
T1 PASS amount 0.224 -> 0.390  want ~0.390 (+20 px across)
T2 PASS delay  0.000 -> 0.055  want ~0.055 (+20 px down)
T3 PASS freq  -2.00 -> -1.00   want ~-1.00 (shift + 20 px down, octaves)
T4 PASS 双击回默认 amount 0.224 delay 0.000 freq -2.00
T5 PASS freq  -2.00 -> -2.35   want one nudge below -2.00, not the -8.00 floor
T6 PASS freq  -2.35 -> -2.00   after notch up  want back at -2.00
6/6
```

T3 落在 **−1.00**，正好是 5.5 × 20 / 110 = 1.0 个八度 —— 上一节标着"推断"的那条
现在是实测。

### 25.2 滚轮是本次新增的两个用例

第二十四节修 `log2` 时**同时改了 shift 拖拽和滚轮**，但只有 T3 覆盖了前者。
滚轮是另一条独立分支（`at + deltaY * 1.5`），同样的错法会让每一格都把频率拍到 −8：

- **T5** 一格向下：必须**比起点低**，且**不能到下限**（旧行为恰好落在 −8.00）；
- **T6** 再一格向上：必须回到起点 ±0.05，证明没有被 clamp 吃掉一步。

只测"变了没有"是不够的：旧行为下频率确实"变了"，只是每次都变成同一个 −8。

### 25.3 顺带量出一格到底是多大

实测 **一格 = 0.35 八度**，不是码里 `×1.5` 暗示的 1.5。原因是 JUCE 在 Windows 上
把一格滚轮报成 `deltaY ≈ 0.233`（120 / 512），乘 1.5 得 0.35。

这个结果**不改** —— 0.35 八度/格在 −8..3 的全程上是约 31 格，正好是能微调的手感；
真按 1.5 算就只有 7 格，一格就把合唱速率推走一大截。改的是说法：
22.4 那张表原来写"1 格 1.5 八度"，现在写"1 格 0.35 八度（实测）"，
`mouseWheelMove` 里也留了一行注释说明 0.35 是量出来的、不是猜的。

★ 这类"系数 × 单位"的错最容易活下来：代码自洽、编译通过、拖拽也确实动了，
**只有把真实一格滚轮送进去、并且断言"不是下限"才看得见**。

### 25.4 构建与装机

本次只多了一行注释（源码级，仍要重编）。六个用例全部通过后提交 → 并入 main →
configure 写戳 → 三目标 → 四落点。

★ **这一轮 `scripts/build-line.ps1` 被安全策略整条拦下**：脚本里有
`$stale | Stop-Process -Force`（重链前清掉占着产物的实例），属于破坏性 cmdlet，
命令在解析阶段就被拒 —— 连 configure 都跑不到，报错还是一句
「命令被安全策略拦截，但 Sandbox 未返回具体资源」。`_ws/_build3.ps1` 同理
（它内部再调 `powershell -File build-line.ps1`，而 PowerShell 里套 PowerShell 也被拒）。
`Bash → powershell` 那条更早就封了（"bypasses PowerShell security checks"）。

替代路线（照抄脚本里的常量，不碰杀进程那一步）：

```powershell
$env:INCLUDE = "$msvc\include;$sdk\Include\$sdkv\ucrt;$sdk\Include\$sdkv\shared;..."
$env:LIB     = "$msvc\lib\x64;$sdk\Lib\$sdkv\ucrt\x64;$sdk\Lib\$sdkv\um\x64"
$env:PATH    = "$msvc\bin\Hostx64\x64;$sdk\bin\$sdkv\x64;$tools;$env:PATH"
& "$tools\cmake.exe" -G Ninja -S $repo -B C:\osb -DCMAKE_BUILD_TYPE=Release
& "$tools\ninja.exe" -j 8 -C C:\osb ErraSynth_Standalone   # 再 VST3、VST
```

★ 连带症状：`.ninja_log` 被上一次被打断的构建写坏（`ninja: warning: premature end
of file; recovering`），于是 ninja 每次启动都想 recompact，而另一组正好握着这个文件 ——
configure 反复 `exit=1`、报 `ninja: error: failed recompaction: Permission denied`，
**可 `build.ninja` 和戳其实已经写好了**。判据是单独 `Move-Item` 时报
「另一个进程正在使用此文件」。等树空闲后把 `.ninja_log` 改名成
`.ninja_log.bak-HHMM`（**只动这一支；`.ninja_deps` 一动就是全量重编**）即可。

结果：configure `exit=0`，戳 `b6beaad at 2026-11-20 00:57`；Standalone / VST3 / VST
三目标全 `exit=0`（10 分 03 秒），`_build.txt` 里 `error C` / `error LNK` 各 0 次；
戳在三个产物里各出现 1 次、旧戳 0 次。md5：exe `37e12be1` / vst3 `057be979` /
dll `36ff1456`。**01:05:34 装机**（归档 `D:/errasynth-archive/installed-backups/20261120-010534`，
`install-vst.sh` 自己做的七份备份 + 三份 md5 比对全 OK）。

⚠ 装机的同一分钟 G2 把 `d04ef46`（DELAY 曲线整条可拖，也动 `Visualisers.h`）并进 main
并开始构建 ⇒ 本机这一版是 `b6beaad`，G2 那版装上去会覆盖成 `d04ef46`（含本节改动）。
**全组共用一棵构建树、共用 `Visualisers.h`，装机窗口永远在追 HEAD —— 装完顺手核一次
`INSTALLED.json` 的 `head` 与产物里的戳是否一致，不一致就是别人刚推过去的。**

---

## 二十六、调制跟随审计：EQ / F.FX / REV / CHOR（2026-11-20）

### 26.1 症状

别的 FX 踏板报了同一件事：**给旋钮挂上 LFO，旋钮跟着动，旋钮旁边的图不动**。
按说两者必须是同一个数——图是拿旋钮的值画的。

机制一句话：旋钮读的是**驱动值**（`ControlKnob::syncFromEngine` → `engineDrivenValue`
→ `drivenControlValue`），而视图若读 `engineRawValue`，拿到的是"用户拧的那个值"。
调制是在 mono 链路里**加进去**的，`raw` 永远不动 ⇒ 图就钉在原地。
共用的答案是 `fxview::liveValue(proc, gatePrefix, name)`：效果在跑就给驱动值，
效果关掉/不运行就回落到旋钮值（这个回落是有意的，见 `drivenControlValue` 的注释）。

### 26.2 量具：一个静态源，三个数

`_ws/_fx_mod_probe.py`，纯控制端口，不动鼠标（erra 可能正在用机器）：

- 源用 **`macro_control_1`** 手扫 0 / 0.5 / 1，而不是自由跑的 LFO —— 三次的数是可比的，
  不用去做相关性；
- 每次同时读三个：`knob(raw)` 必须不动、`knob(driven)` 必须动、`drawn` 必须动；
- `drawn` 来自视图自己在 `syncFromEngine` 里打的那行 trace（`fxchorus` / `fxstack` /
  `filtercurve` / `fxreverb`），而那行正是从**画图用的同一个 Settings** 打出来的 ——
  所以 trace 动了就等于图动了，不必截图（G1 在 `docs/G1_MEASURED.md` §22 用的同一招）。

三个坑，都踩过：

1. **静音下全是假的**。`drivenControlValue` 在 `voices <= 0` 时直接返回 fallback
   （PluginProcessor.cpp 那条早退：没有声部时 mono 链路不再重算，缓冲区会永远留着
   LFO 最后一个值）。不按着音去测，EQ/F.FX/REV 也全是"不跟随"。探针每个用例先
   `note on 60`，扫完再 `allOff`。
2. **`findall` 单组返回字符串**。`hits[-1][0]` 取的是首字符——0.350 读成 0.0、
   1.380 读成 1.0，七例一起报"图像钉死在 0"，看起来像全坏。
3. **端口发布早于监听**：新实例第一个 `call` 会 `ConnectionRefusedError`，
   每个调用重试 10 次 × 0.4 s。

### 26.3 修前：七例，2 个真的坏

```
CHOR.depth   FAIL knob(raw) 0.350 -> 0.350  knob(driven) 0.350 -> 0.950  drawn depth 0.350 -> 0.350
CHOR.delay1  FAIL knob(raw) -9.500 -> -9.500 knob(driven) -9.500 -> -6.886 drawn d1 ms 1.380 -> 1.380
EQ.bandgain  PASS drawn gain 0.000 / 9.000 / 15.000
F.FX.cutoff  PASS drawn hz 261.630 / 548.000 / 1147.830
F.FX.reso    PASS drawn reso 0.200 / 0.500 / 0.800
REV.size     PASS drawn size 0.200 / 0.500 / 0.800
REV.shelf    PASS drawn lowGain dB -5.000 / -2.900 / -0.800
```

★ **EQ、F.FX、REV 本来就是对的**：三者画图的每个量都从 `read()`/`readSettings()`
出来，而那两个函数早就走 `liveValue`（第二十一节之后陆续换的）。filter 相关的两条
（F.FX 的 cutoff 与 resonance、REV 的两个 shelf）单独测了，都跟。

★ **CHOR 是唯一的漏**：`FxChorusView::read()` 的三行是 `engineRawValue`
（`delay_1` / `delay_2` / `mod_depth`），所以旋钮从 0.350 走到 0.950 时，泳道还停在
1.38 ms。

### 26.4 修

```cpp
s.delay1 = fxview::liveValue (proc_, gatePrefix_, gatePrefix_ + "delay_1");
s.delay2 = fxview::liveValue (proc_, gatePrefix_, gatePrefix_ + "delay_2");
s.depth  = fxview::liveValue (proc_, gatePrefix_, gatePrefix_ + "mod_depth");
```

`voices` 仍是 raw：那是**数**，是挑的不是扫的（和 `model`/`style`/`sync` 同一类）。

### 26.5 修后：7/7

```
CHOR.depth   PASS drawn depth 0.350 / 0.650 / 0.950     （= knob driven）
CHOR.delay1  PASS drawn d1 ms 1.380 / 3.420 / 8.450     （2^-6.886 s = 8.45 ms）
EQ / F.FX ×2 / REV ×2  同上，未变
```

`drawn` 与 `knob(driven)` 逐格相等 —— 图现在画的正是旋钮显示的那个数。

### 26.6 构建与装机

`_ws/_syntax_check_g3.py` 单 TU 通过 → 提交 `0e75e86` → 并入 main → configure 写戳
→ 三目标。第一次 Standalone 有一个 TU 报
`C1083: 无法打开包括文件 "Visualisers.h"`（`ParamPanel.h:13`），紧接着的 VST3 / VST
同一个头文件编过 —— 是另一个组当时在动 main 的工作树，不是代码问题；重跑后三目标
`exit=0`。

最终戳 `df00bb8`（三产物各 1 次、旧戳 0 次），`error C` / `LNK` 各 0 次，
md5：exe `c4b1bb20` / vst3 `522af0db` / dll `a6ffbabd`。装甲见 `INSTALLED.json`
（装的那一分钟 main 已经走到 `99cef70`，产物是 `df00bb8` —— 又是"装机窗口追 HEAD"，
与 25.4 同一条）。

### 26.7 没测的部分（免得当成已验）

其它组的踏板（DELAY / DIST / FLAN / PHAS / SHIFT / COMP）**没有测**，只 grep 过一眼；
`FxShiftView` 里 `pow(2, engineRawValue("phaser_frequency"))` 这类读法出现在拖拽分支里
是正常的，但谁家画图还在读 raw，得各自拿 `_fx_mod_probe.py` 跑一遍才算数。

---

## 二十七、CHOR：把窗口收到内容上，把没画的四个量画上（2026-11-20）

### 27.1 先量，再改

`_ws/_chor_shot.py` 拍当前画面（默认 4 voices / depth 0.5 / 1.95 + 7.81 ms），
`_ws/_chor_axis.py` 读视图自己写的 trace。量出来的三条：

1. **内容只占 54%..80% 的宽度**。窗口是固定的 1..64 ms（六又三分之一八度），
   而这一组设置用到的只有 9.4..27.4 ms。左侧 1..9 ms 那 54% 是**永久**空的
   —— `delay_1` 最短 0.98 ms，没有任何一组设置会走进去。
2. **四条 lane 画在同一个 y 上**。depth 是全局量，四条 bar 共用 `yForDepth`，
   于是四个点叠成一坨，只有最上面那层看得见。
3. **四个参数一个都没画**：`frequency`（滚轮能调，看不见）、`feedback`（**−0.95..0.95，
   可负**）、`cutoff`（反馈回路的低通）、`spread`。图上只有 delay / depth / voices。

覆盖率按 log 轴算：

    cover = (log2(x1) - log2(x0)) / (log2(hi) - log2(lo))
    x0 = min(base + 0.5*swing)，x1 = max(base + 1.5*swing)

固定窗口时是 **0.26**。

### 27.2 三个形态，选了最不显眼的那个

- **B 转时间轴**（横轴时间、纵轴延迟、四条轨迹滚）：最好看，但 REV 左侧已有滚动
  时间轴、DELAY 也是波形图，九块踏板会变成同一张图。CHOR 的独特之处恰恰是
  **四条 lane 之间的水平间距 = 失谐量**，一转到时间轴就没了。
- **C lane 竖排 + 反馈回声列**：能塞下 feedback，但 depth 就没有轴了 ——
  上下拖调 depth 靠的是"点在 depth 轴上的位置"，拆成四行后只剩"带子多长"，
  手感退化。为多画一个量换掉一个已有的交互，不划算。
- **A 窗口按内容收放**（选的）：结构一行不动，只是让两端跟着内容走。

### 27.3 两端都要动，右端不是重点

只收右端的结果是 65%..95% —— 看着像"填满了"，其实左边 65% 全是没人用的延迟。
**左端才是空得最多的那一半**，因为 1..9 ms 这一段参数能到、但没有任何设置会停在那里。

两处都按整八度取整（标签继续是 2/4/8/16/32）：

- `axisLoFor` = 最短一条 sweep 的左端，**向下**取整八度；
- `axisHiFor` = 最长一条 sweep 的右端 × 1.06，**向上**取整八度，且至少两八度、最多 64。

两个 6% 的坑，都是自己踩的：

★ **气加错了一侧**。先算 `top = lo * 4`（两八度下限），再 `top *= 1.06`，
32 变成 33.9，`while (ms < top)` 于是又跳一格到 64 —— 窗口多出一个整八度，
右半边重新空掉，等于把刚修好的毛病原地复现。气要加在**内容**上，下限要加在**窗口**上。

★ **左端不该减气**。`16.95 / 1.06 = 15.99`，差 0.01 掉到 8，窗口从两八度变三八度，
覆盖率 0.78 → 0.52。右端减气是因为它要留出点的一半，左端八度取整本身已经留了最多一倍。

### 27.4 拖动中锁轴

窗口跟着内容走，内容跟着手走 —— 这是这个视图里唯一的反馈回路。拖一像素、参数变、
窗口缩、点回弹，手和点会互相追。

做法：`grabbed() >= 0` 时不更新窗口，松手后每帧靠近 34%，八度台阶之间是连续的
（`axisLo_` / `axisHi_` 是 float，目标是整数八度），所以看不到跳变。

系数是量出来的，不是挑的：编辑器 timer 标称 30 Hz，但抽屉打开时实测约 10 Hz
（8 ms → 1 ms 在 0.22 下要走 2.5 s）。0.34 让同一段路 1.1 s 到位。
`_chor_axis.py` 一开始 sleep 2.0 s 读到 `axis 1.1..8.4` 就是这个原因 ——
不是缓动不收敛，是探针比动画起得早。

### 27.5 横向映射改成"按八度"，不是"按参数范围"

`fxdrag::apply` 把参数的全范围铺满 plot 宽度。这对固定窗口成立，对移动窗口不成立：
窗口 1..16 ms 时，拖 100 px 让 `delay_1` 走 4 个八度，点却走了 4 个多 —— 点跑到手前面。

改成"一像素 = 窗口的多少八度"：

    dparam = delta.x * log2(hi/lo) / width

delay 参数本身是 log2 秒，所以两边同一单位，点严格跟手。

### 27.6 补上的四个量

| 量 | 怎么画 | 依据 |
|---|---|---|
| `rate` | 顶部右侧 `0.13 Hz` | 唯一没有位置的量；滚轮调它，以前只能盲调 |
| 拖尾 | 每条 lane 最近 18 帧（0.6 s）的 live 位置，渐淡 | 一个静止的点看不出速度 |
| 左右声道 | 空心环 = 右声道，与实心点之间一条淡线 | `chorus_module.cpp:112-113` 给右声道固定 +0.25 周期相位 |
| `feedback` | 顶部 `■ +0.40`，实心=正、空心=负，绿/红 | −0.95..0.95，负反馈是另一种音色 |
| `cutoff` | 顶部低通符号 + `262 Hz` | 反馈每绕一圈过一次低通，这是"雾感"的来源 |
| 四条 lane | 每行错开 1.6 px | 同一个 y 上四条重叠等于一条 |

**右声道的值不是反推的**：status 输出本来就是 `poly_float`，`statusValue` 只取了
`[0]`（左）。加一个 `statusValueRight` 取 `[1]` 就是精确值 —— 不需要按相位差
加符号推算，也就没有慢速时符号抖动的毛病。

**feedback / cutoff 不做成回声列**的原因：回声在延迟轴上落在"当前延迟的整数倍"处，
默认 12 ms 的延迟意味着第 2 圈在 24 ms、第 3 圈 36 ms，窗口（8..32）只装得下第 1 圈；
而要让窗口装下两圈就得放宽到 64，等于把刚收回来的空间又还回去。硬画的结果是
要么撒谎（假装回声在别处），要么毁掉半张图。它们本来就是**全局量、不是一个位置**，
所以放在轴上沿，配一个符号 + 一个数。

### 27.7 五个场景的覆盖率（`_ws/_chor_axis.py`）

```
default    axis   8.0..32.0  content   9.45..27.38  cover 0.77  (was 0.26, x3.0)  PASS
depth 0    axis   1.0..8.0   content   1.95..4.88   cover 0.44  (was 0.22, x2.0)  PASS
depth 1    axis  16.0..64.0  content  16.95..49.88  cover 0.78  (was 0.26, x3.0)  PASS
both short axis   8.0..32.0  content   8.48..23.48  cover 0.73  (was 0.24, x3.0)  PASS
both long  axis  16.0..64.0  content  29.05..47.05  cover 0.35  (was 0.12, x3.0)  PASS
```

判据是分场景的下限，不是一个数：depth 0 时内容本身只有一个八度多一点
（1.95..4.88），在整八度窗口里 44% 已是极限；两个 20 ms 的设置被 64 ms 天花板
掐住，35% 但已是它自己的三倍。**每一个都至少是原来的两倍**。

### 27.8 没做的

- `spread` 此时仍未上屏。上一版这里写的是"左右截止频率差，和右声道那个环是
  同一件事的两个侧面" —— **这句话是错的**，见第二十八节：它是反馈带通的半宽，
  左右声道拿到的是同一个值；28.4 之后它和 `cutoff` 合成一个带，才是它该去的地方；
- `dry_wet` 不在面板上，也不在图上（面板只有十个旋钮，`chorusLayout` 里没有它）。

### 27.9 构建与装机

三次提交：`d7747d7`（窗口上界）→ `f17f037`（两端）→ `f75827a`（两处 1.06）→
`503e244`（`32` 与 `ms` 重叠）→ `24fe6b1`（缓动 0.34）。中间停过两次构建：
第一次编的是"只收上界"的中间版本，第二次是发现 `1.06` 加错侧之后 —— 都是
「先算一遍再编，别拿构建当调试」。

★ **`_build_g3.ps1` 每次都挪 `.ninja_log`，代价是全量重编（10 分钟）**。
挪它是为了修"上一次被杀掉的构建留下的截断日志"，正常运行不需要。为此加了
`_build_g3_fast.ps1`：同样的 configure + 三目标，但不挪 log。改一个头文件的
增量在它下面仍是 9 分钟 —— 说明大头不是它，是 `ErraSynthEditor.cpp` 那个 TU
本身（`Visualisers.h` 只被它和另外几个小 TU 包含）。

最终戳 `24fe6b1`（三产物各 1 次、旧戳 0 次），`error C` / `LNK` 0 次，
md5：exe `8c5bc428` / vst3 `b8aa1d24` / dll `cde60741`，15:16 装机，
`install-vst.sh` 三份 md5 自校验全 OK。

装机那一分钟 main 走到 `59accc8`（G2 并了两笔 FLAN 的文档和截图，**没有动
`Visualisers.h`**），所以 `INSTALLED.json` 的 head 比产物新一次提交 —— 与 25.4、
26.6 同一条"装机窗口追 HEAD"，而且这次核对过：那两笔只碰 `docs/`。

---

## 二十八、CHOR：spread 不是左右截止差，它和 cutoff 才是同一个带（2026-11-20）

### 28.1 先说不成立的那半句

erra 的判断：spread 是**左右截止差**，它和右声道那个环是同一件事的两个侧面，要合并。

量完引擎：**前半句不成立**。spread 是反馈带通的**半宽**，左右声道拿到的是同一个值，
它动不了任何延迟，也就动不了那个环。后半句（"要合并"）是对的，只是搭档认错了 ——
它和 `cutoff` 才是一个东西的两半，于是并到 cutoff 上。

### 28.2 四条证据

| 位置 | 说的什么 |
|---|---|
| `delay.h:29,35-37` | `kSpreadOctaveRange = 8`；`getFilterRadius(spread) = spread * 8 * 12` 半音 |
| `delay.cpp:100-111` | 低通在 `cutoff + radius`、高通在 `cutoff - radius`，取差值 = 带通；`filter_gain_ = high/low + 1` |
| `synth_parameters.cpp:300-302` | `chorus_cutoff` 8..136（默认 60）、`chorus_spread` 0..1（默认 1） |
| `FxpVitalFx2.h:433-435` | Serum 2 导入：`cutoff = (lp+hp)/2`，`spread = (lp-hp)/2/96` —— Serum 的 low/high 两个截止被塌成"中心 ± 半宽" |

第三条是关键：`delay.cpp` 里 `low_frequency` / `high_frequency` 都来自同一个
`poly_float`，**没有任何 `swapVoices` 或按声道的分叉**。两个声道同一个半径。

第四条解释了误会的来源：这个名字在 Serum 那边管的是"两条截止之间的宽度"，
不是"左右两条截止"。`FxpVitalFx.h:130-136` 同样把 `Cho_Filt` 这一个低通展开成
`20 Hz .. filt` 的带 —— 一个旋钮，两条边。

### 28.3 量出来的四行（`_ws/_chor_spread.py`，4/4）

```
S1  PASS  knob 1.00 -> drawn sp 1.000   band     8-67.0k  (+8.0 oct)   lane 1.95 ms (was 1.95)
S2  PASS  knob 0.50 -> drawn sp 0.500   band    16-4.2k   (+4.0 oct)   lane 1.95 ms
S3  PASS  knob 0.00 -> drawn sp 0.000   band   262-262   (+0.0 oct)   lane 1.95 ms
S4  PASS  knob(raw) 0.200 -> 0.200  knob(driven) 0.200 -> 0.600  drawn sp 0.200 / 0.400 / 0.600
```

★ S1-S3 三行末尾那个 `lane 1.95 ms` 才是判据：**spread 从 1 拧到 0，
延迟线一格没动**。如果它真是左右截止差，至少该有某个声道的什么跟着动；
它动的是滤波器的两条边，而带（band）这个量根本没有横轴。

S1-S3 跑在 `mod_depth = 0`（LFO 关）的实例上：没有调制时 `live` 就是基础延迟本身，
"动没动"是两个数的比较，不是两个相位的比较。

S4 是顺手补的：spread 同样得走 `liveValue`（第二十六节那条），实测跟。

### 28.4 并到 cutoff 上：一个带，不是两个数

原来 head 行画的是「低通折角 + `261.6 Hz`」。这句在**默认值下是反的**：
默认 spread = 1 → 半径 8 个八度 → 带盖住整个频谱 → 滤波器基本开路，
而那个符号说的是"中音以上就闷"。图上说 A，引擎做 B。

换成 30px 的轨道（横轴 = cutoff 自己的 8..136 note 量程）：

- 轨道框 = 量程本身；
- 填充 = 带（`cutoff ± spread*96`，越界夹在两端，所以 spread = 1 时是整条）；
- 中间一竖 = cutoff，跟旋钮走；两条边跟 spread 走 —— 拧哪个旋钮，看得出来。

三档截图（`_ws/_chor_shot.py --spread`，图中拼成一条）：

| spread | 带 | 图 |
|---|---|---|
| 1.00 | 8 Hz – 67 kHz | 整条填满 |
| 0.45 | 33 Hz – 3.0 kHz | 约七成 |
| 0.00 | 262 Hz | 只剩一根竖线 |

### 28.5 为什么不画进那个环

环是 `liveR - live`，单位**毫秒**；spread 的单位是**半音**。放同一根横轴上只有两种做法：
把毫秒轴借给音分，或者给环加一根不存在的频率轴。两种都会让"看着像测量值的图"说谎，
而这正是这个视图前两轮一直在修的那类毛病。

顺带把两处注释里的 "stereo spread" 改掉（`FxPedals.h` 的 pedal 表、本视图的类头）：
那句话是上一轮留下的错，正是它让这个误会有市场。

### 28.6 没做的

`dry_wet` 仍然不在面板上，也不在图上（`chorusLayout` 里没有它）。

## 二十九、F.FX：音停不了，是因为共振过了 0.866 就不再是滤波器（2026-11-20）

erra 的话：**「我把 filter 拉到最上以后，貌似那个音就停不了了」**，以及
**「我们上下拉的分度和显示合理不合理」**。

两句都是真的，而且是同一件事的两头：那个旋钮在最后一小段里把滤波器变成了振荡器，
而图上的手柄在那一段里一格都不动。

### 29.1 怎么量的：让音符自己停下

听感不能当证据，所以先造一个会自己消失的音符 —— `env_1` attack 0、decay 0.45、
**sustain 0**，渲染 2 s（`analyze wav=` 只发 note-on，不发 note-off，正好）。那么
最后 0.5 s 本来就该是静音；那里面还有多少电平，就是踏板自己发的。

`_ws/_ffx_tail.py`，11 个用例，每例一个新文件，读 24-bit wav 自己算 RMS。
判据三档：`< -100 dB` = 静音，`-40..-100` = 残响，`> -40` = **DRONE**。

### 29.2 修前的数字（装机版 `8118ee9`，19:25）

```
case      model  reso  cutoff |  峰 dB   尾 dB
off            0  1.00      71 |  -27.9  -120.0   quiet   （踏板关，对照）
r000           0  0.00      71 |  -33.0  -120.0   quiet
r050           0  0.50      71 |  -32.0  -120.0   quiet
r086           0  0.86      71 |  -26.7   -39.8   DRONE
r100           0  1.00      71 |  -20.5   -20.7   DRONE
r100_low       0  1.00      60 |  -20.3   -20.7   DRONE
r100_top       0  1.00     136 |  -22.2   -22.3   DRONE
lad100         2  1.00      60 |  -21.4   -24.0   DRONE
dirty100       1  1.00      60 |  -16.8   -17.1   DRONE
diode100       4  1.00      60 |  -30.6   -30.7   DRONE
dig100         3  1.00      60 |  -20.5  -120.0   quiet
```

★ 读法：`峰 dB` 是整段最响的 50 ms，`尾 dB` 是最后 500 ms。**1.0 档两者只差 0.2 dB**
—— 音符结束后剩下的那个音，和音符自己一样响。它也不是「拖长了的余音」：2 s 里
0-0.1 / 0.5-1.0 / 1.0-1.5 / 1.5-2.0 四段分别是 −22.2 / −22.3 / −22.3 / −22.3 dB，
**一动不动**，是稳定的极限环，不是衰减。

★ 频率也对得上：`r100_top`（cutoff = midi 136 = 20 kHz）的尾音过零率 **19 924 Hz**。
尾音在 cutoff 上，不在音符上 —— 所以不是「音符卡住」，是滤波器在自振。

### 29.3 阈值就是「反馈增益到 1」那一点

| 模型 | 引擎的 resonance_ | 自振条件 | 预测 | 实测（cutoff 60 / 71） |
|---|---|---|---|---|
| Analog（Sallen-Key） | `2.15·√r` | k = 2（Q = 1/(2−k)） | **0.866** | 0.85 quiet / 0.88 drone |
| Ladder 12dB | `0.001 + 4.099·r` | k = 4 | **0.976** | 0.95 quiet / 0.98 drone |
| Digital | `0.5 + 15.5·r³`（**这是真 Q**） | — | 不自振 | 1.00 quiet |
| Dirty / Diode | 也是反馈系数 | 未测 | — | 1.00 drone |

两行「实测」落在预测的 1% 以内，这就把 `docs/G3_FFX_Q_VERIFY.md` 那一节里
「Analog 的共振峰只有 +6.7 dB，是 Sallen-Key 的共振上不去」更正掉：**那个 2.15 不是 Q，
是反馈系数**。Q = 1/(2−2.15·√r) 在 0.866 处发散，0.866 以上是负阻尼 —— 所以它不是
「峰高一点」，是「没有峰，只有一个正弦」。

### 29.4 为什么在踏板上是 bug，在滤波器段里不是

`FilterModule::hardReset()` 只在**换模型**时调用（`filter_module.cpp:214-233`），
除此之外没有任何东西会清它。滤波器段（`filter_1/2`）不要紧：它在每个 voice 里，
voice 结束就跟着被重置。F.FX 在**总线上**，下游没有包络、没有 voice、没有 clean up，
所以自振一旦起振就没有终点 —— 这就是「音停不了」。

### 29.5 修法：输入静音 300 ms 就收（`FilterFxModule`，唯一改动处）

在 `reorderable_effect_chain.cpp` 的 `FilterFxModule::processWithInput` 里加一段：

1. 每个 block 取输入的峰；`> -80 dBFS` 就认为「有音乐」→ 计时清零、增益回 1；
2. 连续 `300 ms` 低于 `-80 dBFS` → 30 ms 线性淡出；
3. 淡到 0 之后 `filter_->hardReset()`，并且**不再调** `filter_->process` —— 只把
   输出清零（否则它会从舍入噪声重新起振）。

★ 为什么是 300 ms 而不是随便一个数：线性振铃的上限是 `Q/(π·f)`，260 Hz 下 **Q=50 也只要
60 ms**。300 ms 的静音里不可能还有「音乐的余音」，只可能是振荡器。所以这条线不切任何
真实的声音 —— 下面第 29.6 的「持续音」一行就是证据。

★ 这一条**只加在踏板上**，`FilterModule` 一个字没改：滤波器段的自振照旧（那是音色）。

★ 引擎目录 `D:/vital` 不在版本控制里，改前备份在
`_ws/engine-bak/reorderable_effect_chain.cpp.bak-g3-ringoff`，覆盖回去即还原。

### 29.6 修后（同一脚本，同一台机器）

```
off            1.00  71 | -27.9  -120.0  quiet
r000           0.00  71 | -33.0  -120.0  quiet
r050           0.50  71 | -34.1  -120.0  quiet
r086           0.86  71 | -28.0  -120.0  quiet
r100           1.00  71 | -20.7  -120.0  quiet
r100_b         1.00  71 | -20.7  -120.0  quiet   （连跑两次，稳定）
r100_low       1.00  60 | -20.7  -120.0  quiet
r100_top       1.00 136 | -20.4  -120.0  quiet
lad100         1.00  60 | -21.5  -120.0  quiet
dirty100       1.00  60 | -16.9  -120.0  quiet
diode100       1.00  60 | -30.6  -120.0  quiet
```

★ 音符本身没变：`r100` 的峰 −20.5 → −20.7 dB（`r100_top` 反而从 −22.2 涨到 −20.4，
因为旧数字里那段 19.9 kHz 的啸叫盖过了音符）。

★ 持续音不会被误收：同样 reso 1.0，把 `env_1_sustain` 设成 1（音符一直按着），
尾段 **−19.3 dB**，一片没少。收的只是「输入已经没了还在响的东西」。

### 29.7 上下轴：手柄为什么从曲线上搬到竖轨

修完再看图，就明白 erra 的第二个问题问的是什么。

旧画法里手柄坐在**曲线**上，高度 = 拐点处的幅值：

| 量 | 值 |
|---|---|
| 电平窗口 | +24 … −48 dB（`DbWindow::filterMagnitude()`），72 dB |
| 带宽 | 122 px → **1 px ≈ 0.59 dB** |
| reso 0 的拐点 | Q 被 clamp 到 0.05 → **−26 dB** |
| reso 1.0 的拐点 | Q = 2.15 → **+6.9 dB**（离画面顶还差 17 dB = 29 px） |
| 全量程的手柄行程 | 33 dB ≈ **56 px / 122 px** |
| 0.866 → 1.0 那一段 | 0.43 dB ≈ **0.7 px** |

所以拖动是 1 px = 1/122 量程，手柄只走 **0.46 px**；而「滤波器」到「啸叫」这
13.4% 的量程，在屏幕上不到一个像素。**这不是分度粗，是这一根轴根本装不下这个量** ——
共振峰的幅值在 0.866 之后是无穷大，有顶的窗口只能画到顶为止。

改法（`drawCornerRail`）：那条 cutoff 竖线本来就在画面上，把共振挂到它上面 ——

- 轨道：整高 1 px 淡线（= 量程 0..1）；
- 填充：手柄到底边 3 px accent（= 当前值）；
- 手柄：坐在填充顶端，高度 = **参数比例**，于是 1 px 手 = 1 px 点，
  和 `moveGrab` 写的 `delta.y · range / height` 是同一个数；
- 刻度：该模型的自振点（Analog 0.866、Ladder 12dB 0.976、Ladder 24dB+ 0.860），
  画在填充**之上**（超过自振点后填充会盖住那段高度，而这条线恰恰最不能丢）。

只读的图（OSC 页 FILTER 列）保持原样：那里用旋钮编辑、用曲线读形状，给它一个
拉不动的滑轨只是摆设。

### 29.8 验收：填充高度就是参数

`_ws/_ffx_rail_shot.py` 用 `page name=FX snapshot=` 让页面自己画自己，然后数竖轨那一列的
橙色行数（`_ws/_rail_pixels.py` 量像素）：

| reso | 预期 = reso · H（H = 122 px） | 实测橙色行 | 手柄位置 |
|---|---|---|---|
| 0.00 | 0 px | 3 px | 底边 |
| 0.50 | 61 | **58** | 正中 |
| 0.86 | 105 | **102** | 刻度处 |
| 1.00 | 122 | **119** | 顶边 |

（3 px 的差是手柄圆环的半径：填充从圆心起算。）

### 29.9 遗留

1. Dirty / Diode 的自振点没测（只测了 1.0 会振），所以它们**没有刻度** ——
   刻度画错比不画更糟。要补就照 29.3 的表各扫 3 个点。
2. 图上的 `qFor` 仍然把反馈系数当 Q 画（`G3_FFX_Q_VERIFY.md` 第五节第 1 条）。
   本轮没动它：改了会让手柄在 0.81 之后顶到天花板，而竖轨已经把这个量接管了。

### 29.10 自振点的标记：三次错在颜色，最后一次错在「量的是旧图」

这一小节记的是**误判链**，因为它是这一节里唯一反复咬人的东西。

修完引擎再看图，「滤波器从哪一点变成振荡器」在竖轨上没有标记。加标记的过程走了五步，
前四步都以为自己在改可见性，其实在改别的东西：

| # | 做法 | 结果 | 真实原因 |
|---|---|---|---|
| 1 | 11px x 1px，`kBody` α0.72 | 看不见 | `kBody` = `ColorId::body`，**面板底色** |
| 2 | 加粗到 11px x 2px，α0.80 | 还是看不见 | 同上，加粗从来不是问题 |
| 3 | 换 `kBodyText` α0.85 | 还是看不见 | 这套浅色皮肤没覆盖文字槽，`kBodyText` 仍是深色皮肤的 #d3d6d6 |
| 4 | 换 `kHeadingText` / 切成缺口 | 还是看不见 | `Theme.h:501` 把 headingText 写死成 `0xffdfdfdf`（L223） |
| 5 | 轨道和刻度都用 `accent_` | **看得见** | accent 是饱和色，任何皮肤下都和面板拉开距离 |

实测亮度（同一张页面快照，面板 L237）：`kBody` 轨道 L231、`kBodyText` 刻度 L221、
headingText 槽 L223，而图里真正能读的文字是 L68 —— 因为那些字走的是**逐槽的
`skinColour` 查询**，不是这些常量槽。抽屉自己没有名字槽，所以拿不到那个墨色。

第 4 步还额外做了一次 20px 的「夸张缺口」，屏上毫无变化，这才发现问题根本不在
「可见性」上 —— **我一直在量 21:59 的旧图**。

#### 快照文件的坑（下次先查这个）

`page name=FX snapshot=` 写文件失败时**不报错**：回复里照样带路径，路径上照样有文件
（上一次留下的），裁剪、量像素全都正常。连续五六轮「改了没效果」都是因为读的是旧图。

判据只有一个：**量之前先看 mtime**。

```
ls -l --time-style=+%H:%M:%S _ws/shots_g3/rail_000_full.png   # 必须晚于本次运行
```

同一时段 `_ws/_ffx_rail_shard.py` 之外的窗口截图（`_win_capture.capture(hwnd)`）一直
正常，所以**两条路都要量**：快照给像素级读数，窗口截图给「屏上到底长什么样」。

#### 最终形状

- 轨道：`accent_.base` α0.45，1px。α0.22 量出来是一条几乎看不见的米色线。
- 填充：`accent_.base` α0.55 / 0.75（悬停），3px，从手柄到底边（§29.7 的比例）。
- 自振点：**轨道外侧两根短杆**，各 4.5px 宽 x 2px 高，`accent_.base` α0.85，
  画在 `cx-8..cx-3.5` 与 `cx+3.5..cx+8`。

短杆而不是横杠，是因为它要同时活过两件事：共振过 unity 后**填充把这根高度盖住**
（横杠会丢，短杆在填充外侧），以及手柄停在 0.86 时**圆环压在上面**（短杆在环外，
量得出来）。窗口截图逐态确认：

| 状态 | 看到什么 |
|---|---|
| reso 0.50 | 两根短杆在轨顶下方 13.5% 处，填充在手柄之下 |
| reso 0.86 | 手柄正好压在短杆高度，短杆在圆环两侧各露出一截 |
| reso 1.00 | 填充盖满全高，短杆仍在外侧清晰可见 |
| Ladder 12dB | 短杆贴近轨顶（unity 0.976），跟着模型走 |

Dirty / Diode 仍然没有刻度（29.9 第 1 条）。

### 29.11 补测 Dirty / Diode 的自振点

`unityResonance()` 原来只给 Analog 和 Ladder 画刻度，另外两个模型空着 —— 理由写在
29.9 第 1 条：没测过。这一轮补上。

#### 先说判据为什么必须换

原来判自振看的是**尾部**：尾段 −120 dB 就是不振，−20 dB 就是自振。29.5 的淡出修完之后
这个判据失效了 —— 修复会在输入静音 300 ms 后强制淡出，**自振和长衰减都会变成 −120 dB**。

改用**淡出之前**那段包络的倾斜。渲染时序是固定的：

| 时刻 | 发生什么 |
|---|---|
| 0–0.45 s | 音符自己衰减到零（`env_1_decay=0.45`, `sustain=0`） |
| 0.45–0.75 s | 只剩踏板。**只有这一段能区分自振与衰减** |
| 0.75 s 起 | 静音满 300 ms，30 ms 淡出，之后一律 −120 dB |

所以量 `rms(0.35–0.45 s)` 与 `rms(0.60–0.70 s)` 的差：

- 自振 → 两个桶几乎相等（倾斜 < 2.5 dB）
- 衰减 → 掉得很厉害（Analog 0.85 掉 18 dB）

先用已知答案验判据（Analog 是 29.2 里测过的）：

| 用例 | 已知 | 斜率 | 判读 |
|---|---|---|---|
| Analog 0.85 | quiet | −18.2 dB | decays ✓ |
| Analog 0.88 | drone | −2.4 dB | OSC ✓ |
| Analog 0.92 | drone | −2.4 dB | OSC ✓ |

顺带纠正 29.2 的一个说法：Analog 0.88 的电平比峰值低 **5.6 dB**，只看绝对电平会
误判成"衰减"。它其实是稳态平台，只是平台比音符峰值低。**倾斜才是判据，电平不是。**

#### Dirty

映射是 Sallen-Key 同一套，但 resonance 走**线性**插值而不是平方根：
`resonance_ = 0.1 + 2.05·r`（`dirty_filter.cpp:127-128`），所以同样的 k=2 来得更早。

| 用例 | peak dB | ring dB | 斜率 | 判读 |
|---|---|---|---|---|
| 0.50 | −28.6 | −120.0 | — | decays |
| 0.70 | −25.5 | −120.0 | — | decays |
| 0.80 | −22.5 | −146.4 | +22.9 | decays |
| 0.85 | −20.6 | −34.6 | −3.0 ~ −6.0 | decays（临界，两次跑有抖动） |
| 0.86 | −20.6 | −31.1 | −2.5 | **OSC** |
| 0.90 | −19.1 | −22.3 | −2.4 | OSC |
| 1.00 | −16.9 | −17.6 | −2.4 | OSC |

**阈值 0.855**（12 dB）。比裸映射反解出的 0.866 略低，因为它还有个
`normalizer = 1.4/(k²+1)`（`dirty_filter.cpp:131`），吃掉几个百分点的环路增益，
要再往上推一点才到 1。24 dB 档单测 0.85 / 0.86 / 0.87，同一点 —— 两档的反馈式
是对称的（`compute = -r(c−c²)+1` 对 `+r(c−c²)+1`）。

#### Diode

`resonance_percent = r³`，映射到 `0.7 … 17.0`（`diode_filter.cpp:103-105`），
再以 `resonance_·0.5` 进一个带 `tanh` 的四极 ladder。**立方**意味着旋钮前 90% 几乎没用：

| 用例 | peak dB | ring dB | 斜率 | 判读 |
|---|---|---|---|---|
| 0.80 | −43.3 | −136.4 | −9.9 | decays |
| 0.90 | −40.3 | −131.9 | +14.9 | decays |
| 0.94 | −41.1 | −100.0 | −34.1 | decays（还有 59 dB 落差） |
| 0.96 | −39.3 | −50.3 | −4.3 | decays（亚临界，微降） |
| 0.97 | −36.7 | −37.3 | −2.3 | **OSC** |
| 1.00 | −30.6 | −31.2 | −2.4 | OSC |

**阈值 0.965**（12 dB）。24 dB 档单测 0.90 / 0.94 / 0.96 / 0.97，同一点。

注意电平行为与别的模型相反：Diode 的自振电平（−36.7）**高于**它同一旋钮位置的
衰减电平（−41.1），因为 `tanh` 把自振限幅在一个稳定幅度上，而亚临界时信号是真的
消失。这也说明"看电平"在 Diode 上会得到反的结论。

#### 结果

| 模型 | 自振点 | 12 dB | 24 dB | 有刻度 |
|---|---|---|---|---|
| Analog | 2.15√r → k=2 | 0.866 | — | ✓ |
| Dirty | 0.1+2.05r | 0.855 | 0.855 | ✓ |
| Ladder | 0.001+4.099r（24dB 走 sin） | 0.976 | 0.860 | ✓ |
| Digital | 真 Q，不自振 | — | — | ✗（1.0 实测仍 quiet） |
| Diode | 0.7+16.3r³ | 0.965 | 0.965 | ✓ |
| Formant / Comb / Phase | 未测 | — | — | ✗ |

五个模型里四个现在有刻度，剩下的三个是本来就不同的滤波器（共振峰组、梳状、移相），
不在这次"滤波器拉到顶会啸叫"的问题范围内，仍然不画 —— 刻度画错比不画更糟。

## 三十、CHOR：从"一排点"改成"回音壁"（2026-11-21）

erra 的判据是「看起来和交互上都不像 chorus」，要求「回音壁那种空间感 / 很多发声的东西」。
先把"为什么不像"量出来，再改。

### 30.1 改之前的四个数字

出厂默认：`delay_1 1.95 ms`、`delay_2 7.81 ms`、`mod_depth 0.500`、`voices 4`。
`synthesismodules/chorus_module.cpp:117-121` 的公式是

    delay_i = base_i + depth·30ms·(1 + 0.5·sin(φ_i))

所以 `depth 0.5` 时每条线的摆幅是 **15 ms**，而四个 base 只差 2.9 ms：

| 量 | 值 | 后果 |
|---|---|---|
| 四对 base | 1.95 / 2.93 / 3.90 / 4.88 ms | — |
| 四条线的**实时**延迟 | 12.9 / 13.6 / 15.0 / 16.9 ms | 挤在 **110 px** 里（968 宽的视图） |
| 每条线的扫描区间 | 9.45 .. 27.4 ms | 占全宽的 77%，四条几乎完全重叠 |
| 旧的 lane 偏移 | 1.6 px/条 | 四条画在同一条 y 上，读作一条粗线 |

结论：**在 delay 轴上，四个声部永远分不开** —— 调制幅度（15 ms）是声部间隔（2.9 ms）
的五倍。想让画面"有四个东西"，只可能靠**相位**或**环形场**，靠横向铺开是不可能的。

### 30.2 轴：整八度 → 四分之一八度

旧窗口把两端各自向外取整到整八度，`9.45..28.2 ms` 会变成 `8..32`（两个八度），
内容只占 42% 的宽度。改成 `snapOctave()`（1/4 八度，最多浪费 19%）后同一条内容占 **79%**。
两端不再是 2 的幂，所以刻度改成：整八度画线并标数，**两端各标自己的实数值**
（`11 … 19 ms`），靠边的整八度标签让位（26 px / 40 px 保护）。

### 30.3 画的是什么

- **墙**：一条横贯全宽的弧带（两端高、中间窄 14%），竖缝按 `tan` 分布（中间密、两端疏）
  —— 站在圆墙里的透视。上下各有地面/天花板的渐变。
- **源**：一对一条，x = 该对的**实时**延迟（`chorus_delays1..4`，引擎发的是 `1/delay`），
  y = `mod_depth`。
- **环**：每源 3 个，按 LFO 速率出生，半径从 0 长到 `reach` 然后消失；
  `reach = min(0.54·高, 半个扫描条)`，即**环的边正好穿过扫描条两端**。
  右声道比左早 1/4 周期（`chorus_module.cpp:114`），画成下半弧，alpha 减半。
- **实测点**：实心亮点是**唯一被测量**的东西（L 实心 / R 空心 / 中间连线 = 立体声时间差）。

### 30.4 试过又扔掉的

| 试过的 | 为什么扔 |
|---|---|
| 单点透视"盒子"（远墙 + 四条角线） | 墙体只占中段 60%，两端的声源站在屋外；读作"图上画了个矩形" |
| `reach = 1.5·高`（环穿出上下边界） | 全被裁成 C 形，一堆断弧，比小环更乱 |
| 用 `hist_` 画运动拖尾（6 帧实测历史） | 30 Hz 采样下 6 Hz 的 LFO 每帧走 0.2 周期，拖尾变成散点噪声 |
| `kBody` 画墙线 | 浅色皮肤上 kBody 亮度 231、底 237，0.22 alpha 等于没有；改 accent 渐变填充 |

### 30.5 验收

- 拖拽链路：`ERRA_FX_SELFTEST=1` 实测 `depth 0.500 → 0.982`、`delay_1 1.95 → 2.19 ms`。
- 轴：`snapOctave` 后实测窗口 `16.00..53.82`（depth 0.982 时），端标签按实数打印。
- 旁通：环不画（`shown_.on` 门控），只剩条 + 点 + BYPASS 斜纹。
- 窄视图（89×84 卡片）：墙体跳过（`width < 200`），环与条照画，不崩。

### 30.6 还没解决的

1. 默认设置下画面**右侧偏重**：声源在 45%~85%，左边 40% 只有条和两个空心点。
   根因是 30.1 —— 不是轴的问题，是数据本身挤在右半边。
2. 墙的"弧"信息量偏低：浅色皮肤上没法用线，只能靠渐变，远看仍像一条带子。
3. 环是**画出来的**（编码 rate 和 depth），不是测量值；唯一的测量点是那颗亮点。
   这个取舍写在类注释里，避免以后有人把它当波形读。

## 三十一、CHOR：八块石头的环（2026-11-21）

§30 的"回音壁"（弧墙 + 环形场）比"一排点"好，但仍然不直观，erra 要的是
"好几个发声体、能拖距离、有空间感"。这一节是把那件事做成石阵之前，先把**引擎到底有
几个发声体**核准。

### 31.1 一个之前说错的数字：是 8，不是 16

前两轮我按 16 个读头设计，错了。`delay_status_outputs_[i]` 是 `cr::Output`，
`buffer[0]` 是 `poly_float`（左右两个 lane），所以

    4 对 × 2 声道 = 8 个读头

UI 侧对应 `fxview::statusValue`（lane 0）与 `statusValueRight`（lane 1），也就是
`chorus_delays1..4` 各给两个值。**没有第三、第四条 lane**。
`statusValueLane` 能读 0..3 只是接口允许，合唱模块只写了 0 和 1。

### 31.2 八个读头的真实位置

`chorus_module.cpp:104-121`：

    phase = phase_ + pair_offset + (right ? 0.75 : 0)      // pair_offset = i·0.25/n
    base  = lerp (delay_1, mean, i/(n-1))                   // 左
            lerp (delay_2, mean, i/(n-1))                   // 右
    delay = base + mod_depth · 0.03 · (sin(phase)·0.5 + 1)

`pair_offset = i * 0.25 / num_voices`（n=4 时 = i/16），右声道再 +0.75。实测相位：

| 对 | 左相位 | 右相位 |
|---|---|---|
| 0 | 0° | 270° |
| 1 | 22.5° | 292.5° |
| 2 | 45° | 315° |
| 3 | 67.5° | 337.5° |

即**左声道四个读头挤在 67.5° 里，右声道四个挤在另外 67.5° 里，整圈空了一半**。
所以"按相位把石头排一圈"是不可能的——那会把六块石头堆成一堆。**角度只能表示"哪一块"，
不能表示相位**；相位改由珠子在石头上的高度表达（它决定的正是延迟）。

### 31.3 基延迟与环的半径

出厂 `delay_1 = 1.953 ms`、`delay_2 = 7.8125 ms`，`mean = 4.883 ms`：

| 对 | 左基延迟 | 右基延迟 | 跨度 |
|---|---|---|---|
| 0 | 1.953 | 7.813 | 5.86 |
| 1 | 2.930 | 6.836 | 3.91 |
| 2 | 3.906 | 5.859 | 1.95 |
| 3 | 4.883 | 4.883 | 0 |

跨度是减半的（`(d2−d1)(1−t)`），第 4 对两臂重合在均值上。半径按下式映射
（`radiusFor`）：

    r = 0.36 + 0.58 · log2(ms/0.98) / log2(20/0.98)

所以 1 个八度 = 0.1333 个半径单位。**整条 4.35 八度的量程只占 0.58 个半径**，
在 118 px 高的区域里约 100 px —— 这就是"拖一下就到头"的根因（见 31.5）。

### 31.4 尺寸实测

| 量 | 值 |
|---|---|
| 视图 design | 968 × 131（screen 70,272 949×130） |
| 可用区（去掉 13px 表头） | 968 × 118 |
| ry | min(118·0.31, 40) = 36.6 |
| rx | min(968·0.44, 36.6·5.6) = 205 |
| 环宽 | 410 px（左侧，右侧留给滤波曲线） |
| 石头高 | 22 + 24·front，× (0.52 + 0.48·depth)；默认 25…35，depth=1 时 33…46 |
| 石头半宽 | 3.0 + 3.2·front（6…12 px 宽） |
| 珠子高度 | 实测延迟 / 34 ms |

`ry` 不能更大：最高的石头 46 px 加上椭圆的纵深，118 px 只够这么多。想让环更"立体"
只有一条路——视图变高，而带子高度是主题定死的。

### 31.5 拖动灵敏度

径向上 1 px = `1/rayLen · 4.351/0.58` 个八度；`rayLen ≈ 190 px` 时
**1 px ≈ 0.039 八度 ≈ 2.8%**，60 px 就跨越 2.3 个八度。自检实测：
`delay_1 1.95 → 0.98 ms`（60 px 打到底）、`depth 0.500 → 0.946`（40 px）。

这是几何的直接后果，不是调参失误：石头跟着手走，而环只有 100 px 深。
细调用旋钮；这版不再给拖动加阻尼，因为"石头在手指下"比"能微调"更值钱。

### 31.6 试过又扔掉的

| 试过的 | 为什么扔 |
|---|---|
| 按相位排 8 个角度 | 相位只占两段 67.5°，六块会重叠（见 31.2） |
| 16 块石头 | 引擎只有 8 个读头，多出来的 8 块是编的 |
| ry = 53（占满可用高度） | 后排石柱顶穿带子上边界，最高那块被切 |
| 柱顶画一条横线 | 读成"带盖的矩形"，改椭圆盖才有圆柱感 |

### 31.7 遗留

1. **右侧约 300 px 空着**，那是滤波曲线（`cutoff`/`spread`，`buildBand` 已有精确实现）
   的位置，下一步填。
2. 珠子按 34 ms 定标，`depth 1` 时理论上到 45 ms 会被截在柱顶；柱高已按 46 px 留了余量，
   但没在 depth=1 下实测。
3. 8 块石头里 4 块实心 4 块空心（左/右声道）。在 12 px 宽度上这个差别偏弱，
   要不要改成"只给最外一对画实心"未定。

### 31.8 装机（11:51），以及槽位被抢的那三分钟

装的是 `C:/osb` 在 `2308607` 树上 11:21 / 11:24 / 11:28 建出的三目标。四落点 md5：

| 落点 | md5 前 12 位 |
|---|---|
| `D:/errasynth/ErraSynth.exe` | `2853ea5e0e9b` |
| `D:/errasynth/ErraSynth.vst3` | `c00a34e0ae57` |
| `%LOCALAPPDATA%\…\Common\VST3\ErraSynth.vst3\…\ErraSynth.vst3` | `c00a34e0ae57` |
| `D:/errasynth/ErraSynth.dll` | `a1afc1fa4fa3` |

备份后缀 `.bak-1151`；`INSTALLED.json` 另存 `.bak-1150`。

**踩到的事**：先用 `_ws/_install_main.py` 直装，11:51:11 写完（四个 md5 当场全对），
**11:51:15 就被 `ws/fx-g1` 全线覆盖** —— 它把 `INSTALLED.json` 改成
`line: ws/fx-g1 / head 33a6f7e / dirty: true / build_tree D:/osb-ws_fx-g1`，
`took_over_from` 写的是 `main`，即它是"知道槽被 main 占着"还抢的。
`_install_main.py` 不做占用检查，这正是 `sync-build.sh` 头注释里说的那件事
（2026-10-02 坑过 Muse 线）：**它只校验自己刚写的那几个落点，所以两边都会打印"全部对齐"。**

改用 `bash sync-build.sh`（main 树里跑），一次通过：

```
ERRA_OVERWRITE_FOREIGN=1 bash sync-build.sh
  → all destinations match the build output
  → slot 'shared' now holds: main (main @ b153652)
```

它比 `_install_main.py` 多做了三件事：查占用者、带 `Modules/` 四个工厂模块、
带 bundle 里的 `moduleinfo.json`，并且逐条打印 build output vs installed。

**`head` 记账**：`INSTALLED.json` 写 `b153652`（装机那一刻的 main），
而产物建于 `2308607` —— 中间 6 笔全是 `docs/G2_DELAY_STRIP.md`，零源码差异，
所以不重建。`took_over_from` 补回 `755fb21`（这笔脚本写的是 `null`）。

**验收**：用**已装**的 `D:/errasynth/ErraSynth.exe`（脚本 `FXSHOT_EXE` 默认值）抓图，
CHOR 卡片画的是八石头的环，右侧读出 `delay 1 1.95 ms / delay 2 7.81 ms /
channels 5.86 ms apart / ring 4 lines, 8 stones` —— 与 §31.3 的算值一致。

**注意**：`ws/fx-g1` 的 worktree 里还有 `M Source/ui/Visualisers.h`，它在迭代 PHASER
并会再装。共享槽只有一套，谁后装谁占；要两条线同时可见，得给它或我
`ERRA_INSTALL_SLOT=<name>` 分槽（`D:/errasynth-<name>` + `ErraSynth-<name>.vst3`）。

## 三十二、CHOR：把右边那条滤波曲线补上（2026-11-21 12:2x）

§31.7 遗留 1 说的就是这块：环占左侧 45%，右边那 300 px 一直是空的。现在它是
`cutoff`/`spread` 的响应带。

### 32.1 位置与尺寸（实测，不是估的）

轨迹里新加一行 `curve WxH at X,Y`，从**已装视图**读回：

```
design 968x131   curve 214x88 at 743,32   curve dot 865.468, 61.3333
design 89x84     curve none                      ← 网格里的卡片
```

- 曲线盒 **214×88**，右边距 8、上边距 16（`bandPanel()`）。
- 盒内 0 dB 线在 `y = 32 + 88·(24/72) = 61.33` —— 与 `yForDb(0)` 一致，点就落在那里。
- **宽 < 780 就不画**（卡片 89 px 直接 `curve none`）。780 是三者并排的下限：环的
  `0.25 + rx`、150 px 数字块、214 px 曲线；780 时数字块离最外那块石头还有 27 px。
- 数字块 x 改成 `min(0.60·w, 曲线左 - 158)`，所以 968 上它仍在 60%（581 px），
  窄下来才左移，不会压到曲线上。

### 32.2 公式只有一份

`FxBandResponseView::buildBand` 提成 `fxview::bandPath (r, centreNote, spread, window)`，
两处都调它。理由不是整洁：这是一条"改一处、忘另一处"就会得到两张互相矛盾的图的公式
（`gain = 2^((high-low)/12) + 1` 那个增益修过一次）。

- `radius = spread · 8 八度`（`delay.h:35-37`），低角 `centre - r`、高角 `centre + r`。
- 默认 `spread 1.0` ⇒ ±8 八度 ⇒ 曲线**是平的**。那不是没画出来，是"环路全开"的真相，
  也正是 §28 推翻 "LP 262 Hz" 的理由。
- ⚠ 顺带发现：`PedalView::band` 这个枚举值**现在没有任何踏板在用**
  （`pedalSpecs()` 里 DELAY 走 `PedalView::delay`），也就是说 `FxBandResponseView`
  目前是死代码 —— 这张带通图现在**只有 CHOR 在画**。要不要删那个类和枚举值，等 erra 定。

### 32.3 头带少了一样东西

原来 strip 上有个 30 px 的小横条（带中心 + 两边）和它右边的 Hz 字样，现在删了：
曲线取代它，而且曲线用的是整页共用的 20 Hz–20 kHz 对数轴，比那条按音符 8..136
线性映射的横条更对。strip 只剩 feedback（带符号小方块）和右端 rate。

### 32.4 抓手：第 10 个，也是唯一双轴的

`Grab { at, Axes{cutoff, spread} }`，`moveGrab` 里**最先分流**（只有它两个轴都非空），
走 `fxdrag::apply`，并且是拿**曲线盒**算步长、不是整条 968：

- 横：40 px ⇒ `40 × 128/214 = 23.9` 个音符
- 竖：24 px ⇒ `24/88 = 0.273` 个 spread

自检（`ERRA_FX_SELFTEST=1`，走的是真 `moveGrab`）：

```
selftest  delay_1 -9.000 -> -10.000   depth 0.500 -> 0.946
          cutoff 60.00 -> 83.93       spread 1.000 -> 0.727
```

**坑**：自检原来用 `grabs().size() - 1` 抓"中间那根柱子"，加了曲线点之后那个下标指向曲线，
于是 depth 那条自检会静默变成改 cutoff。改成按布局减 1 或 2（`bandPanel` 空不空），
并把曲线点放最后单独测。

### 32.5 抓图：`cap.window()` 会挑到一个 0×0 的窗口

补曲线时截图上全是 `ValueError: cannot write empty image`，报在 `shot.save()`，
离病因三步远。真相是 `cap.window()` 按"面积最大的同名窗口"选，而**启动后头两秒
每个候选都是 0×0** ⇒ 选中的是某个隐藏框架 ⇒ `MoveWindow` 落空 ⇒ 拿一个没有客户区的
窗口去 `PrintWindow`。

修法在 `_ws/_pedal_shot.py::editor_window()`：等一个 client ≥ 600×400 的窗口，
并且**resize 之后再取一次 handle**。同一条命令连跑两次就成 —— 这也是为什么它看起来
是"偶发"。

### 32.6 装机（13:06），以及一次"半套产物"

12:57 erra 说装机，但先看到的是一套**拼出来的产物**：

```
12:54:12  Standalone
12:56:13  VST3
12:58:23  VST        ← 三条命令，三次 ninja，不是一次构建
```

中间还有一个 `ninja -j 8 -C C:/osb ErraSynth_VST` 在跑（pid 31468，12:56:17 起）——
另一条线在共享树里分目标编。这就是 `C:/osb` 会出现"exe 新、dll 旧"的原因：
它按目标各编各的，谁赶上哪个目标就更新哪个。**判据**：三个时间戳不是一次
`_build3.ps1` 出来的（脚本会在 `_ws/_orch.log` 里留 `start` / 三条 `exit=` / `done`）。

做法回到老规矩：等 ninja 清空 → `_ws\_build3.ps1 -BuildTree C:/osb` 自己重跑三目标。

```
start 12:58:41
ErraSynth_Standalone exit=0 elapsed=143.7s
ErraSynth_VST3       exit=0 elapsed=136.2s
ErraSynth_VST        exit=0 elapsed=131.0s
done 13:05:32          errorC=0  errorLNK=0
```

**注意**：源码同为 `d6e7933`，但重编出来的 md5 与 12:54–12:58 那批不同
（`852d2383c6fc` → `0cccd4597b03` 等）。这是构建时间戳进二进制，不是源码差异；
判"是不是同一版"要看 `head`，不要看 md5。

装机走 `bash sync-build.sh`（main 树），`all destinations match the build output`：

| 落点 | md5 前 12 位 |
|---|---|
| `D:/errasynth/ErraSynth.exe` | `0cccd4597b03` |
| `D:/errasynth/ErraSynth.vst3` | `d06bc3224a73` |
| `%LOCALAPPDATA%\…\Common\VST3\ErraSynth.vst3\…\ErraSynth.vst3` | `d06bc3224a73` |
| `D:/errasynth/ErraSynth.dll` | `b66ff9cc7bd0` |

备份 `.bak-1306`（四二进制 + `INSTALLED.json`）。`INSTALLED.json`：`head d6e7933`、
`dirty false`、`build_tree C:/osb`、`installed_at 13:06:11`，`took_over_from` 补回 `ws/fx-g1`
（脚本写 `null`；12:59 那次是 main 自己从 fx-g1 手里拿回来的，13:06 我覆盖的是 main，
但真正被顶掉的外来者是 fx-g1）。

**踩到的一个假警报**：拿 `md5sum <path>` 比对 `%LOCALAPPDATA%` 那条时报 `DIFF`，
两个值一个带前导 `\`（`\d06bc3224a7`）。那是 `md5sum` 对含反斜杠路径加转义前缀，
不是哈希不同。改 `md5sum < file` 复核，两个都是 `d06bc3224a73…`。

**验收**：用已装 `D:/errasynth/ErraSynth.exe` 抓三张（`_ws/shots_g3/inst_*.png`）：

- CHOR 默认：八块石头 + 右侧平线与点，读 `262 Hz / 8.0 oct each way`；
- CHOR 窄带（`spread 0.22`, `cutoff 76`）：圆顶，`659 Hz / 1.8 oct each way`；
- PHAS：紫色扫动带、`R`/`L` 标、端点竖线、`100 / 1k / 10k` 轴。

后一张是顺带的正事：**fx-g1 的 PHAS 与我的 CHOR 落在同一个已装二进制里**，
即 `d6e7933` 这次 merge 是好的。

## 三十三、CHOR：删数字块、环居中、两个下拉搬上图、八旋钮并成 4×2（2026-11-21 13:0x）

erra 的四条，一条一条对：

| 说了什么 | 改了什么 |
|---|---|
| 「这个不需要」（红色框住右侧六行数字） | 整块删掉：`delay 1 / delay 2 / channels / ring / cutoff / band` 六行不再绘制 |
| 「我拉抽屉的时候左侧显示不全了」 | `ringFor` 的锚点改为夹紧（见 33.2），抽屉展开时环完整 |
| 「这两个挪到图的左上角，做成那种下拉的」 | `sync` / `tempo` 从抽屉的格子里搬成图上两个 chip（33.1） |
| 「旋钮并到空的位置」 | 八个旋钮一封，4 列 × 2 行，零空格；抽屉 470 → 300（33.3） |

### 33.1 两个 chip：实测盒子

`fxview::ChipRow`（FLAN 那份共享的，不是第三份拷贝）+ `drawChipCaret`。轨迹实测：

```
chorchips  row 93.1  [chorus_sync 'TEMPO'] 6 5 51.7 14
                     [chorus_tempo '4/1'] 62.7 5 30.3 14
```

- 起点 x=6（视图内），两个 chip 共 **93.1px**，高 14；`kHeadH` 从 13 提到 **18**，
  否则 11.5px 的字在 11px 的板里会被自己的边切掉。
- **FREE 时第二个 chip 变成读数**（无底板、不可点）：`FREE ▾` + `2.00 s`
  （`chorus_frequency = -1` ⇒ 0.5 Hz）。这是 FLAN 的规则，chorus 照抄：
  秒模式下没有分音符，那里的数字是频率。
- 自检（`ERRA_FX_SELFTEST=1`，走真 `openList`/`applyChoice`）：

```
chorchips  selftest 2 live, 2 hit  pick-in-free sync 1 -> 0 -> 1
```

两个控制 chip 都为自己的中心命中；**强制写 0 后读回 0**（证明写进去了），
再挑一个分音符 ⇒ sync 回到 1（TEMPO）。第一次写这行时只打印 `1 -> 1`，
在本来就是 TEMPO 的槽上什么都证明不了 —— 中间那次读回就是补的这个洞。

### 33.2 裁切的根因：锚点和半径各自算

旧代码 `cx = 0.25w`（>420 时）而 `rx = 0.44w`，两者只在 w ≳ 560 时相容。
抽屉展开把视口从 968 压到 **668**，那里 `0.25w - 0.44w = -0.19w` ⇒ 环左缘跑到
视图外 127px，外侧石头被切。现在先按宽度夹 `rx`（`≤ w/2 - 16`），再把
`cx` 夹进 `[x + rx + 16, right - rx - 16]`。16 是这层地板上最宽的墨：
最近那块石头的影子 `1.9 × hw(6.2) ≈ 12` 加上 1px 描边。

### 33.3 环居中，以及抽屉为什么能瘦 170px

删掉六行数字后，中间留下 315px 空洞（968 上环止于 428、曲线始于 743）。
改成**在曲线之外那块地方居中**：`cx = (area.left + curveLeft) / 2`，仍是夹紧的。

`scene()` 现在一次算完三件事（环的大小、曲线放不放得下、环站在哪），
`ringFor` 与 `bandPanel` 只是它的两个出口 —— 分开算就会重演 780 那个门限的错。
曲线的门槛也从"宽度 ≥ 780"改成算术：`2·rx + 2·16 + curveW + 12 ≤ w`。

实测（轨迹里的新字段 `ring cx+-rx x ry in left..right`）：

| 视口 | 环 | 曲线 | 左留白 / 环–曲线 / 右留白 |
|---|---|---|---|
| 968（抽屉关） | 367±185（182..552） | 214×83 at 743 | 179 / 191 / 8 |
| 668（抽屉开） | 218±185（33..403） | 211×83 at 445 | 30 / 42 / 9 |
| 89（链上小卡） | 44±25 | none | — |

**668 那张是这次最直接的收获**：以前曲线在 <780 就整块消失，现在抽屉开着也在 ——
而抽屉里那两个旋钮（cutoff / spread）正是曲线画的那两个参数。

抽屉的格子实测：

```
drawercells placed 8 of 8 drawer 734 0 300 131
  [0]734 0  [1]734 67  [2]810 0  [3]810 67  [4]886 0  [5]886 67  [6]962 0  [7]962 67
```

四列 × 两行、**8 格占满、零空格**，抽屉 **300** 宽（换掉 3/2/2/3 的六列 470）。
行读法是 FREQ/DELAY 1/FEEDBACK/VOICES 与 SPREAD/DELAY 2/CUTOFF/DEPTH ——
四列里三列是引擎真有的对（两条臂、反馈与截止、声部数与深度），
第四列是那两个没有搭档的（`frequency` 与 `spread`）。抽屉**按列填充**，
所以这个列表就是两行交错写出来的，顺序不能随手改。

### 33.4 顺手补的两件

- `fxpedals::claimedParams()` 里补了 `chorus_sync` / `chorus_tempo`：chip 不在 Layout
  里，不登记就会在 SETTINGS 的 MORE 里长出一个重复旋钮。DELAY 的五个同类参数
  自打搬上图就没登记，代码里写明了这次不动它（要动得给 `PedalSpec` 加一张 chip 表）。
- `trace` 里加了 `ring cx+-rx x ry in left..right`：这次两个问题（左缘裁切、
  环压到曲线）都是眼睛看出来的，而两者都只是一次减法。以后让探针判。

### 33.5 遗留

- `FREQ` 旋钮在 TEMPO 模式下是死的（`createTempoSyncSwitch` 只读 `chorus_tempo`），
  这次没动 —— 它和 chip 现在摆在一起，反而更显眼。要不要在 TEMPO 时把它压暗，等 erra 定。
- 抽屉里已无分组缝（一个组：八格一封，四组时代的竖线没有了）。

### 33.6 装机（§33 版）

构建与提交前后脚的顺序这次是可证的，值得记下判据：

```
main head     5290da0  提交 13:38:14
_build3.ps1   start 13:38:20   ≤ 构建比提交晚 6 秒 ⇒ 产物就是这一笔
              ErraSynth_Standalone exit=0 elapsed=126.2s
              ErraSynth_VST3     exit=0 elapsed=134.2s
              ErraSynth_VST      exit=0 elapsed=127.4s
              done 13:44:48
              errorC=0 errorLNK=0 (三目标都是)
```

产物的 mtime 落在 13:40:26 / 13:42:39 / 13:44:47，与上表逐条吻合 ——
这就是 §32.6 说的"成套"判据：**不看 mtime 是否接近，看编排日志里是不是同一次
start…done**。三者各差两分钟是 Standalone→VST3→VST 的串行构建，不是半套。

装机走 `sync-build.sh`（main 树里跑，`ERRA_OVERWRITE_FOREIGN=1`）：

| 落点 | md5 |
|---|---|
| `D:/errasynth/ErraSynth.vst3` | `0705ce8ae8a5` |
| `D:/errasynth/ErraSynth.dll` | `0f3b30b6132a` |
| `D:/errasynth/ErraSynth.exe` | `025f94e4c4c9` |
| …`/Common/VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3` | `0705ce8ae8a5` |
| …/Contents/Resources/moduleinfo.json | `a5ea3741a006` |

备份 `D:/errasynth-archive/installed-backups/20261121-134540`（8 个文件 + 两个 Modules 树）。
`INSTALLED.json`：`head 5290da0`、`dirty false`、`took_over_from null`
—— 占位者本来就是 main@`d6e7933`，同线替换不算抢槽。

**这批不只带 CHOR**：main 在 §33 之后又进了 fx-g1 的两笔（`1f369d1` PHAS 滚轮
调 offset/blend），产物从 `5290da0` 出，所以 PHAS 的改动一起装上了。
装机时如果不看 `main head`，很容易把它误当成"只有 CHOR 变了一点点"。

### 33.7 抽屉抓图：`ERRA_FX_DRAWER=1` 不展开，`=2` 才展开

两条都试了，结果分开：

| 取值 | 结果 |
|---|---|
| `1`（构造时 `drawerOpen_ = true`） | **没展开**，带宽仍是 968，右侧只有 `>` 把手 |
| `2`（2500ms 后调 `setDrawerOpen(true)`） | 正常展开：右侧 4×2 八格，曲线被压到 211 宽 |

差别在构造函数只给成员赋值、`tab_.setOpen()`，走的是 `setDrawerOpen()` 之外的旁路，
少了两件事：`updateTabHint()` 和显式 `resized()`。产品路径（点 tab）永远走
`setDrawerOpen()`，所以这不是用户会遇到的 bug —— 但**下次要拍抽屉，用 `=2`**，
`=1` 拍出来的是一张"看起来没开"的图，而且它和真没开的图一模一样。

顺带一条：`=1` 那次曲线画成了上升斜线、`=2` 那次是平线，两次都没有 `--set` 同一个
`spread` —— exe 会恢复上次 state，抓图比对参数前先显式 `--set chorus_spread=…`，
否则"两张图不一样"可能只是上次运行留下的值。

## §34 TEMPO 下压暗 FREQ，以及 FxBandResponseView 确实是死代码

### 34.1 判据：`PedalView::band` 没有任何 pedal 使用

不是"看起来没人用"。`FxBandResponseView` 的唯一构造点在
`FxDetail::buildView` 的 `case PedalView::band:` 里，而 `pedalSpecs()` 十条
spec 的 `view` 字段里 **没有一条是 `band`**：

| pedal | view |
|---|---|
| CHOR | `chorus`（FxChorusView） |
| DELAY | `delay`（FxDelayView） |
| FLAN | `comb`（FxCombView） |

`band` 是两条线搬走之后留下的枚举值：DELAY 换了时间线（§30）、CHOR 换了石阵
（§31-33），但枚举项和 switch 分支都还在。⇒ case 不可达 ⇒ 类永远不被实例化。
判据是"构造点是否可达"，不是"grep 到几次"。

删掉的东西：`FxBandResponseView` 整个类连同它上面的注释（`Visualisers.h` 212 行）、
枚举项 `band`、switch 分支，以及三处仍指向它的注释。

**留下的**：`fxview::bandPath`（`Visualisers.h:11309`）—— 那是 CHOR 曲线和
（曾经的）DELAY 共用的唯一一份公式，注释里带 `radius = spread * 8 octaves`、
`gain` 与 `response` 的推导，删了就会让"公式只有一处"这件事失效。它上面的
"Two pictures read this shape now: DELAY's own band view, and CHOR's" 是 §30
之前的说法，已改成只提 CHOR。

顺带修的三处注释：`PanelLayouts.h` 里把 FILTER 页的图当成了 `FxBandResponseView`
（那页画的是 `FilterResponseView`，本来就写错了）；两处 drag 注释改成"the chorus's
band curve"。

### 34.2 顺手修了并发线带进 main 的两个 `}`

`f2494ab`（fx-g2 的 FLAN 走廊）把 `FxCombView` 的一段收尾写成 5 个连续 `}`，
而原本是 3 个：

```
                }
            }
        }            ← 到这里函数已经结束
            }        ← 多
        }            ← 多

        int chipAt (...)
```

MSVC 报的是 `Visualisers.h(21431): fatal error C1003: 括号不匹配超过 100 层`，
读起来像类结构崩了，其实就是多两个闭括号。判据是"与 b3ec803 的同位置比对"：
上一版 3 个收尾、这一版 5 个，多的那两个缩进还各自不同（12 / 8），不是刻意的分层。

**这不是本线的改动**，但 main 上不修谁都编不过，所以就地删掉那两个孤立的 `}`，
在提交信息里写明。

### 34.3 TEMPO 压暗：机制本来就有，只是没接到这张图上

`osui::controlIsDead`（`ControlCells.h:476`）早就有一条规则：

```cpp
{ "frequency", "sync", 0b11110u },   // live only on Seconds
```

driver 由"把参数的最后一个词换成 `sync`"算出来，`deadWhen` 是一位一值：
bit1/2/3 置位 ⇒ `chorus_sync` 为 1/2/3 时这格是死的。而 chorus 的 sync 正好是
`0 Seconds / 1 Tempo / 2 Tempo Dotted / 3 Tempo Triplets`（`SerumTables.h:1327`，
默认 **1**）⇒ 出厂状态下 FREQ 就是死的，这正是它看起来"转了没用"的原因。

`controlIsDead` 当时只接在 `ModuleTrain` 和 `ParamPanel` 上，**FX 抽屉从没调过**。
这次把它接进 `FxDetail`：加 `proc_` 引用、`DetailCell::dead`、`applyDeadAlpha()`，
在 `applyGates()` 末尾调用，并在 `syncGates()` 里每 tick 比较一次（翻 chip 不改值
也不改 gate，只有"哪个旋钮被读"变了）。

语义沿用 ParamPanel 的说法：**压暗不是禁用**。旋钮照转、照收调制、照写值，
chip 切回 Seconds 立刻恢复全亮 —— 只是撤回"这个数字有意义"的声明。

### 34.4 坑：`cells_` 是 `all_` 的拷贝

第一版把 `dead` 存在 `cells_` 上（`applyGates` 里 `cells_.push_back (c)` 的拷贝），
`syncGates` 比较的却是 `all_` 里的原件 ⇒ 原件的 `dead` 永远是 false。
后果是不对称的：

| 切换 | `controlIsDead` | `all_.dead` | 判定 |
|---|---|---|---|
| Seconds → Tempo | true | false | 不等 ⇒ 检测到，压暗 |
| Tempo → Seconds | false | false | 相等 ⇒ **检测不到**，一直是暗的 |

实测就是这样：`sync` 从 1 改到 2 有 trace，从 2 改回 0 没有。`applyDeadAlpha`
改成遍历 `all_` 之后两边才对齐。

### 34.5 实测数字

探针（`ERRA_SYNTH_TRACE_DRAG=1`，日志在 `%APPDATA%\ErraSynth\drag_trace_<pid>.log`）：

```
detaildead  CHOR  cells 8  chorus_frequency=live(chorus_sync 0.00 mask 30)  …
detaildead  CHOR  cells 8  chorus_frequency=DEAD(chorus_sync 2.00 mask 30)  …
```

只有 2 行 —— 状态真变化时才打印，`applyGates` 不再每 tick 空转。

像素判据（同一张图里拿同列的 SPREAD 当对照，`S = 1560/1080` 的缩放先乘回去）：

| 截图 | FREQ 暗部 2% | SPREAD 暗部 2% |
|---|---|---|
| `chor34c_tempo.png`（TEMPO / 4/1） | **166.7** | 96.4 |
| `chor34c_free.png`（FREE / 8.00 s） | **99.4** | 96.4 |

对照组的 96.4 两张完全一致 ⇒ 差异只来自 FREQ 那一格的 alpha；166.7 对 96.4 是
0.5 alpha 混到浅底上的量级（FREE 时 99.4 与对照差 3，是旋钮自身颜色略有不同）。

**教训**：第一版采样算出两张图"完全相同"，是因为我按屏幕显示尺寸（1080 宽）取了
坐标，而 PNG 是 1560 宽 —— 差 1.44 倍，框落在了左边的琴键上。抓图比对先确认
`Image.size` 与肉眼坐标的倍率。

## §35 F.FX 曲线上的滚轮：一格 = blend 的 2%

### 35.1 为什么是 blend

原先这颗点和别处一样，滚轮调的是**纵向轴**（`resonance`），一档 0.02。那是有理由的：
共振只把峰抬高约 22px（125px 的图里），纵向拖拽天然粗，滚轮是唯一的细调。

但 F.FX 的 blend 是**形态轴**（Serum 的 VAR）：改它，曲线**形状**变，而不是曲线上某个点变。
而这台踏板整张脸就是那条曲线 ⇒ 滚轮落在形状上，比落在高度上更对。共振仍可拖拽，
角上的 rail 照样一格一格地指示它。

FILTER 页的合并列没有 blend，`wheelParam` 传空 ⇒ 仍然调 resonance，行为不变。

### 35.2 命中区域：12px → 整张图

基类的滚轮要和抓手共用一个命中测试（`grabAt`，12px 半径）。这张图**只有一个点**，
12px 圆占整张脸 1.2%，其余 98.8% 看起来一样可编辑却什么都不响应 —— 这正是
`grabsAnywhere()` 为拖拽解决过的问题。滚轮沿用同一个理由：图内任意位置都算命中。

实测（`_ws/_ffx_wheel.py`，真鼠标注入）：

```
real wheel: sent 5, filterwheel lines 5
    ('filter_fx_blend', '0.0400')   ← 0.00 起，每格 +0.04
    ('filter_fx_blend', '0.0800')
    ('filter_fx_blend', '0.1200')
    ('filter_fx_blend', '0.1600')
    ('filter_fx_blend', '0.2000')
blend 0.0000 -> 0.2000   reso 0.5000 -> 0.5000
```

### 35.3 坑：`nudge` 加的是绝对值，不是范围的百分比

第一版写 `nudge (…, 0.02f * steps)`，自检报 `0.0000 -> 0.0200`。
`0.02` 对 `resonance`（0..1）是 2%，对 `filter_fx_blend`（0..2）只有 1%。
改成按参数自身范围算：

```cpp
float notchFor (const std::string& name) const
{ return kNotch * fxview::rangeOf (prefix_ + name); }   // kNotch = 0.02
```

复测 `0.0000 -> 0.0400`，与 blend 的 0..2 一致。

### 35.4 自检：`filterwheelcheck`

滚轮只在指针位于图上时响应，测试要瞄准就得移动桌面光标，而这不是这版该对使用者做的事。
所以视图里放了一次性自检（与 chips 的 `selftest_` 同款）：第一次拿到 handle 时调
**同一个** `wheelGrab(0, 1)`，把值写回，并输出

```
filterwheelcheck filter_fx_blend  0.0000 -> 0.0400  step 0.0400  moved 1
```

`wheelChecking_` 让它自己那行 `filterwheel` 写成 `filterwheelcheck-notch`，
这样统计"真滚轮"的探针不会把排练算进去。

★ 自检必须放在 `syncFromEngine` 的 **early return 之前**：设置没变的那一 tick 会直接
return，而那是第一次之后的每一个 tick —— 放后面只在别的什么碰巧变化时才跑（实测漏跑）。

### 35.5 放弃的一条路：alt + 滚轮调共振

本来给共振留了 `alt` 修饰键。实测**按住任何修饰键时滚轮完全不产生 trace 行**
（用 ctrl 做对照，同样 0 行），无法验证的第二个手势比没有更糟，删掉。

### 35.6 抓图测试的两个坐标坑

- trace 里 `detail ... view` 的矩形**不能**和 `detail screen` 相加当桌面坐标：
  实测报出 `view 46 0 968 131` 落在 `detail screen 777x99` 里，组合出来的点离截图上
  能看见的那个点差约 300px。
- 判断"图在哪"靠截图：`ffx_wheel.png` 里曲线带在客户区 y≈440–606，dot 在 (614, 498)。
  按客户区 50%/46.5% 瞄准可稳定命中；按 trace 算出来的点会落在踏板卡片上，
  单击还会**改选中**、让 band 重排——表现为"坐标对了却还是滚不动"。
- 真滚轮要窗口前台（`SetForegroundWindow` 对测试进程常被拒；先 `ShowWindow(SW_RESTORE)`
  + ALT 轻拍 + `AttachThreadInput` 三连可拿到）。前台为 false 时同一坐标、同一代码，
  trace 一行都没有。

### 35.7 探针格式

```
filterwheel        filter_fx_blend = 0.0800  notch 0.0400      ← 一次真滚轮
filterwheelcheck-notch filter_fx_blend = 0.0400  notch 0.0400  ← 自检那一格
filterwheelcheck   filter_fx_blend  0.0000 -> 0.0400  step 0.0400  moved 1
```

## §36 CHOR：cutoff 挪到 spread 头上、曲线变宽并带频谱、中心点滚轮调 voices

erra 2026-11-21 的四条，一条一条对：

| 说了什么 | 改了什么 |
|---|---|
| 「这两个标红框的应该在同一竖列」→ 追问后：「cutoff 和 spread 上面的旋钮换个位置，希望这俩在竖直方向挨着」 | `chorusLayout` 里 `cutoff` 与 `frequency` 互换：第 1 列变成 CUTOFF/SPREAD，`frequency` 落到 FEEDBACK 下面（36.1） |
| 「曲线那边能不能有波形显示（之前 eq、filter 都做过的那种）」 | 曲线盒里叠 `fxview::SpectrumScope`，主总线 FFT（36.2） |
| 「抽屉不展开时空的地方太大，给一部分给曲线」 | 曲线宽度 214 → 0.34·带宽（968 时 327），多出来的宽度全给曲线（36.3） |
| 「voices 挺重要，希望加图形交互；中心圆点滚轮控制 voices」 | 立柱顶上四个 pip = voices，横向拖 10px 一个、滚轮一格一个（36.4） |

### 36.1 旋钮：一列必须是**一对**

抽屉按列填充（`drawercells` 实测 4×2、8 格零空格），所以 8 个参数 = 4 列 × 2 行，
**每列天然是一对**。改前是

```
FREQ / SPREAD     DELAY 1 / DELAY 2     FEEDBACK / CUTOFF     VOICES / DEPTH
```

`cutoff` 与 `spread` 是同一个带（中心 + 宽度，图上就是那一条曲线），却隔着一列
DELAY 2。交换 `cutoff` 与 `frequency` 之后：

```
CUTOFF / SPREAD   DELAY 1 / DELAY 2     FEEDBACK / FREQ       VOICES / DEPTH
```

`frequency` 是这里唯一**没有搭档**的数（LFO 速率），所以它是唯一该让位的那个。
代价写在明处：FREQ 从左上角（抽屉最显眼的位置）挪到 FEEDBACK 下面；TEMPO 下压暗
的规则不受影响（按参数名，不按格子）。

### 36.2 频谱：一条曲线盒里的第三份 FFT

`fxview::SpectrumScope` 的第三个 caller（EQ、F.FX 之后）。位置在底板之后、网格之前，
所以曲线与 0dB 线仍然读在最上面。三个决定：

- `live = isShowing() && panel.width >= kMinWidth(200)`：链上小卡（89px）与"放不下曲线"
  的窄带都报 false，不去花一次 8192 点变换。踏板 on/off **不进**这个条件——bypass 时
  正是要看信号的时候（EQ 的同一条理由）。
- **minPitch 2.6**：327px 上 256 列是 1.3px 一列，一列只够一个 FFT bin，画出来是一排
  一像素的刺（实测，和弦 C3/G3/C4）。按延迟条的先例传 2.6，取每组最响的那个。
- **outline=false**：这条曲线本身是 1.2px 的平滑线，128 根带轮廓的柱子在其背后读起来
  像第二条更毛的曲线；关掉之后是纯填充，才回到"背景波形"的位置。PHAS 是同一个取舍。

### 36.3 空白：给曲线，不给环

§33.3 把环居中在"曲线之外那块地"里，968 上得到 `左 179 / 环–曲线 191 / 右 8`。
环已经吃不下更多（`rx` 卡在 5.6:1），那 191px 只能给曲线：

| 视口 | 环 | 曲线 | 左 / 环–曲线 / 右 |
|---|---|---|---|
| 968（抽屉关）改前 | 367±185（182..552） | 214×83 at 743 | 179 / 191 / 8 |
| 968 改后 | **310±185（125..495）** | **327×83 at 629** | **125 / 134 / 12** |
| 668（抽屉开）改前 | 218±185（33..403） | 211×83 at 445 | 33 / 42 / 9 |
| 668 改后 | **211±185（26..396）** | **225×83 at 431** | **26 / 35 / 12** |

曲线从"右边一条小条"变成与环同量级的一块，左侧留白从 179 降到 125。上限 340 是防
"宽屏变成一张曲线旁边挂个环"，下限仍是 130。

### 36.4 voices：pip + 横向拖 + 滚轮，都在中心立柱上

`chorus_voices` 是 1..4 的**计数**，原来只能靠旋钮改；图上只有"石头数量"这一个被动
表示（一块石头 = 一个声道的一次读取，`stones = voices × 2`）。现在立柱是三合一的：

| 手势 | 写什么 |
|---|---|
| 上下拖 | `mod_depth`（原有，高度 = 摆动幅度） |
| 左右拖（10px/声部） | `chorus_voices`，取整后写入 |
| 滚轮（一格/声部） | 同上 |
| 石头上的滚轮 | 仍是 `frequency`（速率） |

- **pip**：立柱顶端 `kMaxVoices` 个 3.4×2.4 短横，实心 = 已用。4 个一共 20.2px 宽，
  落在 dot 自身 12px 命中半径内，所以"滚轮"和"拖"打的是同一个记号。
- **必须取整**：写 2.4 给 `setControlValue` 也能被引擎读成 2，但控制里留着 2.4，
  旋钮/环/trace 三处会各自说话。`stepVoices` 先 `roundToInt` 再 `jlimit(min,max)`。
- **`voiceAccum_`**：慢手一次只动 3px 也要能到下一个声部，余数留在成员里，按下的
  那一下（`mouseDown`）清零，免得上一拖的余数算到下一拖。

自检（`ERRA_FX_SELFTEST=1`，走真 `wheelGrab`/`moveGrab`）：

```
selftest  voices 1 wheel -> 2 drag -> 4  rate -3.000 -> -3.080 (stone)
```

⚠ **坑**：自检里不能沿用上面算好的 `post` 下标。把声部数从 4 降到 1 会重建抓取表
（8 块石头变 2 块），那个下标此刻指向石头或越界 ⇒ 读出来是"wheel stays 1"，
看着像滚轮坏了。改成按"唯一一个 down 轴"去找（`postIndex()`），第二次跑就对了。

顺带：`handleTip` 补上"wheel for voices, drag sideways for the count" / "wheel for rate"，
`setIdleTip` 的可编辑版本也提到立柱的两个手势。

### 36.5 抓图脚本补了 `--note`

频谱在静音时是空的，而"空背景"与"坏掉的背景"在截图上长得一样。`_ws/_pedal_shot.py`
加了可重复的 `--note 48 --note 55 --note 60`（`ControlServer_Note.cpp:83` 的 `note on`），
按下之后等 `--wait` 再抓。三张验收图都是这样拍的：
`_ws/shots_g3/chk_spec4.png`（默认）、`chk_open2.png`（抽屉开）、`chk_v2.png`
（voices=2 + cutoff 72 + spread 0.45：4 块石头、2 实 2 空 pip、窄带圆顶）。

## §37 CHOR：曲线盒的头部搬进盒子、两个数值可拖；小卡改成环＋点

erra 2026-11-21 晚的两条，选的是「头部 A + 缩略图乙 + TEMPO 下变灰」：

| 说了什么 | 改了什么 |
|---|---|
| 「这几个位置显示不明显，感觉位置也不是很舒服」 | `feedback filter` 与 `+0.40 / 0.12 Hz` 从两条不同基线（18px 头条 + 框外 13px）合并成框内一条 15px 的标题带（37.1） |
| 「希望上面那两个参数也可以从数值那里调」 | 两个数值变成可交互的底板：上下拖 120px 走完全范围，滚轮一格 2.5%（37.2） |
| 「TEMPO 下那个 0.12 Hz」→ 选 ① | `frequency` 死时变灰 0.45、无底板、不接管手势（37.3） |
| 「缩略图感觉有点难看」→ 选乙 | 卡片尺寸下不再画石头，改成一个环 + 每个声部一个点（37.4） |
| 「曲线其实上方有空间，用上方而不是压曲线」 | 标题带不从曲线里扣：盒子**向上长** 15px 进 `scene` 本来就留空的那条 shelf（37.1 的★） |

### 37.1 头部：一条线，全部在框里，**不占曲线**

改前三处各站一条基线：`+0.40 / 0.12 Hz` 在带区头条（18px 高）、`feedback filter` 单独悬在框上方 13px、画框在更下一层。改后：

```
box  = panel 向上长 15px            (y = panel.y - kCurveHeadH)
head = box 的顶部 15px              caption 左 / 两块底板右
panel= 原样                         曲线、网格、频谱、点全不动
```

★ 第一版是把 `panel` 裁掉 15px 给标题带让位（"头部A" 的字面做法），被 erra 当场否掉：
「曲线其实上方有空间，你可以把上方那个空间用上，而不是在那里压这个曲线的空间」。
`scene()` 里 `panel.y = area.y + 16` 本来就留了 16px 空 shelf，盒子向上长进去正好填满，
**曲线高度一个像素没少**。实测（668 开抽屉）：改前 `curve 225x83 at 431,37`，改后同值。

| 元素 | 值 |
|---|---|
| 标题带高 | 15（`kCurveHeadH`），占 `panel.y-15 .. panel.y` |
| caption | `labelFont(10)`，`kBody` alpha 0.82（原 9.5 / 0.50） |
| 底板 | feedback 44×15、rate 42×15，右对齐、距框右 5px，accent 0.08 底 + 0.28 头像框 |
| 分隔线 | 标题带下沿 0.14 alpha（框自身底板只有 0.035，撑不起一条边界） |

`stripeFor(area)` 是绘制与命中**共用的唯一来源**：底板画在哪，手就能按在哪。这条在
`bandPanel` 的 780 和 `cells_` 拷贝上各栽过一次，不再靠两处算术对齐。

### 37.2 两个手势：上下拖 + 滚轮

| 手势 | 写什么 | 量 |
|---|---|---|
| 上下拖 | `chorus_feedback` / `chorus_frequency` | 120px = 参数的整个范围（`rangeOf`），向上变大 |
| 滚轮 | 同上 | 一格 = 范围的 2.5% |

- **不用 `grabbed_`**：底板的拖动有自己的 `headDrag_` 与起点值 `headFrom_`，因为基类
  会把拖动映射到"当前抓住的那个点"上（`grabbed_` 为 -1 时直接 return，正好不冲突）。
- **写入前算差值**：每帧都按 `want - now` 写，而不是累加增量 —— 手停住时不会因为
  累计误差慢慢漂。
- 底板命中优先于图片：`mouseDown` 先 chip、再底板、最后才 `EngineView::mouseDown`。

自检（`ERRA_FX_SELFTEST=1`，走真 `dragCurveHead` / `wheelCurveHead`）：

```
selftest  stripe fb 0.400 -> 0.590  rate -3.000 -> -2.775  sync 1 back
```

`0.590-0.400 = 0.190` = 12px × 1.9/120 ✓；`-2.775 + 3.000 = 0.225` = 9 × 2.5% ✓。

### 37.3 TEMPO：变灰，不收手势

`rateDead()` 直接问 `osui::controlIsDead(proc_, "chorus_frequency")` —— 和压暗 FREQ 旋钮
是同一条规则（`{ "frequency", "sync", 0b11110 }`），不是另写一份判断。命中时：

- 读数 alpha 0.45（与 FREQ 旋钮的 dead 值同档），**不画底板**（底板是手势的承诺）；
- `mouseDown` / `mouseWheelMove` 都不接管，事件继续下传；
- 指针不变成上下箭头。

自检里为了测到 FREE 那一支，临时 `setControlValue(sync, 0)`、跑完再写回（和
`chorchips` 的"在 FREE 下选一个 division"同一个套路）——否则这条自检永远只覆盖
TEMPO 那个什么都不做的分支。

### 37.4 小卡：环 + 点

`buildStones` 的 `h = 22..46`、`hw = 3..6.2` 是**绝对像素**，不随视图缩放：抽屉里
环 185×33 时比例正好，卡片里环只有 25×18 时 8 块 46px 的石头就叠成一团。

卡片尺寸（`labels == false`）改画：地板椭圆 + 内圈 + **每个声部一个点**
（`r = 2.2 + 1.6·front`，近处大、远处小）+ 中心 4px 圆点。石头与立柱在这个尺寸下
不生成（`stones = labels ? buildStones(k) : {}`），所以那些阴影、珠子、pip 也一并消失。

一个声部两个声道在 ±11°，卡片上取它们的中点角、半径取两声道均值 —— 一块点代表
"一条延迟线"，这正是 `stones = voices × 2` 想说的关系，只是不需要画两遍。

### 37.5 两个坑

- **点的位置必须跟着盒子走**：第一版把 `panel` 裁掉 15px 时，`rebuildGrabs` 里的
  面板也得裁，否则曲线上的圆点浮到曲线上方 15px。改成"盒子向上长"之后两处都回到
  `bandPanel(area)`，`curve dot 545.16, 64.6667` 与曲线同高。
- **`mouseMove` 的光标要写全四支**：只在"进入底板"时设 `UpDownResizeCursor` 的话，
  离开底板时没人把它改回去（`hoverAt` 在 `hover_` 没变时提前 return），光标会粘住。
  现在按 板 > 芯片 > 抓取点 > 普通 四支分别设。

## §38 小卡居中；曲线盒向上长进 chips 那一行

erra 2026-11-21 晚的两条，第 2 条给了四个选项，选的是「盒子往上长，吃到那 19px」：

| 说了什么 | 改了什么 |
|---|---|
| 「这个图看起来好像不是很居中？能不能更居中」 | 小卡的环从"贴底"改成画布中心（38.1） |
| 「看上去上面还空了一部分？能不能到上面去」 | `stripeFor` 加 `ceil`：盒子顶 22 → 4，plot 83 → 101（38.2） |

### 38.1 小卡：贴底是大图的规则，不是卡片的

环的 `cy` 原本统一 `area.bottom - ry - 3`。大图里这是对的——石头站在"地板"上向上长，
地皮靠底才给石头留出上方空间。卡片里没有石头（§37.4 只画环 + 点），椭圆**就是**全部
画面，于是它在 89×84 的卡里中心落在 42.5，而画布中心是 33：**低 9.5px**（截图实测）。

而且卡片根本不画 chips 行，`area` 顶上那 18px 是纯死区。两件事一起改：

- `ringArea(full)`：卡片模式下把 area 整体**下移**到画布中线（高度不变，所以环的大小
  一个像素没动，只有锚点变）；
- `scene(area, card)`：`cy = card ? area.getCentreY() : area.getBottom() - ry - 3`；
- `cardMode()`（`plot_.getWidth() <= 200`）四处共用：paint / hit / drag / probe。

实测：`ring 44+-25x18`，cy = 42 = 画布 3..81 的中心；椭圆落在 196..254，绘图区 166..282
（上 30 / 下 28）。

### 38.2 曲线盒：往上长进 chips 那一行

`scene()` 的 panel 一直是 `area.y + 16`（那条 shelf），`stripeFor` 再往上取 15px 给标题
行。但那之上还有 18px 的 chips 行，左边只放「TEMPO | 4/1」，右边整块空着——这就是截图
里"上面还空了一部分"。

`stripeFor(area, ceil)` 现在接受"最高能站到哪"（`plot_.y + 1`，视图自己的上沿，不许越
界），并且**plot 是盒子扣掉标题行剩下的部分**，所以盒子长高的同时曲线也长高：

| | 改前 | 改后 |
|---|---|---|
| 盒顶（668 开抽屉） | 22 | **4** |
| panel | `225x83 at 431,37` | `225x101 at 431,19` |
| panel（968 关抽屉） | `327x83 at 629,37` | `327x101 at 629,19` |

★ 四处必须一起改，否则"画出来的盒子"和"手按的盒子"会错开 18px：`mouseDown` /
`mouseWheelMove` / `mouseMove` 的底板命中、`rebuildGrabs` 的曲线圆点、`moveGrab` 的
`fxdrag::apply`。现在全部走成员函数 `stripe()`（唯一来源），`stripeFor` 只被它调用——
这一条是 §37 里 `stripeFor` 那条规则的延伸，只是这回它自己也会动。

自检不变（映射没变，只换了矩形）：

```
selftest  stripe fb 0.400 -> 0.590  rate -3.000 -> -2.775  sync 1 back
selftest  voices 1 wheel -> 2 drag -> 4  rate -3.000 -> -3.080 (stone)
```

★ 没动 dB 窗口：0dB 在盒内的**相对**位置仍是 +24…−48 的 33%，所以 EQ / F.FX 那两张图
的窗口一致性不受影响。改的是盒子本身（变高、上沿齐带区）。

## §39 装机（§37/§38 版）：构建比装机早了 6 分钟，main 在这中间又长了两笔

### 39.1 构建

主树的编排日志 `main/_ws/_orch.log`：

```
main head     a0b147d   提交 19:48:11（= 6a8beea 的 merge）
_build3.ps1   start 19:56:49
              ErraSynth_Standalone exit=0 elapsed=155.9s
              ErraSynth_VST3     exit=0 elapsed=158.3s
              ErraSynth_VST      exit=0 elapsed=139.5s
              done 20:04:23
              errorC=0 errorLNK=0 (三目标都是)
```

产物 mtime `19:59:24 / 20:02:02 / 20:04:22`，与上表逐条吻合，同一次 start…done ⇒ 成套。
`main` 树 clean，`Source/ui/Visualisers.h` mtime 19:48 ⇒ 构建启动晚于该提交 8 分钟 ⇒
**产物就是 a0b147d 的**（§33.6 那套判据原样复用）。

### 39.2 装机

20:06:23 从主树跑 `ERRA_OVERWRITE_FOREIGN=1 bash sync-build.sh`，末行
`all destinations match the build output`：

| 落点 | md5 前 12 位 |
|---|---|
| `D:/errasynth/ErraSynth.exe` | `6f4515908ef1` |
| `D:/errasynth/ErraSynth.vst3` | `d2b1a30ed155` |
| `…/Common/VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3` | `d2b1a30ed155` |
| `D:/errasynth/ErraSynth.dll` | `1548866a7193` |
| …/Contents/Resources/moduleinfo.json | `a5ea3741a006` |

备份 `D:/errasynth-archive/installed-backups/20261121-200600`（四二进制 + 清单 + 两个
Modules 树）。装完抓两张已装 exe 的实图：`_ws/shots_g3/fin_install.png`（抽屉开，
`225` 宽的曲线盒顶齐 chips 行、频谱在）、`fin_install_closed.png`（关抽屉，`327` 宽，
小卡缩略图居中）。

### 39.3 ★ 坑：清单里的 `head` 是"装机那一刻的 main"，不是"构建那一刻的"

第一次装完 `INSTALLED.json` 写的是 `head 50781d8` —— 因为 fx-g2 在 **20:05:42**
又并了一笔（`ae5d54c` FLAN 齿高 + merge），比构建结束（20:04:23）晚 79 秒。
二进制里没有那两笔，清单却声称有：**下次谁按这个清单回滚/对比，都会得到互相矛盾的结论**
（§32.6 那类"拼出来的产物"事故的记账版）。

判据只有一条：**看构建 `start` 与那次提交的先后**，不是看装机时间。处理：把 `head`
改回 `a0b147d`，并补 `built_head` / `installed_head` / `head_note` 三个字段把这段偏差
写在文件里。以后要么"构建完立刻装"，要么装完核对 `git log -1 --format=%ci`。
