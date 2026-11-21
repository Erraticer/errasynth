# FX 页三组并行：分工与集成规则

> erra 2026-11-17：把 FX 页的十只踏板分成三份，三个任务各自从头优化自己那几只。
> 本文三个会话都要读；各自的具体活在自己那份任务单里。
> 行号是 `main @ c6468f9` 的参考，**按类名搜，别按行号跳**。
>
> **★ 短名已改（2026-11-21，提交随 `UI: 踏板名全称`）**：CHOR→**CHORUS**、
> FLAN→**FLANGER**、PHAS→**PHASER**、REV→**REVERB**、SHIFT→**F.SHIFT**、
> F.FX→**FILTER**（DIST / COMP / EQ / DELAY 不动）。任务单的**文件名不变**，
> 正文里出现的旧名按这张表读。
>
> ⚠ `pedal slot N idx <title> screen …` 这条 trace 带的是**界面名**。改名后按旧名
> 匹配的探针会打印 `no such slot` 然后**静默少测**，不会报错。见第七节。

---

## 零、三份任务单

| 组 | 踏板 | 任务单 |
|---|---|---|
| G1 | DIST · PHASER · F.SHIFT | `docs/TASK_G1_DIST_PHAS_SHIFT.md` |
| G2 | DELAY · COMP · FLANGER | `docs/TASK_G2_DELAY_COMP_FLAN.md` |
| G3 | FILTER · REVERB · CHORUS · EQ | `docs/TASK_G3_FFX_REV_CHOR_EQ.md` |

三组代码量都在 1800–1900 行，每组都有一块硬骨头（DIST 1378 / DELAY 782 / FILTER 927）。

开场白（贴给每个会话的第一条消息）：

> 读 `docs/HANDOFF_THREE_WAY_SPLIT.md` 和 `docs/TASK_G1_DIST_PHAS_SHIFT.md`，你是 G1。
> 只改你负责的三只踏板和它们各自的 `*Layout`；共享层有问题写进 `docs/SHARED_REQUESTS.md`，
> 不要自己动。开工前按第四节对齐 main。

---

## 一、为什么按"踏板"分，而不是按"图 / 抽屉 / 工厂"分

一只踏板在代码里就是一个类（`FxDistortionView`、`FxDelayView`…）+ 一个布局函数
（`distortionLayout()`）。按踏板分，三个人改的是**不相交的类**，git 冲突接近零；
按"图 / 抽屉 / 视觉"横切，三个人会在同一批函数里排队。

不按"页面"分，是因为 FX 页只有一页——十只踏板就是这一页的全部。

唯一必须共用的，是它们脚下那层（把手怎么画、chip 怎么画、踏板卡骨架、字号档位）。
那层**不进任何一组**，见第三节。

---

## 二、三组各自能改什么

| 组 | 能改的类 | 能改的布局 |
|---|---|---|
| G1 | `FxDistortionView`、`FxPhaserView`、`FxShiftView` | `distortionLayout`、`phaserLayout`、`shiftLayout` |
| G2 | `FxDelayView`、`FxCompressorView`、`FxCombView`（= FLANGER） | `delayLayout`、`compressorLayout`、`flangerLayout` |
| G3 | `FilterResponseView`（**仅 FILTER 的用法**）、`FxReverbView`、`FxChorusView`、`FxBandResponseView`（EQ） | `filterFxLayout`、`reverbLayout`、`chorusLayout`、`eqLayout` |

★ `FxBandResponseView` 是 EQ 的视图，但 `FxCompressorView` 里也复用它画压缩曲线。
**G3 改它之前先问 G2**（G2 的 COMP 会受影响）。

★ `FilterResponseView` 同时是 OSC 页 FILTER 列的视图（不归任何组）。G3 改 FILTER 时只许动
"FILTER 那一路"的行为，**改动必须两边都验**（OSC 页的滤波器曲线也要看一眼）。

---

## 三、公共层锁（三组都不许改）

```
EngineView（grabAt / moveGrab / rebuildGrabs / destinationAt / modulationColour）
fxdrag::apply、fxview::*（drawHandle / drawChipPlate / drawChipCaret / kChipFont / DbWindow）
WavetableBar（含 setNameChip）
FxPedals.h 的 FxDetail / PedalCard / FxMixBar 骨架
ErraSynthTheme.h 的 metrics::kFont* / snapFontSize / labelFont、配色
Menu.h 的 osui::menu::show / showAt
```

