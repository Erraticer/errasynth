// ============================================================================
//  wasm_module_chain.cpp
// ============================================================================

#include "wasm_module_chain.h"

#include "../ErraTrace.h"           // which teardown step froze the host

#include <algorithm>
#include <cmath>
#include <cstring>

namespace errasynth {

WasmModuleChain::WasmModuleChain() {
  // The audio thread must never realloc, so the chain array gets its full
  // capacity up front and insert/erase stay inside it forever after.
  active_.reserve(kMaxModules);

  // 电平轨迹：std::atomic 的默认构造**不初始化**，不清一遍的话 UI 在第一个
  // 音出来之前会读到垃圾（可能是个巨大的数，波形被压成一条贴边的线）。
  for (auto& slot : trace_)
    slot.store(0.0f, std::memory_order_relaxed);
  for (auto& slot : trace_dry_)
    slot.store(0.0f, std::memory_order_relaxed);
}

WasmModuleChain::~WasmModuleChain() {
  // Precondition: audio has stopped.  Same contract every audio component here
  // assumes.  Destructing a UserModuleHost tears down a wasmtime store, which is
  // not something to do while a block is in flight.
  // The one wait on this path, and the reason the trace exists.  api_mutex_ is
  // plain std::mutex: whoever held it when the control-server thread was killed
  // cannot release it, and this line then blocks for the rest of the process's
  // life.  BEGIN rather than a completion line, so a stall report here names
  // the wait itself instead of the step before it.
  ERRA_TRACE_BEGIN ("  ~WasmModuleChain waiting for api_mutex_");
  std::lock_guard<std::mutex> lock(api_mutex_);
  ERRA_TRACE ("  ~WasmModuleChain api_mutex_ acquired");

  owned_.clear();
  ERRA_TRACE ("  ~WasmModuleChain owned_ cleared (wasm stores freed)");
}

// ---------------------------------------------------------------------------
void WasmModuleChain::prepare(double sample_rate, int max_block_size, int oversample_amount) {
  std::lock_guard<std::mutex> lock(api_mutex_);
  error_.clear();

  if (max_block_size <= 0) {
    error_ = "invalid block size";
    return;
  }
  if (oversample_amount <= 0)
    oversample_amount = 1;

  sample_rate_    = sample_rate > 0.0 ? sample_rate : 48000.0;
  max_block_size_ = max_block_size;
  oversample_     = oversample_amount;

  // 电平轨迹跟着采样率走：桶宽是**样本数**，同一块缓冲在 96k 下就是一半的
  // 时间长度，UI 拿到 sampleRate 才能把"多少桶"折算成时间。
  // 位置在音频线程之外（prepare 的前置条件就是音频已停），清一遍旧采样率下
  // 留下的轨迹，免得切采样率后头半屏是上一套时间的形状。
  trace_sr_.store(sample_rate_, std::memory_order_relaxed);
  for (auto& slot : trace_)
    slot.store(0.0f, std::memory_order_relaxed);
  for (auto& slot : trace_dry_)
    slot.store(0.0f, std::memory_order_relaxed);
  trace_written_.store(0, std::memory_order_relaxed);
  trace_acc_  = 0;
  trace_peak_ = 0.0f;
  trace_dry_peak_ = 0.0f;

  buf_a_.assign(static_cast<size_t>(kMaxChannels),
                std::vector<float>(static_cast<size_t>(max_block_size_), 0.f));
  buf_b_.assign(static_cast<size_t>(kMaxChannels),
                std::vector<float>(static_cast<size_t>(max_block_size_), 0.f));

  // Modules already loaded are re-prepared at the new rate.  This is what makes
  // switching the engine's oversampling land inside the user's DSP instead of
  // leaving it running at the old rate.
  // Rebuilding DSP channels does not change host addresses. Keep active_,
  // its slot bindings and the pending queue together. Clearing active_ here
  // loses every insertion that the previous audio callback already consumed.
  for (auto& host : owned_) {
    if (host->isDetached())
      continue;
    const float gain = host->currentGain();
    const float target = host->targetGain();
    if (!host->prepare(sample_rate_, max_block_size_, kMaxChannels, oversample_))
      error_ = "re-prepare failed: " + host->lastError();
    // prepare() starts at unity. Preserve pending fades and removal requests.
    host->setRampSeconds(ramp_seconds_);
    host->snapGain(gain);
    host->setTargetGain(host->isRemoveRequested() ? 0.f : target);
  }

  prepared_ = true;
}

// ---------------------------------------------------------------------------
void WasmModuleChain::reserveMissingSlots(uint32_t slots) {
  std::lock_guard<std::mutex> lock(api_mutex_);
  uint64_t keep = 0;
  for (int i = 0; i < kMaxModules; ++i)
    if (slots & (uint32_t{1} << i)) keep |= uint64_t{0xff} << (8 * i);
  missing_writes_.fetch_and(keep, std::memory_order_acq_rel);
  reserved_slots_.store(slots, std::memory_order_release);
}

int WasmModuleChain::addModule(std::unique_ptr<UserModuleHost> host, int insert_index,
                               int preferred_slot, SlotPolicy policy) {
  std::lock_guard<std::mutex> lock(api_mutex_);
  error_.clear();

  if (!prepared_) { error_ = "chain not prepared"; return -1; }
  if (!host) { error_ = "null module"; return -1; }
  if (!host->isLoaded()) { error_ = "module not loaded: " + host->lastError(); return -1; }
  if (owned_.size() >= static_cast<size_t>(kMaxModules)) {
    error_ = "module limit reached (" + std::to_string(kMaxModules) + ")";
    return -1;
  }

  // A slot is which set of user_mod_<k>_param_<n> this module answers to, and it
  // lives as long as the module does.  Two rules, in this order:
  //
  //   1. Honour preferred_slot when it is free.  That is a project reopening,
  //      and the number came out of that project's own file - putting the module
  //      back anywhere else would point its automation lanes at a stranger.
  //   2. Otherwise take the lowest free one.  "Free" is judged over owned_, not
  //      over active_: a module that has been asked to leave is still holding
  //      its slot while it fades, and handing that slot to the newcomer would
  //      put two modules on one name for the length of the fade.
  int slot = -1;
  auto slot_is_taken = [this, policy] (int candidate) {
    if (policy != SlotPolicy::repair && (reserved_slots_.load(std::memory_order_relaxed) & (uint32_t{1} << candidate)))
      return true;
    for (const auto& other : owned_)
      if (other != nullptr && other->slot() == candidate)
        return true;
    return false;
  };

  if (preferred_slot >= 0 && preferred_slot < kMaxModules && !slot_is_taken (preferred_slot))
    slot = preferred_slot;
  else if (policy == SlotPolicy::repair) {
    error_ = "saved automation slot unavailable; remove its current module before relinking";
    return -1;
  }
  else
    for (int candidate = 0; candidate < kMaxModules; ++candidate)
      if (!slot_is_taken (candidate)) { slot = candidate; break; }

  if (slot < 0) {
    error_ = "no free parameter slot; relink or discard a missing module first";
    return -1;
  }

  // All the expensive work happens here, on the message thread: instantiate,
  // lay out memory, init, preheat.
  if (!host->prepare(sample_rate_, max_block_size_, kMaxChannels, oversample_)) {
    error_ = "prepare failed: " + host->lastError();
    return -1;
  }

  const int id = next_id_++;
  host->setId(id);
  host->setSlot(slot);
  host->setRampSeconds(ramp_seconds_);
  // Enter silent; the audio thread raises the target to 1 and the fade runs.
  host->snapGain(0.f);

  UserModuleHost* raw = host.get();
  owned_.push_back(std::move(host));

  Command command;
  command.kind  = kCmdAdd;
  command.host  = raw;
  command.preceding_slots = precedingSlots(raw, insert_index);
  command.slot  = slot;
  if (!pushCommand(command)) {
    owned_.pop_back();   // queue full — roll back; the unique_ptr destroys it
    error_ = "command queue full (audio thread not consuming?), try again";
    return -1;
  }
  // Match the queued insertion in the UI/project order only after push succeeds.
  if (insert_index >= 0 && insert_index < static_cast<int>(owned_.size()) - 1)
    std::rotate(owned_.begin() + insert_index, owned_.end() - 1, owned_.end());
  return id;
}

bool WasmModuleChain::removeModule(int id) {
  std::lock_guard<std::mutex> lock(api_mutex_);
  error_.clear();
  for (auto& host : owned_) {
    if (host->id() == id) {
      // Flag and mute only.  The audio thread detaches it once the fade is done.
      host->requestRemove();
      return true;
    }
  }
  error_ = "no module with id=" + std::to_string(id);
  return false;
}

bool WasmModuleChain::moveModule(int id, int new_index) {
  std::lock_guard<std::mutex> lock(api_mutex_);
  error_.clear();

  size_t from = owned_.size();
  for (size_t i = 0; i < owned_.size(); ++i) {
    if (owned_[i]->id() == id) {
      from = i;
      break;
    }
  }
  if (from == owned_.size()) {
    error_ = "no module with id=" + std::to_string(id);
    return false;
  }
  // A module already on its way out must not be shuffled: the audio thread would
  // move it only to detach it a block later, and the UI order it is about to
  // lose is the one owned_ would have to be corrected against.
  if (owned_[from]->isRemoveRequested())
    return true;

  const int target = std::max(0, std::min(new_index, static_cast<int>(owned_.size()) - 1));
  if (target == static_cast<int>(from))
    return true;

  // Queue first, reorder second: on a full queue nothing has happened yet, so
  // there is nothing to roll back and the two orders cannot drift apart.
  UserModuleHost* raw = owned_[from].get();

  Command command;
  command.kind  = kCmdMove;
  command.host  = raw;
  command.preceding_slots = precedingSlots(raw, target);
  if (!pushCommand(command)) {
    error_ = "command queue full (audio thread not consuming?), try again";
    return false;
  }

  // owned_ is the order the rack lists, and it is message-thread only, so it
  // moves in step with active_ here.  Without this the cards would snap back to
  // the old order on the next rebuild.
  std::unique_ptr<UserModuleHost> host = std::move(owned_[from]);
  owned_.erase(owned_.begin() + from);
  owned_.insert(owned_.begin() + target, std::move(host));
  return true;
}

int WasmModuleChain::collectGarbage() {
  std::lock_guard<std::mutex> lock(api_mutex_);
  const uint64_t blocks = block_count_.load(std::memory_order_acquire);
  int freed = 0;
  for (auto it = owned_.begin(); it != owned_.end();) {
    UserModuleHost* host = it->get();
    // Detached, and two more blocks have gone by since: the audio thread cannot
    // still be holding a pointer to it, so destroying it here is safe.
    if (host->isDetached() && blocks >= host->detachedAtBlock() + 2) {
      it = owned_.erase(it);   // the real free: wasmtime_store_delete and friends
      ++freed;
    }
    else {
      ++it;
    }
  }
  return freed;
}

void WasmModuleChain::clear() {
  std::lock_guard<std::mutex> lock(api_mutex_);
  owned_.clear();
  reserved_slots_.store(0, std::memory_order_release);
  missing_writes_.store(0, std::memory_order_release);
  active_.clear();
#if ERRA_EXPLICIT_SLOT_WRITES
  takeSlotWrites();
#endif
  publishActive();
  std::fill(std::begin(slot_hosts_), std::end(slot_hosts_), nullptr);
  q_head_.store(0, std::memory_order_relaxed);
  q_tail_.store(0, std::memory_order_relaxed);
  error_.clear();
}

int WasmModuleChain::ownedModuleCount() const {
  std::lock_guard<std::mutex> lock(api_mutex_);
  return static_cast<int>(owned_.size());
}

std::vector<std::pair<int, UserModuleHost*>> WasmModuleChain::modules() const {
  std::lock_guard<std::mutex> lock(api_mutex_);
  std::vector<std::pair<int, UserModuleHost*>> result;
  result.reserve(owned_.size());
  for (const auto& host : owned_)
    result.emplace_back(host->id(), host.get());
  return result;
}

std::vector<int> WasmModuleChain::activeModuleIds() const {
  int ids[kMaxModules];
  for (;;) {
    const auto before = active_revision_.load(std::memory_order_acquire);
    if (before & 1u)
      continue;
    const int n = active_count_.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
      ids[i] = active_ids_[i].load(std::memory_order_acquire);
    if (before == active_revision_.load(std::memory_order_acquire))
      return std::vector<int>(ids, ids + n);
  }
}

// 电平轨迹的快照。只交指针和计数，不拷贝 - UI 每帧都要读，拷贝 128 KB
// 是不可接受的开销；原子量本身就保证"读到的是某一格写进去的完整 float"。
WasmModuleChain::EnvelopeTrace WasmModuleChain::envelopeTrace() const {
  EnvelopeTrace t;
  t.data       = trace_.data();
  t.dryData    = trace_dry_.data();
  t.size       = kTraceBuckets;
  t.decim      = kTraceDecim;
  t.written    = trace_written_.load(std::memory_order_acquire);
  t.sampleRate = trace_sr_.load(std::memory_order_relaxed);
  return t;
}

// ---------------------------------------------------------------------------
// Lock-free SPSC queue
// ---------------------------------------------------------------------------
uint32_t WasmModuleChain::precedingSlots(const UserModuleHost* host, int index) const {
  static_assert(kMaxModules <= 32, "Slot order mask width");
  uint32_t mask = 0;
  int remaining = index < 0 ? kMaxModules : index;
  for (const auto& other : owned_) {
    if (remaining == 0) break;
    if (other.get() == host) continue;
    mask |= uint32_t{1} << other->slot();
    --remaining;
  }
  return mask;
}

bool WasmModuleChain::pushCommand(const Command& command) {
  const uint32_t head = q_head_.load(std::memory_order_relaxed);
  if (head - q_tail_.load(std::memory_order_acquire) >= static_cast<uint32_t>(kQueueSize))
    return false;
  queue_[head % kQueueSize] = command;
  q_head_.store(head + 1, std::memory_order_release);
  return true;
}

bool WasmModuleChain::popCommand(Command& out) {
  const uint32_t tail = q_tail_.load(std::memory_order_relaxed);
  if (tail == q_head_.load(std::memory_order_acquire))
    return false;
  out = queue_[tail % kQueueSize];
  q_tail_.store(tail + 1, std::memory_order_release);
  return true;
}

// ---------------------------------------------------------------------------
// Audio thread
// ---------------------------------------------------------------------------
void WasmModuleChain::applyCommands() {
  bool reordered = false;
  Command command;
  while (popCommand(command)) {
    if (command.host == nullptr)
      continue;

    // Commands are FIFO. A predecessor can finish fading before we run,
    // but any replacement using its slot is necessarily queued after us.
    const auto position = [&] {
      return std::find_if(active_.begin(), active_.end(), [&](const UserModuleHost* other) {
        return (command.preceding_slots & (uint32_t{1} << other->slot())) == 0;
      });
    };

    if (command.kind == kCmdMove) {
      const auto it = std::find(active_.begin(), active_.end(), command.host);
      if (it == active_.end())
        continue;   // it faded out before the move got here - nothing to move
      UserModuleHost* host = *it;
      active_.erase(it);
      active_.insert(position(), host);   // reserved: no alloc
      reordered = true;
      continue;
    }

    if (command.kind != kCmdAdd)
      continue;
    if (active_.size() >= static_cast<size_t>(kMaxModules))
      continue;   // capacity guard

    active_.insert(position(), command.host);   // reserved: no alloc

    // Bind the slot here rather than in addModule: until this block boundary
    // the module is not in the chain, so a parameter pushed at it would be a
    // push at nothing.  The guard is belt and braces - addModule hands out a
    // free slot under api_mutex_ - but slot_hosts_ is a fixed array indexed by
    // a number that arrives from the message thread, and an out-of-range write
    // here would corrupt the object on the audio thread.
    const int slot = command.slot;
    if (slot >= 0 && slot < kMaxModules && slot_hosts_[slot] == nullptr)
      slot_hosts_[slot] = command.host;

    // If it was already asked to go away, do not fade it in only to fade it out.
    if (!command.host->isRemoveRequested())
      command.host->setTargetGain(1.f);
  }
  // A move changes the order without changing the module count.
  if (reordered)
    publishActive();
}

void WasmModuleChain::publishActive() {
  const int n = static_cast<int>(active_.size());
  active_revision_.fetch_add(1, std::memory_order_relaxed);
  for (int i = 0; i < n; ++i)
    active_ids_[i].store(active_[i]->id(), std::memory_order_release);
  active_count_.store(n, std::memory_order_release);
  active_revision_.fetch_add(1, std::memory_order_release);
}

void WasmModuleChain::process(const float* const* audio_in, float* const* audio_out,
                              int num_samples) {
  if (!prepared_ || num_samples <= 0)
    return;
  if (num_samples > max_block_size_)
    num_samples = max_block_size_;

  const int channels = kMaxChannels;
  const size_t bytes = static_cast<size_t>(num_samples) * sizeof(float);

  // Apply any remaining structural changes, including blocks without slot writes.
  applyCommands();

  // ---- 1b) 宿主速度：每块推一次，紧跟在结构变更之后、跑音频之前 ----
  //
  //  位置是**故意的**：UserModuleRack::processWithInput 的顺序是
  //  pushSlotValues(chain) → chain->process()。所以这里写 tempo 一定晚于
  //  同一块的槽位推值，不会被 `user_mod_N_param_k` 的旧值盖掉。
  //
  //  只在 host_tempo_ > 0 时推：0 表示"宿主还没报过速度"，那时候模块自己的
  //  默认 tempo（120）才是对的，把它写成 0 会被夹到参数的 min（20 BPM）。
  if (const float bpm = host_tempo_.load(std::memory_order_relaxed); bpm > 0.f) {
    for (UserModuleHost* host : active_)
      if (host != nullptr) host->setHostTempo(bpm);
  }

  // The instrument rack receives the direct voices PLUS the full native
  // effects return. Inspect both channels before any in-place processing.
  // Unknown processors or a second module may own arbitrary delay memory.
  if (probeTape_) {
    probeTape_ = active_.size() == 1 && active_[0]->isPrepared()
                 && active_[0]->info().factoryTape;
    for (int c = 0; probeTape_ && c < channels; ++c)
      for (int i = 0; i < num_samples; ++i)
        if (!(std::abs(audio_in[c][i]) < 1.e-5f)) {
          probeTape_ = false;
          break;
        }
    sawTape_ = true;
  }

  // ---- 2) run the chain through ping-pong buffers ----
  if (active_.empty()) {
    for (int c = 0; c < channels; ++c)
      if (audio_out[c] != audio_in[c])
        std::memcpy(audio_out[c], audio_in[c], bytes);
  }
  else {
    const float* current[kMaxChannels];
    float*       next[kMaxChannels];
    for (int c = 0; c < channels; ++c)
      current[c] = audio_in[c];

    bool current_is_a = true;
    for (size_t i = 0; i < active_.size(); ++i) {
      // A failed re-prepare must not advance to an unwritten scratch buffer.
      if (!active_[i]->isPrepared())
        continue;
      for (int c = 0; c < channels; ++c)
        next[c] = (current_is_a ? buf_a_[c] : buf_b_[c]).data();
      active_[i]->process(current, next, num_samples);
      for (int c = 0; c < channels; ++c)
        current[c] = next[c];
      current_is_a = !current_is_a;
    }
    for (int c = 0; c < channels; ++c)
      if (audio_out[c] != current[c])
        std::memcpy(audio_out[c], current[c], bytes);
  }

  // ---- 2b) 输出电平轨迹：每 kTraceDecim 个样本存一格峰值（给卡片里的波形）----
  //
  //   ★ 采的是**输出**而不是输入：卡片要回答的是"这段信号被压成什么样了"，
  //     输入侧永远是原样，画出来只能说明"有声音"。
  //   ★ 左右取大：模块的曲线是 2/2 共享相位的（duck_shape.dsp 顶部那条），
  //     两声道本来就一样，取大只是不让某一声道的特殊情况把包络抹平。
  if (audio_out[0] != nullptr && audio_out[1] != nullptr) {
    const float* l = audio_out[0];
    const float* r = audio_out[1];
    //  ★ 干声参照（链入口），见 EnvelopeTrace 的注释：卡片要证明"这一块是
    //    被压掉的"，只能拿同一条素材的未压版本去比。入口拿不到就整列记 0，
    //    UI 那边退化成"没有参照、只画湿声"，而不是画一条假的。
    const bool   have_dry = audio_in != nullptr && audio_in[0] != nullptr && audio_in[1] != nullptr;
    const float* dl = have_dry ? audio_in[0] : nullptr;
    const float* dr = have_dry ? audio_in[1] : nullptr;
    uint64_t w = trace_written_.load(std::memory_order_relaxed);

    // Work up to the next trace boundary. A partial bucket may contain
    // samples from a different chain, so keep both running peaks separate.
    const bool passthrough = active_.empty();
    for (int first = 0; first < num_samples; ) {
      const int count = std::min(kTraceDecim - trace_acc_, num_samples - first);
      auto peak = [first, count](const float* left, const float* right) {
        // Independent maxima shorten the dependency chain. Preserve the
        // original stereo comparison, including its handling of NaNs.
        float lanes[4] = {};
        int i = first;
        for (; i + 3 < first + count; i += 4) {
          for (int lane = 0; lane < 4; ++lane) {
            const float a = std::max(std::abs(left[i + lane]), std::abs(right[i + lane]));
            if (a > lanes[lane]) lanes[lane] = a;
          }
        }
        float value = std::max(std::max(lanes[0], lanes[1]), std::max(lanes[2], lanes[3]));
        for (; i < first + count; ++i) {
          const float a = std::max(std::abs(left[i]), std::abs(right[i]));
          if (a > value) value = a;
        }
        return value;
      };
      const float wet = peak(l, r);
      trace_peak_ = std::max(trace_peak_, wet);
      if (have_dry)
        trace_dry_peak_ = std::max(trace_dry_peak_, passthrough ? wet : peak(dl, dr));

      first += count;
      trace_acc_ += count;
      if (trace_acc_ == kTraceDecim) {
        const size_t idx = static_cast<size_t>(w & (kTraceBuckets - 1));
        //  先干后湿：湿是"已发布"的那一列（written 在两者之后才前进），
        //  所以先写的那条最不可能是"半新半旧"里孤零零的那一个。
        trace_dry_[idx].store(trace_dry_peak_, std::memory_order_relaxed);
        trace_[idx].store(trace_peak_, std::memory_order_relaxed);
        ++w;
        trace_acc_  = 0;
        trace_peak_ = 0.0f;
        trace_dry_peak_ = 0.0f;
      }
    }

    trace_written_.store(w, std::memory_order_relaxed);
  }

  // ---- 3) advance the block counter and detach anything that has faded out ----
  const uint64_t blocks = block_count_.fetch_add(1, std::memory_order_acq_rel) + 1;

  bool changed = false;
  for (size_t i = 0; i < active_.size();) {
    UserModuleHost* host = active_[i];
    if (host->isRemoveRequested() && (!host->isPrepared() || host->isSilent())) {
      // Release the slot along with the chain entry.  A slot that still resolved
      // to this module would keep pushing parameters into a host that
      // collectGarbage() is free to destroy on the next message-thread call.
      const int slot = host->slot();
      if (slot >= 0 && slot < kMaxModules && slot_hosts_[slot] == host)
        slot_hosts_[slot] = nullptr;

      host->markDetached(blocks);
      active_.erase(active_.begin() + i);   // already pure pass-through, so no click
      changed = true;
    }
    else {
      ++i;
    }
  }
  if (changed || active_count_.load(std::memory_order_relaxed) != static_cast<int>(active_.size()))
    publishActive();
}

void WasmModuleChain::reset() {
  for (size_t i = 0; i < active_.size(); ++i)
    active_[i]->reset();
}

void WasmModuleChain::setParameter(int module_index, int param_index, float normalized_value) {
  // Audio thread, same thread that owns slot_hosts_.  module_index is the slot
  // the module holds (UserModuleHost::slot()), not where it sits in the chain,
  // which is the whole point: a DAW lane or a modulator is addressed by slot,
  // so dragging two cards past each other leaves every lane on its own module.
  //
  // An empty or out-of-range slot is the normal "nothing listens here" case, not
  // a bug: slots outlive the modules they are bound to.
  if (module_index < 0 || module_index >= kMaxModules)
    return;

  // The rack pushes slot values *before* process() and caches unchanged
  // automation. Bind a queued addition now or its first write can be lost
  // indefinitely. Both entry points run on the same audio thread.
  if (slot_hosts_[module_index] == nullptr && prepared_ && queueDepth() > 0)
    applyCommands();

  UserModuleHost* host = slot_hosts_[module_index];
  if (host == nullptr)
    return;

  // The host clamps to the module's real range (UserParamInfo::fromNormalized)
  // and ignores an out-of-range index, so a module with fewer parameters than
  // the slot table has simply leaves the extra slots inert.
  host->setParameterNormalized(param_index, normalized_value);
}

// ---------------------------------------------------------------------------
std::string WasmModuleChain::describe() const {
  std::string s = "usermod: ch=" + std::to_string(kMaxChannels) +
                  " block<=" + std::to_string(max_block_size_) +
                  " ovs=" + std::to_string(oversample_) +
                  " sr=" + std::to_string(static_cast<long long>(sample_rate_)) +
                  " active=" + std::to_string(activeModuleCount()) +
                  " owned=" + std::to_string(ownedModuleCount()) +
                  " queue=" + std::to_string(queueDepth());
  const std::vector<int> ids = activeModuleIds();
  s += " | chain=[";
  for (size_t i = 0; i < ids.size(); ++i) {
    if (i)
      s += "->";
    s += std::to_string(ids[i]);
  }
  s += "]";
  return s;
}

}  // namespace errasynth
