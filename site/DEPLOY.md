# 怎么把这个网站发出去

> 2026-10-23。写给「现在就要把内测链接发进 QQ 群」这一刻，不是写给未来的官方站。

## 先说三件互不相干的事

| 事 | 是什么 | 花不花钱 | 现在需不需要 |
|---|---|---|---|
| **托管**（hosting） | 把 `_dist/` 里的文件放到一台能公网访问的机器上 | 免费额度够用 | **要** |
| **域名**（domain） | `errasynth.com` 这一串好记的名字 | 一年几十块 | **不必**，先用托管给的子域 |
| **备案**（ICP） | 网站接入**中国大陆境内**服务器时的行政登记 | 免费，但要 7–20 天 | **不需要**（托管在境外） |

**关键一句**：买域名和建站是两件事，域名不必在建站的地方买。Cloudflare Pages 会先白送你一个
`<项目名>.pages.dev`，这个地址今天就能发群 —— **域名可以晚点再说**。

**第二句**：备案和域名无关，只和「网站放在哪台服务器」有关。放在 Cloudflare（境外），
不备案；放进腾讯云/阿里云的大陆机房，才必须备案。所以「先买域名」不会把你拖进备案流程。

---

## 为什么不能走 GitHub Pages

本地实测（2026-10-23）：

```
$ curl -o /dev/null -w "%{http_code}" https://api.github.com/repos/Erraticer/errasynth
404
```

匿名访问 404 ⇒ **仓库是私有的**。GitHub Pages 免费档只对 **public** 仓库开放
（私有仓库要 Pro/Team 才有 Pages）。而产品还没发布，现在把仓库转公开等于提前开源。

⇒ 除非你打算立刻开源，否则**不要**把 GitHub Pages 当第一步。

> 2026-12-13 更新：仓库已转公开（GPLv3 履约），上面「私有 ⇒ 不能用 Pages」的前提不再成立。
> 站点仍留在 Cloudflare Pages —— 搬一次家的收益抵不上重配域名和缓存的成本，这里只记下前提变了。

---

## 三条路，按「今天能不能发群」排序

| 路线 | 国内访问 | 要不要仓库公开 | 成本 | 上手 |
|---|---|---|---|---|
| **① Cloudflare Pages（直传）** | 一般，能用 | **不要** | 0 | 5 分钟 |
| ② 腾讯云 COS / 阿里云 OSS | **最快** | 不要 | 几块/月 + 域名 | 要备案，7–20 天 |
| ③ Vercel / Netlify | 差（`*.vercel.app` 常解析不动） | 不要 | 0 | 10 分钟 |

推荐 **①**。理由：受众是 QQ 群里的几十号内测用户，他们点链接下载一次就完事；
`pages.dev` 在国内不稳定但不是不可用，比起等 20 天备案，今天发群更重要。

真正要做官方站、要吃国内速度的时候再迁 ② —— 站点是纯静态，换托管就是重新上传一遍，不重写。

---

## ① Cloudflare Pages —— 两条上传方式

先本地产出可上传目录：

```bash
cd <repo>
python site/deploy.py --root release   # 根页 = 落地页（index.html）← 现在该用这个
python site/deploy.py                  # 根页 = 内测页（wip.html），只在退回内测时用
```

它做四件事：跑一遍 `build.py`、把选中的页面复制成 `_dist/index.html`、
**只**复制被引用的图片（孤儿截图不传）、写 `_headers` 与 `robots.txt`。
产出的体积与文件数**随 `--root` 变**（两页引用的图不一样，2026-12-13 实测）：

| `--root` | `_dist/` | `_dist.zip` |
|---|---|---|
| `beta`（默认） | 1.04 MB / 21 个文件 | 1,048,089 B |
| `release` | 1.19 MB / 24 个文件 | 1,194,148 B |

（2026-12-14 00:40 重测，0.4.2 那一版，首屏两张换成 2x webp、`og.png` 跟着重截之后 —— 首屏
像素是四倍、两张图的字节反而少了 45 KB，`og.png` 多出 22 KB。这些数字会随版本号与 md5 的
字符数微动一两个字，不是常量 —— 表格只用来判断「文件是不是明显少/多了」。）

zip 里的 `index.html` 在根，直接拖它，不要拖文件夹。

### 方式 A：控制台拖拽（不需要 Node、不需要 token）

⚠️ **后台在 2026 年改过两次**，网上教程和官方文档都落后：

| 你以为的 | 实际是什么 |
|---|---|
| 左栏有「Workers & Pages」 | **没有**，搬到 **Build → Compute** 下面 |
| Pages 是顶级入口 | 现在只有「Make something new」页**最底下**那行小字：`Need to use the legacy Pages workflow? Continue to Pages` |
| 「Upload your static files」看着就像要的 | 那条是 **Workers Static Assets**，地址是 `名字.<子域>.workers.dev`，不是 `pages.dev` |

