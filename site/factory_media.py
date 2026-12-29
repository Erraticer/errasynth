"""Inject the approved Sessions recordings into a staged site without tracking audio in Git."""
from collections import Counter
from hashlib import sha256
import json
from pathlib import Path
import re


# Pin the exact ordered display list and the separate file receipts. Neither input is published.
MANIFEST = "e16754be73f1bb09471d2f02762c4cba31d35f5b1d5d29984408732650ea083b"
RECEIPTS = "00fd5de3485ab83c23ec520dd7ae56610b5bd2509083c142002b66873171c4b6"
CATALOG = "assets/solo/catalog.js"
# Keep the original wave paths. Only revised clips and their peak blocks need cache keys.
WAVE_BASE = "f3066300a7fe"
# Keep this set cumulative for files that have changed since their first public preview.
REVISED = frozenset({
    "factory-bent-horsehair-solo.mp3",
    "factory-distant-pylon-solo.mp3",
    "factory-dune-chanter-solo.mp3",
    "factory-frozen-root-solo.mp3",
    "factory-green-loom-solo.mp3",
    "factory-high-meadow-solo.mp3",
    "factory-kindle-air-solo.mp3",
    "factory-lake-brass-wire-solo.mp3",
    "factory-pallbearer-solo.mp3",
    "factory-porch-cello-solo.mp3",
    "factory-pressure-leak-solo.mp3",
    "factory-ridge-pulse-solo.mp3",
    "factory-seated-ivory-solo.mp3",
    "factory-turnstile-fern-solo.mp3",
    "factory-underpass-felt-solo.mp3",
})
FIRST = 12
BATCH = 60
RATE_COUNTS = {128: 1611, 192: 5}


def read_list(root, filename, digest):
    path = root / filename
    if path.resolve().parent != root:
        raise ValueError("Expected a local factory list")
    content = path.read_bytes()
    if sha256(content).hexdigest() != digest:
        raise ValueError(f"Unexpected factory input: {filename}")
    return json.loads(content)


def check_clip(proof):
    # Coordinates refer to the source recording. The endpoint is exclusive.
    start, stop = proof["start_frame"], proof["stop_frame"]
    frames, source = proof["frames"], proof["source_frames"]
    if (not all(type(n) is int for n in (start, stop, frames, source))
            or not 0 <= start < stop <= source or stop - start != frames):
        raise ValueError("Invalid factory clip boundaries")
    if ((proof["channels"], proof["sample_rate"]) != (2, 48000)
            or proof["kbps"] not in RATE_COUNTS):
        raise ValueError("Invalid factory audio format")


def load(root):
    root = Path(root).resolve(strict=True)
    rows = read_list(root, "manifest.json", MANIFEST)
    receipts = read_list(root, "receipts.json", RECEIPTS)
    if (len(rows) != 1616 or len({row["name"] for row in rows}) != len(rows)
            or not REVISED.issubset(receipts)
            or len(rows) != len(receipts) or {r["file"] for r in rows} != set(receipts)
            or Counter(r["source_batch"] for r in receipts.values()) != {"base420": 420, "extra1196": 1196}):
        raise ValueError("Incomplete Sessions collection")
    if Counter(r["kbps"] for r in receipts.values()) != RATE_COUNTS:
        raise ValueError("Unexpected factory bitrate distribution")
    for row in rows:
        filename = row["file"]
        receipt = receipts[filename]
        check_clip(receipt)
        if (row["group"] != "released" or row["collection"] != "ErraSynth Sessions"
                or receipt["collection"] != row["collection"] or receipt["release"] != "0.4.26"):
            raise ValueError("Unapproved collection")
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


def read_picks():
    names = json.loads(Path(__file__).with_name("factory-picks.json").read_text(encoding="utf8"))
    if (not isinstance(names, list) or len(names) != FIRST
            or not all(isinstance(n, str) and n.strip() == n and n for n in names)
            or len(set(names)) != FIRST):
        raise ValueError(f"Expected {FIRST} unique factory pick names")
    return names


def catalog_revision():
    order = sha256(serialize(read_picks()).encode("utf8")).hexdigest()[:12]
    return f"{MANIFEST[:12]}-{order}"


def pick_order(rows):
    positions = {row["name"]: i for i, row in enumerate(rows)}
    picks = []
    for name in read_picks():
        if name not in positions:
            raise ValueError(f"Unlisted factory pick: {name}")
        i = positions[name]
        # Extra peaks are inline, so opening Picks never requests a batch per song.
        picks.append([i] if i < FIRST else [i, rows[i]["wave"]])
    return picks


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
    picks = pick_order(rows)
    audio = source / "audio"
    if audio.resolve(strict=True) != audio:
        raise ValueError("Expected a local audio directory")
    written = []
    versions = {}
    for row in rows:
        filename = row["file"]
        path = audio / filename
        if path.resolve(strict=True).parent != audio:
            raise ValueError("Unexpected audio location")
        proof = receipts[filename]
        content = path.read_bytes()
        if len(content) != proof["bytes"] or sha256(content).hexdigest() != proof["sha256"]:
            raise ValueError(f"Factory preview mismatch: {filename}")
        if filename in REVISED:
            versions[filename] = proof["sha256"][:12]
        target = destination / "audio" / filename
        target.parent.mkdir(exist_ok=True, parents=True)
        target.write_bytes(content)
        written.append(target)
    (destination / "waves").mkdir(exist_ok=True)
    for start in range(FIRST, len(rows), BATCH):
        i = (start - FIRST) // BATCH
        block = rows[start:start+BATCH]
        peaks = [r["wave"] for r in block]
        target = destination / "waves" / f"{WAVE_BASE}-{i}.js"
        text = f"window.ErraFactoryWaves[{i}]={serialize(peaks)};\n"
        if any(r["file"] in REVISED for r in block):
            versions[target.name] = sha256(text.encode("utf8")).hexdigest()[:12]
        target.write_text(text, encoding="utf8", newline="\n")
        written.append(target)
    catalog = destination / "catalog.js"
    data = pack(rows)
    data.update(waveBase=WAVE_BASE, versions=versions, picks=picks)
    text = f"window.ErraFactory={serialize(data)};\n"
    catalog.write_text(text, encoding="utf8", newline="\n")
    written.append(catalog)
    return written
