// ============================================================================
// user_module_host.cpp — S1 实现
// ============================================================================

#include "user_module_host.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#ifdef _WIN32
#include <filesystem>
#include <system_error>
#endif
#include <string>

#include "libm_shim.h"
#include "mini_json.h"
#include "wasm_runtime.h"

namespace errasynth {

namespace {

constexpr int32_t kDspPtr       = 0;    // $dsp 恒为 0（Faust wasm 无 new/malloc 导出）
constexpr int     kFloatSize    = 4;    // fp32
constexpr int     kPtrSize      = 4;    // wasm32 指针
constexpr int     kPageSize     = 65536;
constexpr int     kPageHeadroom = 2;    // 额外留 2 页给 wasm 自身栈/堆
constexpr int     kPreheatTimes = 64;   // 预热次数（压制首次调用的长尾）

std::string join(const std::vector<std::string>& v, const char* sep) {
  std::string s;
  for (size_t i = 0; i < v.size(); ++i) { if (i) s += sep; s += v[i]; }
  return s;
}

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
#ifdef _WIN32
  // JUCE supplies UTF-8 for both the module and its sidecar. A narrow
  // ifstream would reinterpret those bytes using the Windows code page.
  if (path.find('\0') != std::string::npos) return false;
  std::ifstream f;
  try {
    f.open(std::filesystem::u8path(path), std::ios::binary);
  } catch (const std::system_error&) {
    // MSVC can report an invalid UTF-8 sequence as a plain system_error.
    return false;
  }
#else
  std::ifstream f(path, std::ios::binary);
#endif
  if (!f) return false;
  f.seekg(0, std::ios::end);
  const std::streamoff n = f.tellg();
  if (n < 0) return false;
  f.seekg(0, std::ios::beg);
  out.resize(static_cast<size_t>(n));
  if (n > 0) f.read(reinterpret_cast<char*>(out.data()), n);
  return static_cast<bool>(f) || f.eof();
}

std::string errText(wasmtime_error_t* e) {
  wasm_byte_vec_t m;
  wasmtime_error_message(e, &m);
  std::string s(m.data, m.size);
  wasm_byte_vec_delete(&m);
  wasmtime_error_delete(e);
  return s;
}

std::string trapText(wasm_trap_t* t) {
  if (!t) return {};
  wasm_byte_vec_t m;
  wasm_trap_message(t, &m);
  std::string s(m.data, m.size);
  wasm_byte_vec_delete(&m);
  wasm_trap_delete(t);
  return s;
}

// 按 Faust JSON 的 ui 树递归收集参数/表头
void walkUi(const minijson::Value& node,
            std::vector<UserParamInfo>& params,
            std::vector<UserMeterInfo>& meters) {
  if (node.isArr()) {
    for (const auto& e : node.items) walkUi(*e, params, meters);
    return;
  }
  if (!node.isObj()) return;

  const std::string type = node.strOr("type", "");

  if (type == "vgroup" || type == "hgroup" || type == "tgroup") {
    if (const minijson::Value* items = node.find("items")) walkUi(*items, params, meters);
    return;
  }

  const bool is_param =
      (type == "hslider" || type == "vslider" || type == "nentry" || type == "checkbox");
  const bool is_meter = (type == "hbargraph" || type == "vbargraph");
  if (!is_param && !is_meter) return;   // button 等瞬时控件忽略

  const int32_t index = static_cast<int32_t>(node.numOr("index", -1));
  if (index < 0) return;

  if (is_param) {
    UserParamInfo p;
    p.address   = node.strOr("address", "");
    p.label     = node.strOr("label", "");
    p.shortname = node.strOr("shortname", p.label);
    p.varname   = node.strOr("varname", "");
    p.index     = index;
    p.init      = static_cast<float>(node.numOr("init", 0.0));
    p.min       = static_cast<float>(node.numOr("min", 0.0));
    p.max       = static_cast<float>(node.numOr("max", 1.0));
    p.step      = static_cast<float>(node.numOr("step", 0.01));
    p.is_bool   = (type == "checkbox");
    p.is_int    = p.is_bool || (type == "nentry") || (p.step >= 1.0f - 1e-9f);
    params.push_back(std::move(p));
  } else {
    UserMeterInfo m;
    m.address     = node.strOr("address", "");
    m.label       = node.strOr("label", "");
    m.shortname   = node.strOr("shortname", m.label);
    m.index       = index;
    m.min         = static_cast<float>(node.numOr("min", 0.0));
    m.max         = static_cast<float>(node.numOr("max", 1.0));
    m.unit        = node.strOr("unit", "");
    m.is_vertical = (type == "vbargraph");
    meters.push_back(std::move(m));
  }
}

}  // namespace

// ===========================================================================
// Channel：一个 wasm 实例（= 一组通道，视 DSP 声明而定）
// ===========================================================================
struct UserModuleHost::Channel {
  wasmtime_store_t*   store = nullptr;
  wasmtime_context_t* ctx   = nullptr;
  wasmtime_instance_t inst{};

  wasmtime_func_t fCompute{}, fNumIn{}, fNumOut{}, fInit{}, fSet{}, fGet{}, fClear{};
  bool hCompute = false, hNumIn = false, hNumOut = false;
  bool hInit = false, hSet = false, hGet = false, hClear = false;

  wasmtime_memory_t mem{};
  int32_t dsp         = kDspPtr;
  int32_t pAudioInputs = 0, pAudioOutputs = 0;
  int32_t pBufIn = 0, pBufOut = 0, endMemory = 0;
  int32_t nIn = 0, nOut = 0;

  int ch_begin = 0;   // 该实例负责的宿主通道起点
  int ch_count = 1;   // 该实例负责的宿主通道数

  std::vector<float> wet;   // nOut * max_block 的湿信号暂存（planar，stride = max_block）

  ~Channel() { if (store) wasmtime_store_delete(store); }
};

