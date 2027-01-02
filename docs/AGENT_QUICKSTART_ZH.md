# ErraSynth 外部 Agent 快速接入

在目标实例打开 **AI → External Agent**。使用能运行本机命令的桌面助手时，无需先配置 MCP。

- **Windows 乐器**　从 0.4.31 起，点击「检查并复制 / CHECK & COPY」，等本机核验通过，再粘给 Codex。检查期间请停留在面板中，保留当前剪贴板内容。若检查取消，请回到目标实例重试。使用 0.4.29 或 Windows FX 时，先点 TEST CONNECTION，再点 COPY PROMPT。也可以在自己电脑上的 PowerShell 中，只运行该插件刚生成的 `&` 开头的整条命令。
- **macOS 0.4.31 实验版**　Apple Silicon 和 Intel 各有独立压缩包。乐器的 .app、VST3 和 AU 内均附带 `Contents/Resources/AgentBridge/tools/errasynth_mcp.py`。请保留完整包。FX 可使用乐器附带的脚本。早期 0.4.15 Beta 1 的成品没有这个脚本。
- **Linux 0.4.32 实验版**　独立乐器脚本在解压目录下的 `Standalone/AgentBridge/tools/errasynth_mcp.py`，VST3 乐器在包内的 `Contents/Resources/AgentBridge/tools/errasynth_mcp.py`。保留完整目录。旧 0.4.23 Pilot 1 也附带了当时版本的脚本。

**Linux 0.4.32 的连接状态**　面板仅检查本机监听、Python 路径和 Bridge 文件。请让助手执行只读检查，核对目标、实例 ID、类型和版本。求助时只分享「复制排查摘要」中的五行，先检查实际粘贴内容。

**macOS 和 Linux 的两种入口**　请先确认同机有可用的 Python 3.10 或更高版本。正常演奏不用 Python。在 AI → External Agent 核对解释器和脚本，使用 COPY PROMPT 交给能运行本机命令的助手，或把 COPY MCP CONFIG 的内容合并到本地 MCP 客户端，重新连接。如果客户端的运行环境不同，请把解释器改为该环境里可用的 Python 绝对路径，保留 `-I -B -X utf8` 和单独的脚本路径参数。更换目录后重新复制配置。插件不会替你注册或启动客户端。Python 版没有 Windows Skill 注册和离线 Draft 助手。

**macOS FX 或按钮不可用时**　FX 包内没有第二份脚本。先在同版本的乐器上复制并配置 MCP，再回到目标 FX 点 COPY PROMPT。若面板没有找到可运行的解释器和完整脚本，COPY MCP CONFIG 会变灰，COPY PROMPT 只提供已有 MCP 连接的核验提示。检查乐器包和解释器后重新打开面板。请勿把乐器的实例提示当成 FX 的目标。

本机核验只确认当前端口和实例 ID，不能证明外部客户端已经连上。先请同一台电脑、同一账户下的助手只读核对端口和实例 ID，并报告类型和版本，核对后再改音色。重开实例后重新复制，切勿使用别人的端口或旧会话。

**Windows 面板出现三项状态时**　「本机控制已监听」表示插件正在等待本机请求。「本机已核验此实例」表示本机 Bridge 已核对目标。面板看不到助手的实际连接结果，「外部助手待确认」会保留。请在助手端核对只读结果。

如果助手仍找不到目标，回到原插件点 TEST CONNECTION。可点「复制排查摘要」手动分享产品、平台、版本、错误阶段和下一步，共五项。核验通过后的「找不到实例？复制排查摘要」会在摘要中注明你报告助手找不到实例。检查期间点摘要会取消本次检查和待复制的提示。若复制失败，先手动复制框中的五项，再粘贴。请勿公开私密提示、MCP 配置或包含这些内容的截图。

从 Windows 0.4.31 乐器安装器起，仅选 VST3 也会随包安装并更新 Agent Bridge。独立程序和个人 Skill 注册仍可选。FX 安装器不单独提供 Bridge。插件和 Bridge 可以装在不同盘。

升级后先保存工程并重启宿主。用目标插件刚复制的路径，保留引号，把 `--session` 及后面的参数换成 `--version`，查看实际运行的 Bridge 版本。旧聊天、旧 Skill 或 MCP 客户端可能仍指向其他目录。只有使用 MCP 且路径已经变化时才需要更新相应配置并重启连接。请勿发送完整命令、配置或个人路径。

- 在整行命令后加 ` --help` 可快速核对端口与实例 ID。成功会列出工具，无需读取完整音色。`pluginKind` 是插件自动报告的类型，`instrument` 是乐器，`effect` 是效果器。
- 要列出当前用户的所有实例，保留引号里的程序路径，把 `--session` 和后面的参数换成 `--discover`。安装路径和端口都可能变化。
- `partial` 表示已收到实例响应，但部分信息未读出。等宿主界面恢复后用 `get_status` 核对原实例再编辑。`no_instance` 或超时请先核对本机账号和插件是否仍打开。遇到 `STALE_INSTANCE` 请重新复制提示，不要手改端口或 ID。

Bridge 1.15.1 起，`no_instance` 时可查看 `diagnostics`。若 `cardsSeen=0`，当前环境没有看见登记文件。若 `profilePathMismatch=1`，Bridge 看到的 Windows 漫游目录和环境变量不一致，请核对是否在运行宿主的本机用户环境执行。若 `unreadableDirs` 或 `unreadableCards` 有计数，说明读取受限。若有 `connectTimeout`，连接未及时建立。若有 `replyTimeout`，已建立连接，但未及时收到回复。这些计数可能包含旧实例。只需反馈错误码和计数，请勿分享登记文件。

创建全新音色且用户同意离线制作时，在同一 Bridge 使用 `--draft --help`。仅当返回 `available: true`，并列出 `--draft --file PLAN.json` 和 `saveAs` 时才继续。部分旧版即便不支持草稿也会正常退出。修改当前工程时，请保留原目标并等待连接恢复。

如果 Windows 面板提示 Bridge 版本无法确认或与插件不同，可先点 TEST CONNECTION。核验通过后可以继续使用已支持的实时工具。需要完整功能时，更新 Windows 乐器版，重开宿主后从目标实例重新复制提示。

先检查 `pluginKind`。编辑波表请选择 `instrument`。如果是 `effect`，用 `readout` 读取 `effect_chain_order`，检查 `effectChain` 中的顺序、启用项与全局旁通，在宿主中用同一段输入对比。多个实例共用一个宿主 PID 时，请确认目标端口并复用对应的 `sessionArgs`。

原生预设跨产品导入时，先确认目标。FX 预设请用 ErraSynth FX 打开，乐器会拒绝用它替换完整音色。FX 读取乐器预设时仅加载兼容设置，检查 `notes` 和 `dropped`。另存为新的 FX 文件，保留原乐器预设。FX 文件不包含原乐器的振荡器、波表和采样。

FX 会话中用 `--help` 查看适用工具。用 `list_parameters` 传入 `{"prefixes":["delay_","reverb_"]}` 检查参数范围。波表库只开放检索。MCP 工具列表由多个实例共享，查看目标的 `get_status.instrumentOnlyTools` 可识别仅乐器适用的工具。请在宿主播放同一段输入对比效果。

适合能调用 MCP 工具的模型。把下段放进模型的项目指令或首轮提示。具体模型能否连接本地 MCP、读取 WAV 取决于它的宿主。

## 离线草稿（Windows 实验版）

仅当发现结果含 `offlineDraft` 时可用。新音色可以在临时乐器中制作，无需打开独立版或连接声卡。要修改某个已有工程，请继续核对该工程的实例。草稿无法应用到工程。

MCP 调用 `draft_preset`，或运行 `ErraSynthBridge.exe --draft --file plan.json`。使用 `--draft --help` 查看示例，使用 `--draft --describe TOOL` 核对单步参数。文件名去掉扩展名就是预设名，成功时返回 `saved.presetName`。下面的例子只做参数回读，不写文件。

```json
{"steps":[{"tool":"wavetable","arguments":{"action":"status"}},{"tool":"get_parameter","arguments":{"name":"osc_1_level"}}]}
```

每步使用对应工具的参数，省略 `instance`。最多 32 步，参数批量写入强制严格校验。波表可用 status、generate 以及 wave_frame。可用 analyze_preset 做离线分析，禁止传入文件路径。需要留存时在顶层添加 `saveAs`，指定支持硬链接的磁盘上新的 .errasynth 绝对路径。草稿不载入用户音色库，无法监听现场音频。

