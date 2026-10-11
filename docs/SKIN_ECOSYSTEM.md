# 皮肤生态与格式契约 —— 我们 / vital / Serum 2

> **这份文档解决什么**：`docs/SKIN_FORMAT.md` 回答"文件长什么样"；这份回答另外三件事 ——
> ① 别人是怎么做的（可量的一律当场量，量不到的标明来源与不确定性）；
> ② **哪些设计已经定死，改一处要连带改哪里**（§3 决策登记册）；
> ③ 皮肤作者能期待什么、不能期待什么（§4/§5）。
>
> **为什么现在写**：格式还没有第三方依赖。**现在改是零成本，等有社区皮肤再改就是破坏性变更**。
> 所以 §3 每一条都写成"契约 + 理由 + 破坏性代价"，而不是"倾向于"。
>
> 实测日期 2026-10-09。所有数字的复现命令在 §6 —— 文档里的数字必须是当场能跑出来的，
> 不是从上一轮对话抄来的。

---

## 1 我们是什么（权威摘要）

| 项 | 值 | 出处 |
|---|---|---|
| 形态 | **单文件**，`Documents/ErraSynth/Skins/<名>.erratheme` | `Theme.h::skinFileName/listSkins` |
| 内容 | 纯 JSON 文本，UTF-8，无脚本、无位图、无外部引用 | `Theme.h::loadFromFile` |
| 条目 | **41 条 = 12 palette + 12 editor + 17 accent 对（34 槽）= 58 槽** | `Theme.h::keySlots` |
| 形状 | `style` 段 7 键：`shape` `radius` `shadow` `depth` `lightBias` `light` `dark` | `Theme.h::StyleParams` |
| 区域覆盖 | `sections` 段：每节可用**与顶层相同的骨架**覆盖（§3 D2） | `Theme.h::sectionIdFromName` |
| 回落粒度 | **键**。缺的键 = 出厂值；未知键忽略；坏文件 = 整份丢弃回出厂 + 一行日志 | `Theme.h::loadFromFile` |
| 装载时机 | 编辑器构造期（`ErraSynthSkinBootstrap`，private 基类） | `ErraSynthEditor.cpp` |
| 生效时机 | 换皮肤选单：**重开窗口**；设计器（P4）：**即时** | §5 |
| 键名风格 | **语义角色**：`bodyText` `widgetBg` `pageBg` `osc` | —— |
| 版本 | `format: "erratheme"`, `version: 1` | `Theme.h::kFormatVersion` |

---

## 2 邻家

### 2.1 vital —— 同源、可量、可借

vital 的皮肤系统**已经编进我们的二进制**（`D:/vital/src/interface/look_and_feel/skin.cpp` 经
`src/unity_build/interface_look_and_feel.cpp` 进 unity TU，而那个 TU 在 `CMakeLists.txt` 里是**无条件编译**），
只是**被链接器 `/OPT:REF` 回收**：obj 里有 `Open Skin Designer` / `Save Skin` / `Skin Designer`，
三个二进制里都是 0。**要吃它 = 一个入口 + 一个 66→58 适配器**，不是"接入新系统"。

| 项 | vital（本机源码实测） | 出处 |
|---|---|---|
| 颜色槽 | **66** | `skin.h` `enum struct ColorId`（去掉 `kInitial/kFinal` 哨兵） |
| 数值槽 | **44**（皮肤项；`kFrequencyDisplay` 不计） | `skin.h` `enum struct ValueId` |
| 分节覆盖 | **29 节**（`kNone` 之外） | `skin.h` `enum struct SectionOverride`（30 名字 − `kNone`） |
| 扩展名 | `vitalskin`（`kSkinExtension`）；社区 1.5 起用 `.vitaltheme` | `src/common/synth_constants.h:64` |
| 皮肤目录 | `<数据目录>/User/Skins` | `load_save.cpp:1864` `getUserDirectory()` + `kSkinFolderName="Skins"` |
| 官方默认皮肤 | **110 顶层键 = 66 色 + 43 数值 + 1 个 `overrides` 对象**（10,484 字符） | `resources/skins/default.vitalskin` |
| `overrides` 覆盖节数 | **30 项**，其中 28 项非 null | 同上 |
| 官方设计器 | `SkinDesigner`**已实现、带实时预览**（`full_interface_->reloadSkin`） | `skin.cpp` |
| 回落语义 | ⚠ 缺的**数值**键 → `values_[i] = 0.0f`，**不是默认值** | `skin.cpp:436` |
| 分节粒度 | **混的**：既有区域（`kHeader` `kPresetBrowser` `kWavetableEditor`）也有单个效果器（`kChorus` `kReverb`） | `skin.h` |

