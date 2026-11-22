# ErraSynth FX：独立效果器插件的评估与作业指导

> 2026-11-22。目标：在不动合成器的前提下，做出一个**只有效果链**的插件（Serum / Serum FX 的关系），
> 挂到宿主的插入槽里处理输入音频。
> 本文只做评估和路线，不写代码。所有数字都在本机量过，命令附在 §8。

---

## 0 一句话结论

**能做，而且 DSP 侧已经做好了一半——`vital` 上游本来就有一个 `effects_engine` 版本的 `SoundEngine`，
它的入口就是 `processWithInput(audio_in, n)`；`SynthBase::processAudioWithInput` 也已经接好，
只是从来没有被调用过（我们代码里 0 个调用点）。**

真正的工作量不在音频，在三处**壳**：

| 处 | 现状 | 工作量 |
|---|---|---|
| 插件外壳 | 只有输出总线、`IS_SYNTH TRUE`、VST2 分类 Synth、AU 类型 MusicDevice | 小（一个目标 + 模式宏） |
| 打包链 | `pack-release.sh` / `.iss` / 桌面脚本全写死 `ErraSynth` 一个产品 | 中（参数化 ~1–2 天） |
| 界面 | 10 页里只有 FX 一页对 FX 版有意义，其余 9 页是合成器 | 中（页面白名单，3–5 天） |

**真正的技术障碍只有一个**：`vital` 里有两个同名的 `SoundEngine` 实现，现在两个 `.obj` 都躺在
`ErraSynthEngine` 档案里、靠链接顺序决定谁生效（CMakeLists.txt:229–245 已经把这个坑写死了）。
FX 版要的正好是**现在不生效的那一个**。§4 给的是不修改 `vital` 源码就能把它换过来的做法。

---

## 1 边界：这份文档不管什么

`docs/` 里已经有三份 FX 文档，它们的对象是**合成器里的踏板板**，不是独立插件：

| 文档 | 管什么 | 与本份的关系 |
|---|---|---|
| `FX_REDESIGN_PLAN.md` | 踏板页的重设计（版面、卡片、抽屉） | FX 版会复用它的成果，不重复设计 |
| `FX_VISUALS_AUDIT.md` | 十个踏板的可视化审计（频谱、曲线、AB 图） | 同上 |
| `FX_AUDIT_REPORT_20261011.md` | 效果器**声音**层面的审计 | 与本份无关 |
| **本份** | **独立 FX 插件的可行性、架构、分期、验收** | 唯一一份 |

也不管：合成器本身的任何改动（除 §4.2 那一个 `#if` 组）。

---

## 2 已测出的硬事实

### 2.1 DSP 侧：FX 通路是现成的，而且一直没通电

| 事实 | 证据 |
|---|---|
| 上游有一个纯效果版的 `SoundEngine` | `/d/vital/src/synthesis/effects_engine/sound_engine.cpp`，398 行 |
| 它的入口就是「外部音频进」 | 同文件 :237 `void SoundEngine::processWithInput(const poly_float* audio_in, int num_samples)` |
| 它里面没有振荡器、没有 voice handler | 构造函数只装 `ReorderableEffectChain` + `EffectsModulationHandler` + `Upsampler`（:84–110） |
| `SynthBase` 已经有一条输入通路 | `/d/vital/src/common/synth_base.cpp:599` `engine_->processWithInput(input_buffer, samples)` |
| 声明也在 | `synth_base.h:165` `processAudioWithInput(...)` |
| **但 `Source/` 里 0 个调用点** | `grep -rn processAudioWithInput Source` 只命中两行注释 |

也就是说：**「让外部音频过效果链」这件事，代码已经写好了，只是从来没人调用。**
这不是我推测的架构，是仓库里已有的两条实现。

### 2.2 插件外壳：现在 100% 是按合成器声明的

