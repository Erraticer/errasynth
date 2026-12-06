# 交接：TRANSCRIBE —— 采样 → MIDI 音符（2026-10-24）

> 给**新会话**的执行文档。目标是你照着这份就能独立干完 P1，不需要回头问上一轮做了什么。
> 事实分三类，读的时候别混：
> **[实测]** 我自己跑出来的数字，附脚本路径；**[已拍板]** erra 定的产品口径，不许重开讨论；
> **[待办]** 还没做，你来做。

---

## 0. 三十秒现状

**这个功能一句话**：用户给一个采样（wav / 用户拖进来的素材），我们认出里面的**音符**，
写到钢琴卷帘的**当前两小节**上。

**已经做完（P0）**：老的 MATCH（采样转预设）整个下架并归档，TRANSCRIBE 的骨架立起来了。
推理层（onnxruntime 运行时、会话封装、模型路径解析）完整保留并改名，构建 `exit=0 / error C 0`，
产物 25,454,080 B。**没装机**——现在机器上跑的还是有 MATCH 的旧版。

**你这一段（P1）要做的**：把"音频 → 音符列表"这条链在**引擎里**跑通，出一个控制口命令，
用探针已有的判据验收。页面先不动（骨架在，UI 是 P2）。

**三件不许重新讨论的事**：换模型、产物定义、稳态素材输出一个根音。
理由分别在 §3、§1、§1.2，都带实测数字。

> ⚠ **2026-10-24 第二轮已修订"换模型"这一条**：上面"不换模型"的结论建立在
> "用户拖的都是合成器素材"这个前提上。前提换成"任意音频（含歌曲片段/混音）"之后，
> 实测出现压倒性反证 —— **混音里 Basic Pitch 只听得见贝斯（105 个音全在 D#1–G#3）**。
> 读 `TRANSCRIBE_MODEL_REEVAL.md`，P1 范围可能要加"分频段转谱"。
> 产物定义、稳态出根音这两条**不受影响，仍然不许重开**。

---

## 1. 产物定义（已拍板，照做）

| 项 | 口径 | 备注 |
|---|---|---|
| 输入 | **一个音频文件路径**（wav/aiff/flac，readable by JUCE） | 不是实时输入，不是录音 |
| 输出 | **卷帘上的音符**（`NotePattern::notes[]`） | [已拍板] |
| 落点 | **当前两小节**（`kMaxTicks = 768` = 2 bar @ 4/4） | [已拍板] 超出的丢弃并计数 |
| 上限 | `kMaxNotes = 256`，`NotePattern::place()` 满了返回 false | 必须计数上报，不许静默丢 |
| **不做** | 导出 `.mid` 文件、单音（monophonic）模式 | [已拍板] 导出会丢弯音信息，两件事不混着承诺 |
| 页面名 | `TRANSCRIBE`（标签、`SectionId::transcribe` 已就位） | [已拍板] 不叫 MATCH |

### 1.1 线程

转谱**不许在音频线程**跑（一次 2 秒窗口 CPU 13.4 ms [实测]，音频块 5 ms）。
跑在控制口自己的服务线程，或者 `juce::Thread`。**写卷帘必须在消息线程**
（照 `ControlServer_Pattern.cpp` 的 `onMessageThread` 用法）。

### 1.2 稳态素材输出什么（[已拍板]，选 A）

一个 220 Hz 锯齿采样天然带 220/440/660… 一串谐波。转出来是几个音？

| 方案 | 输出 | 结论 |
|---|---|---|
| **A** | **一个 A3 长音** | **采用** |
| B | 一个 A3 + 页面标注"含 16 个谐波" | 不做（页面文案留 P2 再议） |
| C | A3 A4 E5 A5… 铺 16 个音 | **禁止**，这就是上一版"效果差"的来源之一 |

**为什么必须做成开关**：纯八度（A3+A4）和"带二次谐波的 A3"在频谱信息上**不可分**，
是产品约定不是技术结论。所以谐波族归并要做成 `mergeHarmonics` 开关（默认开），
关掉时回到 C 的行为。真和弦实测**不误伤**（§3.4）。

---

