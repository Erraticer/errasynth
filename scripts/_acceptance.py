# -*- coding: utf-8 -*-
"""_acceptance.py — ErraSynth「三件套」一站式验收。

用法:
    python scripts/_acceptance.py                # 全量（检1 + 检2 + 检3 + 检4）
    python scripts/_acceptance.py --skip-fxp     # 快速模式（跳过检2 预设往返，不占额外实例）
    python scripts/_acceptance.py --skip-port    # 跳过检4 控制口时序（只测数字、不计时）
    python scripts/_acceptance.py --exe <path>   # 换被测二进制（见下方 ★ --exe 说明）
    python scripts/_acceptance.py --json         # 机器可读结果（只输出 JSON）

退出码: 0 = 全过；1 = 有失败（或被测二进制/依赖缺失）。

自定位（多工作区改造，2026-09-29）
----------------------------------
REPO 由本脚本自身位置推出（scripts/ 的上一级），因此它永远指向**调用它的那个
worktree**：tools/ 与本线 `_build.txt` 都取自本线，不会误用主 checkout 的源码或
别的线的构建日志。环境变量可覆盖：
    ERRA_TOOLS      放 errasynth_client.py 的目录   (默认 <repo>/tools)
    ERRA_EXE        被测二进制                     (默认装机位置)
    ERRA_BUILD_LOG  构建日志                       (默认 <repo>/_build.txt)

三件套 = 本项目验收铁律，缺一不可（每步改完构建都要跑）:
  检1 引擎完整性   hello.controls == 855  且  hello.engineParams == 877
                   （FX 产品是 749 / 877 —— 按被测二进制名自动选期望值，见 WANT_CONTROLS_FX）
  检2 预设往返     _fxp_save_test.py 输出 RESULT: PASS（22/22）
  检3 构建洁净     _build.txt 末行含 exit=0；全文 0 个 error C / error LNK；
                   且（出现过 Linking **或** ninja 报 no work to do）—— 见 check_build() 注释
  检4 控制口就绪   从启动计时：窗口存在 / 控制口连续 3 次 <100ms —— 见 check_port_ready()

★ 为什么 controls 数是最关键的一项（背景，勿删）
  这个插件曾出现过一次「编译链接全过、零警告，但运行期控件数悄悄掉了 102」
  的**静默退化**。当时把 synthesis/synth_engine/sound_engine.{h,cpp} 误当成死代码
  排除出构建，编译链接都正常，但 SoundEngine 拿不到可用的 process(int) 入口，
  osc_* / sample_* / sub_* 全族 102 个控件**从未被创建**。构建日志一切正常，
  只有运行期活控件数掉了 —— 没有任何报错指向它。
  （那次事故发生在基数 786 的时代，当年的日志记的是 786 -> 684。）
  ⇒ 855 = 运行期活控件 map 的大小（789 + S4.2 的 64 个模块参数槽 + eq_mix
     + 2026-10-20 的 mpe_bend_range）；
    877 = 静态参数表的大小（811 + S4.1 的 64 槽 + eq_mix + mpe_bend_range）。
    **两个数都不能少**：controls 变小 = 引擎功能性回归（控件/槽没建出来）；
    engineParams 变小 = 参数表被改小。
  ⇒ 本项目铁律：**构建成功 ≠ 功能完整**，必须跑这一关。855/877 任一不符立刻回滚该步。

★ --exe 说明
  只影响检1 的被测二进制。检2 由 `_fxp_save_test.py` 自己按它内部的 EXE 常量启动实例
  （该脚本自带 launch/kill 逻辑），若要让 --exe 在检2 也生效，
  需同步设 `ERRA_EXE` 环境变量（该脚本读它）。

★ 端口 / 进程
  单进程运行：脚本自己清场 -> Popen 启动 -> sleep(4) 等控制口就绪 ->
  连上做 hello -> terminate -> 再清场。会占用 127.0.0.1:9765 与被测二进制进程，
  **与正在进行的构建 / 其他测试冲突，勿并发跑**。检2 会再拉起一个独立实例。

  ★ 清场是**按路径**的（`tools/erra_procs.py`），不是 `taskkill /IM ErraSynth.exe`。
    本机同时存在同名但不同来源的两个 exe（装机点 `D:/errasynth` 与构建树
    `<buildtree>/ErraSynth_artefacts/...`），按名杀会连带干掉装机点上正在用的
    那个实例。现在只杀「跑的正是本次被测 exe」的进程，其余一律放过。
    **代价**：若另有实例也跑同一个 exe，它仍会被杀（那本来就是要清掉的目标）。
"""
import ctypes
import ctypes.wintypes
import json
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))          # <repo>/scripts
REPO = os.path.dirname(HERE)                               # the worktree itself
REPO_TOOLS = os.environ.get("ERRA_TOOLS") or os.path.join(REPO, "tools")
if REPO_TOOLS not in sys.path:
    sys.path.insert(0, REPO_TOOLS)
