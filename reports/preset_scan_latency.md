# 预设库卡顿：测量报告

> 只测量，未改任何代码。测量对象：`D:\errasynth\ErraSynth.exe`（装机版 main `c7a80d3`，11:28 装）。
> 已核对：`scanPresetLibrary()` / `readPresetMeta` / `preset list` 三段代码在 `c7a80d3` 与当前工作树之间无差异，
> 所以下面的行号与结论对装机版成立。

## 一、结论

**"转预设"本身不慢，慢的是列预设库。** 导入一份 Serum 1 预设实测 216 ms（3 KB）/ 279 ms（44 KB），
trace log 里 `start` 与 `done` 落在同一秒。真正让界面卡住的是 `scanPresetLibrary()`：
它在**消息线程同步执行**，冷启动 12.41 s，缓存过期后重扫 ~10.3 s。

所以之前"策略有问题"的直觉是对的，但问题不在"要不要缓存"，而在三处实现细节。按贡献排序：

| # | 病灶 | 实测成本 | 性质 |
|---|---|---|---|
| 1 | 每个预设做 **3 次**文件属性查询（`existsAsFile` + `getSize` + `getLastModificationTime`） | **6.6 ~ 12.8 s** | 结构性：数据在枚举时已经拿到了，却又去问系统三遍 |
| 2 | 3553 份预设被**两个根各走一遍**（`Serum 2 Presets\Presets\S1 Presets` 是指向 Serum 1 的 junction） | 上面那条的 **45% 是重复劳动** | 结构性 |
| 3 | `preset list` 每条 entry 又调一次 `e.file.getSize()`，而 `e.size` 就在同一个结构体里 | **2.6 s**（全库 7916 条） | **纯 bug，一行改** |
| 4 | 缓存窗口 `kPresetCacheMs = 5000`，短于"点开→听两秒→再点开"的节奏 | 每次点开都可能全量重扫 | 参数 |

次要项（合计 ~1.5 s）：626 份 `.SerumPreset` 各 `open` 一次、读几百字节头部（样本 325 B，1.05 s）；
140 份 `.vital/.errasynth`（117 + 17 + 6）全文读 + JSON 解析（120.9 MB，0.47 s）；7938 条 `compareNatural` 排序 12 ms。

## 二、真机时序（控制口，一次请求一条连接）

| 请求 | 耗时 | 条目 |
|---|---|---|
| `list library=ErraSynth`（**冷**，只有 24 条） | **12414 ms** | 24 |
| 同上，5 s 内再发（缓存命中） | **29 ms** | 24 |
| `list`（全库，缓存命中） | **2632 ms** | 7916 |
| `list library=Serum 2`（缓存命中） | **1817 ms** | 4179 |
| `list library=Serum`（缓存命中） | **1284 ms** | 3617 |
| `preset`（只读当前名） | 28 ms | — |
| `import` 小 fxp 3 KB | 216 ms | — |
| `import` 中 fxp 44 KB | 279 ms | — |

> 条目数说明：Python 侧逐根数出 7938 条（ErraSynth 24 + Serum 3617 + Serum 2 4179 + Vital 118），
> 控制口回答 7916 条。差的 22 条（0.3%）没有逐条核对，不影响任何结论。

读法：

* 冷启动那条**只要 24 条结果也要 12.4 s** ⇒ 这段时间全部是扫描，与返回多少条无关。
* 缓存命中 24 条只要 **29 ms** ⇒ 缓存本身是有效的，问题只在窗口太短。
* 但缓存命中 7916 条要 **2632 ms**，且随条目数线性增长（0.33 ~ 0.43 ms/条）⇒ **回复路径里还有一笔按条计的成本**，
  这一笔与扫描无关，独立存在。

## 三、逐项证据

### 1. 三次属性查询：6.6 ~ 12.8 s（最大头）

`PluginProcessor.cpp:1921`：