## 2. 代码地图

### 2.1 已有、你在 P1 要动的

| 文件 | 现状 | 你要做什么 |
|---|---|---|
| `Source/Transcribe/OrtRuntime.{h,cpp}` | 完整。`LoadLibrary` 找 `onnxruntime.dll`，解析 `OrtGetApiBase`；缺 DLL 只降级不崩 | **不动** |
| `Source/Transcribe/OrtSession.{h,cpp}` | `open()` / `run1()`（1 进 1 出）/ `run2()`（2 进 N 出）/ `basicPitchSession()` | ★ **缺 1 进 3 出**（见坑 0）+ **加锁**（见坑 8） |
| `Source/Transcribe/TranscribePaths.{h,cpp}` | 完整。三级搜索 standalone / VST3 Resources / dev tree；`ERRA_SYNTH_MATCH_DIR` 覆盖 | **不动**（变量名故意没改，抓图/探针都在用） |
| `Source/ui/TranscribePage.h` | 骨架。有 `proc_` 但没接引擎 | P1 只加状态字段；P2 做 UI |
| `Source/ControlServer_Page.cpp` | 完整。`page` / `shapetest` | P1 的 `transcribe` 命令**另开一个文件**，别塞这里 |
| `Source/ControlServer.h` / `.cpp` | 路由在 `ControlServer.cpp:592` 附近 | 注册 `handleTranscribe` |
| `Source/NotePattern.h` | `Note{start,pitch,velocity,length}`，`place()` / `clear()` / `indexOf()` / `normalise()` | **只读参考**，不改 |
| `CMakeLists.txt:139-150` | Transcribe 源列表；模型拷贝带 `if(EXISTS)` 守卫 | 加新 .cpp |

### 2.2 被删掉的（别去找）

`MatchPage.h`(1852 行)、`SynthMatch/{MatchEngine,WavetablePick,PresetWriter,PitchTrack,OnsetTrack,Loudness}`、
`ControlServer_Match.cpp`、`MatchTable.h`、`MatchInput.h`、`init.vital`、
`resources/models/{crepe_model,wtsv2_tail}.onnx`、`tools/sample2preset/`、4 份对齐文档。
一共 −11,946 行 / 50 文件（commit `332125a`）。**旧版源码和二进制在**
`D:\errasynth-archive\match-feature-20261024\`（tag `match-final-20261024`），
需要参考时去那儿，不要往仓库里捡。

### 2.3 探针（P1 的唯一真源，照它移植）

`tools/probe/` 四个脚本，**是 Python 不是产品代码**，但它们就是 P1 要翻译成 C++ 的算法：

| 脚本 | 内容 |
|---|---|
| `probe_notes.py` | 常量 + `windows()` 滑窗 + `infer()` 推理 + `decode()` 简版解码 |
| `probe_onsetless.py` | **`decode_onsetless()` —— P1 解码器的原型**，含无起音兜底 |
| `probe_intervals.py` | 音程对、谐波族归并 `merge_harmonics()` |
| `probe_polyphony.py` | 1→5 音复音扫描 |

跑法见 `tools/probe/README.md`。它们依赖 `numpy / onnxruntime / soundfile`，
本机现成环境是 **`D:\synth-eval\venv\Scripts\python.exe`**（managed 的那个 venv 没装 ort）。

另有一个**C++ 探针**（不是原型，是回归判据）：

| 探针 | 项数 | 内容 |
|---|---|---|
| `tools/note_pattern_test` | **14** | 写完卷帘后**存读一轮还在不在**（§3.8）。`growToFitNotes()` 覆盖末音、只涨不缩、空表不动、算上 swing、停在 `kMaxTicks`；另有一项反向证据 —— 不调它时往返确实丢音。**不需要构建树**（`NotePattern.h` 里没有 JUCE），只要 MSVC |

---

## 3. 事实基线（[实测]，别重复测，除非你怀疑结论）

### 3.1 模型

| 项 | 值 |
|---|---|
| 名字 | Spotify **Basic Pitch**（`nmp.onnx`，官方 `basic-pitch` v0.4.0） |
| 体积 | **230,444 B** |
| sha256 | `2c3c1d144bfa61ad236e92e169c13535c880469a12a047d4e73451f2c059a0ec` |
| 参数 | 36,037 |
| 许可 | 代码 Apache-2.0（权重训练数据有隐患，见 §3.7 末） |
| 输入 | `[N, 43844, 1]` float32，2 s @ 22050，**单通道** |
| 输出 | 三张：`[N,172,88]`、`[N,172,88]`、`[N,172,264]` |
| 帧率 | 22050/256 = **86.1328 fps** |
| 推理 | **13.4 ms / 2 s 窗口**（CPU EP，单线程，实测中位数） |

**模型文件不在仓库里**（`resources/models/` 只有 README）。要用就从这儿拷：

```bash
cp /d/synth-eval/refs/basicpitch/nmp.onnx \
   /d/errasynth-ws/sample2midi/resources/models/basic_pitch.onnx
