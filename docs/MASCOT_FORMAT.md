# 小人（mascot）格式 —— 用户自己做角色

> **状态：已接入引擎（2026-10-09）。** 本文是这份格式的唯一规格。
> 每一节末尾的数字都能用 `_ws/_mascot_spike/` 里的脚本重跑出来。
>
> 决策（erra, 2026-10-09）：**帧序列贴图，不规定形变。** 用户给一串 `00.png 01.png …`，
> 引擎按 host 的拍相位挑第几张显示 —— 不做补间、不做挤压、不做旋转。
> 理由：① 不会写代码的人也能做（PNG + 透明通道，任何画图工具都能导出）；
> ② "引擎对图做形变"这条路对位图是错的（见 §8）；③ 引擎侧只要一行。
>
> 补充决策（erra, 2026-10-09 晚，四条）：
>
> 1. **不再走纯矢量 —— 贴图是主路径。** 矢量绘制降级为「一个包都读不到时」的兜底（§4.4），
>    它不再出现在菜单里，也不是任何一条正常的绘制路径。
> 2. **只有两个状态**：`idle` 待机 / `active` 播放（§4）。早先草案里的第三个
>    `hover` **取消** —— 右上角那个 `×` 是代码画的 UI 覆盖层，跟角色资产无关。
> 3. **出厂角色叫 `Default`**，由现有的矢量公式在首次运行时**烤成 8+8 帧**播种进
>    `Mascots\Default\`（§3.1）。零美术成本，外观就是今天这个样子。
> 4. **能不能换、换哪个，是小人窗口自己的右键菜单**（§4.1）；换角色**不用重启**，
>    跟换皮肤不一样（§4.2）。
> 5. **贴图不跟主题变色**（§4.3）—— 作者画死什么颜色就是什么颜色。

---

## 1 现状（2026-10-09 实测）

| 项 | 事实 | 证据 |
|---|---|---|
| 绘制方式 | **贴图是主路径**（§9）；矢量绘制保留为「一个包都读不到」的兜底（§4.5） | `Source/ui/ErraSynthEditor.cpp:111` `MascotBody::paint` |
| 窗口 | **120×120 方形**、无边框、always-on-top、不可缩放 | `ErraSynthEditor.cpp:24` `kMascotSize` |
| 舞台 | `reduced(6,6)` = 108×108，再被 `removeFromBottom(20)` 切掉 BPM 条 ⇒ **角色可用区 108×88** | `ErraSynthEditor.cpp:125-126` |
| 驱动 | 30 Hz `timerCallback`；`moving_` = 本 tick 的 ppq 变了吗；`beatPhase_ = ppq - floor(ppq)` | `ErraSynthEditor.cpp:65,75` |
| 停播 | `idlePhase_` 自由跑，周期 **2.6 s**（`+1/30/2.6` 每 tick），刻意不挂 BPM | `ErraSynthEditor.cpp:83` |
| 颜色 | **全部取自主题** —— 身体 `kAccentVoice.base`、卡片 `kWidgetBg`、眼 `kPageBg`、字 `kBody` | `ErraSynthEditor.cpp:118-190` |
| 用户控制面 | `mascotOn` / `mascotX` / `mascotY`，加上 **`mascotName`**（当前是哪个角色，§4.3） | `Source/ui/UiSettings.h:325-340` |
| 存放目录 | `Documents\ErraSynth\Mascots\` **已存在、是空的**（10-07 随内容目录一起建） | 实测 |
| 目录 API | `erraSynthMascotsDir()` **已存在，零调用者** | `Source/PluginProcessor.cpp:1212` |
| 上游先例 | **没有。** vital 全仓库搜 `mascot` 零命中 | `D:/vital` |

⚠️ **一处要纠正的旧注释**：`PluginProcessor.cpp:1122` 写着「Vital libraries are: Presets,
Wavetables, Samples, Skins, Modules, Mascots」。**这句是错的** —— vital 上游
`D:/vital/src/common/load_save.cpp:50-55` 只有 `User` / `Presets` / `Wavetables` / `Skins` /
`Samples` / `LFOs`，全仓库搜 `mascot` **零命中**。
`Mascots` 是我们 10-07 自己加的空槽。别把它当"上游约定"来论证设计。

---

## 2 落点：独立于 `Skins`，不塞在一起

回答"能不能独立出来"：**能，而且位置已经在那儿了。**

| | skin | mascot |
|---|---|---|
| 描述文件 | 一个 `.erratheme` | 一个 `mascot.json`（同族格式，同 `format`/`version` 头） |
| 落点 | `Documents\ErraSynth\Skins\` | `Documents\ErraSynth\Mascots\` |
| **容器** | **一个文件**（纯颜色数据，~2 KB） | **一个文件夹**（描述 + N×状态×帧 二进制贴图） |
| 重新扫描 | 每次开菜单重读磁盘 | 同 |
| 库内先例 | — | **不是 `Skins\`，是 `Modules\`**（一个文件夹 + 一个 json + 资产） |

差别只在最后两行：**皮肤是数据，小人是数据 + 资产**。所以真正的先例是
`UserModulesPage::collectFrom()`（`Source/ui/UserModulesPage.h:1843`）—— 它已经在做
"`Modules\<名字>\<名字>.wasm`，文件夹名就是资产名"这件事。mascot 抄的是这套，不是 Skins。

**独立的好处**（不只是整齐）：删一个小人 = 删一个文件夹；小人包可以随便塞几百 KB 的贴图，
而皮肤应该保持轻量到能直接贴给别人；两者的作者群体大概也不重叠（配色的人 ≠ 画角色的人）。

---

## 3 资源包结构

```
Documents\ErraSynth\Mascots\
├── Default\                      ← 出厂角色，首次运行播种（§3.1）
│   ├── mascot.json
│   ├── active\  00.png 01.png … 07.png
│   └── idle\    00.png 01.png … 07.png
└── Pip\                          ← 文件夹名 = 角色 id（同 Modules 的约定）
    ├── mascot.json               ← 清单，必须有
    ├── active\                   ← 走带在跑，跟拍跳
    │   └── 00.png  01.png  … 07.png
    └── idle\                     ← 走带停了，自由呼吸
        └── 00.png  … 03.png
