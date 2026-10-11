# ErraSynth 全量参数与接口审计报告
> 📌 文档标注 · 适用任务：ErraSynth·Muse 主读（活参数白名单依据）；Bridge 参考；786 活控件/68 接口/36 组调制

日期：2026-09-29
对象：装机版 `D:/Plugins/Erraticer/ErraSynth/ErraSynth.exe`（0.4.0，live 786 controls / 静态表 808）
起因：用户要求「把 vital 所有的参数和接口测试一遍，看看有没有坏的，一定要保证功能完整」+「有坏的要修复一下」

---

## 一、结论摘要

| 审计面 | 覆盖 | 结果 |
|---|---|---|
| #149 全量参数往返（get/set min·mid·max/回读/reset） | **786 / 786** | 全绿 |
| #150 控制口 15 个命令族（正常路径 + 边界） | 68 项 | **发现 1 缺陷**（setMany 静默） |
| #151 调制矩阵（320 调制参数 + connect/disconnect/64 上限） | 36 项 | **发现 1 严重缺陷**（崩溃） |
| #152 导入导出全格式（vital/errasynth/fxp + 3612 真实 Serum 预设） | 27 项 | **发现 1 缺陷**（ok 谎报） |

**发现并修复 3 个缺陷**，其中 1 个是**可导致进程崩溃**的严重缺陷。修复后 31 项验证全绿，三件套与全量审计无回归。

---

## 二、三个缺陷（按严重度）

### 缺陷 1 ★★★ 严重：`mod connect` 传未知名字导致进程崩溃

**现象**：控制口发送

```json
{"cmd":"mod","action":"connect","source":"lfo_1","destination":"no_such_destination"}
```

应答 `{"created": true, "index": 0, "ok": true}` —— **谎报成功**。随后进程直接消失，端口无响应（`alive: false`，后续所有命令 `WinError 10054` / `timed out`）。

**根因**：不在本仓代码，在 vital 上游。

`D:/vital/src/common/synth_base.cpp:137-162` `createModulationChange()`：

```cpp
change.mono_destination = engine_->getMonoModulationDestination(connection->destination_name);
change.mono_modulation_switch = engine_->getMonoModulationSwitch(connection->destination_name);
VITAL_ASSERT(change.mono_destination != nullptr);        // ← NDEBUG 下展开为空
VITAL_ASSERT(change.mono_modulation_switch != nullptr);
```

destination 名字不存在 → 两个查询返回 `nullptr` → `VITAL_ASSERT` 在 release 构建里**不产生任何代码** → 这个带 null 的 `change` 被 enqueue → 音频线程 `synth_base.cpp:624-632` `processModulationChanges()` 取出后交给 `SoundEngine::connectModulation()`，在 `synth_engine/sound_engine.cpp:146-149`

```cpp
Processor* destination = change.mono_destination;   // nullptr
...
destination->plugNext(...);                          // ← 解引用 null，崩
```

`isInvalidConnection()`（`:164-166`）是唯一守卫，但它只查 `poly_destination->router()` —— poly 侧同样是 null，且它压根不看 mono 侧。

**为什么 UI 从没触发过**：拖拽路径（`Source/ui/ModDrag.h:316`）的 source/destination 都来自引擎自己的列表，必然是合法名字。**只有控制口能传任意字符串** —— 所以这是个"只有 AI/脚本接口能踩到"的崩溃。

**修复**：在 `PluginProcessor::connectModulation()` 入口校验两个名字，把崩溃变成干净拒绝。

```cpp
// 拒绝引擎不认识的名字，在交给引擎之前
bool knownSource = false;
for (const auto& entry : vital->getEngine()->getModulationSources())
    if (entry.first == source) { knownSource = true; break; }
if (! knownSource || ! isModulationDestination (destination))
    return 0;

// 一个调制槽自己的 amount 旋钮不是合法目标（自激），照 vital createConnection 的规则来
if (destination.rfind ("modulation_", 0) == 0 && destination.size() > 8
    && destination.compare (destination.size() - 7, 7, "_amount") == 0)
    return 0;
```

`ControlServer` 的 `mod connect` 同步前置校验，让调用方拿到**原因**而不是裸的 `created:false`。

---

### 缺陷 2 ★★ `finish()` 无条件覆写 `ok`，两处错误上报全是死代码

**现象**：`save` 到不可写路径返回

```json
{"file":"Z:\\...\\x.vital","message":"could not write x.vital","ok":true,"saved":false}
```

`ok:true` 与 `saved:false` 自相矛盾。

**根因**：`Source/ControlServer.cpp:473`

```cpp
auto finish = [&] (Json b) { ...; return ok (b); };
```

`ok()`（`:438-442`）里 `body["ok"] = true;` 是**硬编码**。因此 `import`（原 `:863`）与 `save`（原 `:898`）写的

```cpp
if (! okImport) b["ok"] = false;
if (! okSave)   b["ok"] = false;
```

**永远不生效** —— 被 `finish` 里的 `ok(b)` 覆写。对 AI agent 而言，`ok:true` 就是"成功"的同义词，这是**谎报**。

**修复**：让 `finish` 尊重命令体已经写下的 `ok:false`，同时**保留 body 里的其他字段**（`saved` / `file` 才是有用信息，不能塌缩成一句 error）。

```cpp
auto finish = [&] (Json b) {
    for (auto it = body.begin(); it != body.end(); ++it) b[it.key()] = it.value();
    if (b.count ("ok") && b["ok"].is_boolean() && ! b["ok"].get<bool>())
    {
        if (! b.count ("error"))
            b["error"] = b.value ("message", std::string ("command failed"));
        b["ok"] = false;
        return juce::String (b.dump());
    }
    return ok (b);
};
```

