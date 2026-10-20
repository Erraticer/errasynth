# ErraSynth · CONTEXT
> 📌 文档标注 · 适用任务：全部（ReFace/Muse/Bridge/Forge 必读）；机器校验过的 56 条 文件:行 引用

> **读者 = AI agent。**
> 规则：所有坐标精确到 `文件:行`，可直接 grep；每条命令都带期望值。
> **位置：本机工作区文档。不要原样进仓库** —— 它含本机绝对路径（`C:/osb`、`D:/Plugins/...`）。
> 基线：commit `1d1419d`，2026-09-29 逐条核对。

---

## 0. 60 秒速览

| 问题 | 答案 |
|---|---|
| 这是什么 | 一个 JUCE 插件：**vital 的 DSP 引擎 + 自己的编辑器 + 可被外部程序/AI 驱动的控制口** |
| 仓库根 | `C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth`（独立 git，main） |
| 引擎源码在哪 | **`D:/vital`**（172M，**不是 git 仓库**）。仓库里只有补丁 `patches/vital-errasynth.patch` |
| 自己的代码在哪 | `Source/`（`ui/` 16 个 `.h` + 根目录若干 `.h` + 9 个 `ControlServer*.cpp`） |
| 加一个功能改哪 | **§2.1 总表** |
| 什么绝对不能动 | §3（硬上限）+ §7（地雷） |
| 改完怎么证明没坏 | §4 —— 一条命令 `_acceptance.py`，13 秒 |
| 与上游 vital 的关系 | §1.3 —— **引擎已隔离；界面有两套，靠 option 切换（当前跑自研）** |

---

## 1. 地图

### 1.1 六份东西在六个地方

| 东西 | 位置 | 是 git 仓库吗 | 能改吗 |
|---|---|---|---|
| vital 活编译源 | `D:/vital` | ❌ | ✅ 但**必须串行**（全局单例） |
| vital 未改动快照 | `<仓库>/../vital-src/` | — | 只读参照 |
| **vital 补丁（唯一记录）** | `<仓库>/patches/vital-errasynth.patch` | ✅ | ⚠️ 只能由脚本重生成 |
| 本插件源码 | `<仓库>/Source/` | ✅ | ✅ |
| 构建树 | `C:/osb` | ❌ | — |
| 装机 3 处 | §4.3 | ❌ | — |

★ **改 `D:/vital` 之前先读 `scripts/regen-vital-patch.sh`**：活树和补丁必须同步，否则重放失败、恢复路径断掉。

### 1.2 引擎已经分层完毕（T0–T4 已做，不要重复劳动）

`CMakeLists.txt:261-300` 定义 4 组静态库 + 3 个并行叶子：

```
ErraSynthData      framework/ + lookups/ + utilities/
    ^      ^      ^
Filters  Producers  Modulators        三个独立 DSP 叶子（零跨族 include）
    ^
ErraSynthDsp       effects/           唯一依赖 filters/ 的 DSP 目录
    ^
ErraSynth          common/ + modules/ + effects_engine/ + synth_engine/ + Source/
```

- 分层位置是**实测的接缝**，不是拍的：整个 DSP 层只有**一条**跨族 include —— `effects/*.h → filters/{linkwitz_riley,one_pole,phaser}_filter.h`。
- 分层的保证方式是 **linker**：下层往上伸手就链接失败，不靠注释。
- 落地函数：`CMakeLists.txt:346` `erra_add_engine_library(name link_with ...)`。
- 引擎源路径常量：`CMakeLists.txt:12` `set(VITAL_SRC "D:/vital")`。

### 1.3 补丁碰了 vital 哪 21 个文件

来源：`patches/vital-errasynth.patch:1-19`（补丁头）+ `grep "^--- a/"`。