```

**只有两个状态目录**（§4）。`active\` 是播放中，`idle\` 是待机。没有第三个。

**被否掉的几种形态**：

| 形态 | 为什么不 |
|---|---|
| PNG 直接摊在 `Pip\` 下 | 状态分不开，而状态是真实存在的（见 §4） |
| 一个 GIF 动图 | **JUCE 解不了**（见 §5） |
| 一个 sprite sheet 单文件 | **第二期已做**：`source: "sheet"` + 行列数，见 §5.1。第一期没做是因为得先定下"一格必须等于画布"这条几何，否则切出来对不上 |
| 第三个 `hover\` 目录 | 早先草案有，**已取消**：指针悬停不是角色在做什么，是窗口在响应鼠标，那件事属于 `×` |

---

### 3.1 出厂包 `Default`

`Mascots\Default\` 里那些 PNG **不是打包时塞进去的**，而是首次运行时插件自己烤出来的：
拿现有的矢量几何公式离屏画 8 帧 `active` + 8 帧 `idle` 写成 PNG 落盘。形状与
`ensureFactorySkin()`（`PluginProcessor.cpp:1816`）完全一样。

| 项 | 事实 |
|---|---|
| 触发 | `erraSynthMascotsDir()` 内调 `ensureFactoryMascot()`，**每会话一次**（同 skin / 预设） |
| 判据 | `Mascots\` 下**一个角色文件夹都没有**才播种。有任何一个 = 这个库是用户的 |
| 删了会回来吗 | **不会。** 同 `Default.errasynth`：删掉是一次真删除 |
| 为什么不留个空目录 | 空目录教不会任何人格式；一份能打开、能照抄、能改的例子才有用 |
| 颜色 | 用的是**播种当时**的主题色。之后换皮肤这份包不跟着变（§4.4） |

⚠️ 所以「出厂角色」在**引擎侧有两条实现**：磁盘上有 `Default\` 就读它的帧；
用户把 `Default\` 删了就回落内置矢量（§4.5）。菜单里 `Default` 这一项**永远在** ——
跟 `ostheme::listSkins()` 永远把 `Default` 放第一位是同一个形状。

---

## 4 状态：只有两个

这两个**不是为新格式发明的**，是现在那份矢量代码已经在分支的两个条件：

| 状态 | 代码里的判据 | 目录 | 今天长什么样 |
|---|---|---|---|
| `idle` 待机 | `!moving_` —— host 的 ppq 没动 | `idle\` | 缓慢呼吸（3.5% 幅度），**不跟 BPM** |
| `active` 播放 | `moving_` —— host 的 ppq 动了 | `active\` | 跟着拍跳，一拍落地闭眼一次 |

判据一行都不用新写：`moving_` 就是 `ErraSynthEditor.cpp:67-84` 那个「本 tick 读到的
ppq 和上一 tick 差没差」。它不依赖宿主暴露播放标志 —— 这正是它能在任何宿主里工作的原因。

⚠️ 早先草案里的第三个 `hover` **取消**。理由不是做不出来，是**它不属于角色**：
`closeHot_` 说的是指针在不在窗口里，窗口对此的响应是右上角浮出那个 `×` ——
那是 UI 覆盖层，由代码直接画（`ErraSynthEditor.cpp:182-192`），跟用户画的贴图无关。
把它做成资产 = 要求作者为"鼠标悬停"再画一套动画。

**回落规则**（缺哪一级就退到下一级，一定能跑）：

```
active ──缺──▶ idle ──缺──▶ 内置矢量角色（§4.4）
```

所以**只画一套 `idle` 也是合法包**。这是刻意的：门槛应该是"能画出第一张图"，
不是"能画出两套动画"。

---

### 4.1 切换：小人窗口自己的右键菜单

小人的右键菜单今天就存在（`Put it back` / `Hide the mascot`，`ErraSynthEditor.cpp:236-250`），
加一个 `Character ▸` 子菜单，列出 `Mascots\` 下的所有角色，当前那个打勾。

| 决策 | 为什么 |
|---|---|
| 放在小人身上，不放编辑器顶栏 | 菜单就在小人身上 —— 右键它就能换它。跟 `Put it back` 同一个道理：**需要的时候够得着** |
| 不进 SETUP 页 | 换角色是"对小人本身"的操作，不是合成器的偏好 |
| 每次开菜单重读磁盘 | 抄 `showSkinMenu()`（`ErraSynthEditor.cpp:986`）：丢个文件夹进去，不重启就能在菜单里看到 |
| 选中即生效 | 不弹 AlertWindow、不问"要重开窗口吗" —— 见 §4.2 |

包读不出来（比如 `mascot.json` 写错）**不静默消失**：菜单里仍然列出它，选中时
把 `Pack::error` 的原因说出来。一个安静不出现的文件夹，用户会以为是插件没扫到。

---

### 4.2 换角色不用重启

这是它跟**换皮肤**最重要的一条差别，也是这个功能比皮肤好做的原因：

| | 换皮肤 | 换角色 |
|---|---|---|
| 生效方式 | **要重开编辑器窗口** | **立刻** |
| 为什么 | 66 处 `setColour` 全在构造函数里，LookAndFeel 只建一次 | 小人每 30 Hz `repaint()`，包只是一个可替换的成员 |
| 代码依据 | `applyByName()` 全仓库唯一调用点在 `ErraSynthEditor.cpp:3124`（编辑器构造时） | `MascotBody::timerCallback` → `repaint()`（`ErraSynthEditor.cpp:108`） |

所以 `showSkinMenu` 里那句 "Reopen this window to see it" 在角色菜单里**不需要**。

---

### 4.3 贴图不跟主题变色

**行为变化，要知道**：今天那个矢量小人用 `kAccentVoice.base`，换皮肤会跟着变色
（`ErraSynthEditor.cpp:159`）。**贴图不是** —— 作者画成什么颜色就是什么颜色。

| | 矢量（今天） | 贴图（改后） |
|---|---|---|
| 换皮肤 | 角色跟着换色 | **不变**，作者画的 |
| 谁决定颜色 | 主题表 | 作者 |

这是刻意的，不是丢了个功能：让引擎给贴图乘主题色，等于让一张彩色插画
在换皮肤时整体偏色 —— 换到浅色主题会泛白，换到深色会发灰。**插画的颜色是
插画的一部分**，不该被主题覆盖。

⚠️ 副作用：出厂 `Default\` 是用**播种当时**的主题色烤的（§3.1），
所以同一台机器上换皮肤后再看，角色的颜色是"第一次运行那天的"。这是接受的。

---

### 4.4 兜底：一个包都读不到时

**矢量绘制不删。** 它降级成最后一道：磁盘上一个可用包都没有时，画矢量小人。

理由很实际：**一张图都画不出来时，窗口一片空白。** 用户看到空窗口的第一反应是
"插件崩了"，而不是"我的包坏了"。宁可回到旧版长相，也不要一个会让人以为出事的空白。

这条路径**正常永远走不到**（§3.1 会播种 `Default`），它只在用户把 `Default\` 也删了
的时候兜底。它**不出现在菜单里**，也不是任何一条正常绘制路径 —— 贴图仍然是主路径。

---

## 5 帧命名

`00.png  01.png  02.png …`，**扩展名之前必须全是数字**。

| 写法 | 行不行 |
|---|---|
| `00.png` `01.png` … `07.png` | ✅ 推荐 |
| `0.png 1.png … 7.png` | ✅ 也行（不强制补零） |
| `1.png 2.png … 10.png` | ✅ 也行 |
| `frame_01.png` | ❌ 被忽略 |
| `reference.png` / `.DS_Store` | 忽略，**不报错** |

**排序按数值，不按文本**。`"10.png" < "2.png"` 是文本序 —— 照文本排会把循环放乱。
C++ 侧用 `stem.getIntValue()` 排（`MascotPack.h` 里已实现），Python 侧同样（`validate.py`）。

补零是**习惯，不是要求** —— 但建议补到 2 位（≤ 99 帧），因为资源管理器里好看，而且
作者拿别的工具批处理时不容易错。

### 5.1 或者：一张单图（sprite sheet）

不想导出 8 个文件、也不想管命名，就把一拍的帧横着拼成一张图，在清单里声明行列数：

```json
"active": {
  "source": "sheet", "file": "active.png", "cols": 8, "rows": 1,
  "loop": { "unit": "beats", "value": 1 }
}
```

| 字段 | 说明 |
|---|---|
| `source` | `"frames"`（默认，**省略就是它**）或 `"sheet"`。别的值直接判整包读不出来，不会被悄悄当成帧序列 |
| `file` | 单张 PNG，相对包目录的文件名。它**顶替 `dir`**：写了 `source: "sheet"` 就不再找状态目录 |
| `cols` / `rows` | 正整数。格子按**阅读顺序**排：先左到右，再上到下 |

三条硬规则，任一条不过 = 整包读不出来，报错会点出文件名：

1. `cols` / `rows` 都是正整数 —— **JSON 里必须是整数**。`true`（在 JSON 里也是 1）、
   `8.0`、`"8"`、`0` 都算非法：C++ 用 `var::isInt()` 判、`validate.py` 用
   `isinstance(v, int) and not isinstance(v, bool)` 判，两边对这四种给出的结论一致；
2. 图宽能被 `cols` 整除、图高能被 `rows` 整除 —— 否则"切格"就是**截断**，
   最后几列像素会被悄悄丢掉；
3. **一格**是画布的整数倍，且横纵倍率相等（与 §6.1 那条同源）。

第 2、3 条合起来，就是"`cols*rows` 与文件里实际画了几格一致"这件事**能查的部分**：
单看图是看不出作者本来画了几格的，能查的只有几何。举个数（实测过的反证）：
一张宽 1728 的 8 格图，把 `cols` 写成 7 ⇒ 1728 除不尽，规则 2 报
`active.png 是 1728x176，切不成 7x1 个等大的格`；写成 4 ⇒ 1728 除得尽，但格子变成
432×176，横向 4×、纵向 2×，规则 3 报
`active.png 的格是 432x176，横纵倍率不一致（4x vs 2y）`。⇒ **改 `cols` 之前先量图宽。**

两种写法读出来必须是同一批图：同一个角色用 `active/00.png … 07.png` 和用
`active.png`（`cols: 8`）各做一遍，逐帧逐像素应当完全相同 —— 这也是本节的验收方式
（§10.4）。

`version` 不因为这个字段升：**缺 `source` 就是帧序列**，旧包一个字都不用改。

---

## 6 画布与尺寸（推荐值）

### 6.1 画布 = 整舞台，108×88 逻辑像素

`canvas` 声明的是**逻辑舞台**，帧的 PNG 必须是它的整数倍；倍率由 PNG 尺寸**反推**，
不需要额外字段（`scale = png.width / canvas.width`，横纵必须相同）。

| 项 | 逻辑 px | **2× 交付（推荐）** | 3× 交付 |
|---|---|---|---|
| 画布（整舞台） | 108 × 88 | **216 × 176** | 324 × 264 |
| 角色横向最大包络 | 56 | 112 | 168 |
| 角色纵向最大包络（含抬升） | 58 | 116 | 174 |
| 落地帧脚底距画布底边 | 4 | 8 | 12 |
| 角色水平中心（画布中线） | 54 | 108 | 162 |
| 顶部安全留白 | ≥ 10 | ≥ 20 | ≥ 30 |

**2× 是推荐档**：当前窗口 120 逻辑 px，在 200% 缩放的显示器上有 240 物理 px，
2× 刚好够；1× 在高分屏上会糊，3× 只对 300% 有意义，代价是体积翻 2.25 倍。

⚠️ **画布不是方的。** 120 的窗，减 6 边距、再减 20 的 BPM 条 ⇒ **108×88**。
如果你想按方图作者化，得先把 BPM 条改成浮层（画在角色之上）—— 那是**另一个独立决定**，
本文不预设。按方图作者化、放进 88 高的槽里，左右会各空出 22 px。

### 6.2 角色画多大：从今天的矢量角色量出来

现在那只角色的实际占位（把 `ErraSynthEditor.cpp:141-142` 的公式代进数值）：

| 姿态 | 身体宽 | 身体高 | 脚底 y | 整只占的纵向区间 |
|---|---|---|---|---|
| 落地（hop=0） | 52.6 | 34.8 | 84 | 44.2 → 84 |
| 最高（hop=1） | 45.4 | 42.9 | 74 | 26.1 → 74 |
| **整个循环的包络** | **52.6（最宽）** | — | — | **26.1 → 84 = 57.9 高** |

⇒ **推荐：角色最大包络 56（横）× 58（纵）逻辑 px**，比今天的矢量角色宽一点余量。
换算成 2× 交付就是 **112 × 116 px**。

- 落地帧让脚底落在**离画布底边 4 px** 处（今天的值是 84/88）；
- 腾空的帧往**上**画，别改脚的位置来表达跳跃（见 §8）；
- 顶部至少留 10 px，否则高帧会被切；实心角色贴顶会看起来"卡在天花板"。

### 6.3 别把脚画出画布

画布外的内容**会被裁掉**，不会溢出到 BPM 条上。所以"跳起来时脚在画布外"是可以的
（被裁掉正是想要的），但"落地帧脚底板被裁掉一截"就难看了。

---

## 7 时间：`loop` 单位

```json
"loop": { "unit": "beats",   "value": 1   }
"loop": { "unit": "seconds", "value": 2.6 }
```

| 状态 | 单位 | 默认 | 为什么 |
|---|---|---|---|
| `active` | `beats` | 1 | 跟着 host 走。拍一变快，循环跟着快 —— 这就是"踩在拍上"的全部实现 |
| `idle` | `seconds` | 2.6 | 停播时没有拍可踩。今天这个数就是 `idlePhase_` 的周期，保持一致 |

相位怎么算：

| 单位 | phase |
|---|---|
| `beats` | `frac(ppq / value)` —— ppq 是 host 的 song position，单位四分音符 |
| `seconds` | `frac(累计秒 / value)` |

`ppq` 直接来自 `proc_.uiPpq()`，今天的代码已经在读它。

---

## 8 位移归帧自带（最容易搞错的一条）

**引擎不做任何位移、不做任何缩放、不做任何形变。它只挑第几张。**

今天矢量版的"抬升 10 px"是 `lift = hop * 10.0f`（`ErraSynthEditor.cpp:145`）。
帧模式下**这个必须由作者画进帧里**。如果引擎还叠一层 lift：

- 作者的帧里角色在跳，引擎再抬 10 px ⇒ **双倍位移**，第 0 帧和后面的帧对不上；
- 而且作者永远不知道自己该不该画跳跃 —— 契约就不成立了。

同理，今天的**挤压变形**（`bodyW`/`bodyH` 反比，宽高比在 hop 0→1 之间摆 **43%**）
在位图上会明显拉歪五官和线稿 —— 那就是**为什么这一版改成帧**：**这个冲突不是被绕开，
是根本不存在了**。引擎不再碰图，只负责挑。

### 尺寸规范的第二个作用

在帧模式下，尺寸规范不再防畸变，改成**保证帧间不跳**：
所有帧同尺寸、同锚点、脚底对齐，播起来才稳。第 1 帧 100 px 宽、第 2 帧 120 px 宽，
两侧就会左右抽动。**校验器把这条做成硬闸**（`validate.py` 里 status 为 ERROR）。

---

## 9 引擎读取 —— 整套动画引擎就一行

```cpp
const int idx = juce::jlimit (0, n - 1, (int) std::floor (phase01 * (double) n));
```

没有补间、没有帧延迟表、没有关键帧插值。**作者画成什么样就播成什么样，
host 跑多快就播多快。**

参考实现（已编译验证）：`_ws/_mascot_spike/MascotPack.h`，接口：

| 函数 | 作用 |
|---|---|
| `loadPack(folder, Pack&)` | 读一个角色文件夹；失败填 `Pack::error` |
| `framesInFolder(dir)` | 取 `*.png`、按**数值**排序、忽略非数字命名 |
| `Pack::frameIndexFor(state, phase01)` | 上面那一行 |
| `Pack::clipFor(state)` | 带回落链的取片段（active 缺 → idle） |
| `listPackFolders(root)` | 列 `Mascots\` 下的所有角色文件夹，按名字排序 |
| `packNames(root)` | 菜单用：`Default` 永远排第一，其后是磁盘上的文件夹 |

落点：**`Source/ui/MascotPack.h`**。目录由调用方传
`ErraSynthAudioProcessor::erraSynthMascotsDir()`。

⚠️ spike 版里那个自带的 `defaultMascotsDir()` **接入时删掉了** —— 它是为"spike 不能
include `PluginProcessor.h` 否则把整个引擎拖进来"而存在的捷径。进了源码就没有这个限制，
留着它会多出一个和 `erraSynthMascotsDir()` 说同一件事、但可能悄悄走岔的路径。

内存不是问题：216×176 RGBA ≈ **148 KB/帧**。8 帧 = 1.2 MB，就算 64 帧也才 9.5 MB ——
而且只读进内存一次，之后每 tick 只是换一个索引。

---

## 10 最小验证（2026-10-09，已跑）

三层，全部 PASS。脚本都在 `_ws/_mascot_spike/`（gitignored）。

### 10.1 资产侧 —— 契约校验

`gen_pack.py` 生成一个样例包（**把今天矢量版的动作公式逐字烤进 8 帧**），
`validate.py` 检查。输出：

```
manifest  name='Pip'  canvas=(108, 88)

