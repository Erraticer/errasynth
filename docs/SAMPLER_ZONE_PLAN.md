# Sampler 键区（Zone / Multisample）第一版设计与施工方案

> 本文件是 `SAMPLER_PLAN.md` 里 **T3（G4 zone + G5 容器）** 的第一版落地设计。
> `SAMPLER_PLAN.md` 是总规划，本文件只负责"第一次实现：纯键盘分区 + per-zone 根音"。
> 目标形态参照 Kontakt Mapping Editor / Serum 2 multisample：一个音色 = 多个采样，按音高区间分派。
>
> 全部行号基于 2026-10-11 的树（`D:/vital` 上游 + `opensynth` fork），已逐条核对。

---

## 0. 一页结论

| 问题 | 结论 |
|---|---|
| 能不能做 | **能**。最低层取值原语 `utils::getValueMatrix(const mono_float* const*, poly_int)` 本来就是 4 指针独立取值，不假设等长（`/d/vital/src/synthesis/framework/poly_utils.h:171-177`） |
| 工作量落在哪 | **M1 只碰 `sample_source.{h,cpp}` 两个文件** + 补丁同步。不改 UI、不改模块图、不改格式 |
| 为什么这么小 | 「活跃缓冲」整套 API（`getActiveLeftBuffer` / `getActiveRightBuffer` / `getActiveIndex` / `activeLength` / `activeSampleRate` / `markUsed` / `markUnused`）**全树只在 `sample_source.{h,cpp}` 内部被调用**（外部零使用点）。而 UI/CLI/AI 那 23 处 `getSample()` 只读 `originalLength()` / `buffer()` / `sampleRate()` |
| 分几期 | **M1 引擎管道 → M2 zone 编辑 overlay → M3 容器/格式** |
| Edit 怎么办 | **每 zone 一份**（必须），且 **`trim` + `level` 进音频**（方案 C，运行期播放窗，不烘焙）—— 两者都并入 M1，见 §2.5 / §3.7 |
| 第一版不做什么 | 力度层、循环点(G2)、zone 级 FX、**重叠区**、round robin、预设格式改动 |
| 现在的验证状态 | **零回归（A1）已过位对位差分** —— 34 case / 1,114,112 样本 / 4,456,448 字节全等（§3.12）；**A2–A13 行为已过实测** —— `tools/zone_test` **57 项全绿**（§3.11 / §3.13 / §3.14）；**M2 zone 编辑 UI 已落并截图实测** —— M2a 读写口（§3.14）+ M2b overlay 三段式（§3.15，**未动引擎、不重生成补丁**）。仍欠 **M3 容器/落盘**（§13 第 7 条：多 zone 现在存不进预设） |

---

## 1. 范围

### 1.1 做（第一版）

- 一个 **zone 表**，每项 = 一个采样 + 自己的 **根音 Root** + 自己的 **键区 [L-Key, H-Key]** + 自己的 **音量**
- 键区**任意划定**：起止任意、可不对称、可留空档（`[Root-1, Root+2]` 只是惯例，不锁死）
- 空档（无 zone 覆盖的键）**静音**——不是回落到 zone 0
- 播放时按**按下的键**选 zone，再在 zone 内按**该 zone 的根音**变调
- 每个 zone 有**自己的一份 Edit**：`trim`（= 播放窗）+ `level` **进音频**，
  `fade` / `curve` 保持导出专用 ⇒ 在 zone A 剪好的东西不会串到 zone B（§2.5 / §3.7）

### 1.2 不做（第一版，明确划出）

| 不做 | 为什么 |
|---|---|
| 力度分层（L-Vel / H-Vel） | 需要新接一路 velocity。`SampleSource` 只收 `kMidi` + `kNoteCount`（`sample_module.cpp:40-42`），velocity 要由 `ProducersModule` / `SynthVoiceHandler` 侧提供，**横切复音架构** |
| 循环点（G2） | 独立缺口，循环逻辑现在只有一行整文件回绕（`sample_source.cpp:511-515`） |
| zone 级包络 / LFO / FX | 我们完全没有这套，别抄 Kontakt |
| **重叠区**（交叉淡化 / 优先级） | 不是"数量问题"，是一个**独立的混合功能**：每 lane 要取 2 个缓冲 + 淡化曲线 + 相位处理。第一版禁止重叠 ⇒ 128 键是干净的数学上限，且**不需要优先级规则** |
| round robin | 第二版以后 |
| 预设格式改动 | 等 D3 容器决定（见 §7） |

> **「自由选区」≠「重叠」。** 任意划边界、留空档 → 零额外成本（表里就是两个 int）；重叠 → 要优先级或混合，是另一件事。

---

## 2. 数据模型

### 2.1 两个结构

```cpp
// sample_source.h —— 放进 class Sample 内（或命名空间级）

struct Zone {
  std::string name;
  int   low_key  = 0;      // L-Key
  int   high_key = 127;    // H-Key（闭区间）
  int   root     = 60;     // Root：这个采样"原音高"落在哪个键
  float gain     = 1.0f;   // 线性，0..2
  Edit  edit;              // ★ 每 zone 一份（2026-10-11 定，见 §2.5）

  // —— 下面三个是 edit 的**预计算**结果，只由消息线程写 ——
  int   play_start = 0;    // = round(edit.in  * length)   ← 采样点
  int   play_end   = 0;    // = round(edit.out * length)
  float play_gain  = 1.0f; // = gain * dbToMagnitude(edit.level_db)  ← 只有 trim+level 进音频（方案 C）

  // PCM 不在这里 —— 由 Bank::data 按同一 index 平行持有，避免结构体里塞指针
};

struct Bank {
  std::vector<Zone> zones;
  std::vector<std::shared_ptr<SampleData>> data;   // 与 zones 平行（等长），shared_ptr 见 §3.9
  std::shared_ptr<SampleData> silent;              // 全零，长度 kMinSize；空档用它
  uint8_t key_to_zone[kMidiSize];                  // zone 下标，或 zones.size() = 空档
};
```

> ⚠ **`selected_zone` 不在 `Bank` 里**（实做时改的，见 §3.10）：它在 `Sample` 上。
> 因为 `Bank` 是**发布出去就不再写**的对象，"界面现在看着哪个 zone"要能随时改，
> 放进 `Bank` 就等于在音频线程正读的对象上写字段 —— 哪怕只写一个 int 也是数据竞争。
> 放 `Sample` 上（消息线程私有），`Bank` 就真正只读。

> ⚠ 声明顺序：`Edit` 必须先于 `Zone` 可见。今天 `Edit` 是 `Sample` 的嵌套类型
> （`sample_source.h:34`），`Zone` / `Bank` 要一起放进 `class Sample` 里，
> 或把 `Edit` 提到命名空间级（**不要**改字段名与取值范围 —— 它们是
> `Source/ui/SampleEdit.h` 的接口，见 §3.8）。

### 2.2 查表：O(1)，且成本与 zone 数无关

```cpp
// 消息线程建好，音频线程只读
// 值域 0 .. zones.size()-1  → 命中某 zone
// 值    zones.size()        → bank->silent（空档，静音）
```

- **每音频块只查一次/每 lane**（`sample_source.cpp:453-471` 那个循环本来就是 per-block 的）
- 从 2 个 zone 加到 128 个，音频线程成本**一分不涨**
- 「空档静音」靠 `silent` 槽实现 ⇒ **内循环里不需要任何 if 分支**

### 2.3 默认态 = 今天（零回归的关键）

默认 zone 表 = **一个 zone：`{low 0, high 127, root 60, gain 1.0}`**。

- 128 个键全指向 zone 0 → 与今天"所有音符读同一个采样"**逐样本等价**
- 变调从 `input_midi - kMidiTrackCenter`（`sample_source.cpp:413`）变成 `input_midi - zone.root`；root = 60 = `kMidiTrackCenter` ⇒ **数值完全相同**

⇒ **单 zone 用户零感知、零回归。** 这是默认值唯一正确的选法，也是 A1 判据的依据。

### 2.4 约束

| 项 | 值 | 依据 |
|---|---|---|
| 硬上限 | **128** | = `kMidiSize`（`framework/common.h:55`）。超过 128 必然有两个 zone 覆盖同一个键 ⇒ 那是"重叠"，语义已变 |
| 软上限 | **不设人为禁令** | 只受内存约束。UI 实时显示"库总 RAM / 总时长"，由用户自己看 |
| 界面拐点 | **≈16 个** | 480px ÷ 128 键 = 3.75px/键。16 个 zone 每段约 30px 仍好点，32 个每段 15px 已放不下标签 ⇒ 超过 ~16 自动切**列表视图**（M2） |
| 重叠 | **禁止** | 新增/移动边界时自动从邻居切 |

### 2.5 ★ 每 zone 一份 `Edit`（2026-10-11 erra 拍板：**必须做**）

今天 `Edit` 是 `Sample` 上的**单份成员**（`sample_source.h:158`）。有了多 zone 之后，
若仍是单份：在 zone A 剪好、切到 zone B，A 的裁剪会**串到 B 上**。

| 项 | 今天 | 改成 |
|---|---|---|
| 存在哪 | `Sample::edit_`（单份，`sample_source.h:158`） | `Zone::edit`（每 zone 一份） |
| 谁读 | 只有 `SampleView::startExportDrag()` → `bakeToFile`（离线导出） | 同上 **+ `process()`**（在线播放窗，见 §3.7） |
| 外部 API | `Sample::getEdit()` / `setEdit()`（`sample_source.h:120-121`） | **签名不变**，语义变为"当前选中 zone 的 Edit" ⇒ `Visualisers.h:3384-3417` 那一对翻译函数一行不改 |
| 序列化 | `stateToJson` / `jsonToState` 写 `data["edit"]` | **M1 不动**（只写选中 zone）。多 zone 序列化属 M3 |

> 这一条是**零回归的又一道保险**：默认单 zone 时"选中 zone 的 edit"恒等于"那个唯一的 edit"，
> 行为与今天逐字相同。

---

## 3. M1：引擎管道（只碰两个文件）

> **M1 的唯一目的：证明"每声部能读不同缓冲"这根管子通了。** 不改 UI、不改预设格式。
> 判据是"弹 C2 与 C6 听到两段不同采样"（见 §6 A2）。

### 3.1 事实前提

| # | 事实 | 位置 |
|---|---|---|
| 1 | `input(kMidi)` **已经在这个函数里**（keytrack 用），触发点 `reset_mask` 也在同处 | `sample_source.cpp:411-413, 424-439` |
| 2 | `poly_int length = audio_length;` **已声明但整个 process 从未使用** —— 上游留的座位 | `sample_source.cpp:482` |
| 3 | `audio_buffers[poly_float::kSize]` 本来就是**每声部一个指针** | `sample_source.cpp:453-471` |
| 4 | `getValueMatrix` 的 4 指针重载**不假设等长、不共享基址** | `poly_utils.h:171-177` |
| 5 | 底层 `audio_length` / `sample_rate_ratio` 是**标量** | `sample_source.cpp:419, 423` |

⚠ **一条必须知道的语义**：`input(kMidi)` 携带的是 **`bent_midi_`（滑音 + 弯音 + tune + transpose 之后的浮点音高）**，不是原始键号：

```
synth_voice_handler.cpp:146   producers_->plug(bent_midi_, ProducersModule::kMidi);
synth_voice_handler.cpp:263-268  bent_midi_ = current_midi_note_ + pitch_bend + local_pitch_bend + voice_tune + voice_transpose;
producers_module.cpp:52       sampler_->useInput(input(kMidi), SampleModule::kMidi);
```

⇒ 第一版用 `round(kMidi)` 查表，**能跑通判据**，但有一个已知边界：**滑音过程中音高会穿过键区边界**（一个音在 glide 中换 zone）。正确修法见 §3.6。

### 3.2 `sample_source.h` 改动

| 位置 | 现在 | 改成 |
|---|---|---|
| `:29-32` | `kDefaultSampleLength` / `kUpsampleTimes` / `kBufferSamples` / `kMinSize` | 新增 `static constexpr int kMaxZones = 128;` |
| `:69-81` | `struct SampleData` | 不变 |
| `:85-86` | 两个 `loadSample(...)` 重载 | **保留为语法糖**：内部变成"建一个默认 zone 并写它的 PCM"（外部调用方零改动） |
| `:106-113` | `originalLength()` / `upsampleLength()` / `sampleRate()` / `buffer()` —— 读 `current_data_` | **不变**。`current_data_` 改为指向 **当前选中的 zone** ⇒ 23 处 UI/AI/CLI 调用点一行不改，且自动显示"你在编辑的那个 zone" |
| `:110-111` | `activeLength()` / `activeSampleRate()` —— 读 `active_audio_data_` | 改成读 `active_bank_` 的**选中 zone**（仅内部用） |
| `:116-147` | `getActiveIndex` / `getActiveLeftBuffer` / `getActiveRightBuffer` / `getActiveLeftLoopBuffer` / `getActiveRightLoopBuffer` | 全部改成 **bank + zone 参数**版本（`(int zone, int index)`）。仅内部用 |
| `:149-150` | `markUsed()` / `markUnused()`（设 `active_audio_data_`） | `markUsed()` 改为 **返回 `Bank*`** 并把 `current_bank_` 发布到 `active_bank_`；`markUnused()` 置空 |
| `:155-165` | `data_` / `current_data_` / `active_audio_data_` | 删除 `data_`（所有权移交 `bank_->data`）；`current_data_` 保留为"选中 zone 的 SampleData*"；`active_audio_data_` → `active_bank_`（`std::atomic<Bank*>`）。新增 `std::unique_ptr<Bank> bank_;` / `Bank* current_bank_;` / `int selected_zone_ = 0;` |
| — | — | 新增公开 API（M1 先给最小集，M2 补全）：`int zoneCount()` / `const Zone& zone(int)` / `int addZone(const Zone&)` / `void setZoneSample(int, const mono_float*, const mono_float*, int, int)` / `void rebuildKeyMap()` / `void selectZone(int)` |

> **为什么 `std::atomic<Bank*>` 不破形态**：现在 `active_audio_data_` 就是单指针（`sample_source.h:161`），换 bank 后**还是单指针**，整组一次性原子替换。zone 数不受原子指针形态限制。
>
> ⚠ 但**只能替换指针、不能就地改它指向的 Bank** —— 理由是数据竞争，见 **§3.9**。
> 所以 `bank_` 必须是"建好新的、换上去、等撒手"的写法，`Bank::data` 也随之改成 `shared_ptr`。

### 3.3 `sample_source.cpp` 改动

| 位置 | 现在 | 改成 |
|---|---|---|
| `:266-268` | `Sample()` 构造 → `init()` | 构造建**一个默认 zone** 的 bank |
| `:270-296` | 两个 `loadSample`（mono/stereo），各自 `std::make_unique<SampleData>` → `createBandLimitedBuffers` → `current_data_ = data_.get(); ++version_; while(active_audio_data_) yield()` | 抽成一个私有 `setZoneSampleInternal(int zone, left, right, size, rate)`：建 `SampleData`、跑 `createBandLimitedBuffers`、`rebuildKeyMap()`、`current_data_` 指向选中 zone、`++version_`。两个 `loadSample` 变成"写 zone 0"。⚠ **顺手修 G6 的不对称**（mono 有 `kMaxSize` 闸、stereo 无）——见 §8 |
| `:311-391` | `stateToJson` / `jsonToState` | **M1 不动**（只序列化选中 zone，行为与今天一致）。多 zone 序列化属 M3，等容器 |
| `:404-405` | `sample_->markUsed();` | `Bank* bank = sample_->markUsed();` —— 块首**一次**取到本地指针 |
| `:411-417` | `input_midi = input(kMidi)->at(0) - kMidiTrackCenter`；`transpose = snapTranspose(input_midi, ...)` | 先 `poly_float midi = input(kMidi)->at(0);`；逐 lane 查 zone → 拿到 `poly_float root`（用 `poly_float` 装每 lane 的 root）；`input_midi = keytrack ? (midi - root) : 0.0f`。**zone 选择不看 keytrack**（keytrack 关也照样分键区，只是不变调） |
| `:419-421` | `mono_float sample_rate_ratio = (1.0f * sample_->activeSampleRate()) / getSampleRate();` | → **`poly_float sample_rate_ratio`**（各 zone 采样率可不同）。`phase_inc_` 本来就是 `poly_float`，公式不变 |
| `:423` | `int audio_length = sample_->activeLength();` | → **`poly_int length`**（每 lane 一个）；删掉 `:482` 那个死变量 |
| `:433-434` | `reset_value = random_generator_.next() * audio_length;` | 用 per-lane `length`（随机起点也要逐 lane） |
| `:453-471` | `for i: index = getActiveIndex(phase_inc_[i]); audio_buffers[i] = getActiveLeftBuffer(index) / ...Loop...` | 逐 lane：`int z = bank->key_to_zone[note_i];`（`note_i = round(midi[i])` 且 clamp 到 `[0,127]`）→ `const SampleData& d = *bank->data[z];` → `index = mipIndex(z, phase_inc_[i])` → `audio_buffers[i] = d.left_buffers[index].get()`（loop/bounce 分支同理）。`length.set(i, d.length * (1 << kUpsampleTimes));` |
| `:479` | `poly_float current_index = utils::min(sample_index_, audio_length);` | per-lane `length` |
| `:486` | `poly_float(audio_length) - current_index` | `utils::toFloat(length) - current_index` |
| `:496-497` | 两条 `VITAL_ASSERT` 用标量 `audio_length` | **必须**改成 per-lane `length`，否则多 zone 下会误报/漏报（也掩盖越界） |
| `:510` | `done_mask = greaterThanOrEqual(current_index, audio_length)` | `length` |
| `:515-516` | `current_index - audio_length`；`min(audio_length, current_index)` | per-lane `length`（`map` 版本） |
| `:536-538` | `phase = ... (1.0f / audio_length);` | per-lane `length` |
| `:202-208` | `createBandLimitedBuffers` 里 `memcpy` 大小 / `size + 2*kBufferSamples` | 不变（每个 zone 各调一次） |

### 3.4 `sample_module.cpp`

**M1 零改动。** `sampler_->useInput(input(kMidi), SampleSource::kMidi)`（`:41`）已经在，zone 选择所需信息现成。