理由：这几处被十只踏板共用。G1 把 `drawHandle` 的半径改大，另外两组的东西一起变，
而它们不知道。改一处要验十处，那不是任何一组的活。

**怎么提**：写进 `docs/SHARED_REQUESTS.md`（三个会话共用一份，追加），格式：

```
## [G1] 要把手上加一圈 accent 光晕
为什么：DIST 的 drive 把手在浅色卡上几乎看不见
影响：十只踏板的把手（fxview::drawHandle）
建议改法 / 需要主会话确认的点：半径 4 → 5 时会不会挤到 rail 边缘
```

由主会话（fx-ui 这条线）统一改、统一验，改完在文档里记一笔，三组按新基线重抓图。

---

## 四、轮次（集成令牌）

三条线**并行改代码**，但**编三目标 + 装机是串行的**。

```
1. 拿令牌：确认没人正在编（C:/osb 下没有 ninja 进程）
2. 对齐 main（在自己的 worktree 里）：
        git rev-list --count HEAD..main
        独有 = 0 → git merge --ff-only main
        独有 > 0 → git rebase main        （绝不 git merge main）
3. 改 → 提交到自己的分支（ws/fx-g1 / -g2 / -g3）
4. 合 main：
        git -C <main 树> merge --no-ff ws/fx-g1 -m "Merge branch 'ws/fx-g1': <一句话>"
5. 从 main 全量编三目标（一轮只编一次，8 分钟）：
        powershell -File _ws\_build3.ps1 -BuildTree C:\osb
6. 装 + 验：
        vst3 → D:/errasynth、%LOCALAPPDATA%\Programs\Common\VST3\ErraSynth.vst3、独立槽
        exe  → D:/errasynth、独立槽
        dll  → D:/errasynth（宿主开着怎么装，见下）
        装完 md5 逐项比对，再抓图复验
7. 交令牌
```

**不合 main 就没有编译产物** —— 这是共用一棵构建树的代价，也是它的好处：屏上跑的
二进制永远等于 main 的源码。

一次只合一个有意义的改动，坏了一轮 8 分钟能定位；三处一起合，坏了还得回滚找。

### 准备：三个 worktree，一棵构建树

```bash
cd "C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth"   # main 的树
git worktree add D:/errasynth-ws/fx-g1 -b ws/fx-g1
git worktree add D:/errasynth-ws/fx-g2 -b ws/fx-g2
git worktree add D:/errasynth-ws/fx-g3 -b ws/fx-g3
```

三组共用 `C:/osb` 这一棵构建树，**谁也不许自建**（自建就是第四棵，磁盘 + 首次 configure
十几分钟，而装机仍然只有一个主槽）。

### VST2 dll 被宿主锁住时怎么装（2026-11-17 实测可用）

`cp` 会报 `Device or resource busy`。**不要重试、不要杀 FL**（可能带着未保存的工程）。
Windows 允许重命名一个已映射的文件：

```bash
mv D:/errasynth/ErraSynth.dll D:/errasynth/ErraSynth.dll.busy-<HHMM>
cp  C:/osb/ErraSynth_artefacts/Release/VST/ErraSynth.dll D:/errasynth/ErraSynth.dll
md5sum D:/errasynth/ErraSynth.dll        # 必须等于新产物
```

跑着的实例继续用它自己那份映射，**重启宿主才加载新的** —— 装完要告诉 erra「重启一次」。
`.busy-*` 在宿主退出后可以删。

---

## 五、验收判据（应用自己写进 trace 的数，不是截图猜的）

启动带 `ERRA_SYNTH_TRACE_DRAG=1`，日志 `drag_trace_<pid>.log`。

