# ErraSynth 封装与安装：优化清单

自包含交接文档。**最初是只读排查产出；P0-2 与 P0-3 已于当日 22:33 修复并提交（`3d6b312`），
P0-1 与 P1/P2 仍未动。**

> 进度速查：**✅ P0-2 · ✅ P0-3** ｜ ⬜ P0-1（等定签名渠道）· ⬜ P1-1/P1-2/P1-3 · ⬜ P2

| | |
|---|---|
| 日期 | 2026-10-08（P0 修复当日更新） |
| 树 | `opensynth/`（排查时 HEAD `5773248`，修复后 HEAD `3d6b312`）+ `installer/` + `pack-*.sh` |
| 受检产物 | `releases/ErraSynth_v0.4.0_5773248_2026-10-08/` 与 `ErraSynth_Setup_v0.4.0_5773248.exe`（20,383,337 B） |
| 起因 | 提问「封装和安装这块还有哪些可优化？」「是不是要一个图标？」「是不是做成 setup 更专业？」 |

> ⚠️ 本文所有引用 `_ws/` 的命令都只是复现便利 —— **`_ws/` 在 `.gitignore:46` 里，不入库**。
> 每条的判据都写成了不依赖它的形式，照判据做即可。

---

## 0. 先说结论：现状不是「缺 setup」

安装器早就存在，而且已经是专业档。`installer/ErraSynth.iss` 开头那 9 条编号注释是设计决策记录，
不是注释——**它们是承重的**。已经到位、不要重做的事情：

