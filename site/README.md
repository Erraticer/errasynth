# site/ — 产品网站

ErraSynth 的落地页。**当前状态：文案与版式已定稿（决策 B），数字全部可溯源，中英文可切换。**
下载链接未接、截图只有两张、音频 demo 缺 —— 待补项列在最后。

**两套皮肤并存**（内容与数字完全相同，只有皮肤不同，便于直接对比）：

| 皮肤 | 模板 → 产物 | 底色 |
|---|---|---|
| 深色（原版） | `index.template.html` → `index.html` | `#1b1e20` |
| 浅色简约（参考 unreal-ui 新拟态 + Arturia 的克制） | `minimal.template.html` → `minimal.html` | `#eef0f3` |

**哪版上位还没定** —— 两版都保留、都跟着同一套数字走。

## 版式决策：为什么首屏是「AI 能驱动」而不是「读 Serum 预设」

首屏领衔的是 **外部可驱动**（本项目的独有能力、零合同层风险），Serum 导入降为
`#inside` 功能清单里的一行 + 下载页的 Xfer 非关联声明。

理由：Serum 导入是**互操作性特性**，把它摆到公网第一屏等于把 Xfer 的合同层风险
放在最显眼的位置。AI 驱动这一条没有这个问题，而且它是别的免费合成器都没有的。
（完整权衡见 `/` 工作区的 `ErraSynth_网站搭建草案_20261008.md` §3。）

## 怎么构建

```bash
python site/build.py            # 由 template 渲染出 index.html
python site/build.py --check    # 只校验不落盘
```

（本机带 PIL 的解释器：`C:/Users/weixi/.workbuddy/binaries/python/envs/default/Scripts/python.exe`；
`build.py` 本身只用标准库。）

## 文件

| 文件 | 是什么 |
|---|---|
| `index.template.html` | **改这个**（深色版）。英文为原文，中文挂在 `data-zh` 上 |
| `minimal.template.html` | **改这个**（浅色简约版）。同上 |
| `index.html` / `minimal.html` | **生成物，不要手改** —— 每次构建覆盖 |
| `facts.json` | 站点上出现的每个数字。语义层（哪些数是什么口径）写在这 |
| `build.py` | 渲染 + 校验（一次渲染 `site/` 下所有 `*.template.html`） |
| `assets/` | 截图与图标 |

## 页面结构（决策 B）

| 顺序 | 小节 | 讲什么 |
|---|---|---|
| — | Hero | 「A synthesizer an AI agent can play.」+ Download / Control interface |
| 1 | `#control` | **主角**：Drive it from code —— 真实 `--help`、CLI 与 MCP 两个客户端、为什么用 socket |
| 2 | `#inside` | 引擎内部；Serum/vital 导入在这里占**一行** |
| 3 | `#licence` | 为什么必须是 GPLv3（继承自 vital），源码在哪 |
| 4 | `#download` | 版本/commit/体积/md5 + 三种格式 + SmartScreen 提示 + 平台范围 + Xfer 声明 |
| — | footer | 双份声明：Xfer 非关联 + vital/JUCE 署名 |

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
做成两份页面，就要么复制一遍模板、要么让构建输出四份产物，两者都会让"数字纪律"多一个失守点。

**故意不翻译的东西**（它们没有 `data-zh`）：`errasynth.py --help` 那段、文件名、
commit/md5、`NOTICE.md` 这样的路径 —— 那是工具输出和标识符，翻掉反而不对。

**验收**（真 DOM，不是看静态 HTML）：

```bash
cd C:/Users/weixi/.workbuddy/binaries/node/workspace
NODE_PATH=$PWD/node_modules <node>  <scratch>/i18n_test.js  <repo>/site
```

脚本用 jsdom 载入两页、执行页面自己的脚本、点两个按钮，断言：初始为英文 →
点「中文」后 `html[lang]`/`<h1>`/`<title>`/meta 都换成中文、`aria-pressed` 跟随、
选择落进 localStorage → 点「EN」后**逐字节还原**。

## 数字纪律（这个站最重要的一条）

`build.py` 做两件事，缺一不可：

1. **现算**：commit 取自 `git rev-parse --short HEAD`；安装器文件名/体积/md5 取自
   `releases/` 里与该 commit 匹配的那个 exe（`_dirty` 的不要）。**不手打**。
2. **交叉核对**：把 `facts.json` 里的控制数与 `scripts/_acceptance.py` 里实际生效的
   `WANT_CONTROLS` / `WANT_ENGINE_PARAMS` / `EXPECTED_FXP_CHECKS` 比对，
   并验证 `engine_base + module_slots == runtime`。**对不上就构建失败。**

为什么非这样不可：`README.md` 上那句 `772 host parameters` 就是数字漂移的产物 ——
它既不是 786 也不是 850，而且没有任何东西发现它错了。改成构建期断言之后，
漂移会变成一次 FAIL 而不是首页上一句错话。