```cpp
if (f.existsAsFile())                 // GetFileAttributes          → 第 1 次
{
    e.size       = f.getSize();       // GetFileAttributesEx        → 第 2 次
    e.modifiedMs = f.getLastModificationTime().toMilliseconds();  // GetFileAttributesEx → 第 3 次
}
```

JUCE 侧逐条核对过（`juce_Files_windows.cpp`）：`existsAsFile()` 走 `getAtts()` → `GetFileAttributes()`（:79），
`getSize()` 自己发一次 `GetFileAttributesEx`（:544），`getLastModificationTime()` → `getFileTimesInternal()`
再发一次 `GetFileAttributesEx`（:553）。**三次都是独立 syscall，没有共用。**

7938 条 × 3 = 23 814 次。Python 侧等效测量（同一批文件）：

| 做法 | 耗时 | 每条 |
|---|---|---|
| `os.stat` × 1 | 4.03 s | 0.507 ms |
| `os.stat` × 3 | 12.75 s | 0.535 ms/次 |
| 同一文件重复 2000 次 | — | 0.233 ms/次 |

注意最后一行：**连同一个热文件也要 0.23 ms**。这说明成本不在 NTFS，而在路径解析 + 杀软/filter driver 的回调上，
所以它只能靠"少发请求"消掉，没法靠"让磁盘更快"。

两次完整阶段计时里这一项分别是 6.58 s 和 12.75 s —— **同一份工作，抖动接近 2 倍**。这就是"有时候特别卡，
有时候还行"的来源：机器状态（Defender 扫描、其它进程）直接影响这个乘数。

### 2. junction 让 45% 的条目是重复的

```
Serum 1 根   3617 个唯一文件
Serum 2 根   4179 个唯一文件（内含 626 个 .SerumPreset）
两库共享     3553 个（同一 file index）
扫描条目     7938 = 4385 唯一 + 3553 重复
```

`Serum 2 Presets\Presets\S1 Presets` 是指向 `Serum Presets\Presets` 的链接，`findChildFiles(..., true)` 默认跟随它。
于是那 3553 份预设被枚举两次、属性查询 6 次、`readPresetMeta` 调用两次（但 `.fxp` 会立刻 return，所以这项不亏）。

界面侧靠 `PresetBrowserPage::markDuplicates()` 事后去重（257 次 `getLinkedTarget`，51 ms），
但**扫描阶段的钱已经花掉了**，而且 `preset list` 返回的仍是 7938 条（含重复）。

### 3. `preset list` 每条又 stat 一次：2.6 s

`ControlServer_Preset.cpp:237`：

```cpp
files.push_back (Json {
    { "name", e.name.toStdString() },
    { "library", e.library.toStdString() },
    { "path", e.relPath.toStdString() },
    { "bytes", (int64) e.file.getSize() } });   // ← 每条一发 GetFileAttributesEx
```

`e.size` 在扫描时已经存好了，这里却又去问系统。7916 条 × 0.33 ms ≈ 2.6 s，与实测完全吻合
（Serum 3617 条 → 1284 ms，Serum 2 4179 条 → 1817 ms，全库 7916 条 → 2632 ms，全部落在 0.33–0.43 ms/条）。
换成 `e.size` 即得，行为完全等价（文件不存在时两者都是 0）。

### 4. 缓存窗口 5 s

`PluginProcessor.cpp:1866` `constexpr juce::uint32 kPresetCacheMs = 5000;`

缓存键是"根目录列表"，只在 `invalidatePresetLibraryCache()`（存档、导入转换）与 SETUP 路径变化时主动失效。
5 s 比人的操作间隔短：点开菜单（扫描 ≈12 s）→ 选一份（导入 0.25 s）→ 听 → 再点开（超过 5 s）→ **又是 12 s**。

### 5. 阶段占比（Python 等效复刻，一次完整走查）

