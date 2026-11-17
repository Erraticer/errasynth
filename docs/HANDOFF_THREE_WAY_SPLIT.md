# 三路并行的分工与集成规则

> erra 2026-11-17："把你的优化任务按模块分成三部分，分给三个任务分别做。"
> 本文是三个会话共用的边界文件。**开工前先读本文，改完再读一遍自己那节。**
> 行号是 `main @ d0b7526`（2026-11-17）的定位参考；文件会长，**按类名搜，别按行号跳**。

---

## 零、三份任务单

每个会话读**本文 + 自己那份**，不读另外两份（省上下文，也避免误改别人的地盘）：

| 块 | 任务单 |
|---|---|
| A · FX 页 | `docs/TASK_A_FX_PAGE.md` |
| B · OSC + SAMPLE | `docs/TASK_B_OSC_SAMPLE.md` |
| C · 共享壳 | `docs/TASK_C_SHELL.md` |

开场白（贴给每个会话的第一条消息）：

> 读 `docs/HANDOFF_THREE_WAY_SPLIT.md` 和 `docs/TASK_A_FX_PAGE.md`，你是 A 块。
> 只改任务单里列出的那两处；共享层有问题提给 C 块，不要自己动。开工前按第四节对齐 main。

（B / C 换文件名和块名即可。）

---

## 一、为什么按"界面区域"切，而不是按"工作类型"切

三条硬约束决定了切法：

1. **构建树是一把独占的锁。** `C:/osb`（main 的树）和 `D:/osb-ws_*`（各 worktree 的树）
   各自独占一个 ninja 构建目录。一轮三目标约 8 分钟（实测 165 / 166 / 166 秒）。
   三条线各编一轮 = 24 分钟，而且谁合了 main，另外两边的产物立刻过期。
2. **装机落点是共享的。** `D:/errasynth` 是主槽，谁后装谁赢；只有
   `D:/errasynth-fx-ui` 这种按分支命名的独立槽是分开的。
3. **`Visualisers.h` 是 18k 行的单文件。** FX 页的图和 OSC/SAMPLE 的图都在里面，
   按"交互/视觉/布局"横切，三块必然改同一批 hunk。

所以：**按界面区域竖切**，并把"共享层"锁给其中一块独占。

---

## 二、三块

### A 块 —— FX 页（十只踏板的图与抽屉）

**主战场**

| 文件 | 区段 | 内容 |
|---|---|---|
| `Source/ui/Visualisers.h` | `class FxBandResponseView` … `class FxDistortionView`（约 12426–17700） | 十只踏板各自的图：band / chorus / section-stack / delay / reverb / compressor / comb / phaser / shift / distortion |
| `Source/ui/PanelLayouts.h` | `distortionLayout` / `delayLayout` / `chorusLayout` / `phaserLayout` / `flangerLayout` / `reverbLayout` / `compressorLayout` / `eqLayout` / `filterFxLayout` / `shiftLayout` | 每只踏板的抽屉分组与格数 |

**可以改**：上面两个区段内的任何东西，包括新增 trace 标记。
**要申请（先问 C 块）**：`FilterResponseView`（F.FX 的曲线就是它，但 FILTER 列也在用）。

**当前待办**（按 erra 的优先级）

1. CHOR / PHAS / FLAN 的 `sync + tempo` 搬上图 —— 三只共用同一套参数形状，一次推完。
2. REV / EQ 的组名 —— 这两只的题注最长（`PRE LOW CUTOFF` / `LOW SHELF G`），抽屉里靠
   组名才读得懂主辅关系；实测十只里只有 COMP 有组名。
3. COMP 的 `enabled_bands`（压缩器哪些段在跑，图上没有表达）。
4. F.FX 抽屉在 `Formant` 模型下从 8 格跳到 13 格 —— 跳变是否要提示。
5. DIST 的 transfer 曲线与 30px 频响条的取舍（现在两条都在，加起来吃掉 33px）。

### B 块 —— OSC + SAMPLE

**主战场**

| 文件 | 区段 | 内容 |
|---|---|---|
| `Source/ui/Visualisers.h` | `class WaveView` … `class RandomShapeView`（约 3085–11046） | 波形、包络、LFO 曲线、采样页、随机形状、演奏字形 |
| `Source/ui/PanelLayouts.h` | `oscColumn` / `filterPairColumn` / `samplePageLayout` / `sourceColumns` | 振荡器三列、合并滤波器列、采样页 |
| `Source/ui/ModuleTrain.h` | 全部 | 列与视图的装配（FILTER 列的 name bar handOff 在这里） |

