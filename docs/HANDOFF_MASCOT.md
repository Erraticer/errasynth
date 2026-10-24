# 交接：Mascot 拓展（2026-10-24）

> **这份是给"独立跑这条线的 agent"的作业单，不是给人读的计划书。**
> 你接手的就是这条线：分支 `ws/mascot`、工作树 `D:\errasynth-ws\mascot`、
> 构建树 `D:\osb-ws_mascot`。四段活，每段独立可验收、独立可合并。
> 范围由 erra 2026-10-24 定：**只做内容 / 格式 / 契约，不动状态机。**
>
> 同目录还有两份必读，但**别把它们当规格**：`MASCOT_FORMAT.md` 是裁判（规格本身），
> `MASCOT_ROADMAP.md` 是这份文档的来源（更啰嗦，讲为什么）。

---

## 0. 三十秒现状

| | |
|---|---|
| 分支 / 工作树 | `ws/mascot` @ `D:\errasynth-ws\mascot`（**只在这里动文件**） |
| 构建树 | `D:\osb-ws_mascot`（**不要**用 `C:\osb`，那是 main 的树，会互相踩） |
| 本线基线 | `9b2c67f`；写这份文档时 main 已到 `65cc39d` ⇒ **开工先对齐**（§3） |
| 已完成 | 第 1 段（契约侧）。`9e93bcc` + `dbc5fca`，验收全绿，**未合 main** |
| 下一步 | 第 2 段（sprite sheet）。在 `MascotPack.h` 加读取分支 + 校验器同步 |
| 出厂角色 | `ensureFactoryMascot()`（`PluginProcessor.cpp:2566`）现在只烘一个 `Default` |
| 状态机 | `idle` / `active` 两态，**这是前提不是待改项**（`MascotPack.h:28` 有注释） |
| 装机点 | 读 `D:/errasynth/INSTALLED.json` 的 `head` / `build_tree` 字段，**别猜** |

两条几何是第 3 段的全部难度来源，先背下来：

```
窗口 120 = 内边距 6 × 2 + 画布宽 108
窗口 120 = 内边距 6 × 2 + 画布高 88 + BPM 条 20
```

⇒ 缩放**不是**把 `120` 乘系数：`6` 和 `20` 也得跟着缩，否则画布贴不满或被裁一条边。

---

## 1. 你在这条线上的权限

| 允许 | 不允许 |
|---|---|
| 在 `D:\errasynth-ws\mascot` 里改文件、提交到 `ws/mascot` | 碰 `C:\Users\...\opensynth`（main 工作树）里的任何文件 |
| 用 `D:\osb-ws_mascot` 构建 | 用 `C:\osb` 构建（会把 main 的产物换成这条线的） |
| 每段做完后 merge 进 main（§6.3） | 把四段攒成一个提交 / 一次合并 |
| 跑 `scripts/_acceptance.py`、`tools/mascot/*.py` | 装机到 `D:\errasynth`（除 §6.4 明确要求时） |
| 改 `docs/MASCOT_FORMAT.md` 的规格并同步两边实现 | 改 `docs/MASCOT_ROADMAP.md` 的范围结论（那是 erra 定的） |

**一条硬规则**：这条线里所有"数字"必须来自本机实测。写不进证据的结论，就写"未测"。

---

## 2. 冷启动：新工作树缺什么

`_ws/`、`third_party/wasmtime/lib/`、`third_party/vst2sdk/pluginterfaces/vst2.x/`
都是 **gitignore** 的。新建的工作树里它们不存在，**第一次 configure 必死**。
从 main 树（`C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth`）拷：

```bash
MAIN="/c/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth"
NEW="/d/errasynth-ws/mascot"
mkdir -p "$NEW/_ws"                                   # 没有它连日志都写不进去
cp "$MAIN/_ws/_build3.ps1" "$NEW/_ws/"                # 三目标构建 + 汇总日志
cp -r "$MAIN/_ws/_mascot_spike" "$NEW/_ws/"           # 单 TU 语法检查、素材 Pip
mkdir -p "$NEW/third_party/wasmtime/lib"
cp "$MAIN/third_party/wasmtime/lib/wasmtime.lib" "$NEW/third_party/wasmtime/lib/"
mkdir -p "$NEW/third_party/vst2sdk/pluginterfaces/vst2.x"
cp "$MAIN/third_party/vst2sdk/pluginterfaces/vst2.x/"*.h \
   "$NEW/third_party/vst2sdk/pluginterfaces/vst2.x/"
```