| 组 | 数量 | 性质 |
|---|---|---|
| `src/common/**` | 3 | 功能：参数表、版本哨兵、`load_save` 迁移 |
| `src/synthesis/**` | 9 | 功能：第 10 个效果槽、reverb 立体声宽度、unity-build include 修复 |
| `src/interface/**` | 9 | 补丁碰的界面文件数。★ **不是死代码** —— 见下 |
| 新文件 | `frequency_shifter.*` + 对应 module | 整个文件属于 fork（没有上游对应） |

★★ **更正（2026-09-29）：旧记"`src/interface/**` 只有 9 个文件、且是死代码"，两处都不对。**

- **9 是补丁碰的界面文件数，不是目录规模。** 全目录实为 **99 `.cpp` + 104 `.h` = 203 个文件 / 51,256 行 / 2.3 MB**。
- 补丁头 `patches/vital-errasynth.patch:12-16` 写着 "ErraSynth never draws that editor — it has its own"，**那是早期阶段的过时话**：`Source/PluginEditor.cpp:119-125` 明写 `gui_->reset(); addAndMakeVisible (gui_.get());` —— 切到 `ERRA_SYNTH_OFFICIAL_UI=ON` 时画的**就是** vital 的完整界面。

⇒ 结论改成：**界面主线尚未决定**，详见工作区 `ErraSynth_UI主线决策_20260929.md`（两套对比、按需搬迁步骤、引用已机器校验）。5 个 unity TU 仍在编（`CMakeLists.txt:62-73`）—— 在 `OFF` 分支下它们被链接进来但不绘制，在 `ON` 分支下就是界面本体。

### 1.4 自己的代码（`Source/`）

| 文件（仓库相对路径） | 行数 | 职责 |
|---|---|---|
| `ui/Visualisers.h` | 3268 | 所有可视化视图（**目前最长的一个**） |
| `ui/ErraSynthEditor.cpp` | 2139 | 编辑器总装；**`buildPages()` 在 `Source/ui/ErraSynthEditor.cpp:1719`** |
| `SerumTables.h` | 3185 | 参数表 + 效果名表 + **硬上限常量** |
| `ui/AiPage.h` | 1678 | AI 聊天页 + **19 个工具声明** |
| `ui/FxPedals.h` | 743 | **效果链 pedalboard 注册表** |
| `ui/PanelLayouts.h` | 580 | **所有布局的唯一真源**（含 OSC 列车注册表） |
| `ui/ErraSynthEditor.h` / `ui/ModDock.h` / `ui/ModDrag.h` / `ui/ModuleTrain.h` / `ui/ParamPanel.h` / `ui/SubTabs.h` / `ui/ControlCells.h` / `ui/ControlWidgets.h` / `ui/ErraSynthTheme.h` / `ui/UiSettings.h` / `ui/ImportReportPanel.h` | — | 页面部件 / 控件原语 / 主题 / 编辑器偏好 |
| `ControlServer*.cpp` | 9 个 TU | 控制口命令族（§1.5） |
| `Fxp*.h` / `Serum2*.h` | — | 血清 1 / 血清 2 预设导入导出 |
| `FxBridge.h` | — | `generate_sample` 的 HTTP worker |

### 1.5 控制口

- 协议：**一行一个 JSON 对象**，双向；`watch` 命令会额外推送 `{"event":"changed",...}`。
- 端口：从 `9765` 往上找第一个空的（`Source/ControlServer.h:46-48`），**只绑 `127.0.0.1`**。
- 多实例安全：发现文件 `instances/<pid>.json`（`Source/ControlServer.h:50-52`）+ 环境变量 **`ERRA_SYNTH_PORT`** 覆盖基础端口（声明 `Source/ControlServer.h:56`，实现 `Source/ControlServer.cpp:217-219`）。
- 9 个命令族（`Source/ControlServer.h:84-96`）：