from erra_procs import kill_instances_of                                  # noqa: E402

# 被测二进制的默认值。原值指向 D:/Plugins/Erraticer/ErraSynth/ErraSynth.exe ——
# 装机位置 2026-10-01 已收敛到 D:/errasynth（sync-build.sh 的 FLAT_DIRS），那个旧
# 目录后来被删了。留着的后果很隐蔽：不设 ERRA_EXE 就必然 FAIL 检1，报的是
# 「启动失败…（exe 路径对吗？）」，而真正的原因跟被测二进制毫无关系，白查一轮。
# 改成按顺序探两个真实存在的位置；都不在时仍返回装机路径，让报错指向该看的地方。
# （_fxp_save_test.py 里有一份同样的解析，改这里记得同步那个。）
def _pick_exe():
    for path in (r"D:/errasynth/ErraSynth.exe",                                       # 装机点
                 r"C:/osb/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe"):     # 主构建树
        if os.path.exists(path):
            return path
    return r"D:/errasynth/ErraSynth.exe"

DEFAULT_EXE = os.environ.get("ERRA_EXE") or _pick_exe()
FXPTEST = os.path.join(HERE, "_fxp_save_test.py")
BUILDLOG = os.environ.get("ERRA_BUILD_LOG") or os.path.join(REPO, "_build.txt")

# 历史基线（0.4.0 + WS-E S4.1 + S4.2 + EQ dry/wet + mpe_bend_range）。852 = 运行期活控件；874 = 静态参数表。
#
# 873 的来源：S4.1 往 parameter_list 末尾追加了 8 个链位 x 8 个参数 = 64 个
# 用户模块参数槽（user_mod_<k>_param_<j>，synth_parameters.cpp），供调制系统
# 把 LFO/ENV/Macro 拖到用户 wasm 模块的控件上。808 + 64 = 872。
# 再多出来的 1 个是 EQ 的 dry/wet：`b352c43`（10-18）往 vital patch 里加了
# `eq_mix`（patch 的 synth_parameters.cpp:371，并在 :5608 建了
# createMonoModControl("eq_mix")）⇒ 872 + 1 = 873。
#
# 851 的来源：S4.2 让 UserModuleRack 对这 64 个名字逐个调 createBaseModControl()
# （user_module_rack.cpp:buildParameterSlots），每个槽因此多出一个 control
# （cr::Value 基础值）—— 786 + 64 = 850，再加 eq_mix 那 1 个 = 851。
# 同一批槽也进了调制目的地表，mono destinations 441 -> 505。
#
# 2026-10-20：`mpe_bend_range`（MPE 成员通道弯音半音数，默认 48）进了
# synth_parameters.cpp，两数各 +1 ⇒ 852 / 874。它同时是一个 control
# （VitalEngine 自己建），所以 controls 与 engineParams 同涨。873 -> 874、
# 851 -> 852 不是回归，是这张表多了一条。
# 0.4.11 adds three oscillator controls. FX has no oscillators.
WANT_CONTROLS = 855
WANT_ENGINE_PARAMS = 877