```

CMake 有 `if(EXISTS)` 守卫，拷进去后**不用改 CMakeLists**，重编就会带到三个格式的产物目录。
`third_party/onnxruntime/lib/onnxruntime.dll`（19,288,928 B）已在，不需要额外准备。

### 3.2 ★ 输出通道语义（踩过两次，必须按这个来）

| 输出名 | 语义 | 宽度 |
|---|---|---|
| `StatefulPartitionedCall:1` | **note 后验**（持续） | 88 |
| `StatefulPartitionedCall:2` | **onset 后验**（瞬态） | 88 |
| `StatefulPartitionedCall:0` | contour | 264 |

**不要按 `:N` 后缀选，也不要按 `sess.run()` 返回的列表下标选** —— 两者都可能不一致。
可靠判据是**稀疏度**：两张 88 宽的图里，`(>0.3).mean()` 大的那张是 note（**3.3% vs 0.2%**）。
读反的症状是"真实素材 0 音符"，看起来完全像模型坏了。

C++ 侧对应：`sess.getOutputs()` 的顺序 → 按**宽度 + 稀疏度**判定，写死并断言。

### 3.3 ★ 瓶颈是解码器，不是模型

拿自有素材集（`D:\errasynth-ws\sample2preset\_ws\scratch\src\*.wav`，共 28 个）里的
**18 个 220 Hz 素材**测（`tools/probe/probe_onsetless.py`）：

| | 结果 |
|---|---|
| note 后验 @ 正确音高 | **0.643–0.840**，argmax 全是正确的 A3 |
| onset 后验 @ 正确音高 | **0.086–0.221**（最高只有 0.5 阈值的 44%） |
| 按官方逻辑（onset ≥ 0.5 才承认音符） | **7 / 18** |
| 加"无起音兜底"（段头无 onset 峰 → 用段起点，速度 ×0.6） | **18 / 18** |
| 误检代价 | noise 0→1、`abstract_cloud` 1→2、`abstract_comb` 4→6（后两个官方本来就错） |

根因：`basic_pitch` 解码器是给**演奏录音**写的，靠 attack 定音符起点。
合成器素材（循环波表 / pad / sustain）没有起音。**ErraSynth 是合成器，主场景正面命中。**
⇒ **排查顺序固定：先看 note 后验有没有峰，再看 onset。** 反过来会得出"模型坏了"。

### 3.4 谐波族归并（兜底路径的必然配套）

判据：频率比接近整数（容差 3%）→ 同一谐波族，留最低那个；非整数 → 真复音，全留。

| 素材 | 归并前 | 归并后 |
|---|---|---|
| 稳态素材 11 个 | `flat16` 3 个音、`four` 3 个、`h1h6/h1h12` 各 2 个 | **11/11 收回一个 A3** |
| 三和弦 C4/E4/G4 | 3 | 3 ✅ |
| 四音 C4/E4/G4/B4 | 4 | 4 ✅ |
| 小二度 C4/C#4（比 1.059） | 2 | 2 ✅ |
| 纯八度 C4+C5（比 2.0） | 2 | **1** ⚠ 物理不可分 → 必须是开关 |

### 3.5 前端四条（两条是负结果，别照着改）

用 14 个合成用例做帧级 F1（`tools/probe/probe_frontend.py`）：

| 项 | 实测 | 结论 |
|---|---|---|
| 重采样 linear / `resample_poly` / `soxr_hq` | **0.983 / 0.983 / 0.983** —— 完全一样 | **不用动**。上一轮"线性插值混叠污染 CQT"的判断是**错的** |
| HPSS 预处理 | F1 0.983→**0.993**，recall 0.969→0.996，precision 0.996→0.990，代价 **69.1 ms/2s** | 可选，**不是救命药**。P1 不做 |
| 输入电平 0 / −20 / −40 dBFS | 0.983 / 0.981 / 0.973 | 不需要强制归一化 |
| **反相立体声取平均** | RMS 还有 0.099，却 **0 音符**（单通道 3 个） | ★ **必须取能量大的通道**，禁止 `y.mean(axis=1)` |

### 3.6 性能预算（2 秒素材，CPU）

```
resample_poly 44.1k→22.05k   0.8 ms
ORT 推理（单窗口）          13.8 ms
--- 合计（不含 HPSS）        14.6 ms
含 HPSS @22.05k            83.7 ms
```

4 秒素材 = 3 个窗口（见 §4.2），约 **45 ms**。远低于"用户能忍"。

### 3.7 边界与两件已知隐患

- **真实失败边界**：`abstract_comb.wav`（1575 Hz 强周期，谱平坦度 0.011）→ **0 音符**。
  原因不是模型笨：1575 Hz 只有 2 个谐波落在内部 CQT 有效范围内，第 3 个 4725 Hz 越界。
  **这类要报"音高不明确"，不能静默返回空**（见 §5 判据）。
- **许可隐患（不在 P1 范围，但要知道）**：HF 上 `baroned/musicnote-ondevice-models` 把
  Basic Pitch 权重标为 "trained on data incl. MAESTRO/MedleyDB, non-commercial: not cleared
  to ship"。Spotify 以 Apache-2.0 发布，但下游有人按训练数据许可判它不能随商业产品分发。
  洗掉的办法是**只用自合成数据微调**（§5 第 5 段，可选）。

### 3.8 ★ 写长素材必须同时撑 length（2026-10-29 实测，会静默丢音符）

**症状**：转谱一段 12 s 素材，卷帘上画出 14 个音；`pattern get` → `pattern load`
（= 存工程再打开走的那条路）只回来 10 个。

**根因是两个各自正确的半边**：

| 半边 | 它做的 | 单独看对不对 |
|---|---|---|
| 转谱写入 | 音符按素材**自己的秒数**落，可以到 12 s 处 | 对，不做时间伸缩是既定的 |
| `NotePattern::normalise()` | 丢掉 `start >= length` 的音 | 对，卷帘长度手柄就是靠它砍尾巴的 |

新卷帘的 `length` 是 `kDefaultSteps`（4 小节 = 1536 tick = 8 s @120 BPM），
12 s 的素材有 6 个音落在外面 ⇒ 界面上看得见，**存工程重开就没了**。
丢数据的地方和写数据的地方不是同一处，所以它读起来像"画面 bug"，活了很久。

**规矩**：任何"从外面把音符铺进卷帘"的路径（页面 `finishJob`、控制口 `transcribe`、
将来的文件导入），`place()` 之后必须调一次 `NotePattern::growToFitNotes()`。
它只往上撑（用户手动缩短是故意的，不能被一次写入撤销），对齐到 **step** 而不是 bar
（素材是按秒选的，对齐到小节会凭空塞进最多四分之三小节的静音）。

**判据**：`tools/note_pattern_test`（14 项，不需要构建树 —— `NotePattern.h` 里没有 JUCE）。
其中一项是**反向证据**：不调 `growToFitNotes()` 时往返确实丢音，所以这个探针能抓到这类回退。

**同一类坑的两处**：`kDefaultSteps` 曾经是 1 小节，分散在四处（成员、`reset()`、
`fromString()`、控制口的默认值）。现在是唯一常量，探针 P1 盯着它 —— 因为上面这条
"撑多长"的算法只在"默认多长"确定时才有意义。

---

## 4. P1 流水线（要写成什么）

### 4.1 数据流

```
文件路径
  → [1] 读文件（juce::AudioFormatManager，juce::AudioFormatReader）
  → [2] 单声道化：★ 取能量大的通道（不是平均）
  → [3] 重采样到 22050（juce::LagrangeInterpolator 或 ResamplingAudioSource 都行，
         §3.5 已证明精度不敏感）
  → [4] 滑窗切 43844（§4.2）
  → [5] 每窗 run1 → 三张输出，按 §3.2 认出 note / onset
  → [6] 拼接（丢掉每窗重叠的尾部 30 帧）
  → [7] 解码（§4.3，照 probe_onsetless.py）
  → [8] 谐波族归并（§4.4，可开关）
  → [9] 秒 → tick（§4.5）
  → [10] 写入 NotePattern（消息线程）