// ===========================================================================

// A single producer owns the history. UI readers never pin storage, retain
// host pointers or modify the producer cursor. Storage lives for the entire
// host lifetime, including re-prepare. No writes to any DSP input or output.
struct UserModuleHost::ScopeState {
  static constexpr int size = 16384;
  static_assert(std::atomic<float>::is_always_lock_free &&
                std::atomic<uint64_t>::is_always_lock_free &&
                std::atomic<uint32_t>::is_always_lock_free);
  std::atomic<float> mono[kScopeSize]{};
  std::atomic<float> audio[4][size]{};
  std::atomic<uint64_t> start{0};
  std::atomic<uint32_t> rate{0}, request{0};
  int remaining = 0; // producer only
};

UserModuleHost::UserModuleHost() : scope_(std::make_unique<ScopeState>()) {
  for (auto& v : scope_->mono) v.store(0.f, std::memory_order_relaxed);
}

void UserModuleHost::clearHistory(double rate) {
  // Skip one ring so a concurrent reader of an old rate rejects its copy.
  const auto next = published_.load(std::memory_order_relaxed) + ScopeState::size;
  reserved_.store(next, std::memory_order_release);
  scope_->remaining = 0;
  scope_->start.store(next, std::memory_order_release);
  scope_->rate.store(static_cast<uint32_t>(rate + 0.5), std::memory_order_release);
  published_.store(next, std::memory_order_release);
}

int UserModuleHost::readModuleAudio(float* const planes[4], int capacity,
                                    uint64_t& cursor, double& rate) const {
  auto& s = *scope_;
  s.request.store(1, std::memory_order_relaxed);
  const auto end = published_.load(std::memory_order_acquire);
  const auto start = s.start.load(std::memory_order_acquire);
  rate = s.rate.load(std::memory_order_acquire);
  if (end == cursor || end <= start || capacity <= 0 || rate <= 0) return 0;
  const int n = static_cast<int>(std::min<uint64_t>(end - start,
                                  std::min(capacity, ScopeState::size / 2)));
  for (int c = 0; c < 4; ++c)
    for (int i = 0; i < n; ++i)
      planes[c][i] = s.audio[c][(end - n + i) & (ScopeState::size - 1)].load(std::memory_order_relaxed);

  // If any load observed a later overwrite, the producer release fence
  // synchronises with this acquire fence via that atomic sample. Its earlier
  // reservation is then visible. Drop this UI frame instead of ever waiting.
  std::atomic_thread_fence(std::memory_order_acquire);
  if (reserved_.load(std::memory_order_acquire) - (end - n) > ScopeState::size) return 0;
  cursor = end;
  return n;
}

UserModuleHost::~UserModuleHost() { unprepare(); }

// ---------------------------------------------------------------------------
// 元数据
// ---------------------------------------------------------------------------
bool UserModuleHost::parseMetadata(const std::string& json_meta) {
  if (json_meta.empty()) {
    error_ = "缺少元数据 JSON —— 无法确定 DSP 状态区大小（json.size），拒绝加载";
    return false;
  }

  minijson::Value root;
  std::string jerr;
  if (!minijson::parse(json_meta, root, &jerr)) {
    error_ = "元数据 JSON 解析失败: " + jerr;
    return false;
  }

  info_.name            = root.strOr("name", "");
  info_.compile_options = root.strOr("compile_options", "");
  info_.dsp_size        = root.intOr("size", -1);
  info_.dsp_inputs      = root.intOr("inputs", -1);
  info_.dsp_outputs     = root.intOr("outputs", -1);

  if (info_.dsp_size < 0) {
    error_ = "元数据缺少 `size`（DSP 状态区字节数），无法安全布局线性内存";
    return false;
  }
  if (info_.dsp_inputs <= 0 || info_.dsp_outputs <= 0) {
    error_ = "元数据 inputs/outputs 非法: in=" + std::to_string(info_.dsp_inputs) +
             " out=" + std::to_string(info_.dsp_outputs);
    return false;
  }

  params_.clear();
  meters_.clear();
  if (const minijson::Value* ui = root.find("ui")) walkUi(*ui, params_, meters_);
  return true;
}

// ---------------------------------------------------------------------------
// 加载前预检 import 段（原则 3：一次列出**所有**问题符号）
// ---------------------------------------------------------------------------
bool UserModuleHost::preflightImports(std::string* error) const {
  wasm_importtype_vec_t imports;
  wasmtime_module_imports(module_, &imports);

  std::vector<std::string> unknown, unsupported, alien;
  for (size_t i = 0; i < imports.size; ++i) {
    const wasm_importtype_t* it = imports.data[i];
    const wasm_name_t* mod = wasm_importtype_module(it);
    const wasm_name_t* nm  = wasm_importtype_name(it);
    const wasm_externtype_t* ty = wasm_importtype_type(it);

    const std::string module_name(mod->data, mod->size);
    const std::string name(nm->data, nm->size);

    if (module_name == "env" && wasm_externtype_kind(ty) == WASM_EXTERN_FUNC) {
      switch (classify_env_symbol(name.c_str())) {
        case kEnvKnown:       break;
        case kEnvUnsupported: unsupported.push_back(name); break;
        default:              unknown.push_back(name);     break;
      }
    } else {
      alien.push_back(module_name + "::" + name);
    }
  }
  wasm_importtype_vec_delete(&imports);

  if (unknown.empty() && unsupported.empty() && alien.empty()) return true;

  std::string msg = "模块有宿主无法满足的 import，拒绝加载（不做静默降级）：";
  if (!unknown.empty())
    msg += "\n    · 未知符号（不在 libm 白名单）: " + join(unknown, ", ");
  if (!unsupported.empty())
    msg += "\n    · 已知但签名不兼容（含 int/指针参数，注册会静默算错）: " + join(unsupported, ", ");
  if (!alien.empty())
    msg += "\n    · 非 env::func 的 import（宿主不支持）: " + join(alien, ", ");
  if (error) *error = msg;
  return false;
}