# FX 是同一个引擎的第二个产品，不是同一份二进制的别名：TRANSCRIBE 整页在
# `#if !ERRA_FX_ONLY` 里（ErraSynthEditor.cpp / PluginProcessor.h），所以它没有
# 那批参数的控制口。实测（0.4.1，commit 0ee938d）：FX = 749 / 874；
# 对照 0.4.0 的 FX 也是 749 / 874 ⇒ 不是这次改动掉下来的，是产品的固有差异
# （852 − 749 = 103 个控制口就是 TRANSCRIBE 那一组）。
# engineParams 两边相同：静态参数表在引擎里，不随 UI 页的编译开关变。
#
# 为什么要单列而不是"FX 就不查"：拿合成器的控制数去套 FX 会稳定报 FAIL，人被训练成
# "FX 的 FAIL 可以忽略"，那 FX 真的掉了参数时也没人看得见。
WANT_CONTROLS_FX = 749

# hello 不报产品名（两边都是 app="ErraSynth"），所以从二进制文件名判断：
# 安装后的名字是 "ErraSynth FX.exe" / "ErraSynth FX.vst3"（install-vst.sh 与
# pack-installer.sh 都用这个），独立版构建产物也是同一个名字。
def wants_for(exe):
    """(<期望 controls>, <产品标签>) —— FX 有自己的一组期望值。"""
    base = os.path.basename(exe).lower()
    if " fx" in base or "fx_" in base:
        return WANT_CONTROLS_FX, "FX"
    return WANT_CONTROLS, "synth"

# _fxp_save_test.py 的 CHECKS 项数。改了该脚本的 CHECKS 就要同步改这里。
EXPECTED_FXP_CHECKS = 22

DEVNULL = subprocess.DEVNULL


# --------------------------------------------------------------------------- #
# 通用
# --------------------------------------------------------------------------- #
def kill_all(exe=None):
    """起手清场：杀掉「跑的正是 `exe`」的实例（返回早于退出，故轮询确认）。

    **不是** `taskkill /IM ErraSynth.exe` —— 按名会连带干掉装机点 `D:/errasynth`
    上正在用的实例（见文件头 ★）。`exe` 省略时退回 `DEFAULT_EXE`。
    路径读不到的进程一律放过（`tools/erra_procs.py`）。
    刻意**不打印**：`--json` 模式下 stdout 必须是纯 JSON。
    """
    kill_instances_of(exe or DEFAULT_EXE)
    time.sleep(1.0)


def _load_client():
    """导入控制口客户端。失败时给出可读原因（而不是裸 ImportError）。"""
    sys.path.insert(0, REPO_TOOLS)
    import errasynth_client as osx  # noqa: E402
    return osx


# --------------------------------------------------------------------------- #
# 检1 · 引擎完整性
# --------------------------------------------------------------------------- #
def check_engine(exe, osx):
    """拉起被测二进制，读 hello 的 controls / engineParams。"""
    kill_all(exe)
    try:
        proc = subprocess.Popen([exe], stdout=DEVNULL, stderr=DEVNULL)
    except OSError as exc:
        # Three-tuple on every exit path.  A short tuple here used to surface as
        # "IndexError: tuple index out of range" in main(), which hid the real
        # message (usually a mistyped --exe path) behind a parser crash.
        return False, "启动失败: %s（exe 路径对吗？）" % exc, "无法启动被测二进制"

    client = None
    try:
        # 控制口实例卡片就绪需要时间；最多等 ~30s（60 x 0.5s）。
        for _ in range(60):
            try:
                client = osx.connect(pid=proc.pid)
                break
            except osx.NotFound:
                time.sleep(0.5)
            except Exception as exc:  # 其它传输错误也重试，别让一次抖动判死
                _ = exc
                time.sleep(0.5)

        if client is None:
            return False, "控制口未就绪（连接超时，pid=%s）" % proc.pid, "控制口未就绪"

        try:
            h = client.hello()
        except Exception as exc:
            return False, "hello 调用失败: %s" % exc, "hello 调用失败"

        controls = h.get("controls")
        engine = h.get("engineParams")
        want_controls, product = wants_for(exe)
        ok = (controls == want_controls and engine == WANT_ENGINE_PARAMS)
        detail = "controls=%s engineParams=%s version=%s product=%s" % (
            controls, engine, h.get("version"), product)
        if not ok:
            why = []
            if controls != want_controls:
                why.append("controls 期望 %d 实测 %s（%s）" % (
                    want_controls, controls, product))
            if engine != WANT_ENGINE_PARAMS:
                why.append("engineParams 期望 %d 实测 %s" % (WANT_ENGINE_PARAMS, engine))
            return False, detail, "；".join(why)
        return True, detail, None
    finally:
        try:
            proc.terminate()
        except Exception:
            pass
        kill_all(exe)


