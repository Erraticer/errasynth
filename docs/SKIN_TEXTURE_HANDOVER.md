# 皮肤贴图化 —— 交接文档

> **这份文档解决什么**：你接手「把皮肤变成能给贴图」这件事时，**第一天该知道的全部**。
> 意图与分期在 `docs/SKIN_TEXTURE_PLAN.md`；这份是**坐标地图 + 已验证的事实 + 坑 + 器具**。
>
> 交接对象：任何 agent 或人。**先读完这份再动任何文件。** 本文每条断言都带 `file:line` 或复现命令；
> ⚠ 标「推断」的没实测过，别当结论用。
>
> 基线：HEAD `056d693`，2026-10-11 实测。

---

## 1 三十秒版本

```bash
cd "C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth"

# 1. 先读这三份（顺序别换）
#    docs/SKIN_TEXTURE_PLAN.md        ← 为什么做、分几期、待拍板
#    docs/SKIN_FORMAT.md              ← 皮肤格式现在的规格（531 行）
#    docs/SKIN_ECOSYSTEM.md           ← 契约登记册 D1..D8（**D5 就是要改的那条**）

# 2. 摸清接缝（这是本任务可行的根据）
grep -rho "neu::[a-zA-Z]*" Source/ui/*.h Source/*.cpp Source/*.h | sort | uniq -c | sort -rn

# 3. 看先例：小人怎么做的（同一条路，已经跑通）
#    读 Source/ui/MascotPack.h（379 行，全篇注释讲为什么这么做）
#    规格在 docs/MASCOT_FORMAT.md，作者卡在 docs/MASCOT_AUTHORING.md
```

**一句话现状**：皮肤今天只能给 **58 个颜色 + 7 个形状参数 + 12 个区域覆盖**，纯矢量现场绘制，**明令不做位图**（D5）。你要做的是把 D5 改成「贴图可给，逐部件可选，矢量仍是默认与兜底」。**这个窗口期是现在** —— 第三方皮肤 0 张。

---

## 2 坐标地图（文件 → 管什么）

### 皮肤系统（要改的核心）

| 文件 | 行数 | 管什么 |
|---|---|---|
| `Source/ui/Theme.h` | 1090 | **皮肤引擎本体**。58 色槽枚举 `ColorId:49` · 键↔槽表 `keySlots():94` · 12 区域 `SectionId:175` · 形状参数 `StyleParams:313` · 每区域覆盖 `SectionOverride:362` · **句柄类型 `ThemeColour:528`** · 缓存色的重解析接口 `SkinAware:632` · 树遍历 `refreshSkinTree():643` · 装载 `applyByName():903` · 列皮肤 `listSkins():919` |
| `Source/ui/SkinDesigner.h` | 802 | **皮肤设计器**（P4）。58 槽网格 + 内嵌 `ColourSelector` + 12 区域下拉 + 形状控件 + SAVE/SAVE AS/REVERT。**T3 要给它加图片模式** |
| `Source/ui/NeuStyle.h` | 381 | **新拟态绘制原语 —— 外壳的唯一咽喉**。`raised:120` `inset:165` `raisedDisc:213` `insetDisc:253` `insetBehind:308` `raisedBehind:347`（⚠ 后者 0 调用者） |
| `Source/ErraSynthLookAndFeel.h` | 524 | 控件绘制咽喉：`drawRotarySlider:112` `drawButtonBackground:332` `drawTabButton:380` `drawComboBox:444` `drawTextEditorOutline:509` |
| `Source/ui/UiSettings.h` | 562 | 持久化。`themeName():292` / 存 `:459` / 写 `:519` / 默认 `"Default":551` |
| `Source/ui/ErraSynthTheme.h` | 378 | 度量常量（编译期）与 `accentForName()` 的模块名→accent 映射 |
| `Source/PluginProcessor.cpp` | — | `erraSynthSkinsDir():1187` · 出厂皮肤播种 `ensureFactorySkin():1825` · `erraSynthMascotsDir():1218` · `ensureFactoryMascot():2089` |
| `Source/ui/ErraSynthEditor.cpp` | 4667 | 装载 `ErraSynthSkinBootstrap:3324` · `applyByName` 调用 `:3331` · `listSkins` 调用 `:1161/1200` · **缩放 `setTransform:4088`** · 树遍历 `refreshSkinTree(body_):4368` |

### 绘制层（要插查表的地方）

