# ErraSynth

ErraSynth by Erraticer is a free, open-source wavetable synthesizer built on
a fork of [Vital](https://github.com/mtytel/vital). Shape a patch in the
ErraSynth editor, ask the **built-in AI** to edit it, or connect an
**external Agent** through the local ErraSynth Bridge. ErraSynth FX is a
separate effects processor for audio tracks.

[Official website](https://errasynth.pages.dev/) ·
[Listen & download presets](https://errasynth.pages.dev/guide/) ·
[中文试听与入门](https://errasynth.pages.dev/zh/guide/) ·
[Windows downloads](https://errasynth.pages.dev/#windows) ·
[macOS beta](https://errasynth.pages.dev/#macos) ·
[Linux Pilot 1](docs/LINUX.md) ·
[GitHub releases](https://github.com/Erraticer/errasynth/releases)

![ErraSynth OSC page showing the oscillator and modulation controls](site/assets/shot-osc.webp)

## Download

| Platform | Packages and release status |
| --- | --- |
| Windows 10 / 11 x64 | [Windows 0.4.27 installers, sources and checksums](https://github.com/Erraticer/errasynth/releases/tag/v0.4.27). The instrument and FX each offer standalone and VST3 builds. The instrument also offers Agent Bridge and the optional Sessions library. The installers are unsigned. |
| macOS, Apple Silicon | The separate experimental beta includes Standalone, VST3 and AU for both products. It is ad hoc signed, lacks Apple notarization and has limited DAW validation. Try it in a blank project. Audio-to-MIDI transcription and the Windows Agent Bridge installer are absent from this package. [Beta download, setup guide and checksums](https://github.com/Erraticer/errasynth/releases/tag/v0.4.15-macos-beta.1) |
| Ubuntu 24.04 x86_64 | [Linux Pilot 1 downloads](https://github.com/Erraticer/errasynth/releases/tag/v0.4.23-linux-pilot.1) · [Verify, run or build](docs/LINUX.md). Unsigned experimental Standalone and VST3 instruments only. Real DAWs, hardware audio and XWayland still need testing. |

Use `SHA256SUMS.txt` for Windows and macOS. Linux uses `SHA256SUMS` without
an extension. See the [download page](https://errasynth.pages.dev/#download)
for platform options.

## Audition a preset

In **PRESETS**, click to load a sound. Hold a row with a DEMO for about 350 ms to listen. Release to stop and keep the sound loaded. For continuous playback across pages, click **DEMO**.
Switch to **OSC** or **FX** while it plays. Use the top bar to stop.
In **ROLL → DEMO**, use **Copy to PROJECT…** to edit a copy. For compatible phrases, choose **Copy with CC1** or **Copy notes only**. Either replaces the current phrase, loop, swing and wheel data. PROJECT uses its own tempo and rounds notes to 1/96 of a beat. Wheel points stay at their beat positions when notes move. **Save preset + MIDI…** writes a new preset. Ordinary **SAVE** keeps the original demo.

**Before using 0.4.26**, save a separate project copy in 0.4.27 and export PROJECT MIDI. Saving in 0.4.26 drops PROJECT mod-wheel points.

Sessions still includes 1,616 presets with embedded MIDI. Of these, 1,196
are previews and independent listening review is still in progress.
The instrument installer selects Sessions by default. You can deselect it.
Existing files with matching names are preserved. The FX installer omits Sessions.

Keep old VST2 plug-ins in their original locations for existing projects.
Windows 0.4.27 does not ship VST2 or convert projects to VST3.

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
the result in the editor and play the patch yourself. [Built-in AI screenshot](site/assets/pages/ai.webp)

### External Agent

On Windows, install the **Agent Bridge** component from the instrument
installer and open the instrument instance you want to edit. In
**AI → EXTERNAL AGENT**, choose the option your client supports.

- **COPY PROMPT** gives a desktop Agent a handoff for the running instance.
  The Agent needs permission to run local commands. This route uses the
  local Bridge and requires no MCP setup or ErraSynth AI provider key.
- **COPY MCP CONFIG** gives a client that supports local stdio MCP the
  configuration for launching the Bridge. Add its ErraSynth entry to
  your client's MCP settings and reconnect. Start with `list_instances`,
  then identify the intended instance before asking for the same attack edit.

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

Ubuntu 24.04 x86_64 可试用 [Linux Pilot 1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.23-linux-pilot.1)。
仅含独立乐器和 VST3 乐器。请先看[校验、解压和源码构建说明](docs/LINUX.md)。
Windows 0.4.27 的乐器和 FX 均提供独立版和 VST3。旧工程请保留原 VST2 插件及目录，安装器不会自动转换工程。

在 **ROLL → DEMO** 点 **Copy to PROJECT…**。兼容乐句可选择「带 CC1 复制」或「仅复制音符」。两者都会替换当前乐句、循环、摇摆和轮控。PROJECT 使用自己的速度，音符按 1/96 拍取整。移动音符不会移动轮控点。点 **Save preset + MIDI…** 可将编辑后的乐句另存到新预设，普通 **SAVE** 保留原示范。

乐器默认勾选 Sessions，可取消安装。全库 1,616 份预设均带 MIDI，沿用 420 份正式音色和 1,196 份预览音色，预览音色尚未全部完成独立听审。同名文件会保留，FX 不带音色库。

**用 0.4.26 重存工程会丢失 PROJECT 调制轮控制点。** 请先在新版另存工程副本并导出 PROJECT MIDI。

在 **PRESETS** 点按加载音色，按住带示范的条目约 350 毫秒试听。松手停止，音色保持加载。点 **DEMO** 后可切到 **OSC** 或 **FX** 边听边调，顶栏可停止播放。

以下操作以 Windows 为例。

1. 在[官网 Windows 下载区](https://errasynth.pages.dev/#windows)选择
   **ErraSynth** 乐器，安装前核对 SHA-256。给现有音轨加效果时选 **ErraSynth FX**。
   [macOS 实验版](https://errasynth.pages.dev/#macos)仅适用于 Apple Silicon，
   建议在空白工程里试用。
2. 打开 Windows 乐器独立版，点 **DEF**。在 **OSC** 页按住底部琴键。
   把 **ENV 1 → ATTACK** 调到约 120 ms，再弹同一个键，比较短按与长按的起音。
3. 用内置 AI 时，在 **AI** 页配置支持工具调用的模型地址、模型名，以及服务要求的密钥。
   用外部 Agent 时，安装 Bridge，打开 **AI → EXTERNAL AGENT**。能执行本机命令的
   客户端选 **COPY PROMPT**，支持本地 stdio MCP 的客户端可选 **COPY MCP CONFIG**。
   [外部 Agent 接入指南](docs/AGENT_QUICKSTART_ZH.md)

## Sound design and preset import

- **Synthesis and production** — edit wavetables, sample layers, envelopes,
  LFOs and modulation in the instrument, then sequence notes in **ROLL** or
  record the instrument output in **REC**. Windows also includes local
  audio-to-MIDI transcription. Registered plug-in parameters are available
  for DAW automation.
- **Effects** — use the built-in effects chain or the Faust module rack.
  Use the separately installed **ErraSynth FX** to process an existing
  audio track. [FX editor screenshot](site/assets/shot-fx-product.webp)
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

### macOS

The public Apple Silicon beta uses its own source bundle and platform
patches. Use the source and setup guide attached to the
[beta release](https://github.com/Erraticer/errasynth/releases/tag/v0.4.15-macos-beta.1)
for that version. The current mainline needs macOS build and packaging
work. Its [build script](build-macos.sh) and [older build notes](docs/MACOS_BUILD.md)
are development references. Mainline Apple Silicon and Intel builds are
unverified.

### Linux Pilot 1

Follow the [Ubuntu build guide / Ubuntu 构建指南](docs/LINUX.md) for the
pinned [v0.4.23-linux-pilot.1 source](https://github.com/Erraticer/errasynth/tree/24093852b2d6fb8189a110cdb196af1d1257956f).
Run `scripts/linux_smoke/pilot.sh` via Bash in that checkout or use the two
matching source archives. The pilot build scripts live at that revision.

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