**可以改**：上面三处。
**要申请（先问 C 块）**：`WavetableBar`（也用在 filter 的名称条上）、`EngineView`。

**当前待办**

1. 合并滤波器列（`filterPairColumn`）的名称条现在是 C 块做的 chip 模式（贴字、accent 色），
   **还没经过 erra 确认**，可能会被要求再改一次。
2. 采样页的波形与区域条（`SampleView`）在 0.75 缩放下标签密度。
3. `EnvCurveView` / `LfoCurveEditor` 的把手与命中区是否统一到 `fxview::drawHandle`。

### C 块 —— 共享壳（同时是 A / B 的地基）

**主战场**

| 文件 | 内容 |
|---|---|
| `Source/ui/Visualisers.h` 1–12426 | `EngineView` 基类、`fxdrag`、`WavetableBar`、`filterdraw`、`fxview`、`FilterResponseView`、`SweepTrail` |
| `Source/ui/FxPedals.h` | 踏板卡、详情带、抽屉骨架、`FxMixBar` |
| `Source/ui/ErraSynthTheme.h` / `Theme.h` | 字号层级（`snapFontSize`）、配色、`metrics` |
| `Source/ui/Menu.h` / `ControlWidgets.h` | 下拉菜单、通用控件 |
| `Source/ui/ErraSynthEditor.h` | 页面路由、页签、缩放 |
| `Source/ui/UiFont.h` | 字体族与缩放 |

**当前待办**

1. `fxview::drawChipPlate` 这套"图上胶囊"规范要不要铺到 A 块还没换的踏板。
2. `labelFont` 会把字号吸附到五档（9.5→9、11.0→11.5）—— 每次调字号都要按这个算，
   这一条建议直接写进 `ErraSynthTheme.h` 的注释里（已有一半）。
3. 卡片顶部的 `FxMixBar` 与抽屉的关系：DIST 的 `mix` 已经只留条、不留旋钮，
   其余九只是否照做。
4. 0.75 / 1.0 两档缩放下，图上文字 6.75px / 9px 的可读性底线。

---

## 三、共享层锁（**唯一一条不能商量的规则**）

下面这些，**只有 C 块能改**；A / B 只能调用，需要变体时提给 C。

```
EngineView（含 grabAt / moveGrab / rebuildGrabs / destinationAt / modulationColour）
fxdrag::apply / fxview::*（含 drawHandle / drawChipPlate / drawChipCaret / kChipFont）
WavetableBar（含 setNameChip / setZonesVisible）
FxPedals.h 的 FxDetail / PedalCard / FxMixBar 骨架
ErraSynthTheme.h 的 metrics::kFont* / snapFontSize / labelFont
Menu.h 的 osui::menu::show / showAt
```

理由不是"怕乱"，是这三处被十只踏板共用：A 块改 `drawHandle` 的半径，十只踏板的把手
一起变；B 块改 `WavetableBar` 的箭头宽度，采样页和滤波器名条一起挪。**改一处就要验十处**，
那是 C 块的活。

---

## 四、轮次（集成令牌）

三条线可以**并行改代码**，但**编三目标 + 装机是串行的**，用令牌排队。

```
1. 拿令牌：确认没有别人正在编（看 C:/osb 下 ninja 有没有在跑）
2. 对齐 main（在自己的 worktree 里）：
        git rev-list --count HEAD..main
        独有 = 0 → git merge --ff-only main
        独有 > 0 → git rebase main        （绝不 git merge main）
3. 改 → 提交到自己的分支（ws/fx-a / -b / -c）
4. 合 main：
        git -C <main 树> merge --no-ff ws/<分支> -m "Merge branch '<分支>': <一句话>"
5. 从 main 全量编三目标（一轮只编一次，8 分钟）：
        powershell -File _ws\_build3.ps1 -BuildTree C:\osb
6. 装 + 验：
        vst3 → D:/errasynth、%LOCALAPPDATA%\Programs\Common\VST3\ErraSynth.vst3、独立槽
        exe  → D:/errasynth、独立槽
        dll  → D:/errasynth（**宿主开着怎么装**，见下）
        装完 md5 逐项比对，再抓图复验
7. 交令牌
```