| 文件 | 行数 | 15 处 `fillRoundedRectangle` 之类的规模 |
|---|---|---|
| `Source/ui/Visualisers.h` | 8341 | **`EngineView:87`** —— 全编辑器绘图板的唯一出口，`paint():110` |
| `Source/ui/ErraSynthEditor.cpp` | 4667 | 编辑器本体 + 小人 `MascotBody` |
| `Source/ui/FxPedals.h` | 1843 | 10 个踏板的「图画」（11 处圆角矩形，**是内容不是外壳**） |
| `Source/ui/WavetableEditorPage.h` | 1495 | 21 处圆角矩形，多为内容 |
| `Source/ui/ControlWidgets.h` | 1352 | 控件原语 |
| `Source/ui/ControlCells.h` | 1338 | 控件单元 |
| `Source/ui/ModuleTrain.h` | 2565 | 模块列车 |

### 先例（照抄对象）

| 文件 | 行数 | 为什么读它 |
|---|---|---|
| `Source/ui/MascotPack.h` | 379 | **`SkinPack.h` 要长成它这个样子**。`framesInFolder():139` 数值排序 · `loadPack():178` 逐项失败原因 · `listPackFolders():333` · `frameIndexFor():97` · `clipFor():112` 回落链 · `packNames():359` 菜单列表（出厂项永远在、不重复） |
| `docs/MASCOT_FORMAT.md` | 344 | 格式规格的**写法**（每节末尾给复现命令） |
| `docs/MASCOT_AUTHORING.md` | 164 | 作者向操作卡的**写法** |

---

## 3 皮肤系统现在的真实形状（数字）

| 项 | 值 | 出处 |
|---|---|---|
| 形态 | **单文件** `Documents/ErraSynth/Skins/<名>.erratheme` | `Theme.h:919` 扫 `*.erratheme` |
| 内容 | 纯 JSON，UTF-8，**无位图、无脚本、无外部引用** | `SKIN_ECOSYSTEM.md` §1 |
| 条目 | **41 条 = 12 palette + 12 editor + 17 accent 对 = 58 槽** | `Theme.h:94 keySlots()` |
| 形状 | `style` 段 **7 键**：`shape` `radius` `shadow` `depth` `lightBias` `light` `dark` | `Theme.h:313` |
| 区域 | `sections` 段 **12 节**：`bar` `tabs` `osc` `sample` `fx` `matrix` `modules` `ai` `rec` `dock` `keyboard` `plots` | `Theme.h:175` |
| 回落 | **粒度是键**：缺的键 = 出厂值；未知键忽略；坏文件整份丢弃 | `SKIN_ECOSYSTEM.md` §4 |
| 装载时机 | 编辑器构造期（`ErraSynthSkinBootstrap`，private 基类） | `ErraSynthEditor.cpp:3324` |
| 生效时机 | 换皮肤菜单 → **重开窗口**；设计器 → **即时** | `SKIN_FORMAT.md` §5/§6.1 |
| 持久化 | `UiSettings::themeName_`（跟 `uiScale` 同一个模式） | `UiSettings.h:292/459/519` |

**两个必须理解的机制**（改贴图会碰到它们）：

1. **`ThemeColour` 是 4 字节句柄，不是颜色**（`Theme.h:528`）。它每帧现读表，所以 658 个引用点在换肤后自动看到新值。
   代价：**常量类型必须换**，否则改不到运行时。贴图若要同样「现读」，注册表也要是句柄式的。
2. **`SkinAware::refreshSkinColours()`（`Theme.h:632`）** 是「算出来的颜色」的重新解析口。
   构造期 `Component::setColour()` 缓存下来的实例级颜色**不会**被换肤刷新，除非实现这个接口。
   贴图的 live 更新要走同一条树遍历（`refreshSkinTree`），**不能另起一条路**。

---

## 4 三个咽喉（贴图的三个插入点）

见 `SKIN_TEXTURE_PLAN.md` §2 的图。要点：

| 咽喉 | 位置 | 覆盖什么 | 插入方式 |
|---|---|---|---|
| **外壳** | `NeuStyle.h` 6 个 `inline void` | 面板/卡片/凹槽/页签/键面，**42 个调用点** | 在这 6 个函数开头查「本部件有没有贴图」，有就画图返回 |
| **绘图板** | `Visualisers.h:110 EngineView::paint` | 全编辑器每一块绘图板 | **一个函数**，一处插入 |
| **控件** | `ErraSynthLookAndFeel.h` 5 个 `drawXxx` | 旋钮/按钮/页签/下拉/文本框 | 每个覆写开头查表 |

⚠ **`g.drawImage` 已经能用** —— 树里现有 4 处：`AiPage.h:148`（磁贴）、`AiPage.h:816`（玻璃）、`UserModulesPage.h:868/880`（模块图）。**不要以为要先把图像管线做出来，它已经有了。**

---

## 5 已验证 vs 推断（别把推断当结论）

**已实测**（可当场重跑）：