// ---------------------------------------------------------------------------
// 加载
// ---------------------------------------------------------------------------
bool UserModuleHost::loadFromBytes(const uint8_t* wasm, size_t size, const std::string& json_meta) {
  error_.clear();
  warnings_.clear();

  if (wasm == nullptr || size == 0) { error_ = "wasm 字节为空"; return false; }

  WasmRuntime& rt = WasmRuntime::instance();
  if (!rt.ok()) { error_ = rt.error(); return false; }

  if (!parseMetadata(json_meta)) return false;

  // ★ 宿主每块要写的那条参数，在这里解析**一次**。
  //   不能在 process 里 findParameter：那是对 params_ 的一次字符串比较遍历，
  //   放在块率上就是每块 6~20 次 strcmp × 每个模块。
  //   找不到（模块没有 tempo 参数）时留 -1，setHostTempo 就是个空操作 ——
  //   这条通路对所有模块可选，glitch_crush / lofi_tape 什么都不会变。
  tempo_param_ = findParameter("tempo");

  auto source = std::make_shared<Program>();
  source->wasm.assign(wasm, wasm + size);
  source->metadata = json_meta;

  wasmtime_error_t* err =
      wasmtime_module_new(rt.engine(), source->wasm.data(), source->wasm.size(), &module_);
  if (err) { error_ = "wasmtime_module_new 失败: " + errText(err); module_ = nullptr; return false; }

  if (!preflightImports(&error_)) {
    wasmtime_module_delete(module_);
    module_ = nullptr;
    return false;
  }

  linker_ = wasmtime_linker_new(rt.engine());
  if (linker_ == nullptr) {
    error_ = "wasmtime_linker_new 失败";
    wasmtime_module_delete(module_);
    module_ = nullptr;
    return false;
  }

  const int registered = register_env_libm(linker_);
  if (registered != static_cast<int>(kEnvLibmCount))
    warnings_.push_back("env libm 白名单注册数 " + std::to_string(registered) + "/" +
                        std::to_string(kEnvLibmCount) + "（部分符号未能注册）");

  info_.wasm_bytes = size;
  // Identify only the audited short-memory program, never a user module
  // with the same label. FNV-1a is a version tag, not a trust check.
  info_.factoryTape = false;
  if (size == 9685 && info_.name == "LofiTape") {
    uint64_t tag = 14695981039346656037ULL;
    for (size_t i = 0; i < size; ++i)
      tag = (tag ^ wasm[i]) * 1099511628211ULL;
    info_.factoryTape = tag == 0x6163e530ee8625e1ULL;
  }
  program_ = std::move(source);

  // 参数存储在这里就建好（不是等到 prepare）—— 这样 setParameter() 在
  // prepare 之前调用也是安全的，且 prepare 会沿用现值而不是回退到 init。
  const int np = numParameters();
  param_values_.reset(new std::atomic<PendingParameter>[static_cast<size_t>(std::max(np, 1))]);
  for (int i = 0; i < np; ++i)
    param_values_[i].store({ params_[i].init, 0 }, std::memory_order_relaxed);

  // 表头缓存同样在这里建：GUI 可能在任何时刻读，包括 prepare 之前。
  // 初值取 min（一个"什么都没进"的表头应该贴近底，而不是半格）。
  const int nm = static_cast<int>(meters_.size());
  if (nm > 0) {
    meter_values_.reset(new std::atomic<float>[static_cast<size_t>(nm)]);
    for (int i = 0; i < nm; ++i)
      meter_values_[i].store(meters_[i].min, std::memory_order_relaxed);
  } else {
    meter_values_.reset();
  }
  meter_blocks_ = meter_stride_.load(std::memory_order_relaxed);

  return true;
}

bool UserModuleHost::loadFromFile(const std::string& wasm_path, const std::string& json_path) {
  if (json_path.empty()) {
    error_ = "必须提供元数据 JSON 路径（Faust 会随 .wasm 一起产出）";
    return false;
  }
  std::vector<uint8_t> wasm, json;
  if (!readFile(wasm_path, wasm) || wasm.empty()) {
    error_ = "读不到 wasm: " + wasm_path;
    return false;
  }
  if (!readFile(json_path, json) || json.empty()) {
    error_ = "读不到元数据: " + json_path;
    return false;
  }

  const bool ok = loadFromBytes(wasm.data(), wasm.size(), std::string(json.begin(), json.end()));
  // Remember where it came from.  The rack stores the path rather than the
  // bytes, so this is what lets a saved project bring the module back.
  if (ok)
    source_path_ = wasm_path;
  return ok;
}