| 阶段 | 说明 | 耗时 | 占比 |
|---|---|---|---|
| A 枚举 | 4 个根递归，无扩展名过滤 | 0.59 s | 7% |
| B 过滤 | `hasPresetExtension` | <2 ms | 0% |
| C 属性 | 7938 × 3 = 23 814 次 | 6.58 s | **79%** |
| D1 头部 | 626 份 `.SerumPreset` open + 读 325 B | 0.67 s | 8% |
| D2 正文 | 140 份 `.vital` 全文 + JSON（120.9 MB） | 0.47 s | 6% |
| E 排序 | 7938 条 | 12 ms | 0% |
| F 载荷 | 序列化 | 8 ms | 0% |
| 合计 | | **8.34 s** | |

真机 12.41 s 比这多出的 ~4 s 是 JUCE 侧的开销（10927 个 `File` 对象的 `String` 路径构造、
`compareNatural` 的逐字符比较、以及那一轮更慢的属性查询），没有单独切分，这里不硬猜。

## 四、我上一轮的判断要修正

上一轮我把"枚举了 6700 个非预设文件"列为四大问题之一。**实测不成立**：
Serum 2 根只枚举（不过滤）0.26 s，枚举并过滤 0.27 s，差 10 ms。
非预设文件只占 A 阶段的零头，加扩展名 wildcard 最多省 0.2~0.3 s。这条从待办里划掉。

同理，"junction 造成重复遍历"确实存在，但它的危害不是"多走一遍目录"（那才 0.2 s），
而是"让 3553 个文件的所有下游成本翻倍"——这个区别决定修法应该剪枝在枚举处，而不是加过滤。

## 五、修法（按性价比，未实施）

### A. 一行：`preset list` 用 `e.size`

`ControlServer_Preset.cpp:237` `e.file.getSize()` → `e.size`。**全库 2632 ms → 预计 50~100 ms**（剩的是 JSON 构造与
1.3 MB 传输）。零风险、零行为变化。AI 页那条 `preset list` 会立刻变快。

> 注：这条只影响控制口。菜单/浏览器不序列化 JSON，所以它**不解决"点开卡 12 秒"**。

### B. 枚举时把 size/mtime 一起带出来（解决 79%）

用 `directory_iterator` / 一次 `FindFirstFileW` 循环，`WIN32_FILE_ATTRIBUTE_DATA` 里的
`nFileSizeLow` 和 `ftLastWriteTime` 就是现成的，不需要再问系统三遍。

Python 侧已经用 `os.scandir()` 证明这条路可行（同一批 10927 个目录项）：

| 做法 | 耗时 | 每条 |
|---|---|---|
| walk + `os.stat` | 6.63 s | 0.607 ms |
| `scandir` + `entry.stat()` | **0.42 s** | 0.038 ms |

**16 倍**，而且 0.42 s 比纯 walk 的 0.62 s 还低——说明这份数据本来就是枚举免费带回来的。
C++ 侧改法：`juce::RangedDirectoryIterator` 的 `DirectoryEntry` 不带属性，需要自己写一层
`FindFirstFileW/FindNextFileW`（约 60 行，只在这一个函数里用），或者一次 `scandir` 后
把 `size/mtime` 填进 `PresetEntry`。

预估：12.4 s → **3~4 s**（剩 walk 0.6 + 头部 1.05 + vital 0.47 + JUCE 固定开销）。

### C. 枚举时剪掉 junction（解决那 45%）

在递归里跳过"真身在另一个已扫根之内"的目录。判据用 `getLinkedTarget()`（已经有 memo 化的先例），
一次判定省 3553 个文件的全部下游成本。

预估：在 B 之上再降 **35~45%**，3.5 s → **2 s 左右**；同时 `preset list` 不再返回重复项，
`markDuplicates()` 那 51 ms 也可以退化成"只在两库真的重叠时才算"。

### D. 后台线程 + 长窗口（解决"卡住"这件事本身）

前三项都是"让它更快"，但 12 s 级的同步操作放在消息线程上，无论多快都会在冷盘/杀软抖动时冻住界面。

