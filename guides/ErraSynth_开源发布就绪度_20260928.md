# ErraSynth 开源发布就绪度报告
> 📌 文档标注 · 适用任务：主控 + 全部参考；发布阻塞项清单

> 日期：2026-09-28
> 前提变更：**用户确认 ErraSynth 是要开源发布、且免费的**
> 方法：只读核查（`git ls-files` / LICENSE 检索 / 三方许可 / 敏感信息扫描）
> 结论先行：**GPLv3 不是障碍，反而是正确选择。但发布前有 3 个必须处理的硬阻塞。**

---

## 0. 结论

| 项 | 判定 |
|---|---|
| **GPLv3 路线** | ✅ **完全正确**，无需改。免费开源项目用 GPLv3 是自然结果 |
| **VST2 SDK 分发** | ✅ **已正确处理**（`.gitignore` 排除 + README 说明） |
| **敏感信息** | ✅ **扫描通过**（无密钥、无硬编码用户名路径） |
| **LICENSE 文件** | ❌ **缺失** —— README 写了 GPLv3，但仓库根没有 `LICENSE` |
| **改名遗留** | ❌ **17 个文件仍写着 OpenSynth** |
| **字体许可** | ⚠️ **未标注** —— 5 个字体、0 个许可文件 |

> **一句话**：技术上已经准备好了；**法律文书和收尾工作没做完**。

---

## 1. ★ GPLv3：不是妥协，是路线的一部分

我上轮把它列为"张力"，**在"要开源 + 免费"的前提下这个判断要撤销**。

### 链条是干净的

```
vital (GPLv3, © Matt Tytel)
      ↓ 编译进来 + 14 个补丁
ErraSynth 的完整二进制 = vital 引擎代码 + 补丁 + 自研 UI + 自研转换器
      ↓
⇒ 整个产物必须是 GPLv3        ← 传染是必然的，且你本来就想开源
```

**GPLv3 给你的实际好处**（对开源+免费项目）：

| 好处 | 说明 |
|---|---|
| **合法** | 用 vital 的唯一合法方式（除重写引擎） |
| **合规成本为零** | 你本来就要公开源码，GPL 的义务正好是你想做的事 |
| **防闭源白嫖** | 别人 fork 你的也必须开源 —— `README.md:7` 已经写明这个意图 |
| **与 vital 生态一致** | vital 本身是 GPLv3，没有许可证摩擦 |

**唯一要注意的是**：不能同时提供"闭源商业版"。如果以后想做付费版，那才是问题 —— 但你现在明确了"免费"。

---

## 2. 硬阻塞 #1：**没有 LICENSE 文件**

`README.md:7` 写着 `GPLv3, because vital is GPLv3.`，但仓库根：

```
$ ls LICENSE* COPYING*
（无输出）
```

**这在法律上是"未声明许可"**。GitHub 上会被标成 "no license"，而"无许可"= **默认保留所有权利** —— 别人**不能合法使用/修改/分发**你的代码，即使你 README 里写了 GPLv3。

> **GPL 的完整要求还包括**：分发时必须随附许可证全文 + 版权声明。

### 要做的

1. 加 `LICENSE` 文件 = **GNU GPL v3 全文**（从 `gnu.org/licenses/gpl-3.0.txt` 取）
2. README 补版权行：
   ```
   ErraSynth is free software: you can redistribute it and/or modify it under
   the terms of the GNU General Public License as published by the Free Software
   Foundation, either version 3 of the License, or (at your option) any later version.

   Copyright (C) 2026 Erraticer
   ```
3. 每个源文件头部本应有 GPL 声明头（vital 的文件自带；**你的 `Source/*` 和 `Source/ui/*` 没有**）

> **判断**：第 1、2 项是**必须**。第 3 项是**最佳实践**（GPL 建议但不强制在每个文件），可以后补。

---

## 3. 硬阻塞 #2：**改名遗留（17 个文件）**

9-25 的 OpenSynth → ErraSynth 改名**只做了一半**。实测仍有引用：