| 已到位 | 证据 |
|---|---|
| 默认 all-users 安装 | `PrivilegesRequired=admin` + `PrivilegesRequiredOverridesAllowed=commandline dialog`。per-user 会把 VST3 写进 `%LOCALAPPDATA%\Programs\Common\VST3`，那不在任何 DAW 的扫描表里 |
| VST3 以 bundle 落盘 | `Contents\x86_64-win\Modules\` 保持在自有目录内，不污染 `Common Files\VST3` |
| VST2 落自有子目录 | `{用户的目录}\ErraSynth\`，`Modules\` 跟着走 |
| VST2 默认值取自宿主 | 读 FL Studio 的 `HKCU\...\Image-Line\Shared\Plugin search paths`，再退回实际存在的常见目录 |
| 稳定 AppId 支持就地升级 | 重复安装是替换而不是并列两条；VST2 目录这个唯一非标准答案由 `RegisterPreviousData` 手工记住 |
| 卸载不碰用户数据 | 没有 `[UninstallDelete]` 段，只删自己复制过的东西 |
| 双语向导 | `[Languages]` 英文第一（Inno 回退到第一项）+ `[CustomMessages]` 逐语言 + `ShowLanguageDialog=auto` |
| 合规文件随包 | `licences\` + `SOURCE.md` 装进 `{app}` |
| 安装器图标 | `SetupIconFile` → 7 档全 DIB 的 `.ico` |
| 绿色包与安装器双轨 | 两条交付路径都在 |

**所以「更专业」的杠杆不在形式，在下面这些。**

---

## 1. P0 — 会直接咬到下载者

### P0-1 安装包没有代码签名

**现象**：每个下载者都会先撞上 SmartScreen 的蓝屏警告。`pack-installer.sh` 的最后一行自己就写着这件事。

**证据**

```bash
powershell -NoProfile -Command "(Get-AuthenticodeSignature 'C:\...\ErraSynth_Setup_v0.4.0_5773248.exe').Status"
# → NotSigned
```

（版本信息本身是**正常**的：`FileVersion 0.4.0.0` / `ProductName ErraSynth` / `FileDescription ErraSynth setup`。
读它要用 `[System.Diagnostics.FileVersionInfo]::GetVersionInfo($f)`；用 `"x" + (Get-Item $f).VersionInfo.X`
去拼会读出 `ErraSynthX` 这种**带尾字母的假象**，别被那个骗了。）

**修法**（三选一，按性价比排）

1. **SignPath.io** — 对 OSI 认可的开源项目免费。ErraSynth 是 GPLv3，符合资格。
2. **Azure Trusted Signing** — $9.99/月，个人开发者可申请，签名是短时效证书（无需买 HSM）。
3. 自签证书 — **不能解决 SmartScreen**，只能解决"文件属性里看得见签名"，不值得做。

签名接入点是 Inno 的 `SignTool`（`[Setup]` 段 + `ISCC /S<name>=...`），以及给三个二进制单独签
（`signtool sign` 在 `pack-release.sh` 里，发生在打包**之前**）。

**验收**：`Get-AuthenticodeSignature` 返回 `Valid`；在一台没缓存过的机器上下载运行，不出现"Windows 已保护你的电脑"。

---

### ✅ P0-2 依赖 VC++ 2015-2022 运行库，但既不检测也不携带 —— 已闭（`3d6b312`）

**现象**：干净机器上插件可能加载失败，而宿主只会给一句无用的"加载失败"，用户无从判断原因。

**证据链**

1. 导入表实证（三个二进制都依赖这三个）：

   ```bash
   grep -a -o -E '[A-Za-z0-9_]{3,}\.dll' Standalone/ErraSynth.exe | sort -u | grep -i -E 'msvcp|vcruntime'
   # → MSVCP140.dll  VCRUNTIME140.dll  VCRUNTIME140_1.dll
   ```

2. `CMakeLists.txt:598` 明确写了动态运行库：

   ```cmake
   MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
   ```

3. **本机 `HKLM` 的 Uninstall 键里只有 VC++ 2010 / 2012 / 2013，没有 2015-2022。**
   ⇒ `C:\Windows\System32\msvcp140.dll`（本机日期 2026-05-27）**来自 Visual Studio，不是官方 Redist**。
   ⇒ 开发机有、用户机没有，正是最容易被漏掉的那类依赖。

**★ 不要试图用 `/MT` 静态运行库解决 —— 那是死路**

`third_party/wasmtime/lib/wasmtime.lib`（84,046,106 B，预编译的官方 release）是 `/MD` 编的。
把主 target 改成 `/MT` 必然 `LNK2038: RuntimeLibrary mismatch`。
反过来说：**现在这个项目能链接成功，本身就证明 wasmtime.lib 也是 `/MD`**，不需要再验。
自编 wasmtime 的成本远高于下面两个方案，不建议。

**修法**（二选一）

*方案 A — 私有 DLL 随包（推荐）*

把 `msvcp140.dll` / `vcruntime140.dll` / `vcruntime140_1.dll` 放进插件自己的目录：

| 目标 | 落点 |
|---|---|
| Standalone | `{app}\`（exe 旁边） |
| VST3 | `Contents\x86_64-win\`（与 `.vst3` 同目录） |
| VST2 | `{VST2目录}\ErraSynth\`（与 `.dll` 同目录） |

Windows 的 DLL 搜索顺序里，**加载模块自身所在目录**先于 System32，所以这三份会优先加载。
体积代价实测 ≈ **872,240 B**（643,512 + 178,616 + 50,112），lzma2 压缩后约 400 KB。
微软的 redistributable 许可允许随应用放在**本地目录**（不许放 System32）。

*方案 B — 带 `vc_redist.x64.exe` 并检测*

用 `[Code]` 的 `RegQueryStringValue` 查 `HKLM\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64`
的 `Installed`/`Version`，缺失则提示或静默安装。**代价是 +25 MB 安装包**（vc_redist 自身约 25 MB）
——正因为这个，方案 A 才更划算。

**验收**：在 **Windows Sandbox**（`clean` 状态，无任何 redist）里装一次，Standalone 能启动、VST3 能被
宿主扫描出来并出声。这是唯一可信的验收环境，开发机上验不出来。

---

### ✅ P0-3 `.vst3` 不在 Restart Manager 的过滤器里 —— 已闭（`3d6b312`）

**现象**：用户开着 DAW 点安装更新时，**VST2 会被正确处理，VST3 会失败**——不对称，所以更难被发现。

**证据**

Inno Setup 6 官方文档 `[Setup]: CloseApplicationsFilter`：

> Default value: `*.exe,*.dll,*.chm`

而三个格式的实际文件名扩展名是：

| 格式 | 实际落盘文件 | 能否被默认过滤命中 |
|---|---|---|
| VST2 | `ErraSynth.dll` | ✅ `.dll` 在列表里 |
| VST3 | `.../x86_64-win/ErraSynth.vst3` | ❌ `.vst3` **不在列表里** |
| Standalone | `ErraSynth.exe` | ✅ |

`installer/ErraSynth.iss` 里目前 `grep` 不到 `CloseApplications` / `AppMutex` / `SetupMutex`，
即全部走 Inno 默认。

**修法** — 一行，加到 `[Setup]` 段：

```
CloseApplications=yes
CloseApplicationsFilter=*.exe,*.dll,*.chm,*.vst3
RestartApplications=no
```

`RestartApplications=no` 是刻意的：宿主通常有未保存的工程状态，Inno 把它自动重启不是用户想要的。
让 Inno 弹"请关闭以下程序"，由用户自己决定何时关、何时重开，比代替他做决定安全。

**验收**：开着宿主（已加载 ErraSynth）双击安装器，应当出现 Inno 的"正在使用中的文件"对话框并列出宿主。

---

## 2. P1 — 专业度与品牌一致性

### P1-1 图标只嵌了 4 档，且 256 是 PNG 编码

**现象**：125% / 150% 显示缩放下，任务栏和资源管理器里的图标会发虚。

**证据**

| 文件 | 图标档数 | 256 条目编码 |
|---|---|---|
| `Standalone/ErraSynth.exe` | 16 / 32 / 48 / 256 | **PNG**（8,216 B） |
| `VST/ErraSynth.dll` | 16 / 32 / 48 / 256 | PNG |
| `VST3/.../ErraSynth.vst3` | 16 / 32 / 48 / 256 | PNG |
| `ErraSynth_Setup_*.exe` | **16 / 24 / 32 / 48 / 64 / 128 / 256** | 全 DIB |
| `resources/branding/ErraSynth.ico`（372,526 B） | 16 / 24 / 32 / 48 / 64 / 128 / 256 | 全 DIB |

**根因**：`CMakeLists.txt:51` 的 `ICON_BIG` 指向 **`.png`**（`ErraSynth.png`，1024×1024）。
juceaide 拿到单张 png 后只生成那 4 档，并把 256 存成 PNG 条目。而手工做的 7 档全 DIB `.ico`
**只给了 Inno 用**——因为 **JUCE 不读 `.ico`，Inno 不接 `.png`**，这个分工是被迫的，不是选择。

**修法**：给每个 target 加自己的 `.rc`（`IDI_ICON1 ICON "ErraSynth.ico"`）。

> ⚠️ **中等风险，要单独验证**：JUCE 会为每个 target 自动生成一个 `.rc`（含 manifest 与
> VERSIONINFO）。直接叠加会产生重定义冲突，正确做法是同步放弃 JUCE 那侧的图标生成，
> 或让自定义 `.rc` 只补 `RT_GROUP_ICON` 而避开 manifest/VERSIONINFO 段。
> 动之前先确认改完 `VERSIONINFO` 仍完整（用 `[System.Diagnostics.FileVersionInfo]` 读一遍）。

**验收**：编完跑一次资源枚举，三个二进制都应出现 **7 档**（16/24/32/48/64/128/256），
且 **256 不再是 PNG 编码**。

---

### P1-2 厂商名三处不一致，且宿主侧信息是空的

**证据**

| 位置 | 值 |
|---|---|
| `CMakeLists.txt:26` | `COMPANY_NAME "Erraticer"` |
| VST3 `moduleinfo.json`（三处 `Vendor`） | `Erraticer` |
| VST3 `moduleinfo.json` 的 `URL` / `E-Mail` | **空** |
| `installer/ErraSynth.iss` `AppPublisher` | `ErraSynth` |
| `installer/ErraSynth.iss` `VersionInfoCompany` | `ErraSynth` |

⇒ **宿主里显示 Erraticer，Windows 控制面板里显示 ErraSynth**。走社区时这会直接变成
"这到底是谁做的"的疑问。另外 iss 未设 `AppPublisherURL` / `AppSupportURL`，控制面板里没有可点链接。

**修法**：定一个名字（建议厂商固定为 `Erraticer`，产品是 `ErraSynth`），然后
① 统一 `AppPublisher`；② 填 VST3 的 `URL` / `E-Mail`（走社区前必须有，否则宿主的信息面板是空的）；
③ `[Setup]` 加 `AppPublisherURL` / `AppSupportURL` / `AppUpdatesURL` 指向网站。

**验收**：三处字符串一致；VST3 `moduleinfo.json` 的 URL 非空；控制面板里的条目有可点链接。

---

### P1-3 安装向导没有品牌图

**现象**：`[Setup]` 里 `WizardImageFile` / `WizardSmallImageFile` 均未设置，用的是 Inno 自带的蓝色渐变底图。
其余部分（图标、文字、双语）都是品牌化的，向导正文却是默认皮。

**修法**：准备两张图——`WizardImageFile` 164×314（大图，现代样式可用 164×314 或 192x386）、
`WizardSmallImageFile` 55×55，路径写进 `[Setup]`。素材可从 `ErraSynth.png`（1024×1024）裁。

**验收**：装一次，向导左侧/右上角出现自己的图。

---

## 3. P2 — 加分项，不急

| # | 项 | 现状 | 说明 |
|---|---|---|---|
| 1 | 无 `SHA256SUMS` | `pack-release.sh` 里 grep 不到 `sha256` / `gpg` | 开源发布标配：下载页给哈希，用户能自证。可以顺带 PGP 签 |
| 2 | 绿色包靠手工拼 | `_ws/_zip_package.py`（`_ws/` 不入库） | 应收成正式脚本 `pack-portable.sh`，否则换台机器就复刻不出来 |
| 3 | exe 属性字段空 | `InternalName`、`LegalCopyright` 都是空 | iss 里各加一行即可 |
| 4 | 装完占 ≈69 MB（磁盘占用，**不是分发约束** —— 见 §5-1） | 三个二进制各 ≈23 MB（Standalone 23,152,640 / VST3 23,049,216 / VST2 22,920,704） | 导入表里有 `Wmvcore.dll` ⇒ JUCE Video 模块还开着。用不到视频就关掉，能顺带去掉一个依赖 |
| 5 | 版本号仍是 0.4.0 | `CMakeLists.txt:4` | 走社区时 0.x 会削弱"能用了"的信号。1.0 是产品决策，不是技术问题 |
| 6 | 无 CHANGELOG 随包 | — | 升级者想知道改了什么，只能去看 git log |

---

## 4. 走过弯路：别再试的

| 想法 | 为什么不行 |
|---|---|
| 改 `/MT` 静态运行库解决 P0-2 | `wasmtime.lib` 是 `/MD`，必 `LNK2038`。见 P0-2 |
| 把 `ICON_BIG` 换成 `.ico` | **JUCE 不读 `.ico`**（`ErraSynth.iss:154` 的注释已经记过这条）。要补档数只能加 `.rc`，见 P1-1 |
| 让安装器默认 per-user | 会把 VST3 写进 DAW 扫描表外，装"成功"而宿主里空无一物。**已在 iss 决策 1 里被推翻过，不要回退** |
| 用 Inno 的 `[UninstallDelete]` 清 `Documents\ErraSynth` | 那里面是用户的预设和模块。卸载保留用户数据是决策 4，是刻意的 |
| 为了压进「20 MB」而砍 VST2、或砍掉随包的运行库 DLL | 「20 MB」不是安装器的限制，见 §5-1。分发已定**网站直链 + GitHub Releases**，减重没有收益 —— 砍 VST2 丢掉宿主兜底，砍 DLL 丢掉干净机器可加载性，都是拿真功能换一个不存在的门槛 |

---

## 5. 需要先实测才能定论的

### 5-1 ✅ 「安装器卡在 20 MB 分享边界」——已结（10-09，用户定分发路线后作废）

原判：`site/README.md:154` 写「安装器 **20,373,442 B**（19.4 MiB），卡在部分分享渠道的 20 MB 限制上」，
当时要求"先实测再说"。

**结论：这条不是约束，整个作废。**

- **安装器没有技术体积上限**：Inno 支持 GB 级，`pack-release.sh` / `pack-installer.sh` 都不看体积。
- **"20 MB" 只是"用聊天窗口直接甩文件"这一条渠道的假设阈值**，且从未实测过；现已弃用该渠道。
- 用户已把分发定为 **网站直链 + GitHub Releases**：GitHub Releases 是 **2 GB / 文件，无总量、
  无带宽限制**（GitHub 官方文档），网站直链一个 21 MB 静态文件对主流托管都不是事。
- ⇒ **安装器保持全量、不做减重**（三格式 + 9 份 MSVC DLL 随包）。**砍 VST2 那条路不做** ——
  代价是丢掉"宿主只支持 VST2 时的兜底"，而收益（约 −4 MB）在本路由下毫无意义。
- 参考：`4618476` 安装器 = 20,969,144 B（19.9977 MiB）。**这个数不必再盯。**

---

## 6. 建议的执行顺序

1. ✅ **P0-3** —— 已闭（`3d6b312`）。重打安装器即生效。
2. ✅ **P0-2** —— 已闭（`3d6b312`，采用下方方案 A）。本机实测 PASS：9 个 DLL 全部就位、
   md5 与 VS 源逐文件一致、卸载 2s 内目录消失。
   ⚠️ **落地后还要在一台没有 VC++ redist 的机器上复验**（Windows Sandbox 最省事）——
   开发机本来就装着，验不出来。
   ⚠️ 打正式包前确认**整树**干净：别的并发会话改了任何文件，包名都会带上 `_dirty`。
3. **P0-1 签名** → 先决定 SignPath 还是 Azure Trusted Signing，再接入。
4. **P1-2 厂商名** → 走社区前必须闭合（宿主信息面板不能是空的）。
5. **P1-1 图标** + **P1-3 向导图** → 观感收尾。
6. **P2** → 挑着做。

---

## 附 A：复现本文所有判据的命令

```bash
cd opensynth
R=releases/ErraSynth_v0.4.0_5773248_2026-10-08

