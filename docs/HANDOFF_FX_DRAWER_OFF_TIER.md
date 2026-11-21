# 交接：FX 抽屉要不要接"整只踏板关着"这一级

**给谁**：有 `Source/ui/FxPedals.h` 写权限的那一级（G1 只管 DIST / PHAS / SHIFT 的画面与
`Visualisers.h`，`FxDetail` 是十个踏板共用的面，G1 不动）。
**状态**：**未实现**。本文只给判据、落点、补丁骨架与验收，代码一行没改。
**锚点**：全部行号取自 `main @ 7a806cc`（= 本分支 `d8fb3cb` 的文件内容）。

---

## 0. 一句话

FX 抽屉现在会为"**这个参数引擎没在读**"把旋钮压到 0.5 alpha（`76449dc` 接入
`osui::controlIsDead`）；它**不会**为"**整只踏板关着**"做任何事。要不要补这一级，
取决于你认不认"FX 页不该有整块压暗"这个已经写下来的决定（见 §2.3）。

---

## 1. 现状：两类"不在工作"，只接了一类

| 情形 | 语言 | FX 抽屉接了吗 |
|---|---|---|
| 参数此刻没被引擎读（如 `phaser_sync≠0` 时的 `phaser_frequency`） | alpha 0.5 | ✅ `FxDetail::applyDeadAlpha`，`FxPedals.h:2737` |
| 整只踏板关着（`phaser_on == 0`） | 模块页是 alpha 0.42（`ModuleTrain.h:3084`） | ❌ 一格都没变 |

**实测**（`D:/errasynth/ErraSynth.exe`，2026-11-21 15:0x；先 `phaser_sync=0` 让 FREQ 变
live，再切整只踏板；同位置取像素）：

| | FREQ 弧均色 / 指针最暗色 | BLEND 弧均色 / 指针 |
|---|---|---|
| `phaser_on = 1` | (174,124,204) / (74,87,109) | (171,120,201) / (74,87,109) |
| `phaser_on = 0` | **逐像素相同** | **逐像素相同** |

复现脚本：`_ws/_g1_pedaloff.py`（开抽屉、切 sync、切 on，两张图落在 `_ws/shots_g1/pedal_{on,off}.png`）。

---

## 2. 现有语言在哪、不在哪

### 2.1 模块页：两级、相乘

```cpp
// ModuleTrain.h:3082-3088
auto alphaFor = [this] (const Cell& c)
{
    float a = moduleOn_ ? 1.0f : 0.42f;      // 整个模块关着
    if (controlIsDead (proc_, c.name))
        a *= 0.5f;                           // 这个参数没被读
    return a;
};
```

`ParamPanel::applyAlpha`（`ParamPanel.h:703-720`）同款，另加一条"下拉/开关不跟着暗"
的例外（`mode ? 1.0f : 0.5f`）—— 那条例外是给"模式决定别的旋钮什么意思"用的，
FX 抽屉里 `ChoiceCell` 已经不存在（PHAS/CHOR/FLAN 的 sync/tempo 都搬成图上 chip 了），
所以**这条不适用，别照抄**。

### 2.2 规则本体只有一份

`ControlCells.h:449-500`：`deadRuleFor` + `controlIsDead`。任何人要问"这个旋钮现在有用吗"
都走这里，不要另写表。注意 `controlIsDead` 的 driver 是**同前缀换后缀**推出来的
（`phaser_frequency` → `phaser_sync`），所以它对任何 `<prefix>_frequency` 都成立。

### 2.3 FX 页**故意**没有整块压暗（这条最关键）

`FxPedals.h:1659-1670` 的注释：

> "Off" used to be `setAlpha (0.55f)` on the whole card. **That is gone**: it dimmed the
> picture and the mix bar along with the name, so a chain with several effects off read
> as a page that was grey rather than as effects that were off … The state is said by
> the name plate now.