```

### 4.2 滑窗参数（照 `probe_notes.py::windows()`）

```
WIN        = 43844
overlap    = 30 帧 × 256 = 7680 采样
hop        = 43844 - 7680 = 36164 采样（≈ 1.64 s）
```
短于 WIN 的补零到 WIN。最后一窗若够不到结尾，用 `len - WIN` 起点再补一窗。

### 4.3 解码口径（`decode_onsetless` 的关键几条，照抄不要发明）

1. **note 后验 ≥ 0.3** 连续存在 → 一条轨迹；
2. **onset 后验 ≥ 0.5** 且落在轨迹头部 → 正常起音；
3. **段头没有 onset 峰** → 用段起点当起音，**速度 × 0.6**（这条是 18/18 的关键）；
4. **最短 11 帧（127.7 ms）** 滤毛刺；
5. 速度取轨迹内 note 后验的**均值**（**不要取 max**，起音瞬间的宽频毛刺会把 E6 拉成最强 bin）；
6. `energy_tol` / `melodia_trick`：**先不要加**。上一轮实测它们不是瓶颈，加了要重新标定。

### 4.4 谐波族归并

按速度从强到弱排序，逐个检查与已保留音的频率比 `r = f/f_kept`，取 `r>1`；
若 `n = round(r) >= 2` 且 `|r-n|/n <= 0.03` → 视为谐波，丢弃（并把被归并的那个标记出来，
页面以后要显示"含 N 个谐波"）。**开关默认开**。

### 4.5 ★ 秒 → tick（这一步上一轮没定，你必须在 P1 定下来）

卷帘单位是 tick（`kPpq = 96`），转谱给的是秒。需要一个 tempo：

```cpp
const double bpm = processor.internalBpm();          // 已有，20..300，默认 120
const double ticksPerSecond = bpm / 60.0 * NotePattern::kPpq;   // 120 BPM → 192
start_tick  = (int) std::lround (t_seconds       * ticksPerSecond);
len_ticks   = std::max (1, (int) std::lround (dur_seconds * ticksPerSecond));
```

**后果要写进报告**：120 BPM 下 `kMaxTicks = 6144` = **32.0 秒**（16 小节），
而新卷帘的默认长度 `kDefaultSteps = 64` 步 = **4 小节 = 8.0 秒**。
（这两个数在本文件里曾是 `768` / 4.0 秒 / 一小节 —— 那是 `kDefaultSteps` 还是 1 小节时的读数，
不要照抄。）⇒ 一段 2 秒的素材只占前四分之一小节；超过 8 秒的素材**必须**同时把
`length` 撑开，否则存工程会丢尾巴，见 §3.8。若 erra 觉得"拖进来就该铺满"，
那是另一个功能（时间伸缩），**不是 P1 的事**，先按真实秒数写。

### 4.6 结果结构（建议）

```cpp
namespace ostr {
struct TranscribedNote { int start; int pitch; float velocity; int length; };
struct Result {
    std::vector<TranscribedNote> notes;
    int  droppedNotes = 0;      // 超过 kMaxNotes 或超出 kMaxTicks 的
    double bpm = 120.0;
    double durationSeconds = 0.0;
    int    windowCount = 0;
    bool   unvoiced = false;    // 谐波太少/无音高 → 页面要明说，不是静默 0
    std::string note;            // 给用户的解释，例如 "periodic but too few harmonics"
    std::string error;           // 空 = 成功
};
}
```

---

## 5. 作业单（5 段，前 4 段是 P1）

### 第 1 段：引擎

**先补推理层的洞**（坑 0）：`OrtSession` 需要 **1 进 3 出** + 拿得到每张输出图的形状。
把 `run2` 的实现提成通用的 `runMany`，`run2` 留薄封装。这一步单独提交，
提交后跑一次三件套（§7.4），确认 `controls == 852 / engineParams == 874` 没变。

然后新增 `Source/Transcribe/TranscribeEngine.{h,cpp}`，实现 §4 全流程。
接口建议：

```cpp
namespace ostr {
    bool available();                            // ORT DLL + 模型都在
    std::string unavailableReason();
    Result transcribe (const juce::File&, bool mergeHarmonics);   // 纯计算，不碰引擎状态
    juce::String selftest();                     // 见第 3 段
}
```

**验收**：临时写个 `_ws/scratch/` 的一次性 main，或直接借控制口（第 2 段）；
判据是 §3.3 那 18 个素材出 18 个 A3。

### 第 2 段：控制口 `transcribe`

新文件 `Source/ControlServer_Transcribe.cpp`（照 `ControlServer_Sample.cpp` 的骨架），
在 `ControlServer.cpp` 路由里注册（`handleSample` 附近，注意要**在** `handlePattern` 之前/之后
都行，但别和其它 `cmd` 撞名）。

```jsonc
// 只算，不写。给验收用。
{"cmd":"transcribe","path":"D:\\...\\pluck16.wav"}
{"cmd":"transcribe","path":"...","mergeHarmonics":true,"apply":false}

