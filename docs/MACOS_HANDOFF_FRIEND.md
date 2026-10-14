# macOS 构建交付手册 —— 发给朋友的那一边

> **这份给谁看**：你自己（`erra`）拿着它发指令，以及朋友拿着它照做。
> 技术背景、平台适配清单、排查表在 `docs/MACOS_BUILD.md`；这份只讲**怎么把事办成**。
>
> **配套文件**：`pack-macos-source.sh` 打出的包里有 `BUILD-ON-MAC.txt`（极简版）和
> `UPDATE-ON-MAC.txt`（增量版）。这份是完整版，多出第 3、5、6、7 节。

---

## 0 一句话分工

| 谁 | 干什么 |
|---|---|
| 你 | 打两个包（全量一次 + 每轮增量），远程或微信盯着，读日志、改代码 |
| 朋友 | 一次装环境；之后每轮一条命令；把日志和 `out/` 发回来 |

**朋友不需要懂这个项目。** 他要做的只有三件事：装两个工具、跑一条命令、把输出发回来。

---

## 1 先问清楚：朋友是什么芯片

这件事**决定你能拿到什么包**，所以第一句就问。

> Mac 左上角  → 「关于本机」→ 看「芯片」或「处理器」那一行。

| 显示 | 架构 | 默认构建产出 | 后果 |
|---|---|---|---|
| `Apple M1 / M2 / M3 / M4` | arm64 | `ErraSynth-macOS-arm64.zip` | 能覆盖 2020 年后**绝大多数** Mac |
| `Intel Core i5 / i7 / i9` | x86_64 | `ErraSynth-macOS-x86_64.zip` | 只覆盖老 Intel Mac |

**两种架构的包互不通用。** 要一个包通吃，最后一步必须让朋友跑 `--universal`
（花的时间长一些，因为要下两份 wasmtime 再 `lipo` 合并）。

**建议节奏**：第一轮先跑**默认**（快、暴露编译错误），编过之后再要 `--universal` 出正式包。

---

## 2 环境：只装一次（约 5–10 分钟，大部分在下载）

朋友打开「终端」（应用程序 → 实用工具 → 终端），**逐条**粘贴：

```bash
xcode-select --install
```
弹窗点 **Install**，等它下完。这是 Apple 的编译器 + SDK，几个 GB，**全流程最慢的一步**。

```bash
/bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"
```
装 Homebrew。结束时它会打印**两行 `echo ... >> ~/.zprofile`** —— 把这两行也粘贴执行，
然后**关掉终端重新打开**（否则后一条命令找不到 brew）。

```bash
brew install cmake ninja
```

装完这三步，以后**永远不用再装**。

---

## 3 第一轮：只要"编过没过"

```bash
cd errasynth-macbuild
./build-macos.sh --build-only 2>&1 | tee ~/Desktop/errasynth-build.log
```

| 参数 | 为什么第一轮用它 |
|---|---|
| `--build-only` | 编译完就停，**跳过打包**。第一轮的目标只是把编译错误逼出来，不值得等打包 |
| `2>&1 \| tee …log` | 日志同时进终端和文件。**朋友回传这一个文件就够**，不用手抄 100 行 |

**预期 20–40 分钟，不用管它**（JUCE + vital + 插件全量编译）。

### 3.1 空间和内存

- **磁盘**：请留 **5 GB**（解压 287 MB + `build-macos/` 编译树 + `out/`）。
- **内存小的机器**（8 GB，比如 M1 Mac mini 基础款）：全核编译可能把内存吃满。加一句：

```bash
CMAKE_BUILD_PARALLEL_LEVEL=4 ./build-macos.sh --build-only 2>&1 | tee ~/Desktop/errasynth-build.log
```

### 3.2 网络

构建过程中需要**从 GitHub 下载一次** wasmtime 的静态库（80 MB，进不了 git 仓库）。
国内网络如果卡住或失败，加镜像前缀重跑：

```bash
ERRA_WASMTIME_MIRROR=https://ghfast.top/ ./build-macos.sh --build-only
```

已经下成功的部分会被复用，**重跑是安全的**。

### 3.3 报错了怎么办

**这是预期内的**，不是朋友的错，也**不要让他自己改代码**。

> 这个 macOS 移植从没在任何一台真 Mac 上编译过，第一次跑出编译错误是正常的。
> 预期要来回 2–4 轮。

朋友只需要做一件事：**把 `~/Desktop/errasynth-build.log` 发回来**（或者终端最后 100 行）。
你不用让他重跑，等改完代码发增量包。

---

## 4 编过之后：出正式包

```bash
./build-macos.sh                    # 本机架构
./build-macos.sh --universal        # 双架构（arm64 + x86_64），慢一些
```

产出（两处都在）：

```
out/ErraSynth-macOS-<arch>/          ← 可直接试装
  ErraSynth.vst3        Ableton / Reaper / FL / Studio One / Cubase / Bitwig
  ErraSynth.component   Logic / GarageBand（AU）
  ErraSynth.app         独立版，不需要 DAW
  licences/  VERSION.txt  README.txt  SOURCE.md
out/ErraSynth-macOS-<arch>.zip       ← 回传这个
```

