# site/ — 产品网站

## 原厂预设试听

首页 `#showcase` 保留原有对比和复刻。正式站需要在它后面显示 `#listen` 时，请向构建命令传入已核验的独立素材目录。

```powershell
python -B -X utf8 site/deploy.py --root release --factory-media <素材目录>
```

把 `<素材目录>` 换成实际路径。目录包含 `manifest.json`、`receipts.json` 和 `audio/`。只上传本次成功生成的 `site/_dist/`。不传素材参数时，构建跳过原厂试听区。素材缺件或有一项摘要不符时，带参数的构建失败。

素材目录放在仓库之外。`factory_media.py` 固定两份输入的 SHA-256，只选清单列出的正式库独奏，逐件校验后生成前端索引、波形和 MP3。推荐顺序由 `factory-picks.json` 的 12 个名称决定，必须与原厂库逐字匹配，不能重复。“全部”保留清单原序。推荐与全库开头两页的波形随索引提供，其他波形随翻页或选曲加载。更换选曲后重新构建首页与索引，缓存地址会一同更新，原录音地址不变。音频只在用户要求播放时加载。

更新库时一起核对正式归属、分组数量、清单摘要、收录说明和缓存版本。双语列表的无障碍名称也要同步验证。不要把回执、源文件或音频提交到 Git。

## Windows 免安装 ZIP

安装器始终是默认选项。ZIP 和校验表经发布核对后才可加入。用同版本 GitHub 正式 Release 的公开 API 回执和实际文件目录，在仓库根运行以下命令。目录需有乐器、FX 两个 ZIP 和单独的 `SHA256SUMS-Windows-ZIP.txt`。

```text
python -B -X utf8 site/windows_zip.py --release RELEASE_JSON --files ZIP_DIR --write-pin
python -B -X utf8 site/windows_zip.py --release RELEASE_JSON --files ZIP_DIR
python -B -X utf8 site/build.py
python -B -X utf8 -m unittest discover -s site
```

第一条核对公开标签、附件名称与状态、链接、字节数、SHA-256、压缩包结构和校验表，通过后生成 `site/windows-zip.json`。第二条只核对。将清单和生成的 `site/index.html` 一起审阅。原始 API 回执和包体留在仓库外。

版本或构建不符、清单缺失或不完整时，两个 ZIP 入口一起隐藏。撤回时移除 `site/windows-zip.json` 并重新构建。静态页面不会主动查询 GitHub，发布前须用最新公开回执重新核对。原安装器和源码继续用 `SHA256SUMS.txt`。

## 版本档案与界面实拍

[公开版本与更新详情](../docs/release-notes/README.md)和[首版前的开发记录](../docs/release-notes/development.md)由同一批双语数据生成。网页地址为 `/zh/changelog/` 和 `/changelog/`。版本锚点沿用 `#v0.4.25` 的写法。早期开发、发布间的改动和单个提交可分别用 `#early`、`#between`、`#c-61d45b1` 直达。

- 新的公开版本在 `release-history.json` 开头写一次。版本、UTC 发布日、平台、程序的完整构建号及文件清单来自实际公开的 Release，`zh` 和 `en` 是摘要，`details` 是逐条双语说明。可用下面的第一条命令从已保存的单条 GitHub Release API 响应生成文件清单。该命令只打印结果，不联网、不修改版本。Apple Silicon Beta 没有已确认的主仓库构建号，导入时省略 `--build`。
- 用 `development-history.json` 记录开发里程碑。首版前用 `early`，后续开发记录用 `between`。按提交者 UTC 日期和实际时间顺排。每条给出完整提交号，不带安装包、发布标签或下载地址。
- 版本实图归档在 `assets/notes/<tag>/`。详情用 `image` 指定 PNG 文件名（省略扩展名）或 WebP 名（保留扩展名）。图注放在 `caption.zh` 与 `caption.en`。早期截图在 `assets/notes/early/`，文件名以 UTC 日期和七位提交号开头，源码重建图在双语图注中标明。仅使用核对过版本的原生画面。个人文件、路径、密钥和内部验收图均不入站。
- 界面改动时，核对首页、合成器十页、独立 FX、分享图和中英详情。当前主页使用 0.4.25 原生界面。主图与图库共用同一份 OSC 原图。历史 WebP 地址继续保留给旧链接。更新分享图时同步首页、指南和试听页的缓存版本。

从仓库根运行。第一行使用本地正式回执和实际程序提交号，后面四行负责渲染和核对。

```text
python -B -X utf8 site/archive_docs.py --receipt RELEASE_JSON --build PROGRAM_COMMIT
python -B -X utf8 site/build.py --verify-downloads WINDOWS_DIR
python -B -X utf8 site/archive_docs.py
python -B -X utf8 site/archive_docs.py --check
python -B -X utf8 -m unittest discover -s site
```

不要把测试回执、预览版本或内部包写到公开历史。文件清单按标签逐件核对，尤其留意 0.4.1 程序与标签的提交号不同，以及 0.4.25 使用同名的 0.4.24 ModuleKit ZIP。手写的历史技术说明保留在 `docs/release-notes/v*.md`。

## 下载平台

根页和中文页支持相同的直达地址。Windows 乐器用 `#windows`，FX 用 `#windows-fx`。Mac 分为 `#macos-arm64` 和 `#macos-x86_64`，Linux 为 `#linux-x86_64`。`#macos`、`#mac-beta`、`#linux`、`#linux-pilot` 等旧链接仍可使用。独立音色库使用 `#sessions`，原厂试听使用 `#listen`。中英文日志按 `#windows`、`#macos`、`#linux` 筛选，永久链接保留版本标签。

Windows 的安装器、ZIP、独立库和 `version.json` 对应正式版。实验版按实际附件登记到 `release-history.json`，在 `platform-history.json` 记录该架构的原生验证。只有验收过的公开版本才配置 `facts.json` 的 `native_channels` 及对应的 `version-<平台>.json`。每份只写 `version`、`platform`、`url` 和完整编译提交 `commit`。撤回一条渠道时一起删除该键和更新文件，重建并检查对应入口。保留旧版 `mac_prerelease` 和 `linux_pilot` 用于旧档及回退。

Mac 两种架构共用同版本的 SHA256SUMS。Linux 完整版仅使用 `SHA256SUMS-With-Sessions.txt`，仅程序版和三份源码使用 `SHA256SUMS`。更新前核对同仓库的公开附件，再在仓库根目录验证三组文件。

```text
python -B -X utf8 site/build.py --check --verify-downloads WINDOWS_DIR --verify-mac MAC_DIR --verify-linux LINUX_DIR
python -B -X utf8 site/archive_docs.py --check
python -B -X utf8 -m unittest discover -s site
```

### 下载源

独立音色库与三个平台共用下载源。网页在自动模式下只读本站 Cloudflare 的
`/cdn-cgi/trace` 地区字段，CN 使用已配置的第三方中转，其余地区、超时、不可用或关闭
JavaScript 时均可直接从 GitHub 下载。不会持久化地区或 IP。选择手动线路会跳过查询，
重新选择自动可取消偏好。校验表、更新源和历史附件仍链接官方地址。修改
`facts.json` 中的 `download_mirrors` 后重新生成站点即可换中转，清空数组可禁用。

### 早期维护记录

> 2026-12-19 同步 0.4.13（a7794a4）的合成器和 FX 安装包、源码、校验文件与两个更新清单，发布双语界面更新和皮肤说明。

> 2026-12-19 同步 0.4.12（2ae4781）的合成器和 FX 下载、源码、校验文件与两个更新清单。双语发布说明新增波表源组、处理器链和关键帧编辑。

