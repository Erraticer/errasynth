# 导出的 Serum 预设为什么没有波表，以及现在怎么给

> 2026-10-26。前一版（`export_to_foreign_hosts.md`，2026-10-25）修的是容器能不能打开；
> 这一版修的是打开之后**里面没有波表**。两条不同的病，前一条已合并，这条是新的。

## 一、结论

| 问题 | 根因 | 改法 |
|---|---|---|
| Serum 打开我们的 .fxp 后**整个预设都是默认值**（波表显示 Basic Shapes） | 参数 chunk 用了「新布局」，长 **126488** 字节；真 Serum 1 只写 **28232**（`0x6E48`）。长度对不上，Serum 整份丢弃 | LFO 搬回经典布局，chunk 收到 `0x6E48`（见「一·补」） |
| Serum 打开我们的 .fxp 后波表是空的 | .fxp 里波表是**路径**（三个 512 字节文本槽），我们写的是**裸表名**；而 `Tables/` 根目录一个 .wav 都没有，真预设 99.8% 写的是 `/Analog/Basic Shapes.wav` 这种带前导斜杠的相对路径 | 导出时把当前波表**写成 wav** 放进 `Tables/ErraSynth/`，ref 写 `/ErraSynth/<表名>.wav` |

「波表写在文件里」这个说法对了一半：**我们自己的**预设（`.vital` / `.errasynth`）里，
波表是生成器描述（groups / components / keyframes），确实在文件里；但 Serum 的 .fxp
**不接受把波表写进参数 chunk**，它只存路径。所以两条路：给文件（本次做的），
或者塞进 .fxp 的第二个 zlib 流（Serum 自己的机制，见第五节）。

## 一·补、真正的病根：chunk 长度 28232（2026-10-26 晚补记）

按第二节把 ref 改成 `/ErraSynth/x.wav`、按第三节把 wav 补上 `clm` chunk 之后，
放进 Serum 的四个样本（t0–t3）**仍然全部显示 Basic Shapes**。说明 ref 与 wav 都不是
第一道门槛。回到容器本身按字节量，才看见真正的差：

| | chunk 解压后长度 | 份数 |
|---|---|---|
| 真库 `BS_Growl_01` 等 | **28232**（`0x6E48`） | 390/400 |
| 真库 `LD-Chime` 等 | 33872（`0x8C10`） | 6/400 |
| **我们的导出** | **126488**（`0x1EE18`） | 0 —— 这个值在真库一次都没出现过 |

126488 来自 `kBlobSize = kLfoBase(0x84D8) + 8 × kLfoStride(0x2D28)`：导出器把 LFO
写在了「新布局」上，而真 Serum 1 用的是**经典布局**，两者差 4.5 倍。

经典布局的各段首尾正好互相咬合，这也是 28232 这个数字的来处：

| 偏移 | 内容 | 长度 |
|---|---|---|
| `0x0000` | 16 条调制记录 × 40 字节 | 0x280 |
| `0x0280` | LFO 形状块 A：4 个 LFO × (curve / X / Y)，每数组 65 doubles，520 B 步长 | 0x1860 |
| `0x1AE0` | LFO 开关记录 A | 0x90 |
| `0x1B70` | LFO 形状块 B（同上） | 0x1860 |
| `0x33D0` | 空档 | 0x90 |
| `0x3460` | params 0..227 | … |
| `0x3BE0` / `0x3C08` / `0x3E08` / `0x4008` | FX 顺序 / osc A·B·noise 的 .wav 路径槽 | … |
| `0x4AE0` / `0x4C48` | params 228..298 / settings | … |
| `0x6DB8` | LFO 开关记录 B（`0x6DB8 + 0x90 = 0x6E48` = chunk 尾） | 0x90 |

`0x1AE0 + 0x90 = 0x1B70`，`0x6DB8 + 0x90 = 0x6E48` —— 两个记录长度都不是凑出来的。
真库里这两条记录的字节（mode `2,2,2,2`、`0x04` 处四个 `0.5f`、`0x14` 处四个 anchor `1`、
`0x30` 处四个 `0.5f`、`0x40` 处四个 `-1`、`0x50` 处四个 `65`）在所有预设里都一样，
所以我们照抄播种，只有 anchor 与 rate 相关的 6 个 flag 按实际值写。

**改法**（`Source/FxpExporter.h`）：

- `kBlobSize = 0x6E48`，LFO 常量换成 `kLfoBlockA/B = 0x0280/0x1B70`、
  `kLfoSetA/B = 0x1AE0/0x6DB8`、`kLfoStride = 520`、`kLfoPoints = 65`
- `writeLfoShape` 从「480 点平铺」改为「重采样到 65 个等距点」（经典数组只有 65 个
  double，读数侧 `buildShape()` 在第一个 X 到 1.0 处截断）
- 开关 flag 从「每个 LFO 一块」改为 feature-major：`kLfoOffFlags + 4*feature + slot`

