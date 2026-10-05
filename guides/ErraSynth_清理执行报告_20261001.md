# ErraSynth 清理执行报告

日期：2026-10-01 13:25 ~ 13:55
触发：用户「把没用的都清掉」
前置：先出了只读分类清单（可删 / 需点头 / 别碰），用户逐项确认后才动手

---

## 0. 结论摘要

| 项 | 结果 |
|---|---|
| 构建树 | 4 棵废弃树已清（`C:/osb` 官方树完好） |
| 家目录陈旧仓库 | 304 MB 移走归档，家目录不再被识别为 git 仓库 |
| 仓库根残留 | 153 项 / 66.4 MB 进回收站 |
| 旧发布包 + 旧备份 | 5 个目录 / 216.7 MB 进回收站 |
| **C:/D: 磁盘余量** | **未变化**（265G / 720G free）—— 全部落在回收站 |
| 误删 | **0**（保留项逐一 `Test-Path` 复核通过） |

**合计移出工作树 ≈ 5.2 GB**（其中永久删除 4.6 GB、回收站 283 MB、归档 304 MB）。
**真正释放磁盘空间需要清空回收站**（当前回收站 13.2 GB）。

---

## 1. 已永久删除（4 棵废弃构建树，≈ 4.6 GB）

| 路径 | 体积 | 源码指向 | 为什么可删 |
|---|---|---|---|
| `C:/osb_uv` | 1.7 GB | `D:/errasynth-ws/ui-vendor` | ui-vendor 已并入 main；其产物启动即崩 `0xC0000374`，且被 `C:/osb` 取代 |
| `C:/osb_sym` | 1.7 GB | `.../serum-synth/opensynth` | main 的 09-27 旧快照，早于合并 |
| `C:/osb_probe` | 392 MB | `.../2026-09-24-09-08-58/vst3_probe` | **孤儿树**：源码目录已不存在，且无 exe |
| `D:/osb-ws_module-api` | 805 MB | `D:/errasynth-ws/module-api` | module-api 已并入 main，脚本可重建 |

**删除前四道闸（全部通过才动手）**
1. 在白名单内
2. 不等于 `C:/osb`
3. 存在 `CMakeCache.txt`（确认是构建树）
4. **不含 `.git`**（含则疑似源码树，中止）

**保留**：`C:/osb` —— main 官方构建树，`sync-build.sh` 的 `SRC` 与 `shoot-editor.py:23` 都硬编码它。

---

## 2. 移走归档（不是删除，可随时还原）

| 项 | 去向 | 体积 |
|---|---|---|
| `C:/Users/weixi/.git` | `D:/errasynth-archive/retired-repos/home-git-20261001/` | **304 MB** |

它只跟踪 3 个条目（`.gitmodules` + 两个 `ananke` 子模块），却带着 7,223 个松散对象。
55 项「dirty」全是家目录 dotfiles 噪声（`.cache/`、`.config/`、`AppData`…）。

验证：`cd C:/Users/weixi && git rev-parse --show-toplevel` → `fatal: not a git repository`。

> 遗留：`C:/Users/weixi/.gitmodules` 与 `C:/Users/weixi/themes/ananke` 仍在（几百 KB），未处理。

---

## 3. 进回收站（≈ 283 MB）

### 3.1 serum-synth 根 —— 早期残留

- 84 个 `build_log*.txt` + 17 个杂项 txt（`build_exit*` / `cmake_log` / `diag_out` / `explorer` / `flver` / `install` / `launch` / `pf_copy` / `reaper` / `shot` / `smoke` / `vbuild_*` / `win` / `copy_result`）
- `vital{,_dl,_fork,_src}.tar.gz`（46.6 MB —— `D:/vital` 活副本 + `D:/vital-snapshots` 快照都在）
- `OpenSynth_v0.5.{tar.gz,zip}`（10.3 MB，改名前的旧包）
- 早期自研引擎原型：`engine.py` `render.py` `wavetable.py` `fxp_parser.py`（09-23 21:09，记忆零引用）
- `build.bat` `build_validator.bat` `diag.bat` `shoot.py` `rezz3_own_engine.wav` `panel_v06.png` `cxx_stage2_summary.jsonl` `osynth_import_debug.json`

