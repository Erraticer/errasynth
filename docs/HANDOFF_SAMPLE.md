# 交接：SAMPLE / REC / TRANSCRIBE —— 三处"听声音"的界面（2026-10-26）

> 给接手这一块的人或 agent。这一份只讲**采样的界面与试听**：SAMPLE 面板、REC 页的
> take 编辑器、TRANSCRIBE 页的选区试听，以及它们在音频线程上的那一个共用播放器。
>
> 不重复的东西，按需去看：
> - 怎么在这个仓库里开活、领地规则、四步收尾 → **`docs/AGENT_START_HERE.md`**（447 行，先读它）
> - 采样器**要做什么、缺口清单、分期** → **`docs/SAMPLER_PLAN.md`**
> - zone 表 / 多采样 / 容器（M3）→ **`docs/SAMPLER_ZONE_PLAN.md`**（1146 行，那是一条独立的线）
> - UI 实测的方法论（截图、注入、DPI）→ 技能 `errasynth-ui-capture`
>
> 本文件里每个结论都实测过。第 4 节专门列出**旧文档里已经不成立的那几句话** —— 先看它，
> 能省掉半天的误判。

---

## 0. 三十秒现状

| | |
|---|---|
| 源码树 | `C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth` |
| 写这份时的 HEAD | `main @ 297bb74`，工作区干净（`git status --short` 空） |
| 引擎树 | `D:/vital/src/`（**不是 git 仓库**）；改它要 `scripts/regen-vital-patch.sh` + `scripts/setup-vital.sh --check` |
| 构建树 | `C:/osb` —— **所有线共用的锁**，动手前先确认没人在编（`tasklist \| grep -i ninja`） |
| 装机点 | `D:/errasynth/{ErraSynth.exe,.vst3,.dll}` + `%LOCALAPPDATA%/Programs/Common/VST3/ErraSynth.vst3/…` |
| 装机点现在是什么 | `INSTALLED.json` 的 `head = 143dad7`、`installed_at 2026-10-25T21:16`、`took_over_from ws/fx-ui@d8106bb`。<br>**比 HEAD 落后 2 笔，都是 docs-only**（`6744516` / `297bb74`）⇒ 二进制内容不受影响。<br>**但别假设装机点是你的** —— 它已经被别的线抢过去装过好几次 |
| 这一块的验证基线 | `tools/zone_test` **76 passed / 0 failed** · `tools/_zt_out/_light_probe.py` **16/16** · `tools/_zt_out/_preview_probe.py` **13/13** · `scripts/_acceptance.py` **4/4** |

---

## 1. 边界：这一块管什么

| 归这块 | 不归这块 |
|---|---|
| SAMPLE 面板（模块列里的 `SAMPLE`）的绘制、抓手、试听 | **引擎的采样播放算法**（`SampleSource::process`、mip 金字塔）—— 属引擎线，改它要重生成补丁 |
| REC 页的 take 编辑器（同一个 `SampleView` 的 take 模式） | **REC 的录音链路**（`TakeRecorder`、tap 点位置）—— 属录音线 |
| TRANSCRIBE 页的选区试听 | **转写/模型**本身（`docs/TRANSCRIBE_*.md`） |
| `Sample::Edit` 在 UI 侧的三个抓手 + 导出成 wav | **zone 表与容器**（`docs/SAMPLER_ZONE_PLAN.md`，M3 未开工） |
| `SamplePreview` 这个共用播放器 | **Serum 2 导入映射**（`Serum2Converter.h`） |

⚠ SAMPLE 页是 zone 功能的**唯一 UI 承载**，但 zone 的**数据与格式**归 zone 那条线。
两边都会改 `SampleView` / `Visualisers.h` —— 动之前 `git log --oneline -3 -- <file>` 看一眼顺序。

---

## 2. ★ 结构事实：三页共用一个播放器

这是这一块**最容易踩**的地方，也是新加"第四处试听"时必须先读的。

