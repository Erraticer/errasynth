# 预设浏览器的语义层：现状核对与方案

基线 `a531fc0`（main）。所有数字是本机实测，不是估的；文件路径与行号都标在文中。

---

## 0. 结论（四句）

1. **不是列少，是语义层只通了三分之一。** `route_borrow.md:14` 已经把「邻近性」定义成三维——
   *instrument family / role in a track / mood*——但 AI 侧能读到的只有**名字**一维
   （同一份文档 `:25` 原话："read the **names** before loading anything"）。
2. **数据在文件里，我们没读。** `.vital` 的 `preset_style` 从来没被扫过，`.SerumPreset` 的
   `tags` 也没读（`PluginProcessor.cpp:2067-2091` 只取了 author + description 两个 key）。
3. **但覆盖率很不均匀**，这是方案必须先承认的前提：全库约 4300 条里，**真有风格标签的只有 76 条**
   （Vital 库的 65%）；3553 条 Serum 1 `.fxp` 是**零元数据**，只能靠路径猜，猜得中的是 44%。
4. **我们自己的 26 个预设，元数据填充率是 0。** 格式支持 `author` / `preset_style` / `comments`
   三个字段，但保存路径从来不带、UI 从来没有输入口。⇒ AI 索引最该服务的「用户自己做的音色」，
   目前是空的那一块。

---

## 1. 现在到底显示了什么

浏览器六列（`PresetBrowserPage.h:739-765`），行高 25：

| 列 | 宽度 | 来源 | 空值率 |
|---|---|---|---|
| NAME | 230 | `PresetEntry::name` 去掉库名和路径 | 0 |
| FOLDER | 剩余（约 300） | `relPath` 的目录部分 | Serum/Vital 有值 |
| AUTHOR | 118 | 只有 `.vital` / `.SerumPreset` / `.errasynth` 能读 | 见 §2 |
| SIZE | 62 | 扫描时的目录枚举 | 0 |
| DATE | 76 | 同上 | 0 |
| LIBRARY | 66 | root 名 | 0 |

四条语义信息**存在但不可见**：

| 信息 | 今天在哪 | 问题 |
|---|---|---|
| `preset_style`（Vital 的 9 类风格） | **完全不读** | `readPresetMeta` 没有这个 key |
| `tags`（Serum 2 的 13 种形态标签） | **完全不读** | 同上 |
| 作者说明全文 | `description`，`hoverText()` 里拼进 tooltip（`:305-315`） | `.replaceCharacter('\n',' ')` 压成一行，281 字的说明挤在 16px 的 foot line 上 |
| 风格/作者/说明的搜索 | 搜索只比 `e.name`（`:613`） | 打 "bass" 只能命中文件名里带 bass 的 |

**AI 侧更窄**：`ControlServer_Preset.cpp:236-241` 每条只返回 `name / library / path / bytes`。
author 和 style 都不在回复里。只有逐个 `library preset_read`（`ControlServer_Library.cpp:334-366`）
才拿得到 `author` / `style`，而那条路径是「选中之后」用的，不是「挑之前」用的。

> 顺带修一个既有注释的错误：`PluginProcessor.h:884` 写着 description「usually the vendor's URL」。
> 实测 Serum 2 有 description 的 466 条里，只有 66 条（14%）像网址，**400 条是作者真写的说明**。
> 这个注释一直是拿前几个文件夹的样本推的。

---

## 2. 四个库的元数据，实测

| 库 | 条数 | author | style | 作者说明 | 形态 tag |
|---|---|---|---|---|---|
| Vital | 117 | 98（**84%**） | 76（**65%**），9 类 | 86（74%），中位 45 字 | — |
| Serum 2（`Factory/`） | 626 | 625（**100%**） | **0** —— 只有形态 tag | 466（74%），其中 400 条是真说明 | 625（100%），13 种 |
| Serum 1（`.fxp`） | 3553 | 0 | 0 | 0 | — |
| 同上，路径推断 | 3553 | 一级目录＝包名 | **1552（44%）** | — | — |
| ErraSynth 自有 | 26 | **0** | **0** | **0** | — |

Vital 的 9 类（实测分布）：Bass 19 / Sequence 13 / Pad 11 / Keys 9 / Experiment 7 /
Percussion 6 / Lead 5 / SFX 4 / Template 2。

Serum 2 的 13 种 tag：Preview 610 / Wavetable 527 / Poly 413 / Mono 212 / Multisample 155 /
Sample 71 / Granular 55 / Spectral 43 / Arp 33 / Clip 27 / Embedded-Data 23 / KB-Span 17 /
Custom-Tuning 2。

**两类标签是不同维度的东西，不能混成一列**：

