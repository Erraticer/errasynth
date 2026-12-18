# ErraSynth 外部 Agent 快速接入

适合能调用 MCP 工具的模型。把下段放进模型的项目指令或首轮提示。具体模型能否连接本地 MCP、读取 WAV 取决于它的宿主。

## 第一次调用

MCP 先用 `list_instances()`。命令行先用 `ErraSynthBridge.exe --discover`。两者都只读。Bridge 1.8 起按返回的 state 选择下一步。

- `ready` 表示只找到一个可用实例。核对预设名后直接查看 patch 里的三个振荡器、调制数量、Pattern 音符数和 workflow，省去重复调用 get_status。
- `choose` 表示找到多个实例。请按用户指定的预设和端口确认目标，不要按 PID 或最新启动时间猜。MCP 每次都传选中项的 target 作为 instance，命令行复用该项 sessionArgs。
- `no_instance` 时先打开独立版或在宿主中加载插件。`busy` 时释放闲置连接。`partial`、`verify`、`retry` 或身份变化时先重新核对目标，暂停写入。
- 旧 Bridge 没有 state 时用 get_status 补齐信息。旧插件缺少实例 ID 时不能使用绑定身份的命令行会话。

仅当 capabilities.strictBatch 为 true 时使用 set_parameters(strict=true, values=...)。严格写入失败后先读回，不能自动降级成部分写入。波表先读 wave_frame 再预览，修改时带上 revision。试听和测量分开描述。

## Bridge 1.8.2 性能监测

Windows 合成器安装版可在 AgentBridge 目录用 PowerShell 7 运行 `./monitor_errasynth.ps1 -Seconds 30`。多实例时追加 `-Port 实际端口`。

在 --discover 返回 callbackMeter=true 后，核对实例。命令行使用已绑定会话追加 `--monitor 30`，一秒刷新一次，30 秒结束时停止本次监测并输出 JSON。支持 1 到 3600 秒。已有监测运行时不会重置它。若进程被强制关闭，可重新连接同一实例并手动 stop。

MCP 使用 performance(instance=T, action="start") 开始新一轮并清零，read 读取，stop 停止并保留结果。仅在用户要求测量时开启。保持音频设备或宿主播放引擎运行，blocks 为零表示尚未收到回调。

loadPct 是累计回调耗时占音频时长的百分比。windowLoadPct 给出最近最多 2048 条样本的 P50、P95、P99，peakLoadPct、worstMs 和 overBudget 覆盖整轮。每块预算按实际帧数和采样率计算。超预算不能证明宿主出现爆音。复音取每块结束时的值，midiBufferMoves 只检查乐器 MIDI 工作缓冲地址变化，不统计所有内存分配。FX 无这两项。

## Bridge 1.8.1 快捷操作

- 命令行以退出码 0 为成功，PowerShell 中调用后立即检查 $LASTEXITCODE。set_parameters 返回已应用的键值表，没有 ok 字段。MCP 检查 isError。
- 命令行会话追加 `--help` 查看工具和预设分类，追加 `--describe save_preset` 查看合法值。氛围 Pad 选择 Pad，细节写进 note。
- 一次调用 `list_parameters(prefixes=["osc_1_", "env_1_"])` 合并参数组，最多八组。已知参数名时直接用 get_parameter 的 names。机架读写和测量依次执行，遇到 PATCH_BUSY 等待后读回，不要自动重放写入。
- 改动前用 `analyze_preset(isolated=true, repeats=3, seconds=4)` 保存返回对象 A。改动后用 `analyze_preset(compareTo=A)`。只读当前实例，不导入预设，不测用户机架。CLI 可将完整对象包在 compareTo 字段内通过 --stdin 传入。
- 按指标检查 comparison.metrics。clear_change 表示在本次样本中区间分离且超过工程阈值。inconclusive 表示不能确认。no_signal 表示一侧全程无有效信号。不要据此评价审美或推断统计置信度。慢速扫表另用单次长音查看 segments。

## Windows 安装版快速连接

安装时可勾选为当前用户注册 ErraSynth 技能，默认关闭。使用 ~/.agents/skills/errasynth。
支持技能和本机命令的助手可以通过 --discover 只读查找实例。无需修改 PATH 或 MCP 配置。
在安装目录打开 PowerShell，用 .\AgentBridge\ErraSynthBridge.exe --skill status 检查注册。
把 status 换成 install 或 remove 即可注册或移除。已有同名或用户修改过的文件会保留。
取消升级时的勾选不会移除旧技能。换账号卸载前请先在原账号执行 remove。
若新对话没有发现技能，重启宿主后重试。能否自动选择技能取决于宿主和模型。

