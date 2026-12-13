# 开源前准备与检查 —— 交接文档

这份文件是给「专门做开源前准备与检查」的任务读的交接文档。主角是**仓库能不能安全公开、公开后能不能被别人构建起来**——不是某个功能怎么改。

事实来源的优先级：**当前 HEAD 的实际状态 > 脚本里的期望值 > 历史审计报告**（后者已归档到不入库的 `_notes/guides/`，公开仓库与本 clone 里都读不到，仅为溯源留底）。那些 2026-10-04 的报告里若干"确定违规"项**后来已经修好**——照着它动手会做重复劳动。本文只讲当前还成立的事实；已经完成的写在 §8，别再做一遍。

---

## 0. 三十秒版本

| 问题 | 答案 |
|---|---|
| 仓库现在公开了吗？ | **没有**。origin/main 与本地都是 `a65c207`，仓库仍 private。检查更新走 raw 会 404、界面安静显示"检查失败"——这是设计行为，不是故障（`docs/UPDATES.md:46`）。 |
| 公开前最该盯的几件事？ | ① 本机绝对路径仍在 tracked 文档里（§2.4）；② ~~版本口径冲突~~ 已修：README:40 已改为 874（§8.2）；③ 历史大对象仍可从 git 取回（§3.3）；④ wasmtime / VST2 / vital 三类外部依赖的获取说明是否完整（§2.1–2.3）。 |
| 改哪里？ | 看 §2 的"改哪里总表"；每个入口给到文件和行号。 |
| 什么不能动？ | `.gitignore` 里排除 VST2 头 / wasmtime 二进制 / onnx 模型的规则（§3.2）；README 的许可证段（§2.5）；对外口径 852/874（§3.4）。 |
| 怎么证明没坏？ | §4：干净检出 configure + 构建戳 + 852/874 验收 + 双探针。每条命令都带期望值。 |

一句话原则：**"构建成功"不等于"别人能构建"，更不等于"公开无风险"**。三件事分别验。

---

## 1. 地图（现状）

### 1.1 仓库与分支
- 分支基线会随提交推进，以 `git rev-parse --short HEAD` 实测为准（本文初版基线 `a65c207`，2026-12-06 开源准备任务在 `ws/startup-card` 上续作）；改文档前先按约定对齐（`git rev-list --count HEAD..main` / `main..HEAD` 都为 0 才动手）。
- 作者邮箱全是 `122137391+Erraticer@users.noreply.github.com`——**没有真实邮箱暴露**，这是刻意维持的状态（`git log --format='%ae'` 可复核）。
- `LICENSE`（GPLv3 全文，35,149 B）与 `NOTICE.md` 都在仓库根。

### 1.2 依赖分层（哪些在仓库、哪些 externally 获取）

| 依赖 | 在仓库的部分 | 需要外部获取的部分 | 说明位置 |
|---|---|---|---|
| JUCE 8 | 无（不在仓库，也不是 submodule——没有 `.gitmodules`） | 整个 JUCE，`JUCE_PATH` 默认 `../JUCE` | `CMakeLists.txt:6`、`CMakeLists.txt:28` |
| vital 引擎 | 无（只有 `patches/vital-errasynth.patch`） | `../vital-src` 快照 → `scripts/setup-vital.sh` 打 patch 生成 `D:/vital` | `README.md:74`、`README.md:79` |
| wasmtime 49.0.1 | `include/`（约 952 KB）+ LICENSE | `lib/wasmtime.lib`（约 84 MB，`*.lib` 被 gitignore） | `third_party/wasmtime/README.md:8`、`CMakeLists.txt:1057` |
| VST2 SDK 头 | 无（`pluginterfaces/` 被 gitignore） | 三个头 `aeffect.h` / `aeffectx.h` / `vstfxstore.h` | `third_party/vst2sdk/README.md:1`、`CMakeLists.txt:53` |
| onnxruntime | include + **`lib/onnxruntime.dll`（约 19 MB，tracked）** | 无 | `third_party/onnxruntime/` |
| crepe 人声模型 | 无（`resources/models/*.onnx` 被 gitignore，目录只剩 README） | 需要时另行放置 | `.gitignore:199` |

### 1.3 关键文件清单（带行数，引用不越界）