| 位置 | 现在 | FX 版要什么 |
|---|---|---|
| `PluginProcessor.cpp:366` | `BusesProperties().withOutput("Output", stereo, true)` —— **只有输出，没有输入** | 加 `withInput("Input", stereo, true)` |
| `CMakeLists.txt:53` | `IS_SYNTH TRUE` | `FALSE` |
| `CMakeLists.txt:54` | `NEEDS_MIDI_INPUT TRUE` | 建议保留 TRUE（mod wheel 还能驱动 FX 的调制，见 §5-4） |
| `CMakeLists.txt:66` | `VST2_CATEGORY kPlugCategSynth` | `kPlugCategEffect` |
| `CMakeLists.txt:68` | `AU_MAIN_TYPE kAudioUnitType_MusicDevice` | `kAudioUnitType_Effect`（macOS 未发，先写对） |
| `CMakeLists.txt:50–57` | `PRODUCT_NAME "ErraSynth"`、`PLUGIN_CODE Opsn`、`BUNDLE_ID com.erraticer.errasynth` | 全部要另一套，**`PLUGIN_CODE` 必须不同**（宿主按 厂商码+插件码 缓存，撞了 FL 会把两个当同一个） |

一个顺带的好消息：**bypass 不用写**。今天 `getBypassParameter()` 有（`PluginProcessor.h:108`），
`processBlock` 里也认（`PluginProcessor.cpp:5793`），而 JUCE 的默认 bypass 实现是
「清掉主输入通道之后的所有输出通道」（`JUCE/.../juce_AudioProcessor.cpp:595–605`）。
今天没有输入通道 ⇒ 全部清空 = 静音；**加了输入总线之后同一段代码自动变成直通**。
它前面那句 `jassert(getLatencySamples() == 0)` 也成立，见 2.7。

### 2.3 参数面：874 个名字里，效果链占 134 个（15.3%）

用项目自己的工具量的（`tools/param_coverage.py` 的 `engine_names()`，解析引擎参数表）：

| 效果 | 参数数 | | 效果 | 参数数 |
|---|---:|---|---|---:|
| compressor | 21 | | phaser | 10 |
| filter_fx | 20 | | flanger | 9 |
| reverb | 14 | | distortion | 8 |
| eq | 14 | | `effect_chain_order` | 1 |
| delay | 13 | | **合计** | **134** |
| chorus | 12 | | 占比 | **15.3%** |
| frequency_shifter | 12 | | | |

每个效果都自带 `<名字>_on`（上面已经算在里面）。

**关键机制**：`createBaseControl(name)` 是从**全局参数表按名字**取默认值并注册的
（`framework/synth_module.cpp:26` `Parameters::getDetails(name).default_value`），
所以 FX 版只要构造出 `ReorderableEffectChain`，这 134 个控制**自动就在控制口里**，
不需要另写一张参数表，也不会把 740 个合成器参数带进来。
**这一条是整份评估里最省事的一点。**

（对照：参数表 874 个名字 / 运行期 852 个控制，这是 `PRODUCT_BRIEF` 里已经定死的对外口径。）

### 2.4 界面：10 页里 1 页有用

`ErraSynthEditor.cpp:7372–7387` 的 `place()` 列表：

```
AI · OSC · SAMPLE · FX · MODULES · MATRIX · ROLL · REC · TRANSCRIBE · PRESETS
```

对 FX 版：**FX 是本体**；PRESETS 可能要；MODULES 是差异化（见 §5-2），其余六页无意义。

规模：

| 文件 | 行数 | FX 版怎么用 |
|---|---:|---|
| `Source/ui/FxPedals.h` | 3934 | **整页复用**。已按 10 个效果器 + 拖拽改链序 + 卡片抽屉做完 |
| `Source/ui/PanelLayouts.h` | 1247 | 复用（踏板的参数分组全在这里，`claimedParams()` 从它推出来） |
| `Source/ui/ErraSynthEditor.cpp` | 8890 | 只复用**壳**（顶栏、皮肤、SIZE、MASCOT），页面用白名单 |
| `Source/ui/ControlCells.h` | 3063 | 复用 |
| `Source/*.cpp`（21 个） | 131575（含头） | 大部分要 `#if` 掉或原样编过 |

`FxPedalsPage` 对处理器的耦合只有 14 处 `ErraSynthAudioProcessor` 引用（其中 5 处 `proc_.`），
**可搬运性很好**——这也是「复用而不是重画」的底气。

