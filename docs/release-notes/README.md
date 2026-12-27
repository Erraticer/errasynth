# ErraSynth · 更新记录 / Release notes

[中文发行记录](#已发布版本) · [English](#windows-0425) · [Downloads](https://github.com/Erraticer/errasynth/releases)

## Windows 0.4.25 更新详情

[安装包、源码和校验清单](https://github.com/Erraticer/errasynth/releases/tag/v0.4.25) · [构建提交](https://github.com/Erraticer/errasynth/tree/031b7a839faa94e7aefbbb4abdac4454ec12d3d8)

- 在 ROLL 的 DEMO 页点 Copy to PROJECT…。确认替换会改动当前乐句、循环长度和摇摆。让网格保持焦点，按 Ctrl+Z 撤销，Ctrl+Y 重做。
- 复制保留音高和力度，音符起止取整到 1/96 拍，沿用工程速度。要保留控制器、弯音和变速，请从 DEMO 导出原始 MIDI。
- 点 Save preset + MIDI…，在支持硬链接的目录选一个新文件名。打开副本即可听到新乐句。普通 SAVE 仍保留原示范。
- 松开 PITCH，弯音回中。MOD 会停在当前位置。按住 Shift 可微调 GLIDE。六组包络的 Attack、Decay、Sustain、Release 排在同一行。
- 修复拖动时撤销、确认框误触快捷键、工程恢复，以及 VST3 乐器的 MPE 动态换区与 CC121 重置。宿主测试包括 REAPER 7.53 x64。
- 两个 Windows 安装器均未签名，仅提供独立版和 VST3。乐器可选安装 1,616 个 Sessions 音色，默认勾选，含 1,196 个预览音色。FX 不带音色库或 Bridge。旧工程请保留原 VST2 插件。

## Windows 0.4.24 更新详情

[安装包、源码和校验清单](https://github.com/Erraticer/errasynth/releases/tag/v0.4.24) · [构建提交](https://github.com/Erraticer/errasynth/tree/b6a649ddae38c6c2b41b98abea3303d0e19649c3)

- Windows 0.4.24 提供独立版与 VST3。乐器安装器默认勾选 Sessions，可取消。全库 1,616 份预设均带 MIDI，沿用原 420 份，新增 1,196 份仍为预览，独立听审尚未全部完成。已有同名文件会保留。FX 不含此库。
- 保留旧工程依赖的 VST2 插件和原目录。本版不分发 VST2，安装器不会把旧工程转换成 VST3。
- 离线 ModuleKit 使用从源码重建的 Faust 编译器。Windows 更新检查过滤预发布信息，单独提示本机版本高于正式版的情况。
- 在 Windows 版 REAPER 写入自动化时，ErraSynth 会拦下有冲突的预设切换、撤销或重做。波表编辑器也会显示提示。结束写入后再执行一次，之前的操作不会自动补做。 [d9b0ec4](https://github.com/Erraticer/errasynth/commit/d9b0ec4378b8a15091fc3f1e60499eca009a01b6) · [c955d1f](https://github.com/Erraticer/errasynth/commit/c955d1f15893380e461f4fab8e446d9752db6284)
- 选中带 MIDI 乐句的预设，点 PRESETS 底部的 DEMO。切到 OSC 或 FX 时乐句继续播放，可在顶栏停止。改善磁带底噪和延迟尾音下的起播判断。 [23b3ac2](https://github.com/Erraticer/errasynth/commit/23b3ac28707eaf0e0c07435a37c0b5fcea3b8a6a) · [e859cf3](https://github.com/Erraticer/errasynth/commit/e859cf3413ececfaff03bab7b806d1a767642118)
- 加载时避免重复计算同一波表。Windows 用独立进程建库，索引就绪后响应顶栏的首次切换。 [061cd1b](https://github.com/Erraticer/errasynth/commit/061cd1bbf0ec16c3e39e8302dd2721dcb6b4ca63) · [3fea45e](https://github.com/Erraticer/errasynth/commit/3fea45ea8f2f186188868bd2b6a3c539221524c1) · [509439d](https://github.com/Erraticer/errasynth/commit/509439d1bb51b2d7aee4972f64ac8b74caa074d4)
- 手动刷新会重新读取音色信息，即使替换文件后大小和时间戳未变。源码另修正了 macOS 和 Linux 上大小写不同的预设路径共用缓存的问题，现有实验包版本未变。 [e05211e](https://github.com/Erraticer/errasynth/commit/e05211ed877e09834d257bedeb6a4239fce0848f) · [a367348](https://github.com/Erraticer/errasynth/commit/a367348b4ebf46085cac76bc30253726841f965a) · [813a130](https://github.com/Erraticer/errasynth/commit/813a130da7fbdad1051cce61177e70c6e9f55297)
- 切换预设、在插件内撤销或重做时，通知相应工程保存改动。修正 REAPER 新建 VST3 自动化包络时读取的参数初值。 [9546a46](https://github.com/Erraticer/errasynth/commit/9546a46e43a0d89da899083961f8062d7eb95169) · [c95a107](https://github.com/Erraticer/errasynth/commit/c95a1071cb057317fb794493abd572562d577b12)
- 导入皮肤失败时保留编辑内容。从历史记录恢复所选编辑范围，区分继承色与透明色。 [75a3c81](https://github.com/Erraticer/errasynth/commit/75a3c81c8d54ee99aee3af9c3e944504688528ba) · [f9222e4](https://github.com/Erraticer/errasynth/commit/f9222e491468f5f235d90a40f65971538accaeb0)
- 向指定实例写入前核对实例 ID。使用端口、索引或 ERRA_SYNTH_PORT 的脚本请参阅 [Agent 迁移说明](../AGENT_QUICKSTART_ZH.md)。 [83490c4](https://github.com/Erraticer/errasynth/commit/83490c4e49f3280b3ec54d9a1b6794b6460b3fc8) · [2330612](https://github.com/Erraticer/errasynth/commit/23306125bc2b29c1dc66cf7e52ea8ebb4faa3210)

## 已发布版本

点击版本号查看完整发行说明、下载项和对应源码。日期按 UTC 记录。

| 版本 | 发布日期 | 平台 | 主要变化 |
| --- | --- | --- | --- |
| [0.4.25](https://github.com/Erraticer/errasynth/releases/tag/v0.4.25) | 2026-12-27 | Windows x64 | 把 DEMO 复制到钢琴窗里编辑，再连同预设另存。调整键盘双轮、滑音和包络布局，修复工程恢复与 VST3 乐器的 MPE 换区问题。 |
| [0.4.24](https://github.com/Erraticer/errasynth/releases/tag/v0.4.24) | 2026-12-27 | Windows x64 | 乐器可选安装 1,616 份 Sessions 预设，含 1,196 份新增预览音色。可跨页试听预设自带的 MIDI，改进预设索引、宿主同步和更新提示。Windows 包提供独立版与 VST3。 |
| [0.4.23-linux-pilot.1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.23-linux-pilot.1) | 2026-12-26 | Ubuntu 24.04 x86_64 实验版 | 首个 Linux 实验版，包含独立乐器和 VST3 乐器。已通过虚拟设备测试，真实 DAW、声卡和 XWayland 仍待验证。 [试用与源码构建](../LINUX.md) |
| [0.4.23](https://github.com/Erraticer/errasynth/releases/tag/v0.4.23) | 2026-12-26 | Windows x64 | 随乐器附 420 个带 MIDI 的预设。Tidefold 加入三段动态显示，Tide Teeth 显示输入和输出频谱。修复多实例杂音与延音踏板问题。 |
| [0.4.21](https://github.com/Erraticer/errasynth/releases/tag/v0.4.21) | 2026-12-25 | Windows x64 | 多个实例可共用相同采样的播放缓冲，各自保留音区、裁切和调制设置。 |
| [0.4.20](https://github.com/Erraticer/errasynth/releases/tag/v0.4.20) | 2026-12-24 | Windows x64 | Agent 可以对比参数和调制深度修改，Bridge 支持离线草稿和多步波表编辑。 |
| [0.4.19](https://github.com/Erraticer/errasynth/releases/tag/v0.4.19) | 2026-12-23 | Windows x64 | 调整首次安装的默认选项，安装前后均可核对实际插件路径。 |
| [0.4.18](https://github.com/Erraticer/errasynth/releases/tag/v0.4.18) | 2026-12-23 | Windows x64 | 内置 AI 可以预览和编辑 LFO 曲线。改进波表、滤波和效果器调制的设计指引。 |
| [0.4.17](https://github.com/Erraticer/errasynth/releases/tag/v0.4.17) | 2026-12-22 | Windows x64 | 从 MODULES 打开 Faust 制作指南。外部 Agent 可以管理模块顺序和参数。 |
| [0.4.16](https://github.com/Erraticer/errasynth/releases/tag/v0.4.16) | 2026-12-21 | Windows x64 | 修复旧版 Windows 线程接口依赖，改进内置 AI 对调制连接的撤销。 |
| [0.4.15](https://github.com/Erraticer/errasynth/releases/tag/v0.4.15) | 2026-12-20 | Windows x64 | 更新十种效果器的交互和图形，优化波表计算和采样加载，修复调制槽位重载。 |
| [0.4.15-macos-beta.1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.15-macos-beta.1) | 2026-12-20 | macOS arm64 实验版 | 首个 Apple Silicon 实验版，尚未通过 Apple 公证。请先用空白工程试用。 |
| [0.4.13](https://github.com/Erraticer/errasynth/releases/tag/v0.4.13) | 2026-12-19 | Windows x64 | 从 OSC 直接进入波表编辑器，更新音高量化、调制深度显示和键盘操作。 |
| [0.4.12](https://github.com/Erraticer/errasynth/releases/tag/v0.4.12) | 2026-12-19 | Windows x64 | 在波表编辑器里管理源组、调整处理器顺序，单独或批量编辑关键帧。 |
| [0.4.11](https://github.com/Erraticer/errasynth/releases/tag/v0.4.11) | 2026-12-18 | Windows x64 | 各振荡器可单独开启 Frame Blend，改进高音区谐波和波表位置显示。 |
| [0.4.9](https://github.com/Erraticer/errasynth/releases/tag/v0.4.9) | 2026-12-18 | Windows x64 | 可以对照音色修改前后的参数、波表和调制槽。改进多实例识别。 |
| [0.4.8](https://github.com/Erraticer/errasynth/releases/tag/v0.4.8) | 2026-12-18 | Windows x64 | 工程重开时保留缺失模块的信息。Agent 支持严格批量写入和测量对比。 |
| [0.4.7](https://github.com/Erraticer/errasynth/releases/tag/v0.4.7) | 2026-12-18 | Windows x64 | 外部 Agent 可以独立分析当前音色，改进同一宿主内的多实例发现。 |
| [0.4.6](https://github.com/Erraticer/errasynth/releases/tag/v0.4.6) | 2026-12-17 | Windows x64 | Windows 乐器安装器加入 Agent Bridge。支持波表关键帧预览、编辑和失败回滚。 |
| [0.4.4](https://github.com/Erraticer/errasynth/releases/tag/v0.4.4) | 2026-12-16 | Windows x64 | 钢琴窗扩展到 64 小节、2,048 个音符，写入乐句时可以自动延长。 |
| [0.4.3](https://github.com/Erraticer/errasynth/releases/tag/v0.4.3) | 2026-12-15 | Windows x64 | 外部 Agent 可实时监听合成器输出。改进鼠标指针与悬停反馈。 |
| [0.4.2](https://github.com/Erraticer/errasynth/releases/tag/v0.4.2) | 2026-12-13 | Windows x64 | 改进多连接下的控制响应、工具链和预设入口。 |
| [0.4.1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.1) | 2026-12-12 | Windows x64 | 安装器在写入前检查目标文件是否被占用。 |
| [0.4.0](https://github.com/Erraticer/errasynth/releases/tag/v0.4.0) | 2026-12-08 | Windows x64 | 合成器与 ErraSynth FX 分包发布，修复 FX 调制链。 |

## Windows 0.4.25

[Installers, sources and checksums](https://github.com/Erraticer/errasynth/releases/tag/v0.4.25) · [Build commit](https://github.com/Erraticer/errasynth/tree/031b7a839faa94e7aefbbb4abdac4454ec12d3d8)

- Choose Copy to PROJECT… in ROLL → DEMO. Confirming replaces the current phrase, loop length and swing. With the grid focused, press Ctrl+Z to undo or Ctrl+Y to redo.
- Copying keeps pitches and velocities, rounds note timing to 1/96 of a beat and uses the project tempo. Export the original MIDI from DEMO to keep controllers, pitch bends and tempo changes.
- Choose Save preset + MIDI… and a new name in a folder that supports hard links. Reopen the copy to hear the edited phrase. Regular SAVE keeps the original demo.
- PITCH springs back on release and MOD stays where you leave it. Hold Shift to fine-tune GLIDE. Attack, Decay, Sustain and Release now share one row on all six envelopes.
- Fixed undo during drags, unintended shortcuts in confirmation dialogs, project recall, and MPE zone switching and CC121 reset in the VST3 instrument. Host testing included REAPER 7.53 x64.
- Both Windows installers are unsigned and include standalone and VST3 builds only. The optional Sessions bank is selected by default for the instrument, with 1,616 presets including 1,196 previews. FX omits the bank and Bridge. Keep your original VST2 plug-in for older projects.

## Windows 0.4.24

[Installers, sources and checksums](https://github.com/Erraticer/errasynth/releases/tag/v0.4.24) · [Build commit](https://github.com/Erraticer/errasynth/tree/b6a649ddae38c6c2b41b98abea3303d0e19649c3)

- Windows 0.4.24 ships standalone and VST3 builds. The instrument offers an optional Sessions bank selected by default. All 1,616 presets include MIDI. The original 420 are unchanged and 1,196 additions are previews pending completion of independent listening review. Existing files with matching names are kept. FX omits the bank.
- Keep older VST2 plug-ins and their paths for existing sessions. The installers do not ship VST2 or convert projects to VST3.
- The offline ModuleKit uses a Faust compiler rebuilt from source. Windows update checks filter out preview releases and indicate when the local build is newer than the stable release.
- In REAPER on Windows, ErraSynth blocks conflicting preset changes, undo and redo during automation writes. The wavetable editor also shows the warning. Retry once writing stops. Blocked edits are never queued. [d9b0ec4](https://github.com/Erraticer/errasynth/commit/d9b0ec4378b8a15091fc3f1e60499eca009a01b6) · [c955d1f](https://github.com/Erraticer/errasynth/commit/c955d1f15893380e461f4fab8e446d9752db6284)
- Click DEMO in PRESETS to hear an embedded phrase. Keep listening in OSC or FX and stop from the top bar. Improved preview handling for tape hiss and delayed echoes. [23b3ac2](https://github.com/Erraticer/errasynth/commit/23b3ac28707eaf0e0c07435a37c0b5fcea3b8a6a) · [e859cf3](https://github.com/Erraticer/errasynth/commit/e859cf3413ececfaff03bab7b806d1a767642118)
- Avoid duplicate wavetable renders on load. Windows builds the library index in a helper process and remembers the first preset step while the index is loading. [061cd1b](https://github.com/Erraticer/errasynth/commit/061cd1bbf0ec16c3e39e8302dd2721dcb6b4ca63) · [3fea45e](https://github.com/Erraticer/errasynth/commit/3fea45ea8f2f186188868bd2b6a3c539221524c1) · [509439d](https://github.com/Erraticer/errasynth/commit/509439d1bb51b2d7aee4972f64ac8b74caa074d4)
- Manual refresh rereads metadata even when file size and timestamps match. The source also preserves path case in macOS and Linux preset caches. Those experimental downloads remain at their previous versions. [e05211e](https://github.com/Erraticer/errasynth/commit/e05211ed877e09834d257bedeb6a4239fce0848f) · [a367348](https://github.com/Erraticer/errasynth/commit/a367348b4ebf46085cac76bc30253726841f965a) · [813a130](https://github.com/Erraticer/errasynth/commit/813a130da7fbdad1051cce61177e70c6e9f55297)
- Notify the owning project when preset changes or plugin undo and redo affect its state. Correct initial parameter values in new REAPER VST3 automation envelopes. [9546a46](https://github.com/Erraticer/errasynth/commit/9546a46e43a0d89da899083961f8062d7eb95169) · [c95a107](https://github.com/Erraticer/errasynth/commit/c95a1071cb057317fb794493abd572562d577b12)
- Preserve skin edits after a failed import, restore the selected editing scope from history and distinguish inherited colours from transparent ones. [75a3c81](https://github.com/Erraticer/errasynth/commit/75a3c81c8d54ee99aee3af9c3e944504688528ba) · [f9222e4](https://github.com/Erraticer/errasynth/commit/f9222e491468f5f235d90a40f65971538accaeb0)
- Check the instance ID before targeted writes. For scripts selecting by port, index or ERRA_SYNTH_PORT, see the [CLI and MCP guide](../../tools/README.md). [83490c4](https://github.com/Erraticer/errasynth/commit/83490c4e49f3280b3ec54d9a1b6794b6460b3fc8) · [2330612](https://github.com/Erraticer/errasynth/commit/23306125bc2b29c1dc66cf7e52ea8ebb4faa3210)

## Published versions

Select a version for its full notes, downloads and source. Dates use UTC.

| Version | Published | Platform | Highlights |
| --- | --- | --- | --- |
| [0.4.25](https://github.com/Erraticer/errasynth/releases/tag/v0.4.25) | 2026-12-27 | Windows x64 | Edit a copy of a DEMO in the piano roll and save it with a new preset. This update refines the wheels, glide and envelope layout, and fixes project recall and MPE zone changes in the VST3 instrument. |
| [0.4.24](https://github.com/Erraticer/errasynth/releases/tag/v0.4.24) | 2026-12-27 | Windows x64 | The instrument offers 1,616 optional Sessions presets, including 1,196 new previews. Audition embedded MIDI across tabs. This release improves preset indexing, host sync and update notices. Windows installers include standalone and VST3 builds. |
| [0.4.23-linux-pilot.1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.23-linux-pilot.1) | 2026-12-26 | Ubuntu 24.04 x86_64 pilot | First Linux pilot with the standalone and VST3 instruments. Virtual device tests passed. Tests with real DAWs, audio hardware and XWayland are still needed. [Quick start and build guide](../LINUX.md) |
| [0.4.23](https://github.com/Erraticer/errasynth/releases/tag/v0.4.23) | 2026-12-26 | Windows x64 | The instrument ships with 420 MIDI-equipped presets. Tidefold shows three-band dynamics and Tide Teeth shows input and output spectra. Fixes cover multi-instance noise and sustain. |
| [0.4.21](https://github.com/Erraticer/errasynth/releases/tag/v0.4.21) | 2026-12-25 | Windows x64 | Instances can share playback buffers for identical samples while keeping independent zones, trims and modulation. |
| [0.4.20](https://github.com/Erraticer/errasynth/releases/tag/v0.4.20) | 2026-12-24 | Windows x64 | Compare parameter and modulation edits, draft sounds offline with the Bridge and edit wavetables in multiple steps. |
| [0.4.19](https://github.com/Erraticer/errasynth/releases/tag/v0.4.19) | 2026-12-23 | Windows x64 | Updated installer defaults and added plugin path checks before and after installation. |
| [0.4.18](https://github.com/Erraticer/errasynth/releases/tag/v0.4.18) | 2026-12-23 | Windows x64 | Preview and edit LFO curves with the built-in AI. Updated guidance on wavetable, filter and effects modulation. |
| [0.4.17](https://github.com/Erraticer/errasynth/releases/tag/v0.4.17) | 2026-12-22 | Windows x64 | Open the Faust guide from MODULES. External agents can manage module order and parameters. |
| [0.4.16](https://github.com/Erraticer/errasynth/releases/tag/v0.4.16) | 2026-12-21 | Windows x64 | Removed a startup dependency on a newer Windows thread API and improved undo for AI modulation edits. |
| [0.4.15](https://github.com/Erraticer/errasynth/releases/tag/v0.4.15) | 2026-12-20 | Windows x64 | Updated ten effect displays and controls, reduced wavetable and sample loading work and fixed modulation slot recall. |
| [0.4.15-macos-beta.1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.15-macos-beta.1) | 2026-12-20 | macOS arm64 preview | Experimental build for Apple Silicon. This build is not notarized by Apple. Test in a blank project first. |
| [0.4.13](https://github.com/Erraticer/errasynth/releases/tag/v0.4.13) | 2026-12-19 | Windows x64 | Open the wavetable editor from OSC. Revised pitch quantization, modulation depth display and keyboard controls. |
| [0.4.12](https://github.com/Erraticer/errasynth/releases/tag/v0.4.12) | 2026-12-19 | Windows x64 | Manage wavetable source groups, reorder processors and edit individual or multiple keyframes. |
| [0.4.11](https://github.com/Erraticer/errasynth/releases/tag/v0.4.11) | 2026-12-18 | Windows x64 | Enable Frame Blend per oscillator. Improved high-register harmonics and the wavetable position display. |
| [0.4.9](https://github.com/Erraticer/errasynth/releases/tag/v0.4.9) | 2026-12-18 | Windows x64 | Compare parameter, wavetable and modulation slot changes. Improved instance selection. |
| [0.4.8](https://github.com/Erraticer/errasynth/releases/tag/v0.4.8) | 2026-12-18 | Windows x64 | Retain missing module details across project reloads. Added strict batch edits and measurement comparisons. |
| [0.4.7](https://github.com/Erraticer/errasynth/releases/tag/v0.4.7) | 2026-12-18 | Windows x64 | Added isolated analysis of the current preset and improved discovery of instances in a single host. |
| [0.4.6](https://github.com/Erraticer/errasynth/releases/tag/v0.4.6) | 2026-12-17 | Windows x64 | Added Agent Bridge to the Windows instrument installer with wavetable keyframe previews, editing and rollback on failure. |
| [0.4.4](https://github.com/Erraticer/errasynth/releases/tag/v0.4.4) | 2026-12-16 | Windows x64 | The piano roll supports 64 bars and 2,048 notes and can grow to fit incoming patterns. |
| [0.4.3](https://github.com/Erraticer/errasynth/releases/tag/v0.4.3) | 2026-12-15 | Windows x64 | External agents can monitor live synth output. Improved cursor and hover feedback. |
| [0.4.2](https://github.com/Erraticer/errasynth/releases/tag/v0.4.2) | 2026-12-13 | Windows x64 | Improved control responsiveness with multiple clients, external tools and preset access. |
| [0.4.1](https://github.com/Erraticer/errasynth/releases/tag/v0.4.1) | 2026-12-12 | Windows x64 | The installer checks for busy files before writing. |
| [0.4.0](https://github.com/Erraticer/errasynth/releases/tag/v0.4.0) | 2026-12-08 | Windows x64 | Separate instrument and ErraSynth FX installers. Fixed modulation processing in FX. |
