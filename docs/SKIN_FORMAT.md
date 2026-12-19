# 皮肤格式 `.erratheme` —— 设计与落地

## 制作第一套皮肤

1. 从 [Studio Light 示例](Studio-Light.erratheme) 复制一份，修改文件名和 `name`。在设计器中选择 `OPEN FOLDER` 打开当前使用的皮肤目录，把副本放进去。
2. 先改 `accents.osc` 的两个颜色，再试 `sections.rec.palette.bodyText`。前者改变振荡器强调色，后者只改变录音页中使用正文色槽的控件。删除分区键会恢复继承。顶层缺省色槽从 Classic 取值，制作浅色皮肤时建议保留完整的浅色底表。
3. 在源码根目录运行 `python tools/check_skin.py "路径/我的皮肤.erratheme"`，不传文件时检查五套出厂主题。错误会返回非零退出码，警告供作者判断。脚本检查格式、色值、分区、样式及五组文字和背景的对比度，无法代替悬停、禁用态和半透明叠层的实机检查。
4. 在 SKIN 菜单载入副本，切换页面检查效果。留空名称按 SAVE 更新当前个人皮肤，SAVE AS 需要未被占用的新名字。分享时只需发送 `.erratheme` 文件。

当前格式共有 **59 个颜色槽、15 个分区**。下文早期开发记录中的数量和截图数据仅描述当时的版本。

> **状态：已实现。** 读在 `Source/ui/Theme.h`（解析、校验、扫描皮肤目录），写在内置设计器
> `Source/ui/SkinDesigner.h`，控制口另有一套皮肤命令（`Source/ControlServer_Skin.cpp`）。
> 本文是这份格式的唯一规格；数字从代码里抽出来，改动后重跑即可更新。
> 文中 `_ws/*.py` 是作者本地笔记本里的复现脚本，未随仓库发布 —— 读格式本身不需要它们。
>
> 决策（erra, 2026-10-08）：**自建私有格式**，不对齐 vital 的 `.vitalskin` 键名。理由：
> ① 我们的功能拓展比 vital 多（AI / SAMPLE / REC / MODULES / MATRIX 五页 + dock + train +
> pedal 条带，vital 的 86 色里没有对应语义）；② 希望出现"风格化"的皮肤，而风格化需要能
> 命名我们自己的东西，不是给别人的东西换色。

---

## 0 为什么不是"对齐 vital 键名"

上一轮评估的结论曾经是"对齐 vital 键名"，理由是"映射不自然、成本更高"。数据出来之后这个
理由反过来成立：

| | 对齐 `.vitalskin` | 自建 `.erratheme` |
|---|---|---|
| 我们的 18 个模块色 | vital 一个 family 一色，chorus/flanger/phaser/shift **共用** flanger 的黄 ⇒ 拆不开 | 17 个 accent 各一对，本来就是拆开的 |
| 我们独有的界面（dock / train / pedal / 键盘 / AI 页） | vital 没有键，皮肤改不到 | 有自己的键 |
| 社区皮肤 | 拿来就能用（基础色 + 6 个模块色） | 需要作者为我们做 |
| 键名数量 | 沿用别人的 86 + 我们的补丁 | 42 条，采用 ErraSynth 的键名 |

代价是**放弃直接吃社区皮肤**。补救办法见 §8：**可选**读 `.vitalskin` 当"基础色板"，我们的键
优先。**这条路留着，但不是第一阶段。**

---

## 1 历史基线（2026-10-08 实测，尚未增加 cardBg）

| 项 | 数 |
|---|---|
| 配色真源文件 | **2** —— `Source/ErraSynthLookAndFeel.h`、`Source/ui/ErraSynthTheme.h` |
| C++ 侧颜色常量名 | **72** = 38 单独常量 + 17 个 `Accent`（每个 2 色） |
| 引用点 | **658** |
| 主题文件之外的颜色字面量 | **0**（本轮收编前是 **21 行 / 23 处**，见 §1.1） |

**一个必须说清的数字**：72 个 C++ 名字只对应 **58 个颜色槽**。差额 14 是
`oslaf::kOsc … kMaster2` —— 它们是 7 个 accent 的**别名槽**（`osui::kAccentOsc` 就是
`{oslaf::kOsc, oslaf::kOsc2}`）。皮肤文件里一个 `accents.osc` 条目填这两格，所以：

> **41 条皮肤条目 = 24 条单色（palette 12 + editor 12）+ 17 条色对 → 覆盖 58 个颜色槽。**

复现：`python _ws/_theme_keys.py`（打印键名 + 每键的调用点数）。

### 1.1 本轮收编的散点

主题文件之外原本散着 21 行（含 2 行两个颜色、1 行是 `uint32`），分布在 7 个文件：

| 位置 | 数量 | 处置 |
|---|---|---|
| `Source/ui/AiPage.h` | 7 | `0xff1b1e21` → `osui::kFieldBg` |
| `Source/ui/ErraSynthEditor.cpp` | 6 | 键盘 3 色 → `kKeyWhite/kKeyBlack/kKeyLabel`；`kTextBg` 复用；报表按钮 → `kFieldBgDeep` / `kFieldBg` |
| `Source/PluginEditor.cpp` | 4 | 工具栏 4 色 → `oslaf::kTextBg / kHeadingText / kOsc / kFilter2` |
| `Source/ui/UserModulesPage.h` | 2 | → `kWarning` / `kRemove` |
| `Source/ui/WavetableEditorPage.h` | 1 | → `osui::kPlotBg`（页内局部常量删掉） |
| `Source/ui/Visualisers.h` | 2 | → `osui::kFieldBg`（局部 `uint32` 删掉）、`osui::kAccentEngine` |
| `Source/ui/ImportReportPanel.h` | 1 | → `osui::kMinor`（名字留在 `reportui::`，值来自主题） |
| `Source/ui/ModDrag.h` | 1 | → `osui::kAccentEngine.base` |

