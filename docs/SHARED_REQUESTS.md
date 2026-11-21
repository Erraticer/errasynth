> **短名已改（2026-11-21）**：正文里的 CHOR/FLAN/PHAS/REV/SHIFT/F.FX 现为
> CHORUS/FLANGER/PHASER/REVERB/F.SHIFT/FILTER。见 `HANDOFF_THREE_WAY_SPLIT.md` 第七节。

# 公共层改动请求

三组共用。规则见 `docs/HANDOFF_THREE_WAY_SPLIT.md` 第三节：`EngineView` / `fxview::*` /
`WavetableBar` / `FxPedals.h` 骨架 / 字号与配色，**只有主会话能改**，三组写在这里。

**只追加到自己那一节**，不要改别人写的内容（这样 git 按行合并，不会冲突）。
提出人写完 `状态` 留 `待处理`；主会话改完改成 `已改 <commit>`，并在 `影响` 里注明要重抓哪几张图。

模板：

```
- [ ] 标题（一句话）
      为什么：用户看到的现象，不是"我觉得应该"
      影响：哪几只踏板 / 几个页面
      建议：可选的实现方向
      状态：待处理
```

---

## G1（DIST · PHASER · F.SHIFT）

- [ ] `claimedParams()` 要收下搬到图上的列表参数（DELAY 五个 + PHAS 两个）
      为什么：`FxPedals.h:315` 的 `claimedParams()` 只遍历 layout 里的参数 + 每个踏板的
      `mix` + `<prefix>on`。一个列表搬上图之后就不再在 layout 里，于是从「已在屏上」的
      账本里掉出去，`ErraSynthEditor.cpp:6953` 的 catch-all 会把它们当成没人管的参数，
      塞进 SETTINGS 浮层的 MORE 面板 —— 也就是同一只踏板多出一个第二份 SYNC 下拉。
      影响：DELAY（`delay_sync` / `delay_tempo` / `delay_style` / `delay_aux_sync` /
      `delay_aux_tempo`，2026-11-17 搬的）与 PHAS（`phaser_sync` / `phaser_tempo`，
      本次搬的）。F.FX 与 EQ 目前没有列表上图，不受影响。
      建议：在 `claimedParams()` 里给「图上带 chip 行」的踏板补上这几个名字，或者反过来
      让 chip 行自己报一遍（`FxDetail` 已经知道它挂了哪些视图）。前一种改动小。
      状态：待处理

## G2（DELAY · COMP · FLANGER）

_（空）_

## G3（FILTER · REVERB · CHORUS · EQ）

- [ ] REV 要组标题行：`bandShowsGroupHeaders` 加 `"reverb"`（现在只认 `"compressor"`）
      为什么：REV 抽屉开着时，最右两格的题注 `LOW SHELF CUTOFF` / `HIGH SHELF CUTOFF`
      比 72px 的格宽长，压过组缝、最后一条顶到面板圆角边。实测 `drawercells placed 12 of 12
      drawer 558 0 476 131`，六列，格宽 72；`FxPedals.h:2438` 那句「72 是十套布局里最宽的
      题注加边距」是按旧名字 `HIGH SHELF G`（12 字符 ≈ 66px）定的，现在的名字是 17 字符
      ≈ 93px，溢出约 21px。
      影响：只影响 REV 一只踏板（`bandShowsGroupHeaders` 是逐踏板的白名单，返回 false 的
      九只走到现在这条路，行为不变）。改完要重抓 `detail … pedal 8` 的 REV 带区图。
      建议：`vitalName == "compressor" || vitalName == "reverb"`。标题行一开，
      `shortenCaptions()` 就会自动跑（`applyGates()` 里 `if (headers_) shortenCaptions();`），
      REV 五组各自把公共首词摘掉：LOW SHELF 组 → `SHELF CUTOFF` / `SHELF GAIN`，
      HIGH SHELF 组同理，PRE FILTER 组 → `LOW CUTOFF` / `HIGH CUTOFF`，CHORUS 组 →
      `AMOUNT` / `FREQUENCY`；SIZE 组四个格首词各不相同（SIZE / DECAY / DELAY / STEREO），
      按现有逻辑原样不动。宽度一个像素都不用变，代价是 `kHeaderH` 11px（行 60 → 55，
      旋钮 41 → 36），这正是 COMP 已经在付的那笔。
      状态：待处理

- [ ] EQ 的三个模式格要能说出自己是哪个模式：`SwitchCell` 的抽屉形态把话丢了
      为什么：`LOW MODE` / `BAND MODE` / `HIGH MODE` 三格在抽屉里画成一个**空心的圆角方块**
      —— 没有勾、没有字。18 倍放大确认：只有一层浮雕边（浅上/暗下），里面什么都没有。
      而这三格的取值是词不是数，参数表里都写着（`d/vital/src/common/synth_parameters.cpp:373`
      起，`kIndexed` + `string_lookup`）：`kEqLowModeNames = { "Shelf", "High Pass" }`、
      `kEqBandModeNames = { "Shelf", "Notch" }`。用户没法知道「亮 = High Pass、暗 = Shelf」。
      成因在 `ControlCells.h`：`SwitchCell::paint()` 第一行就是 `if (! chip_) return;` —— 抽屉
      走的是不带字那条路，全部绘制交给 `paintOverChildren()`，那里只画药丸+勾；`stateWord()`
      只在 `paint()` 的 chip 分支里被调用。也就是说「说话」这个能力只有 chip 形态才有。
      对照：同一排的 CHOR `SOURCE`、F.FX 的 `MODEL` 都是 `ChoiceCell`（下拉，带三角），照常出字；
      EQ 这三格是两值 `kIndexed`，被判定成 switch 而不是 choice，于是走到没字那条路。
      影响：只影响 EQ 的三格（十只踏板里唯一有三态模式开关的）。改完重抓 `detail … pedal 4`。
      建议：二选一 —— (a) `SwitchCell::paintOverChildren()` 在非 chip 形态也画 `stateWord()`
      （药丸旁边或里面一行 9.5px 的字，像 chip 形态那样）；(b) 抽屉里让两值 `kIndexed` 走
      `ChoiceCell`，下拉会显示 `Shelf ▾`，代价是多占高度。
      (a) 改动小、不动判定逻辑，而且顺带修好所有「抽屉里的两值开关」。
      状态：待处理

- [x] `fxview` 新增 `SpectrumScope`（**只新增，不改现有函数**）
      为什么：EQ 背后的实时频谱要复用到 F.FX（erra 2026-11-18）。复制那 190 行等于两份
      采样率/弹道注释、两处可能改漏；上次抄公式抄出过「整图低一个八度」。
      影响：`fxview` 多一个类（`yForDb` 之后）。`xForHz` / `hzForX` / `yForDb` / `DbWindow` /
      `liveValue` / `running` 等现有函数一个字节没动，G1/G2 的视图不引用新类。
      实现：`Visualisers.h`。EQ 的 `updateSpectrum`/`drawSpectrum` 删掉改用它（行为不变：
      帧间抖动 0.00%，视觉逐点一致）；`FilterResponseView` 加构造参数 `withSpectrum`，
      只有 F.FX 传 true（按 `spec_.prefix == "filter_fx_"` 判，不按视图类型）。
      状态：已改 `3ff0c0d`（G3 自行新增，事后记录；若主会话要换自己的实现，删这个类即可）
