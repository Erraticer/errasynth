# site/ — 产品网站

ErraSynth 的**两个**页面，由同一次构建产出：

| 产物 | 什么时候用 |
|---|---|
| `wip.html` | **发布之前**。姿态是「研制中」：状态表列清哪些已能跑、哪些没开始，明说没有下载，也不编造下载 |
| `index.html` | **发布之后**的落地页。带安装包名、体积、md5 和一个真的下载按钮 |

产品目前**还没发布**（`releases/` 里只有内部包，没有对外托管），所以这一阶段该对外挂的是
`wip.html`。`index.html` 先留在仓库里等它那一天 —— 它现在如果上公网，就是在描述一个访客
取不到的下载。

**两页共用一套皮肤、一套数字：**

- 皮肤逐条读 `resources/skins/NeuLight.erratheme`（安装器会把它放进
  `Documents/ErraSynth/Skins/`），截图是同皮肤真机抓图 —— 页面上没有一处"深色截图坐在
  浅色页面上"的割裂。
- 数字由 `build.py` 注入**同一份 `vals`** —— 所以两页不可能在某个数字上打架；
  且 `wip.html` 里**一个安装器字段都没有**（这是刻意的，见下）。

**为什么 WIP 页不能复用落地页改改字：** 落地页的全部说服力来自那三个数字（包名 / 体积 /
md5）。产品没发布时这三个数字没有对应的公开产物，页面就只剩一个死掉的下载按钮。
所以 WIP 页换的不是文案，是**主张**：从"这就是你要下载的东西"换成"这是正在做的东西，
以及它现在到哪一步"。它上面唯一的数字是 850 / 872 / 22 这类**能自证的引擎事实**，
以及版本号与 commit —— 全部仍由 `build.py` 交叉核对。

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

## 怎么构建

```bash
python site/build.py            # 渲染 site/ 下所有 *.template.html
python site/build.py --check    # 只校验不落盘
```

- 渲染范围 = `*.template.html` **且不以 `_` 开头**。`_` 前缀是"保留但不发布"的约定。
- `build.py` 只用标准库；本机带 PIL 的解释器在
  `C:/Users/weixi/.workbuddy/binaries/python/envs/default/Scripts/python.exe`（生成图片时才需要）。

## 文件

| 文件 | 是什么 |
|---|---|
| `wip.template.html` | **改这个**（发布前那一页）。英文为原文，中文挂在 `data-zh` 上 |
| `wip.html` | **生成物，不要手改** —— 每次构建覆盖 |
| `index.template.html` | **改这个**（发布后那一页）。同上 |
| `index.html` | **生成物，不要手改** —— 每次构建覆盖 |
| `_dark.template.html` | 上一版的深色平皮肤稿，**保留但不构建** |
| `facts.json` | 站点上出现的每个数字。语义层（哪些数是什么口径）写在这 |
| `build.py` | 渲染 + 校验。**加一个不带 `_` 前缀的模板就会被自动构建，不用改脚本** |
| `assets/shot-*.png` | 被两页共用的真机截图（`shot-osc` / `shot-ai` / `shot-rec` / `shot-osc-flat`） |
| `assets/icon.png` | favicon，与 `resources/branding/ErraSynth.png` 同源 |
| `assets/editor-osc.png`、`editor-sample.png` | ⚠️ **陈旧、已无引用** —— 是 10-07 那版 UI 的深色抓图（没有 REC 页、AI 不在最左）。留着是为了不误删历史资产，下一轮可以直接删 |

## `wip.html` — 发布前（当前该对外的那一页）

| 顺序 | 小节 | 讲什么 |
|---|---|---|
| — | Hero | 「ErraSynth is still being built.」+ 「研制中」状态 chip + OSC 真机图 |
| 1 | `#status` | **主角**：状态表（11 行）—— 引擎 / 编辑器 / AI / REC / 皮肤 / 用户模块 / preset 导入 = 已能跑；安装器 = 本地能出包；代码签名、macOS·Linux = 还没有；**公开发布 = 尚未开始** |
| 2 | `#what` | 三个卡片（用代码驱动 / 自己的编辑器 / 完整引擎）+ AI 页与 REC 页真机图 |
| 3 | `#licence` | 发布后是 GPLv3 自由软件，而且只有 Windows |
| 4 | `#next` | 发布后会发生什么（安装包出现在这一页 / 源码随包 / 在那之前本页就是公开信息） |
| — | footer | 与落地页同一份合规声明 |

