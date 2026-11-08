# 出厂预设包与"可被 AI 读的说明"——规划

这份文件回答一个问题：**我们要做一批自己的预设、并且让 AI 能读到它们的思路，这件事怎么规划才不会白干。**

设计理由在 `AI_AGENT_KNOWLEDGE.md`（为什么是文档而不是 RAG）与 `AGENT_DOC_AUTHORING.md`（一篇文档怎么写）。给设计师看的交付与筛选规则在 `PRESET_DELIVERY_SPEC.md`（音色外包时，对方只看那一份）。这里只有**内容计划**和**它依赖的工程量**。

---

## 0. 先看现状的五个数字

| 事实 | 数字 | 出处 |
|---|---|---|
| 我们自己的预设 | **0 个**（本机 10 个的来源全部不可确认） | `Documents/ErraSynth/Presets/` 全库 author/comments/style 皆空 |
| 出厂播种 | 只有 `Default.errasynth` 一个，且**库非空就不播种** | `PluginProcessor.cpp:3557` |
| 角色词表 | **9 个**：Bass / Keys / Pad / Percussion / Sequence / SFX / Experiment / Template / Lead | `PluginProcessor.cpp:2345`（`inferStyleFromPath`） |
| 库里没标角色的 | 1520 / 3770 | 真实 `preset_list` 回复 |
| 一个预设的体积 | 176 KB（空）～830 KB（带波表），**settings 占 99%** | 本机实测 |

结论：这件事从零开始，且**第一批必须同时验证三件事**——音色本身、说明能不能被 AI 读到、出厂机制能不能把文件送到用户机器上。三件里任何一件不通，做 18 个都是白做。

---

## 1. 三条轴，顺序不能换

```
说明结构 → 覆盖面 → 出厂机制
```

反过来的顺序（先定数量再做结构）会得到一个"看着满、AI 读不懂"的包。

- **说明结构先定**，因为它反过来决定覆盖面怎么选：如果每条说明必须教会一个**可迁移的决定**，那"Bass 做 3 个"就必须是 3 个不同的决定，而不是三个不同的音色。
- **出厂机制最后做**，因为它的代价（exe 体积、播种逻辑）只有在文件确定之后才算得准。

---

## 2. 覆盖面：按"教什么"选，不按"像什么"选

### 2.1 三条硬规则

1. **九角色必须齐。** `preset_style` 是 AI 过滤库的唯一字段（`preset_list style:"Pad"`）。少一个角色，就有一类请求永远落空。
2. **同一角色的第二件必须教一个不同的决定。** 两条都教"低频要有重量"，第二条就是废的。
3. **每个预设对应一篇 recipe，一一对应，名字相同**（`Pad - Slow Bloom` ↔ `recipe/slow_bloom.md`）。多对一会让"数值的唯一起点"消失。

### 2.2 目标覆盖面：9 个（每角色 1 个）

**这张表是"最终要覆盖什么"，不是"第一批交九个"。** 首批是**试单 1 个**（`Pad - Slow Bloom`），跑通五条验收（`PRESET_DELIVERY_SPEC.md` §6）之后才按这张表往下铺 —— 因为表里每一条"教什么"都还没被验证过，做九个等于把假设乘以九。

| 角色 | 名字 | 这一条要教会 AI 的决定 |
|---|---|---|
| Bass | `Bass - Sub Weight` | 低频的"重量"是包络与失真的配合，不是把音量推上去 |
| Lead | `Lead - Cut Through` | 中频占位靠 EQ 与失真分工，不是猛提高频 |
| Pad | `Pad - Slow Bloom` | 起音交给包络、亮度交给慢 LFO —— 两件事分开管 |
| Keys | `Keys - Soft Tines` | "像电钢"主要由衰减决定，不是由波形决定 |
| Percussion | `Perc - Kick Body` | 鼓的"体积"来自音高包络，不是 pitch 旋钮本身 |
| Sequence | `Sequence - Gated Pulse` | 节奏感可以来自 LFO 门，而不是往钢琴窗里塞音符 |
| SFX | `SFX - Air Riser` | 上升感 = 噪声 + 滤波扫描 + 时间，不需要采样 |
| Experiment | `Experiment - Matrix Drift` | "活"来自随机源的微量调制，教 `mod_sources` 的用法 |
| Template | `Template - Init` | 干净起点 + 一份"这里有什么"的清单，给 `route_build` 用 |

