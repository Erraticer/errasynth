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

## 7. 设计器 · 以页面为主导（10-21 重做）

旧版是「按数据分组」：7 张用途卡 + 59 个色槽，底部一条 245×162 的缩略图。问题是
**单位错了** —— 皮肤不是 59 个颜色，是 13 个会被看见的画面。「一个颜色在一页里有
81 处在用」这种事实，分组卡片里无处可写。

### 7.1 结构：页签 + 整页图（1:1）+ 底部色槽条

```
┌ SKIN DESIGNER  NeuLight                          ALL 59 ┐
│ BAR  TABS  AI  OSC  SAMPLE  FX  …  PRESETS  DOCK  KEYS  │ ← 13 个画面，不是 13 个 tab
├────────────────────────────────────────────────────────┤
│            整页图（真实页面组件拍的，1:1）              │
│            点控件 = 选它的色槽；点空白 = pageBg         │
├────────────────────────────────────────────────────────┤
│ osc · 81 places here        ┌─────────┐  hex / 色域     │
│ [■ 4C8DF6  osc      81]     │ 色域图  │  色相 / RGBA    │
│ CHANGES  ─ ─ ─              └─────────┘                │
│ WHOLE SECTION  COPY PASTE RESET                         │
└ 名字 · SAVE · SAVE AS · REVERT · OPEN FOLDER · CLOSE ───┘
```

- **图片是真的**：`pageRoots` 由编辑器给（`bar_`、`tabs_.getTabbedButtonBar()`、
  每个 tab 的内容组件、`dock_`、`keyboard_`），设计器把每一个拍成一张图。13 个
  画面的实测尺寸：BAR 34 / TABS 24 / OSC·SAMPLE·FX·MODULES·MATRIX·REC 311 /
  AI·PRESETS 566 / ROLL 643 / DOCK 256 / KEYS 76（逻辑像素）。
- **高的一页缩放进带子**：ROLL 643 画 0.50x、AI 与 PRESETS 566 画 0.57x，右下角
  标出倍数；311 的六页是 1.00x 不标 —— 1:1 才是常态，因为页面宽正好 1060。
- **点空白 = `pageBg`**：空处不返回「没选中」。一个页面永远有底色，dock 里空着
  会被读成「这窗口坏了」。
- **整页改，不是改一处**：色槽上标着它在这页用了多少处（OSC 的 accent 是 81），
  `SECTION` 写区域层，一次改完这一页的全部 81 处。

### 7.2 两个写入口，契约写在按钮上

| 作用域 | 写到哪 | `RESET` 的含义 |
|---|---|---|
| `WHOLE` | `ostheme::table()[slot]` | 出厂值（`defaultTable()`） |
| `SECTION` | `sections()[s].colours[slot]` | **`0` = 继承**，不是把全局值抄进去 |

切页签即切 `SECTION` 的含义（`range_ = sectionOfPage(page_)`）——否则「这个
SECTION」和「我看的这一页」会变成两个要同步的控件。

### 7.3 这一版踩的四个坑（都量过，别再走）

1. **`drawImage` 会乘当前填充色的 alpha。** `RenderingHelpers::renderImage` 里
   `alpha = fillType.colour.getAlpha()`，而图片上方的分隔线是用
   `line.withAlpha(0.5f)` 画的 —— 于是整张图按 50% 画上去。症状**不像**透明度：
   填充只差 4 个色阶（232,236,244 → 228,233,241），文字核心却从 56 掉到 155，
   看起来就是「这页面发白」。**凡是画图前先 `g.setOpacity(1.0f)`。**
2. **快照要按屏幕密度拍。** 1x 快照在 150% 屏上被拉 1.5 倍；密度用
   `peer->getPlatformScaleFactor()`，不要用
   `getApproximateScaleFactorForComponent`（那个乘的是**用户**缩放，实测给 1.0）。
3. **缩放系数只作用在目标矩形上。** 先用 `imageSize / px` 建矩形、忘了乘 `k`，
   ROLL 与 AI/PRESETS 就会以原尺寸画出去、钻到 dock 底下。
4. **`tabs_` 不是标签条。** 它和前面的页一样高，拍它等于把当前页又拍一遍
   （243 个命中框，和 OSC 一模一样）。标签条是 `tabs_.getTabbedButtonBar()`。

另外：隐藏的 tab 页 `isVisible()==false`，拍前要临时 `setVisible(true)`；未选中
的页沿用前景页的 bounds（ROLL 会只剩前 311px），拍前按 `pageHeight()` 临时改高、
拍完还原；页面自己不画底色（`TabbedComponent` 铺 `backgroundColourId`），所以
在同一个 Graphics 上先 `fillAll(kPageBg)` 再 `paintEntireComponent`。

### 7.4 交互怎么验（`_ws/_designer_drive.py`）

截图只能证明画出来了。**点控件会不会选中它、点空白是不是 `pageBg`、`SECTION`
写的是不是区域那一层、切页签是不是连图带作用域一起换 —— 图上都看不见。**

`ERRA_SYNTH_SKIN_DESIGNER_DEBUG=1` 时设计器写两个文件到 `%TEMP%`：

- `skindesigner_rects.json`：图片矩形 / 缩放倍数 / 每个可点控件的命中框（**客户端
  像素**，含深度）/ 按钮与页签位置；
- `skindesigner_state.json`：每次编辑后的状态，**直接读 `ostheme`**，所以
  `picked` / `activeName` / `countHere` / `range` 两层并排可见。

`ERRA_SYNTH_SKIN_DESIGNER_DUMP=1` 额外把拍到的图写成 `pgimage_<页名>.png`，用来
分辨「图本身淡」和「画上去变淡」—— 上面第 1 条坑就是靠它定位的。

13 个画面的尺寸巡检：`_ws/_sweep_pages.py`（一次进程一个画面，逐个报
`image` / `hot` / `drew` / `scale`）。实测：TABS 24、ROLL 964=643×1.5、KEYS 114=76×1.5，
MATRIX 的命中框到 2197（它在 Viewport 里滚，图是滚到顶的那一屏），PRESETS 与 KEYS
当前 0 命中（PRESETS 空库、KEYS 自己画键盘，两者除底色外暂无可改项）。

> ⚠ **坐标系踩了四次**，别再走：① 覆盖层的**父级没有** UI 缩放（读到 1.0 而窗口
> 按 1.5 画）；② `localPointToGlobal` 给的是 JUCE 全局坐标，和 `ScreenToClient`
> 不是一回事；③ 拿 `getTopLevelComponent()` 当锚点**不稳定**；④ 连
> `peer->globalToLocal()` 出来的也是**逻辑**像素，还要乘
> `peer->getPlatformScaleFactor()`。现在由设计器自己算完再发布，脚本不做换算。

### 7.5 「很多地方点不到」——命中框的三条规则（10-22）

