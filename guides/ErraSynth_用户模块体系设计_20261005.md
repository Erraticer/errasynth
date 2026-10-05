# ErraSynth 用户模块（wasm DSP）体系设计 · 2026-10-05

> 阶段 A（设计定案）。**本轮零代码改动**。
> 目标：给 wasm 用户模块定一套「**存放位置 + 发现方式 + 存档方式**」，
> 让模块像预置/波表一样是**持久内容**，而不是每次都要用文件选择器手挑的临时对象。
>
> 本文所有 `文件:行` 均为 2026-10-05 在 main（`8670c96`，工作区干净）实测。

---

## 0. 结论先行

| 问题 | 答案 |
|---|---|
| 现在有 wasm 目录吗 | **没有**。`erraSynthContentDir()` 只建 `{Presets, Wavetables, Skins}`（`PluginProcessor.cpp:776`） |
| 模块能存住吗 | **不能**。`getStateInformation()` 只写引擎状态（`PluginProcessor.cpp:1642`），DAW 工程里存了、重开就没了 |
| 能扫目录列出模块吗 | **不能**。`Source/usermod/` 全目录无任何 `findChildFiles`；加载只有裸文件选择器（`UserModulesPage.h:328`） |
| 用户手上有 .wasm 吗 | **0 个**。Documents/Desktop 全盘搜为空；PoC 产物都在 `D:/errasynth-ws/_faust_wasm_poc/out/` |
| 定案目录 | **`Documents\ErraSynth\Modules\`**（与 `Presets/Wavetables/Skins/Generated` 同级） |
| 分几阶段 | A 设计（本文） → **C 最小闭环**（存住+扫出来+重启自己回来） → B 全量（factory/仓库 UI/Faust 落点） |

---

## 1. 现状实测（12 项能力盘点）

| # | 能力 | 现状 | 证据 |
|---|---|---|---|
| 1 | 目录约定 | ❌ 无 | `PluginProcessor.cpp:776` 只建三个子目录 |
| 2 | `Documents\ErraSynth\` 实况 | 只有 `Generated / Presets / Skins / Wavetables` | 2026-10-05 `ls` 实测 |
| 3 | 路径解析函数 | 无 `erraSynthModulesDir()` | `PluginProcessor.h:267` 附近只有 Presets/Wavetables/Skins |
| 4 | 加载入口 | 裸 `FileChooser`，起始 `userHomeDirectory` | `UserModulesPage.h:328-331` |
| 5 | 目录扫描 | ❌ 无 | `Source/usermod/` 全目录 grep `findChildFiles` = 0 命中 |
| 6 | 路径持久化 | ❌ 无 | `getStateInformation():1632-1647` 单段写 |
| 7 | 参数持久化 | ❌ 无 | 同上；`WasmModuleChain` / `UserModuleHost` 无任何序列化 |
| 8 | **host 记来源路径** | ❌ **不记** | `user_module_host.cpp:281` `loadFromFile` 读完字节即丢，无成员保存 |
| 9 | JSON 库能力 | ⚠️ **只有 parse，没有 writer** | `mini_json.h`（231 行），唯一入口 `minijson::parse`（`:219`） |
| 10 | 模块上限 | 8 | `wasm_module_chain.h:47` `kMaxModules` |
| 11 | 增删机制 | 完整（淡入淡出、无锁队列、GC） | `wasm_module_chain.h:74-91` 已验收（20 项检查） |
| 12 | MODULES tab | ✅ 已挂 | `ErraSynthEditor.cpp:1982-1983` |

**一句话**：运行时（加载/跑/增删/防爆音）是**完成品**，缺的全部是**内容管理层**——放哪儿、怎么找、怎么存。

---

## 2. 命名决定：`Modules`

| 候选 | 判断 |
|---|---|
| `Modules` | ✅ **选定**。与 `Presets/Wavetables/Skins/Generated` 同为短词；与顶层 tab 名 `MODULES` 一致 |
| `UserModules` | ❌ 过长；且 B 阶段可能放 factory 模块，"User" 会变错 |
| `WasmModules` | ❌ 暴露实现；用户不该知道 wasm |
| `Extensions` / `Plugins` | ❌ 与 DAW 语境冲突 |

⚠️ **必须避开的撞名**：`Source/ui/ModuleTrain.h` 是 **OSC 页的振荡器模块列车**（`ModuleTrainPage`，`ErraSynthEditor.cpp:1796`），与 wasm 模块**完全无关**。代码里一律走 `erraSynthModulesDir()` 函数，不硬编码字符串，杜绝歧义。

---

## 3. 目录布局

```
Documents\ErraSynth\                 ← erraSynthContentDir()
├── Presets\                         （已有）
├── Wavetables\                      （已有）
├── Skins\                           （已有）
├── Generated\                       （已有，惰性创建）
└── Modules\                         ← 本设计新增（用户可写）
    ├── auto_wah.wasm
    ├── auto_wah.json                ← 必须同名、同目录（Faust 成对产出）
    ├── saturator.wasm
    ├── saturator.json
    └── ...