- 接缝规模：`neu::*` 42 处绘制调用、52 个 `paint()`、403 处 `g.fill*/draw*`、5 个 `drawXxx` 覆写。
- `neu::raisedBehind`（`NeuStyle.h:347`）**0 调用者** —— 定义了没人用。
- 皮肤是**单文件**、按 `*.erratheme` 扩展名扫（`Theme.h:919`）。
- 缩放是**整个画布套一层仿射变换**（`ErraSynthEditor.cpp:4088`）。
- 小人已走通「文件夹 + PNG + json」这条路（`MascotPack.h`，提交 `c5461c8`）。
- `g.drawImage` 现有 4 处调用。
- D5 明令不做位图；`SKIN_ECOSYSTEM.md` 自己写「现在改是零成本」。

**推断（未实测，动手前先验）**：

- ⚠ 「9-slice 能解决非整数缩放模糊」—— **没在本项目量过**。要先做一张 9-slice 面板在 150%/200% 下的实测。
- ⚠ 「贴图查表插在 3 个咽喉就够」—— 数字上成立（42+1+5 覆盖了外壳、绘图板、控件），但**「外壳」的定义边界没量过**：`FxPedals.h` 那 11 处圆角矩形算内容还是外壳？先量再定。
- ⚠ 图片解码开销 —— 应在装载时解码一次（像 `MascotPack::loadPack` 那样 `clip.frames.add(img)`），**不是每帧**。这条是显然的，但没在皮肤路径上量过帧时间。

---

## 6 坑（前 6 条继承自皮肤工作，后 3 条为本任务新引入）

### 6.1 判据类（踩过，会重犯）

1. **噪声底非 0 时判据不下结论。** 一次两臂同表对照跑出 `live vs live2 = 19018 px`，若无闸会被读成「0 px 通过」。沿用 `_ws/_c5_complete.py` 的 `INCONCLUSIVE` 机制。
2. **空白帧是最贵的假绿。** 一张 17.6 KB 全白的截图差点被读成「改动把界面弄坏了」。图像判据前先问「图上有东西吗」：唯一颜色数 < 100 就重抓。
3. **规格串里不能有换行。** 一次 `C5_EDIT="$(cat file)"` 把生成日志一起喂进去，`osc` 整对丢失、报 243724 px。**要用 `tail -1` 取那一行。**

### 6.2 抓图类

4. **排除独立版标题条**（physical `y 0..44`）—— 它自画、不缩放、按钮随焦点变。
5. **排除顶栏端口读数**（`control :NNNN`，每次启动都可能不同）—— `--exclude 1555,55,1585,80`。
6. **带状态的按钮会被持久化**（`MASCOT` 灰↔紫在会话间变）—— 不能拿上一轮截图当基线；正确基线是**同一时刻、同一 settings** 下 `D:/errasynth`（装机版）vs `C:/osb`（新构建）。

### 6.3 本任务新引入

7. **位图缩放模糊** —— UI 靠 `AffineTransform` 缩放，位图非整数倍必糊。**这是本任务的头号技术风险**，不是画图问题。
8. **资产进了文件夹 ⇒ 打包/分发跟着变**：现在 `.erratheme` 是单文件、直链简单；变文件夹后 `pack-release.sh` / 网站直链 / 绿色包拼装都要相应处理。先看 `SKIN_TEXTURE_PLAN.md` §10-5。
9. **不要每帧解码图片**：装载时解码一次、缓存 `juce::Image`（照 `MascotPack.h` 的做法）。皮肤走树遍历时只重载**变了的那张**。

### 6.4 仓库通用坑（与本任务无关，但会绊你）

- ⚠ **`vcvars64.bat` 在本机不可用**：它靠 `reg.exe` 探 Windows SDK，而 `reg.exe` 被沙箱拦截 ⇒ `WindowsSdkDir` 空、所有 TU 一起挂在 `crtdbg.h: No such file or directory`。**症状是「全项目同时挂」就不是代码问题。** 修法：别调 vcvars，在 .bat 里手设 `INCLUDE`/`LIB`/`PATH`（现成模板 `_ws/_mascot_build.bat`）。
- ⚠ **`git commit --only <paths>` / `git commit <paths>` 用「工作树版本」、忽略你构造好的 index** ⇒ 共享工作树里会把并发会话的改动一起提交。**构造好 index 后必须 `git commit -F <msg>`（不带路径）。** 同一个文件可能同时含两个人的改动，要按 hunk 起始行切（`_ws/_split_patch.py`）。
- ⚠ **播种只挂在编辑器构造上**（`ErraSynthEditor.cpp:80`）⇒ **构建不会触发它**。要验必须真跑一次 GUI（`timeout 8 <standalone.exe>` 前台跑；detached `(&)` 起法无效）。
- ⚠ **`ninja -n` 判不准 up-to-date**（`-n` 不执行命令、拿不到 glob 重检结果）⇒ 必须真跑一次，看是否 `no work to do` / 零编译目标。
- ⚠ **新增 `resources/{...}` 里的文件必须 reconfigure**：`ERRA_SYNTH_RESOURCES` 的 GLOB（`CMakeLists.txt:261-266`）**不带** `CONFIGURE_DEPENDS` —— 对照 190-212 行那些引擎 GLOB 都带，只有它不带。

