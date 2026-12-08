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

⇒ 当时的结论是「FX 版插进宿主不需要 `setLatencySamples`」。**P0 实测把这个结论推翻了一半**，
见 §10-3：空链直通实测 **2 采样**（48 kHz 下 0.042 ms），而且不是纯延迟——冲激的拖尾能量
占早段 4.6%，是 `Decimator` 级联 IIR 的色散。2 采样不报给宿主不会造成可听的相位错位，
但「0 延迟」这个说法不能再写进文档。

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
2. **薄档案（P0 已按这个做，比原方案小一档）**：
   - `ErraFxEngine` = `effects_engine/*.cpp` + `common/*.cpp` + `Source/fx/FxEngineShim.cpp`，
     **排在 `ErraSynthEngine` 之前**链接；`ErraSynthEngine` **一个字节都不用动**。
   - 原来估计要把 `common/` 和两个 `sound_engine.cpp` 一起搬出去、再各编一份。实测发现：
     `lib.exe` 里两个 `sound_engine.obj` 本来就在互相覆盖（打包时刷 46 条 `LNK4006`，
     这是既有现象），所以「换个档案 + 排前面」就够，不必重排现有档案。
   - 唯一真正缺的符号只有两个：`getFrequencyShifterMemory` /
     `getFrequencyShifterMemoryRate`（`effects_engine/sound_engine.h` 里声明、只有
     `synth_engine` 那份定义，fork 注释自己也写了这点）。**不补这两个，链接器会去
     `ErraSynthEngine` 里把 synth 版 `SoundEngine` 拉进来，而这两个对象没开 `/Gy`，
     撞车是 `LNK2005` 而不是「忽略第二个」。** shim 就是为此存在的。
   - `common/` 在 `ErraFxEngine` 里再编一份目前**是冗余的**（两侧看到的 `sound_engine.h`
     都是 effects 那份，目标码字面相同）。它变得必要，是在 §10-4 那个既有 bug 被修掉之后。

   FX 版 `processBlock` 只做三件事：把输入读成 `poly_float` 布局 → `vital->processAudioWithInput(...)`
   → 写回。**输入布局：lane 0 = L、lane 1 = R、lane 2/3 必须清零**。
   注意 `SynthBase::writeAudio`（`synth_base.cpp:603`）的输出布局是
   `poly_float::kSize * i + channel`；`poly_float(l, r)` 会把 L/R 复制进 lane 2/3，
   实测直通增益变 1.98 且带串音（§10-3），别用那个构造函数。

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

---

## 10 P0 实测结果（2026-11-22）

做法与本文 §4 略有调整，理由见 §4.2：没有动 `ErraSynthEngine`，只加了一个薄档案
`ErraFxEngine`（`effects_engine/*.cpp` + `common/*.cpp` + `Source/fx/FxEngineShim.cpp`）
排在它前面，再配一个控制台探针 `Source/fx/FxProbe.cpp`（`-DERRA_FX_PROBE=ON` 才编，
不是产品）。探针走的是产品将来要走的同一条路：`SynthBase::processAudioWithInput`。

### 10-1 判据全过

| # | 判据 | 实测 | 结果 |
|---|---|---|---|
| 1 | 控制口里只有效果参数 | 685 个控制，其中效果参数 128；非效果部分是 `modulation` 320 / `lfo` 96 / `env` 54 / `filter` 32 / `random` 32 / `macro` 4 …；`osc_*`/`sample_*`/`sub_*` **零** | ✅ |
| 2 | 数量级不是 852 | 685（不是 852，也不是 786）。**这个数字对得上 CMakeLists 里「排除 synth_engine 后掉到 684」那条记录** | ✅ |
| 3 | 音频真的过了链 | 100% wet 混响，输入停后 0.25–0.65 s 窗口 rms 2.08e-2；同一窗口关掉混响是 **0.000** | ✅ |
| 4 | 直通干净 | 单驱左：增益 1.9996、串音 **0.000e+00**、残差 1.5%（440 Hz）；单驱右对称 | ✅ |
| 5 | 链序生效 | `effect_chain_order` 0 vs 3628799，输出平均差 1.007（rms 1.333 vs 1.470） | ✅ |

引擎身份怎么认：`getWavetable(0)` / `getSample()` 在 effects 版里是 `return nullptr`，
synth 版走 `voice_handler_`。**不要拿 `getLfoSource` 当判据**——effects 版同样实现它
（`modulation_handler_->getLfoSource()`），返回的是真实对象。

### 10-2 三条必须记住的数字

| 事 | 数 |
|---|---|
| 空链直通时延 | **2 采样**（48 kHz 下 0.042 ms），100 Hz / 1 kHz 都稳定在 2 |
| 直通残差 vs 频率 | 100 Hz 1.7e-3 → 1 kHz 1.7e-2 → 5 kHz 2.0e-2（随频率涨 ⇒ IIR 相位，不是延迟） |
| 冲激响应 | 峰值在第 3 个样本，15 样本之后仍有 2.25e-3 的能量（早段 4.9e-2 的 4.6%） |

`volume` 也不是 dB：最大 7399.44 实测 **+6 dB（增益 2.0000）**，默认 5473.04 正好 **−6 dB（0.5000）**，
**unity 在 6400.2**（二分实测）。FX 版的默认音量要用这个值，不要用 `max`。

### 10-3 踩到的坑（都会写进技能库）

1. **`poly_float(l, r)` 不能用来打包输入**：它把 L/R 复制进 lane 2/3，链路当第二对立体声处理，
   直通增益变 1.98 并带串音。必须 lane 0=L、lane 1=R、lane 2/3=0。
2. **测量要丢掉第一轮**：`allEffectsOff` 是一次参数变更，模块的平滑器在头几十毫秒还在爬，
   不丢掉这一轮会把 1.5% 的斜坡算成布局错误。
3. 探针链接 `SynthBase` 会拖进 `SynthGuiInterface` → `FullInterface`，所以探针必须也编
   vital 那 5 个 `unity_build/interface_*.cpp`，并且要带 `JUCE_MODAL_LOOPS_PERMITTED=1`
   （主目标是 PUBLIC 带的，探针得手动加，否则 `AlertWindow::showNativeDialogBox` 找不到）。

### 10-4 既有 bug（2026-11-22 已修）

