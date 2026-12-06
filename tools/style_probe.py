#!/usr/bin/env python3
"""样式层体检：配色可读性 + 表面层次 + 强调色负载。

与 tools/ui_audit.py 的分工（别混）：
  ui_audit.py  管「同一个东西画了多少遍、参数是否一致」—— 零件层，圆角/描边/动效。
  style_probe.py 管「看得清吗、层次拉得开吗、颜色是不是太多」—— 样式层，可读性/层次/负载。

两者都只读，不改文件。输出可直接贴进 _notes/docs/UI_STYLE_AUDIT_PLAN.md。

用法：
  python tools/style_probe.py                 # 两套皮肤全查，有 ★ 则退出码 1
  python tools/style_probe.py --skin NeuLight # 只查一套
  python tools/style_probe.py --json          # 机器可读

★ 为什么需要它：2026-11-22 之前从没人量过对比度。目视「有点淡」和「2.18 : 1」之间
  差着一个量级，人眼在浅底上分不出 2.2 和 3.0 —— 必须算。
"""

import argparse
import json
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
THEME_H = os.path.join(REPO, "Source", "ui", "Theme.h")
SKIN_DIR = os.path.join(REPO, "resources", "skins")

# 表面之间用「明度比」而不是 WCAG 对比度：卡片和页面不是文字关系，
# 1.0 表示完全看不出边界。经验线来自实测 —— 1.15 以下基本只能靠阴影。
SURFACE_MIN = 1.15