MCP 连续调试时每次传 `keep=true`，从第二次起附上上次返回的 `draftId`。每个 Bridge 仅保留一份，闲置 5 分钟关闭。最后一次省略 keep 即关闭，或单独传 draftId 和 `close=true` 丢弃。命令行单次执行不保留。执行中出错会丢弃本轮草稿。请勿在失败后改写现场实例。

## 制作 Faust 效果器

需要能运行本地命令的外部 Agent。使用工具包时先复制完整的 ModuleKit 到可写目录，
请 Agent 阅读其中的 `faust/AGENT.md`。带 `faust/offline/` 的工具包支持离线安装依赖。
自制模块只编辑 new 返回的 `source`（位于 `faust/work/`），`faust/src/` 用于出厂示例。
使用源码时可以直接查看
[开发流程](https://github.com/Erraticer/errasynth/blob/main/faust/AGENT.md)。
构建和离线检查无需打开合成器。通过后再从 MODULES → LOAD .WASM 加载，
保留旁边同名的 JSON。若需长期使用，先经用户同意把成品文件夹复制到内容目录的
`Modules/模块名/`。不要覆盖已有工程引用的文件。

### 控制已安装的模块

检查 `capabilities.moduleRack` 和工具列表。旧版缺少 `modules` 时使用界面手动加载。
在绑定的 Bridge `--session` 中运行 `modules` 查询出厂库、用户库及当前机架。
MCP 写操作需要额外传 `instance="port:端口"` 和刚查到的 `instanceId`。
命令行用 `errasynth.py modules list --port 端口`，写入时加 `--instance-id 实例ID`。

以下是同一会话中 `modules --stdin` 的示例，每次发一个对象。请按查询结果替换示例值。

```json
{"action":"load","key":"user:amber_drive"}
{"action":"set","moduleId":0,"address":"/amber_drive/drive","value":3.5}
{"action":"move","moduleId":0,"position":1}
{"action":"remove","moduleId":0}
```

- 仅在用户要求时加载可信的 `available` 条目。`factory:` 与 `user:` 同名时也要明确选择来源。不接收文件路径。
- `moduleId` 标识当前模块。`position` 是从 1 开始的顺序。移动不会改变自动化槽 `slot` 和调制目标 `lane`。
- 使用 `writable` 参数的完整地址和原始量纲。`base` 为基值，`pending` 可能含调制。旁通只适用于声明了 bypass 控件的模块。tempo 由宿主驱动。
- `pending` 和 `removing` 需要音频块推进。等待后重新查询。撤销、重载、连接中断后重查 ID，勿重放写请求。
- 请保存宿主工程并保留模块文件。原生音色预设不保存机架。独立分析不含用户机架。无听觉时只报告状态，交给用户试听。

### 只测一个效果器

确认 `capabilities.moduleMeasure` 后，用 `modules` 列出的实时 ID。MCP 需要同时提供目标端口和实例 ID，已绑定的会话自动填写。测量不需要开启听觉或录音。

```json
{"action":"measure","moduleId":0,"input":"tone"}
{"action":"measure","moduleId":0,"input":"noise"}
{"action":"measure","moduleId":0,"input":"note","note":60,"velocityMidi":102}
```

- tone 为两秒 250 Hz 正弦，第一秒峰值 0.08，第二秒 0.5。step 给出两段末尾 400 ms 的增益。h2ToH8Dbc 是高电平末尾相对基频的第 2 至 8 次谐波读数，也可能包含噪声或调制。
- noise 用固定白噪声，适合重复调参数。bandLevelChangeDb 对照 bandEdgesHz，描述这次输入的八段能量变化。非线性效果会生成新频率。
- note 仅乐器可用。独立渲染当前音色的一次单音，保留内置效果，在模块处理采样率下对比。不同请求可能因随机相位而不同。FX 请用 tone 或 noise。
- 干湿共享同一次输入。湿声是目标模块当前 Mix 和旁通设置下的输出。仅复制当前模块基值，排除其他用户模块、外部调制、自动化和现场历史。不会播放、录音或改动机架。
- 先看 inputSilent、outputSilent 和各声道 overFullScaleSamples。delta.rms 是逐样本相减后的 RMS，levelDb 是整体电平变化。增益和延迟也会造成差异，null 表示比值不可用。不要据此判定质量好坏。
- 默认只返回数据。可加 wavDir 指向已有可写绝对目录。wav.dry / wet 是原始 32 位浮点 WAV。信号足够时另有 matchedDry / matchedWet，按整段 RMS 只衰减，保留峰值余量，感知响度仍可能不同。优先用匹配版低音量试听。无听觉时如实报告测量，让用户选择。不要自动上传。

## 第一次调用

已有当前实例的提示时，直接使用其中的 `--session` 命令。否则，MCP 先用 `list_instances()`，命令行可用 `--discover` 列出本机实例。Windows 用已安装的 Bridge 程序，Python 版用同一解释器、启动参数和脚本路径。这些检查均只读。Bridge 1.8 起按返回的 state 选择下一步。

请先确认用户指定的目标和编辑需求。已有窗口提示时，先只读核对原端口和实例 ID。即使只剩一个实例，也不能用它替代原目标。多开时核对版本、类型、端口和预设，不能按启动顺序猜目标。支持 `editTarget` 的 MCP 用所选项的 `target` 读取，每次修改将同一项的 `editTarget` 原样传给 `instance`。模块操作仍需 `instanceId`。Bridge 命令行复用 `sessionArgs`，源码命令行用 `--port 端口 --instance-id 实例ID`。唯一 PID 仍按当前实例解析，跨调用时建议使用端口和 ID。

**旧脚本迁移**　枚举和只读查询仍可只给端口或索引。修改时只要指定了 `--port`、`--index` 或环境变量 `ERRA_SYNTH_PORT`，即使只开一个窗口也要带 `--instance-id 实例ID`。遇到选择提示，先核实目标窗口和音色，再复制对应的 `cliArgs`。MCP 重连后也要给出完整的 `editTarget`。已有 Bridge 的 `--session 端口 实例ID` 调用保持不变。端口被复用时不要自动重放修改。

遇到 `AMBIGUOUS_INSTANCE`、`STALE_INSTANCE` 或换窗口时先停写，并从目标窗口重新取得提示，勿自动重试。使用 MCP 写入前，在 `list_instances` 里同时匹配原端口和实例 ID。找不到唯一匹配项时停写。旧合成器没有 ID 时只读。旧 Bridge 没有 `editTarget` 时优先从目标窗口复制新的 COPY PROMPT。

- `ready` 表示只找到一个可用实例。核对预设名后直接查看 patch 里的三个振荡器、调制数量、Pattern 音符数和 workflow，省去重复调用 get_status。
- `choose` 表示找到多个实例。核对用户指定的预设和端口。用户明确给出的 PID 只有在唯一匹配时才能定位目标，同一宿主有多个实例时需确认端口。开发版 Bridge 1.10.0 可用 `--version` 查看自身版本，在选中目标的 sessionArgs 后加 `--help` 查看可用的只读示例。MCP 写入按上文绑定，命令行复用该项 sessionArgs。
- `no_instance` 时保留原插件及工程，核对助手是否在同一台电脑、同一账户执行本机命令。已有目标时请勿另开独立版或新增轨道来替代它。仅在尚未打开目标时才启动需要的独立版或加载目标插件。`busy` 时释放闲置连接。`partial`、`verify`、`retry` 或身份变化时先重新核对目标，暂停写入。
- 旧 Bridge 没有 state 时用 get_status 补齐信息。旧插件缺少实例 ID 时不能使用绑定身份的命令行会话。

### 参数单位与只读预演（开发版）

先核对实例的 capabilities.parameterPreview 和 Bridge 的 set_parameters 工具定义中是否都有预演支持。旧版 Bridge 可能忽略陌生字段，请勿向旧版发送带 dryRun 的写入请求。

在支持 physicalUnits 的乐器实例上，下面的请求可以预演一组参数。调用时还需传入选中的 instance。

~~~json
{"dryRun":true,"strict":true,"values":{"env_1_attack":{"ms":3},"lfo_1_sync":0,"lfo_1_frequency":{"hz":2},"filter_1_cutoff":{"hz":900},"volume":{"db":-6}}}
~~~

- 预演只读。以 valid 为准，检查 changes、errors 和空的 applied。无效请求仍可能显示其他字段的预期变化。使用普通严格写入前先重新核对参数。接着修改已有音色时，优先使用下文的预览编号。
- 数字仍为原始值。get_parameter 单项和 list_parameters 带值查询返回 physical。包络时间支持 ms 或 s，主音量用 db，滤波截止和均衡中心频率用 hz。物理量对象只允许一个数值字段，混合批次整批校验。单项也可以用 set_parameters 提交。
- LFO 自由速率用 hz，freeRateActive 为 false 时该值未生效。切换到自由速率需明确指定 sync=0。保留节拍同步时读取对应 sync 和 tempo 的 currentLabel，按枚举标签设置。
- 内置 Agent 用 set_many 的 values 和 dryRun，默认整批校验。源码 CLI 可用 setmany --dry-run env_1_attack=3ms volume=-6db，确认后改用 --strict。预演范围仅为参数，未包含波表替换、接线和效果器机架变更。

在暂停处理音频的 VST3 乐器中反复改音色时，先确认实例的 `capabilities.presetEdit` 为 true，且 Bridge 的工具定义中有 `presetEdit`。从首批修改起一直用 `set_parameters` 的音色编辑选项，单个旋钮也可用。下面的请求会严格校验并合成一步撤销。加上 `"dryRun":true` 可先预演。

```json
{"presetEdit":true,"values":{"filter_1_cutoff":63,"env_1_attack":{"ms":8}}}
```

这种写法不发送自动化点。需要把参数变化写给宿主时，用原来的写法。独立乐器也可按能力使用，FX 和离线草稿没有此选项。不支持时请勿自动改用普通写入。源码 CLI 对应 `setmany --preset-edit`。

### 接着调已有音色

使用 Bridge 1.15 及以上时，先确认工具列表有 `apply_parameter_preview`，目标乐器支持 `applyParameterPreview`。将 `list_instances` 返回的 `editTarget` 原样代入。要带着乐句对比，先看 `get_status` 的 `performanceSources` 和 `rollPhrase` 能力。下面是给 `set_parameters` 的一组预览参数。

```json
{
  "instance": "<editTarget>",
  "dryRun": true,
  "presetEdit": true,
  "values": {"filter_1_cutoff":{"hz":1100},"env_1_release":{"ms":380}},
  "audition": {"source":"demo","tailSeconds":0.5}
}
```

- `demo` 用预设乐句，`project` 用 ErraSynth 内置钢琴窗。给 `audition` 加上指向已有目录的绝对路径 `wavDir` 可导出本地对照音频，默认只返回测量结果。去掉整个 `audition` 就只预览参数。
- 试听适用于 1 到 8 个发生变化的连续参数。一次演奏含休止和 CC1，最多 128 个音符，含尾音最多 30 秒。独立渲染不含宿主轨道、宿主效果器或用户模块。检查 `performanceSource` 中被忽略的事件，勿把读数当成听感结论。
- 预览后核对 `valid`、`changes`、`errors`。如果用户只想试听，到这里结束。获准应用后按 `next.tool` 和 `next.arguments` 调用原实例，只传目标和 `previewId`。每个实例保留最近 8 份预览，每份有效 5 分钟，只能应用一次。
- VST3 乐器声明 `previewAudioGuard` 时，应用改动前会观察这台实例在本次请求期间是否继续处理音频。暂停走带时，宿主仍可能在处理音频。收到 `PREVIEW_NEEDS_AUDIO` 表示本次没有写入，也没有排队。恢复音频处理后，请用户核对并重新确认，原预览的有效期不会延长。不要自动重试或改走普通写入。
- 只有用户明确要求在音频停止处理时仍然应用，才可在同一调用加 `allowStoppedAudio: true`（命令行用 `--allow-stopped-audio`）。仍会核对原实例、有效期、手动修改和自动化写入。恢复处理后宿主可能送来新值，保存前务必复查。结果中的 `unchanged` 列出原值已相同的参数，不会重复写入。
- 遇到 `STALE_PREVIEW` 或 `PREVIEW_UNAVAILABLE`，保留用户新调整的部分，读回后重新预览。超时也先读回。不要直接重发旧数值。内置 Agent 用 `set_many` 的 `dryRun` 和 `presetEdit` 取得编号，另用 `measure` 的 `phrase.source` 选择乐句。

### 应用后，保存前

预演中如果有 `controlContext.offAfter`，请先说明哪些模块按方案仍会关闭。例如 `{"filter_2_on":["filter_2_cutoff"]}` 表示滤波器 2 关着，截止频率可以保存，但这次变化可能听不出来。不要自行打开开关。同批明确提出的开关值优先。提示只覆盖部分滤波器参数和内置效果器，实际听感还取决于输入和路由。用户在预演后又调过开关时，请重新核对。

应用成功只表示插件当时写入了这些值。宿主可能稍后才送达输入。若目标支持 `parameterReadback` 且本次返回了 `checkId`，请让宿主处理一段音频，再用回执里的 `readback.tool` 和 `readback.arguments` 只读核对。也可在原实例上调用 `get_parameter`，只传原 `editTarget` 和 `checkId`。内置 Agent 对应 `get`。复核不会再次写入，编号五分钟内可重复使用。

- `matches_now` 表示这次读取的数值相符。之后的手调和自动化仍可改变它。
- `awaiting_audio` 或 `pending` 表示需要再确认。恢复实际音频处理后再查，单纯等几秒不一定有用。
- `changed` 时，向用户列出 `differences` 里的写入值和当前值。先暂停自动保存，不猜测变化来源，不自动改回。只对用户仍想调整的参数重新预演。
- 若复核过期、实例已被替换或旧版没有该功能，先确认原实例，再按 `applied` 中的参数名逐项读回。不要把 `checkId` 当作应用用的 `previewId`。

刚在界面上调过轮子或用普通方式改过参数，请先让宿主处理一段音频。看到 `Pending host edit` 时，这批修改没有写入。撤销或重做返回 `HOST_EDIT_PENDING` 时也请恢复音频处理，用 `get_parameter` 核对后主动重试。等待几秒不会处理宿主积压的输入。宿主通用参数列表可能仍显示旧值，迟到的自动化点仍会生效。

撤销或重做这一批只会动本批实际修改的参数。宿主随后接管的参数会保留，即使它发回相同的数值。`changed` 表示历史位置已移动，`preserved` 列出跳过的参数。比如只改滤波器 1，宿主随后改了滤波器 2，撤销本批会保留滤波器 2。另存音色前先读回确认。

仅当 capabilities.strictBatch 为 true 时使用 set_parameters(strict=true, values=...)。严格写入失败后先读回，不能自动降级成部分写入。波表先读 wave_frame 再预览，修改时带上 revision。试听和测量分开描述。

## 接着修改工程里的音色

用户说“把我当前轨道的音色调亮一点”时，先用 `list_instances` 找到目标并核对 `instanceId`，读出当前滤波器和调制源，再预演小范围修改。Python 宿主另行加载同名 VST3 会产生独立实例，无法靠文件名继承这条轨道刚刚手调的状态。需要离线对照时可以把音色另存到新文件，再交给独立宿主渲染。

改过采样后，若 `get_status` 返回 `oversamplingStatus`，在 `prepared=true` 时用 `factor` 读实际倍数。`requested` 是选中的档位，`applied` 是引擎采用的档位，编码为 0 到 3。高采样率下实际倍数可能更低。界面的星号和 `pending=true` 都表示尚未切换。请用户停播并松键，待尾音消失后另存并重开工程，读回确认后再对比。在 REAPER 中仅重启音频设备可能不会重新准备插件。

对比试听时优先使用返回的 `matchedA` 和 `matchedB`，模块对照使用 `matchedDry` 和 `matchedWet`。原始浮点 WAV 可能超过 0 dBFS。必要时只衰减用于试听的副本，保留测量原件和用户的工程增益。

## 替换音色前的只读检查

Bridge 1.10.0 开发版先绑定目标，再调 `get_status(instance=T, preflight=true)`。命令行在绑定会话后用 `get_status --stdin` 输入 `{"preflight":true}`。已有 `design=true` 的结果可直接复用。

- 查看顶层 oscillators、routes、patternNotes 和 preflight 内的非默认参数数量、采样开关、分区数。关掉采样仍可能保留分区。
- initialization 为 defaultsOnly 只说明所查参数匹配默认值且未发现路由和 Pattern 音符。波表、曲线和采样仍可能经过编辑。contentObserved 表示发现参数差异、路由或音符。unknown 时检查 missing 和 unavailable，先补齐信息。
- factoryInit、unsavedChanges 和 fullRestore 为 unknown 时无法确认出厂状态、未保存修改和完整恢复能力。即便名称为 Init 也要保留现有工作。按 beforeReplace 备份音色，另存 Pattern 和效果架，核实后再替换。检查不会自动保存或拦截写入。

## 开发版 0.4.10 与 Bridge 1.10.0 的 LFO 曲线对照

在 `get_status` 中确认 `capabilities.lfoShapes`。用 `analyze_preset` 的 `isolated=true, repeats=3, trackChanges=true` 建立基准，再将原报告作为 `compareTo` 传入。每次快照在一次只读请求中取回八条曲线，不使用预览采样估算控制点。

- `comparison.changes.lfoShapes` 仅列变化的曲线。空对象表示未变，null 表示至少一份报告缺少曲线数据。
- `before` 和 `after` 保留完整的相位、电平、弯曲度和 smooth。未连接的 LFO 也会被记录。
- `targetsBefore` 与 `targetsAfter` 是未旁路的活动连接目标。修改共享 LFO 前请核对这些目标。连接存在不代表听得见，仍需检查深度、振荡器、滤波器开关和测量结果。

## Bridge 1.9.5 与 0.4.9 分组读取

用 `list_parameters` 传 `{"prefixes":["osc_1_","osc_2_","filter_1_","env_1_"]}`。本版 Bridge 支持 1 到 16 个非空前缀，不与 prefix 混用。返回顺序按分组排列，重叠项只出现一次。底层协议仍限 8 组，超过 8 组时 Bridge 一次读取全表再筛选。旧版 Bridge 以工具声明的上限为准。需要全部定义时省略前缀。多实例先核对预设并绑定目标，实例重启后重新发现。

## Bridge 1.9.3 导出真实试听

绑定会话和 sound 配置均可调用 `export_result`。离线渲染一个音符时会暂停实例音频，避开录音和演出。用全新路径一次写出 WAV、预设及 .match.json。示例输入为 `{"wav":"C:/.../Demo.wav","preset":"C:/.../Demo.errasynth","note":48,"velocity":0.8,"seconds":8}`。替换为实际路径，不传 preset 时默认 .vital。无需开启 listen。导出文件不代表模型已经听过。支持 phraseRender 时可用下方的乐句渲染。需要宿主外接效果时请录制宿主输出。

## Bridge 1.8.2 性能监测

Windows 合成器安装版可在 AgentBridge 目录用 PowerShell 7 运行 `./monitor_errasynth.ps1 -Seconds 30`。多实例时追加 `-Port 实际端口`。

在 --discover 返回 callbackMeter=true 后，核对实例。命令行使用已绑定会话追加 `--monitor 30`，一秒刷新一次，30 秒结束时停止本次监测并输出 JSON。支持 1 到 3600 秒。已有监测运行时不会重置它。若进程被强制关闭，可重新连接同一实例并手动 stop。

源码 CLI（开发版 0.4.9 起）可用 `python tools/errasynth.py info --port PORT` 查看该实例支持的调用示例。将 PORT 替换为目标端口。用 `setmany --strict osc_1_wave_frame=64 osc_2_wave_frame=32 --port PORT --instance-id ID` 做严格批量写入。省略 --strict 时可能部分成功，遇到 PARTIAL_WRITE 先核对 applied 和 errors，再读回参数。用 `performance --port PORT` 只读报告，明确需要测量时才使用 `performance start --port PORT --instance-id ID` 和 `performance stop --port PORT --instance-id ID`。

MCP 使用 performance(instance=T, action="start") 开始新一轮并清零，read 读取，stop 停止并保留结果。仅在用户要求测量时开启。保持音频设备或宿主播放引擎运行，blocks 为零表示尚未收到回调。

loadPct 是累计回调耗时占音频时长的百分比。windowLoadPct 给出最近最多 2048 条样本的 P50、P95、P99，peakLoadPct、worstMs 和 overBudget 覆盖整轮。每块预算按实际帧数和采样率计算。超预算不能证明宿主出现爆音。复音取每块结束时的值，midiBufferMoves 只检查乐器 MIDI 工作缓冲地址变化，不统计所有内存分配。FX 无这两项。

## Bridge 1.8.1 快捷操作

- 命令行以退出码 0 为成功，PowerShell 中调用后立即检查 $LASTEXITCODE。set_parameters 返回已应用的键值表，没有 ok 字段。MCP 检查 isError。
- 命令行会话追加 `--help` 查看工具和预设分类，追加 `--describe save_preset` 查看合法值。氛围 Pad 选择 Pad，细节写进 note。
- 一次调用 `list_parameters(prefixes=["osc_1_", "env_1_"])` 合并参数组，最多八组。已知参数名时直接用 get_parameter 的 names。机架读写和测量依次执行，遇到 PATCH_BUSY 等待后读回，不要自动重放写入。
- 改动前用 `analyze_preset(isolated=true, repeats=3, seconds=4)` 保存返回对象 A。改动后用 `analyze_preset(compareTo=A)`。只读当前实例，不导入预设，不测用户机架。CLI 可将完整对象包在 compareTo 字段内通过 --stdin 传入。
- 按指标检查 comparison.metrics。clear_change 表示在本次样本中区间分离且超过工程阈值。inconclusive 表示不能确认。no_signal 表示一侧全程无有效信号。不要据此评价审美或推断统计置信度。慢速扫表另用单次长音查看 segments。

## Windows 安装版快速连接

Windows 乐器 0.4.31 起，安装器会安装或更新 Agent Bridge，仅装 VST3 也包含它。当前用户的 Skill 注册可以取消，技能位于 `~/.agents/skills/errasynth`。单独安装 FX 不会安装 Bridge。
支持技能和本机命令的助手可以通过 --discover 只读查找实例。无需修改 PATH 或 MCP 配置。
在安装目录打开 PowerShell，用 .\AgentBridge\ErraSynthBridge.exe --skill status 检查注册。
把 status 换成 install 或 remove 即可注册或移除。已有同名或用户修改过的文件会保留。
取消升级时的勾选不会移除旧技能。换账号卸载前请先在原账号执行 remove。
若新对话没有发现技能，重启宿主后重试。能否自动选择技能取决于宿主和模型。

在 AI 页选择 CHAT IN ERRASYNTH，填写服务地址、模型和 API 密钥即可使用内置对话。要使用外部助手，在启动卡或 AI 页选 EXTERNAL AGENT，原有聊天内容会保留。也可以从 SETTINGS → AI AGENT 进入。

**临时连接**  适用于可以执行本机命令的桌面助手。Windows 0.4.32 乐器优先点 CHECK & COPY，等核验成功后粘贴。Windows 也可点 TEST CONNECTION 检查，再点 COPY PROMPT。macOS 和 Linux 实验版请直接点 COPY PROMPT，先让助手按提示只读核对目标。把完整提示交给可信的本机助手，末尾补充需求，例如“制作从柔和逐渐变亮的波表音色，另存新预设，验证后报告”。提示里无需附密钥。单独发送提示只要求它读取状态。提示包含本机 Bridge 路径和当前实例标识，重开插件后请重新复制。临时命令不开放实时录音。

**长期使用**  适用于支持本地 stdio MCP 的宿主。Windows 可在外部面板点 TEST CONNECTION，确认 Bridge 可访问当前实例。macOS 和 Linux 可通过 COPY PROMPT 中的只读检查核对目标。用 COPY MCP CONFIG 复制配置，将 errasynth 条目合并到宿主的本地 stdio MCP 服务列表，保留已有服务。宿主格式不同可分别填写 command、args 和 env。重新连接后调用 list_instances，再核对目标实例 ID。Windows 随包桥无需另装 Python。macOS 和 Linux 请使用本机可运行的 Python 3.10 或更高版本。Bridge 由宿主按需启动。测试成功只说明 Bridge 连通合成器。

**仅聊天的模型**  若宿主既不能执行本机命令，也不支持本地 MCP，提示和 Skill 都无法直接控制合成器。可选择内置 API 对话。

VIEW GUIDE 可直接查看本指南。EXPORT SKILL 把 errasynth/SKILL.md 导出到所选的技能父目录，已有同名文件时停止。技能提供操作说明，连接仍需单独配置。支持 Resources 的客户端可按需读取 errasynth://guide/start、wavetable、frames、feedback 和 full，后四项使用同一个 URI 前缀。

## 推荐配置

在 MCP 服务的环境变量中设置 ERRASYNTH_PROFILE=sound，重启服务后即可使用音色设计工具集。实际工具以 tools/list 为准，前三个是 list_instances、get_status、wavetable。删除该变量可恢复全量工具。该选项只精简工具发现列表，不改变访问权限。

## 可复制的首轮提示

先调用 list_instances，按预设和用户描述确认目标。宿主里的多个插件可能共用 PID，后续所有调用都传同一个 instance="port:实际端口"。无法分辨时保持只读。优先读 patch，缺少信息再用 get_status 看三个 OSC、调制数量和 Pattern 音符数，不要一开始枚举所有参数。

先确定音源，再调运动。用 wavetable 的 search 搜素材，用返回的相对路径和同一个 library 加载到 oscillator=1、2 或 3。检查 readback、renderChanged 和 frames。只有一个渲染帧时，扫描位置不会产生帧间变化。确认振荡器开启、电平合适，再给 osc_1_wave_frame 接 lfo_1。接线不等于编辑 LFO 曲线。

做变体保留现有路由。新建音色先确认 capabilities.saveSnapshot，再用 save_preset(snapshot=true) 备份到全新 .errasynth 路径（支持硬链接的卷，如 NTFS）。备份内嵌采样，不改当前名称，不含用户模块架。旧版不支持时请勿自动退回普通保存，另存 pattern(action="get") 的完整结果。reset_parameters 仅复位参数。导入约定的 Default 后重新读状态，不假定已清除采样、曲线、路由或旋律。未经要求不要替换 Pattern。

watch 看参数，analyze_preset 测离线单音，listen 收实时插件输出。仅当工具已提供且模型能处理音频时使用 listen。文本模型报告测量值，不声称听过。试听后由用户决定是否保留。保存前后都要核对波表和调制。

## 音色设计决策

先区分保留原音色做变体和从零设计。已确认实例后，若要改动波表、滤波或调制，用 MCP 的 `get_status(design=true, instance=T)`。Bridge 1.9.1 起，在已绑定会话后追加 `--guide design` 可读本节，追加 `get_status --stdin` 并输入 `{"design":true}` 可读设计状态。旧版用 get_status 加 list_modulation_connections 和分组参数查询。替换前保存快照，另存节奏和效果架。不要用 reset 代替完整初始化。

### 按演奏目的选择做法

先看用户允许做什么，再按乐句判断音色在编曲里的用途。用户用自然语言描述即可。明确限制优先于类型建议。只问原理、分析或诊断时只读，不载入或改写音色。局部修改只动指定范围，给了参考也不扩大范围。

- **可演奏设计（默认）** 先确定要保持什么、哪里要动，给演奏者留下有用的控制。稳定的正弦 Sub 可以只调起落。
- **精确复刻** 优先匹配参考的节奏、音色和动态。持续演变的素材可以用长扫帧。保留关键动作，避免额外装饰。
- **创意探索** 保留一个辨识点，每次变一个动作。例如保留低音脉冲，把咬劲移到反拍。用户只借鉴风格时可自由设计。

### 按音色用途选动作和试听乐句

先确定要保留什么、哪里能动、用哪段乐句检验。优先用用户的演奏，下面只选适合的建议。混合音色先保住主用途，再借一个特征。例如带 Pad 尾巴的 Pluck 要先让连弹清楚，再听空隙里的延音。

- Sub 保持音高和重量，比较低音长按与短音连打。
- Riddim / Neuro 保住低频脉冲，对比两短一长，可让回应变口型或增加颗粒。Reese 换音高听拍频。
- Lead 保住旋律线条，对比断奏和连奏，再听长音表情。
- Pluck / Keys 先用力度塑造起音，再考虑空间，比较密集连弹和停顿。
- Chord / Pad 保住内声部，在尾音中换和弦。节奏和弦听脉冲，铺底听慢起伏。
- 拟真乐器分开观察起音与琴身共鸣，换音高和力度重复弹，再决定是否加变化。
- 打击与一次性 FX 关注冲击和衰减，检查下一个击打和尾巴。一次性声音可以不加演奏宏。

有合适的 Vital 或 Serum 1 参考时，若提供 `library`，可用 `action=preset_read` 先读结构，追踪同一调制源如何联动声部和 FX。仅学习时不加载覆盖。缺外部素材时说明限制。

### 先判断需要什么信息

- 已有首次返回的 patch 时，先用它核对实例、预设、各振荡器的波表身份、帧数、开关、音量和基础帧位置。涉及共享调制、实例切换或用户同时编辑时重新读取。检查 unavailable，读取失败不能当作零条路由。
- 用 `list_parameters` 输入 `{"prefixes":["osc_1_","filter_1_","lfo_1_"]}` 获取相关组的完整参数说明。每次 1 到 16 个前缀，优先查最相关的 8 组，超过 16 组分批查。全面排查可省略前缀。不要用 names_only 猜测范围和枚举。
- 查 LFO 曲线用 `lfo_shape` 输入 `{"op":"get","lfo":1}`。修改已有连接用 `set_modulation`，以 `source` 和 `destination` 定位。普通保存用 `save_preset` 的 `path` 指定文件名。字段不确定时查当前入口的工具定义，CLI 在绑定会话后用 `--describe 工具名`。
- 力度想改变音色时，先查可用目标。不能把 `modulation_1_amount` 这类连接深度当作调制目标。可另试直接调制实际发声链上的滤波器截止频率，注意这与缩放另一条连接的深度效果不同。音区检查每批最多 5 个音高、3 档力度，分批时保持同一音色、时长和力度。
- 核对已知值用 `get_parameter` 输入 `{"names":["osc_1_level","osc_1_wave_frame"]}`。需完整定义时传单个 name。不要沿用修改前的数值或 revision。

### 先选合成方法

先判断哪些部分要稳、什么动作最有辨识度。按题意权衡两种可行做法，选择更贴切的一种即可。需要多种风格时可换发声机制。以下例子任选，不必叠加。

- 金属咬字可用简单载波加短包络控制 FM 深度。圆润重音可用 Bend 加共振滤波。查 `osc_1_distortion_type` 的实际枚举，Soft Clip 属于全局 `distortion_type`。FM、RM 的 OscA 与 OscB 按剩余振荡器编号从小到大排列，OSC 1 对应 2/3，OSC 2 对应 1/3，OSC 3 对应 1/2。核对调制源已开启和载波实际变化。
- 滚动的 Reese 可让中高层轻微失谐，低音保持稳定。换音高检查拍频。若节奏需锁拍，可让同步 LFO 控制滤波。
- 元音应答可在泛音丰富的固定波形上移动共振峰，也可让 LFO 在多帧表的几个位置折返、停顿或回弹。先调轨迹和深度，再看是否缺波形。无需凑帧数或路由数。

### 选择波表路线

- 人声、粗糙纹理、复杂 Growl 可先检索素材。rank=moving 可找变化明显的候选，但频谱排序无法判断风格匹配。按返回路径载入，核对 renderId 和帧数。
- 要控制基频和各次谐波，可用 harmonics 生成，配合 endHarmonics 构建过渡。低频需要稳定时，可比较保留现有基音和独立低频层两种方案，检查叠加后的峰值与相位影响。
- 保留已有质感、只改变局部过渡时，优先 wave_frame get、preview、set。需要原始样点时用 includeSamples=true。单帧表无法靠扫描产生帧间变化。Morph 影响整组，修改前检查其他关键帧。
- 慢速 Pad 可先选多帧材料，再决定是改变源帧还是调制扫描轨迹。以上是可选路线，按用户的声音目标选择。

### 给演奏者留下可用的控制

新做有表现力的预设时，主动想一个演奏者下次会想改的动作。即使用户没点名旋钮，也优先把有价值的变化接到空闲宏（如 `macro_control_1`）或调制轮 `mod_wheel`，保留既有分配。比如从柔和到咬紧，让宏联动 FM 深度与失真驱动，保持音高和节奏。即兴强调可用轮子。已有合适控制、简单静态声、精确复刻和局部修改按需保留原状。

先验证不推也能用。在副本上逐一试起点、中间和高位，恢复原值。若主要变化是增响，先等响对照，按需减小深度或补偿电平，复核峰值、低频和节奏。保留有意的力度变化。查短音、长音和不同音区。交付时说明控件编号、动作、时机和未测范围，区分预设自带运动和需要另给的 MIDI CC1 或手动推轮。

### 理解信号路径与联动

开发版的 `design.frameChecks` 复用已有读数，列出可能限制扫帧的设置。`singleFrame` 表示只有一帧却配置了扫描或混合，`basePastEnd` 表示旋钮基础值越过 `lastFrame`，调制仍可能将位置拉回。`blendPausedBySpectralMorph` 只表示相邻帧混合暂停，整帧切换仍可用。`allFrameRoutesBypassed` 表示指向这个帧参数的连接都已旁路。连接的 `active` 只说明深度非零，还要检查 `bypass`。先用 `readout` 核对调制后位置，检查 `unavailable` 是否有缺失。生成器的 `frames` 是关键帧数，多帧生成会把它们分布到 0–255，实际可扫范围以波表读回为准。

design.signalPath 给出振荡器目标和两个滤波器的开关、互相输入设置。目标指向关闭的滤波器不代表静音。design.connections 保留完整的调制连接。design.sharedSources 列出连到多个目标的源，包括旁路连接。比如同一个 lfo_1 同时控制帧位置和截止频率，只想改变扫描深度时应优先调整对应连接，不要改动整条 LFO 曲线。

逐条核对 active、bypass、amount、bipolar 和 stereo。基础帧位置和调制深度无法证明实际运动范围。修改后检查目标参数、路由、波表身份和未涉及的层。用相同演奏条件比较，慢变化按反馈指南做长音分析。听感由试听确认。

### 效果和运动跟谁走

保留原版，尽量在副本上试。先固定音高、重音、音长、留白和速度。差异若来自演奏，先改演奏。干声可以是最终版本。

- **每个声部**随音符起落，先查包络和声部滤波。全局效果也会影响仍在发声的其他音符。
- **长音内反复变化**，先查已有路由、宏和宿主自动化。合唱、镶边和移相都有内置 LFO，即使矩阵为空也要查速率、同步和深度。
- **某一拍或某一小节**需要突出，优先考虑力度、演奏宏或宿主自动化。只想改一个音时，检查同力度和重叠的非目标音是否被误触，全局宏也会影响其他发音。

用 `readout` 读取 `effect_chain_order`，有 `effectChain` 时核对 `order`、`enabled` 和整体旁通 `bypassed`。FX 面板可拖动踏板调整顺序。当前工具没有按名称重排的专用命令，不要写入原始编码。

先查效果开关和共享源的全部目标，保留共享曲线。完整 MCP 提供 `list_modulation_destinations` 时可查可调目标。`--session` 和 `sound` 精简入口用 `list_parameters` 核对名称和范围，用 `list_modulation_connections` 查已有路由。参数存在不保证可调制。已有连接用 `set_modulation`，获准新增时才用 `connect_modulation`。回读路由和目标。若连接被拒，停止写入，复核原状态，保留静态方案，不猜名重试。

Bridge 1.11.0 起，`get_status(design=true)` 仅在发现潜在问题时附 `design.fxChecks`。按来源和目标列出插件整体旁通 `pluginBypassed`、效果关闭 `effectOff`、连接旁路 `routeBypassed`、深度接近零 `zeroDepth`。检查 `unavailable`、混合量及实际输入。没有警告也不能证明听得见。保留用户有意关闭的设置。

### 把效果安排在需要的时刻

只有某个时刻要变时，先说清要保留哪一段。声部动作不够时，在副本上试一条有针对性的 FX 调制。核对各层是否送进目标效果，`DIRECT OUT` 绕过效果链。保留原路由。

先核对速度、音长、释放和 LFO 重触发。对比短音与长音。例如 120 BPM 下，反拍在起音约 250 ms 后。若 125 ms 的短音已经收尾或重触发，继续增加深度也可能听不到回应。只需要短音时可保留固定设置。

- 起音咬字用短包络推 `distortion_drive`。若只想让反拍更粗糙，优先复用已有反拍 LFO，不改共享曲线。
- 加失真后感觉薄，先查原始低频与整体响度。若原始低频稳定、等响后才退，先保持调制深度，试着降低 Drive 起点，再决定是否补低频。比较重音和间隙。想改变回应，可在相同范围内只反转 Drive 连接，复核平均音色。不要套用固定补偿量。
- 回应要变口型，可在有合适增益的 EQ 频段移动 `eq_band_cutoff`，或查内置深度后扫 `phaser_center`。与声部滤波或波表运动比较，保留更清楚的版本。

先比较干声和固定设置，再只旁路新增连接做对照，随后恢复。若只是更响或更亮，另试加强后的固定设置。分别听目标时刻和需要保护的片段，复核低频与宏高位。固定设置已满足需求就保留它。遵守干声、复刻和局部修改要求。

拨弦密集时糊、停下想留尾音，先试静态降低延迟混合量。若尾音也变弱，再对照包络小幅单极反向调制 `delay_dry_wet` 的版本。用重叠音和和弦检查新起音是否压低前音的回声。

保留干声和静态对照，每次只改一项。固定 MIDI 或宿主输入和渲染时长，留足尾音，重复检查弱奏和高低音。先查原始峰值，再对每段施加恒定增益做等响试听。单音测量无法验证整句。无法听音时只报路由和测量趋势，请用户试听决定。若抢拍或收益不清，减小深度或撤掉新路由。

## 先试这条波表路径

以下是 MCP 调用示意。T 表示选中实例的 editTarget，旧 Bridge 使用 target。写入步骤只在已确认、已备份的目标上执行。查询词是文件路径片段，不是语义搜索。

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

以下功能自 0.4.6 起提供，需要配套的插件和 MCP 服务。先看 get_status 返回的能力和提示。缺少 waveRank 时按路径搜索，缺少 harmonics 或 lfoShape 时跳过对应操作。T 使用同一实例的 editTarget，旧 Bridge 使用确认过的 port:端口号。

~~~text
wavetable(action="search", rank="moving", limit=5, instance=T)
~~~

bright 和 dark 按频谱重心排序，moving 优先找帧间频谱变化大的表。每个文件最多抽查 5 个关键帧。复杂源、静音和不支持的格式可能被跳过，普通路径搜索仍可找到这些文件。只想加载现有波表时沿用上面的 load 步骤。

自建波表时，可在已备份的目标上执行下列步骤。先检查现有路由，编辑 LFO 1 会影响所有使用它的目标。

生成时的 `frames` 指源关键帧数量。例如下例的 32 个关键帧会渲染出 256 帧，扫描范围是 0–255。请以 `renderedFrames` 或 `readback.frames` 减一确定末帧。0.4.15 的 `wave_frame` 在 get 和 set 时也返回整个振荡器的渲染帧数，preview 仅预览源数据。

~~~text
wavetable(action="generate", oscillator=1, harmonics=[1], endHarmonics=[1,0.8,0.67,0.5,0.4], frames=32, name="Sweep", instance=T)
lfo_shape(op="get", lfo=1, instance=T)
lfo_shape(op="preview", lfo=1, points=[[0,0],[0.2,1],[1,0]], smooth=true, instance=T)
lfo_shape(op="set", lfo=1, points=[[0,0],[0.2,1],[1,0]], smooth=true, instance=T)
list_modulation_connections(instance=T)
~~~

harmonics 从基频开始，最多 128 项，每项取 −1 到 1。省略 endHarmonics 可创建静态表。渐变表支持 2–256 个源关键帧。验证时可先在没有位置调制的情况下将 osc_1_wave_frame 依次设为 0、128、255，用同一音符测量。再按上一节接线，已有同一路由时用 set_modulation 调整。

LFO 1–8 支持 2–100 个点，格式为 [相位, 电平, 可选的出段曲率]。相位从 0 严格递增到 1，电平从 0 到 1，曲率从 −20 到 20。preview 只返回预览数据，可先检查 33 个采样值。确认后才用 set 写入。最后另存预设并回读。

### 先试听，再选择是否应用

开发版 Bridge 1.10.0 和引擎都支持时，首次发现会显示 `waveAudition=true`。确认目标后，在同一绑定会话调用 `wavetable`。MCP 每次另传 `instance=T`。以下示例比较当前 OSC 1、正弦波和一个可变波表。

```json
{"action":"audition","oscillator":1,"note":60,"velocity":0.8,"seconds":2,
 "candidates":[{"harmonics":[1]},{"harmonics":[1,0.5],"endHarmonics":[1,0,0.8],"frames":16}]}
```

可选 `wavDir` 填已有目录的绝对路径，按返回的 wav 路径试听 32 位浮点 WAV。省略时只返回测量。每批 1–3 个候选，单音 0.05–5 秒。原版为 renders[0]，候选从 1 开始。保留原始电平，注意响度差。各版本共享乐器快照和演奏条件，独立渲染，不包含用户效果架。随机相位可能引入差异，静态帧不会自动扫遍整个波表。没有听觉时只描述测量并请用户选。

保留原版无需操作。确认替换前检查备份。以下调用将最近一次成功试听的第 2 个候选应用到同一振荡器，需换入真实 auditionId。

```json
{"action":"apply","oscillator":1,"auditionId":"REPLACE_WITH_RETURNED_ID","index":2}
```

应用后核对 readback，可一次撤销。实例变化、试听被替代、乐器参数或源数据变化时重新试听。若提示忙，先核对当前状态。不要自动回退到 generate。旧版本无此能力时保留原音色。

## 用 wave_frame 编辑已有波表

若 get_status 返回的 capabilities.frameBlend 为 true，窄幅慢扫可试 `osc_1_frame_blend=1`。OSC 2、3 可独立设置。默认关闭，仅在对应的 `osc_1_spectral_morph_type=0` 时生效。保留已有频谱变形设置。反相帧混合可能导致音量下降，先备份，再对比开关前后的渲染。可在波表编辑器右上角或 Settings → OSC ADV → WAVETABLE 切换 FRAME BLEND。SINGLE 表示只有一帧，PAUSED 表示频谱变形正在生效。PLAY POS 显示从 0 开始的调制后位置，左侧 FRAME 帧号从 1 开始。编辑仍写入单个关键帧。

如果扫帧参数变化但音色没动，先看工具列表。支持 `readout` 时，在绑定会话用 `readout --stdin` 输入 `{"name":"osc_1_wave_frame"}`，或调用 `readout(instance=T, name="osc_1_wave_frame")`。比较原始值 `raw` 和调制后读数 `driven`。0.4.15 起可选的 `sourceFrame.position` 是从 0 开始的中心位置。它不含各声部的帧展开，也不能证明实际发声。

如果 `readout` 参数表包含 `windowMs`，可在已有播放期间传入 `{"name":"osc_1_wave_frame","windowMs":1500}`。只读观察 100–3000 毫秒，每两次常规读取间隔约 50 毫秒。不会自动弹音或改变路由。顶层是最后一次读数，`frameWindow` 汇总本次观察。

- 先检查 `incomplete`。缺少帧信息时提前结束，帧数或模式变化时不合并位置统计。确认波表稳定后重试。
- 对照 `rawRange`、`drivenRange` 和 `positionRange`。例如 49 帧表的基础值为 1.25，调制可推过 48，此时中心位置仍停在 48。`heldTailSamples` 为越过末帧的观测次数，与 `frameSamples` 比较可区分部分或全部采样点越界。采样可能漏掉快速变化，同样帧数的换表也可能未被识别。不能据此推算整周期占比或断言 LFO 失效。

- `single` 表示只有一帧。`heldTail=true` 表示读数已超出表尾，继续向上扫仍取末帧。
- `stepped` 按整帧取值，`blend` 允许相邻帧混合，`spectral` 表示频谱变形使混合暂停。
- `sourceFrameUnavailable=messageThreadUnavailable` 表示这次未能从消息线程取得表信息。保留现有设置，稍后重试读取即可。`noRenderedTable` 表示没有可读的渲染帧，`missingControls` 表示控制项不全。旧版可能省略这些字段，可用 `wavetable` 状态查询核对帧数。

先看 get_status 是否提供 waveFrame。下例使用已备份的 OSC 1，T 是固定的实例端口。有 waveFrameEndpoint 时 position 支持 0–256，旧版仅支持 0–255。生成器的 frames 仍是 1–256。末端可能只是最后一个关键帧的延续，先检查 isKeyframe 和 positions。group 从 1 开始。每次只编辑一个组的 Wave Source，保留其余组和后续处理器。File Source 和 Line Source 暂不支持。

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

### 先让用户听出差别

音色、律动和刺激感由演奏者试听判断。复用同一段 MIDI，保留速度、力度和尾音。先检查原始峰值和低频，再用恒定增益匹配试听响度。测试音量变化时保留原始电平。一次只变一项，给出一个具体听点。例如用同音高的两个短音和一个长音，对比固定失真和 LFO 驱动失真，听短音是否依然干净、长音在哪一拍变亮。允许用户选回原版。

- 乐器可用 REC > OUT 录制 3、5 或 10 秒的本机输出，含内置效果和 SAMPLE 试听。用 SAVE AS 保存。录制前停止无关试听，录制中不要运行会暂停音频的离线分析或导出。
- 绑定的 `--session` 不提供实时录音。MCP 仅在 `feedback.liveCapture` 为 true 且模型能实际听取 WAV 时才使用 `listen`。检查录音帧数、信号和丢帧。没有听觉能力时交付试听材料和可验证的变化，不从频谱推断偏好。
- ErraSynth FX 或乐器之后的宿主插入效果、发送和总线请在宿主录制。离线单音可辅助核对瞬态和亮度，无法代替整段试听。

### 波表批处理与单条调制试听（开发版）

先核对 get_status 返回的能力和实际工具定义。以下例子省略已绑定的 instance。

#### 用 wave_frame 处理多帧

需要 waveRecipe。先用 get 读取 Wave Source 的 positions 和 revision。选择现有起止关键帧，最多 64 帧。下面的示例针对位置 0 到 255 的波表，让偶次谐波越往后越少，并在后半段逐渐收敛高频。请替换 revision 和位置。

~~~json
{"oscillator":1,"position":0,"op":"preview","revision":"从本次 get 读取",
 "recipe":{"endPosition":255,"steps":[
   {"op":"scale","band":"even","gain":1,"endGain":0.1},
   {"op":"scale","firstBin":9,"gain":1,"endGain":0.25}
 ]}}
~~~

- 预演返回每个关键帧的来源位置、基频幅度、峰值和按功率加权的谐波重心。只描述源帧，不包含后续修饰器或实际音频。确认后使用相同请求和修订号，改为 op=set。只需一次撤销。遇到过期修订时重新读取和预演。
- 1–8 步按顺序执行。reverse 反转内容，sortBrightness 按谐波重心从小到大稳定排序。两者都保留关键帧位置，基频跟着原帧移动。scale 只缩放第 2–1023 次谐波，保留基频和相位。band 可为 all、odd 或 even。firstBin 和 lastBin 为闭区间。gain 范围 0–2，多帧可用 endGain 按位置线性过渡。多步叠加为连乘。
- 配方不能与插帧、morph、partials 或 samples 混用。更改前先检查共用调制和有效扫表范围。不要为了加运动感而增加关键帧数。

#### 用 analyze_preset 试一条 FX 路由

如果乐器声明支持 patchTrial，可用同一份快照一次对比一组改动。在 analyze_preset 或内置 measure 中传入 phrase 和 patchTrial。先用 get_parameter 或 get 读取连续旋钮的原始值，再用 design.connections 或 mod_list 核对路由。下面是 patchTrial 字段的示例，仅在原值和路由吻合时使用。

```json
{"parameters":[{"name":"distortion_drive","from":6,"value":9},{"name":"distortion_mix","from":0.2,"value":0.35}],
 "routes":[{"slot":2,"source":"lfo_1","destination":"distortion_mix","fromAmount":0.75,"amount":0.4}]}
```

parameters 可含 1–8 个振荡器、滤波器、包络、LFO、宏或内置效果器的连续旋钮。用内部参数名和原始数值，不传单位对象。routes 可含 1–4 条现有调制。两组可省略其一。原值不符、旁通、重复、越界或直接改写调制槽会拒绝整组。勿与 routeTrial、keepReference、comparePhrase 混用。读取 patchTrial.applied 和 sharedBySlot 核对试算状态和共用来源的其他目标。顶层 sections 对应 B，patchTrial.referenceSections 对应 A，按相同时间窗返回未补偿的峰值和 RMS。尾部读数分别是 tailPeak 和 patchTrial.referenceTailPeak。使用外部 wavDir 可获得与下方相同的 A/B 文件。试算不写入当前工程，不代表用户授权应用。

当实例声明支持 offerPatch，可在 phrase 和 patchTrial 同级加 offerPatch=true。收到 review.state=pending 后，引导用户在 AI 页试听 A、B，点 Review 核对差异，再选 Apply B 或 Discard。等待用户操作，不要另行写入。一次保留一组对比，五分钟后失效。若无法匹配响度，返回 unavailable。已修改音色须重新试算。无界面草稿不提供此操作。

需要 routeTrial。先取 get_status(design=true)，查看 design.connections、sharedSources 和 fxChecks。确认信号到达已开启的内置效果。以下示例只在已有第 2 槽符合条件时适用。把当前 amount 复制为 fromAmount，替代深度放在 amount。

~~~json
{"phrase":{"notes":[{"note":33,"velocity":100,"start":0,"length":1.5}],"tailSeconds":0.5},
 "routeTrial":{"slot":2,"source":"lfo_1","destination":"distortion_mix","fromAmount":0.75,"amount":0.15}}
~~~

两版都来自同一次快照。A 保持原值，B 只在隔离引擎中改变该路由的深度。槽位从 1 开始，来源、目标和原深度需匹配，已旁通的连接将被拒绝。先试 amount=0 能检查固定效果与动态效果的差异。注意随机相位也能造成差异。只在用户希望应用时才重新核对当前路由，另用 set_modulation 修改。

不要混用 keepReference 或 comparePhrase。顶层读数对应 B，routeTrial.referencePeak 为 A 的采样峰值。routeTrial.applied 为 false，sharedDestinations 列出相同来源的其他目标。传入 wavDir 后 referenceWav 和 wav 分别为原始 A 和 B，matchedA 和 matchedB 是可用时的等响对照。内置 Agent 的 measure 支持相同试听参数且只返回数据。

### 连续 MIDI 乐句和等响试听（开发版）

同时检查乐器实例的 phraseRender 能力和 Bridge 的 analyze_preset 工具定义中的 phrase。保持同一个 instance。使用音符事件，不需要修改钢琴卷帘。可在已绑定会话的 --help 里找 phrase 示例。

~~~json
{
  "phrase": {
    "units": "beats", "bpm": 120, "tailSeconds": 1,
    "notes": [
      {"note": 36, "velocity": 100, "start": 0, "length": 0.25},
      {"note": 36, "velocity": 90, "start": 0.5, "length": 1}
    ]
  },
  "keepReference": true
}
~~~

1. 给 analyze_preset 上述参数。可增加 wavDir 指向已有绝对目录，另存原始浮点 WAV。只需测量时省略目录。源码 CLI 用 analyze --phrase 请求文件.json --port 端口 --instance-id 实例ID。内置 measure 使用相同的乐句与参考字段，只返回测量值。
2. 保留 referenceId，调整一个参数。保持 phrase 完全相同，去掉 keepReference，增加 comparePhrase 字段，值取 referenceId。要输出试听文件请同时传 wavDir。每实例只保留最新一次主动保存的参考，关闭实例即失效。速度、事件或采样格式不同会拒绝比较。
3. wav 为本次原始音频。comparison.deltaLU 为 B 减 A 的原始响度差。matchedA 和 matchedB 均用固定增益衰减，目标取较安静者且不高于 −21 LUFS，留至少 2 dB 采样峰值余量。按 K 加权、400 ms 窗和双门限估算，复核差值超过 0.2 LU 时不输出配对文件。静音、低于门限或短于 400 ms 看 matchUnavailable。无法据此判断偏好。
4. sections 逐秒列出整体混音的线性 peak 与 rms。tailPeak 是最后松键后的峰值，endPeak 是末 50 ms 的峰值。若仍明显有声，加长尾音并重新做两版。保留原始电平用于检查动态。隔离渲染包含内置效果，排除用户模块机架和宿主效果。

若返回 rawLevels，按 reference（参考 A）、candidate（对比的 B）或 render（单次）查看匹配前的全段采样峰值 samplePeakDbFS，峰值为零时为 null。overFullScale 仅在峰值超过 0 dBFS 时为真，不能据此断言已削波。若距满刻度不足 2 dB，suggestedCutDb 给出达到 targetPeakDbFS 的建议降幅，向上取整到 0.1 dB，未自动应用。

当 `includesUserRack=false` 时，隔离渲染没有经过用户模块机架。`excludedUserModules` 列出跳过的模块数。请在宿主中复查机架后的实际峰值，勿用 rawLevels 判断最终输出是否过载。

每次 1–128 个音符。note 为 0–127，velocity 为 1–127 的整数。start 非负，length 为正。units 默认 seconds，使用 beats 时以四分音符为一拍。速度默认跟随快照，可指定 20–300 BPM。支持和弦、不同音高重叠和同音衔接，拒绝同音交叠。尾音默认 1 秒，可设 0–15 秒。总长 0.05–30 秒，最多 576 万帧，支持 16–384 kHz 单声道或立体声。相位随机的音色建议重复测量。

### 0.4.10 多音区和力度检查

确认绑定实例支持 `noteGrid` 后，对 `analyze_preset` 传入 `{"grid":{}}`。默认从同一份乐器快照分别渲染 MIDI 36、48、60、72、84，每个音高测力度 40、80、120，各 2 秒。每个组合使用独立引擎，不含用户效果架。音区检查和波表试听每次会先丢弃 0.5 秒的预热渲染，WAV 和统计只包含正式演奏。检查不会应用或取消已有的波表候选。

可以按音色的实际使用范围缩小检查，例如贝斯用 `{"grid":{"notes":[28,36,43,48],"velocitiesMidi":[50,110]},"seconds":1.5}`。音高取 0–127 的 1–5 个整数，力度取 1–127 的 1–3 个整数，分别严格递增。单音时长 0.05–5 秒。顶层可加 `raw=true` 获取完整读数，或加 `wavDir` 指向已有绝对目录，每个组合输出一个浮点 WAV。没有指定目录时不写文件。

- summary.nearSilent 列出全段峰值低于 0.00001 的组合，atOrAboveFullScale 列出达到或超过 1 的组合。两者均用 [音高, MIDI 力度] 标记。浮点满刻度不能证明已发生削波。
- byVelocity 按同一力度比较有声点的全段 RMS，spreadDb 是最大和最小值之差。可比较 renders 中同一音高不同力度的 fullRmsDb。少于两个有声点时不计算跨度。
- 单次读数适合初筛。慢起音、分区、随机相位和力度映射都可能影响结果。复查单点用 `{"isolated":true,"repeats":3,"note":60,"velocity":0.6299212598425197,"seconds":2}`，其中 velocity 为 MIDI 力度 80 除以 127。不要将这些单音测量当作和弦、松键尾音或听感结论。

### Bridge 1.9.2 的修改前后对照

1. 在已绑定的同一实例上，修改前给 `analyze_preset` 传 `{"isolated":true,"repeats":3,"note":45,"seconds":2,"trackChanges":true}`，保存完整 JSON 报告 A。必须是当前音色，不能传 path。每次对照都排除用户效果架。跟踪会额外读取两次完整参数表，按需开启。
2. 修改后把 A 作为对象传入 `compareTo`。例如目标是提高频谱重心，可同时传 `"directions":{"centroidHz":"higher"}`。不要手抄、四舍五入或删改报告字段。Bridge 会话可分别用 --stdin 或 --file 传入请求，跨进程无须保存服务器状态。旧报告只能比较原有测量值。
3. 查看 comparison.changes 中的 parameters、wavetables、routesBySlot。它们对应基础参数、渲染后的波表身份、按槽编号的调制连接。null 表示该侧没有此连接。恢复默认值也会显示。patchState 仅存偏离默认值的参数及默认表摘要，不降低精度。测量起止状态不一致时先等编辑结束，再重新测量。
4. 查看 comparison.signal 和 metrics。directions 只判断用户明确指定的数值方向，higher 或 lower。matched 表示方向符合，opposite 表示反向，inconclusive 表示证据不足。rmsDb 是稳定段电平，不能等同于感知响度。crest 是峰均幅度比。静音、间歇信号和重叠区间不能证明达到了目标。
5. 不把同时发生的变化说成因果关系。读取是分步的，不能捕捉期间改动后又恢复的状态。采样内容、节奏及用户效果架未纳入此差异表。主观要求仍需同条件试听；无听觉能力时交给用户确认。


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