### 2.5 打包链：一个产品写死到底

FX 版不是多一个 exe，是多一条**发布链**：

| 位置 | 写死的东西 |
|---|---|
| `pack-release.sh:11` | `C:/osb/ErraSynth_artefacts/Release` |
| `pack-release.sh:93–94` | 三个产物文件名 `ErraSynth.exe` / `ErraSynth.dll` / `ErraSynth.vst3` |
| `pack-release.sh:105–106` | `VST3/ErraSynth.vst3` 目录名 |
| `installer/*.iss:106` | `#define AppName "ErraSynth"` |
| `installer/*.iss:113` | `AppId={{8E3A2C41-...}}` —— 同一个 GUID 会**升级覆盖**同一份安装，必须先分家 |
| `_ws/_make_desktop_package.py` | 按 `ErraSynth_v*_<hash>_*` 找目录 |
| `scripts/install-vst.sh` | 装到 `D:/errasynth/`，写 `INSTALLED.json` 的 `line` |

第二目标 `ErraSynthFX` 的构建产物目录会是 `ErraSynthFX_artefacts/`，所以脚本参数化是够的
（一个 `ERRA_PRODUCT` 变量 + 一版新的 `.iss`），但**必须新 AppId、新安装目录**，
否则装 FX 版会把合成器卸掉。

### 2.6 真正的技术障碍：两个 `SoundEngine` 争一个符号

`CMakeLists.txt:229–245` 原文已经把这个坑写死了，摘录要点：

- `effects_engine/sound_engine.cpp` 只覆写 `processWithInput()`；
- `synth_engine/sound_engine.cpp` 只覆写 `process()`；
- **两个都叫 `vital::SoundEngine`**，都进了同一个 `ErraSynthEngine` 静态档案（:786–791）；
- `lib.exe` 不拒绝重复符号，**最终链接取谁由顺序决定**——今天取的是 synth 那个。

⇒ FX 版要的就是「另一个」。**不能靠改一行代码做到，必须让 FX 目标链接另一份 `.obj`。**
§4.1 给的是不动 `vital` 源码的做法。

### 2.7 延迟：0 采样，不需要 PDC

| 环节 | 实现 | 结论 |
|---|---|---|
| `Upsampler` | 零阶保持复制（`filters/upsampler.cpp:29–40`，逐样本复制 `oversample_amount` 次） | **无延迟** |
| `Decimator` | 级联 IIR 半带（`filters/decimator.cpp`） | 无固定延迟（有相位失真，不是 PDC 问题） |
| 全工程 | `grep -rn getLatency /d/vital/src` **零命中** | 合成器从来没报过延迟，也没人需要 |

⇒ FX 版插进宿主不需要 `setLatencySamples`，JUCE bypass 的 `jassert` 也不会响。

**但要顺手记一笔质量事**：ZOH 上采样 + IIR 下采样是很便宜的 2× 过采样，谐波镜像会漏。
在合成器里被音符掩蔽，**在 FX 版处理整条混音时会更容易听出来**（尤其 distortion / frequency_shifter 前面）。
§5-6 把它列为待拍板的默认值问题。

---

## 3 三条路线，推荐 A

| 路线 | 做法 | 工作量 | 风险 | 维护 |
|---|---|---|---|---|
| **A（推荐）** | **同一份源码、两个 `juce_add_plugin` 目标、`ERRA_FX_ONLY` 编译定义 + 把两个 `sound_engine.cpp` 拆进两个薄档案** | 6–9 天 | 中：一个类编两遍，`#if` 要收干净 | 低：一处改动两边都吃到 |
| B | 新写一个 `FxEngine`（自己 new 链 + 调制 + 过采样），完全不碰 `SoundEngine` | 10–14 天 | 高：等于把 `effects_engine` 那 398 行抄进自家树，上游修一次要跟一次；而且丢掉 `SynthBase`（参数表、存取、调制库）就得重造 | 高 |
| C | 从码库另开一个 fork | 不可控 | 高：两份 UI / 两份插件壳，半年后必然分叉 | 极高 |

