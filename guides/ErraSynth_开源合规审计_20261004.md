# ErraSynth 开源合规审计

**日期**：2026-10-04 ｜ **审计对象**：main @ `de176f8`（+ `D:/vital`、`serum-synth/{vital-src,JUCE}`）
**起因**："这个项目基本基于 vital，开源发布会不会有法律风险"
**性质**：基于**许可证原文**与**公开法律资料**的技术核查。**不是法律意见**；涉及商业化的决策请找律师。

---

## 结论（先看这张）

| # | 事项 | 判定 | 严重度 | 修起来 |
|---|---|---|---|---|
| 1 | 发布包不含任何许可证文本、无源码指向 | **确定违规**（GPLv3 §4/§6） | **高** | 零成本，改 `pack-release.sh` |
| 2 | 字体许可证文本缺失（OFL/Apache 要求嵌二进制也随附） | **确定违规**（已自知未修） | 中 | 零成本，加 2 个 txt |
| 3 | **Serum 预设导入**（Xfer EULA 明文禁止逆向） | **灰度** · 商业风险实在 | **中高** | 见 §三 |
| 4 | `vital-src` 快照不在仓库内，但构建硬依赖它 | **对应源码不完整**（GPLv3 §6） | 中 | 纳入仓库或提供归档 |
| 5 | `resources/icons/vital_*.svg`（Vital 商标）编入二进制 | 商标灰区 | 低中 | ⚠️ **本条结论有误，见文末更正** —— 不能直接删，删了构建即挂 |
| 6 | JUCE 的 18 项第三方依赖许可未随附 | 文档缺失 | 中低 | 拷一份 `LICENSE.md` |
| 7 | `wasmtime.lib`（84 MB）不入库 | 文档缺失（公开可获取） | 低 | README 注明版本+地址 |
| 8 | VST2 SDK 头需用户自备 | **正确做法** | — | 保持现状 |

**一句话**：**基础授权链是站得住的**（vital GPLv3 + JUCE 8 AGPLv3 + VST3 SDK GPLv3 组合合法，有 FSF 官方依据）；**真正的问题是"该给的东西没给"**（许可证文本、对应源码），其中**最需要你自己拿主意的是 Serum 那一块**。

---

## 一、许可证链：成立，但 README 有三处该改口

### 实测的三份许可

| 组件 | 位置 | 许可 | 证据 |
|---|---|---|---|
| vital 引擎 | `D:/vital`（= `vital-src` + patch） | **GPLv3** | `serum-synth/vital-src/LICENSE` 35,149 B = GPLv3 全文 |
| JUCE 框架 | `serum-synth/JUCE`（8.0.6） | **AGPLv3** 或商业 | `JUCE/LICENSE.md`："dual-licensed under the AGPLv3 and the commercial JUCE licence" |
| VST3 SDK | JUCE 内 vendored | **GPLv3** / Steinberg 专有 | `JUCE/LICENSE.md` 依赖清单："VST3 … (Proprietary Steinberg VST3 License/GPLv3)" |
| zstd | `Source/third_party/zstd/` | BSD/GPLv2 双轨 | 自带 `LICENSE` + `ZSTD_LICENSE` ✅ |
| wasmtime | `third_party/wasmtime/` | Apache 2.0 + LLVM 例外 | 自带 `LICENSE` ✅ |

### ⚠️ 关键事实：JUCE 8 不是 GPLv3，是 AGPLv3

JUCE 7 是 GPLv3，**JUCE 8 换成了 AGPLv3**。JUCE 官方（论坛 ID `t0m`，JUCE 开发者）原话：

> "Yes, we have also moved from the GPLv3 to the AGPLv3, which will only impact people who are providing remote services using JUCE under the GPLv3 licence but not also making their source code public."

### 那 GPLv3 + AGPLv3 混用合法吗？—— **合法**

GPLv3 **§13 "Use with the GNU Affero General Public License"**（本仓库 `LICENSE` 第 13 条）原文：

> "Notwithstanding any other provision of this License, you have permission to link or combine any covered work with a work licensed under version 3 of the GNU Affero General Public License into a single combined work, and to convey the resulting work. The terms of this License will continue to apply to the part which is the covered work, **but the special requirements of the GNU Affero General Public License, section 13, concerning interaction through a network will apply to the combination as such.**"

FSF 官方 FAQ 也直接回答了这个问题：

> "In what ways can I link or combine AGPLv3-covered and GPLv3-covered code? — **Each of these licenses explicitly permits linking with code under the other license. You can always link GPLv3-covered modules with AGPLv3-covered modules, and vice versa.**"

