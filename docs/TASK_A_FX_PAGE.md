# 任务 A —— FX 页（十只踏板的图与抽屉）

> 开工先读 `docs/HANDOFF_THREE_WAY_SPLIT.md` 的第一、三、四、五、六节（约束 / 共享层锁 /
> 轮次 / 判据 / 禁令）。本文只写 A 块自己的范围、待办和验收，规则不重复。
> 行号是 `main @ a1ee770` 的参考，**按类名搜，别按行号跳**。

## 树与分支

worktree `D:/errasynth-ws/fx-a`，分支 `ws/fx-a`。
**不自建构建树**：合进 main 之后和另外两块共用 `C:/osb`，一轮编一次。

## 范围（只改这两处）

| 文件 | 区段 / 类 |
|---|---|
| `Source/ui/Visualisers.h` | `FxBandResponseView` / `FxChorusView` / `FxSectionStackView` / `FxDelayView` / `FxReverbView` / `FxCompressorView` / `FxCombView` / `FxPhaserView` / `FxShiftView` / `FxDistortionView`（约 12426–17700） |
| `Source/ui/PanelLayouts.h` | `distortionLayout` / `delayLayout` / `chorusLayout` / `phaserLayout` / `flangerLayout` / `reverbLayout` / `compressorLayout` / `eqLayout` / `filterFxLayout` / `shiftLayout` |

## 不要碰

`EngineView`、`fxview::*`（含 `drawChipPlate` / `drawHandle` / `kChipFont`）、`WavetableBar`、
`FilterResponseView`、`FxPedals.h`、`Theme.h`、`ErraSynthTheme.h`。
需要变体（比如某种新的把手形状）时提给 C 块，不要就地复制一份。

**尤其是 `FilterResponseView`**：F.FX 的曲线是它，但 OSC 页的 FILTER 列也是它，归 C 块和 B 块。

## 待办（做完一项划掉一项，编号就是提交顺序）

1. **CHOR / PHAS / FLAN 的 `sync + tempo` 搬上图**。三只的这几组参数形状完全一样，一次推完。
   实现照抄 `FxDelayView` 已经验证过的那套：`struct Chip` / `layoutChips()` / `drawHeader()` /
   `chipAt()` / `openList()` / `applyChoice()`，以及"选了 division 就自动切到 TEMPO"那条副作用。
   ★ 坑：`delay_tempo` 的标签表按**值**索引（min 是 4，不是 0）。抄 `divisionWord()`，别抄
   抽屉里那个通用下拉——它按 `value - min` 取，八个标签全错（2026-11-17 实际发生过）。
2. **DIST 的 33px 值不值**：transfer 曲线 + 30px 频响条现在并存，图只剩 82px 高。
   给 erra 两个方案（都留 / 只留一条）并附实测截图，不要自己拍板。
3. **COMP 的 `enabled_bands`**：压缩器哪些段在跑，图上目前没有表达。
4. **题注普查**：十只踏板的抽屉格是 72px（按最长题注定的），跑一遍 `drawercells` 抓图，
   把放不下/相邻重叠的题注列出来。这是给 C 块的数据，不是让你改 `kDrawerCellW`。

## 验收

启动带 `ERRA_SYNTH_TRACE_DRAG=1`，看这些行（全是应用自己报的数）：

```
drawercells placed N of M drawer x y w h ...     抽屉实际摆了几格
fxdelyhead row ... [param 'text'] box...          chips 的矩形
delychips chips N live M hits M                   hits 必须等于 live
fxhead row ... type ... order ...                 DIST 头行三个区
```

抓图 `python _ws/_fx_chip_shot.py --only dist,delay,ffx`；抽屉展开要 `ERRA_FX_DRAWER=1`。
按踏板取矩形用 `detail screen … pedal N`（N = `serum_tables::kVitalEffects` 下标：
chorus 0 / compressor 1 / delay 2 / distortion 3 / eq 4 / filter_fx 5 / flanger 6 /
phaser 7 / reverb 8 / frequency_shifter 9）。

**鼠标注入在这台机器上不可靠**（2026-11-15 起几乎不进组件），chip 的命中用应用自己的自检，
不要靠点。

## 交付

- commit 前缀 `UI:`，一条提交只做一件事
- 每项做完 → 合 main → 编三目标 → 装 → 抓图 → 交令牌
- 报告里写清：改了什么、trace 数字、还有哪个没做、需要 erra 拍板什么
