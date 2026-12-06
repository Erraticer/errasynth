#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""校验 SAMPLER_ZONE_PLAN.md 里每一条 `文件:行` 引用是否还站得住。

这个仓库有一条硬规矩：设计文档里的引用必须是**能被机器校验**的。文档里的
`sample_source.cpp:329-337` 这类写法有几十条，而它们会随每一次上游同步整体漂移
（本项目已经因此吃过亏：文档说"未做"、代码其实早就落地了）。这个脚本把那句规矩
变成一条能跑的命令。

三种检查，强度递减的是可信度、不是价值
--------------------------------------
1. **文件在**。引用解析得到一个真实存在的文件。
2. **行在**。`a..b` 落在该文件的行数范围内，且 a <= b。单行引用就是 a == b。

   1 和 2 是**硬失败**（退出码 1）。机器可以铁证这两条，没有解释余地。

3. **话还对得上**。引用左边最近那一个"像名字"的反引号片段里的标识符词
   （`kNoteCount`、`setEdit`），至少有一个要出现在被引用的那几行里。

   写引用的人本来就把被引的东西的名字写在旁边（"` kNoteCount`（`sample_module.cpp:40-42`）"），
   所以这一条**不需要给文档加任何新标记**。当上游把代码挪走、而引用还指着旧行号时，
   那几行里就找不到这个名字了 —— 这正是要抓的那种漂移。

   **但它是启发式，所以默认只报「可疑」不判失败**，`--strict` 才把它算进去。理由是
   实测出来的：名字完全可能写在更远处（隔了一句话、或写在上一行），这时它会误报。
   第一版更糟 —— 它把反引号里的**任何**内容都当期望名，于是
   `poly_int length = audio_length;` 和 `` ` 写在 ` ``（中文叙述）都成了"那几行里
   应该有的字"，四十条引用里二十多条被判漂移，而抽查下来一条都没漂。名字和"内容"
   不是一回事，收紧到标识符形状之后剩下的可疑条目抽查全部为真。

   正文里一个标识符形状的反引号都没有的引用，第 3 条无从施加，只做 1、2 两条。
   这类条数**单独报出来** —— 一个跑过就说 OK、但九成条目只查了"文件在"的脚本，
   是在给人安全感而不是给证据。

用法
----
    python scripts/_zone_refs_check.py                      # 校验默认文档
    python scripts/_zone_refs_check.py -v                   # 逐条打印
    python scripts/_zone_refs_check.py --strict             # 可疑也算失败
    python scripts/_zone_refs_check.py docs/别的.md          # 换一份文档