第一版只收**挂了自己色槽**的组件，结果 14 个画面里 5 个几乎全不可点。原因不是
几何算错，是**皮肤覆盖的写法**：大量表面是画出来的，不是组件拼的（钢琴卷帘一条
组件画整张网格、键盘一条组件画所有键、`SubTabStrip` 自己画标签、MatchPage 五张
卡片全在 `paint` 里），这些地方没有任何组件带 `erraSkin.*`。

改动全在 `collect()`，三条规则：

| 规则 | 为什么 |
|---|---|
| **根组件也当一个候选** | 键盘六个槽全挂在根上，只走 children 的话 KEYS 是 2% |
| **没有自己的槽就继承最近祖先** | 一块空隙属于它背后的面板，比 `pageBg` 说得准 |
| **own 优先于 inherited，再看深度** | 否则两钮之间的空条会替旁边的钮回答 |

继承下来的框带 `inherited` 标记：dock 会写「this spot has no colour of its own ·
inherits …」，而透出页面底色的地方（图区、凹槽）写「this spot shows the page
through」—— 那里的底色**就是** `pageBg`，改它真的会变，不是没选中。

另有三处单独的病：

- **TABS 拍的是 334 高的整块**。`TabbedButtonBar` 被布局成 334，标签只占顶部 24，
  拍出来 502 像素里有 480 是空页。`SkinPageEntry::cropHeight` 裁到 24。
- **TABS 一个槽都没有**。标签由 LookAndFeel 画，`LookAndFeel_V2` 问的是
  `button.isColourSpecified()` —— 只看组件自己，**不查父链**，所以往 bar 上记
  一条是无效的（实测无变化）。必须记在**每个 TabButton** 上。
- **MATCH 是五张画出来的卡片**，4.6%。根上记三个槽（`cardBg` / `plotBg` /
  `fieldBg`），一页三档，点哪儿都有归属。

覆盖率（`_ws/_cover_probe.py`，涂色面积 / 图片面积）：

| 画面 | 改前 | 改后 | 画面 | 改前 | 改后 |
|---|---|---|---|---|---|
| TABS | 0% | **100%** | ROLL | 4% | **99%** |
| KEYS | 0% | **100%** | MATRIX | 8% | **99%** |
| PRESETS | 0% | 46% | OSC | 35% | **98%** |
| MATCH | 5% | **100%** | FX | 15% | **97%** |
| SAMPLE | 21% | **100%** | REC | 17% | 90% |
| MODULES | 91% | 95% | DOCK | 29% | 94% |
| BAR | 54% | 60% | AI | 13% | 50% |

剩下不满的三个缺的都是**真空白**（BAR 的按钮间隙、AI 聊天区外、PRESETS 空表格），
点上去选 `pageBg` 是对的。

### 7.6 「跳转的子页面不显示」——结构指纹

子页切了、预设载完了、效果换了，都**不走 `edited()`**（那不是皮肤编辑），于是照片
一直停在上一个页面。`watchShape()` 每 400 ms 走一遍当前页的子组件树（数量 + bounds
的哈希），变了就重拍。400 ms 是「点完子 tab 低头就能看见」和「一次重渲染」之间的
折中。

同一条问题还有两个更直接的原因，见 7.5 的 TABS / MATCH。切页时也会重新导出
rects（`testDumps_ = 3`）—— 之前切页不导，自动化脚本十四次读到的都是 OSC。

### 7.7 三个验收入口

| 脚本 | 回答什么问题 |
|---|---|
| `_ws/_cover_probe.py [页…]` | 这个画面有多少面积点了有归属（并输出 `cover_<页>.png` 涂色图） |
| `_ws/_tab_sweep.py` | 14 个页签逐个真点击，是不是都换到自己的页、图对不对 |
| `_ws/_pick_probe.py` | 按人的直觉点（键盘中间、SOURCE 卡片、FILTER 图），选中的是不是那东西 |

`_designer_drive.py` 仍是主线回归（点控件 / 点空白 / WHOLE vs SECTION / 切页 / ALL）。
它的 `to_client()` 现在是唯一正确的换算：**hit 是页面逻辑坐标，`drew` 是客户端设备
像素，比例 = drew.w ÷ (image.w ÷ px)** —— 用 `scale` 当比例，150% 屏上就差三分之
一屏，点旋钮点到了它左边。

### 7.8 「还有很多小地方改不了颜色」——快照戴错了 LookAndFeel（10-22 晚）

面积覆盖率到了 90%+ 之后用户仍在报同一件事，说明**覆盖率不是判据**：它只问「这个
像素有没有归属」，没问「归属的那个槽改了，这个像素会不会动」。

换成会动的判据：**同一页跑两次，一次原皮肤、一次把 59 个槽全推成洋红，逐像素求差**。

| 差值 | 含义 |
|---|---|
| < 6 | `dead`：槽改了，这个像素没动 —— 完全没有槽 |
| 6–34 | `weak`：动了一点 —— 槽在里面，但被固定的白/黑罩住，肉眼几乎看不出 |
| ≥ 34 | `live`：正常受控 |

脚本 `_ws/_skin_control_probe.py`（全页）+ `_ws/_dead_paint.py`（把 dead 涂青、
weak 涂黄叠在原图上）。两次同状态启动的噪声实测 0.00%，所以阈值不用猜。

**查出来的第一个原因，也是最贵的一个**：

`shoot()` 的离屏绘制拿到的 LookAndFeel 不是屏幕那条路的那一个。页面里的
`TextButton` / `ComboBox` / `ScrollBar` 全部被 V4 的深色方案画了一遍 ——
`LOAD .WASM`、`REFRESH`、模块下拉都是深灰的 —— 而同一个按钮在真实窗口里是皮肤的
`widgetBg`。于是设计器显示的是一张**不存在的窗口**：用户照着深灰按钮去点，落到的是
页面继承来的 `pageBg`，改的当然是别处。

判据只要一次同构建、同 tab、开/不开设计器的对比截图（`_ws/shots_control/live_modules.png`
vs `modules_crop_base.png`）。修法：快照期间把设计器自己的 LAF 借给页面，画完按值还
回去（页面本来没有自己的 LAF，`nullptr` 就是原状态）。

修完逐页 `dead`：MODULES 5.9% → 0.1%，PRESETS 3.5% → 0.3%，REC 1.3% → 0.1%，
ROLL 0.2% → 0.0%，SAMPLE 0.8% → 0.1%，FX 2.7% → 0.9%，MATCH 1.1% → 0.1%。

**第二个原因：`refreshSkinTree (body_)` 只覆盖页面。**

键盘、AI 面板、标签条是 `body_` 的**兄弟**，不是子。改皮肤的走查一直绕过它们，
AI 的输入框（`kCardBg`）留着 828×27 的旧卡片色、键盘两端各 18 px。起点改成
`*this` 就闭了这个类。

