"""Check .erratheme files from the source tree. No arguments checks factory skins."""
import argparse
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "Source/ui/Theme.h").read_text(encoding="utf-8")
SLOTS = {(group, key): slot for group, key, slot in re.findall(
    r'{\s*"(\w+)",\s*"(\w+)",\s*ColorId::(\w+),', SOURCE)}
SECTIONS = set(re.findall(r'{\s*"(\w+)",\s*SectionId::', SOURCE))
DEFAULTS = dict(re.findall(r'put \(ColorId::(\w+),\s*0x(\w{8})\)', SOURCE))
GROUPS = {group for group, _ in SLOTS}
RANGES = {"radius": 64, "shadow": 64, "depth": 6, "lightBias": 1}
PAIRS = (("headingText", "headingBg"), ("bodyText", "widgetBg"),
         ("bodyText", "fieldBg"), ("offText", "pageBg"), ("keyLabel", "keyWhite"))


def unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate key {key}")
        result[key] = value
    return result


def ratio(fg, bg):
    def luminance(rgb):
        return sum(w * (c / 12.92 if c <= .04045 else ((c + .055) / 1.055) ** 2.4)
                   for w, c in zip((.2126, .7152, .0722), rgb))
    a, *text = [v / 255 for v in bytes.fromhex(fg)]
    b, *surface = [v / 255 for v in bytes.fromhex(bg)]
    if b < 1:
        return None
    x = luminance([a * t + (1 - a) * s for t, s in zip(text, surface)])
    y = luminance(surface)
    return (max(x, y) + .05) / (min(x, y) + .05)


def check(data):
    errors, warnings = [], []

    def obj(value, path):
        if isinstance(value, dict):
            return value
        errors.append(f"{path} expected object")
        return {}

    def colour(value, path):
        if not isinstance(value, str) or not re.fullmatch(r"#?(?:[a-fA-F\d]{6}|[a-fA-F\d]{8})", value.strip(), re.ASCII):
            errors.append(f"{path} expected #RRGGBB or #AARRGGBB")
            return None
        return ("ff" + value.strip().lstrip("#"))[-8:]

    def layer(node, prefix, parent):
        values = parent.copy()
        allowed = GROUPS | {"style"}
        if not prefix:
            allowed |= {"format", "version", "name", "revision", "author", "description", "sections"}
        for key in sorted(node.keys() - allowed):
            warnings.append(f"{prefix}{key} ignored by this build")
        for group in sorted(GROUPS):
            for key, v in obj(node.get(group, {}), prefix + group).items():
                path = f"{prefix}{group}.{key}"
                slot = SLOTS.get((group, key))
                if not slot:
                    errors.append(f"{path} unknown colour")
                elif group == "accents":
                    if not isinstance(v, list) or len(v) != 2:
                        errors.append(f"{path} expected [base, tip]")
                    else:
                        for i, item in enumerate(v):
                            colour(item, f"{path}[{i}]")
                else:
                    argb = colour(v, path)
                    if argb and not (prefix and argb == "00000000"):
                        values[slot] = argb
        for key, v in obj(node.get("style", {}), prefix + "style").items():
            path = f"{prefix}style.{key}"
            if key in RANGES:
                if type(v) not in (int, float) or not 0 <= v <= RANGES[key]:
                    errors.append(f"{path} expected 0..{RANGES[key]}")
            elif key in ("light", "dark"):
                colour(v, path)
            elif key == "font":
                if prefix or not isinstance(v, str) or v.lower() not in ("misans", "lato"):
                    warnings.append(f"{path} use lato at the top level (legacy misans resolves to lato)")
            elif key == "shape":
                if str(v).lower() not in ("neu", "flat"):
                    errors.append(f"{path} expected neu or flat")
            else:
                errors.append(f"{path} unknown style key")
        for fg, bg in PAIRS:
            if prefix and all(values[k] == parent[k] for k in (fg, bg)):
                continue
            score = ratio(values[fg], values[bg])
            if score is None:
                warnings.append(f"{prefix}{bg} translucent, verify on screen")
            elif score < 4.5:
                warnings.append(f"{prefix}{fg}/{bg} {score:.3f}:1 below 4.5:1")
        return values

    data = obj(data, "root")
    if data.get("format") != "erratheme" or type(data.get("version")) is not int or data["version"] != 1:
        errors.append("expected format erratheme and version 1")
    base = layer(data, "", DEFAULTS)
    for key, section in obj(data.get("sections", {}), "sections").items():
        if key not in SECTIONS:
            errors.append(f"sections.{key} unknown section")
        elif section is not None:
            layer(obj(section, f"sections.{key}"), f"sections.{key}.", base)
    return errors, warnings


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="*", type=Path)
    args = parser.parse_args()
    if not SECTIONS or not SLOTS or not set(SLOTS.values()) <= DEFAULTS.keys():
        parser.error("Theme.h mapping incomplete")
    failed = False
    factory = [ROOT / "resources/skins/NeuLight.erratheme", *sorted((ROOT / "installer/Skins").glob("*.erratheme"))]
    for path in args.paths or [None, *factory]:
        try:
            data = (json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=unique)
                    if path else {"format": "erratheme", "version": 1})
            errors, warnings = check(data)
        except (ValueError, OSError) as exc:
            errors, warnings = [str(exc)], []
        print(f"{path.name if path else 'Classic'}: {len(errors)} errors, {len(warnings)} warnings")
        for message in errors:
            print("  ERROR", message)
        for message in warnings:
            print("  WARN", message)
        failed |= bool(errors)
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
