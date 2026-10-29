# SAMPLE 这块：现在的样子（2026-10-26）

> 一句话：**三个界面，一个播放器，编辑有一半进引擎、一半只进导出。**
>
> 这份是**现状总结**，不是勘误表。开工流程看 `docs/AGENT_START_HERE.md`，
> 采样器的总计划与分期看 `docs/SAMPLER_PLAN.md`，zone 表与容器看 `docs/SAMPLER_ZONE_PLAN.md`。
> 写这份时 `main @ 297bb74`，工作区干净。
>
> **新（2026-10-29）**：一段录音切成一键一击的 kit 已经有了引擎侧和入口 —— 见
> `docs/SLICE_TO_KIT.md`（`Sample::replaceZones`、`sample action=slice`）。
> 界面上它**故意不在这页**：入口是 TRANSCRIBE 页的 `Cut to kit`（同一个文件
> §4.5），因为判断"这段素材里有什么"要在有波形的地方做。切完**不跳页**，结果行
> 右手是 `Open in SAMPLE` —— 按了才过来并翻开 zone 表。所以这页会长出 35 行
> 用户没手动加过的 zone，那是正常路径，不是被谁改乱了。

---

## 1. 三个界面，一个编辑器

| 界面 | 谁建的 | 干什么 |
|---|---|---|
| **SAMPLE 面板** | `ModuleTrain.h:3572` | 模块列里那一列。装一个采样、划 zone、修它 |
| **REC 页** | `RecordingPage.h:115` | 录 take；录完的 take 用**同一个编辑器**修 |
| **TRANSCRIBE 页** | `TranscribePage.cpp:581` | 按住选区听这一小段 |

前两个是**同一个类** `SampleView`（`Visualisers.h:6136`），REC 是它的 take 模式（`takeMode_`）。
所以改编辑器的手势、绘制、抓手，两边一起变 —— 这是好事，也是坑（第 7 节第 4 条）。

---

## 2. 一个播放器

```
  SAMPLE 面板  ── startSamplePreview()      ─┐
  REC 页 take  ── startTakePreview()        ─┼──> PluginProcessor::samplePreview_
  TRANSCRIBE   ── previewTranscribeSegment()─┘       一个实例、一个缓冲、一个读指针
```

| 事实 | 含义 |
|---|---|
| 只有一个实例 | `PluginProcessor.h:983`。谁最后 `start()` 谁占坑 |
| `setSource()` 顶掉前一路 | 故意的，注释在 `PluginProcessor.cpp:1191-1196` |
| 没有全局仲裁 | 各页自己收手：`SampleView::stopPreview()`（`Visualisers.h:8366`）在松手 / 页面走开 / zone 表接管三处调 |
| 只有 SAMPLE + REC 接亮光 | 读 `samplePreviewPhase()`（`PluginProcessor.cpp:1180`）；TRANSCRIBE 自己 `startTimerHz(30)` 画线 |

**它不是 note。** 在 `processBlock` **末尾**（引擎写完、REC tap **之前**）把 PCM 直接叠进输出块 ⇒
不过效果、不受 master 影响、不转调、不动引擎。硬判据：`volume=0` 和 `sample_on=0` 下播放峰
仍是 **0.62846**（= 源峰 0.89998 × `kGain 0.7`，−4.0 dBFS）。

---

## 3. 现在能做什么

### SAMPLE 面板

| 操作 | 结果 | 进引擎？ |
|---|---|---|
| 拖 wav 到波形上 | 载入到**当前选中 zone**（`proc_.loadSampleFile(file, name, zoneSelected())`，`Visualisers.h:7205`） | ✓ 换 PCM |
| **按住波形空白处** | 试听当前 zone 这一段（干声） | ✗ 只在输出块末尾叠 |
| 拖 **trim in/out** | 改播放窗口 | **✓** `play_start/play_end`（`refreshZoneWindow`，`sample_source.cpp:318`） |
| 拖 **level** | 改 zone 增益 | **✓** zone gain |
| 拖 **fade in/out**、**curve in/out** | 改淡变形状 | **✗ 只进导出** |
| 点名字 pill 左端**圆点** | 开/关 zone map（划区、拖边界、AUTO 均分） | ✗ 改的是内存表 |
| 导出 | 把选中 zone 按编辑写成 wav（`bakeToFile`，`Visualisers.h:7953`） | —— 这里 fade/curve 才生效 |