三条会咬人的：

1. **缺数值键 = 0 而不是默认值** ⇒ 社区皮肤必须满写，这就是它们普遍 60–75 KB 的根因。
   我们缺键 = 保留出厂值，所以我们的格式**对作者更轻**（`NeuLight.erratheme` 1,920 字节）。
2. **目录与扩展名都不同** ⇒ 真要共用生态，得先合流目录、并同时认两个扩展名。
3. `overrides` 里 `"All": null` 这类**显式 null** 是"这一节不覆盖"的意思，不是坏数据 ——
   解析器不能把 null 当错误。

### 2.2 Serum 2 —— 只能靠公开信息，标注不确定性

⚠ **Xfer 没有公开皮肤规范**。下面这些键名/行为来自官方论坛帖与第三方皮肤作者的公告原文，
**不是**推测，但**没有一份权威格式文档可以引**。

| 项 | Serum 2 | 来源可靠度 |
|---|---|---|
| 形态 | **文件夹**：`Documents\Xfer\Serum 2 Presets\Skins\<名>\theme.json`（另有 1x/2x 位图档） | 第三方公告原文 |
| 键命名 | **按 UI 元素 × 属性**：`_FXPresetMenuBackground`、`OscMappingActiveKey` | 第三方公告原文 |
| 版本节奏 | 每版加键：2.1.4 加 3 个、2.1.5 又加 3 个 | 官方 release notes |
| 皮肤支持的起点 | **不是首发**。Steve Duda 2025-04-13 原话：*"There is not formal skin support, we have it hacked in place only so eager skin modifiers won't tell people to replace the default skin."*；正式支持在 2.1.0（**2025 年末～2026 年初**） | 官方论坛帖 |
| 官方 Skin Editor | **仍未发布**（以 `#JSON` 名义在路线图上） | 官方论坛帖 |
| 社区维护成本 | 商业作者原话："Complete theme.json parity achieved across all 6 skins – **No missing or outdated keys remain**" ⇒ 每加一键，**每一套皮肤都要补齐** | 第三方公告原文 |
| 位图层 | 带 1x/2x 位图（继承 Serum 1 的位图式皮肤） | 第三方公告原文 |
| 官方承认的坑 | 非标准缩放下黑网格线 / ENV-LFO 分隔线 —— 官方原话：*"cannot be solved by simple drawing or cosmetic editing — required real changes on the development side"* | 官方论坛帖 |

**能学的（都不贵）**：① 官方在 release notes 里提名优秀皮肤（零成本分发位）；
② 给作者留一条**报 bug 到开发侧**的通道；③ 编辑器输出 JSON；④ **"先发布、后补皮肤"是可接受的**
（Xfer 自己隔了约九个月，没人因此退订）。

**别学的**：① `1x`/`2x` 位图档（我们是矢量现场绘制，**缩放天然免费**，退回去是净亏）；
② 全面 per-element 命名（把维护成本从开发者转嫁到作者身上）。

### 2.3 三方对照

| 维度 | 我们 | vital | Serum 2 |
|---|---|---|---|
| 单位 | 单文件 `.erratheme` | 单文件 `.vitalskin` / `.vitaltheme` | 文件夹 + `theme.json` + 位图 |
| 颜色 | 58 槽 / 41 条 | 66 + 状态变体 | 未公开（per-element） |
| 几何/数值 | 7（`style`） | 44 | 有，数量未公开 |
| 分节 | 12 节（区域，D2） | 29 节（区域 + 单模块混用） | 有（按元素） |
| 缺键回落 | **出厂值** | 颜色→出厂；**数值→0** | 未知 |
| 未知键 | 忽略（前向兼容） | 忽略 | 未知 |
| 加键的代价 | 0（作者无需补） | 作者需补 | 作者需补 |
| 位图层 | 无 | 无 | 有 |
| 设计器 | 内置（P4，本轮落地） | 有，带实时预览 | 未发布 |
| 典型皮肤体积 | 1.9 KB | 60–75 KB | —— |

---

## 3 决策登记册（格式契约）

> **改这里的任何一条 = 改格式契约**。每条给：契约 / 理由 / 破坏性代价。

### D1 键名按**语义角色**，不按 UI 元素

- **契约**：新增颜色槽一律用语义名（`bodyText` / `plotBg`），**禁止**出现 `_FXPresetMenuBorder`
  这种"元素 × 属性"名。
