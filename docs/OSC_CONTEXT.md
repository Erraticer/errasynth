# OSC 界面 · 交接文档

> 给新会话读的第一份文件。带它进来就够开工，不用翻历史。
> 生成于 2026-10-18 17:07，对应 HEAD `f0fe740`。
> **10-18 夜更新**：当晚又走了十几笔（圆点 / 四层对齐 / FILTER 重排 / 调制区瘦身 /
> 未被读取的旋钮降亮）。第 4/5/7/8/9 节按当晚实测重写过，第 1 节的提交表只剩
> 当天下午的，**当晚的提交看 `git log --oneline -30`**。

## 1 今天的提交（main，按时间）

| sha | 内容 |
|---|---|
| `ae9dc5d` | CEN 恢复连续取值（不再是只有 -100/0/100）+ 单位 `°` `%` + 标签回 `SEM`/`CEN` |
| `f9b0ff4` | **修 `-100` 显示成 `-10`** —— 真因在 `displayText()` 的字符预算 |
| `7d442f6` | FRAME 调制带挪到条外（14 控件 + 4 轨道） |
| `35e1ccd` | **修 FRAME 条被挤出布局** —— `kTrainChipH` 16 → 20 |
| `f0fe740` | （他人）合并 `ws/fx-ui`：下拉框高 22→30 |

## 2 文件地图

| 文件 | 里面有什么 |
|---|---|
| `Source/ui/ModuleTrain.h` | `ModuleTrain`（四列）+ `ModuleColumn`（一列）+ `buildCompactRow`（四条读数）+ 所有 `k*` 常量 |
| `Source/ui/Visualisers.h` | `WaveFrameBar`（FRAME 条 + 调制带）、`WavetableBar`（名字条 `‹ Init ›`）、`WaveView` |
| `Source/ui/ControlCells.h` | `KnobCell` —— 旋钮 + 读数条（标签/值/单位）+ 调制带 |
| `Source/ui/ControlWidgets.h` | `ControlKnob` —— Slider 本体 + `displayText()`（字符预算） |
| `Source/ui/ModDrag.h` | `ModDropTarget` —— 投放、右键菜单、`makeModRing` |
| `Source/ui/PanelLayouts.h` | 各列的参数分组（`filterPairColumn` / `sourceColumnWidths`） |

## 3 垂直布局常量（`ModuleTrain.h`）

| 名字 | 值 | 行 |
|---|---|---|
| `kTrainHeaderH` | **27**（名字行间距 6→3 后） | 2890 |
| `kCompactH` | 18 | 2786 |
| `kPictureMaxH` | **109** | 2960 |
| `kTrainChipH` | **20** | 2818 |
| `kFrameBarH` | **18** | 2829 |
| `kTrainSecondaryH` | 49 | 2787 |
| 页面高 | **311**（15px 试过给页面，又还给 dock 曲线了 —— 见 §8） | — |
| 列宽 | 246 × 3 + 266 | `PanelLayouts` 431 |

⚠ 这一节原来还有一行"账面 260 / 剩 51"的加法，**已作废**：那 260 把一段早已
删除的 dock header 也算了进去（真实是 256）。`kTrainHeaderH` 也从 30 改成了 27
（名字行间距 6→3），所以列底那段约 34px 的空当**至今没人重算过**。要查就从
`ModuleColumn::resized` 逐行减一遍，别拿旧数字当依据。

（10-18 试过把这 15px 停在页面上，结果就是这段空当涨到 49px —— 因为 train 的列
堆不到那么高，多出来的全在最后一排旋钮底下。见 §8。）

## 4 今天踩过的坑（全部已验证过）

1. **`displayText()` 按控件宽度预算字符数**。bar 模式下旋钮 `setVisible(false)`、宽 0 ⇒ `charsFitting(0)` 只给 3 字符 ⇒ `-100` 变 `-10`。
   **修法**：`displayText(raw, widthPx)` + `readoutTextFor(width)`。**别再改字号或 rect 宽度**。