| 文件 | 行数 | 角色 |
|---|---|---|
| `README.md` | 128 | 开源说明门面：许可证段、Building、VST2 段落 |
| `CMakeLists.txt` | >1300 | VST2 自动门控（36–62、1231–1239）、wasmtime（1057–1091）、构建戳（381–412）、版本（4） |
| `pack-release.sh` | >628 | 发布包组装；许可证随包（361–384） |
| `scripts/_acceptance.py` | >178 | 852/874 权威期望值（110–111） |
| `third_party/wasmtime/README.md` | >42 | wasmtime 获取与 `lib/`/`min/` 陷阱 |
| `third_party/vst2sdk/README.md` | >43 | VST2 头来源、校验和、许可警告 |
| `docs/UPDATES.md` | >85 | `latest.json` / `facts.txt` / 检查更新环境变量与验收 |
| `docs/FORMAT-INTEROP.md` | >62 | Serum 格式互通的合规声明（来源、未用代码、商标） |
| `docs/PRODUCT_BRIEF.md` | >327 | 对外口径真值（42–53、321–327） |
| `docs/product_facts.json` | >206 | 机器可读事实卡（54–55 控制数） |

---

## 2. 改哪里（总表）

| 要做的事 | 改哪个文件 | 成本档 | 层 |
|---|---|---|---|
| 补公开构建说明 | `README.md:47`（Building）、`README.md:85`（VST2 段） | 低 | 文档 |
| ~~修对外数字冲突~~ ✅已做 | `README.md:40`（已改为 874 host parameters，2026-12-06） | 低 | 文档 |
| 清理文档里的本机路径 | tracked 文档（§2.4 列出），逐个把绝对路径改成占位符或相对路径 | 中 | 文档 |
| 改 VST2 构建门控 | `CMakeLists.txt:36-62`（合成器）、`CMakeLists.txt:1231-1239`（FX，**两处要同步**） | 中 | 构建 |
| 补 wasmtime 获取脚本 | 新增 `scripts/fetch-deps.ps1` + SHA256 校验；参考 `third_party/wasmtime/README.md:26` 的 URL | 中 | 构建/脚本 |
| 更新检查配置 | `latest.json:2`（版本）、`docs/UPDATES.md:26`（raw 地址） | 低 | 运维 |
| 加 CI 干净 clone 构建 | 新增 `.github/workflows/*.yml`（当前**没有**任何 CI 配置） | 高 | 基础设施 |
| 改发布包许可证随附 | `pack-release.sh:361-384`（已经完整，别重复做） | — | 发布 |

### 2.1 wasmtime：公开后别人能不能拿到
- 头文件在仓库（`*.lib` 被 `.gitignore:9` 排除），`lib/wasmtime.lib` 必须用户自己下。
- 取 **49.0.1 的 `x86_64-windows-c-api.zip`**，URL 与步骤在 `third_party/wasmtime/README.md:26-30`。
- 陷阱：**取 `lib/` 不要取 `min/`**。两者头文件几乎相同但 `min/` 关掉了 `WASMTIME_FEATURE_CRANELIFT` / `WINCH`，`wasmtime_module_new` 会被编译掉，用户模块彻底加载不了（`third_party/wasmtime/README.md:38-42`）。这是编译期错误，不会静默。
- `CMakeLists.txt:1083` 找不到 lib 会 FATAL ERROR 并提示 README——这条错误信息是公开的"指路牌"，别删。

### 2.2 VST2：自动门控已经做对了，别再改成硬开关
- `CMakeLists.txt:36` 默认格式 `VST3 AU Standalone`；`CMakeLists.txt:37` `ERRA_VST2_ENABLED OFF`。
- `CMakeLists.txt:53-62` 在 Windows 下检查 `aeffect.h` 与 `aeffectx.h` 是否都在：`third_party/vst2sdk/pluginterfaces/vst2.x/`——都在就 `list(APPEND ... VST)` 并置 ON，否则打印降级消息走 VST3+Standalone。
- FX 目标在 `CMakeLists.txt:1238` 复用同一个 `ERRA_VST2_ENABLED`，**两处必须同步**。
- 公开仓库不能带这些头（Steinberg 条款禁止再分发，`third_party/vst2sdk/README.md:43`），所以干净 clone 天然走降级路径。这是设计目标，不是缺陷。