- Vital 的 `preset_style` = **用途/角色**（Bass 是低音，Sequence 是律动型）
- Serum 2 的 `tags` = **构造**（Wavetable 还是 Sample，Mono 还是 Poly，带不带 Arp）

对我们来说后者其实更有用：AI 判断「这个 preset 能不能改造成想要的东西」靠的是构造，不是名字。

### 一个坑：Serum 2 的库里塞着 3553 条 Serum 1 副本

`Documents\Xfer\Serum 2 Presets\Presets\` 下有三个目录：

```
Factory/      626 个 .SerumPreset      ← 真的 Serum 2
S1 Presets/   3557 个文件（含 3553 个 .fxp） ← 官方迁移的 Serum 1 旧库副本
User/         1 个
```

所以同一条 `.fxp` 可能同时出现在 `Serum` 和 `Serum 2` 两个 root 下。`hide dups` 和 `dupOf_`
就是为此存在的，加列时别把它算成「两个不同的预设」。

---

## 3. 方案：三层，从数据往上

### L1 · 数据层（半天）

`PresetEntry`（`PluginProcessor.h:862-885`）加四个字段：

```cpp
juce::String style;        // "Bass" —— 文件里真有的风格
juce::StringList tags;     // {"Wavetable","Mono"} —— Serum 2 的构造标签
juce::String styleFrom;    // "file" | "path" | "" —— 这个 style 哪来的
juce::String descriptionFull;  // 保留换行；给详情条用，foot line 仍用压扁的那份
```

`readPresetMeta`（`PluginProcessor.cpp:2028-2091`）补三处：

| 格式 | 加什么 | 成本 |
|---|---|---|
| `.vital` / `.errasynth` | `preset_style` → `style`，`styleFrom="file"` | 0，JSON 已经解析在手上 |
| `.SerumPreset` | `tags` 数组 → `tags`；`presetDescription` 保留原文进 `descriptionFull` | 0，同上 |
| `.fxp` | **不开文件**，用 `relPath` 的一级/二级目录名匹配 9 类关键词，命中写 `styleFrom="path"` | 纯字符串，微秒级 |

`.fxp` 的推断可用率 **44%（1552/3553）**，分布在 Bass 669 / Lead 531 / Pad 96 / Sequence 80 /
Experiment 64 / Keys 57 / SFX 55。推不出的 2001 条集中在按流派命名的包
（`EDM` 75、`Neuro D&B Presets` 70、`Riddim Dubstep` 50、`Future Bounce` 43…）——
那些包名是**流派**不是**角色**，不该硬映射成 Bass/Lead。

> 扫描成本不变。`.vital` 和 `.SerumPreset` 现在就要打开读作者，多读两个 key 是零成本；
> `.fxp` 现在压根不开，推断只碰内存里的字符串。5 s 缓存的 43 ms 全库延时不会变。

### L2 · UI（1~1.5 天）

**新增 STYLE 列**（宽 90，取在 AUTHOR 左侧）。FOLDER 让出 90 后仍有约 210，够用。
显示规则见 §4 的三态。

**新增详情条**，位置在**列标题之上**，未选中时高度 0，选中时 56（不占列表宽度，这是和 Vital
最大的不同——Vital 用 375px 固定左栏换详情，我们的左栏已经是文件夹树）：

```
┌──────────────────────────────────────────────────────────────┐
│ Piano from the yard sale            Bass · Vital · Mr.Bill   │  14px 600
│ use macros to find a balance between makeshift/bodge and...  │  11px 60% ×2 行
└──────────────────────────────────────────────────────────────┘
HEADER: NAME  STYLE  FOLDER  AUTHOR  SIZE  DATE  LIBRARY
```

**新增 `STYLE ▾` 下拉**，放在 `search` 右边（那一排 chips 已经满了，9 个按钮塞不下）。
选项带计数：`All (4388) / Bass (688) / Lead (536) / Pad (107) / Sequence (93) / Keys (66) /
SFX (59) / Experiment (71) / Percussion (6) / Template (2) / 未标注 (约 2700)`。
多一个「未标注」是诚实，不是妥协——Vital 界面没有这一项，因为它的库里 65% 都有值。

**搜索扩到四字段**：`name | author | style | description`。`:613` 一行改成四个 `contains`。

### L3 · AI（半天）

1. `preset list` 加 `meta` 开关（默认关，保持现有回复不变）：
   ```json
   {"name":"Vital/Mr Bill/Presets/Cursed Steps","library":"Vital",
    "path":"Mr Bill/Presets/Cursed Steps.vital","bytes":284672,
    "author":"Mr.Bill","style":"Bass","styleFrom":"file"}
   ```
   分页本来就有（`limit`/`offset`），加三个短字段每条 +40 字节，100 条 = 4 KB，可接受。
2. `library_preset_read` 对 `.fxp` 也回 `style` / `styleFrom`（现在这条分支只回 name 和参数）。
3. `route_borrow.md` 第 25 行补一句：名字之外先按 `style` 收窄，`styleFrom:"path"` 的当线索不当事实。
4. `preset list` 支持 `style` 参数直接过滤——AI 要「一个 Bass」时不用拉 4300 条再自己筛。

**为什么这条比 UI 更值得先做**：`AI_GUIDANCE_DESIGN.md:97` 的 R2 是「先看用户库」，
而现在的库对模型是 4300 个名字。**模型看名字挑 Bass，等于让它猜涂鸦。**

---

## 4. 空值与推断：必须诚实的三态

全库只有约 38% 能有风格。三态在视觉上要分开，否则「推断」会污染「事实」：

| 状态 | 什么时候 | 显示 |
|---|---|---|
| **有** | 文件里真有 `preset_style` | 正常文字 |
| **推断** | `.fxp` 从路径猜的 | 文字 + 30% 透明，hover 写「从文件夹名推断」 |
| **无** | 什么都推不出 | 一个 6px 的灰点，不写「—」 |

AI 侧同理：`styleFrom` 字段随值一起给，模型自己决定信不信。**绝不在服务端把推断洗成事实**——
这和 `preset list` 的 `exclude` 是同一个原则：服务器只搬运，判断留给调用方。

---

## 5. 要不要让自有预设也能写元数据

现在 26 个自有预设的 `author` / `preset_style` / `comments` 全是空串。格式早支持了
（`PluginProcessor.cpp` 的 savePreset 走 `synth_base::saveToFile`，字段原样落盘），缺的是入口。

选项：

| 选项 | 做法 | 成本 |
|---|---|---|
| **A** | 只读不写：自有预设永远三列空 | 0 |
| **B** | 详情条可点，点开一个小面板改 author / style / comments，存回文件 | 半天 |
| **C** | 保存时弹「预设信息」，像 Serum 2 的 info 面板 | 1 天，打断保存流程 |

**建议 B**：不打断保存，但用户看得见、改得动。没有这一条，用户自己做的音色在 AI 索引里
永远是哑的——而「我上次那个 Bass」恰恰是 AI 最该记住的东西。

---

## 6. 成本、风险、顺序

| 阶段 | 内容 | 成本 | 风险 |
|---|---|---|---|
| **L1** | 数据层四字段 + `.fxp` 路径推断 | 半天 | 低。纯增量，不动现有字段 |
| **L2** | STYLE 列 + 详情条 + STYLE 下拉 + 搜索扩四字段 | 1~1.5 天 | 中。动 `columnsOf`，列宽重分配 |
| **L3** | `preset list` 加 meta / style 过滤 | 半天 | 低。带开关，默认行为不变 |
| **B** | 详情条可编辑元数据 | 半天 | 低。要定存盘时机（改完即存？） |

**建议顺序 L1 → L3 → L2 → B**：L1 和 L3 加起来一天，就能让 AI 侧「先看库」真的可用；
L2 是给人看的，可以等 UI 一次成型。

两条旧账挂在这里，和本次改动有交叉：

- `report/preset_scan_latency.md` 里的「4387 条两级 `PopupMenu` 构建成本」至今没测。
  加 STYLE 列后如果要做「按风格建子菜单」，这个数字先补。
- 冷启扫描仍同步在消息线程（`kPresetCacheMs = 5000`）。L1 让扫描多读两个 key，**不会变慢**；
  但如果 L2 再加按风格分组，注意别让 refilter 变成每帧跑全表。

---

## 7. 需要你定的三件事

1. **STYLE 列的位置**：表格里加一列（上面这样），还是像 Vital 一样在左侧栏加一组风格按钮
   （会挤压文件夹树），还是两个都要？
2. **`.fxp` 的路径推断要不要上**：44% 命中、有错判可能；不上则 3553 条永远「未标注」。
3. **自有预设的元数据编辑（§5-B）做不做**：不做的话 AI 索引对我们自己的音色无效。

---

## 附：复现

| 看什么 | 怎么做 |
|---|---|
| Vital 元数据分布 | 遍历 `Documents\Vital\**\*.vital`，数 `author` / `preset_style` / `comments` 非空 |
| Serum 2 头 | `open(f,'rb').read(20000)`，从第一个 `{` 起 `json.JSONDecoder().raw_decode` |
| `S1 Presets` 副本 | `os.listdir` 一次 `Serum 2 Presets\Presets` 就看见三个目录 |
| `.fxp` 推断命中率 | 按 `relPath` 的目录名匹配 9 类关键词，见本文 §3 L1 |
