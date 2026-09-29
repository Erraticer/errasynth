# WS_NOTE · ErraSynth·ReFace（ws/ui-vendor）

> 分支 `ws/ui-vendor` ｜ worktree `D:\errasynth-ws\ui-vendor` ｜ 合并顺序 1（枢纽）
> 基线 `baseline-20260929` = `1d1419d`（worktree 现 HEAD，`git status` 干净）
> 开工日期：2026-09-29

## 本线目标（任务卡 WS-A）

1. **先修启动崩溃**：`-DERRA_SYNTH_OFFICIAL_UI=ON` 构建 → Standalone `0xC0000005`。
   已定位到函数级：崩在 `ErraSynthAudioProcessorEditor::resized()` 内（标记 `R` 之后、
   `R2` 之前），首选嫌疑 `gui_->setBounds()` → `FullInterface::resized()`
   （`D:/vital/src/interface/editor_sections/full_interface.cpp:391`）首行
   `checkShouldReposition(false)`（同文件 `:381`）。
2. **一次一个文件搬运**：搬出 unity（`D:/vital/src/unity_build/interface_*.cpp`）+
   搬进仓库 `Source/vital_ui/` 是同一动作。
3. **第 5 个 tab 接缝**（给 AiPage 预留）：`header_section.cpp:163/165` + `full_interface.cpp:650`。
4. **B/C 的 UI 入口补挂**：本线只留接缝，不实现别人功能。

## 当前状态

🟢 **milestone-2 完成（2026-09-30 凌晨）** — 面板比例已定案，四页截图复验通过，探针全清，
补丁同步，**验收四数字全绿**。

| 验收项 | 结果 |
|---|---|
| 检1 引擎完整性 | `controls=786 engineParams=808` PASS |
| 检2 预设往返 | `RESULT:PASS 项数=22 DIFF=0` PASS |
| 检3 构建洁净 | `末行='exit=0' errorC=0 errorLNK=0 Linking=有` PASS |
| 合计 | **ACCEPTANCE: PASS (3/3)** |

### ★ 面板比例定案：`ratio` 钉死 1.0（这是本线最关键的结论）

**症状**：切到 OFFICIAL_UI 后界面被放大、溢出窗口、右侧被顶出边界；改一版后又变成整体缩小 +
左右留白，用户反馈"交互受影响"。

**根因（两个叠加）**：

1. `FullInterface::resized()` 原式 `ratio = (getWidth()/1400) × display_scale_`。而
   `getDisplayScale()`（`synth_section.cpp:735-743`）= **`显示器scale × global/local`**。
   本机 **Windows 150%** ⟹ `显示器scale = 1.5`；ErraSynth 又已按 DPI-aware 工作区定过 editor
   逻辑尺寸 ⟹ **显示器 scale 被算了两次**，`ratio` 虚高，每页宽出 1.5×、界面被顶出右边界。
2. 若改用高宽比 letterbox（`ratio = height_ratio`）：窗口 1400×943 vs 设计 1400×1060 ⟹
   `ratio = 0.8896`，**整体缩到 89% + 左右各 77px 留白** —— 就是"变小了"的观感。
   注意 vital 的 section 内部尺寸、命中区、旋钮半径全由 `ratio` 派生，**动 ratio = 间接拉伸一切**。

**定案**：`ratio` 直接钉 **1.0**（vital 自身设计基准），不参与任何推导。
`PluginEditor` 把窗口逻辑宽定为 **`kDefaultWindowWidth` = 1400**，于是 `ratio` 自然就是 1.0。
高度装不下（设计 1060 vs 工作区 943）时，**从带高让位**（键盘带 → 调制带），不让宽度跟着缩。

**实测几何（探针，已撤）**：
```
ratio=1.0000 size=1400x943 gw=1400 gh=943 top=48 knob=71 kb=49 dock=240
main=88,48 1302x535 | knob_y=587 | dock_y=658 | kb_y=898 h=45
```
各带高全为设计值（48/71/240/49），主区 1302×535，**无溢出、无缩放**。

### 已完成（milestone-2 增量）

- `full_interface.cpp`：`resized()` 里 `ratio` 钉 1.0；带高改设计常量；短高让位逻辑（键盘 → 调制带）；
  `selectTab(int)`。
- `PluginEditor.{h,cpp}`：`getDesignWidth()`（= 1400，capped to 屏幕）/ `getDesignHeight()`
  （= 工作区高 − toolbar，逻辑像素）；`resized()` 用 `s_sized_once` 一次性纠正窗口尺寸；
  **18 个 WSMARK 探针 + RSZ/AREA 尺寸探针全部撤除**。
- `patches/vital-errasynth.patch` 重生成：**33 files / 33 headers / 36 marks**；
  `scripts/setup-vital.sh --check` ⟹ `OK: all 29 files patch cleanly.`
