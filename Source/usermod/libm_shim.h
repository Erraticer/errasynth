// ============================================================================
// libm_shim.h — 用户 wasm 模块的宿主 math 符号桥
//
// 背景（实测发现，见 WS_E_挂载点代码级验证_20260930.md §2.5）：
//   Faust 的 wasm 后端把部分数学函数**留给宿主实现**，以 musl libm 的符号名
//   出现在 import 段的 env 命名空间下：
//       env._powf   env._tanf   env._tanhf   ...
//   宿主不提供这些符号时，wasmtime 在**实例化阶段**直接失败（不是运行期）：
//       "expected 3 imports, found 0"
//
// 设计原则（fail loud，不做静默降级）：
//   1) 只注册**签名确定**的符号 —— 纯 f32→f32 / f32,f32→f32 / f32,f32,f32→f32。
//      带 int / 指针参数的函数（ldexpf / scalbnf / frexpf / modff）**故意不注册**,
//      因为 wasm 侧第二个参数会是 i32 / 指针，签名不匹配会静默算错。
//   2) 加载器应调用 find_unknown_env_import() 预检；遇到不认识的符号
//      **拒绝加载并明确报错**，绝不"将就用默认值"。
//   3) 精度按 Faust 默认的**单精度**（f32）走 —— 这是 Faust wasm 后端的默认。
//      若将来遇到无 f 后缀的 f64 符号（env._pow 等），会被预检拦下并报错。
//
// 用法：
//   wasmtime_linker_t* linker = wasmtime_linker_new(engine);
//   errasynth::register_env_libm(linker);              // ← 一行接好全部符号
//   wasmtime_error_t* e = wasmtime_linker_instantiate(linker, ctx, module, &inst, &trap);
// ============================================================================

#pragma once

#include <cmath>
#include <cstring>
#include <cstddef>
#include <cstdint>
#include <string>

#include "wasmtime.h"

namespace errasynth {

typedef float (*UnaryF)(float);
typedef float (*BinaryF)(float, float);
typedef float (*TernaryF)(float, float, float);

struct LibmEntry {
  const char* symbol;   // wasm import 名，如 "_tanhf"
  int         arity;    // 1 / 2 / 3
  void*       fn;
};

// 宏用 lambda 包装而不是直接取 &std::sinf —— 避免不同 CRT 上
// `sinf` / `std::sin(float)` 是否存在的差异，行为完全确定。
#define ERRA_LIBM_U(sym) { "_" #sym "f", 1, \
  reinterpret_cast<void*>(static_cast<UnaryF>(+[](float x) { \
    return static_cast<float>(std::sym(x)); })) }

#define ERRA_LIBM_B(sym) { "_" #sym "f", 2, \
  reinterpret_cast<void*>(static_cast<BinaryF>(+[](float x, float y) { \
    return static_cast<float>(std::sym(x, y)); })) }

#define ERRA_LIBM_T(sym) { "_" #sym "f", 3, \
  reinterpret_cast<void*>(static_cast<TernaryF>(+[](float x, float y, float z) { \
    return static_cast<float>(std::sym(x, y, z)); })) }

// 覆盖 Faust 标准库实际会用到的数学函数（musl 命名 = 函数名 + "f" 后缀）
static LibmEntry kEnvLibmTable[] = {
  // --- 三角 ---
  ERRA_LIBM_U(sin),  ERRA_LIBM_U(cos),  ERRA_LIBM_U(tan),
  ERRA_LIBM_U(asin), ERRA_LIBM_U(acos), ERRA_LIBM_U(atan),
  ERRA_LIBM_B(atan2),
  // --- 双曲 ---
  ERRA_LIBM_U(sinh), ERRA_LIBM_U(cosh), ERRA_LIBM_U(tanh),
  ERRA_LIBM_U(asinh), ERRA_LIBM_U(acosh), ERRA_LIBM_U(atanh),
  // --- 指数 / 对数 ---
  ERRA_LIBM_U(exp),  ERRA_LIBM_U(exp2), ERRA_LIBM_U(expm1),
  ERRA_LIBM_U(log),  ERRA_LIBM_U(log2), ERRA_LIBM_U(log10), ERRA_LIBM_U(log1p),
  ERRA_LIBM_B(pow),
  // --- 幂 / 根 ---
  ERRA_LIBM_U(sqrt), ERRA_LIBM_U(cbrt), ERRA_LIBM_B(hypot),
  // --- 取整 / 符号 / 比较 ---
  ERRA_LIBM_U(fabs), ERRA_LIBM_U(floor), ERRA_LIBM_U(ceil),
  ERRA_LIBM_U(round), ERRA_LIBM_U(trunc),
  ERRA_LIBM_B(copysign), ERRA_LIBM_B(fmin), ERRA_LIBM_B(fmax), ERRA_LIBM_B(fdim),
  // --- 余数 ---
  ERRA_LIBM_B(fmod), ERRA_LIBM_B(remainder),
  // --- 误差 / 伽马（Faust 的 no.noise 分布、特殊函数会用到）---
  ERRA_LIBM_U(erf), ERRA_LIBM_U(erfc), ERRA_LIBM_U(tgamma), ERRA_LIBM_U(lgamma),
  // --- 融合乘加 ---
  ERRA_LIBM_T(fma),
};

