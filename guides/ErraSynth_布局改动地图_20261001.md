# ErraSynth 布局改动地图与成本实测

> 2026-10-01 · 状态：**已实测** · 读者：项目所有者 + 接手本项目的 AI agent
>
> 本文所有耗时/行数均为本机实测，测量命令在 §1.3，可复现。
> 配套：`guides/ErraSynth_UI主线决策_20260929.md`（§6.1 的三处数字本文已更正，见 §4.2）。

---

## 0 一句话结论

**"改 vital 布局很贵"是错的判断。** 实际代价是 **每次改一个文件 ≈ 20 秒**（1 个 unity TU 重编 + 2 次链接）。
"18~32 个文件"是真的，但那是**文件数**，不是**编译次数**——`unity_build/` 把 25 个 `.cpp` 合成 1 个编译单元，所以是 1 次编译。

⇒ **你要改布局，直接改代码就是对的路径。不需要绕道皮肤，也不需要重做 UI。**

---

## 1 成本实测

### 1.1 数据

| 你改的东西 | 重编编译单元 | 实测耗时 |
|---|---|---|
| 某 section 的 `.cpp`（挪控件位置、改比例、调间距） | **1**（`interface_editor_sections2.cpp`）+ 2 次链接 | **19 s** |
| 某 section 的 `.h`（加一个新控件成员） | 1 ~ 2 | **20 s** |
| 顶层 `full_interface.cpp`（改页面带划分） | 1 | **20 s** |
| 公共头 `src/common/synth_constants.h`（改模块数量 3→4） | **39** | **43 s** |
| `.vitalskin` 布局度量值 | **0** | 0（`reloadSkin()` 热重载） |

对比：自研 UI 侧改 `Source/ui/PanelLayouts.h` → 8 个 TU、9 s（引擎侧 TU 小）。

**最坏情况 43 秒。** 这个量级完全可以边改边看。

### 1.2 为什么之前会以为是"很贵"

`guides/ErraSynth_UI主线决策_20260929.md` §4.2 写"改 vital 的一个 section，要重编它所在的整个 unity（18~32 个文件）"——事实正确，但被读成了"18~32 次编译"。实际是 1 次。
唯一真正贵的是**公共头**（`synth_constants.h` 级，43 s），因为它被 39 个 TU 间接包含。

### 1.3 测量方法（可复现）

```bash
# 构建树 C:/osb 已是 ERRA_SYNTH_OFFICIAL_UI=ON 的 vital-UI 构建
export PATH="/c/Users/weixi/.workbuddy/binaries/python/envs/default/Scripts:$PATH"
MSVC="C:/Program Files/Microsoft Visual Studio/2022/Community/VC/Tools/MSVC/14.44.35207"
SDK="C:/Program Files (x86)/Windows Kits/10"; SDKV="10.0.26100.0"
export INCLUDE="$MSVC/include;$SDK/Include/$SDKV/ucrt;$SDK/Include/$SDKV/shared;$SDK/Include/$SDKV/um;$SDK/Include/$SDKV/winrt;$SDK/Include/$SDKV/cppwinrt"
export LIB="$MSVC/lib/x64;$SDK/Lib/$SDKV/ucrt/x64;$SDK/Lib/$SDKV/um/x64"
export PATH="$MSVC/bin/Hostx64/x64:$PATH"

cd C:/osb
sleep 2 && touch <你要改的文件> && sleep 1     # sleep 是必须的：mtime 秒级粒度会骗过 ninja
S=$(date +%s); ninja -j8 ErraSynth_VST 2>&1 | grep -E "Building CXX object"; E=$(date +%s)
echo "耗时 $((E-S))s"
```

★ **`sleep` 不是装饰**：touch 与上一次链接落在同一秒时，ninja 会认为 `.obj` 不比源文件旧，静默跳过——会产生"改了什么都没重编"的假象。

---

## 2 布局改动落点地图

按"你想改什么"索引。