```

**四条硬规则**

1. **一模块 = 一对文件**：`X.wasm` + `X.json`，同目录同名。JSON 不是可选的——缺了它不知道 DSP 状态区多大，内存布局无法安全规划（`UserModulesPage.h:341-349` 已是这个判断，`user_module_host.h:104-106` 也是 fail-loud 不猜）。
2. **扫描只认成对的**：`X.wasm` 存在但 `X.json` 缺失 ⇒ 不列入可用模块，UI 上标 `incomplete`。
3. **第一版不设子目录**：扁平存放。B 阶段再议分类（按作者/按类别）。
4. **目录由 `erraSynthContentDir()` 一次建全**：加进那个 `for (const char* sub : {...})` 列表即可（`PluginProcessor.cpp:776`）。

---

## 4. factory 与 user 的分区（B 阶段议题，此处定方向）

- **C 阶段：只做 user 目录，不含 factory 模块。**
- B 阶段 factory 落点二选一：

| 方案 | 做法 | 优 | 劣 |
|---|---|---|---|
| **B1（推荐）** | factory 模块随安装包发到 `<install>/Modules/` | 不膨胀二进制；可随版本覆盖；模块许可可独立声明（GPL 下友好）；不污染用户内容区 | 需在装机脚本里加一份拷贝；用户需知晓路径 |
| B2 | 编进 `BinaryData` | 与 vital factory preset 一致 | wasm 是**可执行内容**，进二进制带来体积 + 许可 + 更新三重负担 |

- **冲突规则（无论 B1/B2）**：user 目录同名模块**覆盖** factory ⇒ 用户可替换内置模块。UI 上标 `factory` / `user` / `overridden`。

---

## 5. 存档设计（本设计的核心难点）

### 5.1 为什么必须做

`getStateInformation()` 现在**只写引擎状态**：

```cpp
// PluginProcessor.cpp:1641-1642
juce::MemoryOutputStream stream (destData, false);
stream.writeString (vital->stateToString());     // ← 就这一句
```

⇒ 用户在 DAW 工程里挂好模块、调好参数、保存、重开 —— **模块全丢**。
这是 "bench（工作台）" 与 "product（产品）" 的分水岭。

### 5.2 存什么 / 不存什么

| 项 | 存 | 理由 |
|---|---|---|
| 模块**绝对路径** | ✅ | 工程可重现；不复制 wasm 字节（工程不膨胀、不涉再分发） |
| 模块**顺序** | ✅ | 链内顺序影响声音 |
| 参数值 | ✅ 按 **`address`**（`/user_fx/drive`） | ⚠️ **绝不能按 `index`** —— `index` 是 DSP 结构体的**内存字节偏移**，跨编译会变（`user_module_host.h:15` 明确记载），按它存档等于存了一个会失效的数 |
| wasm 字节 | ❌ | 体积 + GPL 分发语义；存路径即可 |
| 采样率 / 块大小 | ❌ | 运行期由 `prepare()` 决定，换机器/换采样率应自适应 |
| 参数 label / min / max | ❌ | 从 `.json` 重新解析得到，冗余存储会不一致 |

### 5.3 格式与向后兼容（关键）

JUCE 的 `MemoryOutputStream::writeString` **自带长度前缀** ⇒ 在其后追加第二段是安全的。

```cpp
// 改法（getStateInformation）
stream.writeString (vital->stateToString());   // 段1：原样，逐字节不变
stream.writeString (erraModulesJson());        // 段2：新增