> 2026-12-19 同步 0.4.11（253d706）的官网发布说明、安装包、源码、校验文件及两个更新清单。合成器实测为 855 个运行时控制项和 877 个静态参数定义。分享卡同步重截。中文备用下载改用 GitHub 原址。

> 2026-12-18 同步 0.4.9（35793dc）的两个安装包、两个源码包、校验文件和双语发布说明，并同步两个更新清单。

> 2026-12-18 同步 0.4.8（52d7bc9）的安装包、源码与校验文件，更新双语发布说明和两个更新清单。

> 2026-12-18 同步 0.4.7（3c7740f）的 Windows x64 合成器与 FX 安装包、两个源码包和更新清单。下载区链接到 Release 的 `SHA256SUMS.txt`。

> 2026-12-17 发布 0.4.6，固定 ef31bc9 的合成器及 FX 安装包摘要，同步源码链接与更新清单。

> **2026-12-16 第七轮：主中转 ghfast.top 域名失效，换 hk.gh-proxy.com**。
> - **起因**：`ghfast.top` 三个公共 DNS（223.5.5.5 / 119.29.29.29 / 8.8.8.8）全部 NXDOMAIN，
>   域名已不可解析；中文界面主下载按钮原先全指向它。
> - **做法**：只改 `facts.json` 的 `download_mirrors` 顺序 —— 主位 `hk.gh-proxy.com`
>   （302 → hk.gh-proxy.org，`-r 0-511` 实测 206 / 512 B），备用位 `ghproxy.net`
>   （本次实测 206 / 512 B）；`ghfast.top` 从列表移除。模板与 `build.py` 未动。
> - 校验：`build.py --check` → 0；生成物里 0 处 `ghfast.top`，中文主链接 = `hk.gh-proxy.com` 前缀 ×4，
>   备用链接 = `ghproxy.net` 前缀 ×4。

# site/ — 产品网站

> **2026-12-16 第六轮：中文界面加备用中转链接**。
> - **起因**：`ghfast.top` 偶尔会整段返回 403（短时连续请求触发限流），中文页面只有这一个
>   前缀的链接可走；`download_mirrors` 里原本排第二的 `hk.gh-proxy.com` 页面根本引不到。
> - **做法**：`build.py` 新增 `SYNTH_URL_ALT` / `FX_URL_ALT` / `SOURCE_URL_ALT` /
>   `VITAL_SOURCE_URL_ALT`（= 第二个前缀 + 原资产 URL；只配一个前缀时退回 GitHub 原地址）；
>   模板只在中文提示行后追加「中转挂了？备用中转：合成器 · FX · 项目源码 · vital 源码」，
>   英文页不动（英文界面本来就直连 GitHub，且有主中转链接）。**只加链接，不写自动 fallback**。
> - 校验：`build.py --check` → 0；生成物中四个备用链接都指向 `hk.gh-proxy.com/https://github.com/...`。

> **2026-12-15 第五轮：下载按界面语言分流（中文走中转，英文直连 GitHub）**。
> - **起因**：国内直连 GitHub 的 Release 资产实测 25 s 收到 0 字节（302 后卡在
>   `objects.githubusercontent.com`），站内页面本身 1.1–1.6 s 正常。0.4.2 之后下载区是纯直链，
>   中文访客实际下不动。
> - **做法**：`facts.json` 新增 `download_mirrors`（前缀列表，页面只用第一个；换挂掉的域名只改这一行）。
>   `build.py` 新增 `SYNTH_URL_CN` / `FX_URL_CN` / `SOURCE_URL_CN` / `VITAL_SOURCE_URL_CN`
>   （= 首个前缀 + 原资产 URL）；模板给两个安装包按钮与两个源码包链接加
>   `data-href-en` / `data-href-zh`，`apply(lang)` 末尾按语言换 `href`。**只换 href，没有任何 JS 跳转**
>   （右键另存 / 复制链接 / 下载器不受影响）；**HTML 里的 href 始终是 GitHub 直链**，JS 关掉也能下。
> - **逃生口**：中文界面默认中转、旁边写明「打不开就用 GitHub 原地址」；英文界面默认 GitHub、
>   写明「In China and it is slow? Try a mirror」。两边互跳，且写明中转是第三方、下完要对 md5 / sha256。
> - **不做地域判断**（`CF-IPCountry` 只看边缘节点，国内流量落港/新会误判）；**不把中转做成主按钮**
>   （等于让第三方替发布背书）。
> - 校验：`download_mirrors` 必须是 `https://host/` 裸前缀（无路径、以 `/` 结尾），否则 `build.py` FAIL。
>   `build.py --check` → 0；无头 Edge 实测 `lang=zh-Hans` 时两个安装包 + 两个源码包 href 全为
>   `ghfast.top` 前缀、逃生口为 GitHub 原地址；切回 `lang=en` 后按钮回 GitHub、逃生口为中转。

> **2026-12-13 第四轮：进 public 档**（当天上午仓库转 public，晚上站点跟着改）。
> - **对外根从 `wip.html` 换成 `index.html`**：`facts.json` 的 `release_state` 改 `public`，
>   `python site/deploy.py --root release` 负责 stage，`robots.txt` 随之从 `Disallow: /`
>   变成 `Allow: /`。三处必须一起改 —— 只改一处会让页面和索引策略互相打脸。
> - **下载区不再是「去群里拿」**：两个 exe 直接链到 GitHub Release 上同名资产。
>   `facts.json` 新增 `release_tag`（必须等于 `v` + `version`，否则 `build.py` FAIL）与
>   `source_assets`（两个源码包的真名）；`build.py` 新增 `SYNTH_URL` / `FX_URL` /
>   `SOURCE_URL` / `VITAL_SOURCE_URL` / `RELEASE_URL` / `RELEASES_URL` / `REPO_NAME`。
>   **仓库为空时 `release_state=public` 直接 FAIL** —— 下载区没有可指向的地方。
> - **新增 `#source` 一节**（07，下载变 08）：仓库里有什么、三行构建命令、VST2 头文件为什么
>   不在仓库里。许可证那一节补一条：每个版本旁边有两个源码包（项目自身 / vital 快照加补丁）。
> - **QQ 群降级成支持渠道**：`macOS` 的构建仍只在群里发，报 bug 也在群里；群号字号从 35 收到 30。
> - **修了一个真 bug**：`build.py` 生成的 `src_li` / `src_zh` 把 `<a href="…">` 直接塞进
>   `data-zh="…"`，内层双引号提前闭合属性，中文只剩「源码在 GitHub 公开：」、链接和后半句全丢。
>   改成 `&quot;`（属性和正文两种写法分开存）。**浏览器上看不出来，是 HTML 层的静默截断。**
> - 判据：`python site/build.py --check` → 0；`--root release` 后 `_dist.zip` 1,216,687 B / 24 文件；
>   `i18n_test.js` 两页 ALL CHECKS PASSED（探针已改成 `#download h2` = 下载、新增 `#source h2`、
>   `mustContain` 加 `releases/download/`）。