```
  SAMPLE 面板  ──── startSamplePreview()      ─┐
  REC 页 take  ──── startTakePreview()        ─┼──> PluginProcessor::samplePreview_
  TRANSCRIBE   ──── previewTranscribeSegment()─┘        (errasynth::SamplePreview)
                                                       单例、单缓冲、单读指针
```

| 事实 | 含义 |
|---|---|
| **只有一个实例** | `PluginProcessor.h:983` 的 `errasynth::SamplePreview samplePreview_`。谁最后 `start()` 谁占坑 |
| **`setSource()` 会顶掉前一路** | 它在 `Source/SamplePreview.h:89` 的 `setSource()` 里先清活标志再拷贝；注释在 `PluginProcessor.cpp:1191-1196` 明写"a press here after a press there cannot leave the two spliced together"，是故意的 |
| **三路的入口都在 processor** | `startSamplePreview` `PluginProcessor.cpp:1046` / `startTakePreview` `:1130` / `previewTranscribeSegment` `:1189` |
| **没有全局仲裁** | 每页自己收手：`SampleView::stopPreview()`（`Visualisers.h:8366`）在松手 / `visibilityChanged` / zone 表接管三处调；TRANSCRIBE 自己 `stopAudition()` |
| **只有 SAMPLE + REC 接上了亮光** | 两页读 `samplePreviewPhase()`（`PluginProcessor.cpp:1180`）；TRANSCRIBE 不读它 —— `startAudition()`（`TranscribePage.cpp:581`）里自己 `startTimerHz(30)`（`:604`）画播放头 |

**加第四路时要回答的三件事**：① 上一路还没停怎么办（现在靠各页自觉）② 亮光喂什么窗口
（`previewFrom_/previewTo_` 是"切片 0..1 在原文件里的哪一段"）③ 谁的相位解释权 ——
`previewTranscribeSegment` 已经把这两个字段重置成 `0/1`，就是因为它和 SAMPLE 页的坐标系不同。

---

## 3. 已经做完了什么

| commit | 一句话 | 证据 |
|---|---|---|
| `96fab97` | **SAMPLE 页按住波形 = 干声试听**（整条效果链之外） | 播放峰 0.62846 = 源峰 0.89998 × `kGain 0.7`；`volume=0` 与 `sample_on=0` 下**照样出声** |
| `966d059` | **试听接上波形亮光**；REC 页按住播的是 take 而不是 zone | `_light_probe.py` 16/16；负对照恰好红 6 条 |

两笔都在 `main` 历史里（`git merge-base --is-ancestor` 已核）。细节与读数：
`docs/UI_GAP_BACKLOG.md` 的第 3960 行（试听本体）与第 4047 行（亮光 + REC）。

**试听的设计，一句话**：它不是 note。note 走 `MidiKeyboardState` → voice → envelope/filter/效果/master；
试听在 `processBlock` **末尾**（引擎写完、REC tap **之前**）把 PCM 直接叠加进输出块 ⇒
不过效果、不受 master 影响、不转调、不动引擎。

**三路各套什么**（这个区别是有原因的，别"统一"掉）：

| 路 | 窗口 | 套 fade/curve | 套 level | 为什么 |
|---|---|---|---|---|
| SAMPLE zone | `zone.play_start..play_end` | ✗ | ✗ | 引擎按 note 播时也只套这两样；试听要"听到的就是插件会播的" |
| REC take | 整条 buffer + `edit_.in/out` | ✓ | ✓ | take 没有引擎，`envelopeAt()` 是唯一能给出"导出的样子"的函数 |
| TRANSCRIBE | 选区 `selStart_..selEnd_` | ✗ | ✗ | 那是听"这段音频是什么"，不是听编辑 |

---

## 4. ★★ 旧文档里已经**不成立**的四句话

接手时最容易照抄错的地方。逐条核过：