失败的三种长相（都实测过）：

| 现象 | 真因 |
|---|---|
| 脚本报 `exit=0` 但什么都没编 | `_ws/` 目录不存在，`Out-File` 写日志失败，退出码没被检查 |
| `unable to find a build program corresponding to Ninja`，后面跟两条 `CMAKE_CXX_COMPILER not set` | `ninja.exe` 不在 PATH。**本线已修**（`scripts/build-line.ps1:43` 起把 `$ninja` 加进 PATH）；main 上还没这个修 |
| `Cannot open include file: wasmtime.h` / `wasmtime.lib` 找不到 | 静库没拷（84 MB，gitignore） |

构建（**全量只在需要时做**，增量用第二条）：

```powershell
Set-Location "D:\errasynth-ws\mascot"
# 全量：只在换基线、改 CMakeLists、或打包前需要干净构建戳时
powershell -ExecutionPolicy Bypass -File "scripts\build-line.ps1" `
  -Configure -BuildTree "D:\osb-ws_mascot" -Target ErraSynth_All -Log "_ws\_build_configure.txt"
# 三目标 + 汇总（增量，快）
powershell -ExecutionPolicy Bypass -File "_ws\_build3.ps1" -BuildTree "D:\osb-ws_mascot"
```

---

## 3. 开工前对齐（每次会话第一件事）

```bash
git rev-list --count HEAD..main    # 落后几笔
git rev-list --count main..HEAD    # 这条线独有几笔
```

| 情况 | 做法 |
|---|---|
| 独有 = 0 | `git merge --ff-only main`（快进，一次对齐全部落后） |
| 独有 > 0 | `git rebase main`（**绝不** `git merge main`） |

**对齐完必须重读要改的文件。** 实测过落后 50 笔的那次，当次要改的三个文件正是 main
新提交改过的，行号与内容全变。这份文档里的行号也可能因为对齐而漂，**按符号名 grep，不要按行号跳**。

---

## 4. 范围

**做**：内容侧（多套角色）、格式侧（sprite sheet、`mascotScale`）、契约侧（作者工具与门槛）。

**不做**（本轮范围外，别自作主张加）：

| 不做 | 原因 |
|---|---|
| 新状态 / 新触发（beat 重音、音符出现、停止回落） | 这条线不碰状态机 |
| `hover` | §4 已否：那是窗口在应答鼠标，不是角色在演 |
| 包自带音效 | §11 第 5 条，属"怎么和宿主混音"另一个话题 |
| BPM 条改浮层 | §11 第 3 条，独立决定（改了画布才能是 108×108 方图） |

---

## 5. 四段作业单

### 第 1 段：契约侧 —— 已完成，只读

`9e93bcc`（工具进 git 并随包发）+ `dbc5fca`（README 也随包发）。

> hash 变过：这两个提交原先叫 `a4c9f86` / `3536727`，rebase 到 main 后重写了。
> 按提交标题搜（`git log --oneline --grep="作者工具进 git"`），别按 hash 找。

产出：`tools/mascot/validate.py`（规格的可执行版本，纯标准库，退出码 0/1/2）、
`tools/mascot/preview.py`（帧序列 → 单个自包含 HTML，双击就播）、
`pack-release.sh` 拷到发布目录顶层、`ErraSynth.iss` 装到 `{app}\tools\mascot`、
`Mascots\README.txt` 的【自查】段改指这个路径。

```bash
# 工具用法（后三段每一步都要用）
PY="C:/Users/weixi/.workbuddy/binaries/python/versions/3.13.12/python.exe"
$PY tools/mascot/validate.py "<角色文件夹>" --quiet     # 退出码 0 合法 / 1 不合法 / 2 用法错
$PY tools/mascot/preview.py  "<角色文件夹>"             # 生成 <角色>/preview.html
```

**别重做这一段。** 要改工具的话，注意两边一致性：`validate.py` 与 `MascotPack.h`
必须逐条对应，不一致时 `MASCOT_FORMAT.md` 是裁判；文档错了就改文档。

---

### 第 2 段：格式侧 —— sprite sheet 单文件（§11 第 4 条）

**目标**：作者不必导出 8 个文件、命名还得对；Aseprite 本身就支持一图导出。

`mascot.json` 新增可选写法：

```json
"active": {
  "source": "sheet", "file": "active.png", "cols": 8, "rows": 1,
  "loop": { "unit": "beats", "value": 1 }
}
```

**动哪**

| 文件 | 改什么 |
|---|---|
| `Source/ui/MascotPack.h` | `loadPack`（`grep -n "inline bool loadPack"`）里 `states` 取值段加 `source == "sheet"` 分支：读单图 → `cols × rows` 切格 → 逐格尺寸必须是画布整数倍（沿用 286 行那条报错措辞）。缺 `source` 走今天的帧序列，**旧包一个都不用改，`version` 不升** |
| `tools/mascot/validate.py` | 加同一套判断：`source` 只认 `sheet`；`cols/rows` 必须正整数；`cols*rows` 与文件实际格数一致；逐格尺寸整数倍 |
| `tools/mascot/preview.py` | 读 sheet 时能切格（否则预览不出图） |
| `docs/MASCOT_FORMAT.md` | 新增字段说明；§11 第 4 条划掉（写明"第二期已做"） |

**验收（可证伪，别偷懒）**：同一个角色做两版 —— 帧序列版 `A/`、sheet 版 `B/` ——
逐帧比**像素完全相同**。这条比"能加载"强得多：它证明切格没有半像素偏移。

```bash
# 带 Pillow 的解释器（managed 的 3.13.12 没有 Pillow）
PIL="C:/Users/weixi/.workbuddy/binaries/python/envs/default/Scripts/python.exe"
$PIL - <<'PY'
from PIL import Image
import pathlib
A = sorted(pathlib.Path("A/active").glob("*.png"))
B = Image.open("B/active.png")
w, h = Image.open(A[0]).size
for i, p in enumerate(A):
    crop = B.crop((i * w, 0, (i + 1) * w, h))
    assert crop.convert("RGBA").tobytes() == Image.open(p).convert("RGBA").tobytes(), p