| 想改什么 | 改哪里 | 代价 |
|---|---|---|
| 全局尺寸 / 间距 / 圆角 / 字号 / 旋钮大小 / 波表角度 | `.vitalskin`（44 个值 × 29 个 section 覆盖） | 0 |
| **页面栅格**：OSC 有几个列、各列多宽、滤波器占多少 | `synthesis_interface.cpp:56` `oscillatorBounds()` / `:98` `filterBounds()` | 20 s |
| **页面带划分**：顶部区、主页面、调制带、键盘各占多高 | `full_interface.cpp:530-531`（top/knob 高度）、`:552`（调制带）、`:577-578`（main_height 剩余值）、`:603-604`（键盘） | 20 s |
| **哪一个界面占主区域** | `full_interface.cpp:590-594`（`synthesis_interface_` / `sample_interface_` / `effects_interface_` / `modulation_matrix_` 都吃同一个 `main_bounds`，靠 `setVisible` 切换） | 20 s |
| **tab 有几个、叫什么、顺序** | `header_section.cpp:164` `setNames({...})` + `full_interface.cpp:717` 的 `selectTab(jlimit(0,4,index))` —— **两处必须同步改** | 25 s |
| **某个 section 内部**：控件位置、行数、顺序 | 该 `*_section.cpp` 的 `resized()` | 20 s |
| **模块数量**：振荡器 3→4、包络 6→8、LFO 8→16 | `src/common/synth_constants.h:25-31`（`kNumLfos` `kNumOscillators` `kNumEnvelopes` `kNumFilters`） | **43 s** |
| **搬一个 section 到不同形状的槽位而不变形** | `synth_section.h` 的 design-size 机制，见 §3 | 已在手 |

### 2.1 皮肤层改不了的

皮肤只能改**度量**（多大、多宽、多边距、多圆、角度、字号），**改不了拓扑**（谁在哪儿）。
想改拓扑 → 必须改代码 → 20 秒。这是分界线，不要试图用皮肤绕过去。

---

## 3 已有资产：design-size 机制（这是"无损替换"的底座）

`D:/vital/src/interface/editor_sections/synth_section.h:246-299` 已经有一套专门的机制，注释里写的就是你遇到的症状：

> *"That is right for a section that is meant to fill a page, and wrong for a panel being moved into a slot of a different shape — which is where **'why does it look squashed when I only moved it'** comes from."*

API：

| 成员 | 作用 |
|---|---|
| `enum DesignSizeScope { kFixed, kFit }`（`:270`） | `kFixed` = 保持 1:1 设计尺寸只定位（**"只是挪个位置"用这个**）；`kFit` = 允许按比例缩放（含皮肤常量一起缩） |
| `setDesignSize(w, h)`（`:275-276`） | 声明这个 section 是在什么尺寸下设计的 |
| `resolveBounds(available)`（`:291-294`） | 把可用矩形映射成不变形的摆放位置；没声明设计尺寸时原样返回 |
| `fitDesignSize(design, available, scope)`（`:282`） | 按两轴比例取小者缩放（保证装得下）再居中，剩的是留白而不是拉伸 |

**现成用法**（`synthesis_interface.cpp:152-158`）：

```cpp
// and placed by resolveBounds() rather than being handed the slot's rectangle
filter->setDesignSize(filter_design_size_);
filter->setBounds(filter->resolveBounds(filter_bounds));
```

⇒ **搬一个 section 到新槽位的标准动作就是这两行**：`setDesignSize(它原本被设计成的宽高)` + `setBounds(x->resolveBounds(槽位))`。
目前只有 filter 列用了这个机制，其余 section 还是直接吃槽位矩形——**这就是"一搬就变形"的剩余来源**。

---

## 4 上游补丁的现状与一个必须先修的缺陷

### 4.1 现状（全量核对，非抽样）

| 项 | 实测 |
|---|---|
| 树里与基线有差异的文件 | **38** |
| 补丁记录的路径 | **43**（含 6 个新增文件） |
| 补丁覆盖的界面文件 | **26 个** + `unity_build/interface_editor_sections2.cpp` |
| 树里 `OpenSynth fork patch` 标记 | **59 处** |
| 补丁基线树 | `serum-synth/vital-src`（`regen-vital-patch.sh:21` 的 `VITAL_SRC` 默认值） |

核对命令：

