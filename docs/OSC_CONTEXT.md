# OSC 界面 · 交接文档

> 给新会话读的第一份文件。带它进来就够开工，不用翻历史。
> 生成于 2026-10-18 17:07，对应 HEAD `f0fe740`。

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
| `kTrainHeaderH` | 30 | 2890 |
| `kCompactH` | 18 | 2786 |
| `kPictureMaxH` | **109** | 2960 |
| `kTrainChipH` | **20** | 2818 |
| `kFrameBarH` | **18** | 2829 |
| `kTrainSecondaryH` | 49 | 2787 |
| 页面高 | **311** | — |
| 列宽 | 246 × 3 + 266 | `PanelLayouts` 431 |

**当前账面**：30 + 18 + 109 + 20 + 49 + 34 = **260**，剩 **51**。
⚠ 但截图显示**页签下方还有约 45px 空当**，说明真实分配与账面不一致 —— 这块没查清。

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

## 5 未决（都在 OSC 上）

**A. 模块开关圆点不显示**

`WavetableBar` 名字条左边那个 on/off 点。trace 统计：

```
3  bardot w=252 whole=1 dot=22 0 14 24 comp=1   ← SAMPLE 的条，有位置
3  bardot w=252 whole=1 dot=0 0 0 0   comp=1
1  bardot w=614 whole=0 dot=0 0 0 0   comp=1
```

**`w=56`（OSC 列的条宽）一次都没出现** ⇒ OSC 的 `WavetableBar` 从没被 `layoutStrip` 布局过
⇒ `ModuleColumn::nameBar()` 对 OSC 应该是 null。

**下一步**：查 `ModuleColumn` 构造里 `nameBar_ = &wave->nameBar()` 那段为什么对 OSC 没生效。
**不要**再从 `paint` / 颜色 / 尺寸找 —— 那些值都验证过是对的。

**B. FRAME 调制带**

已挪到条外（条 14 + 轨道 4）。**只有波表 ≥ 2 帧时才画**（`frames_ <= 1` 直接 return，空表没有帧轴）。
验证要先加载一个真实波表。

## 6 构建 / 装机

```powershell
# 顺序不能变：先 commit，再 configure（戳会写进 exe），再构建
powershell -File _ws\_build3.ps1 -BuildTree C:\osb      # 三目标串行
cp C:/osb/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe D:/errasynth/
cp .../VST3/.../ErraSynth.vst3 D:/errasynth/  +  %LOCALAPPDATA%/Programs/Common/VST3/ErraSynth.vst3/Contents/x86_64-win/
```

**验收**：`_ctl` 控制端口（TCP 换行 JSON）+ `ERRA_SYNTH_TAB=OSC` 抓图。

## 7 FILTER 列（顺带记下，今天没动）

- **两处空当**：`FILTER 1/2` 页签下约 45px；第二排 `FILTER INPUT` 是个空槽
- `filter_input` 在 `PanelLayouts.h:331` 的 TYPE 组，**是 switch 不是旋钮**，现在被画成灰盘
- 曲线被 `kPictureMaxH = 109` 卡住，但**下面还有空间**（账面上 51）

---

**给新会话的第一句建议**：「读 `docs/OSC_CONTEXT.md`，然后我开始改 OSC 界面。」