**这一页刻意没有的东西**：下载按钮、安装包名/体积/md5、发布日期、邮件订阅、任何外部链接。
前四项是因为不存在；最后一项是因为**现在没有任何地方能下载到它**，编一个链接就等于
把访客送走。测试里有一条断言专门守着这点（见下）。

状态表的三档状态**只用** ink 层级与阴影深度区分（`.pill.on` / `.pill.mid` / `.pill.off`），
不引入新颜色 —— "别在这里发明颜色"这条纪律对状态色同样成立：

| 类 | 视觉 | 实测对比度 |
|---|---|---|
| `.pill.on` | 蓝字（`--accent-ink`）+ 凸起 | **5.07:1** |
| `.pill.mid` | 次级字（`--ink-2`）+ 凹陷 | **4.89:1** |
| `.pill.off` | 三级字（`--ink-3`）+ hairline 描边 | **4.50:1** |

（hero 那个 chip 上的小圆点用皮肤原色 `--accent` #4c8df6，在 surface 上是 2.75:1 ——
它是**装饰**，旁边那行 `IN DEVELOPMENT` 文字才表意；与落地页 `ul.ticks` 的方块是同一处理。）

## `index.html` — 发布后的落地页

| 顺序 | 小节 | 讲什么 |
|---|---|---|
| — | Hero | 「A synthesizer an AI agent can play.」+ Download / Control interface + OSC 真机图 |
| 1 | `#control` | **主角**：Drive it from code —— AI 页真机图 + 产品自己的那句「read and change any parameter」 + 真实 `--help` + CLI/MCP 两个客户端 + 为什么用 socket |
| 2 | `#inside` | 引擎内部 + 周边（七个页面 / REC / 皮肤 / 缩放 / 850 控制项 / preset 导入）；REC 真机图；**两套皮肤的 A/B 对比** |
| 3 | `#licence` | 为什么必须是 GPLv3（继承自 vital），源码在哪 |
| 4 | `#download` | 版本/commit/体积/md5 + 三种格式 + SmartScreen 提示 + 平台范围 + Xfer 声明 |
| — | footer | 双份声明：Xfer 非关联 + vital/JUCE 署名 |

### 「两套皮肤」那一块怎么来的

`flat_v5.png` 与 `neu11_osc.png` 是**同一个页面、同一个 preset（Cursed Steps）**，只有皮肤不同，
尺寸都是 1593×1093 —— 并排放在一起就是皮肤功能的实证，不是示意。两张图的端口标注不同
（`:9765` / `:9766`），那是端口动态分配的正常结果，所以**页面上任何地方都不写端口数字**。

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
cd C:/Users/weixi/.workbuddy/binaries/node/workspace
NODE_PATH=$PWD/node_modules <node>  <scratch>/i18n_test.js  <repo>/site
```

脚本用 jsdom **逐页**载入、执行页面自己的脚本、点两个按钮，分两类断言：

- **通用**（每页都查）：初始为英文 → 点「中文」后 `html[lang]`/`<h1>`/`<title>`/meta 都换、
  **全部双语挂点逐个等于自己的 `data-zh`**、每个 `<img>` 的 alt 等于自己的 `data-zh-alt`、
  `aria-pressed` 跟随、选择落进 localStorage → 点「EN」后**逐字节还原**（挂点、alt、title、meta）。
- **每页探针**（防止"切页就静默失效"）：落地页查 `#control`/`#inside`/`#licence`/`#download`
  与那句产品引用；WIP 页查 `#status`/`#what`/`#next`、状态表第 1 行与第 11 行的 `<th>`、
  以及**两条反向断言** —— 页面上**不得**出现 `ErraSynth_Setup` 或 `md5 `。

**2026-10-10 实测：两页共 64 项全过**（`index` 30 项 / 70 挂点 / 5 alt；`wip` 34 项 / 61 挂点 / 3 alt）。

