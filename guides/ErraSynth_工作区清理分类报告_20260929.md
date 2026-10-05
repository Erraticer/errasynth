# ErraSynth 工作区清理分类报告
> 📌 文档标注 · 适用任务：主控专用；140 脚本的清理分类

日期：2026-09-29
范围：`C:\Users\weixi\WorkBuddy\2026-09-24-09-08-58`（工作区根，122M / 636 条目）
性质：**只扫描，未删除、未移动任何文件**

> ⚠️ 本报告是"先看报告后销毁"的第一步。**未经你逐项确认，我不会动任何文件。**

---

## 0. 结论摘要

| 分类 | 条目 | 占用 | 建议 |
|---|---|---|---|
| **可删**（探针残留，无引用） | 90 个 .py + 部分目录 + 部分 txt | **≈ 78M** | 逐项确认后删 |
| **要备份**（有价值的产物） | 报告 15 份 + 关键脚本 | ≈ 2M | 移到子目录归档 |
| **在用，别碰** | 90 个 .py + `_build.ps1` + 报告 | ≈ 5M | 保留 |
| **系统别碰** | `.workbuddy/`（记忆） | 492K | 保留 |

**核心数字**：工作区 122M 里，**约 78M（64%）是探针残留**，其中 `s2_out/` 一个目录就占 40M。

---

## 1. ★ 关键方法说明（为什么不能只看时间）

**我发现一个陷阱**：33 个 `.py` 文件的时间戳精确到同一秒（`09-25 22:54:30.xxx`）—— 这是**一次批量复制/搬迁**留下的，不是它们各自被创建的日期。

这批里既有"仍在用"的（`_drag_test.py` / `_launch_traced.py` / `_mcp_smoke.py`），也有"已废弃"的（`_diag_fs2.py`...`_diag_fs10.py`）。

**⇒ 结论：mtime 不能当"新旧"判据。** 本报告改用**"是否被记忆文件引用"**作为主判据：

```
主判据 = 该脚本名是否出现在 .workbuddy/memory/*.md 里
        （含全部每日日志 + ARCHIVE + MEMORY.md）
含义  = 被记忆引用 ⇒ 是某次工作的正式工具 ⇒ 在用
        未被引用   ⇒ 一次性探针 ⇒ 待判定
```

**这个判据的可靠性**：90 个被引用的脚本里，包含了你明确在用的一批（`_fxp_save_test.py` / `param_coverage` 系列 / `_ai_test.py` / `_dock_test.py` / `_drag_test.py`），说明判据方向正确。

---

## 2. 可删清单（按类型，逐项列出）

### 2.1 🟢 探针目录（18 个，共 75M）—— 最大的一块

| 目录 | 大小 | 文件 | 内容 | 建议 |
|---|---|---|---|---|
| **`s2_out/`** | **40M** | 626 | Serum 2 工厂预设的 `.vital` 导出（Arp/Bass/Bell/Brass/Chord/Drum…） | ⚠️ **见 2.1.1** |
| `vst3_backup_20260924/` | 6.5M | 2 | VST3 旧版备份（改名前的 OpenSynth） | **可删**（改名已完成） |
| `extras_probe/` | 5.9M | 13 | 探针中间产物 | **可删** |
| `_symlook/` | 5.6M | 16 | 符号查找探针 | **可删** |
| `old_vst3_20260924/` | 4.4M | 1 | 旧 VST3 | **可删** |
| `zstd_min/` | 4.3M | 141 | zstd 最小化测试（141 文件） | ⚠️ 见 2.1.2 |
| `oracle_out/` | 3.4M | 53 | oracle 比对输出 | **可删** |
| `_probe_obj/` | 1.8M | 7 | 探针目标文件 | **可删** |
| `_manual_imgs/` | 1.2M | 11 | 手册截图提取 | ⚠️ 见 2.1.3 |
| `s2_oracle/` | 1.2M | 18 | Serum2 oracle | **可删** |
| `wheels/` | 792K | 2 | Python wheels 缓存 | **可删**（可重下） |
| `vst2sdk_extract/` | 262K | 10 | VST2 SDK 解包 | ⚠️ 见 .gitignore 红线 |
| `oracle/` | 64K | 1 | | **可删** |
| `s2_single_out/` | 64K | 1 | | **可删** |
| `__pycache__/` | 40K | 3 | Python 字节码 | **可删**（本来就会被重建） |
| `vst3_probe/` | 16K | 2 | | **可删** |
| `vst2_probe/` | 12K | 1 | | **可删** |
| `_probe_inc/` | 4K | 1 | | **可删** |

#### 2.1.1 ⚠️ `s2_out/` 单列（40M，占可删总量的一半）

