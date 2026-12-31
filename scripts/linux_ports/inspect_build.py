"""Check native Linux outputs without copying, installing or uploading them."""
from pathlib import Path
import json
import subprocess
import sys
from prepare import require, verify_elf

arch, path = sys.argv[1:]
build = Path(path)
commands = json.loads((build / "compile_commands.json").read_text())
for name in ("SampleAnalyzer.cpp", "phaser_filter.cpp", "phaser.cpp", "fx_stream_test.cpp"):
    require(any(Path(row["file"]).name == name for row in commands), "Missing TU " + name)
for row in commands:
    require("onnxruntime" not in row["command"].lower(), "Windows ONNX in Linux target")
    if Path(row["file"]).name == "fx_stream_test.cpp":
        require("ERRA_FX_ONLY=1" in row["command"], "Not testing FX processor")
        require("/effects_engine" in row["command"], "Missing effects engine headers")
for product, label in (("ErraSynth", "ErraSynth"), ("ErraSynthFX", "ErraSynth FX")):
    folder = build / (product + "_artefacts") / "Release"
    bundle = folder / "VST3" / (label + ".vst3") / "Contents" / (arch + "-linux")
    for binary in (folder / "Standalone" / label, bundle / (label + ".so")):
        with binary.open("rb") as f:
            verify_elf(f.read(20), arch)
        deps = subprocess.check_output(["readelf", "-d", binary], text=True)
        require("libwasmtime" not in deps and "onnxruntime" not in deps, "Unexpected dynamic runtime")
        if binary.suffix == ".so":
            exports = subprocess.check_output(["nm", "-D", "--defined-only", binary], text=True)
            require(any(line.endswith(" GetPluginFactory") for line in exports.splitlines()),
                    "Missing VST3 factory")
        print("PASS", binary, arch, binary.stat().st_size, "bytes")