// 算 + 写卷帘（消息线程）。页面走这条。
{"cmd":"transcribe","path":"...","apply":true}
```

返回：`{ok:true, result:{notes:[[start,pitch,vel,len],...], dropped, bpm, duration, windows,
unvoiced, note}}`。`apply:true` 时再带一份 `pattern` 视图（复用 `ControlServer_Pattern.cpp`
的 `patternView()`）。

⚠ **`ok:false` 的三种情况必须分辨**（别都退化成"没音符"）：
`unavailable`（缺 DLL/模型，带原因）、`unreadable`（文件读不了）、
`unvoiced`（有声音但判不出音高 → `ok:true` + `unvoiced:true` + `notes:[]`）。

### 第 3 段：验收

新脚本 `tools/probe/check_transcribe.py`（或 `_ws/scratch/`，但**建议入库**，P2 还要用）。
四类判据，缺一不可：

| 类 | 用例 | 判据 |
|---|---|---|
| 演奏型 | 合成旋律 C4→E4→G4→C5（有起音） | **F1 ≥ 0.95** |
| 稳态型 | 那 **18 个 220 Hz 自有素材**（`D:\errasynth-ws\sample2preset\_ws\scratch\src\*.wav`，目录共 28 个，按 f0=220 筛） | **根音 100% 且 flat16 只回 1 个音** |
| 静音 / 噪声 | white noise、`abstract_comb` | **返回空且 `unvoiced:true`**，不许静默 0 |
| 反相立体声 | 一轨反相 | 结果 == 单通道结果（不许 0 音符） |

回归门：`python tools/probe/probe_polyphony.py` 的 **1→5 音 recall 1.00 零误检**要保住。

### 第 4 段：页面（P2，先别动）

`Source/ui/TranscribePage.h` 已占位。要做的：拖放/选择文件 → 进度 → 音符数 + "含 N 个谐波"
+ 合并开关 + Apply 按钮 + `unvoiced` 时的明确文案。**UI 细节先问 erra**，别自己设计。

### 第 5 段（可选，只在 P1 做完仍有系统偏差时）

用自合成素材微调 Basic Pitch。代码 Apache-2.0 可再训练，体积不变（还是 230 KB），
还能顺带洗掉 §3.7 的许可隐患。**前置条件：P1 跑完拿到真实 F1，别在没测清楚之前换跑道。**

---

## 6. 每段收尾（照做，缺一不可）

erra 定的四步，第 4 步等他要装机时才做：

```bash
# 1) 提交（前缀 ui: / docs: / 或对应模块）
git add <files> && git commit -F - <<'EOF'
transcribe: ...
EOF

