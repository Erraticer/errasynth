"""Test the actual Linux processor with synthetic presets and no user profile."""
import json, os, sys, subprocess as sp, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import linux_smoke as smoke

def check(build, run, name, required):
    with tempfile.TemporaryDirectory(dir=run) as tmp:
        home = Path(tmp).resolve()
        env = smoke.environment(home)
        env.update(ERRA_LIVE_TEST="private", ERRA_AI_SESSION_DIR=str(home / "sessions"))
        return run_probe(build, home, env, name, required)


def run_probe(build, home, env, name, required):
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


def check_index(build, run, reverse):
    phases = [
        ("cold", "alpha", "delta", ["index roots=4"]),
        ("refresh", "bravo", "delta", ["index control", "index manual-reread=bravo"]),
        ("reopen", "bravo", "gamma", ["index reopen"]),
        ("empty", None, None, ["index ordinary edit"]),
        ("recreate", "omega", "sigma", ["index recreated"]),
    ]
    with tempfile.TemporaryDirectory(dir=run) as tmp:
        home = Path(tmp).resolve()
        env = smoke.environment(home)
        env.update(ERRA_LIVE_TEST="private", ERRA_AI_SESSION_DIR=str(home / "sessions"))
        bank = Path(env["ERRA_SYNTH_CONTENT_DIR"]) / "Presets" / "\u6d4b\u8bd5 Bank"
        bank.mkdir(parents=True)
        a, b = bank / "Lead.ErraSynth", bank / "lead.ErraSynth"
        vital = Path(env["ERRA_SYNTH_VITAL_DIR"]) / "Test.vital"
        stamp = 1700000000000000000
        for phase, upper, lower, required in phases:
            if phase in ("cold", "recreate"):
                files = [(a, upper), (b, lower)]
                for file, author in (reversed(files) if reverse else files):
                    with file.open("x", encoding="utf-8") as output:
                        json.dump({"author": author}, output, separators=(",", ":"))
                    os.utime(file, ns=(stamp, stamp))
                vital.write_text('{"author":"echo"}', encoding="utf-8")
                order = [f.name for f in bank.iterdir()]
                assert a.stat().st_dev == b.stat().st_dev and not a.samefile(b)
                print("PASS index distinct inodes reverse-create", reverse, "walk", order, flush=True)
            env["ERRA_INDEX_PHASE"] = phase
            if not run_probe(build, home, env, "ErraLinuxIndex", required):
                return False
            cache, = home.rglob("fxp-meta-exact.json")
            assert cache.with_name("fxp-meta.json").read_bytes() == b"legacy"
            entries = json.loads(cache.read_bytes())["m"]
            if phase == "empty":
                assert not entries
            else:
                assert a.stat().st_size == b.stat().st_size
                assert a.stat().st_mtime_ns == b.stat().st_mtime_ns == stamp
                assert entries[str(a)][2] == upper and entries[str(b)][2] == lower
            print("PASS disk cache", phase, upper, lower, "legacy unchanged", flush=True)
    return True


if __name__ == "__main__":
    build, run = (Path(x).resolve(strict=True) for x in sys.argv[1:])
    index = all(check_index(build, run, reverse) for reverse in (False, True))
    demo = check(build, run, "ErraLiveDemoTest", [
        "same-key host", "two instances", "concurrent project restore and UI stop x12",
        "stop, bypass", "standalone PROJECT", "MPE master pedal", "live demo"])
    sys.exit(0 if index and demo else 1)