### 2.3 二批 9 个（**待定**，等首批验证完再拍）

候选方向：`Bass - Reese Width`（宽度不是重量）、`Lead - Pluck Attack`（瞬态硬不硬看 pitch 与 filter 是否同时）、`Pad - Air Choir`（人声感来自共振峰与合唱）、`Keys - Glass Bell`（金属感来自非谐波比例）、`Perc - Snap`（噪声层与音高层的时间差）、`Sequence - Off Grid`（律动错位）、`SFX - Fall`（下坠的时间关系）、`Experiment - Wave Morph`（波表帧调制）、`Template - Macro Ready`（四个宏接好线）。

**不写死在文档里**，因为首批大概率会推翻其中三四个方向——那才是首批的意义。

---

## 3. 说明结构：一个预设的 `notes`，八行

### 3.1 通道（这条已经通了，别改）

`comments`（`.errasynth` / `.vital` 里的字符串字段，允许多行）
→ `PresetEntry.descriptionFull`
→ `preset_read` 返回 `notes`
（`ControlServer_Library.cpp:402`；`PluginProcessor.cpp:2285`）

`preset_list meta:true` 只回**第一行**（`description`），那是 AI 挑候选时唯一看得到的字。所以第一行必须是"这是什么 + 什么时候用"，不是标签。

### 3.2 模板（直接复制，八行）

```
{一句话：它是什么、什么场景用、听感关键词}          ← ≤60 字，进 preset_list 的就是这行
{什么时候该选它；什么时候不该选它}
决定 1: {`旋钮全名`} {往哪个方向} —— {为什么}
决定 2: ...
决定 3: ...
变体: 要{更暗/更宽/更硬} 就 {改哪个、往哪改}; 要{另一种} 就 ...
试听: {弹什么音、弹多久}，应该听到{…}；听到{…}说明没做到
配方: recipe/{preset_id}（数值在那里，这里不重复）
```

### 3.3 三个"不许"

| 不许 | 为什么 |
|---|---|
| **不许写数值** | 数值只能有一个出处（recipe）。说明里写一遍、配方里写一遍，第 4 次调参就漂了，而且没人会发现 |
| **不许写"像 X 的某个预设"** | 版权与来源问题；也会把 AI 教成模仿而不是理解 |
| **不许堆形容词** | "丰满、温暖、有空气感"对模型是零信息。写"哪个旋钮、往哪、为什么" |

字符预算 **≤700**。理由：`preset_read` 一次还要带非默认值表（实测单条目 9～70 个值）和调制矩阵，`kMaxToolChars = 16000` 要留给它们。

### 3.4 一条实例（Pad - Slow Bloom）

```
慢起的弦乐感铺底，副歌下面垫着不抢人声。听起来是"进来"而不是"响起"。
和弦铺底、需要留白时选它；要一个立刻出现的音头就不是它，去 Lead 或 Pluck。
决定 1: `env_1_attack` 放到接近一秒 —— 起音只交给它，滤波器不参与起音
决定 2: `osc_1_unison_voices` 与 `osc_1_unison_detune` 给宽度 —— 宽度从这里来，不靠合唱
决定 3: `filter_1_cutoff` 挂一个慢速 LFO、量很小 —— 只让亮度呼吸，不做扫频
变体: 要更暗就降 `filter_1_cutoff`; 要更宽就加 unison 并开 `chorus_on`
试听: 按住 C3 两秒松开，应该听到慢起、不刺、尾巴自然收；听到"咔"一下说明起音没到位
配方: recipe/slow_bloom（数值在那里，这里不重复）
```

