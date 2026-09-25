"""The Bode defaults Serum never writes down, inferred from the library.

Serum stores a parameter only when it differs from the module default, and the
manual does not print the defaults.  So each default has to be inferred from the
values that ARE stored, and each inference is of a different kind:

  * a knob whose stored values never reach one end has that end as its default
    (nothing stores the default because it is not a difference);
  * a switch only ever stored as 1 has 0 as its default;
  * a knob with no detectable end has to be given a value, and the median of
    what the library stores is the least arbitrary one available.

This prints all three, so the constants in FxpVitalFx2.h bode() can be checked
against the library rather than trusted.

    python tools/bode_defaults.py
"""

import glob
import os
import statistics
import sys
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import missing_modules as mm  # noqa: E402

TARGET = "FXBode"
values = defaultdict(list)

for path in sorted(glob.glob(os.path.join(mm.PRESET_DIR, "**", "*.SerumPreset"),
                             recursive=True)):
    try:
        meta, doc = mm.load(path)
    except Exception:
        continue
    for rack in (0, 1, 2):
        for name, position, params, entry in mm.modules(doc, rack):
            if name != TARGET or not params:
                continue
            for key, value in params.items():
                if isinstance(value, (int, float)) and not isinstance(value, bool):
                    values[key].append(float(value))

print("%s: %d instances with a parameter block" % (TARGET, len(values["kParamShift"])))
print()
print("%-24s %6s %10s %10s %10s   %s"
      % ("key", "n", "min", "median", "max", "reading"))
for key in sorted(values):
    v = sorted(values[key])
    lo, hi, med = v[0], v[-1], statistics.median(v)
    if key in ("kParamBeatSync", "kParamMonoInput", "kParamRetrig", "kParamSwapAB",
               "kParamEnable"):
        reading = "switch: only ever %g -> default 0" % lo if lo == hi else "switch"
    elif hi >= 99.0 and hi <= 100.5:
        reading = "tops out at 100 -> default is 100 (nothing stores the default)"
    elif hi < 99.0 and lo <= 1.0:
        reading = "no end reached -> use the median"
    else:
        reading = ""
    print("%-24s %6d %10g %10g %10g   %s" % (key, len(v), lo, med, hi, reading))