**增量编译**：改完代码只需要替换 `opensynth/`（见第 6 节），`build-macos/` 不会被删，
所以这一轮是增量的，通常几分钟，不是又 20–40 分钟。

---

## 5 请朋友顺手做的事（一次，价值很高）

这三条命令的输出**我们都拿不到**，只有朋友的 Mac 能给。第 1 条是必须的，2–4 是加分项。

```bash
cd errasynth-macbuild

# 1) 插件到底是不是"没签名"而不是"签坏了" —— 这是假设，需要证据
codesign -dv --verbose=2 out/ErraSynth-macOS-*/ErraSynth.vst3 2>&1 | head -5

# 2) 三种格式各自的架构对不对（universal 应该同时列出 x86_64 和 arm64）
lipo -archs out/ErraSynth-macOS-*/ErraSynth.vst3/Contents/MacOS/ErraSynth
lipo -archs out/ErraSynth-macOS-*/ErraSynth.component/Contents/MacOS/ErraSynth

# 3) 工厂模块有没有跟着 bundle 走（应该是 4 个目录）
ls out/ErraSynth-macOS-*/ErraSynth.vst3/Contents/MacOS/Modules/

# 4) 试跑独立版并截图 —— 这是唯一能免费拿到的"真机 UI 验收"证据
xattr -dr com.apple.quarantine out/ErraSynth-macOS-*/ErraSynth.app
open out/ErraSynth-macOS-*/ErraSynth.app
```

**第 4 条的截图对我们特别值钱**：`docs/MACOS_BUILD.md` 第 7 节里，AU 注册、`dladdr`
的 `Modules/` 落点、UI 能不能起，全都标着"未验证"。一张截图能一次性把 UI 那条从
"推断"变成"已验证"。

**装进 DAW 试听**（可选，见 `out/…/README.txt`）：

```bash
cp -R out/ErraSynth-macOS-*/ErraSynth.vst3      ~/Library/Audio/Plug-Ins/VST3/
cp -R out/ErraSynth-macOS-*/ErraSynth.component ~/Library/Audio/Plug-Ins/Components/
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/ErraSynth.vst3
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/ErraSynth.component
```

⚠️ 记住两件事：**要拷整个文件夹**（`.vst3` 是 bundle 不是文件）；**每种格式各要清一次**
quarantine。系统设置里的「仍要打开」对插件不管用。

---

## 6 第 2 轮起：只发 2.7 MB 的增量包

你这边：

```bash
./pack-macos-source.sh --opensynth-only      # 约 2.7 MB，落 ~/Desktop
```

`JUCE/` 和 `vital-src/` 在这几轮里**一个字节都不会变**，所以每轮重发 68 MB 是在反复寄
同一份不变的 287 MB。从第 2 轮起只发源码。

朋友那边（**先删再解压，`rm -rf` 不能省**）：

```bash
cd errasynth-macbuild
rm -rf opensynth
tar -xzf ~/Downloads/errasynth-src-<hash>-<date>.tar.gz
./build-macos.sh --build-only 2>&1 | tee ~/Desktop/errasynth-build.log
```

`rm -rf opensynth` 不省的理由：新提交如果**删过文件**，解压覆盖会把旧文件留在原地，
编出来的是两个版本的混合体，而且没有任何迹象。删它**不会**丢编译树（在上一层），
所以重编仍是增量的。

---

## 7 回传清单

| # | 东西 | 为什么 |
|---|---|---|
| 1 | `~/Desktop/errasynth-build.log` | 报错时**唯一**需要的东西 |
| 2 | `out/ErraSynth-macOS-<arch>.zip` | 编过之后的产物 |
| 3 | 第 5 节那四条命令的输出 | 签名/架构/modules 的证据 |
| 4 | 独立版截图 | 真机 UI 验收 |

**回传用微信/网盘，别用 git 仓库** —— 那个 zip 通常有几十到上百 MB，
超过 Gitee 免费版 50 MB 的单文件上限。

---

## 8 朋友可能问的问题

| 问题 | 回答 |
|---|---|
| 会不会装坏我的 Mac？ | 不会。只在 `~/Library`（你自己的目录）里写插件，编译树在解压出来的文件夹里，随时整目录删掉。不需要管理员密码，除非装到系统级 `/Library` |
| 要 Apple 开发者账号吗？ | 不要。这份是**故意不签名**的内测包 |
| 为什么系统说不安全？ | 因为没签名 + 从网上下载带了 quarantine 标记。清标记的那条命令在包内 `README.txt` 里 |
| 为什么这么慢？ | 第一次要从零编译 JUCE + vital 引擎 + 插件全量，20–40 分钟；后面都是增量的 |
| 能不能只跑一遍？ | 大概率不能。这个移植从没在真 Mac 上编过，预期 2–4 轮 |
| 需要我改代码吗？ | **不要**。把日志发回来就行 |
| 卡住了能中断吗？ | 能。`Ctrl-C`，然后原命令重跑，已编好的部分会复用 |
