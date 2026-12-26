// ============================================================================
//  wasm_module_chain.h — the host side of the user module runtime.
//
//  vital::UserModuleRack (D:/vital/src/synthesis/modules/user_module_rack.*) is
//  a wire in the audio graph and nothing more.  This is the DSP that hangs off
//  it: it implements vital::UserModuleChain, the only interface vital knows
//  about, and owns everything wasm — loading a module, sizing it for the rate
//  the engine is really running at, running a chain of them per block, and
//  adding or removing modules while audio is already flowing.
//
//  Why the split: vital never links a wasm runtime.  A stock vital build gets a
//  pass-through rack, and the engine remains buildable and testable on its own.
//  Only ErraSynth (this target) pulls in wasmtime.
//
//  ---------------------------------------------------------------------------
//  Threading contract — the same one the POC was accepted against, unchanged
//  (see WS_E_S1S2_验收报告_20260930.md, 20 checks):
//
//    message thread : loadFromFile / addModule / removeModule / collectGarbage
//                     / prepare   — these allocate and free.
//    any thread     : anything that only writes an atomic (setParameter).
//    audio thread   : process / reset — no allocation, no free, ever.
//
//  Structural changes reach the audio thread through a lock-free SPSC queue and
//  are applied at a block boundary; a module fades in and fades out over
//  ramp_seconds so plugging one in never clicks.  Actual destruction happens on
//  the message thread in collectGarbage(), once the audio thread has confirmed
//  it detached.
// ============================================================================

#pragma once

#include <atomic>
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "user_module_host.h"
#include "user_module_rack.h"   // vital::UserModuleChain — via VITAL_SRC include path

namespace errasynth {

class WasmModuleChain : public vital::UserModuleChain {
 public:
  static constexpr int kMaxModules = 8;
  // vital sums the voices into two channels and duplicates them across the two
  // stereo lane-pairs before this point, so the chain is stereo, not quad.
  static constexpr int kMaxChannels = vital::UserModuleChain::kMaxChannels;

  WasmModuleChain();
  ~WasmModuleChain() override;

  WasmModuleChain(const WasmModuleChain&) = delete;
  WasmModuleChain& operator=(const WasmModuleChain&) = delete;

  // ======================= vital::UserModuleChain =======================

  void prepare(double sample_rate, int max_block_size, int oversample_amount) override;
  void process(const float* const* audio_in, float* const* audio_out, int num_samples) override;
  void reset() override;

  // Audio thread; the rack calls this once per block with each parameter slot's
  // current value.  module_index is the SLOT the module owns (UserModuleHost::
  // slot()), not its position in the chain - see the note on slot() for why the
  // two had to come apart.  normalized_value is 0..1.
  //
  // A slot with nothing in it is a silent no-op, and that is normal rather than
  // an error: slots outlive the modules they are bound to (load_save.cpp drops a
  // modulation connection it cannot resolve, so the slots have to exist whether
  // or not anything is loaded), and a user's cable pointing at an empty slot is
  // a state, not a fault.
  //
  // Resolved through slot_hosts_, which the audio thread owns outright, rather
  // than by scanning active_: this is on the per-block path 64 times over.
  void setParameter(int module_index, int param_index, float normalized_value) override;

  // ======================= message thread =======================

  // Duration of the fade a module gets when it joins or leaves the chain.
  // 0 makes the change instantaneous — only useful for tests that need to prove
  // the click detector can actually detect a click.
  void setRampSeconds(double seconds) { ramp_seconds_ = seconds < 0.0 ? 0.0 : seconds; }
  double rampSeconds() const { return ramp_seconds_; }

