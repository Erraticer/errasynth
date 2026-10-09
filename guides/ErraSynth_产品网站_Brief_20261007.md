# ErraSynth 产品网站 — 交接 Brief

> **这份文件的用途**：给一个新开的 agent 任务当起点。它自包含 —— 新任务看不到产生它的那次对话。
> 读完这份就能开工，不需要重新考古。日期 2026-10-07，对应 commit `189f043`。
>
> ⚠️ **状态更新（10-08）**：第一版预搭**已经建好**，在仓库 `site/` 目录
> （`index.html` + `index.template.html` + `facts.json` + `build.py` + `assets/`）。
> 动手前先读 `site/README.md` —— 那里写了构建方式、数字纪律、素材再生成、以及**还有哪 6 项欠账**。
> 本文以下内容仍然有效，但 §8「技术选型」的第 3 条已经落地（站点就在同一仓库的 `site/`）。

---

## 0. 为什么做，做到哪

ErraSynth 已经能装上、能出声、安装器是双语带图标的正规形态（`189f043`），但**它没有一个可
分享的门面**：现在要把产品给别人，只能扔一个 19.4 MB 的 exe 或 zip 过去。后面要走社区，
这一步是地基。

**本期范围就一层**：落地页 + 下载页。不做账号、不做预设分享、不做评论区、不做支付、不做备案。

---

## 1. 四个已定决策（别重新讨论，除非有新事实）

| 维度 | 定的是什么 | 为什么 |
|---|---|---|
| **范围** | 落地页 + 下载页 | 最快拿到"像正经产品"的那一层；社区站建在它上面 |
| **托管** | 先用 WorkBuddy 直接发布拿链接 | 立刻能分享看效果，不碰域名和备案。前端代码之后搬到正式域名可原样复用 |
| **语言** | **英文优先** | 目标用户是全球 Serum / Vital 社区，英文是主战场；中文另开入口 |
| **首屏** | **两个卖点并列** | 「Serum 预设直接用」+「外部 AI 能驱动」，各占一节展开 |

---

## 2. 产品是什么（可以引用的核准事实）