### 3.5 不这么做（写成纪律）

- ❌ **不要改成 N 个 `SampleModule`** —— `getSample()` 有 23 处调用点（UI / AI / CLI / `PluginProcessor`），改多实例就是全线返工。
- ✅ **正确形状**：**保持一个 `Sample` 对象，内部持有 zone 表**。外面 23 处一行不动。

### 3.6 M1 已知限制 + 正确修法（留给 M2）

| 限制 | 症状 | 修法 |
|---|---|---|
| 用 `round(bent_midi)` 查表 | 滑音（portamento）**穿过边界时换 zone**；弯音把音推出键区 | 给 `SampleSource` 加一路 **`kNote` 输入**，接 `SynthVoiceHandler::note()`（按下的键，滑音时不变）。要动 `SampleSource::kNumInputs` 枚举 + `SampleModule` + `ProducersModule` 接线 |
| 无每 lane 交叉淡化 | 边界处直接切换（无重叠，这是设计而非缺陷） | 第二版 |

### 3.7 ★ Edit 进音频：走「运行期播放窗」，**不走烘焙**（2026-10-11 erra 选 C）

**现状（实测）**：`edit_` **从未到达音频**。全树只有三处读它，全在 `sample_source.cpp`：
`:301`（reset）、`:329-337`（写 JSON）、`:351-364`（读 JSON）；`process()` 一次都不读。
唯一的出声路径是 `startExportDrag()`（`Visualisers.h:4407-4452`）→ `bakeToFile` →
`performExternalDragDropOfFiles`，即"导出 wav 再拖回合成器"。

**方案 C = 只把 `trim` + `level` 接进音频**，`fade` / `curve` 保持导出专用：

| Edit 字段 | 进音频？ | 变成什么 |
|---|---|---|
| `in` / `out` | ✅ | **运行期播放窗** `[play_start, play_end]`，替代"整文件回绕" |
| `level_db` | ✅ | `play_gain` 线性乘子（乘在 `process()` 的输出上） |
| `fade_in` / `fade_out` / `curve_in` / `curve_out` | ❌ | 留在导出（`sampleedit::bake`）；进音频要每样本算包络，代价与收益不成比例 |

**为什么是"运行期播放窗"而不是"把 edit 烘焙进缓冲"**（四条，按重要性）：

| # | 原因 |
|---|---|
| 1 | **烘焙会把裁过的 PCM 持久化进预设** ⇒ 预设体积按 zone 数线性膨胀，且**存回来的第二个裁剪会在已裁的数据上再裁一次**（round-trip 双重裁剪） |
| 2 | 烘焙改 `buffer()` 的**长度** ⇒ UI 的 in/out 抓手位置、波形横轴全部失准；而运行期窗不动 `buffer()`，`SampleView` 的坐标映射一行不改 |
| 3 | 烘焙要**重建 22 级带限金字塔**（`createBandLimitedBuffers`，`:199-263`）。实时拖动时每帧重建是不行的；运行期窗是纯整数比较 |
| 4 | 运行期窗**不额外占内存**，且拖动时**实时生效**（这正是"把 Edit 接进音频"的意义） |

**落点（消息线程换算，音频线程只读整数）**：

```
消息线程（setEdit / 拖动结束）：  zone.play_start = round(edit.in  * data.length)
                                  zone.play_end   = round(edit.out * data.length)
                                  zone.play_gain  = dbToRatio(edit.level_db)
音频线程（process()，每块每 lane）：读 zone 的这三个数，不做任何浮点换算
```

⚠ **`play_end - play_start` 必须 ≥ `kMinSize`（= 4）**，否则除零 / 越界 ⇒ 在消息线程钳位。

⚠ **`out` 之后不再是"停住并保持"**（2026-10-11 追加）：**裁过**的 zone 在 `out` 后约 5 ms 内线性淡出到**恰好静音**；**没裁过**的 zone 仍旧保持——那就是改动前"文件末尾"的行为。这条与 `level` 一样属于"Edit 进音频"的第三块，见 §3.13。

### 3.8 Edit 的字段契约：**不可改**

`sample_source.h` 里 `Edit` 的字段名与取值范围**不是本 fork 的自由**，它们是
`Source/ui/SampleEdit.h` 的 `osui::sampleedit::Edit` 的镜像。补丁注释写得很明确：

> The field names and ranges are the interface's own (`Source/ui/SampleEdit.h` `osui::sampleedit::Edit`) …
> **the engine cannot include a juce-side header**; the only place the two are translated is one pair of
> functions above `SampleView` in `Visualisers.h`. （`patches/vital-errasynth.patch:4278-4283`）

⇒ 加 zone 时**只动"有几份"，不动"长什么样"**。两边唯一的翻译点在
`Visualisers.h:3384-3399`（`editFromEngine`）与 `:3401-3417`（`editToEngine`）。

### 3.9 ★★ Bank **不能就地改** —— 必须 copy-on-write（2026-10-11 开写前核查发现）

这条是**动键盘之前**才浮出来的，它推翻了我原来的朴素想法（"`active_bank_` 是原子指针，
所以加 zone / 改窗口直接写 `bank_->zones[i]` 就行"）。

**现有握手为什么安全** —— 因为它换的是**对象**，不是对象的内容（`sample_source.cpp:276-284`）：

```cpp
std::unique_ptr<SampleData> old_data = std::move(data_);   // 旧对象搬进 local，活到函数末
data_ = std::make_unique<SampleData>(...);                 // 新对象先完整建好
createBandLimitedBuffers(...);
current_data_ = data_.get();                               // 再发布
++version_;
while (active_audio_data_.load()) std::this_thread::yield(); // 等音频线程撒手
```

音频线程在块首 `markUsed()` 抓走指针、块尾 `markUnused()` 清掉。
⇒ **"消息线程可以放心改"的前提是：音频线程手里那个对象，和消息线程正在写的那个，不是同一个。**

**所以就地改是数据竞争**：`bank_.get() == current_bank_ == active_bank_`，三者**同一个 Bank**。
音频线程把 `active_bank_` 读进 local 后整块都在用它；消息线程此时写 `zones[i].play_start/play_end/play_gain`
就是**真竞争** —— 而且不是"字长对齐所以撕不开"能糊过去的：**三个字段不同步**会切出一个
`play_start` 是新的、`play_end` 是旧的窗口，直接越界或静音。

**修法：copy-on-write（M1 采用）**

| 步骤 | 做法 |
|---|---|
| 1 | `Bank::data` 由 `vector<unique_ptr<SampleData>>` 改成 **`vector<shared_ptr<SampleData>>`** |
| 2 | 改 zone 时**新建一个 Bank**：复制 `zones`（最多 128 个 POD）+ 共享同一批 `SampleData` 指针 |
| 3 | `std::unique_ptr<Bank> old = std::move(bank_); bank_ = std::move(next); current_bank_ = bank_.get();` |
| 4 | 重新指向 `current_data_`，`++version_`，然后 `while (active_bank_.load()) yield();` |

与原握手**同构**，所以音频线程侧一行都不用改语义（它本来就只认"块首抓一次、块尾放掉"）。

**顺带解释了 §3.7 的"不额外占内存"**：复制的是那张**最多 128 行的 Zone 表**（`int`/`float`/`std::string`），
**采样缓冲与带限金字塔是共享的**。5s 立体声的一个 zone 约 6.7 MB 金字塔 —— 它一个字节都不会被复制。

> 教训归档：**"指针是原子的" ≠ "指针指向的内容可以就地改"**。这两件事在我原来的方案里被混成了一件。

### 3.10 ★ M1 实做记录（2026-10-11 完成；与计划的差异都在这里）

**改了哪两个文件、多少行**

| 文件 | 改前 | 改后 | 内容 |
|---|---|---|---|
| `D:/vital/src/synthesis/producers/sample_source.h` | 223 | 322 | `Edit` 的字段与取值范围**一字未动**；新增 `Zone` / `Bank` / `kMaxZones` + zone API + COW 私有管道；删掉 7 个"活跃缓冲"方法 |
| `D:/vital/src/synthesis/producers/sample_source.cpp` | 565 | 821 | 构造 / `loadSample` / `init` 重写；`stateToJson` / `jsonToState` 改读**选中 zone**；`process()` 全量重写 |

补丁随之同步：`patches/vital-errasynth.patch` → **133 hunk / 5163 行 / 55 文件**（其中 `sample_source.cpp` 9 hunk、`sample_source.h` 5 hunk）。

**与计划的 5 处偏离**（每条都是语言/编译器约束逼出来的，不是设计变更）

| # | 计划写的 | 实做 | 为什么 |
|---|---|---|---|
| 1 | `Bank::data` 末尾多一个静音槽，`key_to_zone` 直接索引 `data` | `data` 与 `zones` **等长**，`silent` 单独一个 `shared_ptr` | "vector 末尾多一格"要求每次增删 zone 都在**静音槽之前**插删；用 `resize` 增容会把某个 zone 的采样槽**静默错位**成静音槽。改成外面一个 `covered` 判断 ⇒ 每 lane 每块一次分支，内循环依然零分支 |
| 2 | `random_generator_.next() * window_length` | `window_length * random` | `poly_float` **没有** "float 在左"的非成员 `operator*`（`poly_values.h` 只有成员版 `*(poly_float)` / `*(float)`）。全树惯例就是 `poly_float * (1.0f / int)`。IEEE 乘法可交换，数值不变 |
| 3 | `phase * (1.0f / audio_length)` | `phase / utils::toFloat(zone_length)` | 同上，`float / poly_float` 也无重载。phase 是状态输出（`synth_voice_handler.cpp:120` 的 `sample_phase`），**不进音频**，所以不参与 A1 |
| 4 | `process()` 里直接写 `Bank*` / `SampleData*` / `Zone&` | 写全 `Sample::Bank*` / `Sample::SampleData*` / `Sample::Zone&` | `SampleSource::process` 不在 `Sample` 作用域里，嵌套类型不可见。编译器一次报 30+ 条级联错，根因只有这一条 |
| 5 | `selected_zone` 放 `Bank` | 放 `Sample`（消息线程私有） | 见 §2.1 的注 —— `Bank` 必须真正做到"发布后只读" |

**§8 顺手带上的两件**：G6 不对称**已修** —— 两个 `loadSample` 现在都汇到 `setZoneSample` → 同一个 `kMaxSize = 1764000` 钳位，立体声不再能跑到 400s 的入口上限。钳位的**界面提示**未做（属 M2）。

**A1（零回归）实际是怎么验的**

数值对拍这轮**没做成**，原因见下。能做到的是**逐行代数等价**：

默认单 zone 时 `edit` 是默认值 ⇒ `in=0, out=1, level_db=0, gain=1`，于是

```
play_start = round(0 * length)  = 0
play_end   = min(length, round(1.0 * length)) = length
  ⇒ window_start = 0
  ⇒ window_end   = length << kUpsampleTimes = audio_length   ← 就是旧的标量
  ⇒ window_length = audio_length
zone_root  = 60 = kMidiTrackCenter    ⇒ input_midi 数值不变
play_gain  = 1.0 * dbToMagnitude(0) = 1.0
```

代进新 `process()` 逐条对：

| 新版 | 旧版 | 结论 |
|---|---|---|
| `maskLoad(current_index, window_start + window_end - current_index, …)` = `0 + audio_length - current_index` | `maskLoad(current_index, audio_length - current_index, …)` | ✅ 逐位相同 |
| `greaterThanOrEqual(current_index, window_end)` | `…, audio_length` | ✅ |
| `current_index - window_length`（换向回绕） | `current_index - audio_length` | ✅ |
| `min(window_end, current_index)` | `min(audio_length, current_index)` | ✅ |
| `VITAL_ASSERT(… > toFloat(zone_length))` | `… > audio_length` | ✅ |
| `sample_rate_ratio`（逐 lane，但四 lane 同值） | 标量 | ✅ |
| `clamp(sample_index_, window_start, window_end)` | `min(sample_index_, audio_length)` | ⚠ 见下 |

只有最后一行要说明：`clamp(x, 0, L)` 比 `min(x, L)` 多一个**下界**，`x < 0` 时两者不同。但 `sample_index_` 不会为负 —— 它只在 reset 时被写成 `floor(reset_value)`，而 `reset_value = window_start - reset_offset`、`reset_offset = trigger_offset * phase_inc`，vital 的 `trigger_offset ≤ 0` ⇒ `reset_value ≥ window_start ≥ 0`。⇒ **默认态下取值域上等价**。

**A1 的数值对拍为什么没做**：需要一条离线渲染出口（同一 wav + 同一 MIDI 序列，改动前后各渲一次对拍）。查过：控制口**有** `analyze` / `render`（`tools/errasynth_client.py:334 analyze()`），但 fork 把它**显式关掉**了：

```
Source/ControlServer_Analyze.cpp:52-54
    if (cmd == "analyze" || cmd == "render" || (cmd == "preset" && … == "scan"))
        return fail ("analysis tools are disabled (they froze the UI; need a worker thread)");
```

⇒ 要真做 A1，得先有一个渲染出口（把那个 render 挪到 worker 线程，或加一个 offline 渲染的 test target）。**这是 M1 之后欠着的一笔账**，记在 §13。

> **2026-10-17 更新：这句拒绝已经不在了。** `analyze` / `render` 现在真的渲染
> （`ControlServer_Analyze.cpp`）—— 渲染本来就不必另起线程：`dispatch` 跑在请求方自己的
> 线程上（socket 线程，或 AI 页的 worker 线程经 `dispatchLocal`），只有当初那句
> `MessageManager::callAsync` 把它推到了消息线程上。`preset action=scan` 不在此列，它一直
> 由 `handlePreset` 负责且不渲染。
>
> **但这不改变 A1 的结论**：下面那条更正仍然成立 —— 引擎不是位精的，同一份二进制重复
> 渲染就有散布，所以 A1 走的还是双构建逐字节差分。这条出口现在服务的是**另一个用途**：
> 让 AI 改完能读到客观数字（`measure` 工具），不是给 A1 对拍用。

> **2026-10-11 更正**：上面这段写的时候假定 "渲染出口 ⇒ 就能对拍"。**不成立** —— 引擎本身不是位精的（同一份二进制重复渲染就有 6 dB / 42.6 Hz 的散布），所以"各渲一次、差值 < −120 dBFS"这条判据**对同一个构建也会失败**。A1 的正确形式是**双构建逐字节差分**，而 `tools/zone_test` 已经把那条路铺好了。详见 §3.11 之二与 §13 第 1 条。**已完成（2026-10-11）—— 结果与做法见 §3.12。**

**已经验过的（自动，全绿）**

```
build-line.ps1    error C = 0   error LNK = 0   末行 exit=0
                  sample_source.cpp 重编；VST3 / VST / Standalone 全部重链
_acceptance.py    [PASS] 检1 引擎完整性  controls=850 engineParams=872 version=0.4.0
                  [PASS] 检2 预设往返    RESULT:PASS 项数=22 DIFF=0 rc=0   ← 走的是新的 zone 序列化路径
                  [PASS] 检3 构建洁净
                  ACCEPTANCE: PASS (3/3)
setup-vital.sh --check   →   OK: all 47 files patch cleanly
```

> 检1 的 **850 / 872 没有变化**本身是一条判据：M1 没增删任何控件或参数，只改了已有槽的内部行为。

---

### 3.11 ★ 行为验证（2026-10-11 完成）：`tools/zone_test.{cpp,ps1}`

§13 第 2 条欠的账。M1 当时只验了"不崩、不回归"，zone 的真实行为**没人听过**。现在过了：**32 项全绿**（A2–A11 的 23 项 + A12 的 9 项，后者见 §3.13）。

**为什么不写成控制口脚本，而是直接驱动 `SampleSource`**

两条硬事实，都是实测的：

1. **唯一的音频出口被 fork 显式关掉了。** 对一个运行中的实例调 `client.analyze(...)`，拿回来的就是那句拒绝：
   ```
   analyze FAILED: ErraSynthError analysis tools are disabled (they froze the UI; need a worker thread)
   ```
   （2026-10-17 起已打开；但下面第 2 条仍然成立，所以这里的选择不变。）
2. **就算打开，也读不出这件事。** `tools/README.md` 自己记着：同一份**未改动**的 patch 重复渲染"lands on a small set of values"，实测 **6.07 dB / 42.6 Hz** 的散布；而且"参数改动后的第一次渲染是暂态"。A9 问的是播放头去了哪里 —— 6 dB 的电平散布比被测的效应还大。

⇒ 直接驱动一个 `SampleSource`：没有宿主、没有声卡、不加载预设；reset 输入让每个音都从**窗口头部**开始；读到的就是**采样值本身**，不是它的指纹。比"插件能渲染出这个"是小得多的断言，也锋利得多。

**怎么跑**

```
powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_test.ps1
```

宏与包含路径是**照抄** `C:\osb\build.ninja` 里编 `sample_source.cpp` 那条语句的 DEFINES/FLAGS/INCLUDES（宏不一致 = ABI 不一致，不是风格问题）；链接集就是 Standalone 的那一串（`ErraSynth_SharedCode.lib` + 6 个引擎库 + wasmtime + 系统库）。**不碰构建树**，所以能和别的线并行 —— 与 `tools/ai_provider_test.ps1` 同一个取舍。

**实测结果**

| 判据 | 验法 | 实测 |
|---|---|---|
| **A2** | 两个 zone（220.5 Hz / 630 Hz），键 40 与键 80 | `220.5 / 630.0 Hz` ✅ |
| **A3** | root = **48**（刻意不是 60） | 键 48 → `220.5`；键 60 → `441`；键 36 → `110.25` |
| **A5** | 区 `[55,58]` root 56 | 键 55 → `208.124`；56 → `220.5`；58 → `247.503` |
| **A4** | 键 65 落在 `[0,59]` 与 `[70,127]` 之间 | 峰值**恰好 0**（不是"很轻"） |
| **A7** | keytrack 关 | 各 zone 按各自 root 播，但**仍按键选 zone** |
| **A9** | 用**斜坡**采样（第 i 点值 = `i/(N−1)`）⇒ 输出*就是*播放头 | 起点 `0.24998`（in = 0.25）；峰值 `0.50020`（out = 0.5）；之后**不再回绕**并**淡出到恰好 0**（A12）；默认 edit 仍走满全程且**保持** |
| **A10** | `level_db` = −12 / +6 | `−12.00 / +6.00 dB` |
| **A11** | zone A 设 −12 dB，zone B 不动 | A `−12.00 dB`、B `0.00 dB`；且**切选 zone 不改发声** |
| **A12** | **裁剪**（`out = 0.25`，常数 0.5 采样）+ **未裁剪**对照 + **loop 开**对照 | park 精确在 `1024`；淡出**中点 `0.249183`**、**`5.01 ms`**、尾部**恰好 0**、单调只降；未裁剪**保持 `0.5006` 且极差 `0`**；loop 开**不淡出**（`0.5006`）—— 见 §3.13 |

