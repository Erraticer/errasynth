# ErraSynth wasm 模块作者指南 · 2026-10-06

**读者**：写 ErraSynth 用户 wasm 模块的人（包括未来的 agent）。

**引用约定**：仓库内文件用**仓库相对路径**（`Source/usermod/user_module_host.cpp:84`）；
vital 源码树不在本仓库，用 `D:/vital/src/...`（见 `guides/README.md` 的"先读这条"）。

**这份文档不重复两份既有文档**：宿主侧的设计（存放 / 发现 / 存档）在
`guides/ErraSynth_用户模块体系设计_20261005.md`；factory 模块的编译命令在 `faust/README.md`。
本文只回答一件事：**怎么写出一个参数能被调制、能被正确加载的模块。**

---

## 0. 速览

| 问题 | 答案 | 详见 |
|---|---|---|
| 模块放哪 | `Documents\ErraSynth\Modules\<名>.wasm` + `<名>.json`，**必须成对** | §5 |
| 参数怎么写 | `hslider` / `vslider` / `nentry` / `checkbox`。**`button` 宿主忽略** | §2.1 |
| 能被 LFO 等内部源控制的参数有几个 | **前 8 个**（按 json `ui` 树摊平顺序） | §2.3 |
| 参数量程怎么写 | 想被调制就声明 **0..1**，DSP 内部自己映射 | §2.4 |
| 声道怎么写 | `process(x) = ...`（单声道），宿主自动 fan-out | §4 |
| 怎么编译 | `cd faust && node build.mjs src/你的.dsp` | `faust/README.md:16-22` |
| 怎么证明没坏 | 编译期扫 import 段 + 加载后查 `readout` 的 `driven` | §6 |

---

## 1. 三个"8"：混着看会答错

| 维度 | 上限 | 产生该数字的那一行 |
|---|---|---|
| 链上能装几个模块 | **8** | `Source/usermod/wasm_module_chain.h:47` |
| 链上位置（槽的行） | **8** | `D:/vital/src/synthesis/modules/user_module_rack.h:130` |
| **每个模块能被调制的参数（槽的列）** | **8** | `D:/vital/src/synthesis/modules/user_module_rack.h:131` |
| 宿主通道**上限** | 8（host 自己声明的能力） | `Source/usermod/user_module_host.h:94` |
| **链实际是几通道** | **2（立体声）** | `D:/vital/src/synthesis/modules/user_module_rack.h:58` |

前三个都是 8，但它们约束的是不同东西。**第 9 个模块**装不进去，错误串在
`Source/usermod/wasm_module_chain.cpp:70-71`（`"module limit reached (8)"`）。
**第 9 个参数**是本文的重点，见 §2.3。

**链是立体声、不是 8 通道**，这点直接决定 §4 的写法，也决定你的模块被实例化几次。
`kMaxChannels = 8` 那个常量是宿主**自己**的能力上限，实际喂进去的只有 2 条。

---

## 2. 参数：声明方式决定它能不能被调制

### 2.1 宿主只认四种控件类型

`Source/usermod/user_module_host.cpp:84` 的判定只有这四种：

```
(type == "hslider" || type == "vslider" || type == "nentry" || type == "checkbox")
```

`button` **被明确忽略**（`Source/usermod/user_module_host.cpp:86`，注释写着"button 等瞬时控件忽略"）。
它在 Faust 侧算"可调控件"，所以 `faust/build.mjs:151` 的统计**会把它算进去**——
两边口径不同，别拿 build.mjs 打印的"参数 N"当宿主认得的参数数。

验证：加载后 `readout` 或 UI 上不会出现对应旋钮。

### 2.2 参数序号 = json `ui` 树的摊平顺序，不是 `address`

宿主按 `Source/usermod/user_module_host.cpp:67-115`（`walkUi`）递归遍历 json 的 `ui`：

- `vgroup` / `hgroup` / `tgroup` 只是分组，**递归展开**（`Source/usermod/user_module_host.cpp:78-81`）；
- 叶子节点按遇到顺序 `push_back` 进 `params_`（`Source/usermod/user_module_host.cpp:104`）。