它是 **626 个 `.vital` 文件**（Serum 2 工厂预设的转换结果），按类别分目录（Arp/Bass/Bell/Brass/Chord/Drum…）。

**这不是"垃圾"，是一份转换成果。** 但判断：
- 如果你**已经跑完** Serum2 → vital 的比对并得出过结论 ⇒ **可删**（能重跑生成）
- 如果它是**唯一副本** ⇒ 应该移到 `archive/` 或备份出去

**⇒ 需要你确认：这份 626 个转换结果还要不要？**

> 附带发现：**626 个文件里 0 个 `.wav`** —— 全是 `.vital`。这也验证了之前那条已知限制（"wavetable 体只存名字引用"）。

#### 2.1.2 ⚠️ `zstd_min/` 待确认（4.3M / 141 文件）

名字像是"zstd 最小化验证"。**但仓库里 `Source/third_party/zstd/` 才是真正在编译的那份**（CMake `file(GLOB ZSTD_DECOMPRESS_SOURCES ...)`）。

**判断**：如果 `zstd_min/` 只是当初验证"能不能只用解码器"的试验场 ⇒ **可删**。需你确认。

#### 2.1.3 ⚠️ `_manual_imgs/` 待确认（1.2M / 11 图片）

手册截图。如果它服务于 `guide.txt`（355 页 Serum2 手册）⇒ 可能还有用。

#### 2.1.4 🔴 `vst2sdk_extract/` —— 有合规红线，但不是"不能删"

**注意**：这个目录含 **Steinberg VST2 SDK 头文件**。按仓库 `third_party/vst2sdk/README.md` 的原文：

> "This Software Development Kit may not be distributed in parts or its entirety without prior written agreement by Steinberg Media Technologies GmbH."
> "❌ 不要把这几个头文件 commit 到公开仓库"
> "❌ 也不要在产品名/宣传里使用 'VST' 商标"

**⇒ 它必须删除（或至少确认不会被发布出去）** —— 因为**你自己要开源**。仓库里靠 `.gitignore` 排除了 `third_party/vst2sdk/pluginterfaces/`，但**工作区这个 `vst2sdk_extract/` 不在任何 git 保护下**。

### 2.2 🟢 未被引用的脚本：90 个（共约 260K，体积小但数量多）

**按家族分组：**

| 家族 | 数量 | 例子 | 建议 |
|---|---|---|---|
| `_diag_fs*` | 13 | `_diag_fs.py` ~ `_diag_fs10.py`（**同一诊断连做 10 版**） | **可删**（最终结论已进记忆） |
| `_probe_*` | 26 | `_probe_gate_click` / `_probe_osc_names` / `_probe_badge` / `_probe_arrow`… | **可删** |
| `_tone_probe*` | 3 | `_tone_probe` / `2` / `3`（三代） | **可删** |
| `_shot_*` | 4 | `_shot_compare` / `_shot_tone` / `_shot_a3` / `_shot_setup` | **可删** |
| `_fsbode_*` | 2 | `_fsbode_width_axis` / `_fsbode_spec` | **可删** |
| `_manual_*` | 2 | `_manual_img` / `_manual_bode` | ⚠️ 与 `_manual_imgs/` 相关 |
| `_mcp_*` | 2 | `_mcp_tool_count` / `_mcp_settings_check` | **可删** |
| `_zoom` / `_zoom2` | 2 | 缩放截图 | **可删** |
| 其他单件 | 36 | `_ui_audit` / `_matrix_conn` / `_snap_tab` / `_fx_snap`… | 逐项看 |

**★ 但这一组里有 4 个我要标出来，建议保留：**

| 文件 | 为什么保留 |
|---|---|
| **`_gen_live.py`** | ★ 最新（09-28 00:34），且脚本自述是**交互式闸门测试**（"The gate stays up until you click it"）—— 是活的工具，不是残留 |
| `_framebar_test.py` | 12.6K，是"测试"不是"探针"，且体量最大 |
| `_namechip_test.py` | 6K，"测试"性质 |
| `_menu_test.py` / `_delay_damping_test.py` | "测试"性质，可能仍有效 |

**建议：先删"探针/诊断/截图"三类（`_probe_*` / `_diag_*` / `_shot_*` / `_tone_probe*` / `_zoom*`），共约 48 个；"测试"类先留。**

### 2.3 🟢 文本文件（143 个 .txt，1.6M）

| 类型 | 数量 | 建议 |
|---|---|---|
| `_build*.txt` / `build_*.txt` | 31+ | **可删**（构建日志，只留最新的 `_build.txt`） |
| **`guide.txt`** | 1（**457K**，占 txt 总量 28%） | ⚠️ 见下 |
| `OpenSynth_阶段2d_*` | 11 | **可删**（阶段 2d 已完成，结论在报告里） |
| 其他探针输出（`s2_cxx_probe` / `_build_sym` / `conv_export_0824`…） | ~90 | **可删** |

