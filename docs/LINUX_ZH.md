# ErraSynth Linux 实验版

本轮产品内版本是 0.4.30，建议以文件名中的提交前十位区分试用批次。打包时会把本页的 `@REV@` 替换为完整提交号。仅适用 Ubuntu 24.04 x86_64。包含独立乐器和 VST3 乐器、六个模块、四套内置主题及可选的本机 Python 控制脚本。无 FX、VST2、转录模型、离线草稿进程、额外音色库、安装器和自动安装更新。Linux 更新检查使用系统 libcurl.so.4 的 HTTPS 能力和 CA 证书。请用独立测试账户和新工程，避免替换现有插件。

## 从源码构建

在新目录中打开 Bash。按 [英文构建说明](LINUX_FIRST.md) 安装构建依赖。编译、试运行和安装插件均使用普通账户。

```bash
git clone --no-checkout --depth=1 --single-branch --filter=blob:none --branch ci/linux-0430-bridge \
  https://github.com/Erraticer/errasynth.git erra-linux
cd erra-linux
git sparse-checkout set --no-cone '/*' '!/site/' '!/resources/fonts/MiSans*' '!/resources/mascots/' '!/third_party/vst2sdk/' '!/third_party/onnxruntime/' '!/resources/models/'
git checkout --detach HEAD
git rev-parse HEAD
work=$(mktemp -d "$HOME/erra-build.XXXXXXXX")
bash scripts/linux_smoke/pilot.sh "$work"
```

核对提交后继续。运行会下载有固定版本及校验信息的公开依赖。首行给出工作目录，只有末尾出现 `Verified local archive` 才表示完成。产物在 `erra-pilot.*/deliver`，实测信息在 `runtime/portable.json`。只想编译独立版时，按英文页的单目标命令操作。若从配套源码档重建，先核对对应清单 SHA256SUMS，再分别解压两份源码并在各自根目录执行 `sha256sum -c SHA256SUMS`。进入 project-source 根目录，令 `ERRA_PATCHED_SOURCE` 指向同批 patched-source 的绝对目录，再执行 `bash scripts/linux_smoke/pilot.sh`。此时只下载已固定摘要的 Wasmtime C API，切勿给已修改的依赖再次套补丁。

## 试用与移除

1. 用 `sha256sum -c SHA256SUMS` 核对外档。若只下载二进制，执行 `sha256sum 归档名` 单独比对。用归档管理器解压至新的用户目录。进入包含 README.md、Standalone 与 VST3 的目录，运行 `sha256sum -c SHA256SUMS` 复查内部文件。
2. 执行 `./Standalone/ErraSynth`。先降低音量，选用 ALSA 输出，测试发声、延音和松键。程序自带默认音色，另在设置里选择可写内容目录。收藏、预设和配置请保留在用户目录。中文显示建议安装 Noto Sans CJK。
3. 让 Linux 宿主临时扫描 `realpath VST3` 显示的目录。若宿主只认 `~/.vst3`，先退出宿主，确认无同名文件或链接后复制整个 `ErraSynth.vst3` 包，再扫描。不要只复制 .so。请保留两种格式旁的 Modules 和 AgentBridge。控制脚本使用系统 Python 3，可读写音色，只有明确需要时才连接可信客户端，并核对实例。
4. 测试一个实例和五个实例，打开编辑器，选择预设，载入 Tidefold，调 Macro 1，另存、完全退出并重开。记录演奏和参数是否一致。Xvfb 仅验证虚拟 X11。X11 桌面、XWayland、实体声卡、MIDI、PipeWire 路由和真实 DAW 需真人验证。未声明原生 Wayland、JACK、原生 PipeWire 或其他发行版支持。
5. 卸载时退出宿主，撤销临时扫描路径或移除本次复制的插件包，重新扫描。删除本次解压目录即可。不要删除用户设置、工程或音色。

## 回报测试

请回传提交号、Ubuntu 版本、桌面会话、宿主及版本、声卡与后端、采样率和缓冲、测试的目标和操作步骤、预期与实际结果。构建失败请提供最后阶段和第一条错误。闪退请从终端重试，回传去除个人路径的最后几行和退出码。请勿上传令牌、实例卡、完整配置、原始工程、个人音色或未脱敏日志。

## 外部控制与源码

独立版打开后，在解压目录执行 python3 -I -B Standalone/AgentBridge/tools/errasynth_mcp.py --discover 核对目标。请使用该实例返回的 sessionArgs。重开后重新确认，勿复用旧编号。VST3 脚本位于 Contents/Resources/AgentBridge。正常演奏无需运行脚本。

CI 试验件包含乐器、工程源码、已打补丁的依赖源码三份归档及校验表。公开前还需核对并随附 Wasmtime 49.0.1 完整上游源码和四项校验表。原档地址与重建说明见 licences/supplement/WASMTIME-SOURCE.md。