`synth_base.cpp` 编译时看到的是 **`effects_engine/sound_engine.h`**（因为 `VITAL_SYNTH_DIRS`
是字母序，`effects_engine` 排在 `synth_engine` 前面），而产品链的是 **synth 版** `SoundEngine`。
两个类的成员差一个指针（synth 多 `output_total_`）。

**实测数字**（`dumpbin /disasm` 抓 `operator new` 前的立即数，不是按成员推算）：

| 档案 | 修前 | 修后 |
|---|---|---|
| `ErraSynthEngine/common/synth_base.obj` | `1C0h` = **448** | `1C8h` = **456** |
| `ErraFxEngine/common/synth_base.obj` | `1C0h` = 448 | `1C0h` = 448 |

⇒ 合成器产品里每个 `SoundEngine` 少申请 8 字节、按 456 的布局写，属实是越界写；
至今没炸只是 malloc 的 16 字节对齐兜住了。差 8 字节与推算一致。

**修法**（已落地，`CMakeLists.txt`）：

- 新增 `ERRA_SYNTH_ENGINE_HEADER` / `ERRA_FX_ENGINE_HEADER` 两个变量；
- `erra_add_engine_library()` 增加可选参数 `ENGINE_HEADER <dir>`，该目录排在 include 列表**最前**，
  决定裸 `#include "sound_engine.h"` 落到哪一份；不传默认 synth 版（安全侧）；
- `ErraFxEngine` 显式传 effects 目录，`ErraSynth` 主目标与 `ErraSynthEngine` 走默认；
- **不改 GLOB 顺序** —— 改了会把 FX 产品弄坏，方向正好相反。

覆盖的 19 个裸 `#include "sound_engine.h"`：`common/` 4 个（`load_save` / `midi_manager` /
`synth_base` / `synth_gui_interface`）、`interface/editor_sections/` 3 个
（`bend_section` / `equalizer_section` / `full_interface`）、`Source/` 12 个
（`PluginProcessor`、10 个 `ControlServer_*`、`ui/Visualisers.h`）。

验证：`ErraSynth_All` 258/258 `exit=0`；`ErraFxProbe` 重跑 P0 五条判据全绿
（控制 685 / 效果 128、混响尾巴 2.078e-2、串音 0、直通增益 1.9996、链序差 1.007）。

### 10-5 已拍板（2026-11-22）

| # | 问题 | 结论 |
|---|---|---|
| 1 | 产品名 | **ErraSynth FX** |
| 4 | MIDI | **保留** `NEEDS_MIDI_INPUT TRUE`，只吃 CC / 弯音轮，不吃音符 |
| 5 | 预设格式 | **共用 `.errapreset`**，读合成器预设只吃效果部分（此行为要写进用户文档） |
| 2 | 页面 | 待定——参考 Serum 2 FX 后重新评估（见 §10-6） |
| 3 | MATRIX | **建议改判为必带**（Serum 2 FX 把 LFO/ENV/macro 全套留在界面上） |
| 6 | 过采样默认 | 待定，但 1× 下干路已有 2 采样时延 + IIR 色散，2× 只会更明显 |
| 7 | VST2 | 待定 |

### 10-6 Serum 2 FX 观察（2026-11-22，界面截图）

- 它**保留整壳**：OSC / MIX / FX / MATRIX / GLOBAL 五个 tab 全在，只是振荡器不发声。
- 预设条带 **ARTIST / DESC**，工厂预设直接可用 ⇒ 吃同一套预设库，印证 §10-5-5。
- 底部调制条常驻：MACROS 1–8 + ENV 1–4 + LFO 1–6 + VELO，带波形编辑器与 BPM/RETRIG/FREE/ENVELOPE。
- 左侧效果浏览器按 **MAIN / BUS 1 / BUS 2** 三条总分组，每行一对按钮（bypass / 删除）。
- **不能照搬的一条**：Serum 2 的振荡器还在跑，只是静音；我们的 FX 引擎里 `osc_*` 参数
  根本不存在，全留 page 会得到一屏死旋钮。页面要按「134 参数下这页有没有东西可显示」来定。
- **BUS 1 / BUS 2 是 v2 的事**：那是三条链的路由，要写 DSP，不是 UI 活。

### 10-7 本文的数字勘误

| 位置 | 原文 | 实测 |
|---|---|---|
| §2.1 | 「32 处 `vital->getEngine()`」 | **41 处**：`PluginProcessor.cpp` 33、`ControlServer_Mod.cpp` 6、`ui/Visualisers.h` 2 |
| §2.7 | 「0 采样，不需要 PDC」 | 2 采样 + IIR 色散，见 §10-2 |
| §4.2 | 「必须把 `common/` 和两个 `sound_engine.cpp` 搬出去各编一份」 | 不必；薄档案 + 2 个符号的 shim（§4.2 已改） |

---

## 11 P1 实测（2026-11-22）：插件壳已经能挂、能直通

**P1 第一刀完成**：`ErraSynthFX` 目标能出 Standalone + VST3，headless 宿主能实例化、
喂音频、测直通。**还没有界面**（`hasEditor() == false`），那是 P2。

### 11-1 目标定义

| 项 | 值 |
|---|---|
| 目标名 | `ErraSynthFX`（产物 `ErraSynth FX.exe` / `ErraSynth FX.vst3`） |
| `PLUGIN_CODE` | `Opfx`（合成器是 `Opsn`） |
| `IS_SYNTH` | `FALSE` ⇒ VST2 `kPlugCategEffect`、AU `kAudioUnitType_Effect` |
| `NEEDS_MIDI_INPUT` | `TRUE`（只吃 CC / 弯音 / aftertouch，不吃音符） |
| `FORMATS` | `Standalone VST3`（VST2 等 P3） |
| 开关 | `-DERRA_FX_PLUGIN=ON`，默认 OFF |

`ErraFxEngine` 从 `ERRA_FX_PROBE` 的块里提出来，两个开关共用一份定义，避免漂移。

### 11-2 `Source/` 侧改了什么（全部在 `#if ERRA_FX_ONLY` 里）