| TU | 负责的 cmd |
|---|---|
| `ControlServer_Introspect.cpp` | `hello` `help` `info` `ping` |
| `ControlServer_Read.cpp` | `get` `list` `readout` `schema` |
| `ControlServer_Write.cpp` | `set` `setMany` `reset` |
| `ControlServer_Mod.cpp` | `mod` 族：`list` `connect` `disconnect` `destinations` `sources` `set` |
| `ControlServer_Preset.cpp` | `preset` 族：`list` `load` `save` `scan`，以及 `import` |
| `ControlServer_Analyze.cpp` | `analyze` / `render` 的**拒绝 guard** |
| `ControlServer_Library.cpp` | `library` 族 |
| `ControlServer_Generate.cpp` | `generate` `settings` |
| `ControlServer_Note.cpp` | `note` 族 + `watch` |

★★ **每个 handler 返回空串 = "不是我的" ⇒ 路由顺序就是语义。** 两处顺序是 load-bearing，动之前先读 `ControlServer.cpp`：

1. **`preset` 分支必须在 analyze 拒绝 guard 之前** —— 否则 `preset action=scan` 被 guard 吃掉。
2. **guard 必须在 library 之前** —— `analyze` 的真实现被 `#if 0` 停在 guard 内部；顺序一翻，死代码活过来 ⇒ 渲染跑在消息线程 ⇒ **冻 UI**。

---

## 2. ★ 加功能改哪里（本文件存在的理由）

### 2.1 总表

| 你想加 | 改几处 | 层数 | 成本 |
|---|---|---|---|
| 一个 **AI 工具** | `ui/AiPage.h` 1 处（`tool(...)`） | 1 | 🟢 最便宜 |
| 调整布局 / 分组 | `ui/PanelLayouts.h` 1 处 | 1 | 🟢 |
| 一个 **OSC 声源列** | `ui/PanelLayouts.h` 加 `ColumnSpec` **+** `ui/ErraSynthEditor.cpp` `claim` ＝ **2 处**（前提：参数已存在） | 2 | 🟡 |
| 一个 **FX 效果**（引擎里已有） | `ui/FxPedals.h` `pedalSpecs()` 加一行（claim 自动） | 1–2 | 🟡 但要先过 §3.1 的 10 上限 |
| 一个 **FX 效果**（引擎里没有） | 上一条 **+** 写 DSP 补丁（碰 `D:/vital`） | 4 | 🔴 **跨 vital 的项目** |
| 一个**调制源 / 调制目标** | 引擎侧（vital） | 3–4 | 🔴 |

### 2.2 拓展面 A：效果链 —— `PedalSpec`

- 结构体：`Source/ui/FxPedals.h:80-89`
- 注册表：`Source/ui/FxPedals.h:91-116`（10 个 pedal）
- 自动认领：`Source/ui/FxPedals.h` `claimedParams()` —— 遍历 `pedalSpecs()`，交出每个 layout 的参数名 + **每个 pedal 的 `spec.mix`**（face 那条 mix 条；layout 里**故意不列**它，见 `PanelLayouts.h` effects 段头）+ `<prefix>on`
- 编辑器消费：`Source/ui/ErraSynthEditor.cpp:1819-1820`
- 链序编码**镜像**：`Source/ui/FxPedals.h:49-60` `encodeChainOrder` / `Source/ui/FxPedals.h:62-78` `decodeChainOrder`
  ★ `Source/ui/FxPedals.h:33-35` 原话：必须与 `vital::utils::encodeOrderToFloat` **"agree to the bit"**。

**加一个 pedal 的最小改动**（假设引擎里已有 `bitcrush_*`）：

```cpp
// Source/ui/FxPedals.h，pedalSpecs() 的列表里加一行
{ "CRSH", "bitcrush", "bitcrush_", kAccentDistort, bitcrushLayout, false,
  { "bitcrush_depth", "bitcrush_rate", "bitcrush_mix", "bitcrush_drive" } },
// 再写一个 bitcrushLayout()，仿 :452 distortionLayout()
```

⚠️ **先读 §3.1** —— 10 个已经满了。

