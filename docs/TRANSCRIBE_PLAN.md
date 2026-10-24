# 采样 → MIDI（替代 MATCH）方案

> 状态：**待拍板**（本文只出方案，未动产品代码）
> 分支：`ws/sample2midi`（从 main `96fab97` 起）
> 前情：MATCH（采样 → 预设）已备份，见 `D:\errasynth-archive\match-feature-20261024\MANIFEST.md`

---

## 0. 一句话

MATCH 下架。这一页改成**采样转 MIDI**：引擎换 Spotify Basic Pitch 的 ONNX（Apache-2.0，
**226 KB / 36,037 参数 / 原始音频直接输入 / 复音**），项目已有的 ONNX Runtime 1.31 与模型分发
机制原样复用，**不引任何新依赖**，同时把 85 MB 的 CREPE 从安装包里拿掉。

---

## 1. 为什么这个换法是合理的（不是换个模型碰运气）

| 维度 | MATCH（现在） | Basic Pitch |
|---|---|---|
| 决策参数 | 2,148（3 个 GRU + 1 个注意力头） | 36,037（32 层 Conv 的整网） |
| 模型体积 | CREPE **85 MB** + tail 17 KB | **226,044 B**（单文件） |
| 信号输入 | 先轨道 → 再"剪一个周期"当波表 | 原始波形直接进网，端到端出后验图 |
| 复音 | **不支持**（单条 f0） | 支持（onset / note / contour 三张图各自独立） |
| 输出 | 一个周期 + attack/decay/sustain | 音符事件（起始帧 / 音高 / 时长）+ 滑音曲线 |
| 非稳态素材 | 崩（静音、inf pitch） | 不适用，本来就不用剪周期 |
| 实测推理 | — | **13.4 ms / 2 秒窗口**（CPU，ORT 1.31，本机实测） |

**我实测到的硬数据**（不是查资料得来的，是下载模型跑出来的）：

```
输入   serving_default_input_2:0   [N, 43844, 1]      float32
输出   StatefulPartitionedCall:2   [N, 172, 88]
       StatefulPartitionedCall:1   [N, 172, 88]
       StatefulPartitionedCall:0   [N, 172, 264]
参数   36,037          算子   Conv×32 / Pad×24 / Slice×11 / Reshape×67 …
sha256 2c3c1d144bfa61ad236e92e169c13535c880469a12a047d4e73451f2c059a0ec
```

`43844 = 22050 × 2 − 256`，也就是说模型自己吃 2 秒原始音频、自己做 CQT，**不需要我们写特征
提取**。这跟 MATCH 那套"先 CREPE 出 f0、再剪周期"的链路是两个复杂度量级。

侧面印证：`sha256` 与我下载的官方仓库版本、以及 Hugging Face 上独立分发的同一模型
（`Andremi/audioweb-models`）**三方逐位一致**，模型是正品，不是魔改。

### 1.1 我已经用我们自己的素材跑过了（`_ws/scratch/probe_notes.py`）

不是查资料，是拿 226 KB 的模型在三条输入上跑出来的（解码器是简化版，够回答"能不能用"）：

| 输入 | 期望 | 结果 |
|---|---|---|
| 合成旋律 C4→E4→G4→C5 | 4 个音高 | **4/4 命中** |
| 合成和弦 C4+E4+G4 | 3 个同时 | **3/3 命中**（复音成立），多 1 个 C5 |
| 真实素材 `pluck16_lead0960` | f0 = 220.08 Hz | **1 个音 A3**，音高正确 |

`probe_polyphony.py` 把复音往上推（带限锯齿、2 s、稳态、均值池化，候选阈值 0.25）：

| 同时音数 | 音高 | 命中 | 误检 |
|---|---|---|---|
| 1 | C4 | 1/1 | 0 |
| 2 | C4 E4 | 2/2 | 0 |
| 3 | C4 E4 G4 | 3/3 | 0 |
| 4 | C4 E4 G4 B4 | 4/4 | 0 |
| 5 | C4 E4 G4 B4 D5 | 5/5 | 0 |
| 3（宽排列） | C3 G3 E4 | 3/3 | 0 |

