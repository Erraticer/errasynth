#!/usr/bin/env python3
"""ErraSynth UI 一致性审计 —— 去 AI 味的验收工具。

把 _notes/docs/UI_DE_AI_PLAN.md 里的指标变成可复现的数字。每批改动前后各跑一次，
对比输出而不是靠感觉判断"是否更整齐"。

用法：
    python tools/ui_audit.py                 # 全量报告
    python tools/ui_audit.py --json          # 机器可读
    python tools/ui_audit.py --baseline      # 只打印可对比的关键数字

退出码：达标 0，未达标 1（方便挂在 CI / 脚本里）。
"""

import argparse
import json
import os
import re
import sys

SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Source", "ui")

# 圆角逐个提取。fill/draw 都收，但取参位置不同：
#   fillRoundedRectangle (rect, corner)                  -> [1]
#   fillRoundedRectangle (x, y, w, h, corner)            -> [4]
#   drawRoundedRectangle (rect, corner, thickness)       -> [1]  <- 最后一个是线宽，不能取
#   drawRoundedRectangle (x, y, w, h, corner, thickness) -> [4]  <- 同理
# 规则统一成"紧跟矩形参数之后的那一个"。上一版取 args[-1]，把线宽当圆角，虚增出一堆 1.0。
RR_CALL = re.compile(r"\b(?:fill|draw)RoundedRectangle\s*\(")
NUM_LITERAL = re.compile(r"^[0-9]+(?:\.[0-9]+)?$")

# 描边线宽。PathStrokeType(w) 的第一个参数就是线宽，位置固定，不会有歧义。
# 现行 1.0/1.2/1.25/1.3/1.4/1.6 六种"1 点几"并存 —— 150% 缩放下变成
# 1.5/1.8/1.875/1.95/2.1 物理像素，抗锯齿后同屏的线明暗不一。
STROKE = re.compile(r"PathStrokeType\s*\(\s*([0-9.]+)")

# 角色判定：这两组是 _notes/docs/UI_DE_AI_PLAN.md §2.3 / §6.4 定的目标
TARGET_RADII = {0.0, 3.0, 6.0}
TARGET_STROKES = {1.0, 1.4, 3.0}
TARGET_MAX_DISTINCT = 3


def read_tree():
    """返回 [(filename, text)]，只扫 Source/ui 下的 .h/.cpp。"""
    out = []
    if not os.path.isdir(SRC):
        sys.exit("找不到 Source/ui，请在仓库根目录执行，或确认路径")
    for name in sorted(os.listdir(SRC)):
        if not name.endswith((".h", ".cpp")):
            continue
        with open(os.path.join(SRC, name), encoding="utf-8", errors="replace") as f:
            out.append((name, f.read()))
    return out


def split_args(text, start):
    """从 start（左括号后一位）开始，按括号深度切出顶层实参。"""
    depth = 0
    args, cur = [], []
    i = start
    while i < len(text):
        ch = text[i]
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            if depth == 0:
                args.append("".join(cur))
                return args
            depth -= 1
        elif ch == "," and depth == 0:
            args.append("".join(cur))
            cur = []
            i += 1
            continue
        cur.append(ch)
        i += 1
    return args


def strip_f(s):
    s = s.strip()
    if s.endswith("f") and not s.endswith("off"):
        s = s[:-1]
    return s.strip()


def corner_arg(args):
    """按调用形态取圆角实参的下标；取不到返回 None。"""
    n = len(args)
    if n in (2, 3):      # (rect, corner[, thickness])
        return 1
    if n in (5, 6):      # (x, y, w, h, corner[, thickness])
        return 4
    return None


def collect_radii(tree):
    """返回 (字面量圆角列表, 非字面量调用数, 总调用数)。"""
    literals, variable, total = [], 0, 0
    for name, text in tree:
        for m in RR_CALL.finditer(text):
            total += 1
            args = split_args(text, m.end())
            idx = corner_arg(args)
            if idx is None or idx >= len(args):
                continue
            last = strip_f(args[idx])
            if NUM_LITERAL.match(last):
                literals.append((float(last), name))
            else:
                variable += 1
    return literals, variable, total


