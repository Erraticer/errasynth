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
- **SETTINGS 头部**：版本号 `v0.4.0 · <commit>[+dirty]` 和 `CHECK FOR UPDATES` 按钮。
  按钮四个状态：`CHECKING...` / `UP TO DATE` / `GET <版本>`（点击打开下载页）/
  `CHECK FAILED`（红，6 秒后自己退回）。
- **卡片上的检查**：`CHECKING FOR UPDATES...` / `UP TO DATE` /
  `vX.Y IS AVAILABLE - CLICK TO OPEN THE RELEASE PAGE`（紫色可点）/
  `COULD NOT CHECK FOR UPDATES - CLICK TO RETRY`（灰色可点重试）。
  失败在卡片上刻意说得很轻——首次启动不是展示网络错误的地方；SETTINGS 里是用户主动问的，
  所以说得直白。

## 检查更新读哪两个地址

两处都指向**公开镜像** `Erraticer/errasynth-public`，不是私有开发库——私有库对未登录的人
一律 404，而「未登录的人」就是所有用户。

| 顺序 | 角色 | 地址 |
| --- | --- | --- |
| 1 | 主源 | `https://api.github.com/repos/Erraticer/errasynth-public/releases/latest` |
| 2 | 兜底 | `https://cdn.jsdelivr.net/gh/Erraticer/errasynth-public@main/latest.json` |

**为什么 API 在前、静态文件在后**（与最初的设计相反，2026-12-10 实测后改）：

| 地址 | 7 次探测的结果 |
| --- | --- |
| `api.github.com` | 4/4 成功，0.7 / 1.0 / 1.6 / 1.6 s |
| `cdn.jsdelivr.net` | 4/4 成功，2.0 / 2.4 / 3.0 / 3.8 s |
| `raw.githubusercontent.com`（原主源） | **2/7 卡到 12 s 以上**，其余 1.5–10.2 s |
| `erraticer.github.io` | **1/3 卡到 12 s 以上**，其余 4.5 / 9.1 s |

两个原始候选都在抖（同一域名时快时死），只有 API 和 jsDelivr 全中。而 jsDelivr 对
`@main` 分支的缓存按**小时**计——拿它做主源，发版后半天之内用户查到的仍是旧版本，
这叫静默报错，比「检查失败」更糟。所以：

- **API 做主源**：无缓存，发版一分钟后就可见；匿名限额 60 次/小时/IP，而本功能是
  "每次启动查一次"，量级差几个数量级。共享 NAT 被限速时会自动落到静态文件，不会变成红字。
- **静态文件做兜底**：无限制、无 token、JSON 形状由自己定，覆盖「API 限速 / 不可达 /
  还没有 Release」三种情况。
- 超时 `kTimeoutMs = 6000`：约为最慢一次成功（3.8 s）的 1.6 倍。

## 维护 `latest.json`

公开镜像根目录的静态文件，由 jsDelivr 提供：

```
https://cdn.jsdelivr.net/gh/Erraticer/errasynth-public@main/latest.json
```

字段（`Source/ui/UpdateCheck.cpp` 解析）：

| 字段 | 必须 | 说明 |
| --- | --- | --- |
| `version` | 是 | 当前已发布版本，如 `"0.4.0"` |
| `url` | 否 | 下载页；缺省回退到 `releases/latest` |
| `notes` | 否 | 仅给维护者看的备注，界面不显示 |

**发新版本时要动三处**：在公开镜像打 tag → 建 Release → 把 `latest.json` 的
`version`/`url` 改成新值。API 主源只认 Release，`latest.json` 只影响兜底路径；
两者不同步时，能查到的版本取决于走通了哪一条。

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
