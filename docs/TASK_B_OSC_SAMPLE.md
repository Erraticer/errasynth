# 任务 B —— OSC + SAMPLE

> 开工先读 `docs/HANDOFF_THREE_WAY_SPLIT.md` 的第一、三、四、五、六节。
> 行号是 `main @ a1ee770` 的参考，**按类名搜**。

## 树与分支

worktree `D:/errasynth-ws/fx-b`，分支 `ws/fx-b`。不自建构建树，共用 `C:/osb`。

## 范围（只改这三处）

| 文件 | 区段 / 类 |
|---|---|
| `Source/ui/Visualisers.h` | `WaveView`（3085）/ `EnvCurveView`（4991）/ `LfoCurveEditor`（6297）/ `ZonePicker`（7111）/ `SampleView`（7303）/ `RandomShapeView`（10178）/ `PerfGlyphView`（10484），以及 `TtwtPrompt` / `ParamBarCell` / `WaveFrameBar`（2118–3085） |
| `Source/ui/PanelLayouts.h` | `oscColumn` / `filterPairColumn` / `samplePageLayout` / `sourceColumns` |
| `Source/ui/ModuleTrain.h` | 列与视图的装配（FILTER 列的 name bar handOff 在这里） |

## 不要碰

`EngineView`、`fxview::*`、`WavetableBar`、`FilterResponseView`、`FxPedals.h`、
`Theme.h` / `ErraSynthTheme.h` 的字号层级。要改提给 C 块。

**`WavetableBar` 是 B 块最容易被诱惑去改的东西**（采样页的名字条、滤波器列的模型条都用它）
——它的 `setNameChip` 是 C 块 2026-11-17 加的，改它的绘制会同时改到 FX 页的 F.FX。

## 先做一次普查，再动手

这一块**没有 A 块那样的现成待办清单**——A 的清单是 erra 一条条看过图提的，B 的还没有。
所以第一件事是产出这份清单，给 erra 排序：

1. 开 standalone，用控制口把 OSC / SAMPLE 两页各抓一张整页图：
   `python -c "import _ws._ctl"` 那套（`page name=OSC` / `name=SAMPLE`，`snapshot=<绝对路径>`）。
   ★ 一次调用会拍到 mid-resize 的 1060×311，**先 `page` 切页、sleep 1.5 秒、再第二次 `page` 带 snapshot**。
   ★ `ERRA_SYNTH_TAB` 在配了 AI key 时会被 AI 页抢走，只能靠控制口切。
2. 按「可读性 / 冗余 / 缺反馈」三类，把问题列成表（每条附截图裁切），交给 erra 排优先级。
3. 三条已经知道、可以直接验证的：
   - **FILTER 列的模型条**现在是贴字的 accent 文字（无底无边，`WavetableBar::setNameChip`），
     这是 C 块做的，erra **还没看过**。先问他一句要不要保留，再决定后面怎么动。
   - `EnvCurveView` / `LfoCurveEditor` 的把手与命中区没有走到 `fxview::drawHandle`
     （FX 页那套把手是统一的），两处的手感可能不一致。**只许调用，不许改 `drawHandle` 本身。**
   - 采样页在 0.75 缩放下标签密度（0.75 时 9px 字画成 6.75px）。

## 验收

B 块没有 A 块那样的 trace 判据表（`fxhead` / `drawercells` 都是 FX 页的）。可用的：

- 控制口：`hello` / `page name=<标签> snapshot=<绝对路径>` / `set name=<参数> value=<数>` / `list`
- `filterplot …` / `filtercurve …`：滤波器曲线在屏上的位置（合并列那一路）
- `wtname screen …` / `wtdot screen …` / `wtzslot screen …`：名字条与 chips 的屏幕矩形
  （`ERRA_SYNTH_TRACE_DRAG=1` 才打）

普查阶段先建立 B 块自己的判据，**建立过程本身就是交付物之一**。

## 交付

- commit 前缀 `UI:` 或 `docs:`，一条提交一件事
- 普查结果单独一条 `docs:` 提交（`docs/OSC_SAMPLE_AUDIT.md`），让 erra 能直接排序
- 每项做完 → 合 main → 编三目标 → 装 → 抓图 → 交令牌
