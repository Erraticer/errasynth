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

## 6 换肤即时生效（10-19 晚完成，八页到 0）

**结论**：SKIN 菜单里选中一个皮肤，窗口立刻变，不用重开，**而且和直接启动在那张皮肤上
逐像素相同**。改动落在 `ErraSynthEditor::switchSkin()` + `applySkinChange()`；切换失败会把
上一个皮肤读回来并回滚（trace 里写 `skinswitch refused`，弹窗只在菜单路径上出）。

### 6.1 怎么验（不需要鼠标）

| 环境变量 | 作用 |
|---|---|
| `ERRA_SYNTH_SKIN=<name>` | 启动就穿这个皮肤 |
| `ERRA_SYNTH_SKIN_SWITCH=<name>` | 启动后约 200ms 自动切到它（走 `switchSkin`，和点菜单同一条路） |
| `ERRA_SYNTH_TAB=<name>` | 直接落到某一页（`PluginEditor.cpp:181`） |
| `ERRA_SYNTH_TRACE_DRAG=1` | 写 `%APPDATA%\ErraSynth\drag_trace_<pid>.log`，`skinchg` 行就在里面 |

判据是 **C5 的形状**：`A` = 直接启动在目标皮肤，`B` = 启动在另一张再切过去，
`A` 必须等于 `B`。工具 `_ws/_skin_live_sweep.py` 每页拍三张（A / B / A 再来一次的**噪声对照**），
报 `AB 减 AC`——只因为换肤而动的像素，它必须为空。

**为什么要第三张**：这窗口里有会动的东西。同一份二进制、同一组参数连开三次，
ROLL 的红播放头分别停在 x=961 / 834 / 1152，顶栏活动灯也会闪。两拍对比会把
"闪在哪儿"记成缺陷（实测噪声 580 px 就全是这些）。三拍相减才是换肤本身的账。

### 6.2 结果（NeuLight → Classic，逐页）

默认巡的是 7 页（`SWEEP_TABS` 的默认值）。第 8 页 ROLL 单独跑——它的红播放头在
`AB 减 AC` 里永远消不掉（见 §6.3），只能人工读矩形，所以不放进能当闸门用的那张表。

最终基线（`tol 6`，顶栏指示灯区域单列一栏）：

| 页 | AB | 噪声 | 不可解释 | 指示灯 | 判 |
|---|---|---|---|---|---|
| OSC | 0 | 0 | **0** | 0 | ok |
| MATRIX | 0 | 0 | **0** | 0 | ok |
| SAMPLE | 0 | 0 | **0** | 0 | ok |
| FX | 0 | 0 | **0** | 0 | ok |
| MODULES | 0 | 137 | **0** | 0 | ok |
| REC | 0 | 0 | **0** | 0 | ok |
| PRESETS | 0 | 2746 | **0** | 0 | ok |

**7 / 7 通过，而且 `AB` 全是 0** —— 换完肤的窗口和"启动就直接穿这张皮肤"的窗口
**逐像素相同**，不是"差得不多"。反方向（Classic → NeuLight）与纯配色轴
（Classic → C5Red）早前量到 100 px / 1 px。

早期用 `tol 0`、还没把指示灯单列时，同一台机器上量到的**原始**数字。留着是因为
它们决定了上面那些判据为什么必须存在：

| 页 | 原始不可解释 | 是什么 |
|---|---|---|
| SAMPLE | 3 | 3 个孤立单像素，通道差 1（`#24282c`↔`#25292c`），波形边缘 AA |
| FX | 176 | 全在顶栏指示灯 `x1513..1529 / 1564..1571, y19..23` |
| OSC | 1 | `(567,345)`，一段发光尾巴的边缘，三通道差 `(0,5,3)` |
| ROLL | 2535 | 一条 4px 红播放头线（`#dd6262`），每次启动位置不同（实测 961 / 834 / 1152） |
| PRESETS | **1 613 081** | 换肤**根本没执行**，窗口还穿着源皮肤——不是缺陷，是工具当时没有判据 |

### 6.3 三条判据（凭什么可以忽略那些数字）

都写在 `_ws/_skin_live_sweep.py` 里，不是靠人眼一次一次看：

| 机制 | 挡掉什么 | 为什么敢挡 |
|---|---|---|
| `TOL = 6`，Δ亮度 ≤ 6 不计 | AA 边缘、发光尾巴 | 换一个槽位的色差是几十个单位，人看得见；2~3 个单位看不见 |
| `LAMP_BAND` 单列一栏 | 顶栏两个指示灯的相位（琥珀色电平条 + 会脉冲的红叉） | C 只拍一次，抓不住脉冲两次。**但它是"报出来"不是"悄悄扣掉"**：一栏一个数，区域若漂了会立刻显示成异常大的数字 |
| B 那次打开 trace，读本 pid 日志里的 `skinchg "<目标>"` | 换肤没执行的那一次 | 没有这条，`PRESETS 1 613 081` 会被当成绘制缺陷追一整轮，去找一个不存在的 paint bug |