  // Takes over a loaded module.  insert_index: 0 = front of chain, -1 = append.
  // Returns the module id (>= 0), or -1 with the reason in lastError().
  //
  // preferred_slot asks for a particular parameter slot, and is how a project
  // puts its modules back where their automation lanes expect them; -1 means
  // "lowest slot nobody is using". Missing project entries reserve their
  // automation slots. Only an explicit repair can claim a reserved slot,
  // and that repair must never silently fall back to another lane.
  enum class SlotPolicy { prefer, repair };
  int addModule(std::unique_ptr<UserModuleHost> host, int insert_index = -1,
                int preferred_slot = -1, SlotPolicy policy = SlotPolicy::prefer);
  void reserveMissingSlots(uint32_t slots);
  // Automation threads never inspect owned_. Keep the fact that a missing
  // parameter was written even after the rack has consumed its block update.
  void noteMissingWrite(int slot, int param) {
    if (slot < 0 || slot >= kMaxModules || param < 0 || param >= 8) return;
    if ((reserved_slots_.load(std::memory_order_acquire) & (uint32_t{1} << slot)) != 0)
      missing_writes_.fetch_or(uint64_t{1} << (8 * slot + param), std::memory_order_release);
  }
  uint32_t missingWrites(int slot) const {
    if (slot < 0 || slot >= kMaxModules) return 0;
    return (missing_writes_.load(std::memory_order_acquire) >> (8 * slot)) & 0xffu;
  }

  // Marks the module for removal and mutes it; the audio thread does the actual
  // detach once the fade has finished.
  bool removeModule(int id);

  // Moves a module to a new position in the chain.  new_index is clamped to the
  // range of slots that exist; a move to where it already is does nothing.
  //
  // Order is audible here and nowhere else: the modules are serial, so a rack
  // UI that only re-drew its cards would be lying about the signal.  The move
  // is applied at a block boundary like every other structural change, and it
  // costs no fade - a module keeps its own state and gain, it only starts seeing
  // a different input.
  bool moveModule(int id, int new_index);

  // Frees modules the audio thread has already detached.  Call periodically.
  // Returns how many were destroyed.
  int collectGarbage();

  // Message thread.  Snapshot of every loaded module as (id, pointer), including
  // ones still fading out.  The pointers stay valid until the next
  // collectGarbage() — and both are message-thread operations, so a caller that
  // re-snapshots after each collect never sees a stale one.
  std::vector<std::pair<int, UserModuleHost*>> modules() const;

  // Non-audio threads only. The visitor must not retain a host pointer or
  // re-enter chain methods. Collection and clear wait until traversal ends.
  template <typename Visit>
  void visitOwnedModules(Visit visit) const {
    std::lock_guard<std::mutex> lock(api_mutex_);
    for (const auto& module : owned_)
      visit(*module);
  }

  // Removes everything, synchronously — only safe once audio has stopped.
  void clear();

  // ======================= diagnostics =======================

  const std::string& lastError() const { return error_; }
  // Audio thread only. Aggregate every rack slice of one instrument block.
  void beginTailProbe(bool enabled) { probeTape_ = enabled; sawTape_ = false; }
  bool quietTapeInput() const { return probeTape_ && sawTape_; }

  bool prepared() const { return prepared_; }
  uint64_t blockCount() const { return block_count_.load(std::memory_order_relaxed); }
  int activeModuleCount() const { return active_count_.load(std::memory_order_acquire); }
  int ownedModuleCount() const;   // includes modules still fading out (takes the lock)
  int queueDepth() const {
    return static_cast<int>(q_head_.load(std::memory_order_acquire) -
                            q_tail_.load(std::memory_order_acquire));
  }
  std::vector<int> activeModuleIds() const;
  std::string describe() const;

  // ======================= 宿主速度（BPM）=======================
  //
  //  ★ 2026-11-16（用户："我在 daw 里应该是可以取到宿主的 tempo 的"）：
  //    PluginProcessor::processBlock 每块把 DAW 的速度（没有宿主时钟时用
  //    内部 BPM）打到这个原子上，音频线程在 process() 里推给每个活动模块的
  //    `tempo` 参数（见 UserModuleHost::setHostTempo）。
  //
  //    为什么绕这么一圈而不是让模块去问宿主：Faust wasm 模块只有"音频/参数/
  //    表头"三个口子，没有任何回调可调（01_duck_design.md §3.1）。
  //
  //    为什么写**原子**而不是直接遍历模块：这个函数在音频线程之外被调用，
  //    遍历 active_ 只能在音频线程做（所有权规则与 setParameter 相同）。
  //    读一次原子、推一次参数，都是每块常数开销。
  //
  //    ★ 顺序上必须落在 UserModuleRack::pushSlotValues() **之后**：
  //      rack 先按槽位推值、再调 chain->process()，所以在这里写 tempo 是
  //      后写的那个，不会被同块里的槽位推值盖掉。
  void setHostTempo(float bpm) { host_tempo_.store(bpm, std::memory_order_relaxed); }
  float hostTempo() const { return host_tempo_.load(std::memory_order_relaxed); }