# --------------------------------------------------------------------------- #
# 检2 · 预设往返
# --------------------------------------------------------------------------- #
def check_fxp():
    """子进程跑 _fxp_save_test.py，解析 stdout 的 RESULT: PASS 与项数。"""
    if not os.path.exists(FXPTEST):
        return False, "找不到 %s" % FXPTEST, "脚本缺失"
    try:
        r = subprocess.run([sys.executable, FXPTEST], stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, cwd=HERE)
    except OSError as exc:
        return False, "执行失败: %s" % exc, "无法启动子进程"

    out = (r.stdout or b"").decode("utf-8", errors="replace")
    m = re.search(r"RESULT:\s*(.+)", out)
    rline = m.group(1).strip() if m else "（无 RESULT 行）"
    n_checks = sum(1 for ln in out.splitlines() if "want" in ln and " d=" in ln)
    n_diff = out.count("DIFF")
    detail = "RESULT:%s 项数=%d DIFF=%d rc=%d" % (rline, n_checks, n_diff, r.returncode)

    if m is None:
        fail = next((ln.strip() for ln in out.splitlines() if ln.strip().startswith("FAIL")),
                    "无 RESULT 行（脚本未走完，rc=%d）" % r.returncode)
        return False, detail, fail
    if rline != "PASS":
        return False, detail, "预设往返有差分: RESULT %s" % rline
    if n_checks != EXPECTED_FXP_CHECKS:
        return False, detail, "期望 %d 项往返，实测 %d 项" % (EXPECTED_FXP_CHECKS, n_checks)
    return True, detail, None


# --------------------------------------------------------------------------- #
# 检3 · 构建洁净
# --------------------------------------------------------------------------- #
def check_build():
    """解析 _build.txt：末行 exit=0 + 0 个 error C/LNK + (出现过 Linking 或 ninja 无事可做)。

    ★ 为什么「no work to do」也算 PASS（2026-10-07 补，原判据只认 Linking）
      源码没动时 ninja 直接回 `ninja: no work to do`、**不打 Linking 行** ⇒ 原判据
      必然 FAIL。而当时文档给的绕法是 `touch` 一个 .cpp 逼重链 ——
      那**只改 mtime、git 仍干净，却让 exe/dll/vst3 三处二进制平白换 md5**，
      装机点与已打的包当场过期（`_notes/docs/UI_GAP_BACKLOG.md:430` 记的正是这个坑）。
      `no work to do` 本身就是"产物相对受检源码已最新"的**肯定证据**，
      与 Linking 等价，不该罚。⇒ 判据 = `linking or no_work`。
    """
    if not os.path.exists(BUILDLOG):
        return False, "找不到 %s" % BUILDLOG, "构建日志缺失"
    with open(BUILDLOG, encoding="utf-8", errors="replace") as fh:
        text = fh.read()

    lines = [ln.strip() for ln in text.splitlines() if ln.strip()]
    last = lines[-1] if lines else ""
    err_c = text.count("error C")
    err_lnk = text.count("error LNK")
    linking = "Linking" in text
    no_work = "no work to do" in text
    fresh = linking or no_work
    last_ok = ("exit=0" in last)

    ok = last_ok and err_c == 0 and err_lnk == 0 and fresh
    detail = "末行=%r errorC=%d errorLNK=%d Linking=%s" % (
        last, err_c, err_lnk,
        "有" if linking else ("无(no work to do)" if no_work else "无"))

    if not ok:
        why = []
        if not last_ok:
            why.append("末行不是 exit=0（%r）" % last)
        if err_c:
            why.append("%d 个 error C" % err_c)
        if err_lnk:
            why.append("%d 个 error LNK" % err_lnk)
        if not fresh:
            why.append("全文既无 Linking 也无 `no work to do`（构建根本没跑过？）")
        return False, detail, "；".join(why)
    return True, detail, None