### 2.3 vital：构建硬依赖但在仓库外
- `README.md:74-79` 说清了：`setup-vital.sh` 从 `../vital-src` 快照 + `patches/vital-errasynth.patch` 造出 `D:/vital`。
- `VITAL_SRC` 可 `-DVITAL_SRC=<path>` 或环境变量覆盖（`README.md:81`）。
- 合规含义：GPLv3 §6 要求二进制分发者提供对应源码。当前 vital 源码不在仓库——2026-10-04 的合规审计（原文已归档到不入库的 `_notes/guides/`）把这个列为"对应源码不完整"。**这是需要人拍板的战略项**，不是一个小补丁；要么提供源码归档、要么提供书面提供承诺（§6 有成熟做法，见 `pack-release.sh:361` 附近的 licence 流程）。

### 2.4 本机绝对路径：已归档最密集的一批，残留的是运行期真值
**已处理（2026-12-06）**：`guides/` 下 19 个历史工作文档、根目录 8 个 `WS_E_*` 工作单已整体挪进被 gitignore 的 `_notes/`（`.gitignore:142` 已排除），不再入库。这批是本机路径最密集的部分（合计 200+ 处命中），含 2026-10-04 的两份审计报告。

**仍留在 tracked 文件里的**（不要盲目替换，多数是运行期真值）——2026-12-12 实测：`docs/` 下 10 个文件、共 36 行命中 `D:/vital`/`C:/osb`/`D:/errasynth`：
- `docs/AGENT_PITFALLS.md:617`、`docs/AI_AGENT_KNOWLEDGE.md:6`、`docs/AI_GUIDANCE_DESIGN.md:590` 等 agent 方法论文档——互相引用、新任务要读，故保留（`FX_PLUGIN_PLAN` 与 `G1_PHAS_VORTEX` 已于 2026-12-13 挪进 `_notes/docs/`：它们讲的是没发版的东西，不算对外文档）；
- `README.md:81` 的 `D:/vital` 是刻意的短路径（MAX_PATH 规避），改了破坏构建；
- `tools/` 117 处、`scripts/` 66 处多是探针里的 exe/构建树路径，改了破坏验收；
- `docs/PRODUCT_BRIEF.md:242` 的 `C:\Program Files\ErraSynth` 是真实安装路径，是产品事实。

**这些不泄露密钥，但暴露本机目录结构/用户名/工作流**。要进一步处理时只挑"暴露本机用户名的历史归档引用"，别碰上面这些运行期真值。
注意：`_notes/` 不入库意味着新任务**在 clone 里读不到**，只有本机能读——所以本文（§8）保留一份"已做事项"的摘要，避免知识丢失。

### 2.5 许可证与商标声明：已经齐了，别重复造
- `README.md:7-34`：GPLv3 主体 + JUCE 8 AGPLv3 §13 说明 + 两个不归本项目的第三方目录表。
- `pack-release.sh:376-384`：发布包随附 GPLv3.txt / NOTICE.md / JUCE-AGPLv3.md / OFL-1.1.txt / Apache-2.0.txt / MiSans-LICENSE.txt / wasmtime / zstd ×2。**历史审计里"发布包零许可证文本"和"字体许可缺失"两项已修好**（字体许可文件在 `resources/fonts/`：`Apache-2.0.txt`、`OFL.txt`、`MiSans-LICENSE.txt`）。
- `docs/FORMAT-INTEROP.md:8-62`：Serum 格式互通的合规声明——读什么、两个容器未加密、未用 Xfer 代码、参数表出自 serum2vital(GPLv3)（`docs/FORMAT-INTEROP.md:52`）、商标免责（`docs/FORMAT-INTEROP.md:56`）、权利人反对时的摘除说明（`docs/FORMAT-INTEROP.md:62`）。这是开源前主动写的挡箭牌，动 Serum 相关措辞前先读它。

---

## 3. 硬上限（撞了要换什么）

| 约束 | 撞了的表现 | 换什么（不是改哪个数字） |
|---|---|---|
| **VST2 头不可入库** | README 构建说明承诺三格式，干净 clone 只有两格式 | 换"自动检测 + 降级说明"（已实现于 `CMakeLists.txt:53-62`），不要改 gitignore 放行头 |
| **wasmtime 二进制不可入库** | 干净 clone 无 `lib/wasmtime.lib`，configure FATAL | 换"获取脚本 + SHA256 + README 指路"，不要提交 84 MB 的 `.lib` |
| **历史大对象仍可达** | 仓库虽小（HEAD 树最大是 19 MB 的 onnxruntime.dll），但 `git rev-list --objects --all` 能翻出 89 MB 的 `crepe_model.onnx` | 公开镜像走**源快照**（`errasynth-public`，`3a93ef3`，无历史）即规避；私有仓抹除需 rewrite 历史（filter-repo），**高风险、需 erra 拍板** |
| **对外口径 852/874** | README 写 772，与 `scripts/_acceptance.py:110-111` 真值冲突 | 以脚本为准改 README（`README.md:40`），不要反过来把文档口径降到 772 |
| **两处 VST2 门控同步** | 改了合成器没改 FX，FX 目标在缺头树上 configure 失败 | 两处一起改、两棵树都验（§4.2） |