```bash
SRC="C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/vital-src"
diff -rq --strip-trailing-cr "$SRC/src" "D:/vital/src" \
  | sed -n 's/^Files \(.*\) and \(.*\) differ$/\1/p' | sed "s#^$SRC/##" | sort > /tmp/tree.txt
grep -E '^\+\+\+ b/' patches/vital-errasynth.patch | sed 's#^+++ b/##' | sort > /tmp/patch.txt
comm -23 /tmp/tree.txt /tmp/patch.txt     # ← 有差异但补丁没记录 = 会丢
```

### 4.2 ★ 缺陷：`synth_section.h` 没进补丁

上一条 `comm` 的**唯一输出**：

```
src/interface/editor_sections/synth_section.h
```

- `vital-src/.../synth_section.h`：**0** 处标记
- `D:/vital/.../synth_section.h`：**2** 处标记，内容就是 §3 的整套 design-size 机制（约 60 行）+ `design_size_` / `design_scope_` 两个成员
- 补丁（2026-09-30 20:45 重生成）**没有它**

**后果**：拿干净 vital + 当前补丁重建 ⇒ design-size 机制整块消失 ⇒ `synthesis_interface.cpp:157-158` 编译失败 ⇒ 所有依赖它的 section 布局全崩。这是一个**只在灾难恢复时才会炸**的地雷。

**修法**（一条命令，机械，非手工编辑）：

```bash
cd C:/Users/weixi/WorkBuddy/2026-09-23-20-46-20/serum-synth/opensynth
scripts/regen-vital-patch.sh          # 重扫全树差异，自动把 synth_section.h 收进去
scripts/setup-vital.sh --check        # 必须跑：把结果应用到 scratch 副本验证能干净套上
```

预期：补丁文件数 43 → 44，多出 `synth_section.h` 的两个 hunk（约 60 行）。已有 `.bak-20260930` 可回退。

### 4.3 决策文档 §6.1 已过时的三处

`guides/ErraSynth_UI主线决策_20260929.md` §6.1 的三条现在都不成立：

| 文档说 | 实测 |
|---|---|
| "B 类 9 个界面文件需同步补丁" | 补丁实际覆盖 **26** 个界面文件 |
| "补丁里 25 处 `OpenSynth fork patch` 标记" | 树里 **59** 处 |
| "`unity_build/` 不在补丁里，改它安全" | 补丁 **已含** `src/unity_build/interface_editor_sections2.cpp` ⇒ **改 unity 现在必须同步补丁** |

第三条最要紧：它直接推翻决策文档 §6.2 的"摘 unity 安全"结论。
**新的规则**：`interface_editor_sections2.cpp` 里有 `#include "full_interface.cpp"` 等 25 行，动它之前先确认补丁状态；`interface_editor_sections.cpp` / `interface_editor_components.cpp` / `interface_look_and_feel.cpp` / `interface_wavetable.cpp` 这 4 个仍不在补丁里，可安全编辑。

---

## 5 改布局的标准流程

1. **先决定改哪一层**：度量 → 皮肤（§2 第一行）；拓扑 → 代码（§2 其余行）
2. **定位文件**：查 §2 的表
3. **改之前看一眼目标文件在不在补丁里**（§4.1 的 `comm` 命令；或直接 `grep -c "<文件名>" patches/vital-errasynth.patch`）
   - 不在 → 随便改
   - 在 → 改完跑 `scripts/regen-vital-patch.sh` + `scripts/setup-vital.sh --check`
4. **编译**：`powershell -File scripts\build-line.ps1`
5. **装机**：仓库根 `./sync-build.sh`（自带 taskkill + 时间戳备份）
6. **验收**：
   - 构建洁净：`_build.txt` 末行 `exit=0`，无 `error C` / `LNK`
   - 引擎完整：`python scripts/_acceptance.py` → `controls`==786、`engineParams`==808、fxp 22/22
   - ⚠️ **UI 层无断言**：布局对不对目前只能肉眼看。这是待补的关卡。

---

## 6 对齐 vital UX：真源单向流（取代 §6 未决第 3 条）

### 6.1 问题定性