| 文件 | 改动 |
|---|---|
| `PluginProcessor.h` | `releaseResources()` 不调 `detachUserModuleChain()`（effects 版没有 `findUserModuleRack`）；`createEditor()` 声明为 out-of-line、`hasEditor()` 返回 false；`getName()` 返回 `"ErraSynth FX"`；`VitalEngine` 暴露 `processAudioWithInput`；新增 `fxInput_` 与 `fxBypassTail_[2][2]` |
| `PluginProcessor.cpp` | 构造函数加 `withInput("Input", stereo, true)`；`prepareToPlay` 设 `setLatencySamples(2)` 并预分配 `fxInput_`、跳过 `attachUserModuleChain()`；`processBlock` 开头分叉到 `processBlockFx`；`createEditor()` 返回 nullptr |
| `processBlockFx`（新） | 按 `poly_float` 布局打包（lane 0/1 = L/R，**lane 2/3 清零**）→ `processAudioWithInput` → 写回；保留 bpm 同步与 `correctToTime` |

**bypass 是手写的**，不是 `processBlockBypassed`：后者直接拷贝、不带延迟，而宿主会按
`getLatencySamples()==2` 做补偿，结果 bypass 音频被提前 2 采样。`fxBypassTail_` 就是这个
2 采样环。

### 11-3 headless 宿主实测（`_zt_scratch/fxhost`，VST3）

```
plugin types found: 1
  name=ErraSynth FX  vendor=Erraticer  version=0.4.0  uid=112480705  instrument=0
instantiated OK: in=2  out=2  latency=2  tail=3.00  acceptsMidi=1  hasEditor=0
parameter count: 830     (P0 的 685 控制 + MIDI CC 参数)
  OK   no osc_ / filter_ / sub_ / sample_ / voice_ / wavetable_ families

[3] dry path   L gain 1.000013 lag -2 residual 0.005 rel
               R gain 0.999849 lag -2 residual 0.008 rel
               left only: right channel rms 0.000 (crosstalk)
  OK   both channels come back as a delayed, equally scaled copy
[4] wet path   混响 100% wet，输入停后 0.30-0.90 s 的 rms = 0.036
  OK   the reverb leaves a tail
[5] bypass     L gain 1.000000 lag -2 residual 0.000 rel
  OK   bypass passes the input through at unity

P1 PASS
```

三条注意：

1. **参数名是 `display_name`，不是引擎名**：`reverb_on` 在宿主里叫 `Reverb Switch`，
   `reverb_dry_wet` 叫 `Reverb Mix`。按引擎名找参数会一个都找不到（第一轮就是这么
   测出「没有尾巴」的假阴性）。
2. **`setValueNotifyingHost` 收 0..1**（`ValueBridge::convertToEngineValue` 线性换算），
   不是引擎值。`Volume` 的 unity 是 `6400.2 / 7399.4404 ≈ 0.8650`。
3. `lag = -2` 是探针的定义（`out[i]` 对 `in[i+lag]`），等价于「输出延迟 2 采样」，
   与 `getLatencySamples()==2` 一致。

### 11-4 P1 还没做的（P2 / P3 的事）

- **界面**：`hasEditor()==false`，FX 页白名单未定（等 erra）。
- **VST2**：`FORMATS` 里还没加，P3 一起。
- **控制口**：`ensureControlServer()` 仍在 `prepareToPlay` 里调用，但 `instances/<pid>.json`
  的 `app` 字段还是 `ErraSynth`，两个产品同时跑会分不清。
- **预设**：共用 `.errapreset` 未实测（读完整合成器预设应只生效效果部分）。
- **`getTailLengthSeconds()`** 仍是 3.0。
- **构建代价**：FX 目标编 `ERRA_APP_SOURCES` + 5 个 vital unity TU（约 278 个 TU），
  因为 `common/synth_gui_interface.cpp` 的 `FullInterface` 被 `SynthBase` 的 RTTI 咬住。
  P2 用上界面后这份开销才有回报；若要在 P2 之前瘦身，得给 FX 写一个 `SynthGuiInterface`
  的 stub 替掉那 5 个 unity TU。

## 12 P2 实测（2026-11-22）：界面四页 + 预设共用 + 模块链路

erra 在 2026-11-22 拍了页面白名单：**FX / MODULES / MATRIX / PRESETS**，调制条留、键盘藏。

### 12-1 页面白名单为什么是这四页

判据不是「Serum 2 留了什么」，是**这一页在 FX 引擎的 685 个控制里有没有东西可显示**。

| 页 | FX 引擎里有什么 | 判定 |
|---|---|---|
| FX | 10 个效果 128 个参数（`filter_fx_*` 也在，它是效果不是振荡器） | 必留，本体 |
| MATRIX | `modulation_` 320 + 源 LFO 96 / ENV 54 / macro 4 | 可留 |
| PRESETS | 列表与 `importPreset`，共用同一套预设库（4401 条实测） | 可留 |
| MODULES | 页只查 `getControls().count(slot)`，wasm 链是产品侧的 | 可留（链路见 12-3） |
| OSC | `osc_*` / `wavetable_*` / `sub_*` / `filter_N_cutoff` **零** | 摘 |
| SAMPLE | `sample_*` 零 | 摘 |
| ROLL | 引擎里没有音符概念 | 摘 |
| REC / TRANSCRIBE / AI | 与效果无关，且各带一条线程或网络面 | 摘 |

`ErraSynthEditor::buildPages()` 里这六块整块进 `#if !ERRA_FX_ONLY`，strip 的 `place()`
在 `#if ERRA_FX_ONLY` 下只列四页，**FX 排第一**，所以新实例打开就是 FX 页。
`keyboardAppliesToCurrentPage()` 在 FX 版直接 `return false`；
`dockAppliesToCurrentPage()` 不动 —— 它本来就只对 PRESETS 隐藏 dock，
于是 PRESETS 页把高度让给列表，其余三页保留调制条。

### 12-2 预设共用：实测通过

拿 `Cat Meow.errasynth`（合成器预设，`compressor_on=1`、`reverb_on=1`、
`reverb_dry_wet=0.18`）在 FX 版加载：

- `import_trace.log`：`start Cat Meow.errasynth` → `engine loadFile end ok=1` → `done ok=1`；
- 界面：**COMP 与 REVERB 两张卡片从 BYPASS 变成启用**，REVERB 的 MIX 显示 **18%**；
- 文件里同时有 `osc_1_on` / `sample_on` / `filter_1_on`，FX 引擎没有这些控制，
  `setControlValue` 对未知名字返回 false —— **安静丢弃，没有崩溃、没有弹窗**。

