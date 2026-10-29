# 一段录音 → 一套 kit（S0 + S1）

> 状态：S0、S1 已落地（`Source/Slicer.*`、`Sample::replaceZones`、
> `sample action=slice`、`sample action=zones`）。S2 起未做。
>
> 一句话：**鼓/打击乐素材可以一键切成一键一击的 kit；音高乐器降级为 P2，本文件
> 第 1 节说明为什么。**

---

## 1. 为什么先做鼓组，音高乐器放后面

这不是偏好，是实测否掉的。用 `_ws/scratch/real/` 里 30 s、22.05 kHz 的真实分轨：

| 素材 | 走"音符解码 → 按音符切"的结果 |
|---|---|
| 人声（单声部） | 40 片，但只覆盖 **7 个音级** |
| 钢琴（复音） | 35 片，71 % 的帧有 ≥2 个音、35 % ≥3 个 → **切出来是和弦片**，每片没有单一 root |
| 小提琴（持续 + 揉弦） | **0 片**（onset 阈值 0.30 一个音都解不出来）；降到 0.10 → 317 片噪声 |
| 鼓 | 31 片，干净 |

三条结论：

1. **音符解码不是分段器。** 持续音、连奏、揉弦素材上 Basic Pitch 直接归零。
   切片的第一个难点是分段器本身，不是音高映射 —— 这条推翻了
   "复用 transcribe 的 onset，白送" 的初始判断。
2. **30 s 素材只覆盖 7–9 个音级**，做出来的"乐器"只有这 7–9 个键能弹。
   外推要么变速变调（跑远像花栗鼠），要么留一堆静音键。
3. 鼓没有这两个失败模式：它的结构**就是**瞬态，且不需要 root。

---

## 2. 用户会看到什么（实测）

`sample action=slice path=<wav>`，默认参数、真实鼓素材：

| 素材 | 片数 | 键 | 密度 | 说明 |
|---|---|---|---|---|
| 鼓 3 s（截取） | **13** | C1–C2（36–48） | 4.33/s | 正常 |
| 鼓 8 s（截取） | **35** | C1–A#3（36–70） | 4.38/s | 正常 |
| 鼓 30 s | **64** | C1–D#6（36–99） | 4.63/s | 109 击，75 个超出键位被丢，报出来 |
| 钢琴 30 s | 60–64 | 36– | 2.3/s | 能切，但片长最长 4.2 s |
| 人声 30 s | 52 | 36–87 | 2.9/s | 能切，当音效素材用 |
| 小提琴 30 s | **拒绝** | — | 13.1/s | 见下一节 |

键名用的是 **zone 表那套**（`getMidiNoteName(key, true, true, 3)`，MIDI 36 = C1），
不是本文件其它地方用的 `note/12 - 1`（36 = C2）。两套差一个八度，而 zone 表
把 36 显示成 C1 —— 结果行写成 C2 就是"表在下面说 C1，上面说 C2"，正是
`SampleZoneOverlay.h` 里记过的那次漂移。所以切片的键名统一走表那套。

耗时：3 s 素材约 130 ms，30 s 约 150 ms（含读文件、FFT 检测、建 64 组
带限缓冲、一次银行换手）。TRANSCRIBE 页按选区切时只有选区长，8 s 素材
端到端 **38–41 ms**（实测三次），16 s 上限（120 BPM 下整个 roll）也在
100 ms 以内 —— 所以那个按钮是同步的，理由见 §3.5。

---

## 3. 算法与每个常数的依据

`Source/Slicer.h` 的注释是权威说明，这里是摘要。

**检测器**：谱通量 + 自适应阈值。

- 1024 点 Hann 窗、hop ≈ 5.8 ms（44.1 kHz 下 256 点），FFT 前做 `log1p(power)`
  压缩 —— 不压缩的话一个 kick 的 60 Hz 能量比 hi-hat 的 8 kHz 高三个数量级，
  同一帧里的 hi-hat 对总和的贡献是 0，kit 就只剩 kick。
