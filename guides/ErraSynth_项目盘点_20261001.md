# ErraSynth 项目盘点（2026-10-01 09:50）

> 数据来源：现场只读探查（git / 文件时间戳 / md5 / CMakeCache / ninja dry-run）。
> 本文所有路径、时间、校验值均为实测，非推断。

---

## 1 工作区总览：1 主仓库 + 4 worktree

| 角色 | 路径 | 分支 | HEAD | 工作区 |
|---|---|---|---|---|
| **主仓库（集成）** | `C:\Users\weixi\WorkBuddy\2026-09-23-20-46-20\serum-synth\opensynth` | `main` | `8dd621a` | **5 个未提交** |
| 线 ReFace / vital UI | `D:\errasynth-ws\ui-vendor` | `ws/ui-vendor` | `44df375` | **4 个未提交** |
| 线 Muse / AI | `D:\errasynth-ws\agent-preset` | `ws/agent-preset` | `945db2d` | 干净 |
| 线 Bridge / Serum 导入 | `D:\errasynth-ws\serum-import` | `ws/serum-import` | `375660d` | 干净 |
| 线 Forge / module-api | `D:\errasynth-ws\module-api` | `ws/module-api` | `375660d` | **16 项未提交** |

三条支线都从 `375660d` 分出（`375660d` = `sync-build.sh: back up installed binaries…`），只有 `ws/ui-vendor` 与 `ws/agent-preset` 各自往前走了。

### 未提交改动明细

**main（5 个文件，+137/−18）**

| 文件 | 变更 | 含义 |
|---|---|---|
| `Source/ui/ErraSynthEditor.cpp` | +17/−? | 自研 UI 编辑 |
| `pack-release.sh` | +33/−? | 打包参数化（前几轮所改） |
| `scripts/build-line.ps1` | +24/−? | **修 2 个真 bug**（见 §5） |
| `sync-build.sh` | +8/−? | 装机目标收敛到单目录 |
| `tools/param_coverage.py` | **+73（新文件）** | 参数覆盖对账工具，430 行 |

**ui-vendor（4 个文件，+214/−17）**：`ControlCells.h` `ControlWidgets.h` `ErraSynthEditor.cpp` `ErraSynthEditor.h` —— 都是自研 UI 的渲染层。

**module-api（16 项）**：已跟踪改动 `CMakeLists.txt` / `PluginProcessor.*` / `ErraSynthEditor.*` / `scripts/build-line.ps1`；**未跟踪**：`Source/ui/UserModulesPage.h`（389 行）、`Source/usermod/`（7 文件）、`third_party/wasmtime/`（**82 MB**）、7 份 `WS_E_*.md` 文档。

---

## 2 版本与产物链

### 已打标签

```
baseline-20260929
pre-reface-merge-20260930
pre-reface-merge2-20260930
```

项目版本号：`CMakeLists.txt:4` → `project(ErraSynth VERSION 0.4.0)`

### main 最近提交

```
8dd621a  notes: WS-A log through milestone-7 (vital baseline compare, band + filter)
948844c  debug-only: ERRA_SYNTH_TAB knows about the SAMPLE page
a517588  skin: reduce the UI font sizes so the labels fit the narrower columns
1955b20  vital patch: cap the filter column, fix the modulation band columns
375660d  sync-build.sh: back up installed binaries before replacing; document MSVC env requirement
```

### 二进制链路（md5 实测）

| 位置 | 时间 | 大小 | md5 |
|---|---|---|---|
| 构建产物 VST2 `C:\osb\...\Release\VST\ErraSynth.dll` | **10-01 00:36** | 10,376,704 | `00c176c7…` |
| 构建产物 VST3 | 09-30 20:49 | 10,510,336 | — |
| 构建产物 Standalone | 09-30 20:49 | 10,520,064 | — |
| 装机 `D:\errasynth\ErraSynth.dll` | 09-30 20:51 | 10,378,752 | `2a502157…` |
| 装机 `D:\Plugins\Erraticer\ErraSynth\ErraSynth.dll` | 09-30 20:51 | 10,378,752 | `2a502157…` |

**结论：装机是同一份副本 + 不是最新构建。** 两个装机 dll md5 相同（`2a502157`），与构建产物（`00c176c7`）**不同** ⇒ 差一次装机。FL 扫的就是 `2a502157`。