# --------------------------------------------------------------------------- #
# 检4 · 控制口就绪时序
# --------------------------------------------------------------------------- #
# 为什么要有这一项：「窗口画好了」和「控制口能用了」不是同一件事。
# 实测（2026-10-16，本线 b70e6d3，两次独立）：
#     启动 -> 窗口存在          0.72 - 2.24 s
#     启动 -> 控制口首答        8.66 / 8.97 s
#     启动 -> 连续 3 次 <100ms   8.80 / 9.11 s
# 中间那 6-7 秒里 osx.connect() 的 CONNECT_TIMEOUT=2.0 会让一次 set 直接抛
# TimeoutError —— 而那看起来像"命令慢"，不像"还没起来"。检1 只等 connect
# 成功，不区分这两件事；这一项把后者量出来，让"某天启动慢了 10 秒"变成一条
# FAIL，而不是让下游脚本 flaky。
#
# 判据取实测值的约 2 倍余量，不卡性能、只卡量级。
WANT_WINDOW_MAX_S = 6.0
WANT_PORT_MAX_S = 20.0
_PING_STREAK = 3          # 连续几次 <100ms 才认"稳定"
_PING_FAST_MS = 100.0


UI_BASE_WIDTH = 1060        # osui::metrics::kWidth, Source/ui/ErraSynthTheme.h


def _saved_ui_scale():
    """编辑器保存的缩放。用来折算下面的窗口判据，别写死像素。

    为什么读而不是假定 1.0：判据原来是硬编码的 `>=1000`。0.75 被存下来的那天
    它**永远不可能满足**（1060 × 0.75 = 795），而报出来的是
    「窗口 -1.00s / 控制口 超时」—— 读起来像"插件没起来"。这件事上多花了两轮
    排查（2026-10-29），而窗口一直在屏上。

    来源与 UiSettings::file() 同一套：`ERRA_SYNTH_SETTINGS_DIR` 覆盖目录优先，
    否则 %APPDATA%/ErraSynth/settings.json。读不到就按 1.0 算。
    """
    override = os.environ.get("ERRA_SYNTH_SETTINGS_DIR")
    base = override or os.path.join(os.environ.get("APPDATA", ""), "ErraSynth")
    try:
        with open(os.path.join(base, "settings.json"), encoding="utf-8") as f:
            s = float(json.load(f).get("uiScale", 1.0))
    except Exception:
        return 1.0
    return s if 0.25 <= s <= 2.5 else 1.0


def _layout_window_min_w():
    """"真实布局后的尺寸"的下界：按当前缩放折算，留 10% 松量。

    为什么不干脆降到 400 了事：启动期那个 192 小窗必须被排除，但 400 离
    0.75 缩放的真窗口（795）太近，也离将来的小屏模式太近 —— 折算成
    "大概率的真窗口宽度"比"猜一个够低的常数"更不容易下次再咬人。
    """
    return max(400, int(UI_BASE_WIDTH * _saved_ui_scale() * 0.9))