**口径**：786 / 808 是「引擎本体」基数，各加 64 个模块参数槽才是运行期真值
（850 / 872）。页面上给用户看的是运行期的数，并在下面用小字注明构成。

## 素材怎么再生成

截图不要手截，用仓库里的工具（它不抢焦点，不会打断正在做的事）：

```bash
python tools/shoot_ui.py site/assets/editor  OSC SAMPLE FX MATRIX AI
```

⚠️ 该工具**要求桌面处于解锁可见状态** —— 锁屏/切走时 DWM 不给窗口帧，
会失败并报 `no window frame after 20s (visible=0 iconic=0)`。远程或无人值守时不要指望它。

然后把产出的图按 `assets/editor-osc.png` / `assets/editor-sample.png` 命名放进 `assets/`。

图标来自 `resources/branding/ErraSynth.png`（生成器 `_ws/_make_icon.py`）。
页头那个波形标记是**内联 SVG**，按 `ErraSynthLookAndFeel.h` 的 `kOsc`/`kOsc2` 手写的，
不从任何文件加载 —— 这样它必然可缩放、且不依赖额外资产。

## ⚠️ 不能放上站的东西

- `resources/icons/vital_*.svg` 是 **vital 的标记**（4 个 1701×1701 的环形 / V 形 / 字样）
  —— `NOTICE.md` 第 1 节承诺本 fork 不使用 vital 的名字或 logo。
  已核对：页头那个正弦波标记与这 4 个文件**完全不同**，可以放。
- `resources/icons/` 下**非** `vital_` 前缀的那批效果器图标（chorus/reverb/delay/…）
  **本次没用**，因为它们的来源没核过。要用之前先确认是我们自己的，
  否则同样受 NOTICE.md 那条约束。
- 任何"支持 macOS / Linux"的字样 —— 目前只有 Windows 构建被验证过。
- ⚠️ **`errasynth.py --help` 的末尾描述段里写着 "~770 parameters"** —— 这是**错的**
  （真实运行期控制数是 **850**，见 `facts.json`）。站点上只贴它的 **usage + 子命令列表**，
  **不要贴描述段**，否则页面上会同时出现 850 和 ~770 两个互相矛盾的说法。
  （这是 `README.md` 那个 `772` 漂移的第二个实例，藏在 `tools/errasynth.py` 的
  description 字符串里。产品侧要不要修由作者定。）

## 配色

全部来自产品本身，`Source/ErraSynthLookAndFeel.h`（namespace `oslaf`）：

| 变量 | 值 | 源 |
|---|---|---|
| `--bg` | `#1b1e20` | 页面底色（比 kBackground 再暗一档，让面板浮起来） |
| `--panel` | `#262a2d` | `kBackground` |
| `--panel2` | `#2c3033` | `kTextBg` |
| `--mint` | `#1de9b6` | `kOsc` |
| `--blue` | `#40c4ff` | `kOsc2` |

**别在这里发明颜色** —— 页面上摆着编辑器截图，配色对不上就会像两个产品。

## 待补（欠账清单）

1. **下载链接没接**。安装器约 21 MB（`4618476` = 20,969,144 B）—— **体积不构成约束**：
   分发定为**网站直链**或 **GitHub Releases**（2 GB/文件，无总量与带宽限制），两条都没有 20 MB 这种线。
   要做的只是把按钮指向托管能取到的文件，并实测一次该静态托管对 21 MB 单文件的接受度。
2. **公开仓库 URL 还没有**。页面上没有编造链接：源码指向 `#licence` 一节（讲 GPLv3 §6）。
   仓库公开后补上真实 URL。
3. **音频 demo 没有**。合成器站没有声音是最大的窟窿 —— 优先补一段 15–30 秒试听。
   已知控制口 CLI **没有 record/render/export 命令**，要出 demo 得外部回环录制。
4. **截图只有两张**（OSC / SAMPLE）。FX / MATRIX / AI 三页值得各来一张，
   AI 页尤其能说明 `#control` 一节。重跑前先确认桌面解锁可见。
5. ✅ ~~"给 agent 用"一节用了示意写法~~ —— 已改为只贴真实 `--help` 的 usage + 子命令列表，
   **不含任何自造的控制名**。
6. **平台的真实支持范围**要确认（是否只有 Windows），确认后同步 `facts.json`。

## 将来搬去正式域名

纯静态、无构建依赖（`build.py` 只在改文案/数字时跑），整个 `site/` 目录直接扔给
任何静态托管都能跑。海外托管（Cloudflare Pages / Vercel / GitHub Pages）免备案；
国内托管需要 ICP 备案。发布阶段可复用 WorkBuddy 的 sites 能力。

链路是四步、**两个后台**：本地构建 → 推到托管平台（**立刻**得到临时域名）→
在平台控制台绑定自定义域名 → 在**域名注册商**处配那条 DNS。
域名商只管解析，不管托管 —— 详见 `/` 工作区草案的 §6。
