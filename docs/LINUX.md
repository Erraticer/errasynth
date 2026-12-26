# ErraSynth 0.4.23 · Linux Pilot 1

**Ubuntu 24.04 x86_64** · [Downloads / 下载](https://github.com/Erraticer/errasynth/releases/tag/v0.4.23-linux-pilot.1) · [Source / 源码](https://github.com/Erraticer/errasynth/tree/24093852b2d6fb8189a110cdb196af1d1257956f) · [Feedback / 反馈](https://github.com/Erraticer/errasynth/issues/1)

Use a regular account and a blank project. This unsigned trial includes the Standalone and VST3 **instruments**, six modules, four themes and optional Python 3 Bridge scripts. It has no installer, automatic updates, FX plug-in, VST2, melody transcription or extra Sessions library. Keep existing projects and plugins intact.

请用普通账户和空白工程测试。未签名的实验包包含**独立乐器和 VST3 乐器**、六个模块、四套主题及可选的 Python 3 本机控制脚本。无安装器、自动更新、FX 插件、VST2、旋律转录和额外 Sessions 音色库。请保留已有工程和插件。

## 1. Download and play / 下载与试用

For playback, save the first two files with their original names in a fresh folder. The release has **four archives and one manifest**. The bundled build notes predate public downloads and count only three archives. GitHub's automatic source snapshots omit the patched dependencies.

试用只需前两项，按原名保存到新目录。发布页有**四个归档和一份校验表**。包内早期说明写的三件套不含单列的 Wasmtime 源码。GitHub 自动生成的源码快照缺少配套依赖。

| File / 文件 | Purpose / 用途 |
| --- | --- |
| [Instrument / 乐器](https://github.com/Erraticer/errasynth/releases/download/v0.4.23-linux-pilot.1/ErraSynth-0.4.23-Linux-x86_64-pilot-24093852b2.tar.gz) | Standalone + VST3 · 44.6 MB |
| [SHA256SUMS](https://github.com/Erraticer/errasynth/releases/download/v0.4.23-linux-pilot.1/SHA256SUMS) | All four archives / 四个归档的 SHA-256，无 .txt 后缀 |
| [project-source](https://github.com/Erraticer/errasynth/releases/download/v0.4.23-linux-pilot.1/ErraSynth-0.4.23-Linux-x86_64-pilot-24093852b2-project-source.tar.gz) | Project and build scripts / 工程与脚本 |
| [patched-source](https://github.com/Erraticer/errasynth/releases/download/v0.4.23-linux-pilot.1/ErraSynth-0.4.23-Linux-x86_64-pilot-24093852b2-patched-source.tar.gz) | Patched JUCE and Vital / 已打补丁的依赖 |
| [wasmtime-v49.0.1-src.tar.gz](https://github.com/Erraticer/errasynth/releases/download/v0.4.23-linux-pilot.1/wasmtime-v49.0.1-src.tar.gz) | Upstream source with Cargo dependencies / 含 Cargo 依赖的上游源码 |

Open Bash in the download folder. Each block runs independently. Stop on any failure. The first block checks the manifest, selects the exact instrument filename, extracts to a new folder and verifies its contents. With all five files present, also run `sha256sum -c SHA256SUMS` in the download folder.

在下载目录打开 Bash，各段独立执行。任一步失败就停止。先核对校验表，再按完整文件名核对乐器包，解压到新目录并复核内容。下载齐五件后，还可在下载目录运行 `sha256sum -c SHA256SUMS` 全检。

```bash
(
  set -euo pipefail
  printf '%s  SHA256SUMS\n' bc271eb464a1574277b2904d92d3d8d95d19bb4475d384521ac75736bb97f1a0 | sha256sum -c -
  app=ErraSynth-0.4.23-Linux-x86_64-pilot-24093852b2
  awk -v file="$app.tar.gz" '$2 == file' SHA256SUMS | sha256sum -c -
  mkdir pilot-1
  tar -xzf "$app.tar.gz" -C pilot-1
  cd "pilot-1/$app"
  sha256sum --quiet -c SHA256SUMS
  realpath VST3
)
```

After both checks pass, run the following from the same download folder. Start at low volume and select an ALSA output. Play a note and check sustain and release.

两级校验通过后，仍在原下载目录运行。先降低音量，选 ALSA 输出，再试弹、踩延音踏板和松键。

```bash
./pilot-1/ErraSynth-0.4.23-Linux-x86_64-pilot-24093852b2/Standalone/ErraSynth
```

- **VST3**. Scan the printed VST3 directory in a Linux host. If it only scans `~/.vst3`, quit it first. Copy the **whole** `ErraSynth.vst3` bundle only if no file or symlink of that name exists. Keep Modules and AgentBridge with each format. The host supplies audio and MIDI.
- **VST3**。让 Linux 宿主扫描上面输出的 VST3 目录。若只认 `~/.vst3`，先退出宿主，确认没有同名文件或链接再复制**整个** `ErraSynth.vst3`。保留两种格式的 Modules 和 AgentBridge。插件的音频和 MIDI 由宿主提供。
- **Remove / 移除**. Quit the app and host, remove the trial scan path or only the bundle you copied, rescan and remove the extracted trial folder. Keep user settings and sounds. 退出程序和宿主，撤销扫描路径或仅移除本次复制的插件包，重扫后删除试用解压目录。保留用户配置和音色。

## 2. Build prerequisites / 构建依赖

Skip this section for playback. For either build route use Ubuntu 24.04 x86_64, Bash, a writable location that allows execution and network access to GitHub. Only package installation needs administrator privileges. These are the packages used by the [Ubuntu job](https://github.com/Erraticer/errasynth/actions/runs/51999075885).

仅试用可跳过。两种构建方式均需 Ubuntu 24.04 x86_64、Bash、允许执行的可写目录和 GitHub 网络访问。以下为 Ubuntu 实测所用软件包，仅安装系统依赖需要管理员权限。

```bash
sudo apt-get update
sudo apt-get install --no-install-recommends build-essential clang cmake ninja-build python3 git curl binutils pkg-config \
  libasound2-dev libfreetype-dev libfontconfig1-dev libgl1-mesa-dev libglu1-mesa-dev mesa-common-dev \
  libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev libxrender-dev \
  xvfb xauth x11-utils
```

## 3. Build from Git / 从 Git 构建

Use a new directory. Pilot 1 has its own scripts. The tag and commit checks pin the tested code independently of `main` and the moving test branch. The script fetches JUCE 8.0.6 at `51a8a6d7aeae7326956d747737ccf1575e61e209` and the project's [Vital 0.4.21 source snapshot](https://github.com/Erraticer/errasynth/releases/download/v0.4.21/errasynth-vital-source-0.4.21.tar.gz), then applies the pilot patches. Both routes use the pinned Wasmtime C API.

在新目录执行。用固定标签和完整提交号锁定 Pilot 1，不跟随 `main` 或实验分支。脚本会取上述 JUCE 和项目的 0.4.21 Vital 源码快照并应用对应补丁。两条路线都使用固定摘要的 Wasmtime C API。

```bash
(
  set -euo pipefail
  git clone --quiet --no-checkout --depth=1 --single-branch --filter=blob:none \
    --branch v0.4.23-linux-pilot.1 https://github.com/Erraticer/errasynth.git erra-linux
  cd erra-linux
  rev=24093852b2d6fb8189a110cdb196af1d1257956f
  test "$(git rev-parse 'refs/tags/v0.4.23-linux-pilot.1^{commit}')" = "$rev"
  printf '%s\n' '/*' '!/site/' '!/resources/fonts/MiSans*' '!/resources/mascots/' '!/third_party/vst2sdk/' '!/third_party/onnxruntime/' '!/resources/models/' | git sparse-checkout set --no-cone --stdin
  git checkout --quiet --detach "$rev"
  test "$(git rev-parse HEAD)" = "$rev"
  test -z "$(git status --porcelain)"
  work=$(mktemp -d "$HOME/erra-build.XXXXXXXX")
  bash scripts/linux_smoke/pilot.sh "$work"
)
```

## 4. Build from the paired sources / 用配套源码构建

In a new download folder outside any Git checkout, save `SHA256SUMS`, `project-source` and `patched-source` under the original filenames. Do not apply patches again. The build still downloads the official static C API.

在 Git 仓库外新建下载目录，保留校验表、项目源码和已修改依赖源码的原始文件名。两份源码必须同批，无需再次打补丁。构建仍要下载官方静态 C API。

```bash
(
  set -euo pipefail
  printf '%s  SHA256SUMS\n' bc271eb464a1574277b2904d92d3d8d95d19bb4475d384521ac75736bb97f1a0 | sha256sum -c -
  stem=ErraSynth-0.4.23-Linux-x86_64-pilot-24093852b2
  rev=24093852b2d6fb8189a110cdb196af1d1257956f
  mkdir pilot-src
  for kind in project patched; do
    name="$stem-$kind-source"
    awk -v file="$name.tar.gz" '$2 == file' SHA256SUMS | sha256sum -c -
    tar -xzf "$name.tar.gz" -C pilot-src
    (cd "pilot-src/$name" && sha256sum --quiet -c SHA256SUMS && test "$(cat SOURCE_REVISION)" = "$rev")
  done
  export ERRA_PATCHED_SOURCE="$(realpath "pilot-src/$stem-patched-source")"
  cd "pilot-src/$stem-project-source"
  work=$(mktemp -d "$HOME/erra-build.XXXXXXXX")
  bash scripts/linux_smoke/pilot.sh "$work"
)
```

Both builds use a temporary profile and Xvfb. Look for `Verified local archive`. The printed work directory contains `deliver/`, `runtime/portable.json` and `build.log`. Builds include a timestamp. Check each build against its own manifest.

两条路线都使用隔离配置和 Xvfb。看到 `Verified local archive` 才算通过。脚本打印的工作目录内有 `deliver/`、`runtime/portable.json` 和 `build.log`。构建带时间戳，校验自编译产物请用该次生成的清单。

### Wasmtime 49.0.1

The application uses the [official x86_64 Linux C API](https://github.com/bytecodealliance/wasmtime/releases/download/v49.0.1/wasmtime-v49.0.1-x86_64-linux-c-api.tar.xz) with Cranelift. No system Wasmtime is required. The separate upstream source archive is for independent rebuilding. With Rust 1.96.0 or later, Cargo, the `x86_64-unknown-linux-gnu` target and that archive next to `pilot-src`, follow the [source and toolchain notes](https://github.com/Erraticer/errasynth/blob/24093852b2d6fb8189a110cdb196af1d1257956f/scripts/linux_smoke/notices/supplement/WASMTIME-SOURCE.md). Local library hashes may differ. Keep the pilot's original digest checks.

程序静态链接官方 C API，无需系统安装 Wasmtime。第四个归档可单独复建上游库。把它放在 `pilot-src` 旁，按上方说明预备 Rust 1.96.0 或更高、Cargo 和 `x86_64-unknown-linux-gnu` 目标。下列脚本核验源档后独立构建，自编库可能与官方字节不同，保留应用原有的固定摘要检查。

```bash
bash pilot-src/ErraSynth-0.4.23-Linux-x86_64-pilot-24093852b2-project-source/scripts/linux_smoke/notices/supplement/rebuild-wasmtime.sh \
  wasmtime-v49.0.1-src.tar.gz build-49
```

## 5. Checks, troubleshooting and feedback / 验证、排错与反馈

[Automated tests](https://github.com/Erraticer/errasynth/actions/runs/51999075885) ran the extracted read-only copies with source and build folders inaccessible. Xvfb, ALSA null and a JUCE test host covered startup, MIDI audio, in-memory state restore, five instances, presets, modules and DEMO. Physical audio/MIDI, real DAWs, desktop X11 and XWayland need testing. Native Wayland, JACK, direct PipeWire and other distributions remain unverified.

自动测试在源码和构建目录不可访问时运行只读解压件。Xvfb、ALSA 空设备及 JUCE 测试宿主覆盖启动、MIDI 发声、内存状态恢复、五实例、音色、模块和 DEMO。实体声卡与 MIDI、真实宿主、桌面 X11 和 XWayland 仍待验证。原生 Wayland、JACK、直接 PipeWire 和其他发行版均未验证。

| Symptom / 现象 | Check / 检查 |
| --- | --- |
| Checksum failure / 校验失败 | Stop and re-download the matching file and manifest. Check for renamed duplicates. 停止执行，重新下载同批文件和校验表，检查浏览器是否改名。 |
| Missing libraries / 缺库 | Both ELF files require versions up to GLIBC 2.38, GLIBCXX 3.4.32 and CXXABI 1.3.13. Use Ubuntu 24.04 x86_64. 检查系统架构和版本，勿手动替换系统库。 |
| No window or sound / 无窗口或无声 | Check X11, `DISPLAY` and ALSA output. In a DAW check MIDI input and track routing. 检查显示会话、音频输出和宿主轨道路由。 |
| Plugin or modules missing / 找不到插件或模块 | Rescan the whole bundle with `Contents/Resources` intact. 保留完整目录并重新扫描，勿仅复制 .so。 |
| Build stopped / 构建中断 | Use a clean tree and fresh output. Try `JOBS=1` for the main compile if memory runs low. 检查网络和首个错误，勿混用源码批次。 |

The desktop also needs X11. JUCE loads display libraries at runtime, including `libX11.so.6`, `libXext.so.6`, `libXcursor.so.1`, `libXinerama.so.1`, `libXrender.so.1` and `libXrandr.so.2`. If Chinese glyphs are missing, try Noto Sans CJK. Only connect the optional Bridge to trusted local clients and verify the instance before editing.

桌面还需要上述 X11 相关库，JUCE 会在运行时加载。中文显示缺字可尝试 Noto Sans CJK。可选的 Bridge 能改写音色，只连接可信的本机客户端，操作前请核对实例。

**Direct ELF dependencies / 两种格式的直接依赖**

```text
libGL.so.1 libasound.so.2 libfontconfig.so.1 libfreetype.so.6 libatomic.so.1
libm.so.6 libstdc++.so.6 libgcc_s.so.1 libc.so.6 ld-linux-x86-64.so.2
```

Try one instance, then five. Load Tidefold, change Macro 1, save a new project, quit and reopen. [Report results](https://github.com/Erraticer/errasynth/issues/1) without personal paths, tokens, instance cards, sounds or raw projects.

先测试单实例，再测试五实例。加载 Tidefold、调整 Macro 1、另存新工程，完全退出再重开。[反馈](https://github.com/Erraticer/errasynth/issues/1)时请移除个人路径、密钥、实例卡、音色和工程原件。

```text
Revision / 版本     v0.4.23-linux-pilot.1 · 24093852b2 (official or local / 发布包或自编)
System / 系统       Ubuntu version, CPU, X11 or XWayland
Host / 宿主         Standalone or VST3, DAW and version
Audio / 音频        Device, backend, sample rate, buffer, MIDI
Steps / 操作        Steps, instance count, save and reopen
Result / 结果       Expected, actual, first error or exit code (redacted / 已脱敏)
```
