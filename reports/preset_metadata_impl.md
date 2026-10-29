# 预设语义层：实施记录（L1 数据 / L3 AI / L2 UI）

2026-10-26。方案见 `preset_metadata_plan.md`，本文只记录**实际做了什么**和**实测数字**，
与方案不一致的地方单独列在第五节。

## 一、三层都落了

| 层 | 位置 | 内容 |
|---|---|---|
| L1 数据 | `PluginProcessor.h/.cpp` | `PresetEntry` 加 `style` / `styleFrom` / `tags` / `descriptionFull`；`readPresetMeta` 由"填两个引用"改成返回 `PresetMeta`；新增 `inferStyleFromPath()` |
| L3 接口 | `ControlServer_Preset.cpp` / `ControlServer_Library.cpp` / `route_borrow.md` | `preset list` 加 `meta` 开关、`style` 过滤、`styles` 汇总、`unstyled` 计数；`library preset_read` 三种格式都回 `style` / `styleFrom` / `tags` / `notes` |
| L2 UI | `ui/PresetBrowserPage.h` | STYLE 列（三态）、`STYLE ▾` 菜单、底部 56px 详情条、SIZE 列移除、左栏 180px、搜索扩到四字段 |

## 二、实测：覆盖率从 0 到 63%

`preset list meta:true`，4390 条（hide dups 前的全库）：

| 库 | 条数 | 有 style | 占比 | 来源 |
|---|---|---|---|---|
| ErraSynth | 27 | 7 | 26% | 全路径推断 |
| Serum 2 | 626 | 516 | 82% | 全路径推断（Factory 按角色分目录） |
| Serum 1 | 3618 | 2159 | 60% | 全路径推断 |
| Vital | 119 | 82 | 69% | **76 条文件真值 + 6 条推断** |
| 合计 | 4390 | **2764** | **63%** | 真值 76 / 推断 2688 |

风格分布：Bass 960 / Lead 930 / Pad 249 / Keys 191 / Sequence 186 / SFX 127 /
Experiment 71 / Percussion 44 / Template 6，**未标注 1626**（可按 `style:"none"` 筛）。

真值只有 76 条，因为只有 `.vital` 有这个字段；`.fxp` 和 `.SerumPreset` 一个都没有。
这不是扫描缺口，是格式本身没有。

## 三、让覆盖率从 49% 走到 63% 的那一步

第一版只读目录，`Serum 1` 落在 43%。跑真机一看，默认视图（Ghosthack 的 Psytrance 包）
整列都是 `—`，因为那个包的目录叫 `Presets/ghost hank-Presets`，一个字都不沾角色。

但同一批文件的名字是：

```
BASS - Squirtle     BASS - T-rex with propeller choppers on its head
BASS - Stressed     Drum - Central Perc
BASS - V8           CHORDS - Eternal
```

**词在名字里，而且带分隔符。** 于是加了第二级信号：目录命不中时，读文件名第一个
` - ` 之前的那一段。仅这一段——不再往后读——否则 `CHORDS - Eternal` 里那个 "chord"
会把每个和弦音色都归到 Keys。

结果：Serum 1 从 43% 到 60%，全库从 49% 到 63%。

同时把 `chord` 从 Lead 挪到了 Keys：和弦音色是弹的，不是主奏的。

## 四、UI 上三处实测确认

截图来自真实窗口（`PrintWindow`/组件 snapshot 在窗口最小化时拿到的是空列表，
因为 `visibilityChanged()` 的 `isShowing()` 为假，扫描不触发——这是既有行为，不是本次改动引入的）。

1. **STYLE 列在 NAME 右、FOLDER 左**。第一版写成 STYLE 在 NAME 左边，读起来像名字的前缀，
   已调换。
2. **三态权重**：真值正常色、推断值 `~Bass` 灰一档、无值为 `—` 且最暗（45% alpha）。
   截图里整列 `~Bass` 是一次性验证了这一列在"全是推断"时的样子。
3. **底部 56px 一条**：左槽 180px 对齐左栏（`LOADED` + `3764 of 4390`），右侧三行
   （名称+构造标签 / meta 行 / 作者说明），hover 路径占 meta 行右端。
   原来的 16px `status_` 已删除，所以净增 40px 而不是 72px。

## 五、和方案不一致的三处

| 方案 | 实际 | 原因 |
|---|---|---|
| 列宽按百分比（27/11/26/15/12/9） | 固定像素：NAME 230 / STYLE 104 / AUTHOR 118 / DATE 76 / LIB 66，FOLDER 吸收剩余 | 百分比在窄窗口下会把 NAME 压到读不出；固定宽度 + 一个弹性列是页面原有做法 |
| `arp` 归 Lead | 归 Sequence | 这个库里 `Factory/Arp` 装的就是琶音音色 |
| AUTHOR 118 → 142 | 保持 118 | 142 是百分比算出的余量，实测 "Electric Himalaya" 105px 就够 |

## 六、没做的

