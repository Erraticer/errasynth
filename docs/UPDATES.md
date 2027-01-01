# 启动卡片、检查更新、冷知识

这页是维护手册。三件事都刻意不做「自动升级」：插件不会下载、不会安装、不会重启宿主，
只回答「有没有更新的版本」并给一个网页链接。宿主正加载着 DLL 时替换自己的文件是崩溃，
不是更新路径。

## 用户看到什么

- **启动卡片**：每个宿主**进程**第一次打开编辑器时显示一次。关掉窗口再打开不会再来；
  一个工程恢复出 6 个实例也只弹一次（判定在 `ErraSynthEditor` 构造里的进程级标志）。
  扫描插件时宿主不会创建编辑器，所以扫目录不会产生任何网络请求。
- **冷知识编号**：`DID YOU KNOW` 行右侧是 `03 / 16` 这样的序号，方便指出「第 9 条不对」。
- **状态点**：卡片更新状态前的小圆点——灰=正在查、黑=已是最新、紫=有新版本、琥珀=检查失败。
  颜色只做提示，文字仍把话说全。
- **开关**：SETTINGS 头部 `STARTUP CARD`，写入 `settings.json` 的 `startupCard`，
  关掉后下次启动不再显示。卡片底部那行小字就是指向这个开关。
- **SETTINGS 头部**显示版本号和构建号。点 `CHECK FOR UPDATES` 可手动检查。Windows 版根据结果显示 `CHECKING...`、`UP TO DATE`、`GET <版本>`、`LOCAL IS NEWER` 或 `CHECK FAILED`。有新版时可点按钮打开下载页。
- Windows 0.4.25 的启动卡片会单独说明本机版本高于正式版的情况。检查失败可在卡片上重试。
- Windows 更新源只接受三段或四段数字版本号，可带前缀 `v`。草稿、预发布、冲突的版本字段和无法解析的版本不会触发升级提示。主源失败后会尝试兜底源。可用 `ErraUpdateCheckProbe.exe` 做本地回归。

## 0.4.30 如何按平台检查更新

启动卡片与手动检查使用同一套渠道。Windows 乐器和 FX 共用正式版本号，各自打开官网的 `#windows` 和 `#windows-fx` 下载区。实验版按平台和 CPU 架构独立查询。

| 运行环境 | 官网文件 | 下载区 |
| --- | --- | --- |
| macOS Apple Silicon | `version-macos-arm64.json` | `#macos-arm64` |
| macOS Intel | `version-macos-x86_64.json` | `#macos-x86_64` |
| Ubuntu 24.04 x86_64 | `version-linux-x86_64.json` | `#linux-x86_64` |

先读 `https://errasynth.pages.dev/` 下的对应文件。失败时只查 `https://raw.githubusercontent.com/Erraticer/errasynth/main/site/` 下的同名文件。实验版文件的 `platform` 必须与表中下载区去掉 `#` 后的字符串完全相同。保留纯数字版本号和准确的构建提交。GitHub 的实验包标签保留 Beta 或 Pilot 后缀，客户端只比较数值版本。相同数值版本重新发实验包时，应在对应平台的日志里标明差异。

点击获取更新时，0.4.30 按运行平台、产品和界面语言生成固定的官网链接。下载、退出宿主和替换文件由用户完成。已有完整 Sessions 库的用户无需重下。

## Windows 的两个更新源

| 顺序 | 角色 | 地址 |
| --- | --- | --- |
| 1 | 主源 | `https://errasynth.pages.dev/version.json` |
| 2 | 兜底 | `https://api.github.com/repos/Erraticer/errasynth/releases/latest` |

**为什么自己的文件在前**（2026-12-10 改，与上一版相反）：

- 主源是我们自己域名上的一张静态文件，由 `site/build.py` 从 `facts.json` 生成、
  `site/deploy.py` 随页面一起上传。它**不依赖仓库是否公开**：仓库私有的那段时间，
  GitHub 那几条对匿名访问一律 404，而 pages.dev 上这张文件谁都能读。
- 无限额、无 token、没有要等的 CDN 缓存（`_headers` 里 `/*` 是
  `max-age=0, must-revalidate`；**绝不能放进 `/assets/`**，那里是七天缓存）。
- `version` 和页面上的版本号出自同一次构建，所以「页面写 0.4.0、检查说 0.4.1」
  这种漂移不会悄悄发生。

**API 退为兜底，但保留**：它认 tag、无缓存，发版一分钟后就可见；主库 2026-12-13 转公开后，
它就成了「不用等网站重新部署」的那条快路（在此之前它是 404，代价只是多花一次超时）。

实测（2026-12-10，同一台机器）：

| 地址 | 结果 |
| --- | --- |
| `errasynth.pages.dev`（首页与 version.json 同源） | 6 次 1.0–1.7 s，冷启动其中一次 8.7 s |
| `api.github.com` | 4/4 成功，0.7 / 1.0 / 1.6 / 1.6 s |
| `raw.githubusercontent.com` | **2/7 卡到 12 s 以上**，其余 1.5–10.2 s |
| `erraticer.github.io` | **1/3 卡到 12 s 以上**，其余 4.5 / 9.1 s |

- 超时 `kTimeoutMs = 8000`，每个地址各自计时。冷启动那 8.7 s 会超时，这是**故意**的取舍：
  超时之后下一次是用户自己点的重试，而每次启动都盯着 `CHECKING` 十秒才是 bug。真出现在
  野外的冷启动频繁，把这个数提到 10000 —— 别往下调。