print("OK  %d 帧逐像素相同" % len(A))
PY
```

**提交前缀**：`format:`

---

### 第 3 段：格式侧 —— `mascotScale` 独立缩放（§11 第 1 条）

**目标**：44 寸屏上小人不用凑近了看；跟主界面缩放脱钩。

**档位**：`1.0 / 1.25 / 1.5 / 2.0`。

**动哪**

| 文件 | 改什么 |
|---|---|
| `Source/ui/UiSettings.h` | 加 `mascotScale`（默认 `1.0`）。照 `mascotName` 的三段式：`grep -n "mascotName"` 找到 getter/setter（383 行附近）、`load` 的 `hasProperty`（640）、`save` 的 `setProperty`（712）、成员初值（760）。**四处都要加，漏一处就是"存了读不回来"** |
| `Source/ui/ErraSynthEditor.cpp` | `kMascotSize = 120` 改成 `windowSize()`（29 行）；`defaultMascotBounds (size)`（40 行）；`restoredBounds (size)`（442 行）；`setBounds` 两处（491 / 496）；绘制里的 `reduced (6, 6)` 与 `removeFromBottom (20)` 全部乘系数 |
| 同上 | 右键菜单加 `Size ▸`，与 `Character ▸`（359 行）并列；item id 另起一段 base，别撞 `kCharacterItemBase = 100` |
| `docs/MASCOT_FORMAT.md` | §11 第 1 条划掉；§11 备注里"档位待定"改成四档 |

**要小心的三处**

1. **只乘 120 会坏**：`6`（内边距）与 `20`（BPM 条）必须同乘，否则 2.0 档画布贴不满、
   1.25 档被裁。判据就是"画布四边贴边、没有黑边"。
2. **`restoredBounds` 现在只记 x/y**（`UiSettings` 里没有尺寸）。窗口变大后，记住的位置
   可能把右/下边推出屏外 ⇒ 记得同时持久化尺寸，并且"还落在已插显示器上"的可用性判断
   `getIntersection(remembered).getWidth() >= 48` 要按**新尺寸**算。
3. **2.0 档在 1280×720 上是 240×240**，加上任务栏仍然放得下 —— 但 `defaultMascotBounds`
   的 `- size - 32 / - size - 48` 得跟着走，否则新建窗口会压到任务栏。

**验收**

1. 四档各切一次：窗口肉眼变大，画布贴边无黑边（截图比对，用 `errasynth-ui-capture` 技能里的方法）；
2. 切 2.0 档 → 关掉 → 重开：尺寸和位置都记得（不是回默认角落）；
3. 1280×720 上 2.0 档不越界，且记忆位置判定仍通过（不是被判不可用然后跳角落）。

**提交前缀**：`ui:`

---

### 第 4 段：内容侧 —— 出厂多角色

**目标**：新装的人打开 Character 菜单就有几套可选，不是一个孤零零的 `Default`。

**动哪**

| 文件 | 改什么 |
|---|---|
| `resources/mascots/<Name>/`（新） | 与 `resources/skins` 同级。每套一个完整角色包（`mascot.json` + `active/` + `idle/`） |
| `Source/PluginProcessor.cpp` | `ensureFactoryMascot()`（2566 行）从"只写一个 Default"改成"空库时拷全部出厂角色"。**已有任一角色文件夹就一个都不动** —— "删掉就是删掉、不会自己长回来"这条规则不变 |
| `Source/PluginProcessor.cpp` | `kMascotReadmeText`（2502 行）加一段"出厂送哪几套" |
| `pack-release.sh` / `installer/ErraSynth.iss` | 把 `resources/mascots/` 拷进发布目录、装进 `{app}\mascots`（资源目录，与用户的 `Documents\ErraSynth\Mascots\` 分开） |

**内容**

- 先用现成素材出一套：`_ws/_mascot_spike/Mascots/Pip`（4 帧 idle + 8 帧 active，已验证可加载）。
- 另画一套 **啵啵**：长毛缅因猫、红项圈金铃铛。**`long fluffy fur` 是硬要求，不能画瘦、不能短毛。**
  画布 108×88 逻辑（216×176 交付）、透明底、`00.png … 07.png`。

**验收**：把 `Documents\ErraSynth\Mascots` 整个挪走 → 启动 → Character 菜单列出 N 个名字
→ 逐个切换当场生效 → 删掉其中一个 → 重启后**不回来**。

**提交前缀**：`content:`（素材）/ `ui:`（种子逻辑）

---

## 6. 每段收尾（照做，别跳步）

### 6.1 提交

前缀对齐现有习惯：`format:` / `ui:` / `docs:` / `content:` / `tools:`。
message 里写**实测证据**，不要写"应该"。

### 6.2 跑验收

```bash
$PY scripts/_acceptance.py            # 必须是 4/4 PASS
```

没跑过验收不算做完。

### 6.3 合并进 main（erra 定的四步，缺一不可）

```bash
cd "C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth"
git merge ws/mascot                   # 产生 merge commit
powershell -File _ws\_build3.ps1 -BuildTree C:\osb
```

### 6.4 装机 + 打包（只在 erra 要求时做）

- 装机四落点：`D:\errasynth\ErraSynth.exe` / `ErraSynth.vst3` / `ErraSynth.dll`，
  以及 `%LOCALAPPDATA%\Programs\Common\VST3\ErraSynth.vst3\Contents\x86_64-win\ErraSynth.vst3`。
  装机前把旧的备份成 `.bak-<HHMM>`，装完写 `INSTALLED.json`（`head` / `build_tree` / md5 / `whats_new`）。
- 打包链路：

```bash
cd /d/errasynth-ws/mascot
ERRA_BUILD_TREE="D:/osb-ws_mascot" bash pack-release.sh
ERRA_BUILD_TREE="D:/osb-ws_mascot" bash pack-installer.sh
$PIL _ws/_make_desktop_package.py <hash>
$PIL _ws/_zip_package.py "<桌面包目录>"
```

**坑**：构建戳只在 `-Configure` 时写入。不带 `-Configure` 的增量构建之后打包，
`pack-release.sh` 会以"二进制自报的 commit ≠ 当前 HEAD"直接拒绝 —— **这是对的**，
重新 `-Configure` 一次，别绕过。并行任务会改 main 的 HEAD，`configure → pack` 必须连续做，
以最后成功的 HEAD 为准。

---

## 7. 报告协议

**每段结束时回这段话**（不要写流水账）：

1. 改了什么（文件 + 一句话）；
2. 验收数字（哪条命令、输出是什么、PASS 几条）；
3. 提交 hash（分段列）；
4. 有没有偏离这份作业单的地方（有就明说为什么）；
5. 下一段开始前的未知项。

**必须停下来问人的四处**：

- 验收判据做不到（比如截图环境起不来）—— 别用"看起来对"替代；
- 想改状态机、想加 §4 明确不做的东西；
- 发现 `MASCOT_FORMAT.md` 与 C++、与 `validate.py` 三方不一致，且改哪一方都会破坏旧包；
- 要动 main 工作树或 `C:\osb` 之外的东西。

**禁止**：编数字、把"能编过"说成"跑得对"、把没跑的验收写成 PASS。

---

## 8. 已知坑（都在这条线上实测过）

| 坑 | 判据 / 处置 |
|---|---|
| `_ws/` 是 gitignore 的，新工作树没有它 | 脚本报 `exit=0` 但什么都没干 —— 看日志文件是否存在，别信退出码 |
| `wasmtime.lib` / VST2 三个头文件同样是 gitignore | configure 报找不到 `wasmtime.h` / 链接报未解析符号 |
| 冷建树第一次 configure 找不到 ninja | 本线已修（`build-line.ps1:43`）；从 main 拉过来的脚本**还是旧版** |
| 改 `D:/vital` 的 `.h` 后构建不重编 | 斜杠不一致导致依赖失效 ⇒ 只 link。必须 `find /d/vital/src \( -name '*.cpp' -o -name '*.h' \) -exec touch {} +` |
| 只 touch 单个 `.cpp` 的增量构建不可信 | inline 头代码可能在别的 TU 里链接到旧版 ⇒ 要 touch 一整批再编 |
| 改了 `ICON_BIG` 图标 exe 里还是旧的 | `CMakeFiles/ErraSynth_rc_lib.dir/.../ErraSynth_resources.rc.res` 不重编；`rm -f` 后再编，验证用 pefile 抽 `RT_ICON` 比像素 |
| `Source/ai/prompts/system.md` 有 6000 字符上限 | `tools/gen_agent_embedded.py` 会 FATAL，构建直接 FAILED。改之前先单独跑它 |
| 右键菜单 item id | `kCharacterItemBase = 100` 已占；新一段另起 base，否则点 Character 会命中 Size |
| `preview.py` 的 BPM 条不是贴底 | 真实 UI 是 `reduced(6,6)` 之后才 `removeFromBottom(20)`，预览已对齐；改版式时别退回去 |

---

## 9. 开工提示词（给新会话 / 定时任务直接粘）

```
你在 ErraSynth 仓库的 mascot 线上干活。
读 D:\errasynth-ws\mascot\docs\HANDOFF_MASCOT.md（作业单）和 docs\MASCOT_FORMAT.md（规格），
然后按 §3 对齐 main（对齐后重读要改的文件，别按行号跳）。