**零改色的证明**：`python _ws/_hex_collect_check.py` —— 15 条"被删字面量 vs 取代它的常量的值"
逐条比对，并断言主题文件之外再无 `0xffxxxxxx`。实测 `RESULT: PASS`。

**为什么要有这个脚本**：这次改动**没有新增任何字符串字面量**（UI 侧），所以没有特征串可以拿去
二进制里数。纯颜色改动只能用"值相等"来证，而 `git diff` 只看得出形状、看不出值。

新增的键（13 个）：

| 键 | 值 | 为什么单独一个键，而不是复用 |
|---|---|---|
| `kFieldBg` | `#1b1e21` | 输入框底，比 `kWidgetBg #1d2125` 深一档 |
| `kFieldBgDeep` | `#14171a` | 同上的下一档（实心按钮上的字底） |
| `kPlotBg` | `#181b1e` | 画布底，比 `kWidgetBg` 深一档，让面板边缘读得出边 |
| `kMinor` | `#ffb74d` | 与 `kAccentFilter.base` **同值但不同键**：皮肤改了 filter 不该连带改严重度徽章 |
| `kWarning` | `#e8a33d` | 与 `kMinor` 同色系但不同值，合并会改画面 |
| `kRemove` | `#e64a19` | 模块正在拆掉的边框 |
| `kKeyWhite` / `kKeyBlack` / `kKeyLabel` | `#e6e9ea` / `#171a1d` / `#5a6066` | 键盘是"钢琴的图画"，不跟面板一起变暗 |
| `kAccentEngine` | `#7fb6cc` / `#5a92aa` | 引擎视图（波表条带、非四大家族的调制源）不属于任何模块，得有自己的键 |

---

## 2 机制：把常量换成"句柄"

### 2.1 为什么必须换类型

`inline const juce::Colour kBodyText { 0xffd3d6d6 }` 是**编译期对象**；`namespace osui { using
oslaf::kBodyText; }` 是**编译期别名**；`juce::Colour` 内部是只读的 `uint32`。三者都指不到运行时。
所以要让 658 个引用点在换肤后看到新颜色，**常量的类型本身必须换**。

```cpp
// Source/ui/Theme.h（新）
struct ThemeColour
{
    ThemeId id;                                   // 4 字节句柄
    operator juce::Colour() const;                // 查表

    juce::Colour withAlpha (float) const;         // 转发这 4 个就够
    juce::Colour withMultipliedAlpha (float) const;
    juce::Colour brighter (float) const;
    juce::Colour darker (float) const;
};

inline const ThemeColour kBodyText { ThemeId::bodyText };   // 名字、写法都不变
```

只存一个枚举 ⇒ **没有静态初始化顺序问题**（查表发生在转换那一刻）。`Accent { base, tip }`
的聚合初始化照常工作。

### 2.2 边界（**已真编译验证**，不是推理）

借构建树自己的编译命令行，把从真实代码抄出来的调用模式编成 `probe.cpp`
（`_ws/_theme_probe/`）：

| 探针 | 测什么 | 结果 |
|---|---|---|
| `probe.cpp` | **33 处混合三元** + `setColour` / `Accent` 聚合 / `ColourGradient` / 数组 / 引用绑定 / 显式转换 | **COMPILES** `rc=0` |
| `probe_neg_literal.cpp` | 匿名 `juce::Colour` 字面量当 `Accent` 成员 | **C2440 拒绝** |
| `probe_amb_min.cpp` | 真歧义（双载 + 双转换） | **C2668 拒绝** |

三条结论：
1. **658 处引用点一行不用改**（探针里的例子全部按 `file:line` 抄自真实代码）。
2. **9 行必须改**：`ErraSynthTheme.h` 里用**匿名字面量**初始化的 9 个 `Accent`
   （`kAccentLfo` / `Random` / `Matrix` / `Distort` / `Eq` / `Comp` / `Chorus` / `Phaser` /
   `Shift`）。句柄是 4 字节的枚举，装不下一个字面量。**这不是成本，是必需** —— 无名的颜色本来
   就进不了皮肤文件。
3. 上一轮的两条说法**是错的**，实现时不要照着做：
   - ~~"加 `operator uint32` 会让 `setColour` 二义"~~ —— `juce::Graphics::setColour` 全树
     **只有一个重载**。
   - ~~"加 from-`juce::Colour` 构造会让 33 处三元歧义"~~ —— **MSVC 不诊断**（负控实测通过）。
     句柄不带 from-Colour 构造的真正理由是**尺寸**。

### 2.3 还有两条使用边界（本轮新查，对实现友好）

`constexpr` 上下文、`getARGB()/getRed()` 这类要实体颜色的调用、`juce::Colour&` 引用绑定三个方面，
全树**一次都没有**（`grep` 实测为空）。上一轮唯一的一处 `static constexpr juce::uint32 kFieldBg`
已经在这轮收编里删掉了。⇒ 句柄可以放心只提供"转成 `juce::Colour`"这一条出口。

