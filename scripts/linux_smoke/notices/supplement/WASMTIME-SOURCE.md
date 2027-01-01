# Wasmtime 49.0.1 · Linux x86_64 GNU

ErraSynth uses the full **static** Wasmtime C API with Cranelift from [Bytecode Alliance release v49.0.1](https://github.com/bytecodealliance/wasmtime/releases/tag/v49.0.1), [commit 46c23a87dac1465986a8ad53ba6a7ae49372857b](https://github.com/bytecodealliance/wasmtime/tree/46c23a87dac1465986a8ad53ba6a7ae49372857b). Keep the upstream Apache 2.0 licence with LLVM exception and the supplementary notices. No system Wasmtime installation is required.

| Upstream file | Bytes | SHA256 |
|---|---:|---|
| [wasmtime-v49.0.1-src.tar.gz](https://github.com/bytecodealliance/wasmtime/releases/download/v49.0.1/wasmtime-v49.0.1-src.tar.gz) | 201445354 | 147eef284463082a854138e294df5cd48aef46ee3d9b6b5adb8de482127377c3 |
| [wasmtime-v49.0.1-x86_64-linux-c-api.tar.xz](https://github.com/bytecodealliance/wasmtime/releases/download/v49.0.1/wasmtime-v49.0.1-x86_64-linux-c-api.tar.xz) | 16079004 | 23673625780d920fad2d39550b533484c811ae52ed03bdf81d3abc34f68cb7de |
| lib/libwasmtime.a in that archive | 71554026 | 37db3d72502a3a17709844415f37e9a690a1c7a57ac2f21a1ac2615925a9d41c |

The [official source preparation](https://github.com/bytecodealliance/wasmtime/blob/v49.0.1/ci/build-src-tarball.sh) includes Cargo.lock, .cargo/config.toml and vendor. Preserve hidden files. The release source contains all three test trees at their pinned revisions. No separate submodule checkout is required when using this archive.

| Directory | Revision |
|---|---|
| tests/component-model | [7c676115e93cd7d54c1732d95c54c6a3de7c5ae0](https://github.com/WebAssembly/component-model/tree/7c676115e93cd7d54c1732d95c54c6a3de7c5ae0) |
| tests/spec_testsuite | [0dc0343c9876267d99a7577ed4fc2289406a7869](https://github.com/WebAssembly/testsuite/tree/0dc0343c9876267d99a7577ed4fc2289406a7869) |
| tests/wasi-testsuite | [6345da2237c562d9a94e281332c653b5528fdd52](https://github.com/WebAssembly/wasi-testsuite/tree/6345da2237c562d9a94e281332c653b5528fdd52) |

For a separate C API rebuild use Linux x86_64 GNU, installed Rust and Cargo with the x86_64-unknown-linux-gnu target, a C/C++ toolchain, GNU binutils, CMake, Ninja, tar and Bash. The upstream workspace requires Rust 1.96.0 or later. The supplied static library contains [Rust 1.98.0 markers](https://github.com/rust-lang/rust/tree/88d9e12ae178fab0fb5cc050a94da85685d449ea). From a writable directory with the source archive and companion script, choose a new output name and run

```sh
bash rebuild-wasmtime.sh wasmtime-v49.0.1-src.tar.gz build-49
```

The script uses the [release C API settings](https://github.com/bytecodealliance/wasmtime/blob/v49.0.1/ci/build-release-artifacts.sh) and [upstream CMake entry](https://github.com/bytecodealliance/wasmtime/blob/v49.0.1/crates/c-api/CMakeLists.txt) with Cargo offline and frozen. It writes build-49/c-api and records local hashes. This is an independent recipe. The ErraSynth pilot build verifies the **original** upstream archive and library by digest. A local rebuild may differ. The vendor manifest covers the full workspace. The list includes optional components, other platforms and development tools.

本版本使用官方完整静态 C API。上表源码含 Cargo 依赖、锁文件和三个测试子模块，解压时保留隐藏目录。复建脚本仅生成独立核对件，需事先备好工具链。应用构建仍对官方 C API 归档及静态库执行固定摘要检查。请保留原始许可、补充声明和配套源码。
