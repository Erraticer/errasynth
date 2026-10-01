# wasmtime (vendored, C API)

The WebAssembly runtime ErraSynth uses to run user modules. Linked **statically**
into the plugin, so nothing extra ships beside the VST3/Standalone.

| | |
|---|---|
| Version | **49.0.1** (`WASMTIME_VERSION` in `include/wasmtime.h:232`) |
| Upstream | https://github.com/bytecodealliance/wasmtime |
| Build used | `wasmtime-v49.0.1-x86_64-windows-c-api.zip` |
| Licence | Apache-2.0 WITH LLVM-exception — see `LICENSE` in this directory |

## What has to be here

```
third_party/wasmtime/
    include/          # copied from the release zip, unchanged
    lib/wasmtime.lib  # the STATIC library (~84 MB), NOT wasmtime.dll.lib
    LICENSE
```

`lib/wasmtime.lib` is **gitignored** (`.gitignore` has `*.lib` — the repo does
not carry binary libraries), so a fresh clone has to fetch it:

```bash
curl -L -o wt.zip \
  https://github.com/bytecodealliance/wasmtime/releases/download/v49.0.1/wasmtime-v49.0.1-x86_64-windows-c-api.zip
unzip wt.zip
cp -r wasmtime-v49.0.1-x86_64-windows-c-api/include third_party/wasmtime/
cp    wasmtime-v49.0.1-x86_64-windows-c-api/lib/wasmtime.lib third_party/wasmtime/lib/
```

On a network that cannot reach GitHub, prefix the URL with a mirror such as
`https://ghfast.top/` (that is how the copy in this tree was obtained).

## Two things that are easy to get wrong

**Take `lib/`, not `min/`.** The release ships a second, smaller build under
`min/`. Its headers are byte-identical apart from `wasmtime/conf.h`, but that one
file is decisive: `min` undefines `WASMTIME_FEATURE_CRANELIFT` **and**
`WASMTIME_FEATURE_WINCH`, and `wasmtime/module.h:31` gates the entire
`wasmtime_module_new` family on `WASMTIME_FEATURE_COMPILER`. So with `min/` the
module API does not exist at all and no `.wasm` can ever be loaded — the failure
is a compile error in our code, not a runtime one, which is at least honest.

**Link the `.lib`, not the `.dll.lib`.** `lib/` contains three files:
`wasmtime.lib` (84 MB, static), `wasmtime.dll` (22 MB) and `wasmtime.dll.lib`
(208 KB, the import library for the DLL). Linking the DLL would mean shipping
`wasmtime.dll` next to the plugin and trusting the host's loader to find it — for
a VST3 that is a deployment problem with no upside. The static library costs
link time and nothing at runtime.

## Why the headers need two macros emptied

`CMakeLists.txt` compiles ErraSynth with `WASM_API_EXTERN=` and
`WASI_API_EXTERN=` defined. Without them the headers expand to
`__declspec(dllimport)`, which does not match a static library. This is what the
wasmtime C API's own build documentation prescribes for a static link.