---

## 3 文件格式

```jsonc
{
  "format":  "erratheme",          // 认这个字段才认这个文件
  "version": 1,                    // 格式版本，不是插件版本
  "name":    "Midnight",           // UI 里显示的名字
  "author":  "erra",
  "description": "…",              // 可选

  "palette": {                     // oslaf：整机的基础色
    "background":      "#262a2d",
    "widgetBg":        "#1d2125",
    "headingBg":       "#3e4245",
    "body":            "#4c4f52",
    "bodyText":        "#d3d6d6",
    "headingText":     "#dfdfdf",
    "border":          "#8fffffff",
    "textBg":          "#2c3033",
    "rotaryBody":      "#262a2e",
    "rotaryBorder":    "#4c4f52",
    "hand":            "#ffffffff",
    "arcUnselect":     "#4c4f52"
  },

  "editor": {                      // osui：只有编辑器画的东西
    "pageBg":          "#202427",
    "offText":         "#868b8f",
    "danger":          "#ff6e6e",
    "fieldBg":         "#1b1e21",
    "fieldBgDeep":     "#14171a",
    "plotBg":          "#181b1e",
    "cardBg":          "#2b3036",
    "minor":           "#ffb74d",
    "warning":         "#e8a33d",
    "remove":          "#e64a19",
    "keyWhite":        "#e6e9ea",
    "keyBlack":        "#171a1d",
    "keyLabel":        "#5a6066"
  },

  "accents": {                     // 每个模块一对：base = 主体，tip = 渐变的另一端
    "osc":      ["#1de9b6", "#40c4ff"],
    "env":      ["#64ffda", "#40c4ff"],
    "filter":   ["#ffb74d", "#ff8180"],
    "lfo":      ["#4dd0e1", "#26c6da"],
    "random":   ["#9ccc65", "#7cb342"],
    "matrix":   ["#ba68c8", "#8e24aa"],
    "fx":       ["#ffd740", "#ffc900"],   // flanger，家族色
    "reverb":   ["#8fa0ff", "#8fa0ff"],
    "delay":    ["#ff99e9", "#ff99e9"],
    "distort":  ["#ef5350", "#c62828"],
    "eq":       ["#80cbc4", "#00897b"],
    "comp":     ["#a1887f", "#6d4c41"],
    "voice":    ["#aa88ff", "#8464d2"],   // = macro / voice
    "chorus":   ["#66bb6a", "#2e7d32"],
    "phaser":   ["#ba68c8", "#7b1fa2"],
    "shift":    ["#29b6f6", "#0277bd"],
    "engine":   ["#7fb6cc", "#5a92aa"]    // 不属于任何模块的引擎视图
  },

  "style": {                       // 形状半边，见 §3.3。缺省 = 今天的样子
    "shape":     "flat",           // "flat"（默认，无阴影无边框变化）| "neu"（新拟态）
    "radius":    5,                // 圆角上限；实际按短边比例解析（0.30）
    "shadow":    7,                // 阴影层数 = 阴影铺多远
    "depth":     1.0,              // 阴影强度倍率 = 阴影有多深（0..6）
    "lightBias": 1.0,              // 0 = 正上方光源，1 = 左上 45°
    "light":     "#ffffff",        // 受光侧
    "dark":      "#b9c3d1"         // 背光侧
  },

  "metrics": {}                    // 预留给 v2，现在必须是空对象或缺省
}
```

**42 条条目**（12 + 13 + 17）覆盖 **59 个颜色槽**。键名表与 C++ 常量的对应：

| 皮肤路径 | C++ 常量 |
|---|---|
| `palette.<k>` | `oslaf::k<k>`（首字母大写） |
| `editor.<k>` | `osui::k<k>` |
| `accents.<m>[0]` / `[1]` | `oslaf::k<M>` / `oslaf::k<M>2` **和** `osui::kAccent<M>` 的两格 |

### 3.1 颜色写法

- `"#rrggbb"` 或 `"#aarrggbb"`（`border` / `hand` 就是后者 —— 它们带 alpha）
- 大小写不敏感，`#` 可省
- **不接受** `rgb()` / 颜色名：一种写法，一个解析器

### 3.2 未知键与版本

- **未知键忽略**（前向兼容：新版本写的皮肤能被旧版本读，少几个颜色而已）
- 未知的**节名**（`sections.<名>`）同样是忽略 + 计数，不是报错 —— 写在更新版本上的皮肤，
  这一版读不了的那一节不该连带毁掉读得了的那些。契约见 `_notes/docs/SKIN_ECOSYSTEM.md` D4
- `version` 比支持的高 ⇒ **拒绝整个文件**并保留当前皮肤，在 UI 上给一句原因。
  理由：新版本可能改了某个键的**含义**，那时静默忽略会画出一个"部分正确"的界面，比画不出来更难查
- **反向一条**：新增一个可选段（`sections` 就是这样加的）**不升 `version`**。升了会让新皮肤在旧版本上
  **整份**拒绝加载，用最粗的粒度解决最细的问题
- `format` 不是 `erratheme` ⇒ 忽略该文件（将来 §8 的 `.vitalskin` 桥靠这一条分流）

### 3.3 `style` 段：形状半边（2026-10-09 加，实现与文档同时落地）

颜色解决"什么颜色"，`style` 解决"**什么形状、光从哪来**"。这一段是"只在 neu 下生效"的
开关集合；`shape: "flat"`（或缺省）时整段被忽略，绘制走原路径 ⇒ 默认外观不受影响。