- 阈值随素材走：`localMedian(±50 ms) + margin`，`margin` 按全文件
  `p90 − p50` 缩放。固定阈值做不到"安静的 take 和响的 take 对同样的击数给出同样的击数"。
- 峰值挑选要求局部极大（上升沿用 `>=`、下降沿用 `>`，否则一个 saturate 两帧的击会算两次）。
- 两击间隔 < 40 ms 视为一击，**保留更强的那个**（flam 应该塌缩到主体，不是落到装饰音上）。

**参数**（都实测过，不是估的）：

| 参数 | 值 | 依据 |
|---|---|---|
| `sensitivity` | **0.4** | 0.5 把 30 s 鼓 loop 切成 144 片（真击 109），0.3 开始丢安静的 |
| `minGapMs` | 40 | 30 ms 以下分不开 flam；120 ms 以上会丢快速 hi-hat |
| `minPieceMs` | 25 | 更短的是检测器伪影，一个键放 6 ms 无声片段 = 用户报"这个键坏了" |
| `maxSlices` | 64 | 表的上限 128，留余量给用户手工加 zone |
| `maxDensityPerSecond` | **8** | 见下 |

**密度门禁**（这是本段最重要的一条）：

同一批素材上量出的"每秒片数"—— 鼓 3.6、钢琴 2.3、人声 2.9、**持续小提琴 13.1**。
区分"有击打"和"持续音"的不是起振强度（鼓 0.31 / 小提琴 0.19，太接近，
分不开），而是素材一秒能产出多少片。

阈值取 8/s 两边都留足余量。代价是 140 BPM 的 16 分 hi-hat（9.3/s）会被拒 ——
这是**对的**：280 个 hi-hat 不是 kit，是 loop，正确回答是"载入更短的一段"。

**片的边界**：切点放在检测帧中心**前一个 hop**，因为检测器是在"第一次包含起振的那一帧"
上报的，往前退一点才能让攻击留在应当拥有它的下一片里。

**淡入淡出**：1 ms 进 / 6 ms 出。切点几乎不可能落在过零点，
从半样本跳到 0 是每一键一个 click；1 ms 进是为了不削掉鼓的 attack。

**超出键位时保留前 N 个**（不是最强的 N 个）。按响度挑试过，结果是
"hi-hat 在第 1 小节和第 5 小节有、第 3 小节没有"—— 一个和音乐无关、
用户无法解释的形状。保留前 N 个至少诚实：kit 就是前 18 秒，解法是换更短的素材，
这句话在返回的 detail 里。

---

## 4. S0：为什么批量接口必须单独做

`addZone` + `setZoneSample` + `setZoneRange` + `setZoneRoot` + `setZoneName`
每个都 republish 一次银行 —— 一次克隆 + 一次等音频线程松手。35 片就是
**175 次换手**和 175 次 `bank_version` 抖动，而每一次抖动都会让 zone 地图重画。

`Sample::replaceZones(std::vector<ZoneSpec>)`（vital fork patch）是一次克隆、
一次换表、一次 `bank_version + 1`。

验收证据（`sample action=zones` 里的 `bankVersion` / `sampleVersion`）：

```
before: rows 1   bank 8   sample 4
drum_3s  rows 13  bank +1  sample +1
drum_8s  rows 35  bank +1  sample +1
```

13 行和 35 行都只 +1 ⇒ 确实是一次发布。（逐个 setter 的路径会是 +65 / +175。）

`replaceZones` 是**替换**而不是追加：调用方刚决定"这张表就是这 35 片"，
合并进旧表会留下调用方没见过、用户也解释不了的行。`replacedZones` 在返回里
报出被换掉的旧行数。

---

## 4.5 入口放在 TRANSCRIBE，不在 SAMPLE（S3a + S3b）

SAMPLE 页 **一个控件都没加**。理由是那页已经很挤（310 px 高，三排旋钮之后
只剩波形那一条），而"这段素材里有什么"这个判断本来就在 TRANSCRIBE 页完成：
波形、拖选、按住试听，三样东西都是为"我要的是哪一段"服务的。切片问的是同一个
问题的另一半，所以它在同一页：

