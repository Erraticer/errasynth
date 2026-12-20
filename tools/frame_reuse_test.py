"""Compare real processor audio against a build without plain-frame FFT reuse.

Build ErraFrameReference and ErraFrameProbe in the same Release tree, then run
python tools/frame_reuse_test.py PATH_TO_BUILD. Times are diagnostic only.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


SCENARIOS = ("pitch", "morph", "spread", "edit", "instances", "moving", "held")


def compare(build, folder):
    environment = os.environ.copy()
    for key in ("ERRA_SYNTH_CONTENT_DIR", "ERRA_SYNTH_SETTINGS_DIR", "ERRA_AI_SESSION_DIR"):
        path = folder / key
        path.mkdir()
        environment[key] = str(path)

    for rate, block in ((48000, 256), (44100, 63), (96000, 512), (88200, 127)):
        for mode, label in enumerate(SCENARIOS):
            audio = []
            times = []
            for name in ("ErraFrameReference", "ErraFrameProbe"):
                output = folder / (name + ".raw")
                binary = build / (name + (".exe" if os.name == "nt" else ""))
                result = subprocess.run(
                    [binary, str(rate), str(block), str(mode), output],
                    check=True, capture_output=True, env=environment, timeout=60,
                )
                times.append(float(result.stdout.strip().splitlines()[-1]))
                audio.append(output.read_bytes())
                output.unlink()
            if not audio[0] or audio[0] != audio[1]:
                raise RuntimeError(f"Audio mismatch at {rate} Hz, block {block}, {label}")
            print(f"PASS {rate} {block} {label}: reference {times[0]:.2f}, "
                  f"candidate {times[1]:.2f} ms/s", flush=True)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Usage: frame_reuse_test.py PATH_TO_BUILD")
    with tempfile.TemporaryDirectory(prefix="erra-frames-") as tmp:
        compare(Path(sys.argv[1]).resolve(), Path(tmp))
