# 导出的 Serum 预设为什么没有波表，以及现在怎么给

> 2026-10-26。前一版（`export_to_foreign_hosts.md`，2026-10-25）修的是容器能不能打开；
> 这一版修的是打开之后**里面没有波表**。两条不同的病，前一条已合并，这条是新的。

## 一、结论

| 问题 | 根因 | 改法 |
|---|---|---|
| Serum 打开我们的 .fxp 后波表是空的 | .fxp 里波表是**路径**（三个 512 字节文本槽），我们写的是**裸表名**；而 `Tables/` 根目录一个 .wav 都没有，真预设 99.8% 写的是 `Analog/Basic Shapes.wav` 这种带目录的相对路径 | 导出时把当前波表**写成 wav** 放进 `Tables/ErraSynth/`，ref 写 `ErraSynth/<表名>.wav` |

「波表写在文件里」这个说法对了一半：**我们自己的**预设（`.vital` / `.errasynth`）里，
波表是生成器描述（groups / components / keyframes），确实在文件里；但 Serum 的 .fxp
**不接受把波表写进参数 chunk**，它只存路径。所以两条路：给文件（本次做的），
或者塞进 .fxp 的第二个 zlib 流（Serum 自己的机制，见第五节）。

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

## 六、还没处理

- `ErraSynth/` 目录里会出现只有 1 帧的 `Init.wav`（osc B 停在默认表时）——合法但不美观，
  要不要在「默认表且只有 1 帧」时留空 ref，看 Serum 里实际效果再定。
- 每次保存都重写 2 MB × 2（内容不变也重写）；保存不是高频动作，先不优化。
- noise 那一槽（0x4008）我们从来没写过，`in.noiseRef` 一直是空。
