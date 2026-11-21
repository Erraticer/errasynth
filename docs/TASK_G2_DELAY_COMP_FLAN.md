# G2 —— DELAY · COMP · FLANGER

> **短名已改（2026-11-21）**：CHOR→CHORUS、FLAN→FLANGER、PHAS→PHASER、
> REV→REVERB、SHIFT→F.SHIFT、F.FX→FILTER。文件名不变，正文里的旧名按此表读。
> 改名为什么安全、探针要同步哪几处，见 `HANDOFF_THREE_WAY_SPLIT.md` 第七节。

> 先读 `docs/HANDOFF_THREE_WAY_SPLIT.md` 的第一、三、四、五、六节。
> 行号是 `main @ c6468f9` 的参考，**按类名搜**。

## 树与分支

worktree `D:/errasynth-ws/fx-g2`，分支 `ws/fx-g2`。不自建构建树，共用 `C:/osb`。

## 你负责的三只

| 踏板 | 视图类 | 布局函数 | 代码量 |
|---|---|---|---|
| DELAY | `FxDelayView`（约 13604） | `delayLayout()` | 782 行 |
| COMP | `FxCompressorView`（约 14851） | `compressorLayout()` | 730 行 |
| FLAN | `FxCombView`（约 15581） | `flangerLayout()` | 280 行 |

---

## DELAY 现状（2026-11-17 实测）

- **顶上五个下拉已经搬上图**：`TEMPO / 1/8 / MONO` 靠左，第二路 `AUX / TEMPO / 1/4`
  靠右对齐；头行 18px。实现是 `Chip` + `layoutChips()` + `drawHeader()` + `chipAt()` +
  `openList()` + `applyChoice()`，**这是其余踏板的模板**。
- **抽屉**：6 格，`drawercells placed 6 of 6`。
- **图**：时间轴（对数频率轴）+ 双 tap 竖线 + feedback 尾巴上的点。

### DELAY 待办

1. **双路时的右组**：`STEREO` / `PINGPONG` 风格下右组有三个 chip（`AUX` + `TEMPO` + `1/4`）。
   在两个 chip 组都快贴到中间时（band 只有 727px 的场景）会不会重叠？
   量一次：`style = 1`（stereo）+ `sync = 1` + `aux_sync = 1`，看 `fxdelyhead` 的
   `box.getRight()` 与右组 `box.getX()` 是否有交集。
2. **tap 拖动与 chip 点击的优先级**：chip 在头行、tap 在 18px 以下的绘图区，理论上不打架；
   但头行 `kHeaderH` 从 16 改到 18 之后，**tap 的竖线上端是否还完整**（`rebuildGrabs` 用的是
   缩短后的 plot）。
3. `free` 模式下时间 chip 变成纯读数（无框、不可点）—— 观感上会不会读成"这里少了东西"。

---

## COMP 现状

- 抽屉 6 格、6 列，**十只里唯一有组名**的（`GLOBAL` / `GAIN`）——因为组名在 131px 里不画，
  它靠的是分组产生的 seam。
- 视图 `FxCompressorView` 内部复用 `FxBandResponseView` 画各段的压缩曲线。

### COMP 待办

1. **`enabled_bands` 的可视化**：压缩器哪些段在跑，图上没有表达。现在是全部段都画，
   看不出哪几段被关掉了。这是这只踏板最主要的信息缺口。
2. 19 个参数（memory 里 2026-10-17 记的 `11 列`）现在实际几格？先量再谈。

---

## FLAN 现状

- 视图 `FxCombView`（280 行），抽屉 7 格。
- 与 PHAS 同族（都是 comb/phaser 型响应），但两只是不同类，**不要为了"统一"去改 G1 的 PHAS**。

### 三只都适用的检查项

1. 抽屉题注在 72px 格里是否放得下、相邻是否重叠。
2. 把手是否都走 `fxview::drawHandle`（**只许调用**，改它要走公共层流程）。
3. 图上还有没有该搬上去的下拉（COMP 的 `mode`？FLAN 的 `sync`？）——先看有没有，
   再问 erra 要不要搬，不要自己决定。

## 公共层怎么提

追加到 `docs/SHARED_REQUESTS.md`（三组共用），格式见规则文档第三节。

★ **你会碰 `FxBandResponseView` 的边界**：它是 COMP 的曲线视图，G3 的 EQ 也在用。
G3 改它之前会先问你；你改它时要主动告诉 G3。

## 验收

```
drawercells placed N of M drawer x y w h ...
fxdelyhead row ... [param 'text'] box...         看看左右两组有没有越界
delychips chips N live M hits M                  hits 必须等于 live
```

抓图 `python _ws/_fx_chip_shot.py --only delay`；COMP/FLAN 用 `detail … pedal 1 / 6` 自己裁
（`newest_detail` 会拿到最后一只，必须按 pedal 号匹配）。

## 交付

- commit 前缀 `UI:`，一条提交一件事
- 每项完 → 合 main → 编三目标 → 装 → 抓图 → 交令牌
- 报告写清：改了什么、trace 数字、还需要 erra 拍板什么