def _top_window_of(pid):
    """这个 pid 的可见顶层窗口里**客户区宽度像真布局**的那个，没有则 None。

    为什么不是"任意可见顶层窗口"：JUCE standalone 启动期先开一个 192x192 的
    小窗，`IsWindowVisible` 对它为真 —— 拿它当"窗口好了"会早判 6-7 秒，然后
    在控制口还没起来的时候去 set。判据必须是**真实布局后的尺寸**，见
    `_layout_window_min_w()`（不写死，因为编辑器缩放是保存下来的）。
    """
    user32 = ctypes.windll.user32
    found = []
    floor = _layout_window_min_w()

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def cb(hwnd, _lparam):
        wpid = ctypes.wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(wpid))
        if wpid.value != pid or not user32.IsWindowVisible(hwnd):
            return True
        r = ctypes.wintypes.RECT()
        user32.GetClientRect(hwnd, ctypes.byref(r))
        w = int(r.right - r.left)
        if w >= floor:
            found.append((w, int(hwnd)))
        return True

    user32.EnumWindows(cb, None)
    return max(found)[1] if found else None


def check_port_ready(exe):
    """从启动计时：窗口存在 / 控制口稳定；并回报启动期恢复到的 preset 名。

    preset 名是**状态漂移的报警器**：`%APPDATA%/ErraSynth/ErraSynth.settings`
    是全机所有 checkout 共用的，同一天多开几个实例时每个实例恢复的状态都不同
    （实测 10-16：9 次启动报了 9 个不同的名字）⇒ 任何 CPU / 布局测量之前先看
    这一行，名字每次都在变就说明此刻不适合做测量。
    """
    kill_all(exe)
    t0 = time.time()
    try:
        proc = subprocess.Popen([exe], stdout=DEVNULL, stderr=DEVNULL)
    except OSError as exc:
        return False, "启动失败: %s（exe 路径对吗？）" % exc, "无法启动被测二进制"

    try:
        osx = _load_client()

        # 阶段一：窗口存在（真实尺寸）。
        t_window = None
        while time.time() - t0 < 30.0:
            if _top_window_of(proc.pid) is not None:
                t_window = time.time() - t0
                break
            time.sleep(0.05)

        # 阶段二：连上之后，连续 _PING_STREAK 次都在 _PING_FAST_MS 内才算能用。
        client = None
        streak = 0
        t_port = None
        while time.time() - t0 < 60.0:
            try:
                if client is None:
                    client = osx.connect(pid=proc.pid)
                t_call = time.time()
                client.call(cmd="ping")
                dt_ms = (time.time() - t_call) * 1000.0
            except Exception:
                client = None
                streak = 0
                time.sleep(0.2)
                continue
            streak = streak + 1 if dt_ms < _PING_FAST_MS else 0
            if streak >= _PING_STREAK:
                t_port = time.time() - t0
                break

        # 共享 settings 的指纹：漂移报警器。两个文件都要看 ——
        #   ErraSynth.settings  引擎状态（rack / filterState）。全机所有 checkout
        #                       共用，多开实例时被反复重写（实测 10-16 一天里
        #                       `filterState` 在 4.84MB <-> 124KB 之间跳，9 次启动
        #                       恢复出 9 个不同的 preset）。**它的大小直接决定启动
        #                       要多久**：236KB 时控制口 1.97s 就绪，4.84MB 时要 8.8s。
        #   settings.json       UI 设置（皮肤 / rollContrast / rollFlags …）。
        #                       这类"看起来像缺陷"的误报就是从它来的：contrast=low
        #                       或拍线关闭会让时间轴网格淡到 4/255。
        # ⇒ 要做 CPU / 布局测量，先看这行；两个数都在跳就说明此刻不该测。
        # 路径由 JUCE 的 SHGetFolderPath(CSIDL_APPDATA) 决定，**外部无法改**
        # （APPDATA 环境变量对它无效，实测过）⇒ 只能"看"不能"锁"。
        # 读不到只提示，不当失败（本机其它会话可能正拿着它）。
        def _fingerprint(path):
            try:
                st = os.stat(path)
                return "%d B/%ds 前" % (st.st_size, int(time.time() - st.st_mtime))
            except Exception:
                return "(读不到)"

        appdata = os.path.join(os.environ.get("APPDATA", ""), "ErraSynth")
        settings = "%s + %s" % (_fingerprint(os.path.join(appdata, "ErraSynth.settings")),
                                _fingerprint(os.path.join(appdata, "settings.json")))

        detail = "窗口 %.2fs / 控制口稳定 %s / settings %s" % (
            t_window if t_window is not None else -1.0,
            ("%.2fs" % t_port) if t_port is not None else "超时",
            settings)

        why = []
        if t_window is None:
            why.append("30s 内没有出现客户区 >=%d 的窗口（uiScale %.2f 折算）"
                       % (_layout_window_min_w(), _saved_ui_scale()))
        elif t_window > WANT_WINDOW_MAX_S:
            why.append("窗口出现 %.2fs > %.1fs" % (t_window, WANT_WINDOW_MAX_S))
        if t_port is None:
            why.append("60s 内控制口未能连续 %d 次 <%dms" % (_PING_STREAK, int(_PING_FAST_MS)))
        elif t_port > WANT_PORT_MAX_S:
            why.append("控制口稳定 %.2fs > %.1fs" % (t_port, WANT_PORT_MAX_S))
        if why:
            return False, detail, "；".join(why)
        return True, detail, None
    finally:
        try:
            proc.terminate()
        except Exception:
            pass
        kill_all(exe)