`probe_intervals.py` 单独压两音音程（7 种音程 × 纯正弦/带限锯齿）：
**14/14 两个真音高都在 top-2**，包括小二度（C4 0.735 / C#4 0.810）和纯八度
（C4 0.765 / C5 0.451）。单音输入**不会凭空冒出八度**（1 音用例 extras 为空）。

三条结论：

- **音高、复音、音程分辨都对**，不需要换模型；
- 唯一多出来的是 C5（C4 的八度），出现在"简化解码器 + 均值统计"里，官方解码器的
  `melodia_trick` + harmonics 抑制 + `energy_tol` 就是处理这个的。**P1 照官方移植，别自己发明。**
- 实测到的真实边界是**高音区谐波不足**，不是八度误判：`abstract_comb.wav`
  （自相关周期性 0.88 @ 1575 Hz，谱平坦度 0.011，确定有音高）→ **0 音符**。
  1575 Hz 只有 2 个谐波落在模型有效范围内（3150 Hz，第 3 个 4725 Hz 已越过 CQT 上界），
  谐波太少判不出。这类素材要单独在页面报"音高不明确"，不能报成功。
  对照组：噪声类 `abstract_spark`（平坦度 0.298）出 0 音符，**这是正确行为**。

### 1.2 一个必须先纠正的错误：输出通道的语义

> 这段是 2026-10-24 事后补的。**它推翻了本文档初版 §3 的写法**，也推翻了
> `probe_notes.py` 里的一句注释。不纠正的话 P1 会照着错的写。

ONNX 的 graph 输出顺序是 `[:2 (88), :1 (88), :0 (264)]`，而 **`:1` 才是 note 后验图，
`:2` 是 onset 后验图** —— 与初版写反了。两条独立证据：

| 证据 | 做法 | 结果 |
|---|---|---|
| 语义对撞 | 已知 C4+E4+G4 的和弦，分别把两张 88 图当 note 去解码 | `note=:1` → **4 音符 C4 C5 E4 G4**；`note=:2` → **0 音符** |
| 稀疏度 | 统计 `>0.3` 的占比 | `:1` = 3.3%（持续），`:2` = 0.2%（瞬态）—— 相差 16 倍，与 note/onset 的定义一致 |

初版的错误来自 `probe_notes.py` 里一句写反的注释（"`:2` is the note posterior"）。
**那个脚本的代码是对的**（它按列表索引取 `got[0]` 当 onset、`got[1]` 当 note），
只有注释错了；而我按注释去写新探针，于是把两张图对调，得到"满屏谐波、真实素材 0 音符"的
假象，并据此判断"模型效果差"。**这是本轮最贵的一次误读，记在这里。**

现在 `probe_*.py` 统一用**稀疏度比值**选 note 图（`(>0.3).mean()` 大的那张），
不再依赖 `:N` 后缀或列表下标，重新导出模型也不会静默换回来。


---

## 2. 候选方案对比

| 方案 | 许可 | 体积 | 复音 | 能嵌 C++ | 结论 |
|---|---|---|---|---|---|
| **Spotify Basic Pitch（ONNX）** | **Apache-2.0（代码+权重）** | 226 KB | ✅ | ✅ 纯 ONNX | **选它** |
| NeuralNote | Apache-2.0（**不是 AGPL**，已核） | — | ✅ | ✅ JUCE | **只当参考实现**，不抄代码 |
| 复用现有 CREPE 做单音 | 已在本仓 | 85 MB | ❌ | ✅ | 只适合人声/贝斯，覆盖面太窄 |
| MT3 / Magenta | Apache-2.0 | 数百 MB（T5） | ✅ | ❌ 需 TF/JAX | 太重，放弃 |
| Omnizart | MIT | 大 | ✅ | ❌ Python 研究代码 | 放弃 |
| librosa `pyin` | ISC | 无模型 | ❌ | ❌ Python | 只能做对照基线 |
| aubio | GPL | 小 | ❌ | ✅ | GPL 传染，且单音 |
| piano_transcription_inference | Apache-2.0 | 中 | ✅ 仅钢琴 | ❌ TF | 音色面太窄 |

两点要说明：