> **2026-11-23 第三轮**（站点停在 10-24 09:02，main 上已过去 1021 笔提交）：
> - **`MATCH` 全站清掉，换成 `TRANSCRIBE`**。MATCH 10-24 晚就下架了（回退点 tag
>   `match-final-20261024`），同一页改成采样转 MIDI：拖 wav → 框选区 → 音符进钢琴卷帘当前两小节，
>   Basic Pitch ONNX（226 KB，复音，2s 窗口 CPU 约 13ms）。改的是 `#pages` 的 09 卡、`#inside`
>   的"十页"列举与 MATCH 条目、`wip` 的状态表与 what 段。
> - **新增第二个产品 `#fx` 一节**（11-22 落地）：同一份源码的纯效果器，四页
>   FX / MODULES / MATRIX / PRESETS，自己的安装器与 Add/Remove 条目，`Modules\` 与 `mascots\`
>   仍在程序旁、不需要 `models\` 与 ONNX runtime。导航加 `FX`。
> - **出厂内容写进 `#inside`**：四个出厂模块（color_machine / duck_shape / glitch_crush /
>   lofi_tape）、两个角色（Bobo / Pip，首次运行复制到 `Documents\ErraSynth\Mascots`，一个
>   `mascot.json` 加逐帧 png）。这两个是"用文件扩展这台乐器"的具体证据，比"支持 wasm"有说服力。
> - **两个安装器各自一行**：`build.py` 新增 `FX_INSTALLER_*`（`ErraSynth_FX_Setup_v*` 单独匹配），
>   缺 FX 包直接 `FAIL` —— 页面不能只报合成器的数字去讲一个装不上的产品。
> - **macOS 措辞升级**：从"仓库里的一键脚本构建"改成"**已在真机上编出来跑过**"（Standalone /
>   VST3 / AU，包在群里）。erra 2026-11-23 确认过真机编译。签名仍未做，Gatekeeper 那段保留。
> - **截图重抓五张**，并裁掉 FX 独立版顶部的"输入已静音"黄条。方法见「2026-11-23 这一轮怎么抓的」。
> - **修了 `ERRA_SYNTH_TAB` 的错位**（`Source/PluginEditor.cpp`）：`PRESETS` 还指向 index 8
>   （那是 TRANSCRIBE），`TRANSCRIBE` 根本不在表里。**下一次构建才生效**，届时才能直接抓 TRANSCRIBE 页。

> **2026-10-23 第二轮**（erra 定：**不强调"重画了 UI"，要凸显功能**；改走 QQ 群内测）：
> - **主张从"UI 是我们自己画的"改成"它能做什么"**。`#pages` 标题由
>   「十个页面，都是自己画的」→「十页，各管一摊功能」，导语里那句"不是 vital 的界面 /
>   没有控件硬编码"删掉了；`#inside` 的「自己的编辑器 —— 不是 vital 的 UI」改成
>   「十页都在标签栏里」。**重绘 UI 是许可证与工程上的事实，不是卖点**，卖点是那些功能。
> - **分发改成 QQ 群内测**（群号 `1098376974`，存在 `facts.json` 的 `beta.group`）。
>   两页都长出 `.qq` 区块：大号等宽群号 + `复制群号` 按钮（剪贴板不可用时退化为选中数字）。
>   **`wip.html` 从"研制中、没有下载"改成"内测中"**：hero CTA 直接是「加入内测 · QQ 群 …」，
>   新增 `#beta` 一节（群号 + 该反馈什么 + 未签名警告）。
> - **平台从"只有 Windows"改成 Windows + macOS**。`facts.json` 拆出
>   `formats_macos`（Standalone / VST3 / AU），`build.py` **挡住 macOS 出现 VST2**
>   —— README 说过 Apple 端不出 VST2，也借此把 Steinberg 头文件挡在包外。
>   ⚠️ **macOS 的措辞是"仓库里的一键脚本构建"，不是"群里发 mac 包"** —— 见「待补」第 1 条。
> - **`shot-rec.png` 换掉了**：原来是 10-09 的七页签旧 UI，和"十页"直接打架；现在是与
>   OSC/FX/AI 同一台构建、同一皮肤的 REC 页抓图。
> - **`og:image` 仍然没有**，favicon 那一档已经够了。

> **2026-10-23 第一轮**（产品 10-22 换了手绘猫头图标之后）：
> - **品牌标记换成产品自己的猫头 PNG**（`assets/logo.png`，从
>   `resources/branding/ErraSynth_alpha.png` 裁到墨迹边缘）。页头**不再有自绘 SVG 波形** ——
>   之前那个是"照着图标描"的第二版 logo，现在直接用安装器用的那份文件。
> - **`#pages` 新节**：十个页签（AI / OSC / SAMPLE / FX / MODULES / MATRIX / ROLL / REC /
>   MATCH / PRESETS），5 + 5 网格。
> - **控制数 850/872 → 852/874**（10-20 的 `mpe_bend_range`）。`facts.json` 新增
>   `extra_controls: 2`，因为 786 + 64 已经解释不了 852 —— 见下文「数字纪律」。
> - **色槽 58 → 59**（`SkinDesigner.h:130` 与 UI 上的 `ALL 59` 是硬证；`docs/SKIN_FORMAT.md`
>   里还写着 58，属过时文档）。
> - **截图全部重抓**：`tools/shoot_tabs.py`，`C:/osb` 的 10-22 构建，NeuLight 皮肤。
> - **修了一个真溢出的 bug**：`.grid2` 的 `minmax(300px,1fr)` 在 320px 屏上溢出 8px，
>   改成 `minmax(min(300px,100%),1fr)`。
> - **375px 验收判据终于实测通过**（做法见「响应式实测」）。

ErraSynth 的**两个**页面，由同一次构建产出：

| 产物 | 什么时候用 |
|---|---|
| `index.html` | **现在对外挂这一页**（2026-12-13 起）。姿态是「免费开源，能下载」：下载区给两个 exe 的 Release 直链 + 体积 + SHA-256，另有一节源码与构建 |
| `wip.html` | **回退用**。姿态是「内测中」：群号是 CTA、状态表列清哪些已能跑、哪些没开始；**不写安装包名或摘要**（`i18n_test.js` 的 `mustNotContain` 守着） |

公开下载提供 Windows 10 / 11 x64 的合成器与 FX 安装包。两者均未签名。下载区的首次试听指引和 SHA-256 位于 #inside。两个源码包与 SHA256SUMS.txt 由同一 GitHub Release 提供。

发布时更新 facts.json 的 version、release_tag、source_assets 和 installer_override。分别按文件名填写 synth.sha256 与 fx.sha256（64 位小写十六进制）。从仓库根目录运行以下命令，DIR 指向含两份安装包与 SHA256SUMS.txt 的目录。

    python -B -X utf8 site/build.py --check --verify-downloads DIR
    python -B -X utf8 site/build.py
    python -B -X utf8 -m unittest discover -s site -p "test_*.py"

校验会对照两份实包的字节数、显示大小、SHA-256 和发布清单中的同名条目。固定信息与版本不匹配时，构建脚本会从 releases/ 读取对应的本地安装包。

`wip.html` 仍然保留，是为了「退回内测」时不用重写一页 —— 它上面没有任何安装器字段，
`python site/deploy.py --root beta` 一条命令就能切回去。

**两页共用一套皮肤、一套数字：**

- 皮肤逐条读 `resources/skins/NeuLight.erratheme`（安装器会把它放进
  `Documents/ErraSynth/Skins/`），截图是同皮肤真机抓图 —— 页面上没有一处"深色截图坐在
  浅色页面上"的割裂。
- 数字由 `build.py` 注入**同一份 `vals`** —— 所以两页不可能在某个数字上打架。

**为什么 `wip.html` 不是落地页改几个字：** 落地页的说服力来自包名 / 体积 / md5 这三个数字。
内测阶段没有对外托管，这三个数字对访客没有对应物 —— 所以 `wip.html` 换的不是文案，
是**主张**：从"这就是你要下载的东西"换成"这是正在做的东西、到哪一步了、去哪拿"。
它上面唯一的数字是 852 / 874 / 22 这类**能自证的引擎事实**、群号、版本号与 commit ——
全部由 `build.py` 交叉核对。

原来的深色稿**没有删，只是不再构建**：`_dark.template.html`（`_` 前缀 = 保留但不发布，
见 `build.py`）。

## 版式决策：为什么首屏是「AI 能驱动」而不是「读 Serum 预设」

