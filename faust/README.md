# ErraSynth 效果器开发 / Faust Module Kit

复制完整的 ModuleKit 到可写目录，或使用完整仓库。保留与 `faust` 同级的
`Source/usermod/libm_shim.h`。在 **faust 目录**打开终端，使用 Node.js 18+ 和 npm。

From the **faust** folder in a writable copy of the entire kit or repository,
run these commands. Kits containing `offline/` include the locked archives.
In that case add `--offline` to the first command. Lightweight kits need network access or a populated npm cache.

含 `offline/` 的工具包已附带编译依赖，第一行可加 `--offline`。精简包需要联网或已有 npm 缓存。
PowerShell 若拦截 npm.ps1，请改用 npm.cmd。

```sh
npm ci --ignore-scripts --no-audit --no-fund
node module.mjs new my_drive
node module.mjs build my_drive
```

以 new 返回的 `source` 为准。修改 `work/my_drive.dsp` 后只重跑最后一行。每次构建通过都会生成新目录。
打开 **MODULES → LOAD .WASM**，选取最后一行 JSON 中的 `wasm` 文件。
保留同名 JSON。要常驻模块库，把 `folder` 对应的整个文件夹复制到当前内容目录的
`Modules` 下，再点 **REFRESH**。仅加载可信来源的模块。

Edit `work/my_drive.dsp` and rerun the build command. Use **MODULES → LOAD .WASM**
to open the returned `wasm` path. Keep the matching JSON beside it.
For a coding agent see [AGENT.md](AGENT.md).

## 出厂模块

> 📖 **要写一个模块**（从零开始 / 换一个专门做 wasm 的工作区）请先看 **[AUTHORING.md](AUTHORING.md)** ——
> 那是完整手册：环境与坐标、目录约定、宿主契约（硬约束）、从零到交付、三层验收、踩坑表、FAQ。
> 本文只讲这套子系统本身（编译脚本为什么这么写、产物为什么进 git）。
>
> 🎛 **要自己决定卡片的样子**（旋钮摆在哪、卡片多高、贴图放哪）看 **[UI_GUIDE.md](UI_GUIDE.md)** ——
> 模块目录里多放一个 `<name>.ui.json` 即可；**不放这个文件，卡片与以前完全一样**。

这个目录是 **ErraSynth 内置（factory）wasm 模块**的源与产物。

```
faust/
├── src/*.dsp            ← 仅出厂示例。自制音效在 work/
├── out/<name>/          一个模块一个文件夹（名 = 模块名），进 git
│     <name>.wasm        wasm 二进制 ┐ 编译产物，进 git
│     <name>.json        元数据      ┘ （见下"为什么产物也进 git"）
├── build.mjs            编译脚本
└── package.json         依赖声明（@grame/faustwasm）
```

### 原生面板示例

六个出厂示例都保留根级 `canvas`。其中两份 `.ui.json` 另含 `erraPanel`（version 1），
仅供支持该布局的宿主按模块名、参数和表头匹配。自制模块请用 [canvas](UI_GUIDE.md)。
旧版宿主仍读 `canvas`，请保留 [Tidefold](out/Tidefold/Tidefold.ui.json) 旁的 `wet.png`。

- **Tidefold**（`dynamics3`）播放时调 Depth，观察高、中、低三段的提升与衰减。
  六个读数来自湿声路径实际施加的分段增益（dB），最终响度还受 Output、峰值保护和 Mix 影响。
- **[Tide Teeth](out/tide_teeth/tide_teeth.ui.json)**（`tide_teeth`，`combSpectrum`）调 Gap 和 Sweep，对照实测输入与输出频谱。
  `DELAY GAP ~` 按左声道延迟估算间隔（Hz）。全通滤波、反馈与左右声道偏移都会使实际峰谷偏离刻度。

保留机架时请保存 **DAW 工程**，同时备份各模块的完整目录。只存乐器预设无法恢复机架。
迁移时一起带走 `.wasm`、同名 `.json`、`.ui.json` 和图片。

## 怎么编译

```bash
cd faust
npm ci --ignore-scripts --no-audit --no-fund  # 只需一次；装 @grame/faustwasm（纯 wasm 的 Faust 编译器）
node build.mjs       # 编译 src/ 下全部 .dsp -> out/<名字>/
node build.mjs src/color_machine.dsp   # 只编一个
node build.mjs --check              # 只校验 out/ 里已有产物，不重新编译
```

**不需要系统安装 Faust。** `@grame/faustwasm` 是编译成 wasm 的 Faust 编译器，跑在 node 里。

## 编译脚本会替你挡一件事

Faust 的 wasm 后端把**一部分数学函数留给宿主实现**，以 `env._tanhf` 这样的名字出现在 wasm 的 import 段。宿主（`Source/usermod/libm_shim.h`）注册了一份白名单；**白名单外的符号会让 wasmtime 在实例化阶段直接失败**，而不是运行期出错。

所以 `build.mjs` 编译完立刻扫 import 段：撞上白名单外的符号就**报错退出**，并且把白名单**从头文件里读出来**而不是抄一份 —— 抄一份会漂移。这条检查把"装进去才发现加载失败"提前到"编译时"。

## 为什么产物（.wasm）也进 git

因为装机与打包**不该要求目标机器上有 node 和这套依赖**。现成模块可以直接加载。

想验证产物与源是否一致：`node build.mjs` 后 `git status` 应当只有预期内的变化。

## 写模块的两条硬要求

1. **所有可调参数必须用 `hslider` / `vslider` / `nentry` / `checkbox` / `button` 声明。**
   宿主从 JSON 元数据里发现参数，再按名字映射到 DSP 内存槽位。用 `let` 或常量写的参数宿主**看不见**。
2. **`bypass` 必须真的直通。** 写 `x * (1 - bypass)` 而丢掉 `+ x * bypass` 那一支，打开 bypass 就是静音而非直通。

## factory 与 user 的分区

| | 位置 | 谁写 |
|---|---|---|
| **factory**（本目录产物） | 随安装包发到 `<install>/Modules/<name>/` | 我们 |
| **user** | 当前内容目录下的 `Modules/<name>/` | 用户 |

两处都是**一个模块一个文件夹**，里面装 `<name>.wasm` + `<name>.json`，
另有两张可选的图 —— **`<name>.png`**（画在卡片右侧的贴图槽里）或 **`<name>.back.png`**
（铺满整张卡当皮肤，二选一），见 `AUTHORING.md` 的 2.3 / 2.4。
运行时随模块复制整个目录。开发包 ModuleKit 单独按清单导出示例及所需图片。

**同名时 user 覆盖 factory** —— 用户可以拿自己的版本替换内置模块。UI 上分别标 `factory` / `user, overrides factory`。

## 许可

color_machine、duck_shape、glitch_crush、lofi_tape 的 DSP 明示 MIT。Tidefold 和 tide_teeth 的原创 DSP 按项目 GPLv3 提供。随附标准库及素材保留各自声明。`out/<name>/<name>.wasm` 是这些源的编译结果 —— **模块是可执行内容**，独立分发时许可要单独声明，这也是 factory 模块不编进二进制、而是随包发文件的原因之一。