* `kPresetCacheMs` 5000 → 600000（10 分钟），只在存档/导入/REFRESH 时失效。
* `scanPresetLibrary()` 改成后台执行 + 扫完回调刷新；调用方先拿"上一次的结果"（哪怕过期），不留空白。
* 可选：`path + size + mtime` 为键的磁盘元数据缓存，把 626 次 open + 140 次全文解析降到第二次启动接近 0。

预估：冷启动首帧不冻（先显示旧列表/骨架），后台 2~3 s 补齐；之后的点开全部 <30 ms。

### 建议顺序

A 单独一轮（10 分钟，可当场验收）；B + C 同一轮（半天，逻辑全在 `scanPresetLibrary` 与其邻近函数，
不碰线程模型）；D 单独立项（要动 UI 线程契约，值得单独评审）。

## 六、还没测的

* **菜单构建本身的成本未测。** `showBrowser()` 要把 7916 条拼成两级 `PopupMenu`（根 → 文件夹 → 条目），
  这段没有可用的计时口，只能用 GUI 自动化掐秒表。若 B/C 做完后菜单仍然"点开一顿"，下一个就查它。
* **`preset list` 回复路径里除 `getSize` 之外是否还有按条成本**，未单独分离（相差 <100 ms，暂不值得）。
* 冷启动 12.41 s 与 Python 复刻 8.34 s 的 4 s 差额，未逐段归因。

## 七、复现脚本

主树 `_ws/`（gitignored）：

| 脚本 | 作用 |
|---|---|
| `_profile_scan_stages.py` | 按 A~F 六阶段计时，一次完整走查 |
| `_profile_stat_cost.py` | `os.stat` ×1/×2/×3 单价，以及头部解析真实成本 |
| `_profile_stat_alt.py` | 枚举内取 size/mtime 的收益（scandir vs stat） |
| `_probe_cache_hit.py` | 冷/命中/按库/按载荷的控制口时序（本报告第二节） |
| `_probe_scan_split.py` | 早前的扫描 vs 载荷分离 |
| `_probe_scan_content.py` | 装机后内容验收：条目数 / 重复名 / 两库各导入一份 |

## 八、实施与复测（2026-10-24 21:20）

A、B、C 已落 main：`779a5ef`（A，一行）、`14499cf`（B+C，扫描重写），merge `571caee`。
真机装机后复测：

| 指标 | 改前 | 改后 |
|---|---|---|
| `preset list` 冷启动（只 24 条） | 12414 ms | **2841 ms** |
| 缓存命中 · 全库 | 2632 ms | **55 ms** |
| 缓存命中 · Serum 2 | 1817 ms | **37 ms** |
| 缓存命中 · Serum | 1284 ms | **49 ms** |
| 缓存命中 · 只读名字 | 28 ms | 10 ms |
| 条目数 | 7916 | **4387** |
| 含 `S1 Presets` 的条目 | 3553 | **0** |
| 同名重复（组） | 3553 | **0** |
| `bytes` 为 0 的条目 | — | 0 |
| 分库 | — | ErraSynth 26 / Serum 3617 / Serum 2 626 / Vital 118 |
| 导入血清 1 / 血清 2 | 216 / 279（改前基准） | 212 / 352 ms，ok |

条目数从 7938 掉到 4387，唯一文件数不变（Python 侧按 file index 核对：丢失 0、多出 0）。

冷启动剩下的 2.8 s 未再细分，大致是：626 次 `.SerumPreset` 头部 open ≈1.05 s、
140 份 `.vital` 全文 ≈0.47 s、枚举 ≈0.5 s，其余是进程刚起时的首次绘制与工厂预设播种。
要再往下压就只剩 D（后台线程 + 长窗口 + 磁盘元数据缓存）。

装机器：exe `6b9177a9dc66d3f01fb17a5d09987cc8`、vst3 `c2d899fa8efd884d4d6c2c1072c61c79`（两处）
已装；VST2 dll 被 FL Studio（`FL64`）占用，待关闭后补装——构建产物 21:20:48 已就绪。