// 改法（setStateInformation）—— 由 readEntireStreamAsString() 改为：
const juce::String vitalState = stream.readString();   // 段1
const juce::String modulesJson = stream.readString();  // 段2（老文件读到空串）
```

**兼容性矩阵**

| 文件 | 段1 | 段2 | 行为 |
|---|---|---|---|
| 老工程（本次改动前保存） | 有 | 空串 | 与改动前**完全一致** ✅ |
| 新工程 | 有 | JSON | 重建模块链 |
| 新工程 → 老版本打开 | 有 | 被老版本 `readEntireStreamAsString()` 一并吞掉 | ⚠️ 老版本可能报错。**不承诺向上兼容**（老版本没有模块概念，吞掉即丢模块，但引擎状态仍在） |

**JSON（结构固定、字段极少，手拼即可——`mini_json.h` 没有 writer）**

```json
{
  "version": 1,
  "modules": [
    {
      "path": "C:/Users/weixi/Documents/ErraSynth/Modules/auto_wah.wasm",
      "name": "auto_wah",
      "params": { "/user_fx/drive": 0.5, "/user_fx/wah": 0.3 }
    }
  ]
}
```

- 生成：手写字符串拼接（路径需转义 `\` 与 `"`；Windows 路径统一写 `/`），实现约 40 行，放在 `PluginProcessor.cpp` 的匿名 namespace 或新文件。
- 解析：`minijson::parse`（`mini_json.h:219`）已够用。

### 5.4 加载语义（三条硬规则）

1. **文件缺失不阻塞**：路径不存在 ⇒ 跳过该模块 + 记一条 warning，其余照常加载，**工程依然能开**。用户换机器/删文件不该导致工程打不开。
2. **顺序保持**：按数组顺序 `chain->addModule(host, -1)` 依次追加。
3. **时机**：必须在 `userChain` 存在之后。`setStateInformation` 已在 `vital->pauseProcessing(true)` 区间内（`PluginProcessor.cpp:1657-1661`），暂停期间建链是安全的，但**先判 `getUserModuleChain() != nullptr`**（`PluginProcessor.h:252`），否则丢弃模块段并记一条 warning。

### 5.5 `.fxp` / `.vital` 预设不含模块（需在 UI 说明）

| 载体 | 是否含模块 | 原因 |
|---|---|---|
| **DAW 工程 state** | ✅ 含 | 我们改的就是这条路径 |
| `.vital` 用户预设 | ❌ 不含 | 走 `vital->stateToString()`（引擎层 JSON），塞自定义键会污染并被 vital 解析器拒 |
| `.fxp` 导出 | ❌ 不含 | `FxpExporter.h`，fxp 规范里没有 wasm 的位置 |

⇒ UI 上要有一行提示，否则用户会以为"导出预设"丢了模块。

---

## 6. 接口点清单（改哪里、改多大）