⇒ 「共用 `.errapreset`、只吃效果部分」这条成立，不需要新格式。

### 12-3 wasm 模块链路

合成器里 rack 活在引擎内（`sound_engine.cpp` position B2），effects 版**没有 rack**，
所以 FX 版由 processor 直接驱动链，位置在效果链之后、输出之前：

- `prepareToPlay`（FX 分支）：建 `WasmModuleChain` → `prepare(sampleRate, block, 1)` → `reset()`，
  并分配两块 scratch。**oversample 传 1**：引擎的超采样在 `processAudioWithInput` 内部，
  样本到达这条链时已经回到宿主采样率，传超采样倍数会让模块里的 LFO/延时跑错速度。
- `processBlockFx`：每个 chunk 处理完调用 `userChain->process(in, out, n)`。
  **in 与 out 必须是两块不同缓冲** —— 空链分支会 `memcpy(out, in, n)`，`memcpy(a, a, n)` 是 UB。
- 宿主速度：`getPlayHead()` 拿到 bpm 时同时 `setHostTempo()`，模块的 tempo 参数没有别的来路。
- `releaseResources`（FX 分支）：`userChain->reset()`，不是 detach。

### 12-3b L2 已补：FX 引擎里的「无音频 rack」

原缺口（§12-3 末）：那 64 个控制是 rack 的 `buildParameterSlots()` 建的，而
effects_engine 没有 rack ⇒ 控制不存在。两个症状从同一个洞出来，erra 在 FL 里
都撞上了：

- MODULES 页的旋钮**拖完回弹** —— 写进一个没人读的 control；
- LFO 拖到它上面**没有连线** —— `isModulationDestination` 返回 false，没有目标。

补法不是照抄状态机，而是把 rack 本身挂进去、只砍掉它的音频：

| 改动 | 位置 |
|---|---|
| `processSlotsOnly(n)` = `SynthModule::process(n)` + `pushSlotValues(chain)` | `/d/vital/src/synthesis/modules/user_module_rack.h`（public inline） |
| init 里 `new UserModuleRack()` → `addSubmodule()` → `registerUserModuleRack()`，**不 `addProcessor()`** | `/d/vital/src/synthesis/effects_engine/sound_engine.cpp` |
| 成员 `UserModuleRack* slots_rack_`、析构 `unregisterUserModuleRack(this)` | 同上 + `sound_engine.h` |
| `attachUserModuleChain()` 不再被 `#if !ERRA_FX_ONLY` 排除；FX 分支设 `setSampleRate` / `setOversampleAmount(1)` | `Source/PluginProcessor.cpp` |
| 每块 `slotsRack_->processSlotsOnly(numSamples)`，位置在 `processAudioWithInput` 之后、驱动 chain 之前 | 同上 |

**为什么不 `addProcessor`**：rack 的 `process()` 会把（不存在的）音频输入写成静音，
而 `processWithInput` 会**再处理一次同一条 wasm 链** —— 链里每个模块的 LFO 和延时
就会跑双倍速。所以它只做「control → wasm 参数」，音频仍由 processor 在效果链之后
驱动，§12-3 与 §12-4 的实测全部不受影响。

**为什么必须在 `init()` 里建**：`SynthBase` 在**自己的构造函数里**缓存一次
`engine_->getControls()`（`synth_base.cpp:59`），运行期再挂 submodule 宿主看不见。
而 `getControls()` / `getMonoModulationDestination()` / `getMonoModulationDestinations()`
三个都递归 `sub_modules` —— 这是让名字同时对宿主、调制系统和编辑器可见的那一半。

**推值要放在 `processAudioWithInput` 之后**：调制 handler 活在那次调用里面，
早于它就是上一块的 base+调制和。

★ **vital 不在 git 里**（`VITAL_SRC=D:/vital`，刻意用短路径避 MAX_PATH），
所以上面的 vital 改动必须走 `patches/vital-errasynth.patch`。这一轮差点漏掉：
`185352c` 提交了 `processSlotsOnly` 的调用方却没重生成 patch，那份 main 自洽但
**不可重建** —— 照旧 patch 重建出来的树没有 `processSlotsOnly`，`PluginProcessor.cpp`
第一行就编译失败。`93b218e` 补上了，用 `scripts/regen-vital-patch.sh` 生成。

判据不能只看 `setup-vital.sh --check`：那只验证 patch 能干净应用。要证明「能重建」
得比结果 —— 把 `vital-src/src` 复制到临时目录、`patch -p1` 打上、再和 `D:/vital/src`
做 `diff -rq --strip-trailing-cr`。本轮结果是 **0 条差异**。

⚠ 剩下的洞：`serum-synth/vital-src`（未修改快照，185 MB）**不在任何版本控制里，
也没有版本号** —— 没有 `.git`、没有 version 文件。别人 clone 后不知道该用
mtytel/vital 的哪个 commit，patch 的上下文就对不上。见 §上传与分发的第 3 条。

实测（`_ws/_fx_slots_verify.py`，控制口 9971）：

| 检查 | 改前 | 改后 |
|---|---|---|
| `get user_mod_1_param_1` | `unknown control` | `ok, value 0.0` |
| `set 0.42` → `get` | — | `0.41999998`，常驻 |
| `mod connect lfo_1 → user_mod_1_param_1` | 拒绝 | `created: true, active: true` |

### 12-3c LFO 卡片拖拽仍不通 —— 定案为已知限制

`185352c` 之后 erra 在 FL 里复测：**MODULES 页能用了**（旋钮值常驻），
但 **LFO 卡片拖到旋钮上仍然不产生连线**。控制口那条 `mod connect` 是通的，
所以缺的不是调制系统，是 **UI 拖拽这一层**（命中判定 / 放下时的目标解析）。

erra 对照了 Serum FX：**同样拖不动**，判定这是效果器形态的共性，不再追。
按已知限制收口，不修。

> **2026-11-23 更正：这条结论错了，见 §12-6。** 拖拽本身一直是通的；当时那份
> 二进制里整层调制没有处理器在跑（`voice_router_` 无音符永不处理），所以连上了
> 也什么都不动，看着就是「没连上」。现在引擎修好了，同一条拖动轨迹记到了
> `dropped lfo_1 -> chorus_dry_wet slot 1`，放完立刻出调制带。