state    frames loop               png size   verdict
active   8      1 beats            216x176 (2x) OK
idle     4      2.6 seconds        216x176 (2x) OK

推断交付倍率 scale = 2  （canvas 108x88 -> 216x176 px）
帧选择模拟 —— phase 0->1
  active   n=8   #0 #0 #1 #1 #2 #2 #3 #3 #4 #4 #5 #5 #6 #6 #7 #7 #7
  idle     n=4   #0 #0 #0 #0 #1 #1 #1 #1 #2 #2 #2 #2 #3 #3 #3 #3 #3

VERDICT: PASS (0 warn)
```

校验的硬闸（任一不过 = FAIL）：`format`/`version` 对不上 · 状态目录不存在 ·
帧尺寸不一致 · PNG 尺寸不是画布的整数倍 · 横纵倍率不等 · 一个可用帧都没有。

### 10.2 人眼侧 —— 预览

`preview.py` 产出四个文件：

| 文件 | 是什么 |
|---|---|
| `preview_active.gif` | 按真实拍速播（128 BPM ⇒ 一拍 469 ms ÷ 8 帧 = 60 ms/帧） |
| `preview_idle.gif` | 2.6 s ÷ 4 帧 = 650 ms/帧 |
| `preview_sheet.png` | 8 帧排一张对照表，带脚基线与抬升参考线 |
| `preview_in_window.png` | 一帧放回真实的 120×120 窗口里，验比例 |

### 10.3 引擎侧 —— 真编译

`MascotPack.h` + `spike.cpp` 用**构建树自己的编译命令**单独编（不碰共享构建树，
规程来自技能 `single-tu-syntax-check-without-build-tree`）：

```
--- 1/2 真编译 ---
  INCLUDE dirs : 8
  argv tokens  : 139
  exit=0  errorC=0  object=True
