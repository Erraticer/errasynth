# onnxruntime — the ONNX runtime the Syntheon engine runs on

| | |
|---|---|
| Version | 1.23.2 (win-x64, CPU execution provider only) |
| Licence | **MIT** — see `LICENSE` |
| Upstream | <https://github.com/microsoft/onnxruntime> |
| What is here | `include/` (the C API headers the build compiles against) and `lib/onnxruntime.dll` (18 MB, the runtime itself) |

## Why only the DLL and not the import library

The plugin does not link against `onnxruntime`. `Source/SynthMatch/OrtRuntime.cpp`
opens the DLL with `LoadLibrary` and resolves the one exported symbol it needs,
`OrtGetApiBase`, then asks that for the versioned API table.

That is the same shape as `third_party/wasmtime`'s use of the wasm C API, and it
is chosen for one reason: **a missing DLL has to be a degraded feature, not a
broken plugin.** If this were a link-time dependency and the file were absent,
the host would fail to load ErraSynth at all and report something that does not
name the cause — the user would see "plugin failed to load" with no hint that one
file next to it is missing. With `LoadLibrary`, MATCH says "engine unavailable"
and every other tab works.

## Why the DLL is copied next to each binary rather than compiled in

`onnxruntime.dll` is 18 MB and the CREPE model beside it is 85 MB. Binary data
would be mapped into the address space as part of the module, so every instance
of the plugin in every host would pay for it whether or not anyone opened MATCH.
The CMake build copies both next to each format's binary instead — see the
"Syntheon models" block at the end of `CMakeLists.txt`.

## Version pinning

The DLL and the headers must be from the same release: the headers declare the
API version the plugin compiles against (`ORT_API_VERSION`), and
`OrtRuntime::ensureLoaded` refuses a DLL whose `GetApi` returns null for it,
naming both numbers in the error. Mixing a new DLL with old headers does not
silently misbehave — it fails to load, at that check.

## Refresh

Download `onnxruntime-win-x64-<version>.zip` from the upstream releases page and
take `include/*.h` and `lib/onnxruntime.dll`. Nothing else in it is used: no
`.lib`, no providers, no test binaries.
