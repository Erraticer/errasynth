// ============================================================================
// user_module_host.h — S1：单个用户模块的宿主
//
// 职责：把一个 Faust 产出的 .wasm（+ 元数据 JSON）变成一个可被音频线程调用的
//       效果器节点。**不依赖 vital** —— 这样可以完全在 POC 里验证，S3 才用一层
//       薄适配（SynthModule 子类）把它插进音频链。
//
// ---------------------------------------------------------------------------
// 已验证并固化的三条硬机制（详见 WS_E_挂载点代码级验证_20260930.md §2）
//   ① `$dsp = 0`：Faust wasm 不导出 new/malloc，DSP 对象常驻线性内存 [0, json.size)
//   ② 宿主自划缓冲：json.size 之后由宿主规划「指针数组 + 样本缓冲」
//   ③ `compute($dsp, n, $in, $out)` 的 $in/$out 是**指向指针数组的指针**
//
// 另外两条产品化必须处理的：
//   ④ 参数 index = DSP 结构体**内存字节偏移**（JSON item.index），不是 UI 声明顺序
//   ⑤ Faust wasm 会把部分数学函数留给宿主实现（env._tanhf 等）→ 必须挂 linker
//      白名单（libm_shim.h），且**加载前预检**，不能等实例化失败
// ---------------------------------------------------------------------------
//
// 线程模型（与 vital 的约定一致）：
//   · loadFromFile / prepare / unprepare   → 非音频线程
//   · setParameter / setTargetGain         → 任意线程（只写原子）
//   · process / reset                      → 仅音频线程
//   · 参数值在 process 的**块边界**统一下发到 DSP（避免中途改值造成撕裂/爆音）
// ============================================================================

#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "wasmtime.h"

namespace errasynth {

// Faust JSON `ui` 里的一个**可调**参数（hslider / vslider / nentry / checkbox）
struct UserParamInfo {
  std::string address;      // "/user_fx/drive" —— 稳定标识，存档/调制都该用它
  std::string label;        // "drive"       —— UI 显示
  std::string shortname;
  std::string varname;      // "fHslider2"   —— Faust 生成的 C 标识符
  int32_t     index = -1;   // ★ DSP 结构体内存字节偏移 = JSON item.index
  float       init  = 0.f;
  float       min   = 0.f;
  float       max   = 1.f;
  float       step  = 0.01f;
  bool        is_bool = false;   // checkbox
  bool        is_int  = false;   // checkbox / step==1 的 nentry

  // UI 归一化（0..1）↔ DSP 真实值互转
  float toNormalized(float v) const {
    const float span = max - min;
    return (span > 1e-12f) ? (v - min) / span : 0.f;
  }
  float constrained(float v) const {
    if (is_bool) v = (v >= 0.5f) ? 1.f : 0.f;
    if (is_int) v = std::round(v);
    if (v < min) v = min;
    if (v > max) v = max;
    return v;
  }
  float fromNormalized(float t) const {
    float v = min + t * (max - min);
    if (v < min) v = min;
    if (v > max) v = max;
    return v;
  }
};

// bargraph —— 只读表头。★ 它**不占调制槽**：meters_ 与 params_ 是两张表，
// 引擎的 64 个 user_mod_*_param_* 只认 params_。所以一个模块可以有任意多个
// 表头，而不挤掉那 8 个可调参数 —— 这是作者做可视化最便宜的通道。
struct UserMeterInfo {
  std::string address;
  std::string label;
  std::string shortname;
  int32_t     index = -1;
  float       min = 0.f;
  float       max = 1.f;
  std::string unit;        // Faust `[unit:dB]` 之类；空 = 无单位
  bool        is_vertical = false;   // vbargraph
};

struct UserModuleInfo {
  std::string name;
  std::string compile_options;
  int32_t     dsp_size    = 0;    // JSON `size` —— DSP 状态区字节数，布局的起点
  int32_t     dsp_inputs  = 0;
  int32_t     dsp_outputs = 0;

