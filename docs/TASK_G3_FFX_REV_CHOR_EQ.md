# G3 —— FILTER · REVERB · CHORUS · EQ

> **短名已改（2026-11-21）**：CHOR→CHORUS、FLAN→FLANGER、PHAS→PHASER、
> REV→REVERB、SHIFT→F.SHIFT、F.FX→FILTER。文件名不变，正文里的旧名按此表读。
> 改名为什么安全、探针要同步哪几处，见 `HANDOFF_THREE_WAY_SPLIT.md` 第七节。

> 先读 `docs/HANDOFF_THREE_WAY_SPLIT.md` 的第一、三、四、五、六节。
> 行号是 `main @ c6468f9` 的参考，**按类名搜**。

## 树与分支

worktree `D:/errasynth-ws/fx-g3`，分支 `ws/fx-g3`。不自建构建树，共用 `C:/osb`。

## 你负责的四只

| 踏板 | 视图类 | 布局函数 | 代码量 |
|---|---|---|---|
| F.FX | `FilterResponseView`（约 11499，**只动 F.FX 那一路**） | `filterFxLayout()` | 927 行 |
| REV | `FxReverbView`（约 14386） | `reverbLayout()` | 465 行 |
| CHOR | `FxChorusView`（约 12749） | `chorusLayout()` | 254 行 |
| EQ | `FxSectionStackView`（约 13180） | `equalizerLayout()`（`PanelLayouts.h:986`） | 254 行 |

★ **本表 2026-11-18 更正两处**（原表写的 EQ 行是错的，实际动错了文件才发现）：
- EQ 的视图是 **`FxSectionStackView`**，不是 `FxBandResponseView`。依据是
  `FxPedals.h` 的 `PedalView` 枚举注释：`band` = "the pass band a chorus filter makes"
  （CHOR），`sections` = "an EQ's three bands"（EQ）。原表把这两只记反了，
  而 `FxBandResponseView` 也恰好在 `FxSectionStackView` 上方的文件里，很容易看错。
- 布局函数叫 `equalizerLayout()`，`eqLayout()` 不存在。

★ **两处共用要小心**：
- `FilterResponseView` 同时是 OSC 页 FILTER 列的视图（那一列不归任何组）。你改 F.FX 的行为时，
  **必须顺手看一眼 OSC 页的滤波器曲线没坏**。
- `FxBandResponseView` 是 **CHOR 的 pass band**，不是 EQ 的、也不归 G2 —— 它与 EQ 的
  `FxSectionStackView` 是两只不同的类。改一类不会影响另一类。

---

## F.FX 现状（2026-11-17 实测）

- **顶部那条模式显示已经整条删掉**（erra 的要求）。`resized()` 里 `topInset_ = 0`，
  `bar_` 不布局 —— trace 里不该再出现 `ffxbar` 行，**出现就是回归**。
- **图**：滤波响应曲线占满 125px（原来是 106，被条占了 19）。
- **抽屉**：8 格 = `MODEL`（model / style 两个下拉）+ `TYPE`（blend / blend_transpose）
  + `TONE`（cutoff / resonance / keytrack / drive）。`drawercells placed 8 of 8`。
- **`Formant` 模型时**：`FORMANT` 组（5 格）被 gate 打开，8 格变 13 格，抽屉从 312px 变宽。

### F.FX 待办

1. **8 → 13 格的跳变**：切到 Formant 时抽屉突然变宽、曲线被挤窄，观感上是"画面跳了一下"。
   要么给个过渡，要么接受但要确认是不是可接受。
2. **`MODEL` 组放在最前面是否合理**：两个下拉和四个旋钮混排在一个抽屉里，
   erra 可能希望下拉单独一列或者在抽屉底部。
3. **`filter_fx_mix` 在哪**：DIST 的 mix 已经被要求删掉（只在卡片顶部的条上），
   F.FX 的 mix 目前不在抽屉里 —— 确认这是对的，不是漏了。

---

## REV / CHOR / EQ 现状

这三只**没有第一手问题清单**。已知的只有一处历史数据：REV 与 EQ 的题注是全页最长的
（`PRE LOW CUTOFF`、`LOW SHELF G`、`HIGH SHELF G`），而抽屉格宽 72px 是按最长题注定的
（2026-11-15 实测，50px 时 `DELAY 2` 和 `FEEDBACK` 叠成了 `DEEBACK`）。

开工先量，再定：

```bash
ERRA_FX_DRAWER=1 ERRA_SYNTH_TRACE_DRAG=1 ERRA_SYNTH_FX_PEDAL=reverb    # 同理 chorus / eq
```

看 `drawercells placed N of M drawer x y w h`，抓 `detail … pedal 8 / 0 / 4` 的图。
★ `newest_detail` 会拿到最后一只踏板（EQ），**必须按 pedal 号匹配**。

### 重点看三件事

1. **题注重叠**：REV 的五个组（SIZE / CHORUS / PRE FILTER / LOW SHELF / HIGH SHELF）
   在 6 列里挤不挤。
2. **EQ 的 12 格 6 列**：`LOW 4 / MID 4 / HIGH 4`，每格一个旋钮，图的宽度被抽屉吃多少。
3. **CHOR 的 10 格**：它是最早一批"图 + 抽屉"的踏板，可能还留着旧规范（把手、
   chip 样式），需要对齐到现在的。

## 公共层怎么提

追加到 `docs/SHARED_REQUESTS.md`（三组共用），格式见规则文档第三节。

★ 你比另外两组更容易碰到公共层：`FilterResponseView` 和 `FxBandResponseView` 都在
`Visualisers.h` 的共享区段旁边。**判断标准**：改完要不要验十只踏板？要 → 走公共层流程。

## 验收

```
ffxbar bar ... plot ...        F.FX 现在不该出现这一行（条已删）——出现即回归
drawercells placed N of M ...
selftest cut ... -> ... (moved ...)    F.FX 的 cut/reso 拖动 1:1
```

抓图 `python _ws/_fx_chip_shot.py --only ffx`（F.FX）；其余用 `detail … pedal 8 / 0 / 4`。
F.FX 改完额外验一次 **OSC 页的 FILTER 列**（控制口 `page name=OSC` + `snapshot`，
先切页、sleep、再第二次调用带 snapshot）。

## 交付

- commit 前缀 `UI:`，一条提交一件事
- 每项完 → 合 main → 编三目标 → 装 → 抓图 → 交令牌
- 报告写清：改了什么、trace 数字、OSC 页有没有受影响、还需要 erra 拍板什么