| 标记 | 含义 | 例 |
|---|---|---|
| `drawercells placed N of M drawer x y w h [i]x y w h…` | 抽屉实际摆了几格、每格在哪 | `placed 4 of 4 drawer 886 0 148 131` |
| `fxhead row … type … order …` | DIST 头行三个区的矩形 | `type 3 3 142 18` |
| `fxdelyhead row … [param 'text'] box…` | DELAY 的 chip 与命中框 | `[delay_tempo '1/8'] 62.7 4 30.7 16` |
| `delychips chips N live M hits M` | 每个 chip 能否为自己的中心命中 | `hits` 必须等于 `live` |
| `ffxbar bar … plot …` | FILTER 的名称条（**现在不该出现**，条已删） | — |
| `selftest cut … -> … (moved …)` | 拖动位移是否 1:1 | `moved 60.0 for dx 60` |

抓图：`python _ws/_fx_chip_shot.py --only dist,delay,ffx`（3x 单只踏板）。
抽屉展开：`ERRA_FX_DRAWER=1`（唯一能截到抽屉的办法，鼠标注入不可靠）。
按踏板取矩形：`detail screen … pedal N`，N = `serum_tables::kVitalEffects` 下标：
chorus 0 / compressor 1 / delay 2 / distortion 3 / eq 4 / filter_fx 5 / flanger 6 /
phaser 7 / reverb 8 / frequency_shifter 9。

---

## 六、不许做的四件事

1. 两个会话同时跑 `_build3.ps1`（同一 build dir，撞锁 + 互相覆盖产物）。
2. 没合 main 就往 `D:/errasynth` 装（装的二进制不含别人的改动，验收会得出矛盾结论）。
3. 改公共层而不写 `docs/SHARED_REQUESTS.md`（另外两组不知道基线变了）。
4. 拿"截图看起来对"当验收（`labelFont` 的吸附、0.75 缩放的取整都骗过眼睛一次了）。


---

## 七、改了界面名之后（2026-11-21）

十只踏板的名字是 `PedalSpec::title`（`FxPedals.h` 的 `pedalSpecs()`），它同时是：

| 去处 | 形式 | 改名后 |
|---|---|---|
| 卡片上的 24px 名牌 | `name_` 这个 `Label`，16px 横排 | 自动跟随 |
| 详情带 44×125 的竖排名牌 | `title_` 逐字符，一行一个字母 | 自动跟随 |
| 卡片 tooltip | `pedalGloss(vitalName)` + 操作提示 | 自动跟随（gloss 按**引擎名**索引，不按标签） |
| trace `pedal slot N idx <title>` | 带标题，第 3 列 | **探针必须同步** |
| trace `caption key <title>` | `moddrag::traceFit` 的 key | 同上 |
| trace `detail … pedal <title>` | 抽屉行 | 同上 |

**`title` 不参与任何持久化**：信号链顺序是 `effect_chain_order` 的 Lehmer code，
参数是 `prefix` 拼出来的（`chorus_` / `filter_fx_`），皮肤配色按 vital 名
（`.erratheme` 的 `accents.chorus`），FXP 导入导出走 `serum_tables::kVitalEffects`。
所以改名**不会动任何已存工程或预设**，只会让按名字匹配的探针失效。

### 这次同步了哪些（改名时的清单模板）

1. `Source/ui/FxPedals.h` — `pedalSpecs()` 的六个字符串 + `pedalGloss()` + tooltip
2. `_ws/_fx_all_cards_bypass.py` — `ONS` 字典键（不改会 `KeyError`）
3. `_ws/_fx_audit_shot.py` — `PEDALS` 默认列表（不改会**静默 skip**）
4. `_ws/_fx_bands_mine.py` — `ORDER`
5. `_ws/_fx_band_view.py` — `PEDALS` 的 `title` 字段
6. 本文 + 三份任务单 + `SHARED_REQUESTS.md` 的组名

`_fx_chip_shot.py` 不用改：它的 `dist`/`ffx` 是**引擎名**的简称，不是界面名。

### 两个视觉后果，不是 bug

- 卡片名牌宽度差从 2.3× 变成 3.3×（`FLANGER` 72px vs `EQ` 22px，16px 实测）。
  统一缩字号**不解决**（比值由字母数决定），要么接受长短不齐，要么不用全称。
- `F.SHIFT` 在详情带竖排是 7 行，`.` 单独占一行（11.5px 的一个小点）。
  行距 15、总高 105 < 125，不裁字。