| 项 | 状态 |
|---|---|
| `STYLE ▾` 菜单的点击 | **未测**。注入点击到这个 editor 无效（既有结论），只能人点。菜单内容本身由同一份 `all_` 算出，与列一致 |
| B：编辑 author/style/说明并写回 | **说明已做**（2026-10-29，见第八节），author/style 仍只能靠代码改 |
| `.fxp` 的文件名前缀之外，包里没前缀的那部分 | 1626 条仍是未标注。它们是真的没写，不是漏读 |
| ErraSynth 自有预设 | 26% —— 它们直接放在 `Presets/` 根下，既无目录也无 `BASS -` 前缀，只有 `BS-Brasstardo` 这种缩写，不敢猜 |

## 七、复现

```bash
# 覆盖率与分布（需要实例在跑）
python -c "import sys;sys.path.insert(0,'tools');import errasynth_client as osx"  # 见 §2 的脚本
# 单点验证：过滤 + meta
{"cmd":"preset","action":"list","style":"Pad","limit":3,"meta":true}
{"cmd":"preset","action":"list","style":"none","limit":1,"meta":true}
# 单文件：三种格式都回 style/styleFrom/tags/notes
{"cmd":"library","action":"preset_read","library":"vital","path":"Afro/Presets/Banana Wob.vital"}
{"cmd":"library","action":"preset_read","library":"serum","path":"Presets/Stickz - Future Bass Toolkit Presets/CHORDS - Eternal.fxp"}
{"cmd":"library","action":"preset_read","library":"serum2","path":"Presets/Factory/Arp/ARP - Aardvark.SerumPreset"}
```

验收：`scripts/_acceptance.py` PASS 4/4（检2 项数=22 DIFF=0）。

## 八、说明的写入通道（2026-10-29 补记）

上一节说 B 没做，缺的是两件事：**没有入口**，而且**没有地方放**。这一节把两件都补了。

### 8.1 说到容量，`.fxp` 只有一个 62 字节的槽

Serum 1 的元数据块结束于 `0x4A10`，里面只有两个字符串槽：

| 偏移 | 宽 | 内容 |
|---|---|---|
| `0x49A0` | 48 B | author |
| `0x49D0` | **64 B（62 可用）** | 自由文本，Serum UI 的列头写着 category |

62 字节 ≈ 20 个汉字。**所以"位置太小"不是显示的问题，是格式的问题** ——
读侧底部条那 1076px 装得下 150 字，写入侧只有 62 字节。

`0x49D0` 的语义先纠正一次：真库 2373 份里 **2366 份**填了它，绝大多数是**使用建议**，
不是分类名 ——

```
Turn off the filter fx and reverb to use as a sub
Adjust the chorus fx mix to your liking!
It's time to shred
```

所以代码里字段名是 `notes`（`serum::Meta::notes`、`FxpExporter::Input::notes`），
常量是 `kNotesOff / kNotesLen`，而不是 `category`。

### 8.2 一份字符串喂两条路

`SynthBase::save_info_["comments"]` 是唯一真源。`LoadSave::stateToJson` 写 `data["comments"]`、
`jsonToState` 读回，所以 `setComments()` 一次，`.errasynth` 与 `.vital` 两条保存路径都自动带上全文；
`.fxp` 导出时取首行截到 62 字节。

| 目标 | 取什么 | 落点 |
|---|---|---|
| `.errasynth` / `.vital` | 全文 | `save_info_["comments"]` |
| `.fxp` | 首行，≤62 B，按**字符边界**截 | `0x49D0` |

截断必须按字节循环 `dropLastCharacters(1)`，不能按字符数截再 `memcpy` ——
`juce::String::length()` 是字符数、槽宽是字节数，中文一个字符 3 字节，按字符截会切断多字节序列。

### 8.3 入口

SAVE 菜单第 4 项 `Preset notes…`，浮层是 `body_` 的子组件（`setBounds(body_.getLocalBounds())`），
**不用 `CallOutBox` / `DialogWindow`** —— 桌面窗口不跟随编辑器缩放，这条坑踩过。
浮层里的字节计数只数首行，中文按 3 字节算，随输入实时刷新。

### 8.4 读到侧原来三处是空的

| 位置 | 原来 | 现在 |
|---|---|---|
| `readPresetMeta` 的 `.fxp` 分支 | 直接 `return`，文件都不打开 | 读 author + 首行摘要 |
| `FxpVitalConverter` 导入 | `author` / `comments` 硬写 `""` | 从 `Meta` 带过来 |
| `PresetBrowserPage.h` 注释 | 「.fxp carries no metadata block at all」 | 已改写 |

`readMeta()` 只把 zlib 流解到 `0x4A10`，不解完 28 KB。**注意别拿压缩后的文件长度去比解压后的偏移**：
压缩得好的 `.fxp` 磁盘上根本不到 `0x4A10` 字节，那样写会让 3625 份缓存里只有 543 份读得出 notes。