// ---------------------------------------------------------------------------
// 建 wasm 实例 + 布局线性内存
// ---------------------------------------------------------------------------
bool UserModuleHost::buildChannels(std::string* error) {
  WasmRuntime& rt = WasmRuntime::instance();
  destroyChannels();

  // ---- 决定实例划分 ----
  //   ① DSP 是 1-in/1-out（最常见：用户写单声道效果）→ 每通道一个实例（fan-out）
  //   ② DSP 声明的通道数正好等于宿主通道数 → 单实例、多通道缓冲
  int inst_count = 0, inst_ch = 0;
  if (info_.dsp_inputs == 1 && info_.dsp_outputs == 1) {
    inst_count = num_channels_;
    inst_ch    = 1;
  } else if (info_.dsp_inputs == num_channels_ && info_.dsp_outputs == num_channels_) {
    inst_count = 1;
    inst_ch    = num_channels_;
  } else {
    if (error) {
      *error = "通道数不匹配：DSP 声明 " + std::to_string(info_.dsp_inputs) + "-in/" +
               std::to_string(info_.dsp_outputs) + "-out，宿主需要 " +
               std::to_string(num_channels_) + " 通道。\n"
               "    （要么写 1-in/1-out 由宿主自动 fan-out，要么写等通道数的多通道 DSP）";
    }
    return false;
  }

  auto fetchFunc = [&](Channel& c, const char* n, wasmtime_func_t& out) -> bool {
    wasmtime_extern_t e;
    if (!wasmtime_instance_export_get(c.ctx, &c.inst, n, std::strlen(n), &e)) return false;
    if (e.kind != WASMTIME_EXTERN_FUNC) return false;
    out = e.of.func;
    return true;
  };

  auto call = [&](Channel& c, wasmtime_func_t& f, const wasmtime_val_t* a, size_t na,
                  wasmtime_val_t* r, size_t nr) -> bool {
    wasm_trap_t* tp = nullptr;
    wasmtime_error_t* e = wasmtime_func_call(c.ctx, &f, a, na, r, nr, &tp);
    if (e) { error_ = "wasm 调用失败: " + errText(e); return false; }
    if (tp) { error_ = "wasm trap: " + trapText(tp); return false; }
    return true;
  };

  for (int ci = 0; ci < inst_count; ++ci) {
    auto ch = std::make_unique<Channel>();
    ch->dsp      = kDspPtr;
    ch->ch_begin = ci * inst_ch;
    ch->ch_count = inst_ch;

    ch->store = wasmtime_store_new(rt.engine(), nullptr, nullptr);
    if (!ch->store) { if (error) *error = "wasmtime_store_new 失败（实例 #" + std::to_string(ci) + "）"; return false; }
    ch->ctx = wasmtime_store_context(ch->store);

    // ---- 实例化（走 linker，让 env._tanhf 这类 import 有着落）----
    wasm_trap_t* trap = nullptr;
    wasmtime_error_t* ie =
        wasmtime_linker_instantiate(linker_, ch->ctx, module_, &ch->inst, &trap);
    if (ie) {
      if (error) *error = "实例化失败（实例 #" + std::to_string(ci) + "）: " + errText(ie);
      return false;
    }
    if (trap) {
      if (error) *error = "实例化 trap（实例 #" + std::to_string(ci) + "）: " + trapText(trap);
      return false;
    }

    // ---- 导出符号 ----
    ch->hCompute = fetchFunc(*ch, "compute",       ch->fCompute);
    ch->hNumIn   = fetchFunc(*ch, "getNumInputs",  ch->fNumIn);
    ch->hNumOut  = fetchFunc(*ch, "getNumOutputs", ch->fNumOut);
    ch->hInit    = fetchFunc(*ch, "init",          ch->fInit);
    ch->hSet     = fetchFunc(*ch, "setParamValue", ch->fSet);
    ch->hGet     = fetchFunc(*ch, "getParamValue", ch->fGet);
    ch->hClear   = fetchFunc(*ch, "instanceClear", ch->fClear);

    wasmtime_extern_t memExport;
    const bool hMem =
        wasmtime_instance_export_get(ch->ctx, &ch->inst, "memory", 6, &memExport) &&
        memExport.kind == WASMTIME_EXTERN_MEMORY;

    if (!(ch->hCompute && ch->hNumIn && ch->hNumOut && ch->hInit && hMem)) {
      if (error)
        *error = "模块导出符号不齐: compute=" + std::string(ch->hCompute ? "Y" : "N") +
                 " getNumInputs=" + (ch->hNumIn ? "Y" : "N") +
                 " getNumOutputs=" + (ch->hNumOut ? "Y" : "N") +
                 " init=" + (ch->hInit ? "Y" : "N") +
                 " memory=" + (hMem ? "Y" : "N");
      return false;
    }
    ch->mem = memExport.of.memory;

    // ---- 通道数核对（用 wasm 自己的回答，不信 JSON）----
    {
      wasmtime_val_t a[1], r[1];
      a[0].kind = WASMTIME_I32; a[0].of.i32 = ch->dsp;
      if (!call(*ch, ch->fNumIn, a, 1, r, 1)) return false;
      ch->nIn = r[0].of.i32;
      if (!call(*ch, ch->fNumOut, a, 1, r, 1)) return false;
      ch->nOut = r[0].of.i32;
      if (ch->nIn != info_.dsp_inputs || ch->nOut != info_.dsp_outputs)
        warnings_.push_back("JSON 声明的通道数(" + std::to_string(info_.dsp_inputs) + "/" +
                           std::to_string(info_.dsp_outputs) + ")与 wasm 实际(" +
                           std::to_string(ch->nIn) + "/" + std::to_string(ch->nOut) +
                           ")不一致，以 wasm 为准");
      if (ch->nIn != inst_ch || ch->nOut != inst_ch) {
        if (error) *error = "实例通道数与预期不符: wasm " + std::to_string(ch->nIn) + "-in/" +
                            std::to_string(ch->nOut) + "-out，预期 " + std::to_string(inst_ch);
        return false;
      }
    }

    // ---- 布局（照抄 index.js initMemory 的约定）----
    //   [0, dsp_size)                      DSP 状态
    //   pAudioInputs  … nIn * 4            输入指针数组
    //   pAudioOutputs … nOut * 4           输出指针数组
    //   pBufIn        … nIn  * maxBlock*4  输入样本缓冲
    //   pBufOut       … nOut * maxBlock*4  输出样本缓冲
    const int32_t block_bytes = static_cast<int32_t>(max_block_size_) * kFloatSize;
    ch->pAudioInputs  = info_.dsp_size;
    ch->pAudioOutputs = ch->pAudioInputs  + ch->nIn  * kPtrSize;
    ch->pBufIn        = ch->pAudioOutputs + ch->nOut * kPtrSize;
    ch->pBufOut       = ch->pBufIn        + ch->nIn  * block_bytes;
    ch->endMemory     = ch->pBufOut       + ch->nOut * block_bytes;

    // ---- 线性内存够不够？不够就 grow ----
    {
      size_t cap = wasmtime_memory_data_size(ch->ctx, &ch->mem);
      const size_t want = static_cast<size_t>(ch->endMemory) + kPageHeadroom * kPageSize;
      if (cap < want) {
        const uint64_t need_pages =
            (want + kPageSize - 1) / kPageSize - cap / kPageSize;
        uint64_t prev = 0;
        wasmtime_error_t* ge = wasmtime_memory_grow(ch->ctx, &ch->mem, need_pages, &prev);
        if (ge) {
          if (error) *error = "线性内存不足且 grow 失败: 需要 " + std::to_string(want) +
                              " 现有 " + std::to_string(cap) + " | " + errText(ge);
          return false;
        }
        cap = wasmtime_memory_data_size(ch->ctx, &ch->mem);
      }
      if (cap < static_cast<size_t>(ch->endMemory)) {
        if (error) *error = "线性内存仍不足: 需要 " + std::to_string(ch->endMemory) +
                            " 现有 " + std::to_string(cap);
        return false;
      }
      if (ci == 0) info_.memory_bytes = cap;
    }

    // ---- 写指针数组 ----
    uint8_t* data = wasmtime_memory_data(ch->ctx, &ch->mem);
    if (!data) { if (error) *error = "wasmtime_memory_data 返回空"; return false; }
    for (int k = 0; k < ch->nIn; ++k) {
      const int32_t p = ch->pBufIn + k * block_bytes;
      std::memcpy(data + ch->pAudioInputs + k * kPtrSize, &p, kPtrSize);
    }
    for (int k = 0; k < ch->nOut; ++k) {
      const int32_t p = ch->pBufOut + k * block_bytes;
      std::memcpy(data + ch->pAudioOutputs + k * kPtrSize, &p, kPtrSize);
    }

    ch->wet.assign(static_cast<size_t>(ch->nOut) * max_block_size_, 0.f);

    // prepare() receives the processing rate. The synth rack already folds
    // oversampling into getSampleRate(). FX and offline renders use their own rate.
    {
      wasmtime_val_t a[2];
      a[0].kind = WASMTIME_I32; a[0].of.i32 = ch->dsp;
      a[1].kind = WASMTIME_I32;
      a[1].of.i32 = static_cast<int32_t>(std::llround(sample_rate_));
      if (!call(*ch, ch->fInit, a, 2, nullptr, 0)) return false;
    }

    channels_.push_back(std::move(ch));
  }

  // ---- 宿主通道 → 湿信号指针 的映射（process 里不再分支）----
  wet_ptrs_.assign(static_cast<size_t>(num_channels_), nullptr);
  for (size_t ci = 0; ci < channels_.size(); ++ci) {
    Channel& c = *channels_[ci];
    for (int k = 0; k < c.ch_count; ++k) {
      const int host_ch = c.ch_begin + k;
      if (host_ch >= num_channels_) break;
      wet_ptrs_[host_ch] = c.wet.data() + static_cast<size_t>(k) * max_block_size_;
    }
  }
  for (int c = 0; c < num_channels_; ++c) {
    if (wet_ptrs_[c] == nullptr) {
      if (error) *error = "内部错误：宿主通道 " + std::to_string(c) + " 没有对应的湿信号缓冲";
      return false;
    }
  }
  return true;
}