⇒ **槽的"第 p 个参数"就是 `params_[p-1]`，也就是这个遍历顺序**，
跟 `address`（Faust 的 `/模块名/参数名`）无关，跟 DSP 内部的声明位置也无关。

想控制顺序就把它们按想要的名次写在前面 —— 分组不影响名次，只影响阅读。

### 2.3 ★ 只有前 8 个参数有调制槽

槽名由 `D:/vital/src/synthesis/modules/user_module_rack.cpp:55-56` 拼出：

```
user_mod_<链位置+1>_param_<参数序号+1>
```

而参数表里**只有这 64 个名字**：`D:/vital/src/common/synth_parameters.cpp:423-549`（8×8，共 64 条）。
第 9 个参数的名字 `user_mod_1_param_9` **压根不在表里**，后果是：

| 现象 | 原因（可 grep 的那一行） |
|---|---|
| 拖调制源上去**不亮、不接** | 名字不在表里 ⇒ 控制口报 `not a modulation destination`（`Source/ControlServer_Mod.cpp:130`） |
| 但 UI 上**照样有旋钮、能拧、能出声** | UI 对**全部**参数建旋钮：`Source/ui/UserModulesPage.h:774`（`i < host_.numParameters()`） |
| 拧它走的是另一条路 | 旋钮 `onValueChange` 直写 `host_.setParameter`，不经过槽 |

**这是零报错、零提示的"哑旋钮"**，最容易被当成 bug 追。

**2026-10-06 实测**（控制口，实例 standalone）：

```
$ python .workbuddy/scratch/drag-20261006/module_support_probe.py
mono 505 条 / user_mod_ 64 条          ← 期望 64
poly 344 条 / user_mod_ 0 条           ← 槽只在 mono 侧
集合 == 8x8 全集 : True
created:true  64 / 64                  ← 64 个槽逐个试连，全部建成
```

**对现有模块的实际影响**（`C:\Users\weixi\Documents\ErraSynth\Modules`，同一探针）：

| 模块 | 参数数 | button | in/out | 判定 |
|---|---|---|---|---|
| auto_wah | 5 | 0 | 1/1 | 全部参数有槽 |
| n1_self_lfo | 6 | 0 | 1/1 | 全部参数有槽 |
| saturator | 4 | 0 | 1/1 | 全部参数有槽 |
| user_fx | 4 | 0 | 1/1 | 全部参数有槽 |
| gain_delay | 3 | 0 | 1/1 | 全部参数有槽 |

⇒ **现有 5 个模块的每个参数都进了调制系统**，一个都没落在边界外（最大的才 6 个）。
界面上"参数都能被 LFO 拖"这件事，现在是成立的。

两条伴生语义：

- **槽先于模块存在**。64 个槽在 `UserModuleRack` 构造时无条件建出来
  （`D:/vital/src/synthesis/modules/user_module_rack.cpp:53-57`），与"有没有装模块"无关。
  所以 `user_mod_3_param_5` 随时可连，连上之后才轮到"位置 3 的模块"去消费它。
- **只在 mono 侧**。poly 侧 0 条 ⇒ 语义是"整声一个值"，不是 per-voice。
  想让每个声部有独立调制值，本机制做不到。

### 2.4 量程：想被调制就声明 0..1

槽的值域是固定的 `0.0 .. 1.0`（`D:/vital/src/common/synth_parameters.cpp:423`），
宿主把它**线性**映射到你的参数量程：

```
toNormalized   : (v - min) / (max - min)          // Source/usermod/user_module_host.h:54-57
fromNormalized : min + t * (max - min)，再 clamp  // Source/usermod/user_module_host.h:58-63
```

**调制是加法**：接了调制器之后，槽的输出是 `base + Σ调制`
（`D:/vital/src/synthesis/modules/user_module_rack.h:191-195` 的注释是权威说明），
最后按 `min/max` 夹一次。

⇒ 如果你把频率参数声明成 `hslider("cutoff", 1000, 20, 20000, 1)`，那么 LFO 走四分之一行程
就是 5 kHz —— **在感知上是跳变，不是扫频**。正确做法是声明 `hslider("cutoff", 0.5, 0, 1, 0.001)`，
在 DSP 里自己映射到 Hz（例如指数映射）。这样调制旋钮的"一半"在听感上也是"一半"。