| 文件 | 次数 | 严重度 |
|---|---:|---|
| `patches/vital-errasynth.patch` | 25 | ⚠️ **低** —— 是 `OpenSynth fork patch` 标记串，**故意保留**（见下） |
| `tools/README.md` | 19 | 🔴 **高** —— 面向用户的文档 |
| `scripts/regen-vital-patch.sh` | 6 | 🔴 **高** —— 脚本内的路径/说明 |
| `README.md` | 4 | 🔴 **高** —— 项目门面 |
| `scripts/setup-vital.sh` | 4 | 🔴 **高** |
| `third_party/vst2sdk/README.md` | 4 | 🟡 中 |
| `scripts/shoot-editor.py` | 3 | 🟡 中 |
| `tools/opensynth_client.py` / `tools/opensynth_mcp.py` | 3 / 1 | 🟡 **中 —— 文件名本身就是旧名** |
| `tools/errasynth.py` / `tools/errasynth_mcp.py` | 1 / 1 | 🟡 中（内部引用旧模块名） |
| `scripts/wave-check.py` | 2 | 🟡 中 |
| `patches/README.md` | 2 | 🟡 中 |
| `CMakeLists.txt` | 1 | 🟡 中（注释） |
| `Source/SerumTables.h` | 1 | 🟡 中（注释） |
| `third_party/vst2sdk/.gitignore` | 2 | 🟢 低 |
| `.gitattributes` | 1 | 🟢 低 |

### ★ 关键：哪些**不能**改

```
patches/vital-errasynth.patch 里的 25 处 "OpenSynth fork patch"
```

**必须保留！** 理由（来自 memory 的既定约定）：

1. 这是**补丁标记串**，用于 `grep -r "OpenSynth fork patch" D:/vital/src` 验证补丁是否落地
2. 改它 ⇒ **补丁文件与 `D:/vital` 的实际内容不匹配** ⇒ 重放失败
3. **`patches/README.md` 里已经写明这个标记串不变**

> **同样**：仓库**目录名** `opensynth/` 也不改（这是 9-25 那次改名时定下的规则）。

### 可执行的改名清单

| 优先级 | 动作 |
|---|---|
| **P0** | `README.md`（门面）、`tools/README.md`（用户文档）里的产品名 |
| **P0** | `tools/opensynth_client.py` / `opensynth_mcp.py` → 改名 + 留 shim（**memory 已有此约定**） |
| **P1** | `scripts/*.py` 与 `scripts/*.sh` 里的说明文字 |
| **P2** | `CMakeLists.txt` / `Source/SerumTables.h` 注释 |
| **✗ 不动** | `patches/vital-errasynth.patch` 标记串、仓库目录名 |

---

## 4. 已正确处理的部分（不用管）

### ✅ VST2 SDK —— 处理得很干净

`third_party/vst2sdk/README.md` 自己就写明了红线：

> `aeffect.h` 的 LICENSE 原文：**"This Software Development Kit may not be distributed in parts or its entirety without prior written agreement by Steinberg"**
>
> - ✅ 本机构建、编译出 `.dll` 用：业内普遍做法
> - ❌ 不要把这几个头文件 commit 到公开仓库
> - ❌ 也不要在产品名/宣传里使用 "VST" 商标

而 `.gitignore` **确实排除了**：

```gitignore
third_party/vst2sdk/pluginterfaces/
```

实测 `git ls-files third_party/` 只有 `.gitignore` 和 `README.md` —— **头文件没被跟踪**。✅

> ⚠️ **但有一个隐患**：`CMakeLists.txt:37` 写着 `FORMATS VST3 VST Standalone`。
> 公开仓库里没有 VST2 头文件 ⇒ **别人 clone 下来直接构建会失败**（`juce_vst2_sdk` target 不存在）。
> **要做的**：README 的 Building 段说明"VST2 格式需要自备 SDK；或删掉 `VST` 只构建 VST3+Standalone"。

### ✅ 敏感信息扫描 —— 干净

```
$ git grep -i "api_key|apikey|secret|token|C:/Users"  →  无匹配
```

- 无密钥（`d10de6bd-...` 只在 `%APPDATA%/ErraSynth/settings.json`，**不在仓库**）
- 无硬编码用户名路径（`CMakeLists.txt:12` 的 `D:/vital` 是**构建配置**，可改；不是个人信息）

### ✅ zstd 三方 —— 带许可

`Source/third_party/zstd/LICENSE` + `ZSTD_LICENSE` 都在库里跟踪。BSD/GPLv2 双许可，兼容 GPLv3。✅

---

## 5. ⚠️ 待确认：字体许可（5 个字体、0 个许可文件）

```
resources/fonts/
  DroidSansMono.ttf     Apache 2.0
  Lato-Light.ttf        OFL 1.1
  Lato-Regular.ttf      OFL 1.1
  Montserrat-Light.otf  OFL 1.1
  Montserrat-Regular.ttf OFL 1.1
```

**全部是开源字体，与 GPLv3 兼容** —— 但：