## 数字纪律（这个站最重要的一条）

`build.py` 做两件事，缺一不可：

1. **现算**：安装器名/版本/commit/体积/md5 取自 `releases/` 里**最新的非 `_dirty`** 那个 exe。
   **不手打**。
2. **交叉核对**：把 `facts.json` 里的控制数与 `scripts/_acceptance.py` 里实际生效的
   `WANT_CONTROLS` / `WANT_ENGINE_PARAMS` / `EXPECTED_FXP_CHECKS` 比对，
   并验证 `engine_base + module_slots == runtime`。**对不上就构建失败。**

⚠️ **锚点是"产物"，不是 HEAD。** 这条踩过一次：原先锚 HEAD，`e9eff42` 一提交就让下载区块
全空（HEAD 没有对应安装包）。下载页该描述的是**访客能下到什么**，所以锚 `releases/` 里最新的包。
HEAD 与包不一致时打提示、不报错；产物缺失时**直接构建失败**，不静默留白。

为什么非这样不可：`README.md` 上那句 `772 host parameters` 就是数字漂移的产物 ——
它既不是 786 也不是 850，而且没有任何东西发现它错了。改成构建期断言之后，
漂移会变成一次 FAIL 而不是首页上一句错话。

**口径**：786 / 808 是「引擎本体」基数，各加 64 个模块参数槽才是运行期真值
（850 / 872）。页面上给用户看的是运行期的数，并在下面用小字注明构成。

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

**当前这四张**来自皮肤工作用的工具（不抢焦点、一页一个进程，理由是**页签是个 Button，
posted mouse message 驱不动它**，所以靠 `ERRA_SYNTH_TAB` 按名字开页）：

```bash
SHOT_TABS=OSC,AI,REC SHOT_TAG=neu  SKIN_EXE=<path to ErraSynth.exe>  python _ws/_skin_shot.py
```

产出的图在 `_ws/shots_skin/`，再按下面的对应关系拷进 `assets/`：

| 站点素材 | 取自 | 皮肤 | 备注 |
|---|---|---|---|
| `shot-osc.png` | `neu11_osc.png` | NeuLight | 选它而不是更新的 `neu12_osc.png`：后者带鼠标悬停高亮（WAVETABLE / TYPE 被点亮） |
| `shot-ai.png` | `neu9_ai.png` | NeuLight | AI 页；**密钥字段是全星号遮掩的，已逐字放大核过，无泄漏** |
| `shot-rec.png` | `neu11_rec.png` | NeuLight | REC 页 |
| `shot-osc-flat.png` | `flat_v5.png` | flat（内置） | A/B 对照用，与 `neu11_osc` 同页同 preset |

⚠️ 抓图工具**要求桌面处于解锁可见状态** —— 锁屏/切走时 DWM 不给窗口帧，会失败并报
`no window frame after 20s (visible=0 iconic=0)`。动手前先确认没有别的东西正在用这个 exe
（工具会 `taskkill`）。旧工具 `tools/shoot_ui.py` 仍在，但皮肤工作走上面这个。

**页头那个标记**是**内联 SVG**，按 `resources/branding/ErraSynth.png`（产品图标）描的：
**单个 S 形波**、mint→cyan 渐变、深色圆角方底，圆角半径 `7.2/32` 与 .ico 一致。
线宽比图标的 6.8% 略粗一点，是为了 28px 下还能看清 —— 这是尺寸上的光学补偿，不是第二个 logo。
（上一版是**页头自己画了个四周期波**，与产品图标不是一个形，同一页上出现两种品牌波；已修。）

图标本身的正源是 `_ws/_make_icon.py` → `resources/branding/ErraSynth.png` / `.ico`。

## ⚠️ 不能放上站的东西

- `resources/icons/vital_*.svg` 是 **vital 的标记**（4 个 1701×1701 的环形 / V 形 / 字样）
  —— `NOTICE.md` 第 1 节承诺本 fork 不使用 vital 的名字或 logo。
  已核对：页头那个标记与这 4 个文件**完全不同**，可以放。
- `resources/icons/` 下**非** `vital_` 前缀的那批效果器图标（chorus/reverb/delay/…）
  **仍未使用**，因为它们的来源没核过。要用之前先确认是我们自己的，
  否则同样受 NOTICE.md 那条约束。