**还有一条测量陷阱**：`ERRA_SYNTH_SKIN_DESIGNER_PAGE=X` 只决定拍哪一页，窗口停在
哪个 tab 由 `ERRA_SYNTH_TAB` 决定。页面是懒建的，tab 停在 OSC 时 REC / ROLL /
PRESETS 的控制件还没构造过，洋红自然推不动它们 —— 读到 2~4% 的 dead 其实是伪影。
**测量前把 tab 切到被测页**，否则会去修一个不存在的问题。

这条陷阱自己也犯过一次：`_skin_control_probe.py` 的 tab 白名单里漏了 `AI`，
所以「AI 底部输入条 828×27 一直是 dead」这个结论是假的 —— 窗口停在 OSC，AI 页的
控件根本没构造。补上白名单后同一构建读 **0.0% dead**。**先怀疑量具，再怀疑代码。**

### 7.9 最后两处，和三个容易读错的数（10-22 深夜）

上一轮留下的「尾巴」重测后被拆成两类：真没修的，和**量具读错的**。

修掉的两处（都必须打开 JUCE 源码才找得到，改本工程找不到）：

| 位置 | 根因 | 修法 |
|---|---|---|
| 键盘两端各 18 px | 那 18 px 是 `KeyboardComponentBase` 的 `upDownButtonBackground/ArrowColourId`，和 `MidiKeyboardComponent` 那六个 id **不是一套**；`dressKeyboard` 只写了后者，于是两端退回 `LookAndFeel_V4` 的 `0xffd3d3d3` | 同一函数里补两个 id（`kTextBg` / `kOffText`） |
| PRESETS 搜索框 291×27 | `setColour` 而不是 `ostheme::skinColour`：值写进去了，槽没记下 —— 走查放不回来，设计器里点它落到背后的 `pageBg` | 四处改成 `skinColour` |
| PRESETS 选中的 chip 72×15 | 全工程只有 REC 按钮挂过 `buttonOnColourId`，其余走 `LookAndFeel_V4` 出厂值 | 面 = `headingText`、字 = `headingBg` |

选中 chip 那对颜色是刻意的：**两个颜色互为对比色**，深色/浅色皮肤都不用另做对比
判断。先试过用 `headingBg` 当面，在这个浅色皮肤上选中态和未选中只差 10 级，状态
直接消失了 —— 皮肤改得动，但改完看不出选中。

复验（洋红对照，同状态二次启动噪声 0.00%）：

| 页 | 修前 | 修后 |
|---|---|---|
| KEYS | 2.1% | **0.1%** |
| PREsets / PRESETS | 1.9% / 0.3% | **0.0% / 0.0%** |
| SAMPLE | 0.8% | 0.1% |
| OSC / MATCH / MODULES / MATRIX / REC / DOCK / BAR / TABS | 0.1% | 0.1% |
| AI | 0.0%（上一轮已随 `refreshSkinTree(*this)` 修好） | 0.0% |

**读这几个数要注意三件事**：

1. **`weak` 的 blob 是包围盒，不是实心块**。FX 报的 `135x174` 看着像整块踏板面没跟上，
   实测踏板面 `(221,227,237) → (255,0,255)`，完全 live；weak 的只是 neu 阴影那
   1~2 px 的发丝线。**面积小、位置贴边 = 发丝线；面积大且在控件中间 = 真的没跟上。**
   判之前先在图上取几个像素。
2. **每页都有 0.1%，位置都是 `1587,0 3x465`** —— 那是设计器画面右侧的 3 px 边框
   （`x=1589` 是 `(50,62,68)` 的带底色），不是页面像素。所以 0.1% 是**噪声底**。
3. **同一页在两个不同名字下读数可以差 6 倍**（PREsets 1.9% vs PRESETS 0.3%）。
   差别不在名字，在**时序**：前者截图时库还在 "opening the library..."，页面刚构造完，
   `refreshSkinColours` 还没被第二次调用。这类「刚打开时不对、等一会儿才对」的
   bug 用 `skinColour` 记槽才根治 —— 走查每次都会放回来，不依赖谁在什么时候调了一次。

**仍然在的（都不是 dead，是设计如此或极细）**：FX/OSC/REC/DOCK 的 `weak` 全是 neu
发丝线（合计 0.4~1.9%，改动皮肤后边线颜色只动 6~34 级）；`ROLL` 的 `noise` 是
0.44%，因为音滚页有播放头在动，它**不能**和别的页用同一个阈值判。

### 7.10 FX 页「能改的颜色很少」—— hit 表里只有 6 个槽（10-22 晚）

用户的原话是「FX 页面的颜色可改的好少」。这句不是印象，**可以直接数**：设计器
自己发布 hit 表（`ERRA_SYNTH_SKIN_DESIGNER_DEBUG=1` 写出
`%TEMP%\skindesigner_rects.json`，每项是 `{r, slot, d, i}`），按槽汇总就是这一页
向用户开放的全部颜色。

修前 FX 页一共 **6 个槽**：

| 槽 | 面积占比 | 是什么 |
|---|---|---|
| 12 `pageBg` | 115%（含嵌套） | 十张卡 + 整页 + 细节带，全是 **inherited** |
| 45/46 `accentDistort` | 5.9% / 2.3% | 只有下方细节带里的旋钮 |
| 5 `headingText`、4 `bodyText`、7 `textBg` | 1.5% / 4.8% / 1.1% | 文字 |

十张踏板卡片（每张 99×168）**没有一张有自己的槽**，全部继承 `pageBg`。所以
「点踏板 → 改的是整页背景」，而且十个踏板各自的识别色（chorus 的绿、distort
的粉…）在设计器里根本不存在可点的地方。

**根因**在 `SkinDesigner::collect()`：它只认组件 properties 里 `skinColour()` 写下的
记录。而 `FxPedal` / `FxLed` / `FxDetail` 的颜色全是在 `paint()` 里
`g.setColour (spec_.accent.base)` 直接画的 —— 没有交给 juce 的 colourId，也没有
登记过，于是命中表看到的是十个空矩形。

**修法**是补一个 `ostheme::skinSlot (component, slot, which)`：只记槽、不设色。
不 setColour 是刻意的 —— paint 是当场读表的，皮肤一变自然跟着变；设了反而会往一个
没人读的 id 里写值。登记四处：

| 组件 | 登记 | 为什么 |
|---|---|---|
| `FxPedal`（整卡） | `accent.base`（第 0）、`accent.tip`、`widgetBg`、`pageBg` | 点开就是这张卡自己的色；两个面跟在后面，同一次点击里都能选 |
| `FxLed` | 自己的 `accent` | 灯是 accent 最纯的一处，且 rect 小、命中最准 |
| `FxDetail`（细节带） | `accent` + `widgetBg`，**每次 `show()` 重记** | accent 跟着选中的踏板走，记一次会在换踏板后给出**上一个**踏板的颜色——错答案比没答案更坏 |

**复验（三层，缺一层都不算修完）**：

