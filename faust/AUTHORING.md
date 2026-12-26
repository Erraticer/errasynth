# ErraSynth Faust 效果器作者手册

## 先确认你正在编辑哪个文件

| 任务 | 源文件 | 构建命令 | 成品 |
|---|---|---|---|
| 创建自己的效果器 | `work/my_drive.dsp` | `node module.mjs build my_drive` | 返回的 `folder`，每次生成新目录 |
| 维护仓库出厂示例 | `src/color_machine.dsp` | `node build.mjs src/color_machine.dsp` | `out/color_machine/`，会更新原产物 |

把整个 ModuleKit 复制到可写目录，保留与 `faust` 同级的 `Source`。按[快速开始](README.md)安装依赖。
在 `faust` 下运行一次 `node module.mjs new my_drive`，打开返回的 **source** 文件。
以后只需编辑它并执行表中第一行的构建命令。构建会自动检查宿主导入和离线渲染。
在 MODULES → LOAD .WASM 选择返回的 **wasm**，保持同名 JSON 与它在同一目录。
要长期使用，先把整个成品文件夹复制到内容目录的 Modules 下，再刷新列表并加载。

外部 Agent 请先读 [AGENT.md](AGENT.md)。下文的 `src/` 和 `out/` 路径专用于出厂模块维护。
自制效果器也须遵守第 3 节的宿主约束。

---

## 1. 你需要的 / 不需要的

| | |
|---|---|
| ✅ **需要** | `node`（≥18，在 `PATH` 上即可）。另需 npm 安装编译依赖。 |
| ⛔ **不需要** | 系统安装 Faust —— `@grame/faustwasm` 是编译成 wasm 的 Faust 编译器，跑在 node 里 |
| ⛔ **不需要** | Visual Studio / CMake / 构建整个插件（`faust/` 不在编译目标里，没有构建树也能干活） |
| 🔸 **只在试听时需要** | 一份已安装的 ErraSynth（standalone 或插件形态都行） |

一次性准备：

```bash
cd faust
npm ci --ignore-scripts --no-audit --no-fund  # 含 offline/ 的工具包可加 --offline
```

> 依赖只声明在 `package.json`（`@grame/faustwasm ^0.18.5`）。**不要**手工改
> `package-lock.json` 里的 `name`/`version` 来"对齐"——那是 `npm` 自己会重写的。

---

## 2. 目录约定

### 2.1 出厂示例的源码与构建目录

```
faust/
├── src/*.dsp                ← 出厂示例源码
├── out/<name>/*.wasm        ┐ 编译产物，**进 git**（装机/打包不该要求目标机器有 node）
├── out/<name>/*.json        ┘ 元数据：宿主靠它才知道 DSP 状态区多大、有哪些参数
├── build.mjs                编译 + import 白名单闸门
├── tools/render_check.mjs   离线行为体检（不需要宿主）
├── package.json             依赖声明
└── node_modules/            （不入 git）
```

**一个模块 = 一个文件夹，文件夹名就是模块名，里面的文件也都用这个名字。**
（这是宿主扫描的契约，不是建议 —— 详见 2.2。）

```
out/color_machine/
    color_machine.wasm          ← 算法（必需）
    color_machine.json          ← 参数表 + 状态区大小（必需）
    color_machine.png           ← 脸，画在卡片右侧的槽里（可选，见 2.3）
    color_machine.ui.json       ← 卡片布局（可选，见 2.5；没有就走默认网格）
```

`src/foo.dsp` ⇄ `out/foo/foo.wasm` + `out/foo/foo.json`，**三者同名**。模块名会被用作参数地址前缀
（`/foo/drive`），所以只能含 `[A-Za-z0-9_]`，且不能以数字开头（`build.mjs` 会自动替换）。

六个出厂示例均可在 `src/` 中查看，制作自己的作品时请使用新名字。

