# ErraSynth Linux 实验版

0.4.32 轻包面向 Ubuntu 24.04 x86_64。源码提交为 `@REV@`。包含独立乐器和 VST3 乐器、六个模块、四套内置主题及随附的 Python Bridge。轻包不带 Sessions 音色库。已有完整 1,616 项库的用户可直接沿用，若需要音色库，可选带库包或从[官网](https://errasynth.pages.dev/zh/#sessions)单独下载。请先备份，勿覆盖同名自制内容。无 FX、VST2、转录模型、离线草稿进程和安装器。Linux 更新检查使用系统 libcurl.so.4 的 HTTPS 能力和 CA 证书，只引导到[本平台页面](https://errasynth.pages.dev/zh/#linux-x86_64)。请用独立测试账户和新工程，避免替换已有插件。

## 从源码构建

在新目录中打开 Bash。按 [英文构建说明](LINUX_FIRST.md) 安装构建依赖。编译、试运行和安装插件均使用普通账户。

```bash
git clone --no-checkout --depth=1 --single-branch --filter=blob:none --branch ci/linux-0432-release \
  https://github.com/Erraticer/errasynth.git erra-linux
cd erra-linux
git sparse-checkout set --no-cone '/*' '!/site/' '!/resources/fonts/MiSans*' '!/resources/mascots/' '!/third_party/vst2sdk/' '!/third_party/onnxruntime/' '!/resources/models/'
git checkout --detach HEAD
git rev-parse HEAD
work=$(mktemp -d "$HOME/erra-build.XXXXXXXX")
bash scripts/linux_smoke/pilot.sh "$work"
```

核对提交后继续。运行会下载有固定版本及校验信息的公开依赖。首行给出工作目录，只有末尾出现 `Verified local archive` 才表示完成。产物在 `erra-pilot.*/deliver`，实测信息在 `runtime/portable.json`。只想编译独立版时，按英文页的单目标命令操作。若从配套源码档重建，先逐个比对归档与 SHA256SUMS 中的对应行，再分别解压两份源码并在各自根目录执行 `sha256sum -c SHA256SUMS`。进入 project-source 根目录，令 `ERRA_PATCHED_SOURCE` 指向同批 patched-source 的绝对目录，再执行 `bash scripts/linux_smoke/pilot.sh`。此时只下载已固定摘要的 Wasmtime C API，切勿给已修改的依赖再次套补丁。

## 试用与移除

1. 单个下载用 `sha256sum 归档名` 与外部清单对应行比对。全部列出文件到齐后才用 `sha256sum -c SHA256SUMS`。用归档管理器解压至新的用户目录。进入包含 README.md、Standalone 与 VST3 的目录，运行 `sha256sum -c SHA256SUMS` 复查内部文件。
2. 执行 `./Standalone/ErraSynth`。先降低音量，选用 ALSA 输出，测试发声、延音和松键。程序自带默认音色，另在设置里选择可写内容目录。收藏、预设和配置请保留在用户目录。中文显示建议安装 Noto Sans CJK。
3. 让 Linux 宿主临时扫描 `realpath VST3` 显示的目录。若宿主只认 `~/.vst3`，先退出宿主，确认无同名文件或链接后复制整个 `ErraSynth.vst3` 包，再扫描。不要只复制 .so。请保留两种格式旁的 Modules 和 AgentBridge。控制脚本使用本机 Python 3.10 或更高版本，可读写音色，只有明确需要时才连接可信客户端，并核对实例。
4. 测试一个实例和五个实例，打开编辑器，选择预设，载入 Tidefold，调 Macro 1，另存、完全退出并重开。记录演奏和参数是否一致。Xvfb 仅验证虚拟 X11。X11 桌面、XWayland、实体声卡、MIDI、PipeWire 路由和真实 DAW 需真人验证。未声明原生 Wayland、JACK、原生 PipeWire 或其他发行版支持。
5. 卸载时退出宿主，撤销临时扫描路径或移除本次复制的插件包，重新扫描。删除本次解压目录即可。不要删除用户设置、工程或音色。

## 回报测试

请回传提交号、Ubuntu 版本、桌面会话、宿主及版本、声卡与后端、采样率和缓冲、测试的目标和操作步骤、预期与实际结果。构建失败请提供最后阶段和第一条错误。闪退请从终端重试，回传去除个人路径的最后几行和退出码。请勿上传令牌、实例卡、完整配置、原始工程、个人音色或未脱敏日志。

## 外部控制与源码

在目标实例打开 AI → External Agent，确认解释器和脚本，用 COPY PROMPT 交给同机同账户的助手先只读核对实例 ID、类型和版本。可选 COPY MCP CONFIG。实例重开后重新复制，目录移动后更新客户端配置。独立版打开后，也可在解压目录执行 python3 -I -B Standalone/AgentBridge/tools/errasynth_mcp.py --discover 核对目标。请使用该实例返回的 sessionArgs。重开后重新确认，勿复用旧编号。VST3 脚本位于 Contents/Resources/AgentBridge。正常演奏无需运行脚本。

CI 临时工件有三份归档和内部校验表。轻包对应的公开清单 SHA256SUMS 列四项，分别为轻包程序、工程源码、已打补丁的依赖源码和 Wasmtime 49.0.1 完整上游源码。带库包使用单独的 SHA256SUMS-With-Sessions.txt。上游源码与重建说明见程序包内的 licences/supplement/WASMTIME-SOURCE.md。

打开设置，点击版本和路径按钮，确认正在使用的文件。若未显示路径，请核对宿主插件列表或独立程序启动路径。找到 Python 路径和 Bridge 文件只代表文件检查通过。求助时可用「复制排查摘要」，粘贴后先确认只有五行摘要，勿分享私密提示、配置或个人路径。