**验收**：新增 `scripts/_fxp_layout_test.py` 20 项 PASS（chunk 恰为 28232、两块
LFO 的 X 单调 0→1、Y 在 0..1、两条记录的 mode/anchor/sentinel/点数与真预设一致）；
`_fxp_table_test.py`、`_fxp_save_test.py`（22 项 DIFF=0）、`_acceptance.py` 4/4 全过。

## 一·补二、第一道门槛其实是 chunk 版本号（2026-10-27 补记）

布局改对、ref 与 wav 都对，Serum 里仍然显示 Basic Shapes。真正的判定线索不在文件里，
在 **Serum 自己的索引** `%APPDATA%\Xfer\Serumpresetdb.dat`（SQLite，表 `SerumPresetTable`）：

```
DateCreated   PresetDisplayName            PresetRelativePath   Author   ChunkVersion
INVALID       J1 classic 28232 layout      ErraSynth Test       error    0.0
INVALID       ERRA t1 embedded cleared     ErraSynth Test       error    0.0
2026-10-26    E1 real preset ref swapped    ErraSynth Test                1.301   <- 真预设
```

- `DateCreated = 'INVALID'` 就是「Serum 拒收这份文件」，全库 14 行，**全是我们造的**。
- 判废的直接原因是 **`ChunkVersion = 0`**：chunk 偏移 **`0x5548` 一个 float32**，Serum 在
  读任何参数之前先读它；为 0 就整份跳过，所以预设根本不会加载，OSC 自然是默认表。
- 旁证：库里 `User/666.fxp`、`patch.fxp`、`hahah.fxp` 三个坏文件也是 `ChunkVersion = 0`
  → `INVALID`；`User/Real Squarepusher Hours` 版本 0 但没被判废。
- 取值对照（**2842/2860 份真预设的 `0x5548` 与数据库 `ChunkVersion` 完全一致**）：

| chunk 长度 | `0x5548` 版本 | 份数 |
|---|---|---|
| 28232 | 1.214 / 1.215 / 1.213 | 674 / 621 / 473 |
| 28232 | 1.113 / 1.209 / 1.248 / 1.286 | 179 / 135 / 96 / 50 |
| 33872 | 1.301 | 少数 |
| 172736 | 1.357 / 1.363 | 101 / 351 |

⇒ 我们写 28232 的经典布局，版本取 **1.215**（28232 里第二常见，Serum 1.3xx 走升级路径时
命中率最高）。**之前的结论都要降级**：长度 28232 是必要条件，但只是第二道；版本号才是
「这份文件算不算预设」的开关。

**这条也给出了一直缺的自动化判据**：改完文件 → Serum 扫一次 → 读 `Serumpresetdb.dat`
的 `DateCreated`/`ChunkVersion`，`INVALID` 与否是硬信号，不用人眼看 OSC 面板。

> **⚠ 2026-10-27 早更正：上面这段的结论只成立一半，先别当定论。**
>
> 用户实测回来是「只有 E1 可以，V0 real untouched control 也不行」。V0 是**真预设原封不动**
> 只改了名字，它都不行 ⇒ 先怀疑我们自己的容器写入，而不是 Serum。按字节量了 3562 份真文件：
>
> | 字段 | 真库 | 我们 `fxpkit.build` 当时写的 |
> |---|---|---|
> | `0x04` byteSize | **= 整份文件长度**（3563/3564） | ✓ 对 |
> | `0x38` chunkSize | **= 文件长度 − 0x3C**，把 z1 **和** z2 一起算进去（3562/3564） | ✗ 写成 `len(z1)` |
> | 尾 4 字节 footer | **不存在**（3562/3564 在 0x38 跨度后面一个字节都没有） | ✗ 硬加了一个 `len(z1)` |
>
> 所以 V0（带内嵌 z2 的真预设）被我们自己写坏了：`0x38` 报 1708，实际后面还有 4384 字节。
> 「尾巴 4 字节 = 流1 压缩长度」这个说法是**误读**——那 4 字节是 z2 的最后 4 个字节。
>
> 于是：**`J1` 的 INVALID 只能证明「version = 0 → 拒收」**，`V1213/V1215/V1286/V10` 那批
> 在 `Serumpresetdb.dat` 里**根本没有行**（DB 最后写入 00:53，而这批文件是 00:59/01:02 生成的，
> Serum 之后再没扫过），所以「1.215 能不能救」至今**没有被验证过**。
>
> 另外把真 28232 chunk 和我们导出的 chunk 按 4 字节槽做对比（2372 份同族共识 vs 我们）：
> **有 9448 字节真库有数据、我们全是 0**，最大的三块是
> `0x0270-0x0A9C`（2092 B）、`0x1B70-0x238C`（2076 B，第二个 LFO 块整块没写）、
> `0x5550-0x06DB0`（约 5.8 KB，chunk 版本号后面的 double 曲线数组）；
> 另外 `0x4208-0x4800` 的曲线 LUT、`0x4972` 起的元数据块（name/author/category，Serum 的
> 预设列表就是从这里读 Author）我们一个字节都没写。**一个 28 KB 的 chunk 我们有 9 KB 是零**，
> 这才是「我们的 chunk 打不开、真 chunk 一改就开」最可能的解释。