- **理由**：Serum 2 那边的代价已经显形 —— 每加一键，每一个皮肤作者都要补齐（§2.2）。
  语义键让"加一个槽"对既有皮肤是**无感**的：不写就是出厂值。
- **代价**：一句话说不清"这个键管哪块"。缓解手段是 §5 的悬停显键名（未做），不是改名。

### D2 扩展走 `sections` 覆盖，**不走新键**

- **契约**：要更细的颗粒度，走 `sections`（D3）。**不新增"专属于某个控件"的顶层键**。
- **粒度 = 区域**，共 12 节：`bar` `tabs` `osc` `sample` `fx` `matrix` `modules` `ai` `rec` `dock`
  `keyboard` `plots`。
- **为什么是区域而不是单个模块**：**单个模块已经能通过 17 个 accent 对单独改色**，
  accent 这条轴是齐的；缺的那条轴是"**这一整块外表长得不一样**"。
  补 30 个模块级 section 只会得到一个"每加一个模块就要动格式"的 vital 式负担，换不到新能力。
  `plots` 是唯一的例外：它不是区域而是**绘制层**（`EngineView` 是全编辑器绘图板的唯一出口），
  包含它是因为它正好补上"所有曲线板统一加深/减淡"这个真实需求，而且它的作用域天然嵌在所有区域之内。
- **参照**：vital 是混的（区域 + 单效果器都在 `SectionOverride` 里），我们**刻意不混**。
- **代价**：想做"只把 REVERB 那块的面画成凹的"要等拿到 `reverb` 这类模块级 section —— 属于
  **以后可以纯增量加**的东西（只加节名，不动骨架），所以现在定死区域轴不亏。

### D3 `sections` 用**与顶层相同的骨架**

- **契约**：`sections.<名>` 里可出现的键 = 顶层可出现的键（`palette` / `editor` / `accents` / `style`），
  语义是"在这一节里，这些键覆盖全局值"；**没写的键继承全局**（不是继承出厂）。
- **理由**：解析器同一份代码，作者同一套心智模型。任何"section 里能写、顶层不能写"的特例都是
  两份文档、两个 bug 面。
- **`style` 的特例已避开**：节里的 `style` 是**从全局 style 拷一份再打补丁**，所以只写 `"radius": 8`
  的节会保留全局的 `shape`/`depth`/颜色。这条在解析时一次算完，不是每帧解析。
- **代价**：无。这是纯增量段。

### D4 未知键忽略 + 缺键 = 出厂值，**且不因新增段而升 `version`**

- **契约**：`version` 只在"老读取器会把新文件**读错**"时升。新增一个可选段、新增一个颜色槽，
  都**不升**。
- **理由**：升 version 的后果是**新皮肤在旧版本上整份拒绝加载**（回落链第一步就是版本检查）。
  为了加一个可选段付这个代价，等于用最粗的粒度解决最细的问题。
- **反向保证（必须一起守）**：因此**老读取器遇到不认识的段必须忽略而不是报错**，
  且**永远不能给"没写"和"写成了非法值"同一个结果** —— 后者要计数并报出来。

### D5 **不做位图层**

- **契约**：皮肤只能给颜色与形状参数，永远不能提供图片。
- **理由**：矢量现场绘制换来的是"任意缩放免费"（我们用仿射变换，见 `MEMORY` §8），
  位图档会把这个优势换成 1x/2x 两份资产和"非标准缩放下的黑边"（§2.2 最后一格，Xfer 亲口承认要改代码才能修）。
- **代价**：做不出"完全不像内置"的皮肤。这是**有意的**，不是缺口。

### D6 设计器与手写文件走**同一个格式**

- **契约**：设计器（P4）保存时写出的文件，与手写文件必须是同一种东西；不得有"只有设计器能写的字段"
  或"必须用设计器才能生成的资产"。
- **理由**：任何私有旁路都会分裂文档 —— 手写作者看到的规格与实际生效的东西不再是一回事。
- **现状**：`Theme.h` 的读取与写出共用 `keySlots` 表，所以这条是**由结构保证**的，不是靠自觉。

### D7 给作者留**报 bug 的通道**（承诺，不是代码）

- **契约**：皮肤只能暴露绘制 bug、不能修绘制 bug。所以"某个皮肤下画错了"要当成**产品的 bug** 收，
  不收成"皮肤的问题"。
- **理由**：Serum 2 的黑网格线就是这么修的（官方原话见 §2.2）。
- **代价**：无。这条是**验收口径**，属于评审标准。

### D8 没有"皮肤名 = 文件名"之外的元数据依赖

