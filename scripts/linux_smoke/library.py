"""Ubuntu 24.04 isolated acceptance. Build the test host only, never the instruments."""
import base64
import contextlib
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tarfile
import tempfile
import time
import zipfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import linux_smoke as smoke
from linux_smoke import require
import sessions

REV = "99447772188e9276568a92e7198779870be4c841"
PILOT = "ErraSynth-0.4.31-Linux-x86_64-pilot-" + REV[:10]
START = "Start-with-Sessions.sh"
MANIFEST = "ffc75195d0a5e445b3ebf1e55dfeb5be283d0c5adf843eb504e64063f91e3c64"
# Independent counts from the published MIDI. Sample the first, middle and last paths.
SAMPLES = {
    "ErraSynth Sessions/Alloy/Deconstructed Pop/Acrylic Racket.errasynth": (26, 0, 133),
    "ErraSynth Sessions/Kinetic/Gqom/Black Vent.errasynth": (24, 0, 124),
    "ErraSynth Sessions/Violet/Uplifting Trance/Turnstile Run.errasynth": (43, 128, 140),
}
FIRST = next(iter(SAMPLES))


def sha(file):
    with file.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def inventory(folder):
    return {f.relative_to(folder).as_posix(): f.stat().st_size for f in folder.rglob("*.errasynth")}


def verify_bank(root):
    folder = root / "Sessions/Presets"
    files = inventory(folder)
    table = "".join(sha(folder / key) + "  " + key + "\n" for key in sorted(files))
    require(len(files) == 1616 and hashlib.sha256(table.encode()).hexdigest() == MANIFEST, "bank_changed")
    return files


def stage(run, pilot, bank):
    app, = pilot.rglob(PILOT + ".tar.gz")
    sdk = app.with_name(PILOT + "-patched-source.tar.gz")
    project = app.with_name(PILOT + "-project-source.tar.gz")
    checks = app.with_name("SHA256SUMS")
    require({p for p in pilot.rglob("*") if p.is_file()} == {app, sdk, project, checks}, "ci_inventory")
    require(sha(checks) == "4fa428d4ace0d7151eed18599445be4e51fca44fef4197d3dc34d61de48b48b2", "ci_checksums")
    require(sha(project) == "0df650a504862e4480bcd827f33fa0211cc8dc335722d742b47d76a124e1df51", "ci_project_sha")
    require(sha(app) == "b086d827b699a8501b0f167acce531478f32fd4bf71cbd2c948aa9172363f4d0", "pilot_sha")
    require(sha(sdk) == "611796a7d46fb1c306c380d5aae4bd58390dff6f287bd82349c9c1fd45c04147", "sdk_sha")
    require(sha(bank) == "bb11b5809c1d059d38520db7bbc1b2706834f42c8e1d8f754e963aa9e4668238", "bank_sha")
    require(sha(HERE / START) == "61e5254771c7c0ca96a262faf2d7f6eedb6b30dc3ca17c08ccb3bab5722f0bad", "launcher_sha")
    user = run / "新 配置"
    user.mkdir()
    with tarfile.open(app) as t:
        t.extractall(user, filter="data")
    with tarfile.open(sdk) as t:
        t.extractall(run, filter="data")
    (run / (PILOT + "-patched-source")).rename(run / "sdk")
    root = user / PILOT
    for tree in (root, run / "sdk"):
        require((tree / "SOURCE_REVISION").read_text().strip() == REV, "wrong_revision")
    shutil.copy(HERE / START, root / START)
    require(os.name != "posix" or os.access(root / START, os.X_OK), "launcher_mode")
    folder = root / "Sessions/Presets"
    folder.mkdir(parents=True)
    prefix = "ErraSynth-Sessions-1616/"
    with zipfile.ZipFile(bank) as z:
        table = z.read(prefix + "SHA256SUMS.txt")
        require(hashlib.sha256(table).hexdigest() == MANIFEST, "wrong_bank_table")
        for row in table.decode().splitlines():
            digest, name = row.split("  ", 1)
            require(name.startswith("ErraSynth Sessions/") and name.endswith(".errasynth")
                    and "\\" not in name and ".." not in name.split("/"), "bank_path")
            raw = z.read(prefix + name)
            require(hashlib.sha256(raw).hexdigest() == digest, "preset_sha")
            demo = json.loads(raw)["erra_demo"]
            require(demo["version"] == 1 and base64.b64decode(demo["smfBase64"], validate=True)
                    .startswith(b"MThd"), "missing_midi")
            target = folder / name
            target.parent.mkdir(exist_ok=True, parents=True)
            with target.open("xb") as f:
                f.write(raw)
    (folder / "SHA256SUMS.txt").write_bytes(table)
    verify_bank(root)
    smoke.metadata(root / smoke.ARTIFACTS["VST3"].relative_to(smoke.RELEASE))
    print("Verified both archives, launcher and 1616 exact paths, hashes and embedded MIDI headers.", flush=True)