  // 运行期
  double sample_rate = 0.0;       // 实际喂给 Faust init() 的采样率（含 oversample）
  int    channels    = 0;         // 宿主侧通道数
  int    oversample  = 1;
  int    instances   = 0;         // 造了几个 wasm 实例（1 或 channels）
  size_t wasm_bytes  = 0;
  bool factoryTape = false;
  size_t memory_bytes = 0;        // 首个实例的线性内存大小
};

class UserModuleHost {
 public:
  static constexpr int kMaxChannels = 8;

  UserModuleHost();
  ~UserModuleHost();

  UserModuleHost(const UserModuleHost&) = delete;
  UserModuleHost& operator=(const UserModuleHost&) = delete;

  // ======================= 非音频线程 =======================

  // 加载模块。json_meta 必须是 Faust 随 .wasm 一起产出的元数据 JSON —— 缺了它
  // 就不知道 DSP 状态区多大，无法安全布局（fail loud，不猜）。
  // Immutable source for isolated renders, even if the installed files change.
  // Fetch on the message thread while the host is owned by the rack.
  struct Program { std::vector<uint8_t> wasm; std::string metadata; };
  std::shared_ptr<const Program> program() const { return program_; }
  // Read only on the processing thread of a private offline instance.
  bool processingFailed() const { return processing_failed_; }
  bool loadFromBytes(const uint8_t* wasm, size_t size, const std::string& json_meta);
  bool loadFromFile(const std::string& wasm_path, const std::string& json_path);

  // sample_rate 为实际处理采样率（已含过采样），oversample 只用于记录倍率。
  // 布局线性内存 + init(sample_rate) + 预热 + 清状态
  bool prepare(double sample_rate, int max_block_size, int channels, int oversample = 1);
  void unprepare();

  bool isLoaded() const { return module_ != nullptr; }
  bool isPrepared() const { return prepared_; }

  // ======================= 参数 =======================

  int numParameters() const { return static_cast<int>(params_.size()); }
  const UserParamInfo& parameterInfo(int i) const { return params_[i]; }
  const std::vector<UserParamInfo>& parameters() const { return params_; }
  const std::vector<UserMeterInfo>& meters() const { return meters_; }

  // 表头读数（0..1 already mapped through min/max）。Only the audio thread
  // writes these - the wasm instance belongs to it - so the UI reads a copy.
  // A meter with no reading yet (nothing has played) is 0, not NaN.
  float meterValue(int i) const {
    if (!meter_values_ || i < 0 || i >= static_cast<int>(meters_.size())) return 0.f;
    const float v = meter_values_[i].load(std::memory_order_relaxed);
    const auto& m = meters_[static_cast<size_t>(i)];
    const float span = m.max - m.min;
    if (span <= 1e-12f) return 0.f;
    const float t = (v - m.min) / span;
    return t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
  }
  // Same reading in the module's own units, for the number beside the bar.
  float meterReadout(int i) const {
    if (!meter_values_ || i < 0 || i >= static_cast<int>(meters_.size())) return 0.f;
    return meter_values_[i].load(std::memory_order_relaxed);
  }
  int findMeter(const std::string& address_or_label) const;

  // ★★ 2026-11-21：让表头**每块都更新**（默认是每 kMeterBlockStride 块）。
  //
  //   节流是给"看个大概"的电平表用的：8 块 ≈ 43 ms，人眼看着没问题。但
  //   duck 卡片的波形是**按相位**摆的 —— 拿滞后 43 ms 的相位去摆刚采到的
  //   波形，整块图会被转过一个角度（1/16 @ 120 BPM 下一个周期才 125 ms）。
  //   用户看到的"随节奏走但对不上曲线"就是这个。
  //
  //   代价是每块多一次跨 wasm 的读数调用，所以只有**被点名的**模块付这笔钱
  //   （duck 的 VizBlock 解析到相位表头时会调一次）。任意线程可调：只写一个
  //   原子，音频线程在块边界读。
  void setMeterUnthrottled(bool on) {
    meter_stride_.store(on ? 1 : kMeterBlockStride, std::memory_order_relaxed);
  }

