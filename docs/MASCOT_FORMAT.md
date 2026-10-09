# 小人（mascot）格式 —— 用户自己做角色

> **状态：设计草案，最小验证已跑通（2026-10-09）。** 尚未接入引擎 —— 本文是接入时的唯一规格。
> 每一节末尾的数字都能用 `_ws/_mascot_spike/` 里的脚本重跑出来。
>
> 决策（erra, 2026-10-09）：**帧序列贴图，不规定形变。** 用户给一串 `00.png 01.png …`，
> 引擎按 host 的拍相位挑第几张显示 —— 不做补间、不做挤压、不做旋转。
> 理由：① 不会写代码的人也能做（PNG + 透明通道，任何画图工具都能导出）；
> ② "引擎对图做形变"这条路对位图是错的（见 §8）；③ 引擎侧只要一行。

---

## 1 现状（2026-10-09 实测）

| 项 | 事实 | 证据 |
|---|---|---|
| 绘制方式 | **纯矢量**，83 行，无任何图像资源 | `Source/ui/ErraSynthEditor.cpp:111` `MascotBody::paint` |
| 窗口 | **120×120 方形**、无边框、always-on-top、不可缩放 | `ErraSynthEditor.cpp:24` `kMascotSize` |
| 舞台 | `reduced(6,6)` = 108×108，再被 `removeFromBottom(20)` 切掉 BPM 条 ⇒ **角色可用区 108×88** | `ErraSynthEditor.cpp:125-126` |
| 驱动 | 30 Hz `timerCallback`；`moving_` = 本 tick 的 ppq 变了吗；`beatPhase_ = ppq - floor(ppq)` | `ErraSynthEditor.cpp:65,75` |
| 停播 | `idlePhase_` 自由跑，周期 **2.6 s**（`+1/30/2.6` 每 tick），刻意不挂 BPM | `ErraSynthEditor.cpp:83` |
| 颜色 | **全部取自主题** —— 身体 `kAccentVoice.base`、卡片 `kWidgetBg`、眼 `kPageBg`、字 `kBody` | `ErraSynthEditor.cpp:118-190` |
| 用户控制面 | 只有 `mascotOn` / `mascotX` / `mascotY` | `Source/ui/UiSettings.h:325-340` |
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
└── Pip\                          ← 文件夹名 = 角色 id（同 Modules 的约定）
    ├── mascot.json               ← 清单，必须有
    ├── active\                   ← 走带在跑
    │   ├── 00.png  01.png  … 07.png
    ├── idle\                     ← 走带停了
    │   ├── 00.png  … 03.png
    └── hover\                    ← 可选：指针在窗内
        └── 00.png  … 03.png
```

**被否掉的几种形态**：

| 形态 | 为什么不 |
|---|---|
| PNG 直接摊在 `Pip\` 下 | 状态分不开，而状态是真实存在的（见 §4） |
| 一个 GIF 动图 | **JUCE 解不了**（见 §5） |
| 一个 sprite sheet 单文件 | 可行，但需要额外声明行列数；作者要自己排版，多一个出错点。**留作 `frames.source: "sheet"` 的后路，第一期不做** |

---

## 4 状态：只有三个，而且都是现成的

这三个**不是为新格式发明的**，是现在那份矢量代码已经在分支的三个条件：

| 状态 | 代码里的判据 | 今天长什么样 |
|---|---|---|
| `idle` | `!moving_` —— host 的 ppq 没动 | 缓慢呼吸（3.5% 幅度） |
| `active` | `moving_` —— host 的 ppq 动了 | 跟着拍跳，落地闭眼 |
| `hover` | `closeHot_` —— 指针在窗内 | 右上角浮出 `×` |

**回落规则**（缺哪一级就退到下一级，一定能跑）：

```
hover ──缺──▶ active ──缺──▶ idle ──缺──▶ 内置矢量角色
```

所以**只画一张 idle 也是合法包**。这是刻意的：门槛应该是"能画出第一张图"，不是"能画出三套动画"。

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
| `hover` | `seconds` | — | 可选，语义待定（见 §11 未决） |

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
| `Pack::clipFor(state)` | 带回落链的取片段 |
| `listPackFolders(root)` | 列 `Mascots\` 下的所有角色 |
| `defaultMascotsDir()` | `Documents\ErraSynth\Mascots`（接入时换成 `erraSynthMascotsDir()`） |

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

**这证明的是"能编过"，不是"跑得对"。** 行为验收要等接入引擎后实机跑一轮。

---

## 11 未决

| # | 事 | 备注 |
|---|---|---|
| 1 | **独立缩放** `mascotScale` | 已定要做（不跟主界面缩放）。档位待定；窗口尺寸要与内容尺寸一起改，`restoredBounds(kMascotSize)` 得跟着走 |
| 2 | **换主题免重启** | **与 mascot 无关** —— 它每 tick `repaint()`，且颜色是 `ThemeColour` 句柄、绘制时现读表，改表 33 ms 后就换色。挡路的是编辑器那 66 处构造期 `setColour` + 只建一次 LookAndFeel |
| 3 | `hover` 的 loop 语义 | 指针进出的瞬时切换用哪种？建议 `once`（播一遍停住）或直接不实现 hover |
| 4 | 角色包能不能覆盖颜色 | 建议**不能**：颜色仍走主题，这样换皮肤时自制角色不会变成一个不搭的色块 |
| 5 | BPM 条改成浮层 | 改了画布才能是 108×108 方图。独立决定 |
| 6 | sprite sheet 单文件 | `frames.source: "sheet"` + 行列数。第一期不做 |
| 7 | 内置矢量角色与包的关系 | 建议：有包用包，没包用现矢量版（它是兜底，也是"格式没坏"的对照组） |

---

## 12 给作者的最小步骤

1. 画布开 **216 × 176 px**（2× 交付），**透明背景**，导出 PNG；
2. 角色在画布内画到 **≤ 112 × 116 px**，水平居中，落地帧脚底离底边 **8 px**；
3. 一拍的动画导出 **8 张**，命名 `00.png … 07.png` 放进 `active\`；
4. 停播的动画（随便几帧，慢）放进 `idle\`；
5. 写 `mascot.json`（照抄下面的模板）；
6. 整个文件夹丢进 `Documents\ErraSynth\Mascots\`。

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

**自查**（不用装插件）：

```bash
<python> _ws/_mascot_spike/validate.py "<你的角色文件夹>"
```