### 2.3 拓展面 B：OSC 列车 —— `ColumnSpec`

- 结构体：`Source/ui/PanelLayouts.h:103-124`；次级行 `SecondarySpec` `Source/ui/PanelLayouts.h:89-101`；分组 `GroupSpec` `Source/ui/PanelLayouts.h:26-31`
- 四个列构造器：`oscColumn` `Source/ui/PanelLayouts.h:126-147` / `sampleColumn` `Source/ui/PanelLayouts.h:149-158` / `filterPairColumn` `Source/ui/PanelLayouts.h:168-188` / `filterFxColumn` `Source/ui/PanelLayouts.h:190-204`
- **列顺序真源**：`sourceColumns()` `Source/ui/PanelLayouts.h:210-213`
- 列宽：`sourceColumnWidths()` `Source/ui/PanelLayouts.h:221-224`，六列合计 **1054px**（设计尺寸；缩放由 `ModuleTrain.h` 处理）

**加一个列的最小改动（2 处，前提：参数已存在）**：

1. `PanelLayouts.h` —— 写一个 `noiseColumn()`，加进 `sourceColumns()` 和 `sourceColumnWidths()`
2. `Source/ui/ErraSynthEditor.cpp` `buildPages()`（`Source/ui/ErraSynthEditor.cpp:1719`）里 **`claim` 它** —— 不 claim 就**整列掉进 MORE**

★ **命名陷阱**（`Source/ui/PanelLayouts.h:129-134` 原文）：列里的参数名**不带前缀**，`ModuleColumn::buildRows` 会盖前缀。自己带前缀 ⇒ 变成 `osc_1_osc_1_transpose` ⇒ 匹配不到 ⇒ **一个空列（有图、有 chip、没旋钮）**。

### 2.4 拓展面 C：AI 工具 —— `tool(...)`

- 声明 helper：`Source/ui/AiPage.h:631-641`
- 工具声明都在 `buildTools()`（`Source/ui/AiPage.h:643`）里的一个 `Json::array`（`Source/ui/AiPage.h:645`）中
- 现有 19 个工具（第一个在 `Source/ui/AiPage.h:646`）：`list` `get` `set` `set_many` `reset` `mod_list` `mod_connect` `mod_disconnect` `note_on` `note_off` `sound_off` `preset` `preset_list` `preset_load` `library_list` `library_wavetables` `library_wavetable_load` `library_preset_read` `generate_sample`
- 工具调用走 `ControlServer::dispatchLocal()`（`Source/ControlServer.h:40-44`）—— **与外部客户端同一条路**（钳位、可闻性守卫、参数表都过），而且不开 socket。
- ⚠️ `generate_sample` 是唯一**不走** `dispatchLocal` 的：它走 `askToGenerate()` 的**同意闸门**（见 §5 `consent gate`）。

**加一个工具 ≈ 在 `Source/ui/AiPage.h:645` 起的数组里加一条 `tool(...)`。** 🟢 全局最便宜。

### 2.5 ★ MORE 兜底：为什么"漏功能"很难发生

`Source/ui/ErraSynthEditor.cpp:1719-1728`：

```cpp
std::set<std::string> claimed;
auto claim = [&claimed] (const osui::Layout& layout) { /* claimed.insert(name) */ };
```

`Source/ui/ErraSynthEditor.cpp:1852-1864`：

```cpp
for (const auto& kv : proc_.engine().getControls())
    if (claimed.count (kv.first) == 0)
        leftover.push_back (kv.first);

if (! leftover.empty())
{
    osui::Layout more;
    more.push_back ({ "MORE", leftover, 0 });
    settingsPanel_->page().addPanel ("MORE", more, osui::kAccentVoice);
}
```

⇒ **这是"默认可见"设计：漏掉一个功能必须主动做一件事（把它从 claimed 里排除），而不是忘记做一件事。**

★ 推论：**拆模块不会让 MORE 变小。** MORE 是**布局工作**，不是架构工作 —— 两条线分开推。