**新拟态不是调色板，是光照模型。** 一个面跟它所在的面同色，"抬起/凹下"只由光落在哪边决定。
所以这段里的值大多是**几何量**，不是颜色：

| 键 | 默认 | 含义 | 为什么单独存在 |
|---|---|---|---|
| `shape` | `"flat"` | `"neu"` 打开新拟态分支 | 唯一的总开关；flat 时其余键不读 |
| `radius` | `5` | 圆角**上限** | 实际圆角 = `min(radius, 短边 × 0.30)`，见下 |
| `shadow` | `7` | 阴影**层数** = 铺多远 | 层数 × 每层偏移 ≈ 阴影宽度 |
| `depth` | `1.0` | 阴影**深度**倍率（0..6） | 与 `shadow` 正交：深而短 / 浅而散都能表达 |
| `lightBias` | `1.0` | 0 = 正上方，1 = 左上 45° | 决定暗侧是"正下方"还是"右下" |
| `light` | `#ffffff` | 受光侧颜色 | 白 = 中性；偏暖/偏冷可换整体气质 |
| `dark` | `#b9c3d1` | 背光侧颜色 | 同上。**alpha 由 `depth` 给，不读这里的 alpha** |
| `font` | `"misans"` | 字体族 id，见 §3.3.1 | **唯一不受 `shape` 影响的键**：flat 和 neu 都读它 |

**为什么 `radius` 是上限而不是定值。** JUCE 画圆角矩形时会把圆角钳到短边的一半，所以一个
"定值 11"会把所有短于 22px 的控件变成胶囊。实测：黑键（16×30）、dock 里的家族页签
（39×18）、dock 的 chip 全部变成药丸，一整排看着像糖果而不像机架。参考图不是这样 ——
它守的是**比例**（控件约短边的 1/3，大卡片约 1/10）。所以解析规则是
`min(style.radius, 短边 × 0.30)`：一个数同时管住 300px 的卡片和 16px 的黑键。

**为什么 `depth` 与 `shadow` 分开。** 参考图是"深而短"的阴影，靠"层数少 + alpha 大"得到；
想要"柔而散"就得反过来。一个数表达不了两种意图，所以拆成两个：`shadow` 给层数（铺多远），
`depth` 给强度（多深）。实测锚点：卡片边缘在深度 1.0 时从 240 压到 215（Δ25），参考图
同位置是 224 压到约 200 量级（Δ 数十），所以可用区间从 1 往上一段。

`style` 是**皮肤字段而不是 `NeuStyle.h` 里的常量**，理由只有一个但足够：调这个值靠眼睛，
写成数据就能"改 JSON → 重开窗口"迭代，写成常量每次都要重编三个目标。

#### 3.3.1 `font` 段：字体族（2026-10-17 加）

```json
"style": { "font": "lato" }
```

| id | 族 | 字重（regular / bold） | 备注 |
|---|---|---|---|
| `"misans"` | MiSans Latin（小米，Latin 子集） | Regular 330 / **Heavy 700** | **默认**。缺省或写错都落到这里 |
| `"lato"` | Lato | Regular 400 / Bold 700 | 仓库自带 |

**是 id，不是字体名。** 写 `"Microsoft YaHei"` 不会被当成请求系统字体 —— 它不是一个已知 id，
于是回落到 `misans`，和写错一个颜色槽的待遇一样。这是刻意的：一个能点名系统字体的字段，
在别人的机器上就会变成"有时生效、有时不生效"，而皮肤文件是要被复制和分享的。

修改顶层 `style.font` 后在 SKIN 菜单重新载入皮肤。分区不支持独立字体。

**为什么只有两档。** 界面里只有两个字体出口（`labelFont()` 和 `valueFont()`），分别对应
regular 与 bold；没有 italic。`AiPage` 的 markdown 斜体因此显示为正体，这是接字体时就记录下的
已知损失，不是换皮肤换出来的。

**不受 `shape` 影响。** 这一段其余键都只在 `shape: "neu"` 下被绘制代码读取，`font` 不是 ——
它跟 `shape` 无关，flat 皮肤同样能换字体。

载入后，使用内置字族绘制的内容、标签和单行输入框会随皮肤刷新。多行富文本保留自己的字体。

**中文不在这里解决。** 两套族都是 Latin 子集，汉字由 JUCE 的 fallback 链交给系统
（Windows 雅黑 / macOS 苹方）。要统一中英文就必须内嵌 CJK 字体，那是 +10 MB 的另一个决定。

**临时覆盖**：`ERRA_SYNTH_FONT=lato` 环境变量优先于皮肤，只对一个进程有效 —— 抓对比图用，
不改皮肤也不动 `settings.json`。

**加第三套**：两个字重文件丢进 `resources/fonts/`，重跑 configure（那个 glob 不带
`CONFIGURE_DEPENDS`），在 `Source/ui/UiFont.h` 的 `families()` 里加一行。

### 3.4 `sections` 段：同一张皮肤，按区域（2026-10-09 加）

顶层 59 个槽是"整窗一个值"。那是调色板，不是**风格** ——
"dock 沉进页面里，而卡片浮在它上面"这句话用 59 个全局颜色说不出来。`sections` 按区域说。

```json
"sections": {
  "dock":  { "palette": { "background": "#d9e0ea" },
             "style":   { "depth": 1.4 } },
  "plots": { "style": { "shape": "flat" } }
}
```