| 问题 | 说明 |
|---|---|
| **OFL 1.1 要求保留版权声明** | 分发时必须随附字体的许可证。`resources/` 下**没有任何 .txt 或 LICENSE** ⇒ 形式不合规 |
| **这些字体来自 vital** | vital 的 `resources/fonts/` 里有；它们**已经过 GPLv3 分发**，所以链条是通的 |
| **解决** | 加一个 `resources/fonts/README.md` 列出 5 个字体各自的许可 |

**同样的**：`resources/icons/*.svg` 里有 `vital_ring.svg` / `vital_v.svg` / `vital_word.svg` / `vital_word_ring.svg` —— **是 vital 的商标/品牌图标**。

> ⚠️ **品牌提示**：如果把这两个 "vital" 图标留在**你的 UI** 里公开发布，观感上像是在冒充 vital 官方。
> 建议：**换成 ErraSynth 自己的图标**，或至少确认这是 vital 允许的用法（GPL 给代码许可，**不给商标许可**）。

---

## 6. 发布前检查清单

| # | 项 | 状态 | 优先级 |
|---:|---|---|---|
| 1 | 加 `LICENSE`（GPLv3 全文） | ❌ | **P0** |
| 2 | README 补 GPL 版权声明块 | ❌ | **P0** |
| 3 | `README.md` / `tools/README.md` 改名（OpenSynth→ErraSynth） | ❌ | **P0** |
| 4 | `tools/opensynth_*.py` 改名 + 留 shim | ❌ | **P0** |
| 5 | README 说明 **VST2 需自备 SDK**（否则 clone 后构建失败） | ❌ | **P0** |
| 6 | README 的 Status 段更新（还写着"编辑器是 vital 的 UI"） | ❌ | **P1** |
| 7 | `resources/fonts/README.md` 补 5 个字体许可 | ❌ | **P1** |
| 8 | 替换 `vital_*.svg` 品牌图标 | ⚠️ | **P1** |
| 9 | `scripts/*.py` / `*.sh` 里的旧名 | ❌ | P2 |
| 10 | 每个源文件补 GPL 声明头 | ❌ | P2 |
| 11 | **保留** `patches/` 里的 `OpenSynth fork patch` 标记串 | ✅ | **别动** |
| 12 | 确认 `.gitignore` 排除 `third_party/vst2sdk/pluginterfaces/` | ✅ | 已做 |

**特别注意 #6**：`README.md:45-49` 现在写着

> "The editor is currently **vital's own UI**... Replacing it with an OpenSynth-designed editor is the next piece of work."

**这句已经过时了** —— 自绘编辑器早就做完了（4 页签 OSC/FX/MATRIX/AI）。公开仓库如果留着这句，读者会以为项目还早。

---

## 7. 我的建议顺序

```
P0 组（发布前必须，都是文书工作，不动逻辑）
  ├─ 1. 加 LICENSE（GPLv3 全文）
  ├─ 2. README 补版权声明 + 更新 Status 段
  ├─ 3. README 说明 VST2 SDK 的获取方式
  ├─ 4. README + tools/README 改名
  └─ 5. tools/opensynth_* → tools/errasynth_*（留 shim）
        │
P1 组（首次发布后一周内）
  ├─ 6. resources/fonts/README.md
  ├─ 7. 换掉 vital_*.svg
  └─ 8. scripts/ 里的旧名
        │
P2 组
  └─ 9. 源文件 GPL 头 · 10. 其余注释
```

> **P0 全部是文本改动，零代码风险** —— 可以一次提交搞定。

---

## 8. 一个战略层面的观察

既然确定了"开源 + 免费"，你的**技术路线和商业模式是一致**的：

| 层 | 你的选择 | 为什么一致 |
|---|---|---|
| 引擎 | 复用 vital（GPLv3） | 免费项目不介意传染 |
| 界面 | 自绘，但**上游也开源** | 符合 GPL 精神 |
| 控制面 | TCP + MCP，**agent 可驱动** | ★ **这是真正的差异化** |
| 差异点 | Serum 导入 + AI 可驱动 | vital 都没有 |

> ★ **`README.md:4` 那句话就是你的定位**：vital 没有的两样东西 ——
> **Serum 预设导入** 和 **外部 AI agent 可驱动的接口**。
> 免费开源 + GPLv3 + 这两样差异 = 一个**清晰且有存在理由**的项目。
> 免费发布反而放大了"AI 可驱动"的价值：任何人的 agent 都能免费用你的合成器。

---

*本报告为只读核查产物，未改动任何源文件。*