- **NeuralNote 是 Apache-2.0**（很多人以为是 AGPL，我查了上游 README，不是）。它和我们同栈
  （JUCE + ONNX Runtime + Basic Pitch），所以它踩过的坑可以直接读。但它把 CNN 切成 4 段喂
  RTNeural，是因为它不想在音频线程跑 ORT —— 我们用离线转谱，不需要那层复杂度，**照抄反而更糟**。
- **AudioBin**（商业插件）的许可清单里写着"Spotify Basic Pitch，Apache-2.0，bundled
  audio-to-MIDI model and adapted inference/note-decoding logic" + ONNX Runtime 1.24。
  也就是说这条路已经有商业产品走通，不是我的推测。

---

## 3. 架构

```
采样（任意采样率 / 声道数）
  │
  ├─① 重采样 → mono 22050 Hz         复用现有 193-tap Blackman 窗 sinc，参数化目标率
  │                                   （现在写死 16000，MatchInput.h:39）
  ├─② 滑窗切片  43844 样本/窗，重叠 30 帧 = 7680 样本
  ├─③ ORT 推理  nmp.onnx → 三张后验图（onset / note / contour）
  ├─④ 音符解码  onset 阈值 0.5、frame 阈值 0.3、最短 127.7 ms、melodia trick
  ├─⑤ 后处理    量化到网格、velocity、音域过滤（A0 27.5 Hz–C8 4186 Hz）、重叠合并
  └─⑥ 三个出口
        ├─ 导出 .mid        juce::MidiFile，完整演奏 + pitch bend
        ├─ 写入 pattern     钢琴卷帘，受容量限制（见 §4）
        └─ 拖拽到 DAW       DragAndDropContainer
```

默认参数取官方值（`DEFAULT_ONSET_THRESHOLD=0.5`、`DEFAULT_FRAME_THRESHOLD=0.3`、
`DEFAULT_MINIMUM_NOTE_LENGTH_MS=127.7`、`DEFAULT_OVERLAPPING_FRAMES=30`），
全部做成可调，不做成硬编码 —— 因为默认值是"通用乐器"折中，人声和弦乐需要更低的 onset 阈值。

**三个输出的语义已实测确定**（见 §1.2）：`:1` = note、`:2` = onset、`:0` = contour。
不要按 ONNX 里的 `:N` 后缀顺序推断，也别按 `sess.run` 返回的列表下标推断 —— 用稀疏度比值选。
症状是真实素材一个音符都出不来，或者满屏谐波。


---

## 4. 一个必须先解决的容量矛盾（这是真问题）

`Source/NotePattern.h` 的硬限制：

| 限制 | 值 | 后果 |
|---|---|---|
| `kMaxNotes` | **256** | 30 秒演奏轻松几百个音符，塞不进去 |
| `kMaxTicks` | **768**（32 步 × 24 tick，两小节 16 分） | 只能放两小节 |
| `Note` 字段 | `start / pitch / velocity / length` | **没有 pitch bend**，滑音无处存 |

所以三个出口的能力边界不一样，不能混着说：

- **导出 .mid**：无限长，带 pitch bend —— 这是"完整演奏"的出口
- **写入 pattern**：只能取一段（我建议默认"当前可见的两小节"），滑音丢失（pattern 没这个字段）
- 若要整段进 pattern：按小节自动切片，连续占多个 pattern —— 这个加法我建议**放到 P4**，
  先把单段跑通

这条如果不写清楚，做出来的东西就是"转出来只有两小节、还没滑音"，然后被当成 bug。

---

## 5. 分阶段

| 阶段 | 内容 | 工作量 | 判据 |
|---|---|---|---|
| **P0 下架** | 删 MATCH（§7 清单）、页面骨架换成 TRANSCRIBE、控制口 `match` → `transcribe` | 0.5 天 | 构建绿；`match` 命令消失；页面能开但空 |
| **P1 引擎** | `TranscribeEngine`（滑窗 + ORT + 解码 + 后处理）；控制口返回音符 JSON | 1 天 | 合成 ground truth 回环 F1：单音 ≥0.95、和弦 ≥0.85 |
| **P2 页面** | 落区 / 波形 / 卷帘预览 / 参数 / 三个出口 | 1.5 天 | 拖进即转，预览与导出的 .mid 音符一致 |
| **P3 判据** | `tools/check_transcribe.py`（合成集 + 真实素材 + 性能预算） | 0.5 天 | 见 §6 |
| **P4 打磨** | 量化/音域/最短时长滑块、速度、撤销、错误态、多 pattern 切片 | 1 天 | — |