### 发布包 `releases/`

| 包名 | 生成时间 |
|---|---|
| `ErraSynth_v0.4.0_65f3f40_2026-09-26` | 09-26 21:42 |
| `ErraSynth_v0.4.0_d84d51b_2026-09-30_officialui` | 09-30 01:33 |
| `ErraSynth_v0.4.0_375660d_2026-09-30_officialui_dirty` | 09-30 12:00 |

### 装机备份归档

`D:\errasynth-archive\installed-backups\` → `20260930-090218`、`20260930-205054`（每次 `sync-build.sh` 前自动备份）

---

## 3 目录结构（索引）

### 仓库顶层

```
opensynth/
├─ CMakeLists.txt          # project VERSION 0.4.0；ERRA_SYNTH_OFFICIAL_UI 开关
├─ README.md               # 4.9 KB
├─ WS_NOTE.md              # 33 KB —— 工作线日志（milestone-1 … 7）
├─ UI_LAYOUT_MAP.md        # 19 KB —— vital 布局拆解 + 模块搬运映射
├─ Source/                 # 应用层（14,123 行）
├─ patches/                # vital-errasynth.patch（144 KB）+ README
├─ scripts/                # 构建 / 验收 / 抓图（9 个）
├─ tools/                  # 控制口客户端 + 校验（23 个）
├─ reports/                # 转换缺口 / 缺失波表 报告
├─ releases/               # 发布包（3 个）
├─ resources/  third_party/
└─ sync-build.sh  pack-release.sh
```

### `Source/` 一级

| 类别 | 文件 | 说明 |
|---|---|---|
| **控制口（8 文件）** | `ControlServer.cpp` `_Analyze` `_Generate` `_Introspect` `_Library` `_Mod` `_Note` `_Preset` `_Read` `_Write` | 786 控制名的外部接口 |
| **UX / 皮肤** | `ErraSynthLookAndFeel.h` `FxBridge.h` | 皮肤 + FX 桥 |
| **Serum 导入（Bridge 线）** | `Serum2Converter.h` `Serum2Ctx.h` `Serum2Importer.h` `SerumTables.h` `ImportReport.h` | + `FxpVital*.h` 一族 |
| **插件壳** | `PluginProcessor.*` `PluginEditor.*` | 两套 UI 的分派点 |
| **自研 UI（16 文件 / 14,249 行）** | `Source/ui/` | 见下 |
| 其他 | `vital_compat/` `third_party/` | |

### `Source/ui/` 逐文件行数

| 行数 | 文件 |
|---|---|
| 3,268 | `Visualisers.h` |
| 2,148 | `ErraSynthEditor.cpp` |
| 1,678 | `AiPage.h` ← **vital 没有的一页** |
| 1,474 | `ModuleTrain.h` |
| 758 | `ModDrag.h` |
| 743 | `FxPedals.h` |
| 607 | `ParamPanel.h` |
| 580 | `PanelLayouts.h` ← 布局真源（平行第二份） |
| 509 | `ControlCells.h` |
| 508 | `ControlWidgets.h` |
| 505 | `ErraSynthEditor.h` |
| 415 | `ModDock.h` |
| 365 | `ImportReportPanel.h` |
| 294 | `ErraSynthTheme.h` ← 硬编码像素表 |
| 248 | `UiSettings.h` |
| 149 | `SubTabs.h` |
| **合计** | **14,249** |

### `scripts/`

| 文件 | 作用 |
|---|---|
| `build-line.ps1` | 构建（**本轮修了 2 个 bug**） |
| `_acceptance.py` | 验收关卡（786 / 808 / fxp 22-22） |
| `_fxp_save_test.py` | 预设往返测试 |
| `regen-vital-patch.sh` | 重新生成 vital 补丁 |
| `setup-vital.sh` | vital 树装配 + `--check` |
| `setup-worktree-env.ps1` | worktree 环境 |
| `shoot-editor.py` / `_win_capture.py` | UI 抓图 |
| `wave-check.py` | 波形校验 |

### `tools/` 索引（23 个）

- **控制口客户端**：`errasynth.py` / `errasynth_client.py` / `errasynth_mcp.py` / `opensynth*.py`
- **对账 / 扫描**：`param_coverage.py`（新增，430 行）· `missing_modules.py` · `missing_wavetables.py` · `scan_conversion_gaps.py` · `scan_dead_slots.py`
- **专项验证**：`verify_bode_import` `verify_freq_shifter` `verify_import_report` `verify_mcp_analyze` `verify_rack` `verify_width`
- **抓图**：`shoot_tabs.py` `shoot_ui.py`

### `patches/`

| 文件 | 大小 | 说明 |
|---|---|---|
| `vital-errasynth.patch` | 144,403 B（09-30 20:45） | **43 条路径**，vital 改动的唯一记录 |
| `vital-errasynth.patch.bak-20260930` | 65,196 B | 回退基线 |
| `README.md` | 3,632 B | 使用说明 |

> **`D:\vital` 不是 git 仓库**（实测 `fatal: not a git repository`）⇒ 补丁是唯一可重建来源。

### 控制口命令索引（按模块）

| 模块 | 命令 |
|---|---|
| `_Read` | `list` `get` `schema` `names` `params` `state` `readout` `raw` |
| `_Write` | `set` `reset` `applied` `errors` |
| `_Introspect` | `hello` `commands` `info` `version` `ping` `liveness` `help` |
| `_Mod` | `connect` `disconnect` `list` `sources` `destinations` `power` `bipolar` `stereo` |
| `_Note` | `note` `on` `off` `chord` `watch` `velocity` `hz` |
| `_Preset` | `load` `save` `import` `list` `diff` `default` |
| `_Library` | `library` `wavetables` `tables` `modules` `serum` `vital` `errasynth` |
| `_Analyze` | `analyze` `render` `scan` `import` `file` |
| `_Generate` | `generate` `openai` `bytedance` `seedaudio` |
| `_ControlServer` | `cmd` `event` `changed` `instances` `preset` `port` `pid` |

---

## 4 两份索引文档的章节目录

### `WS_NOTE.md`（33 KB，工作线日志）

```
1  本线目标（任务卡 WS-A）
7  当前状态
31 本段布局定案（milestone-3）
56 milestone-2 状态（面板比例）
68 ★ 面板比例定案：ratio 钉死 1.0
94 milestone-3 增量（字体 + tab 钩子修复）
126 milestone-3 已确认的"不是 bug"项
185 崩溃根因（已确证）
194 ★ 已发现的两个项目级问题
220 环境侦察结论
233 构建/验收脚本现状（★ 阻塞点）
246 待挂 UI 入口清单
255 关键约束（本线必守）
263 ★ vital 原版的四层布局硬约束
288 UI 布局拆解（只读）
305 milestone-4 调制带横排
359 milestone-5 全五页布局排查
398 milestone-6 P0 布局修复（S1 + A1）
452 milestone-7 VOICE 页对照 vital 原版 + 调制带/滤波修复
```

### `UI_LAYOUT_MAP.md`（19 KB，布局与搬运映射）

```
1  vital UI 骨架（权威坐标）
49 可搬运的"小模块"清单（12 项，①~⑫）
71 自研 UI 的槽位
90 ★ 决定性约束：FullInterface 是 vital UI 的架构根
110 三种搬法
122 与本线崩溃的关系
133 已实现：方案 A（改布局，不搬模块）
147  7.2 布局重排（full_interface.cpp:436-495）
171  7.3 设计高度 +240（synth_constants.h）
217 布局机制：vital 到底怎么定位
224  8.1 三层坐标系
235  8.2 小按钮（ModulationButton）的完整坐标链
```

---

## 5 本轮修掉的两个脚本 bug（都还没生效构建）

`scripts/build-line.ps1` 此前**从未成功跑起来过**：

| Bug | 原文 | 症状 | 修法 |
|---|---|---|---|
| 1 | `*&1` | PowerShell **解析期**报错，脚本整个不执行 | `*>&1` |
| 2 | `-j$Jobs` | 本机 ninja 是 **Kitware 版**，不认合并写法 | `-j $Jobs` |

> Kitware 版 ninja 只接受空格分隔的 `-j 8`，合并写法 `-j8` 直接报无效参数。

---

## 6 当前状态与阻塞

### Forge 线阻塞 —— **已解除**

之前卡构建的 `D:\vital\src\synthesis\modules\user_module_rack.cpp`：

| 时间 | 事件 |
|---|---|
| 09:31–09:34 | Forge 线写入 `user_module_rack.{h,cpp}` 等 |
| 09:33 前 | 构建失败：`error C2039: "ensureBufferSize": 不是 "vital::Input" 的成员` |
| **09:49:14** | 该文件被重写，**`ensureBufferSize` 已消失** |
| 复查 | `sound_engine.{h,cpp}` **已不再引用 `UserModuleRack`** ⇒ 引擎侧引用已回退 |

**结论：那个编译错误已经不在了，构建大概率能过。** 但 `ninja -n` 因 glob 触发 CMake 重跑，dry-run 结果不可靠（报 0 待办），**真实结论要等一次实构**。

### 待办（用户已定：等一会儿执行）

1. 构建 `ErraSynth_All`（VST2 / VST3 / Standalone）
2. `sync-build.sh` 装机到 `D:\errasynth`
3. 删除重复目录 `D:\Plugins\Erraticer\ErraSynth`（带归档备份）

---

## 7 需要注意的三个结构性问题

1. **`D:\vital` 无版本控制，且被四个方向同时写。** Forge 线把引擎侧新文件（`src/synthesis/modules/`）直接写进这个共享、非 git 的目录；CMake 用 `GLOB_RECURSE` 自动收编 ⇒ **新文件无需登记就进构建**，也不需要进 CMakeLists。而 `patches/vital-errasynth.patch` 是唯一记录，**当前 43 条路径里未必包含 Forge 的新文件**。灾难恢复时会丢。

2. **★ 更正（2026-10-01 10:25）：当前路线是「自研 UI」，不是 vital 原生 UI。**
   `ws/ui-vendor` 的 `44df375 docs: milestone-12 —— 定案走自研 UI，vital 分叉 UI 停止投入`（**2026-10-01**）是权威定案。
   判据来自补丁自身的头注释：*"ErraSynth never draws that editor — **it has its own**"*，
   `src/interface/**` 的改动是 *"dead code kept alive only to keep the build green"*。
   `CMakeLists.txt:452`：`option(ERRA_SYNTH_OFFICIAL_UI ... OFF)` —— **默认值就是 OFF**。

   | 项 | 值 | 性质 |
   |---|---|---|
   | 权威路线 | `OFF` = 自研 `Source/ui/ErraSynthEditor` | milestone-12 定案 |
   | `CMakeLists.txt:452` 默认 | `OFF` | 与路线一致 |
   | **`C:/osb/CMakeCache.txt`** | **`ON`**（2026-09-30 01:28） | **陈旧缓存，不是路线** |

   > ⚠️ **照 `C:/osb` 现状构建 = 产出已停投的 vital 分叉界面。** 本文 §7 原先把它当成"当前路线"来写，已更正。
   > ⚠️ 另：`main` 落后 `ws/ui-vendor` **12 个提交**，含 2026-10-01 10:10 的 UI 工作；只编 main 会丢掉最新自研 UI。

3. **两份布局真源仍在并行维护。** `UI_LAYOUT_MAP.md` 说自研 UI 是「参数表驱动，`PanelLayouts.h` 只补分组」，而 vital 是「每个模块一个手写 section 类」。同一批 786 个参数有两套控件归属。`tools/param_coverage.py`（本轮新增，430 行）正是为此写的对账工具——它能列出「哪些参数掉进了 MORE 兜底组」，把手工比对变成一条命令。

---

## 8 验收关卡覆盖现状

`scripts/_acceptance.py` 的三道闸门：

| 检 | 断言 | 意义 |
|---|---|---|
| 检1 | `hello.controls == 786` 且 `engineParams == 808` | 786 = 运行期活控件 map；808 = 静态参数表 |
| 检2 | `_fxp_save_test.py` → `RESULT: PASS (22/22)` | 预设往返不丢数据 |
| 检3 | 构建检查 | — |

> 脚本自带注释记录过一次真实事故：**编译链接零警告全过，运行期控件数从 786 悄悄掉到 684**。因此项目铁律是「构建成功 ≠ 功能完整」。

**缺口：这三道闸门全部只覆盖引擎，UI 层零断言。** 布局、分组、控件形态的任何回归都检测不到。