## 二、证据：Serum 的 ref 到底是什么

本机 `Documents/Xfer/Serum Presets/Presets` 下 3689 份 .fxp，读 0x3C08 / 0x3E08 两个槽：

| ref 形态 | 份数 | 例子 |
|---|---|---|
| 带目录、正斜杠 | 2296 | `Analog/Basic Shapes.wav` |
| 带目录、反斜杠 | 373 | `\Analog\Basic Shapes.wav` |
| 裸表名 | **2** | `Sin to Square.wav` |

`Tables/` 根目录的 .wav 数量：**0**（只有 Analog / Digital / Spectral / User / Vowel 等子目录）。

⇒ 裸表名在结构上就不可能命中，以前每一次导出都落回 Serum 的默认表。

## 三、做法（`Source/WavetableExport.h` + `savePreset` 的 .fxp 分支）

1. 取当前表：`Wavetable::getBuffer(frame)`，帧数 `min(num_frames, 256)`。
   引擎是 257 帧，第 257 帧是插值端点（位置 1.0，循环回到起点），Serum 的表是 256，
   本仓库的导入路径也上限 256（`FxpVitalConverter::wavetableToJson`）——丢掉它，
   导出→导入→再导出才是同一个东西。
2. 写 wav：**1 声道 / float32 / 44.1 kHz / 2048 samples 一帧**，帧数由长度推出。
   与真库里的表结构相同（`Analog/MB Saw.wav` 也是 fmt tag 3、1ch、44.1k、256×2048）。
3. 落点：
   - 有 Serum 库 → `<Serum Presets>/Tables/ErraSynth/<表名>.wav`，ref = `ErraSynth/<表名>.wav`（相对，可随库搬走）；
   - 没有库 → `<fxp 同目录>/ErraSynth Tables/<表名>.wav`，ref = 绝对路径（真库里有 21 条绝对路径的 noise ref，Serum 认）。
4. 两个振荡器同一张表 → 只写一份文件、共用一个 ref。
5. 写失败不影响 .fxp 本身：ref 留空（= 无表的 Serum 预设），状态栏说明原因。

## 四、验收（本次构建 `D:\osb-ws_preset`）

`scripts/_fxp_table_test.py`：

```
load: True Harmonic Morph          # 载入 Tables/Digital/Harmonic Morph.wav（256 帧的真表）
ref A = 'ErraSynth/Harmonic Morph.wav'
wav: ...\Serum Presets\Tables\ErraSynth\Harmonic Morph.wav  exists
  f32 1ch 44100Hz 256 frames x 2048
  frame src[0]   vs out[0]  : r=1.0000
  frame src[128] vs out[128]: r=1.0000
  frame src[255] vs out[255]: r=1.0000
RESULT: PASS
```

其余：

| 检查 | 结果 |
|---|---|
| `scripts/_fxp_save_test.py`（22 项参数往返） | PASS，DIFF=0 |
| `scripts/_acceptance.py` | PASS 4/4 |
| 写入的 wav 头 | 与真库表同构（RIFF/WAVE/JUNK/fmt tag 3，float32 1ch 44.1k） |

## 五、B 线：把波表塞进 .fxp 自己（未做，卡在验证手段）

Serum 的 .fxp 结构是：头(0x3C) + **流1**(参数 chunk, zlib) + **流2**(附件, zlib) + 尾 4 字节(=流1 压缩长度)。

流2 的实测规律（3689 份）：

| osc A ref | osc B ref | 流2 |
|---|---|---|
| 有 | 有 | 空（1838 份，全部） |
| 有空 | — | 有数据 |

流2 长度是 **8192 字节的整数倍** = 2048 samples × float32 × N 帧，帧数分布里 256 帧 61 份、
257 帧 53 份、512 帧 56 份，最大 257 帧 = 2,105,344 字节。**ref 槽空 ⟺ 有流2**，
这基本就是「波表内嵌」：第三方 pack 用它在没有外部 Tables 的机器上自包含（>200KB 的 501 份）。
流2 也是混合容器：混着 AnaMark 调律文本（`; AnaMark section…`）和 noise 采样。

**没做下去的原因**：缺一个能自动判定「Serum 认不认」的手段。

- Serum VST3 的 `getStateInformation` 是 `VC2!` + XML 里一段 base64 的自有二进制，
  **不是 fxp 的 chunk**（实测 8560 字节，解出来 6122 字节混淆数据，找不到 `CcnK`/zlib）——
  所以没法借 VST3 的 state 通道把 fxp 喂进去。
- Serum 只在**自己的 preset 浏览器**里读 .fxp，那是 UI 动作；机架里没有命令行入口。

⇒ 下一步要么在 Serum 里人工开一次（几秒），要么做 GUI 自动化。在拿到「认」这个结论之前，
不把这个写法进产品代码：写错一个字段可能让 Serum 连整个预设都拒，比现在更糟。

