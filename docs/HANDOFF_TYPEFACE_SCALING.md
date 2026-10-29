# 交接：一套字 + 宿主缩放（2026-10-18 21:00）

> 给接手的人 / agent。这一份只讲两件事——**界面字体统一**和**宿主缩放**——以及
> **在这儿干活怎么不出错**。项目长期记忆在 `.workbuddy/memory/MEMORY.md`（那是索引，
> 细节在它的分册里），UI 实测经验在技能 `errasynth-ui-capture`。
> 本文件里的每个结论都是本轮实测过的，带证据的写法见第 4 节。

---

## 0. 三十秒现状

| | |
|---|---|
| 源码树 | `C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth`（`main` 工作树，**唯一集散点**） |
| 远端 | **有**：`origin = git@github.com:Erraticer/errasynth.git`，走 SSH（`~/.ssh/config` 里 `github.com → ssh.github.com:443`），`git ls-remote` 实测可达。<br>※ 2026-10-18 21:38 更正：此处原先写「仓库无 remote」，**是错的**。当时 `main` 已领先 `origin/main`（`6f11483`，15:12）**34 笔**，整个下午的活儿只有本机一份 |
| 构建树 | `C:/osb`（= main 的树）。`D:\osb-ws_fx-ui` 是 fx-ui 线的树，**两者不可混用** |
| 安装落点 | `D:/errasynth/ErraSynth.exe`、`D:/errasynth/ErraSynth.dll`、`D:/errasynth/ErraSynth.vst3`，加 `%LOCALAPPDATA%\Programs\Common\VST3\ErraSynth.vst3\` |
| 装机点 | 读 `D:/errasynth/INSTALLED.json` 的 `head` 字段，别猜 |
| 本文件写于 | 初稿（21:00）时 `HEAD = 117d14b`、装机点 `deaadc6`，且 `ws/fx-ui` 的合并提交被人 `reset --soft` 拆掉、**只以暂存状态**留在 main 的 index 里。<br>**21:43 已收干净：`HEAD` 与装机点都是 `0d14f8e`**，`-Configure` 重编过，二进制自报的 commit 与产物一致 |

**开工第一件事：拉新。** `main` 之外可能还有 `ws/*` 的独有提交，量法见第 5 节。

---

## 1. 这一轮做完了什么

| commit | 一句话 | 证据 |
|---|---|---|
| `a0a2162` | **菜单 / 消息框 / tooltip 用上编辑器的字体和皮肤色** | 改前 `#2f3438` 深板 + 17px Arial；改后皮肤浅底 + 11.5px MiSans |
| `c51fb47` | **SETTINGS 页那行报「宿主有没有告诉我们 scale」** | `host scale: never asked · display 1.500 · window 1060 x 701` |
| `deaadc6` | **尺寸从锁死改成 75%~200% 区间**，宿主改尺寸 = 重排而不是拉伸 | 窗口强拉 1.5× → 重排、读数变 `SIZE 156%` |
| 本轮补 | `Visualisers.h` 最后一处裸 `FontOptions`（曲线条的标签）换成 `uifont::font` | 全项目 `Source/` 只剩 `PluginEditor.cpp` 两处（`OFFICIAL_UI=ON` 才编，当前是死代码） |

erra 已在 Ableton 里确认：**现在不糊了**。

---

## 2. 两块改动的原理

### 2.1 字体：只有一个出口

- **唯一出口** `Source/ui/UiFont.h` 的 `uifont::font (height, bold)`：取当前字族的
  `juce::Typeface::Ptr`，按族自身度量补偿（MiSans ×1.187 / Lato ×1.074，见下面「为什么」），
  并挂上 `setPreferredFallbackFamilies (cjkFallbacks())`。全项目 **42 处**调用它。
- **为什么乘系数**：JUCE 的 `Font::height` 是 (ascent+descent) 而不是 em（`juce_Typeface.h:99`），
  同一 height 下 (a+d)/em 大的族字形会显小。补偿系数由
  `0.8951 / Typeface::getMetrics(portable).heightToPoints` 现算，**别把系数写死进表**。
- **例外一：尺寸由「盒子」决定的地方必须退出补偿**（`font (size / currentScale())`）。
  全项目只有 `Visualisers.h` 一处（FX 的 BYPASS 之类按字号手算宽高的图形）。
- **例外二：JUCE 自己开窗的三样东西不吃组件级 LookAndFeel**：
  - `PopupMenu` 是**独立顶层窗口**，`MenuWindow` 解析到 `Desktop` 的默认 LAF
    （`LookAndFeel_V4` 深色 + `FontOptions(17)` 无族名）——所以**每一处菜单都要**
    `menu.setLookAndFeel (&getLookAndFeel());`，现在 **18 处 / 7 文件**。
    其中 `showBarMenu`（Visualisers.h）与 `runMenu`（ErraSynthEditor.cpp）是两个 helper，
    各一行就覆盖十几条菜单。**删掉这些行，菜单立刻回到深色 Arial**，且
    `ErraSynthLookAndFeel::refresh()` 里那 4 行 `PopupMenu::*ColourId` 会跟着失效。
  - `AlertWindow` 同样落默认 LAF ⇒ 靠 `getAlertWindowFont()`。
  - `TooltipWindow` 是编辑器的**子**组件（颜色跟着皮肤），但 `drawTooltip` 内部写死
    `FontOptions(13, bold)`，JUCE **没有 `getTooltipFont()` 钩子** ⇒ 只能整段覆写 `drawTooltip`。
- **中文 = 系统字体**（这是有意的，不是 bug）：两族都只有 Latin 子集，汉字走 JUCE 的
  按字回落（`juce_SimpleShapedText.cpp:697`，**按字不按行**），Windows 上落到
  **微软雅黑**。`erra` 2026-10-18 决定**暂不内嵌中文字体**，挑选判据写在 `MEMORY.md`。

### 2.2 缩放：布局是一张固定图，尺寸只决定一个变换

```
ErraSynthEditor          尺寸 = 1060 x 701 x (SIZE 档 / 宿主给的尺寸)
  └─ body_               尺寸**永远**是 1060 x 701（kWidth x kHeight）
      └─ 全部页面        照 1060x701 排版，一个像素都不商量
     body_.setTransform (scale (uiScale_))     ← 缩放只在这里发生
```

- 因此**任何**尺寸都能画：改 `uiScale_` 就是改那张图的放大倍数，矢量重排，不会糊。
- **editor 自己不许设 transform**。`AudioProcessorEditor::editorResized` 里有一条
  `jassert (getTransform() == hostScaleTransform)`，JUCE 的注释写得很直白：
  宿主必须能缩放 editor，你自己设 transform 会把它覆盖掉；要缩放 UI 就放进子组件。
  我们放在 `body_` 上，正好合规。
- 尺寸区间：`applyUiScale()` 里 `setResizeLimits(75%, 200%)` +
  `getConstrainer()->setFixedAspectRatio(...)` + `setResizable(true, false)`。
- `resized()` 里把窗口尺寸反推成 `uiScale_`（`min(w/kW, h/kH)` 再 clamp），**不持久化**
  —— 宿主改的尺寸不是用户选的档。`updateSizeButton(inForce)` 显示的是**当下生效**的 scale。

---

## 3. 命令

### 构建（`C:/osb`）

```bash
powershell -File scripts/build-line.ps1              # 增量
powershell -File scripts/build-line.ps1 -Configure   # 换过 commit 必须加，否则戳不刷新
```

- 输出在 `_build.txt`，判据是 `grep -c "error C" _build.txt` = 0 **且**三产物（exe/vst3/dll）
  mtime 与 `generated/erra_build_stamp.h` 的戳一致。
- 并发撞车会报 `failed recompaction: Permission denied` 或 `C1083`：那是**别的构建树**
  （常见 `D:\osb-ws_fx-ui` 的 `ErraSynth_All`）在跑，等它结束再跑。
- 别调 `vcvars64.bat`（`reg.exe` 被沙箱拦，全项目挂 `crtdbg.h`）。

### 装机（三格式 + 4 个工厂模块 × 2 个位置 = 23 项）

```bash
# 1) 先把 6 个文件快照进 _ws/_relstage/（4 产物 + 戳 + CMakeCache），并逐项 md5 自证
# 2) 用快照装：
ERRA_BUILD_TREE="$(pwd)/_ws/_relstage" bash sync-build.sh
# 3) 装完**不要只信脚本的自检**，独立只读核对 23 项（历史上有过它把模块清空没拷回）
```

- `sync-build.sh` 不是并发安全的（clear→copy 非原子），装机前 `ps -W | grep sync-build`。
- 中断会留下**截断的安装器**（正常 20~21.5 MB），出包另说。
- 槽被别人占着（`INSTALLED.json` 的 `line` 不是你）→ `ERRA_OVERWRITE_FOREIGN=1`，会记 `took_over_from`。

### 抓图 / 驱动

- `_ws/_skin_shot.py`：一页一进程，靠 `ERRA_SYNTH_TAB=FX|OSC|...` 开页，输出
  `_ws/shots_skin/<tag>.png`。**截出来是 1593×1093（@1.5）**，按 1080 宽量的坐标要 ×1.475。
- `_ws/_menu_shot.py`（本轮新写）：拍弹出菜单。三条铁律都写在文件头注释里：
  轮询到"已排版"的窗口再动手、菜单是 layered window 只能读屏幕、**按钮在 mouseUp 才开菜单**。
- `_ws/_win_capture.py`：`window(pid)` / `client_size` / `client_origin` / `scale_for` /
  `capture`(PrintWindow) / `grab_screen_rect`(读屏幕) / `restore`。
- 合成鼠标**能用**：`SetCursorPos` 然后 `mouse_event`；坐标直接用**截图自己的像素** + `client_origin`。

### 控制口（在线普查 / 断言，别读静态表）

```python
sys.path.insert(0, '_ws'); from _ctl import call
call(9765, 'hello')      # 实例在不在、pid、版本
call(9765, 'list')       # 850 个控件
```

端口 `9765`（可用 `ERRA_SYNTH_PORT` 改）。`diagnostics` 的两个动作：`plan` 只读、`collect` 会写 zip。

### 日志在哪

`%APPDATA%\ErraSynth`（Windows）—— 里面**日志和设置混在一起**，`_trace_bak/` 142 MB、
根目录上千个 `shutdown_trace_<pid>.log`。**删这个目录 = 连设置一起删**。
项目内容（预设/皮肤/模块/波表/采样/吉祥物）在 `Documents\ErraSynth\`。
⚠ 点 SAVE BUNDLE 会顺带**轮转删除**老日志（每族留最新 30 个 + 最近 14 天）。

---

## 4. 坑（本轮实测，每条一句结论）

| # | 结论 |
|---|---|
| 1 | `Component::setFixedAspectRatio` **不存在**，只有 `ComponentBoundsConstrainer` 有；先 `setResizeLimits`（它会把 constrainer 建出来）再 `getConstrainer()->setFixedAspectRatio()`。 |
| 2 | `Desktop::getGlobalScaleFactor()` **不是显示器缩放**（150% 机器上也读 1.0），要用 `getDisplays().getPrimaryDisplay()->scale`。 |
| 3 | `ComponentPeer::getBounds()` 是**逻辑**坐标不是物理像素（实测 1062×729 vs 实际 1593×1093）。 |
| 4 | `grep showMenuAsync` 数出来的调用点含注释，本轮是 **21 条命中 = 18 处真调用**。 |
| 5 | 想验证"菜单是不是同一套字"，`ERRA_SYNTH_SETUP=1` 走的是**构造期** `openSettings()`，那时还没有 peer，凡是要 peer 的数字都为空；要点顶栏 **SETTINGS 按钮（物理 x≈280, y≈66）** 走一遍真实路径。 |
| 6 | 顶栏 SETTINGS 的坐标容易算错：截图的显示宽度和文件宽度不同（1593 vs 1080），**按显示坐标点会打到 SAVE**。 |
| 7 | 换 commit 出包/装机必须 `-Configure`；不加的话戳还是上一次的，`pack-release.sh` 的一致性守卫会拒包。 |
| 8 | `ERRA_GIT_COMMIT` 编进二进制 ⇒ **任何提交都改三格式的 md5**，判"两个包是不是同一份代码"不能只看 md5 相等。 |
| 9 | 只 touch 单个 .cpp 的增量构建不可信（inline 头代码可能在别的 TU 里链接到旧版）；要 `touch Source/ui/*.h Source/ui/*.cpp` 再编，或直接 `-Configure`。 |
| 10 | 提交在制品要两步判定：`ls -la` 看 mtime、`ls .git/index.lock`。mtime 久远 + 无锁 + 内容自洽 ⇒ 可替它提交；mtime 就是此刻 ⇒ 不追、不动。 |
| 11 | 只提交自己那几行时：`git diff -- <path>` 存补丁 → 只留自己的 hunk → `git apply --cached --recount` → `git commit -F`。**别用 `commit --only <path>`**（会夹带别人的改动）。 |
| 12 | 本轮多次撞到"另一个会话正在同一个工作树里提交并装机"：动手前先 `git log --oneline -3` 看 HEAD 动没动，装完再核 `INSTALLED.json`。 |
| 13 | **`INSTALLED.json` 会被绕过**。有人手动 `cp` 装机时不写它（21:36 那次就是），于是 `head` / `vst3_md5` / `installed_at` 全是上一代的。判"装的是哪份代码"只认一条：**`md5sum` 装机文件 vs 构建树产物**，两个相等才是同一份；`INSTALLED.json` 只当"谁占着槽"看。 |
| 14 | 并行会话丢合并提交的形态就是**"工作区干净、index 里躺着结果"**。合并前先 `git diff --cached --stat`，只有 `git status` 的第一列（`M `）非空就是有人留了暂存。这类状态可以用树哈希一秒判死：`git write-tree` 与 `git merge-tree --write-tree main <branch>` 相等 ⇒ 暂存内容就是合并结果，补提交零风险。 |

---

## 5. 待办（按优先级）

0. **推送 `origin`**。`main` 领先远端 39 笔（`origin/main` 停在 15:12 的 `6f11483`），
   而 `origin` 是**唯一**的异地副本 —— 在这之前，整天的活儿只要盘坏了就没了。
   `git push origin main` 一句，SSH 已通。**推之前跟 era 说一声**（往外发的动作）。

1. **多宿主回归 `deaadc6` 的尺寸区间**。这条改动让插件对宿主声明"我可以被改尺寸"
   （`setResizable(true,false)`）。要验：**Cubase/Nuendo、Studio One、REAPER、FL Studio、Bitwig**
   打开后窗口是否仍是 1060×701、拖大是否有重排、有没有宿主把窗口塞成奇怪比例。
   ⚠ 目前只在 standalone（强拉 1.5×）和 Ableton 上验过。
2. **Live 那条 `host scale` 读数**。SETTINGS → DIAGNOSTICS 读那行：
   - `never asked` ⇒ Live 是自己把窗口位图放大，插件侧无解，只能在 Live 里关掉该插件的
     **Auto-Scale Plugin Window**，然后用 SIZE 档位；
   - `1.500` ⇒ Live 报了缩放，本次区间改动正好接住它。
   把读数记进本文件，后来人就不用再猜。
3. **tooltip 字号**：现在 11.0（原来是 JUCE 的 13 bold）。有人说偏小，要按实测决定
   （`ErraSynthLookAndFeel::drawTooltip` 一处改）。
4. **中文内嵌**：era 决定暂不做。若要做，判据在 `MEMORY.md`「字体待办」：
   可商用授权 / 字重两档 / `(a+d)/upm` 接近 MiSans 的 **1.326** / 体积可接受。
5. **macOS 从未上真机**：`docs/MACOS_BUILD.md` 是操作指导，没跑过。
   `cjkFallbacks()` 在 macOS 上应该落到苹方，**没验**；Linux 上无 CJK 会是豆腐块。
6. **出包**：`_ws/_make_desktop_package.py` / `pack-release.sh` 仍停在 10-15 的对象，
   落后 HEAD 十几笔以上。**出包要等 era 发话。**
7. 仓库根有两个别人留下的垃圾文件 `_arm.png`、`_ui_pid.txt`（未跟踪），确认无用再删。

---

## 6. 工作方式（era 定的，别改）

- **每次开工先拉新**：`git rev-list --count HEAD..main` / `main..HEAD` / `git log --oneline main..<branch>`。
  各 `ws/*` 有独有提交就先 merge 进 main，再动手。**反向不做**（不替别的线把 main 合进它们的 worktree）。
  对齐后**必须重读要改的文件**（行号会变）。
- **改完默认走全链，不必问**：提交 → 构建 → 装机到 DAW 扫描点。装机仍按铁律：
  读 `INSTALLED.json` 看槽主 → 查并发 → 快照自证 → 装后独立核对 23 项。
- **出包（安装器 / 桌面 zip）要等 era 发话。**
- 提交信息用 `UI:` / `docs:` / `ai:` 前缀，正文解释「为什么」与实测数字，与既有风格一致。
- 称呼 **era**（不是"学博"）；中文回答，英文术语保留原文。

---

## 7. 从哪儿接着读

| 想知道 | 去看 |
|---|---|
| 项目全貌与当前状态 | `.workbuddy/memory/MEMORY.md`（索引）+ 各分册 |
| UI 实测手法 / 坐标 / 陷阱库 | 技能 `errasynth-ui-capture`（按编号 grep，别按行号） |
| 插件在宿主里的识别与参数暴露 | 技能 `juce-plugin-host-verify` |
| UI 与 vital 的缺口台账 | `docs/UI_GAP_BACKLOG.md` |
| FX 页的设计任务书 | `docs/FX_REDESIGN_PLAN.md` |