# 2) 合并进 main（main 被主工作树占用，去那边 merge）
cd "/c/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth"
git merge --no-ff ws/sample2midi -m "Merge branch 'ws/sample2midi'"

# 3) 回分支快进对齐
cd /d/errasynth-ws/sample2midi && git merge --ff-only main

# 4) 装机（只在 erra 明确要求时）
bash scripts/install-vst.sh
```

**报告第 5 点（做不到的验收 / 未知项）需要人拍板时才停下来问。**

---

## 7. 具体命令

### 7.1 构建

```bash
cd /d/errasynth-ws/sample2midi
powershell -ExecutionPolicy Bypass -File scripts\build-line.ps1
tail -1 _build.txt                      # 必须是 exit=0
grep -c "error C\|error LNK" _build.txt # 必须是 0
```

构建树：**`D:\osb-ws_sample2midi`**（ws/* 分支自动分树，别和 `C:\osb` 混用）。

### 7.2 控制口

```bash
cd /d/errasynth-ws/sample2midi && python - <<'EOF'
import sys; sys.path.insert(0, "tools")
import errasynth_client as osx
with osx.connect() as s:
    print(s.call(cmd="ping"))
    print(s.call(cmd="page", name="TRANSCRIBE"))
    print(s.call(cmd="transcribe", path=r"D:\errasynth-ws\sample2preset\_ws\scratch\src\pluck16_lead0960.wav"))
