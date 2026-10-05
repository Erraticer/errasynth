# ErraSynth · 空间回收盘点 + Muse 线状态

> 生成时间：2026-10-01 16:5x ｜ 全部数字为**实测**（回收站用 `$I` 记录里的**原始体积**，含目录递归）
> 本轮**未执行任何销毁动作**，等确认。

---

## 0. 先结论

1. **回收站真实占用 14.11 GB / 25,324 项**。其中约 **11.1 GB** 是纯构建残渣 / 系统临时 / 构建日志，可无脑清。
2. **但里面有 3 项不属于本项目**，清空会永久失去：
   - `D:\Program Files (x86)\WeGame` — **1.23 GB**（删于 2026-08-22）
   - `C:\Users\weixi\Documents\ErraSynth\Presets\Serum2\S1 Presets` — **920 MB**（删于 2026-09-26）
   - `…\.workbuddy\binaries\node\workspace\node_modules\ffprobe-static` ×3 — **合计 1.0 GB**（删于 2026-09-26）
3. **磁盘并不紧张**：`C:` 265 GB free / 952 GB ｜ `D:` 719 GB free / 3.7 TB。
   全部可回收项加起来 ≈ **16.2 GB**，占 C 盘 **1.7%** —— 值得做，但不是救火。
4. **Muse 未合入、未构建出可装机产物**：4 个提交待合，预演冲突 2 个文件；调试构建树编到静态库就停了，三件套为空。

---

## 1. 回收站真实占用（按原路径分类）

| 类别 | 项数 | 体积 |
|---|---:|---:|
| 构建树残留（`\osb*`） | 4,151 | **8,981.6 MB** |
| 其他（含非本项目数据） | 2,002 | **3,338.4 MB** |
| serum-synth 日志 / 遗留 | 1,921 | 1,111.3 MB |
| 系统临时文件（`AppData\Local\Temp`） | 16,766 | 610.5 MB |
| 工作区 / vital 残留 | 482 | 278.5 MB |
| 旧装机备份 | 2 | 131.3 MB |
| （无法解析） | 7 | — |
| **合计** | **25,324** | **14.11 GB** |

### 单条 top 10（含删除时间）

| 体积 | 删除时间 | 原路径 |
|---:|---|---|
| 1,701.7 MB | 2026-10-01 13:32 | `C:\osb_uv` ← 本次清理（ui-vendor 旧树） |
| 1,642.3 MB | 2026-10-01 13:38 | `C:\osb_sym` ← 本次清理 |
| 1,500.6 MB | 2026-09-27 22:37 | `C:\osb_sym` ← **更早的一次**，不是本次 |
| 1,256.9 MB | 2026-08-22 11:02 | `D:\Program Files (x86)\WeGame` ⚠️ 非本项目 |
| 920.2 MB | 2026-09-26 22:56 | `C:\Users\weixi\Documents\ErraSynth\Presets\Serum2\S1 Presets` ⚠️ 非本项目 |
| 803.3 MB | 2026-10-01 13:35 | `D:\osb-ws_module-api` ← 本次清理 |
| 446.2 MB | 2026-09-27 22:37 | `C:\osb_sym\...\ErraSynth_SharedCode.lib` |
| 390.8 MB | 2026-10-01 13:35 | `C:\osb_probe` ← 本次清理 |
| 357.2 MB | 2026-09-24 00:31 | `…\serum-synth\vital-src`（旧副本，现行版本仍在） |
| 335.2 MB ×3 | 2026-09-26 | `…\node\workspace\node_modules\ffprobe-static` ⚠️ 非本项目 |

> **注**：`weixi\.workbuddy\binaries\node\workspace\node_modules\ffprobe-static` 被删了 **3 次**，说明当年反复重装过。若现在还有脚本依赖 ffprobe（视频探测），要重装 node 包。

### 已核实：回收站里**没有**文档/照片/视频类珍贵文件
按扩展名分类扫描 25,324 项 ⇒ 「文档类 / 媒体类」命中 **0 项**。
唯一例外是非项目类的 `Videos\2026-09-26 10-02-27.mp4`（5.9 MB），已归入「其他」。