首屏领衔的是 **外部可驱动**（本项目的独有能力、零合同层风险），Serum 导入降为
`#inside` 功能清单里的一行 + 下载页的 Xfer 非关联声明。

理由：Serum 导入是**互操作性特性**，把它摆到公网第一屏等于把 Xfer 的合同层风险
放在最显眼的位置。AI 驱动这一条没有这个问题，而且它是别的免费合成器都没有的。

**产品侧后来把这件事确认了**：自研 UI 的页签顺序现在是 **AI 在最左**（`ErraSynthEditor.cpp:3400`
先 `addTab("AI", …)`，抓图里也一样）。首屏领衔 AI 不只是个说法，是产品的实际操作顺序。

（完整权衡见 `/` 工作区的 `ErraSynth_网站搭建草案_20261008.md` §3。）

## 版式系统（2026-12-09 重做）

两页共用一套零件，改哪一页都要跟着改另一页：

| 零件 | 位置 | 作用 |
|---|---|---|
| `.wrap` 1160px | 两页 | 画廊要放两张 540px 截图，首屏要能并排放文字与读数 |
| `.kick` | 每节开头 | `01` + 一个词 + 一条 1px 横线填满剩余宽度；手绘蓝笔线缩成 23×4 挂在编号下面（原来每个 h2 下面都画一条，六条重复就成了套路） |
| `.band` | 首屏截图 | 截图离开文字列，铺在 `--well` 的横向条带上，上下各一条 hairline；长单列页面靠这一刀才有横向关节 |
| `.readout` / `.ro` | 首屏右列 | 数值 mono、标签在右、行间 hairline，下沉阴影；是编辑器里读参数的形状，不是四块营销方格 |
| `.dark` | `#control` | 深色区一次，所有 token 在 section 上重映射（`--ink/--surface/--well/--edge/--sh-card`），内部元素不需要单独覆写 |
| `.pg.wide` | 十页画廊 | TRANSCRIBE 与 PRESETS 通栏，一张图在左、一张图在右；其余八张仍是两列 |
| `--sh-card` / `--sh-shot` | 两页 | 大面积的卡片不用 7px 双层阴影（会糊成雾），换成 1px 顶部亮边 + 一张贴地短影 + 一张长软影 |

**标题断行不交给浏览器**：中文在 `text-wrap:balance` 下会从词中间断（实测「合成器」被拆成
「合成／器」），所以 `h1` 用 `data-zh` 里显式 `<br>` 控制，英文同。

字数与判据不变（见下面的「数字纪律」）。

## 怎么构建

```bash
python site/build.py            # 渲染 site/ 下所有 *.template.html
python site/build.py --check    # 只校验不落盘
```

- 渲染范围 = `*.template.html` **且不以 `_` 开头**。`_` 前缀是"保留但不发布"的约定。
- `build.py` 只用标准库；生成图片时才需要一个带 PIL 的解释器，
  路径是 `<你的 WorkBuddy 安装目录>/binaries/python/envs/default/Scripts/python.exe`。

## 文件

| 文件 | 是什么 |
|---|---|
| `wip.template.html` | **改这个**（发布前那一页）。英文为原文，中文挂在 `data-zh` 上 |
| `wip.html` | **生成物，不要手改** —— 每次构建覆盖 |
| `index.template.html` | **改这个**（发布后那一页）。同上 |
| `index.html` | **生成物，不要手改** —— 每次构建覆盖 |
| `_dark.template.html` | 上一版的深色平皮肤稿，**保留但不构建** |
| `og.template.html` | 分享卡（1200×630）。**不给人看，是截成 `assets/og.png` 用的** |
| `facts.json` | 站点上出现的每个数字。语义层（哪些数是什么口径）写在这 |
| `build.py` | 渲染 + 校验。**加一个不带 `_` 前缀的模板就会被自动构建，不用改脚本** |
| `deploy.py` | 把 `site/` 整理成可上传的 `_dist/`（选根页、只带被引用的图、写 `_headers`）。见 `DEPLOY.md` |
| `DEPLOY.md` | 怎么发出去：托管 / 域名 / 备案 / 成本 / 分享卡 |
| `assets/shot-*.png` | 被页面引用的真机截图（`shot-osc` / `shot-ai` / `shot-fx` / `shot-presets` / `shot-fx-product`） |
| `assets/pages/*.webp` | 十页各一张，960×641（原 1196×831，裁掉 OS 标题栏）。由 `_shots/shots_all.py` 抓、下面「十页画廊」一节有流程 |
| `assets/logo.png` | 页头 / 页脚的猫头，从 `ErraSynth_alpha.png` 裁到墨迹（977×518，1.89:1） |
| `assets/icon.png` | 方形 favicon 512×512，与 `resources/branding/ErraSynth.png` 同源 |
| `assets/icon-16/32/48.png`、`apple-touch-icon.png`、`favicon.ico` | favicon 全家桶，**全部由 `make_icons.py` 生成**，别手改。见下面「图标」一节 |
| `assets/og.png` | 分享卡 1200×630，由 `og.template.html` 截图而来（微信/QQ 抓链接时显示） |
| `assets/editor-osc.png`、`editor-sample.png` | ⚠️ **对线上两页已无引用** —— 10-07 那版 UI 的深色抓图（没有 ROLL/MATCH/PRESETS）。只有 `_dark.template.html` 还在用，可以删，git 里有历史 |
| `assets/shot-osc-flat.png` | ⚠️ **孤儿** —— 给旧版双皮肤 A/B 对照用的，10-23 改版后没有页面引用 |
| `assets/icon-48.png` | 现在页面也引用了（`sizes="48x48"`），不再是孤儿 |

## 图标：`make_icons.py`

```bash
python site/make_icons.py            # 重生成 16/32/48/180 + favicon.ico
python site/make_icons.py --check    # 只量不写，比例被压扁就 exit 1
```

母版是 `resources/branding/ErraSynth_alpha.png`（1024²，画本身 953×494 = **1.93:1**）。

⚠️ **踩过的坑：把 1.93:1 的画 `resize((n, n))` 塞进正方形**，脸会被横向压成 0.73:1，
在标签栏里像被踩过一样。10-24 前的 16/32/48/180 全是这么来的（`--check` 当时会报
`SQUASHED`）。现在的做法：

| 尺寸 | 做法 | 为什么 |
|---|---|---|
| 512 `icon.png` | 保持原样（整幅 + 胡须 + 波形） | 已经是正确比例，也是品牌全貌 |
| 48 / 32 | 裁到**头部**（含耳尖），左右各留 8% 让胡须自然收尾，再按比例缩 | 直接缩整幅时头只有 18px，糊 |
| 180 `apple-touch` | 同上，压白底 | iOS 上透明底可能被渲染成黑色 |
| 16 | **手绘在 16×16 像素网格上**（`PIXEL_16`） | 1024 的细线缩到 16px 必糊，试过 LANCZOS / bicubic / MaxFilter 6·10·14 / 硬阈值，全丢轮廓 |
| `favicon.ico` | 16/32/48/64/128/256 六档**各用各的图**手写 ICO 容器 | PIL 自带 ICO 写入器只接受一张图再重采样，会把 16px 的像素猫换成 256 的糊版 |

头部框的算法也有坑：先按「列里有脸部那种高度」定左右墙，再在**这些列之内**取所有有墨迹的行。
反过来先按「行要够宽」定上下，会把耳尖切平（耳尖那两行只有两小段线，不算"宽"）。

## `wip.html` — 内测页（现在该对外挂这一页）