--- 2/2 反证（头里插了 #error） ---
  exit=2  errorC=1  object=False
  | ...\_ws\_mascot_spike\MascotPack.h(323): fatal error C1189: #error: prov_check_mascotpack
  反证读到我的头: True

VERDICT: PASS  (编译通过 + 反证报在我的文件上)
```

**这证明的是"能编过"，不是"跑得对"。** 引擎已接入（`Source/ui/MascotPack.h`），
但**行为验收要实机跑一轮**：装进宿主，播一段，看小人真的按拍跳、停播真的呼吸。

### 10.4 sheet 与帧序列逐像素等价（2026-10-24，已跑）

第二期加了单图 sprite sheet（§5.1）。证明方式不是"能加载"，而是**两版必须是同一批图**：
同一个角色做两套包 —— `A/`（`active/00.png … 07.png` + `idle/00.png … 03.png`）与
`B/`（`active.png` 8 格 + `idle.png` 4 格）—— 把格子裁下来逐像素比（Pillow）：

```
OK  active  8 帧逐像素相同（sheet 1728x176，格 216x176）
OK  idle    4 帧逐像素相同（sheet 864x176，格 216x176）
VERDICT: PASS  两版每个像素都相同
```

多行也验了一遍（`active` 4×2、`idle` 2×2，按阅读顺序摆同样的帧）：

```
OK  active  8 帧，按 4x2 阅读顺序切格后逐像素相同
OK  idle    4 帧，按 2x2 阅读顺序切格后逐像素相同
```

`validate.py` 对 A、B 都是 `VERDICT: PASS (0 warn)`、退出码 0；把 B 的 `cols` 改错
（改成 7 或 4）都是退出码 1，报错点出 `active.png`（原文见 §5.1）。

### 10.5 引擎侧：同一件事在**跑起来的 C++** 里再验一遍（2026-10-24，已跑）

§10.4 比的是"我按这个拼法拼回去还是原图"——验的是**拼法**。它证明不了引擎真的切出
同一批帧：阅读顺序、行列乘反、`getClippedImage` 的半像素偏移，都只有跑起来才看得见。

所以另做一个可执行文件，**include 的是源码里那个 `Source/ui/MascotPack.h`**（不是副本），
`loadPack()` 加载两版，再用 `Image::BitmapData` 逐行 `memcmp` 内存里的位图：

| 组 | 素材 | 期望 | 实际 |
|---|---|---|---|
| B | Pip，sheet 8×1 / 4×1 | 全同 | `idle 4/4` `active 8/8`，`scale` 2=2，帧选择 66/66 |
| C | Pip，sheet 4×2 / 2×2 | 全同 | 同上 |
| G | **非回文**素材，8×1 / 4×1 | 全同 | 同上 |
| H | **非回文**素材，4×2 / 2×2 | 全同 | 同上 |
| D | B 整张右移 1 px（反证） | 必须不同 | `idle 0/4` `active 0/8` ✓ |
| E | B 帧序反着拼（反证） | 必须不同 | `idle 0/4` ✓，`active 8/8` ✗ 无效 |
| I | G 帧序反着拼（反证） | 必须不同 | `active 0/8` ✓ |

⚠️ **E 那一行的 `active 8/8` 是个真发现，不是通过**：现成的 `Pip` 包帧序是**回文**的
（active 的 8 帧哈希是 `f1ee 17d3 c3e1 55ce 55ce c3e1 17d3 f1ee`，idle 是 `821d 821d 0650 0650`），
把它反着拼，像素上根本看不出区别。**拿回文素材验"帧序"等于没验**，所以才补了 F/G/H/I
这套每帧都不同的素材——`I` 的 `active 0/8` 才是帧序那条规则真正的反证。

同一个可执行文件里还跑了"该拒绝的"（`cols` 写成非正整数，与 `validate.py` 对照）：

```
J  cols: true   load=0  ... got true and 1      validate.py: exit=1 实际 True / 1
K  cols: 8.0    load=0  ... got 8.0 and 1       validate.py: exit=1 实际 8.0 / 1
L  cols: "8"    load=0  ... got "8" and 1       validate.py: exit=1 实际 '8' / 1
M  cols: 0      load=0  ... got 0 and 1         validate.py: exit=1 实际 0 / 1
```

⇒ 两边对同一个包给出**相同结论**，这才是"逐条对应"的意思。

```
VERDICT: PASS   （4 组该同的全同 + 3 组反证全被抓到 + 4 组非法输入全被拒）
```

复现：`<py> _ws/_sheet_runtime.py`（素材由 `_ws/_sheet_ab.py` 生成）。这两个脚本在
gitignore 的 `_ws/` 里，不进发布包——它们是维护者验格式用的，`validate.py` / `preview.py`
才是给作者用的。

---

## 11 未决

**已经定了、从这张表上移走的**：`hover` 状态（不做，§4）· 颜色覆不覆盖主题
（不覆盖，§4.3）· 矢量角色和包的关系（矢量是兜底，§4.4）。

| # | 事 | 备注 |
|---|---|---|
| 1 | **独立缩放** `mascotScale` | 已定要做（不跟主界面缩放）。档位待定；窗口尺寸要与内容尺寸一起改，`restoredBounds(kMascotSize)` 得跟着走 |
| 2 | **换主题免重启** | **与 mascot 无关** —— 它每 tick `repaint()`，且颜色是 `ThemeColour` 句柄、绘制时现读表。挡路的是编辑器那 66 处构造期 `setColour` + 只建一次 LookAndFeel |
| 3 | BPM 条改成浮层 | 改了画布才能是 108×108 方图。独立决定 |
| 4 | ~~sprite sheet 单文件~~ | **第二期已做**：`source: "sheet"` + `cols`/`rows`，见 §5.1 |
| 5 | 包能不能带自己的音效 | 没讨论过。小人发声是另一个话题（要不要、怎么和宿主混音） |

---

## 12 给作者的最小步骤

> **最快的路：把 `Documents\ErraSynth\Mascots\Default\` 整个复制一份，改文件夹名，
> 然后只改里面的图。** 清单已经写好了，尺寸也一定对 —— 你不需要从零理解这份格式。

1. 画布开 **216 × 176 px**（2× 交付），**透明背景**，导出 PNG；
2. 角色在画布内画到 **≤ 112 × 116 px**，水平居中，落地帧脚底离底边 **8 px**；
3. 一拍的动画导出 **8 张**，命名 `00.png … 07.png` 放进 `active\`（不想导出多张
   也行：把这一拍拼成一张单图，按 §5.1 声明 `cols`/`rows`）；
4. 停播的动画（随便几帧，慢）放进 `idle\`；
5. 写 `mascot.json`（照抄下面的模板）；
6. 整个文件夹丢进 `Documents\ErraSynth\Mascots\`；
7. **右键点小人 → `Character ▸` → 选你的角色。不用重启。**

```json
{
  "format": "erramascot",
  "version": 1,
  "name": "Pip",
  "author": "你的名字",
  "description": "一句话说明",
  "canvas": [108, 88],
  "states": {
    "active": { "dir": "active", "loop": { "unit": "beats",   "value": 1 } },
    "idle":   { "dir": "idle",   "loop": { "unit": "seconds", "value": 2.6 } }
  }
}
```

工具：Aseprite（最顺，直接导出帧序列）、Krita、Photoshop 的"导出图层为文件"、GIMP。
都能导出 `00.png 01.png …` 这种命名。

**自查**（不用装插件，也不用装 Python 库 —— 两个脚本都只用标准库）：

```bash
python tools/mascot/validate.py "<你的角色文件夹>"    # 合法吗？哪里不合法？
python tools/mascot/preview.py  "<你的角色文件夹>"    # 生成 preview.html，双击看它动
```

脚本随安装包发在 `安装目录\tools\mascot\`（绿色包在发布目录的 `tools\mascot\`），
源文件在仓库的 `tools/mascot/`。`validate.py` 是**规格的可执行版本**：C++ 那份读取
（`Source/ui/MascotPack.h`）必须与它逐条一致，两边不一致时以本文档为准。

`preview.html` 是真的在 120×120 的窗口里放：内边距 6、底部 BPM 条 20、剩下的
108×88 才是画布 —— 所以「角色画到边界外了没有」这件事，肉眼一看就知道。
