# 预设线现状核对（2026-10-25 20:45）

> 接手预设线时的第一次实测。**没有改任何代码。**
> 装机版：`D:\errasynth\ErraSynth.exe`，`INSTALLED.json` 记 `9ab68c3` / `C:/osb` / 20:19:19 装。
> main `c723d16` 就是 `9ab68c3` 的 merge commit，所以装机版的代码内容 = main HEAD。

## 一、结论

| # | 结论 | 证据 |
|---|---|---|
| 1 | 三条预设相关分支（`ws/agent-preset` / `ws/sample2preset` / `ws/index-ambiguous`）**全部已 merge**，`ahead=0` | `git rev-list --count main..<branch>` = 0 |
| 2 | 扫描性能的成果**仍然成立**，而且比报告里的数字更好 | 冷启 1355 ms（报告 2841），全库 43 ms（报告 55），条目 4387 一致 |
| 3 | 剩下的开口是三处，不在"扫描快不快"上 | 见第四节 |
| 4 | Serum 1 的 474 个"缺失波表"**是装的内容不全，不是解析 bug** | `Xfer\Serum Presets\Tables` 全盘只有 212 个文件 |

## 二、今天实测（控制口，pid 24308）

| 指标 | 数值 |
|---|---|
| `hello` | `controls=852` `engineParams=874` `version=0.4.0`，20 ms |
| `preset list library=ErraSynth`（冷） | **1355 ms**，26 条 |
| 同上（缓存命中） | **23 ms** |
| `preset list` 全库（缓存命中） | **43 ms**，**4387 条** |
| 分库 | ErraSynth 26 / Serum 2 626 / Serum 3617 / Vital 118 |
| 同名重复组 | **0** |
| `bytes` 为 0 的条目 | **0** |
| `preset current` | 5 ms |
| `import` Serum 1（带缺失波表） | 50 ms，`missing` 正确点名作者本机路径 |
| `import` Serum 1（全解析） | 435 ms，notes/missing 全空 |
| `import` Serum 2 `ARP - Aardvark` | 266 ms，17 条 mapping note |
| `import` Serum 2 `ARP - Altar` | 86 ms，16 条 mapping note |

`WANT_CONTROLS=852` / `WANT_ENGINE_PARAMS=874` 与 `scripts/_acceptance.py:110-111` 对得上，没有参数表漂移。

## 三、已经落地的，别再重做

| 分支 | 终点提交 | 做了什么 |
|---|---|---|
| `ws/index-ambiguous` | `64efdfe` | 同名波表不再静默取第一个，改判 `ambiguous` |
| `ws/sample2preset` | `45e155e` | MATCH 三个耦合修复、产品口径交接书 |
| `ws/agent-preset` | `117974f` | AI 工具 schema |
| （已 merge 进 main 的扫描三连） | `779a5ef` `14499cf` | `preset list` 用 `e.size`；扫描重写（属性随枚举带出 + 剪 junction） |

## 四、还开着的三处

### 1. 冷启 1.4 s 仍然同步跑在消息线程上

- `Source/PluginProcessor.cpp:2171` `constexpr juce::uint32 kPresetCacheMs = 5000;`
- `Source/ui/PresetBrowserPage.h:511` 直接 `all_ = scanPresetLibrary();`
- `Source/ui/ErraSynthEditor.cpp:1928` 同样直接调

⇒ 缓存一过期，点开就是一次 1.4 s 的界面冻结。**"更快"这条路已经走到头（报告里的 A/B/C 都做了），剩下的是"别在 UI 线程上做"**。这是唯一一处用户每次启动都摸得到的卡。

### 2. 菜单构建成本仍未测

4387 条要拼成两级 `PopupMenu`。上一个会话写的是"没有可用的计时口，只能 GUI 自动化掐秒表"。**这一项至今是空白**：不知道它是不是下一个卡点。要测就得临时加一个计时探针（改一行代码 + 一次构建）。

### 3. Serum 2 调制路由的映射缺口

把 `reports/conversion_gaps.csv` 的 626 份按 note 原文拆开（上一版报告把它们混在一起了）：

