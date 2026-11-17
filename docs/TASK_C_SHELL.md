# 任务 C —— 共享壳（同时是 A / B 的地基）

> 开工先读 `docs/HANDOFF_THREE_WAY_SPLIT.md` 全文——第三节那张锁表就是你的地盘清单。
> 行号是 `main @ a1ee770` 的参考，**按类名搜**。

## 树与分支

worktree `D:/errasynth-ws/fx-c`，分支 `ws/fx-c`。不自建构建树，共用 `C:/osb`。

## 为什么 C 块特殊

A 和 B 都只改自己那几十个类；C 改的是**它们脚下那层**，所以：

- 你的每一次提交都可能让 A / B 的抓图基线失效 —— 改之前先想"这条会不会改到十只踏板的共同外观"。
- A / B 会向你提需求（新的把手形状、新的 chip 变体、字号要一档）。**你做，他们不改。**
- 你的验证成本最高：改 `drawHandle` 的半径要验十只踏板，改 `labelFont` 要验整页。

## 范围

| 文件 | 内容 |
|---|---|
| `Source/ui/Visualisers.h` 1–12426 | `EngineView`（335）/ `fxdrag`（319、11415）/ `WavetableBar`（1056）/ `filterdraw`（10566）/ `fxview`（11046）/ `FilterResponseView`（11499）/ `SweepTrail`（114） |
| `Source/ui/FxPedals.h` | 踏板卡、详情带、抽屉骨架、`FxMixBar`（519） |
| `Source/ui/ErraSynthTheme.h` / `Theme.h` | `metrics::kFont*`、`snapFontSize`、`labelFont`、配色、`ostheme` |
| `Source/ui/Menu.h` / `ControlWidgets.h` | `osui::menu::show` / `showAt`、通用控件 |
| `Source/ui/ErraSynthEditor.h` / `UiFont.h` | 页面路由、页签、缩放、字体族 |

## 待办

1. **`labelFont` 的字号吸附要写进注释并成为全项目共识。**
   `snapFontSize`（`ErraSynthTheme.h:518`）把任何请求吸到五档：`<9.75→9.0`、`<10.75→10.0`、
   `<11.75→11.5`、`<14.25→13.0`、其余 16.0。也就是写 `9.5f` 拿到的是 **9.0**，写 `11.0f`
   拿到 **11.5**。2026-11-17 一次"字太小"的返工就是因为这个：chip 写了 9.5，屏幕上是 6.75px。
2. **`fxview::drawChipPlate` 的铺开范围**：现在 DIST（type chip + OFF/PRE/POST）和 DELAY
   （`TEMPO` / `1/8` / `MONO`）用了；其余踏板还没有图上下拉。A 块把 CHOR/PHAS/FLAN 搬上图之后，
   会需要这套函数——**由你维护它的形状**，A 只调用。
3. **`FxMixBar` 与抽屉的关系**：DIST 的 `mix` 已经只留卡片顶部的条、抽屉里不留旋钮
   （同一个 `distortion_mix`）。其余九只是否照做，需要一次普查 + erra 拍板。
4. **0.75 / 1.0 两档缩放的可读性底线**：图上文字 0.75 时只有 6.75–8.6px。给出一张"最小可读
   字号"表，A / B 都按它取值，不要各自试。
5. `FilterResponseView` 现在有两套用法：OSC 页合并列（保留 name bar，chip 模式）和 F.FX
   （`bar_.setVisible(false)`，曲线占满）。任何改动都要两边都验。

## 验收

- 改共同外观时，抓 FX 十只踏板 + OSC 页 + SAMPLE 页三张整页图对比（`page` + `snapshot`）
- 改 `EngineView` / `fxview` 时，跑 A 块那套 trace（`fxhead` / `fxdelyhead` / `delychips` /
  `selftest … moved …`）确认没退化：`hits` 必须等于 `live`，`moved` 必须等于 `dx`
- `scripts/_acceptance.py` 的 `WANT_CONTROLS = 850` / `WANT_ENGINE_PARAMS = 872`：动到参数
  注册路径时必跑（见 `docs/UI_GAP_BACKLOG.md` 顶部关于计数基数的警告）

## 交付

- commit 前缀 `UI:`（视觉/行为）或 `docs:`
- **改了共享层必须在合并信息里写明"影响 A / B"，让他们知道要重抓图**
- 每项做完 → 合 main → 编三目标 → 装 → 抓图 → 交令牌