**骨架与顶层完全相同**（`palette` / `editor` / `accents` / `style`），语义是"在这一节里，
这些键覆盖全局值"；**没写的键继承全局**（不是继承出厂）。解析器是同一份代码
（`applyColours` / `applyStyle`），这是"读到的东西 = 写出来的东西"（D6）能成立的原因。

可用的 15 个分区如下。

| 节 | 是什么 |
|---|---|
| `bar` `tabs` | 顶栏（PresetBar）/ 页签条 |
| `osc` `sample` `fx` `matrix` `modules` `ai` `rec` | 乐器、效果和录音等页面 |
| `roll` `presets` `transcribe` | 钢琴卷帘、预设浏览器和转录页 |
| `dock` | 常驻的调制源 dock |
| `keyboard` | MIDI 键盘 |
| `plots` | **绘制层**，不是区域：全编辑器每一块绘图板（`EngineView`） |

**为什么是区域而不是单个模块**：单个模块**已经能单独改色**（17 个 accent 对就是这条轴）。
缺的是"这整块换个样子"。补 30 个模块级 section 不会换来新能力，只会在引擎每加一个模块时
多一个要维护的键。`plots` 是唯一的例外，因为它是**层**而不是区域 —— 层嵌在区域里面，
所以两者**组合**而不是二选一：dock 里的包络磁贴拿到的是 `plots`，包络磁贴之外的 dock 拿到 `dock`。

#### 分区生效范围

每个控件优先使用所在分区的颜色，缺省时继承全局值。自绘控件需要进入 `SectionScope`。通过 `skinColour` 登记的控件和实现 `SkinAware` 的控件在刷新时重新解析分区颜色。切回隐藏的主标签页时会再次刷新。

只从全局 LookAndFeel 取色的控件，以及直接用 `setColour` 缓存且未注册刷新逻辑的控件，仍可能沿用全局颜色。分区测试需要覆盖首次打开、切换主题、切回后台页和清除覆盖。

#### 怎么实现的（对照，因为最容易想错）

**JUCE 父容器的 `paint()` 作用域不覆盖子控件** —— `paintEntireComponent` 先调 `paint()`
再画子控件，所以"把整页包一层作用域"对页面的内容是**零作用**。因此作用域必须由**真正在画的那个
控件**自己开，区域则靠 `sectionOf(component)` **沿父链**取最近一个带标记的祖先
（标记是组件属性 `erraSection`，在 `ErraSynthEditor` 里按结构打一次）。
作用域是 RAII，内层胜外层，所以 `plots` 能盖过它所在的区域。

---

## 4 装载、回落与优先级

```
启动 / 打开编辑器
  └─ 读 UiSettings 的 themeName（跟 uiScale 同一个模式，存 settings.json）
       ├─ 键缺失               → 出厂默认 = 随包发的 **NeuLight**（2026-10-15 起；
       │                         在这之前是"编译期默认值"）
       ├─ 空 / "Classic"（旧名 "Default"） → 用编译期默认值（= 今天画面，一个像素都不差）
       └─ "Midnight.erratheme"  → 读文件
             ├─ 文件不存在 / 解析失败 / version 过高 → 默认值 + UI 提示一行
             └─ 成功 → 逐键写进 Theme 的表；**缺的键保留默认值**
```

- **编译期默认那套现在叫 `Classic`**（`ostheme::kStockSkinName`）：它不再是出厂默认，
  但仍可用，且**改名前的设置文件里写的 `"Default"` 依然解析到它**
  （`ostheme::canonicalSkinName` 做这个归一）——所以改名不会把任何已选过的用户搬走。
- ⚠ 正因为出厂默认指向 `Skins/NeuLight.erratheme` 这个**文件**，
  `ensureFactorySkin()` 的落种规则改成了"**这个文件缺了就补**"（旧的"目录里一个都没有才补"
  会让"目录里有别的皮肤"的作者静默回落到 `Classic`）。代价：删掉这个示例文件后它会回来。

- **回落粒度是"键"，不是"文件"**：皮肤只写它想改的 3 个颜色也是合法的，其余保持默认。
- **默认值就是今天的常量值**（`Theme` 的静态初始化表 = 当前硬编码的那 59 个颜色）。
  ⇒ 这是"实现完画面零变化"的判据：不带皮肤启动，截图与今天**逐像素相同**。
- 设置里存**文件名**而不是绝对路径：皮肤文件住在固定目录（§5），换机器不会失联。
- 设计器留空名称按 `SAVE` 时，个人皮肤原位保存，Classic、NeuLight、Mist、Graphite 和 Porcelain 自动生成独立副本。副本重名时自动编号。
- `SAVE AS` 或填写新名称后按 `SAVE` 都要求名称未占用。要更新已有个人皮肤，先载入它，编辑后留空名称按 `SAVE`。
- 外部调用 `skin('save', name=...)` 后以返回的 `name` 为准。当前文件型出厂皮肤按原名保存会生成副本，Classic 和 Default 为保留名。切换失败保留尚未保存的颜色。
- 启动时保留没有正数 revision 的旧版 NeuLight 文件。更新带旧修订号的文件前，必须先成功备份。
- 设计器内可用 `Ctrl+Z` 撤销调色，`Ctrl+Y` 或 `Ctrl+Shift+Z` 重做。连续调同一色槽时，间隔小于 300 毫秒的操作合并。保留最近 128 步，保存、恢复或重新打开设计器会清空历史。
- 同一进程中同一插件模块的编辑器共享实时预览。切换皮肤时同步内置字体，保留多行文本自身的排版。不同宿主进程之间不广播。