1. 直达链接跳过左栏：<https://dash.cloudflare.com/?to=/:account/workers-and-pages>
   （或左栏 **Compute** / 首页 **Create app**）
2. 点右上角 **Create application** → 进入 **Make something new** 页
3. 底部点 **Continue to Pages**（⚠️ 不是中间那排 **Upload your static files** —— 那是
   Workers Static Assets，能传，但地址会变成 `errasynth.<你的子域>.workers.dev`，
   `og:image` 里写死的 `errasynth.pages.dev` 就对不上，得重打包再传一次）
4. **Get started** 页两张卡，选下面那张 **Drag and drop your files** →
   点它右边的 **Get started**（上面那张 Import an existing Git repository 现在也能用了 ——
   仓库 2026-12-13 起是公开的；当初写这段时它还是私有的，所以推荐拖包）
5. 项目名填 `errasynth`（决定子域：`errasynth.pages.dev`）
6. 拖 **`site/_dist.zip`**（`deploy.py` 自动打的包，约 1.0 MB）—— zip 里面
   `index.html` 就在根，不会踩到路径坑
7. **Deploy site** → `https://errasynth.pages.dev`

拖文件夹那条路也能走，但要拖 **`_dist/` 里的东西**（`index.html`、`assets/`、`_headers`、
`robots.txt`），⚠️ 不能拖 `_dist` 文件夹本身 —— 否则根路径会变成 `/_dist/`，`/` 打不开。
用 zip 就没有这个歧义。

以后每次更新重复 1、5、6、7（同一个项目，选 **Create new deployment**）。

### 发出去之后怎么核（线上实测，别只看「Success」页）

```bash
curl -s https://errasynth.pages.dev/ | grep -o '<title>[^<]*</title>'   # 落地页（不是「closed beta」）
curl -s  https://errasynth.pages.dev/robots.txt                        # Allow: /
curl -s  https://errasynth.pages.dev/version.json                      # url 是 https://errasynth.pages.dev/
curl -sI https://errasynth.pages.dev/assets/og.png | grep -i content-type
curl -s  https://errasynth.pages.dev/assets/og.png -o og.png           # 再核 1200x630
```

| 你以为的 | 实际是什么 |
|---|---|
| `_headers` 是个能被下载的文件 | Pages 只把它当配置读，**不对外提供**；`/_headers` 返回的是首页 HTML |
| 两条规则各写一份 `Cache-Control`，细的那条更「优先」 | Cloudflare 的规则是**叠加**的，同名头的值用逗号拼起来：实测拿到 `public, max-age=604800, public, max-age=0, must-revalidate` —— 自己跟自己打架 |
| 同一个安全头写两遍没关系 | 响应里真的出现两遍（`x-frame-options` ×2、`referrer-policy` ×2），安全扫描器当成脏头报错 |
| 访问不存在的路径会 404 | 没有 `404.html` 时，Pages 拿 `index.html` + **200** 兜底，乱敲的 URL 全部落在首页 |

修法是让共享头只出现一次：`/*` 里放安全头 + HTML 的 `Cache-Control`，资产规则先用
`! Cache-Control` 把它**摘掉**再设自己的值（`!` 是官方语法）。`deploy.py` 现在会在
打包前自检「同一个头名有没有出现在两条规则里」，重复了就直接 `FAIL`，不会再把脏头发上线。

### 方式 B：命令行（可脚本化，适合以后接进发版流程）

```bash
npx wrangler@latest login
npx wrangler@latest pages deploy site/_dist --project-name errasynth --branch main
```

⚠️ 两个坑：
- `wrangler login` 要开浏览器做 OAuth；公司网络走代理时先确认能到 `dash.cloudflare.com`
- 免交互场景（CI）用 `CLOUDFLARE_API_TOKEN=... ` 环境变量代替 login

### 本地先自己看一眼

```bash
cd site/_dist && python -m http.server 8793
# 浏览器开 http://127.0.0.1:8793/
```

`_headers` 被当成普通文件返回是正常的 —— 那是给 Cloudflare 读的，本地服务器不懂它。

---

## 域名：什么时候买、在哪买

**先不买也没关系。** `errasynth.pages.dev` 今天可用，等确认「这个项目要长期对外」再买。

真要买，看这张表：