  // Audio thread only. An SMF tempo is temporary. Restore both the next
  // block's clock and the pending values exposed to UI and project saves.
  void restoreAfterDemo(float bpm) {
    setHostTempo(bpm);
    for (UserModuleHost* host : active_)
      if (host != nullptr) host->setHostTempo(bpm);
  }

  // ======================= 实时电平轨迹（卡片里的波形）=======================
  //
  // ★ 2026-11-21（用户："能不能有实时的波形显示……能看出来是进行了压制，
  //   就在曲线后方显示就可以"）：
  //
  //   音频线程每 kTraceDecim 个**输出**样本往环形缓冲里存一个峰值，UI 只读。
  //   为什么电平必须由宿主来采：wasm 模块只有"音频进/音频出/参数/表头"四个
  //   口子，没有"把音频交回宿主"的路（AUTHORING.md §3.1），所以"这段信号
  //   被压掉了多少"只有链的出口看得见。这里是**整条链的输出**，不是某个
  //   模块内部的信号。
  //
  //   ★ 存峰值而不是 RMS：卡片上画的是"这一瞬间有多响"，峰值对齐相位之后
  //     就是一条包络；RMS 会在下陷处糊成一片，反而看不出压制。
  //
  //   ★ 用 relaxed 原子存 float，不上锁、不开双缓冲：UI 顶多读到"正在被写的
  //     那一格"，表现为某一列高半个像素，下一帧就过去了。换来的好处是音频
  //     线程上一个 CAS 都没有。
  static constexpr int kTraceDecim = 32;      // ≈0.67 ms @48k
  //  ★ 2026-11-21：从 32768 加到 65536（≈43.7 s @48k）。卡片取的是"上一个
  //    **完整**拍长"，最老的读点在 1+phase 个拍长之前 ⇒ 需要 **两个**拍长的
  //    历史。最长档 1/1 @ 20 BPM 是 12 s，两个就是 24 s，32K 格（21.8 s）不够；
  //    不够就只能不画，而"某些档位没有波形"是最难解释的一种缺陷。
  static constexpr int kTraceBuckets = 65536;

  //   ★★ 2026-11-21 第二版：多存一条**干声**（链的入口）。
  //
  //   用户："希望能和曲线对应上……而且能看到曲线降低的地方确实波形低了一块"。
  //   只有湿声的话，"低了一块"这件事**证明不了** —— 真实素材本来就是忽大忽小
  //   的，某一段矮到底是 duck 压的，还是那里本来就没声音？两条包络一比就有
  //   答案了：同一时刻干湿之差 = 这段效果真正拿走的量（实测，不是模型）。
  //   而且这个差值和素材无关（out = in·g ⇒ wet/dry = g），所以拿鼓、拿人声
  //   都读得出来。
  //
  //   ★ 采的是**链的入口**，不是"这个模块的入口" —— 宿主不知道哪个模块拥有
  //     这张卡片（wasm 模块没有"我是谁"的口子）。链里只有 DuckShape 一个模块
  //     时两者相同；前面还串了别的模块时，这条"干声"里含着那些模块的痕迹，
  //     差值仍然对，只是参照系变成了"整条链之前"。
  struct EnvelopeTrace {
    const std::atomic<float>* data = nullptr;      // 湿（链输出）
    const std::atomic<float>* dryData = nullptr;   // 干（链输入），同一套下标
    int      size = 0;
    int      decim = kTraceDecim;
    uint64_t written = 0;      // 单调递增；**最新一格是 written-1**，还没写的下一格是 written
    double   sampleRate = 48000.0;
  };