**七个抓手**（`Visualisers.h:7394`）：`trimIn / trimOut / fadeIn / fadeOut / curveIn / curveOut / level`。

### REC 页

| 操作 | 结果 |
|---|---|
| 录 | take 进编辑器，七根抓手都能用 |
| **按住波形** | 试听，**套 in/out + fade + level**（经 `sampleedit::envelopeAt`，和导出**同一个包络函数**） |
| 录音中（live） | **不能**试听 —— 缓冲正被音频线程写 |

三路各套什么，别"统一"掉：SAMPLE 只套窗口（跟按 note 播一致）；REC 套全套（它是唯一能给出
"导出长什么样"的路径）；TRANSCRIBE 什么都不套（听的是这段音频是什么）。

---

## 4. 现在不能做什么

| 缺 | 现状 | 代价 |
|---|---|---|
| ~~**40 秒以上的文件被静默砍掉**~~ | ✅ **已修（2026-10-27）**：入口直接**拒绝**并把理由送回状态栏（`kMaxZoneSamples` + `refuse()`，`PluginProcessor.cpp:3444-3450`），REC 的 TO SAMPLE 走同一道闸（`RecordingPage.h:547-551`）。`sample_source.cpp:518` 那个 `kMaxSize` 仍在，但已经轮不到它来截断 | —— |
| 按 note 播不套 fade / curve | 引擎侧注释自己写着 "The fades and curves stay export-only" | 要加每样本包络 |
| 没有循环点 | 只有整文件 `sample_loop` + 乒乓 `sample_bounce` | 中 |
| 没有起播偏移 / 反向 / one-shot | 起播只由 `reset_value` 定 | 小 |
| ~~**多 zone 存不进预设**~~ | ✅ **已修（2026-10-28）**：`stateToJson` 写**整张表**（顶层镜像 = row 0 + `zones` 数组），`jsonToState` 见 `zones` 走 `loadZoneTable()`、见不到就逐点读回老字段。容器**按数**：`zoneCount() >= 2` ⇒ 音频落到 `<预设名>_samples/`，保存前问一次 | —— |
| 切片 / 力度层 / round robin | 没有 | —— |

**已修（2026-10-27）：载入不清场。** 单 zone 预设盖到已经有 8 个 zone 的实例上时，
`setZoneSample(0,...)` 只换 zone 0，**zone 1-7 连同旧 PCM、旧键区、旧增益原地留着**，
`publishBank` 重建键盘映射时把它们一起算进去 ⇒ 照样弹得出来；再存盘只写选中那一个 ⇒
杂交体被洗成干净的单 zone，旧数据永久没了。现在 `jsonToState` 读完音频后先
`publishBank(空 Bank)` 再灌 zone 0（`sample_source.cpp:639-666`）。判据与复现见
`tools/zone_reload_test.ps1`（**7 项**，含 B 对照 + "载入后与全新引擎同表"）。

**明确不做**：重叠 zone（第一版）；试听时的竖线播放头（亮光就够了，和按 note 播一致）。

### zone 表：右键菜单与长表（2026-10-28）

| 操作 | 结果 | 进引擎？ |
|---|---|---|
| **表格行上右键** | 菜单：`Split at <该行 root>` / `Delete zone` | **✓** `Sample::splitZone` / `removeZone` |
| **键区图上右键**（sheet 模式才有） | 切点 = **指针下的键** | **✓** 同上 |
| 单 zone 时 | `Delete zone` 灰；切点不在区间内或满 128 行时 `Split` 灰 | —— 判断与引擎的拒绝条件同一组 |
| **滚轮**（在表格上） | 一行一格滚动 | ✗ 只动 `scroll_` |
| 表格右边缘的 3px 竖条 | 滚动位置，`maxScroll()>0` 才画 | ✗ 画的 |