# P0-2 导入表
grep -a -o -E '[A-Za-z0-9_]{3,}\.dll' "$R/Standalone/ErraSynth.exe" | sort -u | grep -iE 'msvcp|vcruntime'

# P0-2 本机缺哪个 Redist（应输出 2010/2012/2013 之外为空）
python -c "
import winreg
k=winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,r'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall')
for i in range(winreg.QueryInfoKey(k)[0]):
    try:
        sk=winreg.OpenKey(k,winreg.EnumKey(k,i)); n=winreg.QueryValueEx(sk,'DisplayName')[0]
        if 'Visual C++' in n and 'x64' in n: print(' ',n)
    except Exception: pass"

# P1-1 图标档数：枚举 PE 的 RT_GROUP_ICON(14) / RT_ICON(3)
#   判据：应有 7 档 16/24/32/48/64/128/256，且 256 不是 PNG 编码
#   现成工具（若 _ws/ 还在）：python _ws/_peicons.py "$R/Standalone/ErraSynth.exe"

# P1-2 厂商名三处
grep -n 'COMPANY_NAME\|PRODUCT_NAME' CMakeLists.txt
grep -n Vendor "$R/VST3/ErraSynth.vst3/Contents/Resources/moduleinfo.json"
grep -n 'AppPublisher\|VersionInfoCompany' installer/ErraSynth.iss