---

## 4. 验收（每条命令 + 期望值 + 为什么）

### 4.1 对外数字一致性
```bash
grep -n "852\|874\|772" docs/PRODUCT_BRIEF.md docs/product_facts.json site/facts.json README.md
```
期望：`docs/PRODUCT_BRIEF.md:42-43` 为 852/874；`docs/product_facts.json:54-55` 与 `site/facts.json:23-24` 同为 852/874；`README.md:40` 已改为 874（2026-12-06 修，§8.2）。为什么：三个对外面口径不一致时，外部机器人/网站/文档会给出不同数字，是信任事故。

### 4.2 干净 clone 能 configure（最重要的一关）
```bash
# 关键：临时构建目录路径不能含 '\U' 序列（如 C:\Users\...），
# CMake 的 GLOB 校验会把它当非法转义，报 Invalid character escape '\U'。
# 用短路径，例如 D:/bld/...；并通过 build-line.ps1 进入 MSVC 环境。
powershell -ExecutionPolicy Bypass -File scripts/build-line.ps1 \
  -BuildTree D:/bld/cfg_clean -Configure -Target ErraSynth_Standalone \
  -Log <自起名>
```
期望（**无 VST2 头、有 wasmtime.lib** 的干净树）：configure exit=0、无 `CMake Error`；`build.ninja` 里有 `ErraSynth_Standalone` 和 `ErraSynth_VST3`、**没有** `ErraSynth_VST:` 目标；日志出现 `VST2 SDK headers not present` 的降级消息。
为什么：这是"别人 clone 后能不能跑起来"的唯一硬证据。历史实测：补上 wasmtime 后 Standalone 约 1 分 16 秒通过、VST3 通过；VST2 因缺头 C1083（`aeffect.h`）——现在由 4.2 的门控消掉。

### 4.3 构建戳与 error 判据（本机 main 全量重建）
```bash
grep -n "ERRA_GIT_COMMIT\|ERRA_GIT_DIRTY" <build>/generated/erra_build_stamp.h
grep -c "error C" <log>; grep -c "error LNK" <log>; grep -c "LNK4006" <log>
```
期望：戳里的 commit == `git rev-parse --short HEAD`、DIRTY 0、`error C` 与 `error LNK` 都为 0。**46 条 `LNK4006` 是 vital 老噪音，不是失败**。为什么：构建戳只在 `-Configure` 时写（`CMakeLists.txt:381`、`CMakeLists.txt:407`）；只看 exit=0 会被静默失败骗过（打包脚本旧日志被占用也会静默继续）。

### 4.4 功能完整性（852/874）
```bash
python scripts/_acceptance.py
```
期望：`hello.controls == 852` 且 `hello.engineParams == 874`（`scripts/_acceptance.py:110-111`、`scripts/_acceptance.py:176-178`）。为什么：**构建成功 ≠ 功能完整**（`scripts/_acceptance.py:41`），任一不符立刻停下。

两点必须知道，否则会读到假结论：
- `version=` 字段在 2026-12-12 之前是硬编码的（见 §8.2），别拿它判断装机版新旧——读二进制里的 `ERRA_BUILD_STAMP` 或 `C:/osb/generated/erra_build_stamp.h`。
- 检3 读 `<repo>/_build.txt`。**在非构建 worktree 里跑验收会读到那棵树自己的旧日志**：`ui-deai` 的 `_build.txt` 停在 2026-12-06 的一次 `C:\osb` configure 冲突（`CMake Error: ... does not match the source ... used to generate cache`），于是检3 恒 FAIL 而二进制本身没问题。要么在构建它的那个 worktree 里跑验收，要么 `ERRA_BUILD_LOG=<新日志>`。