**为什么 A 是对的小结**：因为 §2.1 已经把 DSP 做完了、§2.3 的参数是「构造即得」、
§2.4 的界面可以整页搬。所有便宜的地方都在 A 上；B 唯一的优势是「不碰合成器 DLL」，
但 A 的做法里合成器目标**链接的档案一个字节都没变**（§4.1 只是把文件挪了归谁管），
所以这个优势不存在。

---

## 4 实施：四个阶段，每段都有判据

### P0 证据实验（0.5 天，先做这个再谈工期）

**目的**：证明「FX 目标里 `processWithInput` 真的被调用、音频真的过链」，而不是"看起来编译过了"。
`CMakeLists.txt:229–245` 那个坑的惨痛之处正是**编得过、链得过、声音是空的**。

做法（最小闭环，先不要界面）：

1. CMake 里加第二个目标 `ErraSynthFX`（`IS_SYNTH FALSE`、新 `PLUGIN_CODE`、`FORMATS Standalone` 先只出 standalone）；
2. 拆薄档案：
   - `ErraSynthEngineSynth` = `synthesis/synth_engine/sound_engine.cpp` **+ `common/synth_base.cpp`**
   - `ErraSynthEngineFx` = `synthesis/effects_engine/sound_engine.cpp` **+ `common/synth_base.cpp`**
   - 共享档案 `ErraSynthEngine` 里把这两个文件**移出去**（其余 95 个 vital `.cpp` 不动）
   - 两个插件目标各链一个薄档案；`target_include_directories` 里让 `sound_engine.h` 解析到各自那份
   （`common/synth_base.cpp` 编两遍是这个方案的关键：它是唯一碰 `SoundEngine` 构造和 `process` 的地方，
   编两遍就不用给 `vital` 打 `#if` 补丁）
3. FX 版 `processBlock` 只做三件事：把输入读成 `poly_float` 布局 → `vital->processAudioWithInput(...)`
   → 写回。注意 `SynthBase::writeAudio`（`synth_base.cpp:603`，布局 `poly_float::kSize * i + channel`，见 :609）的输出布局是
   `poly_float::kSize * i + channel`，读入必须按同一个布局摊开，不能按 JUCE 的交错直接喂。

**判据（缺一不可）**：

| # | 判据 | 怎么验 |
|---|---|---|
| 1 | 控制口里只有效果参数 | `hello.controls` 里 `chorus_`/`reverb_`/… 在，`osc_1_`/`filter_1_` 不在 |
| 2 | 参数数量级对 | 数量应在 134 附近（+调制相关），**不是 852** |
| 3 | 音频真的过了链 | 输入正弦 → 开 reverb（`reverb_on=1`, `reverb_dry_wet=1`）→ 输出有尾巴；`reverb_on=0` 时是干净的直通 |
| 4 | 直通是干净的 | 全效果 off 时，输入输出做 null test，残差应为 0（这一步能抓出布局读错的 bug） |
| 5 | 链序生效 | 改 `effect_chain_order`（拖踏板）→ 听到顺序变化 |

P0 不通过就不要进 P1，先解决（很可能就是 §2.6 的链接顺序）。

### P1 插件壳（2–3 天）

| 事 | 细节 |
|---|---|
| 总线 | `withInput("Input", stereo, true)`，只在 `ERRA_FX_ONLY` 下加（`PluginProcessor.cpp:366`） |
| `processBlock` | FX 模式下走 2.1 的通路；`processBlockBypassed` 保持不写（§2.2 已论证会自动直通） |
| 主机时钟 | 保留：`beats_per_minute` 喂给链（延迟/合唱要靠它同步） |
| `#if` 清单 | 32 处 `vital->getEngine()` 里合成器独有的要挡掉：voice handler、`setTuning`、wavetable、采样、piano roll、`NoteSequencer`、`TakeRecorder`、`SamplePreview`、TRANSCRIBE、AI 页。**做法是挡在调用点上，不要去改 `SynthBase`** |
| MIDI | 建议 `NEEDS_MIDI_INPUT TRUE`，但**不吃音符**；只让 CC/mod wheel 驱动调制。这样 FX 里也能用 mod wheel 扫 cutoff |
| 状态 | `load_save` 按控制表写盘 ⇒ FX 版存出来天然只有效果参数。加载完整合成器预设时，效果部分照常生效，其余忽略——**这个行为要写进文档**，会有用户这么用 |
| 控制口 | 保持开启。`instances/<pid>.json` 里的 `app` 字段建议写 `ErraSynthFX`，不然 `tools/errasynth.py instances` 分不清两个产品 |

