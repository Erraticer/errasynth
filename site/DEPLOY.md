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
python site/deploy.py            # 根页 = 内测页（wip.html）
# 发布之后换成：
python site/deploy.py --root release   # 根页 = 落地页（index.html）
```

它做四件事：跑一遍 `build.py`、把选中的页面复制成 `_dist/index.html`、
**只**复制被引用的图片（孤儿截图不传）、写 `_headers` 与 `robots.txt`。
产出 `_dist/` ≈ **0.55 MB / 10 个文件**。

### 方式 A：控制台拖拽（不需要 Node、不需要 token）

1. <https://dash.cloudflare.com> → **Workers & Pages** → **Create** → **Pages**
   → **Upload assets**
2. 项目名填 `errasynth`（决定子域：`errasynth.pages.dev`）
3. 把 **`site/_dist/` 里的东西**（`index.html`、`assets/`、`_headers`、`robots.txt`）
   拖进去 —— ⚠️ **拖里面的内容，不要拖 `_dist` 这个文件夹本身**，
   否则根路径会变成 `/_dist/`，`/` 打不开
4. Deploy，得到 `https://errasynth.pages.dev`

以后每次更新重复 1–4（同一个项目，选 **Create new deployment**）。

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

## 发群之前还剩的三个坑

1. **没有 `og:image`** —— 微信/QQ 里发链接抓出来是白板，内测邀请基本都在微信和 QQ 里传，
   这张 1200×630 的图比什么都值。**这是发群前唯一值得先补的东西。**
2. **`robots.txt` 现在是 `Disallow: /`** —— 内测阶段故意不让搜索引擎收录。
   `deploy.py --root release` 会自动改成 `Allow: /`，不用手改。
3. **群内分包 = 分发二进制** —— GPLv3 §6 要求随包给出对应源码或书面报价。
   站点本身不放二进制，所以站点不触发这一条；**群里发安装包触发**。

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

### 三个别花冤枉钱的地方

1. **不需要买服务器。** 静态站没有后端，买 VPS/轻量/虚拟主机只会给自己找一台需要维护的机器。
   这是「不懂但想一次到位」最容易踩的坑。
2. **不要为了国内速度买「CDN 套餐」。** 你这点流量，CDN 计费省不出钱，反而多一层配置。
3. **首年便宜的域名，看续费价。** 常见首年 63、续费 95 —— 三年下来比 Cloudflare 成本价贵。
   Cloudflare Registrar 按成本价续，不搞首年促销，**省的是未来的比价时间**。

### 如果哪天想「彻底不用管」

Cloudflare 这套已经是最接近的状态：没有服务器要打补丁、没有证书要续、没有带宽账单会跳。
唯一每年要做的事是**域名续费**（开自动续费即可）。