  // 按 address（"/user_fx/drive"）或 label（"drive"）或 varname 找参数序号；找不到 -1
  int findParameter(const std::string& address_or_label) const;

  // 写：只存原子值，process 的块边界才下发到 DSP（RT 安全，任意线程可调）
  void setParameter(int i, float value);
  bool  setParameterByName(const std::string& name, float value);
  void  setParameterNormalized(int i, float t) {
    if (i >= 0 && i < numParameters()) storeParameter(i, params_[i].fromNormalized(t), true);
  }
  struct PendingParameter {
    float value;
    uint32_t from_slot;
  };
  static_assert(std::atomic<PendingParameter>::is_always_lock_free,
                "Audio-thread parameter updates must stay lock-free");
  PendingParameter pendingParameter(int i) const {
    if (!param_values_ || i < 0 || i >= numParameters()) return {};
    return param_values_[i].load(std::memory_order_relaxed);
  }

  // 读：返回**已下发**的值（音频线程视角），不适合做 UI 回显；UI 回显用 pendingValue
  float parameterValue(int i) const {
    return (i >= 0 && i < static_cast<int>(param_applied_.size())) ? param_applied_[i] : 0.f;
  }
  // 读：最近一次写入的期望值（UI 回显用）
  float pendingValue(int i) const {
    return pendingParameter(i).value;
  }
  float pendingValueByName(const std::string& name) const {
    const int i = findParameter(name); return (i >= 0) ? pendingValue(i) : 0.f;
  }

  // ★ 宿主注入的"传送带"值：DAW 的速度（BPM）。
  //
  //   为什么是**参数**而不是一个新接口：Faust 的 wasm 模块只有三个口子 ——
  //   音频输入、参数、表头。宿主要往 DSP 里塞任何运行时数值，唯一通路就是
  //   setParamValue()，也就是"某个参数"（01_duck_design.md §3.1）。
  //   Vital 自己也是这么做的：宿主把 BPM 写进全局控制量 `beats_per_minute`，
  //   所有 tempo 同步的 LFO / delay 都读它（synth_parameters.cpp:61）。
  //   模块这边没有"全局控制量"这种共享命名空间，所以每个模块自带一个同名参数。
  //
  //   模块没有 tempo 参数时（tempo_param_ < 0）什么也不做 —— 这条通路对所有
  //   模块可选，不是 duck_shape 专属。
  //
  //   ★ 别给这个参数挂调制：它每块被重写，调制和手拖都会被覆盖。
  //   ★ 只写原子，真正下发在模块自己的块边界（与 setParameter 同一条路）。
  void setHostTempo(float bpm) {
    if (tempo_param_ >= 0) setParameter(tempo_param_, bpm);
  }
  // 该模块是否有 tempo 参数（-1 = 没有）。UI 用它决定要不要把这条参数藏起来。
  int hostTempoParameter() const { return tempo_param_; }

  // ======================= 音频线程 =======================

  // 就地处理：in/out 是 num_channels 条 planar 缓冲。
  // out 允许与 in 相同（内部先整块读进 wasm 内存，再写 out）。
  void process(const float* const* in, float* const* out, int num_samples);

  // 只清 DSP 状态（instanceClear），不动内存布局
  void reset();

  // ======================= 输入快照（给 UI 做显示，不参与处理）=========

  // Keep the legacy mono view independent of the on-demand stereo history.
  // UI callers must hold a live rack host for the duration of this call.
  // Planes are input L/R then output L/R, oldest sample first. A new cursor
  // identifies a fresh window. Zero samples means no new coherent data.
  int readModuleAudio(float* const planes[4], int capacity,
                      uint64_t& cursor, double& rate) const;