EOF
```

端口默认 9765，`ERRA_SYNTH_PORT` 可改；实例发现文件在
`%APPDATA%/ErraSynth/instances/<pid>.json`（Roaming）。

### 7.3 抓图

```bash
# 启动时直接进 TRANSCRIBE 页（比点标签可靠，TAB_X 表里没有新标签）
ERRA_SYNTH_TAB=TRANSCRIBE <path-to-exe>
# 或者先起进程，再用控制口 page name=TRANSCRIBE
```

⚠ `scripts/shoot-editor.py` 和 `tools/shoot_ui.py` 的 `EXE` 常量**写死 `C:\osb`**，
`TAB_X` 表也没有 TRANSCRIBE —— 用分支产物时要么改常量，要么用 `ERRA_SYNTH_TAB`。

### 7.4 三件套验收（改引擎后必跑）

```bash
python scripts/_acceptance.py --skip-fxp     # 快速版
```

判据：`hello.controls == 852`、`hello.engineParams == 874`、`_build.txt` 末行 `exit=0`
且全文 0 个 `error C/LNK`、控制口连续 3 次 <100 ms。**数字变小 = 静默退化**，
这个项目历史上出过一次（掉 102 个控件，编译全过）。

---

## 8. 冷启动必踩（新工作树 / 新会话）

1. **`third_party/wasmtime/lib/wasmtime.lib`（81 MB）和 `third_party/vst2sdk/pluginterfaces`
   被 gitignore 排除**。新建工作树后冷配置会直接失败。从主树拷：
   ```bash
   SRC="/c/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth"
   cp -r "$SRC/third_party/wasmtime/lib" /d/errasynth-ws/sample2midi/third_party/wasmtime/
   cp -r "$SRC/third_party/vst2sdk/pluginterfaces" /d/errasynth-ws/sample2midi/third_party/vst2sdk/
   ```
2. **模型要手动拷**（§3.1），仓库里没有。
3. **`D:\synth-eval\venv\Scripts\python.exe`** 才有 `onnxruntime`；managed venv 没有。

---

## 9. 已知坑（每条一句结论）

0. ★ **`OrtSession` 目前没有 "1 个输入 / 3 个输出" 的入口** —— `run1` 是 1 进 1 出，
   `run2` 是 **2 进 N 出**（它的输入数组写死 `2`）。Basic Pitch 是 **1 进 3 出**，
   **两个都不合用，这是 P1 第一个要改的地方**。建议把 `run2` 的实现提成通用的
   `runMany(inputs, nIn, outputs, nOut, outTensors)`，`run2` 留成薄封装，别复制两份。
   顺带：现在只把输出摊平成 `vector<float>`，**不带形状** —— 至少要能拿到每张图的
   `[frames, bins]`，否则拼接和 tick 换算要靠猜。
1. **输出通道按 `:N` 后缀或列表下标选会读反** → 按宽度 + 稀疏度选（§3.2）。
2. **统计量不能用 `max`** → 用稳态段 `mean`，否则起音瞬间宽频毛刺会把 E6 拉成最强 bin。
3. **onset 门槛会丢光稳态素材**（7/18）→ 必须有"无起音兜底"（§4.3 第 3 条）。
4. **反相立体声 `mean(axis=1)` 直接 0 音符且不报错** → 取能量大的通道（§3.5）。
5. **合成测试信号必须带限**（`sum(sin(2π f k t)/k`，只加到 0.45×SR）。
   `2*((f*t)%1)-1` 在 22.05 kHz 混叠，假谐波看起来完全像模型的错。
6. **归因顺序**：先 note 后验、再 onset、再找模型。上一轮我把 sustain 塌陷归因成"权重退化"，
   实际是固定 4 秒窗口的时长耦合；这一轮又把"满屏谐波"归因成模型缺陷，实际是探针读反通道。
   **两次都是先归因后实测。**
7. **`install-vst.sh` 里有一句 `rm -rf`**，会被 safe-delete hook 拦一次
   （`SAFE_DELETE_FAIL_CLOSED`），整进程被终止。重跑一次就好，模块是覆盖写入不会少。
8. **`OrtSession` 没有锁**。页面的转谱和控制口的转谱可能同时进来 —— P1 必须串行化
   （一把 `juce::CriticalSection`），或者做成"忙就拒绝"。
9. **`page` 命令历史上会静默 no-op 却回 `ok`** —— 已修（现在回真实标签名或明确报错）。
   如果你改动标签，顺手确认它还能把你送到 TRANSCRIBE。
10. **构建日志 `_build.txt` 会被下一次构建覆盖**，验收要在构建之后立刻做。
11. **增量构建不可信**：改 `Source/*.h` 后要 `touch` 相关 `.cpp`，否则可能只 link 不编。

---

## 10. 开工提示词（新会话直接粘）

```
读 /d/errasynth-ws/sample2midi/docs/HANDOFF_TRANSCRIBE.md，按它做 P1。

先做三件事：
1. 检查分支要不要更新：/d/errasynth-ws/sample2midi，独有 = 0 就 git merge --ff-only main，
   对齐后重读要改的文件。
2. 把模型拷到位：cp /d/synth-eval/refs/basicpitch/nmp.onnx resources/models/basic_pitch.onnx
3. 确认 tools/probe/probe_onsetless.py 能跑（用 D:\synth-eval\venv\Scripts\python.exe）。

然后按 §5 第 1→2→3 段做（引擎 → 控制口 transcribe → 验收），页面不要动。
每段结束走 §6 的四步。判据见 §5 第 3 段，一条都不许跳。
做不到的验收项不要糊过去，写清楚为什么、卡在哪。
```

---

## 11. 从哪儿接着读

| 想知道 | 读 |
|---|---|
| 为什么删 MATCH、P0 具体删了什么 | `docs/TRANSCRIBE_PLAN.md` §11 |
| **输入分布变了之后模型/用法怎么重估（含真实混音实测）** | `_notes/docs/TRANSCRIBE_MODEL_REEVAL.md` |
| 候选方案横向对比、许可矩阵、为什么不换模型 | `_notes/docs/TRANSCRIBE_ALTERNATIVES.md` |
| 解码器的实测证据链（7/18 → 18/18 的全过程） | `_notes/docs/TRANSCRIBE_DECODER_FINDINGS.md` |
| 探针的两个坑 + 失败边界 | `tools/probe/README.md` |
| 老 MATCH 的源码 / 二进制 / 参考预设 | `D:\errasynth-archive\match-feature-20261024\MANIFEST.md` |