下次别再把它当 L2 查一遍 —— L2 是「控制不存在」，那个已经修完了
（`unknown control` → `ok`）。现在是「目标存在、矩阵能连、UI 拖不起来」，
三个事实并存，测法也不一样：验证 L2 看控制口 `get`，验证这个看拖完有没有线。


### 12-4 实测数字

| 项 | 结果 |
|---|---|
| 宿主识别 | `in=2 out=2 latency=2 acceptsMidi=1 hasEditor=1`，830 参数，无 `osc_/filter_/sub_/sample_/voice_/wavetable_` 家族 |
| 直通（空链） | L 1.000013 / R 0.999849，lag 2，串音 0.000 —— **接入 wasm 链后没有退化** |
| 混响尾巴 | 0.036 |
| bypass | 1.000000 |
| 合成器回归 | `ErraSynth_All` 全量，`exit=0`，零错误 |

### 12-5 「加载按钮点不动」不是盲区，是启动卡盖在上面（2026-12-08 解）

原记录：**MODULES 页的加载按钮（LOAD .WASM / Available）在自动化点击下没有响应**，
而同一窗口的 tab 点击有效。已排除空链（空链会让状态行常驻 "audio engine not ready"）、
窗口被遮挡（置顶后 `GetForegroundWindow` 就是插件窗口）、坐标偏移（tab 用同一换算命中），
于是判给「人工确认是自动化盲区还是真 bug」。

真因：这个界面**每进程第一帧会弹一张启动卡**（logo + 版本 + 一条冷知识，模态面板），
卡片从页面顶一路压到页面底，只留下它上面的工具栏和 tab 条露着。tab 条在卡片上沿
之外 ⇒ 点得动；页面里的按钮在卡片里 ⇒ 点全被它吃掉。而卡片吃掉的点击**不留任何痕迹**，
所以现象读起来就是「按钮本身不响应」，和三种排除项都不冲突。

验证：把卡片按「继续」（客户区 921,588）关掉之后，`Available` 一次就点开了，
菜单直接列出 `Documents\ErraSynth\Modules` 里的四个用户副本。

⇒ 这一页**是可自动化的**，前提是先关卡。`LOAD .WASM` 走原生文件对话框，那条仍然
驱动不了（模态、没有可注入的控件），要用 `Available` 这个自家画的 PopupMenu 绕过去。
脚本：`_ws/_fxmod_slot.py`（`SLOT_PHASE=shot|menu|loaded|drag`）。

### 12-6 12-3c 的「已知限制」结错了 —— 真正的断点在引擎，拖拽本来就是通的

`EffectsModulationHandler` 继承 `VoiceHandler`，而 `VoiceHandler::addProcessor()`
把处理器放进 **`voice_router_`（每音符一份的图）**，不是 `global_router_`。
`VoiceHandler::process()` 只无条件跑 `global_router_`（voice_handler.cpp:276-286）。
FX 引擎从不创建音符 ⇒ `voice_router_` 一次都不处理 ⇒ **两个 LFO、两个 ENV、
`random`、滤波器模块、64 条连接处理器全部没被调用过**。

（2026-12-08 补充，见 12-8：voice 池其实存在 —— `init()` 里
`setPolyphony(kMaxPolyphony)` 建了 64 个；有 MIDI 时 `active_voices_` 会变成 1，
`voice_router_` 每块都会跑，只是里面一个 processor 也没有。两句都不改这一段的
结论：处理器**在 voice_router_ 里**就等于没被调用，与有没有 voice 无关。）

实测（`ErraFxProbe` 的 `[P0-6]`，探针里带 env 开关的 `LfoModule::process` 打点，
600 块）：`LfoModule::process` 全程只进过 **1 次**，来自探针自己直接调用；
`lfo_1 frequency = 0.000000 Hz`，输出 0.0000..0.0000。

所以「调制层是空的」不是一个笼统的推断，是这一行：**没人跑它**。

同一轮里查清的三层，按被误判的顺序记下来：

| 层 | 现象 | 实际原因 |
|---|---|---|
| 1 | `modulation_source_N` 永远是 `kClearValue` | 无音符时对每个 status 输出调 `clear()` —— 已改 `update()`，但**不是**根因 |
| 2 | LFO 速率 0 | `TempoChooser` 由 `createTempoSyncSwitch()` 在 `init()` 里才加进本模块 router，排在 `lfo_` 之后；改成 `LfoModule::process()` 先跑它 |
| 3 | 上面两条都修完，LFO 仍然不动 | **`voice_router_` 没有音符就永不处理** —— 换成 `addGlobalProcessor()` 才通 |

改法：`src/synthesis/effects_engine/effects_modulation_handler.cpp` 里所有调制层
处理器（lfos_ / envelopes_ / random_ / random_lfos_ / filters_module_ /
velocity_track_mult / current_midi_note_ / note_percentage_ / note_from_reference_ /
pitch_bend / bent_midi_ / 64 个连接处理器）从 `addProcessor` 改 `addGlobalProcessor`；
`disableUnnecessaryModSources()` 改成「保持全开」（12-3c 里那条 UI 面板冻结的观感，
一半来自这个函数在 init 时关掉了 LFO/ENV/RND，而只有 `connectModulation` 会把
被连的那一个打开）。

顺带一个副作用，方向是对的：`VoiceHandler::isPolyphonic()` 只认 `&voice_router_`，
所以 modulator 进了 global 之后 `connectModulation` 走**单声部**目标是正确的那条。

**12-3c 那条「UI 拖拽不通」不成立。** 在 FX standalone（`C:\osb\ErraSynthFX_artefacts`）
开 `ERRA_SYNTH_TRACE_DRAG=1`，用真鼠标把 LFO 1 的 tab 从 dock 拖到 CHORUS 的 MIX 条，
轨迹记录：

```
  enter      chorus_dry_wet (hot)
  dropped    lfo_1 -> chorus_dry_wet  slot 1  amount 0.325  base 0.500 ...
```

放完后 MIX 条下面立刻长出青色调制带（`paintModBands`）。所以拖拽 → 建连接 → 画带
这条链是完整的。12-3c 当时看到的「拖完没有线」，是在调制层整层不跑的那份二进制上看的。