---

## 4. 元数据规则

| 字段 | 填法 | 现在为什么必须填 |
|---|---|---|
| `preset_name` | 与文件名一致，`角色 - 名字` | 库里有 1520 个没角色的；我们自己的包不能再贡献 |
| `preset_style` | 九角色之一，**必填** | AI 的 `style:` 过滤、浏览器的分组都读它 |
| `author` | **外包时填设计师署名**（艺名/本名/工作室名，一人一名，批量沿用） | 现在全库为空；它既是"这是我们自己的"的标记，也是设计师在那批音色上的署名。署名格式与授权见 `PRESET_DELIVERY_SPEC.md` §7 |
| `comments` | 第 3 节那八行 | AI 读的就是它 |
| `tags` | **本期不写** | 引擎保存时不写这个字段，要手改 JSON；而且说明里已经讲了构造方式 |

---

## 5. 出厂机制（代价在这一节）

现状：`ensureFactoryPreset()` 只播种一个文件，且"库里只要有任何一个预设就完全跳过"（`PluginProcessor.cpp:3574-3589`）—— 这个规则要保留（用户删了不该长回来），意味着**新增一批出厂预设需要另立一条播种路径**，不能改这个函数的行为。

体积实测（这是 exe 的代价）：

| 预设 | 文件 | 其中 `settings` |
|---|---|---|
| `Default` | 176 KB | 178 KB |
| `Cat Meow` | 570 KB | 573 KB |
| `Dubstep - Sheet Metal Growl` | 827 KB | 829 KB |

9 个 ≈ **2～4 MB**。三个选项（**2026-11-08：暂不拍板**，因为首批只做 1 个时三种方案的实际差别是 200 KB 量级；等做到 9 个再定）：

| 选项 | 做法 | 代价 |
|---|---|---|
| A. 内嵌不压缩 | `juce_add_binary_data`，同 `agent_manifest` 的路子 | exe +2～4 MB |
| B. 内嵌 + zstd | 仓库已有 `Source/third_party/zstd` | exe +约 0.4～0.8 MB，多一段解压代码 |
| C. 不内嵌，随安装包放 | 播种时从安装目录拷 | 要处理"安装目录在哪"与绿色版 |

真要拍的时候倾向 **B**：体积可控，且不用担心用户把安装目录挪走。

---

## 6. 依赖：包做出来之前必须先有的东西（详版）

| 项 | 一句话 | 量级 |
|---|---|---|
| 6.1 `preset_read` 差值 + `notes` 前置 | 现在读一个预设 = 16 KB 默认值，说明和调制矩阵都读不到 | 半天 |
| 6.2 `save` 加 `note` / `style` / `author` | 存盘的东西全是哑的，而且没有第二个口能补元数据 | 半天 |
| 6.3 数值范围校验 + 包检查 | 校验器只查名字，不查值；预设与配方之间没有任何一致性检查 | 一天 |

下面三节各写：现状（带证据）→ 改法 → 风险 → 怎么算改完。

---

### 6.1 `preset_read`：让"读一个预设"变成 2 KB 而不是 16 KB

> **已实现**（本轮）。下面保留"现状 → 改法 → 风险 → 怎么算改完"的推理，因为下一次动这块时要先知道当时排除了什么。落地时有两处与计划原稿不同，都已在下面标出：`notes` 不能靠键序（`Json` 是 `std::map`），以及 `unlisted` 运行时其实很小（`detailsFor` 走引擎全表，不是离线正则）。

**现状是三个叠在一起的毛病，不是一个。**