- 任何"支持 macOS / Linux"的字样 —— 目前只有 Windows 构建被验证过。
- ⚠️ **`errasynth.py --help` 的末尾描述段里写着 "~770 parameters"** —— 这是**错的**
  （真实运行期控制数是 **850**，见 `facts.json`）。站点上只贴它的 **usage + 子命令列表**，
  **不要贴描述段**，否则页面上会同时出现 850 和 ~770 两个互相矛盾的说法。
  （这是 `README.md` 那个 `772` 漂移的第二个实例，藏在 `tools/errasynth.py` 的
  description 字符串里。产品侧要不要修由作者定。）
- ⚠️ **端口号不要写死**。控制 server 从 `kDefaultPort`（9765）起找第一个空闲口
  （`Source/ControlServer.h:29`），所以同一台机器跑两个实例就会看到 9766。
  页面上统一写成"右上角显示的那个端口"。

## 待补（欠账清单）

0. **决定对外挂哪一页。** 产品发布前该挂的是 `wip.html`。要让它成为站点根，两个做法：
   ① 把 `wip.template.html` 直接改名成 `index.template.html`（同一份文件两用，`index.html`
   先备份走）；② 保持两页并存，让托管把 `/` 指到 `wip.html`。
   ⚠️ **`index.html` 会随 `site/` 一起被部署** —— 它带着安装包名与 md5，发布前不该让访客
   落在上面。所以如果选 ②，要么把 `index` 也加上 `_` 前缀暂缓构建，要么在托管层不发布它。
1. **下载链接没接**（只影响 `index.html`）。安装器 `4618476` = **20,969,144 B**（19.9977 MiB）
   —— **体积不构成约束**：分发已定为**网站直链 + GitHub Releases**（2 GB/文件，无总量与带宽限制）。
   `d19e80d` 已经把这个结论写进 Brief 与优化清单。要做的只是把按钮指向托管能取到的文件；
   接好之后落地页才适合对外，而那时 `wip.html` 就退休（或改成"已发布"的横幅）。
2. **公开仓库 URL 还没有**。页面上没有编造链接：源码指向 `#licence` 一节（讲 GPLv3 §6）。
   仓库公开后补上真实 URL。
3. **音频 demo 没有**。合成器站没有声音是最大的窟窿 —— 优先补一段 15–30 秒试听。
   控制口 CLI **没有 record/render/export 命令**，但**产品自己新增了 REC 页**
   （`ffab521`，`Source/ui/RecordingPage.h`）：录下合成器正在播的声音、裁剪、拖进 SAMPLE。
   出 demo 的路子因此变宽了 —— 用 REC 页录，或用外部回环录制。
4. **favicon 规范还缺**：现在只有一行 `<link rel="icon" href="assets/icon.png">`，直接塞 1024px 原图；
   没有 apple-touch-icon、没有 og:image、也没有 16/32/48 小尺寸档。
   （图标本身的重新设计是另一件待定的事 —— 现有 `ErraSynth.ico` 的波线宽是 `0.090×S`，
   缩到 16px 只剩 **1.4 像素**，必然糊。）
5. **375px 不横向滚动的验收还没真跑过** —— 需要真实浏览器布局（jsdom 不做布局）。
6. **平台的真实支持范围**要确认（是否只有 Windows），确认后同步 `facts.json`。
7. **`assets/editor-osc.png` / `editor-sample.png` 已无引用**，是旧 UI 的深色抓图，可以删。

## 将来搬去正式域名

纯静态、无构建依赖（`build.py` 只在改文案/数字时跑），整个 `site/` 目录直接扔给
任何静态托管都能跑。海外托管（Cloudflare Pages / Vercel / GitHub Pages）免备案；
国内托管需要 ICP 备案。发布阶段可复用 WorkBuddy 的 sites 能力。

链路是四步、**两个后台**：本地构建 → 推到托管平台（**立刻**得到临时域名）→
在平台控制台绑定自定义域名 → 在**域名注册商**处配那条 DNS。
域名商只管解析，不管托管 —— 详见 `/` 工作区草案的 §6。
