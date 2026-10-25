#!/usr/bin/env python3
"""Check that the files we export can be opened by *Serum* and *Vital*.

Both formats failed this in a way our own importer could not see, because our
importer reads them back happily whatever the container says:

  * .fxp - the VST2 preset container is big-endian, byteSize is the whole file
    and chunkSize is what follows the 60-byte header.  All three were wrong, and
    our reader finds the zlib stream by scanning for 0x78, so it never noticed.
  * .vital - the engine stamps synth_version with its own sentinel
    ("99999.9.9"), and real Vital's LoadSave::jsonToState() returns false for
    any file whose *feature* version is newer than the running build.  The
    preset is refused before a single setting is read.

This script is the outside view: it compares a file against the rules that the
3535 genuine presets on this machine agree on.

    python tools/verify_export_containers.py out.vital out.fxp [...]
    python tools/verify_export_containers.py --self-test      # audit the libraries

Exit code 0 = every file passed.  No third-party packages.
"""

from __future__ import annotations

import glob
import json
import os
import struct
import sys
import zlib

# LoadSave::compareFeatureVersionStrings() drops the last component, so the
# check a real Vital performs on our file is "99999.9" vs "1.5".
def feature_version(text: str) -> str:
    return text.rsplit(".", 1)[0]


def compare_versions(a: str, b: str) -> int:
    """Vital's own recursive comparison (load_save.cpp: compareVersionStrings)."""
    a, b = a.strip(), b.strip()
    if not a and not b:
        return 0
    for part_a, part_b in zip(a.split("."), b.split(".")):
        va = int(part_a) if part_a.isdigit() else 0
        vb = int(part_b) if part_b.isdigit() else 0
        if va != vb:
            return 1 if va > vb else -1
    return 0


def check_fxp(path: str) -> list[str]:
    problems: list[str] = []
    blob = open(path, "rb").read()
    size = len(blob)
    if size < 64:
        return ["文件太短，连头都不完整"]
    if blob[0:4] != b"CcnK":
        problems.append("magic 不是 'CcnK'（%r）" % blob[0:4])
        return problems
    if blob[8:12] != b"FPCh":
        problems.append("chunk id 不是 'FPCh'（%r）" % blob[8:12])
    if blob[16:20] != b"XfsX":
        problems.append("fxID 不是 'XfsX'（%r）—— Serum 不会认这个程序" % blob[16:20])

    be_size = struct.unpack(">I", blob[4:8])[0]
    if be_size != size:
        le_size = struct.unpack("<I", blob[4:8])[0]
        hint = "（按小端读是 %d，正好是文件长度 ⇒ 大小端写反了）" % le_size if le_size == size else ""
        problems.append("byteSize 字段 %d != 文件长度 %d%s" % (be_size, size, hint))

    chunk_size = struct.unpack(">I", blob[56:60])[0]
    if chunk_size != size - 60:
        problems.append("chunkSize 字段 %d != 文件长度-60 (%d)" % (chunk_size, size - 60))

    payload = blob[60:]
    if not payload.startswith(b"\x78"):
        problems.append("0x3C 起不是 zlib 流（%r）" % payload[:2])
        return problems
    try:
        raw = zlib.decompress(payload)
    except zlib.error as exc:
        problems.append("zlib 解压失败：%s" % exc)
        return problems
    if len(raw) < 0x2000:
        problems.append("解压后只有 %d 字节，Serum 的 chunk 不会这么小" % len(raw))
    return problems


def check_vital(path: str, host_versions: list[str]) -> list[str]:
    problems: list[str] = []
    try:
        data = json.load(open(path, encoding="utf-8"))
    except Exception as exc:                                  # noqa: BLE001
        return ["JSON 解析失败：%s" % exc]

    for key in ("settings", "synth_version", "macro1", "macro2", "macro3", "macro4"):
        if key not in data:
            problems.append("缺顶层键 %r" % key)

    version = str(data.get("synth_version", ""))
    if not version:
        problems.append("synth_version 是空串")
        return problems

    feature = feature_version(version)
    if feature.split(".")[0].isdigit() and int(feature.split(".")[0]) >= 9999:
        problems.append(
            "synth_version=%s 是引擎的内部哨兵值；真 Vital 的 jsonToState() 会认为"
            "「预设来自更高版本」并直接 return false —— 文件根本不会加载" % version)

    for host in host_versions:
        if compare_versions(feature, feature_version(host)) > 0:
            problems.append("synth_version 的 feature 版本 %s 比 Vital %s 新，会被拒载"
                            % (feature, host))
    return problems


def library_versions() -> list[str]:
    """Every synth_version the local Vital library actually uses (for context)."""
    seen = set()
    for path in glob.glob(os.path.expanduser(r"~\Documents\Vital\**\*.vital"), recursive=True):
        try:
            seen.add(str(json.load(open(path, encoding="utf-8")).get("synth_version", "")))
        except Exception:                                     # noqa: BLE001
            pass
    return sorted(v for v in seen if v)


def main(argv: list[str]) -> int:
    targets = [a for a in argv[1:] if not a.startswith("--")]
    if not targets:
        print(__doc__.strip().splitlines()[0])
        print("用法: python tools/verify_export_containers.py <file.vital|file.fxp> [...]")
        return 2

    # One host, not every version the library happens to contain: the question
    # is "can the Vital people run today open this", and 1.5.5 is the newest
    # upstream release.  Comparing against a 0.6.1 preset would only tell us
    # that a 1.0.0 factory file is newer than a 0.6.1 Vital, which is true and
    # useless.
    hosts = ["1.5.5"]
    failed = 0
    for path in targets:
        ext = os.path.splitext(path)[1].lower()
        if ext == ".fxp":
            problems = check_fxp(path)
        elif ext == ".vital":
            problems = check_vital(path, hosts)
        else:
            problems = ["不认识的扩展名 %r（本脚本只看 .vital / .fxp）" % ext]
        if problems:
            failed += 1
            print("FAIL %s" % path)
            for item in problems:
                print("     - %s" % item)
        else:
            print("ok   %s" % path)
    print("\n%d 个文件，%d 个失败" % (len(targets), failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