  static constexpr int kScopeSize = 1024;

  // UI 线程：把最近 max_samples 个单声道输入样本拷进 dest，返回实际拷贝数。
  int readScope(float* dest, int max_samples) const;

  // 每写一块就 +1。UI 用它判断"有没有新数据"，避免每次重绘都白算一遍谱。
  uint32_t scopeGeneration() const { return scope_gen_.load(std::memory_order_acquire); }

  // ======================= 淡入淡出（增删不爆音）=======================

  void  setTargetGain(float g);
  void  setRampSeconds(double seconds);
  // 直接把当前增益按到某个值（仅在模块尚未被音频线程处理时安全）
  void  snapGain(float g);
  float targetGain() const { return target_gain_.load(std::memory_order_relaxed); }
  float currentGain() const { return current_gain_; }
  // 已完全静音且目标也是静音 → 机架可以把它从链里摘掉
  bool  isSilent() const {
    return current_gain_ <= 0.f && target_gain_.load(std::memory_order_relaxed) <= 0.f;
  }

  // ======================= 机架协作 =======================

  int  id() const { return id_; }
  void setId(int v) { id_ = v; }

  //  The parameter slot this module owns: 0..7, i.e. the k in the engine's
  //  user_mod_<k>_param_<n> names.  Assigned once by WasmModuleChain::addModule
  //  and never changed for the life of the module - NOT the chain position.
  //
  //  Why it exists: the 64 slot parameters in vital's table are the only way a
  //  DAW automation lane or a modulator can reach a user module, and those names
  //  cannot carry a module's identity (the table is static, the module is a file
  //  the user can swap at any time).  Binding a slot to a position instead meant
  //  a lane written at position 1 followed the position, not the module, so
  //  dragging two cards past each other handed one module's automation to the
  //  other.  A slot that travels with the module makes reordering a change of
  //  processing order only, which is what it looks like on screen.
  //
  //  Plain int, not atomic: written by the message thread in addModule before
  //  the module is handed to the audio thread through the command queue, and the
  //  queue's release/acquire pair is what publishes it.  Same footing as id_.
  int  slot() const { return slot_; }
  void setSlot(int v) { slot_ = v; }

  void requestRemove() { remove_requested_.store(true, std::memory_order_release); setTargetGain(0.f); }
  bool isRemoveRequested() const { return remove_requested_.load(std::memory_order_acquire); }

  void markDetached(uint64_t block) {
    detached_at_block_.store(block, std::memory_order_relaxed);
    detached_.store(true, std::memory_order_release);
  }
  bool     isDetached() const { return detached_.load(std::memory_order_acquire); }
  uint64_t detachedAtBlock() const { return detached_at_block_.load(std::memory_order_relaxed); }

  // ======================= 诊断 =======================

  const UserModuleInfo& info() const { return info_; }
  const std::string& lastError() const { return error_; }
  const std::vector<std::string>& warnings() const { return warnings_; }
  std::string describe() const;

  // 来源路径：loadFromFile 成功时记下。
  //
  // 存档写的是**它**，不是 wasm 字节 —— 工程因此不膨胀，也不必随工程再分发
  // 一份可执行内容。代价是文件可能不在（换机器、用户挪走），加载端必须能
  // 跳过缺失项而不是拒绝打开工程（见 PluginProcessor::userModulesFromJson）。
  const std::string& sourcePath() const { return source_path_; }
  void setSourcePath(std::string path) { source_path_ = std::move(path); }

 private:
  struct Channel;

  bool parseMetadata(const std::string& json_meta);
  // 加载前预检 import 段：把**所有**不合格符号一次性列出来（原则 3）
  bool preflightImports(std::string* error) const;
  bool buildChannels(std::string* error);
  void destroyChannels();
  void pushParameterToDsp(int ch_index, int param, float value);
  bool readParamFromDsp(Channel& c, int dsp_index, float* out) const;
  void updateMeterCache();
  void applyParameterChanges();
  void preheat(int times);