| 顺序 | 小节 | 讲什么 |
|---|---|---|
| — | Hero | 「ErraSynth is in closed beta.」+「内测中」chip + 主 CTA **「加入内测 · QQ 群 1098376974」** + OSC 真机图 |
| 1 | `#beta` | **主角**：大号群号 + `复制群号` + 「回来告诉我们这些就够了」（装不上 / 宿主扫不到 / preset 不对 / AI 端点报错 / macOS Gatekeeper）+ 未签名警告 |
| 2 | `#status` | 状态表 **12 行** —— 引擎 / 十页 / AI / REC / 皮肤 / 用户模块 / preset 导入 = 已能跑；Windows = 内测可装；macOS = 一键脚本；代码签名、Linux = 还没有；**公开发布 = 尚未开始** |
| 3 | `#what` | 三个功能卡（用代码驱动 / 做音色的那套东西 / 把声音搬来搬去）+ AI 页与 REC 页真机图 |
| 4 | `#licence` | 发布后是 GPLv3 自由软件；Windows + macOS，都不签名 |
| 5 | `#next` | 内测跑一阵 → 稳定后公开发布（安装包与源码一起出现在正式下载页） |
| — | footer | 与落地页同一份合规声明 |

**这一页刻意没有的东西**：安装包名、体积、md5，发布日期，邮件订阅。
包名与校验值只在**旁边有个能取到的文件**时才有意义，而文件在群里 —— 所以这一页只给群号。
`i18n_test.js` 里有一条断言守着这点（`mustNotContain: ["ErraSynth_Setup", "md5 "]`）：
**它一旦失败，就说明这一页已经漂移成一页贴着 beta 标签的发布页了。**

> ⚠️ 那条断言是**按字面 grep 整个 HTML 文件**的，所以模板里的注释也不能出现这两个词 ——
> 这轮就因此挂过一次（注释里写了 "md5"）。注释里请写 "checksum"。

状态表的三档状态**只用** ink 层级与阴影深度区分（`.pill.on` / `.pill.mid` / `.pill.off`），
不引入新颜色 —— "别在这里发明颜色"这条纪律对状态色同样成立：

| 类 | 视觉 | 实测对比度 |
|---|---|---|
| `.pill.on` | 蓝字（`--accent-ink`）+ 凸起 | **5.07:1** |
| `.pill.mid` | 次级字（`--ink-2`）+ 凹陷 | **4.89:1** |
| `.pill.off` | 三级字（`--ink-3`）+ hairline 描边 | **4.50:1** |

（hero 那个 chip 上的小圆点用皮肤原色 `--accent` #4c8df6，在 surface 上是 2.75:1 ——
它是**装饰**，旁边那行 `CLOSED BETA` 文字才表意；与落地页 `ul.ticks` 的方块是同一处理。）

## `index.html` — 发布后的落地页

| 顺序 | 小节 | 讲什么 |
|---|---|---|
| — | Hero | 「A synthesizer an AI agent can play.」+ **Join the beta · QQ …** / Control interface + OSC 真机图 |
| 1 | `#pages` | 十页一人一块：`十页，各管一摊功能`（按功能讲，不讲"这 UI 是我们画的"） |
| 2 | `#control` | **主角**：Drive it from code —— AI 页真机图 + 产品自己的那句「read and change any parameter」 + 真实 `--help` + CLI/MCP 两个客户端 + 为什么用 socket |
| 3 | `#inside` | 引擎内部 + 周边（十页 / ROLL / MATCH / REC / 59 色槽皮肤 / 缩放 / 852 控制项 / preset 导入）；FX 真机图；皮肤那节讲 59 槽怎么开给 AI（`skin_list` / `skin_set` / `skin_save` / `skin_load`） |
| 4 | `#licence` | 为什么必须是 GPLv3（继承自 vital），源码在哪 |
| 5 | `#download` | **内测块**：群号 + 复制 + Windows 包名/体积/md5（供群文件核对）+ Windows/macOS 两行格式 + 平台 + 控制项 + SmartScreen 与 Gatekeeper 两条提示 + Xfer 声明 |
| — | footer | 双份声明：Xfer 非关联 + vital/JUCE 署名 |

### `#pages` 那十块怎么来的

十个页面不靠截图讲，靠**一页一句说清它是干什么的**：AI / OSC / SAMPLE / FX / MODULES /
MATRIX / ROLL / REC / MATCH / PRESETS，编号 01–10 与产品里 tab 的顺序一致。
`MODULES` 那块里的槽位数走 `{{MODULE_SLOTS}}` 占位，不手写 —— 引擎加槽它自己会变。

`AI` 那块是 `.pg.pick`（唯一的强调卡），因为整站的主论点就是"AI 能驱动"。

> **10-23 第二轮改了这节的姿态。** 标题原来是「十个页面，都是自己画的」，导语是
> "不是 vital 的界面 / 没有控件是硬编码的" —— 那是**讲我们怎么实现的**，访客关心的是
> **它能干什么**。现在标题是「十页，各管一摊功能」，导语换成"每一页都是一件能用的功能"，
> 卡片文案原样保留（本来就是功能向的）。`#inside` 里那句「自己的编辑器 —— 不是 vital 的 UI」
> 同样改成「十页都在标签栏里」。
>
> 重绘 UI 这件事没有消失，只是回到了它该在的位置：`#licence` 讲 GPLv3 时提"界面和引擎归
> 我们改，也归你改"。**那是许可证事实，不是卖点。**
>
> 更早还撤过**双皮肤 A/B 对照**（`flat_v5.png` vs `neu11_osc.png`，同页同 preset 只差皮肤），
> 因为首屏已经讲了 59 色槽，正文放两张几乎一样的图只拖慢阅读。`shot-osc-flat.png` 因此成孤儿。

## 中英文切换

**一份文件、两种语言**：英文是文档原文，中文放在同一元素的 `data-zh` 上。

| 用途 | 属性 |
|---|---|
| 正文 / 任意元素 | `data-zh="…"` |
| `<img>` 的 alt | `data-zh-alt="…"` |
| `<meta name="description">` | `data-zh-content="…"` |
| `<title>` | `<html>` 上的 `data-title-zh="…"` |

页面底部一段内联脚本（约 40 行、无依赖）：加载时把英文原文**捕获进 `data-en`**，
之后切换只是 `innerHTML` 互换，所以切回英文是**逐字节还原**（含 `<b>`/`<code>` 等内联标记）。
选择写进 `localStorage['errasynth.lang']`；首次访问按 `navigator.language` 猜（`zh*` → 中文，否则英文）。
`<html lang>` 跟着在 `en` / `zh-Hans` 之间切。

**为什么不做成两份 HTML**：数字只由 `build.py` 注入一次，两种语言就**不可能**在某个数字上打架。
做成两份页面，就要么复制一遍模板、要么让构建输出两份产物，两者都会让"数字纪律"多一个失守点。

**故意不翻译的东西**（它们没有 `data-zh`）：`errasynth.py --help` 那段、文件名、
commit/md5、`NOTICE.md` 这样的路径 —— 那是工具输出和标识符，翻掉反而不对。

**验收**（真 DOM，不是看静态 HTML）：

```bash
cd <你的 WorkBuddy 安装目录>/binaries/node/workspace
NODE_PATH=$PWD/node_modules <node>  <scratch>/i18n_test.js  <repo>/site
```

脚本用 jsdom **逐页**载入、执行页面自己的脚本、点两个按钮，分两类断言：

- **通用**（每页都查）：初始为英文 → 点「中文」后 `html[lang]`/`<h1>`/`<title>`/meta 都换、
  **全部双语挂点逐个等于自己的 `data-zh`**、每个 `<img>` 的 alt 等于自己的 `data-zh-alt`、
  `aria-pressed` 跟随、选择落进 localStorage → 点「EN」后**逐字节还原**（挂点、alt、title、meta）。