2. **`SyncCell` 不会自己轮询**。继承了还要宿主每轮调 `syncFromEngine()`，否则状态永远是空的。
3. **`ModDropTarget` 的 `paintDropMark` 要自己调**，否则「能接住但看起来不能」。
4. **改控件固有高度必须同步布局预留**。`kFrameBarH` 与 `kTrainChipH` 是一对（`chipH >= frameBarH + gap`），只改一个就会把控件压成零高。
5. **`ModDropTarget` 构造第 4 参要 `ostheme::ThemeColour`**，而 `osui::kAccentOsc` 是 `Accent` ⇒ 必须 `.base`。
6. **`ERRA_SYNTH_TAB` 只认新页签名**：`AI / OSC / SAMPLE / FX / MODULES / MATRIX / ROLL / REC / PRESETS`（旧名 VOICE/EFFECTS/ADVANCED 也保留）。
7. **trace 用 `ERRA_SYNTH_TRACE_DRAG`**（不是 `ERRA_TRACE`），输出到 `%APPDATA%/ErraSynth/drag_trace_<pid>.log`。
8. **抓图必须用 `ERRA_SYNTH_TAB=OSC` 启动**。点页签坐标不可靠（今天点了五次全落空）。
9. **`°` 要用 `juce::String::fromUTF8("\xc2\xb0")`**，`const char*` 直接给会打成 `Â°`。
10. **只 touch 一个 .cpp 的增量构建不可信**。改的是头文件里的 inline 代码时，
    别的编译单元不会重编，链出来的是旧版本 —— 表现就是「改了没生效」。
    装机前一律 `touch Source/*.h Source/ui/*.h Source/*.cpp Source/ui/*.cpp`。
11. **抓图前先读 `D:/errasynth/INSTALLED.json` 的 `build_tree`**。`C:/osb` 与
    `D:/osb-ws_fx-ui` 是两个构建树，混用会得出互相矛盾的结论（有过一次）。
12. **合成鼠标点击在这台机器上送不进窗口**（`SetCursorPos` + `mouse_event`、
    `SendInput`、附带的 nudge 都试过；trace 里连 `mouseDown` 都没有）。
    要验一个「点一下会怎样」的状态，加一个临时环境变量钩子，验完删掉。
13. **`kFitOverrides` 按 `endsWith` 匹配**。改 caption 加一条 `"sync"` 会同时改掉
    `delay_sync` / `chorus_sync` / `phaser_sync`。要按前缀限定。
14. **同一个仓库可能有两个 agent 在干活**。合并前 `git diff --cached --stat`
    看有没有别人留下的暂存（有过一次，merge 起来像干净的但内容在 index 里），
    先 `git update-index --refresh` 清掉 touch 造成的假脏。main 上还常年挂着
    网站线（`site/`）的未提交改动 —— 提交时只 `git add <具体文件>`。
15. **`ostheme::ThemeColour` 没有 `.base`**；`osui::kAccentOsc` 之类是 `Accent`
    （有 `.base`）。构造控件要 `ThemeColour` 时传 `accent.base`。

## 5 未决（都在 OSC 上）

**A. 模块开关圆点不显示 —— 已结，结论与本文原写法相反（10-18 夜）**

不是 `nameBar()` 为 null，也不是布局没跑。`paint()` 里点先画、plate 后画：

```cpp
if (moduleDot_ ...) { 画点 }        // 第一步
if (! wholeBar_) return;
g.fillRoundedRectangle (r, 4.0f);   // 第二步：kWidgetBg 不透明，把点擦掉
```

所以 OSC 列一直有 `md=1 dot=22 0 14 24 on=1`，屏幕上却没有 —— SAMPLE 页不开
plate，那里的点才一直可见。修法：把画点拆成 `paintModuleDot()`，在 plate 之后
调用（`6692a01`）。

本文原来那段 trace 结论是从一个中间态推出来的，落盘到 main 的代码是通的 ——
**下次写"未决"时先回头复核一次再下判断**。

**B. FRAME 调制带 —— 已做（10-18 夜）**

不再是条外的一条细线：区间画在轨道内部、半透明、压在手柄下面
（`moddrag::paintModBands`），没有连接时什么都不画。轨道与 FILTER 的 CUTOFF 条
同为 `full.reduced(4,3)`（12px），手柄同为 9px + 2px 圆角。
锚点是**用户拨的值**（raw），不是被调制推着走的现值 —— 用 driven 当锚点会让
整条带子随 LFO 平移（已修，`af7acc5`）。复现必须**按住一个音**，否则
driven == raw。

## 6 构建 / 装机