- 四页截图（`_ws/_c_{voice,effects,matrix,advanced}.png`）复验：模块无遗漏、控件原生大小、
  EFFECTS 页含第 10 个 Frequency Shifter 且零崩溃。
- 探针清除后复跑：`exit=0` + `ALIVE after 30.1s` + 无标记文件。

### 已完成（milestone-1）

- 建本线工作区 `_ws/`：`_build_uv.ps1` / `_configure_uv.ps1` / `_acceptance.py` /
  `_fxp_save_test.py` / `_win_capture.py` / `_shot_vital.py` / `_shot_uv.py` / `_probe_crash.py`。
- 为 `D:\errasynth-ws\` 补两个 junction：`JUCE` → `serum-synth/JUCE`、
  `vital-src` → `serum-synth/vital-src`（`CMakeLists.txt:7` 与 `:341/344` 按 `../JUCE` 找；
  `scripts/regen-vital-patch.sh` 按 `../vital-src` 找。4 个 worktree 共用）。
- **崩溃已定位并修复**：见下方"崩溃根因"。
- **布局已按方案 A 重排**：`FullInterface::resized()` 改成四带结构 + `kDefaultWindowHeight` 820→1060。
  完整说明、坐标、验证结果与待办见 **`UI_LAYOUT_MAP.md` §7**。
- `Source/PluginEditor.cpp` 保留 18 个落盘标记（`C1–C10 / R1–R6 / T1–T2`），
  **合并前需拆除**；另新增 `ERRA_SYNTH_TAB` 测试钩子（ON 版专有，用于切页取证）。

### 崩溃根因（已确证）

`effects_interface.cpp:190` 循环 `vital::constants::kNumEffects`(=10) 索引 `effects_list_[]`，
而构造函数只填了 9 格（`:81-89`）⟹ `effects_list_[9]` 未初始化野指针 ⟹ `0xC0000005`。
`kNumEffects = 10` 是**我们的预留位策略**（`synth_constants.h:117` 追加 `kFrequencyShifter`），
不是 bug。修法：数组值初始化 `= {}` + 两处判空（`:168` 与 `:192`），预留位保持留空。
`effects_interface.cpp:168` 原本还直接索引 `effects_list_[order_index]`，而参数是*顺序*索引
——9 个恒等序时碰巧正确，一并修正为过 `getEffectIndex()`。

### ★ 已发现的两个项目级问题（不只是本线的事）

1. **每个 worktree 必须有自己的构建树。**
   CMake 拒绝在既有 cache 里更换 source dir：
   `CMake Error: The source "D:/errasynth-ws/ui-vendor/CMakeLists.txt" does not match
   the source "...serum-synth/opensynth/CMakeLists.txt" used to generate cache.`
   ⇒ 让所有 worktree 共用 `C:\osb` 做不到；来回切换等于每次全量重编。
   本线用独立树 `C:\osb_uv`，`C:\osb` 保持指向主 checkout 不动（主控零成本）。
2. **`CMakeLists.txt` 缺 `add_dependencies`（全文 0 处）。**
   `erra_add_engine_library:355` 借了 `ErraSynthBinaryData` 的 include 目录，却没声明
   构建顺序 ⇒ 空树首次构建时 ninja 可先编 `ErraSynthData`，报
   `JuceHeader.h: C1083 cannot open include file 'BinaryData.h'`（本轮实测踩到）。
   本线在 `_build_uv.ps1` 里先构建 `ErraSynthBinaryData` 绕过；
   **正式修法是一行 `add_dependencies(${name} ErraSynthBinaryData)`，待主控定。**

### 已排除的假设（本轮实测，别再走）

| 假设 | 为何不成立 |
|---|---|
| `getDisplayForRect()` 返回 nullptr 解引用 | 其实现 `juce_Displays.cpp:48-72` 的初值 `maxArea = -1` 保证「有显示器就必命中」，只有 `displays` 为空才返回 null |
| `getTopLevelComponent()` 返回 nullptr | JUCE 语义是「无父则返回 this」，永不返回 null |
| `display_scale_` / `enable_redo_background_` 未初始化 | `full_interface.cpp:47-52` 初始化列表给了 `1.0f` / `true`；后者为 true ⇒ `resized()` 走完整路径，不 early return |
| `AuthenticationSection` 崩 | 命令行有 `-DNO_AUTH=1` ⇒ `#if NDEBUG && !NO_AUTH` 整块不编译 |
| `effects_interface_` 为 null 就返回 | 它只是让 `resized()` 提前 return；构造里必建（`full_interface.cpp:74`） |


## 环境侦察结论