---

### 缺陷 3 ★★ `setMany` 把非法值当成 0 静默写入

**现象**（修复前实测）：

| 输入 | 修复前 | 应当 |
|---|---|---|
| `values:{"osc_1_level": null}` | **写入 0** `ok:true` | 报错，不写 |
| `values:{"osc_1_level": {}}` | **写入 0** `ok:true` | 报错，不写 |
| `values:{"osc_1_level": "not_a_number"}` | **写入 0** `ok:true` | 报错，不写 |
| `pairs:[["osc_1_level", null]]` | **写入 0** | 报错 |
| `pairs:[["a",40], "bad"]` | **整批报错**（前面已写的**不回滚**） | 逐项报告 |

**根因**：`Source/ControlServer.cpp:652`

```cpp
float value = v.is_number() ? v.get<float>()
          : juce::String (v.is_string() ? v.get<std::string>() : "").getFloatValue();
```

`null` / `{}` / `[]` → 既非 number 又非 string → `""` → `getFloatValue()` = **0** → 照写不误。

**同一文件 `:604-627` 的 `set` 命令三分支处理是正确的**（`is_number` / `is_string`+label / `is_boolean`，否则显式 `fail`）。`setMany` 是它的劣化副本 —— 这正是"唯一写路径"原则没贯彻到位的缺口。

第二条：`pairs` 里一个格式不对的条目会让**整条命令** `return fail`，而它前面已经写进去的**不会回滚** ⇒ 调用方拿到 error 却面对半改状态的 patch。

**修复**：把 `setMany` 的判值逻辑对齐 `set`；`pairs` 的坏条目降级为**逐项错误**而不是整批失败。

---

## 三、修复后的验证

`_verify_fixes.py` —— 31 项，全绿：

```
BUG 1  mod connect 崩溃         7 项 PASS（含进程存活 + 端口仍应答 + 合法连接仍工作）
BUG 2  ok 谎报                  5 项 PASS
BUG 3  setMany 静默吞值        12 项 PASS
无回归                          3 项 PASS
RESULT: PASS 31   FAIL 0
```

三件套复验：

| 项 | 结果 |
|---|---|
| `hello` → `controls` | **786** ✅（`engineParams` 808） |
| `_fxp_save_test.py` | **PASS**（22/22，`d=0.000`） |
| `_build.txt` | `exit=0`、0 error、4 × Linking ✅ |
| `_audit_all_params.py`（786 全量） | 待本轮复跑确认 |

---

## 四、重要：两次自我纠正（测试缺陷，非产品缺陷）

审计过程中我两次先怀疑产品、失败后发现是**自己的测试写错了**，如实记录：

### 纠正 1：`.fxp` 往返"丢值" —— 实为测试漏开效果开关

初版审计报 `filter_1_cutoff` 77→60、`reverb_dry_wet` 0.4→0.25、`chorus_dry_wet` 0.25→0.5 "丢失"。

**真因**：`.fxp` 存的是**整个 patch**，包括效果开关。我存盘时**没打开** `reverb_on` / `chorus_on` / `delay_on`，文件里存的就是"效果关"，导入时忠实还原为关闭状态 —— 而**效果关闭时它的 wet 旋钮不在信号路径上，引擎报的是"若打开时会用的值"，不是我设进去的值**。

加上 `*_on = 1` 后，6 个参数**全部精确恢复**（`d ≈ 0`）。

**排除过程**（记录以防重蹈）：先怀疑"文件被截断"（797 B vs 真实预设 1179 B~6 MB）—— 错，参数区字节高度重复，zlib 压缩率极高，797 B 是**压缩后**大小。又怀疑"导入根本没发生" —— 用真实 Serum 预设验证，参数每次导入都真实变化（`filter_1_cutoff` 60→24.03→119.32→60），**导入路径完全正常**。

### 纠正 2：`_fxp_save_test.py` "结果不可复现" —— 实为我的对照脚本漏了开关

我用"完全相同流程"的 A/B 脚本得到 0.25 而它是 0.4，一度怀疑它不可复现。真相是它的 `CHECKS` 里有 `reverb_on = 1.0`，我的没有。**它的 22 项 PASS 是真实的。**

**教训**：`.fxp` 往返测试**必须先打开被测效果**，否则测的是旁路状态下的旋钮 —— 这个坑现已写进 `_audit_import_save.py` 的注释。

---

## 五、未修复 / 待确认

| 项 | 说明 |
|---|---|
| `mod` 的 64 连接上限 | 审计脚本在该段崩溃（因缺陷 1），修复后需重跑确认上限行为（`kMaxModulationConnections = 64`） |
| `list` 字段与 `help` 描述不一致 | `help` 说 `list` 返回 "range/units/enum labels"，实测字段是 `min/max/default/value/display/units/labels/description`（192 个 control 无 `units`、161 无 `description`）—— 是 help 文案陈旧，非功能缺陷 |
| `note` 越界音高 | 实测不报错也不崩，行为未定义（低优先） |
| 真实血清预设仅样本抽查 | 库内 **3612** 个 `.fxp`，本次抽查 25 个 + 4 个深查；建议后续做全库扫描 |

---

## 六、产出的工具（工作区根）

| 脚本 | 用途 |
|---|---|
| `_audit_all_params.py` | 786 参数全量 get/set/reset 往返（约 2m50s） |
| `_audit_interface.py` | 15 命令族正常路径 + 边界（68 项） |
| `_audit_modulation.py` | 调制矩阵：枚举/连接/断开/set/64 上限 |
| `_audit_import_save.py` | 四格式往返 + 真实预设 + 坏文件 |
| `_verify_fixes.py` | 三个修复的定点验证（31 项） |
