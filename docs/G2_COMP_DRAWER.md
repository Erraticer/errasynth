# COMP 详情带：11px 空表头与四模式挤在半格里

2026-11-18。对应提交 `8b2fea4`（合入 main 为 `5d33827`）。只动 COMP，另九只踏板的抽屉另行回归（见第四节）。

![改前／改后](G2_COMP_DRAWER_AB.png)

两件事在同一张图上：上半是改前，下半是改后。左列的模式列表从"四行挤成一团"变成"四行占满一列"，右列从"ATTACK 压在列表下面、RELEASE 孤零零在上、右下各空一格"变成"ATTACK 上 / RELEASE 下成对"，旋钮也跟着变大。

---

## 一、表头：一直在花 11px，从来没画过

`fxpedals::bandShowsGroupHeaders` 只对 compressor 返回 true。它买到的是 `FxDetail::resized()` 里的一句

```cpp
header_ = headers_ ? area.removeFromTop (kHeaderH) : juce::Rectangle<int>();
```

而真正往 `groupRects_` 里写东西的只有两处：chip 行分支和网格分支。COMP 的网格在抽屉后面，抽屉分支在两者之前就 `return` 了（`FxPedals.h:2769` 起）——所以这块踏板顶部一直留着 11px 什么都不画，每个抽屉格为它少 5px：

| | 算式 | 格高 |
|---|---|---|
| 改前 | (131 − 11 − 4) / 2 | **58** |
| 改后 | (131 − 4) / 2 | **63** |

**关掉不损失信息**：`shortenCaptions()` 只对"组内每格首词相同"的组生效。COMP 两组是

- GLOBAL：`ENABLED BANDS` / `ATTACK` / `RELEASE`
- GAIN：`LOW GAIN` / `BAND GAIN` / `HIGH GAIN`

首词互不相同，本来就是一条都不改。所以这次是从"白付 11px"变成"不付"，而不是"拿信息换像素"。

机制留着（`headers_` / `shortenCaptions` / paint 那段循环），要恢复是一行的事。

## 二、模式格：15px 行高，第四行出界 2px

`ModeCell` 的四个模式（MULTIBAND / LOW / HIGH / SINGLE）原先分在半个抽屉格里：

```
58 / 4 = 14  →  jlimit (15, 24, 14) = 15
4 x 15 = 60 > 58        ← 最后一行出界 2px
```

要 24 行高需要 `4 x 24 = 96`，半格给不了。改法是让它跨两行：

- `DetailCell::fullRows`（`Cell` 里同名字段，`detailCells()` 复制时带上），只有 `compressor_enabled_bands` 置 true。
- 抽屉的列推进从"`i/2` 列、`i%2` 行"改成逐格走：跨行格先收掉半满的列，再独占一列、占 `cellH * 2 + 4` = 130 高；普通格照旧两行往下填。
- 列数不再等于 `ceil(n/2)`（**1 普通 + 1 跨行 = 2 列，`ceil(2/2)` 会说 1**），所以新增 `columnsInGroup(gi)`，`drawerColumns()` / `measureDrawer()` / `columnCount()` 和放置循环统一问它。

GLOBAL 三格因此重排：

| | 第 1 列 | 第 2 列 |
|---|---|---|
| 改前 | 模式格（上）／ ATTACK（下） | RELEASE（上）／ **空** |
| 改后 | **模式格，跨两行** | ATTACK（上）／ RELEASE（下） |

GAIN 三格没动（LOW+BAND 一列、HIGH 一列），所以第 4 列下面那个空格**还在**——见第五节。

## 三、实测

控制口轨迹（`ERRA_FX_DRAWER=1 ERRA_SYNTH_FX_PEDAL=compressor ERRA_SYNTH_TRACE_DRAG=1`，装机版 `D:\errasynth\ErraSynth.exe`）：

```
detail      screen 920 669 777 99  pedal 1  cells 6  cols 4  drawer 1  view 46 0 662 131
drawercells placed 6 of 6 drawer 728 0 306 131
   [0] 728   0  72 130     ← 模式格，跨两行
   [1] 804   0  72  63     ← attack
   [2] 804  67  72  63     ← release
   [3] 886   0  72  63     ← low_gain
   [4] 886  67  72  63     ← band_gain
   [5] 962   0  72  63     ← high_gain（右下空）
```

三个数与设计相符：

