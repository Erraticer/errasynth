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