| 注册商 | `.com` 年费（大约） | 适合 | 注意 |
|---|---|---|---|
| **Cloudflare Registrar** | ≈ 成本价，$10 上下 | 已经用 Pages | **只能注册 Cloudflare 支持的 TLD**；注册后 DNS 必须在 Cloudflare |
| 腾讯云 / 阿里云 | 首年 60–70，续费 85 上下 | 以后要走国内机房 | 境内注册商要实名；域名本身不强制备案 |
| Porkbun / Namecheap | $11 上下 | 不想被某一朵云绑住 | 付款要外卡或 PayPal |

在 Cloudflare 买最省事：**买完就是 Cloudflare DNS，Pages 里点 Custom domains 直接加，
HTTPS 自动签**，不用手动配 CNAME。

要买的话：`errasynth.com` → 项目 → **Custom domains** → **Set up a domain** → 填域名 → 按提示下一步。

> 价格是 2026-10 的量级，**以注册商页面为准**，别拿这张表当报价。

---

## 每次改完网站，发版就三步

```bash
python site/build.py                 # 1. 校验数字，渲染 HTML
python site/deploy.py                # 2. 整理出 _dist/
npx wrangler@latest pages deploy site/_dist --project-name errasynth   # 3. 上传
```

或者只跑第 2 步然后把 `_dist` 拖进控制台。`site/_dist/` 已进 `.gitignore`（它是派生物）。

---

## 分享卡（`og:image`）—— 发群前唯一必须补的东西

微信 / QQ / X / Discord 抓链接时要一张 **1200×630** 的图，没有就渲染成白板。
内测邀请几乎全在群里传，所以这张图就是广告本身。

它不是画出来的，是从 `site/og.template.html` 截图来的 —— 配色、字体、阴影和两个页面同一套：

```bash
python site/build.py
chrome --headless=new --disable-gpu --hide-scrollbars --force-device-scale-factor=1 \
       --window-size=1200,630 --screenshot=site/assets/og.png \
       file:///<repo>/site/og.html
```

新标签页自己会带一张白边，所以 `--force-device-scale-factor=1` 和 `--hide-scrollbars` 都要给，
否则出来的不是正好 1200×630。

三条硬要求，都已在脚本里挡住：

| 要求 | 为什么 | 谁在挡 |
|---|---|---|
| **绝对 URL** | 微信/QQ 不解析相对路径，写 `/assets/og.png` 就是白卡 | `build.py` 校验 `site_url` 必须是 https 裸域 |
| **正好 1200×630** | 平台按 1.91:1 裁，尺寸不对会被切 | `deploy.py` 读 PNG 头核对 |
| 图真的存在 | 404 的分享卡比没有更糟，它占着位置但空着 | `deploy.py` 从 `og:image` 反推路径来复制 |

改 `facts.json` 的 `site_url` 一处，两个页面的 `og:url` / `og:image` 同时跟着变。

⚠️ **抓取缓存**：微信对抓过的链接会缓存卡片，改完图重新发同一个 URL 可能还是旧的。
要么等几小时，要么在群里发带查询串的链接（`.../?v=2`）让抓取器当成新链接。

## 发群之前还剩的两件事

1. **`robots.txt` 现在是 `Allow: /`**（2026-12-13 进 public 档时改的）。
   退回内测就跑 `deploy.py`（默认 beta），它会写回 `Disallow: /`，不用手改。
   注意：从 `Disallow` 改成 `Allow` 之后，搜索引擎收录要几天才开始，别指望当天见效。
2. **分发二进制 = GPLv3 §6 义务** —— 随包给出对应源码或书面报价。
   站点本身不托管二进制（下载区链的是 GitHub Release 的同名资产），所以站点这一侧的履约
   就是「把源码包放在同一页 Release 上」，已经做了；**群里转发安装包仍然由发的人在履约**。

---

## 到底要花多少钱

> 2026-10 的量级，**以各家官网当前价为算**，别拿这表当报价。

先算体量：QQ 群里 100 人、每人下 3 次、每次 23 MB ⇒ **一年不到 7 GB 流量**。
这个数字决定了下面几乎所有项目都落在免费额度里。

| 项 | 免费额度够吗 | 什么时候真会花钱 |
|---|---|---|
| 静态托管（HTML/CSS/图） | **够**，Pages 请求与带宽都不限量 | 基本不会 |
| 安装包存储 | **够**，R2 送 10 GB，一个 23 MB 的包能存 400+ 版 | 存满 400 个版本以后 |
| 下载流量 | **够**，R2 的**出口流量免费**（这是它和 S3/OSS 最大的区别） | 不会 |
| HTTPS 证书 | **够**，自动签自动续 | 不会 |
| 域名 | **不够** | **每年 60–90 元** |

⇒ **真正要掏钱的只有域名，一年不到一百块。** 其余全部落在免费额度内。

### 三种买法的年成本