| 项 | 期望 | 实测 |
|---|---|---|
| 抽屉宽 | 306（4 列 72 + 2 组内缝 4 + 1 组缝 10 = 306） | 306，**未变** |
| 格高 | (131 − 4) / 2 = 63 | 63 |
| 跨行格高 | 63 × 2 + 4 = 130 | 130 |
| 画面宽 | 662 = 728 − 46 − 20（kDrawerTabW） | 662，**未变** |

像素侧（截图 1196×831，物理 = 设计 × 1.128，在 x 810..930 找模式行的暗像素簇）：

```
模式行中心 y  287.5 / 314.0 / 340.5 / 367(估)
行距          26.5 物理 px  = 23.5 设计 px ≈ 24
```

行距 24 对上 `rowH()` 的 `jlimit(15, 24, 130 / 4 = 32) = 24`。四行共 96，居中在 130 里上下各 17 —— 图上四行完整、不重叠、上下留白相当。

顺带：`cellW = 72` 时旋钮直径 = `min(cellW, cellH − 11 − 12)`，58 → **35**，63 → **40** 设计 px（+14%）。这是 A 那 5px 换来的，不是另外调过。

## 四、另九只踏板的回归

抽屉的列推进是共用的，所以逐只跑了轨迹：

```
delay   drawer 312 131   7 格   722,0 / 722,67 / 804,0 / 886,0 / 886,67 / 962,0
flan    drawer 306 131   7 格   728,0 / 728,67 / 804,0 / 886,0 / 886,67 / 962,0 / 962,67
```

- 无两格落在同一矩形（这正是 2026-11-15 那个"一个旋钮两条弧线"的 bug 形态）。
- 抽屉宽与列数不变：这两只踏板没有跨行格，`fullRows` 全 false 时 `columnsInGroup()` 退化成 `ceil(n/2)`，与老代码的 `(n + 1) / 2` 逐字相同 —— 所以"没变"是算得出来的，实测的 312 / 306 只是把它读了一遍。

## 五、还剩下的那一格

GAIN 组三格，按两行填：`low_gain`+`band_gain` 一列、`high_gain` 一列 —— 右下空一格（轨迹里的 `[5] 962 0`，其下无格）。要补只有两条路：

1. 把 `compressor_mix` 从画面下的 mix 条搬进这一格 —— 但 mix 是所有踏板共有的形状（无论是否选中都在 well 里），单独给 COMP 搬进来会破坏"每只踏板都有一条 mix 条"的一致性，而且要改 `FxPedal` 的共用装配。
2. 让 GAIN 组三格纵向排一列（`low` / `band` / `high`）—— 抽屉固定两行，需要第三种 packing 规则，为一只踏板加一条规则不划算。

所以这一格**有意留着**，等这一页的排布原则定了再说。

## 六、构建与装机

第一次 `_build3.ps1`（18:42 起）时 main 在 G3 的 F.FX 拖动提交前后移动，三个产物的时间戳落在两个源码状态上（Standalone 18:49、VST3 18:52、VST 18:56），所以整个重来一遍：

```
start 18:59:16  →  done 19:05:55
ErraSynth_Standalone exit=0 elapsed=132.3s   errorC=0  errorLNK=0
ErraSynth_VST3       exit=0 elapsed=133.0s   errorC=0  errorLNK=0
ErraSynth_VST        exit=0 elapsed=133.7s   errorC=0  errorLNK=0
```

（`_build.txt` 里 46 条 `LNK4006` 是既有的多重定义 warning，三个目标一样，与本次无关。中途一次 `LNK1104` 来自上一轮残留的 ninja 仍持有 `.ninja_log`，等它退出后重跑即过。）

装到四个落点，`install-vst.sh` 的 verify 三份 md5 与构建输出一致：

```
d1f9a44ff9a9  %LOCALAPPDATA%\Programs\Common\VST3\ErraSynth.vst3\...\ErraSynth.vst3
d1f9a44ff9a9  D:\errasynth\ErraSynth.vst3
e154a5348bb0  D:\errasynth\ErraSynth.dll
```

装机基线是 main @ `632a4f4`（含本页的 `8b2fea4`、以及 G3 在同一小时的 F.FX 拖动两笔）。装完重跑了一次轨迹，`drawercells` 行与第三节逐字相同，说明装的是新代码。

单 TU 校验（`ErraSynthEditor.cpp`，含 `FxPedals.h`）：exit 0 / errorC 0。