---

## 5 文件位置

```
Documents/ErraSynth/Skins/
    NeuLight.erratheme
    Studio-Light.erratheme
```

以设计器的 OPEN FOLDER 打开的目录为准。Classic 内置在程序中，NeuLight 来自 `resources/skins/NeuLight.erratheme`，其他随包文件在 `installer/Skins`。个人皮肤不要沿用出厂文件名或 revision 字段。

### 5.1 顺带修掉的 bug：`"Vial"`

fork 里有一处全局替换的残留：上游 vital 的 `"Vital"` 被换成 `"Vial"`，共 **7 处**
（`load_save.cpp` 3 处 `applicationName` + `getDataDirectory()` 的 `Documents/Vial` /
`Music/Vial` / xdg `vial`，`download_section.cpp` 2 处）。后果是"用户把皮肤放到文档里的路径"
根本读不到。

已修成品牌名 `ErraSynth` / `errasynth`，并且 `getDataDirectory()` 现在指向
`Documents/ErraSynth` —— **与 `erraSynthContentDir()` 同一个目录**。`Documents/Vial` 在磁盘上
从不存在，`%APPDATA%\errasynth\` 里也没有任何 `Vial.*`（只有我们自己的 `ErraSynth.settings`、
`settings.json` 和 trace），所以**零迁移风险**。验收：三个二进制的 `Vial` 计数从 **1 → 0**。

引擎侧改动**只活在** `patches/vital-errasynth.patch`（`/d/vital` 不是 git 仓库），已重生
（46 → **47 文件**）且 `setup-vital.sh --check` 干净。

---

## 6 分阶段落地

| 阶段 | 做什么 | 判据 |
|---|---|---|
| **P0** | `ui/Theme.h`：`ThemeId` 枚举 + `ThemeColour` 句柄 + `Theme` 静态表（值 = 今天的常量）。改 9 处匿名字面量 `Accent`。常量**名字不变** | 三目标构建绿；运行画面**逐像素等于今天** |
| **P1** | ✅ **已做**：散点收编（§1.1） | `_ws/_hex_collect_check.py` PASS |
| **P2** | 文件 IO：解析 `.erratheme`，写 `Theme` 表；`UiSettings.themeName`；顶栏 `SKIN` 按钮（与 `SIZE` 并列）挂载/卸载 | 探针：载入一个只改 3 色的皮肤 ⇒ 那 3 处变、其余不动；载入坏文件 ⇒ 回落默认 + 一行提示 |
| **P3** | 生成 `resources/skins/default.erratheme`（示例 + 文档） | 与 C++ 表逐键相等 |
| **P4** | ✅ **已做**（2026-10-09）：`Source/ui/SkinDesigner.h` —— 58 槽网格（色块 + 键名 + hex + 选中/hover 态）、内嵌 `juce::ColourSelector`（不是弹出窗，理由见 §6.1）、范围下拉（整窗 / 12 个 section，覆盖处画角标、`CLEAR` 只删覆盖不写值）、形状控件（`flat`/`neu` + radius / shadow / depth / lightBias + 光源 / 阴影两个色块）、`SAVE` / `SAVE AS` / `REVERT` / `OPEN FOLDER`。入口 = 顶栏 `SKIN` 菜单的两条新项「Open skin designer」/「Open skin folder」。**并把"即时生效"一并做掉**（§6.1） | 三目标构建绿、feature-string **13/13**、完备性判据 **PASS 0 px**（§6.1）；`ERRA_SYNTH_SKIN_DESIGNER=1` 直接落地在打开态 |
| **P5**（可选） | 读 `.vitalskin` 当基础色板（§8） | — |
| **P6** | `metrics`：尺寸 / 圆角 / 字体 | 独立一件事，见 §7 |

### 6.1 即时生效（P4 顺手做掉的那条"独立的路"）

2026-10-08 的口径是 **"即时生效先不做"**，理由是"代价 = 递归重设颜色 + 每页重绘，是独立一件事"。
2026-10-09 erra 定调后改了：**P4 必须带即时生效**，因为它才是社区门槛里最大的一条 —— 一个改完
还得关窗重开的设计器，等于把"试"这个动作的成本拉满，没人会用它调色。

代价的真实形状，落地后量清了（都不是新问题，是原来就知道、现在付掉了）：

1. **`LookAndFeel::refresh()` 远不够**（实测它独自只值 **1222 px**：`PopupMenu` /
   `TooltipWindow` 这类**桌面窗口**不存组件色，只有它们靠 LAF）。`Component::findColour(id)`
   先从**组件自己**存的色里找，找不到才问 LAF。而这个编辑器里组件级 `setColour` 大量发生在
   构造期（扫描器 `_ws/_skin_cache_scan.py`：`total 30  live 12  once 18`），全都存了一份
   "当时"的解析值 ⇒ **LAF 刷新对它们零作用；真正干活的是走树。**
2. **所以每处缓存色都要记下"它来自哪个槽"**。`ostheme::skinColour (component, colourId, slot[,
   alpha])` 做的就是 `setColour` **加上**在组件自己的 `properties` 里记一条
   `"erraSkin.<colourId>" = "<slot>"` 或 `"<slot>:<alpha>"`（无 alpha = 跟随槽、有 alpha = 钉住，
   两种编码**不能合并**）。
3. **属性，不是注册表**：属性随组件一起死，注册表要手工解绑、漏一个就是野指针 —— 而这个编辑器
   大量重建子控件。
4. **算出来的颜色不能记**（`neu::on() ? a : b`、`bad ? kDanger : kOffText`）。它们实现
   `ostheme::SkinAware::refreshSkinColours()` 自己重算。**一个方法、两处调用**（构造函数与这里），
   照 `ErraSynthLookAndFeel::refresh()` 的形状，两处就列不出不同的颜色。
5. **入口只有一个**：`ostheme::refreshSkinTree (body_)`。设计器只报告"表动了"，走哪棵树是
   **editor 的**事（`skinDesigner_->onChanged`）。
6. **★ 在 Slider 上写颜色不只是改颜色 —— 本轮最贵的一条。** JUCE：
   `Slider::colourChanged()` 直接 `lookAndFeelChanged()`（`juce_Slider.cpp:1498`），而
   `Pimpl::lookAndFeelChanged()` 里是 `valueBox.reset (lf.createSliderTextBox (owner))`（`:566`）。
   ⇒ **一个颜色"真的变了"就会把读数框整个重建**，字号取自那一刻在作用域里的 LAF。而 `Slider`
   **没有** `parentHierarchyChanged()` 覆写 ⇒ 读数框**只在构造那一刻**建一次、之后只在
   "颜色真的变了"时被重建。
7. **★ 于是"什么时候造的"变成了"长什么样"**：`bar_` / `dock_` / `keyboard_` 是**成员**，在本体
   构造函数体之前构造 —— 也就是在 `setLookAndFeel (&laf_)` **之前** —— 解析到的是缺省 LAF，
   不是我们的。实测（出厂观感、无任何 flag，同一帧内）：**同一个 `ControlKnob` 的读数在 dock
   面板里是 14 物理行高，在页面上是 9**。两个数字都不是谁定的；本项目唯一声明过的读数字体是
   `ErraSynthLookAndFeel::createSliderTextBox` 里那个 `10.5f bold`。
   ⇒ 后果：**一次 live 改 accent 会顺带改掉字体**（4896 物理像素，一个都不带 accent），而
   "重启进入同一张皮肤"保留 14 —— live ≠ 重启，方向还和颜色毫无关系，**而这正是只盯着颜色
   的判据唯一看不见的东西**。
   ⇒ 修法 = 构造函数末尾对 `body_` 做**一次** `sendLookAndFeelChange()`：每个进程都走、且只走
   一次，所以它**不可能**造成两臂差异（任何两臂都跑的代码都做不到这一点）。它走 `body_`，
   因为那是皮肤走树拥有的同一棵树 —— 两者必须覆盖同一批组件，否则一个能移动另一个放不回去的
   东西。修完：完备性 **0 px**，dock 读数 **h14 → h9**，且出厂观感的逐像素差异**就是那 4896 px
   本身**（全部落在读数行，零散点）。

**判据**（这条判据存在的理由：live 只要和"重启加载"差一个像素，它就是**第二个渲染器**，
每张皮肤都会有两个正确答案）：

对比不是"手画的期望图"，而是**同一张表的两条到达路径**：

    A  ERRA_SYNTH_SKIN=C5AllGreen + ERRA_SYNTH_SKIN_EDIT=<17 对全红>
       → 树建在绿表上，然后表被改写并刷新。跟随槽的控件全红；把解析值缓存在构造期的留在绿。
    B  ERRA_SYNTH_SKIN=C5AllRed
       → 同一张表，但第一个控件出生时它就是红的。

所以 A != B 的位置**恰好**是"缓存值没跟上"的位置，A == B 就是完备性证明 —— 它不是渲染测试，
画不出漂亮就能过；只有"不缓存"才能过。三帧而不是两帧：A 与 A2 是**同一配置抓两次**，只有
`A == A2 != B` 才算证据（`_ws/_c5_complete.py`），而**噪声底非 0 时判据不下结论**
（`INCONCLUSIVE`）—— 那时任何"差异"都可能是抓图而不是产品。这一条是量出来的：一次对照
（两臂同表）跑出 `live vs live2 = 19018 px`，若无此闸就会被读成"0 px 通过"。

| 判据 | 结果（2026-10-10，三目标构建 `exit=0`，feature-string **13/13**） |
|---|---|
| 完备性：17 对 accent 全改 | **PASS 0 px**，噪声底 **0** |
| 完备性：只改 `osc` 一对 | **PASS 0 px**，噪声底 **0** |
| 出厂观感 vs 本轮之前（无环境变量，排端口框） | **4896 px，全部落在物理行 831..845**（=dock 三个面板的读数行，即第 6/7 条那次统一），**零散点** |
| dock 读数行高 A/B（同配置 C5AllRed / OSC） | **h14 → h9**；标签行 h10 不动 |

`ERRA_SYNTH_SKIN_EDIT` 是"设计器改了一个槽"的**机器可达形式**：一个控件没法被测试点击，
所以把它的动作做成 flag —— 与 `ERRA_SYNTH_TAB` 同一个理由。它做的**恰好**是
`onChanged` 做的两件事（写槽、走树），所以上面第二行成立就等价于"live 与重启同图"。

⚠ **这条判据自己的两个坑（都踩过，别重犯）**：
① **规格串里不能有换行** —— 一次 `C5_EDIT="$(cat _ws/_c5_spec.txt)"` 把文件顶上的生成日志
一起喂了进去，于是第一个 token 成了 `wrote C:\…17 pairs\nwrote…\n\nosc=#ffff0000`，它的"名字"
再也匹配不上任何槽 ⇒ **`osc` 整对丢了**，判据报 **243724 px 的"accent 没跟上"**，看着像产品坏了，
其实丢的是解析器的输入。**要用 `tail -1` 取那一行**，并当场 `echo` 它的长度与前 40 字符。
② **空白帧是最贵的假绿** —— 一张 17.6 KB、采样全白的 `c5new_noenv.png` 差点被读成"改动把界面
弄坏了"。图像判据前先问「图上有东西吗」：唯一颜色数 < 100 就重抓。