**判据**：①REAPER/FL 插入槽能挂、能直通、能 bypass；②`INSTALLED.json` 不冲突；③两个产品同时装着时，
宿主插件列表里出现两条且互不顶替。

### P2 界面（3–5 天）

推荐**复用壳 + 页面白名单**，不重画：

1. `place()` 那段（`ErraSynthEditor.cpp:7372–7387`）在 `ERRA_FX_ONLY` 下只放 `FX`（+ 可选 `MODULES` / `PRESETS`）；
2. 顶栏保留：皮肤、SIZE（五档缩放是这个产品的既有资产）、MASCOT（可选）；
3. 页面构造处同样加 `#if`，别只挡 `place()`——挡漏了就是「不可见但仍然建了一个 AI 页、还在跑线程」；
4. **不要**为了好看去改 `FxPedals.h` 的版面——那是 `FX_REDESIGN_PLAN` 的地盘。

真正需要新写的只有：产品名/副标题、`SIZE` 记住的两档默认值（FX 版更宽矮更合理）、
以及「没有输入信号」时的空状态提示（合成器不需要，FX 版必须有：用户挂上去没接音频会以为插件坏了）。

**判据**：①1060×701 在 75%/100%/125% 下都不裁；②FX 页所有 134 个参数都能摸到（含 MORE 里那 23 个
`*_sync/_tempo/_style`，它们在 `param_coverage.py` 的 MORE 清单里）；③皮肤切换后无残留旧色。

### P3 打包（1–2 天）

1. `pack-release.sh` 抽 `PRODUCT`（目录名、三个产物名、`VST3/<name>.vst3`）；
2. 新 `.iss`：**新 AppId GUID**、`AppName "ErraSynth FX"`、安装目录 `{autopf}\ErraSynth FX`、
   VST3 目录 `ErraSynth FX.vst3`；
3. `_make_desktop_package.py` 接产品参数；
4. 装机脚本：FX 版落 `D:/errasynth-fx/`，`INSTALLED.json` 的 `line` 写 `fx`。

**判据**：①装 FX 版后合成器仍在、版本号不变；②卸载 FX 版不动 `D:/errasynth`；
③三个二进制 md5 对构建树（和合成器那套一样的四步）。

---

## 5 需要你拍板的七件事

| # | 问题 | 选项与代价 |
|---|---|---|
| 1 | **产品名** | `ErraSynth FX`（最稳）/ `ErraFX`（短，但和 ErraSynth 的关联弱）/ 其他 |
| 2 | **带不带 MODULES 页** | 带 = 用户能在 FX 版里挂自己的 wasm 模块（Serum FX 没有，这是差异点，+1 天）；不带 = 更纯净，少一条崩溃面 |
| 3 | **带不带 MATRIX（调制矩阵）** | 带 = FX 参数可被 LFO/包络调制（很值，但 MatrixPage 要一起过 `#if`，+1.5 天）；不带 = 只有手拧 |
| 4 | **要不要 MIDI** | 要 = mod wheel/pitch bend 能驱动 FX；不要 = `NEEDS_MIDI_INPUT FALSE`，更接近 Serum FX |
| 5 | **预设格式** | 共用 `.errapreset`（能读合成器预设、只吃效果部分）/ 新开 `.errafx`（干净但要另写存取） |
| 6 | **FX 版默认过采样** | 1×（干净、CPU 低，推荐）/ 2×（和合成器一致，但 ZOH 镜像在整轨上更明显，§2.7） |
| 7 | **是否也出 VST2** | VST2 逐文件列在 `.iss` 里，多一个文件；宿主兼容性上 VST3 已够（和合成器同一套判断） |