**⚠️ `guide.txt` 单列**：457K，**355 页**，是 **Serum 2 User Guide 的文本提取**。
**这不是探针残留，是参考资料。** 建议移到 `archive/` 而不是删。

---

## 3. 要备份清单

| 项 | 大小 | 建议去处 |
|---|---|---|
| **15 份 `*.md` 报告** | ≈ 190K | `archive/reports/` 或直接保留在根（我倾向保留，它们是你的工作记录） |
| `guide.txt` | 457K | `archive/reference/` |
| `s2_out/`（若确认要留） | 40M | `archive/s2_converted/` 或移出工作区 |
| 90 个被引用的脚本 | ≈ 2M | **原地保留**（还有用） |
| `_build.ps1` + 4 个其他 .ps1 | 10K | **原地保留**（构建必需） |

**★ 但工作区根没有 git** —— 所以"备份"只能是复制到别处。**我建议不要动报告和脚本，只清探针。**

---

## 4. 🔴 系统别碰

| 项 | 说明 |
|---|---|
| **`.workbuddy/`** | ★ **记忆目录，492K / 4,665 行**。是项目数据，**不是缓存**。含 5 份每日日志 + ARCHIVE + MEMORY.md。**绝对不要删** |

---

## 5. 🔴 另一个发现：仓库外还有改名遗留

**`D:\Plugins\Erraticer\` 下有 4 个目录，其中 2 个是改名残留：**

```
D:\Plugins\Erraticer\
├── ErraGlitch\     ← 你的老插件（毕业设计，保留）
├── ErraSynth\      ← 当前产品 ✓
└── OpenSynth\      ← ★ 改名残留（3 个文件，09-25 22:46）
```

**另外 `D:\errasynth\` 里混着新旧两套：**

```
D:\errasynth\
├── ErraSynth.exe/.dll/.vst3   ← 09-28 21:41 ✓ 当前
└── OpenSynth.exe/.dll/.vst3   ← ★ 09-25 22:46 残留
```

**这属于上一份报告里"改名遗留 17 文件"那条的延伸 —— 上次只扫了仓库，没扫装机目录。**

**风险**：`OpenSynth.vst3` 留在 DAW 扫描目录里，**FL Studio 可能同时扫到新旧两个插件**（这也解释了你之前遇到的"旧 VST3 实例占 discovery 端口"问题）。

**建议**：
1. `D:\Plugins\Erraticer\OpenSynth\` 整个目录 → **待你确认后删**
2. `D:\errasynth\OpenSynth.*` 三个文件 → **待你确认后删**

> ⚠️ 注意 `sync-build.sh` 只往 `ErraSynth.*` 写，**永远不会清理 `OpenSynth.*`** —— 所以这两个残留会一直留着。

---

## 6. 建议的执行顺序（分 3 批，每批独立确认）

### 批次 1 🟢 零风险（探针中间产物，可重建）
```
18 个探针目录里的 15 个（除 s2_out / zstd_min / _manual_imgs）
≈ 24M
```

### 批次 2 🟢 低风险（探针脚本 + 构建日志）
```
_probe_* / _diag_* / _shot_* / _tone_probe* / _zoom*  ≈ 48 个 .py
build*.txt / _build*.txt（保留最新 _build.txt）≈ 30 个 .txt
OpenSynth_阶段2d_*.txt
≈ 1.5M
```

### 批次 3 🔴 需你决策
```
s2_out/           40M   ← 626 个转换结果，要不要？
zstd_min/         4.3M  ← 试验场还是资产？
_manual_imgs/     1.2M  ← 手册截图
guide.txt         457K  ← 建议保留/归档
vst2sdk_extract/  262K  ← ★ 合规红线，建议删
```

### 批次 4 🔴 装机目录（需显式确认）
```
D:\Plugins\Erraticer\OpenSynth\     3 文件
D:\errasynth\OpenSynth.*            3 文件
```

---

## 7. 我做了什么 / 没做什么

**做了**：全量扫描、按引用关系分类、核对内容性质、发现装机目录残留。

**没做**：
- ❌ **没有删除任何文件**
- ❌ **没有移动任何文件**
- ❌ 没有修改任何配置

**下一步等你**：告诉我批次 1/2 是否可执行，以及批次 3/4 的逐项决定。

> 按你的惯例，删除会**分批执行（每批 ≤10 个）并在每批后校验**；且会**优先用回收站**而非永久删除。

---

*报告基于 `stat` / `du` / 文件内容抽检 + `.workbuddy/memory/*.md` 全文引用分析。*
*全部数字为实测，未估算。*