void UserModuleHost::destroyChannels() {
  channels_.clear();
  wet_ptrs_.clear();
}

// ---------------------------------------------------------------------------
// prepare
// ---------------------------------------------------------------------------
bool UserModuleHost::prepare(double sample_rate, int max_block_size, int channels, int oversample) {
  error_.clear();
  prepared_ = false;

  if (module_ == nullptr) { error_ = "尚未加载模块（先 loadFromFile/loadFromBytes）"; return false; }
  if (channels <= 0 || channels > kMaxChannels) {
    error_ = "通道数非法: " + std::to_string(channels);
    return false;
  }
  if (max_block_size <= 0 || max_block_size > 8192) {
    error_ = "块大小非法: " + std::to_string(max_block_size);
    return false;
  }
  if (oversample <= 0) oversample = 1;

  processing_failed_ = false;
  num_channels_      = channels;
  max_block_size_    = max_block_size;
  sample_rate_       = sample_rate > 0.0 ? sample_rate : 48000.0;
  oversample_amount_ = oversample;

  info_.sample_rate = sample_rate_;
  info_.channels    = num_channels_;
  info_.oversample  = oversample_amount_;

  if (!buildChannels(&error_)) { destroyChannels(); return false; }
  info_.instances = static_cast<int>(channels_.size());

  // ---- 参数状态 ----
  // param_values_ 在 load 时已建好并沿用（prepare 不回退到 init）；
  // 这里只把现值一次性推给每个实例，之后由 process 做增量下发。
  const int np = numParameters();
  const size_t slot = static_cast<size_t>(std::max(np, 1));
  if (!param_values_) {
    param_values_.reset(new std::atomic<PendingParameter>[slot]);
    for (int i = 0; i < np; ++i)
      param_values_[i].store({ params_[i].init, 0 }, std::memory_order_relaxed);
  }
  param_applied_.assign(slot, 0.f);
  for (int i = 0; i < np; ++i) {
    const float v = param_values_[i].load(std::memory_order_relaxed).value;
    param_applied_[i] = v;
    for (size_t ci = 0; ci < channels_.size(); ++ci)
      pushParameterToDsp(static_cast<int>(ci), i, v);
  }

  changed_.clear();
  changed_.reserve(slot);
  gain_curve_.assign(static_cast<size_t>(max_block_size_), 0.f);

  // ---- 输入快照（给 UI 的频谱显示）----
  // 在 preheat 之前清一遍：preheat 也走 process()，它喂进去的是零块，
  // 正好把 ring 擦干净，不会有一帧是上一个模块留下的声音。
  for (auto& v : scope_->mono) v.store(0.f, std::memory_order_relaxed);
  scope_write_.store(0, std::memory_order_relaxed);
  scope_gen_.store(0, std::memory_order_relaxed);

  // ---- 增益 ----
  current_gain_ = 1.f;
  target_gain_.store(1.f, std::memory_order_relaxed);
  setRampSeconds(0.020);   // 20 ms 默认斜坡

  // ---- 预热 + 清状态 ----
  //   注意：preheat 内部走 process()，所以 prepared_ 必须先置位。
  prepared_ = true;
  preheat(kPreheatTimes);
  reset();

  return true;
}