**没接调制器时宿主不推值**：`D:/vital/src/synthesis/modules/user_module_rack.cpp:77`
在 `slot->value() <= 0.5` 时 `continue`。⇒ 模块保留 UI 最后写进去的值，不会被槽拉回 0。

### 2.5 整数与开关参数

- `checkbox` ⇒ `is_bool`（`Source/usermod/user_module_host.cpp:102`）；
- `nentry`，或 `step >= 1.0` ⇒ `is_int`（`Source/usermod/user_module_host.cpp:103`）。

但 `fromNormalized` **只 clamp、不取整**（`Source/usermod/user_module_host.h:58-63`）。
⇒ 枚举/开关参数被调制时，DSP 会收到**小数**。这类参数**不要接 LFO**，或者自己在 DSP 里
`floor()` / 阈值化。宿主不会替你圆整。

---

## 3. wasm 契约（按"会踩"的顺序排）

| # | 事项 | 违反的后果 | 依据 |
|---|---|---|---|
| 1 | `.wasm` 与 `.json` **成对**，同一基名 | 拒载："读不到元数据" | `Source/usermod/user_module_host.cpp:281-296` |
| 2 | json 必须有 `size`（DSP 状态区字节数） | 拒载："元数据缺少 `size`" | `Source/usermod/user_module_host.cpp:168-175` |
| 3 | json 的 `inputs` / `outputs` 必须 > 0 | 拒载：`inputs/outputs 非法` | `Source/usermod/user_module_host.cpp:176-180` |
| 4 | ★ 参数 `index` 是 **DSP 结构体内的字节偏移**，不是声明序号 | 写坏 DSP 状态，而且**不报错**（见下） | `Source/usermod/user_module_host.cpp:618` |
| 5 | import 只能来自 `env` 命名空间下的 **f32 libm 白名单（40 个）** | 实例化阶段直接失败 | `Source/usermod/libm_shim.h:63-89` |
| 6 | `$dsp` **恒为 0** | —— | `Source/usermod/user_module_host.cpp:22` |
| 7 | 采样率是 `宿主采样率 × oversample` | 滤波器位置差一个 oversample 倍 | `Source/usermod/user_module_host.cpp:467-474` |
| 8 | 导出符号必须齐：`compute` / `getNumInputs` / `getNumOutputs` / `init` / `memory` | 拒载并列出缺哪个 | `Source/usermod/user_module_host.cpp:372-392` |
| 9 | 块大小上限 **128** 帧 | 超了在 `process` 入口被截断 | `D:/vital/src/synthesis/framework/common.h:50` |
| 10 | 调制是 **block-rate**（每块推一次） | 做不了 audio-rate FM | `D:/vital/src/synthesis/modules/user_module_rack.cpp:70-88` |

**第 4 条要单独说**：宿主下发参数时用的是 json 里的 `index` 当**内存偏移**
（`Source/usermod/user_module_host.cpp:610-619`）。如果你手改 json 把 `index` 对错了，
`setParamValue` 会失败或写错位置 —— 而那个 trap 是**被静默吞掉的**：

```cpp
Source/usermod/user_module_host.cpp:622-624
  wasmtime_error_t* e = wasmtime_func_call(c.ctx, &c.fSet, a, 3, nullptr, 0, &tp);
  if (e) { wasmtime_error_delete(e); }
  if (tp) { wasm_trap_delete(tp); }        // ← trap 就这么没了
```

⇒ **不要手改 json 的 `index` / `size`。** 要改参数就改 `.dsp` 重新编。

**第 5 条的 40 个**是 `Source/usermod/libm_shim.h:63-87` 里 `ERRA_LIBM_*` 的条数
（三角 7 / 双曲 6 / 指数对数 8 / 幂根 3 / 取整符号 9 / 余数 2 / 误差伽马 4 / fma 1）。
另有 **7 个已知但故意不注册**（签名含 int 或指针，wasm 侧不匹配），
列在 `Source/usermod/libm_shim.h:93-95`：
`_ldexpf _scalbnf _frexpf _modff _remquof __lgammaf_r _ilogbf`。