```
[Transcribe to roll]  [Cut to kit]  [Selection|Whole file]   Both replace what is there
35 hits  C1-A#3  39 ms                                    [Open in SAMPLE]
Replaced 1 zone on SAMPLE        [more hits] [fewer hits] [start at C2]
```

- 用**选区**切，不是整个文件。用户在这里做的所有决定都是关于那一段的。
- **切完不跳页。** 结果行右边是一个 `Open in SAMPLE` 按钮，去不去由用户定。
  自动跳页会把下面那三个"再切一次"的旋钮藏起来 —— 而切完正是最想调的时候。
- 参数不在事前设置，只在事后调整：`more hits` / `fewer hits` 把 `sensitivity`
  移 ±0.15，`start at C2` 把 `firstKey` 移一个八度，点一下就用同一个文件、
  同一个区间重切。默认 `firstKey 36` / `maxKeys 64` / `sensitivity 0.4` 与控制口
  那条入口完全一致（两条路都走 `sliceBufferToKit`，不会漂移）。
- 结果写在本页 statusRow（原来是转谱的"进度 / 结果 / 报错"那一行）：
  `35 hits  C1-A#3  39 ms` / `Replaced 35 zones on SAMPLE`。
- 拒绝也写在这行，两行：红色是 `headline`（"this is continuous sound, not hits"），
  灰色是数字（"294 cuts in 30.0 s (9.8/s) - a kit needs gaps between hits -
  the zone table was not touched"）。**拒绝不给按钮**：这一下的语义是"换一段
  素材再来"，选区就在两英寸上方。完整句子走 `setImportMessage`，在 preset bar。

**作用域芯片只在该问的时候出现。** `Selection / Whole file` 只在文件长度超过
`barsSeconds()` 时可见 —— 短文件里两个名字指同一段秒数，一个改不了答案的芯片
会教用户"这排按钮没用"。`barsSeconds()` 跟 BPM 走（120 BPM = 16 s，60 BPM = 32 s），
所以判断是 `seconds_ > barsSeconds()`，不是写死 16。

**为什么同步、不开线程 —— 但也不是"点下去就卡"。** `beginCut()` 先把状态切成
`running`（行上写 `Cutting 0.21 s` + 同一条不定进度条）、repaint，再
`Timer::callAfterDelay(16)` 调 `runCut()` 干活。选区内实测 8 s → 38–51 ms、
32 s → 124 ms；`whole file` 最坏 120 s → **424 ms**，那半秒里屏上已经有字，
不是一块死按钮。真要再拆线程，就得把 `sliceBufferToKit` 切成"检测（线程）/
发布（消息线程）"两段并复制一遍 `TranscribePage::Job` 的 lifetime 处理；
430 ms、一次点击、上限固定，先不做。

**两个线程边界。** 切片在消息线程上跑（`setControlValue`/`refreshGui` 只能在
那里）；转谱还在 worker 上跑，两者不交叉：`resized()` 在 `state_ == running`
时把 `cut_` 和两个芯片都禁用，否则两个任务会往同一行 status 写。

**没有做「zone 表头一行来历」。** 原计划在表头写 `CUT drum_8s · 35 hits`，但既然
切完留在 TRANSCRIBE，那行账就在它该在的地方 —— 表的命名条已经写着文件名，
再把"35 hits"抄到表头是同一句话的第三份。

---

## 5. 已知限制（不要当成 bug 修）

1. **没有音色去重 / 聚类。** 一个 109 击的 loop 会试图占 109 个键。层次聚类试过
   （8 段频带能量，ward），30 s 鼓在 k=3…16 上是渐进的 58/34/26/23/…，
   **没有自然断裂** ⇒ 简单特征不足以判断"有几种鼓"，不做猜测。
   于是结果是"前 N 击"，不是"这个 loop 有 5 种鼓各一个"。
