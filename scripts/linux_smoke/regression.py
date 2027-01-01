"""Test the actual Linux processor with synthetic presets and no user profile."""
import sys, subprocess as sp, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import linux_smoke as smoke

def check(build, run, name, required):
    with tempfile.TemporaryDirectory(dir=run) as tmp:
        home = Path(tmp).resolve()
        env = smoke.environment(home)
        if name == "ErraLiveDemoTest":
            modules, = (run / "runtime").glob("解压 pilot/*/Standalone/Modules")
            for key in ("duck_shape", "lofi_tape"):
                for suffix in (".json", ".wasm"):
                    if not (modules / key / (key + suffix)).is_file():
                        raise RuntimeError("missing DEMO input: " + key + suffix)
            env["ERRA_TEST_MODULES"] = str(modules.resolve(strict=True))
        env.update(ERRA_LIVE_TEST="private", ERRA_SYNTH_SETTINGS_DIR=str(home / "settings"), ERRA_AI_SESSION_DIR=str(home / "sessions"))
        try:
            p = sp.run([build / name], cwd=home, env=env, stdin=sp.DEVNULL, stdout=sp.PIPE,
                       stderr=sp.STDOUT, timeout=250, text=True, errors="replace")
        except sp.TimeoutExpired:
            print("FAIL timeout", name, flush=True)
            return False
        lines = p.stdout.splitlines()
        for line in lines:
            if line.startswith(("FAIL ", "PASS ", "bounce ", "rack ")):
                print(line.replace(str(home), "<profile>")[:240], flush=True)
        missing = [s for s in required if not any(line.startswith("PASS " + s) for line in lines)]
        print(name, "exit", p.returncode, "missing", missing, flush=True)
        return p.returncode == 0 and not missing

if __name__ == "__main__":
    build, run = (Path(x).resolve(strict=True) for x in sys.argv[1:])
    index = check(build, run, "ErraLinuxIndex", [
        "HTTPS available", "index roots=4", "index control", "index manual-reread=bravo", "index ordinary edit"])
    demo = check(build, run, "ErraLiveDemoTest", [
        "editor key labels across all 128 MIDI notes and slice pad numbers",
        "PROJECT pitch framing on replacement, resize and manual scroll",
        "zone replacement undo, empty slot recall and real silence",
        "AI sample undo restores tuning and pan and protects later edits",
        "zone edit and direct Agent slice preserve PROJECT and the redo branch",
        "WAV export retains the selected take, protects existing files and resolves concurrent writes",
        "MIDI export preserves selected extensions, original bytes and previous drags",
        "live REC ignores bounce, stops and restarts cleanly",
        "Mist default and embedded skin without an external directory", "PROJECT preview, swing, stop, seek, host and DEMO handover",
        "same-key host", "two instances", "concurrent project restore and UI stop x12",
        "stop, bypass", "standalone PROJECT", "MPE master pedal", "live demo"])
    sys.exit(0 if index and demo else 1)