1. **hit 表**：6 槽 → **25 槽**。十个踏板各自的 accent 全在（29/30 filter、
   31/32 fx、33/34 reverb、35/36 delay、45/46 distort、47/48 eq、49/50 comp、
   51/52 chorus、53/54 phaser、55/56 shift）。
2. **真实鼠标点**（`_ws/_fx_click.py`）：10/10 落到各自 accent，`pageBg` 一次都没出现。
   每张卡的 `picked` 是 `[accent, widgetBg, pageBg, base, tip]`，工具栏 2 列 × 最多
   3 行正好放得下。
3. **端到端改色**（`_ws/_fx_recolor.py`）：把 `chorus` 这个槽推成 `#ffff00ff`，逐像素
   对比两次启动 —— 只有第 0 列（CHOR）变了 1085 px，其余 9 列 **0 px**。截图里
   绿色 MIX 条变洋红，旁边 DIST 的卡片一点没动。

洋红对照的 dead 仍是 0.9%，唯一 blob 还是右侧那 3 px 边框 —— 因为 `skinSlot`
只影响「能不能点到」，不影响「像素跟不跟」。这两件事必须分开测，合起来看会得出
「改了没变化」的错误结论。

**这条方法论比修复本身更值得记**：问「这页能改哪些颜色」，不要看截图，去读 hit 表。
截图只能回答「现在长什么样」，hit 表回答「点得着什么」，而用户的抱怨永远是后者。

---

### 7.11 其余 13 页全扫 —— 十个「表面在画、槽没记」（10-22 深夜）

FX 修完，用户说「过一遍吧」。于是把 7.10 的问法做成量具：`_ws/_page_slots.py`
逐页启动设计器，读 hit 表，再**按最内层优先把整页光栅化成一张槽地图** ——
每个像素只属于一个槽，百分比加起来 100。两件事分开报：

* `owned` = 组件**自己**登记的槽数（这一页的词汇量）；
* 表面归属 = 光栅化后谁占了最大面积（这一页的**真相**）。

**修前 14 页（排序即问题大小）**

| 页 | 盒子 | owned/59 | 最大面积槽 | 判定 |
|---|---|---|---|---|
| AI | 19 | 6 | `pageBg` 85% | **谎报**：日志底是 `fieldBg` |
| OSC | 183 | 6 | `pageBg` 72% | **谎报**：四列卡片是 `widgetBg` |
| SAMPLE | 49 | 4 | `pageBg` 80% | 诚实（`ParamPage::paint` 就是 `fillAll(kPageBg)`），只是词汇少 |
| FX | 122 | 25 | `distort` 42% | 7.10 已修 |
| MODULES | 76 | 5 | **`body` 56%** | **挂错组件**：滚动条拇指的色记在视口上 |
| MATRIX | 202 | 4 | `pageBg` 92% | 诚实（`paint` 只有一句 `fillAll(kPageBg)`） |
| ROLL | 22 | 3 | `pageBg` 95% | **谎报**：网格是 `plotBg` |
| REC | 22 | 5 | `pageBg` 73% | 诚实，空页 |
| MATCH | 7 | 3 | `cardBg` 100% | 诚实，整页一张卡 |
| PRESETS | 30 | 6 | `pageBg` 88% | 诚实（列表底就是页面） |
| BAR | 12 | 3 | `headingText` 41% | **谎报**：顶栏是 `widgetBg`，41% 被最宽的那个 **文字** 槽顶掉了 |
| TABS | 21 | 2 | `pageBg` 90% | 诚实（`TabbedComponent` 的页底就是 `pageBg`） |
| DOCK | 211 | 10 | `pageBg` 65% | **谎报**：ENV/LFO/RND 三块是 `widgetBg` |
| KEYS | 10 | 6 | `keyWhite` 100% | 诚实 |

**判据**：`bg%` 高本身不是 bug —— 一页的底本来就该是 `pageBg`。bug 是
**用别的颜色画面、却登记成 pageBg**：点上去像成功了，改的是背后那一层，
面前这块一动不动。这就是用户说的「改不了颜色」。

**修的六处**（全部是 `skinSlot`，只记槽不设色）

| 文件 | 组件 | 登记 | 说明 |
|---|---|---|---|
| `ModuleTrain.h` | `ModuleColumn` | `widgetBg`(0)、`accent_.base`(1) | OSC 四列卡片；**不记 `accent_.tip`** —— paint 只读 base，给了就是「改了没反应」 |
| `PianoRollPage.h` | `Grid` | `plotBg`(0) | ROLL 网格 90% |
| `AiPage.h` | `Backdrop` | `fieldBg`(0) | AI 日志底 81%（`frosted::base()` 就是 `kFieldBg`） |
| `ErraSynthEditor.cpp` | `ModSourceDock::Block` | `widgetBg`(0)、`family_.colour`(1) | DOCK 三块 |
| `ErraSynthEditor.cpp` | `PresetBar` | `widgetBg`(0)、`headingBg`(1) | BAR 顶栏 + 预设框 |
| `UserModulesPage.h` | **滚动条** | `ScrollBar::thumbColourId` 从 `viewport_` 移到 `getVerticalScrollBar()` | MODULES 的 `body` 56% → 1% |

**复验（三层）**

1. **hit 表复测**（同一构建）：OSC `pageBg 71.5% → widgetBg 71.5%`、DOCK
   `pageBg 65% → widgetBg 56%`、ROLL `95% → plotBg 90%`、AI `85% → fieldBg 81%`、
   BAR `headingText 41% → widgetBg 48%`、MODULES `body 56% → pageBg 59% / body 1%`。
   六页的 `bg` 全部落到 0~9%。
2. **真鼠标**（`_ws/_page_click.py`，只点「没被更深控件盖住」的裸表面）：
   AI 6/6、MODULES 4/4、DOCK 6/6、ROLL 的网格裸点拿到 `plotBg`、OSC 三列裸点
   拿到 `widgetBg`。BAR 因为整页只有 34 px 高，自动化点不进去，只靠表与下面第 3 层。
3. **改槽 → 看像素**（`_ws/_page_recolor.py`）：

| 页 / 槽 | 变化面积 | 含义 |
|---|---|---|
| OSC / `pageBg` | **4.6%** | 只剩缝隙 —— 修前它宣称占 72% |
| OSC / `widgetBg` | **65.4%** | 四张卡片跟着动，链路闭合 |
| ROLL / `plotBg` | **71.6%** | 整块画布（表说 90%，差的是工具栏与琴键栏） |

**量具的三个坑**

1. **同一矩形允许多个槽**：accent 是成对的（base / 第二色），一张卡还记面与色。
   点选只可能拿到第一个 —— 「want `filter2` / got `filter`」不是 bug，判据要放宽到
   「属于这个矩形或它内部的盒子」。
2. **矩形会超出可见区**：钢琴网格是 `2030×1920` 对一页 `1060×311`，从矩形里取的
   自由点可能在页面外面，点上去永远回 `pageBg`。取点必须夹在 `image/px` 之内。