⇒ **vital(GPLv3) + JUCE8(AGPLv3) + VST3 SDK(GPLv3) 的二进制，组合是允许的**。我一开始怀疑"AGPL 与 GPL 不兼容"，**这条是错的**——§13 就是为这个场景写的。

### 但代价是：整体**继承 AGPLv3 §13 的网络条款**

含义：**任何通过网络向用户提供 ErraSynth 服务的人，必须向那些用户提供源码**。

- 桌面插件、本地 standalone：**不触发**（用户操作的就是自己机器上的副本，不构成"通过网络交互"）
- AI 页 + `ControlServer`（`127.0.0.1` 本地环回）：**不触发**（用户即操作者本人）
- **但如果有人把它做成在线服务 / 云端可访问的音源**：**必须给用户源码**

### ⇒ README 该改的三处

现在 `README.md` 写的是：

> "**everything here — ErraSynth's own code plus the embedded engine — is under the same GPLv3**, and **nothing in the repo is offered under a different or more permissive license**"

| 问题 | 应改成 |
|---|---|
| 说"整体 GPLv3" | "整体 GPLv3，**并因内嵌 JUCE 8 而同时受 AGPLv3 §13 网络条款约束**" |
| 说"nothing under a different license" | **不准确** —— JUCE 8 是 AGPLv3，字体是 OFL/Apache，wasmtime 是 Apache 2.0 |
| 只列了 2 个第三方目录 | 应补 JUCE 及其 18 项依赖、wasmtime、zstd |

---

## 二、确定违规：两份"该给没给"的东西

### 缺口 1：发布包零许可证文本 🔴

实测 `releases/ErraSynth_v0.4.0_de176f8_2026-10-03/` 的**全部内容**：

```
README.txt   VERSION.txt   Standalone/ErraSynth.exe   VST/ErraSynth.dll   VST3/ErraSynth.vst3
```

- **没有 LICENSE**（`ls LICENSE*` → No such file）
- `README.txt` 是纯安装说明，**零许可证内容**
- `VERSION.txt` 里 `source:` 写的是 **本地绝对路径** `/c/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth` —— 对外人毫无意义
- `pack-release.sh` 只 `cp` 三个产物 + 硬编码两段文本，**从不拷 LICENSE**

**GPLv3 §6 要求**：分发二进制时必须 (a) 附带对应源码，或 (b) 附带有效期内的书面提供承诺，或 (c) 从同一地点提供等价访问。**目前一条都不满足。**

同理，**OFL 1.1 明确要求"Font Software 嵌入二进制"也要随附许可文本**（Lato/Montserrat 已编译进 dll）。

### 缺口 2：字体许可文本从没进过仓库 🟠

`resources/fonts/README.md` **自己就写了这个 gap**（做得很诚实）：

> "Nothing in this repo contains the Apache 2.0 or the OFL 1.1 text, and both licences require the text to be distributed with the font… **make sure both end up inside the release packages as well as in the repo**."

仓库里 git 跟踪的许可证文件**只有 4 个**：`LICENSE`、`Source/third_party/zstd/LICENSE`、`.../ZSTD_LICENSE`、`third_party/wasmtime/LICENSE`。

**缺**：OFL.txt、Apache-2.0.txt、JUCE 的 `LICENSE.md`（+其 18 项依赖）。

---

## 三、Serum 导入：真正的风险在这儿

### 3.1 Xfer 的 EULA 原文（明文禁止）

从公开引用中拿到的 **Xfer Serum EULA** 条款：

> **(c) Licensee is prohibited from reverse engineering, decompiling, translating, disassembling, deciphering, decrypting, or otherwise attempting to discover the source code of this material.**

我们的实现：
- `Source/FxpImporter.h`（Serum 1 `.fxp`）、`Source/Serum2Importer.h`（Serum 2 `.SerumPreset`）
- `Source/SerumTables.h` —— **299 个 Serum 参数名**（`kParamNames[]`：`"MasterVol"`, `"A Vol"`, `"A KOCT"` …）

### 3.2 但我们有两个**实打实的有利事实**

**① 格式没有加密 —— 不构成"规避技术措施"**

`Serum2Importer.h` 头部注释写明了容器格式：

```
"XferJson\0" + uint64(JSON 长度) + JSON + uint32(解压后大小) + uint32(编码, 2==zstd) + zstd 帧包 CBOR
```

**只是 zstd 压缩 + CBOR**，两个都是公开标准。**没有加密、没有混淆、没有认证握手、没有代码签名。**