ErraSynth 是基于 [vital](https://github.com/mtytel/vital) 合成引擎的 JUCE 合成器，GPLv3 免费开源。
相对 vital 有两个别人没有的东西：

**① Serum 预设导入** —— `.fxp`（Serum 1）与 `.SerumPreset`（Serum 2）在加载时被解析并转换成引擎状态
（不是采样、不是近似播放），同时读 vital 自己的 `.vital`。按**文件内容**派发，不靠扩展名。

**② 可被外部 AI / 脚本驱动** —— 本地 `127.0.0.1` 上跑一个 TCP 服务，讲换行分隔的 JSON。
`tools/errasynth.py` 是零依赖 CLI，`tools/errasynth_mcp.py` 把同一批命令包成 MCP 工具
⇒ agent 能设参数、连调制、载预设、弹音符，全程不用鼠标。

两个卖点都有一份**用户可读的实现真源**，写文案前先读：

| 要写的点 | 去哪里读 |
|---|---|
| 控制口协议、命令清单 | `tools/errasynth.py` 的 docstring / `--help` |
| MCP 工具集 | `tools/errasynth_mcp.py` |
| Serum 导入到底支持什么 | `tools/explain_import.py`（逐项解释一次导入做了什么） |
| 转换覆盖率的原始数据 | `reports/conversion_gaps.md`（1.4 MB 的 csv 是明细，md 是摘要） |

---

## 3. ⚠️ 站点上的数字口径 —— 这条最容易写错

**`README.md` 的数字是过期且错误的，站点不要抄它。** 实测：

| README 写的 | 实际 |
|---|---|
| `772 host parameters` | 错。既不是 772，也不该直接写 786 —— 见下表 |
| `the 14 vital fork patches` | 错。补丁实际覆盖 **44 个文件**（`patches/vital-errasynth.patch`） |

**数字只有一个真源：跑 `scripts/_acceptance.py`。** 它的检1 断言的是：

```
hello.controls      == 850     # 运行期活控件 map 大小 = 786（引擎本体）+ 64（S4.2 模块参数槽）
hello.engineParams  == 872     # 静态参数表大小     = 808（引擎本体）+ 64（S4.1 槽）
```

⇒ **786 / 808 是"引擎本体"基数，850 / 872 才是运行期真值。** 网站上写哪个取决于你怎么定义：

- 想说「所有引擎控制都能被 DAW 自动化」→ 用 **872**（静态参数表，这是宿主看得见的）
- 想说「agent 能控制多少」→ 用 **850**（运行期活控件 + 模块槽）
- **不许**写 786/808 而不解释，也**不许**写 772

**做法**：站点里的数字**一律用占位符**，例如 `{{CONTROLS_COUNT}}`，由构建时跑一次
`python scripts/_acceptance.py --skip-fxp --json` 取值填进去。硬编码的数字一定会过期，
而这个项目的铁律就是「构建成功 ≠ 功能完整」，让网站的构建也守同一条纪律。

> 顺带：`scripts/_acceptance.py --json` 是机器可读输出，正好适合喂给站点构建。
> ⚠️ 它会占用 `127.0.0.1:9765` 并起一个 ErraSynth.exe 实例，**不能和正在进行的构建/测试并发跑**。

**另外别忘了**：这一条暴露了 `README.md` 本身需要修（它是仓库门面，也是站点文案的第一来源）。
修 README 是本期顺手要做的活，不是另开任务。

---

## 4. 品牌资产：有什么、缺什么

### 有的

| 资产 | 路径 | 状态 |
|---|---|---|
| 方形 app 图标 1024×1024 | `resources/branding/ErraSynth.png` | ✅ 刚做，可用 |
| 图标 ICO（7 尺寸） | `resources/branding/ErraSynth.ico` | ✅ 给 Inno 的，网站用不上 |
| 效果器图标 SVG ×11 | `resources/icons/{chorus,compressor,delay,distortion,equalizer,flanger,phaser,reverb,effects_filter,folder,drag_drop_arrows}.svg` | ✅ **可直接用在功能小节** |
| 皮肤 | `resources/skins/default.vitalskin` | 可作"可换肤"话题的配图 |

### 调色板（真源 `Source/ErraSynthLookAndFeel.h`，namespace `oslaf`）

| 名字 | 值 | 行 |
|---|---|---|
| `kBackground` | `#262a2d` | :18 |
| `kTextBg` | `#2c3033` | :25 |
| `kOsc`（薄荷绿，主强调色） | `#1de9b6` | :32 |
| `kOsc2`（蓝） | `#40c4ff` | :41 |

**网站必须用这套色**，否则和产品截图两张皮。深色底 + 薄荷绿强调，正好也是合成器圈的审美。

### 缺的（要新建）

1. **横向 lockup / 字标** —— 现在只有一个方形 app 图标（圆角板 + 正弦波），没有能横着放在
   导航栏左边的那种「标记 + ErraSynth 字样」组合。生成脚本 `_ws/_make_icon.py` 可以改造成
   wordmark 生成器（它已经有圆角板、渐变、距离场画曲线的全套代码）。
2. **产品截图** —— **可以自动生成**，不用手截：`tools/shoot_ui.py OUT_PREFIX [TAB ...]`
   会启动 standalone、按 tab 点进去、用 `PrintWindow(PW_RENDERFULLCONTENT)` 抓图。
   它注释里写明「不抢焦点」，所以不会吵到用户。四个页面 OSC / FX / MATRIX / AI 各来一张。
3. **音频试听** —— 至少一段 15–30 秒的 demo。**这是本站最缺的东西**：合成器站没有声音等于
   没有页。素材可得性待确认（现成 preset + 一段 MIDI 就能出）。

---

## 5. 站点结构

### 落地页（一页滚到底，英文）

| # | 小节 | 讲什么 | 用什么 |
|---|---|---|---|
| 1 | **Hero** | 一句话两个卖点 + 一个主 CTA（Download）+ 一个次 CTA（Source / GitHub） | 产品截图或短视频 |
| 2 | **Two things nothing else does** | 两块并列：Serum 导入 / agent 可驱动 | 各配一张图或一段 GIF |
| 3 | **What's inside** | 引擎本体能力：振荡器/采样/效果器/调制矩阵，皮肤可换 | `resources/icons/*.svg` |
| 4 | **For agents** | 一行命令起服务、一段真实 JSON 往返示例、MCP 配置片段 | `tools/errasynth.py --help` 的真实输出 |
| 5 | **Free, and it stays free** | GPLv3 + 引擎来自 vital、为什么必须 GPL、源码在哪 | 链到源码 + `NOTICE.md` |
| 6 | **Footer** | 下载 / 源码 / 许可 / 联系 | — |

### 下载页

必须有的一列（少一样都是给用户挖坑）：

- 版本号 + commit（`189f043`，和 `VERSION.txt` 对齐）
- 文件名 + 体积 + md5（本轮 `ErraSynth_Setup_v0.4.0_189f043.exe`，20,373,442 B，
  md5 `64c3d5ea90d80eb229c5756b449e35e4`）
- **三种格式各是什么**：Installer（推荐）/ 绿色包 Standalone / VST3 —— 让人知道装完插件在哪
- **系统要求** —— Windows 10/11 64-bit。⚠️ **先确认真实支持的平台**：本项目构建脚本目前只有
  Windows（VST3 + VST2 dll + Standalone）。**没有验证过 macOS / Linux 就不要写**，
  这是最容易被用户第一句话打回的地方。
- **许可 + 对应源码的链接**（见 §6.1，这是法定义务不是礼貌）
- 安装后内容目录在哪（`Documents\ErraSynth\` 下的 Presets / Wavetables / Skins / Generated）

---

## 6. 三个必须处理的合规 / 公开风险

### 6.1 GPLv3：下载页必须同时给源码

GPLv3 §6 要求「随二进制一起提供对应源码」。我们的公开仓库只是**一部分** ——
`serum-synth/vital-src`（构建硬依赖，`scripts/setup-vital.sh` 的默认源）**不在仓库里且非 git**。

合规审计（`guides/ErraSynth_开源合规审计_20261004.md`）已判：`D:/vital` 实测等于
`vital-src + patch`，把快照纳入仓库即可闭合这一环。**在把下载链接公开之前，这件事必须先做完**，
否则站点本身成了"公开发布不合规产物"的入口。

手上已可复用的合规产物：`NOTICE.md`（聚合 7 类第三方）、`licences/`（发布包里 8 份许可文本）、
`SOURCE.md`（精确 revision + 获取方式 + "光有本仓库源码还不够"的依赖表）。

⚠️ 另一个**网络条款**：JUCE 8 是 **AGPLv3**（不是 GPLv3），整体继承 AGPLv3 §13 ——
桌面插件不触发，**但如果网站将来提供在线的"云端试听/在线合成"服务，就必须给用户源码**。
纯静态宣传页不算。

### 6.2 不许用 vital 的名字或 logo 做品牌

`NOTICE.md` 第 1 节写明 vital 对 fork 提了四项要求，本工程全部遵守，其中一项就是
**不在产品里使用 "vital" 的名字或其 logo**。落到网站：

- ✅ 可以、也应该写「engine forked from vital (GPLv3, © Matt Tytel)」——这是署名义务
- ❌ 不能把 vital 的 logo 放进 site 素材。⚠️ 特别注意 `resources/icons/vital_ring.svg` 等
  **`vital_*.svg` 是 vital 的标记**（它们被 `D:/vital/src/interface/look_and_feel/paths.h:34,41,48,52`
  的真实代码引用，所以仍在仓库里），但**不能上网站**。只取上面 §4 列出的那 11 个非 vital 图标。

### 6.3 "Serum" 是 Xfer 的商标 + EULA 合同层风险 —— 需要你现在拍板

两件事要分开看：

- **商标**：用 "Serum preset import" **描述性**说明兼容性是常规做法，但要**显式声明无关联**：
  「Serum is a trademark of Xfer Records. ErraSynth is not affiliated with or endorsed by Xfer Records.」
  且不能用 Serum 的 logo 或仿制其视觉。
- **真正的问题在合同层**：Xfer EULA (c) **明确禁止逆向工程**。合规审计已判定这不是 DMCA
  （`.SerumPreset` = zstd + CBOR、无加密 ⇒ 反规避前提不成立）、也不是商业秘密（格式已随用户预设公开），
  **但"个人非商业开源"与"公网产品页宣传该功能"是两种暴露程度**。把 Serum 导入做成首页主打，
  等于把这个风险从代码注释里搬到公网第一屏。

**三个选项，请选一个（这是本期唯一需要你先拍板的事）：**

| | 做法 | 代价 |
|---|---|---|
| **A** | 首页主打两条并列，接受暴露 | 覆盖最大，但把高风险卖点放在最显眼处 |
| **B** | 首屏主打「AI 可驱动」（市面唯一、无法律风险），Serum 导入降为功能清单里的一行 + 下载页脚注 | 少一个最强钩子，但风险面收窄 |
| **C** | 先按 A 做，但公开前找 Xfer 打个招呼 / 或先只在小范围（不挂公网）试用 | 最稳，但会推迟"走社区" |

> 我的建议：**B**。理由：「AI 能驱动」这件事没有任何竞品能做，是真正的差异化；而 Serum 导入
> 对 Serum 用户虽然直观，却也是**最容易被别人复制**的功能。用 A 的排布把法律风险放到最大，换来的
> 是一个可复制的钩子，性价比不对。不过这条取决于你想多快把社区做起来 —— 所以留给你定。

---

## 7. 公开前的硬闸：仓库里现在有你的用户名和本机路径

**走社区 = 仓库要公开。** 现在**不能直接公开**：

- **19 个 `.md` 文件含 `weixi`**（`grep -rl "weixi" --include="*.md" .`）——
  `guides/` 几乎整目录、`faust/AUTHORING.md` 等
- 还有 `_ws/`（14+ 个自用脚本）、`scratch/`、`_zt_scratch/`、`reports/`
- 文档里带本机绝对路径：`C:/osb`、`D:/vital`、`D:/errasynth`、`C:/Users/weixi/...`

`guides/README.md` **自己就写过这条警告**：「公开仓库前建议先扫一遍用户名」。

**动作**：公开前跑一次全仓扫描（用户名、绝对路径、API key / token），决定每类文件是删、
是移出仓库、还是脱敏。这件事应该**在网站开始对外之前**完成，否则站点会把流量导到一个
暴露了本机信息的仓库。

---

## 8. 技术选型建议

| 决定 | 建议 | 理由 |
|---|---|---|
| 站点形态 | **纯静态**（无后端） | 本期范围用不上数据库/账号；静态最快、最省、最好搬 |
| 生成方式 | 手写语义化 HTML + CSS 即可；若要模板化再上 Astro / 11ty | 一页半的内容不值得搭框架。**但数字占位符注入需要一个极小的构建步骤**（§3） |
| 代码放哪 | **同一个仓库 `site/` 目录** | 素材同源（图标、截图、调色板都在这）、GPL 覆盖网站源码对 GPL 项目无碍。以后要独立再拆 |
| 发布 | 先用 sites 能力拿一个可分享链接 | 已定决策 |
| 安装器托管 | ✅ **已定：网站直链 + GitHub Releases**（10-09） | 安装器约 21 MB，**体积不是约束** —— Inno 无上限，GitHub Releases 是 2 GB/文件且无总量、无带宽限制。原记录的「卡 WorkBuddy 分享 20 MB 边界」只涉及聊天窗口直发，该渠道已弃用。详见 `封装与安装_优化清单` §5-1 |

**工作树纪律**：这个仓库打包时，`pack-release.sh` 会用 `git status --porcelain` 判 `_dirty`
⇒ 加了 `site/` 之后，**下次打包前记得先提交**，否则包名带 `_dirty`，与 `SOURCE.md` 要求指向
精确 revision 冲突。

---

## 9. 验收判据（怎么算这一期做完了）

1. 有一个可分享的链接，在**没登录的浏览器**里能打开
2. 首屏在一屏之内说清「是什么 + 两个卖点 + 从哪下载」
3. 下载页的每个数字都可追溯到真源（commit 来自 `git rev-parse --short HEAD`、体积来自 `ls`、
   md5 来自 `md5sum`、控制数来自 `scripts/_acceptance.py --json`）—— **抽查任意一个都不许是手打的**
4. 页面上**没有** vital 的 logo / `vital_*.svg`；有 Xfer 的非关联声明
5. 下载页同时给出源码链接；GPLv3 §6 的缺口（`vital-src` 未入库）**已闭合或已明确标注待办**
6. 截图是用 `tools/shoot_ui.py` 生成的真机截图，不是拼图
7. 手机宽度（375 px）下不横向滚动
8. 至少一段可播放的音频 demo（若素材确实拿不到，明确写"待补"而不是静默省略）

---

## 10. 明确不做（本期范围外）

- 账号 / 登录 / 预设分享 / 评论区 / 在线试听（→ 需要 `cloud-service` 那类后端，是下一期）
- 支付 / 定价页（产品免费）
- 域名购买与 **ICP 备案**（已定走 WorkBuddy 发布，不碰备案）
- 用户模块（wasm）的**作者文档站** —— 这是社区最可能的引爆点（`guides/ErraSynth_wasm模块作者指南_20261006.md`
  已经是完整可用的素材），但属于第二期，本期只在首页留一个入口
- 代码签名（安装器仍是未签名 exe，Windows 会弹 SmartScreen 警告 —— 已知，独立议题）

---

## 11. 关键路径（真源，不要凭记忆）

| 东西 | 路径 |
|---|---|
| 仓库 | `C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth` |
| 当前 HEAD | `189f043`（工作树干净） |
| 产品说明（**数字已过期，需修**） | `README.md` |
| 第三方许可聚合 | `NOTICE.md` |
| 合规审计（法定义务优先读它） | `guides/ErraSynth_开源合规审计_20261004.md` |
| 控制口 CLI / MCP | `tools/errasynth.py` / `tools/errasynth_mcp.py` |
| 图标生成器（可改造成 wordmark） | `_ws/_make_icon.py` |
| UI 截图工具 | `tools/shoot_ui.py` |
| 调色板 | `Source/ErraSynthLookAndFeel.h:18,25,32,41` |
| 验收三件套 | `scripts/_acceptance.py` |
| 打包 | `pack-release.sh` / `pack-installer.sh` |
| 安装器产物 | `releases/ErraSynth_Setup_v0.4.0_189f043.exe` |
| 本工程经验库（172 条陷阱） | 技能 `errasynth-ui-capture` |

---

## 12. 开工前先回答的三个问题

1. **§6.3 选 A / B / C 哪一个**（Serum 导入在首页的权重）—— 这决定首屏全部文案，不拍板没法写。
2. **§7 的仓库公开闸谁来做、什么时候做** —— 是在网站开工前先清，还是并行？
3. **§4 缺的音频 demo 有没有现成素材** —— 有的话我从 preset 出一段；没有就要先做素材。
