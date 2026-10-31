# 给接手 ErraSynth 的 agent：开工手册

> **这不是计划书，是操作手册。** 读完你应该能：不踩别人的领地、改完自己验、
> 装机能装对、报数字有据。
>
> 写这份文档时（2026-10-25 晚）的状态都标了「写作时」。**凡是标了这个的地方，
> 开工时自己去核实一遍**，别照抄——这个仓库每天几十笔提交。

---

## 0. 三十秒现状

| | |
|---|---|
| 仓库（main 工作树） | `C:\Users\weixi\WorkBuddy\2026-09-23-20-46-20\serum-synth\opensynth` |
| main HEAD | `ed8cc4e`（写作时） |
| 已装机 | `cfc1cfa` @ 16:56（写作时）—— **比 main 落后 6 笔，装机 ≠ main HEAD** |
| main 的构建树 | `C:\osb`（**全局唯一、多会话共享**，见 §2） |
| worktree | 12 个（含 main）⇒ **11 条并行线**，见 §2 |
| 验收铁律 | `python scripts/_acceptance.py`（检1~检4 全过） |
| 控制口 | `127.0.0.1:9765`，客户端 `tools/errasynth_client.py` |
| 装机落点 | `D:\errasynth\` + `%LOCALAPPDATA%\Programs\Common\VST3\ErraSynth.vst3` |
| 已装机版本记录 | `D:\errasynth\INSTALLED.json` |

一句话说清这个项目：**一个 JUCE 写的软件合成器（VST3 + AU + Standalone），
引擎是 fork 过的 Vital，外加 Faust wasm 模块和 onnxruntime（MATCH / TRANSCRIBE）。
核心卖点是能把 Serum 1 / Serum 2 的预设和波表导入成原生可编辑的状态，而不是采样回放。**

---

## 1. 目录地图

| 路径 | 是什么 | 能不能动 |
|---|---|---|
| `Source/` | 全部 C++ 源码 | 你的线里随便改 |
| `Source/FxpVitalConverter.h` | **Serum 1 `.fxp` → Vital JSON** 的翻译器 + 波表路径解析 | 改前先读 §7.3 |
| `Source/Serum2Converter.h` `Serum2Importer.h` | Serum 2 `.SerumPreset`（zstd + CBOR） | 同上 |
| `Source/SerumTables.h` | Serum 1 参数索引 ↔ 名称 ↔ 范围对照表（3400+ 行） | 只在有实测依据时改 |
| `Source/ui/` | 编辑器、各个页面（`PresetBrowserPage.h`、`AiPage.h`…） | 你的线里随便改 |
| `Source/PluginProcessor.cpp` | 主处理器：参数、扫描、导入入口、装机无关的运行时 | 高危，改前先看 §7 |
| `scripts/_acceptance.py` | **验收三件套 + 控制口就绪**，铁律 | 不要为了让测试通过而改它 |
| `scripts/build-line.ps1` | 按分支自动选构建树的构建脚本 | 用，不改 |
| `_ws/` | 临时脚本、探针、日志、草稿（827 个文件，**几乎全 gitignored**） | 你自己的探针放这里 |
| `tools/` | 长期使用的工具（控制口客户端、截图、各 verifier） | 可加 |
| `docs/` | `AGENT_PITFALLS.md`、`AI_AGENT_KNOWLEDGE.md`、各 `HANDOFF_*.md`、`MACOS_*.md` | 可加 |
| `reports/` | 交付型报告（给人看的） | 你的报告放这里 |
| `faust/` | DSP 模块源码 + `faust/out/*.wasm` | 见 `HANDOFF` 系列 |
| `vital-src/` `JUCE/`（在上一级） | 引擎与框架，由 `scripts/setup-vital.sh` / 随包 | **不要动** |
| `third_party/` | vst2sdk / onnxruntime / wasmtime | 基本别动 |

`_ws/` 里的东西**不要试图清理**——里面有别人的活探头和一次性证据，删了没法追。

---

## 2. 领地规则（先把这节读完，比技术细节重要）

### 2.1 12 个 worktree = 11 条并行线 + main

写作时的清单（`git worktree list`）：

```
C:\...\serum-synth\opensynth            main            ← 基线，只在这里提交文档
C:\...\serum-synth\opensynth-vst3cc     ws/vst3-sink
D:\errasynth-ws\agent-preset            ws/agent-preset
D:\errasynth-ws\fx-ui                   ws/fx-ui
D:\errasynth-ws\mascot                  ws/mascot
D:\errasynth-ws\module-api              ws/module-api
D:\errasynth-ws\mpe-bend-range          ws/mpe-bend-range
D:\errasynth-ws\sample2midi             ws/sample2midi
D:\errasynth-ws\sample2preset           ws/sample2preset
D:\errasynth-ws\serum-import            ws/index-ambiguous
D:\errasynth-ws\skin-style              ws/skin-style
D:\errasynth-ws\ui-vendor               ws/ui-vendor
```

**每个 worktree 是另一个会话正在干的活。** 进去改文件 = 直接改别人桌子上的稿子。

- 你要干的活如果属于某条已有的线 → 先去问 erra，别猜。
- 你要开新线 → 从 main 建**你自己的** worktree 和新分支（§3.1）。

### 2.2 三条硬规矩

**规矩一：只在自己的 worktree 里改文件。**
main 工作树只允许「提交文档」这一种写入。源码改在 main 工作树里 = 把别人的基线弄脏。

**规矩二：构建树按线隔离。**

| 分支 | 构建树 |
|---|---|
| `main` | `C:\osb` |
| `ws/<name>` | `D:\osb-ws_<name>` |

`scripts/build-line.ps1` **会自己按当前分支算对**，所以正常用法是：

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build-line.ps1
```

⚠️ **反例（真实事故）**：在 worktree 里跑 `_ws\_build3.ps1` 而不带 `-BuildTree`，
它默认就是 `C:\osb` —— 会把 main 的产物换成你这半成品的。要用它必须显式传：

```powershell
powershell -ExecutionPolicy Bypass -File _ws\_build3.ps1 -BuildTree D:\osb-ws_<你的分支名>
```

**规矩三：`C:\osb` 是全局锁，同一时刻只能一个会话在一个构建树上跑 ninja。**

实测症状（2026-10-24 撞过一次，损失约 40 分钟）：

```
ninja: error: failed recompaction: Permission denied
rebuild build.ninja failed
LINK : fatal error LNK1104: 无法打开文件 ...ErraSynth.vst3
```

后果比报错更讨厌的是**产物跨批次混装**——我见过 exe 20:53 / vst3 20:50 / dll 20:55，
来自三次不同构建，装上去是三个版本的杂交体。

开工构建前先看有没有人在跑，等到静默再上：

```powershell
Get-Process ninja,cmake -ErrorAction SilentlyContinue | Select-Object Id,ProcessName,StartTime
```

构建完**核对三个产物的 mtime 是同一批**（差几秒可以，差几分钟不行）。

### 2.3 冲突了怎么办

不要对着干。等静默（我用的判据：`tasklist | grep ninja` 连续 60 s 为空）再独占构建。
如果另一个会话在连续 rebuild，可以给 erra 说一声，让他协调——比硬抢快。

---

## 3. 开工三件事（每次开工都做）

### 3.1 对齐分支

三条判据，别用 `git merge main`：

```bash
git rev-list --count HEAD..main     # 落后多少笔
git rev-list --count main..HEAD     # 我自己独有几笔
git cherry -v main HEAD             # 独有提交的具体清单
```

| 独有 | 做法 |
|---|---|
| 0 笔 | `git merge --ff-only main`（快进，一次对齐全部落后） |
| > 0 笔 | `git rebase main` |

**对齐之后必须重读你要改的文件。** 实测过：落后 50 笔的那次，要改的三个文件
正好是 main 新提交改过的，行号和内容全变了。先对齐，再动手。

### 3.2 读文档（按需，别一次全读）

| 你要做的事 | 先读 |
|---|---|
| 任何事 | 这份 + `docs/AGENT_PITFALLS.md`（AI 那块专有坑） |
| 改 AI / 知识库 | `docs/AI_AGENT_KNOWLEDGE.md` |
| 改 AI 的模型连接 / 400 报错文案 | `docs/HANDOFF_AI_MODEL_COMPAT.md`（作业单） |
| 改 Mascot | `docs/HANDOFF_MASCOT.md`（作业单）+ `MASCOT_FORMAT.md`（规格） |
| 改 TRANSCRIBE | `docs/HANDOFF_TRANSCRIBE.md` |
| 改 SAMPLE / REC / 试听 | `docs/HANDOFF_SAMPLE.md`（★ 它第 4 节列了 `SAMPLER_PLAN.md` 里已经过时的四句话，先看那个） |
| 打 mac 包 | `docs/MACOS_BUILD.md`、`docs/MACOS_HANDOFF_FRIEND.md` |
| 预设 / 波表 / 导入 | `reports/preset_scan_latency.md`、`reports/missing_wavetables.md` |

### 3.3 核对装机版本（不要猜）

```bash
cat /d/errasynth/INSTALLED.json
```

可信字段：`head`、`build_tree`、`dirty`、三个 `*_md5`、`installed_at`。

**不可信**：`Source/erra_build_stamp.h`（是 `-Configure` 时才写的，增量构建不更新它，
我踩过——它显示旧 commit，但产物其实是新的）。

判断「真机跑的是不是你这版」的正确姿势：

```bash
md5sum /d/errasynth/ErraSynth.exe /d/errasynth/ErraSynth.vst3 /d/errasynth/ErraSynth.dll
md5sum /c/osb/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe \
       "/c/osb/ErraSynth_artefacts/Release/VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3" \
       /c/osb/ErraSynth_artefacts/Release/VST/ErraSynth.dll
```

两边对得上才算装上。

---

## 4. 改完的固定四步

**这条是 erra 定的，不是可选项**：改完功能/界面后不要停下来问「要不要合并」。

### 第 1 步：构建（在你自己 worktree 里）

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build-line.ps1
tail -1 _build.txt        # 必须是 exit=0
```

要三个目标（Standalone + VST3 + VST）都过，用：

```powershell
powershell -ExecutionPolicy Bypass -File _ws\_build3.ps1 -BuildTree D:\osb-ws_<你的分支>
```

判据：`_build.txt` 末行 `exit=0`，全文 0 个 `error C` / `error LNK`。

### 第 2 步：验收

```bash
python scripts/_acceptance.py                # 全量
python scripts/_acceptance.py --skip-fxp     # 快速（跳过预设往返，省一个实例）
```

四项都要过。**构建成功 ≠ 功能完整**，这是这个项目的铁律。
（写作时：`WANT_CONTROLS = 852`、`WANT_ENGINE_PARAMS = 874`，在
`scripts/_acceptance.py:110-111`。加参数表会同时 +1/+1，那不是回归——但对不上就别合。）

### 第 3 步：提交 + 合并进 main

```bash
git add -A && git commit -F - <<'EOF'
UI: 一句话说清改了什么

为什么这么改（不是"修了个 bug"，是机制）。
带实测数字。
EOF
```

提交前缀对齐现有风格：`UI:` / `perf:` / `fix:` / `docs:` / `faust:` / `tools:`。

然后合并（**产生 merge commit**，与现有历史同款）：

```bash
cd <main 工作树>
git merge --no-ff ws/<你的分支> -m "merge ws/<分支>：一句话"
```

### 第 4 步：从 main 重建 + 装机

关键点：**worktree 的产物不能装机。** 装机的源永远是 `C:\osb`（main 的树）。

```powershell
# 1) 先确认没有任何人在 C:\osb 上构建（§2.2）
# 2) 从 main 全量重建三目标
powershell -ExecutionPolicy Bypass -File _ws\_build3.ps1 -BuildTree C:\osb
# 3) 装
python _ws\_install_main.py
```

装机脚本会：把旧二进制备份成 `.bak-<HHMM>`，然后拷**六个落点**：

| 产物 | 落点 |
|---|---|
| `ErraSynth.exe` | `D:\errasynth\ErraSynth.exe` |
| `ErraSynth.vst3` | `D:\errasynth\ErraSynth.vst3` **和** `%LOCALAPPDATA%\Programs\Common\VST3\ErraSynth.vst3\Contents\x86_64-win\` |
| `ErraSynth.dll` | `D:\errasynth\ErraSynth.dll` |
| `onnxruntime.dll` | `D:\errasynth\` 和共享 VST3 bundle（MATCH/TRANSCRIBE 依赖，缺了不崩但引擎 unavailable） |
| `models\{crepe,wtsv2_tail}.onnx` | 同上两处，~85 MB，md5 相同则跳过 |

写完 `INSTALLED.json` 再收工。

**坑**：`ErraSynth.dll` 常被 **FL Studio（进程名 `FL64`）** 锁住 → `WinError 32`。
先确认：

```bash
tasklist //FI "IMAGENAME eq FL64.exe"
```

锁着就先装其余落点，然后告诉 erra「关一下 FL Studio，我补 dll」——不要自己 `taskkill`
去杀他的工程。

---

## 5. 怎么验证（比"编译过了"重要一百倍）

### 5.1 顺序：探针 → 数字 → 截图

这个项目的规矩是**先量再说**。erra 会追问「你确定吗」「有证据吗」，
所以顺序永远是：

1. **控制口探针**拿数字（§6）
2. 跟代码/预期模型对照
3. 需要看界面才截图

### 5.2 截图

```bash
cd tools && python shoot_ui.py _ws/out_prefix [TAB ...]
```

⚠️ `tools/shoot_ui.py:23` 的 `EXE` **写死 `C:\osb\...`**。在 worktree 里用它会截到
main 的产物。要截自己的就用 `ERRA_SYNTH_TAB` 指定页 + 改那行，或者先装机。

保留 GPU/窗口的老实做法：它是 `PrintWindow(PW_RENDERFULLCONTENT)` 抓的，不用 `ImageGrab`，
所以不会把你前台的游戏/视频抓进图里。

### 5.3 报告

给人看的结论写 `reports/<topic>.md`，格式参照 `reports/preset_scan_latency.md`：
**先结论 → 再表格硬数字 → 再"我猜错了什么" → 最后选项 A/B/C**。
一次性的探针脚本放 `_ws/`，不进 git。

---

## 6. 怎么跟合成器说话（控制口）

不需要任何第三方库，`tools/errasynth_client.py` 是 stdlib。

```python
import sys; sys.path.insert(0, "tools")
import errasynth_client as osx

for inst in osx.discover():          # 每个实例落一张卡在
    print(inst.pid, inst.port)       # %APPDATA%\ErraSynth\instances\<pid>.json

with osx.connect(pid=12345) as c:    # 不给 pid 就取第一个活实例
    print(c.hello())                 # {'ok':True, 'controls':852, 'engineParams':874, ...}
    c.set("filter_1_cutoff", 60)
    print(c.get("filter_1_cutoff"))
    print(c.raw({"cmd": "preset", "action": "list", "library": "Serum 2"}))
```

要点：

- 协议是 **127.0.0.1 上一行一个 JSON**，端口默认 **9765**。
- **多实例是常态**（每个 worktree 的构建 + 装机版都能同时开着），所以探针一定要
  `connect(pid=...)` 指定，不要靠"第一个"。
- 慢命令（`generate` 十几秒、`preset list` 冷启动几秒）要 `raw(req, timeout=...)` 放宽，
  默认读窗口 20 s。
- 探针跑完记得杀掉自己拉起的实例，否则下次 `discover()` 会拿到一堆僵尸卡
  （`osx.stale_cards()` 能列出来）。
- 常用命令：`hello` / `list` / `get` / `set` / `preset`（list、load、save）/ `import`。
  分支写在 `Source/ControlServer*.cpp` 里，`cmd == "..."` grep 一遍就有全集。

---

## 7. 已知坑（这几条是我这两天踩的，别的文档里没有）

### 7.1 装机 ≠ main HEAD

`INSTALLED.json` 的 `head` 是**装机那一刻**的 main，不是现在。我写作时它落后 6 笔。
所以「真机上验证通过」只能证明那个 commit 的行为。

### 7.2 别信 `erra_build_stamp.h`

见 §3.3。增量构建不更新它。可靠判据是 `CMakeCache.txt` 的
`CMAKE_HOME_DIRECTORY`（确认这棵树属于谁）+ 产物 mtime/md5。
构建戳只在 `-Configure` 时写，所以**打包前必须先 `-Configure` 一次**。

### 7.3 预设里的波表路径「不是路径，是线索」

Serum 预设里存的是**作者机器上的路径**（`C:\Users\Will\...\WHUT.wav`），
而且不同代 Serum 的根目录约定不一样。所以 `Source/FxpVitalConverter.h` 里的
`RefResolver` 是五级阶梯：

| 级 | 做法 | 解决什么 |
|---|---|---|
| r1 | `walk()` 逐段走，`..` 真实上跳，撞 boundary 拒绝 | Serum 2 的噪声引用是相对路径写的，`../Drum/...` 必须能爬出去 |
| r2 | `flatten()` 删掉 `..` | Serum 1 手写路径的原始读法 |
| r3 | 补库前缀（`S2 Tables/`） | 跨代目录名错位 |
| r4 | 截到 `tables/` 之后 + 末两段 `category/name` | 中间层目录被重排 |
| r5 | basename 索引（本库 tables↔noises，再查对侧库） | 分类目录完全对不上时唯一可用的东西 |

改这里之前请先读 `reports/missing_wavetables.md`——那里有全量审计（3553 份 /
8657 条引用）的分布，别拿一个预设的个例推翻整条阶梯。

**`isWithin()` 的 Windows 坑**：`getFullPathName()` 返回反斜杠，必须两侧
`replaceCharacter('\\','/')` 折叠后比较，否则所有 `..` 上跳都被拒——
而这个 bug 在 Python 模拟里**看不出来**，只有真机暴露。

### 7.4 同名文件歧义

`RefResolver::index()` 现在遇到同名冲突**直接判缺失**（`collided` 集合），
不再「静默取第一个」。理由：名字是唯一检索键，指向两个文件时数据本身回答不了
作者要哪个；猜中的是运气，猜错的是「音色不对但查不出来」。
报告因此分两类：`missing`（文件不在）与 `ambiguous`（文件在，但同名多个）。

### 7.5 读 `.wav` 别看扩展名猜格式

`Basic Shapes.wav` 是 **32-bit float**，按 int16 读长度会算成 2 倍。
要按 `fmt` chunk 的 tag/bits 分派。

### 7.6 脚本的「期望模型」经常落后于代码

我遇到过一次：真机对了、脚本报 DIFF，因为脚本的 `expected()` 没跟上新加的跨库 fallback。
**探针报不一致时，先怀疑探针。** 修探针不算「为了让测试通过而改测试」，
但要能说出为什么是探针对。

### 7.7 更多

- AI / 知识库那块：`docs/AGENT_PITFALLS.md`（每条都有症状和最小复现，别往里加没复现的）
- 装机的完整落点与历史：`_ws/_install_main.py` 顶部注释
- 分支/多工作区：`scripts/build-line.ps1` 顶部注释

---

## 8. 现在这条线上有什么活可以接

写作时我在做/在做完的：

| 线 | 状态 | 能不能接 |
|---|---|---|
| **预设库扫描性能** | 已落地（冷启 12.4 s → 2.8 s，命中全库 2.6 s → 55 ms），报告 `reports/preset_scan_latency.md` | **可以接后续**：`PopupMenu` 构建成本还没测（7916 条两级子菜单），只能 GUI 掐秒表 |
| **Serum 1/2 导入正确性** | 五级阶梯 + 歧义判定都落地了 | **可以接 B**：把 1026 条 MISS 分三类出可操作清单（作者本机路径 / 未装包附包名 / 同名冲突），数据在 `_ws/_s1_missing_by_package.tsv` |
| **macOS 打包** | 全量包已出（77 MB），三处 `windows.h` 未 guard | **可以整条接**：`docs/MACOS_HANDOFF_FRIEND.md` + 桌面 `KNOWN-ISSUES-FIRST-BUILD.txt` |
| Mascot / FX-UI / Skin / Sample2Preset 等 | 各有会话在跑 | **不要接**，去问 erra |

接活之前先在控制口/代码里核实状态——上面写的是写作时，可能已经变了。

---

## 9. 跟 erra 打交道

- **叫他 erra。不要叫「学博」。**（这是硬性纠正过的）
- 中文回答，英文技术术语保留原文（Frame / clip / merge / commit）。
- **表格 + 硬数字 + 探针证据**。先说结论，再说细节。
- 他会**反复质疑**（"你确定吗"、"老工具确定是这样做的吗"）。回答要能拿出
  文件/行号/日志/脚本，不要拿「一般来说」应付。
- **先测量再下结论。** 我两次被数据打脸：一次以为瓶颈在枚举（实际 7%），
  一次以为 head 解析是大头（实际 stat 占 79%）。
- 破坏性操作（删目录、改公司项目文件、杀进程）**先说明再动手**。
  装机前备份成 `.bak-<HHMM>`。
- 长跑任务（构建、全量审计）**主动报进度**，别等他问"怎么样了"。
- **只有「验收做不到 / 需要人拍板」时才停下来问**，其余按 §4 走完四步。

---

## 10. 新开一个任务时的第一句话

把下面这段发给新会话（路径按需改）：

```
你在 ErraSynth 项目里接手一条线。先读这两份，再动手：
  1. C:\Users\weixi\WorkBuddy\2026-09-23-20-46-20\serum-synth\opensynth\docs\AGENT_START_HERE.md
  2. 同目录 docs\AGENT_PITFALLS.md

铁律（手册 §2）：
- 只在你自己从 main 新建的 worktree 里改文件，不碰 main 工作树和别人那 11 条线
- 构建用 scripts\build-line.ps1（自动按分支选树），绝不在 C:\osb 上跟别人抢
- 改完走四步：构建 → scripts\_acceptance.py → 提交+merge 进 main → 从 C:\osb 重建 + _ws\_install_main.py 装机
- 装机前 cat /d/errasynth/INSTALLED.json 核对版本，不要猜
```

---

*写作时间：2026-10-25 20:00。main `ed8cc4e`，装机 `cfc1cfa`。*