P0 和 P1 之间没有依赖倒置：P0 先让页面能编译，P1 让引擎出数，**P1 完成后就能用控制口做回归，
不用等 UI** —— 这是 MATCH 那条线的教训（UI 先做完，引擎坏了才发现）。

---

## 6. 验收判据（可自动化，不靠耳朵）

1. **合成回环**（主判据，可控 ground truth）
   Python 生成已知音符序列（正弦/锯齿 + 包络）→ 22050 单声道 wav → 转谱 → 与输入音符列表比。
   阈值：音高精确率 100%（错八度算失败）、onset 误差 ≤ 25 ms、F1 ≥ 0.95（单音）/ 0.85（三音和弦）。
2. **真实素材**：至少 3 条 —— 人声单音、吉他扫弦、钢琴和弦。判据是"人工听一遍 + 抽查音符数"，
   这一条**不设自动通过线**，因为真实素材没有 ground truth，别造假指标。
3. **性能**：60 秒素材端到端 < 2 秒（实测 13.4 ms/2s 窗口 → 30 窗口约 0.4 s，余量给解码）。
4. **无网络**：模型进 `resources/models/`（226 KB），运行时不下载、不联网。
5. **降级**：模型缺失 → 页面报"引擎不可用"，不崩（沿用 `SynthMatchPaths` 现有行为）。
6. **不许回归**：`check_alignment.py` 这类 MATCH 专用判据要随功能一起删，不留死脚本。

---

## 7. 删除清单

### 删（约 5,300 行）

| 文件 | 行数 | 说明 |
|---|---|---|
| `Source/ui/MatchPage.h` | 1,852 | 整页 |
| `Source/ControlServer_Match.cpp` | 307 | 控制口 match |
| `Source/SynthMatch/MatchEngine.{h,cpp}` | 223 + 293 | 引擎主流程 |
| `Source/SynthMatch/WavetablePick.{h,cpp}` | 85 + 272 | 剪周期 |
| `Source/SynthMatch/PresetWriter.h` | 183 | .vital 写出 |
| `Source/MatchTable.h` | 94 | 只被 MatchPage 用 |
| `resources/syntheon/init.vital` | 250 KB | .vital 模板 |
| `resources/models/crepe_model.onnx` | **85 MB** | 不再需要（装包减重） |
| `resources/models/wtsv2_tail.onnx` | 17 KB | 同上 |
| `tools/sample2preset/`（3 个）+ 5 个验收脚本 | — | 随功能删 |
| `docs/` 四份 MATCH 文档 | — | 归档里已有 |

### 留，改造

| 文件 | 改造 |
|---|---|
| `Source/MatchInput.h` | → `TranscribeInput.h`：`kTargetRate` 16k 参数化成 `resampleTo(target)`，其余（windowed sinc）原样 |
| `Source/SynthMatch/OrtRuntime.*`、`OrtSession.*` | → `Source/Transcribe/`，逻辑不动（ORT 1.31 已验证能跑这个模型） |
| `Source/SynthMatch/SynthMatchPaths.*` | → `Source/Transcribe/TranscribePaths.*`，搜索顺序不动 |
| `Source/SynthMatch/{PitchTrack,OnsetTrack,Loudness}` | **不进构建**，留在归档（单音模式若以后要做再取） |

### 不动

`PresetBrowserPage.h`（预设浏览是另一个功能）、`PianoRollPage.h`、`NotePattern.h`、
`third_party/onnxruntime/`。

---

## 8. 风险 / 明确不做

| 项 | 说明 |
|---|---|
| 鼓组、无音高素材 | 出不了音符。页面必须明说"没有检测到音高"，不能像 MATCH 那样报成功 |
| 混音（多乐器同轨） | 准确率会差。要准必须先分离（Demucs ONNX，MIT，可行但不在本期） |
| 实时转谱 | 不做。CQT 需要 >1 s 上下文，Basic Pitch 本身还有约 120 ms 延迟，NeuralNote 也不做 |
| 音域 | 模型只有 88 键（A0 27.5 Hz – C8 4186 Hz），超范围丢弃并提示 |
| 半音/微分音 | note 分支 1 bin/半音，只有 contour 分支有 1/3 半音。要滑音精度必须读 contour |
| 重采样混叠 | 22.05 kHz 比 16 kHz 更靠近 Nyquist，现有 sinc 核参数化后要重测混叠（44.1k→22.05k 是整数比 2:1，反而简单） |