3. **鼠标 harness 会静默失灵**：同一页两次运行，一次全对一次整页回 `pageBg` ——
   那是点没落上，不是代码坏了。每次点击前重新 `foreground`，否则会得出相反的结论。
   **AI 页还完全抓不到截图**（PrintWindow 失败 20 次），所以那页只做表 + 点击两层。

---

### 7.12 59 个色槽开放给 AI —— `skin` 命令族（10-22 深夜）

用户问：「皮肤系统有没有开放接口给 AI，我希望 AI 也可以调控颜色，内置 AI 也是。」

**答案本来是没有**，只有两个窄口子：

| 口子 | 能做什么 | 为什么不够 |
|---|---|---|
| `settings.themeName` | 整套切换皮肤 | 换不了单个颜色 |
| `ERRA_SYNTH_SKIN_EDIT="name=#aarrggbb,…"` | 逐槽改色 | **启动时一次性**，运行中改不了 |
| 手改 `.erratheme` | 什么都能改 | 要重启才看得见；而且写的人得先在头文件里找到那 59 个名字 |

所以缺的不是「文件能不能写」，是**「现在生效」和「我允许写哪些名字」**。这两件事
只有编辑器知道，所以命令族做在端口层、动作落在编辑器上。

**命令（`Source/ControlServer_Skin.cpp`）**

| action | 干什么 |
|---|---|
| `list` | 59 个槽：`name` / `id` / `group` / `use` / `value`，加 `skin`、`file`、`dir`、`skins`、`windowOpen` |
| `get` | 同上按名字取；`names` 收数组也收单个字符串 |
| `set` / `setMany` | 写一个 / 写一批，一次 apply。颜色收 `#aarrggbb`、`#rrggbb`、`[r,g,b]`、`0xAARRGGBB` |
| `reset` | 回出厂表（不是回某个皮肤文件 —— 那用 `load`） |
| `save` | `ostheme::writeFile` 落盘 + 之后窗口穿它；拒绝 `Classic` 这个名字（loader 从不读那个文件） |
| `load` | 复用 `switchSkin`，和 SKIN 菜单同一条路 |

**为什么不是让 AI 直接改文件**：改文件是「下次启动的答案」，而用户说的是「我希望
AI 也可以调控」。调控意味着看得见现在。所以 `set` 只动内存表、`save` 才落盘，
中间那一步由 undo 兜住。

**写入路径只有一条**：`ErraSynthEditor::applySkinColours` → 写 `ostheme::table()`
+ `applySkinChange()`。这就是设计器 `onChanged` 调的那一对，顺序也一样。端口在
socket 线程，所以 `ControlServer_Skin.cpp` 用 `callAsync` + `WaitableEvent` 编组到
消息线程（和 `ControlServer_Pattern.cpp` 同一个理由：`refreshSkinTree` 走的是活的
组件）。**无窗口时**（宿主里实例还在、窗口关了）写表照样生效，回复里
`windowOpen:false` 说明「落地了但没人看」。

**内置 AI 四个工具**：`skin_list` / `skin_set` / `skin_save` / `skin_load`，
走 `dispatchLocal`，和外部 MCP 的 `list_skin_colours` / `set_skin_colours` /
`load_skin` 是同一套命令。undo 快照加了第四类状态（颜色表）：`takeSnapshot` 多读
一次 `skin get`，`restorePlan` 生成 `skin setMany`，按钮会写「12 controls, 3 colours」。
`skin_load` 标 `partial` —— 快照里没有皮肤名，undo 能把颜色还原，还原不了菜单上那
个勾。

**知识侧**：`Source/ai/skills/reference/skin.md`（59 个名字、各画什么、对比度规则、
shape 不在这个口子），`system.md` 加一节 The window（只在用户要求时改、只在认可后
save），manifest 登记。`list` 之所以把 `use`（main 上给设计器加的「四五个字说这槽
画什么」）一起发，就是让模型不必先读文档也知道 `pageBg` 是最大那块面。

**实测**（`_ws/_skin_probe2.py`，Standalone + 真 JSON 端口，逐条打表）

| 断言 | 结果 |
|---|---|
| 59 个槽、值全是 `#aarrggbb`、`osc2`/`shift2` 都在 | ok |
| `pageBg` → `#ff00ff00`，**像素** | 0 → 400 987 / 1 742 742 px（**23.0%**） |
| `setMany` 两个槽一次 apply | `applied:2` |
| 一部分写不进去 | `ok:false` + `applied:1` + `unknown:["nosuchslot"]` + `rejected:{bodyText:…}` |
| `save AIProbe` | 文件落盘、进 `skins`、`skin` 变成它、`file` 指它 |
| `load Classic` | 回 stock（`bodyText` 回到 `#ffd3d6d6`） |
| `reset` | `reset:59` |

**顺手修的一处拼写**：`ostheme::hexOf` 原来走 `toDisplayString`，这个 JUCE 构建
给的是 `FFE0E6EF`（无井号、大写）。读写都通（`normaliseHex` 会去井号、补 ff），
但**程序存的文件和 `resources/skins/` 里手写的示例文件长得不一样**，而 D6 那条
契约是「设计器写的文件和人手写的一样」。现在统一 `#aarrggbb` 小写带井号。

**没做，留给下一档**：shape（圆角、neu 明暗、光向）和 `sections` 分区覆盖没有工具。
它们不是颜色槽，硬塞进 `set` 会让「59 个名字」这个契约破掉。`skin.md` 里写明了
「shape 不在这个口子」，让模型改了不该改的之前先说话。

> 这一段第二天就被推翻了 —— 见 7.13。

---

### 7.13 A → C → B：shape 开口、墨色翻转、sections 可读（10-24）

用户验完 7.12 的 AI 通路后让我审「还有没有改不了的地方」，审出三类漏口，
他拍板「A → C → B，开干吧」。三件事按这个顺序落地。

| 档 | 漏口 | 为什么是漏口 |
|---|---|---|
| **A** | `style` 那 8 个键没有命令 | 深色皮肤只能「深底 + 白高光」，AI 做不出来 |
| **C** | 120 处硬编码 `white`/`black` 墨色 | 把 `keyWhite` 刷深，滚轮上的 C3 **直接消失**，而且逐像素 diff 看不见（消失的正是文字自己） |
| **B** | `sections` 分区覆盖完全不可见 | `set osc` 回 `applied:1`，dock 一动不动，端口里没有一句话解释 |

#### A —— 把 shape 那一半开放

