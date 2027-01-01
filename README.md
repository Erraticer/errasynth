# ErraSynth

ErraSynth by Erraticer is a free, open-source wavetable synthesizer built on
a fork of [Vital](https://github.com/mtytel/vital). Shape a patch in the
ErraSynth editor, ask the **built-in AI** to edit it, or connect an
**external Agent** through the local ErraSynth Bridge. ErraSynth FX is a
separate effects processor for audio tracks.

[Official website](https://errasynth.pages.dev/) ·
[Hear the factory presets](https://errasynth.pages.dev/#listen) ·
[中文试听](https://errasynth.pages.dev/zh/#listen) ·
[中文入门](https://errasynth.pages.dev/zh/guide/) ·
[Windows downloads](https://errasynth.pages.dev/#windows) ·
[macOS beta](https://errasynth.pages.dev/#macos) ·
[Linux Pilot 1](docs/LINUX.md) ·
[GitHub releases](https://github.com/Erraticer/errasynth/releases)

![ErraSynth 0.4.27 playing Tendon Coil with a 3D wavetable, two waveform views and the LFO shape above the keyboard](docs/screenshots/0.4.27/osc.png)

[Hear Tendon Coil (6 s)](https://errasynth.pages.dev/assets/solo/audio/factory-tendon-coil-solo.mp3) ·
To try this Neurofunk bass, open **Tendon Coil** from the Sessions library,
click **DEMO** and switch the first oscillator to **3D** on the **OSC** tab.

## Download

| Platform | Packages and release status |
| --- | --- |
| Windows 10 / 11 x64 | [Windows 0.4.30 installers, ZIPs, sources and checksums](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30). Both the instrument and FX include standalone and VST3 builds. Windows binaries are unsigned. |
| macOS 13+, Apple Silicon or Intel | [0.4.30 Beta 1 downloads](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30-macos-beta.1) · [Choose a build](docs/MACOS_BUILD.md). Separate arm64 and x86_64 ZIPs. Each includes the instrument and FX as apps, VST3 and AU. Ad hoc signed, without Apple notarization. |
| Ubuntu 24.04 x86_64 | [0.4.30 Pilot 1 downloads](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30-linux-pilot.1) · [Verify, run or build](docs/LINUX.md). Unsigned Standalone and VST3 instruments with Bridge 1.15.2. Choose the full Sessions bundle or the smaller download if you already have the presets. |

Release notes by platform · [Windows](https://errasynth.pages.dev/changelog/#windows) · [macOS](https://errasynth.pages.dev/changelog/#macos) · [Linux](https://errasynth.pages.dev/changelog/#linux)

**Windows ZIPs** · [Instrument (216.9 MiB)](https://github.com/Erraticer/errasynth/releases/download/v0.4.30/ErraSynth_Windows_x64_v0.4.30_f6e6496.zip) · [FX (31.3 MiB)](https://github.com/Erraticer/errasynth/releases/download/v0.4.30/ErraSynth_FX_Windows_x64_v0.4.30_f6e6496.zip) · [ZIP checksums](https://github.com/Erraticer/errasynth/releases/download/v0.4.30/SHA256SUMS-Windows-ZIP.txt)

**Sessions for Windows, macOS and Linux** · [1,616 presets](https://github.com/Erraticer/errasynth/releases/download/v0.4.30/ErraSynth-Sessions-1616-v0.4.30.zip) · [SHA-256](https://github.com/Erraticer/errasynth/releases/download/v0.4.30/SHA256SUMS-Sessions.txt). Follow the included instructions and keep your own edits.

**Older Mac release** · Apple Silicon 0.4.15 Beta 1 can browse and load presets but cannot play embedded DEMOs or their CC1 mod-wheel curves. Saving a preset in this beta drops the embedded MIDI and tags from the new file. Keep the original files and ZIP. Save edits under a new name.

Back up presets, MIDI and projects. Close your DAW, standalone app and Bridge.
For an installed copy, rerun setup in the same scope and folder without uninstalling.
For a ZIP, extract the whole archive into a new empty folder away from the old copy. Run the app in `Standalone` or
copy the complete `.vst3` folder from `VST3` to a location your DAW scans.
The app may share settings and presets with an installed copy.
Use `SHA256SUMS.txt` for Windows installers and their sources. Check each
experimental archive against the checksum table on its own release page.

## Audition a preset

In **PRESETS**, click to load a sound. Hold a row with a DEMO for about 350 ms to listen. Release to stop and keep the sound loaded. For continuous playback across pages, click **DEMO**.
Switch to **OSC** or **FX** while it plays. Use the top bar to stop.
In **ROLL → DEMO**, use **Copy to PROJECT…** to edit a copy. For compatible phrases, choose **Copy with CC1** or **Copy notes only**. Either replaces the current phrase, loop, swing and wheel data. PROJECT uses its own tempo and rounds notes to 1/96 of a beat. Wheel points stay at their beat positions when notes move. **Save preset + MIDI…** writes a new preset. Ordinary **SAVE** keeps the original demo.

**Before using 0.4.26**, save a separate project copy in 0.4.27 and export PROJECT MIDI. Saving in 0.4.26 drops PROJECT mod-wheel points.

Sessions still includes 1,616 presets with embedded MIDI. Of these, 1,196
are previews and independent listening review is still in progress.
The instrument installer selects Sessions by default. You can deselect it.
With the instrument ZIP, run `Sessions\AddSessions.exe` as your regular user
to import the library. Existing files with matching names are preserved.
The FX packages omit Sessions.

Keep old VST2 plug-ins in their original locations for existing projects.
Windows 0.4.30 does not ship VST2 or convert projects to VST3.

## Play a note and soften its attack

1. Open the **ErraSynth instrument** standalone on Windows. Select an audio
   output if needed. Click **DEF** to load the default patch, then hold a key
   on the on-screen keyboard at the bottom of **OSC**. Start in a fresh
   instance so you can keep any patch you were working on.
2. In **OSC**, select **ENV 1** and increase its **ATTACK** to around
   **120 ms**. You can make that same one-parameter edit through either
   Agent path below.
3. Replay the same note at the same velocity and volume. Try a short tap
   and then a longer hold. Compare how quickly each note reaches full
   level before and after the edit. On this disposable patch, **DEF**
   returns you to the starting sound for another comparison.

[Compare the two notes online](https://errasynth.pages.dev/guide/) or
download the editable [default](site/assets/attack/default.errasynth) and
[soft attack](site/assets/attack/soft.errasynth) presets. Only the attack
setting differs. Both clips were rendered with ErraSynth 0.4.21.
The [website gallery](https://errasynth.pages.dev/) shows the editor pages.

## Two ways to work with an Agent

### Built-in AI

Open the **AI** tab in the Windows instrument. Configure a compatible
model endpoint and model name, plus a key if the endpoint requires one.
The endpoint can run locally or be hosted by a provider. The model needs
to support tool calls to make edits from chat.

> On this default patch, change only ENV 1 Attack to 120 ms. Read the
> value back and tell me what changed. I'll play the note myself.

The chat's tools can edit engine parameters and connect modulation. Check
the result in the editor and play the patch yourself. [AI tab in 0.4.27](docs/screenshots/0.4.27/ai.png)

### External Agent

The Windows instrument installer includes **Agent Bridge 1.15.2**. Skill registration is optional. With the ZIP, use
`Standalone\AgentBridge\ErraSynthBridge.exe` in the extracted instrument ZIP.
Open **AI → EXTERNAL AGENT** on the instance you want to edit.

- **CHECK & COPY** on the Windows instrument verifies the local instance before copying its prompt. Paste it into a trusted desktop client that can run local commands. If the check fails, confirm the instance and Bridge path first. Windows FX uses the instrument’s Bridge.
- **COPY PROMPT** copies the handoff without the local check.
  The Agent needs permission to run local commands. This route uses the
  local Bridge and requires no MCP setup or ErraSynth AI provider key.
- **COPY MCP CONFIG** gives a client that supports local stdio MCP the
  configuration for launching the Bridge. Add its ErraSynth entry to
  your client's MCP settings and reconnect. Start with `list_instances`,
  then identify the intended instance before asking for the same attack edit.

On macOS and Linux, the optional Bridge uses a local Python interpreter. See the platform guides for permissions and paths. **CHECK & COPY** is specific to the Windows instrument.

Keep the target instance open for live edits. If several plug-ins share a
DAW process, confirm the instance by its port and instance ID before
writing. Text-only chat without local command execution or a local MCP
connection can provide instructions. Actual audio input depends on the
client and the available capture tools. [External Agent quick start (中文)](docs/AGENT_QUICKSTART_ZH.md)

For source integrations, the control server listens on loopback
(`127.0.0.1`) and uses newline-delimited JSON. The repository provides a
[Python CLI](tools/errasynth.py) and a [stdio MCP server](tools/errasynth_mcp.py).
Query the connected build for its supported controls and capabilities.

## 中文快速入门

实验版请先用空白工程试用。[macOS 13 及以上 Beta 1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30-macos-beta.1) 分 Apple Silicon 和 Intel 两包，各含乐器与 FX 的独立版、VST3 和 AU。
[Ubuntu 24.04 x86_64 Pilot 1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.30-linux-pilot.1) 提供独立乐器和 VST3 乐器，均带 Bridge 1.15.2。首次使用可选带库版，已有完整库可只下载程序。请按[苹果平台说明](docs/MACOS_BUILD.md)或 [Linux 指南](docs/LINUX.md)核对下载。

分平台更新日志 · [Windows](https://errasynth.pages.dev/zh/changelog/#windows) · [macOS](https://errasynth.pages.dev/zh/changelog/#macos) · [Linux](https://errasynth.pages.dev/zh/changelog/#linux)
用向导更新时先退出宿主、独立版和 Bridge，沿用原安装范围和目录，无需先卸载。
Windows 0.4.30 的乐器和 FX 均提供独立版和 VST3。旧工程请保留原 VST2 插件及目录，安装器不会自动转换工程。

跨平台[独立音色库](https://github.com/Erraticer/errasynth/releases/download/v0.4.30/ErraSynth-Sessions-1616-v0.4.30.zip)含 1,616 份预设，可用[专用校验表](https://github.com/Erraticer/errasynth/releases/download/v0.4.30/SHA256SUMS-Sessions.txt)验证。请按随包说明导入并保留个人改动。

**旧版 Mac 兼容性**　Apple Silicon 版 0.4.15 Beta 1 只能浏览和载入音色，不播放内嵌 DEMO 或其中的 CC1 调制轮曲线。另存的新文件会丢失原有 MIDI 和标签。请保留原件和 ZIP，把编辑结果另存为新文件，切勿覆盖原件。

在[官网下载区](https://errasynth.pages.dev/zh/#download)可选安装器或「免安装 ZIP」。ZIP 请用 `SHA256SUMS-Windows-ZIP.txt` 校验，先备份个人预设、MIDI 和工程，解压到新的空目录后从 `Standalone` 启动。给宿主使用时，复制 `VST3` 下的整个 `.vst3` 文件夹。免安装版可能与现有安装共用设置和音色库。

想试首页图里的低音，可以[先听 Tendon Coil](https://errasynth.pages.dev/assets/solo/audio/factory-tendon-coil-solo.mp3)，再到 **PRESETS** 搜索它，点 **DEMO**，切回 **OSC**，把第一个振荡器切到 **3D**。

在 **ROLL → DEMO** 点 **Copy to PROJECT…**。兼容乐句可选择「带 CC1 复制」或「仅复制音符」。两者都会替换当前乐句、循环、摇摆和轮控。PROJECT 使用自己的速度，音符按 1/96 拍取整。移动音符不会移动轮控点。点 **Save preset + MIDI…** 可将编辑后的乐句另存到新预设，普通 **SAVE** 保留原示范。

乐器安装器默认勾选 Sessions，可取消。使用乐器 ZIP 时，以普通用户身份运行 `Sessions\AddSessions.exe` 导入。全库 1,616 份预设均带 MIDI，含 420 份正式音色和 1,196 份预览音色，预览音色尚未全部完成独立听审。同名文件会保留，FX 不带音色库。

**用 0.4.26 重存工程会丢失 PROJECT 调制轮控制点。** 请先在新版另存工程副本并导出 PROJECT MIDI。

在 **PRESETS** 点按加载音色，按住带示范的条目约 350 毫秒试听。松手停止，音色保持加载。点 **DEMO** 后可切到 **OSC** 或 **FX** 边听边调，顶栏可停止播放。

以下操作以 Windows 为例。

1. 在[官网 Windows 下载区](https://errasynth.pages.dev/zh/#windows)选择
   **ErraSynth** 乐器，安装前核对 SHA-256。给现有音轨加效果时选 **ErraSynth FX**。
   若用免安装 ZIP，请完整解压到新空目录。
   更换版本前请备份工程、个人预设和 MIDI。
2. 打开 Windows 乐器独立版，点 **DEF**。在 **OSC** 页按住底部琴键。
   把 **ENV 1 → ATTACK** 调到约 120 ms，再弹同一个键，比较短按与长按的起音。
3. 用内置 AI 时，在 **AI** 页配置支持工具调用的模型地址、模型名，以及服务要求的密钥。
   Windows 乐器安装器会更新 Bridge 1.15.2，个人技能注册可选。FX 沿用乐器的 Bridge。使用 ZIP 时保留 `Standalone\AgentBridge`。
   在 **AI → EXTERNAL AGENT** 中，Windows 乐器可用 **CHECK & COPY（检查并复制）** 核对本机实例后复制提示，再粘贴到获准执行本机命令的客户端。**COPY PROMPT** 跳过检查。支持本地 stdio MCP 的客户端可用 **COPY MCP CONFIG**。
   [外部 Agent 接入指南](docs/AGENT_QUICKSTART_ZH.md)

## Sound design and preset import

- **Synthesis and production** — edit wavetables, sample layers, envelopes,
  LFOs and modulation in the instrument, then sequence notes in **ROLL** or
  record the instrument output in **REC**. Windows also includes local
  audio-to-MIDI transcription. Registered plug-in parameters are available
  for DAW automation.
- **Effects** — use the built-in effects chain or the Faust module rack.
  Use the separately installed **ErraSynth FX** to process an existing
  audio track. [ErraSynth FX in 0.4.27](docs/screenshots/0.4.27/fx.png)
- **Preset import** — the browser reads Vital `.vital`, imports Serum 1
  `.fxp` and offers partial Serum 2 `.SerumPreset` import. The Serum
  readers map supported preset data to editable engine state. Parameter,
  modulation and sample coverage varies by preset, and playback can differ
  from the source synth. In **PRESETS → Options**, enable **Show Serum 2
  presets** to browse that format. The separate experimental option for
  larger Serum 2 sample banks has its own limits. [Format and import limits](docs/FORMAT-INTEROP.md)

Serum is a trademark of Xfer Records. ErraSynth is unaffiliated with
Xfer Records. The imported parameter tables derive from Ben Tesser's
GPLv3 **serum2vital** project. [Third-party notices](NOTICE.md)

## Build a custom effect / 制作自定义效果器

Open **MODULES → FAUST GUIDE**, or start with the
[Faust quick start](faust/README.md) and [factory examples](faust/src/).
Custom effects compile to WebAssembly.

From the repository root, run `python tools/pack_module_kit.py --zip ModuleKit.zip`
to export the lightweight ModuleKit. To prepare an offline kit, first run
`npm ci --ignore-scripts` in `faust/`, then pass
`--offline-cache "$(npm config get cache)"` to the packer from the repository
root. Release scripts accept that cache path via
`ERRA_MODULE_KIT_NPM_CACHE`. The packer verifies the locked npm archives
and rewrites the exported lockfile to use local paths. The target machine
still needs Node.js 18+ and npm.

[中文模块作者手册](faust/AUTHORING.md) ·
[自定义模块界面](faust/UI_GUIDE.md) ·
[外部 Agent 开发流程](faust/AGENT.md)

## Building

### Windows

Use a C++17 toolchain (MSVC on Windows), CMake, Ninja, Bash, the patched JUCE
tree and a matching patched Vital tree. See the [dependency patches](patches/)
and [CMake configuration](CMakeLists.txt). See the
[Wasmtime dependency notes](third_party/wasmtime/README.md) for the static
library and the [transcription model notes](resources/models/README.md) if
you need transcription in a source build.

- For a released build, use the matching `errasynth-source-<version>.tar.gz`
  and `errasynth-vital-source-<version>.tar.gz` from the same
  [GitHub release](https://github.com/Erraticer/errasynth/releases). The Vital
  archive includes the exact upstream snapshot, fork patch and setup
  script used to reconstruct the engine sources. The archive is produced
  and self-checked by [pack-vital-source.sh](scripts/pack-vital-source.sh).
- For a checkout, use [setup-vital.sh](scripts/setup-vital.sh) with the
  matching Vital snapshot. Use `--verify-snapshot` to check the content
  fingerprint, and set `VITAL_DST` to choose the patched output directory.
  The script reads `../vital-src` by default, or its `VITAL_SRC` environment
  variable for a different pristine snapshot. Point CMake's `VITAL_SRC`
  at the patched output. Use a short path on Windows.

From a developer shell, substitute your dependency paths:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DJUCE_PATH="<patched-juce>" -DVITAL_SRC="<patched-vital>"
cmake --build build --target ErraSynth_All ErraSynthFX_All
```

Windows builds Standalone and VST3 by default, even if local VST2 headers exist.
For a local VST2 build, supply your own Steinberg headers under
`third_party/vst2sdk/pluginterfaces/vst2.x/` and configure with `-DERRA_BUILD_VST2=ON`.
For release builds use a fresh build directory, `-DERRA_BUILD_VST2=OFF` and
`ERRA_PACK_VST2=0` for both packaging scripts. Existing CMake caches retain their settings. [VST2 SDK setup](third_party/vst2sdk/README.md)

The local [sync-build.sh](sync-build.sh) workflow expects VST2 artefacts. Review its paths and options before use.

### Experimental builds

Use the matching tag and source archives for each platform. Keep the supplied modules and Bridge files together. Start with a blank project. Automated host tests do not establish compatibility with your DAW or audio interface.

- [macOS source](https://github.com/Erraticer/errasynth/tree/v0.4.30-macos-beta.1) · [Build instructions](https://github.com/Erraticer/errasynth/blob/v0.4.30-macos-beta.1/docs/MACOS_BUILD.md) · [Previous Apple Silicon beta](https://github.com/Erraticer/errasynth/releases/tag/v0.4.15-macos-beta.1)
- [Ubuntu source](https://github.com/Erraticer/errasynth/tree/v0.4.30-linux-pilot.1) · [Build instructions](https://github.com/Erraticer/errasynth/blob/v0.4.30-linux-pilot.1/docs/LINUX_FIRST.md) · [Previous Linux pilot](https://github.com/Erraticer/errasynth/releases/tag/v0.4.23-linux-pilot.1)

## Source and documentation

| Path | Contents |
| --- | --- |
| [`Source/`](Source/) and [`Source/ui/`](Source/ui/) | Plugin integration, preset import, control server, and the ErraSynth editor |
| [`Source/Transcribe/`](Source/Transcribe/) and [`resources/`](resources/) | Basic Pitch / ONNX Runtime transcription and editor assets |
| [`tools/`](tools/) and [`faust/`](faust/) | CLI, MCP, validation tools and Faust effect sources |
| [`patches/`](patches/) and [`scripts/`](scripts/) | Vital and JUCE patches, dependency preparation and source packaging |
| [`site/`](site/), [`installer/`](installer/) and [`third_party/`](third_party/) | Website source, Inno Setup installers and third-party build inputs |

[Product brief (中文)](docs/PRODUCT_BRIEF.md) ·
[Preset delivery](docs/PRESET_DELIVERY_SPEC.md) ·
[VST3 MIDI CC mapping](docs/VST3_MIDI_CC.md) ·
[Skin format](docs/SKIN_FORMAT.md) ·
[Mascot format](docs/MASCOT_FORMAT.md)

References to `_notes/` in source comments refer to the project's private
development notebook. Public documentation lives in [`docs/`](docs/).

## History

The [changelog](CHANGELOG.md) follows the project's development phases and
links them to their commits. The joint instrument and FX release began
with v0.4.0. Early updates covered installer file handling, Agent
connectivity and live audio feedback. [Archived release notes](docs/release-notes/)
cover early versions. For current changes or the source revision of a
binary, use its entry in [GitHub Releases](https://github.com/Erraticer/errasynth/releases)
and the matching tag or release source archive.

## Contributing

Pull requests for small fixes, tests, documentation and translations are
welcome. For larger features or changes to sound, preset compatibility or
Agent behavior, [open an issue first](https://github.com/Erraticer/errasynth/issues/new/choose).
See [CONTRIBUTING.md](CONTRIBUTING.md) for review and build checks.
[Report a bug](https://github.com/Erraticer/errasynth/issues/new?template=bug_report.yml) ·
[Suggest a feature](https://github.com/Erraticer/errasynth/issues/new?template=feature_request.yml)

欢迎用中文或英文提交 PR、报告问题和提出建议。小修复可直接提交。新功能及影响音色、
预设兼容性或 Agent 接口的改动，请先开 Issue 讨论。

You can fork the project under the GPLv3. If you distribute a modified
build, follow the applicable licences and use your own product name.

## License

ErraSynth project code and the embedded Vital fork are **GPLv3**.
Vital's DSP, parameter system, modulation matrix and preset machinery
are the foundation of ErraSynth, with credit to **Matt Tytel and the Vital
contributors**. ErraSynth supplies its own editor, preset importers and
Agent interfaces. [GPLv3 text](LICENSE) · [Notices and attribution](NOTICE.md)

The project uses JUCE 8 under AGPLv3. For the combined work, the AGPLv3
section 13 source-offer requirements apply when users interact with a
modified version over a network. The bundled fonts, libraries and
models carry their own terms, and the Steinberg VST2 SDK headers are user-supplied.
[AGPLv3 text](LICENSE-AGPL-3.0.txt) · [Font licences](resources/fonts/README.md)