---

## 3. ★ 硬上限（撞了要换编码，不是改数字）

### 3.1 效果链 10 个已满 —— 加第 11 个要换编码

- `Source/SerumTables.h:893` → `constexpr int kNumVitalEffects = 10;`
- `Source/SerumTables.h:1379` → `{ "effect_chain_order", 0.0f, 3628799.0f, 0.0f },`（`3628799 = 10! - 1`）
- 解释性注释：`Source/SerumTables.h:1373-1377`

原文要点：

- 它是 **Lehmer code**。
- **`10! - 1 = 3,628,799` 刚好用满 float 的 24 位尾数；`11! - 1 = 39,916,799` 装不下** ⇒ 精度丢失 ⇒ 链序**静默变成另一个排列**。
- 它**不是"把上限改大"**，而是**换编码** —— 见 vital `load_save.cpp` 里 9 → 10 的那次迁移。
- **重构解决不了这个。** 跨 4 层：编码器在 vital（`D:/vital`）、镜像在 `FxPedals.h`（必须 bit 一致）、边界在 `SerumTables.h`、迁移在 vital `load_save.cpp`。

⇒ 加新效果前先问：**是"显示重排"还是"引擎加槽"？** 前者 1 天；后者是跨 vital 的项目。详见 §6 ADR-0001。

### 3.2 参数表 ≠ 控件表（"幽灵参数"）

> ⚠ **下表是 0.4.0 那天的基数。** S4.1/S4.2 的 64 个用户模块槽、`eq_mix`
> 和 2026-10-20 的 `mpe_bend_range` 之后，权威数字是
> **`scripts/_acceptance.py` 里的 `WANT_CONTROLS` / `WANT_ENGINE_PARAMS`**
> （目前 852 / 874）。下面的 808/786 只用来看*差值*（22 个幽灵参数），
> 数量本身别再用。

| 数字 | 来源 | 含义 |
|---|---|---|
| **808** | 运行期 `vital::Parameters::getNumParameters()`（`Source/ControlServer_Introspect.cpp:52`） | 引擎参数表大小 |
| **786** | 运行期活控件 map 大小（`Source/ControlServer_Introspect.cpp:51`） | 真能读写的控件数 |
| 807 / 785 | `tools/param_coverage.py:30-31` 文档里写的 | ⚠️ **各比上面少 1，不要引用这两个数** |
| 772 | 注册进宿主（VST3 参数） | 又少一批 |

- **22 个名字在表里但永远不存在**。完整说明在 `Source/ui/PanelLayouts.h:243-262`：其中 3 个是滤波器路由（`filter_fx_filter_input` + 12 个 legacy `filter_N_oscM_input` / `filter_N_sample_input`，只有 `load_save.cpp` 迁移旧文件时还读）。
- ⚠️ **在 layout 里点名一个幽灵参数 = 静默少一格**（组是空的，面板只是看起来变穷，**不报错**）。
- ⚠️ **离线工具抓不到**，因为它解析的是表，而表里有。
- ✅ 唯一可靠的检查：`tools/param_coverage.py --live`（**插件必须开着**）。
- ⚠️ 工具自述**离线虚高 ~20**（`tools/param_coverage.py:29-38`）：它报的 "DRAWN IN MORE" 里大部分是幽灵参数。

### 3.3 调制矩阵上限

`vital::kMaxModulationConnections = 64` —— 定义在 `D:/vital/src/common/synth_constants.h:37`（**仓库外**），本仓引用点 `Source/ControlServer_Mod.cpp:108`、`Source/PluginProcessor.cpp:297`、`Source/ui/ErraSynthEditor.cpp:537`。超了要**干净拒绝**（`mod` 回复里报 `max`），不要静默丢弃。

### 3.4 路由只有两条