> **⚠ 2026-10-26 晚更正**：t1–t3 那批内嵌样本当时全部显示 Basic Shapes，但它们的
> chunk 也是 126488 的错误布局（见「一·补」），所以「Serum 不认内嵌流2」这个结论**不成立**，
> 属无效实验。布局修正之后必须重做，才能判断 B 线行不行。同理，E1–E4 那批也只证明了
> 「当时那版不行」，不能区分是 ref 的问题还是容器的问题。

## 六、还没处理

- `ErraSynth/` 目录里会出现只有 1 帧的 `Init.wav`（osc B 停在默认表时）——合法但不美观，
  要不要在「默认表且只有 1 帧」时留空 ref，看 Serum 里实际效果再定。
- 每次保存都重写 2 MB × 2（内容不变也重写）；保存不是高频动作，先不优化。
- noise 那一槽（0x4008）我们从来没写过，`in.noiseRef` 一直是空。

## 七、容器字段的最终结论（2026-10-27，全库 3556 份实测）

之前两个样本各错一半，所以「怎么改都不行」，而且每次都只能证伪一个假设。把库里
3556 份 `.fxp` 全部解容器后，四个字段一次定死：

| 字段 | 真库规律 | 命中 |
|---|---|---|
| `0x04` byteSize | **= 整份文件长度** | 3556/3556 |
| `0x38` chunkSize | **= 文件长度 − 0x3C**，即「zlib1 + zlib2 + 尾 4 字节」 | 3552/3556 |
| 流2（zlib2） | **永远存在**；没有内嵌波表时是固定的 8 字节空流 `78 01 03 00 00 00 00 01` | 3556/3556（1422 份为空流，字节全同） |
| 尾 4 字节 | **= 流1 的压缩长度，小端** | 3552/3556 |

**尾 4 字节不是可有可无**：没有它的 3 份（`666.fxp`/`hahah.fxp`/`patch.fxp`）在
`Serumpresetdb.dat` 里**全部是 INVALID** —— 这是 Serum 自己给出的判决，不是我们推断的。

两个样本各自的错法：

| 样本 | `0x38` | 尾 4 字节 | 结果 |
|---|---|---|---|
| `V0 real untouched control` | ✗ 写成 len(zlib1)=1708，应为 4384 | ✓ 有 | INVALID |
| K 系列（K0–K5） | ✓ 对 | ✗ 没有 | INVALID |
| `E1 real preset ref swapped` | ✓ | ✓ | **唯一能打开的** |

⇒ 之前「尾部 4 字节是误读、真库没有尾字段」这个更正是**错的**，回到最初的读法。
那次审计方法有 bug：先算 `rest = total − 0x3C` 再比 `0x38`，于是尾字节被算进 `rest` 里，
两种写法都得 0，把「有尾」看成了「无尾」。

`Source/FxpExporter.h` 已改成：`0x04 = total`、`0x38 = total − 0x3C`、
写入空流2、末尾写 `<i` 的 `len(zlib1)`。`_scratch/fxpkit.py` 同步修正。

