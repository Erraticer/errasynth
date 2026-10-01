// ============================================================================
// wasm_runtime.h — 进程内共享的 wasmtime engine
//
// 为什么共享：
//   · wasm_engine_t 内部持有 JIT 的代码缓存与编译配置，**线程安全**，N 个模块复用同一个
//     比每个模块建一个省大量内存（尤其未来 N 个用户模块实例）
//   · linker 不共享：linker 只在 prepare()（非音频线程）用，每个模块一个可以完全
//     避开「多线程同时 define 同一个 linker」的任何疑虑，代价可忽略
//
// 生命周期：故意做成「泄漏式单例」（new 出来不 delete）。
//   原因：wasmtime_store_delete 依赖 engine 仍然存活。若 engine 作为静态对象在
//   程序退出时先析构，就会踩到「静态析构顺序」这个经典坑。让它活到进程结束最安全。
// ============================================================================

#pragma once

#include <string>

#include "wasmtime.h"

namespace errasynth {

class WasmRuntime {
 public:
  static WasmRuntime& instance();

  bool ok() const { return engine_ != nullptr; }
  wasm_engine_t* engine() const { return engine_; }
  const std::string& error() const { return error_; }

  // 便捷：给一个 engine 建 linker 并挂上 env libm 白名单
  // 需要 libm_shim.h（调用方 include）
  static std::string version() { return WASMTIME_VERSION; }

 private:
  WasmRuntime();
  ~WasmRuntime() = delete;   // 永不析构

  wasm_engine_t* engine_ = nullptr;
  std::string    error_;
};

inline WasmRuntime& WasmRuntime::instance() {
  static WasmRuntime* s = new WasmRuntime();   // 故意泄漏，见文件头
  return *s;
}

inline WasmRuntime::WasmRuntime() {
  engine_ = wasm_engine_new();
  if (engine_ == nullptr)
    error_ = "wasm_engine_new() 返回空（内存不足或 wasmtime 未正确初始化）";
}

}  // namespace errasynth