1. **全量 dump。** `ControlServer_Library.cpp:420` 直接 `b["settings"] = state["settings"]`。`.errasynth` 里 `settings` 是 856 个标量、176 KB～830 KB（本机实测）。回包被 `clipToolResult` 砍到 16000 字符——而它**只砍数组**，`settings` 是对象砍不动，于是从头硬截，尾巴是 `"modulation_62_b...(truncated)`，JSON 不完整。
2. **读错了层。** `modulations` 与 `wavetables` 其实在 `settings` **里面**（实测 `.vital` 顶层只有 `author / comments / macro1-4 / preset_name / preset_style / settings / synth_version`），而 `:422` / `:427` 是从**顶层** `state.count(...)` 读的 ⇒ 对我们自己的格式**永远是空的**。当前回包里的 `wavetables` 恒为 `[]`，`modulations` 恒不出现。
3. **`notes` 排在最后。** `addScanMeta` 在 `:402` 被调用，位置在 `settings` 之后 ⇒ 截断必先砍掉它。

三条合起来：AI 读我们自己的预设，拿到的是「856 个默认值 + 一个空数组 + 没有调制 + 没有说明」。四样里三样是废的。

**改法**

| 做 | 怎么做 |
|---|---|
| `nondefault` 代替全量 | 遍历 `settings` 标量键，与 `vital::Parameters::getDetails(name).default_value` 比（容差 `max(1e-6, abs(def)*2%)`），只留离家的。本机九个预设实测：`LO-FI Kick` 2、`Default` 8、`Dubstep - Sheet Metal Growl` 46、`BS-Brasstardo` 116 ⇒ 从 856 降到个位到一百出头 |
| 同时回 `defaulted` / `unlisted` | 前者的数量告诉你还漏了多少，后者是引擎根本不认识的名字（查不到默认值就**跳过**，不猜成"离家"）。三个数加起来才是 856 |
| `modulation_*` 不混进 `nondefault` | 矩阵单独汇报一次，带上给它数字以意义的 `source` / `destination`；同一事实写两遍就会漂 |
| `modulations` 真的读出来 | 从 `settings.modulations` 读，把 `modulation_{slot}_amount / bipolar / bypass` 合并进对应槽（槽号 1 基，与 `mod_list` 一致），`source` 与 `destination` 都空的槽不输出 |
| `wavetables` 真的读出来 | 从 `settings.wavetables` 读，只回 `name`（帧数据不要），去重 |
| `full: true` | 保留全量给调试，默认不传真 |

**`notes` 不能靠键序保住**（这是计划原稿里写错的一条）：控制口的 `Json` 是 `nlohmann::json`，即 `std::map`，`dump()` 按字母序输出，插入顺序**丢失**。所以 `notes` 排在最前这件事写不出来。保证只能来自体积：差值把回包压到 2 KB 上下，`kMaxToolChars = 16000` 就再也碰不到它。实测 `_probe_long_note.vital` 的 `notes` 是一大段多行文本，这条对它是关键。

**风险（两条，都要在代码里处理）**

- `user_mod_*` 与 `mpe_enabled` 是**离群值**：前者有 6 个在参数表里查不到默认值，后者在 `Default.errasynth` 里是 0 而表默认是 1。查不到的名字进 `unlisted` 计数，不猜；`mpe_enabled` 就按"离家"报，**别为此换基准** —— 换基准等于引入第二个真源。
- 离线校验器（`tools/param_coverage.py` 的正则）读不到 56 个名称的范围，因为参数表把那几条的范围写成了表达式（枚举与少数跨模块计数）。**运行时不受影响** —— `detailsFor()` 走的是引擎的 `Parameters::getDetails`，874 个名字全有；受影响的只是 `validate_agent_docs.py --params` 会跳过这 56 条并报出条数。

**算改完**：同一批预设，回包 ≤ 3 KB；`notes` 一定在；`modulations` 与 `mod_list` 逐槽一致；`.fxp` 的 `nondefault` 行为一点不变。

---

### 6.2 `save(note / style / author)`

> **已实现**（本轮）。

**现状**