| 旧文档说的 | 现在的真相 | 怎么核的 |
|---|---|---|
| `SAMPLER_PLAN.md` §2 第 4 条：**「界面上的 trim / fade / level 不发声」**，引 `sample_source.h:44-45` | **一半过时**。zone 表落地后，`in/out` → `play_start/play_end`、`level_db` → zone gain，**按 note 播就生效**。只有 `fade_in/out` + `curve_in/out` 仍是**导出专用** | 引擎侧注释已重写，就在 `D:/vital/src/synthesis/producers/sample_source.h:55-60`（"two of these seven numbers are not just saved - they are played"）；`SampleView` 拖拽 → `sample->setEdit()`（`Visualisers.h:5875`）→ `Sample::refreshZoneWindow()`（`sample_source.cpp:318`） |
| 同上那条的**引用行号** `sample_source.h:44-45` | 现在指向别的内容（注释被重写过）。`Edit` 结构在 **`:69`** | `grep -n "struct Edit" sample_source.h` |
| `SAMPLER_PLAN.md` §10 第 4 条：**「zone 编辑 UI 放哪 → `PanelLayouts.h:183`」** | 已落地：overlay 在 `Source/ui/SampleZoneOverlay.h`；SAMPLE 面板由 `ModuleTrain.h:3572` 的 `make_unique<SampleView>` 建，REC 页由 `RecordingPage.h:115` 的同名调用建。`PanelLayouts.h` 里**根本没有** SampleView | `grep -rn "make_unique<SampleView"` |
| `SAMPLER_ZONE_PLAN.md:21`：**「zone_test 57 项全绿」** | **现在 76 项**。别引用旧数，跑一次看 | `tools/zone_test.txt` 末两行：`76 passed, 0 failed` / `RESULT: PASS` |

另外一条**还没变、但很容易以为已经修了**的现存缺陷：

> **超过 40 秒的文件被静默砍掉。** `sample_source.cpp:518` 的 `kMaxSize = 1764000`
> （40.0 s @44.1k / 36.75 s @48k），`size = max(kMinSize, min(size, kMaxSize))` 之后
> **界面不报任何错**。`SAMPLER_PLAN.md` 提到的界面侧 `kMaxGeneratedSamples` 现在**在
> `PluginProcessor.cpp` 里已经不存在了**，所以现在的唯一上限就是这 1.764 M 点。
> 实测过的人不会发现 —— 它听起来就是"文件到 40 秒就没了"。

---

## 5. 还没做的（诚实清单）

按"要不要动预设格式"分。动手前先看 `SAMPLER_PLAN.md` §9 的 **D1–D4 还没拍板**。

### A 栏：不碰格式

| # | 缺什么 | 现状证据 |
|---|---|---|
| G6 | **40 s 静默截断**（见上）| `sample_source.cpp:518` |
| G1′ | **按 note 播不套 fade/curve** | 引擎侧注释自己写着 "The fades and curves stay export-only" |
| G2 | **没有循环点**（只有整文件 `sample_loop` + 乒乓 `sample_bounce`）| 11 个 `sample_*` 参数里没有 loopStart/loopEnd |
| G3 | **没有起播偏移 / 反向 / one-shot** | 起播只由 `reset_value` 定（0 或随机相位） |

### B 栏：必须动格式（M3，动用户数据）

| # | 缺什么 |
|---|---|
| G4/G5 | **zone 整表进预设** —— 容器已拍 **C「混合」**（单 zone 内嵌 PCM、多 zone 落文件夹），**未开工**。兼容性硬约束：读到没有 `zones` 字段的老预设必须逐点读回老字段 |
| G7 | 切片表（瞬态检测 → 每键一片） |

### 明确不做

- **重叠 zone** —— 第一版不做（erra 定）
- **试听时的竖线播放头** —— 亮光就够了，和按 note 播放一致（erra 定）
- **REC 录音中（live）试听** —— 缓冲正被音频线程写，`interactive_` 已经把它挡在外面

---

## 6. 文件与行号地图（写这份时）