- 路由 = `osc_1_destination` / `osc_2_destination` / `osc_3_destination` + `sample_destination`。**没有第三条路由。**
- 效果槽扩容只能**末尾追加**：效果枚举顺序就是存档格式（`patches/vital-errasynth.patch:114` 原话 "Appended, never inserted"）。

---

## 4. 验收三件套（每改完必跑）

### 4.1 一条命令

```
# 工作区根
C:/Users/weixi/.workbuddy/binaries/python/envs/default/Scripts/python.exe _acceptance.py
# 期望末行：ACCEPTANCE: PASS (3/3)
```

约 **13 秒**（含拉起一次插件实例）。开关：`--skip-fxp`（跳过检2、不额外占实例）、`--json`（机器可读）、`--exe <路径>`（换被测二进制）。

### 4.2 三个数字（定义见 `_acceptance.py:13-15`，期望值见 `_acceptance.py:51-56`）

| 检 | 判据 | 期望 |
|---|---|---|
| 1 引擎完整性 | `hello.controls` / `hello.engineParams` | **786 / 808** |
| 2 预设往返 | `_fxp_save_test.py` 的 `RESULT:` | **PASS（22/22）** |
| 3 构建洁净 | `_build.txt` | 末行含 `exit=0` **且** 全文 0 个 `error C` / `error LNK` **且** 出现过 `Linking` |

★ **为什么 786 是最关键的一项**（`_acceptance.py:17-25` 有全文）：曾经出现过"**编译链接全过、零警告，但运行期控件数从 786 悄悄掉到 684**"的静默退化 —— `synthesis/synth_engine/sound_engine.{h,cpp}` 被误当死代码排除出构建，`SoundEngine` 拿不到可用的 `process(int)` 入口，`osc_*` / `sample_*` / `sub_*` 全族 **102 个控件从未被创建**，而构建日志一切正常。

⇒ **构建成功 ≠ 功能完整。** 786/808 任一不符，立刻回滚这一步。

### 4.3 构建与装机

```
# 构建：必须用 PowerShell 工具跑 + run_in_background=true，然后读 _build.txt
<工作区>/_build.ps1
# 判据：tail -1 _build.txt 是 exit=0（PowerShell 自身的 exit 0 不可信）

# 装机：必须在仓库根跑
cd <仓库> && bash sync-build.sh
```

- 构建树 `C:/osb`：`_build.ps1:20` → `ninja -j8 -C C:\osb ErraSynth_All`
- ⚠️ `_build.ps1:16` **构建期会 `Get-Process ErraSynth | Stop-Process -Force`** —— 会杀掉你正在测的实例
- 装机 3 处（`sync-build.sh:21-26`）：`D:/errasynth`、`D:/Plugins/Erraticer/ErraSynth`（扁平布局）、`%LOCALAPPDATA%/Programs/Common/VST3/ErraSynth.vst3/...`（bundle 形式）
- ★ **装机后的二进制才是可信对象**，`C:/osb` 里的不算
- 回滚参照：`<仓库>/_refactor_baseline/`（含 T1–T4 每步的 `.exe` 与 `CMakeLists` 快照）

---

## 5. 术语表（这些词在代码注释里当**引导词**用）

| 词 | 含义 |
|---|---|
| **幽灵参数** | 在参数表里、但引擎从未创建的名字（22 个）。点名它 = 静默空格。见 §3.2 |
| **MORE** | 兜底组：没被任何布局认领的参数全落这里。见 §2.5 |
| **claim** | 把一个 layout 的参数名标记为"已被认领"，从而不进 MORE |
| **published rect** | 控件自报给宿主的矩形。⚠️ 点击坐标有两套系：`dt.click_rect` 吃**屏幕坐标**，页面局部坐标要 **+frame 原点** |
| **fold gate** | AI 页顶部两行连接设置栏的折叠状态。存 `UiSettings::aiSettingsOpen`（**默认 ON**，`load()` 必须 `hasProperty` 守卫） |
| **consent gate** | `generate_sample` 的同意闸门（`genPending_` + `WaitableEvent`；worker 阻塞等用户点 GENERATE / USE SYNTH，拒绝回 `{"declined":true}` 让模型改用合成） |