def catalog(c, content, expected):
    seen = {}
    while len(seen) < len(expected):
        page = c.call(cmd="preset", action="list", library="ErraSynth", offset=len(seen), limit=250, timeout=45)
        require(page["matched"] == len(expected) and page["offset"] == len(seen)
                and Path(page["dir"]) == content / "Presets" and page["files"], "wrong_library_or_count")
        for item in page["files"]:
            key = item["path"]
            require(key not in seen and item["bytes"] == expected.get(key) and item["library"] == "ErraSynth"
                    and item["name"] == "ErraSynth/" + key.removesuffix(".errasynth"), "wrong_library_item")
            seen[key] = item["name"]
    require(seen.keys() == expected.keys(), "incomplete_inventory")
    return seen


def check_sound(c, content, key, name, client):
    file = content / "Presets" / key
    before = c.pattern_get()["data"]
    reply = c.call(cmd="preset", action="load", name=name, timeout=30)
    require(reply["loaded"] and Path(reply["file"]) == file and reply["library"] == "ErraSynth"
            and reply["preset"] == c.preset() == file.stem, "wrong_patch")
    patch = json.loads(file.read_bytes())["settings"]
    values = c.get_many(["filter_1_cutoff", "osc_1_level"])
    require(all(abs(values[k] - patch[k]) < 0.001 for k in ("filter_1_cutoff", "osc_1_level")), "wrong_controls")
    after = c.pattern_get()
    demo = after["performanceSources"]["demo"]
    notes, cc1, bpm = SAMPLES[key]
    require(before == after["data"] and demo["notes"] == notes and demo["cc1"] == cc1
            and abs(demo["bpm"] - bpm) < 0.01 and demo["seconds"] > 0, "wrong_demo_or_project")
    # Keep the native snapshot and audio checks. A null PCM does not pace the
    # callback like a real device. Only extend retries for a missed callback lock.
    prepared = c.hello()["oversamplingStatus"]["prepared"] is True
    sample = tuple(SAMPLES).index(key) + 1
    for attempt in range(1, 13):
        try:
            audio = c.analyze(seconds=0.5, isolated=True)
            break
        except client.ErraSynthError as err:
            allowed = ("AUDIO_NOT_READY", "CALLBACK_BUSY", "PATCH_BUSY", "SNAPSHOT_UNAVAILABLE",
                       "INSTANCE_CLOSING", "STALE_INSTANCE", "TIMEOUT", "BAD_ARGUMENT", "UNAUTHORIZED",
                       "COMMAND_FAILED", "PROTOCOL", "UNREACHABLE", "TOO_MANY_CLIENTS")
            code = err.code if err.code in allowed else "OTHER"
            print("isolated", sample, "prepared_before", prepared, "attempt", attempt, code, flush=True)
            limit = 12 if code == "CALLBACK_BUSY" else 4 if code in ("AUDIO_NOT_READY", "PATCH_BUSY") else 1
            if attempt >= limit:
                raise smoke.Failed("isolated_" + code) from None
            time.sleep(0.5)
    require(audio["renderer"] == "isolated" and math.isfinite(audio["fullPeak"])
            and audio["fullPeak"] > 1e-5, "no_sound")