⚠ **抓图纪律（2026-11-15 起可撤掉排除框）**：顶栏右上角的 `control :9765` / `:9766` 曾经是
**每次启动都可能不同**的读数（端口由系统分配），自己占约 37 物理像素，所以 flat 判据都要
`--exclude 1555,55,1585,80` —— 否则"同一版连抓两次"会偶尔非零，那不是噪声底失效，是撞上了
同一个端口号。**这个读数已经移进 SETTINGS ▸ DIAGNOSTICS（只读框）**，顶栏上不再有随启动变化的
像素 ⇒ 2026-11-15 之后的构建不需要这个排除框；按旧框排除仍然安全，只是白排。
注意 `UI_GAP_BACKLOG.md` 里那些"3311 px 全是端口读数"的**历史测量记录**仍然有效 —— 它们描述的
是当时那一版。

---

## 7 能力边界

**这套格式能改**：整机基础色（12）、编辑器专用色（12）、17 个模块/引擎 accent、任何单键
（不必全写）。

**这套格式改不了**（说清楚比含糊好）：

- **尺寸与圆角**：`osui::metrics` 是编译期常量（`kPageHeight` 311 / `kKnobSize` 44 …），
  且它们之间有算术关系（`kHeight = bar + tabs + page + dock + keyboard`）。让它们可调是
  §6 的 P6，需要先把"算术关系"变成运行时可求值。