⇒ 美国 DMCA §1201 的反规避、以及中国《著作权法》第 49 条的"避开技术措施"，**前提是存在"有效控制访问的技术措施"**。压缩是效率手段，不是访问控制（zstd 谁都能解）。**这一条基本不适用** —— 这是本次审计里最有价值的发现之一。

**② 参数表是从 GPLv3 项目移植的，不是直接从 Serum 提取的**

`SerumTables.h` 头注释：

> "Transplanted from the serum2vital tables **(GPLv3, Ben Tesser)** -- serum_params.py / serum1.py / mapping.py / serum_tables.py."

⇒ 许可链是 **GPLv3 → GPLv3**，干净。但**不能消除源头风险**（如果上游侵权，传染下来）。

### 3.3 法律框架的实际形状

| 层面 | 状况 |
|---|---|
| **DMCA 反规避** | **不适用**（无 TPM，见 3.2①） |
| **DMCA §1201(f) 互操作例外** | 反向工程**文件格式**以实现互操作，在美判例（Sega v. Accolade、Google v. Oracle）与 §1201(f) 下有辩护空间 |
| **合同层（Xfer EULA）** | **这才是主要风险**。EULA 约束的是"Licensee"（买了 Serum 的人）。若逆向者是持有 Serum 许可的人 → **个人违约**；未购买者不直接受该合同约束。但**法院已多次执行 mass-market EULA 的 no-reverse-engineering 条款，即便 fair use 本可允许** |
| **商业秘密** | **不适用** —— 格式已通过用户手里的预设文件公开，不构成"秘密" |
| **商标** | 描述性使用（"imports Serum presets"）通常可接受；**产品名/域名/logo 里出现 "Serum" 就有混淆风险** |

### 3.4 我的判断

**不是"会不会被起诉"，而是"要不要冒收到律师函的风险"。**

- **个人、非商业、开源**：Xfer（Steve Duda）历史上对个人项目态度宽松，被发难的**实际概率低**（论坛上他对"用 Serum 做采样包"明确说"you're in the clear"）。但他的宽松回答**针对的是"用 Serum 生成内容"，不是"逆向格式做竞品"** —— 后者没见他表过态。
- **一旦商业化 / 上架 / 成立公司**：风险性质完全变化。有收入 → 对方有损害赔偿的动力；有实体 → 有可起诉的对象。
- **最敏感的其实是 Serum 2**：`.fxp`（Serum 1）是标准 VST 预设容器，互操作性辩护强；**`.SerumPreset` 是 Xfer 新做的自有格式**，逆向它更像"针对新品"。

### 3.5 如果要继续做，五条降低风险的动作

1. **品牌红线**：产品名、域名、logo、宣传语里**不出现 "Serum"**；功能描述用描述性写法（"imports Xfer Serum preset files"），并**加免责声明**："ErraSynth is not affiliated with, endorsed by, or sponsored by Xfer Records. 'Serum' is a trademark of Xfer Records."
2. **README 里点明互操作性质**：写明"解析的是公开的 zstd+CBOR 容器，未使用 Xfer 的任何代码/未绕过任何保护措施" —— **留下证据链**。
3. **不要宣传成"Serum 替代品/克隆"** —— 蹭品牌是最容易被发函的姿势。
4. **不要为这个功能收钱 / 接受定向捐赠** —— 保持"非商业个人项目"的定性。
5. **要商业化就先问律师**：重点问"格式互操作在贵司法辖区的边界"，以及是否需要事先取得 Xfer 的书面许可。

---

## 四、不需要担心的（澄清几个常见误解）

| 担心 | 实际情况 |
|---|---|
| "基于 vital 就有法律风险" | **没有**。vital 是 GPLv3，**就是允许你 fork 的**。GPL 的代价是开源，你已经开源了 |
| "AGPL 与 GPL 不兼容" | **错**。两者**互相显式允许链接**（FSF FAQ + GPLv3 §13 原文） |
| "改了 vital 源码会不会侵权" | **不会**。GPLv3 允许修改，我们**分发了 patch**（`patches/vital-errasynth.patch`，196 KB）—— 方向是对的 |
| "用了 vital 的编辑器代码" | **允许**，同属 GPLv3。自研 UI 与 vital UI 都编译进去也无妨 |
| "分发了 vital 的预设/wavetable" | **没有**。实测仓库与 `resources/` 内**零** `.vital` / `.vitaltable` 文件 ⇒ 遵守了 vital "不得分发免费版预设"那条禁令 ✅ |
| "连了 vital.audio 的账号服务" | **没有**。grep `vital.audio` 只命中 2 处 wavetable 的 `clm ` 注释字符串，**无网络调用** ⇒ 遵守了禁令 ✅ |
| "上架 App Store 会被卡" | 那是 vital 的 iOS 禁令；ErraSynth 是 Windows 桌面，**不涉及**。但将来做移动版要注意 |