ROLL 的播放头**不设白名单**：它是一条 4px 竖线，形状一眼可辨，靠矩形读，不靠坐标猜。
白名单会连"真残留恰好落在同一格"一起藏掉，而且布局一动就烂。

### 6.4 五类坑（同一个问题的五种长相）

按"最难发现"排序。共同点：**都是某个颜色在某个时刻被按值抄走，此后没人再抄一遍。**

| # | 长相 | 根因 | 修法 |
|---|---|---|---|
| 1 | 面板之间的缝、页面左右留白，整块留着旧底色 | `TabbedComponent::paint` 先填 `backgroundColourId`，**再在内容区上盖一层 per-tab 颜色**（`juce_TabbedComponent.cpp:256`）；后者是 `addTab(name, osui::kPageBg, ...)` 按值存的 | `applySkinChange` 里 `setTabBackgroundColour` 重写每一页。⚠ 只设 `backgroundColourId` 会停在 29 652 px 不动（实测），因为被上面那层盖住 |
| 2 | 某类按钮整片变浅/变深 | `refresh()` 里 `if (style().neu) { setColour(...) }` —— **只写进去，不写出来** | 改成二选一，flat 侧读 `getCurrentColourScheme()`（V4 的默认本来就从 scheme 抄，`juce_LookAndFeel_V4.cpp:1345`） |
| 3 | 一行文字整体偏色（表头、caption、组标题） | 裸 `setColour(id, kSlot)`，**没走 `osui::skinColour` ⇒ 没记录槽位**，`refreshSkinTree` 无从恢复 | 换成 `ostheme::skinColour` |
| 4 | 只有 ComboBox 的文字暗一档，背景和描边都正常 | `ComboBox::colourChanged()` 把 `textColourId` 抄进内部 Label（`juce_ComboBox.cpp:405`），而它只在 **ComboBox 自己被 `setColour`** 时触发；写 LookAndFeel 的 map 不算 | 在 `refreshSkinTree` 末尾把 LookAndFeel 的当前值**推回 ComboBox 自己**（读 `getLookAndFeel()`，不能读 `findColour()`——否则把自己刚推的旧值又取回来）。⚠ 千万别顺手 `sendLookAndFeelChange()`，见下 |
| 5 | 搜索框的占位文字 "search" 偏色 | 占位色不是颜色属性，是 `setTextToShowWhenEmpty(text, colour)` 的**实参**，`skinColour` 没有键可以记 | 在该页的 `refreshSkinColours()` 里重算一次（和旁边的 `setFont` 同一个理由） |

**第 4 条的岔路（本次唯一一次自我纠错）**：最直觉的修法是
`body_.sendLookAndFeelChange()` ——「换肤本来就是一次 LookAndFeel 变更」。它是错的：
`Slider::lookAndFeelChanged()` 会把 `getSliderTextBoxFont()` 重套到每一个旋钮读数框，
于是"切过去"的字体和"启动就在那儿"的字体不一样，实测差 **4896 px** 字重。

它尤其危险，因为**最常见的 A/B 组合恰好盖住它**（源=NeuLight、目标=Classic，两条路最后
都用了同一张表的字体）。能照出它的对照是 **源=C5Green → 目标=C5Red**。这件事
`applySkinChange` 上方那段既有注释里本来就写着，我是在加了调用之后才读到的 —— 所以
那条注释现在也补了一句：颜色变更不许夹带字体变更。

**已知仍要重开才生效**：字体（`setFont`）。这次没碰。

### 6.5 工具

`_ws/` 在 `.gitignore:78` 里（本地草稿区），所以这四个脚本**不在仓库里**——换一台机器
就得重写。它们的判据都写在上表 §6.3 里，重写时照抄即可。

| 文件 | 干什么 |
|---|---|
| `_ws/_skin_shot.py` | 拍一张（`PrintWindow`，必在同进程里拍） |
| `_ws/_skin_drive.py` | **真点**设计器并断言结果（25 次点击，见 §7.4） |
| `_ws/_skin_live_sweep.py` | 多页 A/B/C 三拍巡检，出上表；`SWEEP_TABS / SWEEP_FROM / SWEEP_TO / SWEEP_TOL` 可配，非零退出码即判失败 |
| `_ws/_skin_diff_report.py` | 两张图的差异 → 矩形 + 两侧实际颜色（先看形状再猜代码） |
| `_ws/_skin_cache_scan.py` | 静态列出所有 `setColour`，区分"每次都跑"和"只在构造跑" |