- **字体**：只能换**族**（§3.3.1 的 `font`），字号与行距仍不可调；`osui::labelFont` /
  `valueFont` 这两个出口本身还是编译期常量。
- **控件形状（大部分）**：旋钮弧、tab 底边、pedal 的图形全是绘制代码，不是颜色。`style` 段
  （§3.3）能改的**只有** `neu` 这套原语的参数 —— 圆角上限、阴影距离、阴影深度、光照方向，
  以及光源/阴影两个色 —— 不是任意形状。一个"把旋钮画成方波"的键不存在，也不打算有。
- **桌面窗口**：`PopupMenu` / `ComboBox` 弹层 / `TooltipWindow` 是**桌面窗口**，只吃
  LookAndFeel 颜色（能改），但它们的边框/阴影是系统画的（改不了）。⚠ 这也是**设计器把
  `ColourSelector` 内嵌而不是弹 CallOutBox** 的唯一理由：弹层在 150% 缩放下仍按 100% 画，
  与身后的窗口对"一个像素"的理解不一致（见 §6.1）。
- **standalone 的自画标题条**：不缩放、也不在这套里。

**判定规则**：一个东西如果是**颜色**、或者是 `style` 段已经命名的那个**形状参数**，
它属于这套格式；如果它是**尺寸或任意形状**，不是。加键前先问"它是颜色吗，或者是那七个
style 字段之一吗"。

---

## 8 与 vital 的关系（可选桥，P5）

vital 的 `Skin` 类就在开源仓库里（`/d/vital/src/interface/look_and_feel/skin.{h,cpp}`，已进构建），
86 个 ColorId + 44 个尺寸 ValueId + 29 个 section override，JSON 键是英文名
（`"Widget Primary 1"` / `"Body Text"`）。我们**已经在用它** —— `WavetableEditorOverlay` 里有一个
`Skin skin_`，为了拿它给的 padding 和颜色。

所以 P5 不是"接入一个新系统"，而是"把一个已经链进来的东西读一遍"：皮肤文件里**同时**有
`palette` 和 `vitalskin` 两个段时，先读 `.vitalskin` 当底，再用我们的键覆盖。这样社区皮肤
（forum.vital.audio 的 Skin Sharing Thread、vstskins.space 等）**基础色直接可用**，而我们的
17 个模块色有自己的答案。

⚠ **一处未验证**：v1.5+ 的 `.vitaltheme` 能不能读 —— 手上没有样本，不猜。
⚠ 我们内置的 `resources/skins/default.vitalskin` 是 vital **1.0.5** 时代的。

---

## 9 未决

1. **皮肤要不要能改"模块名到 accent 的映射"**？现在 `accentForName`（`ErraSynthTheme.h`）是硬编码
   的 `std::string` 前缀表。皮肤只管颜色不管映射，读起来更干净；但如果有人想让"delay 用 filter 的
   颜色"，那需要把映射也变成可覆盖的。
2. **`kAccentEngine` 只有 3 个调用点**，值不值得给一个键？（现在给了。）
3. **`reportui::kMinor` 这个别名**要不要在 P2 一并收掉（现在它只是 `osui::kMinor` 的另一个名字）。
4. **`kBarBad` 借用 `oslaf::kFilter2`**（`PluginEditor.cpp`）。调色板没有自己的"错误红"
   （`osui::kDanger #ff6e6e` 是另一个值，换过去会改画面）。第二个调用者出现时给它自己的键。
