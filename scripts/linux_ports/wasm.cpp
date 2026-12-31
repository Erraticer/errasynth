#include <wasmtime.h>
#include <cstdio>

// (module (func (export "answer") (result i32) i32.const 42))
int main()
{
    const unsigned char code[] = {
        0,97,115,109,1,0,0,0, 1,5,1,96,0,1,127, 3,2,1,0,
        7,10,1,6,97,110,115,119,101,114,0,0, 10,6,1,4,0,65,42,11
    };
    auto* engine = wasm_engine_new();
    if (!engine) return 1;
    wasmtime_module_t* module = nullptr;
    if (wasmtime_module_new(engine, code, sizeof code, &module)) return 2;
    auto* store = wasmtime_store_new(engine, nullptr, nullptr);
    if (!store) return 3;
    auto* context = wasmtime_store_context(store);
    wasmtime_instance_t instance {};
    wasm_trap_t* trap = nullptr;
    if (wasmtime_instance_new(context, module, nullptr, 0, &instance, &trap) || trap) return 4;
    wasmtime_extern_t item {};
    if (!wasmtime_instance_export_get(context, &instance, "answer", 6, &item)
        || item.kind != WASMTIME_EXTERN_FUNC) return 5;
    wasmtime_val_t result {};
    if (wasmtime_func_call(context, &item.of.func, nullptr, 0, &result, 1, &trap) || trap) return 6;
    if (result.kind != WASMTIME_I32 || result.of.i32 != 42) return 7;
    wasmtime_extern_delete(&item);
    wasmtime_store_delete(store);
    wasmtime_module_delete(module);
    wasm_engine_delete(engine);
    std::puts("PASS static Wasmtime JIT i32=42");
}
