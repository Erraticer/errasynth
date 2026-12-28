"""Inject the approved Sessions recordings into a staged site without tracking audio in Git."""
from collections import Counter
from hashlib import sha256
import json
from pathlib import Path
import re


# Pin the exact ordered display list and the separate file receipts. Neither input is published.
MANIFEST = "42c52d4b2fe4d0b789b71050fa189828feb894139ca4a10e490ba218d3415315"
RECEIPTS = "0f3fb8f9190f46a6de6ea158803b0a8a9b53b1fa75e5f688c0bfce7c52eb50af"
CATALOG = "assets/solo/catalog.js"
FIRST = 12
BATCH = 60


def read_list(root, filename, digest):
    path = root / filename
    if path.resolve().parent != root:
        raise ValueError("Expected a local factory list")
    content = path.read_bytes()
    if sha256(content).hexdigest() != digest:
        raise ValueError(f"Unexpected factory input: {filename}")
    return json.loads(content)


def load(root):
    root = Path(root).resolve(strict=True)
    rows = read_list(root, "manifest.json", MANIFEST)
    receipts = read_list(root, "receipts.json", RECEIPTS)
    if (len(rows) != 1616 or len({row["name"] for row in rows}) != len(rows)
            or len(rows) != len(receipts) or {r["file"] for r in rows} != set(receipts)
            or Counter(r["source_batch"] for r in receipts.values()) != {"base420": 420, "extra1196": 1196}):
        raise ValueError("Incomplete Sessions collection")
    for row in rows:
        filename = row["file"]
        receipt = receipts[filename]
        if (row["group"] != "released" or row["collection"] != "ErraSynth Sessions"
                or receipt["collection"] != row["collection"] or receipt["release"] != "0.4.26"
                or (receipt["channels"], receipt["kbps"], receipt["sample_rate"]) != (2, 128, 48000)):
            raise ValueError("Unapproved collection or format")
        if not all(re.fullmatch(r"[\w &'()+.-]{1,60}", row[field]) for field in ("name", "type", "style")):
            raise ValueError("Unexpected display text")
        slug = re.sub("[^a-z0-9]+", "-", row["name"].lower()).strip("-")
        if filename != f"factory-{slug}-solo.mp3":
            raise ValueError("Unexpected factory filename")
        if (not 0 < row["duration"] < 60 or abs(row["duration"] - receipt["frames"] / 48000) > 0.0006
                or not 0 < row["bpm"] < 1000 or len(row["wave"]) != 120
                or not all(type(x) is int and 0 <= x <= 100 for x in row["wave"])):
            raise ValueError("Invalid preview metadata")
    return rows, receipts


def pack(rows):
    """The first two pages have peaks inline. Other peaks arrive ten pages at a time."""
    types = list(dict.fromkeys(r["type"] for r in rows))
    styles = list(dict.fromkeys(r["style"] for r in rows))
    compact = [[r["name"], types.index(r["type"]), styles.index(r["style"]), r["bpm"],
                round(r["duration"] * 1000)] for r in rows]
    return {"types": types, "styles": styles, "rows": compact, "batch": BATCH, "rev": MANIFEST[:12],
            "first": [r["wave"] for r in rows[:FIRST]]}


def serialize(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":"))


def stage(source, destination):
    """Whitelist names from the pinned input and verify bytes before copying each file."""
    source, destination = Path(source).resolve(strict=True), Path(destination)
    rows, receipts = load(source)
    audio = source / "audio"
    if audio.resolve(strict=True) != audio:
        raise ValueError("Expected a local audio directory")
    written = []
    for row in rows:
        filename = row["file"]
        path = audio / filename
        if path.resolve(strict=True).parent != audio:
            raise ValueError("Unexpected audio location")
        proof = receipts[filename]
        content = path.read_bytes()
        if len(content) != proof["bytes"] or sha256(content).hexdigest() != proof["sha256"]:
            raise ValueError(f"Factory preview mismatch: {filename}")
        target = destination / "audio" / filename
        target.parent.mkdir(exist_ok=True, parents=True)
        target.write_bytes(content)
        written.append(target)
    (destination / "waves").mkdir(exist_ok=True)
    for start in range(FIRST, len(rows), BATCH):
        i = (start - FIRST) // BATCH
        peaks = [r["wave"] for r in rows[start:start+BATCH]]
        target = destination / "waves" / f"{MANIFEST[:12]}-{i}.js"
        text = f"window.ErraFactoryWaves[{i}]={serialize(peaks)};\n"
        target.write_text(text, encoding="utf8", newline="\n")
        written.append(target)
    catalog = destination / "catalog.js"
    text = f"window.ErraFactory={serialize(pack(rows))};\n"
    catalog.write_text(text, encoding="utf8", newline="\n")
    written.append(catalog)
    return written