# --------------------------------------------------------------------------- #
# main
# --------------------------------------------------------------------------- #
def main(argv):
    skip_fxp = "--skip-fxp" in argv
    skip_port = "--skip-port" in argv
    use_json = "--json" in argv
    exe = DEFAULT_EXE
    if "--exe" in argv:
        i = argv.index("--exe")
        if i + 1 < len(argv):
            exe = argv[i + 1]

    results = []

    # 检1
    try:
        osx = _load_client()
        r1 = check_engine(exe, osx)
    except Exception as exc:
        r1 = (False, "客户端导入失败", str(exc))
    results.append({"id": 1, "name": "引擎完整性", "ok": r1[0],
                    "detail": r1[1], "reason": r1[2] if len(r1) > 2 else r1[1]})

    # 检2
    if skip_fxp:
        results.append({"id": 2, "name": "预设往返", "ok": True, "skipped": True,
                        "detail": "已跳过(--skip-fxp)", "reason": None})
    else:
        r2 = check_fxp()
        results.append({"id": 2, "name": "预设往返", "ok": r2[0],
                        "detail": r2[1], "reason": r2[2]})

    # 检3
    r3 = check_build()
    results.append({"id": 3, "name": "构建洁净", "ok": r3[0],
                    "detail": r3[1], "reason": r3[2]})

    # 检4
    if skip_port:
        results.append({"id": 4, "name": "控制口就绪", "ok": True, "skipped": True,
                        "detail": "已跳过(--skip-port)", "reason": None})
    else:
        try:
            r4 = check_port_ready(exe)
        except Exception as exc:
            r4 = (False, "探针异常", str(exc))
        results.append({"id": 4, "name": "控制口就绪", "ok": r4[0],
                        "detail": r4[1], "reason": r4[2] if len(r4) > 2 else r4[1]})

    counted = [r for r in results if not r.get("skipped")]
    passed = sum(1 for r in counted if r["ok"])
    total = len(counted)
    failures = [r for r in counted if not r["ok"]]
    overall = not failures

    if use_json:
        print(json.dumps({
            "ok": overall,
            "passed": passed,
            "total": total,
            "checks": results,
            "failures": [{"id": f["id"], "name": f["name"], "reason": f["reason"]}
                         for f in failures],
        }, ensure_ascii=False, indent=2))
    else:
        for r in results:
            if r.get("skipped"):
                print("[SKIP] 检%d %s %s" % (r["id"], r["name"], r["detail"]))
            else:
                tag = "[PASS]" if r["ok"] else "[FAIL]"
                print("%s 检%d %s %s" % (tag, r["id"], r["name"], r["detail"]))
        if failures:
            print("失败项:")
            for f in failures:
                print("  - 检%d %s: %s" % (f["id"], f["name"], f["reason"]))
        print("ACCEPTANCE: %s (%d/%d)" % ("PASS" if overall else "FAIL", passed, total))

    return 0 if overall else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