---

## 7 器具（现有脚本 + 要新造的）

### 已存在，直接拿来用

| 脚本 | 干什么 |
|---|---|
| `_ws/_mascot_build.bat` | **唯一可用的构建包装**（绕开坏掉的 vcvars）。改路径即可复用 |
| `_ws/_split_patch.py` | 按 hunk 起始行切 patch（共享工作树里只提交自己的改动） |
| `_ws/_c5_complete.py` | 皮肤完备性判据（两臂 + 噪声底闸） |
| `_ws/sect_probe_diff.py` | 把两图差异打成二维字符图 —— **T2 的逐部件隔离判据直接改造它** |
| `_ws/probe_skins/` | 探针皮肤目录（`_probe_bar` / `_probe_dock` / `_probe_plots`） |
| `_ws/_hex_collect_check.py` | 「被删字面量 vs 取代它的常量」逐条比值的模板 |

### 要新造（T1 起）

| 脚本 | 干什么 | 判据 |
|---|---|---|
| `_ws/_skinpack_validate.py` | 校验一个贴图皮肤文件夹（像 `_ws/_mascot_spike/validate.py` 那样） | 与 C++ 读取器**双实现交叉验证**（小人的做法） |
| `_ws/_tex_part_diff.py` | **逐部件隔离判据**：只给部件 X 一张图 ⇒ 差异只能落在 X 的实例位置 | T2 每个部件都要过 |
| `pack-release.sh` / `_zip_package.py` 的适配 | 文件夹形态皮肤进包 | — |

### 环境常量

- 构建树：`C:/osb`，配置 `ERRA_SYNTH_OFFICIAL_UI=OFF`（自研 UI 是产品本体），`Release`。
- 三个产物：`ErraSynth_artefacts/Release/{VST/ErraSynth.dll, VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3, Standalone/ErraSynth.exe}`。
- 皮肤目录：`Documents/ErraSynth/Skins/`（**空**，只有出厂播种）。
- 小人目录：`Documents/ErraSynth/Mascots/`（**独立于 Skins**，出厂 `Default` 已播种）。

---

## 8 不许重犯的错误（本仓库血泪）

1. **不要另起一条 live 更新路径** —— 走 `refreshSkinTree`（`Theme.h:643`），与颜色同一条树遍历。
2. **不要造第四个「正确答案」** —— flat / neu / texture 三条路径下同一张皮肤必须是同一张图。
3. **不要给贴图部件起 `元素×属性` 名**（D1）。语义名：`panel` / `card` / `groove`。
4. **不要因为新增可选段升 `version`**（D4）—— 升了会让新皮肤在旧版本上**整份**拒绝加载。
5. **不要 `git commit <paths>`** —— 用 `git commit -F <msg>`（见 §6.4）。
6. **不要 `touch` 逼重链** —— 只改 mtime，平白让三处二进制换 md5（装机点与已打的包当场过期）。
7. **不要擅自删桌面/用户目录的东西** —— 先给清单、等确认。

---

## 9 术语表

| 词 | 含义 |
|---|---|
| **皮肤 / skin** | `.erratheme`：58 色 + 7 形状参数 + 12 区域。**今天**是单文件 |
| **区域 / section** | 12 个之一（`bar` `tabs` `osc` … `plots`）。`plots` 是**层**不是区域，嵌在其它区域里 |
| **部件 / part** | 本任务新引入：一个可被贴图替换的**语义绘制单元**（`panel` / `card` / `groove`…）。**词汇表未定，T0 要拍** |
| **外壳 / chrome** | 面板、卡片、凹槽、按钮、页签、键面 —— 全部走 `neu::*` 的那一摊 |
| **绘图板 / plot** | `EngineView`，全编辑器曲线板的唯一出口 |
| **咽喉 / chokepoint** | 三个集中绘制出口（`NeuStyle` / `EngineView::paint` / `LookAndFeel` 的 `drawXxx`） |
| **neu** | 新拟态（neumorphism），`style.shape = "neu"` 打开的绘制分支 |
| **D1..D8** | `SKIN_ECOSYSTEM.md` §3 的契约登记册。**D5（不做位图层）是本任务要改的那条** |
| **C5 判据** | 皮肤完备性判据：`ERRA_SYNTH_SKIN` + `ERRA_SYNTH_SKIN_EDIT` 两臂 + 噪声底闸 |