# ---------------------------------------------------------------- 色度计算
def _srgb_to_lin(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def luminance(rgb):
    r, g, b = (_srgb_to_lin(x) for x in rgb)
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def contrast(a, b):
    la, lb = luminance(a), luminance(b)
    hi, lo = max(la, lb), min(la, lb)
    return (hi + 0.05) / (lo + 0.05)


def parse_hex(s):
    s = s.strip().lstrip("#")
    if len(s) == 8:          # 皮肤文件允许 #AARRGGBB
        s = s[2:]
    if len(s) != 6:
        return None
    try:
        return tuple(int(s[i:i + 2], 16) / 255.0 for i in (0, 2, 4))
    except ValueError:
        return None


# ---------------------------------------------------------------- 取色
def read_skin_file(path):
    """读 .erratheme（JSON）。返回 {槽名: rgb}，只保留能解析成颜色的。"""
    with open(path, encoding="utf-8-sig") as f:
        d = json.load(f)
    out = {}
    for section in ("palette", "editor"):
        for k, v in (d.get(section) or {}).items():
            rgb = parse_hex(v) if isinstance(v, str) else None
            if rgb:
                out[k] = rgb
    for k, v in (d.get("accents") or {}).items():
        # accents 的值是 [base, tip] 两串 —— 两个都要计入负载，
        # 否则皮肤文件报 17 而内置暗色报 34，两套皮肤的「颜色有多少」不可比。
        if isinstance(v, list):
            for i, s in enumerate(v):
                rgb = parse_hex(s) if isinstance(s, str) else None
                if rgb:
                    out[("accent", "%s%s" % (k, "" if i == 0 else "2"))] = rgb
    return out


DARK_RE = re.compile(r'put \(ColorId::(\w+),\s*(0x[0-9a-fA-F]{8})\)')


def read_builtin_dark():
    """从 Theme.h 抽内置皮肤（暗色）的默认表。"""
    with open(THEME_H, encoding="utf-8") as f:
        text = f.read()
    out = {}
    for name, hexv in DARK_RE.findall(text):
        rgb = parse_hex(hexv[2:] if len(hexv) == 10 else hexv)
        if not rgb:
            continue
        # accent 归一组成 base（accents 在皮肤文件里是 [base, tip]，内置表里是两条 put）。
        # 不归组会导致暗色皮肤的强调色负载被统计成 0 —— 上一版就报了这个假 0。
        if name.startswith("accent"):
            out[("accent", name)] = rgb
        else:
            out[name] = rgb
    return out


def read_accent_names():
    """ColorId 里 accent* 的组名，用来数「一组基色+一个 tip」的负载。"""
    with open(THEME_H, encoding="utf-8") as f:
        text = f.read()
    m = re.search(r"enum class ColorId[^{]*\{(.*?)\n\s*count", text, re.S)
    if not m:
        return []
    # 注意排除注释里的分区名 `// ---- accents ----`：它会命中 accent\w+，
    # 把组数从 17 虚报成 18。2026-11-22 实测过这个偏差。
    names = re.findall(r"\b(accent\w+?)(2)?\b", m.group(1))
    return sorted({a for a, _ in names if a != "accents"})


# ---------------------------------------------------------------- 检查项
TEXT_ROLES = [
    # (显示名, 前景槽, 背景槽, WCAG 阈值)
    # 4.5 = 正文级；3.0 = 大字号/非文字图形
    ("bodyText / pageBg",     "bodyText",    "pageBg",  4.5),
    ("bodyText / cardBg",     "bodyText",    "cardBg",  4.5),
    ("bodyText / fieldBg",    "bodyText",    "fieldBg", 4.5),
    ("headingText / headingBg", "headingText", "headingBg", 4.5),
    ("offText / pageBg",      "offText",     "pageBg",  4.5),
    ("offText / cardBg",      "offText",     "cardBg",  4.5),
    ("offText / fieldBg",     "offText",     "fieldBg", 4.5),
    ("offText / plotBg",      "offText",     "plotBg",  4.5),
    ("body(分隔线) / pageBg",   "body",        "pageBg",  3.0),
    ("danger / pageBg",       "danger",      "pageBg",  4.5),
    ("minor / pageBg",        "minor",       "pageBg",  4.5),
]

SURFACES = ["cardBg", "widgetBg", "headingBg", "fieldBg", "fieldBgDeep", "plotBg", "textBg"]


def check(name, pal):
    rows, fails = [], 0
    for label, fg, bg, need in TEXT_ROLES:
        if fg not in pal or bg not in pal:
            continue
        v = contrast(pal[fg], pal[bg])
        ok = v >= need
        fails += 0 if ok else 1
        rows.append({"pair": label, "ratio": round(v, 2), "need": need, "ok": ok})

    surf = []
    base = pal.get("pageBg")
    for s in SURFACES:
        if s in pal and base:
            v = contrast(pal[s], base)
            surf.append({"surface": s, "vs_page": round(v, 3),
                         "ok": v >= SURFACE_MIN, "delta_pct": round((v - 1) * 100)})

    acc = [v for k, v in pal.items() if isinstance(k, tuple) and k[0] == "accent"]
    return {"skin": name, "text": rows, "surface": surf,
            "text_fails": fails,
            "surface_weak": sum(1 for s in surf if not s["ok"]),
            "accent_slots": len(acc),
            "accent_min_on_page": round(min((contrast(c, base) for c in acc), default=0), 2)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--skin", help="只查这一套（文件名不含扩展名，如 NeuLight）")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()

    skins = {}
    if os.path.isdir(SKIN_DIR):
        for fn in sorted(os.listdir(SKIN_DIR)):
            if fn.endswith(".erratheme"):
                n = fn[: -len(".erratheme")]
                if args.skin and n != args.skin:
                    continue
                try:
                    skins[n] = read_skin_file(os.path.join(SKIN_DIR, fn))
                except Exception as e:
                    print("skip %s: %s" % (fn, e), file=sys.stderr)
    if not args.skin:
        d = read_builtin_dark()
        if d:
            skins.setdefault("builtin-dark", d)

    if not skins:
        print("没找到皮肤（%s 与 Theme.h 默认表都没读到）" % SKIN_DIR)
        return 2

    results = [check(n, p) for n, p in skins.items()]
    accents_declared = len(read_accent_names())

    if args.json:
        print(json.dumps({"skins": results, "accent_groups_declared": accents_declared},
                         ensure_ascii=False, indent=2))
    else:
        for r in results:
            print("=" * 62)
            print("皮肤 %s    强调色槽 %d    声明组数 %d"
                  % (r["skin"], r["accent_slots"], accents_declared))
            print("=" * 62)
            print("\n[文字可读性]  WCAG，正文 4.5 / 图形 3.0")
            print("  %-26s %-7s %-5s %s" % ("组合", "实测", "阈值", "判定"))
            for t in r["text"]:
                print("  %-26s %-7.2f %-5.1f %s"
                      % (t["pair"], t["ratio"], t["need"], "OK" if t["ok"] else "★不达标"))
            print("\n[表面层次]  卡片/页面明度比，低于 %.2f 基本只能靠阴影" % SURFACE_MIN)
            for s in r["surface"]:
                print("  %-14s vs pageBg  %.3f  (+%d%%)  %s"
                      % (s["surface"], s["vs_page"], s["delta_pct"],
                         "OK" if s["ok"] else "★过弱"))
            print("\n[色彩负载]")
            print("  强调色槽 %d 个，最低在 pageBg 上的对比度 %.2f"
                  % (r["accent_slots"], r["accent_min_on_page"]))
            print()
            print("小结：文字不达标 %d 项，表面过弱 %d 项"
                  % (r["text_fails"], r["surface_weak"]))

    bad = any(r["text_fails"] or r["surface_weak"] for r in results)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
