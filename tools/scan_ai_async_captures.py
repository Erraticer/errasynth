"""Every callAsync in the UI must own everything it touches.

The rule
--------
`MessageManager::callAsync` puts a callable on the message queue and returns.
The callable runs later - possibly long after the thread that posted it is
gone, and after the component it came from has been destroyed. So a lambda
handed to it may only capture:

  * a `SafePointer` instead of `this`  (value, re-checked at run time), and
  * values it owns (copies, `shared_ptr`, `std::function` by value).

Anything else is a dangling reference waiting for a particular timing:

  * `[this]`            - the page dies, the lambda still runs: use-after-free
  * `[&x]` / `[&]`      - the stack frame dies, the lambda still runs
  * `[=]`               - C++17 still captures `this` by value here, so `[=]`
                          is `[this]` with the danger hidden

Why a script rather than a review
---------------------------------
On 2026-10-28 this exact shape was found in `runGeneration`: `[this, &r,
&stem, &failed, &done]`, the only one of eight callAsync sites in AiPage.h
that did not use SafePointer - and closing the window during a generation
turn read a destroyed page and a destroyed FxBridge::Result. The seven
neighbours were correct, one of them with a comment explaining precisely
this hazard ("waiting for a thread is not the same as cancelling what it has
already sent"). That is the argument for a mechanical check: the mistake is
invisible next to seven correct copies of the same line.

Usage
-----
    python tools/scan_ai_async_captures.py            # Source/ui - the rule below
    python tools/scan_ai_async_captures.py --all      # whole Source, for a survey

Scope, and why it is not "all of Source"
----------------------------------------
`Source/ControlServer_*.cpp` uses a different shape on purpose: a request
handler posts to the message thread and then *waits* for it, holding its own
stack frame alive with a `done` flag. A reference capture is legitimate there
precisely because the frame cannot die before the callback has run - that is
what the wait buys. Judging those by the rule below would report eight
call sites that are not wrong, and a check that cries wolf is a check nobody
reads. They are worth their own audit (`threadShouldExit()` inside those waits
is the interesting question), but that is a different rule, not this one.

Exit code 0 when every site is safe, 1 otherwise, so it can gate a build.
"""

import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CALL = re.compile(r"MessageManager::callAsync\s*\(")

# `this` as a whole word, but not `.this` inside something else and not the
# `this` of `SafePointer (this)`. The SafePointer case is handled separately.
THIS = re.compile(r"(?<![\w.>])this(?![\w])")
REF_CAPTURE = re.compile(r"(?:^|,)\s*&\s*\w")
BARE_AMP = re.compile(r"^\s*&\s*(?:,|$)")


def capture_list(text, start):
    """The capture list of the lambda that begins at `start`, or None.

    None means the call was handed a named callable (`callAsync (post)`), which
    this check cannot see into - the caller is expected to have built it safely.
    """
    i = start
    while i < len(text) and text[i] in " \t\r\n":
        i += 1

    if i >= len(text) or text[i] != "[":
        return None

    depth = 0
    begin = i
    while i < len(text) and i - begin < 800:
        if text[i] == "[":
            depth += 1
        elif text[i] == "]":
            depth -= 1
            if depth == 0:
                return text[begin : i + 1]
        i += 1

    return text[begin : begin + 800]  # unbalanced: report it as-is


def judge(path, line_no, captures):
    # Judge the inside of the brackets; the brackets themselves are structure.
    inner = captures
    if inner.startswith("[") and inner.endswith("]"):
        inner = inner[1:-1]

    problems = []

    has_safe = "SafePointer" in inner
    has_this = THIS.search(inner) is not None
    has_ref = REF_CAPTURE.search(inner) is not None or BARE_AMP.match(inner) is not None
    has_default = re.match(r"^\s*=\s*(?:,|$)", inner) is not None

    if has_default:
        problems.append("`[=]` still captures this in C++17 - name what you need")
    if has_this and not has_safe:
        problems.append("captures this without SafePointer - the page can be gone")
    if has_ref:
        problems.append("captures a reference - the frame can be gone")

    return problems


def scan(path):
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        text = f.read()

    results = []
    for m in CALL.finditer(text):
        captures = capture_list(text, m.end())
        line_no = text.count("\n", 0, m.start()) + 1

        if captures is None:
            results.append((line_no, None, []))
            continue

        results.append((line_no, captures, judge(path, line_no, captures)))

    return results


def self_test():
    """The shapes this check exists to tell apart, so it can be trusted.

    The third case is the one that shipped: it is what `runGeneration` looked
    like before 2026-10-28, and it has to come back as three separate problems
    (`this`, the references, and through them the two stack atomics).
    """
    cases = [
        ("[safe = juce::Component::SafePointer<AiPage> (this)]", 0),
        ("[safe = juce::Component::SafePointer (this)]", 0),
        ("[landing, file, name]", 0),
        ("[this]", 1),
        ("[this, &r, &stem, &failed, &done]", 2),
        ("[&]", 1),
        ("[&frame]", 1),
        ("[=]", 1),
    ]

    bad = 0
    for captures, expected in cases:
        got = len(judge("self-test", 0, captures))
        ok = got == expected
        bad += 0 if ok else 1
        print("  %s  %-52s problems=%d (want %d)"
              % ("ok  " if ok else "FAIL", captures, got, expected))

    print("\nself-test: %d cases, %d wrong" % (len(cases), bad))
    return 0 if bad == 0 else 1


def main():
    if "--self-test" in sys.argv:
        return self_test()

    thorough = "--all" in sys.argv
    roots = [os.path.join(ROOT, "Source")] if thorough else [os.path.join(ROOT, "Source", "ui")]

    files = []
    for root in roots:
        for dirpath, _, names in os.walk(root):
            for n in names:
                if n.endswith((".h", ".cpp")):
                    files.append(os.path.join(dirpath, n))

    checks = 0
    fails = 0
    skipped = 0

    for path in sorted(files):
        for line_no, captures, problems in scan(path):
            rel = os.path.relpath(path, ROOT).replace("\\", "/")

            if captures is None:
                skipped += 1
                print("  note  %s:%d  named callable, not inspected" % (rel, line_no))
                continue

            checks += 1
            if problems:
                fails += 1
                print("  FAIL  %s:%d  %s" % (rel, line_no, captures.strip()))
                for p in problems:
                    print("        %s" % p)

    print("\nchecks=%d fail=%d  (named callables not inspected: %d)" % (checks, fails, skipped))
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