`faust/build.mjs` 在编译后立刻扫 import 段（`faust/build.mjs:153`），撞上白名单外的符号就报错退出
（`faust/build.mjs:169-175`），并且白名单是从头文件读的而不是抄一份 —— 所以**编译通过就等于加载不会因 import 失败**。

---

## 4. ★ 通道：只有两种写法是合法的

`Source/usermod/user_module_host.cpp:307-329` 只接受两种：

| DSP 声明的 in/out | 宿主怎么做 | 适用 |
|---|---|---|
| **1 / 1** | 每个通道一个实例（fan-out 出 **2** 个实例：左 / 右） | 单声道效果，**推荐** |
| **2 / 2** | 单实例、2 通道缓冲 | 确实要跨通道处理的 |
| 其它（含 4/4、8/8） | **拒载**：`通道数不匹配…` | —— |

判据里的"宿主通道数"是 **2**，不是 8。链是实现 `vital::UserModuleChain` 的类，
而这个接口的 `kMaxChannels` 就是 2（`D:/vital/src/synthesis/modules/user_module_rack.h:58`），
旁边注释写明"the chain is *stereo* (2 channels)…lanes 2/3 … are two identical stereo pairs,
not four channels"（`D:/vital/src/synthesis/modules/user_module_rack.h:40-48`），
`Source/usermod/wasm_module_chain.h:48-49` 也重复了一遍"the chain is stereo, not quad"。

⇒ **写 `process(x) = ...`（带一个参数），Faust 就产出 1-in/1-out**，被实例化 2 次。
现有全部 5 个模块都是 1/1（§2.3 的表），两个 factory 源也是这个写法
（`faust/src/auto_wah.dsp:35`、`faust/src/saturator.dsp:28`）。

⚠ **同名的 `kMaxChannels` 在三个地方，值不一样，别互相代入**：

| 常量 | 值 | 是谁的 | 依据 |
|---|---|---|---|
| `UserModuleHost::kMaxChannels` | **8** | 宿主**能力上限**（`prepare` 会拒绝 > 8 的请求） | `Source/usermod/user_module_host.h:94`、`Source/usermod/user_module_host.cpp:513-516` |
| `vital::UserModuleChain::kMaxChannels` | **2** | **链的真实宽度**，`buildChannels` 就是拿它比的 | `D:/vital/src/synthesis/modules/user_module_rack.h:58` |
| `WasmModuleChain::kMaxChannels` | = 上一个 | 转手引用，注释解释了为什么是 stereo | `Source/usermod/wasm_module_chain.h:50` |

⇒ 看到 8 不要以为"DSP 该写 8 通道"：那个 8 是上限，**链实际只有 2 条**。

⚠ 宿主核对通道数**用 wasm 自己的回答，不信 json**：
`Source/usermod/user_module_host.cpp:396-402` 调 `getNumInputs()` 拿真值。
所以 json 里写错了 `inputs` 会在别处报错，不会在这里被放过。

---

## 5. 交付与放置

```
Documents\ErraSynth\Modules\
  <名>.wasm     ← wasm 二进制
  <名>.json     ← Faust 的 -json 元数据（-lang wasm-i 的产物）
```

- 编译：`cd faust && node build.mjs`（全部）或 `node build.mjs src/你的.dsp`（单个）——
  `faust/README.md:16-22`。不需要系统装 Faust。
- 产物**必须成对**（§3 第 1 条）。只有 `.wasm` 会被列出但标记"不完整"。
- 目录扫描只看 `*.wasm`，**不缓存** ⇒ 丢文件进去点 MODULES 页的 `REFRESH` 即可，不用重启。
- user 目录同名会**覆盖** factory 模块（`faust/README.md:44-51`）。
- factory 模块的源在 `faust/src/*.dsp`，产物在 `faust/out/`，**产物也进 git**
  （`faust/README.md:32-36`）。

---

## 6. 自检（命令 + 期望值）