⚠ 抓图会偶发 `window went back to (0,0)` / 抓到早期 0×0 窗口（standalone 启动期换
top-level 的老毛病）。遇到就重跑那一次，**别当成代码缺陷**——这次为此白查了两轮 ROLL。
巡检里面已经加了"6 次重试 + settle 后重解析窗口"。

---

## 7. 设计器改版（873 → 2480 行）

### 7.1 结构：三栏 + 底部条带

```
┌ SKIN DESIGNER   NeuLight · 59 slots · 3 changed      ┌──────────────┐
│ ┌────┬──────────────────────────────┬────────────────┤ 大色块 + hex  │
│ │ 01 │  按用途分组的卡片 / 区域列表  │ WHOLE│SECTION  │ 作用 + 计数   │
│ │PAL │  （可滚动）                   │ 色域 + 色相 + 滑块 │ 复制/粘贴/回出厂│
│ │ACC │                              │                │               │
│ └────┴──────────────────────────────┴────────────────┘
│ PREVIEW  [缩略图 + A/B 对比线]   变更清单（列优先）
└ 名字输入 · SAVE · SAVE AS · REVERT · OPEN FOLDER · CLOSE
```

五个视图（`View`）：`PALETTE`（按用途 7 张卡）/ `ACCENTS`（17 对，一卡一对）/
`SECTIONS`（15 行覆盖度）/ `SHAPE`（三张全宽卡）/ `ALL 59`（6 列平铺）。

**卡片分组按"用途"而不是按文件里的 section** —— 同一个 section 的颜色在界面上
并不相邻使用，按用途分组才对应"我想改面板底色"这种真实问题。

### 7.2 两个写入口，契约写在按钮上

| 作用域 | 写到哪 | `RESET` 的含义 |
|---|---|---|
| `WHOLE` | `ostheme::table()[slot]` | 出厂值（`defaultTable()`） |
| `SECTION` | `sections()[s].colours[slot]` | **`0` = 继承**，不是把全局值抄进去 |

后者写错不会立刻看出来：值一样、图也对，但那个区域从此不再跟随全局。这条
`Theme.h` 的 `SectionOverride` 注释里本来就写着，界面改成两个按钮之后它变成了
一个**能被点出来的**契约，所以 §7.4 的测试专门盯它。

### 7.3 缩略图的归属表不是手写的

`capturePreview()` 拍 `body_` 的同时遍历子树，读 `skinColour` 写进去的
`erraSkin.<slot>` 属性 —— 实测 808 个组件。点图选色的"最内层命中"规则就在这张
表上，不需要第二份"哪个控件用什么颜色"的清单（那种清单一定会烂）。
拍照前临时 `setVisible(false)` 且中间不 repaint，屏幕上不闪。

### 7.4 交互怎么验（`_ws/_skin_drive.py`）

截图只能证明画出来了。**点一个色块会不会真的选中它、SECTION 写的是不是区域那一
层、RESET 写的是 0 还是全局值 —— 三件事在图上都看不见。**

`ERRA_SYNTH_SKIN_DESIGNER_DEBUG=1` 时设计器写两个文件到 `%TEMP%`：

- `skindesigner_rects.json`：每个可点控件的位置（**客户端像素**）+ 缩略图命中图
  + 快照尺寸；
- `skindesigner_state.json`：每次编辑后的状态，**直接读 `ostheme`**，所以
  `tableHex` / `overrideA` 两层并排可见。

脚本瞄前者、断后者。`DRIVE_ONLY=copy_paste_layers` 可只跑一段。

> ⚠ **坐标系踩了四次**，别再走：① 覆盖层的**父级没有** UI 缩放（读到 1.0 而窗口
> 按 1.5 画）；② `localPointToGlobal` 给的是 JUCE 全局坐标，和 `ScreenToClient`
> 不是一回事；③ 拿 `getTopLevelComponent()` 当锚点**不稳定**（有时是 body、有时
> 是窗口，两次运行映射就变了）；④ 连 `peer->globalToLocal()` 出来的也是**逻辑**
> 像素，还要乘 `peer->getPlatformScaleFactor()`。现在由设计器自己算完再发布，
> 脚本不做任何换算。

---

**给新会话的第一句**：「读 `docs/SKIN_START.md`，然后我们开始优化皮肤系统。先告诉我今天它长什么样。」