2. **一个键只能放一片**（`key_to_zone` 是单值）。同一音色击 20 次不能 round-robin。
3. **长素材到 64 键就停**。30 s 的 loop 只覆盖前 18 秒左右。
4. **没有力度层**，也没有每 zone 的 one-shot 开关（循环是全局 `sample_loop`）。
5. **音高乐器未做**（P2）。没有任何按 root 变调的采样映射；`root` 被设成键号，
   所以弹原键不变调，弹别的键也不归它管（那个键是另一片）。
6. 30 s 素材切出的 kit 里最长片 4.2 s（钢琴余音），作为"一击"偏长但没有硬伤。

---

## 6. 下一步

| 段 | 内容 | 依赖 |
|---|---|---|
| S2 | 音色去重（"这个 loop 有几种鼓"）—— 需要比 8 段频带更好的特征，且必须先有可判读的素材 | 卡在特征上，见限制 1 |
| ~~S3~~ | ~~SAMPLE 页入口~~ → **已并入 S3a，且改放在 TRANSCRIBE 页**（见 §4.5） | 完成 |
| S3a | `Cut to kit` 按钮 + 结果三态 + 自动跳 SAMPLE | 完成（跳页已改为 `Open in SAMPLE` 按钮） |
| S3b | `Selection / Whole file` 作用域、`more hits / fewer hits / start at Ck` 重切 | 完成 |
| P2 | 音高乐器（分层采样 + cents 烘焙 + 覆盖率策略） | 见第 1 节，命中率风险最高 |

剩下的按收益排：**S2 音色去重**能一次把"109 击占 109 个键"压到"5 种鼓 5 个键"，
但卡在特征上（限制 1），要先找到能分离音色的特征才谈得上做；**P2 音高乐器**
是用户最初问的那件事，命中率风险最高。**力度层**（一个键放多片、按 velocity
切换）排在 S2 之后，因为它的前提是先有去重后的分组。

---

## 7. 怎么自己验一遍

```bash
# 起独立版，然后：
python -c "import sys; sys.path.insert(0,r'D:\errasynth-ws\sample2midi\tools');
from errasynth_client import connect; c=connect();
print(c.raw({'cmd':'sample','action':'zones'}))
print(c.raw({'cmd':'sample','action':'slice','path':r'<某个鼓 wav>'}))
print(c.raw({'cmd':'sample','action':'zones'}))"
```

`_ws/scratch/kit_probe.py` 是完整版（多素材 × 多灵敏度，读回表并检查
键位连续、root = key、每行都有音频）。

`_ws/scratch/cut_probe.py` 验的是**按钮**那条路（不是控制口）。它标定两步：
按钮矩形取自页面自己的 `transcribe resize … action` trace，窗口→页面的偏移
由"点一处空白、读回它报告拿到了哪个页面坐标"反解（最大化会移动 client
origin，硬编码的 49/151 会偏 47 px 落进 status 行）。

`_ws/scratch/kitflow_probe.py` 是这一版的全流程：切 → `fewer/more hits` →
`start at C2` → `Open in SAMPLE` → 120 s 素材上的两个作用域。它**先量再点**：
页面宽度 = action 行的宽度 + 两个 section 边距，client 宽度除以它就是当前的
UI 缩放（0.75–2.0 是保存的设置，写死 1.5 会在改动后全落空）。

**这台机器上 `SetCursorPos` 会被拒**（返回 0、光标不动，沙箱内外都一样，前台
一直是 LegionZone），所以探针在这个情况下改投 `WM_LBUTTONDOWN/UP` + client
坐标 —— JUCE 自己命中测试、自己派发到按钮，`onClick` 和 trace 都是真的，只是
没有真正的鼠标移动（hover / enter 类效果测不到）。

**它每次用带时间戳的文件名存截图。** 同名覆盖会让"读到上一轮的图"看起来像
"这一轮的改动没生效" —— 本轮因此在正确的代码上返工了四次。

**注意**：这台机器上经常同时开着两个 ErraSynth 实例（每分支一个构建树），
`discover()[0]` 会挑到先回话的那个 —— 一个旧构建会回
`unknown sample action: slice`，看起来像命令没加。探针要按 pid 选实例。