- `glitch_crush.dsp` 演示降采样、折返失真与混合，参数为 crush、drive 和 mix。
- `color_machine.dsp` 演示频带分析与按音阶重合成。
- `duck_shape.dsp` 演示双声道处理、速度同步和节奏包络。
- `lofi_tape.dsp` 演示磁带抖动、音色与噪声。
- `Tidefold.dsp` 演示三段动态处理与六路增益表。
- `tide_teeth.dsp` 演示随宿主速度扫动的梳状效果。两款专用面板见 [原生面板示例](README.md#原生面板示例)。

### 2.2 运行期（模块去哪）

| | 位置 | 谁写 | 说明 |
|---|---|---|---|
| **factory** | `<install>/Modules/` | 我们（随安装包） | 运行时复制 `faust/out/<name>/` 整个目录。ModuleKit 开发包按独立清单导出 |
| **user** | `Documents\ErraSynth\Modules\` | 用户 / 你自己试 | **同名时 user 覆盖 factory**，UI 上标 `user, overrides factory` |

开发期最省事：把整个 `out/x/` 文件夹拷进 `Documents\ErraSynth\Modules\`，
在 MODULES 页点 `REFRESH`（**重扫不缓存**，丢进去点一下就行，不用重启）。

> ⚠ **必须是文件夹，平铺的文件不再被识别。** 扫描器只下一层，且只认
> 「文件夹里有**跟自己同名**的 `.wasm`」的目录：
>
> ```
> Modules/color_machine/color_machine.wasm        ✅
> Modules/color_machine.wasm                   ❌ 看不见（顶层文件）
> Modules/color_machine/v2.wasm                ❌ 看不见（跟文件夹不同名）
> Modules/_wip/notes.txt                    ❌ 没有同名 wasm ⇒ 整个目录跳过（正是想要的效果）
> ```
>
> 好消息：**旧工程不会因此报废**。工程里存的是绝对路径，搬家后会失效，但加载时
> 宿主会按「模块名 → `<Modules>/<name>/<name>.wasm`」再找一次（`findUserModuleByName`），
> 找得到就自动接上。

> ⚠ 必须 **成对**（`.wasm` + `.json`）。缺 `.json` 会列出但标 `(no .json)`，
> 加载时因为不知道 DSP 状态区大小而**拒绝加载**（fail loud，不猜）。

### 2.3 贴图（可选）：文件夹里与 `.wasm` 同名的 `.png`

MODULES 页每张卡片右侧有一个贴图槽，画的是**模块自己的脸**。它读
**和 `.wasm` 同名的 `.png`** —— `color_machine.wasm` 配 `color_machine.png`，
和 `.json` 完全一样的命名规则（只是多了一层文件夹）。所以给模块配图 = 往文件夹里
多放一个文件，**不用改 `.dsp`、不用改 `.json`、不用改任何元数据**。

| | 约定 |
|---|---|
| 位置 | 与 `.wasm` 同文件夹、同名：`Modules\<name>\<name>.png` |
| 格式 | JUCE `ImageFileFormat::loadFrom` 能解的。**PNG 已实测**（1348×272 原样解出，非等比、无预乘问题）；JPEG 同理 |
| 尺寸 | 槽高恒 **136**；槽宽 = 卡片宽 − **698**（698 = 左右 padding 16 + 八格 672 + 间隔 10），默认窗口下 **330** |
| 比例 | 默认窗口约 **2.4:1**。⚠ 卡片宽跟随窗口 ⇒ **槽宽也跟着窗口变**（一行八格的网格是死的，槽是整张卡唯一的弹性件） |
| 出图 | 至少 **660×272**（默认窗口的 2x）；要撑宽屏就给 **1320×544**。**主体居中、四周留边** —— cover 的裁切量随窗口变化，贴边的细节迟早被裁掉 |
| 缩放 | **cover**：填满槽、保持比例、**居中**裁掉溢出。所以主体放正中间，别贴边 |
| 没有图 | 槽画点阵 + 右下角 `no artwork` —— 是"还没有"，不是"加载失败" |
| 多一个 `.png` | 无害，不会因此多出一个假模块 |

> ★★ **比例必须是约 2.43:1**（`660×272` / `1320×544` / `2640×1088`）。
> 贴图槽是 **334×136**（默认窗口，见下行"尺寸"），绘制用 **cover** ⇒ 比槽更宽的图会被
> **左右各裁掉一截**。`1348×272` 是 4.96:1，等于只显示中间约一半 —— 早先的 `color_motion`
> 就是这个尺寸，它的两侧其实一直看不见（该模块已于 2026-10-24 移出仓库，留作前车之鉴）。
> 想画"横跨整卡"的长图，那是 `<name>.back.png`（2.4）的活。

```
Documents\ErraSynth\Modules\color_machine\
    color_machine.wasm          ← 算法（必需）
    color_machine.json          ← 参数表（必需）
    color_machine.png           ← 脸（可选，本节）
    color_machine.ui.json       ← 卡片布局（可选，见 2.5）
```

> ⚠ 走 **factory** 目录的模块，贴图要放进 `faust/out/<name>/`。放别处的话，
> 安装时会缺图。要随 ModuleKit 分发的图片也需列入 `tools/pack_module_kit.py`。

### 2.4 卡片背景图（可选）：`<name>.back.png`

2.3 那张图是**贴在卡片上的一幅画**（右侧有槽、有边框、有底色）；这一节是**卡片本身的长相** ——
铺满整张卡、压在旋钮和文字底下。同一个文件夹，文件名多一个词：

| | 约定 |
|---|---|
| 位置 | `Modules\<name>\<name>.back.png` |
| 铺法 | 铺满**整张卡**（连旋钮区和右侧留白一起），**cover**、居中裁 |
| ★ 遮挡 | 图上盖一层 **65% 的页面底色**（scrim）。**这是硬要求，不是效果** —— 8 个旋钮、8 条参数名、模块名、BYPASS、REMOVE 全画在这张图上，不压暗的话浅色图会让它们直接消失 |
| 尺寸 | 卡片 = 容器宽 × 164，默认窗口 **1028×164 ≈ 6.3:1**。出图按 **2056×328**（默认窗口 2x）；窗口更宽时会跟着放大 |
| ★ 与 2.3 的关系 | **二选一**。有 `.back.png` 时右侧贴图槽**不再绘制**（不画底、不画框、不画点阵），`.png` 会被忽略 —— 两张图叠在同一块地方谁也读不出来 |
| 没有它 | **完全退回 2.3 的行为**：纯色卡 + 右侧槽。现有模块一个都不用改 |

```
Documents\ErraSynth\Modules\my_thing\
    my_thing.wasm            ← 算法（必需）
    my_thing.json            ← 参数表（必需）
    my_thing.back.png        ← 整卡皮肤（可选，本节）——  有它就不用 .png 了
```

> 现在仓库里**没有**任何模块用 `.back.png`（唯一的例子 `color_motion` 已于 2026-10-24 移出），
> 所以这一节只有规范、没有可抄的现成文件。

> ⚠ 浅色背景图是**最坏情况**：即使 65% scrim 也救不回所有细节（实测 BYPASS 那组小控件
> 会明显变淡）。要做浅色皮肤，就把关键图形画**深**、别指望宿主去补对比度。
>
> 想同时要"脸"和"皮肤"的话，把两者的内容画进同一张 `.back.png` 里 —— 槽那块宽度
> （默认 330）本来就在卡片的右侧，构图上是同一个位置。

---

## 3. 宿主与模块的契约（硬约束）

**违反下面任何一条，要么加载失败，要么"看着能跑但行为错"。** 这些不是风格问题。

### 3.1 通道：`in = out`，且只能是 1/1 或 2/2

ErraSynth 的效果器节点是"进多少出多少"，**没有侧链**。所以：

- `process(x) = ...` 单声道（1/1，宿主会自动跑两路）或显式立体声 `process = _, _ : ...`（2/2）。
- 经典 color bass 那套 **carrier + modulator 的 Vocoder 做不了**（需要两条独立输入）。
  要在无侧链约束下出效果，得靠"**对输入自身做非线性/调谐处理**"（`color_machine` 的 60 带
  音阶吸附就是这么干的：一路输入切成 60 个谐振带，再按选定音阶重合成）。

### 3.2 参数：必须用滑块/复选框声明

```faust
drive  = hslider("drive", 2.0, 1.0, 20.0, 0.1);
scale  = nentry("scale[major:minor:dorian]", 0, 0, 2, 1);   // [a:b:c] 是枚举标签
stereo = checkbox("stereo");
tap    = button("tap");
```

宿主**只从 JSON 元数据里发现参数**。用 `let` / 常量 / `declare` 写的量宿主**看不见**（旋钮都不出现）。

- `hslider` / `vslider` / `nentry` / `checkbox` / `button` 是**全部**可调类型。
- `[a:b:c]` 只是**元数据**（落在 JSON 的 `meta` 里），**宿主一个字都不读** ——
  界面上不会出现下拉框，也不会出现档名，`nentry` 就是一颗裸旋钮。
  （这条 2026-11-15 实测过：写了 `[scale:major:minor]` 的 `nentry` 与没写的一模一样。
  要"选一个波形"这种控件，用 `.ui.json` 的 `chips`，见 `UI_GUIDE.md` §4.2.7。）
- **参数是"块边界下发"**：宿主在一个音频块的开头统一下发参数值，**不做采样级平滑**。
  所以任何"被调制的量"都要自己在 DSP 里做平滑，否则会有 zipper noise：
  ```faust
  smooth(v) = si.smoo(v);   // 一阶低通，最常用
  ```

### 3.2.1 `tempo`：宿主每块写进来的 BPM（可选）

**参数名叫 `tempo` 的，宿主每块把它改成本机的速度**（DAW 的 BPM；standalone 下
是宿主自己的 BPM）。`duck_shape` 就是这么跟拍的：

```faust
tempo = hslider("tempo", 120.0, 20.0, 300.0, 0.1);   // 范围写 20..300，宿主会夹
inc   = tempo / (60.0 * ma.SR);                      // 每样本走多少周期 = 每拍一次
```

四条要知道的：

- **它不是新接口，就是一个普通参数**。Faust wasm 只有"音频 / 参数 / 表头"三个口子，
  宿主能塞进 DSP 的运行时数值只能走参数（`UserModuleHost::setHostTempo`）。
- **范围写 20..300**：宿主自己的 BPM 就是这个区间，写窄了会被夹出人耳可辨的偏差。
- **别给它挂调制、别指望手拖**：每块都被覆盖，拧了等于没拧。侧车用
  `canvas.hidden` 把它从卡片上摘掉（`UI_GUIDE.md` §4.1.1）。
- **不用这个参数就什么都不会发生** —— 没有 `tempo` 的模块完全不受影响。

> 想跟**小节线**（而不是只跟速度）现在做不到：宿主只送 BPM，不送 ppq。
> 相位要靠一个 `shift` 之类的参数手动对一次。

### 3.3 ★ 每个模块只有 8 个参数能进调制矩阵

宿主为每个模块建了固定 8 个调制槽：`user_mod_<槽位>_param_<1..8>`
（槽位 1..8 ⇒ 全机 64 槽）。**第 9 个参数起，旋钮能拖、但不能被 LFO/包络驱动。**

槽位是**模块自己的**，不是它在链上的位置：加载时分配、卸载才释放，所以把卡片
拖到别的位置不会改变它占哪 8 个槽，DAW 自动化轨道和调制连接都跟着模块走。
（2026-11-12 之前是按位置分配，换位会把自动化搬到另一个模块上。）

⇒ 想让模块"能被调制出音色"，**参数控制在 ≤ 8 个**。

UI 侧跟着这条走：卡片的旋钮格位按实际参数个数排（4 列一行，最多画满 8 个），
`bypass` 被拎到标题栏（它恒占第 1 槽）。参数超过 8 个时卡片会多长一行，
但多出来那些**没有调制目的地**——拖上去不亮、不接，**不报错、静默失效**，
比报错更难查。所以这条是硬的。

> ★ **槽的绑定顺序 = JSON `ui` 递归摊平顺序，而这个顺序不由你写代码的顺序决定。**
> 模块更新时请查看生成的 JSON，核对参数顺序。例如当前 glitch_crush 的顺序为
> crush、drive、mix。color_machine 的前四个参数为 bypass、depth、eqFreq、eqQ。
>
> 1. 如果 bypass 位于前八项中，也会占用一个调制槽。不要假定它总是第一项。
> 2. **"把最想被调制的参数写在前面"做不到。** 想精确控制落位只能靠命名前缀，
>    或者等宿主支持显式布局（当前没有此机制）。
> 3. **后来加参数只能加到字母表末尾。** 槽号是 DAW 自动化轨道的锚：往字母序中间插
>    一个名字，它后面每一条的槽号都会推后一位，老工程里的调制连接/自动化就指到别的
>    参数上。2026-11-16 `duck_shape` 加拍长时实测过这一条 —— 叫 `div` 会落在 `depth`
>    与 `mix` 之间（六个老槽全移位），改名成 `unit` 才排在 `tempo` 之后，老槽一位不动。
>
> ⚠ `item.index` 是 DSP 结构体的**内存字节偏移**（宿主用它找值槽），**不是** UI 顺序，
> 别拿它去排格子 —— 实测它也不等于书写顺序。

### 3.4 `bypass` 必须**真直通**

```faust
// ✅ 正确：bypass 时输出原信号
process(x) = select2(bypass, wet(x), x);

// ✅ 也可以（乘 0 掉湿支路，再叠加干信号）
process(x) = (x * (1.0 - bypass)) : wet : ... + x * bypass;

// ❌ 错误：只乘 (1-bypass)，打开 bypass 变成**静音**而不是直通
process(x) = x * (1.0 - bypass) : wet;
```

`tools/render_check.mjs` 会自动测这一条（`max|out-in|` 必须为 0）。

### 3.5 数学函数有白名单

Faust 的 wasm 后端把一部分数学函数**留给宿主实现**，以 `env._tanhf` 这样的名字出现在
wasm 的 import 段。宿主只注册了**签名确定的纯 f32** 函数（清单在
`Source/usermod/libm_shim.h`）：

```
sin cos tan asin acos atan atan2  sinh cosh tanh asinh acosh atanh
exp exp2 expm1 log log2 log10 log1p pow  sqrt cbrt hypot
fabs floor ceil round trunc copysign fmin fmax fdim  fmod remainder
erf erfc tgamma lgamma  fma
```

`build.mjs` 编译完立刻扫 import 段，**撞上白名单外的符号就报错退出**（把"装进去才发现加载失败"
提前到编译期）。**故意不注册**的是签名含 int/指针的：`_ldexpf _scalbnf _frexpf _modff _remquof`
—— 用到它们要改写 .dsp，或在 C++ 侧扩白名单（那是宿主改动，需要重新构建插件）。

### 3.6 采样率

宿主用实际采样率（可能含 oversample）调 `init(sr)`。**不要硬编码 48000**；
要用采样率就让它从 `ma.SR` 走：

```faust
coef = 2.0 * ma.PI * fc / ma.SR;
```

---

## 4. 维护仓库中的出厂示例

推荐个人开发使用 [工作目录流程](README.md)。下列命令用于从仓库维护出厂示例，会写入 out。用户自选内容目录时，请相应调整复制位置。

```bash
# 0. 在 faust/ 下
cd faust

# 1. 从最小模板开始
cp src/glitch_crush.dsp src/my_thing.dsp
#    改：declare name、参数、process

# 2. 编译（顺带跑白名单闸门）
node build.mjs src/my_thing.dsp

# 3. 行为体检（不需要宿主）
node tools/render_check.mjs my_thing

# 4. 试听：拷进模块目录（整个文件夹）
cp -r out/my_thing "$USERPROFILE/Documents/ErraSynth/Modules/"
#    然后在 ErraSynth 的 MODULES 页点 REFRESH → 从模块菜单选择并加载

# 5. 交付前过一遍正式闸门
node build.mjs --check
```

---

## 5. 验收：三层，缺一层都可能漏

### 5.1 编译闸门（秒级）

```bash
node build.mjs --check      # 校验 out/ 里产物存在 + import 段全部在白名单内
```

这是**"宿主能不能加载"**的判据。

### 5.2 离线行为体检（秒级，不需要宿主）

```bash
node tools/render_check.mjs my_thing
node tools/render_check.mjs my_thing --sine 65.4 --secs 6      # 窄带响应用单频
node tools/render_check.mjs my_thing --param decay=0.8 --wav /tmp/a.wav
node tools/render_check.mjs --all
```

自动判：**是否出声 / 是否削顶 / 有无直流 / bypass 是否真直通 / mix=0 是否全干 / level=0 是否静音**。
退出码非 0 可以直接当闸门。这是**"行为对不对"**的判据。

### 5.3 宿主实测（可选，最后的确认）

在 ErraSynth 里挂上模块，用**控制口**（`127.0.0.1:9765`，JSON over TCP）验：

```jsonc
{"cmd":"list","args":"user_mod"}                  // 看 64 个参数槽
{"cmd":"mod","args":"destinations"}               // 调制目的地里应出现 user_mod_*
{"cmd":"readout","name":"user_mod_1_param_1"}     // 槽的实际驱动值（确认"槽 → DSP"真的通了）
{"cmd":"note","args":"on","note":36}              // 弹个音试听
{"cmd":"watch","args":"on","hz":10}               // 实时推参数变化
```

> ⚠ 控制口是**单实例**的：如果你的 DAW 里已经开着 ErraSynth，它可能占用 9765，
> 脚本会连到**那个**实例（改动的是你正在用的工程状态）。跑自动化时先确认端口归属。

---

## 6. 踩坑表

写 Faust 模块时**编译通过但行为错**的坑，按血泪程度排序：

| 坑 | 症状 | 正解 |
|---|---|---|
| **`select2(sel,x,y)` = `(1-sel)*x + sel*y`** | 5 个音阶全落到同一个值（`scale` 选了像没选） | **sel≠0 取第二个参数** ⇒ "条件成立时想要的值"放**第二位**：`select2(cond, 否值, 是值)` |
| **Faust 的 `/` 是浮点除法** | `i/12` = 0.0833，算半音序号全盘错位（freq(4) 得 103.8 Hz，应 82.4） | 要整数就写 `int(i/12)`；频率直接用 `pow(2.0, float(i)/12.0)` |
| **`pow` 是内建关键字** | `ma.pow(...)` 报 `syntax error, unexpected POWFUN` | 直接写 `pow(x, y)`；`fma` 等同理 |
| **`fi.resonbp(fc,q,g,x)` 的峰增益 = `g·q`** | 谐振器组整机 +27~31 dB，必削顶 | 传 `g = 1/sqrt(q)`（峰增益定成 √q），或用后级归一化 |
| **`rdtable` 不接受多通道 init** | `too much arguments`（`(a,b,c)` / `waveform{...}` 都报） | 该版本 init 只吃单值；改用 `select2` 嵌套或 `rdtable` 逐个 |
| **多个滤波器/谐振器并联会互调** | 单点频谱读数忽高忽低，像"某个频点永远最强" | 高 Q 时相邻谐振器带宽远大于音程间隔 ⇒ 会拍频。评级"均匀性"必须用**逐频纯正弦**，不要用噪声 + 单点 Goertzel |
| **噪声 + 单点 Goertzel 本身就是坏测量** | 报出"某索引永远 100%"这种过于整齐的假故障 | RNG 要 32 位整数运算（mulberry32）。`seed*1103515245` 在 float64 下乘积 2^61 ≫ 2^53，低位是舍入垃圾 ⇒ 序列退化成短周期 ⇒ 频谱变线谱 ⇒ 读数被线谱支配 |
| **高 Q 谐振器起振慢** | 测试前 1 秒看着"没声音" | Q≈145、65 Hz 的时间常数约 0.7 s ⇒ 渲染到稳态要 ≥4–8 s（`--secs 6`） |
| **bypass 写成 `x*(1-bypass)`** | 打开 bypass 静音 | 见 §3.4 |

---

## 7. FAQ

**Q：我要改 C++ 吗？**
基本不用。只有在要用**白名单外的数学函数**时才需要动 `Source/usermod/libm_shim.h`（那要重建整个插件）。

**Q：模块能不能有状态（延迟线、混响尾巴）？**
能。DSP 状态区大小由 JSON `size` 声明，宿主据此划分线性内存。1/1 模块在各声道独立运行。要在左右声道间共享状态，请使用 2/2 立体声处理。

**Q：为什么产物（.wasm）要进 git？**
因为装机与打包**不该要求目标机器上有 node 和这套依赖**。产物很小（3–17 KB），变更不频繁。
验证一致性的方法：`node build.mjs` 之后 `git status` 应当只有预期内的变化。

**Q：模块名/参数名有什么限制？**
模块名（文件名）→ 参数地址前缀，只能 `[A-Za-z0-9_]`、不能数字开头。
参数 address 是**稳定标识**（`/my_thing/drive`）；存档与调制都该用它，别用 label（label 会变）。

**Q：一个模块最多几个参数？**
技术上不限（JSON 会有全部）。但**只有前 8 个**能进调制矩阵（§3.3）。超了 `render_check.mjs` 会提醒。

**Q：怎么"上交"？**
见下。

---

## 8. 出厂模块提交清单

1. `src/<name>.dsp` —— 带注释（尤其把踩过的坑写进注释，免得后人重踩）。
2. `out/<name>/<name>.wasm` + `out/<name>/<name>.json` —— 重新编译过的，与源一致
   （`node build.mjs` 后 `git status` 干净）。**一个模块一个文件夹**，见 2.2。
3. **两份闸门报告**：`node build.mjs --check` 全 OK + `node tools/render_check.mjs <name>` 全 PASS。
4. 提交（本仓库约定：`feat(modules): <name> —— <一句话>`，正文里写清参数表 + 验收数字 + 踩坑）。
5. 试听素材（可选的 `.wav`）**不要**提交进仓库 —— 放临时目录即可。
6. 贴图（可选的 `<name>.png`）—— 想让它成为工厂模块的固定门面，就放进
   `out/<name>/<name>.png`（见 2.3）。放进文件夹就不会漏，装机/打包是整目录拷的。
7. 卡片背景图（可选的 `<name>.back.png`）—— 放同一个文件夹（见 2.4）。**与第 6 项二选一**：
   有它就不再有右侧贴图槽，整张卡是图。

> 仓库是 **worktree 结构**：`main` 是主干，各线在 `ws/*` 分支。只动 `faust/` 的话，
> 与其它线的 C++ 改动天然不冲突（文件集不相交）。