现在"关着"由两件事说：名牌降到 `kBodyText` 的 0.75（`FxPedals.h:1479-1495`，3.2:1，
刚好过 AA 的大字线），画面自己写 `BYPASS`（`shown_.on`，如 `Visualisers.h:14466`）。

**所以 0.42 这一级在 FX 页上根本不存在** —— 补它不是"对齐"，是**新引入**。

而且出厂预设 **十只效果全是关的**（`*_on` 默认 0），这一级一旦接上，默认界面就是
"选中的踏板抽屉整片半透明"。这正是上面那段注释当年要避开的观感。

---

## 3. 两个选项（请选一个再动手）

### A. 接上（推荐指数：低，除非你认"抽屉是控制面、卡片是身份"这个区分）

理由：拖旋钮的**是手**，不是眼睛。卡片表明"这只踏板是谁"，抽屉表明"现在能改什么"，
一个半透明的旋钮阵列确实在说"改了也不算"。代价：默认界面变灰一片。

### B. 不接，只保留"参数没被读"那一级（现状）

理由：§2.3 的决定已经权衡过一次，结论是"不要用压暗说'关'"，用名牌 + BYPASS 说。
再给抽屉加一个 0.42，等于同一页上两套说法。

> **如果选 A**，下面的落点与验收才有意义。若选 B，请把本文归档，并在
> `docs/G1_PHAS_VORTEX.md` §16.4 末尾写一句"决定：不接"，省下一个人再问一次。

---

## 4. 选 A 时的落点与补丁骨架

全部改动落在 **`Source/ui/FxPedals.h` 一个文件**，约 25 行。

### 4.1 让 `FxDetail` 知道这只踏板的开关

`FxPedal` 已经在构造里算过这个名字（`FxPedals.h:1500-1502`），但没存：

```cpp
const std::string onParam = std::string (spec.prefix) + "on";
if (hasEngineControl (p, onParam))
    led_ = std::make_unique<FxLed> (p, onParam, spec.accent.base);
```

**要做**：把它存成成员并提供访问器（单一出处，别再拼第二次）：

```cpp
// FxPedal, 在 1500 附近
std::string onParam_;                    // 空 = 引擎没有这只踏板的开关
...
onParam_ = hasEngineControl (p, onParam) ? onParam : std::string();
const std::string& onParam() const { return onParam_; }
```

⚠ F.FX 是**没有** `*_on` 的那一只（`synth_parameters.cpp` 里查不到 `filter_fx_on`，
`FxPedals.h:1635` 的注释也写了"a pedal whose module has no `*_on` control … and
therefore no LED"）。它的 `onParam_` 必须是空串，按"永远开着"处理。

### 4.2 把开关名交给 `FxDetail`

`FxDetail::show`（`FxPedals.h:2590`）已经有 10 个参数，再加一个是最后一个：

```cpp
void show (const juce::String& title, ostheme::ThemeColour accent,
           const Layout& layout, std::vector<DetailCell> cells,
           juce::Component* view, bool groupHeaders = false,
           int rows = kRows, int cellMaxW = 96, bool chips = false,
           bool drawer = false, const std::string& onParam = {});
```

存进成员 `std::string onParam_;`（挨着 `proc_`，`FxPedals.h:3343`）。
调用点只有一个：`FxPedals::refreshDetail`（`:3702`），把
`ped.onParam()` 作为末参传进去。

⚠ **每次换踏板都会走 `refreshDetail`**，所以 `onParam_` 会被覆盖 —— 这正是要的；
但如果 `show()` 里不重置，上一只踏板的开关名会留在新踏板的抽屉上（十只里有九只有
`_on`，混一次就是"PHAS 的抽屉跟着 DIST 的灯变"）。

### 4.3 alpha 由两个输入算出，且要缓存**结果**

`DetailCell` 现在只缓存 `bool dead`（`FxPedals.h:405`）。加第二个输入之后，
"变没变"必须比较**乘积**，否则 0.42 与 0.5 会互相掩盖：