| 项 | 实测 |
|---|---|
| worktree HEAD | `1d1419d`，分支 `ws/ui-vendor`，`git status` 干净 |
| 构建树 `C:\osb` | 存在，`CMAKE_GENERATOR=Ninja`、`CMAKE_BUILD_TYPE=Release` |
| `ERRA_SYNTH_OFFICIAL_UI` | **`OFF`**（当前装机 = 自研 UI 版） |
| `C:\osb` 的源目录 | `C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth`（**主 checkout，不是本 worktree**） |
| 装机位置 | `D:/Plugins/Erraticer/ErraSynth/{ErraSynth.exe,.dll,.vst3}`（2026-09-29 21:45） |
| `D:/vital` | 存在（`src/` + `third_party/`），**非 git** |
| `D:/vital-snapshots/` | `vital-working-20260928-232418.tar.gz`（唯一兜底） |
| `patches/vital-errasynth.patch` | 24 个文件条目；`synth_section.cpp` / `full_interface.cpp` **不在**补丁里 |

### 构建/验收脚本现状（★ 阻塞点）

`_build.ps1` / `_configure.ps1` / `_acceptance.py` / `_fxp_save_test.py` / `_win_capture.py`
**只存在于旧工作区 `C:\Users\weixi\WorkBuddy\2026-09-24-09-08-58\`，都不在 git 里**
（worktree 只有 `sync-build.sh` / `pack-release.sh`）。后果：

1. `_configure.ps1:33` 硬编码 `$src = ...\2026-09-23-20-46-20\serum-synth\opensynth`（**主 checkout**）
   ⇒ 直接跑它会把 **main 分支的源码**配进 `C:\osb`，本 worktree 的改动**根本不进构建**。
2. `_acceptance.py:45` `REPO_TOOLS` 同样指向主 checkout 的 `tools/`。
3. `scripts/regen-vital-patch.sh` 的 `SRC` 默认 `$ROOT/../vital-src`；在本 worktree 下解析为
   `D:/errasynth-ws/vital-src`（**不存在**）⇒ 必须用 `VITAL_SRC=` 显式覆盖。
4. `.gitignore` 未放行这些脚本 ⇒ 不能靠「复制进 worktree 再提交」长期解决。

## 待挂 UI 入口清单（WS-A 合并后补挂用）

| 来源线 | 入口 | 现状 |
|---|---|---|
| WS-B · Muse | AiPage → vital 第 5 tab | 待 WS-B 提交；本线只留接缝 |
| WS-B · Muse | 设置页（base URL / model / key） | 待 WS-B 提交 |
| WS-C · Bridge | 工具栏 IMPORT + 全窗口拖放 | 已存在（`Source/PluginEditor.cpp:67-106`），切 ON 后需确认与新界面共存 |
| WS-E · Forge | FX 轨道「自定义模块」类别 | 等 WS-A 合并后才启动 |

## 关键约束（本线必守）

- **`D:/vital` 是全局串行资源**：动它之前必须在 BRANCHES.md 登记（由主控记），改完必跑
  `scripts/regen-vital-patch.sh`；25 处 `OpenSynth fork patch` 标记串**绝对不能改**。
- **构建/装机/验收全局串行**：`_build.ps1:16` 会强杀 ErraSynth 进程，构建前须确认无实例在跑。
- 装机由**主控**统一做，本线不自行装机。
- `AiPage.h` 等大头文件一改就重编整个引擎（`CMakeLists.txt` 只显式列 4 个 .cpp）。

## UI 布局拆解（2026-09-29，只读）

详见 **`UI_LAYOUT_MAP.md`**（同目录）。三条要点：

1. **`FullInterface` 是 vital UI 的架构根，section 无法脱离它独立存活。**
   `open_gl_component.cpp:57-60` 取 `findParentComponentOfClass<FullInterface>()` 后**直接解引用
   `getResizingScale()`，无 null 检查**；另有 40+ 处同类依赖（`synth_section.cpp:116-157` 的重绘与
   弹窗转发、`oscillator_section.cpp` 11 处、`wavetable_3d.cpp`、`synth_preset_selector.cpp` 等）。
   `OpenGLContext` 也是 `FullInterface` 自己 `attachTo(*this)`（`full_interface.cpp:246-251`）。
   ⇒ **"把小模块搬进自研编辑器"= 先造一个 `FullInterface` 替身**，代价远超收益。
2. **正确做法是"改布局"而不是"搬模块"**：保留 `FullInterface` 当宿主，重写它的 `resized()`
   （`full_interface.cpp:405-565`），把各 section 摆到我们 UI 的槽位。改动面集中在一处。
3. **vital 骨架**：顶栏 48px / 左 `extra_mod` 竖条 / 中央 `main_bounds`（≈702px，**四页共用同一矩形**，
   切 tab 只 `setVisible`）/ 右 `modulation_interface_` / 底部 voice + portamento + bend + keyboard。
   自研侧已有 1:1 槽位：OSC ↔ `synthesis_interface_`、FX ↔ `effects_interface_`、
   MATRIX ↔ `modulation_matrix_`、SETUP ↔ `master_controls_interface_`、ModDock ↔ `modulation_interface_`。