---

## 6. ADR-0001：`effect_chain_order` 为什么不能简单加第 11 个效果

**状态**：Accepted（2026-09-29）
**背景**：`effect_chain_order` 是唯一的链序参数，编码方式是 Lehmer code。
**决策**：**保持 10 个。** 要加第 11 个，必须**换编码**（例如把链序拆成两个参数、或改用整数串），而不是把边界从 `3628799.0f` 改大。
**理由**：`10! - 1` 刚好用满 float 的 24 位尾数，`11! - 1` 超出 ⇒ 精度丢失 ⇒ 链序会**静默变成另一个排列**（不会报错，只是音色不对）。
**后果**：加第 11 个效果是**跨 4 层**的项目（vital 编码器 + `FxPedals.h` 镜像 + `SerumTables.h` 边界 + vital `load_save.cpp` 迁移），并且需要一次存档格式迁移。**不要把这件事当成重构任务。**

---

## 7. 地雷

| # | 地雷 | 后果 | 防法 |
|---|---|---|---|
| 1 | `synthesis/synth_engine/sound_engine.{h,cpp}` 被当死代码排除 | 编译链接全过、零警告，live controls 掉到 684 | 跑检1（`_acceptance.py`） |
| 2 | 在 layout 里点名幽灵参数 | 静默空格，离线工具抓不到 | `tools/param_coverage.py --live` |
| 3 | 改了 `D:/vital` 但没同步补丁 | `scripts/setup-vital.sh --check` 失败，恢复路径彻底断 | 改完跑 `scripts/regen-vital-patch.sh` |
| 4 | 动补丁里 25 处 `OpenSynth fork patch` 标记串 | 与 `D:/vital` 不匹配，重放失败 | 不要动；要改就重生成 |
| 5 | 重排 `dispatch()` 的命令族顺序 | `preset scan` 被 guard 吃掉 / 渲染跑消息线程冻 UI | 见 §1.5 |
| 6 | 列里的参数名自带前缀 | 整列空壳（有图有 chip 没旋钮） | 见 §2.3 |
| 7 | 装机前没 taskkill | Standalone exe 覆盖失败（被跳过并告警） | `sync-build.sh` 已内含 taskkill |
| 8 | 装机后又去测 `C:/osb` 的产物 | 测的是旧二进制 | 只测装机路径下的 |

---

## 8. 已知未决 / 需要有人收的尾巴

1. **807/785 与 808/786 的 1 差**：`tools/param_coverage.py:30-31` 的文档写 807/785，运行期 `hello` 报 808/786。**权威取 `hello`**（`_acceptance.py:52-53` 校验的就是它）。差值来源未查（怀疑解析器少算 1，或 `getNumParameters()` 多算 1）。
2. **旧名残留 9 处 / 3 文件**：`tools/README.md`(2)、`scripts/regen-vital-patch.sh`(6)、`scripts/setup-vital.sh`(1)。
3. **`help` 里 `list` 的文案陈旧**：实测字段是 `min` / `max` / `default` / `value` / `display` / `units` / `labels` / `description`，且 595 个 control 没有 `units`。
4. **`src/interface/**` 的 203 个界面文件在 `OFF` 分支下仍被编译但不绘制**（`CMakeLists.txt:62-73` 的 5 个 unity TU）。★ 更正：旧记"9 个死代码文件"把**补丁碰的文件数**当成了目录规模。删它要动 CMake + 可能掉 `BinaryData` 符号，且 `ON` 分支会用到 ⇒ **不要删**。
5. **两个超标的头**：`Source/ui/Visualisers.h`（3268 行）与 `Source/ui/AiPage.h`（1678 行）各混多种职责（详见工作区里的拆分评估报告）。