✅ **那一格 2026-12-08 补验完，结论是「拖得动」**（`_ws/_fxmod_slot.py`）：先关启动卡
（见 §12-5），`Available` 菜单里选 `color_machine`，卡片上出现 LOW / HIGH / FREQ / GAIN /
Q 五个小旋钮加一个 `depth`，都是 `SlotKnob`。真鼠标从 LFO 1 的 tab 拖到 GAIN：

```
enter      user_mod_1_param_3 (hot)
enter      user_mod_1_param_4 (hot)
dropped    lfo_1 -> user_mod_1_param_4  slot 1  amount 0.500  base 0.500  dead 6.0  unit 40.0
```

`mod list` 当场就有这条连接（`active: true`）；落点后 GAIN 的领圈变青，EQ 图上那个
手柄同步变青。连读 30 次 `readout`：`raw 0.5000`，`driven 0.5070 .. 0.9872`，
**spread 0.4802** —— 旋钮数值跟着 LFO 走。

所以「接线读通」在这条路径上等于「拖得动」，§12-5 与 §12-6 的两处空白到此闭掉。

### 12-7 旋钮读数不跟 LFO —— `drivenControlValue()` 的「无音符回退」在 FX 里永远成立

12-6 修完之后 LFO 真的在扫了（面板在动、调制带在画、声音在变），但 **旋钮上的数字
一动不动**。这不是调制没生效，是**读数函数把结果扔掉了**。

根因是一行，在 `Source/PluginProcessor.cpp` 的 `drivenControlValue()`：

```cpp
if (voices <= 0.0f)          // "没有音符 ⇒ mono 链不再重算 ⇒ 读数是陈的"
    return fallback;         //  ⇒ 返回拨盘值
```

这道门是给合成器写的：最后一个音符松手之后，mono 链停止重算那个槽，buffer 里永远
留着 LFO 最后的值（实测 `distortion_drive` 在松键 8 秒后还读 32.77，而拨盘是 12）。
但 **FX 引擎从不创建音符**，`num_voices` 恒为 0 ⇒ 这道门在 FX 里**每一帧**都成立，
于是每帧都返回 `fallback`（= 拨盘值）。

而 `drivenControlValue()` 正是每个旋钮每帧调用的那一个函数
（`ui/ControlWidgets.h:49` `engineDrivenValue` ← `KnobCell::syncFromEngine`），
所以「旋钮不跟」= 这一行，不是引擎、不是拖拽、也不是绘制。

改法：这条门加 `#if !ERRA_FX_ONLY`（`Source/PluginProcessor.cpp`，注释写在原地）。
FX 里没有「最后一个音符松手」这个事件，mono 链每个块都在跑，读数永远是新的，
陈化前提不成立。

实测（`_ws/_fx_driven_probe.py`，读的就是 `drivenControlValue` 的返回值）：

| 组 | 目标 | 改前 | 改后 |
|---|---|---|---|
| A 音频率 | `distortion_drive`（接了 lfo_1） | 恒等于 raw（0.300） | **-6.913 .. 7.343，spread 14.256，15 个不同值** |
| B 控制率 | `chorus_dry_wet`（接了 lfo_2） | 恒等于 raw（0.500） | **0.382 .. 0.592，spread 0.210** |
| C 未调制 | reverb / compressor_attack / delay / flanger / phaser 的 dry_wet | — | **driven == raw，五条全等**（防「关掉门之后控制率读成 0」的回归） |

UI 层同样有证据（`_ws/_fx_driven_ui.py`，同一连接、慢速 LFO、逐帧截图）：
CHORUS 的 MIX 数字从接上前的 **50%** 变成 **77% → 53% → 33% → 9% → 11%**，
条下同时长出青色调制带。

⚠ **这一条以前查不到，是因为 FX 没有控制口**（12-6 提到的「故意不开」）。`driven`
是这个问题唯一的可读出口，所以 FX standalone 加了一个 env 门：
`ERRA_FX_CONTROL_PORT=1` 时才 `ensureControlServer()`，正常加载（工程里）仍然不开端口。

### 12-8 ENV 是活的，但只在有 MIDI 音符时活（`[P0-7]`，2026-12-08）

12-3c / 12-6 / 12-7 把 LFO 那条链查通了，ENV 一直挂在「根因同族已修，未验」。
现在验完了，结论和预期相反：**ENV 不需要修，它本来就是对的。**

探针在 P0-6 之后新增 `[P0-7]`：`engine->noteOn/noteOff`（`effects_engine/sound_engine.cpp:330`
转发给 handler，和插件 MIDI 路径同一个函数），把 env_1 的 A/D/S/R 设成
50 ms / 100 ms / sustain 0.5 / 200 ms，分五段读 `env_1` 的四个 lane：

| 段 | 动作 | env_1 | phase | status |
|---|---|---|---|---|
| A | 从未弹过音 | `0.0000..0.0000` | 0 | 0（**不是 CLEAR**）|
| B | 按住 note 60 | **`0.0000..1.0000`**，末值 **0.5000** | 0 → 5 | 0..1.0 |
| C | 松开 | 0.5 → **0**，末值 0 | 5 → 7 | 0..0.5 |
| D | 再弹 note 62 | 0 → 1.0 → **0.5000** | 0 → 5 | 0..1.0 |
| E | 弹满 70 个音后再弹 | 0 → 1.0 → 0.5000 | 3 → 7 | 0..1.0 |

`[P0-7]` 全过，`P0 PASS`。三条要点：

1. **无音符时 env_1 恒 0 是正确语义，不是故障。** A 段的 0 是包络停在 idle，
   而 status 不是 CLEAR 说明 12-7 那个「无 voice 时 `update()` 而不是 clear」的修复
   也覆盖到了 ENV —— 否则「停在 0」和「没算过」在读数上无法区分。
2. **noteOn 真的能到**。`VoiceHandler::noteOn` 需要 voice，而 voice 池是在
   `EffectsSoundEngine::init()` 里 `modulation_handler_->setPolyphony(kMaxPolyphony)`
   建的（`effects_engine/sound_engine.cpp:74`）—— 不是 `addProcessor`（FX 全走
   `addGlobalProcessor`）。所以 FX 有 64 个 voice 可用，只是没有 voice 级 processor。