退出码：硬失败 0 条（且 `--strict` 下可疑 0 条）为 0，否则 1。
"""
import argparse
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VITAL = "D:/vital/src"

#  引用长什么样：可选的路径前缀 + 文件名 + `.扩展名` + `:行` 或 `:起-止`。
#  前面的负向断言挡住 `http://x:80/y` 这类，以及 `a.py:12` 被从中间切开。
REF = re.compile(
    r"(?<![\w/\\-])"
    r"([A-Za-z0-9_][A-Za-z0-9_./\\-]*\.(?:h|hpp|c|cpp|cc|py|md|ps1|sh|json|txt))"
    r":(\d+)(?:[-\u2013](\d+))?")

#  反引号里的标识符，取引用左边那一小段里的 —— 写引用的人把名字放在这里。
IDENT = re.compile(r"`([^`\n]{2,60})`")

#  从一段反引号内容里挑"标识符形状的词"。这一层过滤是被实测逼出来的：第一版把
#  反引号里的**任何**内容都当成期望名，于是 `poly_int length = audio_length;`
#  和 `` ` 写在 ` ``（中文叙述被反引号框住）都成了"第 482 行里应该有的一串字"，
#  四十条引用里二十多条被判漂移，而其实一条都没漂。名字和"内容"不是一回事。
WORD = re.compile(r"[A-Za-z_][A-Za-z0-9_]{2,}")

#  这几个词在哪儿都有，拿它们当期望名等于没查。
STOP = {"std", "const", "constexpr", "static", "return", "void", "int", "float",
        "bool", "auto", "size", "true", "false", "nullptr", "include", "define",
        "struct", "class", "enum", "namespace", "using", "template", "typename",
        "public", "private", "protected", "inline", "override", "virtual"}


def has_cjk(s):
    return any("\u4e00" <= ch <= "\u9fff" for ch in s)


def proximate_names(line, col):
    """引用左边最近那一个"像名字"的反引号片段里的标识符词。

    往回找，跳过：中文叙述（被反引号框住的整句）、以及**引用自己**（一行里有两
    条引用时，前一条的文本就在后一条左边，它不是名字）。找到第一个像样的就停。
    都没有则返回 None —— 那说明这一处引用旁边没给名字，第 3 条无从施加。
    """
    for m in reversed(list(IDENT.finditer(line[:col]))):
        span = m.group(1)
        if has_cjk(span) or REF.search(span):
            continue
        words = [w for w in WORD.findall(span) if w.lower() not in STOP]
        if words:
            return words[-2:]          # 最近的词最可能就是在说这一处
    return None

#  裸文件名去哪里找。顺序无关紧要：先按候选逐个试，命中唯一即算解析成功；
#  多个命中才算歧义（那时要求引用里带了路径片段来消歧）。
ROOTS = ["Source", "Source/ui", "tools", "scripts", "docs",
         VITAL, VITAL + "/synthesis", VITAL + "/synthesis/modules",
         VITAL + "/synthesis/producers", VITAL + "/synthesis/framework",
         VITAL + "/synthesis/processors", VITAL + "/common"]


def norm(p):
    """把 `/d/vital/...` 这种 unix 写法的盘符还原成 `D:/...`。"""
    p = p.replace("\\", "/")
    m = re.fullmatch(r"/([A-Za-z])/(.*)", p)
    if m:
        return m.group(1).upper() + ":/" + m.group(2)
    return p


def rel(p):
    """相对仓库根，跨盘符时原样返回（引擎在 D: 上，仓库在 C: 上）。"""
    try:
        return os.path.relpath(p, REPO).replace("\\", "/")
    except ValueError:
        return norm(os.path.abspath(p))


def build_index():
    """basename -> [绝对路径, ...]，扫 ROOTS 下所有源文件。

    按 basename 索引，是因为文档里大量引用是裸文件名（`Visualisers.h:4118`）——
    写全路径的地方也有，但那是少数。索引把"这个文件在哪"这件事一次算清，
    之后每条引用都是查表。

    ROOTS 之间是包含关系的（`Source` 装得下 `Source/ui`，`D:/vital/src` 装得下
    它的每个子目录），所以同一个文件会被走两遍 —— 用集合去重，而不是让
    "同一个文件出现两次"冒充成"有两个同名文件"。第一版就是栽在这里：四十条
    引用里有三十七条被报成"有 3 个同名文件，引用没带够路径"。
    """
    index = {}
    seen = {}
    for root in ROOTS:
        base = norm(root)
        if not os.path.isabs(base):
            base = os.path.join(REPO, base)
        if not os.path.isdir(base):
            continue
        for dirpath, dirnames, filenames in os.walk(base):
            #  构建产物与缓存不进索引，避免同名的副本把唯一命中搅成歧义。
            dirnames[:] = [d for d in dirnames
                           if d not in ("__pycache__", ".git", "node_modules",
                                        "build", "artefacts", "_zt_out")]
            for fn in filenames:
                if os.path.splitext(fn)[1].lower() not in (
                        ".h", ".hpp", ".c", ".cpp", ".cc", ".py", ".md",
                        ".ps1", ".sh", ".json", ".txt"):
                    continue
                full = os.path.abspath(os.path.join(dirpath, fn))
                key = os.path.normcase(full)
                #  去重判据用 normcase，存下来的仍是原始大小写 —— 打印出来的
                #  路径要是真的那个，不能是被 normcase 改小的那个。
                if key in seen:
                    continue
                seen[key] = full
                index.setdefault(fn, []).append(full)
    return {k: sorted(v) for k, v in index.items()}


def resolve(ref_path, index):
    """把引用里的路径解析成一个文件；返回 (路径, 备注) 或 (None, 原因)。"""
    cand = norm(ref_path)

    #  带路径的引用：先按"相对仓库"和"相对 vital"直接拼，拼不出来再退回 basename。
    if "/" in cand:
        for base in (REPO, os.path.dirname(VITAL), VITAL):
            p = os.path.normpath(os.path.join(base, cand))
            if os.path.isfile(p):
                return p, ""

    hits = index.get(os.path.basename(cand), [])
    if len(hits) == 1:
        return hits[0], ""
    if not hits:
        return None, "找不到文件"
    #  多个同名：用引用里带的路径片段消歧（`framework/common.h` 之于 `common.h`）。
    tail = "/" + cand.lstrip("./").replace("\\", "/")
    narrowed = [h for h in hits
                if norm(h).endswith(tail) or tail.strip("/") in norm(h)]
    if len(narrowed) == 1:
        return narrowed[0], ""
    return None, "有 %d 个同名文件，引用没带够路径（%s）" % (
        len(hits), ", ".join(rel(h) for h in hits[:4]))


def check(doc, index, verbose, strict):
    with open(doc, "r", encoding="utf-8", errors="replace") as fh:
        text = fh.read()
    lines = text.splitlines()

    rows = []                  # (行号, 引用文本, 状态, 说明)
    weak = 0
    for lineno, line in enumerate(lines, 1):
        for m in REF.finditer(line):
            whole = m.group(0)
            ref_path, a, b = m.group(1), int(m.group(2)), m.group(3)
            b = int(b) if b else a

            path, why = resolve(ref_path, index)
            if path is None:
                rows.append((lineno, whole, "BAD", why))
                continue

            with open(path, "r", encoding="utf-8", errors="replace") as fh:
                body = fh.read().splitlines()

            if a < 1 or b < a or b > len(body):
                rows.append((lineno, whole, "BAD",
                             "行号 %d-%d 越界（该文件共 %d 行）"
                             % (a, b, len(body))))
                continue

            names = proximate_names(line, m.start())
            if not names:
                weak += 1
                rows.append((lineno, whole, "OK", "只校到第 2 条（正文没给名字）"))
                continue

            chunk = "\n".join(body[a - 1:b])
            hit = [n for n in names if n in chunk]
            if hit:
                rows.append((lineno, whole, "OK",
                             "对上了 %s" % ", ".join("`%s`" % h for h in hit)))
            else:
                rows.append((lineno, whole, "SUSPECT",
                             "第 %d-%d 行里没有 %s —— 引用可能漂了"
                             % (a, b, " 也没有".join("`%s`" % n for n in names))))

    print("文档 %s：%d 行，%d 条引用"
          % (rel(doc), len(lines), len(rows)))
    print()

    for lineno, whole, status, why in rows:
        if status != "OK" or verbose:
            print("  %-7s %s:%d  %s   %s"
                  % (status, os.path.basename(doc), lineno, whole, why))

    bad = [r for r in rows if r[2] == "BAD"]
    suspect = [r for r in rows if r[2] == "SUSPECT"]
    strong = len(rows) - weak - len(bad) - len(suspect)
    print()
    print("  第 1/2 条（文件在、行号在）  ： %d 过 / %d 不过"
          % (len(rows) - len(bad), len(bad)))
    print("  第 3 条（话还对得上）        ： %d 过 / %d 可疑 / %d 无从施加"
          % (strong, len(suspect), weak))
    print()
    print("  只有第 1/2 条是**硬失败**：文件没了、行号越界，机器可以铁证。")
    print("  第 3 条是启发式 —— 它读引用左边最近一个像名字的反引号片段，"
          "再问那几行里有没有这个词。")
    print("  它会有假报警（名字本来就写在更远处），所以默认只报可疑、不算失败；"
          "`--strict` 可以把可疑也变成失败。")
    if weak:
        print("  另有 %d 条旁边根本没给名字，只证明「文件在、行号没越界」，"
              "证明不了「指的还是那件事」。" % weak)

    return 1 if (bad or (strict and suspect)) else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("doc", nargs="?", default=os.path.join(
        REPO, "docs", "SAMPLER_ZONE_PLAN.md"),
        help="要校验的文档（默认 _notes/docs/SAMPLER_ZONE_PLAN.md）")
    ap.add_argument("-v", "--verbose", action="store_true",
                    help="每条都打印，不只打印不过的")
    ap.add_argument("--strict", action="store_true",
                    help="把第 3 条的可疑也算失败（默认只报出来）")
    args = ap.parse_args()

    index = build_index()
    if not index:
        print("解析不出任何文件 —— ROOTS 全都不存在，这个检查没有意义")
        return 2
    return check(args.doc, index, args.verbose, args.strict)


if __name__ == "__main__":
    sys.exit(main())