在 AI 页选择 CHAT IN ERRASYNTH，填写服务地址、模型和 API 密钥即可使用内置对话。要使用外部助手，在启动卡或 AI 页选 EXTERNAL AGENT，原有聊天内容会保留。也可以从 SETTINGS → AI AGENT 进入。

**临时连接**  适用于可以执行本机命令的桌面助手。点击 COPY PROMPT，把完整提示粘贴给助手，末尾补充需求，例如“制作从柔和逐渐变亮的波表音色，另存新预设，验证后报告”。不需要给助手 API 密钥。单独发送提示只要求它读取状态。提示包含本机 Bridge 路径和当前实例标识，重开插件后请重新复制。临时命令不开放实时录音。

**长期使用**  适用于支持本地 stdio MCP 的宿主。在外部面板点 TEST CONNECTION，确认 Bridge 可访问当前实例。用 COPY MCP CONFIG 复制配置，将 errasynth 条目合并到宿主的本地 stdio MCP 服务列表，保留已有服务。宿主格式不同可单独填写 command 和 env。重新连接后调用 list_instances，确认目标端口。无需另装 Python。Bridge 由宿主按需启动。测试成功只说明 Bridge 连通合成器。

**仅聊天的模型**  若宿主既不能执行本机命令，也不支持本地 MCP，提示和 Skill 都无法直接控制合成器。可选择内置 API 对话。

VIEW GUIDE 可直接查看本指南。EXPORT SKILL 把 errasynth/SKILL.md 导出到所选的技能父目录，已有同名文件时停止。技能提供操作说明，连接仍需单独配置。支持 Resources 的客户端可按需读取 errasynth://guide/start、wavetable、frames、feedback 和 full，后四项使用同一个 URI 前缀。

## 推荐配置

在 MCP 服务的环境变量中设置 ERRASYNTH_PROFILE=sound，重启服务后即可使用音色设计工具集。文本模型默认只看到 21 个工具，前三个是 list_instances、get_status、wavetable。删除该变量可恢复全量工具。该选项只精简工具发现列表，不改变访问权限。

## 可复制的首轮提示

先调用 list_instances，按预设和用户描述确认目标。宿主里的多个插件可能共用 PID，后续所有调用都传同一个 instance="port:实际端口"。无法分辨时保持只读。优先读 patch，缺少信息再用 get_status 看三个 OSC、调制数量和 Pattern 音符数，不要一开始枚举所有参数。

先确定音源，再调运动。用 wavetable 的 search 搜素材，用返回的相对路径和同一个 library 加载到 oscillator=1、2 或 3。检查 readback、renderChanged 和 frames。只有一个渲染帧时，扫描位置不会产生帧间变化。确认振荡器开启、电平合适，再给 osc_1_wave_frame 接 lfo_1。接线不等于编辑 LFO 曲线。

做变体保留现有路由。新建音色先确认 capabilities.saveSnapshot，再用 save_preset(snapshot=true) 备份到全新 .errasynth 路径（支持硬链接的卷，如 NTFS）。备份内嵌采样，不改当前名称，不含用户模块架。旧版不支持时请勿自动退回普通保存，另存 pattern(action="get") 的完整结果。reset_parameters 仅复位参数。导入约定的 Default 后重新读状态，不假定已清除采样、曲线、路由或旋律。未经要求不要替换 Pattern。

watch 看参数，analyze_preset 测离线单音，listen 收实时插件输出。仅当工具已提供且模型能处理音频时使用 listen。文本模型报告测量值，不声称听过。试听后由用户决定是否保留。保存前后都要核对波表和调制。

## 先试这条波表路径

以下是 MCP 调用示意。T 表示选中实例的 target。写入步骤只在已确认、已备份的目标上执行。查询词是文件路径片段，不是语义搜索。

~~~text
list_instances()
get_status(instance=T)  # 仅在需要完整详情时调用
wavetable(action="search", query="vowel", limit=5, instance=T)
wavetable(action="load", library="errasynth", path=上一步返回的相对路径, oscillator=1, instance=T)
list_parameters(prefix="osc_1_wave_frame", instance=T)
list_modulation_connections(instance=T)
connect_modulation(source="lfo_1", destination="osc_1_wave_frame", amount=0.2, instance=T)
analyze_preset(note=33, velocity=0.8, seconds=2, instance=T)
~~~