### 4.5 敏感信息与大对象
```bash
git log --format='%ae' | sort -u                      # 期望：只有 noreply.github.com
git rev-list --objects --all | git cat-file --batch-check='%(objecttype) %(objectname) %(objectsize) %(rest)' \
  | awk '$1=="blob" && $3>20000000 {print $3, $4}' | sort -rn
```
期望：作者邮箱只有 noreply；大对象清单里能看到历史的 `resources/models/crepe_model.onnx`（89 MB，HEAD 已移除但历史可达，§3.3）。为什么：这是"公开后别人能翻出什么"的直接清单。

### 4.6 更新检查与探针
```bash
# 五场景启动卡片（UP TO DATE / newer / failed / off / SETTINGS 头）
python tools/errasynth_startup_probe.py --out <临时目录>
# SETTINGS 按钮四态 + 6 秒回退
python tools/errasynth_update_probe.py --out <临时目录>
```
期望：两个探针全 `ok`。细节、环境变量与像素判据见 `docs/UPDATES.md:65-85`。为什么：仓库仍 private 时 raw 与 API 都会 404，卡片安静显示"检查失败"——**这是设计行为**，探针用本地文件覆盖绕开网络来验状态机。

---

## 5. 术语表（与代码/注释用词一致）

| 词 | 含义 |
|---|---|
| fresh clone / 干净检出 | 没有 `../JUCE`、`D:/vital`、`wasmtime.lib`、VST2 头的全新 clone |
| gate / 门控 | `CMakeLists.txt` 里按条件决定某个格式是否编入的逻辑 |
| stamp / 构建戳 | `generated/erra_build_stamp.h`，configure 时写入 commit 与 dirty |
| 降级路径 | 缺头时从三格式退到 VST3 + Standalone，不报错 |
| 口径 | 对外声明的数字，真值在 `scripts/_acceptance.py` 与 `docs/PRODUCT_BRIEF.md` |
| 对应源码 | GPLv3 §6 要求二进制分发者提供的源码 |
| 外挂 | 不编进 exe、放在用户目录的文件（`facts.txt`、`latest.json`） |

---

## 6. ADR（看起来能改其实不能改）

1. **把 VST2 头提交进仓库让 clone 直接三格式** — 不。Steinberg 条款禁止再分发（`third_party/vst2sdk/README.md:43`），GPLv3 仓库不能带。保持 gitignore + 自动降级。
2. **把 wasmtime.lib 提交进仓库省得用户下载** — 不。84 MB 二进制，且 `.gitignore:9` 刻意排除所有 `*.lib`。用获取脚本 + 校验。
3. **把 README 的 772 改成 852 时顺手把脚本期望值也改了** — 绝不。真值在 `scripts/_acceptance.py:110-111`，改脚本等于掩盖功能回归。
4. **公开前 rewrite 历史抹掉 89 MB 模型** — 需 erra 拍板。会改写所有 commit hash，与已推送的 `cfa38e1..a65c207` 全部脱节；收益（仓库体积）与代价（历史一致性）要权衡。
5. **把 JUCE 改成 submodule 并 pin `3565623`** — 暂不做。会动共享构建树 `C:/osb` 的 configure 与四落点装机流程；当前 `CMakeLists.txt:6` 的 `JUCE_PATH` 机制已能工作。要做需单独排期。
6. **SETTINGS 里的检查更新改成自动后台定期检查** — 现设计是手动 + 启动卡片各一次，只报告不下载不安装（`docs/UPDATES.md:7`）。改成后台会引入 privacy 与限额问题（API 匿名 60 次/小时，`docs/UPDATES.md:46`）。

---

## 7. 地雷表

| 现象 | 后果 | 防法 |
|---|---|---|
| 临时目录含 `\U`（如用户 Temp） | CMake GLOB 报 `Invalid character escape '\U'`，configure 直接失败 | 用短路径如 `D:/bld`；见 §4.2 |
| 只 touch 单个 `.cpp` 增量构建 | inline 头代码链到旧版，产物字节数不变、只有戳变了 | 改 vital 头后 `find /d/vital/src -name '*.h' -exec touch {} +`；全量重建走 `-Configure` |
| `D:/vital` 与 `D:\vital` 斜杠不一致 | depfile 依赖失效，改了头不重编 | 统一用 `D:/vital`；必要时强制 touch |
| `pack-release.sh` 日志被占用 | 静默失败却继续打包 | 用自起 `-Log` 名；判据看戳 + error 数，不看 exit |
| 文档里的本机路径被当成"无害" | 公开后暴露本机目录结构/username | 构建树一律写 `D:/bld`（占位，不是任何一台机器的真路径）；清单见 §2.4 |
| 合成鼠标点 JUCE Button | 点击丢失，验不了四态 | 用 `ERRA_SYNTH_UPDATE_PROBE=1` 直接触发 lambda（`docs/UPDATES.md:73`） |
| 把 private 时的 404 当 bug 修 | 会误改成"总是显示成功" | 记住 §0：private 下失败是设计行为，公开后再测真实网络 |

