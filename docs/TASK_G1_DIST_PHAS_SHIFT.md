# G1 —— DIST · PHASER · F.SHIFT

> **短名已改（2026-11-21）**：CHOR→CHORUS、FLAN→FLANGER、PHAS→PHASER、
> REV→REVERB、SHIFT→F.SHIFT、F.FX→FILTER。文件名不变，正文里的旧名按此表读。
> 改名为什么安全、探针要同步哪几处，见 `HANDOFF_THREE_WAY_SPLIT.md` 第七节。

> 先读 `docs/HANDOFF_THREE_WAY_SPLIT.md` 的第一、三、四、五、六节（切法 / 公共层锁 /
> 轮次 / 判据 / 禁令）。本文只写你这三只踏板的现状和待办。
> 行号是 `main @ c6468f9` 的参考，**按类名搜**。

## 树与分支

worktree `D:/errasynth-ws/fx-g1`，分支 `ws/fx-g1`。不自建构建树，共用 `C:/osb`。

## 你负责的三只

| 踏板 | 视图类 | 布局函数 | 代码量 |
|---|---|---|---|
| DIST | `FxDistortionView`（约 16326） | `distortionLayout()` | 1378 行，最大 |
| PHAS | `FxPhaserView`（约 15861） | `phaserLayout()` | 188 行 |
| SHIFT | `FxShiftView`（约 16049） | `shiftLayout()` | 277 行 |

---

## DIST 现状（2026-11-17 实测，改之前先核对）

- **抽屉**：4 格 2×2 —— `CUTOFF / BLEND` 上排、`RESONANCE / DRIVE` 下排。
  `drawercells placed 4 of 4 drawer 886 0 148 131`。`MIX` 已按 erra 要求删除
  （踏板卡顶部的 `MIX` 条是同一个 `distortion_mix`，能挂调制）。
- **头行**：`< Soft Clip ▾ >` type chip + `OFF | PRE | POST` 开关，都是 accent 色系，
  高 18px（`kHeaderH`）。
- **图**：transfer 曲线 + 底部 30px 频响条（`kFreqH`），曲线只剩 82px。
- **把手**：drive 在竖轨上（`grabAt` 28×109 竖条），cutoff/resonance 在频响条的角点。

### DIST 待办

1. **33px 的取舍**（先给 erra 两个方案 + 截图，不要自己拍板）：transfer 曲线和频响条
   并存时曲线只有 82px。选项是「都留 / 只留频响条 / 频响条并进曲线底部的半透明带」。
2. **type chip 的名字长度**：`Soft Clip` / `Sine Fold` 这类长名字在 142px 的 chip 里
   还剩多少余量？换到最长的那六个逐个量一遍（`kTypeCount = 6`）。
3. **BYPASS 态**：`fxview::drawBypassed` 在 82px 高的曲线上会不会压到 30px 条？

---

## PHAS / SHIFT 现状

这两只**没有第一手问题清单**（erra 只对 DIST/DELAY/F.FX 逐张图提过意见）。开工先量：

```bash
ERRA_FX_DRAWER=1 ERRA_SYNTH_TRACE_DRAG=1 ERRA_SYNTH_FX_PEDAL=phaser   # 同理 frequency_shifter
```

看 `drawercells placed N of M drawer x y w h`，再抓 `detail … pedal 7` / `pedal 9` 的图
（注意 `newest_detail` 会拿到最后一只踏板，**必须按 pedal 号匹配**）。

### 三只都适用的检查项

1. 图上有没有该搬上去的下拉（DELAY 的 `sync/tempo/style` 已经搬过，是现成模板：
   `FxDelayView` 的 `Chip` / `layoutChips` / `drawHeader` / `chipAt` / `openList` / `applyChoice`）。
   ★ 抄 `divisionWord()` 那种**按值索引**的标签取法，别抄抽屉里那个通用下拉
   （它按 `value - min` 取，`delay_tempo` 八个标签全错，2026-11-17 实际发生过）。
2. 抽屉题注在 72px 格里是否放得下、相邻是否重叠（`kDrawerCellW` 是按最长题注定的）。
3. 把手是否都走 `fxview::drawHandle`（统一外观）。**只许调用，改它要走公共层流程**。

## 公共层怎么提

需要改 `EngineView` / `fxview::*` / `WavetableBar` / `FxPedals.h` / 字号时，
追加到 `docs/SHARED_REQUESTS.md`（三组共用一份），格式见规则文档第三节。不要就地改。

## 验收

```
drawercells placed N of M drawer x y w h ...     抽屉摆了几格
fxhead row ... type ... order ...                DIST 头行三个区
selftest cut ... -> ... (moved ...)              拖动 1:1（moved 必须等于 dx）
```

抓图 `python _ws/_fx_chip_shot.py --only dist`；PHAS/SHIFT 用 `detail … pedal 7 / 9` 自己裁。

## 交付

- commit 前缀 `UI:`，一条提交一件事
- 每项完 → 合 main → 编三目标 → 装 → 抓图 → 交令牌
- 报告写清：改了什么、trace 数字、还需要 erra 拍板什么