```cpp
// DetailCell（:394-406）
bool  dead  = false;     // 引擎此刻读不读这个参数
float alpha = 1.0f;      // 上次写进 comp 的值（两个输入的乘积）
```

```cpp
// FxDetail
bool pedalOn() const
{
    if (onParam_.empty())
        return true;                                   // F.FX：没有开关，永远算开
    return engineRawValue (proc_, onParam_) > 0.5f;
}

float wantedAlpha (const DetailCell& c) const
{
    const float base = pedalOn() ? 1.0f : 0.42f;
    return base * (controlIsDead (proc_, c.param) ? 0.5f : 1.0f);
}

void applyDeadAlpha()          // 名字可以不改；它现在管两级了
{
    const bool on = pedalOn();
    for (auto& c : all_)
    {
        if (c.comp == nullptr)
            continue;

        c.dead = controlIsDead (proc_, c.param);
        const float want = (on ? 1.0f : 0.42f) * (c.dead ? 0.5f : 1.0f);
        if (std::abs (want - c.alpha) < 1.0e-4f)
            continue;

        c.alpha = want;
        c.comp->setAlpha (want);
    }

    // trace：把数打出来，别只打 DEAD/live（§6 说明为什么）
}
```

### 4.4 让 tick 也能发现"踏板被关掉了"

`syncGates`（`FxPedals.h:2802-2836`）现在是"每个可见格各问一次 `controlIsDead`，
和缓存的 `c.dead` 比"。改成比 `wantedAlpha`：

```cpp
if (! changed)
    for (const auto& c : all_)
    {
        if (c.comp == nullptr || ! c.comp->isVisible())
            continue;
        if (std::abs (wantedAlpha (c) - c.alpha) > 1.0e-4f)
        { changed = true; break; }
    }
```

⚠ 但 `syncGates` 一旦 `changed` 就调 `applyGates()`，而 `applyGates()` 会
`shortenCaptions()` + `resized()` + `repaint()`（`:2699-2712`）—— 点一次 LED 就重排一次
整条带。这条路径本来只由"模型换挡"触发（很少），加上踏板开关后会变成"每点一次灯
重排一次"。**建议**：alpha 变化走一条轻路径

```cpp
if (changed) { applyDeadAlpha(); repaint(); }   // 而不是 applyGates()
```

除非同一次里真的动了 gate（`c.visible` 变化），那种情况才需要 `applyGates()`。
判据可以沿用 `syncGates` 现有的两段循环顺序：先查可见性，再查 alpha。

---

## 5. 坑（每条都有出处）

1. **`cells_` 是拷贝**。`applyGates` 里 `cells_.push_back(c)`（`:2696`），所以在 `cells_`
   上写 `dead` 是写给空气 —— `syncGates` 读的是 `all_`。`76449dc` 的第一版就是栽在这
   （提交信息里写着"第一版因此只能检测到 Tempo 方向"）。
2. **0.5 与 0.42 肉眼分不出**。实测弧核心色：alpha 1.0 → (154,92,188)，0.5 → (201,178,223)，
   0.42 按同公式是 ≈(208,180,224)，R 通道只差 7。所以**验收不能看图**，要让 trace 打数字。
3. **不要顺手把画面 `view_` 也压暗**。每只画面自己按 `shown_.on` 处理旁通
   （`Visualisers.h:14466` 写 BYPASS、`14204` 的 `alpha = on ? 1 : 0.5`），再压一次就是
   0.5×0.42。F.FX 还多一个 `filterInChain()`（`:25929`），它的"活着"跟 `_on` 不是一回事。
4. **别动 `ChoiceCell` 的"模式不跟着暗"例外**。那条例外（`ParamPanel.h:710`）是为
   "这个下拉决定上面那个旋钮什么意思"，FX 抽屉里已经没有下拉了。