---

## 8. 已知未决 / 已做事项（别再做一遍）

### 8.1 冲突待拍板
- **历史 89 MB `crepe_model.onnx`**：HEAD 树已移除（`resources/models/` 只剩 `README.md`），私有仓历史里仍可取回。**但公开镜像 `errasynth-public` 是源快照（`3a93ef3`，2026-12-10），无历史，本项已不构成公开阻塞**；私有仓要不要 rewrite 只剩"本地体积 + 26 worktree 善后成本"的账（方案与 Phase 0 快照见 `_notes/phase0-20261207-2122/`）。
- **`onnxruntime.dll`（19 MB）仍 tracked**：MIT 许可、`third_party/onnxruntime/LICENSE` 在库，再分发合规；版本口径已于 2026-12-12 按实测修正（DLL `1.31.0.20261008`、头 `ORT_API_VERSION=31`，原 README 误写 1.23.2）。
- **内部文档的处置**：§2.4 的路径清单，选 (a) 挪 `_notes/` 还是 (b) 改占位符，需拍板。

### 8.2 已经做完（核实过，不要重复）
- ✅ **GitHub Release v0.4.1 已建（2026-12-12 20:11）**：`Erraticer/errasynth` 私有库，
  id `479444846`，挂 tag `v0.4.1`（对象 `38a3b11` → `66f8017`），三个资产：两个 Setup +
  `errasynth-vital-source-0.4.1.tar.gz`（9,738,204 B，sha256 `db28f2e8…`）。正文副本在
  `docs/release-notes/v0.4.1.md`，改正文时两边一起改。本机没有 `gh`，走 REST；
  `C:\Windows\System32\curl.exe` 是 Schannel，**不带 `--ssl-no-revoke` 必报吊销检查失败**。
- ✅ **0.4.1 安装包出厂（2026-12-12，commit `0ee938d`）**：`releases/ErraSynth_Setup_v0.4.1_0ee938d.exe`（36.7 MB，sha256 `88477839…`）、`releases/ErraSynth_FX_Setup_v0.4.1_0ee938d.exe`（23.4 MB，sha256 `2527a9db…`）；payload `releases/ErraSynth_v0.4.1_0ee938d_2026-12-12/`（211 MB）。`site/build.py --check` 恢复通过（此前因只有 0.4.0 包而硬失败）。payload 内 Standalone 过 `_acceptance.py`：852/874、`version=0.4.1`、检3 PASS。
  - **这两个哈希是最终包**。17:55 那批（`5faa185d…`/`de480b1e…`，只读探针误报版）与 18:56/19:27 两批都已作废并删除；`D:/bld/errasynth-0.4.1-installers.sha256` 曾经指向作废的那批，2026-12-12 20:15 已重算。**凡是「先打包再改 .iss 重打」的流程，校验清单必须最后再算一次。**