配套的 L 阶梯（`Presets\ErraSynth Test\`，容器不变量全部 PASS）：

| 文件 | 变量 |
|---|---|
| `L0 real rebuilt` | 真 chunk 走我们的容器 —— 容器自检，chunk 与 `BS_Growl_01` 逐字节相同 |
| `L1 ours v1215 real ref` | 我们的 chunk（版本 1.215）+ 真库表 —— chunk 本身能不能开 |
| `L2 ours v1301 real ref` | 同上，版本改成 1.301（E1 能开的版本）—— 版本号是否还有影响 |
| `L3 ours v1301 sidecar` | 同上，ref 指向 `/ErraSynth/Harmonic Morph.wav` —— 边车路径能不能解析 |
| `L4 template plus ours` | 共识模板 + 我们的字节 —— 产品候选形态 |

## 八、L 批实测：容器已通，边车路径已通（2026-10-27 21:40）

用户实测 6 个样本，**只有 `L0` 和 `L4` 能打开**。这一条信息把范围缩到极小：

| 样本 | 内容 | 结果 | 说明 |
|---|---|---|---|
| `L0 real rebuilt` | 真 chunk + 真流2，走我们的容器 | **OK** | **容器写法彻底正确** |
| `L1 ours v1215 real ref` | 我们的 chunk，v1.215，真库表 | INVALID | chunk 本身不合法 |
| `L2 ours v1301 real ref` | 同上，v1.301 | INVALID | **版本号不是门槛** |
| `L3 ours v1301 sidecar` | 同上，ref 指向 `/ErraSynth/...` | INVALID | 同上 |
| `L4 template plus ours` | 共识模板为底 + 我们的字节 | **OK** | 模板救活了 chunk |
| `P1 product sidecar` | 产品真实导出的 chunk + 边车表 | INVALID | 同上，与 L3 同因 |

判读：

1. **容器（`0x04`/`0x38`/空流2/尾长度）已经无懈可击** —— L0 是真预设的 chunk
   原样走我们的写法；K0 是同一个 chunk 走旧写法（INVALID）。同一份 chunk 只换容器
   一好一坏，容器是唯一变量，结论确定。
2. **边车路径可用** —— L4 的两个振荡器 ref 都指向 `/ErraSynth/Harmonic Morph.wav`，
   能打开 ⇒ 我们写在 `Tables/ErraSynth/` 下的 wav + `clm ` chunk 是被认可的。
   A 方案（伴生 wav + ref）成立，不需要内嵌流2。
3. **卡点只剩 chunk 内容** —— 我们的 chunk 与"能打开"的 chunk 之间，唯一差别是
   **15012 字节的脚手架**（模板有值、我们写零），共 53 段。

## 九、chunk 布局的完整解（2026-10-27）

把缺失的 53 段按结构归类后，整个 28232 字节的 chunk 是这样组织的：

| 区间 | 大小 | 内容 |
|---|---|---|
| `0x0004-0x0A9C` | 2712 | 前置曲线/LFO-A 数组（全库 0% 一致，属预设私有） |
| `0x0280` 起，步长 **520** | | LFO 点数组：520 = **65 点 × 8 字节(double)** |
| `0x1B70-0x238C` | 2076 | 第二组 LFO 块（全库 **96.7%** 字节相同 ⇒ 格式默认值） |
| `0x2CB4-0x3BF0` | 3900 | 参数默认值 / 包络默认 |
| `0x3C08/0x3E08/0x4008` | 3×512 | osc A / osc B / noise 的波表 ref 文本槽 |
| `0x4208-0x4978` | 1884 | 曲线 LUT |
| `0x4972` / `0x49A0` | 64 / 64 | **预设名 / 作者**（浏览器里显示的 Author 从这里读） |
| `0x4C48` | | settings 区 |
| `0x5548` | 4 | chunk 版本号 float32 |
| `0x5550-0x6DB0` | 6240 | **12 段 × 520** 的 double 曲线数组，`0x5550 + 12×520 = 0x6DB0` 严丝合缝 |
| `0x6DB8` | 0x90 | LFO 开关记录 B，`0x6DB8 + 0x90 = 0x6E48` = chunk 尾 |

即：**520 字节 = 65 个 double**，`0x5550` 后面正好 12 组（4 个 LFO × 3 条曲线），
这说明之前把 LFO 点当成 4 字节 float 写是错的，点数组是 double。

## 十、Q 批：减法实验（进行中）

`L4` 是唯一能打开的"我们造的"文件，所以有效实验是**从 L4 减**：删掉一块看还开不开。
删得掉 ⇒ 那块永远不用复现。

| 文件 | 从 L4 删掉的块 |
|---|---|
| `Q1 product shape` | 不删；改为我们的 name/author + noise ref 清零（产品形态） |
| `Q2 no tail dbl` | `0x5550-0x6DB0` 12 组 double 曲线（6240 B） |
| `Q3 no front` | `0x0004-0x0A9C` 前置数组（2712 B） |
| `Q4 no LFOB` | `0x1B70-0x238C` 第二 LFO 块（2076 B） |
| `Q5 no default` | `0x2CB4-0x3BF0` 参数默认（3900 B） |
| `Q6 no LUT` | `0x4208-0x4978` 曲线 LUT（1884 B） |

## 十一、Q 批实测：五个块都能删，只有 Q1 挂了（2026-10-27 22:00）

用户实测：**除 Q1 外都生效**。这条结果的信息量很大，方向反过来了。

| 样本 | 内容 | 结果 |
|---|---|---|
| `Q1 product shape` | 不删块，只换 name/author + noise ref 清零 | **挂** |
| `Q2 no tail dbl` | 删 6240 B double 曲线 | 生效 |
| `Q3 no front` | 删 2712 B 前置数组 | 生效 |
| `Q4 no LFOB` | 删 2076 B 第二 LFO 块 | 生效 |
| `Q5 no default` | 删 3900 B 参数默认 | 生效 |
| `Q6 no LUT` | 删 1904 B 曲线 LUT | 生效 |

两条推论：

1. **五个大块各自都不是必需的。** 删掉任何一块都能开 ⇒ 我们的 chunk 打不开，
   原因不在这五个大块，而在**剩下的零散小段**里。
2. **Q1 的失败是我的写入 bug，不是格式问题。** Q1 同时改了 4 个地方，其中两处越界：
   `name` 用了 64 字节窗口（从 `0x4972` 一路写到 `0x49B2`），把 `0x4994` 的参数和
   `0x4998` 的两个 flag 清零；`author` 也用 64 字节窗口，擦掉了 `0x49D0` 的 category。

## 十二、元数据字段的真实边界（2372 份 28232 同族实测）

| 字段 | 偏移 | 宽度 | 实测内容 |
|---|---|---|---|
| name | `0x4972` | **34 B**（正好止于 `0x4994`） | 最长 34 字符，`BASS - T-rex with propeller choppers on its head lol` |
| 参数 | `0x4994` | 4 B float32 | 高度集中：0.1531（1923 份）、0.1511、0.1561 |
| flags | `0x4998` | 8 B = 2×float32 | 只有 0.0 或 1.0 两种取值（`0000803f`） |
| author | `0x49A0` | **48 B**（止于 `0x49D0`） | 最长 28 字符 |
| category | `0x49D0` | 64 B | 最长 62 字符 |

**header 名与 chunk 名不需要一致**：2372 份里 63 份不一致（都是 header 被截到 27 字符），
`L4` 本身就是不一致且能打开。header 的 28 字节窗口是 `0x1C..0x38`，存的是名字前 27 字符。

## 十三、T1：最小脚手架实验

既然五个大块都能删，那真正必需的东西就在这 16 段、**980 字节**的零散小段里：

| 区间 | 大小 | 内容 |
|---|---|---|
| `0x013C4/0x015CC/0x017D4/0x019DC` | 4×4 | 四个 `1.0f` |
| `0x04008` | 20 | noise 表路径（模板里是别人的 `Organics/AC hum1.wav`） |
| `0x04994-0x049AC` | 24 | 参数 0.1531 + 两个 flag + author 头 |
| `0x049D0` | 4 | category 起始 |
| `0x04A58-0x04A64` | 12 | macro 名区 |
| `0x04A80/0x04AA0/0x04AC0` | 3×8 | `Macro 2/3/4` |
| `0x04AE0-0x04B60` | 128 | 高参数区默认值（0.5 / 1.0 交替）—— **正好是我们的 `kParamsHighOff`** |
| `0x04B80-0x04BA0` `0x04BBC-0x04BDC` `0x04BF8-0x04C00` | 72 | 更多参数默认 |
| `0x050E0-0x05388` | 680 | 未知（98 份里字节高度一致） |

`0x4AE0` 就是导出器的 `kParamsHighOff`：模板在这里是 0.5/1.0 的默认值，我们写的是参数值 0。
这些段作为**常量**写入，与预设内容无关。

已生成 4 个样本，容器 5 项断言全 PASS：

| 文件 | 只变这一个量 |
|---|---|
| `S1 noise cleared` | 只清 noise 表引用（其余同 L4） |
| `S2 metas only` | 只按真实宽度写 name/author/category（`0x4994` 与 flags 保持模板值） |
| `S3 product metas` | S2 + 清 noise —— **产品形态** |
| `T1 scatter only` | 我们的 chunk + 仅 980 B 零散段（不带那五个大块）+ 产品元数据 + 边车表 |

判读：

* `S2` 过 ⇒ 元数据写法正确（Q1 的锅确认在越界）。
* `S3` 过 ⇒ 出货形态成立。
* `T1` 过 ⇒ **15012 字节模板完全不需要**，只需 980 字节常量，方案彻底干净（无版权与维护负担）。
* `T1` 挂 ⇒ 五个大块里确有必需段，改用"模板为底"（`L4` 形态）出货。

S1 / S2 / S3 / T1 **四个全过**（erra 2026-10-27 22:00 实测）。

## 十四、编译产物兑现脚手架：0x4B80 起那 128 字节不是脚手架（2026-10-27 22:35）

把第十三节的常量写进 `FxpExporter.h` 的 `applyFormatConstants()`，再拿
`scripts/_fxp_save_test.py` 存一份真导出，与 T1 逐字节对：

```
container  byteSize / chunkSize / empty z2 / trailer   全 True
scaffolding vs T1
  0x04994-0x04998     4 B  OK      name 与 flags 之间的标量 0.1531
  0x04AE0-0x04B60   128 B  OK      Mod17..32 amt/out 默认值
  0x00280-0x00500   640 B  OK      调制记录 16..31（全库逐字节相同）
  0x050E0-0x05388   680 B  OK      16×40 B 曲线记录 + 37 B 终止符