---

## 2. 磁盘上还没删的遗留（≈ 535 MB）

| 路径 | 体积 | 判定 |
|---|---:|---|
| `serum-synth/vst3sdk/` | **498 MB** | **零引用** —— `CMakeLists.txt`、`build.ninja`、任何 `*.cmake/*.py/*.sh/*.ps1` 都不提它。JUCE 自带 VST3 支持，这份 vendored SDK 是死重量 |
| `serum-synth/dist/` | 13 MB | 改名前的产物：`OpenSynth.exe` + `OpenSynth.vst3/`（09-24） |
| `serum-synth/backup_20260924_harness/` | 13 MB | 09-24 源码快照（`PluginEditor.cpp.labels_before_resized_fix_*`、`with_harness_*` + 2 份旧 VST3 bundle） |
| `serum-synth/serum2vital/` | 11 MB | **自带 `.git` 的独立仓库**（Serum→vital 转换器）。⚠️ 删前要单独确认 |
| `serum-synth/backup_gui_20260924/` | 52 KB | 09-24 源码快照 |
| `serum-synth/backup_ui_20260924/` | 16 KB | 09-24 源码快照 |

### 另外一块可回收：Muse 的调试构建树
`D:\errasynth-ws\agent-preset\_ws\` = **1.6 GB**（含 `_cmake_probe` 的 Debug 全量 lib + 190 obj）。已被 `.gitignore:38 _ws/` 排除，属纯派生数据，可随时重编。**是否保留取决于 Muse 是否马上收尾。**

---

## 3. Muse 线（`ws/agent-preset`）状态

### 3.1 合入：未合，4 个提交，预演冲突 2 个文件

| 项 | 值 |
|---|---|
| HEAD | `0d0b064` — *ai: the knowledge the model reads, as documents it can ask for* |
| 工作区 | **干净**（先前那 10 项未提交已在 13:26 全部提交为 `0d0b064`） |
| 分叉点 | `835ee89`（*gitignore: keep patch backups out of the tree*） |
| 落后 / 领先 | main 自该点起 **35** 个提交；Muse **4** 个 |

待合提交：

| 提交 | 主题 | 规模 |
|---|---|---|
| `d15eb91` | provider layer (BYOK) + P0 | 4 文件 / +1,666 |
| `2fd6855` | streamed replies，错误说人话 | 4 文件 / +894 |
| `945db2d` | undo，一轮一个快照 | 3 文件 / +736 |
| `0d0b064` | agent 知识层（人格 + 领域文档 + 校验器 + `load_skill`） | **16 文件 / +3,405** |

**预演冲突（`git merge-tree`）**：

| 文件 | 类型 | 说明 |
|---|---|---|
| `CMakeLists.txt` | content conflict | 两边在同一位置各插了 ~88 行：Muse 加「Python 生成 agent 文档表 + 校验 gate」，main 侧是 Forge 的 wasmtime 块。区域相邻但不重叠，需手工并集 |
| `WS_NOTE.md` | add/add conflict | 两条线各自维护备注：main 版 **904 行**（WS_E），Muse 版 **498 行**。解法是把两边内容都留（或分段合并） |

> ⚠️ `CMakeLists.txt` 正是之前预警过的**最大冲突热点**，现在应验了。

### 3.2 构建：编到静态库就停了，**没有可装机产物**

| 项 | 值 |
|---|---|
| 是否有独立构建树 | **没有**（`D:/osb-agent-preset` 从未存在） |
| worktree 内探针树 | `D:\errasynth-ws\agent-preset\_ws\_cmake_probe`（被 gitignore） |
| 配置 | **Debug** ｜ `ERRA_SYNTH_OFFICIAL_UI=OFF`（自研 UI） |
| 编译深度 | `build.ninja` 有，**190 个 `.obj`**，全部静态库已出：`ErraSynthEngine.lib` 137 MB、`Filters` 28 MB、`Data` 25 MB、`Dsp` 11 MB、`BinaryData` 1 MB + `ErraSynth_artefacts/Debug/ErraSynth_SharedCode.lib` |
| 最终三件套 | **`Debug/Standalone`、`Debug/VST`、`Debug/VST3/…` 三个目录全空** ⇒ 没有 exe / dll 可装机 |
| 体积 | `_ws` 合计 **1.6 GB** |
| Python 依赖 | configure 时找到 `C:/Users/weixi/AppData/Local/Programs/Python/Python314/python.exe`。Muse 给 CMake 加了**硬依赖**：缺 Python3 直接 `FATAL_ERROR`；并新增两步（`tools/gen_agent_embedded.py` 生成 `AgentKnowledge_embedded.h`、`tools/validate_agent_docs.py` 作为**编译前 gate**） |

Muse 自述（`WS_NOTE.md`）：*「代码完成，离线四层自验 + 本线自建一次性构建树全量编过，**未装机、未跑验收**」* —— 与我实测一致（编过 = 静态库阶段；未装机 = 三件套为空）。

### 3.3 功能进度（自述表）

| 交付物 | 状态 |
|---|---|
| ① `AIProviderLayer`（BYOK，OpenAI 兼容 + Anthropic + Gemini + 自定义 baseURL） | 🟢 提交完成 |
| ② `generate_preset`（文字→预设 JSON） | ⬜ 未开工 |
| ③ `import_wavetable`（音频→波表，MVP 零 API） | ⬜ 未开工 |
| ④ `generate_wavetable`（文生音频→波表） | ⬜ 未开工 |
| ⑤ headless 渲染→分析→自动修正闭环 | ⬜ 未开工 |

体验层：L1 连接层 🟢 ｜ L3 反馈层 🟢（错误翻译 + 流式）｜ L4 可信层（撤销）🟢 ｜ L2 信任层 ⬜ ｜ L5 成果层 ⬜

**结论：Muse 只完成了五分之一（连接与体验层），核心能力（真正生成预设/波表）一个都没开工，且未装机验收。**

Muse 新增的关键文件：`Source/ai/{AIProvider.h, AgentKnowledge.h, AiProviderProtocol.h(71 KB), agent_manifest.json, prompts/system.md, skills/{explanation,howto,reference}/*.md}`、`docs/{AI_AGENT_KNOWLEDGE.md(38 KB), AGENT_DOC_AUTHORING.md, AGENT_PITFALLS.md}`、`tools/{gen_agent_embedded.py, validate_agent_docs.py, verify_agent_docs.py}`。

---

## 4. 待决动作（等你点头）

| 选项 | 动作 | 可回收 | 风险 |
|---|---|---:|---|
| **A1** | **清空整个回收站** | 14.11 GB | ❌ 永久失去 WeGame / S1 Presets / ffprobe-static |
| **A2** | **先把 3 项非项目数据恢复出来，再清空回收站** | ~12.9 GB | 低（推荐） |
| **A3** | **只清构建残渣类**（osb* + serum-synth + Temp + 旧装机备份），留下「其他」 | ~11.1 GB | 低；但需要在回收站里逐条挑，操作复杂 |
| **B** | 再删磁盘遗留 ≈ 535 MB（`vst3sdk` 零引用、`dist` 旧产物、3 个 backup_*） | 535 MB | 低；`serum2vital` 自带 .git，单独确认 |
| **C** | 删 Muse 的 `_ws` 调试树 | 1.6 GB | 低（可重编），但 Muse 若马上收尾则要重编一次 |
| **D** | 都不动 | 0 | — |

> 注：回收站的 `ffprobe-static` 三份若删掉，若将来有脚本需要 ffprobe（视频探测/剪辑），要重新 `npm i ffprobe-static`。
> 注：`Documents\ErraSynth\Presets\Serum2\S1 Presets`（920 MB）是 **Serum 1 预设库** —— 考虑到本项目主线之一是 **Serum 预设导入（Bridge 线）**，这份素材**可能还有用**，建议先恢复再看。