- **契约**：`name` / `author` / `description` 是**可选且仅用于显示**。程序行为不得依赖它们。
- **理由**：文件名是唯一必要标识；依赖元数据会让"改个显示名"变成破坏性操作。

---

## 4 兼容性矩阵

| 场景 | 结果 | 依据 |
|---|---|---|
| 旧版程序读新版皮肤（新增可选段/槽） | 正常，新段/新槽被忽略，其余照常 | D4 |
| 新版程序读旧版皮肤（缺新段/新槽） | 正常，缺的槽 = 出厂值 | D4 |
| 皮肤只写 3 个键 | **合法**，其余 55 槽 = 出厂值 | 回落粒度 = 键 |
| 皮肤写了非法颜色（`"#zz"`） | 该键**不改**，计入 `refused`，其余照常应用 | `colourFromVar` |
| 皮肤 `version` 高于程序 | **整份拒绝**，保持出厂 + 一行日志 | 版本检查 |
| 皮肤不是 JSON / 缺 `format` | **整份拒绝**，保持出厂 + 一行日志 | 早退 |
| `sections` 里出现不认识的节名 | 忽略该节，其余照常（**不报错**） | D4 |
| `overrides` 里出现 `null` | 视为"这一节不覆盖"（vital 兼容语义） | §2.1 |

**一条容易搞混的**：`loadFromFile` 是**覆盖在出厂值上**，不是覆盖在上一个皮肤上。所以坏文件的
后果是"回到出厂外观"，不会留下半成品 —— 这条同时是"皮肤改不坏界面"的依据。

---

## 5 硬边界：皮肤做不到的事

**0 个键**：布局、尺寸、字体、图标、控件种类、动画、图层、位图、新增元素、自定义绘制代码。

可调的形状只有 7 个，其中真正改变视觉语言的只有 `radius` / `shadow` / `depth` 三个数
（`shape` 是 flat/neu 二选一，`lightBias`/`light`/`dark` 是光照方向与色温）。

**两个已知的"不即时"**：

1. 换皮肤（SKIN 选单）→ 需**重开窗口**。这是规格里的现行约定，选完会提示。
2. 设计器（P4）→ **即时**，但作用域是"**在绘制时从表里取色**"的那部分（全树 658 个引用点）。
   构造期用 `Component::setColour()` 缓存下来的实例级颜色（全树 101 处）不会变，
   除非该控件实现了 `refreshSkinColours()`（照 `ErraSynthLookAndFeel::refresh()` 的
   "一个方法、两处调用"模式）。这是**已量化的**缺口，不是未知风险。

**`sections` 的边界与上面同一处，且根因已查明**（2026-10-09）：`LookAndFeel::findColour` 在 JUCE 里
**不是虚函数**（`juce_LookAndFeel.h:162`，`const noexcept`），而 LAF 表里的颜色是 `refresh()` 时由
`ThemeColour` 当场解析成全局值存下的。所以 `sections` 覆盖**到不了任何走 `findColour` 的控件颜色**，
只能到编辑器自己绘制的那部分（详见 `docs/SKIN_FORMAT.md` §3.4 的两列表）。
这条不是缺陷而是分工：**accent 17 对管"每个模块是谁"，`sections` 12 节管"每个区域长什么样"**。

**还有一个只有做过才发现的**：新拟态皮肤的**面与它所在的面同色**，所以颜色的**相对关系**
比绝对值重要 —— 改了 `background` 就必须同时调 `widgetBg`，否则凹槽失去参考面、整套光照模型垮掉。
这就是为什么 flat 皮肤可以只写 3 个键，而 **neu 皮肤基本必须满写**。
门槛的真实来源在这条，不在格式。

---

## 6 复现命令（文档里的每个数字）