| 类别 | 条数 | 不同目标 | 能不能修 |
|---|---|---|---|
| A 表里没有条目（`has no Vital equivalent`） | **2044** | 165 | **部分能**，取决于 Vital 有没有对应参数 |
| B 有映射但 Vital 参数不存在（`outside Vital's parameter set`） | 114 | 6 | **不能**——`macro_control_5..8`、`lfo_9..10`，Vital 就是 4 macro / 8 LFO，报告口径正确 |

A 类里出现次数最高的：

| 目标 | 次数 | 备注 |
|---|---|---|
| `WTOsc.kParamWarp2` | 141 | Serum 2 的第二 warp，Vital 无 |
| `VoiceFilter.kParamLevelOut` | 116 | Vital 滤波器没有输出电平 |
| `LFOPointModBus.kParamValue` | 96 | Serum 2 调 LFO 自身的调制，Vital 无 |
| `FXEQ.kParamGain2` / `kParamFreq1` / `kParamFreq2` | 90 / 60 / 32 | **可疑**：EQ 本来有 `destOverrides` 机制（`Serum2Converter.h:618`），漏到这里说明 override 没记上 |
| `RoutingSlot.kParamFXBus1Level` / `FXBus2Level` | 66 / 39 | Vital 没有 FX bus 电平 |
| `FXConv.kParamWet` | 55 | 卷积混响，Vital 无 |
| `NoiseOsc.kParamColor` | 46 | 可能可映射到 Vital 的 noise 参数 |

**`FXEQ` 那 182 条是最值得先查的一笔**：机制已经在，却有这么多漏到静态表——要么 override 的 key（`moduleType + moduleIndex + paramName`）在某种槽位下对不上，要么 Serum 2 的 EQ 频段数超过 Vital 的 3 段。这是**查了就可能有结论**的，不是猜。

## 五、Serum 1 缺的 474 个波表：环境问题

`reports/missing_wavetables.md` 里 tables 缺 966 条 / 474 个文件。抽了 `Basic Morphs/Sine to Square 2.wav`、`Basic Osc/Triangle.wav`、`32 Harmonic.wav` 三个在盘上全盘搜索，**一个都不存在**：

| 实际盘上 | 文件数 |
|---|---|
| `Xfer\Serum Presets\Tables` 合计 | **212** |
| ├ Analog | 42 |
| ├ Digital | 56 |
| ├ Spectral | 35 |
| ├ Vowel | 11 |
| ├ User | 1 |
| └ KULTURE ×3 | 67 |

Serum 工厂波表远不止这些 ⇒ **缺的是内容，不是解析**。`RefResolver` 的五级阶梯在这里没有冤枉人。

反过来，Serum 2 库 462 + 1313 条引用 **100% 解析**（其中 462 条靠 r5 cross-lib）。

## 六、建议顺序

| 选项 | 内容 | 成本 | 收益 | 风险 |
|---|---|---|---|---|
| **A** | 查 `FXEQ` override 漏记（182 条）→ 能修就修映射表 | 半天的量级 | 直接提升 Serum 2 保真度，有明确对错 | 低，只碰 `Serum2Converter` 的映射与表 |
| **B** | D 项：扫描挪到后台 + `kPresetCacheMs` 放宽到 10 分钟 | 半天 | 消掉每次启动/过期后的 1.4 s 冻结 | **中**，动 UI 线程契约，得单独立项评审 |
| **C** | 菜单构建成本计时探针 | 1 小时（一次构建） | 把最后一个空白补上，决定要不要继续优化 | 低，临时探针 |

我的排序：**C 先做**（便宜、补空白、决定后面要不要动菜单），然后 **A**，**B 单独一轮并先评审**。

## 七、需要拍板 / 我没做的事

1. 三条旧 worktree（`agent-preset` / `sample2preset` / `serum-import`）都已 merge 干净，**要不要删**——删了 `_ws/` 里的探针证据也没了，我没动。
2. `reports/missing_wavetables.md` 是旧数据（3552 份 / 8568 条引用），要不要按当前盘上重跑一遍出个"该装哪些包"的清单——那是给采购/装库用的，不改进代码。
3. 我建了自己的线：`D:\errasynth-ws\preset`，分支 `ws/preset`，从 main `c723d16` 起。

---

*实测脚本：`_ws/` 下的一次性探针（`/tmp/probe_preset.py`、`/tmp/probe_import.py`，未进 git）。*
