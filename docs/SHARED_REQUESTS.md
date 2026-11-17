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

## G1（DIST · PHAS · SHIFT）

_（空）_

## G2（DELAY · COMP · FLAN）

_（空）_

## G3（F.FX · REV · CHOR · EQ）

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