- **每页探针**（防止"切页就静默失效"）：落地页查 `#control`/`#inside`/`#licence`/`#download`
  与那句产品引用；WIP 页查 `#status`/`#what`/`#next`、状态表第 1 行与第 11 行的 `<th>`、
  以及**两条反向断言** —— 页面上**不得**出现 `ErraSynth_Setup` 或 `md5 `。

**2026-10-23 实测：两页共 65 项全过**（`index` 31 项 / 93 挂点 / 3 alt；`wip` 34 项 / 61 挂点 / 3 alt）。

## 数字纪律（这个站最重要的一条）

`build.py` 做两件事，缺一不可：

1. **现算**：未固定版本时，安装器名/版本/commit/体积/SHA-256 取自 `releases/` 里**最新的非 `_dirty`** 那个 exe。
   **不手打**。
2. **交叉核对**：把 `facts.json` 里的控制数与 `scripts/_acceptance.py` 里实际生效的
   `WANT_CONTROLS` / `WANT_ENGINE_PARAMS` / `EXPECTED_FXP_CHECKS` 比对，
   并验证 `engine_base + module_slots + extra_controls == runtime`。**对不上就构建失败。**

3. **形状检查**（10-23 加）：`beta.group` 必须是 **5–12 位纯数字**，`formats_macos`
   **不许出现 VST2**。这两条不是洁癖：
   - 群号是访客要**手打进 QQ** 的东西，多一个字符就是一次无声的失败，而且我们这边
     任何测试都看不出来；
   - macOS 不出 VST2（上游 `README.md` 写明，也借此把 Steinberg 的头文件挡在包外），
     页面上写 VST2 就是在承诺一个构建里不存在的东西。

> **2026-10-23 加 `extra_controls` 的理由。** 这个月引擎加了两个"自己建控制"的功能
> （更早的 `eq_mix`、10-20 的 `mpe_bend_range`），852 − 786 − 64 = 2 解释不了。有两种改法：
> 把 786 改成 788，或者单开一项。选了后者 —— 因为把零散控制折进 base，会让
> 「引擎自己突然多了一堆参数」和「多了一个功能自己的控制」看起来一模一样，
> 而这两件事在排查时含义完全不同。页面上也照实写成
> `786 engine + 64 module slots + 2 standalone`。

⚠️ **锚点是"产物"，不是 HEAD。** 这条踩过一次：原先锚 HEAD，`e9eff42` 一提交就让下载区块
全空（HEAD 没有对应安装包）。下载页该描述的是**访客能下到什么**，所以锚 `releases/` 里最新的包。
HEAD 与包不一致时打提示、不报错；产物缺失时**直接构建失败**，不静默留白。

为什么非这样不可：`README.md` 上那句 `772 host parameters` 就是数字漂移的产物 ——
它既不是 786 也不是 850，而且没有任何东西发现它错了。改成构建期断言之后，
漂移会变成一次 FAIL 而不是首页上一句错话。

**口径**：786 / 808 是「引擎本体」基数，加 64 个模块参数槽、再加 2 个零散控制
（`eq_mix`、`mpe_bend_range`）才是运行期真值（**852 / 874**）。页面上给用户看的是运行期的数，
并在下面用小字写明三项构成 —— 只写「786 + 64」会得到 850，和页面上方的 852 自相矛盾。

## 配色

**真源是产品自己的皮肤文件** `resources/skins/NeuLight.erratheme`，不是对产品的目测近似：

| 变量 | 值 | 源 |
|---|---|---|
| `--bg` | `#e0e6ef` | `palette.background` |
| `--surface` | `#e8ecf4` | `palette.widgetBg` |
| `--well` | `#dce2ec` | `palette.textBg` |
| `--ink` | `#384253` | `palette.headingText` |
| `--ink-2` | `#556072` | `palette.bodyText` |
| `--accent` | `#4c8df6` | `accents.osc[0]` —— **只用于图形**（标记、方块、竖线） |
| `--accent-2` | `#6fa8ff` | `accents.osc[1]` —— 只用于图形 |
| `--rad` / `--sh-*` | `11px` / `7px` 偏移 | `style.radius` / `style.shadow` / `light` / `dark` |

两处**不能照抄**，都是对比度问题而非审美问题（实测值）：

| 皮肤里的值 | 在本页底色上的对比度 | 改成 | 改后 |
|---|---|---|---|
| `accents.osc` = `#4c8df6` | **2.60:1** —— 当色块可以，当文字读不了 | `--accent-ink:#2b5fc0`（同色相压深） | **4.78:1** |
| `editor.offText` = `#939dae` | **2.18:1** | `--ink-3:#5d6879` | **4.50:1**（在 `--surface` 上 4.77:1） |

主按钮是 `#2b5fc0` 底 + 白字 = **6.00:1**。

**别在这里发明颜色** —— 页面上摆着同一皮肤的产品截图，配色对不上就会像两个产品。

## 素材怎么再生成

**当前这四张产品图**用 `tools/shoot_tabs.py`（一页一个进程、不抢焦点；理由是页签是个 Button，
posted mouse message 驱不动它，所以靠 `ERRA_SYNTH_TAB` 按名字开页）：

```bash
cd <somewhere-writable>
python <repo>/tools/shoot_tabs.py OSC FX AI REC   # -> tab_OSC.png / tab_FX.png / tab_AI.png / tab_REC.png
```

它默认打 `C:\osb\ErraSynth_artefacts\Release\Standalone\ErraSynth.exe`，
产出 1593×1094。2026-10-23 这轮就是这么来的（10-22 22:44 的构建，NeuLight 皮肤；
REC 那张是同一天 20:09 补抓的）。

| 站点素材 | 取自 | 备注 |
|---|---|---|
| `shot-osc.webp` | `scripts/shoot-hero.py` | 首屏。预设 `Default`，SIZE 150%，盖成 2164×1437（见下面「2026-12-13 这一轮」） |
| `shot-fx.png` | `tab_FX.png` | 十块踏板 + DIST 展开详情；chorus/delay/dist/eq/flanger/phaser 六块**在抓图前用控制口打开**，否则整板都是 BYPASS |
| `shot-ai.png` | `tab_AI.png` | AI 页；**密钥字段全星号遮掩，已逐字放大核过**。⚠️ 端点名可见（`api.deepseek.com`），等于公开说用什么供应商 |
| `shot-presets.png` | `tab_PRESETS.png` | PRESETS 页：3,775 / 4,401 条，带 ErraSynth / Vital / Serum / Serum 2 分库标签。**替代了原来的 REC 图**（REC 抓出来只有一条静音剪辑，看着像没做完） |
| `shot-fx-product.webp` | `scripts/shoot-hero.py --exe fx` | FX 独立版（`ErraSynthFX_artefacts` 那个 exe），SIZE 150%，盖成 2164×1276。**十块踏板全部打开**、预设框存成 `Default`（否则是个空框）。顶部黄条「Audio input is muted to avoid feedback loop」**按颜色找出行数后裁掉** —— 那是独立版没有输入设备时的运行时提示，不是产品界面 |

⚠️ **FX 独立版窗口比内容矮**：75% 缩放下窗口 1196×790，dock 最下面一行旋钮标签被窗口边
切掉（100% 下同样比例）。截图里能看出来，属产品侧的版面问题，未在站点侧修图掩盖。

⚠️ **空的页面要靠控制口先填内容**，否则拍出来像没做完：ROLL 没音符、MATRIX 写
"nothing routed yet"、TRANSCRIBE 只有一个 drop 区。2026-11-23 已用 `pattern_set` /
`mod connect` / `page {"file":...}` 填好，见下面「十页画廊」。

### 2026-12-13：首屏两张换成 2x（`scripts/shoot-hero.py`）

