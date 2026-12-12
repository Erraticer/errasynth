# macOS 构建交付手册 —— 发给朋友的那一边

> **这份给谁看**：你自己（`erra`）拿着它发指令，以及朋友拿着它照做。
> 技术背景、平台适配清单、排查表在 `docs/MACOS_BUILD.md`；这份只讲**怎么把事办成**。
>
> **配套文件**：`pack-macos-source.sh` 打出的包里有 `BUILD-ON-MAC.txt`（极简版）和
> `UPDATE-ON-MAC.txt`（增量版）。这份是完整版，多出第 3、5、6、7、8 节。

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

> **本次这位是 MacBook Air M4 → arm64。** 这条信息简化了两件事：
> ① arm64 的最低系统版本**天然就是 macOS 11.0**，所以「构建时没显式指定部署目标」这个隐患
> 在他机器上**不会发作**（那条隐患只在低位目标 + arm64 同时成立时才炸，而这台机器给不出低位默认值）；
> ② 第 1、2 轮用**默认**命令就够，不必上 `--universal` —— 编译更快、包更小。
> 真要 Intel 覆盖时，再单独加一轮 `--universal`。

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

> `./build-macos.sh` 在**解压出来的那一层**就能跑；想进 `opensynth/` 里跑也完全一样
> （脚本自己找得到树根）。走第 7 节的 GitHub 路线时，就在 `opensynth/` 里跑。

| 参数 | 为什么第一轮用它 |
|---|---|
| `--build-only` | 编译完就停，**跳过打包**。第一轮的目标只是把编译错误逼出来，不值得等打包 |
| `2>&1 \| tee …log` | 日志同时进终端和文件。**朋友回传这一个文件就够**，不用手抄 100 行 |

**预期 20–40 分钟，不用管它**（JUCE + vital + 插件全量编译）。

### 3.1 空间、内存、温度

- **磁盘**：请留 **5 GB**（解压 287 MB + `build-macos/` 编译树 + `out/`）。
  ⚠️ **MacBook Air 基础款只有 256 GB**，macOS 加用户数据之后经常只剩几十 GB。开工前先看一眼：

```bash
df -h /
```

- **内存小的机器**（8 GB 机型）：全核编译可能把内存吃满。加一句：

```bash
CMAKE_BUILD_PARALLEL_LEVEL=4 ./build-macos.sh --build-only 2>&1 | tee ~/Desktop/errasynth-build.log
```

- ⚠️ **MacBook Air 没有风扇，会热节流。** 这一条重要，因为它会让人误判「卡死了」：

| 现象 | 真相 |
|---|---|
| 编译比预期慢（**40–70 分钟**也可能） | 正常。无风扇机身全核编译会被压到节流区，不是出错，也不是卡住 |
| 机身底部烫 | 正常。放到**硬桌面**上，**别放床上/腿上**——堵住底部就等于堵住唯一的散热路径 |
| 想确认它还在动 | 另开一个终端 `tail -f ~/Desktop/errasynth-build.log`，比盯着进度条省心 |

编译期间尽量不要同时干重活（视频会议、导出、Chrome 开几十个标签），会更慢。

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

### 5.1 Apple Silicon（M 系列 / M4）专属：两个 Intel Mac 上根本不会遇到的拦路虎

M 系列比 Intel 严，出问题基本就这两条。

**① 代码签名 —— 清完 quarantine 还加载不了，就是它。**

Apple Silicon 的内核**要求每个可执行文件至少带一个 ad-hoc 签名**才肯加载。链接器默认会自动补，
所以多数情况不用管；但如果插件在宿主里根本不出现、或者控制台报 `code signature invalid`，
补一条（把路径换成实际安装位置）：

```bash
codesign --force --deep --sign - ~/Library/Audio/Plug-Ins/VST3/ErraSynth.vst3
codesign --force --deep --sign - ~/Library/Audio/Plug-Ins/Components/ErraSynth.component
codesign --force --deep --sign - out/ErraSynth-macOS-arm64/ErraSynth.app
```

**顺序是「先清 quarantine，再补签名」——两条都要，缺一条都可能加载不了**：

```bash
xattr -dr com.apple.quarantine <路径>      # 第一步：清掉下载标记
codesign --force --deep --sign - <路径>    # 第二步：补 ad-hoc 签名（只在报签名错时才需要）
```

**② 顺手验一下 x86_64 片（Rosetta 2 是个免费玩具）。**

如果最终要 universal 包，这台 M4 上跑的永远是 arm64 片，x86_64 那一片「在那儿但没人跑」。
用 Rosetta 可以主动跑它：

```bash
arch -x86_64 out/ErraSynth-macOS-*/ErraSynth.app/Contents/MacOS/ErraSynth
```

独立版能起来，就等于拿到一条 **x86_64 的真实证据**——这比在 x86 上"应该能跑"强得多。
插件要在 DAW 里验 x86_64，得让宿主也跑 Rosetta，比较折腾，不必强求。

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

