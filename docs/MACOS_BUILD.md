# ErraSynth 0.4.24 · Mac 内部源码验证

这份工程包含未合入的 Mac 修改，只供授权开发和测试。没有可安装的 Mac 程序。请解压到新的本地目录，不要覆盖旧树。下列命令均从解压出的 ErraSynth-Mac 目录运行，使用原生终端和原生 Python。建议在单独的测试用户中验证，避免影响已有插件、内容和工程。

## 第一次只构建乐器

准备好 Xcode 或含 macOS SDK、clang++、git、vtool、dsymutil 的开发工具，另需 CMake 3.22+、Ninja、Python 3.9+（建议 3.11+）。不自动安装工具或写入插件目录。Apple Silicon 优先。13.0 是本轮试用的部署目标，最低兼容版本还需验证。

进入新解压的 ErraSynth-Mac。默认只读取本地缓存。从本轮单独提供的离线依赖目录或获准使用的上游取得对应归档，原样放进包根的 deps/。Apple Silicon 只需第一行，Intel 只需第二行，Universal 需要两份。

| [Wasmtime 49.0.1 官方资产](https://github.com/bytecodealliance/wasmtime/releases/expanded_assets/v49.0.1) | 字节 | SHA256 |
|---|---|---|
| wasmtime-v49.0.1-aarch64-macos-c-api.tar.xz | 13008128 | 5dd2eb69091572ff7d6cda38810dc63abd779e7de00025978541578931056de3 |
| wasmtime-v49.0.1-x86_64-macos-c-api.tar.xz | 15038140 | 749f3137b3e07a78a9ed0d07142ddc102825ed2eb6c03c343905e98be9a2c111 |

两个摘要均已对照 [GitHub Releases API](https://api.github.com/repos/bytecodealliance/wasmtime/releases/tags/v49.0.1)。这两个入口属于同一发布方。脚本强制核验大小和内置摘要。旁边如有同名追加 .sha256 的文件，首字段也必须匹配。摘要用于检查内容一致性，未作独立签名认证。

    bash build-macos.sh

这条命令默认离线，只构建本机架构的乐器 Standalone Release。若没有本地依赖，且允许从上游 GitHub 下载，可改用下列命令。仅在显式允许时从 GitHub 获取缺失的文件。下载暂存于本轮目录，校验摘要、版本和 lipo 切片后才写入缓存。已有错误文件会被拒绝并原样保留。失败后请保留日志，使用全新目录和正确归档再试。

    bash build-macos.sh --fetch

没有二进制依赖时，也可先单独运行 bash build-macos.sh --verify，离线核验源码、引擎和 Agent 文档。每次都创建全新的 runs/mac-XXXXXXXX。默认并行度 3，内存不足时加 --jobs 1。切勿把不同运行目录里的文件混用。

## 验收顺序

先执行 `bash build-macos.sh --build-only --jobs 2` 检查独立版编译。需要六个产物和自动探针时执行 `bash build-macos.sh --fx --probes --jobs 2`，仅在测试账户使用。该命令在本地暂存副本上使用临时签名，保留 ModuleKit 源文件、六个工厂模块（含 Tidefold 和 tide_teeth）和吉祥物，不含离线 npm 缓存。默认共享、禁用共享与扩展采样库三个独立进程的结果分别写入 report/reliability-{default,off,expand}.log。扩展模式仍需带真实多分区素材验证。

| 步骤 | 命令 | 检查 |
|---|---|---|
| 1 | bash build-macos.sh | 验证快照、重建 Vital、运行四通道 SIMD、构建乐器应用 |
| 2 | bash build-macos.sh --config RelWithDebInfo --probes | 调试符号及 UUID、54 组模块处理、预设资源保护、离线渲染 A/B/A 和状态恢复 |
| 3 | bash build-macos.sh --all-formats | 乐器三格式，检查 AU 元数据与 VST3 实际类 ID |
| 4 | bash build-macos.sh --fx | 乐器和 FX 各三格式 Release，缺少任意一个都失败 |
| 5 | bash build-macos.sh --fx --config RelWithDebInfo --probes | 两产品、六套符号、预设、离线合成及 FX 信号链测试 |
| 6 | bash build-macos.sh --fx --universal | 备齐两种架构静态库。检查所有可执行文件两种切片，随后在两种 CPU 上各自试音 |

使用 --probes 时会从整理后的乐器应用加载 6 个工厂模块，在 44.1、48、96 kHz 下分别处理 64、256、1024 帧的双声道测试信号。检查非有限值和整体静音。--build-only 模式改为读包内 faust/out。

需要无优化调试时加 --config Debug。--build-only 仅编译，跳过资源整理、签名、符号提取和压缩。--probes 会运行独立测试进程，可能建立应用数据、日志和本地控制端口，限定在测试用户中执行。构建本身不会启动独立应用或 DAW。JUCE 的 VST3 清单生成器会在构建期载入插件。

## 交回哪些信息

先看 report/summary.json 的 result、failed_stage、target、error_type 和 au_results，再看 report/build.log 首个错误。bootstrap 和 manifest 对应启动与清单，toolchain 对应工具链，source 对应源码，simd 对应指令集，dependency 对应 Wasmtime，configure 和 build 对应配置和编译，staging 对应资源和本机测试签名，probes 对应离线测试，installed_plugins 对应插件副本，auval 对应系统 AU 验证。not_run 表示未执行。host_scan 始终标为 manual_pending，真实 DAW 扫描另填 report/host-scan.txt 并单独附上，已压缩的报告不会自动更新。强制中断时以 status.txt 和 build.log 为准。


- 每次脚本结束都会打印本轮 runs/mac-XXXXXXXX/report.tar.gz 的位置。包括失败返回码、完整命令、构建日志，配置成功后还包括版本头。若进程被强制结束，请取 report/build.log。先检查日志中的用户名和本机路径。没有自动上传。
- 成功时 internal/ 放带资源的本机测试副本，internal.zip 是本机留档。签名仅对副本使用 ad hoc，无开发者证书、无公证。禁止外发。build/ 中的原始文件没有完成资源整理。
- 崩溃时保存相同运行目录的 symbols/、internal/ 和 build/。附上触发操作、系统和宿主版本、采样率、块长、运行架构、匹配的 .ips 或 .crash 中 Binary Images 和崩溃线程。宿主崩溃请按宿主进程名查找。用 dwarfdump --uuid 分别核对二进制、dSYM 和报告，UUID 不匹配时重新定位原始产物。
- 卡死时记录时间和最后操作，在活动监视器对相关进程采样，检查 ~/Library/Logs/ErraSynth/shutdown_trace_*.log。确认可分享后只提供相应片段。不要发送 instances 文件、令牌、密钥或客户工程。
- 编译失败先看 build.log 第一处 error 和相邻命令。用 build/compile_commands.json 定位编译参数。调试独立版可用 lldb "runs/本轮目录/internal/ErraSynth.app/Contents/MacOS/ErraSynth" 再执行 run，异常时 thread backtrace all。若系统拒绝调试或加载，保留原始提示并停止该步骤。

## 安装与宿主回归

仅在获准的专用测试账户使用本机生成的 internal/。先直接启动两个 .app。测试插入前关闭宿主，检查用户级及系统级目录是否已有同名产品。不要覆盖已有安装。仅在空白测试环境中，把两个完整 .vst3 放入 ~/Library/Audio/Plug-Ins/VST3/，把两个完整 .component 放入 ~/Library/Audio/Plug-Ins/Components/。保持资源和文件结构不变。遇到系统保护提示即停止并记录。测试后只移走本轮明确新增的副本。

将示例中的 mac-XXXXXXXX 换成生成六个产物的实际目录。下面的命令先比对用户级四个插件与本轮测试副本，再检查签名和 AU。仅运行 --auval 时会测试系统当前注册的版本，不能单独证明扫描了新副本。

    bash build-macos.sh --installed runs/mac-XXXXXXXX/internal --auval

| 产品 | Bundle ID | AU 验证 | VST3 | 音频 |
|---|---|---|---|---|
| ErraSynth | com.erraticer.errasynth | auval -v aumu Opsn Erra | Instrument、Synth | MIDI 输入、立体声输出 |
| ErraSynth FX | com.erraticer.errasynthfx | auval -v aufx Opfx Erra | Fx | 立体声输入输出，验证旁路和输入授权 |

1. 核对用户级安装路径、版本、插件类别、VST3 CID。用 Logic 或 GarageBand 验 AU，用已有的 REAPER 或 Live 验 VST3，正常扫描和重开，不清缓存。记录插件管理器实际路径、扫描失败原因和宿主架构。FX 沿用 aufx，宿主能否路由 MIDI 需逐个验证。
2. 测 44.1/48/96 kHz，64/256/1024 帧。乐器测音符、弯音、延音、停止后静音和重复开关窗口。FX 用已知立体声信号测旁路、左右声道、电平、尾音、离线导出和重开。记录无声、削波、爆音、非有限值、CPU 和崩溃。
3. 验证默认预设、字体、皮肤、调律、6 个工厂模块和 Bobo、Pip。实际加载模块并试音，以便识别宿主对 Wasmtime JIT 的限制。拒绝时保留错误，不调整宿主安全设置。检查编辑器缩放、高分屏、波表编辑和多实例关闭。
4. 复制一份测试预设，覆盖单区、多区 WAV、同名不同音频、中文及空格路径、移动后重开、缺样本报错和旧文件保护。宿主工程保存后退出重开。只用测试素材。应用默认在 ~/Documents/ErraSynth，Vital 另有 ~/Music/ErraSynth 数据目录，分别核对实际读写。
5. 本轮 Mac 关闭 Basic Pitch 转录，Windows SAPI 和打包版 ErraSynthBridge.exe 不可用。控制服务仅监听回环。测试账户启动一个实例后运行 python3 -B opensynth/tools/errasynth.py instances，核实进程和端口后再按 CLI 帮助只读查询。多实例、插件沙盒、MCP stdio 与重启后发现需实测。外部面板显示端口及 Python 连接说明。离线草稿暂不可用。Mac 源码测试可用 python3 -B opensynth/tools/errasynth_mcp.py --version 检查版本，去掉 --version 即为 stdio 入口。只在测试用户中使用，避免把实例卡或凭据打进日志。

## 维护与分发

包内 manifest.json 保存源码和重建后引擎的 SHA256。运行标识由源码基线和清单摘要组成，Mac 修改以 dirty 记录。修改源码后在含 Git 的开发副本重新打完整包，使用 bash pack-macos-source.sh 新路径.tar.gz。旧版覆盖式增量包和 --clean 不适用于本流程。

内部构建未满足分发条件。正式分发前先完成两产品宿主矩阵、ARM 和 Intel 运行验证、依赖摘要及最低系统核验、第三方许可和相应源码审查。单独授权后再准备 Developer ID 身份、时间戳、Hardened Runtime 和最小权限评审，特别验证插件宿主中的 JIT。资源定稿后按内到外签名并验证，选择签名安装包或磁盘映像，按当时平台要求完成公证、装订、系统评估和干净账户安装卸载测试。本包不执行这些分发操作。