### 3.2 本工作区 —— 探针残留

23 个 `_*.py`（`_check_proc` / `_open_*` / `_shot_*` / `_verify_osb` / `_md5check` / `_fl_db_dump` 等）、
9 个 txt、12 张截图（含 3 MB 的 `errasynth_fullscreen.png`）。

**判据 = 是否被 `.workbuddy/memory/*.md` 或技能引用**（沿用 09-29 那份报告的方法）：
- 零引用 → 进回收站
- `_ui_probe.py`(mem=1)、`_wire_audit.{py,txt}`(mem=2)、`_build_main_reface.ps1`(mem=2) → **保留**

### 3.3 旧发布包与旧装机备份

| 项 | 体积 |
|---|---|
| `releases/…375660d…`（09-30） | 29.9 MB |
| `releases/…65f3f40…`（09-26） | 25.6 MB |
| `releases/…d84d51b…`（09-30） | 29.9 MB |
| `installed-backups/20260930-090218` | 61.4 MB |
| `installed-backups/20260930-205054` | 69.9 MB |

**保留**：`releases/…a9a5cfb…` 与 `…ff3efda…`（10-01 两个最新包）；`installed-backups/` 10-01 的四份。

---

## 4. 明确没碰

`C:/osb`（main 官方构建树）· `D:/vital`(172M) + `D:/vital-snapshots`(41M) · `D:/errasynth`（FL 扫描目录）·
`D:/errasynth-ws/*` 四个 worktree · `opensynth` 仓库本体 · `serum-synth/vital-src`(185M，补丁基线) ·
`serum-synth/JUCE`(102M) · `.workbuddy/`（记忆）· `guides/` `taskcards/` · `osynth_debug.log` `_build.txt`（活跃）

---

## 5. 附带发现（与本轮清理无关，但重要）

### 5.1 standalone 曾与 dll 不同源（已自行修复）

13:25 那次 `ErraSynth_All` 报 `exit=0`，但**只重链了 VST/VST3**（10 步），
`ErraSynth_Standalone` 的 obj 还停在 11:37 ⇒ `ErraSynth.exe` 里 `wasmtime` 计数 **0**，而 dll 是 **236**。

13:44-13:45 有一次重链，现在三者一致（exe 21,511,680 / dll 21,267,456 / vst3 21,397,504，`wasmtime` 均为 236）。

**教训：三产物同源判据不能只比 mtime**，要比编译期特征串计数。

### 5.2 清理期间有并发构建

`ninja.exe` + `cl.exe` 在跑；main 工作区出现未提交的 `Source/ui/ErraSynthEditor.cpp` 与 `?? _tmp_w/`
—— **不是本会话的改动**，已记录，勿误认。

### 5.3 serum-synth 根还有一批未处理的 09-24 遗留（≈ 535 MB）

| 目录 | 体积 | 内容 |
|---|---|---|
| `vst3sdk/` | 498 MB | VST3 SDK（09-23 下载） |
| `backup_20260924_harness/` | 13 MB | 改名/修复前的源码备份 + 两个 VST3 装机快照 |
| `dist/` | 13 MB | **改名前的 `OpenSynth.exe` / `OpenSynth.vst3`** |
| `serum2vital/` | 11 MB | 09-24 转换脚本产物 |
| `backup_gui_20260924/` / `backup_ui_20260924/` | 68 KB | 4 + 2 个源文件快照 |

未处理，等用户决定。

---

## 6. 本机删除机制的坑（供以后参考）

- PowerShell 的 `Remove-Item` 被一个 **fail-closed 的 safe-delete 钩子**接管，返回
  `[safe-delete][SAFE_DELETE_FAIL_CLOSED] {"reason":"trash-failed","detail":"OK <path>"}`。
  **这是误报** —— 目标其实已经进了回收站。**必须用 `Test-Path` 复核，别信异常。**
- `Add-Type` 被禁用 ⇒ 无法用 `Microsoft.VisualBasic.FileIO.FileSystem` 走回收站 API。
- 工作区**之外**的文件有沙箱拒写；只有 Bash `rm -rf`（走升级权限、无沙箱）能真正永久删除。
- **回收站不释放空间。**
