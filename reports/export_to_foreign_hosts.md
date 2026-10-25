# 为什么我们导出的 .vital / .fxp 在外面的 Vital / Serum 里打不开

> 2026-10-25 21:00。**两个格式是两类完全不同的病**，没有共同根因。
> 证据全部来自真文件对照：3553 份 Serum `.fxp`、117 份 Vital `.vital`，外加我们自己导出的样本。

## 一、结论

| 格式 | 根因 | 性质 |
|---|---|---|
| `.vital`（导出给 Vital） | 文件里 `synth_version` 被写成哨兵值 **`99999.9.9`**，真 Vital 的 `jsonToState()` 第一件事就是「版本比我新 → `return false`」 | **一行字符串**，改完立刻能开 |
| `.fxp`（导出给 Serum） | VST2 预置容器四个字段全错：**大小端反了**、`byteSize` 少 8、`chunkSize` 恒为 0、载荷晚 4 字节 | 手写容器的笔误，改完容器与 Serum 自己的文件逐字节同构 |

两者的共同点只有一个：**我们自己的导入器都读得回来**，所以内部往返测试一直是绿的，骗过了验收。

## 二、`.vital`：版本哨兵，不是格式问题

### 2.1 现象

导出文件本身是合法 JSON，顶层键与真 Vital 文件**一致**：

```
顶层键（我们导出）: author comments macro1..4 preset_name preset_style settings synth_version
顶层键（Vital 1.5.5）: 完全相同
```

### 2.2 病灶

```json
"synth_version":"99999.9.9"
```

这个串来自 `opensynth/Source/vital_compat/JuceHeader.h:41`：

```cpp
const char* const versionString = "99999.9.9";
```

**它在我们的引擎里是故意的**：`/d/vital/src/common/load_save.cpp:1067` 有一段 fork 注释写明，哨兵是为了让 Vital 自带的「预设比本构建更新 → 拒绝」检查永不触发。

问题是**真 Vital 跑的是同一段检查**（未打补丁的上游 `vital-src/src/common/load_save.cpp:1028-1032`）：

```cpp
std::string version = data["synth_version"];
int compare_feature_versions = compareFeatureVersionStrings(version, ProjectInfo::versionString);
if (compare_feature_versions > 0)
  return false;          // ← 到这里就结束了，连 settings 都没读
```

`compareFeatureVersionStrings()` 只比 **major.minor**（`upToLastOccurrenceOf(".")`）：

| | 文件 | 宿主 Vital | 比较结果 |
|---|---|---|---|
| 我们导出的文件 | `99999.9` | `1.5` | **99999 > 1 → return false** |
| 我们导出的文件 | `99999.9` | `1.0` | **99999 > 1 → return false** |

⇒ Vital 不是「报错」，是**静默拒绝加载**：文件列得出来，点了没反应/回到默认音色。

### 2.3 为什么不是别的原因（逐项排除）

| 怀疑 | 实测 |
|---|---|
| JSON 非法 | 解析正常 |
| 缺字段 | 顶层键与 1.5.5 完全一致；`settings` 我们 856 条，1.5.5 781 条、1.0.0 775 条——只多不少 |
| 非数字段结构不对 | 1.5.5 的 `settings` 里同样有 `lfos / wavetables / modulations / custom_warps / random_values / sample` 这 6 个非数字键；我们写了其中 4 个，缺 `custom_warps` / `random_values`（Vital 用默认值） |
| 参数名不认识 | 不认识的键 Vital 直接忽略，不会拒载 |

## 三、`.fxp`：容器四个字段，每个都单独致命

### 3.1 对照

同一位置同一长度的文件头：

```
真 Serum：43 63 6e 4b | 00 00 12 71 | 46 50 43 68 | 00 00 00 01 | 58 66 73 58 | 00 00 00 01 | 00 00 00 01 | name[28] | 00 00 12 35 | 78 01 ...
我们：    43 63 6e 4b | fc 02 00 00 | 46 50 43 68 | 01 00 00 00 | 58 66 73 58 | 01 00 00 00 | 01 00 00 00 | name[28] | 00 00 00 00 00 00 00 00 | 78 9c ...
                                 ↑ 小端                                                        ↑ chunkSize = 0，且载荷晚 4 字节
```

### 3.2 全量核对（3552 / 3553 完全一致）

对 `Xfer\Serum Presets\Presets` 下 **3553** 份真 `.fxp` 逐份验证：

| 约定 | 符合数 |
|---|---|
| `bytes[4..8]` **大端** == **整个文件长度** | 3552 |
| `bytes[56..60]` **大端** == **文件长度 − 60** | 3552 |
| `bytes[60]` 起是 zlib（`0x78`） | 3552 |
| 例外 | 1 份（`Real Squarepusher Hours.fxp`，本身也是坏的：`byteSize=2466512896`、`chunkSize=0`，与我们的错误形态一模一样） |

### 3.3 四条笔误

`opensynth/Source/FxpExporter.h:946-962`：