**症状与账**：容器 `.wrap` 1160 − padding 64 − frame 14 = **图位 1082 CSS px**。DPR 2 要 2164，
DPR 1.5（本机 150% 缩放）要 1623。旧图是 75% 档抓的 **1196×798**，两个都不够 —— 浏览器只能
放大，字就发虚。这不是「图存小了」，是**抓的时候就只有那么多像素**。

**为什么不用更小的窗口凑**：编辑器是矢量的，`ErraSynthEditor::resized()` 按
`min(getWidth()/kWidth, getHeight()/kHeight)` 反推 `uiScale` 再重绘整棵树，所以**把窗口拉大 =
密度更高**，不是拉伸。150% 一档拿到 2385×1584，缩到 2164 是**降采样**（0.91），怎么都清晰。

**做法**（`scripts/shoot-hero.py`，跟着仓库走）：

```bash
python scripts/shoot-hero.py raw-osc.png --exe synth --tab OSC --ui 1.5 \
    --preset resources/presets/Default.errasynth \
    --set filter_1_on=1 --set filter_1_cutoff=72 --set filter_1_resonance=0.35
python scripts/shoot-hero.py raw-fx.png --exe fx --tab FX --ui 1.5 \
    --set chorus_on=1 --set compressor_on=1 --set delay_on=1 --set distortion_on=1 \
    --set eq_on=1 --set filter_fx_on=1 --set flanger_on=1 --set phaser_on=1 \
    --set reverb_on=1 --set frequency_shifter_on=1 --name Default
# 再缩到 2164 宽、写 q92 的 webp（上面 docstring 里有一行式命令）
```

四条**这轮实测**的坑：

* **Python 不声明 DPI 感知，所有矩形都被除以缩放比**。第一次「放大 1.5 倍」实际只给了 1.13，
  `GetClientRect` 报的 797×554 是虚拟值。脚本开头先 `SetProcessDpiAwarenessContext(-4)`。
* **窗口按编辑器长宽比约束**，请求 2385×1657 会回 2446×1657（保高度、改宽度）。所以高度不能按
  `kHeight×scale` 死算 —— 从一次实测反推 `kHeight`（本版 704），再开方步逼近；循环里差 2px
  以内就停。
* **`PrintWindow` 拍屏幕外也对**。窗口 3180×2143 比 2560×1600 的屏还大，200% 档一样拍全，
  只是没必要（3180 缩到 2164 是 0.68，比 0.91 多一次重采样，肉眼看不出差别）。
* **顶部那条 22 逻辑像素的 JUCE 标题栏在 client 里**，不在非客户区 —— 裁 client 裁不掉它，
  要按 22×缩放 单独去顶。FX 那条黄警告按颜色找行（≥60% 像素同色），本版在 8–51 行。

**像素与体积**：2164×1437 / 2164×1276，q92 webp 分别 172 KB / 161 KB —— 比旧的 207 KB /
174 KB **更小**，是分辨率的四倍。HTML 上写了 `width`/`height`，免得图到之前先跳一下。

### 2026-11-23 这一轮怎么抓的

`tools/shoot_tabs.py` 只做「设 `ERRA_SYNTH_TAB` → 起进程 → 拍」，这一轮另写了一个
仓库外的 `shots_custom.py` 补三件事：

1. **临时把 `%APPDATA%\ErraSynth\settings.json` 的 `uiScale` 设成 1.0**，跑完拷回原文件 ——
   用户的缩放设置不该被截图脚本留下痕迹。⚠️ **2026-12-09 起这条不再给 100% 的图**：新菜单栏
   多一行，100% 的 1593×1024 超出屏幕可用高度，程序自己降到 75%，实际拿到 1196×831。要更大
   只能改显示器分辨率，不要改脚本里的死坐标。
2. **通过控制口把预设换成 `Cat Meow`**（`Client.import_preset`）。否则标题栏会留着上一次测试
   留下的 `_rt_save`，放在首页上像没收拾。
3. **打开六块踏板**（`chorus_on` / `delay_on` / `distortion_on` / `eq_on` / `flanger_on` /
   `phaser_on`）。出厂预设默认全 BYPASS，整板空框拍出来什么都看不见。

**★ 句柄坑**：JUCE 在应用 `uiScale` 时会重建 peer，**第一把 HWND 之后永远 `visible=0`** ——
`findWindow` 在 2 秒时就能返回一个句柄，然后 `waitForWindow` 等 20 秒报
`no window frame ... (visible=0 iconic=0)`，看起来像桌面被锁，其实是拿错了句柄。
做法：每秒**重新枚举**，直到某个句柄 `IsWindowVisible` 且 `windowRect` 非零再拍。
要用它们得先准备好素材（预设里带 pattern / 一个测试 wav）。

⚠️ 抓图工具**要求桌面处于解锁可见状态** —— 锁屏/切走时 DWM 不给窗口帧，会失败并报
`no window frame after 20s (visible=0 iconic=0)`。动手前先确认没有别的东西正在用这个 exe
（工具会按路径 kill，不是 `taskkill /IM`）。**这条不是理论**：这轮第一次抓 REC 就是这个错，
同一分钟内重跑一次就成功了 —— 所以失败先重试一次，别急着改代码。

### 十页画廊（2026-11-23 建，2026-12-09 重拍）

首页「标签栏里的十个页面」是两列图卡，每页一张 960×641 的 webp，十张共 297 KB。

抓法（`_shots/shots_all.py` + `_shots/shots_extra.py`，都在仓库外）：

| 页 | 抓到「有内容」靠什么 |
|---|---|
| ROLL | `pattern_set(notes=[...], length=48)`。**1 小节约 335px**，视口正好放三小节；四小节起就进滚动区，拍出来只是把音乐挪出右边缘 |
| MATRIX | `mod connect` 四条。`destinations` 返回 `{mono, poly}` 两个数组，不是一个扁平列表 |
| TRANSCRIBE | `{"cmd":"page","name":"TRANSCRIBE","file":"<wav>"}` —— 环境变量只翻页，文件必须交给页面控件 |
| SAMPLE / PRESETS / FX / AI / OSC | 预设 `Cat Meow` 自带的就有；FX 另开六块踏板 |

三条实测的坑：

* **启动卡必须先在 `settings.json` 里关掉**（`startupCard=false`，抓完再打开）。它每进程出现
  一次、盖住整个 body，而注入点击到不了这个编辑器（`ControlServer_Page.cpp` 顶部注释），
  所以点不到「继续」。
* **窗口现在是 1196×831，不是 100% 档**。新菜单栏多一行，100% 的 1593×1024 超出可用高度，
  程序自己降到 75%。按像素写死坐标的旧脚本会算错。
* **FX 独立版顶部有一条黄色「Audio input is muted」横幅**，导出时按颜色扫出来拼掉，否则
  卡片第一眼就是那条警告。
* REC 和 MODULES 仍然只能拍空状态：REC 点不到「3 s」按钮（波形是一条平线，但 clip 名和
  裁剪手柄在），MODULES 显示 "No user modules loaded"（模块目录有两个，只有 exe 旁边那个
  有 .wasm 时才会列出来）。

导出：裁掉顶部 33px 的 OS 标题栏，缩到 960 宽，`WEBP quality=82 method=6`。**别用 PNG**：
同一张 960 宽 PNG 是 120–180 KB，十张就 1.5 MB。

**页头那个标记是产品自己的 PNG，不是描出来的 SVG。**
`resources/branding/ErraSynth_alpha.png` 是 10-22 换上的**手绘猫头**（1 MiB 原稿
`ErraSynth_source.png` 的透明版），裁到墨迹 bbox 得 977×518（1.89:1），
`assets/logo.png` 是它的 256 宽版本；`assets/icon*.png` 是补成方形后的 favicon。