diff vs T1: 317 字节 / 37 段，全部落在"参数""元数据""引用"三类里
VERDICT scaffolding=PASS  non-parameter diffs=0
```

**一处判据修正**：第十三节把 `0x4B80-0x4BA0`、`0x4BBC-0x4BDC` 也算成脚手架，
是错的 —— 那两段是参数槽，不是常量：

| 偏移 | 参数名 | 索引 |
|---|---|---|
| `0x4B9C` | `LFO3 Rise` | `kParamNames[275]` |
| `0x4BBC` | `LFO3 Delay` | `kParamNames[283]` |
| `0x4BC8` | `LFO6 Delay` | `kParamNames[286]` |
| `0x4BCC` | `LFO7 Delay` | `kParamNames[287]` |

（`0x4AE0 + 4*(i-228)`，275 ⇒ `0x4B9C`。）`applyFormatConstants` 先写库默认
0.5 / 0.5 / 7⁄31 / 1.0，随后 `Params` 用源预设的真实值覆盖 —— 新预设没有 fade / delay，
所以落 0。T1 在这四个槽是库默认值，于是被判成 DIFF。**这是正确导出被误判**，
不是缺陷；判据已改（`verify_export_vs_t1.py`）。

0 是合法值：全库 2372 份里 1.5–3.2% 这四个槽就是 0（同一批 `BA -` 预设，整块偏空），
不是不可能出现的状态。但既然它是与 T1 唯一残留的字节级差异，单独留一个样本测掉。

### U 批（3 个样本，全部来自同一次真导出）

| 文件 | 只变这一个量 | 挂掉说明什么 |
|---|---|---|
| `U1 product` | 无（真导出，只把 A/B 指向 256 帧 `Harmonic Morph.wav`） | 出货候选；`U1` 过就收工 |
| `U2 library modrec` | 恢复 T1 的调制记录 0..15（其余同 U1） | 我们写的调制矩阵脚手架被 Serum 拒 |
| `U3 lfo defaults` | 四个 LFO 参数槽改回库默认（其余同 U1） | Serum 不接受这四个槽为 0 |

单变量性已用字节比对确认：`U2` 与 `U1` 只差 `0x0003-0x027B`（外加名字），
`U3` 与 `U1` 只差 `0x4B9F/0x4BBF/0x4BC8-0x4BCB/0x4BCE-0x4BCF` 八个字节（外加名字）。


## 十五、LFO 块的编码：65 个槽不是 65 个采样（2026-10-27 23:25）

era 反馈「LFO 这块感觉不是很对齐」。查下来导出器把 LFO 写错了，而且是语义层面的错。

### 真库的约定（2373 份 28232 字节 chunk，18984 个 LFO slot）

| 观察 | 数字 |
|---|---|
| 控制点之后那些槽填什么 | `(1.0, 1.0)`，占 **98.6%**（18720/18984） |
| 第 65 槽（index 64） | `(0.0, 0.0)`，占 **88%**；剩下 5% 是 `-1.6e306` 级垃圾 double |
| 真实控制点数 | **2 点 9989 / 3 点 7243** / 1 点 999 / 5 点 302 / 4 点 232 … |
| 默认形状 | X = `0, 0.5, 1` + 填 1.0 + 尾 0；Y = `1, 0, 1` + 填 1.0 + 尾 0（V 形） |
| curve 数组默认值 | **0.4999999701976776**（1227236 / 1228000 个值）—— 见下 |

`switch record +0x50` 的 int 是 **65**（数组容量），不是点数，别拿它判长度。

读侧 `FxpImporter::buildShape` 早就照这个规则写：**数到第一个 `X >= 1.0` 为止**。
问题在写侧 —— 旧的 `writeLfoShape` 吐 65 个均匀递增点（`i/64`），第一个 1.0 落在
第 65 槽，于是 Serum 读到 **65 个控制点**。真库 98% 的 LFO 只有 2～3 个点，
所以打开后曲线变成一把 65 齿的梳子；拐点若不在 `1/64` 的整数倍上还会被削角。

### curve 数组是 float 加宽成 double

0.5 在 float 和 double 里都精确，真库却不是 0.5：

```
真库  000000e0ffffdf3f  →  0.4999999701976776
我们  000000000000e03f  →  0.5
```

`0x3FDFFFFFE0000000` = `(double)0x3EFFFFFF`，也就是 **float 的 0.5 下方一格**
（`nextafter(0.5f, 0)`）。说明 Serum 内部按 32 位算这条中立值，落盘时加宽到 8 字节。
导出器现在直接写这个加宽值，LFO 块可以逐字节对上真库。

### 改法

`writeLfoShape` 重写：

1. 直接写引擎 `LineGenerator` 的点（X 强制单调非降，Y clamp 0..1），不采样；
2. 点数 < 2 时回落 Vital 默认三角波（单点没有段，`buildShape` 会整条丢弃）；
3. 末点 X 不足 1.0 就补一个 `(1.0, y_last)`，否则 Serum 找不到终点；
4. 只给 **多于 64 个点** 的曲线做重采样（Vital 上限 100 点）；
5. 剩余槽填 `(1.0, 1.0)`，第 65 槽写 `(0.0, 0.0)`；
6. curve 逐段写，默认 `nextafter(0.5f, 0)`，只有 power 非零才动（`0.5 + pw/24`）。

### 验收

| 检查 | 结果 |
|---|---|
| 保存往返（22 项参数） | **22/22 DIFF=0**，容器 6 项断言 PASS |
| 导出文件 LFO 块 vs 真库 `BS_Growl_01` | A 块 12 个数组 **全等**；B 块只差 LFO5-8 的形状（那是该预设改成 Linear，我们是三角波，正确） |
| `verify_lfo_roundtrip.py`：导入真库 → 导出 → 比形状 | 3 个预设 24 个 slot，**23 个 maxd=0**，1 个 `5.3e-09`（Vital 点是 float） |

唯一的结构性差异：`FxpVitalConverter::lfoToVital` 的 `closeLoop` 会把末点 Y 换成首点 Y
（Vital 的 LFO 是循环的，首末不接会在相位回绕处跳变）。所以 `BS_Growl_04` 那条
`(1.0, 0.0)` 结尾的曲线，导出后末点是 `(1.0, 1.0)` —— 它反映的是 **引擎里真实的曲线**，
不是写丢了。要让 Serum 里看到的东西等于 ErraSynth 里看到的东西，这一处必须跟随引擎。

## 十六、能打开之后：演奏无声（2026-10-29）

### 现象与根因

Serum 打开导出文件一切正常——浏览器里有名字、有作者、波表也在——按键盘**一点声音
都没有**。问题不在容器、不在元数据、不在波表引用：**在参数槽的初始值**。

chunk 是 `resize(28232, 0)` 建起来的，299 个参数槽存的都是**归一化**值，所以 `0`
是那个旋钮范围的最低端，不是中间。绝大多数槽的"最低端"无害（`A CoarsePit` 的
最低端只是 -100% 的粗调），但管发声的那几个槽，最低端就是**关到底**。

而 `MasterVol`（slot 0）**这个写入器从来没有写过**。

### 实测：真库 vs 我们

`scripts/_fxp_silence_audit.py` 逐槽对比真库与本项目的导出：

| | MasterVol |
|---|---|
| 真库 1500 份 `.fxp` | 中位 **0.700**，p10 **0.507**，**无一低于 0.5** |
| 我们导出的 | **0.000** |

```
idx  name          lib med   lib p10      ours      flag
0    MasterVol       0.700     0.507     0.000      ZERO
```

最小对照（`_scratch/forge_master.py`）：拿一份我们的导出，**只把 `0x3460` 那一个
float32 从 0.0 改成 0.7**，按同样的容器规则重建文件。两个 chunk 逐 4 字节槽比对，
**只有一处不同**。这一份给到 Serum，要么响、要么不响，没有别的变量。

### 修法：参数层的一层中性默认

`applyNeutralDefaults()`，与 `applyFormatConstants()` 同性质（真库每份预设都带的
值，不是音色选择），但放在**参数层**、在所有转换之前，所以转换照样覆盖它。

| 槽 | 值 | 依据 |
|---|---|---|
| `MasterVol` | 0.700 | Serum 出厂默认 = 真库中位；p10 0.507，无一低于 0.5 |
| `Amp.` | 0.500 | `kParamRanges` 里是 `{0,0,0}`（不是旋钮），1500 份**全是 0.5** |
| `OscAPitchTrack` / `OscBPitchTrack` | 1.000 | p10 也是 1.0，全库一致；为 0 时每个键同一个音高 |
| `Mast.Tun` | 0.500 | 0 音分，不是 -100 |
| `Pitch Bend` / `Bend U` / `Bend D` | 0.500 / 0.542 / 0.458 | 真库中位 |
| `PortCurve` `Fil Stereo` `Sub Osc Pan` | 0.500 | 中位 |
| `Chaos1/2 Rate` | 0.251 | 中位 |
| `A/B RandPhase` | 1.000 | 中位（p10 是 0，有分歧，取默认） |
| `A/B UniBlend` | 0.750 | 中位 |
| `A/B Uni LR` | 1.000 | p10 也是 1.0；为 0 会把 unison 的立体声塌到一侧 |
| `A/B Uni Warp` `A/B Uni WTPos` `A/B CoarsePit` | 0.500 | 中位；`CoarsePit` 为 0 是 -100% 粗调 |

`Amp.` 值得单独说：它在范围表里是 `{0,0,0}`，`norm()` 对它只能给出 0.5——所以 0.5
不是"算出来的中性值"，而是**唯一在能发声的文件里观察到的值**。

### 回归

`scripts/_fxp_layout_test.py` 加三条针对性断言：`MasterVol > 0.4`、`Amp. == 0.5`、
两个 pitch track `> 0.9`。

| 文件 | 结果 |
|---|---|
| 修复后的导出 | **24/24 PASS** |
| 把 `MasterVol` 打回 0 的同一份文件 | **23/24**（断言抓到） |
| `scripts/_fxp_save_test.py` | `RESULT: PASS`，22 参数 DIFF=0 |

### 顺带修的两条本来就红的断言

都不是本次改动引入的：

- **chunk 版本上界写成 1.30**，而 `Chunk::kChunkVersion` 是 **1.301** ——低了一千分之
  一，每个文件都红。
- **LFO 的 `X ascends 0->1` 要求 slot 64 == 1.0**，而写入器按实测把最后一个槽填
  `(0, 0)` 当哨兵（真库 88% 如此）。断言改为只看前 64 个槽。

### 还没有对齐的（不是缺陷）

审计里还剩 70 个"真库比我们高 0.15 以上"的槽，逐个看过，都不属于这一类：

- **由转换决定**：`A Vol`、`Env1 Sus/Dec`、`Fil Cutoff`、`Fil Mix`、`B Vol` 等，
  它们等于该预设自己的引擎值，本来就该和真库中位不同。
- **开关状态**：`Dist/Comp/EQ/Hyp Enable` 我们写 0（关），真库中位是 1.0（开）。
  那是音色，不是格式。
- **矩阵显示值** `Mod 1..16 amt/out`：我们只写实际用到的槽的记录，未使用槽的
  params 值仍是 0，而真库是 `(0.5, 1.0)`。**只影响 Serum 矩阵里的显示，不影响发声**，
  这一轮没动。
- **`Hyp_*`**：Hyper 还没有做转换。