- `save` 只收 `path` 和 `overwrite`（`ControlServer_Preset.cpp:85-131`），落到 `processor.savePreset(file)`。
- 引擎有 `setAuthor` / `setComments`（`/d/vital/src/common/synth_base.h:109-110`），但**没有任何调用点从控制口设它们**。
- 后果：AI 存盘的东西 author / comments / preset_style 全空（本机 10 个预设全空就是证据），而且**没有第二个口能补**——`import_preset` 是读，`save` 是写，中间没有"改元数据"这条路。

**改法**

1. 请求加三个可选字段：`note`（多行，进 `comments`）、`style`（九角色之一）、`author`。
2. 设值必须发生在 `callAsync` 的 lambda **内部**、`savePreset` 之前 —— `savePreset` 在消息线程跑，在外面设会跨线程改引擎状态。
3. 回包把三个字段回显，AI 才能确认自己写进去了。
4. `style` 的写口**存在**（`synth_base.h:111` 的 `setStyle`），所以不必绕 `preset_style` 这个 JSON 键。九角色名单也只留一份：`ErraSynthAudioProcessor::presetStyleNames()`，路径推断与 `save` 的校验都读它，`isPresetStyle()` 忽略大小写 —— 一份名单，否则「过滤器里没有的角色」会变成「存进了一个没人能筛到的角色」。

**风险**

- `setComments` 改的是**当前这个 patch** 的元数据，不只是文件。这是对的（音色本来就该带着它的说明），但要在工具描述里说清楚。
- `.fxp` 的 free-text 只有 **62 字节**（`PluginProcessor.cpp:4212`），note 会被截。**建议 `.fxp` 带 note 直接拒绝**，别做静默截断 —— 静默截断正是这份文档反复在防的那种失败。
- 写盘前 `savePreset` 会用引擎当前的 author/comments 去写，所以顺序不能反：先 set，后 save。

**算改完**：存一个带 note 的 `.errasynth`，`preset_read` 读回的 `notes` 与写入逐字节一致；`preset_list meta:true` 的第一行是 note 的第一行；`.fxp` 带 note 得到明确拒绝。

---

### 6.3 数值范围校验 + 包检查

> **已实现**（本轮）：`param_coverage.engine_ranges()` + `validate_agent_docs.py --params` 的 `check_values()` + `tools/preset_pack_check.py`。自测分别是 18 个坏 fixture 与 7 个坏包，全绿。

**现状**

`validate_agent_docs.py` 只有 `check_files` / `check_docs` / `check_param_references`，第三个还只在 `--params` 时开。它查的是「反引号里的名字在不在引擎里」，**不查任何数值**。也就是说 `AGENT_DOC_AUTHORING.md:40` 写的「recipe 的值可对照范围校验」目前是一句空话。

**改法**

| 做 | 怎么做 |
|---|---|
| 导出范围表 | `tools/param_coverage.py` 已有 `engine_names()`（874 个名字），新增 `engine_ranges()`（name → min / max / default，818 个）。参数表条目是 `{ "name", 0x..., min, max, default, ... }` 的字面量，正则可解；剩下 **56 个**的范围写成了表达式（枚举与少数跨模块计数），正则拿不到，只能跳过并报出条数 |
| `check_values()` | recipe 里按 `` `name` 0.42 `` 的写法抽值，越界报 FATAL；与默认值相同的值报 WARN（"写了个默认值，等于没说"）。带单位的数（`900Hz`、`20%`）不算 —— 引擎的 cutoff 是音高编号，写赫兹的数没有一处对得上，跳过比换算诚实 |
| `tools/preset_pack_check.py` | 管三件事：notes 里的反引号名字存在（复用同一份名字集）、预设 ↔ recipe 一一对应、`preset_style` 非空且属于九角色 |

**一个省下一天的实测结论**：**预设里存的值与参数表默认值是同一个域**。把 `Default.errasynth` 的可解析参数与表逐一对照，绝大多数落在 2% 容差内，例外只有 `mpe_enabled`（出厂 Default 自己就不是纯默认态）与 6 个 `user_mod_1_param_*`（表里没有它们的默认值）。所以范围比较不需要任何归一化换算 —— 这一条如果不成立，整个校验器要重做，所以它是这条工作里第一个该验的事（已经验过了）。