| # | 代码 | 错在哪 | 后果 |
|---|---|---|---|
| 1 | `swapIfBigEndian(total - 8)` | `swapIfBigEndian` **只在宿主是大端时**才交换；x86 上等于什么都不做 ⇒ 写出小端 | Serum 把 `byteSize` 读成 **4,227,989,504** |
| 2 | `swapIfBigEndian(1)` ×3 | 同上 | version / fxVersion / numParams 全是小端 |
| 3 | `headerSize = 0x40` | 真实头是 **60**（0x3C）：4+4+4+4+4+4+4+28+**4(chunkSize)** | 多出 4 字节填充 |
| 4 | 从未写 `chunkSize` | 那 4 字节留在 `0x38` 且恒为 0 | Serum 认为 chunk 长度是 **0** |

正确写法是 `swapIfLittleEndian`，`byteSize` 取 `total`（不是 `total-8`），`chunkSize` 取 `zipped.getDataSize()` 写在 `0x38`，载荷从 `0x3C` 开始。

> 附带确认：容器里的 zlib 流本身没问题（`windowBits 15` → `0x78 9c`，Serum 自己写 `0x78 01`，都是合法 zlib，压缩级别不同而已）。真正挡住 Serum 的是头，不是压缩。

## 四、修复

| 文件 | 改动 |
|---|---|
| `Source/FxpExporter.h` | 容器按上表重写（4 处） |
| `Source/PluginProcessor.cpp` | 新增 `stampVitalVersionForForeignHosts()`：`.vital` 写完把 `synth_version` 改成 `1.0.6` 再落盘。`.errasynth` 保持不变 |

**为什么是 1.0.6**（这数字是选的，不是抄的）：

1. 它是本引擎 fork 的上游版本（`vital-src/plugin/JuceLibraryCode/JuceHeader.h:54`）；
2. 特性比较只看 major.minor ⇒ `1.0` 对 1.0.6 是相等、对 1.5.5 是更旧，**两头都能过**；
3. `LoadSave::updateFromOldVersion()` 里所有迁移条件最高只到 **0.9.0**（`grep` 全部阈值确认），所以 1.0.6 这个戳在任何能打开它的 Vital 里都**不触发迁移**，我们的 settings 按原样被读。

## 五、修复后的实测（2026-10-25 21:10）

`ws/preset` 构建（`D:\osb-ws_preset`，20:47 三个目标 exit=0），从新 Standalone 重新导出：

| 检查 | 改前 | 改后 |
|---|---|---|
| `tools/verify_export_containers.py out.vital out.fxp` | 2 个文件 2 个失败 | **2 个文件 0 个失败** |
| `.fxp` `byteSize`（BE） | 4227989504 | **768 = 文件长度** |
| `.fxp` `chunkSize`（BE @0x38） | 0 | **708 = 文件长度−60** |
| `.fxp` 载荷起点 | 0x40（晚 4 字节） | **0x3C** |
| `.fxp` 头部形态 | 与 Serum 不同构 | `CcnK 00000300 FPCh 00000001 XfsX 00000001 00000001 name[28] 000002c4 789c` —— **与真 Serum 逐字段同构** |
| `.vital` `synth_version` | `99999.9.9` | **`1.0.6`** |
| 我们自己的导入器读回 | ok | **ok**（`.fxp` imported=True；`.vital` imported=True） |
| `scripts/_acceptance.py` | — | **PASS 4/4**（检2 项数=22 DIFF=0） |

### 顺带修掉的一个探针

`scripts/_fxp_save_test.py:131` 原来断言 `blob[0x40] == 0x78`——**它测的就是那个 bug 本身**，所以我们的容器错了整整一段时间，验收一直是绿的。现在改成按真实约定查四个字段（header / byteSize / chunkSize / zlib@0x3C）。这不是「为了让测试通过而改测试」：3552 份 Serum 自己的文件是判据。

## 六、还没验证的（必须真机）

| 项 | 状态 |
|---|---|
| **Serum 是否接受 chunk 内容** | **未验证，这是唯一剩下的未知数。** 头现在对了，只代表 Serum 会去解压；chunk 内部布局与真 Serum 同构是**推断**（对照 0x3460 / 0x4AE0 / 0x4C48 / 0x84D8 偏移），要真机导入一次才作数 |
| **Vital 是否原样出声** | **未验证**。它现在不会再拒载（版本检查过），但音色像不像是另一回事 |
| `custom_warps` / `random_values` 缺失的影响 | 未验证，预期「用默认值」，不影响打开 |

## 七、复现

| 脚本/命令 | 作用 |
|---|---|
| `python tools/verify_export_containers.py <file>...` | 一条命令判「外面能不能开」，真文件应当 ok、坏文件应当 FAIL |
| `xxd -l 64 <file>.fxp` | 一眼看清大小端（`00000300` vs `00030000`） |
| `grep -o '"synth_version":"[^"]*"' <file>.vital` | 一眼看出是不是哨兵值 |