  // ---- 元数据 ----
  UserModuleInfo             info_;
  std::vector<UserParamInfo> params_;
  std::vector<UserMeterInfo> meters_;

  // 宿主每块写入的那条参数（"tempo"），load 时解析一次；-1 = 本模块没有。
  int tempo_param_ = -1;

  // ---- wasm ----
  std::shared_ptr<const Program> program_;
  bool processing_failed_ = false;
  wasmtime_module_t*           module_ = nullptr;
  wasmtime_linker_t*           linker_ = nullptr;
  std::vector<std::unique_ptr<Channel>> channels_;

  int    max_block_size_ = 128;
  bool   prepared_ = false;
  double sample_rate_ = 48000.0;
  int    oversample_amount_ = 1;
  int    num_channels_ = 0;

  // ---- 参数当前值（GUI 写 / 音频读）----
  // 用堆数组而不是 vector：std::atomic 既不可拷贝也不可移动，
  // vector<atomic<T>> 的 resize/赋值在 MSVC 上过不了编译。
  // Only slot writes may carry modulation. Direct edits and initial module
  // defaults remain authoritative until the rack takes control.
  std::unique_ptr<std::atomic<PendingParameter>[]> param_values_;
  void storeParameter(int i, float value, bool from_slot);
  std::vector<float>                    param_applied_;   // 仅音频线程访问

  // ---- 表头读数（音频写 / GUI 读）----
  // ★ 为什么必须由音频线程读：`getParamValue` 动的是 wasm 实例的内部状态，
  //   而实例归音频线程独占。UI 线程直接调就是与 compute() 抢同一个 store。
  //   所以音频线程在 compute 之后顺手抄一份到原子数组，GUI 只读这份副本。
  // ★ 为什么节流：一次 getParamValue 是一次 wasmtime_func_call。表头再多也
  //   不必每块都读 —— UI 只有 12 Hz，块率在 96k/256 下是 375 Hz。
  std::unique_ptr<std::atomic<float>[]> meter_values_;
  static constexpr int kMeterBlockStride = 8;   // ~47 Hz @ 96k/256
  int meter_blocks_ = kMeterBlockStride;        // 初值 = 立刻读第一块
  //  节流步长。默认 8 块，setMeterUnthrottled(true) 之后是 1（见上面那段）。
  std::atomic<int> meter_stride_{kMeterBlockStride};
  std::vector<float>                    gain_curve_;      // 仅音频线程访问
  std::vector<int>                      changed_;         // 仅音频线程访问（已 reserve）
  std::vector<const float*>             wet_ptrs_;        // 宿主通道 → 湿信号缓冲

  // ---- 输入快照（音频写 / GUI 读）----
  struct ScopeState;
  std::unique_ptr<ScopeState> scope_;
  std::atomic<uint64_t> reserved_{0}, published_{0};
  void clearHistory(double rate);
  std::atomic<uint32_t> scope_write_{0};             // 写指针（release 发布）
  std::atomic<uint32_t> scope_gen_{0};               // 已写入的块数

  // ---- 增益斜坡 ----
  std::atomic<float> target_gain_{1.f};
  float current_gain_ = 1.f;
  int   ramp_samples_ = 512;
  float ramp_step_ = 1.f / 512.f;

  // ---- 机架协作 ----
  std::atomic<bool>     remove_requested_{false};
  std::atomic<bool>     detached_{false};
  std::atomic<uint64_t> detached_at_block_{0};
  int                   id_ = -1;
  int                   slot_ = -1;   // 见 slot()：参数槽位，与链上位置无关

  std::string              error_;
  std::vector<std::string> warnings_;
  std::string              source_path_;   // 见 sourcePath()
};

}  // namespace errasynth