### 8.5 扫描成本与缓存

3559 份 `.fxp` 解元数据 2.7 s，而扫描的内存缓存 5 s 就过期，所以必须有磁盘缓存：
`%APPDATA%/ErraSynth/fxp-meta.json`，键 = `canonicalPath + size + modifiedMs`
（后两个来自 `PresetFileHit`，不额外 `stat`）。

| | 耗时 |
|---|---|
| 冷扫（无缓存） | 8.09 s |
| 热扫（内存命中） | 2.36 s |
| 重启后第一次 | 2.02 s（跨进程有效） |

### 8.6 浮层实测

驱动脚本与截图在 preset 线的 `_scratch/drive_notes.py`（未提交）。

| 项 | 结果 |
|---|---|
| 菜单四项 | 都渲染正常，`Preset notes…` 可点 |
| 字节计数 | 随输入实时刷新，只数首行；`低音铺底。` = **15 B**（3 B/字） |
| 中文字形 | 字段里有，不缺字 |
| SAVE | 提交并关闭，重开读回原文 |
| CANCEL | **真空操作** —— 已有 `note A: keep me`，输入 `DISCARD ME` 后 CANCEL，重开仍是前者 |
| 提示句 | 原来被省略号切在 `first line …`，改成 `drawFittedText(..., 2, 1.0f)` 折行 |

配套的三个纯数据往返脚本（`verify_notes_roundtrip.py` / `verify_meta_cache.py` /
`verify_notes_visible.py`）全 PASS：`.fxp` 导入 → `.errasynth` 的 `comments` 等于源 `0x49D0`；
中文多行存成 `.fxp` 后 `0x49D0` 是首行且是合法 UTF-8；超长首行截在字符边界。

## 九、同源的第二个洞：导入 `.SerumPreset` 曾把作者与说明丢掉（2026-10-29）

第八节修的是**写**这条路（`0x49D0` 与 `comments`）。同一件事的**读**那头还有一处断的：
**导入 Serum 2 的 `.SerumPreset`**。

### 9.1 断在哪

Serum 2 的元数据头（`XferJson` + uint64 长度 + JSON）里有两个自由文本字段：

| 键 | 内容 | 在 626 份 Factory 预设里的出现次数 |
|---|---|---|
| `presetAuthor` | 谁做的 —— `Audiotent`、`7 SKIES`、`Steve Duda`、`Electric Himalaya` | 626 / 626 |
| `presetDescription` | 一句话说明 —— `dark, detuned stereo bass`、`Soft and subtle vintage strings` | 626 / 626 |

它们和 `.fxp` 的 `0x49A0` / `0x49D0` 是**同一对东西**（作者 + 这声音干什么用的）。

读到侧其实一直是对的：`readPresetMeta()` 早就在解这个头，把 `presetAuthor` / `presetDescription`
映到 author / description，`tags` 单独收着（那几个说的是"怎么做的"，不是"干什么用的"）。
**断的只是导入**：`importSerum2()` 里有两行写死的

```cpp
state["author"]   = "";
state["comments"] = "";
```

于是导入完作者列空着、说明行空着，再存成 `.fxp` 时 `0x49D0` 落的是默认的 `"Init"`。

### 9.2 改法

没有新存储，接回既有的那条链：

- `Serum2Importer::Patch` 加 `presetAuthor()` / `presetDescription()`，都走同一个
  `metaText(key)`（顺手把原来那个没人用的 `presetName()` 也改成走它）
- `importSerum2()` 把这两个值填进 `state["author"]` / `state["comments"]`

`tags` 仍然不动：它是 `Wavetable` / `Mono` / `Granular` / `Arp` 这类"构成"信息，
塞进 style 列就是把两个问题合成一个。

### 9.3 实测（`_scratch/verify_serum2_meta.py`，3 用例 × 7 断言，PASS）

每例走完整条链：`.SerumPreset` → 导入 → 存 `.errasynth`（看 author/comments）
→ 存 `.fxp`（看 `0x49D0`）→ 那个 `.fxp` 再导回来（comments 应回到同一行）。

| 用例 | author | comments / `0x49D0` |
|---|---|---|
| BA - Hidden Bottom Spread | Electric Himalaya | `dark, detuned stereo bass`（25 B） |
| LOOP - Acid Bass Toolbox | Electric Himalaya | 空 → 槽里是 `"Init"`（导出器的默认值） |
| BA - 303 Dirty Macros | Steve Duda | `💥💥Clips 2-11 change Macros 💥💥`（41 B） |

表情那例是刻意选的：62 字节槽里 4 字节序列不能切断，41 B 落盘完整、回导完整。
**同一脚本在未修的 `da71c51` 装机版上是 FAIL 11**（三例 author/comments 全空、三例槽全是 `Init`），
所以这不是"看起来应该有"，是对照出来的。

回归：`scripts/_fxp_save_test.py` 在改动后的构建上仍 `RESULT: PASS`（22 参数 DIFF=0）。