@contextlib.contextmanager
def connected(profile, launch, bridge, env, count):
    solo = count == 1
    prefix = ["/usr/bin/python3", "-I", "-B", "-X", "utf8", bridge / "tools/errasynth_mcp.py"]
    os.environ["XDG_CONFIG_HOME"] = env["XDG_CONFIG_HOME"]
    client = smoke.load_client(bridge)
    stop = profile / "finish-host"
    stop.unlink(missing_ok=True)
    proc = sp.Popen(launch, cwd=profile, env=env, stdin=sp.DEVNULL, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    try:
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline:
            require(proc.poll() is None, "early_exit")
            found = json.loads(sp.check_output([*prefix, "--discover"], env=env, cwd=profile,
                                               stdin=sp.DEVNULL, stderr=sp.DEVNULL, timeout=15))
            cards = found["instances"]
            if (len(cards) == count and found["state"] == ("ready" if solo else "choose")
                    and all(card["pid"] == proc.pid for card in cards)
                    and (not solo or smoke.visible(proc.pid, env))):
                break
            time.sleep(0.35)
        else:
            raise smoke.Failed("missing_instances")
        require(len({c["instanceId"] for c in cards}) == count == len({c["port"] for c in cards}), "identity")
        require(found["bridgeVersion"] == "1.15.2", "bridge_version")
        sessions.stdio_status(prefix, env, profile, cards, smoke.VERSION, found["bridgeVersion"])
        with contextlib.ExitStack() as stack:
            targets = []
            for card in cards:
                c = stack.enter_context(client.Client(card["port"]))
                c.expected_instance_id = card["instanceId"]
                hello = c.hello()
                require(hello["pid"] == proc.pid and hello["instanceId"] == card["instanceId"]
                        and hello["version"] == smoke.VERSION and hello["pluginKind"] == "instrument", "wrong_instance")
                targets.append(c)
            yield client, targets
            require(proc.poll() is None, "lost_instance")
    finally:
        if proc.poll() is None:
            if solo:
                proc.terminate()
            else:
                stop.touch()
            try:
                proc.wait(timeout=15)
            except sp.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=5)
                raise smoke.Failed("shutdown_timeout") from None
    require(proc.returncode in ((0, -15) if solo else (0,)), "shutdown")