- jsDelivr 那条已经移除。仓库根 `latest.json` 仍保留，但**只为 v0.4.0 的检查更新**：
  那一版的二进制把主源硬编码成 `raw.githubusercontent.com/Erraticer/errasynth/main/latest.json`
  （v0.4.1 起才是 `version.json`）。所以它是历史遗留的第二个版本号位置，`site/build.py`
  会核对它与 `facts.json` 一致，发版时两处一起改 —— 否则 v0.4.0 的检查更新会一直报旧版本
  （2026-12-16 实测它停在 0.4.1，已补到 0.4.3）。

**一个必须记住的坑**：Cloudflare Pages 对**任何不存在的路径**都回 `200 + index.html`
（实测 `/nonsense-xyz` 拿到的就是首页）。所以「文件在不在」不能看状态码 —— `version.json`
丢了的时候，客户端拿到的是戴着 200 的 HTML，解析失败后显示「检查失败」，而站点从浏览器看
一切正常。判据只能是「解析出的 JSON 里有没有 `version`」。

## 维护 `version.json`

**不要手改。** 它在 `site/build.py` 渲染页面时一起生成，`site/deploy.py` 再复制到
`_dist/` 根部，两者都有断言拦着：

```
https://errasynth.pages.dev/version.json
```

字段（`Source/ui/UpdateCheck.cpp` 解析）：

| 字段 | 必须 | 说明 |
| --- | --- | --- |
| `version` | 是 | 当前已发布版本，来自 `facts.json`，而 `facts.json` 已被构建期核对过「等于最新安装包名里的版本」 |
| `url` | 否 | 供旧客户端使用的官网地址。0.4.30 按产品和平台自行选择下载区 |
| `commit` | 否 | 打这个包时的提交，排查「这文件是不是旧的」时用 |
| `built` | 否 | 生成日期，同上 |

`deploy.py` 的三条断言（任一不过就不产出 `_dist`）：文件必须存在；`version` 必须等于
`facts.json` 的版本；`url` 必须是绝对 `https://`。

**发版维护**　按验收通过的实际产物更新各平台的版本、构建提交、下载链接及中英文日志。Windows 正式版同步更新 `site/facts.json` 和仓库根 `latest.json`。Mac 或 Linux 有新的公开实验包时，更新对应架构的独立文件，核对该标签的二进制、对应源码和校验表。未发布的开发记录可在日志中标注验证范围，保持已发布版本和下载链接不变。运行 `python site/build.py` 后检查产物。上线后回读官网与备用源，分别验证版本和下载锚点。

两个地址都读不到就安静显示一行「检查失败 / 点击重试」，不弹窗、不报错、不影响出声。

本地验证不联网：把 `ERRA_SYNTH_UPDATE_URL` 指到任意本地 json 文件即可，走的是同一套读取、
解析和版本比较；设了它之后**不会**再回退真实网络，探针的结果是确定的。

## 维护 `facts.txt`

位置：`%APPDATA%\ErraSynth\facts.txt`，与 `settings.json` 同目录。

- 一行一条；`#` 开头是注释，空行忽略；每次显示时随机挑一条。
- 第一次启动若文件不存在，会写入一份 16 条的内置样例（都是对当前构建成立的事实）。
  **改文件内容立即生效**（每次读盘，不缓存）；**删掉文件会重新播种**，所以「删掉不想要的那条」
  是编辑方式，「删掉整个文件」不是。
- 每条控制在两行内：卡片字号固定，超长只会裁掉尾部，不会自动缩小。
- 内置兜底表在 `Source/ui/Facts.h`。

冷知识内容待定，改这个文件即可，不需要重新编译。

## 环境变量（探针 / 排障）

| 变量 | 作用 |
| --- | --- |
| `ERRA_SYNTH_SPLASH` | `1` 强制弹、`0` 强制不弹 |
| `ERRA_SYNTH_UPDATE_URL` | 覆盖检查地址，可指本地文件 |
| `ERRA_SYNTH_SETTINGS_DIR` | 把 `settings.json` / `facts.txt` 挪到别的目录 |
| `ERRA_SYNTH_SETUP` | 启动时直接打开 SETTINGS；此时不弹启动卡片 |
| `ERRA_SYNTH_UPDATE_PROBE` | SETTINGS 打开后自动按一次 `CHECK FOR UPDATES`（探针用，绕开 JUCE Button 不吃合成鼠标的限制） |

## 验收

```
python tools/errasynth_startup_probe.py --out shots
```

五个独立启动，各用一个临时设置目录，不碰用户自己的偏好：
UP TO DATE / 新版本 / 检查失败 / 开关关闭 / SETTINGS 头部。判据取自像素而不是 OCR，
并会打印每个场景是否符合预期。

SETTINGS 按钮的四态另有 `errasynth_update_probe.py`：用 `ERRA_SYNTH_UPDATE_PROBE=1`
在 SETTINGS 里自动按一次按钮，分别对 `CHECKING...` / `UP TO DATE` / `GET <版本>` /
`CHECK FAILED` 拍照，并验证 `CHECK FAILED` 在 6 秒后自己退回。按钮的点击 lambda 是同一条
入口，钩子只代替「按下」这个动作——渲染和状态机都是真的。