- 搜索无结果时换词、换库或指定子目录。支持 errasynth、serum、serum2、vital。用 nextOffset 翻页，count 是当前页数量。旧版 total=null 表示可能只搜索了前 300 条。
- 新工具 wavetable 用 1–3。底层 library 的 slot 用 0–2。保存波表后用 rel 回载。单独保存波表不能替代保存预设。
- renderId 是当前引擎渲染帧的本地内容指纹。它不依赖文件名，也不保证跨平台稳定。frames 是引擎渲染后的数量，可能不同于源文件的帧数。renderChanged=null 表示未验证，false 表示渲染内容相同。
- 先固定音高、力度、时长比较多次离线结果。短音用 fullPeak 和 fullRms。再比较同音高两档力度，检查包络和动态。已有同一路由时优先调整，避免叠加。
- 实时录音要有宿主音频处理和演奏。receivedFrames、signalDetected、ended 分别表示收到帧、PCM 出现非零值、收到结束事件。非零值不代表可感知响度。shortfallFrames 是墙钟预期与收到帧数的差，dropped 是环形缓冲溢出。两者不等价，不能仅凭缺帧诊断宿主。监听时避免并行 analyze、export、transcribe、generate。

## 按频谱选波表，或直接生成

以下功能需要配套的 0.4.6 开发版插件和 MCP 服务。先看 get_status 返回的能力和提示。缺少 waveRank 时按路径搜索，缺少 harmonics 或 lfoShape 时跳过对应操作。T 为已确认的 port:端口号。

~~~text
wavetable(action="search", rank="moving", limit=5, instance=T)
~~~

bright 和 dark 按频谱重心排序，moving 优先找帧间频谱变化大的表。每个文件最多抽查 5 个关键帧。复杂源、静音和不支持的格式可能被跳过，普通路径搜索仍可找到这些文件。只想加载现有波表时沿用上面的 load 步骤。

自建波表时，可在已备份的目标上执行下列步骤。先检查现有路由，编辑 LFO 1 会影响所有使用它的目标。

~~~text
wavetable(action="generate", oscillator=1, harmonics=[1], endHarmonics=[1,0.8,0.67,0.5,0.4], frames=32, name="Sweep", instance=T)
lfo_shape(op="get", lfo=1, instance=T)
lfo_shape(op="preview", lfo=1, points=[[0,0],[0.2,1],[1,0]], smooth=true, instance=T)
lfo_shape(op="set", lfo=1, points=[[0,0],[0.2,1],[1,0]], smooth=true, instance=T)
list_modulation_connections(instance=T)
~~~

harmonics 从基频开始，最多 128 项，每项取 −1 到 1。省略 endHarmonics 可创建静态表。渐变表支持 2–256 个源关键帧。验证时可先在没有位置调制的情况下将 osc_1_wave_frame 依次设为 0、128、255，用同一音符测量。再按上一节接线，已有同一路由时用 set_modulation 调整。

LFO 1–8 支持 2–100 个点，格式为 [相位, 电平, 可选的出段曲率]。相位从 0 严格递增到 1，电平从 0 到 1，曲率从 −20 到 20。preview 只返回预览数据，可先检查 33 个采样值。确认后才用 set 写入。最后另存预设并回读。

## 用 wave_frame 编辑已有波表

先看 get_status 是否提供 waveFrame。下例使用已备份的 OSC 1，T 是固定的实例端口。position 是 0–255 的时间轴位置。group 从 1 开始。每次只编辑一个组的 Wave Source，保留其余组和后续处理器。File Source 和 Line Source 暂不支持。

~~~text
R = wave_frame(instance=T, oscillator=1, position=128)
P = wave_frame(instance=T, oscillator=1, position=128, op="preview", revision=R.revision, insert=!R.isKeyframe, partials=[{"bin":2,"amplitude":0.25,"phaseDeg":90}])
wave_frame(instance=T, oscillator=1, position=128, op="set", revision=P.revision, insert=!R.isKeyframe, partials=[{"bin":2,"amplitude":0.25,"phaseDeg":90}])
wave_frame(instance=T, oscillator=1, position=128)
~~~