| # | 文件:行 | 改动 | 阶段 |
|---|---|---|---|
| 1 | `PluginProcessor.cpp:776` | 目录清单加 `"Modules"` | C |
| 2 | `PluginProcessor.h:267` + `.cpp:762` | 新增 `erraSynthModulesDir()`（照 `erraSynthPresetsDir()` 写法） | C |
| 3 | `user_module_host.h/.cpp` | 加 `setSourcePath/getSourcePath` | C |
| 4 | `PluginProcessor.cpp:1632` | `getStateInformation` 追加段2 | C |
| 5 | `PluginProcessor.cpp:1649` | `setStateInformation` 改 `readString()`×2 + 重建链 | C |
| 6 | `UserModulesPage.h:328` | chooser 起始目录改 `erraSynthModulesDir()` | C |
| 7 | `UserModulesPage.h:377` | 加 `REFRESH` 按钮 + 扫到的可用模块列表 | C |
| 8 | `CMakeLists.txt:81` | ⚠️ **若新增 .cpp 必须登记**（源文件是**显式列举**，非 GLOB） | C |
| 9 | `pack-release.sh` + 装机脚本 | factory 模块拷贝（B1 方案） | B |
| 10 | `UserModulesPage.h` | 仓库 UI（可用/已加载/顺序调整/missing） | B |

⚠️ **第 8 条是成本地雷**：`CMakeLists.txt:81-82` 显式列出 `user_module_host.cpp` / `wasm_module_chain.cpp`。**任何新 .cpp 不登记就不进构建**（与 `resources/*` 的 GLOB 行为不同，别混淆）。

---

## 7. 三阶段拆分

### 阶段 A —— 设计定案（本文档）
**零代码改动。**

### 阶段 C —— 最小闭环 ✅ **已完成（`ca414d2`，2026-10-05）**
**目标：模块能存住、能扫出来、重启后自己回来。**

1. `erraSynthContentDir()` 加 `"Modules"`；新增 `erraSynthModulesDir()`
2. `UserModuleHost` 加来源路径记录（§6 第 3 条）
3. `getStateInformation` / `setStateInformation` 加第二段（手拼 JSON + `minijson::parse`）
4. `UserModulesPage`：
   - 启动扫 `erraSynthModulesDir()`，列出可用模块（`incomplete` 的标出来）
   - `LOAD .WASM` 起始目录改 `erraSynthModulesDir()`
   - 加 `REFRESH`
5. **验收标准**：装 1 个模块 → 存工程 → 重启 → **模块自动回来、参数还在、位置正确**

**C 不做**：factory 模块、导入/导出、子目录分类、顺序拖拽

#### 实测记录（2026-10-05，`C:/osb`，`ERRA_SYNTH_OFFICIAL_UI=OFF`）

改动：5 文件 / +378 −48（`PluginProcessor.{h,cpp}`、`usermod/user_module_host.{h,cpp}`、`ui/UserModulesPage.h`）。
构建：`exit=0`，`error C` 0，`error LNK` 0，**`warning C` 0**。

| # | 验的东西 | 手段 | 结果 |
|---|---|---|---|
| 1 | 目录自动创建 | 把 `Modules` 改名后启动，看是否重建 | ✅ `exists=False` → `exists=True entries=[]` |
| 2 | 扫描 | `From Modules folder (N)` | ✅ 目录里 3 个 `.wasm` ⇒ 显示 **(3)** |
| 3 | 加载 + 进链 | 真鼠标点下拉选 `auto_wah` | ✅ `active=1 owned=1 queue=0 \| chain=[0]`，卡片 `auto_wah #0 · 5 params`（bypass/depth/level/q/rate） |
| 4 | **存档往返** | `WM_CLOSE` 正常关 → 重启 | ✅ **重启后自动回来**，`owned=1`，5 个参数名与数量正确 |
| 5 | 向后兼容 | 用改动**前**（11:22）写的 settings 配新 exe | ✅ 正常打开，不崩 |

> ⚠️ **验收踩过的三个坑（下次直接照做）**
> 1. **必须 `WM_CLOSE`，不能 `terminate()`**。`TerminateProcess` 不跑析构 ⇒
>    `StandalonePluginHolder::savePluginState()` 永不触发，state 一个字都不写
>    （表现为 settings 里连键都没有）。
> 2. **standalone 的 state 存在 `ErraSynth.settings` 的 `filterState` 键里**
>    （`juce_StandaloneFilterWindow.h:373` `settings->setValue("filterState", …)`；
>    `closeButtonPressed():869` 触发保存）。**别去找 `pluginState` 键** —— 它不存在。
> 3. **别用"文件里搜 base64 片段"当证据**。base64 按 3 字节对齐，而第一段（引擎状态）
>    的长度不是 3 的倍数 ⇒ 第二段的 base64 边界**错位**，`{"version"` 的 base64 原样搜不到。
>    实测 `eyJ2ZXJzaW9uIjox` 在改前/改后文件里都是 0 次 —— **那是判据错，不是功能错**。
>    **端到端跑一遍（存→重启→看图）才是这里唯一靠得住的判据。**