**Split 不复制音频。** 右半拿到的是左半那份 PCM 的**同一个 `shared_ptr`**
（`Bank::data` 是 `vector<shared_ptr<SampleData>>`，`cloneBank()` 只复表），所以拆一个 40 s 的
采样只多一个 `Zone` 结构，不多 54 MB。也因此它必须由引擎做：UI 侧只有长度和采样率
（`zoneSampleLength` / `zoneSampleRate`），拿不到 buffer 去喂 `setZoneSample`。

**`Split` 的三种拒绝**（返回 `-1`，表一行不动）：`key <= low_key`（左半没键）、
`key > high_key`（越过右端）、满 `kMaxZones`。`key == high_key` 是合法的 —— 右半一个键。

**拆完的名字**是 UI 给的：`<原名> b`。引擎不产文案，两行同名是一张读不出来的表。

**">16 个 zone 自动切列表视图"（§4.4 决策 3）的落地与原文不同**：`SampleZoneOverlay` 在本仓
**只有 compact 一种形态**（`ErraSynthEditor.cpp:6561` 是唯一的 `setCompact`），而 compact 下
`mapH()` 恒为 0 ⇒ **这张表从来没有键区图**，每行的 strip 加下面的键盘已经在画键区。所以长表
的诉求由「表格 + 滚动」承接，`mapH()` 里那段密度分支今天没有调用点会走到。

### 预设落盘：一张表 + 按数的容器（2026-10-28，M3）

| 事 | 现在 |
|---|---|
| 存 `.errasynth` | 写 **`name` + 顶层镜像（= **row 0**，不是选中行）+ `zones` 数组（仅当 >1 行）** |
| 存 `.vital` | 同一份 state document，**音频永远内嵌** —— 真 Vital 不认识 sidecar |
| 一个 zone | 不写 `zones`，形状与 M3 之前**逐字节相同**（这是唯一的新旧判据：两份格式共用一个文档，**没有版本号**） |
| **两个 zone 以上** | 音频写到 `<预设名>_samples/zone-<n>.wav`（16-bit，**和嵌入形态是同一批字节**），文档留相对路径 `"file"` |
| 保存时的确认 | **一次**：`PresetBar::startSave`（`ErraSynthEditor.cpp:858`）里 `errasynth && zones >= 2` 才弹，取消则不写任何文件 |
| 载入 | `loadPresetFile()`：有 `file` 引用就 `unfold()` 把音频读回来。**文件缺失 / 不是 16-bit ⇒ 报错**，不是给一个空采样器 |
| 折叠失败 | 不连坐：`externalise()` 只有每个文件都写成功才换文档，失败时写出去的是**完整内嵌**的那份，状态栏说明原因 |

**判据是数，不是体积** —— 用户能预测"一个采样是一份预设，两个以上是一个采样库"，预测不了
"多少 MiB 落盘"。理由和取舍写在 `Source/PresetAssets.h` 的头注释里。

**两个真缺陷是探针逼出来的**（都是"存了就丢"，肉眼看不出来）：
① `writePcm` 从 `buffer()` 首字节写，而 `buffer()` 前面有 `kBufferSamples`(=4) 个零填充 ⇒
每存读一次音频**后移 4 采样、丢尾 4 采样**；判据是"存读两遍是不动点"，只跑一遍会全绿。
② 单 zone 的**键区 / 根音 / 增益从来没存过** —— 只有一个 zone、键区恒 0–127，谁也没发现。


---

## 5. 代码在哪