void UserModuleHost::unprepare() {
  prepared_ = false;
  clearHistory(0);
  scope_write_.store(0, std::memory_order_relaxed);
  destroyChannels();
  if (linker_) { wasmtime_linker_delete(linker_); linker_ = nullptr; }
  if (module_) { wasmtime_module_delete(module_); module_ = nullptr; }
  program_.reset();
}

// ---------------------------------------------------------------------------
// 参数
// ---------------------------------------------------------------------------
int UserModuleHost::findParameter(const std::string& name) const {
  for (size_t i = 0; i < params_.size(); ++i) {
    const UserParamInfo& p = params_[i];
    if (p.address == name || p.label == name || p.shortname == name || p.varname == name)
      return static_cast<int>(i);
  }
  return -1;
}

int UserModuleHost::findMeter(const std::string& name) const {
  for (size_t i = 0; i < meters_.size(); ++i) {
    const UserMeterInfo& m = meters_[i];
    if (m.address == name || m.label == name || m.shortname == name)
      return static_cast<int>(i);
  }
  return -1;
}

void UserModuleHost::setParameter(int i, float value) {
  if (i >= 0 && i < numParameters()) storeParameter(i, value, false);
}

void UserModuleHost::storeParameter(int i, float value, bool from_slot) {
  if (!param_values_) return;
  param_values_[i].store({ params_[i].constrained(value), from_slot }, std::memory_order_relaxed);
}

bool UserModuleHost::setParameterByName(const std::string& name, float value) {
  const int i = findParameter(name);
  if (i < 0) return false;
  setParameter(i, value);
  return true;
}

// ★ 关键：下发用的是 params_[i].index（DSP 结构体**字节偏移**），不是 i
void UserModuleHost::pushParameterToDsp(int ch_index, int param, float value) {
  if (ch_index < 0 || ch_index >= static_cast<int>(channels_.size())) return;
  if (param < 0 || param >= numParameters()) return;
  Channel& c = *channels_[ch_index];
  if (!c.hSet) return;

  wasmtime_val_t a[3];
  a[0].kind = WASMTIME_I32; a[0].of.i32 = c.dsp;
  a[1].kind = WASMTIME_I32; a[1].of.i32 = params_[param].index;   // ← 内存偏移
  a[2].kind = WASMTIME_F32; a[2].of.f32 = value;

  wasm_trap_t* tp = nullptr;
  wasmtime_error_t* e = wasmtime_func_call(c.ctx, &c.fSet, a, 3, nullptr, 0, &tp);
  if (e || tp) processing_failed_ = true;
  if (e) { wasmtime_error_delete(e); }
  if (tp) { wasm_trap_delete(tp); }
}

// ★ 反向读取：getParamValue(dsp, 字节偏移) -> f32。表头（bargraph）与普通参数
// 走的是同一个导出函数 —— Faust 把它们放在同一块 DSP 结构体里，只是 bargraph
// 没有 setter。所以"读表头"不需要新的 wasm 能力，只需要有人去读。
bool UserModuleHost::readParamFromDsp(Channel& c, int dsp_index, float* out) const {
  if (!c.hGet || dsp_index < 0) return false;

  wasmtime_val_t a[2];
  a[0].kind = WASMTIME_I32; a[0].of.i32 = c.dsp;
  a[1].kind = WASMTIME_I32; a[1].of.i32 = dsp_index;

  wasmtime_val_t r[1];
  wasm_trap_t* tp = nullptr;
  wasmtime_error_t* e = wasmtime_func_call(c.ctx, &c.fGet, a, 2, r, 1, &tp);
  if (e) { wasmtime_error_delete(e); }
  if (tp) { wasm_trap_delete(tp); return false; }
  if (r[0].kind != WASMTIME_F32) return false;
  *out = r[0].of.f32;
  return true;
}

// 表头读数 → 原子缓存。只在音频线程调用（compute 之后）。
// 多实例（2/2 立体声有两个）时取**最大值**：一条表头显示的是"这个模块有多响"，
// 取左声道会让右声道的信号在表上看不见。
void UserModuleHost::updateMeterCache() {
  if (!meter_values_) return;

  const int nm = static_cast<int>(meters_.size());
  for (int i = 0; i < nm; ++i) {
    float best = 0.f;
    bool got = false;
    for (auto& chp : channels_) {
      float v = 0.f;
      if (readParamFromDsp(*chp, meters_[static_cast<size_t>(i)].index, &v)) {
        // 首次直接取到值，之后才比较 —— 拿 min 当种子会把 dB 表头（min=-70）
        // 的负读数按"比 0 小"丢掉，表头永远读 0。
        if (!got) { best = v; got = true; }
        else if (v > best) best = v;
      }
    }
    if (got)
      meter_values_[i].store(best, std::memory_order_relaxed);
  }
}

void UserModuleHost::applyParameterChanges() {
  if (channels_.empty()) return;
  const int np = numParameters();
  // 块边界统一比较 + 下发；changed_ 已 reserve，不分配
  for (int i = 0; i < np; ++i) {
    const float v = param_values_[i].load(std::memory_order_relaxed).value;
    if (v != param_applied_[i]) {
      param_applied_[i] = v;
      changed_.push_back(i);
    }
  }
  if (changed_.empty()) return;
  for (size_t c = 0; c < channels_.size(); ++c)
    for (int i : changed_) pushParameterToDsp(static_cast<int>(c), i, param_applied_[i]);
  changed_.clear();
}