3. **ENV 对用户的实际门槛是「宿主得给它 MIDI」。** 作为效果器挂在音频轨上、
   宿主不转发 MIDI 时，env_1 永远是 0：拖 ENV 到旋钮，旋钮不会动，看起来像坏了。
   这和 LFO 之前那个「看起来活着其实死了」是相反的误判形状。要么 UI 上写明
   「ENV 需要 MIDI 输入」，要么给它一个音频包络驱动的替代源 —— 这是产品决定。

   **已拍板（2026-12-08，erra）：先做前者，后者等真有用户抱怨再上。** 实现是两处
   纯文案，都只在 `ERRA_FX_ONLY` 里编译：ENV 曲线的 caption 槽位写
   `needs MIDI notes from the host`（`EngineView` 本来就有这一行，dock 平时把它
   关掉了），以及 ENV chip 的 tooltip 补一句完整说法。没有动布局，也没有新增
   DSP；音频包络源仍然是一个独立 modulator 的工作量。

### 12-8b 两个探针自己的坑（都差点写成产品 bug）

**坑一：LFO 看起来「弹一个音之后就不动了」。** 第一版 P0-7 读到
`B 段 lfo_1 spread 0.8662 / C 段 0.0000`，时钟四分项全正常（enabled、freq 16 Hz、
bps 2.0），差点记成「voice 一出现 LFO 就停」。真因是**上一段 P0-6 把
`lfo_1_sync_type` 留在 2**，那是 `kEnvelope` —— 一次性模式，相位撞到 1.0 就永远
停在那儿，三角波在相位 1.0 处正好是 0。P0-6 的 noteOn 只是把相位重置回 0，
让它在 47 块内重新爬到 1.0，于是「按住有值、松开归零」。P0-7 开头显式设回
`sync_type=1`（kSync，会回绕）之后，五段全部 0.03..0.97。

**坑二：第二个音看起来不触发 ENV。** 第一版读 `env_source->buffer[0][0]`
（lane 0），D 段得到 `0.0000`，但同一行的 `phase 0→5`、`status 0→1.0` 明明在动。
modulation source 是 `poly_float`，**每个 voice 占一个 lane**：第一个音在 lane 0，
第二个音在 lane 1，读 lane 0 自然读到空。改成四 lane 取 min/max 后 D 段
`0.0000..1.0000`。

两条都记在 `Source/fx/FxProbe.cpp` 的对应段落里 —— 探针测的是产品，探针自己也会
带状态，和合成器里「上一个 preset 的 sync_type 还在」是同一种错。

### 12-8c voice 不复位 —— ✅ 2026-12-08 23:07 已修（`[P0-8]`）

`noteOff` 之后 voice 不释放：这个引擎没有 `voice_killer_`，
`VoiceHandler::process` 里 `alive_mask` 恒为 `kFullMask`（`voice_handler.cpp:315`），
`released && !alive` 永远不成立。实测弹 70 个音之后 **34 个 active voice** 常驻
（`grabVoice()` 的 `grabVoiceOfType(kReleased)` 兜底能复用一部分，所以没到 64 上限）。

影响：每块多遍历这几十个 voice（它们跑的是空 router），CPU 白转；`getNumActiveVoices()`
再也不会回到 0，`EffectsModulationHandler::process` 的「无 voice 快路径」这辈子只走一次。
不致命（LFO 与 ENV 在 voice 分支下都验过正常），但**如果以后按 voice 数做逻辑，
这条会咬人**。

**改法**（`effects_modulation_handler.cpp` 的 `process()`，不改 framework）：换一个
「这个 voice 还值不值得留」的参照物。合成器用的是 amp 包络的输出
（`modules/synth_voice_handler.cpp:77` 的 `setVoiceKiller(amplitude_->output())`），
FX 没有 amp，但有**包络本身** —— 没有按键按下、且两个 ENV 的所有 lane 都判为静音
（`utils::getSilentMask`）时，`allSoundsOff()` 把池子收回去。挂在包络上而不是挂
一个秒数定时器，是因为释放尾巴的长度是用户设的：voice 在包络归零的那一块消失，
用定时器则会在释放中途把尾巴剪掉，调制会从「渐回」变成「跳回」。

`[P0-8]` 实测：弹满 70 个音（34 个 voice 常驻）→ `noteOff` → **39 个静音块后
`getNumActiveVoices()` 回到 0**，`P0 PASS`，31 条判据全过。此后每次松手都回到
「无 voice 快路径」，也就是 LFO 一直在跑的那条路。

## 13 上传与分发：三层，三个落点

「上传」不是一个动作。这个仓库里有三类东西要出门，去向完全不同，混在一起想
就会得出「推了 GitHub 就算发布」这种错的结论。

### 第 1 层 源码 —— git push，只有 main 一条线

| 项 | 现状（2026-11-22 21:30） |
|---|---|
| 远程 | `git@github.com:Erraticer/errasynth.git`，**只有 `main`**，没有推过任何 `ws/*` |
| 版本控制范围 | **720 个文件 / 376 KB** —— 只有源码、文档、`patches/`、`installer/`、`scripts/` |
| 本地分支 | 38 个；**未 merge 进 main 的只有 2 个**：`backup/agent-preset-before-sync`、`ws/mascot-bot-phase2`（都是中间态，本来就不该合） |
| 本地 tag | 5 个，**一个都没推到远程** |
| worktree | 24 个：C 盘 2 个（主树 `main` + `opensynth-vst3cc`）、D 盘 22 个（`D:/errasynth-ws/*`，合计 6.6 GB） |

规矩：**只有主树推**。每条特性线在 `D:/errasynth-ws/<线>` 上做完 → merge 进 main
→ 从 main 全量重建 → 主树 `git push origin main`。`ws/*` 分支留在本地当历史，
不推；推上去只是把 38 条一次性分支塞进远程让人挑花眼。

### 第 2 层 发布包 —— GitHub Releases，不进 git

`releases/` 是 **9.8 GB**（历次安装包），已经在 `.gitignore` 里。安装包永不入库，
理由和 `_ws/` 里那些构建日志一样：它们是产物，不是源码。

⚠ **11-22 那批包全是坏的，别再发**。更正 2026-12-08：当时记的「最新是 `*_aeddba6.exe`
（21:08）」漏了一个更晚的 `*_f870fa2.exe`（11-22 **22:00** 打的），但它同样不含 rack 修复，
更不含 12-08 修的**调制层**（FX 里 LFO 从来没跑过）、**旋钮读数不跟**、**启动卡改版**。
也就是说：11-22 之后任何人拿到的 FX 安装包，LFO 是死的、旋钮读数不动、
MODULES 页的 rack 也是坏的。

