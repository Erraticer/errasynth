# 皮肤系统 · 开工入口

> 你要做的事已经有 1300+ 行文档了。**这份是入口**：告诉你先读哪份、哪些数字过期了、现在的真实状态。
> 生成于 2026-10-19 21:50，对应 HEAD `b39a7de`。

## 0 一句话现状

皮肤 = **58 个颜色槽 + 7 个形状参数 + 12 个区域覆盖**，纯矢量现场绘制，**契约 D5 明令不做位图**。
`ThemeColour` 是 **4 字节句柄**（只存槽号，`Theme.h:14-15` 有注释），658 个调用点靠隐式转换拿到 `juce::Colour`。

## 1 读的顺序（别换）

| 顺序 | 文件 | 行数 | 管什么 |
|---|---|---|---|
| 1 | `docs/SKIN_TEXTURE_PLAN.md` | 213 | **意图、分期、待拍板** —— 先明确要不要做 |
| 2 | `docs/SKIN_FORMAT.md` | 582 | `.erratheme` 规格、句柄机制、边界 |
| 3 | `docs/SKIN_ECOSYSTEM.md` | 292 | 契约登记册 **D1..D8**（**D5 = 不做位图，就是要改的那条**） |
| 4 | `docs/SKIN_TEXTURE_HANDOVER.md` | 214 | 坐标地图、坑、器具（**行号已漂移，见下**） |

## 2 ⚠ 行号全部漂移了（那份交接文档写于 10-11）

| 符号 | 文档写的 | 现在实际 |
|---|---|---|
| `ColorId` | Theme.h:49 | **49** ✓ 唯一没变的 |
| `StyleParams` | Theme.h:313 | **324** |
| `SectionOverride` | Theme.h:362 | **384** |
| `ThemeColour` | Theme.h:528 | **582** |
| `applyByName` | Theme.h:903 | **1007** |
| `listSkins` | Theme.h:919 | **1024** |
| `erraSynthSkinsDir` | PluginProcessor.cpp:1187 | **1337** |

**文件行数变化**：`Theme.h` 1090→1207 · `SkinDesigner.h` 802→873 · `ErraSynthLookAndFeel.h` 524→592 · **`Visualisers.h` 8341→12569** · `UiSettings.h` 562→779。

⇒ **一律用 `grep -n "符号"` 定位，别按文档里的行号跳。**

## 3 现状（这次核对过，不是记忆）

**`SkinDesigner` 有入口了**

```
ErraSynthEditor.cpp:4113   bar_.onOpenDesigner = [this] { openSkinDesigner(); };
ErraSynthEditor.cpp:4287   openSkinDesigner();
ErraSynthEditor.cpp:4661   skinDesigner_ = std::make_unique<osui::SkinDesigner>(...);
```

⚠ 记忆里那条「`SkinDesigner` 被 `/OPT:REF` 回收」**需要重新确认** —— 现在有完整入口链，
可能已经解决了。**第一天就该跑一次看它能不能打开**。

**皮肤目录**：`ErraSynthAudioProcessor::erraSynthSkinsDir()`（`PluginProcessor.cpp:1337`），
出厂皮肤在那里播种（`ensureFactorySkin`）。

## 4 可选的优化方向（记忆里的未决，**需要你先定优先级**）

| # | 方向 | 规模 | 备注 |
|---|---|---|---|
| 1 | **贴图化**（`SKIN_TEXTURE_PLAN` 那一整套） | 大 | 改 D5，逐部件可选，矢量仍兜底。窗口期是现在（第三方皮肤 0 张） |
| 2 | **`SkinDesigner` 手感** | 中 | 58 槽网格 + 12 区域下拉，先看它现在长什么样 |
| 3 | **neu 未铺的 5 个页面** | 小~中 | `WavetableEditorPage.h` / `ImportReportPanel.h` / `RemapCurvePanel.h` / `SampleEdit.h` / `ModDrag.h` |
| 4 | **缺键回落** | 小 | 句柄是 4 字节枚举 ⇒ **第三方皮肤缺一个数值键 = 0 = 黑色**，不是默认值 |
| 5 | **`raisedBehind` 零调用** | 小 | `NeuStyle.h:347`，写出来了没人用 —— 删还是用 |

## 5 第一天该做的三件事

1. **打开 `SkinDesigner`**（顶栏该有个入口），确认它能用、看一眼 58 槽的排布
2. **数一下接缝**：`grep -rho "neu::[a-zA-Z]*" Source/ui/*.h Source/*.cpp | sort | uniq -c | sort -rn`
3. **看先例**：`Source/ui/MascotPack.h`（379 行，全篇注释讲为什么这么做）+ `docs/MASCOT_FORMAT.md`
   —— 小人包已经跑通"外部资源 + 可选覆盖"这条路，皮肤可以照抄

---

**给新会话的第一句**：「读 `docs/SKIN_START.md`，然后我们开始优化皮肤系统。先告诉我今天它长什么样。」
