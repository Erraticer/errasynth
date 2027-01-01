> Historical release information for 0.4.30. For this macOS 0.4.31 experiment see [the included source guide](MACOS_BUILD.md).
> 以下为 0.4.30 发布时的资料。本次 macOS 0.4.31 实验版见[配套构建说明](MACOS_BUILD.md)。

# ErraSynth 产品说明（权威版）

> **这份文件写给谁**：需要准确讲 ErraSynth 是什么的人或程序 —— 客服、自动回复机器人、
> 写文案的、接手的开发者。
>
> **规则**：版本和发布渠道按下方日期核对，其他功能以对应章节的核对日期为准，
> 所以本文只承诺"功能存在与否"，具体数字一律带日期。
>
> **2027-01-01** Windows 公开版为 **v0.4.30**，当前开发版为 **v0.4.31**。
> 同版本实验渠道为 [macOS Beta 1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30-macos-beta.1) 和 [Linux Pilot 1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30-linux-pilot.1)，构建和验收各自独立。
> 分平台更新日志 · [Windows](https://errasynth.pages.dev/zh/changelog/#windows) · [macOS](https://errasynth.pages.dev/zh/changelog/#macos) · [Linux](https://errasynth.pages.dev/zh/changelog/#linux)
> Windows 乐器支持在 ROLL 中将 DEMO 复制到 PROJECT。兼容乐句可选择保留调制轮（CC1）或仅复制音符。确认后替换音符、循环、摇摆和轮控。PROJECT 使用自己的速度，音符按 1/96 拍取整，轮控点保持原拍位。Save preset + MIDI… 将新示范存入预设副本，普通 SAVE 保留原示范。
> 用 0.4.26 重存工程会丢失 PROJECT 调制轮控制点。请先在新版另存工程副本并导出 PROJECT MIDI。
>
> 同一安装范围更新时沿用原目录和组件，无需先卸载。请先关闭宿主、独立版和 Bridge。可从 PRESETS → Options → Open presets folder 打开当前预设目录。
> Windows 0.4.30 乐器可选安装 1,616 份 Sessions 音色，默认勾选，每份均带 MIDI。沿用上一版的 420 份正式音色与 1,196 份预览音色，独立听审仍在进行。FX 不含音色库。
> Windows、macOS 和 Linux 用户可单独下载同一套 1,616 份预设。Apple Silicon 版 0.4.15 Beta 1 可浏览和载入音色，但不能播放内嵌 DEMO，另存时会丢失 MIDI 和标签。请保留原件，将修改另存为新文件。
> 在 PRESETS 点按加载音色，按住带示范的条目约 350 毫秒试听，松手停止并保留音色。要跨页播放，请点底部 DEMO。切到 OSC 或 FX 可以边听边调，点顶栏停止。新工程的示例播放独立于宿主走带，旧工程沿用原设置。
> MODULES 新增 Tidefold 和 Tide Teeth。修复一种多实例杂音，改善中文路径下的模块加载。MPE 上下区主通道的 CC64 现在对区内音符生效，升级前请备份旧工程并检查踏板自动化。
> 0.4.21 默认在同一进程的同一插件模块内复用内容相同的多分区采样缓冲。分区映射和编辑保持独立，工程仍内嵌采样。Serum 2 大型采样组的扩展导入仍需显式开启，详见 [导入说明](https://github.com/Erraticer/errasynth/blob/872c48b81943f5c7733b71b42c4a2ea37e961aff/docs/FORMAT-INTEROP.md#multi-sample-import-and-memory-use)。
> 0.4.20 改进了 Serum 2 采样与调制映射、预设切换和 Serum 1 波表位置读取。内置与外部 Agent 支持组合试算，Windows 乐器安装包中的 Bridge 1.13.0 可在没有活动实例时生成音色草稿。
> 0.4.17 随附 Faust 工具包，支持内置 AI 波表对比和外部 Agent 单模块测量。
> 0.4.16 修复了线程名接口可能导致 Windows 10 LTSB 2016 无法启动独立版或加载插件的问题。尚未在该系统真机验证。
> 0.4.11 新增三个独立的 Frame Blend 开关。Windows 合成器实测有 855 个运行时控制项、877 个静态参数定义，并向宿主注册 855 个 JUCE 参数。
> MATCH（采样→预设）已下架，
> 换成 **TRANSCRIBE** ——采样转 MIDI，见 §4 的 09。

---

## 1. 三句话版本

1. **ErraSynth 是一款免费开源的波表合成器**，使用 [Vital](https://github.com/mtytel/vital) 的合成引擎，提供独立设计的编辑器、预设导入器和控制接口。可在独立版或 DAW 中手动设计音色。
2. **支持导入 Vital 和部分 Serum 1 / 2 预设**。可映射的设置会转成可编辑的合成器状态。依赖的素材和引擎差异会影响听感，详见[导入范围](https://github.com/Erraticer/errasynth/blob/872c48b81943f5c7733b71b42c4a2ea37e961aff/docs/FORMAT-INTEROP.md)。
3. **AI 功能可选**。Windows 乐器的内置对话需要配置支持工具调用的兼容端点、模型名和所需密钥，外部 Agent 可通过 [Agent Bridge](AGENT_QUICKSTART_ZH.md) 调整波表、调制与效果。模型能否直接听音频取决于模型及其客户端。使用第三方模型服务可能产生费用。

---

## 2. 事实卡

| 项 | 值 | 备注 |
|---|---|---|
| 产品名 | ErraSynth | 厂商名 `Erraticer`（插件里显示的作者名） |
| 版本 | 开发版 **0.4.31** | 见 CMakeLists.txt。Windows 公开版以 site/facts.json 为准 |
| 构建标识 | 形如 `0ee938d` | 安装包文件名里带 commit 短 hash，用于对上是哪次构建 |
| 许可 | **GPLv3**（整份产品） | 见 §9；引擎 fork 自 vital，所以必须 |
| 平台 | Windows 10 / 11 x64 正式版、macOS 13 及以上实验版、Ubuntu 24.04 x86_64 实验版 | 各平台独立发布 |
| 格式（Windows） | Standalone、**VST3** | 乐器和 FX 分别安装 |
| Linux Pilot 1 | [下载](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30-linux-pilot.1) · [指南](LINUX.md) · [源码](https://github.com/Erraticer/errasynth/tree/v0.4.30-linux-pilot.1) | 仅独立乐器和 VST3 乐器 |
| macOS Beta 1 | [下载](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30-macos-beta.1) · [指南](MACOS_BUILD.md) · [源码](https://github.com/Erraticer/errasynth/tree/v0.4.30-macos-beta.1) | Apple Silicon 和 Intel 分包，均含乐器和 FX |
| 格式（macOS） | Standalone、**VST3**、**AU** | **不出 VST2**（也借此避开 Steinberg 头文件的分发限制） |
| 运行时控制项 | **855** | = 789 引擎本体 + 64 用户模块槽 + 2 零散控制 |
| 引擎静态参数 | **877** | 静态定义数，含未注册到宿主的参数 |
| 用户模块槽 | **64** | MODULES 页的 8 个模块各有 8 个参数槽 |
| 皮肤色槽 | **59** | 一个 `.erratheme` 覆盖 59 个颜色 |
| 页面 | **10 个标签页** | AI / OSC / SAMPLE / FX / MODULES / MATRIX / ROLL / REC / TRANSCRIBE / PRESETS |
| 效果器 | **10 块踏板** | 见 §5 |
| 引擎结构 | 3 振荡器 · 2 滤波器 · 6 包络 · 8 LFO · 4 随机源 | 来自引擎常量，非估算 |
| 控制口 | `127.0.0.1`，从 **9765** 起找第一个空闲端口 | 多开实例会看到 9766、9767… |
| 公开下载 | [v0.4.30](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30) | Windows 合成器与 FX 安装器和免安装 ZIP，另有项目、引擎及 ModuleKit 编译器源码 |

> 控制项数量请注明版本、产品和计数方式。编写脚本时应查询目标实例实际提供的参数。

---

## 3. 它解决的问题

用免费合成器的人通常会撞到两堵墙：

**① 别人的预设用不了。** Serum 的 `.fxp` 和 `.SerumPreset` 是闭源格式，vital 读不了；
vital 的 `.vital` 反过来 Serum 也读不了。买过的音色库、收藏的 preset，换一个合成器就归零。
ErraSynth 在**加载那一刻**把这三家解析成自己的引擎状态 —— 所以音色是真的在跑，不是
一段渲染好的采样。

**② 合成器只能用手调。** 想让 AI 帮你调音色，中间没有接口：插件 API 各异、要写胶水代码、
每个宿主一套。ErraSynth 把每个控制项放到本地 socket 上，**按名字寻址**而不是按编译进去的
索引，于是"把 cutoff 调到 60"是一句能执行的话，不管调用者是 Python 脚本、MCP agent，
还是编辑器里的 AI 页面。

---

## 4. 十个页面

标签栏就这十页，没有别的入口。**顺序即产品顺序**：AI 在最左，因为"把乐器交给 agent"
是这个项目的起点。

| # | 页 | 干什么 |
|---|---|---|
| 01 | **AI** | 接自己的模型（OpenAI 兼容端点 + 自己的 key）。它读参数、改参数、连调制矩阵、改皮肤配色、也能让服务生成一段音频放进采样槽 |
| 02 | **OSC** | 三个振荡器，各自带 wavetable 显示、morph、unison、自己的滤波器路由；双击打开**自研的波表编辑器** |
| 03 | **SAMPLE** | 采样层，带波形视图与分区编辑，和三个振荡器并列 |
| 04 | **FX** | 十块踏板，点任意一块展开它自己的面板 |
| 05 | **MODULES** | 用户模块机架，最多同时加载 8 个模块，共 64 个参数槽 |
| 06 | **MATRIX** | 调制矩阵，按名字连接，每条带曲线与深度 |
| 07 | **ROLL** | 钢琴卷帘：GRID / SNAP / STAMP / SCALE；整个 pattern 也能从控制口读写 |
| 08 | **REC** | 录音：录 OUT（合成器自己的输出）或 IN（外部输入），3s / 5s / 10s，裁好送进 SAMPLE |
| 09 | **TRANSCRIBE** | 采样转 MIDI：拖一个 wav 进去（或点按钮选），在波形上框出要的那一段，按一下就把里面的**音符**写到钢琴卷帘的当前两小节。**能用了**（2026-10-24 晚修好），前身 MATCH 已下架 |
| 10 | **PRESETS** | 预设浏览；也是三家里外预设的导入入口 |

> **09 这一格现在怎么讲**：它是"录音进去、音符出来"，**不是**转成预设、也不是克隆音色。
> 三个刻意不做的：**不导出 .mid**（卷帘本身就是成品，导出会把接下来要改的 pattern 丢掉）；
> **不匹配速度**（选区按原速落位，超出卷帘的音符被计数报告，而不是拉长——一小节的乐句
> 拉成四小节，是"看起来对的错答案"）；**不在界面线程上推理**（跑在工作线程，界面不卡）。
>
> 操作只有一条动线：拖进来 → 拖选区（按住选区就试听**采样本身**，绕开合成器的包络/滤波/总音量）
> → 按转换。试听那一步是为了先回答"这是我想要的那段吗"，再花一次推理。
>
> 引擎是 **Spotify Basic Pitch**（Apache-2.0，226 KB，随包装），两秒一个窗口、CPU 上约 13 ms。
> 别人问"能认和弦/鼓吗"→ 回答"认单声部音符，混音里先框出你要的那一声部"。
> 上一版内测包（`b33fad9`，10-23）里的 **MATCH（采样→预设）已经不在了**：回退点在
> tag `match-final-20261024`。
> 有人问"MATCH 呢"→ 回答："那个方向放弃并归档了，同一页改成了采样转 MIDI，现在能用了。"

**十页上的每一项，今天都能从控制口调到。** 这是设计约束，不是顺带实现的：
界面上的控件是按引擎参数表生成的，所以不存在"只有手能点"的参数。
（09 TRANSCRIBE 也一样：它有控制口命令 `transcribe`，参数是 path / bpm / startSeconds 等，
返回认出来的音符列表。）

---

## 5. 引擎与音色能力

引擎 = vital 的 DSP + 调制系统 + 参数树，我们 fork 后打了补丁（第十个效果槽、
reverb 立体声宽度、EQ 的 dry/wet 等）。

| 类别 | 有什么 |
|---|---|
| 振荡器 | **3 个**，每个有 wavetable 位置 / warp / morph、unison（声数、detune、blend）；每个可分别路由到滤波器 1、滤波器 2、两者、效果链或直出 |
| 采样 | 采样层回放，带波形视图与 zone 编辑 |
| 滤波器 | **2 个**，型号可选（12 dB / 24 dB、Notch Blend / Spread、B/P/N 等） |
| 包络 | **6 个** |
| LFO | **8 个**（可同步 BPM） |
| 随机源 | **4 个** |
| 调制 | 调制矩阵 + per-voice 来源：aftertouch、mod wheel、力度、音高；每条连接带曲线与深度 |
| 效果器 | **10 块踏板**：distortion、chorus、flanger、phaser、compressor、EQ、delay、reverb、frequency shifter、filter FX |
| 声音设置 | polyphony、voice priority / override、velocity tracking、oversampling、BPM |
| MPE | 顶栏 **MPE** 按钮（SKIN 左边，点亮为开）；弯音范围在 SETTINGS ▸ VOICE & GLIDE ▸ TUNING |
| 预设自带调制 | 支持；导入 Serum 时若引擎没有对应目的地，导入器会记一条"替代/丢弃"的说明 |

---

## 6. 三条独有能力（用户最常问的三件事）

### 6.1 AI 页面

- 位置：标签栏第一页。
- 需要支持工具调用的 OpenAI 兼容 HTTP 端点、模型名和端点需要的密钥。可以连接本地服务或第三方服务，第三方服务的费用由用户承担。
- 能做什么：读参数、改参数、连/断调制、换肤改色、弹音符试听、离线测量渲染结果、
  浏览与加载库里的预设和波表、让配置的生成服务出一段音频进采样槽。
- 动作范围取决于当前工具列表。参数回读能确认数值，音频分析能提供测量结果，只有实际接收了音频的模型才可描述直接听到的效果。

### 6.2 外部 Agent 与脚本

- Windows 乐器安装器安装或更新 Agent Bridge 1.15.2，个人 Skill 注册可选。FX 沿用乐器桥。Windows 乐器在 AI → EXTERNAL AGENT 用 CHECK & COPY 核对本机实例后复制提示，交给有本机命令权限的可信客户端。COPY PROMPT 跳过检查。支持本地 stdio MCP 的客户端可用 COPY MCP CONFIG。
- macOS 和 Linux 的外部控制脚本需要本机 Python。客户端需获准启动解释器、读取脚本和访问本机实例。普通演奏无需启动脚本。
- 先确定目标是乐器还是 FX，再核对端口和实例 ID。同一宿主可加载多个插件，单凭 PID 无法确认目标。详见[接入说明](AGENT_QUICKSTART_ZH.md)。
- 协议：本机 `127.0.0.1` 上的 TCP，**换行分隔的 JSON**，一问一答。
- 端口：从 `9765` 起找第一个空闲口；多个实例（独立版 + DAW 里的插件）各占一个。
  当前端口显示在 **SETTINGS ▸ DIAGNOSTICS** 的只读框里（可选中复制）。可用环境变量
  `ERRA_SYNTH_PORT` 指定起始端口。
- Windows 实例发现使用 `%APPDATA%\ErraSynth\instances\` 下的实例卡。由客户端读取，避免公开实例卡或访问令牌。
- 客户端（仓库自带，零依赖）：
  - `tools/errasynth.py` —— 命令行。`instances` / `info` / `list` / `get` / `set` /
    `setmany` / `reset` / `mod` / `import` / `note` / `pattern` / `settings` /
    `diagnostics` / `watch` / `raw` 等。
  - `tools/errasynth_mcp.py` —— 同一批命令包成 **MCP 工具**，agent 像调别的工具一样调。
- 为什么是 socket 而不是插件 API：独立版和 DAW 内插件**行为一样**，不需要 SDK，
  任何能开 TCP 连接的语言都能用。协议本身就是接口。

### 6.3 预设导入

| 来源 | 扩展名 | 说明 |
|---|---|---|
| Serum 1 | `.fxp` | 按**文件内容**派发，不看扩展名 |
| Serum 2 | `.SerumPreset` | 同上 |
| vital | `.vital` | 原生 |

- **实测（我们这台机器上的库）**：Serum 2 库 **626 个 preset 全部导入成功、0 失败**；
  Serum 1 库扫了 3552 个 preset，其中引用到的波表 **81.3% 能解析到**。
- **导入失败 vs 缺素材是两件事**：Serum 的 preset 只是一张"指向波表 / 噪声文件"的单子。
  如果这台机器没装对应波表，音色会缺料 —— 那不是导入器的问题，是库里没有那个文件。
  波表放在 Serum 的 `Tables` 目录里，装过 Serum 就有。
- **限制（必须照实说）**：Serum 2 的 macro、Serum 2 自己的 LFO、部分 warp 模式、
  FX bus 路由在引擎里**没有对应物**，导入器会用最接近的设置替代并记一条说明。
  所以"能读"≠"逐参数一模一样"。要精确复刻某个 Serum 音色，请把它当起点而不是终点。

**原生保存**：从产品里存 preset 默认写 `.errasynth`；在 DAW 里保存工程则由宿主自己存插件状态。

---

## 7. 周边功能

### 皮肤

- 一份皮肤是一个纯文本 `.erratheme` 文件，覆盖 **59 个颜色槽**（明暗、圆角、阴影都在内）。
- 通过顶部 **SKIN** 菜单选择 `NeuLight`、`Mist`、`Porcelain` 或 `Graphite`。升级时保留用户目录里的同名皮肤。
- 皮肤放在 `Documents\ErraSynth\Skins\`，换肤即时生效。
- 也能读旧格式 `.vitalskin`。
- 59 个槽同样开给 AI：控制口有 `skin` 命令族，AI 页有 `skin_list` / `skin_set` /
  `skin_save` / `skin_load` 四个工具，改坏有 undo。

### 小人（mascot）

- 一个跟着 BPM 动的小窗口，独立于主界面，无边框、置顶、可拖动。
- 两个状态：`idle` 待机 / `active` 跟着拍子跳。
- **用户自己做角色**：一个文件夹 + 一个 `mascot.json` + 一串 PNG 帧，不需要写代码。
  画布 108×88 逻辑像素（交付 216×176，2 倍）。
- 右键菜单：`Character ▸`（换角色，**不用重启**）、`Size ▸`（窗口尺寸档位）、隐藏。
- 出厂角色由程序在首次运行时播种，所以"删掉不会自己长回来"。
- `Size ▸` 四档（100/125/150/200%），`main` 上已实现（`osui::kMascotScales`
  = `{1.0, 1.25, 1.5, 2.0}`，小人右键菜单）。

### 用户模块

- 在 MODULES → FAUST GUIDE 打开[开发指南](../faust/README.md)。把 ModuleKit 复制到可写目录。Windows 安装包内含离线编译依赖，需自备 Node.js 18+ 和 npm。
- 使用 LOAD .WASM 加载可信的模块，保留同名 JSON。要在模块库中显示，请先把成品文件夹复制到所选内容目录的 Modules 下，再刷新列表。
- [外部 Agent](../faust/AGENT.md) 可控制机架并测量单个效果器。测量用旋钮基值，不含实时调制、宿主自动化或其他串联模块。原生音色预设不保存机架，请保存宿主工程并保留模块文件。


### 波表

- **保存格式 `.errawt`** —— 2026-10-23 起是我们自己的容器：外壳带
  `format: errasynth.wavetable` / `formatVersion` / `generator` / `created`，
  里面装的仍是引擎的波表对象。**用普通文本编辑器能打开看。**
- **读取永远宽容**：`.errawt`、所有旧 `.vitaltable`、`.wav`（2048 帧）都能读。
  老波表库一个文件都不用动。
- ⚠️ 反过来不成立：`.errawt` **不能用 Vital 打开**，那是我们的格式了。
- 有自研波表编辑器：OSC 页双击振荡器的波表视图进入。0.4.13 也可点击波形右下角的 Edit。界面帧号从 1 开始，Agent 的位置参数仍从 0 开始。
- 0.4.12 支持在组件列表中增删、复制源组和调整处理器顺序。选中处理器可调相位、窗函数、频域滤波、斜率限制、折叠或扭曲。滑杆编辑最近的关键帧，松手生效；标有 ALL KEYS 的开关作用于该处理器的所有关键帧。

### UI 缩放

- 主界面 **5 档**：75% / 100% / 125% / 150% / 200%，整个窗口按比例缩放；选过的档位会记住
  （写在 `settings.json` 里，下次打开还是那档）。
- **放不下的档不会真的用上**：窗口按当前显示器可用区（扣掉任务栏；standalone 还扣标题栏）
  夹取，取"装得下的最大比例"。两个实测锚点：2560×1600 + 系统 150%（可用区 1707×1019 DIP）
  选 200% → 实际 **141%**；1080p 内屏 + 系统 150%（可用区约 1280×640–688 DIP）→
  实际 **87%–94%**，连 100% 都放不下。SIZE 按钮显示实际比例，菜单里放不下的档置灰并标注
  `greyed = taller than this screen`。偏好仍记用户选的那档 —— 换到能放下的屏幕上再打开就是它。
  原因：窗口高于可用区时没有滚动条也没有提示，底部（含 SETTINGS 的 DIAGNOSTICS / LIBRARY）
  直接看不见，而解释这件事的面板本身就在那里面。

---

## 8. 安装、目录与迁移

### 安装

- 安装向导提供简体中文和英文。
- [官网 Windows 下载区](https://errasynth.pages.dev/#windows) 提供合成器和 FX 两个安装器。两者均未签名，请核对发布页的 SHA-256。
- Sessions 会保留同名文件。若已勾选但导入未完成，请用目标账户以普通权限运行安装目录下的 `Sessions\AddSessions.exe`。
- Windows 正式版为 `0.4.30`，构建号 `f6e6496`。外部修改预设后，可在 **PRESETS → Options → Refresh library** 重新读取音色。
- 默认装到 `C:\Program Files\ErraSynth`（管理员安装）；
  选"仅当前用户"时退到 `%LOCALAPPDATA%\Programs\ErraSynth`。
- **VST3 装成 bundle**（`ErraSynth.vst3` 文件夹），放公共 VST3 目录，
  因为插件要在自己旁边找 `Modules\`。
- 0.4.30 不含 VST2。旧工程请保留原有 VST2 插件与目录，安装器不会把工程自动转换成 VST3。

### 内容目录（用户的东西都在这）

```
Documents\ErraSynth\
  Presets\     自己的预设（.errasynth）
  Wavetables\  波表（.errawt / .vitaltable / .wav）
  Samples\     采样
  Skins\       皮肤（.erratheme）
  Modules\     用户模块（.wasm）
  Mascots\     小人角色（一个角色一个文件夹）
  Agent\       给 AI 页用的技能文件
  MIDI\        导出的 pattern
  Generated\   生成服务产出的音频（可在 SETTINGS 的 GEN 行改到别的盘，
               改了就整份搬走、不再落在内容树里）
```

**机器状态不在这里**：设置、实例卡、诊断包都在 `%APPDATA%\ErraSynth\`。
所以备份/迁移用户内容 = 拷 `Documents\ErraSynth\` 就够。
唯一例外：`Generated\` 被 SETTINGS 的 GEN 行指到树外时，那份音频不在备份范围里。

### 第三方库位置

产品会去读你机器上已有的 Serum / Vital 库（只读）：

- Serum 1：`Documents\Xfer\Serum Presets`（找 `Tables` / `Noises` 子目录）
- Serum 2：自己的库（同样形状，新表在 `S2 Tables` 里）
- Vital：`Documents\Vital`

路径可在 **SETTINGS** 里改，或用环境变量 `ERRA_SYNTH_SERUM_DIR` / `ERRA_SYNTH_SERUM2_DIR` /
`ERRA_SYNTH_VITAL_DIR` 覆盖。**没装 Serum 也能用**，只是那些引用 Serum 波表的预设会缺料。

---

## 9. 许可（回答"能不能商用/闭源/改"时必须准确）

- **ErraSynth 整份是 GPLv3**，包括我们自己的代码和嵌进来的引擎。
  原因不是偏好：引擎是 vital 的 fork，vital 是 GPLv3，链接成一个产品后整体必须 GPLv3。
- **可以**：免费用（个人、商业作品都行）、改、分发、拿它做音乐卖钱。
- **必须**：分发二进制时一起提供源码（GPLv3 §6），衍生作品也用 GPLv3。
- **不能**：把它闭源打包卖、声称是你写的。
- 第三方：JUCE 8 是 **AGPLv3**（不是 GPLv3）；字体是 Apache 2.0 / SIL OFL；
  VST2 SDK 头文件受 Steinberg 条款限制，**仓库里不包含**（要从源码构建 VST2 得自己提供）。
- **商标**：Serum 是 Xfer Records 的商标，ErraSynth 与 Xfer 无关联、未获其背书。
  产品**不使用** vital 的名字或 logo 做品牌，只在署名处写"引擎 fork 自 vital（GPLv3,
  © Matt Tytel）"。

---

## 10. 系统要求与已知限制

**要求**

- Windows 10 / 11，**64 位**。使用 0.4.30 插件时，宿主需要支持 VST3。
- macOS 13 及以上按硬件选 arm64 或 x86_64。使用临时本机签名，未用 Developer ID 签名，未通过 Apple 公证。系统拦截时请停止并记录提示。
- 实验包不含 Windows 安装器、独立草稿进程或音频转 MIDI。自动化测试范围按各自发布记录核对。
- Ubuntu 24.04 x86_64 仅提供乐器。带库包和轻量包均含 Bridge 1.15.2。新用户可用带库包里的启动脚本试听 1,616 个预设。已有完整库可只下载程序。保留完整 VST3 包和资源。没有 FX、VST2 或自动安装更新。
- [Ubuntu 自动测试](https://github.com/Erraticer/errasynth/actions/runs/51999075885)使用 Xvfb、ALSA 空设备和 JUCE 测试宿主，已验证启动、MIDI 发声、状态恢复及五实例离线渲染。
- 手动合成和演奏可离线使用，无需 ErraSynth 账号或 iLok。启动更新检查和远程模型请求需要联网。

**已知限制（照实说，不要粉饰）**

| 限制 | 说明 |
|---|---|
| 签名与公证 | Windows 安装包未签名，Mac 实验版未做 Developer ID 签名和 Apple 公证。Linux 实验包未签名。系统可能拦截。 |
| Linux | 真实 DAW、实体音频与 MIDI、桌面 X11 和 XWayland 待测。原生 Wayland、JACK、直接 PipeWire 和其他发行版均未验证。 |
| Mac 实验版 | 两个架构分别验证。VST3 测试宿主不能证明真实 DAW 兼容，也不能证明 AU 注册或实体声卡可用。 |
| Serum 2 导入有损 | macro / S2 LFO / FX bus 等引擎里没有对应物，会替代并记说明 |
| 缺波表会缺料 | 预设只是"指向表"的清单；没装 Serum 的 Tables 就读不到 |
| `.errawt` 不是通用的 | Vital 打不开我们的波表 |
| 多开改端口 | 第二个实例是 9766，写脚本要按实例卡或 SETTINGS ▸ DIAGNOSTICS 里的端口来，别写死 9765 |
| 发布渠道 | GitHub Releases 公开下载 |
| 小人尺寸菜单 | ✅ 已进 `13f3549`（10-24 构建），右键 `Size ▸` 四档 |
| **MATCH 已下架** | 采样→预设那个方向放弃并归档（`match-final-20261024`）；09 页换成了 **TRANSCRIBE（采样→MIDI 音符）**，10-24 晚修好可用 |
| TRANSCRIBE 的边界 | 认单声部音符，不认和弦/鼓；不导出 .mid；不匹配速度（超出的音符计数报告） |
| 控制项数字 | Windows 0.4.21 为 855 / 877 |

---

## 11. 对外措辞纪律（这几条踩过坑）

1. **控制项数字**请区分 Windows 乐器的运行时控制项与引擎静态定义，数字沿用上方标明日期的实测记录。
2. **平台**须区分 Windows 正式版、Mac 实验版和 Linux Pilot 1。Windows 正式版以 [site/facts.json](https://github.com/Erraticer/errasynth/blob/872c48b81943f5c7733b71b42c4a2ea37e961aff/site/facts.json) 为准，实验版按各自的发布页核对。请注明 [Linux 的试用范围](LINUX.md)，不要把自动测试写成真实宿主验证。
3. **vital 的名字和 logo**：只能出现在署名句里，不能当品牌、不能进宣传素材
   （仓库里那批 `vital_*.svg` 是上游标记，不能上页面）。
4. **Serum**：可以描述性地说"能导入 Serum 预设"，但每次都要带无关联声明；
   不要用 Serum 的 logo 或模仿它的视觉。
5. **数字锚在"产物"上**：包名/体积/md5 只对某一次构建成立。写进任何长期文档都要带日期，
   或者干脆指向"群文件里的最新包"。
6. **端口不要写死** 9765 —— 同一台机器开两个实例就是 9766。

---

## 12. 真源索引（要核对时去这里）

| 要核对什么 | 去哪 |
|---|---|
| 控制数 / 引擎参数 / 导入回归 | `scripts/_acceptance.py`（断言的期望值就是真值） |
| 站点上出现的每个数字 | `site/facts.json` |
| 产品能力与文案（中英） | `site/index.template.html`、`site/wip.template.html` |
| 当前状态表（哪些能用） | `site/wip.template.html` 的 `#status` 十二行 |
| 预设导入缺什么 | `_notes/reports/conversion_gaps.md`、`_notes/reports/missing_wavetables.md` |
| 小人格式 | `docs/MASCOT_FORMAT.md` |
| 皮肤格式 | `docs/SKIN_FORMAT.md` |
| 波表容器 | `Source/WavetableFileFormat.h` |
| 控制口协议 | `tools/errasynth.py`、`Source/ControlServer*.cpp` |
| 构建与打包 | `scripts/build-line.ps1`、`pack-release.sh`、`pack-installer.sh` |
| 许可 | `LICENSE`、`NOTICE.md`、`SOURCE.md` |
