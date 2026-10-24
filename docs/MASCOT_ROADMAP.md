# Mascot 拓展 —— 路线图

这条线只做**内容 / 格式 / 契约**三件事。**不动状态机**：不加 beat 重音、不加音符触发、
不加停止回落、不加 hover。`idle` / `active` 两个状态是这次的前提，不是待改项。

分四段，每段都能单独验收、单独合并回 main。段与段之间有依赖，顺序不能换
（第 1 段的工具是后三段验收要用的）。

---

## 0 现状（2026-10-24 实测，不是回忆）

| 事 | 今天的样子 | 出处 |
|---|---|---|
| 格式 | `.erramascot` v1：`mascot.json` + `active/` `idle/` 纯数字 PNG | `Source/ui/MascotPack.h` |
| 画布 | 逻辑 **108 × 88**，交付 **216 × 176**（2×） | `MascotPack.h` / `Mascots/README.txt` |
| 状态 | 只有 `idle` / `active`；`active` 缺 → 退 `idle`；都没有 → 内置矢量 | `Pack::clipFor` |
| 切帧 | 全部动画引擎就是 `frameIndexFor(state, phase01)` 一行，无插值无位移 | `MascotPack.h:97` |
| 落点 | `Documents\ErraSynth\Mascots\<名字>\`，右键 → Character 切换，不用重启 | `erraSynthMascotsDir()` |
| 出厂包 | `ensureFactoryMascot()` 首次运行写 README + **一个** `Default`（把矢量角色烘焙成帧） | `PluginProcessor.cpp:2553` |
| 窗口 | `kMascotSize = 120` 写死方形；`restoredBounds` 只记 x/y，**不记尺寸** | `ErraSynthEditor.cpp:29,442` |
| 作者工具 | `validate.py` / `gen_pack.py` / `preview.py` / `syntax_check.py` 共 635 行 | `_ws/_mascot_spike/`（**gitignore 的 `_ws/`，作者拿不到**） |

两处几何是后面改尺寸的前提，先量清楚：

```
窗口 120 = 内边距 6 × 2 + 画布宽 108
窗口 120 = 内边距 6 × 2 + 画布高 88 + BPM 条 20
```

⇒ 缩放**不是**把 120 乘个系数就完事：`6` 和 `20` 也得跟着缩，否则画布要么贴不满、
要么被裁掉一条。这是 §3 的全部难度。

---

## 1 契约侧：把作者工具正式化

**为什么排第一**：后三段每一段的验收都要跑校验和预览，工具不在 git 里就等于没有。

- 把 `_ws/_mascot_spike/validate.py` 搬成 `tools/mascot/validate.py`，去掉 spike 措辞，
  改成正经 CLI（`python tools/mascot/validate.py <包目录>`，非零退出码 = 不合法）。
- 新增 `tools/mascot/preview.py`：帧序列 → 动图 + 拆帧对照图，**作者不装插件就能看见动起来**。
- `pack-release.sh` 把 `tools/mascot/` 打进发布包的 `tools\mascot\`；`Mascots/README.txt`
  的自查那一段改指那里（现在指的是 `_ws/`，用户机器上不存在）。

**验收**
1. 全新解压的发布包，对一个合法包跑 validate：退出码 0；
2. 故意把 8 张帧里的第 5 张改成不同尺寸：退出码非 0，**报错点出具体文件名**；
3. preview 产出的对照图上，8 帧顺序与 `00…07` 一致（不能出现文本排序那种 10 排在 2 前面）。

---

## 2 格式侧：sprite sheet 单文件（`docs/MASCOT_FORMAT.md` §11 第 4 条）

作者最痛的是"导出 8 个文件、命名还得对"，Aseprite 本身就能一图导出。

```json
"active": {
  "source": "sheet", "file": "active.png", "cols": 8, "rows": 1,
  "loop": { "unit": "beats", "value": 1 }
}
```

- 缺 `source` ⇒ 按今天的帧序列读（**旧包一个都不用改**，`version` 不升）。
- `MascotPack.h` 加一条读取分支：单图按 `cols × rows` 切，逐格尺寸必须等于画布 × 整数倍。
- `tools/mascot/validate.py` 同步加同一套判断（规格的可执行版本，两边必须一致）。
- 顺手把 §11 第 4 条划掉。

**验收**：同一个角色做两版（帧序列 / sheet），用 `preview.py` 逐帧比**像素完全相同**。
这条比"能加载"强得多——它证明切格没有半像素偏移。

---

## 3 格式侧：独立缩放 `mascotScale`（§11 第 1 条）

- `UiSettings` 加 `mascotScale`，档位 **1.0 / 1.25 / 1.5 / 2.0**。
- 窗口尺寸、内边距、BPM 条高度一起按系数走（见 §0 的两条式子），画布等比放大、不重排。
- `restoredBounds` 现在**只记 x/y**，要同时记尺寸；而且"记忆位置还落在已插显示器上"那条
  可用性判断得按新尺寸算（否则 2.0 档换个屏就判成不可用，窗口自己跳回角落）。
- 右键菜单加一档 `Size ▸`，与 `Character ▸` 并列。

**验收**
1. 四档各切一次，窗口肉眼变大、画布贴边不留黑边（这是 `6/20` 有没有跟着缩的判据）；
2. 切到 2.0 档 → 关掉 → 重开：尺寸和位置都记得（不是回默认角落）；
3. 1280×720 屏上 2.0 档不越界，记忆位置判定仍通过。

---

## 4 内容侧：出厂多角色

**机制已完成（实测见 §4.1），剩美术。**

- 新目录 `resources/mascots/<Name>/`（与 `resources/skins` 同级），随安装包携带。 ✅
- `ensureFactoryMascot()`：**空库时把全部出厂角色都拷进去**（原来只写一个 Default）。
  已有任一角色文件夹仍然一个都不动——"删掉就是删掉、不会自己长回来"这条规则不变。 ✅
- `pack-release.sh` 增加一项拷贝；`Mascots/README.txt` 说明出厂送哪几套。 ✅
- 内容：先用 `_ws/_mascot_spike/Mascots/Pip` 的现成素材出一套 ✅；另画一套 **啵啵** ⬜
  （长毛缅因猫、红项圈金铃铛，`long fluffy fur`，注意别画瘦、别短毛）。

### 4.1 实测（2026-10-24，构建树 `D:\osb-ws_mascot`，DPI 150%，单屏 2560×1600）

| 项 | 结果 |
|---|---|
| 首次启动（库已挪走） | 铺出 `Default`（8+8 帧，烤的）+ `Pip`（8+4）+ 临时测试包 `Probe`（8+4） |
| README 清单 | 首行写出 `Default / Pip / Probe`，与实际铺进去的一致 |
| 再启动 | 三套 mtime 不变 —— 没有重铺、没有覆盖 |
| Character 菜单 | `✓ Default` / `Pip` / `Probe`，当前角色打勾 |
| 切换当场生效 | 选 `Probe` → 画面从紫团子变绿块，`settings.json` 落盘 `mascotName=Probe`，未重启 |
| 删掉再开 | 删 `Pip` 重启，`Pip` 没回来（库里还有别的角色） |
| 没有 `mascots\` 目录 | **未单独实测**。代码路径是"只烤 `Default`"，与改动前一致 |

⚠️ 测切换**不能**用 `Pip`：它就是矢量角色烘出来的帧，跟 `Default` 长得一样，
切过去画面上一个像素都没变。本机用的是临时合成的高对比包 `Probe`
（`_ws/_probe_pack.py`，不入库）。

⚠️ 这台机器上用全局键鼠注入驱动菜单**不可靠**：`SetCursorPos(430,472)` 一秒后光标在
`(583,651)` —— 有人在用鼠标。可靠做法是先等指针连续 1.2 s 不动再注入；并且
**不要**在右键之后把光标"停到菜单外"（那一步会把 popup 直接关掉，子菜单永远等不到 hover）。

---

## 5 明确不做（本轮范围外，免得反复讨论）

| 不做 | 原因 |
|---|---|
| 新状态 / 新触发 | 这条线不碰状态机（用户 2026-10-24 定） |
| `hover` | §4 已否：那是窗口在应答鼠标，不是角色在演 |
| 包自带音效 | §11 第 5 条，属另一个话题（怎么和宿主混音） |
| BPM 条改浮层 | §11 第 3 条，独立决定，改了才能有 108×108 方图 |

---

## 6 工程约定

- 分支 `ws/mascot`，工作树 `D:\errasynth-ws\mascot`，构建树 `D:\osb-ws_mascot`
  （**不要**用 `C:\osb`，那是 main 的）。
- 每段流程：改 → `_ws/_mascot_spike/syntax_check.py` 单 TU 语法检查（只动 `MascotPack.h`
  时可以省一次全量构建）→ 构建 → 跑本段验收 → 合并 main。
- 只动 `MascotPack.h` 时，Python 校验器与 C++ 读取**必须同时改**：两边不一致时，
  `MASCOT_FORMAT.md` 是裁判，而文档错了就改文档。