---

## 五、整改清单（按投入/收益排序）

### 🔴 P0 — 当天可做完，零争议

| # | 动作 | 落点 |
|---|---|---|
| 1 | 发布包里加 `LICENSE`（GPLv3 全文）+ `NOTICE.md` + **公开源码地址** | 改 `pack-release.sh`：`cp LICENSE "$DIR/"` |
| 2 | `VERSION.txt` 里的本地绝对路径改成 **commit + 公开仓库地址** | `pack-release.sh` |
| 3 | 加 `resources/fonts/OFL.txt` + `Apache-2.0.txt`，并拷进发布包 | 新建 2 文件（文本可从 openfontlicense.org / apache.org 取） |
| 4 | 拷 `JUCE/LICENSE.md` 进发布包（它已含 18 项依赖的完整清单） | `pack-release.sh` |
| 5 | ~~删 `resources/icons/vital_{ring,v,word,word_ring}.svg`（代码零引用，纯商标资产）~~ ⚠️ **执行时受阻：不能删，见文末更正** | 4 个文件 |

**执行状态（2026-10-04 21:35，commit `92a0bd0`）**：第 1–4 项已落地；第 5 项**未做且不应按原文做** —— 见文末「更正」。

### 🟠 P1 — 本周

| # | 动作 | 说明 |
|---|---|---|
| 6 | **README 改口**：GPLv3 **+ AGPLv3 §13 网络条款**；删掉"nothing under a different license" | 见 §一 |
| 7 | **把 `vital-src` 快照纳入仓库**（或发布一个带校验和的归档 + 明确 URL） | 否则 clone 下来**构建不了**，违反 §6"对应源码"（SFLC 指南明确要求含编译脚本与支持库） |
| 8 | `wasmtime.lib` 在 README 里注明**精确版本 + 下载地址 + 校验和** | 它被 `.gitignore` 的 `*.lib` 排除，但构建硬依赖 |
| 9 | README 加 **Serum 免责声明 + 商标归属**（§3.5 第 1、2 条） | |

### 🟡 P2 — 发布前

| # | 动作 |
|---|---|
| 10 | Serum 那块：决定"继续 / 限 Serum 1 / 暂停"（这是**产品决策**，不是技术问题） |
| 11 | 建立 `NOTICE.md` 统一列出：vital(GPLv3) / JUCE 8(AGPLv3) / VST3 SDK(GPLv3) / wasmtime(Apache-2.0) / zstd(BSD) / 5 字体(OFL+Apache) / **serum2vital 来源表(GPLv3)** |
| 12 | 若要商业化：找律师过一遍，重点问 Serum 互操作边界 |

### ✅ 已经做对的（保持）

- `LICENSE` = GPLv3 全文，`README` 主动解释传染性来源
- **VST2 SDK 头不入库**（`.gitignore` + README 说明 Steinberg 禁止再分发）—— 这是标准正确做法
- zstd / wasmtime 自带 `LICENSE`
- `third_party/vital-errasynth.patch` **完整覆盖 `D:/vital`**（本次实测：`vital-src` + patch 应用后 `diff -rq` 对 `D:/vital/src` **输出为空**）—— 记忆里那条"`synth_section.h` 漏记"的旧缺陷**已修好**
- `resources/fonts/README.md` 从字体 `name` 表读授权、比 md5 —— 这个严谨度超出一般项目

---

## 附录：本次核查的命令与证据