A3/A5 是**逐位精确**的（`220.5 / 441 / 110.25 / 208.124 / 247.503` 与 `220.5·2^(Δ/12)` 六位有效数字全对）⇒ root → keytrack → 变调 → mip 选择 → 播放头这整条链**没有任何一处差半个音分**。

> 一个方法论备注：第一版用的是"数过零 / 窗长"，在 220 Hz / 4096 点下**一格就是 5.38 Hz**，比判据容差（1% = 2.2 Hz）还大 ⇒ 报了 3 个假失败。改成"首个到末个过零点的**跨距**（亚采样插值，掐掉首尾 5%）"后全部对上。**尺子比被测精度粗时，失败的是尺子。**

**两条要上报的（不是失败，是行为事实）**

1. ★ **`out` 处是"停住并保持"，不是静音。** loop 关时 `current_index` 被 `min(window_end, …)` 钳住、`loop_over_mask = 0` ⇒ 播放头**停在 `out` 并持续读那一点**（直流保持）。这与改动前"文件末尾 `min(audio_length, index)`"的行为**同构**，是继承来的、不是 zone 引入的。但对"裁剪"这个语义来说，`out` 之后该是静音还是保持，**需要 erra 定**。测试里这条是显式断言（`parks at out and holds`），所以将来改它会有回声。 **2026-10-11 已定：选 B+ —— 裁过的 zone 在 `out` 后约 5 ms 淡出到恰好静音，没裁过的仍旧保持（见 §3.13）。** 断言已改成淡出（A12）；`parks at out and holds` 现在只在**未裁剪**的 zone 上成立。
2. ★ **A1 的原判据按字面不可能达成。** 原文写"同一 wav + 同一 MIDI，改动前后各渲一次，差值 < −120 dBFS"。但引擎**本身不是位精的**（同一份二进制重复渲染就有 6 dB 散布）⇒ 这个比较**对同一个构建也会失败**。A1 的正确形式是**双构建位对位差分**：把 pre-M1 的 `sample_source.{h,cpp}` 编成第二个可执行文件，同一个 driver 各渲一遍，逐字节比。这个 infra 现在**已经有了**（同一个 driver + 另一组 `-I`/库），所以 A1 从"得先造一条渲染出口"变成"再写一个 exe"。见 §13 第 1 条。**→ 已于 2026-10-11 做完并通过，见 §3.12。**

---

### 3.12 ★★ A1 零回归：双构建逐字节差分（2026-10-11 完成）

§13 第 1 条欠的最后一笔账。**结论：通过 —— 34 个 case / 1,114,112 个样本 / 4,456,448 字节，两侧 SHA-256 完全相同。**

**做法：把"唯一变量"隔离到一个 TU**

zone 这件事只碰 `sample_source.{h,cpp}` 一个编译单元，树里其余文件一字未改。所以要问"音频变了吗"，正确做法不是把整个引擎编两遍（几分钟，还会挤掉 `C:\osb` 那份别的线正在用的构建），而是：

| | 新版侧 | 旧版侧 |
|---|---|---|
| `sample_source.cpp` 来自 | `D:\vital`（现行） | `_zt_scratch\old-engine`（改动前） |
| 其余引擎代码 | `C:\osb` 里**同一批** `.lib` | 同一批（同一个文件，逐字节） |
| driver | `tools/zone_dump.cpp` | 同一个 |
| 宏 / 包含路径 | 同一组 | 同一组，只有**引擎头根**不同 |

旧版侧不是"手抄一份来猜"，是 `scripts/setup-vital.sh` 自己的办法跑一遍旧补丁：

```
git show 8fb8457^:patches/vital-errasynth.patch > old.patch
mkdir _zt_scratch\old-engine && cp -r ..\vital-src\src _zt_scratch\old-engine\src
(cd _zt_scratch\old-engine && patch -p1 < old.patch)
```

`8fb8457` 就是引入 zone 的那次提交，它的父提交就是 zone 之前的引擎。脚本在旧树缺失时**拒绝运行**，不会把新树和自己比。

**这一步为什么成立（不是"应该没事"，是查过的）**

"新头 + 旧对象"会读出错误偏移，所以必须证明树里没有别的 TU 能看出两个 `Sample` 的区别：

| 问题 | 答案 | 证据 |
|---|---|---|
| `SampleSource` 自己的布局变了吗 | **没变** | 两个 `sample_source.h` 做 diff，`class SampleSource` 段**一行增删都没有**（变的只有它内部的 `Sample`） |
| `Sample` 布局变了，谁看得见 | 只有 `sample_source.cpp` 自己 | `Sample` 是堆分配（`std::shared_ptr<Sample> sample_`），跨 TU 只传指针；全树调用 `Sample` 非内联方法的只有 `synth_base.cpp:312` 的 `init()`，签名未变 |
| 库里的 TU 有没有"用新头内联访问 `Sample` 成员"的 | **没有 —— 它们根本没被链接进来** | 两侧 `/MAP` 里引擎侧 obj 只有 6 个：`sample_source.obj`（我们编的）、`processor.cpp.obj`、`processor_router.cpp.obj`、`utils.cpp.obj`、`value.cpp.obj`、`feedback.cpp.obj`。会 include `sample_source.h` 的 `load_save.obj` / `synth_base.obj` / `sample_module.obj` / `sample_viewer.obj` **一个都不在** |
| 库里的 `sample_source.obj` 会不会被拉进来撞车 | 不会 | 拉进来必然 `LNK2005` 重复定义。链接 `exit=0` |

一条正面旁证：两个 `sample_source.obj` 是 **1,651,260 vs 1,426,151 字节**，两个 exe 是 **765,440 vs 753,664** —— 确实是两份不同的代码被链了进去，不是同一个文件编了两遍。

**覆盖了什么**

固定输入、无宿主、无声卡、不加载预设；每个 case 独立 load + 一次 note-on（reset 只在第一块触发，所以音不会带上一个 case 的尾巴）。34 个 case 把旧引擎**能做的路径**都走了一遍：

mono 220.5 / 630 Hz × 键 60/40/72/0/127；keytrack 开与关；loop 开与关；bounce；斜坡采样；transpose ±12 / ±7 / −0.5；tune ±50 / 1200 cents；transpose quantize 1 / 2；短缓冲 300 / 64 / 8 点（loop 开与关各一，专门压**文件末尾**那条边）；立体声 × pan 0 / −1 / +1 / −0.5。

`random_phase` **刻意留在 0**：它取自 `utils::RandomGenerator`，种子不是这条契约的一部分，一个会因无关原因失败的 case 比没有更糟。

**结果**

| | |
|---|---|
| 新版 | 4,456,448 B，SHA-256 `9E0D1197…79F24B` |
| 旧版 | 4,456,448 B，SHA-256 `9E0D1197…79F24B` |
| 逐字节比较 | **无差异** |

⇒ §3.10 里那张"逐行代数等价"的表，现在有了**位级**的实测背书：默认单 zone 的引擎与改动前输出**同一串 float**。

**这个"通过"自己也做了阴性对照**（否则"恒真"的嫌疑洗不掉）

| 对照 | 做法 | 期望 | 实测 |
|---|---|---|---|
| 比较器有分辨力吗 | 人为篡改新版 bin 的**一个 bit**（offset 500000） | FAIL 且定位 | FAIL：报 `sample 125000` → case `mono/tone220.5 key=0`，两侧 `−0.5439709 / −0.5439708`（差 1 ULP） |
| 端到端能抓到引擎差异吗 | 在旧引擎里把输出乘 `1.0000001f`（一行），重编 | FAIL 且定位 | FAIL：**33/34** 个 case 指纹变化，首个差异在 offset 12（第 1 个 case 的第 3 个样本） |

第二条里唯一**没有**变化的 case 是 `stereo pan=+1.0` —— 左声道恒为 0，乘任何因子还是 0。这不是漏网，是**物理上必然不变**，也从侧面说明指纹是按 case 独立算的。对照做完后污染已还原（`diff` 与 patch 还原结果逐字节一致），复验回到 PASS。

**怎么跑**

```
powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_dump.ps1 -Side new
powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_dump.ps1 -Side old
powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_compare.ps1
```