这是伪代码。把 !R.isKeyframe 换成实际布尔值，已有关键帧填 false，新增填 true。preview 显示拟写入的源频谱，positions 和 isKeyframe 仍描述当前时间轴。set 重新提交相同编辑内容。遇到版本冲突时先读回并检查变化，避免直接重试覆盖用户修改。

- bin 从基频 1 到 1023，幅度 0–2，正弦参考相位 −180° 到 180°。省略幅度或相位即可保留另一项。每次最多改 128 个不同谐波。无明显能量的分量相位按 0 处理。编辑后源峰值超过 2 会被拒绝。
- 默认读前 12 个谐波。用 firstBin 和 bins 指定频段。脚本可用 includeSamples=true 获取完整周期，或用 samples 写入 2048 个 −1 到 1 的采样点。samples 和 partials 互斥。源峰值可能超过 1，回写前检查范围。模型通常只需读取频谱。
- morph 改变整组插值。hold 保持前一帧，time 做时域线性插值，spectral 做频域插值。显式选择模式会替换原来的三次插值设置。只改插值时选择已有关键帧。要验证变化，写入后在两个关键帧之间取样。预览只报告拟设置的模式和当前选定的源帧。
- 波形读数取自处理器和归一化之前。用 wavetable 的 status 核对最终 renderId，再用 analyze_preset 检查音频输出。

## 没有听觉能力时如何使用反馈

一级核对状态和路由。二级用 analyze_preset(note=45, velocity=0.8, seconds=2, repeats=3, instance=T) 测量。repeats 支持 3 或 5 次，单次最长 5 秒，额外丢弃一次预热，返回各项的最小值、中位数和最大值。省略 repeats 保持原始单次读数。比较两组范围，重叠时谨慎下结论。

三级由用户试听，能够读取 WAV 的模型也可参与。只在该模型的专用配置里勾选 Audio-capable model，重新复制配置并重连。该选项只控制 listen 接口的可用性，模型能力由用户确认。录制需要宿主播放。工具返回本地路径，无法打开文件时交给用户试听。

先约定可测目标。对于“增大第二谐波”，优先检查源帧对应的 bin。对于“输出更亮”，固定音高、力度、时长和波表位置后比较频谱重心，同时报告 RMS 和峰值差。不要把电平提高直接当作音色改善。

每个条件重复测量，若变化与自然波动相当就报告无法判断。对于扫表、随机相位、长释放或节奏音色，增加多个音高、位置和时长。需要评价音乐性、风格或在混音中的表现时，保留 A/B 版本供人试听。具备音频输入的模型可补充描述，但不应自动覆盖原预设。

## 连接方法（源码开发版）

在支持本地 stdio MCP 的宿主中，将服务命令设为 python，参数为本仓库 tools/errasynth_mcp.py 的绝对路径。更新脚本后重启 MCP 服务并刷新工具列表。默认不暴露 listen。仅对能读取实际音频的宿主配置 ERRASYNTH_HEARING=1。只提供文本的宿主无需设置。

工具列表没有 wavetable 时，先用 library(action="wavetables")，再用 library(action="wavetable_load",slot=0,path=返回的相对路径)。旧版插件没有内容回读时，明确说明身份未验证。

## 0.4.6 长音与并发

确认 capabilities.analysisSegments 后，慢 Pad 或 LFO 可用 analyze_preset(seconds=14, repeats=1)。segments 来自同一次持续按键，每秒一段，末段保留实际帧数。fullRms、fullPeak、stereoWidth、centroidHz 仅用于描述变化。离线渲染会暂停实例，请避开演出及录制。若收到 PATCH_BUSY，等待后重新获取状态和 revision，再决定是否重试。setMany 仍需核对 applied 与 errors。

## 0.4.7 独立分析

在 get_status 确认 capabilities.isolatedAnalysis 后，优先指定实例端口，调用 analyze_preset(isolated=true, seconds=2, repeats=3)。CLI 对应 analyze --isolated。只测当前乐器，不传 path，不写 WAV，不包含外部用户模块架。采样快照会短暂占用音频锁，避免在正式录制中频繁分析。返回 renderer、bpm，单次测量还包含 captureMs 和 engineReused。遇到 PATCH_BUSY 稍后重新确认实例再试，禁止自动回退到会暂停演奏的普通分析。同一宿主有多个实例时按端口选择。