def collect_strokes(tree):
    """返回线宽 -> 次数。PathStrokeType 的首参就是线宽。"""
    hist = {}
    for _, text in tree:
        for m in STROKE.finditer(text):
            try:
                w = float(m.group(1))
            except ValueError:
                continue
            hist[w] = hist.get(w, 0) + 1
    return hist


def count_theme_tokens(tree):
    tok = hard = 0
    for _, text in tree:
        tok += len(re.findall(r"\btheme::[A-Za-z_]\w*", text))
        tok += len(re.findall(r"\bostheme::[A-Za-z_]\w*", text))
        hard += len(re.findall(r"juce::Colour\s*\(\s*(?:0x|0X|[0-9])", text))
    return tok, hard


def count_layout(tree):
    total = lit = 0
    for _, text in tree:
        total += len(re.findall(r"\bsetBounds\b", text))
        lit += len(re.findall(r"\bsetBounds\s*\(\s*-?[0-9]", text))
    return total, lit


def count_motion(tree):
    """补间动画的痕迹。0 表示全靠瞬时跳变（去 AI 味的主战场）。"""
    hits = 0
    for _, text in tree:
        hits += len(re.findall(r"\bease(?:Out|In)\w*", text))
        hits += len(re.findall(r"\bstruct\s+\w*Eas\w*", text))
        hits += len(re.findall(r"std::pow\s*\(\s*\w+\s*,\s*3\.0f", text))
        hits += len(re.findall(r"t\s*\*\s*t\s*\*\s*t", text))
    return hits


def count_roles(tree):
    """角色标注：圆角收敛的进度指标，代替"把 4 全改成 3"式假收敛。

    Corner::X  说的是"这个形状是什么角色"，Shapes.h 里的常量说的是几何。
    两者都在时，一个圆角值才不是手感而是决定；两个都为零而圆角种数在降，
    基本可以断定是 sed 式替换。

    只数**调用点**：注释掉的行先剔掉，NeuStyle.h / Shapes.h 自己的实现也剔掉，
    否则写一句解释就涨一个数，指标立刻变成自欺。
    """
    explicit = 0
    shapes = 0
    for name, text in tree:
        if name in ("NeuStyle.h", "Shapes.h"):
            continue
        code = "\n".join(line.split("//", 1)[0] for line in text.splitlines())
        explicit += len(re.findall(r"Corner::(?:Chip|Card|Pill|Square)", code))
        shapes += len(re.findall(r"osui::shapes::", code))
    return explicit, shapes


