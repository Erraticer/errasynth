# ErraSynth 0.4.30 · macOS 13+ · Beta 1

[Downloads / 下载](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30-macos-beta.1) · [Tagged source / 对应源码](https://github.com/Erraticer/errasynth/tree/v0.4.30-macos-beta.1) · [Build guide / 构建说明](https://github.com/Erraticer/errasynth/blob/v0.4.30-macos-beta.1/docs/MACOS_BUILD.md) · [Release notes](https://errasynth.pages.dev/changelog/#macos) · [更新日志](https://errasynth.pages.dev/zh/changelog/#macos)

Choose **arm64** for Apple Silicon or **x86_64** for Intel. Each ZIP contains the instrument and FX as standalone apps, VST3 bundles and Audio Units. Compare `shasum -a 256` for your file with the release checksum table. Extract to a new folder and keep each bundle intact. The builds use ad hoc signatures and lack Developer ID signing and Apple notarization. If macOS blocks a file, stop and report the message.

Apple Silicon 选 **arm64**，Intel 选 **x86_64**。用 `shasum -a 256` 核对下载文件和发布页校验表，解压到空目录。乐器和效果器各有独立版、VST3 和 AU。先在空白工程试用，保留完整程序包。系统提示拦截时请停止并记录提示，不要关闭系统安全保护。

## External control / 外部控制

Playing does not require Python. For a local client, use a working **Python 3.10+** and the instrument’s `Contents/Resources/AgentBridge/tools/errasynth_mcp.py`. FX has no second copy. Check `python3 --version` before configuring the client. The panel can find a path that is only a developer tools stub. A sandboxed host may hide sessions.

演奏无需 Python。外部控制需让可信客户端执行本机 Python 3.10+、读取乐器包内脚本并连接本机实例。先查解释器版本，路径存在并不保证能执行。重开后重新核对产品、端口和实例 ID。FX 沿用乐器脚本。没有 Windows 乐器的 CHECK & COPY、离线草稿进程或音频转 MIDI。

For FX, configure MCP from the instrument, then use **COPY PROMPT** on the intended FX instance. If the panel only offers an existing MCP connection, check the instrument’s full bundle and the selected interpreter.

控制 FX 时，可先用乐器配置 MCP，再回到目标 FX 实例点 **COPY PROMPT**。若面板只提示使用已有 MCP，请检查乐器包是否完整、所选解释器是否可运行。

## Native build / 原生构建

Use the matching architecture’s source archive, its `START.md` and the [tagged instructions](https://github.com/Erraticer/errasynth/blob/v0.4.30-macos-beta.1/docs/MACOS_BUILD.md). From its root on a native Mac with Xcode command line tools, CMake, Ninja and Python 3.10+, run `bash build-macos.sh --verify` first. The full build uses `bash build-macos.sh --jobs 2 --fx --all-formats --probes --fetch`. The fetch step can download the pinned Wasmtime C API.

请用对应架构的源码包，在全新目录按标签说明构建。自动检查覆盖范围以本次发布记录为准。VST3 测试宿主和 AU 文件检查不能证明 AU 注册成功、真实 DAW 兼容或硬件工作正常。

## Earlier releases / 历史版本

[0.4.15 Beta 1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.15-macos-beta.1) is Apple Silicon only. Keep original presets because saving in that beta drops embedded MIDI and tags. 该旧版不播放内嵌示范，编辑请另存新文件。

[Historical build notes / 早期构建记录](https://github.com/Erraticer/errasynth/blob/bcde8b5c7e20feb545cbc36294b2df0036323451/docs/MACOS_BUILD.md) apply to an older source layout.

<details>
<summary>Archive only · 060610c macOS · 历史记录，不适用于 0.4.30</summary>

> These earlier instructions do not apply to the current packages. Keep platform security protections enabled.
> 以下内容仅供旧版查阅。请勿按旧步骤改变安全设置。

# macOS 端构建与打包 —— 操作指导

> **适用坐标**：`060610c`（2026-10-15），外加本轮 `build-macos.sh` 的**树根修复**
> （见第 6 节第 1 条：脚本 441 → 449 行，本文件已按新行号重算）。
> 行号会漂，改动源码或脚本后请重跑文末的引用校验。
>
> **一句话状态**：本机（Windows）**产不出 Mac 二进制**。这条链路交付的不是一个 Mac 二进制，
> 而是「让别人的 Mac 替你产出」的两件东西 —— 一个**构建环境包** + 一个**一键构建脚本**。
> ⚠️ **这套东西从未在真 Mac 上编译过一次。** 预期要 2–4 轮才过，这是内测包的意义。

---

## 0 速览

| 你要做的事 | 在哪做 | 关键文件 | 怎么证明没坏 |
|---|---|---|---|
| 打「构建环境包」发给有 Mac 的人 | 本机（Git Bash） | `pack-macos-source.sh:1-440` | 脚本自带的**两项回读自检**（必需 9 条 / 禁止 8 条） |
| 第 2–4 轮：只把改过的源码发过去 | 本机（Git Bash） | `pack-macos-source.sh:229-307` | 自检 + 454 条可读条目，**2.7 MB** 而不是 68 MB（见 2.4） |
| 在 Mac 上一键构建 | 对方的 Mac | `build-macos.sh:1-449` | 第 7 段产出 `out/ErraSynth-macOS-<arch>.zip` |
| 让 Mac 认出插件 | 装插件的 Mac | 包内 `README.txt`（由 `build-macos.sh:310-404` 生成） | 三条 `xattr` 命令 |
| 环境变量：wasmtime 走镜像 | 对方的 Mac | `build-macos.sh:46` | GitHub 被墙时的唯一开关 |

**什么不能动**：

- `patches/vital-errasynth.patch` —— `build-macos.sh:179-184` 靠它生成引擎树，删了包直接废。
- 请用 JUCE 8.0.6 配合本次检出中的 `patches/juce-errasynth.patch`。补丁覆盖 VST3 的宿主输入、MIDI 映射、UTF-8 名称及退出清理。CMake 会检查 VST3 接口，旧环境包若报错，请在干净的 8.0.6 副本上重新应用本次补丁。
- 别往包里塞 `vst3sdk/` —— 零引用、498 MB 死重量，见 `build-macos.sh:17-19`。

---

## 1 现状与约束

### 1.1 本机为何产不出（三条硬阻塞，实测）

| 阻塞 | 实测结果 | 能否绕过 |
|---|---|---|
| 无 Apple 工具链 | `clang` / `xcrun` / `xcodebuild` / `osxcross` 全空，无 Xcode | ✗ |
| macOS SDK 不可再分发 | Apple 许可禁止，且本机根本没有 | ✗ |
| wasmtime 静态库只有 Windows 版 | `third_party/wasmtime/lib/` 只有 x86_64-windows 的 `.lib` | ✓ 见下 |

第 3 条可绕：`build-macos.sh:125-147` 会自己从 GitHub 下载对应架构的 macOS 静态库，
版本 pinned 在 `build-macos.sh:46`。前两条绕不过。

### 1.2 两条路线

| 路线 | 成本 | 何时选 |
|---|---|---|
| **朋友的 Mac**（当前） | 对方一次 20–40 分钟 | 内测、一次性、要快 |
| 云端 macOS CI | **公开仓库**标准 runner 免费；私有仓库 macOS 按 10 倍扣免费额度 | 要反复构建、要可复现 |

两条路跑的是**同一个** `build-macos.sh`，所以本机侧的准备工作是共用的。

### 1.3 数据流

```
本机（Windows）                           对方的 Mac
pack-macos-source.sh                      解压
  ├─ opensynth/   ← git archive HEAD      build-macos.sh 七段
  ├─ JUCE/        ← 工作树（含 fork 补丁）    0 平台检查   → 1 工具链
  ├─ vital-src/   ← 工作树                  2 目录检查   → 3 下载 wasmtime 静态库
  ├─ build-macos.sh                         4 setup-vital.sh 生成引擎树
  ├─ BUILD-ON-MAC.txt                       5 cmake configure
  └─ .revision.txt                          6 编译（20–40 min）
        ↓                                   7 打包 → out/
  errasynth-macbuild-<hash>-<date>.tar.gz
```

---

## 2 本机侧：打环境包

```bash
./pack-macos-source.sh                       # 落到 ${HOME}/Desktop
./pack-macos-source.sh --opensynth-only      # 只打源码增量包（第 2 轮起，见 2.4）
./pack-macos-source.sh --out=/d/somewhere    # 换目标目录
./pack-macos-source.sh --from-worktree       # 打包工作树（不推荐，见 2.1）
```

**期望值**（`ac8d393` 实测）：约 **67 MB** 的 tar.gz、**8000+** 条可读条目，
最后一行是 `Send that one file. Nothing else is needed.`，退出码 `0`。

### 2.1 关键设计：从**提交**导出，不是从磁盘

`pack-macos-source.sh:169-170` 用 `git archive HEAD`，这是刻意的，不是细节：

- 这棵树是**多会话共享**的。走磁盘会把别的会话的半成品一起发给对方 ——
  本次实践中真的撞到过（一个 +398 行的未提交头文件差点被带进包），
  而 `.revision.txt` 却写着某个 commit ⇒ **版本号会撒谎**。
- 从提交导出顺带把 `.git` 和所有 gitignore 路径（`build/`、`releases/`、`_ws/`、
  `third_party/wasmtime/lib/`）免费排除掉。

`--from-worktree`（`pack-macos-source.sh:133-157`）是逃生口，会在 `.revision.txt` 里
注明 `working tree (NOT a clean commit)`，包名也多带 `-worktree` 后缀（`pack-macos-source.sh:93-101`）。

### 2.2 排除项

| 排除 | 原因 | 依据 |
|---|---|---|
| `vst3sdk/` 498 MB | 零引用；JUCE 8 自带 VST3 SDK | `build-macos.sh:17-19` |
| `site/` | 网站，已跟踪但不是插件的一部分 | `pack-macos-source.sh:159-170`（pathspec） |
| `third_party/vst2sdk/` | 已跟踪的两个文件；Mac 永不问 VST2 | `pack-macos-source.sh:163-167` |
| `build*` / `_ws` / `releases` / `_zt_scratch` | 6.6 GB 本地残渣（`build-ninja` 单独 633 MB） | `pack-macos-source.sh:139-156` |
| wasmtime 的 `.lib` / `.dll` | Mac 端自取 `.a` | `pack-macos-source.sh:155-156` |

### 2.3 ⚠️ 两处已知限制

1. **包内仍带作者路径。** 头部注释已改成如实描述（`pack-macos-source.sh:48-54`）：
   `CMakeLists.txt`、`docs/`、`patches/README.md` 里有本机路径与用户名，
   而 `patches/` 是 `setup-vital.sh` 的必需输入、删不得。
   本机路径最密集的 `guides/` 与 `WS_E_*` 工作文档已于 2026-12-06 归档进不入库的
   `_notes/`；残留的这些多是运行期真值（短路径、探针 exe、安装路径），见
   `_notes/docs/OPEN_SOURCE_AUTHORING.md:88`。
   **对内测无妨，但不等于把树清干净了** —— 公开分发前这条债要还。

2. **自校验失败会直接退出。** `pack-macos-source.sh:411-438` 两项检查任一不过就 `die`。
   这是有意为之：上一版脚本的 `--exclude` 模式**全是空操作** —— 写的是
   `--exclude='./opensynth/build'`，而 tar 存的成员名是 `opensynth/build`（无 `./` 前缀），
   匹配不上 ⇒ `releases/`（5.9 GB）和 `build-ninja/`（633 MB）全进了包，
   产出 1.09 GB 的 tar。**列排除项要真的量，别照抄。**

### 2.4 增量包：第 2 轮之后走这条路

```bash
./pack-macos-source.sh --opensynth-only      # 约 2.7 MB
```

同一棵树，但只装 `opensynth/` + `build-macos.sh` + `.revision.txt`：实测 **2.7 MB / 454 条条目**。
全量包仍是 68 MB —— 这个模式解决的是**次数**，不是体积。

**为什么必须要有它。** 本文开头那句「预期要 2–4 轮才过」是这条链路的正常成本，而
`JUCE/`（包内 85 MB）和 `vital-src/`（包内 185 MB）在这几轮里**一个字节都不会变**。
每轮重发那 68 MB，是在反复寄同一份不变的 287 MB —— 聊天软件里 2.7 MB 是秒传，68 MB 不是。

**对方怎么用**（包内 `UPDATE-ON-MAC.txt` 已写全）：

```bash
cd errasynth-macbuild
rm -rf opensynth          # 不能省
tar -xzf ~/Downloads/errasynth-src-<hash>-<date>.tar.gz
./build-macos.sh
```

`rm -rf opensynth` 不省的理由：新提交若删过文件，解压覆盖会把旧文件留在原地，
编出来的是**两个版本的混合体**，而且没有任何迹象。删了它**不会**丢 `build-macos/`
（编译树在上一层 `errasynth-macbuild/build-macos`），所以重编仍是**增量**，
不是再来一次 20–40 分钟。

**代价是包不完整**，只能覆盖进一棵已解压的全量树。所以它的命名是
`errasynth-src-…` 而不是 `errasynth-macbuild-…`，包里没有 `BUILD-ON-MAC.txt`，
自检会**明令禁止**出现 `JUCE/`、`vital-src/`、`BUILD-ON-MAC.txt`
（`pack-macos-source.sh:288-302`）—— 发错包时当场炸，而不是让对方在 Mac 上
编译到一半才发现源码树是拼的。

**两个模式共用同一份排除规则**（`stage_opensynth()`，`pack-macos-source.sh:131-172`）。
这是有意抽出来的：排除项是这条链路里**唯一悄悄出过错**的地方（`--exclude` 带 `./` 前缀
匹配不到任何东西，6.5 GB 就这么混进包），两份拷贝就是两次出错机会。

---

## 3 Mac 侧：一键构建

```bash
cd errasynth-macbuild
./build-macos.sh
```

`./build-macos.sh` 在**解压出来的那一层**跑；进 `opensynth/` 里跑同样有效 ——
包根那份是副本，它会自己 `exec` 进 `opensynth/`（见第 6 节第 1 条）。
走 GitHub 仓库同步（`_notes/docs/MACOS_HANDOFF_FRIEND.md` 第 7 节）时，就在 `opensynth/` 里跑。

| 参数 | 作用 | 依据 |
|---|---|---|
| （无） | 按本机架构构建并打包 | `build-macos.sh:42-46` |
| `--universal` | arm64 + x86_64 通用包（下载两份 wasmtime 并 `lipo` 合并） | `build-macos.sh:149-170` |
| `--build-only` | 编译完就停，不打包 | `build-macos.sh:225-229` |
| `--clean` | 先删构建树 | `build-macos.sh:189-192` |
| `--help` | 打印头部注释 | `build-macos.sh:53-56` |

环境变量：`ERRA_WASMTIME_MIRROR=https://ghfast.top/`（GitHub 被墙时用，
读取点 `build-macos.sh:46`，使用点 `build-macos.sh:134-139`）。

### 3.1 七段流程与期望值

| 段 | 行 | 期望输出 |
|---|---|---|
| 0 平台 | `build-macos.sh:68-73` | 非 Darwin 直接 `die`（提示 Windows 用 `pack-release.sh`） |
| 1 工具链 | `build-macos.sh:75-100` | 缺 `cmake`/`ninja` 时给 `brew install cmake ninja` |
| 2 源码树 | `build-macos.sh:102-117` | 打印 JUCE 与 vital-src 路径、工厂模块数（正常为 `4`） |
| 3 wasmtime | `build-macos.sh:119-172` | 落到 `third_party/wasmtime/lib/libwasmtime.a`（约 80 MB） |
| 4 引擎树 | `build-macos.sh:174-186` | 跑 `scripts/setup-vital.sh`；失败时回显日志末 30 行 |
| 5 configure | `build-macos.sh:188-211` | `-DCMAKE_OSX_ARCHITECTURES` + `-DVITAL_SRC=<生成的引擎树>` |
| 6 编译 | `build-macos.sh:213-223` | **首次 20–40 分钟**（JUCE + vital + 插件全量编译） |
| 7 打包 | `build-macos.sh:231-439` | `out/ErraSynth-macOS-<arch>.zip` |

### 3.2 产物

```
out/ErraSynth-macOS-<arch>/
    ErraSynth.vst3           VST3  —— Ableton / Reaper / FL / Studio One / Cubase / Bitwig
    ErraSynth.component      AU    —— Logic / GarageBand（只读 AU）
    ErraSynth.app            独立版 —— 不需要 DAW
    licences/                8 份   —— build-macos.sh:268-280
    VERSION.txt              —— build-macos.sh:298-308
    README.txt               安装说明，含 xattr 三条命令 —— build-macos.sh:310-404
    SOURCE.md                GPLv3 源码指向 —— build-macos.sh:406-432
```

工厂模块被塞进**每个 bundle 的 `Contents/MacOS/Modules/`**（`build-macos.sh:249-263`），
不是包根目录。原因：插件靠 `dladdr` 问「我是从哪个文件加载的」再找旁边的 `Modules/`
（`Source/PluginProcessor.cpp:1348-1362`）。

---

## 4 平台适配清单

本次 macOS 移植 = **CMakeLists.txt 9 处** + **5 个源文件里的分支**。

### 4.1 CMakeLists.txt（9 处）

| # | 位置 | 改了什么 | 为什么 |
|---|---|---|---|
| 1 | `CMakeLists.txt:18-26` | `VITAL_SRC` 可覆盖（环境变量 → Windows 默认 → 其他平台默认兄弟目录） | Windows 必须写死绝对路径（深层路径会撞 obj 文件名上限） |
| 2 | `CMakeLists.txt:36-47` | 格式集按平台分化；`juce_set_vst2_sdk_path` 只在非 APPLE 时调用 | VST2 头是 Steinberg 私有，Mac 侧不需要也不能带 |
| 3 | `CMakeLists.txt:63-66` | `FORMATS ${ERRA_PLUGIN_FORMATS}` + 新增 `AU_MAIN_TYPE` | 不设 `AU_MAIN_TYPE` 时 JUCE 把 AU 注册成**效果器**，Logic 永远不列出 |
| 4 | `CMakeLists.txt:523-527` | `__SSE2__=1` 加 `if(MSVC)` 守卫（层定义） | Apple clang 在 x86_64 自己定义；**arm64 定义了会走 CPU 没有的 SSE 路径** |
| 5 | `CMakeLists.txt:756-761` | 同上，改成 target 级 | 同 4 |
| 6 | `CMakeLists.txt:820-824` | wasmtime 库名按平台（Windows `.lib` / 其他 `libwasmtime.a`） | 文件名不同，写进错误信息能省一轮猜 |
| 7 | `CMakeLists.txt:856-860` | 8 个 Windows 系统库（`ws2_32`…`sapi`）包进 `if(WIN32)` | macOS 无这些库 |
| 8 | `CMakeLists.txt:872-880` | `/MAP` 循环包进 `if(MSVC)` | `/MAP` 是 MSVC 链接器选项；`WavetableFaultTrap.cpp` 同理降级 |
| 9 | `CMakeLists.txt:456-468` | `ErraSynthAgentTests` 自定义 target 包进 `if(WIN32)` | 它靠 PowerShell，Mac 上跑不了；宁可不存在，也别留个跑不了的 target |

### 4.2 源文件（5 个）

| 文件 | 位置 | 改了什么 |
|---|---|---|
| `Source/ErraTrace.cpp` | `Source/ErraTrace.cpp:393`（macOS 分支起点，注释原文 *"the narration, without the thread table"*）/ `Source/ErraTrace.cpp:517-527`（日志目录）/ `Source/ErraTrace.cpp:429-432`（`currentThreadId`） | 保留 Windows 全部（含线程表、看门狗）；新增 macOS 分支：**保留逐行叙事**（「卡在哪一步」的关键），**去掉线程表**（`CreateToolhelp32Snapshot`/`GetThreadTimes` 无对等物，理由见 `Source/ErraTrace.cpp:16-17`）。日志目录改 `~/Library/Logs/ErraSynth/`，其他平台 `~/.local/state/ErraSynth/`；`currentThreadId()` 改用 `std::hash<std::thread::id>`（不需要 pthread） |
| `Source/ControlServer.cpp` | `Source/ControlServer.cpp:29`（含 include 分支）/ `Source/ControlServer.cpp:44-47`（函数分支） | 非 Windows 的 `currentProcessId()` 从 `return 0` 改成 `::getpid()`。**返回 0 会让多实例共用 discovery 文件** —— 独立版与 DAW 里的插件会互答对方的查询 |
| `Source/PluginProcessor.cpp` | `Source/PluginProcessor.cpp:47`（include）/ `Source/PluginProcessor.cpp:1348-1362`（`dladdr` 分支） | 工厂模块目录：Windows 用 `GetModuleHandleEx`，macOS 用 `dladdr`。两者都拿「本函数自己的地址」去问「这个地址在哪个文件里」，落到 `Contents/MacOS/Modules` |
| `Source/ui/ModDrag.h` | `Source/ui/ModDrag.h:10-12`（include）/ `Source/ui/ModDrag.h:87-91`（函数分支） | 非 Windows 分支 `#include <unistd.h>`（**必须在命名空间外**，因为 `currentProcessId()` 在 `namespace osui::moddrag` 内部）+ `::getpid()`。pid 进了文件名，常量会让两个实例把各自的矩形混进同一个文件 |
| `Source/ui/WavetableFaultTrap.cpp` | `Source/ui/WavetableFaultTrap.cpp:13` | SEH 是 MSVC 专有 ⇒ 整体包进 `#if defined(_WIN32)`，`#else` 降级为「直接调用、无从捕获」。`#include "WavetableFaultTrap.h"` 移到 `#if` **之前**（头本身平台无关） |

---

## 5 安装与分发

### 5.1 三种格式落到哪

| 格式 | 目标目录 | 给谁用 |
|---|---|---|
| `ErraSynth.vst3` | `~/Library/Audio/Plug-Ins/VST3/` 或 `/Library/Audio/Plug-Ins/VST3/` | 绝大多数宿主 |
| `ErraSynth.component` | `~/Library/Audio/Plug-Ins/Components/` 或 `/Library/…/Components/` | Logic / GarageBand |
| `ErraSynth.app` | 任意位置 | 独立运行 |

**必须整个文件夹拷贝**（bundle 不是文件）。拷错目录 = 永远不出现：
`.vst3` 放 Components 里看不到，`.component` 放 VST3 里也看不到。

### 5.2 拦路的不是「没签名」，是 quarantine

| 机制 | 是什么 | 怎么解 |
|---|---|---|
| 没签名 / 未公证 | 没买 $99/年开发者账号 | 本身不阻止加载（多数宿主照常） |
| `com.apple.quarantine` 扩展属性 | macOS 给**下载来的**文件打的标记 | `xattr -dr` 删掉即可 |

```bash
# 装在 /Library（所有用户）
sudo xattr -dr com.apple.quarantine /Library/Audio/Plug-Ins/VST3/ErraSynth.vst3
sudo xattr -dr com.apple.quarantine /Library/Audio/Plug-Ins/Components/ErraSynth.component

# 装在 ~/Library（只有自己，不需要 sudo）
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/ErraSynth.vst3
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/ErraSynth.component
```

**每种格式各有自己的 quarantine 属性，要各跑一次。**
这些命令已写进包内 `README.txt`（`build-macos.sh:351-370`），对方不需要来问你。

⚠️ **系统设置里的「仍要打开」对插件不可靠** —— 那个按钮是给 Finder 里双击的 app 用的，
不是给宿主加载的插件用的（`build-macos.sh:324-326` 已注明）。

$99/年买的不是「能不能用」，而是「用户要不要动手」。

---

## 6 失败排查表

| 现象 | 真因 | 处置 |
|---|---|---|
| `ERROR: This script builds the macOS plugin and only runs on macOS` | 在非 Mac 上跑了 | 正常拦截，见 `build-macos.sh:70-73` |
| `JUCE is missing from <root>/JUCE` | 缺少 JUCE 目录 | 解压 JUCE 8.0.6 并应用同一提交的 `patches/juce-errasynth.patch` |
| configure 阶段报找不到 `libwasmtime.a` | 第 3 段下载失败/被截断 | 加 `ERRA_WASMTIME_MIRROR` 重跑；检查 `$ROOT/.wasmtime-dl/` |
| 编译报 `algorithm: No such file or directory` 且**全项目同时挂** | 工具链/环境问题，**不是代码问题** | 先确认 `xcode-select -p` 有输出 |
| 链接报 SSE 相关符号 | ARM64 上误定义了 `__SSE2__` | 检查 `CMakeLists.txt:523-527` 的 `if(MSVC)` 守卫是否还在 |
| Logic 里找不到插件 | AU 被注册成效果器 | 检查 `CMakeLists.txt:63-66` 的 `AU_MAIN_TYPE` |
| 宿主里没有插件，但文件确实拷进去了 | `quarantine` 没清 | 见 5.2，**每种格式各跑一次** |
| 插件起来了但模块列表是空的 | `Modules/` 没跟着 bundle 走 | 工厂模块必须在 `Contents/MacOS/Modules/`，见 3.2 |
| `VERSION.txt` 里 `git commit: unknown` | 包里没有 `.git` | `build-macos.sh:285-289` 会回退读 `.revision.txt`；确认包里有它 |
| 环境包体积异常大（>500 MB） | 排除项没生效 | 对照 2.2 逐条量；`git archive` 无 `--exclude`，要用 pathspec，见 `pack-macos-source.sh:159-170` |

### 脚本里已修掉的五类坑（改脚本时别改回去）

| 坑 | 症状 | 修法 |
|---|---|---|
| **脚本副本被放到树根**：`pack-macos-source.sh` 会把 `build-macos.sh` 复制到**包根**一份，而脚本用 `ROOT="$HERE/.."` 定位树根 | 从包根跑 ⇒ `no CMakeLists.txt in <包根>` —— **报错把「少 `cd` 一层」说成「包坏了」**，而 `BUILD-ON-MAC.txt` 教读者的正是这个位置。实测：从包根跑死在 `build-macos.sh:104`；进 `opensynth/` 跑则 `JUCE` / `vital-src` 全部找到 | 脚本自己识别位置：`$HERE` 无 `CMakeLists.txt` 而 `$HERE/opensynth/` 有 ⇒ `exec` 进去，见 `build-macos.sh:32-38` |
| 命令替换里做失败判定：`$( [ x ] && echo y )` | 在 `set -e` 下**脚本直接被杀**，且没有报错 | 改成 `if`，见 `pack-macos-source.sh:89-96` |
| 赋值里带管道：`$(sed … \| head -1)` | `pipefail` 下 `head` 提前关管道会带走整个脚本 | 改用 `awk`，见 `build-macos.sh:291-296` |
| `tar --exclude` 模式带着 `./` 前缀 | **全是空操作**（成员名没有 `./`），悄悄把 `releases/` 打进包 | 量实际成员名，见 `pack-macos-source.sh:135-138` |
| 数组用 `-f` 判定：`[ ! -f "$ARR" ]` | 对数组无意义，恒真/恒假 | 用 `${#ARR[@]}`，见 `build-macos.sh:164` |

---

## 7 已知未决 / 风险

| # | 项 | 状态 |
|---|---|---|
| 1 | **9 处适配从未在真 Mac 编译过** | 全部为**推断**，未经编译器验证 |
| 2 | `AU_MAIN_TYPE kAudioUnitType_MusicDevice` | 推断；若 Logic 仍不列，查这里 |
| 3 | `dladdr` 分支（`Source/PluginProcessor.cpp:1348-1362`） | 推断；未验证 bundle 内路径解析 |
| 4 | wasmtime macOS 库名 `libwasmtime.a` | 推断（按上游 release 命名），首次下载即可证伪 |
| 5 | `ErraTrace.cpp` 的 macOS 分支 | 去掉了线程表 ⇒ **Mac 上拿不到线程级停顿信息**，只有逐行叙事 |
| 6 | 环境包带作者路径 | 见 2.3 第 1 条，公开分发前必须闭合 |
| 7 | `SOURCE.md` 的公开下载地址 | 内部测试指向「问给你的人要」；公开发布须补 URL |
| 8 | `AU` 与 `VST3` 的 `Modules/` 落点 | 由 `dladdr` 决定，未实机验证；若模块列表空，先查这里 |
| 9 | **未设 `CMAKE_OSX_DEPLOYMENT_TARGET`** | 建议显式给 `11.0`。arm64 的绝对下限就是 11.0；不设时最低系统版本由 SDK 默认值决定，而那个值随 Xcode 版本漂，你无法预知产物能装在哪些 Mac 上。零成本保险，不是已证的 bug |
| 10 | `JUCE/` 走的是**工作树 tar**，不是 `git archive` | 本仓 `.gitattributes` 的 `* text=auto eol=lf` 因此对它不生效 ⇒ **约 3900 个文件带 CRLF 进包**（实测 2587 个 `i/crlf` + 1326 个 `i/lf w/crlf`）。**已验证不影响构建**：JUCE 里只有 2 个 `.py`（`docs/doxygen/process_source_files.py`、LV2 SDK 的生成脚本），都不在 VST3/AU/Standalone 的构建路径上；`vital-src` 抽查 300 个文件 0 个 CR。属"不干净但不致命"——要清得先 renormalize JUCE fork |
| 11 | 这棵树是**多会话共享**的：`CMakeLists.txt` 与 `Source/ErraTrace.cpp` 在 2026-10-15 被别的会话大改并已提交（前者 +54 行的 git revision 戳，后者 +236 行的 `logDirectory()` / `rotateLogs()` 重构） | **已按内容复核，mac 分支全部无恙**：`logDirectory()`（`Source/ErraTrace.h:118`）与 `rotateLogs()`（`Source/ErraTrace.h:145`）都在头里声明，mac 分支（`Source/ErraTrace.cpp:393-555`）在定义之前调用它们不会报"未声明"；`configure_file` 落在 `${CMAKE_CURRENT_BINARY_DIR}/generated/`（`CMakeLists.txt:334-338`）⇒ 无 `.git` 的包里只是得到 `ERRA_GIT_COMMIT=unknown`（`CMakeLists.txt:315-316` 有兜底），**不硬失败**；全仓已跟踪的 `Source/**.cpp\|h` 里没有未加 `_WIN32` / `JUCE_WINDOWS` 守卫的 Windows-only 文件（唯四命中是 `Source/third_party/zstd/*`，它们用 `_MSC_VER`，误报）。⚠️ 代价：`CMakeLists.txt` 的 **6 条引用因此漂了（已按内容重算）** —— 这正是本文件开头"改动源码后重跑校验"存在的理由 |

---

## 8 速查

```bash
# —— 本机：打环境包（约 68 MB，落 ~/Desktop）。只做一次 ——
./pack-macos-source.sh

# —— 本机：第 2 轮起只发源码增量（约 2.7 MB）——
./pack-macos-source.sh --opensynth-only

# —— 本机：只有这些文件被 mac 改动，改了要重打 ——
# 把 <base> 换成你上次打环境包时的提交（本库就是开发库，sha 直接解析）
git diff --stat <base>..HEAD

# —— 对方 Mac：构建 ——
cd errasynth-macbuild && ./build-macos.sh
ERRA_WASMTIME_MIRROR=https://ghfast.top/ ./build-macos.sh   # GitHub 被墙

# —— 对方 Mac：只想编译不要包 ——
./build-macos.sh --build-only

# —— 验证环境包完整性（自带的，不用另写）——
./pack-macos-source.sh    # 末段 "Verifying" 两项不过会 die
```

### 文档自身的校验

本文所有 `文件:行` 引用可用 `agent-context-doc` 技能自带的 `verify_citations.py` 机器校验：

```bash
python <skill>/scripts/verify_citations.py docs/MACOS_BUILD.md .
```

期望：`引用 N 条，异常 0 条`，且无「裸缩写」告警。**改动源码后重跑一次**，行号漂了它会指出来。

</details>
