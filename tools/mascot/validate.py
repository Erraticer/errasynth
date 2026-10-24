#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""校验一个 mascot 资源包（.erramascot）是否符合契约。

    python tools/mascot/validate.py <包目录>
    python tools/mascot/validate.py <包目录> --quiet     # 只给结论行

退出码：0 = 合法，1 = 不合法，2 = 用法错误。可以挂进任何脚本/CI。

这个文件是**规格的可执行版本**。C++ 侧（Source/ui/MascotPack.h）是另一份读取
实现，两边必须逐条一致；不一致时以 docs/MASCOT_FORMAT.md 为准，而文档错了就
改文档——不要为了让它通过而改这里。

只用标准库，不需要 Pillow：PNG 的宽高和颜色类型直接读文件头 33 字节。作者
在没装 Python 库的机器上也能跑（装个 Python 就行）。
"""

import json
import os
import re
import sys

FRAME_RE = re.compile(r"^(\d+)\.png$", re.IGNORECASE)

# C++ 侧的 State 枚举只有这两个。写了第三个名字不会让它不合法（引擎读不到
# 就跳过），但作者以为它生效了才是问题，所以报 WARN。
KNOWN_STATES = ("idle", "active")

# C++ 的 Pack::isValid() 要求 idle 存在：clipFor() 以它兜底，没有 idle 的包
# 在任何状态下都没有画面。active 则是可选的（缺了就退回 idle）。
REQUIRED_STATES = ("idle",)


class Report:
    def __init__(self, quiet=False):
        self.errors, self.warns, self.notes = [], [], []
        self.quiet = quiet

    def error(self, m): self.errors.append(m)
    def warn(self, m):  self.warns.append(m)
    def note(self, m):  self.notes.append(m)

    def say(self, s=""):
        if not self.quiet:
            print(s)


class Frame:
    """一帧。两种来源，读出来是同一个东西：

        dir=active/00.png …             → grid 是 None，整张图就是一帧
        source=sheet + cols/rows        → grid = (cols, rows, col, row)，一格一帧

    格子的切割顺序是**阅读顺序**（先左到右，再上到下），C++ 侧
    （MascotPack.h:loadClipFrames）与这里必须一致，否则两边播出来的顺序不同。
    """

    __slots__ = ("path", "grid")

    def __init__(self, path, grid=None):
        self.path = path
        self.grid = grid

    @property
    def label(self):
        """报错里指名道姓用。sheet 的帧要说清是第几行第几列，不然作者没法定位。"""
        base = os.path.basename(self.path)
        if self.grid is None:
            return base
        return "%s[r%d c%d]" % (base, self.grid[3], self.grid[2])


def read_frames(state_dir, rep, state_name):
    """按**数字顺序**读帧。不要求补零，但补零更整齐。

    与 C++ 约定一致：文件名去掉扩展名后必须全是数字，否则忽略（目录里多一个
    reference.png 不会把整包搞坏）。排序按数字而不是文本——"10.png" 按文本排
    在 "2.png" 前面，那样循环就播乱了。
    """
    if not os.path.isdir(state_dir):
        rep.error("%s: 目录不存在 %s" % (state_name, state_dir))
        return []

    seen = {}
    for name in sorted(os.listdir(state_dir)):
        m = FRAME_RE.match(name)
        if m:
            idx = int(m.group(1))
            if idx in seen:
                rep.error("%s: 帧号 %d 重复（%s / %s）"
                          % (state_name, idx, seen[idx], name))
            seen[idx] = name
        elif name.lower().endswith(".png"):
            rep.warn("%s: 忽略非数字命名的 %s —— 引擎也看不见它"
                     % (state_name, name))

    if not seen:
        rep.error("%s: 一个可用帧都没有（文件名必须是 00.png 这种纯数字）"
                  % state_name)
        return []

    order = sorted(seen)
    if order != list(range(len(order))):
        rep.warn("%s: 帧号不连续 %s —— 引擎按发现顺序播，不会补洞"
                 % (state_name, order))
    return [Frame(os.path.join(state_dir, seen[i])) for i in order]



def png_header(path):
    """宽、高、颜色类型。第 24 字节是 bit depth，第 25 是 colour type
    （0=gray 2=RGB 3=palette 4=gray+alpha 6=RGBA）。不依赖 Pillow。"""
    try:
        with open(path, "rb") as f:
            head = f.read(26)
    except OSError:
        return None
    if head[:8] != b"\x89PNG\r\n\x1a\n" or len(head) < 26:
        return None
    w = int.from_bytes(head[16:20], "big")
    h = int.from_bytes(head[20:24], "big")
    return w, h, head[25]


def not_positive_int(v):
    """True 表示 v 不是正整数。顺带挡住 bool：JSON 里的 true 在 Python 里也是 int。"""
    return not isinstance(v, int) or isinstance(v, bool) or v <= 0


def read_sheet(pack, spec, state, canvas, rep):
    """一张单图切成 cols × rows 格。返回 (frames, (格宽, 格高), 颜色类型)。

    三条硬规则，与 C++ 侧逐条对应：

      1. cols / rows 必须是正整数；
      2. 图宽必须能被 cols 整除、图高能被 rows 整除 —— 否则"切格"就是
         截断，最后几列像素会被悄悄丢掉；
      3. 一格必须是画布的整数倍，且横纵倍率相等 —— 与帧序列那条一样，
         保证两种写法读出来是同一批图。

    规则 2 和 3 合起来就是"cols*rows 与文件实际格数一致"：在一个宽 1728 的
    8 格图上把 cols 写成 4，格子变成 432 宽，横向 4×、纵向 2×，规则 3 当场
    报错。单看图是看不出"作者本来画了几格"的，能查的只有几何。
    """
    cols, rows = spec.get("cols"), spec.get("rows")
    if not_positive_int(cols) or not_positive_int(rows):
        rep.error("%s: cols/rows 必须是正整数，实际 %r / %r" % (state, cols, rows))
        return None

    name = spec.get("file")
    if not isinstance(name, str) or not name:
        rep.error("%s: source=sheet 必须写 file（单图文件名）" % state)
        return None

    path = os.path.join(pack, name)
    if not os.path.isfile(path):
        rep.error("%s: 找不到 %s" % (state, name))
        return None

    head = png_header(path)
    if head is None:
        rep.error("%s: %s 不是可读的 PNG" % (state, name))
        return None

    w, h, kind = head
    if w % cols or h % rows:
        rep.error("%s: %s 是 %dx%d，切不成 %dx%d 个等大的格"
                  "（宽要能被 cols 整除、高要能被 rows 整除）"
                  % (state, name, w, h, cols, rows))
        return None

    cw, ch = w // cols, h // rows

    if cw % canvas[0] or ch % canvas[1]:
        rep.error("%s: %s 的格是 %dx%d，不是画布 %dx%d 的整数倍"
                  % (state, name, cw, ch, canvas[0], canvas[1]))
        return None

    sx, sy = cw // canvas[0], ch // canvas[1]
    if sx != sy:
        rep.error("%s: %s 的格是 %dx%d，横纵倍率不一致（%dx vs %dy）"
                  "—— 格子长宽比必须等于画布 %dx%d"
                  % (state, name, cw, ch, sx, sy, canvas[0], canvas[1]))
        return None

    frames = [Frame(path, (cols, rows, c, r))
              for r in range(rows) for c in range(cols)]
    return frames, (cw, ch), kind


def load_clip(pack, spec, state, canvas, rep):
    """读一个状态的全部帧，并把这一段的几何检查做完。

    返回 (frames, (交付宽, 交付高), 交付倍率, 颜色类型集合)；出错返回 None
    （错误已经写进 rep）。两条路径的检查顺序一致：先"有没有帧"，再"每格是
    不是画布的整数倍"，最后"横纵倍率相等"。
    """
    source = spec.get("source", "frames")

    if source == "frames":
        dir_name = spec.get("dir", state)
        if not isinstance(dir_name, str) or not dir_name:
            rep.error("%s: dir 应是非空字符串" % state)
            return None

        frames = read_frames(os.path.join(pack, dir_name), rep, state)
        if not frames:
            return None

        dims, kinds = [], set()
        for f in frames:
            head = png_header(f.path)
            if head is None:
                rep.error("%s: %s 不是可读的 PNG" % (state, f.label))
                continue
            dims.append((f.label, head[:2]))
            kinds.add(head[2])

        if not dims:
            return None
        if len({size for _, size in dims}) != 1:
            rep.error("%s: 帧尺寸不一致 %s —— 逐张列出：%s"
                      % (state, sorted({size for _, size in dims}),
                         ", ".join("%s=%dx%d" % (name, *size)
                                   for name, size in dims)))
            return None

        pw, ph = dims[0][1]
        if pw % canvas[0] or ph % canvas[1]:
            rep.error("%s: %dx%d 不是画布 %dx%d 的整数倍"
                      % (state, pw, ph, canvas[0], canvas[1]))
            return None

        sx, sy = pw // canvas[0], ph // canvas[1]
        if sx != sy:
            rep.error("%s: 横纵缩放不一致（%dx vs %dy）" % (state, sx, sy))
            return None

        return frames, (pw, ph), sx, kinds

    if source == "sheet":
        r = read_sheet(pack, spec, state, canvas, rep)
        if r is None:
            return None
        frames, (cw, ch), kind = r
        return frames, (cw, ch), cw // canvas[0], {kind}

    rep.error("%s: source 只认 \"frames\" 或 \"sheet\"，实际 %r"
              % (state, source))
    return None


def load_manifest(pack, rep):
    mpath = os.path.join(pack, "mascot.json")
    if not os.path.isfile(mpath):
        rep.error("没有 mascot.json")
        return None
    try:
        with open(mpath, encoding="utf-8-sig") as f:
            return json.load(f)
    except Exception as exc:
        rep.error("mascot.json 解析失败: %s" % exc)
        return None


def check_manifest(man, rep):
    """返回 canvas 或 None。"""
    if man.get("format") != "erramascot":
        rep.error("format 应为 \"erramascot\"，实际 %r" % (man.get("format"),))
    if man.get("version") != 1:
        rep.error("version 应为 1，实际 %r" % (man.get("version"),))

    c = man.get("canvas")
    if (not isinstance(c, list) or len(c) != 2
            or not all(isinstance(v, int) and not isinstance(v, bool) and v > 0
                       for v in c)):
        rep.error("canvas 应为两个正整数，实际 %r" % (c,))
        return None

    states = man.get("states")
    if not isinstance(states, dict) or not states:
        rep.error("states 缺失或是空的")
        return None

    for name in states:
        if name not in KNOWN_STATES:
            rep.warn("states 里有 %r —— 引擎只认 idle / active，这个不会生效" % name)

    for name in REQUIRED_STATES:
        if name not in states:
            rep.error("缺 %s —— 它是必填的（缺了整包在任何状态下都没画面）" % name)

    return tuple(c)


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("-")]
    quiet = "--quiet" in argv or "-q" in argv

    if len(args) != 1:
        print("用法: python tools/mascot/validate.py <包目录> [--quiet]", file=sys.stderr)
        return 2

    pack = os.path.abspath(args[0])
    rep = Report(quiet)

    if not os.path.isdir(pack):
        print("ERROR: 不是目录: %s" % pack, file=sys.stderr)
        return 1

    rep.say("pack : %s" % pack)
    rep.say()

    man = load_manifest(pack, rep)
    canvas = check_manifest(man, rep) if man else None

    if man:
        rep.say("manifest  name=%r  canvas=%s"
                % (man.get("name"), canvas))
        rep.say()

    scale = None
    scale_state = None

    if man and canvas:
        rep.say("%-8s %-6s %-18s %-12s %s"
                % ("state", "frames", "loop", "png size", "verdict"))

        states = man["states"]
        # idle 先列：它是必填的那个，作者最该先看
        ordered = [s for s in KNOWN_STATES if s in states] + \
                  [s for s in states if s not in KNOWN_STATES]

        for state in ordered:
            spec = states[state]
            if not isinstance(spec, dict):
                rep.error("%s: 应是一个对象" % state)
                continue

            # C++ 在缺少 dir 时用状态名当目录名，这里必须一致，否则同一包
            # 会出现「校验说缺 dir、引擎却读得出来」。
            r = load_clip(pack, spec, state, canvas, rep)
            if r is None:
                continue
            frames, (pw, ph), sx, kinds = r

            if not (kinds & {4, 6}):
                rep.warn("%s: 帧没有 alpha 通道（colour type %s）——"
                         "透明背景会变成黑块" % (state, sorted(kinds)))

            # 第一个读到的状态定下倍率，其余与它比。不能先假定 1：缺 idle 时
            # idle 的帧根本没参与比较，那样会把 2x 报成「与 1x 不同」。
            if scale is None:
                scale, scale_state = sx, state
            elif sx != scale:
                rep.warn("%s: 倍率 %.0fx 与 %s 的 %.0fx 不同 —— 引擎按各自的帧播，"
                         "但切角色时会跳一下大小"
                         % (state, sx, scale_state, scale))

            loop = spec.get("loop", {})
            ok = isinstance(loop, dict) and loop.get("unit") in ("beats", "seconds")
            if not ok:
                rep.warn("%s: loop 缺失或 unit 不是 beats/seconds，"
                         "引擎按 1 拍处理" % state)

            rep.say("%-8s %-6d %-18s %-12s %s"
                    % (state, len(frames),
                       "%s %s" % (loop.get("value"), loop.get("unit")),
                       "%dx%d (%.0fx)" % (pw, ph, sx),
                       "OK"))

        rep.say()
        rep.say("推断交付倍率 scale = %d  （画布 %dx%d -> %dx%d px）"
                % (scale or 1, canvas[0], canvas[1],
                   canvas[0] * (scale or 1), canvas[1] * (scale or 1)))
        rep.say()

        # 把切帧公式演一遍：作者能看见"第几帧在什么时候出现"，
        # 「画了 8 张但只有 1 张被看见」这类问题一眼就出来。
        rep.say("帧选择模拟 —— idx = clamp(floor(phase * 帧数))，phase 从 0 走到 1")
        for state in ordered:
            spec = states[state]
            if not isinstance(spec, dict):
                continue
            # 用同样的读取路径再走一遍（静默版）：sheet 包在这里也要数出
            # 真正的帧数，不能只按目录里几张 PNG 算。
            r = load_clip(pack, spec, state, canvas, Report(quiet=True))
            if r is None:
                continue
            n = len(r[0])
            row = ["#%d" % min(n - 1, int((k / 16.0) * n)) for k in range(17)]
            rep.say("  %-8s n=%-3d %s" % (state, n, "  ".join(row)))
        rep.say()
        rep.say("  （phase 来源：active 取宿主的 frac(ppq)，idle 取自由跑的 2.6 s 计数器）")
        rep.say()

    for m in rep.notes:
        print("  note : %s" % m)
    for m in rep.warns:
        print("  WARN : %s" % m)
    for m in rep.errors:
        print("  ERROR: %s" % m)

    if not rep.quiet:
        print()

    if rep.errors:
        print("VERDICT: FAIL (%d error, %d warn)" % (len(rep.errors), len(rep.warns)))
        return 1
    print("VERDICT: PASS (%d warn)" % len(rep.warns))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