def verify(run):
    require(sys.platform == "linux" and os.geteuid() != 0 and os.environ.get("GITHUB_ACTIONS") == "true"
            and Path.home() == run and os.environ.get("DISPLAY"), "disposable_runner_required")
    # The ALSA null PCM returns immediately and can starve the editor's
    # snapshot try-lock. Use one clocked sink with no hardware or TCP modules.
    require(not Path("/dev/snd").exists(), "unexpected_audio_devices")
    with tempfile.TemporaryDirectory(prefix="erra-audio-", dir="/tmp") as tmp:
        private = Path(tmp)
        socket = private / "native"
        cookie = private / "cookie"
        cookie.write_bytes(os.urandom(256))
        config = private / "client.conf"
        config.write_text("autospawn = no\nenable-shm = no\n")
        server = "unix:" + str(socket)
        pcm = private / "asound.conf"
        pcm.write_text('pcm.default { type pulse server "' + server +
                       '" hint { show on description "ErraSynth CI" } }\n')
        audio = dict(PULSE_SERVER=server, PULSE_COOKIE=str(cookie), PULSE_CLIENTCONFIG=str(config),
                     ALSA_CONFIG_PATH=str(pcm))
        env = dict(HOME=tmp, PATH="/usr/bin:/bin", XDG_RUNTIME_DIR=tmp, PULSE_RUNTIME_PATH=tmp)
        args = ["/usr/bin/pulseaudio", "-n", "--daemonize=no", "--exit-idle-time=-1",
                "--use-pid-file=no", "--disable-shm=yes",
                "--load=module-null-sink sink_name=erra rate=48000 channels=2",
                f"--load=module-native-protocol-unix socket={socket} auth-cookie={cookie}"]
        pulse = sp.Popen(args, env=env, stdin=sp.DEVNULL, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
        try:
            for _ in range(100):
                require(pulse.poll() is None, "pulse_start")
                if socket.is_socket() and sink_state(dict(env, **audio)) in ("IDLE", "RUNNING"):
                    break
                time.sleep(0.1)
            else:
                raise smoke.Failed("pulse_not_ready")
            print("Private clocked null sink ready", flush=True)
            exercise(run, audio)
            require(pulse.poll() is None, "pulse_exited")
        finally:
            if pulse.poll() is None:
                pulse.terminate()
                try:
                    pulse.wait(timeout=5)
                except sp.TimeoutExpired:
                    pulse.kill()
                    pulse.wait(timeout=5)


def sink_state(env):
    result = sp.run(["/usr/bin/pactl", "list", "short", "sinks"], env=env, timeout=4,
                    stdin=sp.DEVNULL, stdout=sp.PIPE, stderr=sp.DEVNULL)
    if result.returncode:
        return None
    rows = result.stdout.decode().splitlines()
    fields = rows[0].split() if len(rows) == 1 else []
    require(len(fields) >= 4 and fields[1] == "erra" and fields[2].removesuffix(".c") == "module-null-sink",
            "unexpected_sink")
    return fields[-1]


def exercise(run, audio):
    user = run / "新 配置"
    root = user / PILOT
    bank = root / "Sessions"
    files = verify_bank(root)
    personal = user / "Documents/ErraSynth"
    edited = personal / "Presets" / FIRST
    edited.parent.mkdir(parents=True)
    data = json.loads((bank / "Presets" / FIRST).read_bytes())
    require(data["settings"]["filter_1_cutoff"] == 77, "fixture")
    data["settings"]["filter_1_cutoff"] = 41
    original = json.dumps(data, ensure_ascii=False).encode()
    with edited.open("xb") as f:
        f.write(original)
    own = {FIRST: len(original)}
    host = run / "player/ErraLinuxHost_artefacts/Release/ErraLinuxHost"
    vst = root / "VST3/ErraSynth.vst3"
    for kind in ("Standalone", "VST3"):
        solo = kind == "Standalone"
        profile = run / kind
        env = smoke.environment(profile)
        env.pop("ERRA_SYNTH_CONTENT_DIR")
        env.update(audio, HOME=str(user), ERRASYNTH_HEARING="0",
                   ERRASYNTH_PROFILE="sound", ERRA_SYNTH_PORT="41960")
        bridge = (root / "Standalone" if solo else vst / "Contents/Resources") / "AgentBridge"
        tests = ("launcher", "direct", "override", "saved") if solo else ("select", "reopen")
        for test in tests:
            print(kind, test, flush=True)
            child = env.copy()
            if test == "override":
                child["ERRA_SYNTH_CONTENT_DIR"] = str(personal)
            launch = [root / ("Standalone/ErraSynth" if test == "direct" else START)] if solo else [
                host, vst, "--bridge-pair"]
            with connected(profile, launch, bridge, child, 1 if solo else 2) as (client, targets):
                c = targets[0]
                saved = {"saved": str(personal), "reopen": str(bank)}.get(test, "")
                require(c.settings()["contentDir"] == saved, "unexpected_preference")
                if test in ("direct", "override", "saved", "select"):
                    names = catalog(c, personal, own)
                    check_sound(c, personal, FIRST, names[FIRST], client)
                wanted = saved
                if test in ("override", "select"):
                    wanted = str(personal if solo else bank)
                    require(c.settings(contentDir=wanted)["contentDir"] == wanted, "selection_failed")
                if test in ("launcher", "select", "reopen"):
                    names = catalog(c, bank, files)
                    if not solo:
                        other = targets[1]
                        untouched = other.get_many(["filter_1_cutoff", "osc_1_level"])
                    for key in SAMPLES:
                        check_sound(c, bank, key, names[key], client)
                    if not solo:
                        require(other.get_many(list(untouched)) == untouched, "sibling_changed")
                        second = catalog(other, bank, files)
                        check_sound(other, bank, FIRST, second[FIRST], client)
                        require(c.preset() == "Turnstile Run", "wrong_target")
                if solo:
                    require(sink_state(child) == "RUNNING", "missing_clocked_output")
                    print("Private null sink running", flush=True)
                require(c.settings()["contentDir"] == wanted,
                        "preference_changed")
            require(edited.read_bytes() == original and inventory(personal / "Presets") == own, "user_edit_lost")
    verify_bank(root)
    print("PASS: 1616 paths and hashes, 5 full listings, 8 MCP identities, 15 sound and DEMO readbacks, personal edits preserved.")


if __name__ == "__main__":
    try:
        if sys.argv[1] == "stage":
            stage(*map(Path, sys.argv[2:]))
        elif sys.argv[1] == "verify":
            verify(Path(sys.argv[2]))
        else:
            raise smoke.Failed("bad_mode")
    except Exception as exc:
        # No home paths, tokens, instance identities or raw bridge replies in logs.
        import traceback
        lines = [str(f.lineno) for f in traceback.extract_tb(exc.__traceback__) if f.filename == __file__]
        code = str(exc) if isinstance(exc, smoke.Failed) else type(exc).__name__
        if str(exc).startswith("stdio_mcp_") and isinstance(exc, RuntimeError):
            code = "stdio_mcp"
        sys.exit("Sessions validation failed at " + "/".join(lines) + " (" + code + ")")