✅ **2026-12-08 23:29–23:30 已重打**，`08dc7b2`（main）——**这一版才是当前的**：

| 产物 | 大小 | md5 |
|---|---|---|
| `releases/ErraSynth_Setup_v0.4.0_08dc7b2.exe` | 38.5 MB | `17809b13be33ba9c90808562fa35dc44` |
| `releases/ErraSynth_FX_Setup_v0.4.0_08dc7b2.exe` | 24.5 MB | `27f046eef5029070807bb9042086b8c5` |

载荷 `releases/ErraSynth_v0.4.0_08dc7b2_2026-12-08/`，归档
`D:\errasynth-archive\desktop-packages\20261208-2330\`。比 `d07defc` 那版多了
**voice 池复位**（12-8c）、**ENV 需 MIDI 的界面说明**（12-8 第 3 点）、
以及 startup-card 的第二批 16 条 DAW 事实（共 78 条）。三个二进制与产物 md5 逐个一致。

~~`d07defc` 那版（22:51）~~ 作废：它不含上面这三条。归档仍在
`desktop-packages\20261208-2255\`，仅供回溯。

链条（每一版都一样）：`-Configure` 重写 `erra_build_stamp.h` → 两目标各编一遍
（`exit=0`）→ `pack-release.sh`（它自己拒绝「stamp ≠ HEAD」）→ `pack-installer.sh`。

`ws/startup-card` 那条线的两批事实（11 笔 + 16 条 DAW，共 78 条）全在
`Source/ui/Facts.h` 里，是编进二进制的 —— 这也是 12-08 这一晚打了三版包的原因：
每 merge 一次文案，装出来的 exe 就旧一次。`c17cad5`、`d07defc` 两版都**不要再发**。

⚠ 未做的一步：安装包内的二进制没有逐个解包核对 md5（机器上没 7-Zip，Inno 包得静默装到
临时目录才能比）。要硬证据就装一次 `/SILENT /DIR=临时目录` 再卸 —— 会写注册表，得点头再动。

打包走 `installer/ErraSynth.iss` + `installer/ErraSynthFX.iss`（两个 AppId，互不覆盖）。
上传形态还没定：Release 附件（需要先有 tag）、还是自己的下载页。

### 第 3 层 外部依赖 vital —— patch 入库，**快照没版本号**

这是三层里唯一还有洞的：

| 项 | 现状 |
|---|---|
| 补丁 | `patches/vital-errasynth.patch`，**75 个文件 / 7212 行**，已入库（`93b218e`） |
| 重建脚本 | `scripts/setup-vital.sh`（快照 + patch → `D:/vital`）、`scripts/regen-vital-patch.sh`（反方向） |
| 快照 | `serum-synth/vital-src`，**185 MB，426 个 src 文件 / 3.2 MB**，**没有 `.git`、没有 version 文件、不在版本控制里** |

也就是说，别人 clone 这个仓库，拿到的是「一份 patch + 一个指向不存在目录的
`setup-vital.sh`」。他得自己有 mtytel/vital，而且得是**同一个 commit**，否则
patch 的上下文对不上，`--check` 会报 hunk 失败。

补法：**upstream 没有版本号可用**。2026-12-08 查过 `mtytel/vital`：GitHub 上
`tags` 和 `releases` 都是空的（页面原文「There aren't any releases here」）——
也就是说这份 upstream 从来不打 tag，能表达版本的只有 commit sha，
而要确定快照对应哪个 sha，得先把 185 MB clone 下来做逐文件比对。
所以「记 commit」这条路成本高且必然要靠猜，**指纹是等价且更便宜的手段**：

```
find src -type f -print0 | sort -z | xargs -0 sha256sum | sha256sum
15c2bb7b160cc41e3edd0173c64eeb49d8ad1e259ebb901146cd2b00ac18181b
```

这个值 2026-12-08 **又算了一遍，两次一致**（第一次是 11-22）。注意本机跑要先
`xargs -s` 或换成 `while read` —— 环境变量太大时裸 `xargs -0` 会报
`environment is too large for exec`，而此时 `sha256sum` 拿到空输入，输出的是
**空流的哈希 `e3b0c442…`**，看起来像「算出来了」，其实什么都没算。这个坑值得记。

剩下该做的只有两件（都不需要 upstream commit）：
① 把指纹写进 `patches/README.md`；② `setup-vital.sh` 加 `--verify-snapshot`，
跑完对指纹。`vital-src` 里的插件版本号是 **1.0.6**（`plugin/JuceLibraryCode/JucePluginDefines.h`），
`JucePlugin_VersionString "1.0.6"` —— 这个只能当人读的标签，当不了断言。

### 待办，按该做的顺序

1. ~~vital 快照指纹落盘~~ ✅ 2026-12-08：指纹写进 `patches/README.md`（§Which snapshot,
   exactly），`setup-vital.sh --verify-snapshot` 正例 exit 0 / 反例 exit 1 都验过
2. ~~重打 FX 安装包~~ ✅ 2026-12-08 23:30 重打为 `08dc7b2`（见第 2 层表格）；
   `c17cad5` / `d07defc` 两版作废
3. ~~推 tag、建 Release~~ ✅ 2026-12-08 23:4x：`v0.4.0` 打在 **`08dc7b2`**
   （产物内嵌的 commit，不是 docs-only 的 `57d7877` —— 打在构建提交上，
   `git checkout v0.4.0 && -Configure` 才能字节复现那两个安装包，
   `pack-release.sh` 的 stamp == HEAD 检查才过得去）。tag 已推，
   Release <https://github.com/Erraticer/errasynth/releases/tag/v0.4.0>
   带两个安装包资产。**仓库是 private**，所以匿名访问网页是 404，属正常。
   Notes 正文存 `docs/release-notes/v0.4.0.md`（不是 `docs/releases/` ——
   `.gitignore:4` 的 `releases/` 会把任何层级的同名目录一并吃掉）。
4. 清 worktree：22 个 D 盘树 6.6 GB，多数分支已 merge；清之前先 `git branch --merged main` 复核