| 加在哪 | 什么 |
|---|---|
| `Theme.h` | `StyleKey` 枚举（shape/radius/shadow/depth/lightBias/light/dark/font）、`styleKeyName` / `styleKeyFromName` / `styleKeyRange` / `styleValue` / `setStyleKey` / `patchBaseStyle`；`applyStyle` 从手写七 if 改成逐键循环 |
| 端口 | 新 action `style`（读，带 8 个键和区间）与 `setStyle`（写）；`list`、`get` 都带上 `style`（`get` 带是为了 undo 快照） |
| 编辑器 | `ErraSynthEditor::applySkinStyle (keys, values)`，返回**落盘键数**而不是错误串 |
| 内置 AI | 第五个工具 `skin_style`；undo 第五类状态 `skinStyle`，经 `skin setStyle` 恢复，按钮写 `a shape` / `N shape settings` |
| MCP | `set_skin_style` |

**两条规则值得记住**：

- `patchBaseStyle` 写全局，然后**只搬那些「继承了该键」的分区副本** —— 判据是「副本值 == 旧全局值」。
  分区自己命名过的键（比如 dock 的 `radius: 3`）必须留着，否则「dock 比页面圆角小」这件事
  会被下一次 `setStyle` 悄悄抹平。
- **`font` 读时给、写时拒**：字族在建窗时解析（`UiFont.h`），写了要重启才生效。拒的时候
  **按名字拒绝**并说明原因，不能静默吞掉 —— 静默会让模型以为改成了。

`setStyle` 的越界值是**拒绝而不是 clamp**：文件解析器 clamp（写文件的人不在现场），
端口上的人是活的，`depth` 悄悄变 6 会让模型相信它调暗了某个其实没动的东西。

#### C —— 硬编码的墨色跟着表层翻转

`ostheme::inkOn (surface, preferred, alpha)`：WCAG 相对亮度算对比比，≥ **3:1** 就用
`preferred`，否则翻到白/黑里更清楚的那一端。3:1 是图形/大字的 AA 门槛，**刻意低于正文的
4.5:1** —— 这样**出厂皮肤上每个调用点都返回它原来写死的那个颜色，画面一个字都不动**，
只有被改过色的表层才会翻。

改了 12 处：PianoRoll 的音名 / 音符名 / 播放头 / 试听键描边 / 音阶遮罩（6）、ModDock
选中标签、Visualisers 两个圆点、Wavetable 滑杆手柄、AiPage 的 ThinkingDots、ControlCells
开关上的勾。

**剩下的硬编码白都是高光，不是墨**：`FxPedals` 镜面 0.38、`NeuKeyboard` 顶边 0.16、
旋钮刻度线、`UserModulesPage` 的噪点纹理 —— 高光本来就该是白的（暗面上看不见才是对的）。
`ImportReportPanel` 的白字画在 `black@0.58` 的遮罩上，那是刻意固定的深底，不动。

**实测**（`_ws/_ink_probe.py`，同一批 y 上量「墨色相对键面往哪边偏」）

| keyWhite | 键面填充 | 笔画在键面**下方** | 笔画在键面**上方** |
|---|---|---|---|
| `#fff6f9fd`（出厂） | 249 | **174** | 0 |
| `#ff2a2f36` | 48 | 0 | **145**（峰值 193 = 0.7×255 + 0.3×48） |

三个 C 行（y474 / y744 / y1014）方向全翻。另一张图里 `plotBg` 刷深后 grid 遮罩的亮度
跨度 **224**，同一套 `inkOn` 的分区用法也成立。

**判据本身踩了一个坑**：第一版判据是「数 gutter 里的亮像素」，结论**正好反了**（3552 → 2252）。
浅键面自己就是亮的，把文字淹了 —— 量的东西不对，不是代码不对。改成「行中位数当键面，
看笔画往哪边偏」才测到真东西。

#### B —— `sections` 只读，但读全

| 字段 | 出现在 | 说什么 |
|---|---|---|
| `sectionsInUse` | `list`、`load` | 这个皮肤钉了几个分区。`load` 也带它，因为「皮肤加载了」和「皮肤的分区加载了」是两个问题 |
| `sections[]` | `list` | 每个分区：`section` / `colours`（按槽名）/ `style` —— **style 只列与全局不同的键**，整份六键结构是噪音 |
| `overriddenIn` | `list` 的每个槽 | 谁钉了它。**没被钉就不带这个键**，59 行不必各带一个空数组 |
| `shadowed` | `set` / `setMany` 回复 | 刚写的槽被谁钉住 —— `applied` 算它进去了，但那些像素不会动 |
| `pinned` | `setStyle` 回复 | 同上，形状键版 |

**写 section 仍然只能改文件再 `load`**：端口上写会让「运行中的窗口」和「盘上的文件」
对「分区有哪几个」产生分歧。这一半故意留着。

**实测**（`_ws/_sections_probe.py`，临时皮肤 `_SectProbe` = NeuLight + 两个分区，用完即删）

| 断言 | 结果 |
|---|---|
| `load` / `list` 的 `sectionsInUse` | 2 |
| `list.sections` | `['dock', 'roll']` |
| dock 的 `colours` | `{osc: #ff2255aa, osc2: #ff3366bb}` —— 一对两色都报 |
| dock 的 `style` | `{radius: 3}` —— 只有它命名的那个键 |
| `osc` / `osc2` / `plotBg` 的 `overriddenIn` | `['dock']` / `['dock']` / `['roll']`；`border` 不带这个键 |
| `set osc` | `applied:1` + `shadowed:{osc:['dock']}`；`set border` 无 `shadowed` |
| `setStyle radius=20` | 全局变 20，`pinned:{radius:['dock']}`，dock 仍是 3 |

**踩到的坑**：夹具第一版写成 `{"dock": {"accentOsc": "#..."}}`，读回来 `sectionsInUse:1`、
`colours:None`。**不是读取代码的问题** —— `applyColours` 要的是文件自己的分组结构
（`palette` / `editor` / `accents`），而且 accent 是**两色数组**、槽名是 `osc` 不是
`accentOsc`。分区是「一份缩小的皮肤」，所以它跟全局一样分组。

### 7.14 皮肤面板自己的字与位置（11-22）

用户说「皮肤系统的很多字太小，位置也不合适」。截图量了 13 个页面，问题分四类，
都不是「再大一号」能解决的：

| 类 | 事实 | 根因 |
|---|---|---|
| 字号 | 面板里最该读的**槽名**是全窗口最小的字 | 六处 `withHeight (8.5\|9\|9.5\|10\|10.5\|11)` —— `withHeight` 在 `snapFontSize` **之后**设点值，绕过了项目档位表，落到 9.0 下限以下 |
| 页签 | 13 个标签间隙不等，"BAR" 占 79px 空气、"TRANSCRIBE" 占 78px 字 | `each = (宽-24)/n` 限幅 46..96：一个宽度配所有标签，选的时候没看任何标签 |
| 取色器 | alpha 那一行被裁掉 | 196×196 不够 JUCE 排「色域 + 色块框 + 四行滑杆」，且标签是默认红绿蓝配色 |
| 变更 | 只说槽变成了什么，从不说原来是什么 | 横排「新色」小片；一排小片不论几处改动都是 20px 高，坞的下半截永远空着 |