---

## 9. 许可合规

- Basic Pitch：**代码与权重均 Apache-2.0**，可商用。需要带 Spotify 版权声明 + 上游 `NOTICE`，
  并在界面"关于/第三方"里列出。
- ONNX Runtime：MIT（已在 `third_party/onnxruntime/LICENSE`）。
- 模型来源写进 `resources/models/README.md`：下载 URL、版本、**sha256**
  （`2c3c1d14…59a0ec`），以及"这是官方 icassp_2022 nmp.onnx，未做任何改动"。
- 不引入 NeuralNote 代码（虽然同为 Apache-2.0，没有必要的理由就不增加义务）。

---

## 10. 要你拍板的三件事

1. **页面叫什么**：`TRANSCRIBE`？`MIDI`？还是保留 `MATCH` 位置换个图标？
2. **pattern 出口的范围**：只做"当前可见两小节"（我倾向）还是要"按小节自动切片写多个 pattern"？
3. **要不要保留单音精细模式**（复用 CREPE，人声/贝斯滑音更准）：
   我建议**先不做**，Basic Pitch 够用，这样 85 MB 的 CREPE 能彻底删掉，装包直接瘦 85 MB。
   如果以后发现人声转谱不行，再从归档里取回来 —— 归档里连二进制都留着了。

拍板后我按 P0 → P1 走，P1 完成先给你一份控制口跑出来的音符对照（合成素材 + 真实素材），
确认转谱质量可接受再做 UI。

---

## 11. P0 落地记录（2026-10-24）

已执行，构建 `exit=0`、`error C` 零处，产物 `D:/osb-ws_sample2midi`。

**删除**：`MatchPage.h`(1,852) / `ControlServer_Match.cpp`(307) / `SynthMatch` 引擎与切表
(1,125) / `MatchTable.h`(94) / `MatchInput.h`(208) / `init.vital` / CREPE 85 MB + tail——
合计 49 个文件、**-11,946 行**（含四份对齐文档与 sample2preset 工具组）。

**保留并改名**：`SynthMatch/{OrtRuntime,OrtSession,SynthMatchPaths}` → `Source/Transcribe/`，
命名空间 `ossm` → `ostr`，路径头改 `TranscribePaths`；`resampleTo16k` 那套窗口 sinc 随
`MatchInput.h` 一起归档，P1 以 `TranscribeInput.h` 的形式带着 22050 目标率回来。

**两处原本会被顺手删掉的东西，已单独接住**：

1. `page` / `shapetest` 原挂在 `ControlServer_Match.cpp` 里，与 MATCH 无关。
   `page` 是**所有截图验证的唯一通道**（tab bar 没有可注入 click 的缝隙），删掉会静默
   断掉整条验证链。已迁到 `Source/ControlServer_Page.cpp`。
2. `page ... snapshot` 原来写死渲染 match 页。现在渲染**当前页**（`currentPage()`），
   并且回**真实的标签名**而不是请求里的名字 —— 实测：改之前 `page MATCH` 回 `ok` 并
   返回一张 TRANSCRIBE 的图，一个还在用旧标签名的 harness 会把它当成"页还在"。

**验收（在产物上跑，脚本 `_ws/scratch/check_p0.py`）**：

```
ping                          {"ok": true}
page TRANSCRIBE + snapshot     写出 PNG，页面渲染正常
page MATCH                     {"error": "no page named 'MATCH'; the strip holds:
                                AI, OSC, SAMPLE, FX, MODULES, MATRIX, ROLL, REC,
                                TRANSCRIBE, PRESETS (in front now: TRANSCRIBE)"}
match ...                      {"error": "unknown cmd: match"}
help                           不再列 match，仍列 page
```

标签栏实测 10 个标签在 1060 逻辑宽下全部完整显示，`TRANSCRIBE` 未被裁切。