| 文件 | 位置 | 干什么 |
|---|---|---|
| `Source/SamplePreview.h` | `:66` 类 / `:89` `setSource` / `:116` `start` / `:133` `stop` / `:168` `progress` / `:176` `lastPeak` / `:182` `render` | 共用播放器。逐样本线性插值、2 ms 淡入 / 6 ms 淡出、`kGain 0.7`、`atomic_flag` 门 |
| `Source/PluginProcessor.cpp` | `:1046` `startSamplePreview` · `:1130` `startTakePreview` · `:1175` `stopSamplePreview` · `:1180` `samplePreviewPhase` · `:1189` `previewTranscribeSegment` | 三路入口 + 相位映射 |
| `Source/PluginProcessor.cpp` | `processBlock` 里 REC tap **之前** | `samplePreview_.render(...)` 的唯一调用点 |
| `Source/PluginProcessor.h` | `:697-713` 试听接口 · `:724` 转写出口 · `:983` 成员 | |
| `Source/ui/Visualisers.h` | `:6136` `SampleView` 类 · `:6649` `waveArea()` · `:6657` `syncFromEngine` · `:7076` `advanceTrail` · `:8276` 试听分流 · `:8366` `stopPreview` | SAMPLE + REC 共用这一个类 |
| `Source/ui/Visualisers.h` | `:5875` `sample->setEdit(toEngineEdit(e))` | **画的和听的同源点**：拖拽只改 `Edit`，引擎自己算 `play_start/play_end` |
| `Source/ui/SampleEdit.h` | `envelopeAt()` / `levelGain()` / `bakeToFile()` | 包络的唯一实现。导出与 take 试听**共用**它 |
| `Source/ui/SampleZoneOverlay.h` | `evenSpan()` / `stripRect` / `dotRect` | zone map。`evenSpan()` 一处定义三处共用 |
| `Source/ui/RecordingPage.h` | `:115` 创建编辑器 · `:475` `finishTake` · `:501` `view_->setTake(...)` | take 交接口 |
| `Source/ui/TranscribePage.cpp` | `:582` `startAudition` · `:612` `stopAudition` | 第三路 |
| `D:/vital/src/synthesis/producers/sample_source.h` | `:69` `struct Edit` · `:118` `struct Zone` · `:130` `play_start/play_end` · `:309` `refreshZoneWindow` | 引擎侧。**改这里要重生成补丁** |
| `D:/vital/src/synthesis/producers/sample_source.cpp` | `:318` `refreshZoneWindow` · `:518` `kMaxSize` | |

---

## 7. 验证器具

这一块的音频**不能**走控制口的 analyze/render（fork 里被禁用，且引擎非位精）。
判据分三层：**会话内的 trace 行** → **数字** → **像素/截图**。

| 器具 | 项数 | 跑法 | 需要 GUI |
|---|---|---|---|
| `tools/zone_test.ps1` | **76** | 链接构建树已成的 `SharedCode.lib` + 6 个引擎库，**不需要构建树**，可与别的线并行 | ✗ |
| `tools/_zt_out/_light_probe.py` | **16** | `A0-A5` = SAMPLE 亮光 + 有声；`B1-B10` = REC 录 take → 按住 → 亮光 → 有声 → 松手退掉 | ✓ |
| `tools/_zt_out/_preview_probe.py` | **13** | 试听本体：阳性对照、源峰、`on/off`、右键与刻度带**不该**触发、trim 手柄优先、`volume=0` / `sample_on=0` 仍出声 | ✓ |
| `_ws/_rec_probe.py` | 22 | REC 链路（含 CC123 那条，第 4 项 peak −20.90 dBFS） | ✓ |
| `scripts/_acceptance.py` | **4** | 三件套：参数计数一致性 / 预设 22 项往返 / `_build.txt` 末 `exit=0` / 控制口 20 s 内就绪 | ✗（起实例但不开窗） |
| `tools/zone_dump.ps1` + `zone_compare.ps1` | 34 case | A1 双构建逐字节差分（`_zt_scratch/old-engine` 那棵真正的前 zone 树） | ✗ |