**字号**改成三个项目档位（10 次要 / 11.5 主要 / 13 强调），声明成
`kFontMeta` / `kFontBody` / `kFontHead` 三个常量，注释写死「不要再 withHeight」。

**页签**改成按各标签字宽 + 统一内距，整条居中。间隙相等才读作一条控件。

**一处非颜色 bug**：chip 里 `const char* + juce::String` 按 ASCII 解释，`·` 的两个
UTF-8 字节被拆成 `Â` + `·`；`operator<<` 走另一条解码路径所以副标题正常。改从码点
构造（`dot()`）。

**变更列表**从横排改成竖排「原色 → 现色」+ 名字 + hex。横排的唯一缺陷是信息缺失：
决定按不按 REVERT 的是「原来是什么」。竖排顺带长进坞里那块空档。

**顺手补的漏（真 bug）**：颜色表被**外部**改（AI 走皮肤端口写色）时，窗口实时重绘，
但面板不重算差异 —— 变更列表对着刚变掉的皮肤说 `nothing yet`，预览快照也还是旧的。
`watchShape()` 的 400ms 定时器里加一次 `table()` 比对：变了就重算差异、把当前页标脏
重拍、把取色器同步到选中槽。

**实测**（`_ws/shots_type/`）

| 断言 | 结果 |
|---|---|
| 网格槽名 | 浅皮 `bodyText`，对比从 3.2:1 到 9:1 量级，59 个全读得清；10px 外边距 |
| 页签 | 13 个间隙相等，选中项 = 底色 + accent 下划线 |
| 变更列表 | 端口写 border/bodyText/keyWhite/osc → 四行 was→now + 名字 + hex |
| 外部改动跟随 | 写 `pageBg=#182030` → 预览重拍成深底、取色器跳 FF182030、chip 同步 |
| A / C / B 回归 | 三条全 PASS |

**坑（探针侧，不是产品侧）**：`_ink_probe.py` 把测量窗写成设备像素（按 1.475× 拍的），
这台机器现在 1.128×，窗口偏到音区外面，报 `found 0 note names`。判据「数量」很容易
被这种偏差骗 —— 改成按截图宽度换算 `kKeysW`，字形高度门限 8..14 → 5..16（9pt 在
1.128× 下只有 7px 高）。**先怀疑量的东西，再怀疑被量的东西。**

---

### 7.15 坞里那块空档：本页色板，和两列的变更列表（11-22 深夜）

7.14 收尾时留了一件没做的事：坞高 250 是被右边 218 的取色器顶着的，**不是左栏有话说**。
只选一个槽时左栏用掉 74px / 230px，verbs 上方空一条带。两个选项：取色器改弹出式，或者
把空档给本页色板。取色器保持内嵌（DAW 里弹出窗会被插件窗盖住，也会丢焦点），所以做色板。

**本页色板 = 这一页图片上真的在用的槽**（`countOnPage > 0`），色块 + 槽名，点一下即选中。

- 它同时是唯一能点到**一像素宽**的槽的入口（标尺线、plot 的 hairline），也是唯一能一眼回答
  「这一页穿了几种颜色」的地方。
- 列宽按本页**最长槽名**算（`pageBg` 和 `rotaryBorder` 差三倍），行 20 / 表头 16，上限 4 行，
  装不下在末行尾写 `+N`。
- 高度分配不是「先到先得」：变更列表先要 2 行（2 列时为 2 行 × 2 个），色板拿剩下的；如果
  剩下只够色板 1 行（FX 页 23 个槽里只显示 9 个），就**从列表拿回一行**——参考件只露三分之一，
  比列表少显示两处更糟。
- 空白带没了：AI 页 8 个槽 2 行、FX 页 23 个槽 3 行（21 显示 + `+2`）、ALL 视图无色板。

**变更列表改两列**：左栏 700 宽，一行 `was→now + 名字 + hex` 只用 226px —— 单列时右边 470px
永远是空的，而且第 3 处改动之后全进 `+N more`。宽度 ≥470 就排两列，并在行尾右对齐写**区块名**
（`sectionKey().toUpperCase()`）：原来「整窗改」和「只改这个区」能产生两行读起来一模一样的记录，
而唯一能看出区别的地方恰恰没写。

**两处真 bug（顺手修的）**

| 现象 | 根因 |
|---|---|
| 面板里改第一处颜色，变更列表不出现，直到碰巧重排 | `edited()` 只重算 `changes_` 不 `resized()`；行矩形是 `resized()` 算的。外部写入走 watch tick（里面调了 `resized()`），所以只有面板内编辑才现形 |
| `+4 more` 压在 WHOLE 上 | 它吊在末行下面、条外画；改成先让出一行给它，放不下就不画（原来还会对空 vector 取 `back()`） |

**探针侧的一个误判**：`skindesigner_rects.json` 原先只在重拍页面时才写，于是布局变了的那一刻
dump 还是旧的 —— 我据此说「色板没跟着变」，其实变了。在 `resized()` 末尾补 `dumpTestRects()`
（debug 开关内，无开关时是空函数），dump 才真的描述屏幕上的布局。**dump 不写，不等于没动。**

**实测**（`_ws/_palette_probe.py`，14 页全扫）

| 页 | 本页槽 | 显示 | 行 | 变更区高 |
|---|---|---|---|---|
| AI | 8 | 8 | 2 | 63 |
| OSC | 7 | 7 | 1 | 86 |
| FX | 23 | 21（+2） | 3 | 40 |
| PRESETS / REC / KEYS | 6 | 6 | 1 | 86 |
| BAR | 4 | 4 | 1 | 86 |
| TRANSCRIBE / DOCK | 0 | 0 | 0 | 134 |

- 断言：色板条目之间、与 chip、与变更区、与按钮**零重叠**；行数 ≤4；条目不出坞。
- 点击：FX 页点 `delay2` → `activeName=delay2`，`picked=[36]`，`countHere=1`。
- 视觉：`_ws/shots_type/pal_chg_dock.png`（两行色板 + `+9`、两列变更 + `+4 more`）、
  `pal7_zoom.png`（chip 槽名提到 11.5，和 hex 13 / 用途 10 成三级）。

**chip 槽名补到 11.5**：注释早就写着「hex 走强调档、名字走正文档」，代码里名字还停在 10 档，
所以卡上最该读的一行是全卡最小的字。

**发现但没修的两个口子**（不在本次范围，先记着）

- ~~**DOCK 页**：`dock_` 尺寸 0 × 0，快照 0×0，点不动~~ → 已修，见 7.17。
  （当时的判断「只有被宿主 dock 起来才有内容」是错的：坞在独立版里天天可见，
  0×0 只是启动页恰好是 AI 时的布局残留。）
- ~~**TRANSCRIBE 页**：hit 表 **0 条**~~ → 已修，见 7.16。

---