5. **`all_` 里含被 gate 藏起来的格**。压暗对隐藏格无害，但 `syncGates` 的第二段循环
   跳过了不可见格——踏板开关的变化不会因为某个格被藏起来就"看不见"，因为
   `applyDeadAlpha` 走的是 `all_`，每次都会重算。（这也是 `76449dc` 选 `all_` 的原因。）
6. **`engineRawValue` 要求控制存在**。`onParam_` 为空时别去问；否则 `getControls().count`
   为 0 的分支在某些实现里返回 0，会被读成"关着"，F.FX 整片抽屉就白了。
7. **拖拽中切灯**：alpha 变了但 `KnobCell` 的拖拽状态在 `ModDropTarget` 里，与 alpha 无关，
   不会打断手势——但画面会在手底下变淡。`ModuleTrain` 也一样，属于已知行为。
8. **默认预设十只全关**（`*_on` 默认 0）。选 A 就等于"出厂第一眼，抽屉是灰的"。
   如果你要 A 但不想要这个观感，唯一的出路是改 0.42 这个数（比如 0.72），
   而那就和模块页不一致了——**这是个二选一，别两头都要**。

---

## 6. 验收

### 6.1 先让实现自己报数

把 `applyDeadAlpha` 里那行 trace（`FxPedals.h:2758-2780`）从
`phaser_frequency=DEAD(phaser_sync 3.00 mask 30)` 扩成带 alpha：

```
detaildead  PHAS  cells 6  on 0  phaser_frequency=DEAD(0.21)  phaser_center=live(0.42) …
```

数字是唯一能区分 0.5 / 0.42 / 0.21 的证据（§5.2）。

### 6.2 四态表（PHAS，`phaser_sync` 先切 0 让 FREQ 变 live）

| `phaser_on` | `phaser_sync` | FREQ 期望 alpha | 其余格期望 |
|---|---|---|---|
| 1 | 0 | 1.00 | 1.00 |
| 1 | 1 | 0.50 | 1.00 |
| 0 | 0 | 0.42 | 0.42 |
| 0 | 1 | **0.21**（若选"乘"）/ 0.42（若选"取更暗"） | 0.42 |

第三行是第一级唯一能被看见的格；第四行是两级相乘的边界，也是"乘 vs 取更暗"唯一
有分歧的那一格。

### 6.3 可复用的探针

- `_ws/_g1_deadknob.py` —— 切 sync 三档，读 `detaildead`，落 `_ws/shots_g1/dead_*.png`
- `_ws/_g1_pedaloff.py` —— 切 `phaser_on`，落 `pedal_{on,off}.png`
- 两个都靠 `ERRA_FX_DRAWER=1` 把抽屉开在启动态（这台机器点不到那些格子），
  指针固定在 (2,2) 以免 hover 光晕污染像素。

---

## 7. 交付流程（本仓库的固定四步）

1. 提交：`git commit`，message 用 `UI:` 前缀（这条是行为改动，不是 docs）。
2. merge 进 main：`git merge --no-ff ws/<分支>`。
3. 从 main 全量重建：`powershell -File _ws\_build3.ps1 -BuildTree C:\osb`
4. 装机四个落点（exe / vst3×2 / dll），装前把旧的备份成 `.bak-<HHMM>`；
   `ErraSynth.dll` 常被 FL Studio（进程 `FL64`）锁住。
   ⚠ **构建失败时装机脚本仍会打印 "Installed as"** —— 判据只看
   `grep -c "error C" _build.txt`，必须为 0。

---

## 8. 不要做的事

- 不要把这级加进 `Visualisers.h`（画面已经用 `shown_.on` 说了自己的事，再说一遍就是双击）。
- 不要为 PHAS 单独写一份规则；`ControlCells.h:449` 是唯一出处。
- 不要用"0.5"以外的数去凑观感（比如 0.6）—— 模块页和 FX 抽屉要能被一眼认出是同一句话。