**trace 在哪**：`%APPDATA%/ErraSynth/drag_trace_<pid>.log`。要开才写（`moddrag::traceEnabled()`）。

**这一块必须带的三条判据纪律**：
1. **阳性对照** —— 先打一个早就存在的靶子（trim 手柄的 `fxedit press trimIn`），
   否则"没有 trace 行"分不清"鼠标没到"和"控件坏了"。
2. **数字要有量纲** —— 试听"有声"= `lastPeak()` 落在 `0.0 < p <= 1.5`；不是"trace 说它开始了"。
3. **像素要先量幅度再定阈值** —— 见下面第 8 节第 2 条。

---

## 8. 这条线专属的坑

**1. `upsampleLength()` 骗人（真 bug，已修，别改回去）**
上采样层是 `destination.insert(destination.begin(), ...)` 插在 vector **头部**
（`sample_source.cpp:222`）⇒ `kUpsampleTimes=1` 时 `buffer()` 返回的是**原始层**。
长度要用 `originalLength()`、**不乘因子**、用文件自身采样率。
第一版照 `SampleSource` 的算术乘了 2 ⇒ 读越界到未初始化内存，peak 报 **`3.4028e38`（FLT_MAX）**
—— 按任何阈值都"通过"，实际在放垃圾。

**2. 像素判据先量幅度，再定阈值**
浅色皮肤上 `brighter(0.85) × alpha 0.6` 的提亮只动 **~33 luma**，不是 100。
取阈值 18 + 面积门槛 200 px，会在"整屏都亮"的画面上判"没有亮光"（实测只 84 px 超阈）。
**先跑一次差分、打出 `max / n>阈值 / 正差总和`，再选阈值**（现在是 6）。同理：
**别用两个时刻代替一段序列** —— 栈采样只有 **1.0 秒**，隔 0.9 s 拍的第二张拍到的是亮光**正在衰减**。
静置画面逐像素可复现 ⇒ 这类判据可以取硬阈值（实测 0 px 差异）。

**3. 注入鼠标用 `SetCursorPos` + `mouse_event`，不要 `SendMessage WM_LBUTTONDOWN`**
后者同 harness 同坐标**时灵时不灵**（连打四次零条 press trace）。代价是要移动用户鼠标。

**4. 右键 up 码不是 `down + 2`**
左键 0x02→0x04 恰好成立，右键 0x08+2=0x0A **不是**释放 ⇒ 右键会一直按着，
之后每次按下 `isPopupMenu()` 都为真，试听全被拒（trace 里一串 `refused … popup 1`）。
另：窗口起来后的**第一次按下会被 Windows 的 click-to-focus 吞掉** ⇒ 先点一处无害的地方预热。

**5. 试听是共享单例**
加第四路之前读第 2 节。`setSource()` 顶掉前一路是**故意的**，但那意味着
"上一页还按着、这一页开始播"会静默换源。

**6. 装机戳不是 git head**
`sync-build.sh` **只复制、不构建、也不 configure** ⇒ 能把上次构建的产物装进去，
md5 全一致但 stamp 是旧提交。装机前必须
`scripts/build-line.ps1 -Configure -BuildTree C:\osb`（configure 才会重写
`generated/erra_build_stamp.h`），装完 `grep -ac '<7位哈希>' <每个落点>` 逐个核。
`INSTALLED.json` 的 `head` 会撒谎（它记的是复制时构建树的提交）。

**7. `#ifndef` 护栏的宏必须由调用方传**
依赖"文件里嗅探到某个头就置宏"的护栏 = 伪装成死代码的护栏。`zone_dump.ps1` 在
`-Side old` 传 `/DZONE_DUMP_PRE_KNOTE=1`，不在 `.cpp` 里嗅头文件。