产物落 `tools\_zt_out\`（gitignore）；阴性对照的原始输出存 `_zt_out\zone_compare_negative_control.txt`。

---

### 3.13 ★★ `out` 之后：裁剪即结束（2026-10-11 erra 拍板 **B+**，同日实做）

§3.11 上报了这条待定点：loop 关时播放头被 `min(window_end, …)` 钳在 `out`，之后**一直读那一点** ⇒ 直流保持。它继承自改动前"文件末尾 `min(audio_length, index)`"的行为，**不是 zone 引入的**。三条候选里 erra 选：

> **B+：只在 zone 真的被裁过时**，越过 `out` 后做**约 5 ms 线性淡出**，然后**恰好静音**；没裁过的 zone 一律不动。

**为什么不能无条件静音**：默认 `edit.out = 1` ⇒ `play_end = length`，与文件末尾**重合**。无条件静音会把**所有现存音色**的尾巴一起改掉（老引擎在文件末尾就是保持），A1 也就不再成立。B+ 用一条判据把两者分开：

| zone | `play_trimmed` | 越过 `out` 之后 |
|---|---|---|
| 默认 edit（`in=0, out=1`） | `false` | **保持** —— 一行未改，A1 继续成立 |
| 裁过（`in>0` 或 `out<1`） | `true` | 5 ms 线性淡出 → **恰好 0** |

**实现（一个派生字段 + 一处内循环改动）**

| 位置 | 改动 |
|---|---|
| `Sample::Zone` | 新增派生字段 `bool play_trimmed`，由 `refreshZoneWindow()` 从**钳位后的窗口**算出：`play_start > 0 \|\| play_end < length`。用钳位后的数而不是 `edit.in/out` 本身，是因为钳位才是音频线程真正播的东西（4 点的文件写 `out=0.9999` 会被钳成整文件 ⇒ 它就是"没裁过"，不该淡出） |
| `SampleSource` | 新增每 lane 状态 `poly_float end_fade_`（初值 1.0）；`kReset` 时置回 1.0（重触发 = 播放头回到窗口头，`out` 又在一整个窗口之外）。`kEndFadeSeconds = 0.005f` 也放在这里 |
| `process()` | 每块一次：`trimmed_mask`（按 lane 查 zone）、`parking_mask = ~(loop_enabled_mask \| bounce_enabled_mask)`、`fade_step = 1 / round(kEndFadeSeconds * getSampleRate())`。内循环里 `raw_output[i] *= end_fade_`，并在算出 `done_mask` 之后 `end_fade_ = maskLoad(1.0f, max(0.0f, end_fade_ - fade_step), done_mask & trimmed_mask & parking_mask)` |

**为什么是"状态"而不是"算出来"**：播放头被钳在 `out`，索引本身再也说不出"它在那儿坐了多久"。所以需要一个跨块存在的每 lane 计数。它仍然是**整数语义 + 一次乘**：音频线程没有新增分支、没有分配。

**为什么乘在 `raw_output` 上**：`kRaw` 与 `kLevelled` 是同一份读取的两个出口（`producers_module.cpp:64` 把 `kRaw` 接给振荡器的 sample 输入，`:129` 用 `kLevelled` 做采样器自己的输出）。窗口边界属于**读取模型**——`kRaw` 本来就已经被 `window_end` 钳着——所以淡出跟着它走；`play_gain` 仍是"edit 的 level"，留在 `kLevelled` 那一层。对不淡出的 lane 这是**乘 1.0f**，逐位不变，这正是 A1 重跑后仍然全等的原因。

**两个必须同时成立的边界**

| 情形 | 为什么淡出不能生效 |
|---|---|
| `loop` 开 | 播放头**回绕**，没有"结束"这回事；而 `done_mask` 在回绕的那一样本上仍然为真，若不排除会每圈咬掉一个样本的电平 |
| `bounce` 开 | 播放头**镜像**，同上 |

所以门是每块算一次的 `parking_mask`，而不是内循环里 `done_mask` 的单独一项。

**实测（`tools/zone_test.cpp` 的 A12）**

| 断言 | 实测 |
|---|---|
| 未裁：停住后**平**且**非静音** | 256 样本极差 0；值 0.5006 |
| 裁过：窗口本身不受影响 | 0.500632 |
| 裁过：播放头 park 在 `out` | 精确 1024（`out=0.25` × 4096） |
| 裁过：是**斜坡不是台阶**（中点） | 0.249183（目标 0.25） |
| 裁过：单调只降 | 最大回升 0.000000 |
| 裁过：**恰好**归零 | 尾 256 样本峰值 = 0 |
| 裁过：时长 = `kEndFadeSeconds` | **5.01 ms** |
| loop 开 + 裁过：**不淡出** | 尾 256 样本峰值 0.5006 |

**A1 已重跑**（§3.12）：加完淡出后 34 case / 1,114,112 样本 / 4,456,448 字节**仍然逐字节全等**——这条守门测试正是"B+ 不许碰默认路径"的证明。

**顺手暴露的一处测试尺子问题**：A9 原来拿"整段最小值"当"播放起点"的代理（`lo ∈ [0.24, 0.28]`）。淡出上线后最小值恰好是尾巴上那个 **0**，这条断言立刻变红。改法是**直接读首样本**（`y[0] = 0.24998`）——尺子的问题，不是引擎的问题。**这类"用整体统计量代理局部量"的断言在行为变化时会假装是回归**，值得记住。

---

### 3.14 ★ M2a「通路」实做记录（2026-10-11 完成）：zone 表的读写口

**动机**：M1 之后 zone 在引擎里是活的，但**没有出口**。`SampleSource` 的 public 面只有 `getSample()`（返回 `Sample*`），而 UI 侧的桥 `editFromEngine` / `editToEngine`（`Visualisers.h`）是**单 zone** 的——读的写的都是"选中 zone 的 edit"。结果：**软件里造不出第二个 zone**，M1 的行为全靠 `tools/zone_test` 直接驱动 C++ 对象测出来。

**先纠正我在开工前的一次误判**：§4.6 列的那组 API（`addZone` / `removeZone` / `setZoneRange` / `setZoneRoot` / `setZoneGain` / `setZoneName` / `setZoneSample`）**M1 就已经全部写在 `vital::Sample` 上了**（`sample_source.h` 的 zone 表段）。我最初那次 `grep` 把它们排除在 `producers/sample_source` 之外，于是误以为"引擎侧整个要做"。**实际缺口只有四处**：

| # | 缺口 | 落在哪 |
|---|---|---|
| 1 | `setEdit` 只作用于 `selected_zone_`，改非选中行没有入口 | 引擎 |
| 2 | UI 没有 zone 表的读取类型，也没有翻译函数 | UI |
| 3 | UI 没有"表变没变"的廉价判据（`getVersion()` 特意不覆盖 zone 属性改动） | 引擎 + UI |
| 4 | 那组 setter **从未被调用过**（M1 的测试只驱动 `process()`） | 测试 |

**逐条怎么补的**：

1. **`Sample::setZoneEdit(int index, const Edit&)`** —— 走同一条 `cloneBank` → `publishBank` COW 路径，且**不改 `selected_zone_`**。理由：在列表里改一行的 trim，不该等于"移动到那一行"；否则输入一个数字就会让表格在鼠标底下滚动。
2. **`osui::sampleedit::ZoneRow` / `ZoneTable`**（`Source/ui/SampleEdit.h`）—— **快照，不是视图**。引擎每次改动都整体替换 Bank（§3.9），所以活指针描述的是"已经不存在的那张表"。刻意**不含 `play_start` / `play_end`**：那是引擎从同一份 `Edit` 派生、给音频线程读的数，UI 侧再存一份就是本文件开头警告的"同一个映射的两个副本"。UI 要画一个 zone 的窗口，用自己那份 `Edit` 跑一遍 `kept()` 即可。另配 `describe(const ZoneTable&)`，与 `describe(const Edit&)` 同址——trace 里能直接看出"我建的表和我拿回的表不是同一张"。
3. **`Sample::getBankVersion()`**（新计数器，`publishBank` 无条件递增）—— `getVersion()` 回答"**样本**变没变"（新文件、载入预设），并特意不被 `setZoneGain` 这类 setter 递增；UI 的 zone 表要的却是"**表**变没变"。两者混用，要么每次拖动手柄都重解码波形，要么表格里的增益永远停在"一秒前"那个值。另配 `zoneSampleLength(i)` / `zoneSampleRate(i)`：表格要标"这一行还没有采样"，判据用**长度**而不是指针——`publishBank` 给没采样的 zone 挂的是**共享静音缓冲**，那是个有效指针，长度才是"空"和"轻"的分界。
4. **`zonesFromEngine(const vital::Sample*)`**（`Visualisers.h`，与 `editFrom/ToEngine` 同址）—— 只读、返回快照。**写回不走这里**，而是直接调引擎自己的 setter，一个动作一个调用：键映射和播放窗是引擎必须与表保持一致的东西，在 UI 侧拼一张表再提交就是"第二份意见"。顺手把七个字段的搬运抽成 `fromEngineEdit` / `toEngineEdit`，两个调用方（选中 zone / 指定 zone）共用。

**UI 侧的可见面（到 M2a 为止）**：`SampleView` 的 `bar_` 名字条，在**多 zone** 时显示 `名字 [i/n]`；单 zone（默认，以及 zone 之前的所有预设）**一个字符都不变**。另加 `SampleView::zoneTable()` / `selectZone(int)`。真正的表在 M2b。

**A13：那组 setter 第一次被调用**。`tools/zone_test.cpp` 新增 25 项（总 **57**），覆盖：add / remove（只剩一个时拒绝）/ range 与 root 的钳位 / gain 地板 / name 往返 / `selectZone` 两端钳位 / **`setZoneEdit` 只动目标 zone 且不动选中**（对照 `setEdit` 只动选中）/ key map 的**重叠后者赢**与**切分后各走各的**（用增益当读出标记）/ `zoneSampleLength|Rate` / **`getBankVersion` 变而 `getVersion` 不变**。

**一处刻意不做**：`addZone` / `setZoneRange` 的"自动从邻居切边界、拒绝重叠"（§4.6 原注释写的）**没有做**。现有实现是**显式**的——你给什么键区就是什么键区，越界只钳位。理由：切邻居的自由度大（从哪个键区切、切多少），而它的可见效果是"**拖动边界时邻居被削**"，那是 M2b 的交互手感；做错了返工成本高。显式 API 是便利层永远的地基，M2b 再叠。

**M2 不落盘 —— 这一条要记住**：`stateToJson` / `jsonToState`（`sample_source.cpp`）现在只写读**选中 zone 一个**，整表进预设明确划给 M3（§7：容器决策未定，"M2 只编辑内存表，落盘形态可后置"）。⇒ **M2a / M2b 做完，多 zone 在内存里能编辑、能发声、能测，但存不进预设**：保存再载入会退回单 zone。这不是缺陷，是 §7 拍过的分期；但它决定"什么时候算能用"——**要真拿多 zone 存作品，得等 M3**。

**A1 已重跑**（§3.12）：加完这一整层后 34 case / 1,114,112 样本 / 4,456,448 字节**仍然逐字节全等**——默认（单 zone）路径一个字节没动。

### 3.15 ★ M2b「zone 地图」实做记录（2026-10-11 完成）：overlay 三段式

**交付**：`Source/ui/SampleZoneOverlay.h`（header-only，单文件，照 `WavetableEditorPage.h` 先例——**不进构建清单、不进补丁**）。**无 GL**：它不是 Vital section 的宿主，是 `juce::Component` + `paint`，因此不需要 3.2 core 上下文、也不需要任何 fork patch。这是"自己画"那条路的另一端：§4.1 那个 GL 宿主保留着当 `open_gl_component.cpp` 补丁的复现用例，这一页与它无关。

#### 入口（两条，都可脚本化）

| 入口 | 怎么走 | 用途 |
|---|---|---|
| bar 第四个按钮 **`Z`** | `SampleView` 构造里 `bar_.setZonesVisible(true)` + `onZones` → `ErraSynthEditor::openZoneOverlay()`（在 `samplePanel.setHeaderView(...)` 处接线） | 人手 |
| `ERRA_SYNTH_ZONE_EDIT=<n>` | 启动即开；`n>1` 再把键盘**均分**成 n 行（`seedZones`） | 截图 / 回归，照 `ERRA_SYNTH_WT_EDIT` 的成例 |

`WavetableBar` 的 `Z` 按钮**默认隐藏**：那根 bar 也是 filter 的型号条和 wavetable 的列表条，只有 SAMPLE 页有键区可言。

#### 三段（几何函数在 `SampleZoneOverlay.h` 里是**唯一真源**，paint / 命中 / probe 三处共读）

| 段 | 内容 | 手势 |
|---|---|---|
| **table**（吃剩余高度） | `NAME / ROOT / L-KEY / H-KEY / GAIN / AUDIO`；选中行 accent 底色 + 左侧竖条；行首色块与地图同源 | 点行选中；`↑`/`↓` 移动 |
| **key map**（`bodyH*28%`，钳 64–170） | 128 键横轴；每 zone 一个块（低/高键）；块底 root 三角；每 C 画八度线，60 更亮 | 拖**左/右边缘**改 L/H-Key；拖**中央**改 root；点块选中 |
| **root picker**（`bodyH*15%`，钳 58–118） | 自绘 128 键（白键全高、黑键 62% 叠其上，每 C 标名）；**非选中** zone 的覆盖区染 accent 色 | 点键 = 把**选中** zone 的 root 移到那 |

标题栏：`ZONE MAP` + `N zones  ESC closes` + `−`/`+`（`+` 满 128 zone 禁用、`−` 只剩 1 个时禁用；`Delete`/`Backspace` 同 `−`）。

#### 写引擎的纪律

- **拖动中只改本地快照，`mouseUp` 才写引擎**——按手势**二选一**调 `setZoneRange` **或** `setZoneRoot`。理由：一秒的拖动是**一次** bank 重发而不是每像素一次；实时写会让每个 `mouseMoved` 都走一遍 COW + 等音频线程撒手。
- **timer 在拖动中站开**（`timerCallback` 里 `if (dragging_) return;`）。否则 12 Hz 的 `resync` 会拿引擎重建快照——而引擎还不知道这次拖动——块会在鼠标底下跳回原处。这是"运行期播放窗 vs 烘焙"（§3.7）在 UI 侧的对应物。
- **新行默认键区 = 第一段没人占的 12 键**（`freeRange`），全占用时退化到全宽。放在 UI 侧而不是引擎侧：M2a 刻意让 `addZone` 保持**显式**，"新行放哪"是调用方的决定，而调用方看得见表。
- **`seedZones` 均分键盘，不复用 `+`**：默认单 zone 覆盖全部 128 键，`+` 找不到空档，seed 出来会是 n 个全宽块**重叠**（第一版正是如此，截图一片同色）。均分才让地图有意义。引擎调用与按钮**同一批**，没有第二条造 zone 的路。

#### 实测

`ERRA_SYNTH_ZONE_EDIT=5` + `ERRA_SYNTH_TRACE_DRAG=1` 启动，probe 行（`zoneoverlay` 前缀，落 `%APPDATA%/ErraSynth/drag_trace_<pid>.log`）：

```
zoneoverlay seed    zones=5 sel=0 bank=18  lo=0 hi=24 root=12 gain=0.00 audio=1  mapX=6 mapW=0
zoneoverlay resized zones=5 sel=0 bank=18  lo=0 hi=24 root=12 gain=0.00 audio=1  mapX=6 mapW=1048 keysY=615 keysW=1048
```

`bank=4 → 18` 是 5 次加行 + 4 次改键区 + 1 次改 root 的累计重发数（每个 setter 一次 COW，可数）。截图 `tools/_zt_out/zone_overlay.png`：5 行表 + 5 块均分地图 + 键盘，`mapW = keysW = 1048`。

#### 两个踩到的坑（留在此处免得再踩）

1. **构造期打开的 overlay 尺寸是 0**。`ERRA_SYNTH_ZONE_EDIT` 在 `ErraSynthEditor` 构造中处理，那时 `body_` 还没 `setSize`，`body_.getLocalBounds()` 为空 ⇒ overlay 存在、publish 出 `mapW=0`、**不可见**。wavetable 那两个 overlay 早就在 `ErraSynthEditor::resized()` 里重新定位（`reportPanel_`/`settingsPanel_`/`skinDesigner_`/`wtEditor_`/`wtPage_` 同一组），`zoneOverlay_` 必须跟它们一样。第一版截图正是"打开在 AI 页、overlay 不见"。
2. **`removeFromRight` 的列序会装反**。`tableColumns()` 依次 `removeFromRight` 取值，**先取的落在最右**。第一版按 `ROOT → L-KEY → … → AUDIO` 的顺序剥，表头从左到右成了 `NAME | AUDIO | GAIN | H-KEY | L-KEY | ROOT`。按**读取顺序的逆序**剥才对。

#### 刻意不做（→ M2c）

数值直接输入框、auto-map（每 N 半音铺 root）、右键 `Split here` / `Delete` 菜单、>16 zone 的列表视图（§4.3 / §4.4）、拖文件到某行（`setZoneSample`）。**引擎调用全都已经存在**，缺的是手势设计——猜错返工比留到下一轮贵。

**A1 不受影响**：本轮**只动 UI**（`SampleZoneOverlay.h` 新增；`Visualisers.h` 的 bar / SampleView；`ErraSynthEditor.h/.cpp`），**一个引擎文件都没碰**，补丁不重生成。

### 3.16 ★ overlay 关闭按钮（2026-10-11 erra 拍板"加关闭按钮"，同日实做）

**欠的什么**：M2b 只留了 `ESC` 一条退出路径。overlay 挂在 `body_` 上、`toFront(true)`、铺满 `body_.getLocalBounds()`，而 `body_` 又包含 `tabs_` 与顶部工具行 ⇒ 它开着时**连 tab 条都点不到**；点空白处也**不关**（不在任何带里的 `mouseDown` 直接 `return`）。于是 `SampleZoneOverlay.h:93` 的注释写着"Escape, **or the close button**"——那句是从 `WavetableEditorOverlay` 抄来的，**注释和实现不符**。这是 M2b 自己埋的 UX 坑。

**改了什么**（只 1 文件：`Source/ui/SampleZoneOverlay.h`，+21 −5）：

| # | 位置 | 改动 |
|---|---|---|
| ① | `closeRect()`（新增） | 标题带最右一槽。`+` / `−` 因此**各左移一槽**（`plusRect` 不变的是"第二个"，`minusRect` 变第三个）——`kTitleH` 一个槽宽 = 26px |
| ② | `paintTitle` | 画 `x`；居中提示 `"…   ESC closes"` → `"…   ESC / x closes"`，右边距 `kTitleH*2` → `kTitleH*3`（**必须同步改，否则提示文字钻到 `−` 底下**） |
| ③ | `mouseDown` 的 `titleBand` 分支 | 先判 `closeRect()` → `onClose()`；再 `+` / `−` |

**为什么从 `mouseDown` 里调 `onClose()` 是安全的**（这条是本轮唯一真正需要论证的点）：`onClose` **本来就是异步的**——`ErraSynthEditor::openZoneOverlay` 里是 `juce::MessageManager::callAsync([safe]{ safe->closeZoneOverlay(); })`（`ErraSynthEditor.cpp:4636-4643`）。所以 `mouseDown` 返回时 `this` 仍活着，JUCE 能把这次点击走完（`mouseDrag`/`mouseUp` 因 `dragging_==false` 直接返回），overlay 在下一条消息才被 `reset()`。与 `ESC`（`keyPressed`）**同一条 `onClose`**，两条退出路径不分裂。

**冲突面核查（"加关闭按钮"这条链路）**：

- **补丁链路**：`regen-vital-patch.sh` 比的是 `../vital-src/src` ↔ `D:/vital/src`，**`Source/ui/` 不在补丁范围** ⇒ 补丁不重生成、`setup-vital.sh --check` 不受影响、A1 位对位结论不动。
- **参数/控制口链路**：`×` 是绘制出来的矩形（不是 `Component`），不抢键盘焦点、不进参数表、不进 `ControlServer`（那 16 条命令本来就 zone 零命中）。
- **计时器链路**：12Hz `resync` 拖动中站开，与关闭无关；`closeRect()` 不进 `publish()` 探针 ⇒ 探针输出格式不变。
- **`zone_test`**：**不引用**标题几何（`plusRect`/`minusRect`/`kTitleH` 零命中）⇒ 引擎侧 57 项不受影响（本轮也不碰引擎）。
- **构建链路**：`build-line.ps1:52` 原为 `Get-Process ErraSynth | Stop-Process -Force` ⇒ 构建会杀掉当时开着的**任何**同名实例，构建前先自己收摊。（**已在 §3.17 改成按路径清场**）
- **git 链路**：工作树里有**别条线的未提交 WIP**（`site/*`、`Source/ui/FxPedals.h`、`Source/ui/ModuleTrain.h`、`docs/SKIN_TEXTURE_*`、`_ui_pid.txt` 等）⇒ 提交**只能 `git add Source/ui/SampleZoneOverlay.h`**，绝不能 `-A`。

**仍未做**：① ~~REC 页那个空回调的 `Z` 死按钮~~（**已于 §3.17 按方案 A 修复**）；② "点空白处关闭"（× 已让退出有两条路，这条是可选的一行改动）。

---

### 3.17 ★ 按路径清场 + REC 的 `Z` 收口（2026-10-11 erra 拍板："三处 taskkill 改按路径" + "REC 选 A"）

两条彼此独立的改动，同一次提交（`scripts/` + `tools/` + `Source/ui/`，**引擎零改动 ⇒ 补丁不重生成**）。

#### (a) 三处「按名杀进程」→ 按路径

**问题**：`taskkill /IM ErraSynth.exe /F` 按**镜像名**匹配，而本机同时存在两个同名不同来源的 exe：

```
D:/errasynth/ErraSynth.exe                                             <- 装机点（日常在用）
<buildtree>/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe       <- 构建产物
```

于是 ① 跑一次构建就把装机点上正在用的实例杀掉；② `_acceptance.py` / `_fxp_save_test.py` 一跑同样顺手干掉它。2026-10-11 实测：构建撞 `LNK1104`（同一构建树并发链接），且 `D:/errasynth` 的 exe 在 15:01:44 被换过、`INSTALLED.json` 台账却停在 14:46。

| # | 文件 | 改动 |
|---|---|---|
| ① | `tools/erra_procs.py`（**新增**） | `erra_processes()` 借 PowerShell `Get-Process ErraSynth` 取 `(pid, Path)`；`kill_instances_of(exe)` **只杀路径等于 `exe` 的**，`Path` 读不到的一律放过。自带 CLI 自检（`python tools/erra_procs.py [exe]`） |
| ② | `scripts/build-line.ps1:52` | `Get-Process ErraSynth \| Stop-Process -Force` → 只杀 `Path` 落在 `$BuildTree\ErraSynth_artefacts` 下的；**杀了谁/放过谁写进 `_build.txt`**（`stoplk:` 行，可留证） |
| ③ | `scripts/_acceptance.py` | `kill_all()` → `kill_all(exe)`，内部走 `kill_instances_of`；两处调用点都在 `check_engine(exe, …)` 内，传 `exe`。**刻意不打印**（`--json` 模式 stdout 必须是纯 JSON）。文件头 ★ 段同步改写 |
| ④ | `scripts/_fxp_save_test.py` | `launch()` 里的 `taskkill /IM` → `kill_instances_of(EXE)`；文件头补一段说明 |

**为什么必须自己枚举路径**（两条现成的路都堵死）：`taskkill` **没有**按路径过滤的开关（只有 IMAGENAME / PID / SESSION / STATUS / WINDOWTITLE / MEMUSAGE）；实例发现卡片 `%APPDATA%/ErraSynth/instances/<pid>.json` 只记 `app`/`pid`/`port`，**不含 exe 路径**（而且从不清理陈旧卡片，实测堆了几百个）。

**仍未做**：`tools/` 下另有 **10 处**同样的 `taskkill /F /IM ErraSynth.exe`（`explain_import.py`、`shoot_tabs.py`、`verify_bode_import.py`、`verify_import_report.py` ×2、`verify_preset_library.py`、`verify_rack.py`、`verify_samples_dir.py`、`verify_width.py`）——**本轮未动**（erra 只点了三处）。它们和 `erra_procs.py` 同目录，一行 `from erra_procs import kill_instances_of` 即可收口。→ §13 第 10 条

#### (b) REC 页的 `Z` 死按钮：方案 A

| # | 位置 | 改动 |
|---|---|---|
| ① | `Source/ui/Visualisers.h`（`SampleView` ctor） | **删掉** `bar_.setZonesVisible (true);` |
| ② | `Source/ui/Visualisers.h`（`SampleView` public） | 新增转发 `void setZonesButtonVisible (bool)` → `bar_.setZonesVisible` |
| ③ | `Source/ui/ErraSynthEditor.cpp`（SAMPLE 页） | `sampleView->setZonesButtonVisible (true);`（紧随 `onZones` 接线） |

⇒ **默认哪都没有 Z，谁要谁打开**：SAMPLE 页显式开；REC 页什么都不用写就自然没有；`ModuleTrain.h:2431` 那条已失效的 SAMPLE 列同样安全。将来若有新宿主复用 `SampleView`，默认也不会再长出死按钮。

---

### 3.18 ★ overlay 的视觉语言对齐（2026-10-11 erra："这块的 ux 和界面有点丑丑的，感觉看着和合成器别的地方不是一套的"）

**诊断：不像一套的根因是「画法」，不是配色。**

| # | 症状 | 依据 |
|---|---|---|
| 1 | 无面板容器 | 合成器里成组内容都装圆角面板（`● SAMPLE` / `● ENVELOPES`）；overlay 两段裸铺在灰底上。对照 `ParamPanel.h:290` 面板头走 `metrics::kPanelHeader` |
| 2 | 无新拟态层次 | `NeuStyle.h` 的 `inset / raised / raisedDisc / insetDisc` 在 overlay 里**零调用** |
| 3 | 直角 vs 圆角 | 行 / 块 / 键盘全是 `fillRect`，无一处圆角 |
| 4 | accent 用法反了 | 合成器里 `kAccentXxx.base` 只做小点 / 细线 / 曲线；overlay 把它泼成整块背景（块 `:987/:1029`）和整行选中底（`:861-863`） |
| 5 | **硬编码绕过主题** | `juce::Colour (0xffe8e8ee)`（白键 `:988`）、`juce::Colour (0xff20202a)`（黑键 `:1014`）—— 主题里已有 `kKeyWhite / kKeyBlack / kKeyLabel` |
| 6 | 信息层级弱 | 列头裸小字、行无分隔线、选中态是整行实心 accent（太重） |
| 7 | 留白与文案 | 表下方一大片灰；右下 `drag a block's edge…` 像调试残留 |

**一条重要事实**：`WavetableEditorOverlay.h` 只有 171 行、**零 `setColour`** —— 它 host 的是 Vital 原生 GL 的 `WavetableEditSection`，所以天然"是合成器的"。**zone overlay 是仓库里第一块自绘 overlay**，没有可抄的先例；真正该抄的是 `ParamPanel` 的面板头 + `NeuStyle` 的新拟态。

**方案 A（erra 选，同日实做）—— 只换画法，几何 / 交互 / 引擎零改动**（`Source/ui/SampleZoneOverlay.h`，**+167 −50**）：

| # | 改动 |
|---|---|
| ① | `#include "NeuStyle.h"`；新增 `paintPlate` / `paintPanel` 两个 helper，**照 `ParamPanel::paint` 写两条分支**（`neu::on()` → `neu::raised`；否则圆角填充 + 细边框） |
| ② | `paintTitle` → 标题带：`kHeadingBg` 底 + accent 圆点 + 粗体 12px + 底部 hairline |
| ③ | 三个圆钮 → `neu::raisedDisc`（flat 分支是 `fillEllipse` + 描边）；禁用态用 `kOffText` |
| ④ | 表格 → 面板底；表头加 `kHeadingBg` 带 + 底线；选中行改成 **0.16 accent 淡底 + 左侧 3px 圆角轨**（原来是整行 0.22 实心） |
| ⑤ | 键区图 + 键盘 → **合成一个面板**（同一块板，键盘段不再画第二个标题条）；plot 改 `neu::inset` 井；块改 **0.14/0.26 淡底 + 1px 描边**（原来 0.55/0.90 实心） |
| ⑥ | 键盘 → **`kKeyWhite / kKeyBlack / kKeyLabel` 主题键色**，删掉两处 `juce::Colour (0x...)`；键改圆角 |
| ⑦ | 删除 `paintBandLabel`（无调用者） |

**两处顺带的判断修正**（不在原方案里，落地时才看出来）：
- **键盘 tint 语义反转**：原来 tint 的是"**其他** zone 覆盖的键"，而 5 个均分 zone 里有 4/5 是"别人的"⇒ 整排键盘变蓝。改成 `inSelectedRange(k)` —— **高亮正在编辑的那个 zone 的键区**，键盘重回白 / 黑底。
- **块之间加缝**：绘制时 `b.reduced(1.5f, 0.0f)`，让共享边界的两个 zone 读成两块而不是一片色；**命中测试仍用完整的 `b`**，点击落点不变。

**验收**：构建 `exit=0` / 0 个 `error C` / 0 个 `error LNK`；`tools/zone_test` **57 passed, 0 failed**（几何未动 ⇒ 断言不受影响）；截图 `tools/_zt_out/_ovlA_full.png`（改后）对照 `_ovl_close_full.png`（改前）。

**★ 皮肤验证的诚实交代**：仓库里只有 `resources/skins/NeuLight.erratheme`，且 `ERRA_SYNTH_SKIN=NeuLight` 实测**未生效**（截图与默认图 **md5 完全相同** = `4b47c099…`，`Skins/` 目录未建立，`ensureFactorySkin` 未 seed 成功）。它的 palette 值（widgetBg `#e8ecf4` / headingBg `#d7dde9` / headingText `#384253`）**与默认表一致** ⇒ **当前没有可切换的深色皮肤**。深色下的正确性因此改为**结构性保证**：本轮 grep 后 **0 处硬编码颜色**，全部走主题句柄 ⇒ 换任何皮肤自动跟随。真机深色验证等有皮肤文件时补。

**★ JUCE 坑**：`juce::Path::addRoundedRectangle` 的多角重载签名是 **`(x, y, w, h, cornerSizeX, cornerSizeY, curveTL, curveTR, curveBL, curveBR)`** —— cornerSize **只有 2 个**（不是 4 个角各一个），共 **10 个参数**。按 4 个 cornerSize 写会得到 `error C2661: 没有重载函数接受 12 个参数`。

---

### 3.19 ★ `kNote` 输入：滑音穿过 zone 边界不再换采样（2026-10-15 erra：「加 kNote 输入开搞」）

**要修的是什么。** §13 第 5 条那条已知限制：zone 由 `round(bent_midi_)` 查表，而 `bent_midi_`
是 portamento / 弯音**已经算完的结果**。于是**一条 note 在滑音途中跨过 zone 边界时会中途换掉采样**
—— 同一个音，前半段一个 sample，后半段另一个。zone 选择应当跟**按下的键**，只有变调跟 bend。

**为什么 `note()` 就是那个数。** `synth_voice_handler.cpp:246-247` 把一对数分别接进
`PortamentoSlope` 的 `kSource` / `kTarget`：`last_note()` 是**起点**，`note()` 是**目标**。
`note()` 出的是 `VoiceState::tuned_note`（`voice_handler.cpp:140` 触发，`voice_handler.h:348` 暴露），
也就是"手指按在哪个键上"。而 `bent_midi_` 是从 `current_midi_note_`（portamento 的输出）再叠上
弯音轮、tune、transpose 拼出来的。**两者在没滑音、没弯音时是同一个数** ⇒ 这个改动对**不滑的音
是零影响**，这正是它敢动音频路径的前提（也是 A1 仍应逐字节全等的原因）。

**为什么"跟 `note()`"和变调同域、而"跟 `key`"不同域。** `transpose = midi - zone_root` 里的 `midi`
来自 `bent_midi_`，它是以 `tuned_note` 为基的。所以 zone 选择也必须用 `tuned_note`（而不是别的
"原始 MIDI 键"），否则挂了调音表（tuning）时两者会落在不同的音高域里。

**改动（引擎侧六处，全部插在末尾、已有索引一个都不动）**：

| 处 | 落点 | 内容 |
|---|---|---|
| ① | `sample_source.h:360` | 输入枚举在 `kNoteCount` 之后插 `kNote` ⇒ `kReset..kNoteCount` = 0–11 原样，`kNote` = 12，`kNumInputs` 12→13 |
| ② | `sample_module.h:33` | 同名槽位同步（`kReset, kMidi, kNoteCount, kNote, kNumInputs`） |
| ③ | `sample_module.cpp:45` | `sampler_->useInput(input(kNote), SampleSource::kNote);` |
| ④ | `producers_module.h:35` | 同名槽位同步（… `kNoteCount, kNote, kNumInputs`） |
| ⑤ | `producers_module.cpp:56` | `sampler_->useInput(input(kNote), SampleModule::kNote);` |
| ⑥ | `synth_voice_handler.cpp:153` | `producers_->plug(note(), ProducersModule::kNote);` |
| ⑦ | `sample_source.cpp:731` | `poly_float zone_key = input(kNote)->at(0);`，`sample_source.cpp:748` 改成 `round(zone_key[i])` 查表；`input_midi = midi - zone_root` 仍用 `midi` |

**★ `kNoteCount` 是真实输入槽，不是"数量"。** 插槽前先查了这一点：`sample_source.cpp:956` 用
`input(kNoteCount)->at(0)` 喂 `encodePhaseAndVoice(phase, …)` ⇒ 12 个槽**全是真槽**，`kNumInputs`
是"下一个"。所以"插在 `kNoteCount` 之后"恰好做到**已有索引一个都不动**，不是巧合。

**★ 读一个 `cr::Output` 为什么可行。** `note()` 返回 `cr::Output`，而 `cr::Output` 在构造函数里
把 `buffer` 直接**指到 `trigger_value`**（`processor.h:121`，`buffer_size = 1`）⇒ `input(kNote)->at(0)`
读到的就是它。**而且这条路已经有人走通了**：`note_count()` 早就是 `plug` 下去一路到
`input(kNoteCount)->at(0)`。不需要新机制。

**靶子侧**：`zone_test.cpp` 的 `Rig::note(key,…)` 拆成一行委托 + `Rig::glide(key, midi, …)`；
新增 **A16**（4 项）——两个 tone 差一个半八度（220.5 / 630 Hz）分辨"响的是哪个 sample"，
两个 root 都设 60 让"滑到哪"由音高直接读出：

```
key 40, bent to 40  ->  69.4531 Hz   (zone 0, -20 半音)     [PASS]
key 80, bent to 80  -> 1999.75  Hz   (zone 1, +20)          [PASS]
key 40, bent to 80  ->  700.525 Hz   zone 0 的 220.5 × 2^(20/12)   [PASS]  <- 这一条就是修复本身
                       对照：若 bend 挑 zone 则会是 2000.1 Hz        [PASS]
```

**★ 负对照（把查表临时改回 `round(midi)`）**：`74 passed, 2 failed`，红的**只有 A16 那两项**，
读数是 **1999.75 Hz**（= 630 × 2^(20/12)）—— 正是它该报的错，其余 74 项纹丝不动。
⇒ 这条断言**确实会咬人**，不是"以错误的理由通过"。改回后复跑 **76 passed, 0 failed**。

**★ `zone_dump.cpp` 必须有条件编译（这是本轮唯一一个非改不可的连带坑）。**
A1 的 `old` 侧建在 `_zt_scratch\old-engine`，那是**真正的前 zone 树**（实测它的输入枚举只有
`kReset, kMidi, kNoteCount, kNumInputs`，即 `kNumInputs == 3`）—— **那里根本没有 `kNote` 这个名字**，
直接写 `fill(SampleSource::kNote, …)` 会让 old 侧**编译不过**。做法：`zone_dump.ps1` 在
`-Side old` 时加 `/DZONE_DUMP_PRE_KNOTE=1`，`zone_dump.cpp` 用 `#ifndef` 圈住那一行。
**宏由脚本传、不在 .cpp 里嗅探** —— 只有脚本知道在编哪一侧，而一个永远不传的宏会让 `#ifndef`
变成死代码（= 等于没加）。

**验收（2026-10-15 实测）**：
- 补丁：`regen-vital-patch.sh` ⇒ 60 个文件（**52 改动 + 8 新建**；`setup-vital.sh --check` 数的 52 是只数 `--- a/` 的改动文件，两数一致，未漏检）；
  `setup-vital.sh --check` = **OK: all 52 files patch cleanly**。
- `tools/zone_test.{cpp,ps1}`：**76 passed, 0 failed**（72 + A16 的 4）。
- **A1 双构建逐字节差分**：34 case / **1,114,112 样本**，两侧 SHA-256 **完全相同**
  （`9E0D11976C1E2B0C86D858C7D42C450F3BDBD5E86CF1172109C3BF6AD079F24B`）⇒ `RESULT: PASS`；
  两侧各自 `cl exit=0`。
- 构建：`exit=0`，`error C` = 0，`error LNK` = 0。
- 三件套 `scripts/_acceptance.py`：**PASS (3/3)**（检1 `controls=850 engineParams=872`；检2 预设往返 22/22 `DIFF=0`；检3 `exit=0`）。

**★ 顺带发现（不在本轮范围，未动手）**：`scripts/setup-vital.sh --check` 每次会 `mktemp -d` 然后
`rm -rf "$SCRATCH"`，但在这个环境里那条删除会被拦下（`[safe-delete][SAFE_DELETE_INVALID_PATH]
embedded drive prefix is not allowed`），于是**每跑一次 `--check` 泄漏一个 ~4 MB 的 `src` 快照副本**。
实测 `/tmp/tmp.*` 已堆到 **17 个**。清理命令（没敢自己执行：在仓库外，且删除本身也被拦）：

```
ls -d /tmp/tmp.* | while read d; do [ -d "$d/src" ] && rm -rf "$d"; done
```

---

### 3.20 ★ M2c 收尾（2026-10-28）：右键 Split / Delete、长表滚动、">16" 的真实落点

§3.15 的"仍要做（→ M2c）"里有两件在这一轮落地：右键菜单、长表。数值框与 auto-map 早已完成
（见 §3.15 那道段的"两件事已经进来了"）。**拖文件到行**仍未做。

#### (a) 引擎多了 `Sample::splitZone(index, key)`

`split` 看起来纯 UI，实际不是：把一行拆成两行、两行**听同一段音频**，需要拿到 PCM —— 而
UI 侧只知道长度与采样率（`zoneSampleLength` / `zoneSampleRate`），拿不到 buffer 去喂
`setZoneSample`。照着做只能复制一份音频，8 个 zone 各 5 s 就是 54 MB × 2。

`Bank::data` 是 `vector<shared_ptr<SampleData>>`，`cloneBank()` 本来就只复表不复音频
（`:310-316`），所以共享是现成的：

```cpp
Zone right = src;                       // name / root / gain / edit 全带走
next->zones[index].high_key = key - 1;  // 左半
right.low_key = key;                    // 右半
next->insertZone (index + 1, right, next->data[index]);   // 同一个 shared_ptr
```

- **拒绝而不钳位**：`key <= low_key`（左半无键）与 `key > high_key`（越过右端）都返回 `-1`，
  一行都不动；满表（`kMaxZones`）同样返回 `-1` —— 钳位会把用户没指的切点搬走。
- **右端边界合法**：`key == high_key` 时右半只有 1 个键，这是两个拒绝之间的那一格。
- **名字不在这里造**：引擎不产文案；UI 拆完调 `setZoneName(made, base + " b")`，两行同名是
  一张读不出来的表。

#### (b) 右键菜单

- **表格行**：右键 → `Split at <row root>` / `Delete zone`。行没有键轴，切点用它自己的 root
  （行已经把它当"中心"报出来了）。
- **键区图**（sheet 模式才有）：右键 → 切点是**指针下的键**（`keyAt(p.x)`）。
- 单 zone 时 Delete 禁用；切点不在区间内 / 满表时 Split 禁用 —— **菜单项的可用态与引擎的
  拒绝条件是同一组判断**，否则点了没反应会被读成按钮坏了。
- 回调是 `showMenuAsync` + `Component::SafePointer`：菜单打开期间预设载入可以把这个对象送走。
- 菜单本身是独立顶层窗口，**截图抓不到**，所以打开时发一条
  `zoneoverlay menu row=.. cut=.. split=on|off delete=on|off`。

#### (c) "超过 ~16 个 zone 切列表视图" —— 落地方式与 §4.4 决策 3 不同，原因在代码里

**在 compact 下 `mapH()` 恒为 0**，而全仓唯一的调用是 `zoneOverlay_->setCompact (true)`
（`ErraSynthEditor.cpp:6561`）⇒ **这张表从来没有键区图**，每行的 strip 与下面的键盘已经
在画键区。所以"色带在 >16 密度下点不准"这件事在本实现里不存在，`§4.4 决策 3` 的诉求由
**表格 + 滚动**承接，而不是"切到另一个视图"。这一轮补的是两件具体的：

| 件 | 改动 | 理由 |
|---|---|---|
| **滚动提示** | `paintScrollHint()`：表格右边缘 3px 的 thumb，`maxScroll()>0` 才画 | 滚轮是**看不见的状态**。实测 8 个 zone、`uiScale=0.75` 时窗口只有 4 行可见，第 5 行之后的唯一线索是最后一行被切了一半 —— 读起来像画错了，不像"还有" |
| **seed 上限 8 → 32** | `ERRA_SYNTH_ZONE_EDIT=<n>`（`ErraSynthEditor.cpp:4712`） | 8 是"测试不需要更长"时的数；长表正是这一轮要验的，20 行的表只能由 20 行起。`seedZones()` 自己钳到 `kMaxZones`，这里只是旗标的上限 |

`mapH()` 的密度分支（`denseZones()` ⇒ 64）留在代码里，对 sheet 模式正确 —— 但要说清：
**今天没有任何调用点会走到它**。

#### (d) 判据

| 器具 | 数字 | 覆盖 |
|---|---|---|
| `tools/zone_test.ps1` | **88 项全绿**（原 76 + **A17 的 12 项**） | split 的引擎语义：切点、两半、共享音频、四个拒绝（含满表）、右端一格 |
| `tools/zone_reload_test.ps1` | **7 项** | 上一轮的"载入清场"回归 |
| `_ws/_m2c_density.py`（未进仓） | 3 条 trace 断言 | 20 行表、滚轮把 `scroll` 推起来（124 / maxscroll 481）、右键发出 `menu row=4 cut=28 split=on delete=on` |
| 截图 `_ws/m2c/02_menu.png` | —— | 20 行表、右边缘的滚动 thumb、选中的 Zone 5、名条 `[5/20]` |

**A17 里有一条自我修正值得记**：验证"两半音频独立"时第一版用 `tone()` 造两份相同长度的
素材，两边都是 `kSampleLength` ⇒ 无论实现对不对都通过。改成 `kSampleLength/2` 之后才有
区分力（实测 `left 8192, right 4096`）。

#### (e) 没做的，与为什么

- **点菜单项 → split 的端到端**没做自动化：`PopupMenu` 是独立顶层窗口，probe 拿不到它的
  坐标；试过按键盘 Down/Enter 驱动，但窗口在 150% 缩放下**逻辑/物理坐标差 0.75 倍**，
  右键落点只能靠试。UI 侧真正新增的只有三行（调 API、改名、`resync`），引擎行为已被 A17
  的 12 条钉住 ⇒ 认为够，但这就是"没验"。
- **一屏 4 行**：`uiScale=0.75` + 554px 窗口下，表格带只剩 ~140px。这是既有的高度预算
  （`kCompactKeysH=46` + 24 的标题带 + 键盘），不是这一轮引入的。要更多行只能改布局预算，
  属于另一件事。

---

### 3.21 ★★ M3（2026-10-28）：整张表落盘 + 容器按「数」分家

M3 分两半，两半都做完了：**格式**（一张表怎么写进预设）和**容器**（音频放在哪）。erra 拍板
两条：容器判据**按数**、保存时**一次显式确认**。

#### (a) 格式：`stateToJson` 写整张表，不是只写选中那一个

§6 的 C1 一直是红的，原因不是"多 zone 没序列化"，而是序列化写错了对象 —— 写的是
`selectZone()` 选中的那一个，存 5 个 zone 再载入只剩 1 个。

```
data["name"]  = bank_->zones[0].name        // 老读者拿到的名字
writeZone(zones[0], *data[0], data)         // 顶层镜像 = row 0
if (zones.size() > 1)
  data["zones"] = [ {name, ...zone fields, 音频}, ... ]   // 只有多行才写
```

三件要记住的：

1. **顶层镜像必须写 row 0，不能写选中行。** 文件里"顶层那份"的语义是"老读者看得到的
   那一个采样"，不是"我保存时选着的那个"。写选中行会让同一个文件在不同选中状态下
   产出不同字节 —— 存两次、diff 一片红。
2. **单 zone 不写 `zones`。** 这是唯一的新旧判据：`.errasynth` 和 `.vital` 共用同一份
   state document（`PluginProcessor.cpp:2771`），**没有格式版本号**，所以只能是
   "有 `zones` 字段 = 新，没有 = 老"。单 zone 保持和 M2 之前一模一样的形状，老预设
   照原样逐字段读回。
3. **两个真缺陷是探针逼出来的，不是想出来的**（都属"存了就丢"）：
   - `writePcm` 从 `buffer()` 的**首字节**写，而 `buffer()` 前面有
     `kBufferSamples`(=4) 个零填充 ⇒ 每存一次读回，音频**后移 4 个采样、丢尾 4 个**。
     判据是"存读两遍是不动点"，第一遍对、第二遍偏。
   - 单 zone 的**键区 / 根音 / 增益从来没存过**。M2 之前它们只活在内存里，因为只有
     一个 zone、键区恒为 0–127，谁也没发现。多 zone 一进来立刻致命。

#### (b) 容器：`zoneCount() >= 2` 就落文件夹，保存前问一次

`Source/PresetAssets.h`（新增，纯函数 + 手写 RIFF，不依赖 `juce_audio_formats`）：

| 判据 | 值 | 为什么 |
|---|---|---|
| 落文件夹的门槛 | `kFoldAtZones = 2`（**数 zone，不量体积**） | 用户能预测"一个采样是一份预设，两个以上是一个采样库"，预测不了"24 MiB" |
| 文件夹名 | `<预设名>_samples/` | 与 `MASCOT_FORMAT.md` 的"文件夹 = 资产 + 清单"同构 |
| 文件 | `zone-<n>.wav`，16-bit | **和嵌入形态是同一批字节**，所以折叠是"搬"不是"转"，不做任何重新量化 |
| 文档留下的 | `"file": "<名>_samples/zone-0.wav"` 相对路径 | 相对 ⇒ 预设和文件夹一起搬走仍然能读 |
| 顶层镜像 | 指向 **row 0 的那个文件**，不再写第二份 | 写两份 = 同一段音频存两遍，且第一次有人编辑其中一个就会分叉 |

**一次显式确认**落在 `PresetBar::startSave`（`ErraSynthEditor.cpp:858`）：FileChooser 回来、
拿到目标文件之后，若 `hasFileExtension("errasynth") && zones >= 2` 才弹一个两按钮的
`AlertWindow::showAsync`，取消则一个字节都不写。`.vital` 不问 —— 真 Vital 不认识
sidecar 文件夹，那边音频始终内嵌。

**失败不连坐**：`externalise()` 只在**每个文件都写成功**之后才把文档换掉；失败时 `state`
一个字节没动，写出去的是完整内嵌的文档（大，但合法），状态栏说明原因。

**读端比写端严格**：`loadPresetFile()` 遇到引用了文件但文件缺失/不是 16-bit → **报错**，
不是静默给一个空采样器。半份预设比一份读不出来的预设更坏。

#### (c) 判据

| 器具 | 数字 | 覆盖 |
|---|---|---|
| `tools/zone_table_test.ps1` | **37 项全绿** | C1–C8：round-trip、老预设兼容、单 zone 形状、镜像只指向 row 0、越界长度、超 `kMaxZones`、stereo、钳位 |
| `tools/preset_assets_test.ps1` | **18 项全绿**（新增） | C9–C14：折叠、展开逐字节还原、单 zone 不折叠且清掉残留、缺文件/24-bit 报错且原文档不动、带 LIST chunk 的 WAV、重存更短的表删掉多余文件 |
| `tools/zone_test.ps1` | 88 项 | 未回归 |
| `tools/zone_reload_test.ps1` | 7 项 | 未回归 |

`preset_assets_test` 沿用 `zone_table_test` 的便宜办法：**不自己建构建树**，编译一个
`.cpp` + `sample_source.cpp`，链已有归档。加 `sample_source.cpp` 是因为这个探针测的是
"引擎写出来的文档"，读归档会测到上一次构建的引擎。

**两个探针自己踩的坑，记下来免得重犯**：
- `clearSidecar()` 第一版在目录空了时把自己删掉 ⇒ `fold()` 刚 `createDirectory()` 完就
  没了，每次折叠都报 `cannot write ...zone-0.wav`。拆成 `removeZoneFiles()`（只删我们的
  `zone-*.wav`）和 `discardSidecar()`（连空文件夹一起清），两个调用者两种意图。
- `PresetAssets.h` 第一版没写 `using json = nlohmann::json;` —— 这个别名在 D:\vital 里是
  **每个头文件各写一遍**的，`json/json.h` 只给了 `nlohmann::json`。症状是编译器把
  `const json*` 读成 `const int*`，然后 200 行连锁错误。

#### (d) 没做的

- **`.vital` 不折叠**（上面说了原因）。20 个 zone 存成 `.vital` 仍然是一份几十 MB 的文件。
- **"把文件夹里的 wav 换掉，预设跟着变"**没做：载入是"读进来"，不是"挂着文件跑"。
  文件改了要重新载入才生效，这一点文档里没承诺过别的。
- **拖文件到表格行**仍未做（§3.20(e) 就欠着）。

---

### 3.22 ★ 拖拽导出带的是"当前这一行"（2026-10-28 晚，erra 报的）

> erra："sample 不是有一个拖拽的按钮嘛，在有 zone 的情况下那个拖拽的貌似只有第一个，
> 希望拖拽的是当前的，而不总是默认第一个。"

现象对，根因比"只有第一个"更糟：**拖出去的音频跟选中哪一行完全无关**。

链路上有三个地方各自都以为自己在回答"当前采样"，而它们给的是三个不同的东西：

| 环节 | 问的是 | 单采样时 | 多 zone 时 |
|---|---|---|---|
| 波形/名称（`syncFromEngine`） | 引擎的 `current_data_` | 对 | **对**（`selectZone` 会换） |
| `canExport()` | `File(currentSamplePath()).existsAsFile()` | 对 | **错**：路径是**整台乐器一个**（`last_browsed_file_`，`sample_source.h:399`），只有它指向的那一行能拖 |
| `ensurePcm()` 的数据源 | 同一个路径，读文件 | 对 | **错**：切行不动它（判据只有 path + `getVersion()`，而 `selectZone` 故意不 bump 版本） |

⇒ 实际行为是"拖出去的是**最后一次浏览过的那个文件**"，不是"第一个"。预设载入的行连路径
都没有，`canExport()` 直接为 false，那行**根本拖不动**。

**改法**：把"当前采样是什么"收敛到引擎的一处答案上。新增
`Sample::selectedSamples(bool right)`（`sample_source.h:334`），返回选中 zone 的原始采样，
基准与 `writePcm` 写进预设的那段**同一个**（`left_buffers[kUpsampleTimes] + kBufferSamples`，
不是 `buffer()` 的 `+1` —— 见下面那个坑）。于是：

- `ensurePcm()` 拷的是它，判据换成 **`(selectedZone, getVersion)`** 两个数。
- `canExport()` 从"背后有没有文件"改成 **`zoneSampleLength(selected) > 0`** ——
  跟 zone 表的 `hasSample` 是同一个事实，空行（`addZone` 给的共享静音缓冲，长度 0）仍然拒绝。
- 导出文件名从"文件名的 stem"改成**这一行的名字**（`SampleView::exportStemForDrag`）。

**判据**：`tools/zone_drag_test.ps1`，**14 项**。它不碰 UI —— 手势本身是 GUI 的，
但它站的两个事实都不是：`selectedSamples/zoneSampleLength` 说什么，`fromSamples` 拷出什么，
而两者之间只有两个调用点（`canExport`、`ensurePcm`），code review 能读完。

其中三条是这次能改对的前提，都是**查出来的、不是推出来的**：
- `selectZone` 不 bump `getVersion()`（探针 D7 钉住）⇒ 行号必须单独比较，否则切行
  不重读。这条不成立的话整个改法是错的。
- `setZoneSample` bump（D8）⇒ 换音频会重读。
- `setZoneEdit` **不** bump（D9）⇒ 拖 trim 手柄不会每次重拷几 MB 音频。这条反了就是
  一个比原 bug 更烦的性能问题。

**顺带修好的**：波形区按下时 `ensurePcm()` 也走这条路，所以**零交叉对齐（`snapToZeroCrossing`）
从"只在有文件的行上生效"变成"每一行都生效"** —— 它以前对预设载入的行是一直退化成不做对齐的。

**轻易别说成"拖出去的是原始采样"**：变的只是拖拽的**源数据**（`pcm_`）。成品文件一直是
`bakeToFile(pcm_, edit_, ...)` 的产物，trim in/out、fade、curve、level 一样不少地套上，写 24-bit
（`SampleEdit.h:320` `bake` / `:390` `bakeToFile`）。所以拖出去的文件 = 导出按钮的文件，
两者只差落点与命名。这条容易读反（`selectedSamples` 返回的确实是原始采样，但那是**输入**）。

**一个新坑**：`buffer()` 返回的是 `left_buffers[kUpsampleTimes].get() + 1`，而数据实际从
`+ kBufferSamples`（=4）开始（`createBandLimitedBuffers` 的 `memcpy(play_buffer + kBufferSamples, ...)`）。
也就是说**画波形用的指针比音频早 3 个采样**，肉眼看不出来，但拿它当导出源会每次丢 3 个。
`writePcm` 早就用的是 `+ kBufferSamples`，导出必须跟它一致，不能跟 `buffer()` 一致。

**没做**：`last_browsed_file_` 仍是一台乐器一个。它现在还负责"这颗采样的文件在哪"这件事
（`canExport` 以前靠它），但既然导出不再依赖它，把它改成 per-zone 已经没有买主了 ——
要做的话是另一件事（给 `Zone` 加 `source_path` 并序列化）。

---

### 3.23 ★ 两行同名 ⇒ 一个文件（2026-10-29，A1）

§3.22 修的是"拖的是哪一行"，这一条问的是"两行会不会落到同一个文件名上"。会。

**两行同名是能造出来的**，不是理论情况：`setZoneName` 不查重（探针 D8 量了这条前提），
而"同一个 wav 拖到两行、各做一段 trim"正是做 kit 的常见做法 —— 两行的名字都来自那个
文件名（`Visualisers.h:7696`，`file.getFileNameWithoutExtension()`）。

**后果比"重名难看"重得多**：`bakeToFile` 同名时**先 delete 再写**（`SampleEdit.h:390`，
落点那几行 `:418-434`），只有删不掉（被宿主锁住）才退到 ` 2`。所以第二次拖**静默换掉**
第一次的文件 —— 包括那份已经被 DAW 导入的。这一类"文件还在、内容变了"的错比丢文件更难查。

**改法**：`sampleedit::uniqueExportStem(rowNames, row)`（`SampleEdit.h`）——把整列名字交给它，
它给出这一行该用的 stem。三条判断顺序都有理由，反了就漏：

| 先做 | 为什么不能反 |
|---|---|
| **剥 `_edit` 后缀** | `bakeToFile` 会在后面加回去，所以行名 `foo_edit` 和行名 `foo` 也是同一个文件。在剥之前比较会把两个名字判成不同 |
| **合法化**（`File::createLegalFileName`） | 落盘的是合法化之后的名字：`a/b` 与 `ab` 是表里两个名字、盘上一个文件 |
| 再比较 | —— |

**冲突时给每一行都编号**（`loop 1` / `loop 2`），不是只给后面的。让第 1 行保留 `loop`
读起来更好，但那样"`loop_edit.wav` 是这两行里的哪一个"就没有答案了 —— 一个带编号的表里
出现一个不带编号的名字，看起来像第三个东西。

编号用**行号**而不是"冲突计数"：行号是表里唯一不会重复的 token；按冲突顺序数 1、2、3，
在上面插一行就会把一个已经导出过的文件改名。

**唯一名逐字节不变** —— 没有同名冲突的用户看不到任何变化，这也是"拖同一行两次拿到同一个
文件"这个性质的前提（导出目录靠它不堆垃圾）。

**没做**：跨预设的同名。两个预设各有一行 `snare`，导出仍会撞在同一个
`snare_edit.wav` 上。修它得把预设名塞进文件名，等于改掉每一个文件名 —— 收益不值这个代价。
判据是 D8–D13（在 `tools/zone_drag_test`）。

---

### 3.24 ★ 另存为：SAMPLE 右键 + REC 页 `SAVE AS`（2026-10-29，erra 拍板「默认名不带 `_edit`」）

前面两个出口（拖出去、TO SAMPLE）都写进 `Generated\`、都用**编辑器自己推的名字**。第三个出口
反过来：**名字和目录都由用户给**。era 的原话是"sample 右键可以 save，选一个目录 save"、
"record 能不能也有这个操作"。

**真正要改的不是"加一个对话框"，是 `bakeToFile` 的三条规则**——它们全都只为 `Generated\`
这个暂存区设计：

| 规则 | 在 `Generated\` 里 | 在用户自选目录里 |
|---|---|---|
| 强制追加 `_edit` | 对：下一轮拖进来不会长成 `a_edit_edit.wav` | 错：用户刚打的字被改掉 |
| 强制 `.wav` | 对：合成器只吃 wav | 保留（对话框没扩展名时补，见下） |
| 同名**先 delete 再写**，删不掉才退到 ` 2` | 对：这是我们的暂存区，重导同一行就该替换 | **错**：静默换掉用户一个没点过名的文件 |

所以不是给 `bakeToFile` 加参数，是**把写入和命名拆开**：

```
writeBakedFile (pcm, edit, target, whyNot)   名字逐字采用，不加后缀、不换名、不建自己的目录
bakeToFile     (pcm, edit, dir, stem, ...)   算名字（`_edit` + 锁住换名），然后调它
```

两条路共用同一个写入器，所以"拖出去的文件"和"另存为的文件"不可能不一样 —— 判据 D22 就是
这个等式（同一 pcm、同一 edit，两个出口写出的**字节逐字节相同**）。而 D21 是反向证据：拖拽那条
路仍然加 `_edit`，拆分没有偷偷把它的命名改掉。

**覆盖交给对话框的 `warnAboutOverwriting`**：用户点过"是"，那就是他要覆盖。写入器再问一次
是在同一个问题上收第二次税。反过来，写入器**不**在目标已存在时换名 —— 那等于用
「`name 2.wav`」回答了用户没有问的问题。

**默认名不带 `_edit`**（erra 定的）：`_edit` 的用处是防止拖拽往返把名字越拖越长，另存为不走
那条路。带 `_edit` 的名字（从上一份导出加载回来的 sample）会被剥一次，不会变成 `xx_edit_edit.wav`。
默认目录是 `generatedAudioDir()` —— 已经存在、可写、用户认得的那个地方；**不新增 `lastExportDir`
键**，让 Windows 自己记对话框上次的位置。

**入口两个，实现一份**：SAMPLE 页波形**右键 → `Save as...`**（右键此前在波形空白处是被吞掉的，
只有落在 fade 把手上才开曲线菜单，所以那里正好空着）；REC 页 bar 上 `SAVE AS`（`TO SAMPLE`
左边一格，使能条件与它同一条：`!rolling_ && takeLive_`）。REC 的 `view_` 设 `onSavedAs` 用
info 行报结果；SAMPLE 页没有状态行，没人接的时候失败走 `AlertWindow`，成功不说话
（对话框关了、文件在他放的地方，就是答案）。

**边界**：

1. 另存为只写**烘焙后的音频**（trim/fade/level 都进去了），不写工程、不写 zone 表 ——
   它就是那个 wav，不多不少。
2. 名字只对**这一次**有效。REC 连录两段各存一次，第二次仍从默认名开始：记住"上次存到哪"
   是另一件事，这轮明确不做。
3. 失败的三条原因各说各的（没有音频 / 目录建不出来 / 写不进去），不是一句"保存失败"。

判据：`tools/zone_drag_test` D14–D22（名字逐字采用、缺目录会建、同名替换不换名、
没有音频时拒绝、默认名不带 `_edit`、`xx_edit` 不叠加、空名兜底 `sample`、拖拽仍带 `_edit`、
两条路字节一致）。

---

## 4. M2：zone 编辑 UI（overlay 三段式）
### 4.1 复用的现成模板

编辑器已有"铺满整个窗口的 overlay"机制，**范本就是 `WavetableEditorOverlay`（695 行）**：

```cpp
// ErraSynthEditor.cpp:4511-4513 —— 打开方式
body_.addAndMakeVisible (*wtEditor_);
wtEditor_->setBounds (body_.getLocalBounds());   // 铺满
wtEditor_->toFront (true);
wtEditor_->grabKeyboardFocus();                  // Escape 才收得到

// :4480-4490 —— 关闭回调走消息队列（组件不能在自身事件里析构）
wtEditor_->onClose = [safe]{ juce::MessageManager::callAsync([safe]{ if (safe) safe->closeWavetableEditor(); }); };
```

⇒ 新增 `Source/ui/SampleZoneOverlay.h/.cpp`，**不需要 GL context**（纯 JUCE 组件 + 自绘），比 wavetable 那个简单。
在 `ErraSynthEditor` 加 `std::unique_ptr<SampleZoneOverlay> zoneEditor_;` + `openZoneEditor()` / `closeZoneEditor()`，与 `wtEditor_` 同构（`ErraSynthEditor.h:937` 旁边）。

### 4.2 入口

`SampleView` 顶部的 `bar_`（`WavetableBar`，已有 `onPrev`/`onNext`/`onBrowse`，`Visualisers.h:3437-3441`）加第四个回调 **`onZones`**，`publishEditRects` 路径旁边挂一个按钮区域。

### 4.3 三段布局

| 段 | 内容 | 交互 |
|---|---|---|
| 上：**zone 表格** | 行 = zone；列 = Name / Root / L-Key / H-Key / Gain / 采样名 | 点行选中；数字列可拖动步进或直接输入（3.75px/键 ⇒ 光靠拖不够，**数值框是必需品**，Kontakt 自己也配了）；`+` / `-` 增删行 |
| 中：**键区图** | 横轴 = 128 键（0–127），每个 zone 画一个色块，块内画 root 三角 | **直接在图上拖出选区**（你截图那种）；拖块左右边缘改 L/H-Key（吸附半音）；块中央拖动改 **Root**；右键 → Split here / Delete（仅剩 1 个时禁用 Delete） |
| 下：**全键盘** | 复用 `osui::NeuKeyboard`（`ErraSynthEditor.h:908`，为避开 `juce::MidiKeyboardComponent` 而自建），或自绘 128 键 | 点击设 Root；顶部叠一条 14px 键区色带，与上面两块**双向联动** |

### 4.4 三个已定的界面决策

1. **多 zone 时波形显示"当前选中的 zone"**（= 你在编辑它）。全局总览交给键区图，各司其职。
2. **Root 与键区解耦**：各自独立（像 Kontakt），另配一个 **"auto-map"（每 N 半音自动铺 root）** 按钮帮你铺，但不锁死关系。
3. **超过 ~16 个 zone 自动切列表视图**（色带在这个密度下已不能点准）。

### 4.5 校验：把项目自身的纪律做成一个**可执行**脚本

这个仓库有一条硬规矩（`AGENT_DOC_AUTHORING.md` / `agent-context-doc` 技能）：文档里任何 `文件:行` 引用必须能被机器校验。

不为形式主义——M1 要改的 20 多处行号会**随着每次上游同步整体漂移**，靠人眼重核是本项目已经吃过亏的地方（见 `AGENT_PITFALLS.md`）。

#### 已落地：`scripts/_zone_refs_check.py`

```bash
python scripts/_zone_refs_check.py            # 校验本文件
python scripts/_zone_refs_check.py -v         # 逐条打印
python scripts/_zone_refs_check.py --strict   # 把"可疑"也算失败
```

**关键字从哪来**：设计时提的两条路（行内注释 / 一张 `(path, line, expect)` 表）最后都没用。第三条路更省事也更难腐坏：**关键字从正文里现取**——写引用的人本来就把被引的东西的名字写在旁边（"` kNoteCount`（`sample_module.cpp:40-42`）"），所以脚本读引用左边最近一个**标识符形状**的反引号片段，拿那几个词去被引的那几行里找。零新增标记。

**两档强度，因为可信度不一样**：

| 档 | 查什么 | 判失败？ |
|---|---|---|
| 1 / 2 | 文件解析得到、`a..b` 落在行数内且 `a <= b` | **是**（退出码 1）。机器可以铁证 |
| 3 | 被引行里还能找到旁边写的那个名字 | 默认只报「可疑」，`--strict` 才算失败 |

第 3 档是启发式，会有误报（名字写在更远处），所以不敢当硬失败。**但收紧过程本身值得记**：第一版把反引号里的**任何**内容都当期望名，于是 `` `poly_int length = audio_length;` `` 和 `` ` 写在 ` ``（中文叙述被反引号框住）都成了"那几行里应该有的字"，43 条里 22 条被判漂移、抽查下来一条都没漂。**名字和"内容"不是一回事**，收紧到标识符形状（去掉空格、去掉中文、去掉关键字）之后剩下的可疑条目抽查全部为真。

**落盘时的实测**（2026-10-15，`docs/SAMPLER_ZONE_PLAN.md` 993 行 / 43 条引用）：

- 第 1/2 档：**43 过 / 0 不过**。
- 第 3 档：**6 过 / 21 可疑 / 16 无从施加**（那 16 条旁边没写名字）。

21 条可疑**抽查为真漂移**，不是误报。手核四例（下表左列**故意不写成 `文件:行` 的形态** —— 写成引用形态的话，这个脚本会把"文档在举例说明一条错引用"也当成一条引用去查）：

| 引用原来的意思 | 那几行现在实际是什么 | 真身 |
|---|---|---|
| `sample_source.h` 行 120–121 = `Sample::getEdit()` / `setEdit()` | `struct Zone { std::string name; int low_key; ... }` | `setEdit` 在行 **194** |
| `sample_source.h` 行 158 = `Sample::edit_` | `std::vector<std::shared_ptr<SampleData>> data;` | —— |
| `Visualisers.h` 行 4836–4855 = `edit_` 三件套 | 画 `"ms"` 单位 + `// ---- the editor ----` | —— |
| `SampleZoneOverlay.h` 行 93 = `mouseDown` / `tabs_` | 构造函数初始化列表 | `mouseDown` 在行 **662** |

**这些漂移是谁造成的**：**不能逐条归因**。`D:/vital` 不是 git 仓库（由 `vital-src` 快照 + 补丁还原），所以引擎侧的行号没有 blame 可查；UI 侧的漂移则是多次提交累积的结果。能证实的是**本线自己的提交确实参与其中**：fade 曲度那次（`3358331`）让 `sample_source.h` 的 `Edit` 结构长了几行，凡是引用都落在它下面的条目就整体下移。这也正是这个脚本存在的意义 —— 靠人眼记住"我这次改动动了多少个下游行号"是不现实的。

**为什么不顺手把 21 条行号改掉**：另一条线（钢琴卷 / 音符音序器）此刻在工作区里有**未提交**的 `Source/ui/ErraSynthEditor.{h,cpp}`、`Source/ControlServer*`、`Source/PluginProcessor.*` 改动，而可疑条目里有好几条正指这些文件。现在改等于对着一个**马上就会变**的坐标改名 —— 等那棵树安静下来再一次性重编，才有意义。

### 4.6 M2 需要补的引擎 API

**状态（2026-10-11 实做后回填）**：下面这些**在 M1 就已经落进 `vital::Sample` 了**，M2a 只补了 `setZoneEdit` / `getBankVersion` / `zoneSampleLength` / `zoneSampleRate` 四个。逐条见 §3.14。

```
int  addZone(const Zone&)                 // 返回新 index；*显式*键区，不自动切邻居（§3.14 末）
void removeZone(int)
void setZoneRange(int, int low, int high) // *只钳位*，不切邻居、不拒绝重叠（同上）
void setZoneRoot(int, int)
void setZoneGain(int, float)
void setZoneName(int, const std::string&)
void setZoneEdit(int, const Edit&)        // ★ M2a 新增：改非选中 zone 的 trim/level
void setZoneSample(int, const float*, int, int)     // 引擎不 include juce::File：
void setZoneSample(int, const float*, const float*, int, int)  // 读文件在 UI 侧，见下
int  zoneSampleLength(int)                // ★ M2a 新增：表格的"这一行有没有音频"
int  zoneSampleRate(int)                  // ★ M2a 新增
void selectZone(int)                      // 决定 current_data_ / UI 显示
int  getBankVersion()                     // ★ M2a 新增：表变没变（与 getVersion 分工）
```

⇒ 原来写的 `bool loadZoneSample(int, const juce::File&)` **不存在也不该存在**：引擎不能 include 一个 juce 侧的头。读文件 → 解码 → 交给 `setZoneSample` 这一串在 UI 侧（`osui::sampleedit::load()` 已经有了），M2b 直接接上。

---

## 5. 分期与提交边界

| 期 | 内容 | 文件 | 判据 | 回退代价 |
|---|---|---|---|---|
| **M1** | 引擎管道：bank + per-lane 缓冲/根音/长度/采样率 **+ 每 zone 一份 Edit + trim/level 运行期播放窗** | `sample_source.{h,cpp}` + `patches/vital-errasynth.patch` | A1–A9 | 小（一次 revert，2 文件） |
| **M2** | zone 编辑 overlay（表格 + 键区图 + 全键盘）+ 引擎 zone 编辑 API | 新 `Source/ui/SampleZoneOverlay.{h,cpp}` + `ErraSynthEditor.{h,cpp}` + 上方 API | B1–B4 | 中（UI 新增，不动引擎语义） |
| **M3** | 多 zone 序列化 + 容器（D3） | `stateToJson/jsonToState` + 格式 doc | C1–C3 | 大（**动用户数据**）—— ✅ **两半都已完成 2026-10-28**（§3.21），C1/C2/C3 全过 |

> **M3 是分水岭。** M1/M2 出问题回退代价小；M3 要迁移用户数据。所以 M3 之前**不碰预设格式**（`SAMPLER_PLAN.md` 原有纪律，保留）。

---

## 6. 判据（验收）

| # | 判据 | 怎么验 |
|---|---|---|
| **A1** | **零回归**：默认单 zone 下，输出与改动前**逐样本一致** | **双构建位对位差分**：pre-M1 与 M1 各编一个 exe，同一 driver 各渲一遍，**逐字节**比（✅ **已过 2026-10-11：34 case / 1,114,112 样本 / 4,456,448 字节全等，两侧 SHA-256 一致 —— 见 §3.12**）。原写的"各渲一次、差值 < −120 dBFS"**不可达**——引擎非位精（§3.11 之二） |
| **A2** | **管子通**：2 个 zone（低音区 / 高音区），弹 **C2 与 C6 命中不同采样** | 两段明显不同的采样；输出可辨（频谱质心 或 时长） |
| **A3** | **根音正确**：zone `root = 48`，弹 48 时输出音高 = 采样**原音高**（不升不降） | 对拍：直接播该采样 vs 经 sampler 弹 48 |
| **A4** | **空档静音**：键区留空档，弹空档键 → 输出 **-inf** | 不是回落到 zone 0 |
| **A5** | **区内变调**：zone `[55,58] root 56` ⇒ 弹 55..58 变调 **−1..+2 半音** | 音高测量 |
| **A6** | **外部调用点未破**：23 处 `getSample()` 编译通过，UI 波形显示**所选 zone** | 编译器 + 手动点选 |
| **A7** | **keytrack 语义**：keytrack 关 → 各 zone 按**各自 root** 播（不变调），但**仍按键选 zone** | 手动 |
| **A8** | **补丁干净**：`git apply --check patches/vital-errasynth.patch` 无冲突 | CI/手动 |
| **A9** | **裁剪生效**：把 `in/out` 拖到中段 ⇒ 听到的**只有那一段**，且 `out` 处**立即结束**（不再回绕到 `in`） | 手动 + 波形/A-B 对拍 |
| **A10** | **电平生效**：`level_db = -12` ⇒ 输出实测下降 **≈12 dB**（±0.5） | 幅度测量 |
| **A11** | **zone 隔离**：zone A 设 `level_db=-12`，zone B 保持 0 ⇒ 弹 B 的音**不受 A 影响** | 幅度测量（✅ 已实测 2026-10-11，§3.11） |
| **A12** | **`out` 之后（B+）**：**裁过**的 zone 越过 `out` 后约 5 ms 淡出到**恰好静音**；**没裁过**的仍**保持**（= 改动前的文件末尾行为）；loop/bounce 开时**不**淡出 | 幅度 + 时长测量（✅ **已实测 2026-10-11**：`tools/zone_test` 的 A12，数字见 §3.13） |
| **B1** | overlay 能开能关（Escape / 关闭按钮），不泄漏、不影响后面的页面 | 手动 + 反复开关 |
| **B2** | 表格 ↔ 键区图**双向联动**：点行高亮块，拖块更新行 | 手动 |
| **B3** | 拖边缘改 L/H-Key 吸附半音；中央改 Root | 手动 |
| **B4** | 禁止重叠：拖到邻居身上时**自动切邻居**或拒绝并提示 | 手动 |
| **C0** | **载入是"换整张表"，不是"换 zone 0"**：清场后旧 zone 的音/键/增益一个都不留 | ✅ **已实测 2026-10-27**，`tools/zone_reload_test.ps1` 7/7（含 B 对照 + 与全新引擎同表）；修前实测 3 个 zone 里 2 个残留**且照样发声** |
| **C1** | 多 zone 存盘 / 读回 round-trip 一致 | 存→读→再存，JSON 比对 —— ✅ **已实测 2026-10-28**，`tools/zone_table_test.ps1` 37/37（§3.21）。两遍不动点那一条逼出"写 PCM 少跳 4 个前置零"的真缺陷 |
| **C2** | **旧预设读回不炸**：`jsonToState` 对缺键加存在性判断（旧版 `data["length"]` 是无条件取键） | 拿旧 `.errasynth` 载入 —— ✅ **同一探针**。判据是"没有 `zones` 字段就逐点读回老字段"，单 zone 的形状与 M2 之前逐字节相同 |
| **C3** | 容器：预设不因 zone 数线性爆炸 | 体积测量 —— ✅ **已定并按数实施 2026-10-28**：`zoneCount() >= 2` 落 `<名>_samples/`，单 zone 保持内嵌（§3.21、§7） |

---

## 7. M3 的容器（D3）：已定并按数实施（2026-10-15 拍板 C，2026-10-28 落地）

30 键区 × 5s 立体声 ≈ **预设 33.6 MB / RAM 202 MB**（详见 `SAMPLER_PLAN.md` 的规模表）。
⇒ 内嵌方案在这里彻底死掉，所以定的是 C「混合」：

> **文件夹 = 资产（多个 .wav）+ json 清单**，与 `MASCOT_FORMAT.md` 的"文件夹 = 资产 + json 清单"保持一致。

**判据是数，不是体积**：`zoneCount() >= 2` 就落文件夹，1 个仍然是一份纯内嵌的文档。
理由写在 `Source/PresetAssets.h` 的头注释里 —— 用户能预测"一个采样是一份预设，两个以上
是一个采样库"，预测不了"多少 MiB 才落盘"；同一张表每次都得到同一个容器，与采样多重无关。

实施记录见 §3.21。**"不要在 M1 就开始定格式"这条仍然成立**，它是这一条花了五期才落地
的原因，也是 M1/M2 期间零迁移风险的原因。

---

## 8. 顺手要带上的两件（同属 `sample_source.cpp`）

| 项 | 内容 | 为什么在这一期 |
|---|---|---|
| **G6 不对称** | mono 重载有 `kMaxSize = 1764000` 闸（`:271-275`），**stereo 重载没有**（`:286-296`）⇒ 立体声一路到入口上限 400s。修法：给 stereo 加同一道闸 + 钳位时**在界面报错** | M1 本来就要重写这两个函数 |
| **钳位提示** | 现在 `std::min(size, kMaxSize)` 后**无任何提示**，界面 caption 直接显示被砍后的长度 | 同上 |

> 注：「采样不进预设」（省 67%）已**明确不做**（2026-10-11 决定），不在本方案范围。

---

## 9. 纪律

1. **改 `D:/vital` 的文件必须同步 `patches/vital-errasynth.patch`**，否则下次同步上游会丢。这是这个仓库最容易犯的错。
2. 新增 UI 文件在 `Source/ui/`（opensynth 树），**不进补丁**。
3. **M1 完成前不写任何 UI**，避免"UI 假设了尚未验证的引擎行为"。
4. 每期做完先跑判据，再进入下一期。

---

## 10. 待 erra 拍板

**四条已于 2026-10-15 全部拍板**，落点如下。

| # | 问题 | 拍板 | 落地 |
|---|---|---|---|
| ① | 重叠：第一版不做 | **不做**（代价见 §1.2） | 设计已按"禁止"落定；**零代码**，本表即为回执 |
| ② | Root 与键区：强制 `[Root-1, Root+2]` / 完全解耦 | **解耦 + auto-map 按钮** | ✅ **已实做**：`Source/ui/SampleZoneOverlay.h:393`（`autoMapRect`）/ `:646`（`evenSpan`）/ `:727`（`autoMap`）。引擎侧本来就没耦合（§10.1），所以只加了按钮 |
| ③ | 是否接受「M1 用 `round(bent_midi)` 查表」这个已知限制 | **接受，同时修掉** | 已知限制归档进 §13 第 5 条；**修法（加 `kNote` 输入）同批开工**，见 §13 第 5 条 |
| ④ | 是否要 §4.5 的 `_zone_refs_check.py` | **要** | ✅ **已落地并提交** `a863a0f`：`scripts/_zone_refs_check.py` + §4.5 改写为"已落地" |

### 10.1 "解耦"这半为什么不需要动引擎（拍板 ② 的前提）

拍板 ② 听起来是"把强耦合改成解耦"，但引擎里**本来就没有耦合**：`setZoneRange` 与 `setZoneRoot`
各自只钳到 `[0, 127]`，互不知道对方；`root` 在引擎侧只出现一次 —— `sample_source.cpp:760`
的 `zone_root.set(i, ...)`，喂给变调，**没有任何键区判定读它**。而 `sample_source.cpp:776-777`
只在 `input(kKeytrack)` 为真时才把 `root` 用进 `input_midi = midi - zone_root`。

⇒ 所以"解耦"是**已经成立的事实**，缺的只是一个按钮。真正需要改的是 `seedZones()` 里那段
内联除法，它在单 zone 时给出 `(0+127)/2 = 63` —— 一个**把采样降三个半音**的根音。该特例
现在走 `60`（`kMidiCentre`，也是引擎默认 `kMidiTrackCenter`），并且只写一次（`evenSpan`），
seed / 按钮 / 按钮可用态三处共用。

---

## 11. 现有 SAMPLE 页能做什么 + 与 zone 的分工（2026-10-11 实测补入）

### 11.1 现有编辑器精确能力（不是"大概能剪"，是逐项实测）

| 能力 | 抓手 | 落点 |
|---|---|---|
| 入点裁剪 | `Grip::trimIn` | `Edit::in` |
| 出点裁剪 | `Grip::trimOut` | `Edit::out` |
| 淡入 / 淡出 | `Grip::fadeIn` / `fadeOut` | `Edit::fade_in` / `fade_out` |
| 电平 | `Grip::level` | `Edit::level_db`（`kDbPerPixel = 0.25`） |
| 复位 | `Grip::reset` | `resetEdit()`（`Visualisers.h:4312-4316`） |
| 导出（拖拽） | `Grip::exportDrag` | `startExportDrag()`（`:4407-4452`） |

全部 8 个枚举值在 `Visualisers.h:4118`；命中判定 `gripAt()` 在 `:4195-4220`。
⇒ **7 个手势 + 波形 + 轴，一行都不用改。**

### 11.2 决定性事实：`Edit` 有两条出口，**都不是音频**

1. **进预设**：`editToEngine()` → `Sample::setEdit()` → `stateToJson` / `jsonToState`
   （`sample_source.cpp:329-337` / `:351-364`）
2. **只出声**：`startExportDrag()` → `bakeToFile` → `performExternalDragDropOfFiles`
   —— 代码注释原话是"拖回合成器就变成加载的采样"

`process()` **一次都没读过 `edit_`**。这就是 §3.7 要处理的事。

### 11.3 分工：两层，**不合并、不替换**

| 层 | 管什么 | 轴 | 状态 |
|---|---|---|---|
| `SampleZoneOverlay`（新增） | **哪个键弹哪个采样** + Root | **键位轴（横向）** | 新增 |
| 现有 `SampleView` | **这个采样怎么剪**（trim/fade/level） | **时域轴（纵向）** | **保留，一行不砍** |

⇒ 两轴正交，**交汇点 = 一个 zone = 文件 + 一份 `Edit` + 一个 `Root`**。
UI 上 `SampleView` 升级为"当前选中 zone 的编辑器"；name bar（`kBarHeight`）挤进一个 zone 指示
+ `ZONE MAP` 按钮 ⇒ **零新增高度、零布局改动**。

> 为什么必须新增一层而不是改 `SampleView`：`SampleView` 天然是"跟着一个文件走"的控件
> （`pcmPath_` / `pcm_` / `edit_` 三件套，`Visualisers.h:4836-4855`）——它是**时域**控件，
> 让它在横向上表达键区只会把它变成两个控件塞进一个 box。

---

## 12. 本轮已定（2026-10-11）

| # | 决定 | 影响 |
|---|---|---|
| ① | **`Edit` 必须 per-zone** | 改 §2.5、§3.3；`Sample::edit_` 单份 → `Zone::edit` |
| ② | **Edit 进音频选 C**：只接 `trim` + `level`；`fade`/`curve` 留导出 | 新增 §3.7；M1 工作量增加，但**与 M1 同批**（`audio_length` 本来就有 10 处要从标量改 per-lane，分两次做等于改两遍） |
| ③ | **落点走 A** | 引擎改动落 `D:/vital` + 同步 `patches/vital-errasynth.patch`（带 `// OpenSynth fork patch` 标记）；UI 改动全部落 `opensynth/Source/ui/`，**不进补丁** |
| ④ | **`out` 之后选 B+**：**裁过**的 zone 越过 `out` 后约 5 ms 淡出到恰好静音；**没裁过**的一行不动 | 新增 §3.13；`Zone::play_trimmed` + `SampleSource::end_fade_` + 内循环一次乘。**A1 重跑仍逐字节全等** |

### 12.1 补记（2026-10-15）：五件事一次拍完

| # | 决定 | 落地 |
|---|---|---|
| 1 | **zone 表进预设 → 容器选 C「混合」** | 单 zone 仍内嵌 PCM（**现状零变化**），多 zone 才落文件夹。**实施归 M3**，本轮未开工；兼容性硬约束见 §13 第 7 条 |
| 2 | **`round(bent_midi)` 查表 → 加 `kNote` 输入** | ✅ **已完成**（见 §3.19） | 引擎侧接线六处 + 查表点：`sample_source.h` 输入枚举（**插在 `kNoteCount` 之后、`kNumInputs` 之前，已有索引一个都不动**）、`sample_module.h/.cpp`、`producers_module.h/.cpp`、`synth_voice_handler.cpp:153`。补丁已重生成并通过 `setup-vital.sh --check`；`zone_test` 76/76；**A1 双构建 34 case / 1,114,112 样本逐字节全等**；三件套 3/3 |
| 3 | **`tools/` 下按名杀进程** | ✅ 已提交 `f1d8c52`（8 文件 / 9 处），见 §13 第 10 条 |
| 4 | **overlay「点空白处关闭」** | ❌ **不做**，见 §13 第 9 条 |
| 5 | **§10 四条** | ①不做 ②解耦+auto-map ✅已实做（提交 `ad64f78`）③接受并同批修掉 ④`_zone_refs_check.py` ✅已提交 `a863a0f` |

**本轮实测数字（2026-10-15，不是历史值）**：`tools/zone_test.{cpp,ps1}` = **76 passed / 0 failed**（§13 第 2 条里的 57 是 M2a 时的数，此后别的线补了 A14 / A15 两套，本轮又加了 A16 四条）。auto-map 的探针 `tools/_zt_out/_automap_probe.py` **6 项 × 3 连跑全绿且逐次一致**，按钮几何 `automap=(1012, 276, 44, 20)`；zone 条拖动探针 **7 项 × 3 连跑全绿**。**A1 双构建差分**（§3.19）：34 case / 1,114,112 样本两侧 SHA-256 相同。

**一条方法论教训（本轮踩到，记下来）**：探针里"按下被答以沉默"和"按下的确给出了某个结论"**必须区分**。`_stripdrag_probe.py` 的第 6 项断言是 `g != "high"`，而 `g is None` 也满足它 ⇒ **一个从没问到问题的 run 会冒充成"问过了且答对了"**（实测 6 跑里有 1 跑就是这样被吞掉一次按下）。现已在第 6/7 两项都加了第 1 项早就有的"沉默就再试一次，两次都沉默即失败"的护栏。又及：`overlay_lines(path, "automap")` 是**前缀匹配**，会把 `automap-refused` 一起数进去 —— 本仓库第 N 次"前缀当相等"。

---

## 13. 欠账

| # | 欠什么 | 状态 | 怎么还 |
|---|---|---|---|
| 1 | ~~A1 的位对位差分~~ | ✅ **已完成（2026-10-11）** | `tools/zone_dump.{cpp,ps1}` + `tools/zone_compare.ps1`。旧版侧由 `git show 8fb8457^:patches/vital-errasynth.patch` 打进 `..\vital-src` 快照得到（落 `_zt_scratch\old-engine`）；两侧各自内嵌自己的 `sample_source.cpp`，链接 `C:\osb` **同一批**库。**34 case / 1,114,112 样本 / 4,456,448 字节逐字节相同**，SHA-256 两侧一致，另做两道阴性对照。数字、ABI 论证与跑法见 §3.12 |
| 2 | ~~A2/A3/A4/A5/A7/A9/A10/A11/A12 的行为验证~~ | ✅ **已完成（2026-10-11）** | `tools/zone_test.{cpp,ps1}`，**32 项全绿**（原 23 项 + A12 的 9 项：`out` 之后的淡出），数字见 §3.11 / §3.13。不需要 M2 的 overlay：zone API 已在引擎里，直接驱动 `SampleSource` 即可 |
| 3 | ~~`out` 之后是保持还是静音~~ | ✅ **已定并实做（2026-10-11，erra 选 B+）** | 现在 loop 关时播放头钳在 `out` 并**直流保持**（继承自改动前"文件末尾"的行为）。若"裁剪"应意味着静音，改法是 loop 关且越过 `window_end` 时把 `raw_output` 写零。测试已把现状写成断言，改了会有回声（§3.11）。**现已按 B+ 落地并实测**：裁过的 zone 越过 `out` 后约 5 ms 淡出到恰好静音，没裁过的一行不动，A1 重跑仍逐字节全等（§3.13） |
| 4 | ~~**钳位的界面提示**（G6 后半）~~ | ✅ **已修（2026-10-27）** | 不再是"静默截断"：入口直接**拒绝**并把理由送回状态栏（`kMaxZoneSamples` + `refuse()`，`PluginProcessor.cpp:3444-3450`），REC 的 TO SAMPLE 走同一道闸（`RecordingPage.h:547-551`）⇒ caption 里那条"已截断到 40s"不必再写，因为没有东西被截断 |
| 5 | ~~**M1 已知限制**：`round(bent_midi)` 查表~~ | ✅ **已实做（2026-10-15）**，见 **§3.19** | 加 `kNote` 输入：枚举插在 `kNoteCount` 之后（已有索引不动）、`SampleModule` / `ProducersModule` 两处同名槽、`SynthVoiceHandler::createProducers()` 接 `note()`、`sample_source.cpp` 查表改用 `input(kNote)`。**关键区分**：`bent_midi_` 是 portamento/bend 的**结果**，`note()` 是 portamento 的**目标**（`synth_voice_handler.cpp:246-247` 分别 plug 成 `kSource` / `kTarget`）⇒ zone 选择跟**按下的键**，变调跟 bend。`zone_test` 加了 A16「滑音穿过边界不换 zone」并做了**负对照**（改回旧查表 ⇒ 该条红、其余 74 项全绿）；补丁已重生成、**A1 双构建逐字节全等（34 case / 1,114,112 样本）** |
| 6 | ~~`scripts/_zone_refs_check.py`（§4.5）~~ | ✅ **已落地并提交** `a863a0f`（§10 之④） | 三层检查：1/2 档（文件解析 + 行数 + `a<=b`）硬失败；3 档（"引用左边最近一个标识符形状的反引号片段"里的词，问被引那几行有没有）默认只报 SUSPECT，`--strict` 才失败。实测 1/2 档 **44 过 / 0 不过**，21 条可疑抽查**全为真漂移**。两个错误转弯的做法与代价见 §4.5 |
| 7 | **zone 表进预设**（整表序列化） | ✅ **已做完 2026-10-28**（§3.21） | 原欠账：`stateToJson` / `jsonToState` 只写读**选中 zone 一个**，多 zone 存不进预设。现在：`stateToJson` 写 `name` + 顶层镜像（**row 0**）+ `zones` 数组（**仅当 >1 行**）；`jsonToState` 见 `zones` 走 `loadZoneTable()`，见不到就逐点读回老字段（**兼容性硬约束已满足，单 zone 形状与 M2 之前逐字节相同**）。容器按数：`zoneCount() >= 2` → `<名>_samples/`，保存前一次显式确认。**改动落在 `D:/vital`，补丁已重生** |
| 8 | ~~**REC 页的 `Z` 死按钮**（M2b 回归）~~ | ✅ **已修（2026-10-11，erra 选 A）** | 根因：`bar_.setZonesVisible(true)` 写在 `SampleView` 的**构造函数**里，而 `SampleView` 被多处复用（`RecordingPage.h:115` 也造一个，但全篇不给 `onZones` 赋值 ⇒ `Z` 画出却点了无事）。**方案 A 已落地**：opt-in 从 ctor 移到宿主 —— `SampleView` 加 `setZonesButtonVisible(bool)`（默认关），SAMPLE 页显式打开 ⇒ REC 与 `ModuleTrain` 那条失效列自然无 Z。见 §3.17(b) |
| 9 | **overlay「点空白处关闭」** | ❌ **不做**（2026-10-15 erra 拍板选 C） | M2b 的 overlay 是准模态（铺满 `body_`、点带外 `mouseDown` 直接 `return`）。§3.16 加了 `×` 后退出已有两条路（ESC / ×），第三条不值一行改动 |
| 10 | ~~**`tools/` 下按名杀进程**~~ | ✅ **已修并提交** `f1d8c52` | 8 个文件 / **9 处**（`verify_import_report.py` 是唯一有两处的），全部改成 `erra_procs.kill_instances_of(EXE)`（按路径，读不到 Path 的一律放过 = 宁可少杀不可错杀）。四个文件随之不再需要 `import subprocess`。**反向对照**已做：同一时刻用 `taskkill /IM` 扫一次，装机点金丝雀**确实死** ⇒ 那五条 PASS 不是哑的。见 §3.17(a) |
| 11 | ~~**M2c 剩余两件**：右键 `Split / Delete`、>16 zone 的长表~~ | ✅ **已完成（2026-10-28）**，见 §3.20 | 引擎加 `Sample::splitZone`（右半共享左半的 PCM，零拷贝，拒绝而非钳位）；UI 加右键菜单 + 表格滚动 thumb + seed 上限 8→32。**>16 的落点与 §4.4 决策 3 不同**：compact 下没有键区图（`mapH()` 恒 0），长表由表格自己承接 |

**M1 状态：已完成（2026-10-11）；行为验证、零回归、`out` 语义均已完成（同日）。** 落地内容 = 引擎 zone 管道 + 每 zone 一份 Edit + 方案 C 运行期播放窗（trim / level / `out` 后淡出进音频，§3.13）+ G6 钳位修复；构建、三件套、补丁校验全绿；A2/A3/A4/A5/A7/A9/A10/A11/A12 由 `tools/zone_test` 实测通过（**32 项全绿**，§3.11 / §3.13）；**A1 由 `tools/zone_dump` 双构建逐字节差分通过 —— 34 case / 1,114,112 样本全等（§3.12；B+ 与 M2a 落地后各重跑一次仍全等）**。

**M2a（zone 表读写口）状态：已完成（2026-10-11）。** 补齐 `setZoneEdit` / `getBankVersion` / `zoneSampleLength` / `zoneSampleRate` 四个引擎口 + UI 侧 `ZoneTable` 快照与 `zonesFromEngine` 翻译层 + `SampleView` 的 `zoneTable()` / `selectZone()` / `[i/n]` 名条；`tools/zone_test` 加 A13（25 项）后 **57 项全绿**；本轮三件套与 A1 亦全绿。分项见 §3.14。**⚠ 记住 §13 第 7 条：M2 只编辑内存表，落盘在 M3。**

**M2b（zone 地图 overlay）状态：已完成（2026-10-11）。** `Source/ui/SampleZoneOverlay.h`（header-only、**无 GL**、**不进补丁**）+ bar 第四个按钮 `Z` + `ERRA_SYNTH_ZONE_EDIT=<n>` 可脚本化入口；三段式（表 / 键区图 / 根音键）；拖动只改本地快照、`mouseUp` 才写引擎，timer 在拖动中站开；`tools/zone_test` 复跑 **57 项全绿**（**本轮未动任何引擎文件**，补丁不重生成），截图与 probe 数字见 §3.15。**仍未做**（→ M2c）：数值输入框、auto-map、右键 `Split/Delete` 菜单、>16 zone 列表视图、拖文件到行。

**M2b 补丁（关闭按钮）状态：已完成（2026-10-11）。** 标题带补上 `×`（最右一槽，`+`/`−` 各左移一槽）+ 居中提示改 `ESC / x closes`；`mouseDown` 里先判 `closeRect() → onClose()`。**只改 `Source/ui/SampleZoneOverlay.h` 一个文件（+21 −5）**，引擎零改动 ⇒ 补丁不重生成；`onClose` 本就是 `callAsync` 异步，从 `mouseDown` 调用安全。冲突面逐条见 §3.16。~~REC 页的 `Z` 死按钮仍未修~~ → **已于 §3.17(b) 按方案 A 修掉**。

**清场链路（按路径）+ REC 的 `Z` 状态：已完成（2026-10-11）。** 见 §3.17。(a) `build-line.ps1` / `_acceptance.py` / `_fxp_save_test.py` 三处「按名杀」改成按**路径**杀，新增共享助手 `tools/erra_procs.py`；(b) `SampleView` 的 `Z` opt-in 从构造函数移到宿主，REC 页不再有死按钮。引擎零改动。

**overlay 的视觉语言对齐状态：已完成（2026-10-11）。** 见 §3.18。**只改 `Source/ui/SampleZoneOverlay.h` 一个文件（+167 −50）**：面板化（`paintPlate` / `paintPanel`，照 `ParamPanel` 的两条分支）、圆形按钮、表格圆角选中行 + accent 轨、键区图 `neu::inset` 井 + 淡底描边块、键盘改用 `kKeyWhite / kKeyBlack / kKeyLabel`。**几何 / 交互 / 引擎零改动** ⇒ 补丁不重生成、`zone_test` 57/57 不受影响。**⚠ 仓库当前没有可切换的深色皮肤**（`ERRA_SYNTH_SKIN=NeuLight` 实测未生效），深色正确性由「0 处硬编码色」结构性保证。

---

**M2c 收尾状态：已完成（2026-10-28）。** 见 §3.20。引擎新增 `Sample::splitZone(index, key)`
（右半与左半**共享同一份 PCM**，`Bank::data` 是 `shared_ptr` 的 vector ⇒ 零拷贝；拒绝而不是
钳位）；UI 加右键 `Split at <key>` / `Delete zone`（表格行用 root 当切点、键区图用指针下的键，
可用态与引擎的拒绝条件同一组判断）、表格右边缘的 3px 滚动 thumb、`ERRA_SYNTH_ZONE_EDIT` 的
seed 上限 8 → 32。**`§4.4 决策 3`（>16 切列表视图）的实现结论与原文不同**：compact 下
`mapH()` 恒为 0（全仓唯一调用是 `setCompact(true)`），这张表从来没有键区图 ⇒ 长表的诉求由
「表格 + 滚动」承接。补丁已重生（`setup-vital.sh --check` 64 文件干净）；`zone_test`
**88 项全绿**（A17 12 条）、`zone_reload_test` 7/7。

*本文件由 opensynth fork 侧提案，未改动 `SAMPLER_PLAN.md`。行号核对日期 2026-10-11；**M1 已于当日实做完成**，记录见 §3.10；行为与零回归验证见 §3.11 / §3.12；`out` 之后的语义（B+ 淡出）见 §3.13；**M2a 的 zone 表读写口见 §3.14；M2b 的 zone 地图见 §3.15，其关闭按钮补丁见 §3.16；按路径清场与 REC 的 `Z` 收口见 §3.17；overlay 的视觉语言对齐见 §3.18；**`kNote` 输入（滑音穿界不换采样）见 §3.19；M2c 的 Split / 长表见 §3.20**。**§10 的四个待拍板项、§13 的第 5/7/9/10 条已于 2026-10-15 全部拍板，回执见 §12.1；其中 §13 第 7 条（M3 容器）选 C，尚未开工。***

*本文件里所有 `文件:行` 引用可用 `scripts/_zone_refs_check.py` 自查（§4.5）：`python scripts/_zone_refs_check.py`。2026-10-15 实测 —— 1/2 档 **62 条全过 / 0 不过**，3 档 25 条可疑（**逐条看过，全是启发式的假报警**或上游别处早就有的漂移）。**§3.19 落地时它自己抓到了 5 条被本轮改动顶漂的引用**（`sample_source.cpp:915→927`、`:735-736→747-748`、`:719→731`，`synth_voice_handler.cpp:239-240→246-247`、`:256-261→263-268`，以及 `producers_module.cpp:60→64` / `:125→129`），已逐条按内容核实后改正 —— 这就是 §4.5 那把尺子的第一次实战。另一条线此刻在同一工作区里改 `Source/ui/ErraSynthEditor.{h,cpp}`、`FxPedals.h`、`ModDrag.h`，所以那些行号仍在变，别按文档里的号去改。`D:/vital` 不是 git 仓库，**逐条归因做不到**）。*