static const size_t kEnvLibmCount = sizeof(kEnvLibmTable) / sizeof(kEnvLibmTable[0]);

// 明确知道但**故意不注册**的符号（签名含 int / 指针，wasm 侧不匹配）。
// 加载器遇到时给出"已知但不支持"的明确报错，而不是笼统的"未知符号"。
static const char* kEnvLibmUnsupported[] = {
  "_ldexpf", "_scalbnf", "_frexpf", "_modff", "_remquof", "_lgammaf_r", "_ilogbf",
};
static const size_t kEnvLibmUnsupportedCount =
    sizeof(kEnvLibmUnsupported) / sizeof(kEnvLibmUnsupported[0]);

// ---------------------------------------------------------------------------
// host callback
// ---------------------------------------------------------------------------
static wasm_trap_t* env_libm_callback(void* env, wasmtime_caller_t* /*caller*/,
                                      const wasmtime_val_t* args, size_t nargs,
                                      wasmtime_val_t* results, size_t /*nresults*/) {
  const LibmEntry* e = static_cast<const LibmEntry*>(env);
  const float a0 = args[0].of.f32;
  const float a1 = (nargs > 1) ? args[1].of.f32 : 0.0f;
  const float a2 = (nargs > 2) ? args[2].of.f32 : 0.0f;

  float out = 0.0f;
  switch (e->arity) {
    case 1: out = reinterpret_cast<UnaryF>(e->fn)(a0); break;
    case 2: out = reinterpret_cast<BinaryF>(e->fn)(a0, a1); break;
    default: out = reinterpret_cast<TernaryF>(e->fn)(a0, a1, a2); break;
  }

  results[0].kind = WASMTIME_F32;
  results[0].of.f32 = out;
  return nullptr;
}

// ---------------------------------------------------------------------------
// 注册全部符号到 linker
// 返回成功注册的数量；失败项会被跳过（正常应为 kEnvLibmCount）
// ---------------------------------------------------------------------------
inline int register_env_libm(wasmtime_linker_t* linker) {
  int registered = 0;
  for (size_t i = 0; i < kEnvLibmCount; ++i) {
    LibmEntry& e = kEnvLibmTable[i];
    wasm_functype_t* ty = nullptr;
    switch (e.arity) {
      case 1:
        ty = wasm_functype_new_1_1(wasm_valtype_new_f32(), wasm_valtype_new_f32());
        break;
      case 2:
        ty = wasm_functype_new_2_1(wasm_valtype_new_f32(), wasm_valtype_new_f32(),
                                   wasm_valtype_new_f32());
        break;
      default:
        ty = wasm_functype_new_3_1(wasm_valtype_new_f32(), wasm_valtype_new_f32(),
                                   wasm_valtype_new_f32(), wasm_valtype_new_f32());
        break;
    }
    wasmtime_error_t* err = wasmtime_linker_define_func(
        linker, "env", 3, e.symbol, std::strlen(e.symbol), ty,
        env_libm_callback, &e, nullptr);
    if (err) { wasmtime_error_delete(err); continue; }
    ++registered;
  }
  return registered;
}

// ---------------------------------------------------------------------------
// 预检：这个 env 符号宿主能不能满足？
//   kEnvKnown    —— 已注册，可满足
//   kEnvUnsup    —— 已知但签名不兼容（拒绝加载，报"不支持"）
//   kEnvUnknown  —— 完全未知（拒绝加载，报"未知符号"）
// ---------------------------------------------------------------------------
enum EnvSymbolStatus { kEnvKnown, kEnvUnsupported, kEnvUnknown };

inline EnvSymbolStatus classify_env_symbol(const char* symbol) {
  for (size_t i = 0; i < kEnvLibmCount; ++i)
    if (std::strcmp(kEnvLibmTable[i].symbol, symbol) == 0) return kEnvKnown;
  for (size_t i = 0; i < kEnvLibmUnsupportedCount; ++i)
    if (std::strcmp(kEnvLibmUnsupported[i], symbol) == 0) return kEnvUnsupported;
  return kEnvUnknown;
}

}  // namespace errasynth