| 事实 | 核查方式 |
|---|---|
| vital 四条禁令原文 | `cat serum-synth/vital-src/README.md` |
| vital LICENSE = GPLv3 | `md5sum` 对比 `vital-src/LICENSE` 与 main `LICENSE`（均 35,149 B） |
| JUCE 8 = AGPLv3 | `cat serum-synth/JUCE/LICENSE.md`；官方论坛 `[ARCHIVED] JUCE 8 EULA` 帖 |
| GPLv3 §13 原文 | `awk '/^ *13\. Use with the GNU Affero/,/^ *14\./' LICENSE` |
| AGPL/GPL 可互链 | FSF FAQ `#AGPLGPL`：*"You can always link GPLv3-covered modules with AGPLv3-covered modules"* |
| 发布包无 LICENSE | `find releases/ErraSynth_v0.4.0_de176f8_2026-10-03 -type f` |
| 字体许可缺失 | `cat resources/fonts/README.md`（其"To finish this"段） |
| 仓库内许可证文件仅 4 个 | `git ls-files \| grep -iE "LICENSE\|COPYING\|NOTICE\|OFL\|Apache"` |
| `vital-src` 不在仓库 | `git ls-files \| grep -c vital-src` → 0；无 `.git` |
| 补丁完整性 | `vital-src` + `patch -p1` → `diff -rq --strip-trailing-cr <out>/src /d/vital/src` → **空** |
| Serum 2 格式无加密 | `head -35 Source/Serum2Importer.h` |
| 参数表来源 GPLv3 | `head -15 Source/SerumTables.h` |
| vitality.audio 零调用 | `grep -rn "vital.audio" Source/ /d/vital/src` → 仅 2 处注释字符串 |
| Xfer EULA (c) 条 | Xfer 官方论坛/KVR 公开引用的 EULA 文本 |
| 逆向工程法律边界 | ipwatchdog.com《Reverse Engineering and the Law》；EFF Coders' Rights FAQ |

---

## 更正（2026-10-04 21:35，执行 P0 时发现）

**P0 第 5 项「删 4 个 `vital_*.svg`」是错的，不能执行。**

原文判据是"代码零引用"，但当时 grep 的范围只有 `opensynth/Source`、`opensynth/CMakeLists.txt`、`resources/` —— **引用根本不在 opensynth 里，而在引擎侧的 `D:/vital`**：

| 位置 | 内容 |
|---|---|
| `D:/vital/src/interface/look_and_feel/paths.h:34` | `Paths::vitalRing()` → `BinaryData::vital_ring_svg` / `vital_ring_svgSize` |
| `paths.h:41` | `Paths::vitalV()` → `BinaryData::vital_v_svg` |
| `paths.h:48` | `Paths::vitalWord()` → `BinaryData::vital_word_svg` |
| `paths.h:52` | `Paths::vitalWordRing()` → `BinaryData::vital_word_ring_svg` |
| `.../editor_sections/header_section.cpp:125` | `logo_button_->setPaths(Paths::vitalV(), Paths::vitalRing())` |
| `.../editor_sections/synth_section.h:115-116` | `logo_letter_ = Paths::vitalV(); logo_ring_ = Paths::vitalRing();` |

实测：`git rm` 这 4 个文件后构建立刻失败 ——
`D:/vital/src/interface/look_and_feel/paths.h(34): error C2039: "vital_ring_svg": 不是 "BinaryData" 的成员`（16 个 `error C`，`ninja: build stopped`，`exit=2`，59 秒即停）。已 `git restore` 恢复，重新构建 `exit=0`。

**可行的三条路**，没有一条是"零成本删文件"：

1. **保留**（当前状态）。走自研 UI（`ERRA_SYNTH_OFFICIAL_UI=OFF`）时这些 logo 根本不绘制，只是符号必须存在才能编过；商标风险限于"二进制里含 upstream 的 logo 图形"，与"拿 vital 的名字当产品品牌"是两件事。
2. **连 vital 源码一起改**：把 `paths.h` 那 4 个函数改成返回空 `Path`，并把这处改动写进 `patches/vital-errasynth.patch`（即扩大补丁覆盖范围），再删文件。
3. **换内容而不是删文件**：保持文件名与符号名不变，把 4 个 svg 的内容替换成 ErraSynth 自有标记或空白 —— 零源码改动、零补丁改动，但需要一张替换用的图形。

**教训（已写进项目记忆）**：判"某资源是否被引用"时，搜索范围**必须包含 `D:/vital`（引擎源码）**，不能只搜 `opensynth/`。这与本项目"布局真源有两份"是同一类陷阱 —— 代码横跨两棵树。

**另一处连带更正**：删 `resources/` 下任何文件后，`C:/osb` **必须 reconfigure**。`CMakeLists.txt:233-236` 的 `ERRA_SYNTH_RESOURCES` GLOB **故意不带 `CONFIGURE_DEPENDS`**（注释理由是字体很少变），所以 `build.ninja` 与生成的 `BinaryData*.cpp` 仍引用已删文件，下次构建会直接失败。强制办法：`touch CMakeLists.txt`（内容不变，`git status` 不显示）。

---

**免责**：本文件是技术层面的许可证事实核查，不是法律意见。涉及商业化、上架或公司实体的决策，请咨询执业律师。