| 文件 | 关键位置 |
|---|---|
| `Source/SamplePreview.h` | `:66` 类 · `:89` `setSource` · `:116` `start` · `:133` `stop` · `:168` `progress` · `:182` `render` |
| `Source/PluginProcessor.cpp` | `:1046` SAMPLE 试听 · `:1130` take 试听 · `:1180` 相位映射 · `:1189` 转写试听 · `processBlock` 里 `render` 的唯一调用点 |
| `Source/ui/Visualisers.h` | `:6136` `SampleView` · `:6649` `waveArea()` · `:6657` `syncFromEngine` · `:7076` `advanceTrail` · `:7394` `Grip` · `:8276` 试听分流 · `:8366` `stopPreview` |
| `Source/ui/Visualisers.h:5875` | **画的和听的同源点**：拖拽只改 `Edit`，引擎自己算窗口 |
| `Source/ui/SampleEdit.h` | `envelopeAt()` / `levelGain()` / `bakeToFile()` —— 包络的唯一实现 |
| `Source/ui/SampleZoneOverlay.h` | zone map。`evenSpan()` 一处定义三处共用 |
| `Source/PresetAssets.h` | **M3 容器层，纯函数 + 手写 RIFF**。`kFoldAtZones = 2` · `sidecarFor()` · `fold/unfold/externalise()` · `forEachAudioNode()`。不依赖 `juce_audio_formats`，所以 `tools/preset_assets_test` 能单独编它 |
| `Source/PluginProcessor.cpp` | `.errasynth` 存盘走 `stateToStringForFile()`（折叠后 dump），载入走 `loadPresetFile()`（展开后 `loadFromJson`）。两个都在 `VitalEngine` 上，挨着 `stateToString` |
| `Source/ui/ErraSynthEditor.cpp:858` | `PresetBar::startSave` —— **唯一显式确认**的位置：FileChooser 回来、`savePreset` 之前 |
| `Source/ui/RecordingPage.h` | `:115` 建编辑器 · `:475` `finishTake` · `:501` `view_->setTake(...)` |
| `D:/vital/src/synthesis/producers/sample_source.h` | `:69` `struct Edit` · `:118` `struct Zone` · `:309` `refreshZoneWindow`。**改它要重生成补丁**；改 `.h` 后 `C:\osb` 增量构建**不会重编**（build.ninja 写 `D:\vital`、depfile 写 `D:/vital`，斜杠不一致）⇒ 先 `find /d/vital/src \( -name '*.cpp' -o -name '*.h' \) -exec touch {} +` 强推，判据看行为探针不看构建戳 |

---

## 6. 怎么验

音频**不能**走控制口的 analyze/render（fork 里禁用，且引擎非位精）。三层判据：trace 行 → 数字 → 像素。

| 器具 | 项数 | 要 GUI |
|---|---|---|
| `tools/zone_test.ps1` | **88** | ✗ 不需要构建树，可与别的线并行（`-BuildTree <树>` 指到本线的树，否则它链 `C:\osb` 的**旧**归档） |
| `tools/zone_reload_test.ps1` | **7** | ✗ 同上，但它**把 `D:/vital` 的 `sample_source.cpp` 一起编进来**，所以改源码不必先构建（见第 7 节第 7 条） |
| `tools/zone_table_test.ps1` | **37** | ✗ 同上（也编 `sample_source.cpp`）。**整张表**的格式：round-trip、老预设兼容、单 zone 形状、镜像只指向 row 0、越界长度、超 `kMaxZones`、stereo、钳位 |
| `tools/preset_assets_test.ps1` | **18** | ✗ 同上。**容器**：折叠 / 展开逐字节还原、单 zone 不折叠且清残留、缺文件与 24-bit 报错且原文档不动、带 LIST chunk 的 WAV、重存更短的表删掉多余文件 |
| `tools/load_cost_test.ps1` | **不是判据** | ✗ 同上。测**一个 zone 载入要多少**：内存 32 B/帧（mono）/ 64（stereo）、**113 ms/zone（stereo 5 s）**。给"要不要流式"当分母，没有 PASS/FAIL |
| `tools/zone_drag_test.ps1` | **21** | ✗ 同上。**拖拽导出带的是哪一行、落到哪个文件名**：`selectedSamples` 跟着 `selectedZone` 走、`fromSamples` 逐采样逐声道一致且不共享内存、空行长度 0、缓存判据的三个前提（切行/换音频/拖 edit 各自 bump 不 bump 版本）、以及**两行同名不会写出同一个文件**（D8–D13：引擎允许重名 → 每一行都带行号 → 唯一名逐字节不变 → 合法化后比较 → `_edit` 先剥）。不碰 UI —— 手势是 GUI 的，它站的这些事实不是 |
| `_ws/_m2c_density.py`（**未进仓**） | 3 条 trace + 截图 | ✓ 抢鼠标约 3 s |