| 步骤 | 命令 | 期望 |
|---|---|---|
| 编译并扫 import | `cd faust && node build.mjs src/你的.dsp` | 打印 `state N B · in/out 1/1 · 参数 K`；无 `[FAIL]` |
| 参数个数对不对 | 看上一行的 `参数 K` | 减去 `button` 的个数 = 宿主认得的参数数（§2.1） |
| 加载后参数是否被看见 | 控制口 `readout` 或 MODULES 页 | 旋钮个数 == 宿主认得的参数数 |
| **参数能不能被调制** | 控制口 `{"cmd":"mod","action":"connect","source":"lfo_1","destination":"user_mod_<位置+1>_param_<序号+1>","amount":0.25}` | `created:true`；名字写错会得到 `not a modulation destination`（`Source/ControlServer_Mod.cpp:130`） |
| 槽值是否真的到了 DSP | `{"cmd":"readout","name":"user_mod_1_param_1"}` | 看 `driven` 字段（= 槽 buffer 的实际值） |

**"加载后旋钮个数 == 参数个数"这条最值得跑**：它是 §2.1（button 被忽略）与 §2.3（第 9 个起无槽）
唯一会在 UI 上露出马脚的地方，而两处都**不报错**。

---

## 7. 宿主侧边界（不归你管，但会咬你）

| 事项 | 现状 | 影响 |
|---|---|---|
| **槽跟"位置"走，不跟模块走** | P2 未做。名字是 `user_mod_<位置+1>_...`，注释明确写着这是 P2 缺口（`Source/ui/UserModulesPage.h:57-62`） | 把模块从位置 1 挪到位置 2，原来连在 `user_mod_1_*` 的调制线**不会跟着走**，会去驱动位置 1 的新模块 |
| 模块参数数量 | **无上限**（`std::vector<UserParamInfo>`，`Source/usermod/user_module_host.h:120`） | 但只有前 8 个能被调制（§2.3） |
| 调制源范围 | 32 条可用源（实测 `action=sources`） | 全是 mono 概念 |
| 预设 | `.fxp` / `.vital` **不含模块**（体系设计 §5.5） | 换预设要重新装模块 |

---

## 8. 已知未决

- **`faust/src/auto_wah.dsp:5-8` 的注释已过期**。它写着"vital 的调制矩阵**不认**用户模块的参数
  （模块参数表是编译期静态的），所以用户没法把 LFO 拖到模块参数上" —— 这是 S4 之前的状态。
  参数表已扩到 872、槽已建 64 个，**现在可以拖**（§2.3 的实测）。该注释应在下次改这个模块时一并更正。
- **"槽值 → wasm DSP"的端到端未在这些模块上实测**。槽可连（64/64）与参数个数都验了，
  但"连上后 DSP 收到的值确实变了"需要在模块**加载在链上**时看 `readout` 的 `driven`。
  控制口没有载入模块的命令（`load` 是 preset 的动作，`Source/ControlServer_Preset.cpp:146`），
  要 GUI 载入才能跑这一段。
- **本文初稿在"通道"上错过一次，留痕以免重犯**：初稿写成"合法的是 1/1 或 8/8、1/1 扇出 8 个实例"，
  依据是把 `UserModuleHost::kMaxChannels`（=8）当成了链的宽度。实际链宽度是
  `vital::UserModuleChain::kMaxChannels = 2`（`D:/vital/src/synthesis/modules/user_module_rack.h:58`）。
  **三个同名常量值不同（8 / 2 / 2）**，代错一个就会推出错的合法集合 —— 这正是 §4 那张表存在的理由。
- **`size` 的具体含义**（DSP 状态区字节数）由 Faust 生成，本文档未独立验证其边界值。
  现有模块实测：auto_wah 64 B、saturator 40 B、user_fx 40 B、gain_delay 2076 B、n1_self_lfo 262228 B。

---

*本文的实测数字来自 2026-10-06 的 standalone 实例（控制口 9765）；
探针脚本在 `.workbuddy/scratch/drag-20261006/`（`module_support_probe.py`、`slot_limit_probe.py`、`count_module_params.py`）。*