// ---------------------------------------------------------------------------
// 音频线程
// ---------------------------------------------------------------------------
void UserModuleHost::process(const float* const* in, float* const* out, int num_samples) {
  if (!prepared_ || num_samples <= 0) return;
  if (num_samples > max_block_size_) num_samples = max_block_size_;

  // ---- 0) 输入快照 ----
  // 放在静音早退**之前**：卡片上的频谱画的是"进来的是什么"，不是"模块在不在
  // 跑"。旁通、静音、正在拆除的模块，输入照样在流，显示不该跟着黑掉。
  if (in != nullptr && in[0] != nullptr) {
    const int n = std::min(num_samples, kScopeSize);
    const uint32_t w = scope_write_.load(std::memory_order_relaxed);
    for (int i = 0; i < n; ++i)
      scope_->mono[(w + static_cast<uint32_t>(i)) & (kScopeSize - 1)]
          .store(in[0][num_samples - n + i], std::memory_order_relaxed);
    scope_write_.store((w + static_cast<uint32_t>(n)) & (kScopeSize - 1),
                       std::memory_order_release);
    scope_gen_.fetch_add(1, std::memory_order_release);
  }

  // Renew a short sample budget only while a panel polls. Capture before
  // any in-place writes, then publish the actual post-ramp/bypass samples.
  auto& tap = *scope_;
  const auto at = published_.load(std::memory_order_relaxed);
  if (tap.request.load(std::memory_order_relaxed)) {
    tap.request.store(0, std::memory_order_relaxed);
    if (tap.remaining == 0) tap.start.store(at, std::memory_order_release);
    tap.remaining = static_cast<int>(sample_rate_ * 0.10) + 1;
  }
  const bool capture = tap.remaining > 0;
  auto copyPair = [&](int offset, const float* const* src) {
    const auto* right = src[num_channels_ > 1 ? 1 : 0];
    for (int i = 0; i < num_samples; ++i) {
      const auto index = (at + i) & (ScopeState::size - 1);
      tap.audio[offset][index].store(src[0][i], std::memory_order_relaxed);
      tap.audio[offset + 1][index].store(right[i], std::memory_order_relaxed);
    }
  };
  if (capture) {
    reserved_.store(at + num_samples, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    copyPair(0, in);
  }
  auto publish = [&] {
    if (!capture) return;
    copyPair(2, out);
    tap.remaining = std::max(0, tap.remaining - num_samples);
    published_.store(at + num_samples, std::memory_order_release);
  };

  applyParameterChanges();

  const float tgt = target_gain_.load(std::memory_order_relaxed);

  // 完全静音且目标静音 ⇒ 纯直通（省掉 wasm 调用，也是旁通路径）
  if (current_gain_ <= 0.f && tgt <= 0.f) {
    // 这一块没有 compute，也就没有新读数。表头若停在最后一个值上，一个已被
    // bypass/正在拆除的模块会一直"有信号"—— 那是屏幕在说谎。按到底。
    if (meter_values_) {
      const int nm = static_cast<int>(meters_.size());
      for (int i = 0; i < nm; ++i)
        meter_values_[i].store(meters_[static_cast<size_t>(i)].min,
                               std::memory_order_relaxed);
    }
    for (int c = 0; c < num_channels_; ++c)
      if (out[c] != in[c]) std::memcpy(out[c], in[c], static_cast<size_t>(num_samples) * sizeof(float));
    publish();
    return;
  }

  // ---- 1) 每个实例跑一块，湿信号进 wet ----
  const size_t block_bytes = static_cast<size_t>(num_samples) * sizeof(float);
  for (auto& chp : channels_) {
    Channel& c = *chp;
    uint8_t* data = wasmtime_memory_data(c.ctx, &c.mem);
    if (data == nullptr) { processing_failed_ = true; continue; }

    for (int k = 0; k < c.ch_count; ++k) {
      const int hc = c.ch_begin + k;
      if (hc >= num_channels_) break;
      std::memcpy(data + c.pBufIn + static_cast<size_t>(k) * max_block_size_ * sizeof(float),
                  in[hc], block_bytes);
    }

    {
      wasmtime_val_t a[4];
      a[0].kind = WASMTIME_I32; a[0].of.i32 = c.dsp;
      a[1].kind = WASMTIME_I32; a[1].of.i32 = num_samples;
      a[2].kind = WASMTIME_I32; a[2].of.i32 = c.pAudioInputs;    // ← 指针数组地址
      a[3].kind = WASMTIME_I32; a[3].of.i32 = c.pAudioOutputs;
      wasm_trap_t* tp = nullptr;
      wasmtime_error_t* e = wasmtime_func_call(c.ctx, &c.fCompute, a, 4, nullptr, 0, &tp);
      if (e || tp) processing_failed_ = true;
      if (e) wasmtime_error_delete(e);
      if (tp) wasm_trap_delete(tp);
    }

    // compute 里可能 memory.grow ⇒ 必须重取 data
    data = wasmtime_memory_data(c.ctx, &c.mem);
    if (data == nullptr) { processing_failed_ = true; continue; }
    for (int k = 0; k < c.nOut; ++k) {
      std::memcpy(c.wet.data() + static_cast<size_t>(k) * max_block_size_,
                  data + c.pBufOut + static_cast<size_t>(k) * max_block_size_ * sizeof(float),
                  block_bytes);
    }
  }

  // ---- 1.5) 表头读数 ----
  // 位置在 compute 之后：bargraph 的值是这一块算出来的，先读会差一块。
  // 节流见 kMeterBlockStride —— UI 只有 12 Hz，没必要每块都跨一次 wasm 调用。
  if (meter_values_ && --meter_blocks_ <= 0) {
    meter_blocks_ = meter_stride_.load(std::memory_order_relaxed);
    updateMeterCache();
  }

  // ---- 2) 干湿混合（带斜坡）----
  if (current_gain_ != tgt) {
    float g = current_gain_;
    const float dir = (tgt > g) ? 1.f : -1.f;
    for (int i = 0; i < num_samples; ++i) {
      gain_curve_[i] = g;
      g += dir * ramp_step_;
      if (dir > 0.f && g > tgt) g = tgt;
      if (dir < 0.f && g < tgt) g = tgt;
    }
    current_gain_ = g;
    for (int c = 0; c < num_channels_; ++c) {
      const float* w = wet_ptrs_[c];
      for (int i = 0; i < num_samples; ++i) {
        const float gg = gain_curve_[i];
        out[c][i] = in[c][i] * (1.f - gg) + w[i] * gg;
      }
    }
  } else {
    const float g = current_gain_;
    for (int c = 0; c < num_channels_; ++c) {
      const float* w = wet_ptrs_[c];
      if (g >= 1.f) {
        std::memcpy(out[c], w, block_bytes);
      } else {
        const float dry = 1.f - g;
        for (int i = 0; i < num_samples; ++i) out[c][i] = in[c][i] * dry + w[i] * g;
      }
    }
  }
  publish();
}

// ---------------------------------------------------------------------------
// 输入快照（UI 读）
// ---------------------------------------------------------------------------
int UserModuleHost::readScope(float* dest, int max_samples) const {
  static_assert((kScopeSize & (kScopeSize - 1)) == 0, "kScopeSize must be a power of two");

  if (dest == nullptr || max_samples <= 0 || scope_->rate.load(std::memory_order_acquire) == 0) return 0;

  const int n = std::min(max_samples, kScopeSize);
  const uint32_t mask = static_cast<uint32_t>(kScopeSize - 1);
  const uint32_t w = scope_write_.load(std::memory_order_acquire);

  // 从写指针**往回**取 n 个：得到的是最近的一整段，按时间正序排好。
  for (int i = 0; i < n; ++i) {
    const uint32_t back = static_cast<uint32_t>(n - i);
    dest[i] = scope_->mono[(w - back) & mask].load(std::memory_order_relaxed);
  }
  return n;
}

void UserModuleHost::reset() {
  if (!prepared_) return;
  clearHistory(sample_rate_);
  for (auto& chp : channels_) {
    Channel& c = *chp;
    if (!c.hClear) continue;
    wasmtime_val_t a[1];
    a[0].kind = WASMTIME_I32; a[0].of.i32 = c.dsp;
    wasm_trap_t* tp = nullptr;
    wasmtime_error_t* e = wasmtime_func_call(c.ctx, &c.fClear, a, 1, nullptr, 0, &tp);
    if (e || tp) processing_failed_ = true;
    if (e) wasmtime_error_delete(e);
    if (tp) wasm_trap_delete(tp);
  }
}

// ---------------------------------------------------------------------------
// 增益
// ---------------------------------------------------------------------------
void UserModuleHost::setTargetGain(float g) {
  if (g < 0.f) g = 0.f;
  if (g > 1.f) g = 1.f;
  target_gain_.store(g, std::memory_order_relaxed);
}

void UserModuleHost::setRampSeconds(double seconds) {
  if (seconds < 0.0) seconds = 0.0;
  const double sr = info_.sample_rate > 0.0 ? info_.sample_rate : sample_rate_;
  ramp_samples_ = std::max(1, static_cast<int>(std::llround(sr * seconds)));
  ramp_step_ = 1.f / static_cast<float>(ramp_samples_);
}

void UserModuleHost::snapGain(float g) {
  if (g < 0.f) g = 0.f;
  if (g > 1.f) g = 1.f;
  current_gain_ = g;
  target_gain_.store(g, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
// 预热：把首块的 JIT 惰性编译/页错误长尾提前消化掉（实测 max 长尾 135us）
// ---------------------------------------------------------------------------
void UserModuleHost::preheat(int times) {
  if (channels_.empty() || max_block_size_ <= 0) return;
  const int n = std::min(max_block_size_, 64);

  std::vector<std::vector<float>> zero_in(static_cast<size_t>(num_channels_),
                                          std::vector<float>(static_cast<size_t>(n), 0.f));
  std::vector<std::vector<float>> zero_out(static_cast<size_t>(num_channels_),
                                           std::vector<float>(static_cast<size_t>(n), 0.f));
  std::vector<const float*> ip(static_cast<size_t>(num_channels_));
  std::vector<float*>       op(static_cast<size_t>(num_channels_));
  for (int c = 0; c < num_channels_; ++c) { ip[c] = zero_in[c].data(); op[c] = zero_out[c].data(); }

  const float saved_current = current_gain_;
  const float saved_target  = target_gain_.load(std::memory_order_relaxed);
  current_gain_ = 1.f;
  target_gain_.store(1.f, std::memory_order_relaxed);

  for (int i = 0; i < times; ++i) process(ip.data(), op.data(), n);

  current_gain_ = saved_current;
  target_gain_.store(saved_target, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
std::string UserModuleHost::describe() const {
  char buf[512];
  std::snprintf(buf, sizeof(buf),
                "id=%d loaded=%s prepared=%s | dsp=%d-in/%d-out size=%d | ch=%d ovs=%d "
                "sr=%.0f inst=%d | params=%d meters=%d | wasm=%zuB mem=%zuB",
                id_, module_ ? "Y" : "N", prepared_ ? "Y" : "N",
                info_.dsp_inputs, info_.dsp_outputs, info_.dsp_size,
                info_.channels, info_.oversample, info_.sample_rate, info_.instances,
                static_cast<int>(params_.size()), static_cast<int>(meters_.size()),
                info_.wasm_bytes, info_.memory_bytes);
  return std::string(buf);
}

}  // namespace errasynth