`zone_test` 的 A17 是 split 的引擎侧（12 条）。UI 侧的菜单**没有**端到端自动化：`PopupMenu` 是
独立顶层窗口，探针拿不到它的坐标（`_ws/_m2c_split.py` 试过，受 150% 下逻辑/物理坐标差 0.75
所限没跑通）。可自动化的部分在 `_m2c_density.py`：右键后 trace 里会出现
`zoneoverlay menu row=.. cut=.. split=on|off delete=on|off` —— 菜单开在**哪一行**、**哪些项可用**
都能断言，只有"点了项之后"那一步没有。
| `tools/_zt_out/_light_probe.py` | **16** | ✓ 亮光（A）+ REC 全链路（B） |
| `tools/_zt_out/_preview_probe.py` | **13** | ✓ 试听本体，含"不是 patch"两条证明 |
| `_ws/_rec_probe.py` | 22 | ✓ REC 链路 |
| `scripts/_acceptance.py` | **4** | ✗ 三件套 |

trace 在 `%APPDATA%/ErraSynth/drag_trace_<pid>.log`，要 `moddrag::traceEnabled()` 才写。
探针、截图都在 `tools/_zt_out/`（**整目录 gitignored**，别 `git add`）。

**`_acceptance.py` 检4 红了先看两件共享状态，都不在代码里：**

1. **`settings.json` 的 `uiScale`。** 检4 要求客户区宽度 **≥1000**，而宽度 = 布局宽 × uiScale。
   2026-10-27 实测：`uiScale=0.75` ⇒ `client=797x554`（永远不达标，报"30s 内没有 ≥1000 的窗口"）；
   临时改 1.0 ⇒ `client=1062x729`，同一份二进制 **4/4 PASS**（窗口 3.56s / 控制口 3.64s）。
   这个文件是全机所有 checkout 共用的，别的线改一次，所有线的检4 一起红。
2. **残留实例。** `kill_all(exe)` 只杀"跑的正是这个 exe 路径"的进程；别的 checkout 的实例还活着时，
   新起的那一个**单实例守卫直接 exit 1**（实测 2.8 s 退出、一个窗口都没有）⇒ 检4 报超时。
   判断办法：先 `Get-Process ErraSynth`，非 0 就先弄清是谁的。

改过 `docs/SAMPLER_ZONE_PLAN.md` 里的 `文件:行` 要跑 `python scripts/_zone_refs_check.py` ——
第 1/2 条是硬失败，第 3 条是启发式（它的"通过"也可能是新出现的谎）。

---

## 7. 七个坑

**1. `upsampleLength()` 骗人。** 上采样层 `insert` 在 vector **头部**（`sample_source.cpp:222`）
⇒ `kUpsampleTimes=1` 时 `buffer()` 是**原始层**。长度用 `originalLength()`、**不乘因子**、
用文件自身采样率。第一版乘了 2 ⇒ 读越界到未初始化内存，peak 报 `3.4028e38`（FLT_MAX）——
按任何阈值都"通过"，实际在放垃圾。