### 7.16 TRANSCRIBE 挂槽，以及「图片和 hit 表不是一个布局」（11-22 深夜）

**症状**：TRANSCRIBE 的 hit 表 0 条。空态下页面没有可见子组件（按钮全 `setVisible(false)`），
而它画的每一样东西——拖放框、波形、文件名行、选区行、结果行——都是 `paint()` 里画的，
没有组件，也就没有 `erraSkin.*` 记录。点这一页任何地方都只得到 `pageBg`。

**做法**：`TranscribePage::Zone` —— 一个空组件，构造时按顺序记若干槽（第一个是底色，
也就是点击默认选中的那个），`placeZones()` 里贴着 `paint()` 用的同一批矩形摆位。
`setInterceptsMouseClicks (false, false)`：页面自己管拖动、试听、文件拖放，区块只做记录。

| 区块 | 矩形 | 槽（首个为点击默认） |
|---|---|---|
| 标题 + 分隔线 | `content().removeFromTop (kHeaderH)` | headingText, border |
| 拖放框（仅无文件） | `dropArea()` | plotBg, cardBg, border, bodyText |
| 文件名行 | `fileRow()` | headingText, offText |
| 波形 | `waveArea()` | plotBg, bodyText, headingText, filter（播放头） |
| 选区行 | `selectionRow()` | bodyText, offText |
| 结果行（仅运行/完成/拒绝） | `statusRow()` | headingText, offText, danger, minor |

结果行**只在 `paintStatus()` 真会画字的状态**才记：`running` / `done` / `failed`。
刚加载文件时那一行是空的（`State::loaded` 没有任何绘制分支），记着它就是在报一个屏幕上看不见的颜色。

**顺手挖出的真 bug（影响所有高页面，不只是这一页）**：`shoot()` 在**把借来的高度还原之后**
才 `collect()`，而图片是在借高**期间**拍的。于是 hit 表描述的是另一个布局：

- TRANSCRIBE 在本窗口里 567 px，用户平常看到的是 311 px（下面有 dock + 键盘）；
  图片 311 高、hit 表 567 高；
- 实测：点画面上那行 `Selection 0.00 - 2.00 s`，选中了它上方 250 px 的**波形**；
  点可见的 `Transcribe to roll` 按钮，选中波形。
- 修法：`collect()` 挪到还原之前（借高还在生效时）。tab 条之外的页面本来就要自己的高度，
  对它们是同一行代码、同一个位置。

**验收**（`_ws/_transcribe_slots_probe.py`，两态 + 一次不变量）：

- 空态 6 条 own-slot：headingText/border + plotBg/cardBg/border/bodyText；点拖放框 →
  `picked=[plotBg, bodyText, border, cardBg]`，active `plotBg`；点标题 → `[headingText, border]`。
- 经端口 `page TRANSCRIBE file=…` 装载后 22 条：多出 filter / headingBg / widgetBg / offText，
  **没有** danger / minor（结果行空着时不记）。点波形 / 文件名行 / 选区行分别得到
  `[plotBg, bodyText, headingText, filter]` / `[headingText, offText]` / `[bodyText, offText]`。
- 按画面上**看得见**的位置点 `Transcribe to roll` → `[headingBg, headingText]`（修前是波形）。
- 不开设计器、拖选波形：302821 像素变化 —— 区块没吃掉鼠标。
- `_palette_probe.py` 全 14 页仍全 OK；TRANSCRIBE 的空态色板从 0 条变成 5 条。

---

### 7.17 坞和键盘的尺寸不再跟「这一页显不显示」绑在一起（11-22 深夜）

**症状**：全新启动，直接看设计器的 **DOCK** 页——图 0×0、hit 表 0 条、色板空。
但同一份产物，从 OSC 或 SAMPLE 页进去看，同一个 DOCK 是 **1590×384、214 个命中框、12 个槽**。

**根因**在 `ErraSynthEditor::resized()`：

```cpp
dock_.setVisible (dockHere);
if (dockHere)                                    // ← 尺寸也在这道门里面
    dock_.setBounds (r.removeFromBottom (osui::metrics::kDockHeight));
```

隐藏一条带是**可见性**决定，但尺寸一起被藏了。边带只在这几页出现：坞不在
AI / ROLL / PRESETS / TRANSCRIBE（让出 256px），键盘不在 ROLL（让出 76px）。
而编辑器**默认开在 AI**（源码注释：「it is also the page the editor opens on」），
AI 恰好是隐藏坞的页面之一 ⇒ 全新启动时 `dock_` 一次尺寸都没拿到过，停在构造时的 0×0。

0 宽的 `juce::Image` 在 JUCE 里 `isValid()==false`，`shoot()` 直接 return，于是没图、
没命中框、色板空白——看起来就像「这一页不可点」。

**改法**（A 方案：尺寸与可见性分开）：先把两条带按「所有页都显示它们」的几何算出来、
无条件 `setBounds`，再把**页面**的高度按条件去减：

```cpp
auto bands = r;                                   // bar 之下
const auto keysRect = bands.removeFromBottom (kKeyboardHeight);   // 最底一条
const auto dockRect = bands.removeFromBottom (kDockHeight);       // 键盘之上

keyboard_.setVisible (keysHere);  keyboard_.setBounds (keysRect);
dock_.setVisible (dockHere);      dock_.setBounds (dockRect);

if (keysHere) r.removeFromBottom (kKeyboardHeight);   // 只有页面高度是条件式的
if (dockHere) r.removeFromBottom (kDockHeight);
```

页面几何**一像素没动**（栏目高度、每页槽数全不变），只是两条带始终有真实矩形。

**同类**：KEYS 一模一样的写法。启动落 ROLL（隐藏键盘）时 `keyboard_` 也是 0×0，
先看 KEYS 页同样空白。

**验收**（`_ws/_band_bounds_probe.py`，专挑「最坏启动页」）：

| 启动页 | 设计器页 | 修前 | 修后 |
|---|---|---|---|
| AI（默认） | DOCK | 0 × 0，0 条 | **1590×384，214 条，12 槽** |
| ROLL | KEYS | 0 × 0，0 条 | **1590×114，10 条，6 槽** |

点 DOCK 的波形 → `[widgetBg, env]`、chip 行 → `[bodyText]`。`_palette_probe.py` 全 14 页
OK 且**每页槽数与修前完全一致**（BAR 4 / TABS 3 / AI 8 / OSC 7 / SAMPLE 5 / FX 23 /
MODULES 2 / MATRIX 2 / ROLL 5 / REC 6 / TRANSCRIBE 5 / PRESETS 6 / DOCK 12 / KEYS 6）——
DOCK 与 KEYS 从「只有 pageBg」变成各自 12 和 6 个槽。AI 页截图确认页面直接顶到键盘，
没有被多出来的坞带顶开。

---


**给新会话的第一句**：「读 `docs/SKIN_START.md`，然后我们开始优化皮肤系统。先告诉我今天它长什么样。」
