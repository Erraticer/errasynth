"""Find DSP capabilities Vital declares but never wires up.

For every effect/filter processor, read the Input enum and count how often each
slot name appears across the whole source tree. A slot that appears only in its
own declaration is dead code: the DSP never reads it, so a converter cannot use
it and no parameter exists for it. Those are the cheapest things to turn into
real, mappable controls.
"""
import re
import glob
import sys

ROOT = sys.argv[1] if len(sys.argv) > 1 else "D:/vital"
files = (glob.glob(ROOT + "/src/**/*.h", recursive=True)
         + glob.glob(ROOT + "/src/**/*.cpp", recursive=True))
print("scanned %d files under %s" % (len(files), ROOT))

body = ""
for f in files:
    try:
        body += open(f, encoding="utf-8", errors="ignore").read() + "\n"
    except OSError:
        pass

rows = []
dirs = ["src/synthesis/effects", "src/synthesis/filters", "src/synthesis/modules"]
for d in dirs:
    for h in glob.glob(ROOT + "/" + d + "/*.h"):
        try:
            src = open(h, encoding="utf-8", errors="ignore").read()
        except OSError:
            continue
        for m in re.finditer(r"enum\s*\{([^}]*)\}", src):
            names = [n.strip() for n in m.group(1).split(",")]
            names = [n for n in names if re.match(r"^k[A-Z]", n)]
            if len(names) < 4:
                continue
            for n in names:
                if n in ("kNumInputs", "kNumOutputs"):
                    continue
                c = len(re.findall(r"\b" + re.escape(n) + r"\b", body))
                rows.append((c, h.split("/")[-1], n))

rows.sort()
print()
print("%-6s %-26s %s" % ("uses", "file", "slot"))
print("-" * 56)
for c, f, n in rows:
    if c <= 2:
        print("%-6d %-26s %s" % (c, f, n))
print()
print("total slots scanned: %d, dead (<=2 uses): %d"
      % (len(rows), sum(1 for r in rows if r[0] <= 2)))
