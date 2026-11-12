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
  // "lowest slot nobody is using".  A slot that is taken is ignored and the
  // lowest free one is used instead - a project saved on a machine that had
  // already lost a module must still open, and a module in the wrong slot still
  // makes sound, it just will not answer that old lane.
  int addModule(std::unique_ptr<UserModuleHost> host, int insert_index = -1,
                int preferred_slot = -1);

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

  // Removes everything, synchronously — only safe once audio has stopped.
  void clear();

  // ======================= diagnostics =======================

  const std::string& lastError() const { return error_; }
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

 private:
  enum CmdKind { kCmdAdd, kCmdMove };

  struct Command {
    CmdKind         kind = kCmdAdd;
    UserModuleHost* host = nullptr;
    int             index = -1;
    int             slot = -1;   // kCmdAdd only: the parameter slot it takes
  };

  bool pushCommand(const Command& command);
  bool popCommand(Command& out);
  void applyCommands();    // audio thread
  void publishActive();    // audio thread

  double sample_rate_ = 48000.0;
  int    max_block_size_ = 128;
  int    oversample_ = 1;
  bool   prepared_ = false;
  double ramp_seconds_ = 0.020;

  // ---- message-thread only, under api_mutex_.  The audio thread never reads
  //      owned_ or next_id_. ----
  mutable std::mutex                           api_mutex_;
  std::vector<std::unique_ptr<UserModuleHost>> owned_;
  int                                          next_id_ = 0;

  // ---- audio-thread only ----
  std::vector<UserModuleHost*> active_;
  int                          active_ids_[kMaxModules] = {0};
  std::atomic<int>             active_count_{0};
  std::atomic<uint64_t>        block_count_{0};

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