# P0-1 / P1-2 的 iss 未设项（无输出 = 未设置）
grep -n 'SignTool\|WizardImage\|AppPublisherURL\|AppSupportURL\|CloseApplications\|AppMutex' installer/ErraSynth.iss
```

```powershell
# P0-1 签名
$f='C:\Users\weixi\Desktop\ErraSynth_Setup_v0.4.0_5773248.exe'
(Get-AuthenticodeSignature $f).Status
$vi=[System.Diagnostics.FileVersionInfo]::GetVersionInfo($f)
"FileVersion=[$($vi.FileVersion)] ProductName=[$($vi.ProductName)] InternalName=[$($vi.InternalName)] LegalCopyright=[$($vi.LegalCopyright)]"
```

## 附 B：本文涉及的关键坐标

| 项 | 位置 |
|---|---|
| 安装器脚本 | `installer/ErraSynth.iss`（9 条决策注释在 1-92 行） |
| 打包入口 | `pack-release.sh`（产出 payload）→ `pack-installer.sh`（产出安装器） |
| 运行库配置 | `CMakeLists.txt:598` |
| 图标来源 | `resources/branding/ErraSynth.ico`（7 档）/ `ErraSynth.png`（1024²，给 JUCE） |
| 图标挂载点 | `CMakeLists.txt:51`（`ICON_BIG`）· `ErraSynth.iss:155`（`SetupIconFile`） |
| 厂商名 | `CMakeLists.txt:25-27` |
| VST3 元数据 | `<release>/VST3/ErraSynth.vst3/Contents/Resources/moduleinfo.json` |
| wasmtime 静态库 | `third_party/wasmtime/lib/wasmtime.lib`（gitignored，来源见 `third_party/wasmtime/README.md`） |