**这意味着：不合 main 就没有编译产物。** 这是「共用 main 树」的代价，也是它的好处——任何
时刻屏上跑的二进制都等于 main 的源码，不会出现「我的树编过、main 没编」这种账。

想让一轮更快只有一个办法：**一次只合一个有意义的改动块**。三处改动一起合，坏了一轮 8 分钟
还定位不到；一次一处，每轮都能收敛。

### 准备：三个 worktree，一棵构建树

```bash
cd "C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth"   # main 的树
git worktree add D:/errasynth-ws/fx-a -b ws/fx-a
git worktree add D:/errasynth-ws/fx-b -b ws/fx-b
git worktree add D:/errasynth-ws/fx-c -b ws/fx-c
```

三块共用 `C:/osb` 这一棵构建树。**谁也不许自建**——自建就是第四棵树，磁盘 + 首次 configure
十几分钟，而装机仍然只有一个主槽。改代码并行，编译装机串行。

### VST2 dll 被宿主锁住时怎么装（2026-11-17 实测可用）

`D:/errasynth/ErraSynth.dll` 只要 FL 里还有实例在跑，直接 `cp` 就是 `Device or resource busy`。
**不要重试、不要杀 FL**（可能带着未保存的工程）。Windows 允许**重命名一个已映射的文件**：

```bash
mv D:/errasynth/ErraSynth.dll D:/errasynth/ErraSynth.dll.busy-<HHMM>
cp  C:/osb/ErraSynth_artefacts/Release/VST/ErraSynth.dll D:/errasynth/ErraSynth.dll
md5sum D:/errasynth/ErraSynth.dll        # 必须等于新产物
```

跑着的实例继续用它自己那份映射（文件名已经不在目录里了），**重启宿主才加载新的**——所以装完
要告诉 erra「重启一次」。旧的 `.busy-*` 在宿主退出后可以删掉。

---

## 五、验收判据（都是应用自己写进 trace 的数，不是截图猜的）

启动时带 `ERRA_SYNTH_TRACE_DRAG=1`，日志在 `drag_trace_<pid>.log`。

| 标记 | 含义 | 例 |
|---|---|---|
| `drawercells placed N of M drawer x y w h [i]x y w h…` | 抽屉实际摆了几格、每格在哪 | `placed 4 of 4 drawer 886 0 148 131` |
| `fxhead row … type … order …` | DIST 头行三个区（type chip / 箭头 / order 开关）的矩形 | `type 3 3 142 18` |
| `fxdelyhead row … [param 'text'] box…` | DELAY 的 chip 与命中框 | `[delay_tempo '1/8'] 62.7 4 30.7 16` |
| `delychips chips N live M hits M` | 每个 chip 能否为自己的中心命中 | `hits` 必须等于 `live` |
| `ffxbar bar … plot …` | F.FX 的名称条与曲线矩形 | **F.FX 现在不该出现这一行**（条已去掉） |
| `filterplot / filtercurve` | 滤波器曲线在屏上的位置 | 判"线画到哪" |
| `selftest cut … -> … x … (moved …)` | 拖动的位移是否 1:1 | `moved 60.0 for dx 60` |

抓图：`python _ws/_fx_chip_shot.py --only dist,delay,ffx`（3x 单只踏板）。
抽屉展开：环境变量 `ERRA_FX_DRAWER=1`（这是唯一能截到抽屉的办法，鼠标注入不可靠）。
按踏板取矩形：`detail screen … pedal N` 的 N = `serum_tables::kVitalEffects` 下标
（chorus 0 / compressor 1 / delay 2 / distortion 3 / eq 4 / filter_fx 5 / flanger 6 /
phaser 7 / reverb 8 / frequency_shifter 9）。

---

## 六、不许做的四件事

1. 两个会话同时跑 `_build3.ps1`（同一个 build dir，会撞锁并互相覆盖产物）。
2. 没合 main 就往 `D:/errasynth` 装（装的二进制不含别人的改动，验收会得出矛盾结论）。
3. 改共享层而不通知另外两块（C 块改 `drawHandle`，A/B 的抓图基线全变）。
4. 用"截图看起来对"当验收（`labelFont` 的吸附、0.75 缩放的取整都骗过眼睛一次了）。