"自研 UI 位置比不上 vital" 不是绑定 bug，是 **UX 真源从来没有被导出过**。
自研 UI 的 `Source/ui/PanelLayouts.h` 是**人手抄的第二份**，抄漏就掉进 MORE 兜底。手工抄写 × 786 个控制 ⇒ 必然不对齐。

### 6.2 关键事实：vital 已经存着这份真相（运行期）

| 真相 | 位置 | 证据 |
|---|---|---|
| section 名 | `SynthSection(String("OSC ") + String(index + 1))` | `D:/vital/src/interface/editor_sections/oscillator_section.cpp:283` |
| 控件名 = 参数名 | `std::make_unique<SynthSlider>("osc_" + number + "_transpose")` | 同文件 `:294` |
| 每 section 的完整参数注册表 | `slider_lookup_[slider->getName().toStdString()] = slider;` | `editor_sections/synth_section.cpp:494-496` |
| 公开访问器 | `getAllSliders()` / `getAllButtons()` / `getAllModulationButtons()` | `editor_sections/synth_section.h:318-321` |
| 真实坐标（vital 自己算出来的） | 组件树 `getChildren()` + `getBounds()` | 无需手工，遍历即可 |

### 6.3 方案：三步，单向流

1. **探针**（纯新增，约 60~80 行）——控制口新命令 `ui_layout()`，落在 `Source/ControlServer_Introspect.cpp`（**我们的文件，不进 vital 补丁**）
   - 遍历 `FullInterface` 组件树 → 每个 child：`类名 / 参数名 / 相对父级 bounds`
   - 按 `y` 再 `x` 排序 ⇒ **同时得到 vital 的阅读顺序**（这是静态读源码拿不到的值）
   - 输出 `layout.json`
   - **唯一挂点**：`PluginEditor.cpp` 里把 `full_interface_` 注册给 `ControlServer`（1 行，`#if ERRA_SYNTH_OFFICIAL_UI` 内）
2. **生成**（改 `_wire_audit.py`，134 行现成原型）—— `layout.json` → `PanelLayouts.h` 的 `GroupSpec`
3. **关卡** —— 断言"自研 UI 每个参数都在真源里 + 分组/顺序一致"，差异出报告

### 6.4 边界：什么能提取，什么不能

| 维度 | 能否机器对齐 | 说明 |
|---|---|---|
| 分组 / 顺序 / 相对位置 | ✅ 可以 | 走 §6.3 |
| 视觉形态（旋钮样式、标签背景、连线、读取值排版） | ❌ 不能 | 画在 `SynthSection::paint` + `drawLabelBackgroundForComponent` 等（`synth_section.h:237-309`）+ `LookAndFeel`。只能**复用**，重写必分叉 |
| 交互行为（拖动、hover popup、右键 MIDI learn、文本输入） | ❌ 不能 | 逻辑在 `SynthSlider` / `SynthSection` 里，同上 |

**推论**：只靠改自研 UI 的布局表，"位置"能对齐，"显示"永远对不齐。
要让"显示"也一致，只有两条路：整体走 vital 界面（`OFFICIAL_UI=ON`），或把 vital 的绘制代码搬进自研 UI（分叉，不推荐）。

### 6.5 前置条件

探针必须在 `OFFICIAL_UI=ON` 下运行 ⇒ **必须先跑通一次 vital 界面**（= 决策文档 §5 第一步"切 ON 看清"）。
且 §4.2 的补丁缺陷（`synth_section.h` 未入库）要先修，否则切 ON 重建的地基不稳。

---

## 7 未决

1. **补丁缺陷修复**（§4.2）—— 建议尽快，一条命令
2. **决策文档 §6.1 更正**（§4.3）—— 三条数字已失效，会误导后续 agent
3. **UI 验收关卡** —— `scripts/_acceptance.py` 只测引擎；布局/挂接零断言
4. **design-size 机制铺开**（§3）—— 目前只有 filter 列用；其余 section 搬到新槽位仍会变形
5. **tab 名额冲突** —— `header_section.cpp:164` 第 5 个 tab 已被给成 `SAMPLE`，AI 页没有天然 tab 位