工作树 D:\errasynth-ws\mascot，分支 ws/mascot，构建树 D:\osb-ws_mascot。
只在这三个路径里活动；不碰 main 工作树，不用 C:\osb。

每次只推进一段：第 2 段（sprite sheet）→ 第 3 段（mascotScale）→ 第 4 段（出厂多角色）。
每段结束按 §6 提交 + 跑 _acceptance.py + 按 §7 的五点回话，然后停，等我确认再合并 main。
任何数字都要来自本机实测；做不到的验收项写明"未测"，不要写 PASS。
```

> 若作为**定时任务**跑：每次只做一步（一次只推进一段里的一小块），做完提交并回进度；
> 遇到 §7 的四处必须停，不要自行扩大范围。

---

## 10. 自己动手时的最小路径

线已经开好了（分支、工作树、构建树都就绪，第 1 段已完成）。你只需要：

```bash
cd /d/errasynth-ws/mascot          # 别在 main 的树上改
git merge --ff-only main           # 若落后；独有>0 则 git rebase main
# 改代码 → 构建（§2 第二条命令）→ 跑验收
PY="C:/Users/weixi/.workbuddy/binaries/python/versions/3.13.12/python.exe"
$PY scripts/_acceptance.py         # 必须 4/4
# 提交（前缀 format:/ui:/docs:/content:）→ 合并 main（§6.3）
```

三个最容易忘的点：构建树是 `D:\osb-ws_mascot` 不是 `C:\osb`；改完头文件要等真编完
（看日志里有没有 `error`，别只看退出码）；打包前必须 `-Configure` 一次，否则
`pack-release.sh` 会以"二进制自报的 commit ≠ HEAD"拒绝你。

第 2 段已经有人试过一版（`ws/mascot-bot-phase2`，三个提交：格式读取 / 校验器与预览 /
文档），要不要用随你 —— 想接着走就 `git cherry-pick 48ee0ae 66aee93 8ee45ca`，
不想用就无视，那条分支可以随时删。