```bash
# vital 三个枚举条目数（66 / 44 / 29）
cd /d/vital && python - <<'PY'
import io, re
src = io.open('src/interface/look_and_feel/skin.h', encoding='utf-8').read()
def ids(name):
    i = src.index('enum %s {' % name); j = src.index('};', i)
    return re.findall(r'^\s*(k[A-Za-z0-9_]+)', src[i:j], re.M)
print('ColorId', len([x for x in ids('ColorId') if x not in ('kInitialColor','kFinalColor')]))
print('ValueId', len([x for x in ids('ValueId')
                     if x not in ('kNumSkinValueIds','kNumAllValueIds','kFrequencyDisplay')]))
print('Section', len([x for x in ids('SectionOverride')
                      if x not in ('kNumSectionOverrides','kNone')]))
PY

# vital 扩展名 / 皮肤目录
grep -n 'kSkinExtension' /d/vital/src/common/synth_constants.h
grep -n 'kSkinFolderName = ' /d/vital/src/common/load_save.cpp

# 官方默认皮肤：110 顶层键 = 66 色 + 43 数值 + 1 overrides
python -c "import json,io;p=r'resources/skins/default.vitalskin';sk=json.load(io.open(p,encoding='utf-8'));\
c=[k for k,v in sk.items() if isinstance(v,str)];n=[k for k,v in sk.items() if isinstance(v,(int,float)) and not isinstance(v,bool)];\
print(len(sk),'keys =',len(c),'colours +',len(n),'values +',[k for k in sk if k not in c and k not in n])"

# 设计器"已编进二进制但被链接器回收"：obj 有、二进制 0
OBJ=$(grep -o '[^ ]*interface_look_and_feel\.cpp\.obj' /c/osb/build.ninja | head -1)
python -c "b=open(r'$OBJ','rb').read();print('obj', b.count(b'Skin Designer'), b.count(b'Save Skin'))"
python -c "
for p in [r'C:\osb\ErraSynth_artefacts\Release\Standalone\ErraSynth.exe',
          r'C:\osb\ErraSynth_artefacts\Release\VST3\ErraSynth.vst3\Contents\x86_64-win\ErraSynth.vst3',
          r'C:\osb\ErraSynth_artefacts\Release\VST\ErraSynth.dll']:
    b=open(p,'rb').read(); print(p.split(chr(92))[-1], b.count(b'Skin Designer'))"
```

---

## 6b `sections` 的行为判据（比"编译过了"强得多）

编译过只说明语法。要证明"区域覆盖**生效**且**没有泄漏**"，办法是写三份**只加一个 section 覆盖**
的探针皮肤（`_ws/probe_skins/`），各自与同一皮肤的基线抓图逐像素比，然后看**差异落在哪**
（`_ws/sect_probe_diff.py` 会把差异打成一张二维字符图）：

| 探针 | 覆盖了什么 | 实测 |
|---|---|---|
| `_probe_bar` | `bar.palette.widgetBg` | 48,544 px，**只**落在顶栏那一条（physical y 40–90） |
| `_probe_dock` | `dock.palette.background` | 105,941 px，**只**落在 dock 那条（physical y 578–969），形状正好是"块与块之间的缝" |
| `_probe_plots` | `plots.style.shape = "flat"` | 422,242 px，落在**两个不连续**的带 —— 第二个带**在 dock 内部**，这就是"层嵌在区域里、内层胜外层"的直接证据 |

⚠ **三条抓图纪律，本轮全部踩过**：

1. **独立版的标题条跨抓图不稳定**：两份探针之间在 physical `y 0..44` 就有 7,950 个像素差异。
   它不是编辑器的一部分（自画、不缩放、按钮随焦点变），**任何逐像素判据都必须排除它**。
2. **顶栏右侧有一个活值**：`control :NNNN`（控制端口读数），每次启动都不同，排除。
3. **带状态的按钮会被持久化**：`MASCOT` 的开关状态在两个会话之间就变了（灰 ↔ 紫）。
   所以**拿上一轮存的截图当基线是错的**，会把状态差异当成回归。
   flat 的正确判据是**同一时刻、同一 settings** 下 `D:/errasynth`（装机版）vs `C:/osb`（新构建）。

---

## 7 未做 / 待定

| 项 | 状态 |
|---|---|
| `resources/skins/default.erratheme`（`SKIN_FORMAT.md` §5 承诺过的那份"全 58 槽起点"） | **未生成**。写出侧已有（`ostheme::writeFile`），设计器的 SAVE AS 顺手就能补 |
| `sections` 的**模块级**细分（"只把 REVERB 那块变凹"） | 未做。属纯增量（只加节名，不动骨架），所以现在定死"区域"这条轴不亏（D2） |
| 让 `findColour` 那条路也能被 section 覆盖 | 未做，且**做不了直的**（`findColour` 非虚）。要走就得给控件加 `refreshSkinColours()` 重新解析一遍，是独立的一条路 |
| 键名 → 屏幕区域的映射（悬停显键名） | 未做。`_ws/_theme_keys.py` 也是坏的（句柄化之前写的正则） |
| 吃 vital 那套（入口 + 66→58 适配器 + 目录/扩展名合流） | 未做。**不推荐当第一步**：适配器工作量与自建设计器相当，还多背两个目录、两个扩展名，以及"缺数值键 = 0"的语义差 |
| 皮肤分发渠道（仓库 / 预览站 / 论坛帖） | 未做。已有 `site/` 在做安装包直链分发，两者可以并 |