def per_file_rr(tree):
    rows = []
    for name, text in tree:
        n = len(RR_CALL.findall(text))
        if n:
            rows.append((name, n, text.count("\n") + 1))
    return sorted(rows, key=lambda r: -r[1])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--json", action="store_true", help="输出 JSON")
    ap.add_argument("--baseline", action="store_true", help="只输出关键数字")
    args = ap.parse_args()

    tree = read_tree()
    literals, variable, total = collect_radii(tree)
    tok, hard = count_theme_tokens(tree)
    bounds_total, bounds_lit = count_layout(tree)
    motion = count_motion(tree)
    role_explicit, role_shapes = count_roles(tree)

    hist = {}
    for v, _ in literals:
        hist[v] = hist.get(v, 0) + 1
    distinct = sorted(hist)
    style_ok = set(distinct) <= TARGET_RADII and len(distinct) <= TARGET_MAX_DISTINCT

    strokes = collect_strokes(tree)
    s_distinct = sorted(strokes)
    stroke_ok = set(s_distinct) <= TARGET_STROKES and len(s_distinct) <= TARGET_MAX_DISTINCT

    report = {
        "radius_distinct": len(distinct),
        "radius_histogram": {("%g" % k): hist[k] for k in distinct},
        "radius_literal_calls": len(literals),
        "radius_variable_calls": variable,
        "rounded_rect_total": total,
        "stroke_distinct": len(s_distinct),
        "stroke_histogram": {("%g" % k): strokes[k] for k in s_distinct},
        "theme_tokens": tok,
        "hardcoded_colours": hard,
        "setbounds_total": bounds_total,
        "setbounds_literal": bounds_lit,
        "motion_implementations": motion,
        "role_explicit": role_explicit,
        "role_shapes_refs": role_shapes,
        "style_target_met": style_ok,
        "stroke_target_met": stroke_ok,
    }

    if args.json:
        print(json.dumps(report, ensure_ascii=False, indent=2))
        return 0 if (style_ok and stroke_ok) else 1

    if args.baseline:
        print("%-26s %s" % ("圆角取值种数 (目标<=3)", len(distinct)))
        print("%-26s %s" % ("写死圆角调用数", len(literals)))
        print("%-26s %s" % ("描边线宽种数 (目标<=3)", len(s_distinct)))
        print("%-26s %s" % ("补间动画实现数", motion))
        print("%-26s %s" % ("theme 令牌引用", tok))
        print("%-26s %s" % ("硬编码颜色", hard))
        return 0 if (style_ok and stroke_ok) else 1

    print("ErraSynth UI 一致性审计   来源: Source/ui")
    print("=" * 58)

    print("\n[1] 圆角取值分布")
    for v in distinct:
        bar = "#" * min(40, hist[v])
        print("   %-6g %3d  %s" % (v, hist[v], bar))
    print("   种数 %d   写死调用 %d   传变量调用 %d   总计 %d"
          % (len(distinct), len(literals), variable, total))
    print("   目标 <= %d 种 (0 / 3 / 6)，当前 %s"
          % (TARGET_MAX_DISTINCT, "达标" if style_ok else "未达标"))

    print("\n[2] 描边线宽分布")
    for w in s_distinct:
        bar = "#" * min(40, strokes[w])
        print("   %-6g %3d  %s" % (w, strokes[w], bar))
    print("   种数 %d   目标 <= %d 种 (1.0 / 1.4 / 3.0)，当前 %s"
          % (len(s_distinct), TARGET_MAX_DISTINCT, "达标" if stroke_ok else "未达标"))

    print("\n[3] 自绘密度 (fill/drawRoundedRectangle 次数 / 文件行数)")
    for name, n, lines in per_file_rr(tree)[:8]:
        print("   %-34s %3d / %5d 行" % (name, n, lines))

    print("\n[4] 颜色体系")
    print("   theme/ostheme 令牌引用 %d   硬编码 juce::Colour %d" % (tok, hard))

    print("\n[5] 布局硬编码")
    print("   setBounds %d 处，其中写死数字坐标 %d 处" % (bounds_total, bounds_lit))

    print("\n[6] 动效")
    print("   补间动画实现 %d 处 %s"
          % (motion, "" if motion else "  <- 0 表示全靠瞬时跳变，见文档 §4"))

    print("\n[7] 圆角角色标注（收敛的真进度，代替 sed 式假收敛）")
    print("   Corner:: 显式角色 %d 处   osui::shapes:: 引用 %d 处" % (role_explicit, role_shapes))
    print("   种数在降而这两项不涨 ⇒ 大概率是把数字改小了，不是把角色定下来了")

    print("\n" + "=" * 58)
    if style_ok and stroke_ok:
        print("圆角与描边均达标")
        return 0
    if not style_ok:
        print("圆角未达标，详见 _notes/docs/UI_DE_AI_PLAN.md §2.3")
    if not stroke_ok:
        print("描边未达标，详见 _notes/docs/UI_DE_AI_PLAN.md §6.4")
    return 1


if __name__ == "__main__":
    sys.exit(main())