```powershell
# 顺序不能变：先 commit，再 configure（戳会写进 exe），再构建
powershell -File _ws\_build3.ps1 -BuildTree C:\osb      # 三目标串行
cp C:/osb/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe D:/errasynth/
cp .../VST3/.../ErraSynth.vst3 D:/errasynth/  +  %LOCALAPPDATA%/Programs/Common/VST3/ErraSynth.vst3/Contents/x86_64-win/
```

**验收**：`_ctl` 控制端口（TCP 换行 JSON）+ `ERRA_SYNTH_TAB=OSC` 抓图。

## 7 FILTER 列（10-18 夜改过，本文原来的三条都已结）

- `FILTER INPUT` 那个灰盘**不是旋钮**：它是滤波器的音频入口
  （`filters_module.cpp:29` 的 `plug(..., FilterModule::kAudio)`），Vital 从没给它
  画过控件。控件已删（参数保留）。
- 页签下那块空当是 `kCompactH`（18px，每列都预留、只有振荡器用读数格填）。
  现在 FILTER 的**模型条** `‹ Analog : 12dB ›` 搬进去了，曲线 69 → 109。
- `OSC1..SMP` chips 下移一行，与 OSC 的 `TONE | SHAPE` 同线；CUTOFF 从旋钮改成
  条带上的横条，与 FRAME 条同线；旋钮五格 3+2，第 2 格是 FORMANT 开关
  （非 formant 模型时那格放 CUTOFF）。
- `formant_resonance` 改名 **PEAK**（这一列已经有一个 RESO，而 formant 模型下
  那个 RESO 根本没接线）。
- **已决定**：列底那段空当不再想办法填。页面高度试过 326（空当 49px，看着像页面
  没长满），10-18 把 15px 还给 dock 曲线后回到 311（空当约 34px），这是可接受的
  余量 —— 它防的是密集页出滚动条（见 §8）。

## 8 高度是一本账（改 dock 前必读）

`kHeight = 34 + 24 + kPageHeight + kDockHeight + 76`，而
`WavetableEditorPage.h:201` 有 `static_assert (kTimelineH >= 132)`，
`kTimelineH = kHeight - 564` —— 时间轴是**余数**。

**规则：动 dock 的高度，必须成对动 `kPageHeight`，`kHeight` 保持 701。**
10-18 把调制块的标题行并进页签行（省 15px），直接减 dock 就撞了这条 assert。

但**这 15 最终给了曲线，不是页面**（`kPageHeight` 回到 311、`kDockBlockCurveH`
78 → 93）。原因是实测出来的：train 的列是**自上而下堆、图片有上限**，所以页面
多高都变成最后一排旋钮**底下的空带** —— 在 OSC 页看得最清楚（列早早结束，下面
一条什么都没有）。曲线是每次塑形都要看的东西，那条空带只看一次。所以：

| 值 | 数 | 备注 |
|---|---|---|
| bar + tabs | 34 + 24 | |
| `kPageHeight` | **311** | 回到它算术写定时的值 |
| `kDockHeight` | **256** | 4 + block 218 + 4 + chips 26 + 4 |
| `kDockBlockH` | **218** | 4 + header 18 + 3 + **curve 93** + 4 + main 56 + 2 + dim 34 + 4 |
| keyboard | 76 | |

实测（`ERRA_SYNTH_TRACE_DRAG=1` 的 dump）：三块 block 都是 346×218，
`main` 行 y=662（340×56）、`dim` 行 y=720（340×34）**加高前后一个像素都没动**，
曲线 72 → 87。也就是说这 15px 全落在曲线上，没有任何一行旋钮被挪动 —— 这是验
收这类的正确判据，比看截图可靠。

⚠ `docs/` 里的 dump 只印 dock；页面侧（train 的列底余量）没有埋点，只能靠
`kPageHeight` 的算术推。要给页面也加 trace，得在 `ModuleTrain` 里补。

## 9 这条线还在的长尾

- dim 带 34 → 22：要先把 caption 挪进 tooltip，`Trigger` / `Tempo` 这类值不能自解释。
- 单帧波表的 FRAME 条仍是一条空槽（`frames_ <= 1` 分支）。
- FILTER 的曲线还不能拖（`fxdrag::apply` 已实现，`setEditable` 没开）。

---

**给新会话的第一句建议**：「读 `docs/OSC_CONTEXT.md`，然后我开始改 OSC 界面。」