---

## 6 风险表

| 风险 | 判据（出问题长什么样） | 处置 |
|---|---|---|
| 链接拿到错误的 `SoundEngine` | 编译链接全过，但 `processWithInput` 里是 `VITAL_ASSERT(false)` 的空实现 → 输出全 0 | P0 判据 3/4；必要时 `dumpbin /symbols` 看两个 `.obj` 谁被拉进来 |
| 输入布局读错 | 声音有但糊/半速/单声道，null test 残差不为 0 | P0 判据 4 |
| 挡页面挡漏 | FX 版后台还在跑 AI 线程 / 采样分析 | 在 `ERRA_FX_ONLY` 下 grep 一遍构造点，不止看 `place()` |
| 宿主缓存混淆 | FL 里挂 FX 版，打开的是合成器 | `PLUGIN_CODE`/`BUNDLE_ID`/`.iss` AppId 三处都验过 |
| 装 FX 版卸掉合成器 | 安装向导把 `D:/errasynth` 清了 | 新 GUID + 新目录，P3 判据 1 |
| 编译时间翻倍 | 冷构建时间 ×2 以上 | 共享档案不重编，只有 `Source/` 21 个 TU 编两遍，预期 +15–25%（P0 顺手记一下） |

---

## 7 别踩的坑（这个仓库已经踩过的）

1. **别把 `synth_engine/` 当死代码删掉**（CMakeLists.txt:229–245）：会编过、链过、参数从 786 掉到 684，无声无息。
2. **别只 `touch` 单个 `.cpp`**：inline 头里的实现可能在别的 TU 里链接到旧版，改头要整批 touch。
3. **改 `D:/vital` 的 `.h` 后增量构建不重编**（`D:\vital` vs `D:/vital` 斜杠不一致）——
   本项目 P0 方案**不需要改 vital**，但万一动了，必须
   `find /d/vital/src \( -name '*.cpp' -o -name '*.h' \) -exec touch {} +`。
4. **日志落在仓库根会让构建戳变 `DIRTY 1`**，打包前被 `pack-release.sh` 拒收——日志一律进 `_zt_scratch/`。
5. **`_build.txt` 被占用会静默失败却照编**——用自起的日志名。
6. **`INSTALLED.json` 是 utf-8-sig（带 BOM）**，回写别改编码。

---

## 8 可照抄的命令

```bash
# 仓库（注意不是 D:/errasynth，那是装机落点）
R=/c/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth

# 参数面：134 / 874，以及 MORE 里那 23 个效果参数叫什么
cd $R/tools && python -c "
import collections, param_coverage as pc
names = pc.engine_names(); fx=('chorus','compressor','delay','distortion','eq','filter_fx','flanger','phaser','reverb','frequency_shifter','effect_chain_order')
c=collections.Counter()
for n in names:
    for p in fx:
        if n==p or n.startswith(p+'_'): c[p]+=1; break
print(len(names), dict(c), sum(c.values()))"

# 界面规模
cd $R && wc -l Source/ui/FxPedals.h Source/ui/ErraSynthEditor.cpp Source/ui/PanelLayouts.h

# P0 验收（控制口）—— 装好的 FX 版起来之后
cd $R/tools && python errasynth.py info          # 看 controls 数
cd $R/tools && python errasynth.py list --prefix reverb
cd $R/tools && python errasynth.py set reverb_on 1
cd $R/tools && python errasynth.py set reverb_dry_wet 1

# 构建（和合成器完全同一条线，只换目标名）
powershell -File scripts/build-line.ps1 -BuildTree C:\osb -Target ErraSynthFX_All -Configure -Log <自起名>
```

---

## 9 与合成器的关系（写给人看的一句话）

**合成器不许因此变差。** 本方案里合成器目标的编译单元、链接的档案内容、参数表、界面都没有变化——
唯一被动过的是 CMake 里「`sound_engine.cpp` 归哪个档案管」这一件事，而它被两个目标分别验证（P0 判据 + 合成器回归）。
P3 之后两套产品共用一份 `Source/`，但发布、安装、`INSTALLED.json` 三条路径各自独立。