- ✅ **公开前合规三项（2026-12-13，`e8e7569`）**：① `LICENSE-AGPL-3.0.txt`（SPDX `AGPL-3.0-only` 全文，34,020 B）入库，`pack-release.sh:411` 与 `build-macos.sh:339` 都拷成 `licences/AGPL-3.0.txt`；② 3 处指向私有仓 `Erraticer/errasynth` 的死链改为只写仓名不给链接（`release-notes/v0.4.0.md:4`、`v0.4.1.md:4`、`_notes/docs/FX_PLUGIN_PLAN.md:974`）；③ 构建树路径 `D:/eop` → `D:/bld`（占位，非真路径）共 7 处 / 2 文件。⚠️ **已发布的 0.4.1 安装包里仍只有 `licences/JUCE-AGPLv3.md`（JUCE 摘要，非全文），AGPL 全文从下一版起才随包** —— 0.4.1 是内测分发，不为此重打。
- ⚠️→✅ **打包陷阱：gitignored 的模型是 per-worktree 的**（已修，2026-12-12）。`pack-release.sh` 从 `$SRC_TREE/resources/models/basic_pitch.onnx` 取模型，而 `resources/models/*.onnx` 被 gitignore——**每个 worktree 各有一份拷贝，新 worktree 里没有**。缺它时原来的行为是 `WARNING: transcribe deps missing` + **exit 0**，包里静默少 19 MB onnxruntime.dll + 模型，TRANSCRIBE 变成不报错的死页（实测打出过 24.4 MB 的坏包，正常应 37 MB）。现在改成**创建 release 目录之前**就 `exit 1` 并打印修法，逃生口 `ERRA_ALLOW_NO_TRANSCRIBE=1`（要故意发残包时才用）。判据仍可看包体积：synth ~37 MB / FX ~23 MB。
- ⚠️→✅ **验收只有 synth 的期望值**（已修，2026-12-12）。`_acceptance.py` 原来硬写 `WANT_CONTROLS=852`，拿它验 FX 恒 FAIL：FX 实测 **749/874**（TRANSCRIBE 参数在 `#if !ERRA_FX_ONLY` 里；0.4.0 的 FX 也是 749/874，不是回归）。现在按被测二进制名自动选期望值（`wants_for()`，`ErraSynth FX.exe` → `WANT_CONTROLS_FX=749`），摘要里会打印 `product=FX|synth`，两边都能真 FAIL。
- ✅ **控制口 hello 的版本号（2026-12-12）**：`Source/ControlServer_Introspect.cpp:46` 原来是字面量 `"0.4.0"`，所以 0.4.1 的二进制会对每个客户端自称 0.4.0——`_acceptance.py` 会把这一项打印出来，于是验收摘要里出现 `version=0.4.0` 与 `controls=852` 并列，看着像装机版是旧的。改为 `ERRA_VERSION`（`erra_build_stamp.h`，与设置页、更新检查同一个数）。**排错提示**：判断装机版新旧要读二进制里的 `ERRA_BUILD_STAMP`/`ERRA_GIT_COMMIT` 字符串或 `C:/osb/generated/erra_build_stamp.h`，不要信 hello 的版本（本次修之前）。
- ✅ **vital 对应源码归档（2026-12-12，GPLv3 §6）**：`scripts/pack-vital-source.sh` 产出 `errasynth-vital-source-<ver>.tar.gz`（9.3 MB）。内容 = 未改动 vital 快照（指纹 `15c2bb7b…`）+ `patches/vital-errasynth.patch`（82 文件 = 74 改 + 8 新增；原文档写 74 是只数了 `^--- a/`，2026-12-12 修正）+ `scripts/setup-vital.sh` + 自动生成的 README。**四道自校验**：快照指纹、`--verify-snapshot`、补丁重放（188 个 fork marker）、与 `D:/vital/src` 逐文件比对（14 文件仅 CRLF/LF 差异，内容 0 差异）。省掉 `third_party/firebase_cpp_sdk/{libs,frameworks}`（136 MB 预编译平台二进制，不参与插件构建，README 里写明来源）。`pack-release.sh` 新增 `ERRA_VITAL_SOURCE_URL`，填了之后包的 `SOURCE.md` 直接指向该资产——**不填仍是老写法（一个打不出来的补丁），发版时别忘了设置**。
- ✅ 公开前用户名清理（2026-12-12）：公开快照里 5 行/4 文件含本机用户名与工作树绝对路径，已改为 `git rev-parse --show-toplevel` 与匿名 uid——`_notes/docs/FX_PLUGIN_PLAN.md:317`、`_notes/docs/HANDOFF_TRANSCRIBE.md:407/478`、`_notes/docs/MACOS_HANDOFF_FRIEND.md:329`、`pack-macos-source.sh:49`。私有 main `bbe0e35`、公开快照 `9aef5fe`；复核 `git grep -iE "<local-username>|C:/Users/" <ref>` 仅剩 `Source/ui/AiPage.h:4673` 的 `C:/Users/me/` 占位符（示例文本，非真用户名）。
- ✅ 公开镜像落地（2026-12-10，erra 决策 1(c)）：`errasynth-public` 源快照 `3a93ef3`，无历史；私有仓 rewrite（原决策 1b）由此不再是公开阻塞项。
- ✅ onnxruntime 版本口径（2026-12-12）：`third_party/onnxruntime/README.md:5` 从 1.23.2 改为 **1.31.0**——实测 DLL `1.31.0.20261008`、头 `ORT_API_VERSION=31` 一致；MIT 许可 + `LICENSE` 在库，再分发合规。
- ✅ 干净 clone configure 复测（2026-12-12，HEAD `b4482ac`，`D:/bld/cfg_clean2`）：exit=0、0 CMake Error、VST2 降级消息在、无 `ErraSynth_VST:` 目标；编出的 Standalone exe 过 852/874 验收。
- ✅ README 数字口径（2026-12-06）：`README.md:40` 从 772 改为 **874 host parameters**——该行说的是"a DAW can automate"，按 `docs/PRODUCT_BRIEF.md:53` 的口径定义（"想说宿主能自动化多少才用 874"）取 874；复核命令 §4.1 已过。
- ✅ 干净 clone configure 实测（2026-12-06，§4.2）：`D:/bld/cfg_clean`（本地 clone + 手放 wasmtime.lib、无 VST2 头）configure exit=0、0 个 CMake Error、降级消息在（`cfg_clean_cfg.log:27`），build.ninja 有 Standalone/VST3、无 `ErraSynth_VST:` 目标，并直接编出 Standalone exe；该 exe 过 `_acceptance.py`：controls=852、engineParams=874。
- ✅ VST2 自动门控（合成器 + FX 两处，`CMakeLists.txt:53-62`/`CMakeLists.txt:1238`），干净 clone 能 configure。
- ✅ 发布包许可证随附（`pack-release.sh:376-384`）——历史审计"零许可证文本"项已修。
- ✅ 字体许可文件入库（`resources/fonts/` 下三份 txt）——历史审计"字体许可缺失"项已修。
- ✅ README 许可证段（`README.md:7-34`）——历史审计"README 三处该改口"已修，含 AGPLv3 §13 说明。
- ✅ 敏感信息：作者全 noreply、密钥/私钥扫描为空。
- ✅ `docs/FORMAT-INTEROP.md:1` Serum 合规声明、`docs/UPDATES.md:1` 更新检查手册、`docs/FACTS_AUTHORING.md:1` 冷知识手册均已入库。
- ✅ 104 份工作文档已挪进 `_notes/`（不入库），docs/ 从 112 份降到 25 份——但仍有残留（§2.4）。
- ✅ 2026-12-06 又归档 27 份：`guides/` 全部 19 个 + 根目录 8 个 `WS_E_*`（本机路径最密集的一批），移进 `_notes/guides/` 与 `_notes/ws-e/`。连同许可随包修复（`pack-release.sh` 补 onnxruntime MIT、`build-macos.sh` 补 MiSans SIL）。§2.4 的清单与引用已同步更新。