## 7 走 GitHub 私有仓库（推荐，之后每轮不用再传包）

`erra` 会把项目源码放进一个 **GitHub 私有仓库**，只有他和你看得到。用上它之后，
**每轮你只要 `git pull`**（几 KB），不用再收 2.7 MB 的包。

⚠️ **一个前提**：仓库里只装源码（`opensynth/`）。`JUCE/` + `vital-src/` 一共 **287 MB**，
体量不适合进 git，所以**那个 68 MB 的包仍然要收一次**，只用它带这两样。

### 7.1 第一次：包 + 仓库拼起来

先按第 3 节把包解压出 `errasynth-macbuild/`，然后把里面的源码目录**换成仓库的**：

```bash
cd errasynth-macbuild
rm -rf opensynth
git clone https://github.com/<用户名>/<仓库名>.git opensynth
cd opensynth && ./build-macos.sh --build-only 2>&1 | tee ~/Desktop/errasynth-build.log
```

`git clone` 会让你登录。私有仓库**不接受密码**，三选一：

| 方式 | 怎么做 | 适合 |
|---|---|---|
| **GitHub Desktop** | 装 https://desktop.github.com ，登录一次；之后终端里的 clone 由它接管认证 | 不想碰命令行的 |
| **个人访问令牌（PAT）** | GitHub → Settings → Developer settings → Personal access tokens (classic) → 生成一个勾 `repo` 的令牌；clone 时**用户名填 GitHub 用户名，密码位置填这个令牌** | 最直接 |
| **SSH 密钥** | 本机 `ssh-keygen` 生成，把公钥贴到 GitHub → Settings → SSH and GPG keys | 以后不想再输密码的 |

⚠️ clone 完 `opensynth/` 里**没有** `.revision.txt`（那个在包根）—— **这是好事**：
脚本会直接从 `.git` 读出真实 commit 写进 `VERSION.txt`，比读 `.revision.txt` 准。

### 7.2 之后每一轮

`erra` 改完代码会 `git push`，你这边两条命令：

```bash
cd errasynth-macbuild/opensynth && git pull
cd .. && ./build-macos.sh --build-only 2>&1 | tee ~/Desktop/errasynth-build.log
```

`build-macos/` 编译树在**上一层**，`git pull` 不会碰它 ⇒ 这一轮仍是**增量编译**，几分钟的事。

### 7.3 什么时候退回用增量包（第 6 节）

`git pull` 报 `local changes would be overwritten` 之类的错，说明你目录里有仓库不知道的改动。
照**第 6 节**用增量包覆盖一次，再回到 `git pull` 就行。

---

## 8 回传清单

| # | 东西 | 为什么 |
|---|---|---|
| 1 | `~/Desktop/errasynth-build.log` | 报错时**唯一**需要的东西 |
| 2 | `out/ErraSynth-macOS-<arch>.zip` | 编过之后的产物 |
| 3 | 第 5 / 5.1 节那几条命令的输出 | 签名、架构、`Modules/` 的证据 |
| 4 | 独立版截图 | 真机 UI 验收 |

**回传用微信/网盘，别用 git 仓库** —— 那个 zip 通常有几十到上百 MB，
超过 GitHub 单文件 100 MB 的硬上限（而且从国内推送要走代理，很慢）。

---

## 9 朋友可能问的问题

| 问题 | 回答 |
|---|---|
| 会不会装坏我的 Mac？ | 不会。只在 `~/Library`（你自己的目录）里写插件，编译树在解压出来的文件夹里，随时整目录删掉。不需要管理员密码，除非装到系统级 `/Library` |
| 要 Apple 开发者账号吗？ | 不要。这份是**故意不签名**的内测包 |
| 为什么系统说不安全？ | 因为没签名 + 从网上下载带了 quarantine 标记。清标记的那条命令在包内 `README.txt` 里 |
| 为什么这么慢？ | 第一次要从零编译 JUCE + vital 引擎 + 插件全量，20–40 分钟；后面都是增量的 |
| 没风扇声但机身很烫、还变慢了？ | MacBook Air 没有风扇，全核编译会热节流。放硬桌面上、别堵住底部；**40–70 分钟都算正常**，不是卡住 |
| 解压时刷了一堆 owner / uid 警告？ | 正常。这个包在 Windows 上打的，里面记的是 `user/uid`（打那个包的人的数字 id）。忽略即可，文件权限是对的（三个 `.sh` 都是可执行的） |
| 插件拷进去了但宿主里找不到？ | 先 `xattr -dr com.apple.quarantine`，还不行就 `codesign --force --deep --sign -`（见 5.1） |
| 能不能只跑一遍？ | 大概率不能。这个移植从没在真 Mac 上编过，预期 2–4 轮 |
| 需要我改代码吗？ | **不要**。把日志发回来就行 |
| 卡住了能中断吗？ | 能。`Ctrl-C`，然后原命令重跑，已编好的部分会复用 |