| 方案 | 年成本 | 折腾程度 |
|---|---|---|
| **Cloudflare 域名 + Pages + R2** | **≈ 75 元** | 一个账号管完，无账单、无证书、无续费陷阱 |
| 国内：域名 + 腾讯云 COS/CDN | 60 + 存储 ~15 + 流量几块 ≈ **100–150 元** | 要备案（7–20 天，一次性）；速度国内最好 |
| 买云服务器自己搭 Nginx | 轻量 2核2G 首年 ~70，**续费 200+** | 要自己配证书、被扫、被打、系统更新 |

> 国内那行的「流量几块」是按**一年 7 GB** 算的。它在腾讯云是**后付费、按 GB 线性增长**的 ——
> 流量涨 100 倍，账单也涨 100 倍，没有自然的上限。下一节把单价摊开。

### 「流量账单」到底指什么

国内云（腾讯云/阿里云）的计费是**后付费、按量、按 GB**，每个月四笔：

| 计费项 | 腾讯云刊例价 | 说明 |
|---|---|---|
| 存储 | 标准存储 **0.118 元/GB/月**（大陆） | 存一个 23 MB 的包忽略不计 |
| **外网下行流量** | **0.5 元/GB**（成渝）/ **0.6 元/GB**（北上广等） | **用户每下载 1 GB 就记一笔，这是「流量账单」的主角** |
| 入流量 | 免费 | 上传不收钱 |
| CDN 流量（若套 CDN） | 大陆 **0.21 元/GB**（月 0–2 TB 档） | 比 COS 直出便宜，但多一层配置 |

出处：<https://buy.cloud.tencent.com/price/cos>、<https://cloud.tencent.com/document/product/228/75562>（2026-10 查得）。

**按你 7 GB/年 的体量算：7 × 0.6 ≈ 4 元/年。** 所以正常运营时这笔钱可以忽略 —— 前面那张表
写的「流量几块」就是这个意思。

**真正的风险不是单价，是没有上限。** 后付费意味着用多少记多少：

| 情形 | 流量 | COS 直出（0.6 元/GB） | 套 CDN（0.21 元/GB） |
|---|---|---|---|
| 群里 100 人 × 3 次 | 7 GB | 4 元 | 1.5 元 |
| 被论坛推荐，2000 次下载/月 | 46 GB | 28 元 | 10 元 |
| **链接被人恶意刷 / 一次「免费送」活动** | **2 TB** | **1200 元** | **420 元** |

最后一行就是「不想折腾」和「按量计费」冲突的地方：**你什么都不做，账单也会自己涨。**
（COS 本身没有费用封顶；CDN 可以设用量封顶，但那是另一项要配的东西。）

对比 Cloudflare R2：**出口流量不计费**。被刷的最坏结果是限速或被警告，不是收到一张四位数账单。
这才是前面说「R2 出口流量免费」为什么值钱 —— 值的不是那 4 块钱，是**没有那张会跳的账单**。

### 国外用户能不能访问腾讯云

能，但三个档次的体验和价钱完全不同：

| 做法 | 境外用户体验 | 单价 |
|---|---|---|
| COS 存大陆 + 大陆 CDN | 能开，但跨境调度到大陆节点，**慢、易断** | 大陆价 |
| 另开境外加速域名（8 个计费大区） | 正常 | 北美/欧洲 **0.31**、亚太 1 区 **0.46**、亚太 2 区 **0.55** 元/GB |
| COS 全球加速 | 正常 | 大陆↔海外 **1.25 元/GB** |

境外流量单价是大陆的 1.5–2.6 倍，而且「境外加速」要单独开通配置。

⇒ 如果国外的合成器圈也要能用（GitHub / Reddit / KVR 发链接时必然遇到），
**Cloudflare 的全球 anycast 更省事**：一个 `pages.dev` 全球都走就近节点，境外流量照样 0 元。
国内速度它不如腾讯云，但它不需要你为「多一个地区」多配一样东西。

### 三个别花冤枉钱的地方

1. **不需要买服务器。** 静态站没有后端，买 VPS/轻量/虚拟主机只会给自己找一台需要维护的机器。
   这是「不懂但想一次到位」最容易踩的坑。
2. **不要为了国内速度买「CDN 套餐」。** 你这点流量，CDN 计费省不出钱，反而多一层配置。
3. **首年便宜的域名，看续费价。** 常见首年 63、续费 95 —— 三年下来比 Cloudflare 成本价贵。
   Cloudflare Registrar 按成本价续，不搞首年促销，**省的是未来的比价时间**。

### 如果哪天想「彻底不用管」

Cloudflare 这套已经是最接近的状态：没有服务器要打补丁、没有证书要续、没有带宽账单会跳。
唯一每年要做的事是**域名续费**（开自动续费即可）。