**算改完**：四个故意写坏的 fixture 都被拦下 —— 一个越界值、一个拼错的参数名、一个没有 recipe 的预设、一个没有 `preset_style` 的预设。

---

### 6.4 还有一件（不算挡路，但让包好写一半）：`tools/recipe_from_preset.py`

从 `.errasynth` 生成「非默认值表 + 调制矩阵 + scope 前缀」的配方骨架，人只写三句"为什么"。

它不挡路是因为手写也能写；但它决定第 4 篇以后还写不写得动。**只有在我们确认首批那个音色成立之后才做**，否则是在给一个可能被推翻的形状做自动化。


---

## 7. 验收：一条预设算"做完"的五个条件

| 类型 | 判据 |
|---|---|
| 机器 | 加载无错；`preset_style` 是九角色之一；`notes` 八行齐全且 ≤700 字符 |
| 机器 | recipe 存在、`scope` 命中率非 0、所有反引号名字都在引擎里、所有数值在范围内 |
| 机器 | `preset_list meta:true` 里能看到它，且第一行读得懂（≤60 字） |
| 人耳 | `measure` 指纹与"试听"那行描述一致；由人听一遍定稿（我听不了好不好听） |
| AI 行为 | 同类请求下，它会 `preset_list style:"…"` → `preset_read` → 至少一次 `preset_load` 或引用其数值 |

最后一条是这套东西**唯一真正的验收**：前面四条全绿、AI 还是不用，那说明索引的 `when` 写得不对，或者说明结构太长它没读完 —— 这两种失败都可以定位，也都能改。

---

## 8. 首批执行清单

| # | 事 | 谁 | 估时 |
|---|---|---|---|
| 0 | 交付规范 + 收件脚本（`PRESET_DELIVERY_SPEC.md` + `tools/preset_submit.py`） | 我 | ~~半天~~ **已完成** |
| 1 | `preset_read` 差值 + 反引号外置 | 我 | ~~半天~~ **已完成** |
| 2 | `save(note/style/author)` | 我 | ~~半天~~ **已完成** |
| 3 | 范围校验 + 包检查脚本 | 我 | ~~一天~~ **已完成** |
| 4 | **试单 1 个音色**：设计师按规范交文件 + 八行说明 | 设计师 | 按对方报价 |
| 5 | 收件后跑 `preset_submit.py` 补齐字段 + 机检 | 我 | 十分钟 |
| 6 | 为它写配方一篇（数值来自预设差值，理由来自设计师的八行） | 我 | 半小时 |
| 7 | 跑一次 AI 行为验收（同类请求会不会用它） | 我 | 半小时 |
| 8 | **到这里停下来**：验收不成立就改说明结构，成立才谈批量与二批方向 | 你 + 我 | — |

**体积方案（A/B/C）已推迟**，不在这份清单里：首批只有 1 个预设时，三种方案的实际差别是 200 KB 量级，拍它没有信息量。等确认要做到 9 个再定。

**第 4～7 步只做一个音色，不是九个。** 一个能跑通全部五条验收，就证明这套东西成立；九个跑不通验收，只是九个哑文件。而外包的现实约束是：试单要能单独谈价，谈不下来才退而求其次"先做一批、承担返工风险"。

---

## 9. 非目标（写下来防止跑偏）

- **不做风格克隆**：不做"Neuro D&B 包""Lo-fi 包"。那会让说明退化成标签，也让 AI 学会模仿而不是理解。
- **不抄任何第三方预设的数值**，也不用它们的名字做锚点。
- **不做"AI 自动生成整包"**：AI 可以出草稿，但"这个音色好不好听"只能由人定，这条不商量。
- **不做跨 session 记忆**：这套东西只保证"理由有地方存在、AI 找得到"，不负责让模型记住用户偏好。