  EnvelopeTrace envelopeTrace() const;

 private:
  enum CmdKind { kCmdAdd, kCmdMove };

  struct Command {
    CmdKind         kind = kCmdAdd;
    UserModuleHost* host = nullptr;
    // A removed card can still be owned after audio has detached it.
    // Encode the intended order by stable slots, not by an owned_ index.
    uint32_t        preceding_slots = 0;
    int             slot = -1;   // kCmdAdd only: the parameter slot it takes
  };

  uint32_t precedingSlots(const UserModuleHost* host, int index) const; // under api_mutex_
  bool pushCommand(const Command& command);
  bool popCommand(Command& out);
  void applyCommands();    // audio thread
  void publishActive();    // audio thread

  double sample_rate_ = 48000.0;
  int    max_block_size_ = 128;
  int    oversample_ = 1;
  bool   prepared_ = false;
  bool probeTape_ = false, sawTape_ = false;
  double ramp_seconds_ = 0.020;

  // ---- message-thread only, under api_mutex_.  The audio thread never reads
  //      owned_ or next_id_. ----
  mutable std::mutex                           api_mutex_;
  std::vector<std::unique_ptr<UserModuleHost>> owned_;
  int                                          next_id_ = 0;
  static_assert(kMaxModules == 8 && vital::UserModuleRack::kSlotParamCount == 8,
                "Missing automation uses one byte per slot");
  static_assert(std::atomic<uint64_t>::is_always_lock_free, "Realtime automation markers");
  std::atomic<uint32_t> reserved_slots_{0};
  std::atomic<uint64_t> missing_writes_{0};

  // ---- audio-thread only ----
  std::vector<UserModuleHost*> active_;
  // Diagnostics read a snapshot without locking the audio thread. An odd
  // revision means the single writer is publishing a new order.
  std::atomic<int>             active_ids_[kMaxModules]{};
  std::atomic<int>             active_count_{0};
  std::atomic<uint32_t>        active_revision_{0};
  std::atomic<uint64_t>        block_count_{0};

  // 宿主速度，见 setHostTempo()。0 = 还没有人写过（此时不推，模块用自己的
  // 默认 tempo），所以"未初始化"和"真的 0 BPM"不会混在一起。
  std::atomic<float>           host_tempo_{0.f};

  // ---- 电平轨迹，见 envelopeTrace()。ctor 里清零，prepare() 里换采样率 ----
  std::array<std::atomic<float>, kTraceBuckets> trace_{};
  std::array<std::atomic<float>, kTraceBuckets> trace_dry_{};
  std::atomic<uint64_t>        trace_written_{0};   // 音频线程写、UI 读
  std::atomic<double>          trace_sr_{48000.0};
  int   trace_acc_ = 0;      // 音频线程：这一格已经攒了几个样本
  float trace_peak_ = 0.0f;  // 音频线程：这一格到目前为止的峰值（湿）
  float trace_dry_peak_ = 0.0f;   // 同上，链入口（干）

  // Slot -> module, for setParameter().  Audio-thread only, exactly like
  // active_, and for the same reason: both are written in applyCommands() and
  // when a faded-out module detaches, and read on that same thread by
  // UserModuleRack::pushSlotValues().  Deliberately not derived from active_ -
  // a slot is a property of the module, so reordering the chain must not move
  // it, and this array is the one place that says so.
  UserModuleHost*              slot_hosts_[kMaxModules] = {};

  // ---- lock-free SPSC queue: producer is a message-thread call under
  //      api_mutex_, consumer is the audio thread ----
  static constexpr int kQueueSize = 64;
  Command               queue_[kQueueSize];
  std::atomic<uint32_t> q_head_{0};   // written by producer
  std::atomic<uint32_t> q_tail_{0};   // written by consumer

  // ---- ping-pong buffers, allocated in prepare(); the audio thread only ever
  //      reads the pointers ----
  std::vector<std::vector<float>> buf_a_;
  std::vector<std::vector<float>> buf_b_;

  std::string error_;
};

}  // namespace errasynth