### 8.3 公开后再做（现在做了没用）
- **公开侧 `v0.4.1` 的 tag 与 Release 还没建**，而两个安装包里的 `SOURCE.md` 已经把 vital
  对应源码指到 `https://github.com/Erraticer/errasynth-public/releases/download/v0.4.1/errasynth-vital-source-0.4.1.tar.gz`
  ——**在公开镜像转 public 并建好那个 Release 之前，这条链接是 404**。转公开是这条链的闸门。
  同时 `SOURCE.md` 的「How to get it」还是「没记录公开下载地址，问你拿到这份的人」，
  因为打包时没有 `ERRA_SOURCE_URL`（项目自己的源码地址，等 `repo_url` 定下来才能填）。
- Windows CI 干净 clone 构建（当前无任何 CI 配置）。
- ✅ **2026-12-10 已解决，且不再等开源**：检查更新的主源改成我们自己的
  `https://errasynth.pages.dev/version.json`（`site/build.py` 生成、`site/deploy.py` 上传），
  兜底是 `api.github.com/repos/Erraticer/errasynth-public/releases/latest`。自己的静态文件
  与仓库可见性无关，所以「用户能不能知道有没有新版」这件事从开源决策里剥出来了。
  实测与判据见 `docs/UPDATES.md`。仓库根那份 `latest.json` 已不再被读取，只在公开镜像
  打 tag / 建 Release 时仍需维护（API 兜底认的就是它）。
- Windows CI 干净 clone 构建（当前无任何 CI 配置）。

### 8.4 交付清单（这个任务完成时应该留下什么）
1. 一份"公开前阻塞项"清单，每项标 ✅已做 / ⚠️待拍板 / ❌未做，对应的文件与行号。
2. §2.4 的本机路径清单若选了清理方案，给出 diff 与复核命令。
3. `README.md:40` 的 772 若改了，附 §4.1 的复核输出。
4. 干净 clone configure 的实际日志（§4.2）与结论。
5. 需 erra 拍板的事项单独列清楚——**不要替他决定 rewrite 历史或 vendor 大文件**。