**2. 像素判据先量幅度再定阈值。** 浅色皮肤上这套提亮只动 **~33 luma**。取阈值 18 会在"整屏都亮"
的画面上判"没有亮光"（实测只 84 px 超阈）。先跑一次差分打出 `max / n>阈值 / 正差总和` 再选
（现在是 6）。另外**别用两个时刻代替一段序列** —— 栈采样只有 **1.0 秒**。

**3. 注入鼠标用 `SetCursorPos` + `mouse_event`**，不要 `SendMessage WM_LBUTTONDOWN`（时灵时不灵）。
**右键 up 码不是 down+2**（0x08+2 不是释放）⇒ 右键一直按着，之后每次按下都被当 popup。
第一次按下还会被 click-to-focus 吞掉 ⇒ 先预热一处。

**4. 试听是共享单例。** 加第四路之前先读第 2 节。`setSource()` 顶掉前一路是故意的，但那意味着
"上一页还按着、这一页开始播"会静默换源。

**5. 装机戳不是 git head。** `sync-build.sh` 只复制、不 configure ⇒ 会把上次构建的产物装进去，
md5 全对但 stamp 是旧提交。装机前必须 `scripts/build-line.ps1 -Configure -BuildTree C:\osb`，
装完 `grep -ac '<7位哈希>' <每个落点>` 逐个核。`INSTALLED.json` 的 `head` 会撒谎。

**6. 负对照很便宜。** 把改动临时改回旧行为、重建、跑探针，确认**恰好那几条红、其余全绿**。
两次构建 ~35 s/次。本块实测：去掉亮光与 take 分流 ⇒ 恰好 6 条红（A2/A3/B5/B6/B8/B9），
其余 10 条照绿，**包括"照样有声"那两条** —— 这才把"亮光坏了"和"探针没按到"分开。

**7. `tools/zone_test.ps1` 量的是"上次构建"，不是你刚改的源码。** 它只编 `zone_test.cpp`，
其余符号链接 `C:\osb` 的 `ErraSynthProducers.lib`。改 `D:/vital` 的 `.cpp` 之后直接跑它，
**加的代码一行都没进去** —— 2026-10-27 实测：清场写完、探针仍报 `zoneCount=3`，白查一轮。
要么先构建，要么用 `tools/zone_reload_test.ps1`（它把 `sample_source.cpp` 编进 obj，
链接器就不会再从 `.lib` 里拉那一个成员；若哪天失效，症状是 `LNK2005`，不是错答案）。

---

## 8. 别照抄旧文档这四句

它们写的时候是对的，现在不是了：

| 旧话 | 现在 |
|---|---|
| 「界面上的 trim / fade / level 不发声」 | 只对 **fade / curve** 成立。`in/out` 和 `level_db` 已经进引擎（`sample_source.h:55-60` 自己写着） |
| 它引的 `sample_source.h:44-45` | 现在指向别的内容，`struct Edit` 在 **`:69`** |
| 「zone 编辑 UI 放 `PanelLayouts.h:183`」 | 那里根本没有 SampleView，见第 1 节 |
| 「zone_test 57 项」 | **88 项**（另有 `zone_reload_test` 7 / `zone_table_test` 37 / `preset_assets_test` 18） |

---

## 9. 待 erra 拍板

| # | 事 |
|---|---|
| 1 | `SAMPLER_PLAN.md` 的 **D1–D4**：先做不碰格式的那半，还是直接上 zone + 容器 |
| 2 | 40 秒截断：抬上限，还是至少在界面报错 |
| 3 | 试听要不要竖线播放头（现在是只有亮光） |

---

## 附：新任务的开场白

> 这个仓库里 SAMPLE / REC / TRANSCRIBE 这一块由你负责。先读 `docs/HANDOFF_SAMPLE.md`
> （现状总结），再读 `docs/AGENT_START_HERE.md`（怎么在这个仓库开活）。
> 开工前跑 `python scripts/_acceptance.py` 和 `tools/_zt_out/_light_probe.py` 确认基线还在
> （期望 4/4 与 16/16）。改完走收尾四步，装机等 erra 说。