> **容器格式（实测，供将来做注入工具用）**：`filterState` = `"{十进制字节数}." + payload`，
> 其中 payload 是把标准 base64 的 `+` 换成了 `.`（1106 处），无 `=` padding
> （174687 能被 3 整除，本就不需要）。但**这套解码当时没验通**，而端到端往返已经通过，
> 所以没再深究 —— 将来要写注入工具时先从前缀里的字节数去反推。

### 阶段 B —— 全量
1. factory 模块落点定案（B1/B2）+ 版本覆盖规则 + UI 归属标记
2. 模块仓库 UI：可用列表 / 已加载链 / 拖入 / 顺序调整（复用 `ModuleTrain` 的交互语言）
3. missing 模块呈现：灰卡 + "重新定位"（用 §6 第 3 条的 path 记录）
4. Faust 落点：`.dsp` → `Modules\` 的一条命令或文档化外部流程
5. `Source/usermod/` 侧完备性：warnings 上抛到 UI

---

## 8. 风险与回退

| 风险 | 等级 | 处理 |
|---|---|---|
| 改 `getStateInformation` 破坏老 preset | **中** | 段2 为空 ⇒ 与改动前逐字节一致（§5.3 矩阵）。**改动前先备份 `Documents\ErraSynth\Presets\` 与任一测试工程** |
| 工程跨机打开、路径不存在 | 中 | §5.4 规则1：跳过 + warning，不阻塞 |
| `setStateInformation` 建链时机错 | **高** | 仅当 `getUserModuleChain() != nullptr` 才建；否则丢段 + warning（§5.4 规则3） |
| 参数按 index 存 → 换版本参数错乱 | **高** | §5.2 强制按 `address` |
| CMake 新文件漏登记 → 静默不编译 | 中 | §6 第 8 条；新增 .cpp 后 `grep` 确认进入 `build.ninja` |
| 目录名与 OSC 模块列车混淆 | 低 | §2：一律走 `erraSynthModulesDir()` |
| main 上并行有 UI agent 在写 | 低 | 本轮实测工作区干净（`8670c96`）；动手前复查一次 |

---

## 9. 回退方式

全部改动都在 `Source/` 下（非 `D:/vital` 树），**`git checkout -- Source/` 即可整体回退**。
⚠️ 唯一例外：若新增 `.cpp` 并改了 `CMakeLists.txt`，回退时两处要一起回退，否则构建会指向不存在的文件。

---

## 附：与 Vital / Serum 的先例对照

| | Vital | Serum | ErraSynth |
|---|---|---|---|
| 预置目录 | `Documents\Vital\` | `Documents\Xfer\Serum*Presets\` | `Documents\ErraSynth\Presets\` |
| 波表 | `Wavetables\`（工厂） | `Tables\`（外部库，预设存路径） | `Documents\ErraSynth\Wavetables\` |
| **可扩展 DSP 宿主** | ❌ 无 | ❌ 无 | ✅ **独有**（wasm 模块链） |
| 因此目录约定 | ✗ 无先例 | ✗ 无先例 | **本设计自立** |

⇒ 这一层**没有可抄的先例**，因为它本身就是 ErraSynth 的差异点之一。
可借鉴的只有两条手法：① Serum 的"预设存路径、资源在外"（本设计 §5.2 同款思路）；② Vital 的"内容在 Documents、机器状态在 AppData"分工（`PluginProcessor.cpp:757-761` 注释原文）。