**8. `tools/_zt_out/` 整目录 gitignored**（`.gitignore:46`）
探针、截图、负对照备份都在里面，**不进仓库、别 `git add`**。仓库里被跟踪的靶子只有
`tools/zone_*.{cpp,ps1}`。

**9. 改了 `docs/SAMPLER_ZONE_PLAN.md` 的引用行号要跑校验**
`python scripts/_zone_refs_check.py [文档路径]` —— 第 1/2 条是硬失败，第 3 条是启发式
（它的"通过"也可能是新出现的谎：找名字用的是**子串**匹配）。插一行代码就会把文档里的
`文件:行` 顶歪。**不要为迁就它的启发式去改文档正文**，但硬失败必须为 0。

**10. 负对照很便宜，值得做**
把被测改动**临时改回旧行为**、重建、跑探针，确认**恰好那几条红、其余全绿**。
两次构建 ~35 s/次。本块实测过：把 `advanceTrail` 换回只吃 `samplePhase()`、
把 take 分流去掉 ⇒ 恰好 6 条红（A2/A3/B5/B6/B8/B9），其余 10 条照旧绿，
**包括"照样有声"那两条** —— 这才把"红的是亮光与来源"和"探针根本没按到"分开。

---

## 9. 干活流程（增量部分）

通用规则在 `docs/AGENT_START_HERE.md` §2–§5。这里只写这一块要额外注意的：

1. **开工第一件事**：`git branch -a -v` + 对每个 `ws/*` 跑
   `git rev-list --left-right --count main...<branch>`，**只有"分支独有 > 0"才 merge**。
   写这份时有 15 个 `ws/*`，多数独有恒为 0。
2. **`C:\osb` 是共享锁**：`tasklist | grep -i ninja` 确认没人在编。别人的构建**不要杀**，
   等它 `exit=0`。
3. **提交只 `git add` 自己的文件**（`git add -A` 绝对不行，同一工作区常有别的线写一半）。
4. **收尾四步**：提交（`UI:` / `docs:` 前缀）→ merge 进 `main` → 从 `main` 重建三目标 →
   装机（四个落点，旧的先 `.bak-<HHMM>`）。第 4 步等 erra 明确要求。
5. **改了 `D:/vital` 的 `.h` 后 `C:\osb` 增量构建不会重编**（build.ninja 写 `D:\vital`、
   depfile 写 `D:/vital`，斜杠不一致 ⇒ 依赖失效，只 link）⇒ 必须
   `find /d/vital/src \( -name '*.cpp' -o -name '*.h' \) -exec touch {} +` 强推，
   判据要看**行为探针**而不是构建戳。

---

## 10. 待 erra 拍板

| # | 事 | 备注 |
|---|---|---|
| 1 | **`SAMPLER_PLAN.md` 的 D1–D4** | A 栏（不碰格式）还是直接上 B 栏；编辑怎么发声；容器；容量政策。**都还没拍** |
| 2 | 40 s 截断怎么处理 | 抬上限，还是至少在界面报错（G6，成本极小） |
| 3 | 试听要不要竖线播放头 | 现在只有亮光（erra 选过"只要亮光"，可改） |
| 4 | 上一轮误写进 FL Studio 活实例的四个参数 | `sample_on / sample_level / sample_destination / filter_1_on` —— **仍未获准改回**。动之前问 |

---

## 11. 新任务的开场白（可以直接粘）

> 这个仓库里 SAMPLE / REC / TRANSCRIBE 这一块由你负责。先读
> `docs/HANDOFF_SAMPLE.md`（这一块的交接），再读 `docs/AGENT_START_HERE.md`（怎么在这个
> 仓库开活）。**特别注意 HANDOFF_SAMPLE 第 4 节**：`docs/SAMPLER_PLAN.md` 里关于
> "编辑不发声"的那几条已经过时了，别照抄。开工前先跑
> `python scripts/_acceptance.py` 和 `tools/_zt_out/_light_probe.py` 确认基线还在
> （期望 4/4 与 16/16）。改完走收尾四步，装机等 erra 说。