> 上一版是**页头自己照图标描了个单波 SVG**，再上一版是自己画了个四周期波 —— 两版都属于
> "把别人的手绘线重画成曲线"，结果就是站点和安装好的程序显示两个很像但不相同的 logo。
> 现在页头直接吃 PNG，产品换图标时重跑一次裁切脚本即可，不会再分叉。

图标本身的正源是 `_ws/_make_icon.py` → `resources/branding/ErraSynth.png` / `.ico`。

## 响应式实测（375px 那条验收判据）

**问题**：Chrome headless 的 `--window-size` 最小只能到 **512** 宽（`--force-device-scale-factor`
也不改 CSS 视口），所以直接截 375 宽的图会被画布裁掉右边，**看起来像溢出，其实是假的**。

**做法**：起一个本地 HTTP 服务，把页面装进一个 375px 宽的 iframe（同源才能读 `contentWindow`），
在 iframe 里量 `documentElement.scrollWidth` 与每个元素的 `getBoundingClientRect().right`。

```bash
# 把 site/ 和探针页放进临时目录，python -m http.server，然后 chrome --dump-dom 读 <title>
```

**2026-10-23 实测结果**：

| 视口 | IW | SW | 溢出元素 |
|---|---|---|---|
| 320 | 320 | 320 | 0 |
| 375 | 375 | 375 | 0 |
| 414 | 414 | 414 | 0 |
| 768 | 768 | 768 | 0 |

修之前 320px 是 `SW=328`，4 个 `div.card` 各溢出 8px —— `.grid2` 的
`minmax(300px,1fr)`，而 320px 屏只剩 264px 内容宽。改成
`minmax(min(300px,100%),1fr)` 后归零。

> ⚠️ 那次探针还顺手证明了一件事：**之前"375px 有横向溢出"的判断是错的**。
> 512 视口下 `SW=497 < IW=512`，从来没有溢出过；被裁的是截图，不是页面。
> 结论要靠测量，不能靠看一张被裁过的图。

## ⚠️ 不能放上站的东西

- `resources/icons/vital_*.svg` 是 **vital 的标记**（4 个 1701×1701 的环形 / V 形 / 字样）
  —— `NOTICE.md` 第 1 节承诺本 fork 不使用 vital 的名字或 logo。
  已核对：页头那个标记与这 4 个文件**完全不同**，可以放。
- `resources/icons/` 下**非** `vital_` 前缀的那批效果器图标（chorus/reverb/delay/…）
  **仍未使用**，因为它们的来源没核过。要用之前先确认是我们自己的，
  否则同样受 NOTICE.md 那条约束。
- **不要写"Linux 也有构建"**。Windows 与 macOS 都能构建（`build-macos.sh` 产
  VST3 + AU + standalone），Linux 没有 —— 页面照实写 `untested`。
  ⚠️ 但也**不要写"macOS 安装包已发布"**：仓库里没有任何 mac 产物，见「待补」第 1 条。
- ⚠️ **`errasynth.py --help` 的末尾描述段里写着 "~770 parameters"** —— 这是**错的**
  （真实运行期控制数是 **852**，见 `facts.json`）。站点上只贴它的 **usage + 子命令列表**，
  **不要贴描述段**，否则页面上会同时出现 852 和 ~770 两个互相矛盾的说法。
  （这是 `README.md` 那个 `772` 漂移的第二个实例，藏在 `tools/errasynth.py` 的
  description 字符串里。产品侧要不要修由作者定。）
- ⚠️ **端口号不要写死**。控制 server 从 `kDefaultPort`（9765）起找第一个空闲口
  （`Source/ControlServer.h:29`），所以同一台机器跑两个实例就会看到 9766。
  页面上统一写成"右上角显示的那个端口"。

## 待补（欠账清单）

0. **对外挂 `wip.html`**（内测页）。它是现在唯一说得通的门面：群号 + 状态表 + 功能。
   要让它成为站点根，两个做法：① 把 `wip.template.html` 改名成 `index.template.html`
   （`index.html` 先备份走）；② 保持两页并存，让托管把 `/` 指到 `wip.html`。
   ⚠️ **`index.html` 会随 `site/` 一起被部署** —— 它带着安装包名与 md5，内测阶段不该让
   访客落在上面。选 ② 就把 `index` 也加上 `_` 前缀暂缓构建，或在托管层不发布它。
1. **macOS 的措辞需要 erra 拍一下。** 页面现在写的是"macOS 由仓库里的一键脚本构建
   （standalone / VST3 / AU）"，**不是**"群里发 mac 包"。理由：
   `docs/MACOS_BUILD.md:9` 与内部笔记 `_notes/docs/MACOS_HANDOFF_FRIEND.md:126` 都写着"从未在真 Mac 上编译过"，
   而 `releases/` 里一个 `.zip`/`.dmg` 都没有，`git log` 也没有"真机跑通"的记录。
   如果实际上已经有可用的 mac 包（群里能发），把 `wip.html` 的 macOS 那一行 pill 从
   `一键脚本` 改回 `内测可装`、并把两处 "one script" 文案换掉即可 —— 一处改动，五处文字。
2. **直链要等公开发布**。`index.html` 的下载块现在指向群，不是死按钮；等有了托管地址，
   把 `.qq` 卡片换回 `.dl-main`（模板里还留着 `.dl-main` 的样式），锚点自然跟着
   `releases/` 里最新的非 `_dirty` 包走（当前 `b33fad9`，22.7 MB）。
3. **公开仓库 URL 还没有**。页面上没有编造链接：源码指向 `#licence` 一节（讲 GPLv3 §6）。
   仓库公开后补上真实 URL。
4. **音频 demo 没有**。合成器站没有声音是最大的窟窿 —— 优先补一段 15–30 秒试听。
   控制口 CLI **没有 record/render/export 命令**，但**产品自己新增了 REC 页**
   （`ffab521`，`Source/ui/RecordingPage.h`，能录 OUT 也能录 IN）：录完直接用，
   或用外部回环录制。
5. **`og:image` 仍然没有**（favicon 那一档 10-23 补齐了：`icon-16/32` + `apple-touch-icon`，
   够用了）。缺的只是分享卡：微信 / X / Discord 抓链接时没有 1200×630 的图。
   要做就新截一张，别拿 `shot-osc.png` 直接缩 —— 1593×1094 是 1.46:1，裁成 1.91:1 会切掉面板。
6. **三个孤儿图**：`assets/shot-osc-flat.png`（双皮肤 A/B 撤了）、
   `assets/editor-osc.png` / `editor-sample.png`（只剩 `_dark.template.html` 在用，
   而 `_dark` 不参与构建）。都可以删，git 里有历史。`icon-48.png` 同理：只在重生 `.ico`
   时才需要，页面从不引用它。
7. **Linux 仍然没有构建**，页面照实写"untested"。等真有构建了改 `facts.json` 的
   `platforms_unavailable`。
8. **`wip.html` 的 `#status` 表随时会过期**：它是手写的 12 行，`build.py` 只校验数字、
   不校验这些状态。产品每加一个大功能，这张表就该跟着改一次（这轮把"七个页面"改成
   "十页"就是因为漏过一次）。

## 将来搬去正式域名

纯静态、无构建依赖（`build.py` 只在改文案/数字时跑），整个 `site/` 目录直接扔给
任何静态托管都能跑。海外托管（Cloudflare Pages / Vercel / GitHub Pages）免备案；
国内托管需要 ICP 备案。发布阶段可复用 WorkBuddy 的 sites 能力。

链路是四步、**两个后台**：本地构建 → 推到托管平台（**立刻**得到临时域名）→
在平台控制台绑定自定义域名 → 在**域名注册商**处配那条 DNS。
域名商只管解析，不管托管 —— 详见 `/` 工作区草案的 §6。
