"""Run only against a trusted private build from scripts/linux_first.py."""
import argparse
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess as sp
import sys
import tempfile
import time
import wave

HERE = Path(__file__).resolve().parent
VERSION = "0.4.23"
CID = "ABCDEF019182FAEB457272614F70736E"
RELEASE = Path("build/ErraSynth_artefacts/Release")
ARTIFACTS = {
    "Standalone": RELEASE / "Standalone/ErraSynth",
    "VST3": RELEASE / "VST3/ErraSynth.vst3/Contents/x86_64-linux/ErraSynth.so",
}


class Failed(Exception):
    pass


def require(ok, code):
    if not ok:
        raise Failed(code)


def artifact(run, meta, kind):
    item = meta.get(kind, {})
    path = run / ARTIFACTS[kind]
    require(item.get("path") == ARTIFACTS[kind].as_posix() and path.is_file()
            and path.resolve() == path, "unexpected_artifact")
    require(path.stat().st_size == item.get("bytes"), "wrong_size")
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        h = stream.read(64)
        require(len(h) == 64 and h[:6] == b"\x7fELF\x02\x01" and h[18:20] == b"\x3e\x00"
                and int.from_bytes(h[16:18], "little") in ((2, 3) if kind == "Standalone" else (3,)),
                "wrong_elf")
        digest.update(h)
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    require(digest.hexdigest() == item.get("sha256"), "wrong_digest")
    return path


def metadata(module):
    path = module.parents[1] / "Resources/moduleinfo.json"
    text = path.read_text(encoding="utf-8-sig")
    info = json.loads(re.sub(r",\s*([}\]])", r"\1", text))
    classes = [e for e in info["Classes"] if e["Category"] == "Audio Module Class"]
    require(len(classes) == 1 and classes[0]["CID"].upper() == CID
            and classes[0]["Name"] == "ErraSynth" and classes[0]["Version"] == VERSION
            and "Instrument" in classes[0]["Sub Categories"], "wrong_vst3_class")


def environment(home):
    env = {k: os.environ[k] for k in ("PATH", "DISPLAY", "XAUTHORITY", "LANG", "LC_ALL",
                                       "LIBGL_ALWAYS_SOFTWARE") if k in os.environ}
    # xvfb-run supplies a disposable authority file. Never inspect a login profile.
    if "XAUTHORITY" in env:
        env["XAUTHORITY"] = str(Path(env["XAUTHORITY"]).resolve())
    # Exercise a non-default absolute discovery root in both server and client.
    env.update(LC_ALL="C.UTF-8", HOME=str(home), XDG_CONFIG_HOME=str(home/"配置 XDG"), XDG_CACHE_HOME=str(home/".cache"),
               XDG_DATA_HOME=str(home/".local/share"), TMPDIR=str(home/"tmp"),
               ERRA_SYNTH_UPDATE_URL=str(home/"offline.json"), ERRA_SYNTH_SPLASH="0")
    for key in ("CONFIG_HOME", "CACHE_HOME", "DATA_HOME"):
        Path(env["XDG_" + key]).mkdir(parents=True)
    (home/"tmp").mkdir()
    (home/"offline.json").write_text(json.dumps({"version": VERSION}))
    for key in ("CONTENT", "SETTINGS", "SERUM", "SERUM2", "VITAL"):
        folder = home / "测试 内容" / key
        folder.mkdir(parents=True)
        env["ERRA_SYNTH_" + key + "_DIR"] = str(folder)
    return env


def output(*args, env):
    return sp.check_output(args, env=env, timeout=6, stderr=sp.DEVNULL, text=True, errors="replace")


def visible(pid, env):
    tree = output("xwininfo", "-root", "-tree", env=env)
    for wid in re.findall(r'^\s*(0x[0-9a-fA-F]+)\s+"[^"\n]*ErraSynth[^"\n]*"', tree, re.M | re.I):
        try:
            prop = output("xprop", "-id", wid, "_NET_WM_PID", env=env)
            if not re.search(r"=\s*" + str(pid) + r"\s*$", prop):
                continue
            info = output("xwininfo", "-id", wid, env=env)
            if "Map State: IsViewable" in info:
                return True
        except sp.CalledProcessError:
            pass  # A transient window may have closed.
    return False


def inspect_session(session, client, pid, port, home, mark):
    info = session.hello()
    instance = info.get("instanceId", "")
    require(info.get("pid") == pid and info.get("port") == port and info.get("app") == "ErraSynth"
            and info.get("version") == VERSION and info.get("pluginKind") == "instrument"
            and info.get("controls") == 855 and re.fullmatch("[a-fA-F0-9]{32}", instance)
            and int(instance, 16) != 0 and instance == session.expected_instance_id, "wrong_instance")
    mark("transcription")
    path = home / "测试 内容/音频 01.wav"
    with wave.open(str(path), "wb") as f:
        f.setparams((1, 2, 22050, 0, "NONE", "not compressed"))
        f.writeframes(b"\0\0" * 22050)
    before = session.pattern_get()["data"]
    try:
        session.call(cmd="transcribe", path=str(path), clear=False)
    except client.ErraSynthError as err:
        require("transcription is unavailable in this Linux build" in str(err)
                and "ONNX" in str(err), "wrong_transcription_error")
    else:
        raise Failed("unexpected_transcription_success")
    require(before == session.pattern_get()["data"], "pattern_changed")
    mark("offline_render")
    for attempt in range(4):
        try:
            audio = session.analyze(seconds=0.5, isolated=True)
            break
        except client.ErraSynthError as err:
            # A mapped window can precede prepareToPlay. Only retry a read-only
            # request when the snapshot was not acquired.
            if err.code not in ("AUDIO_NOT_READY", "CALLBACK_BUSY", "PATCH_BUSY") or attempt == 3:
                raise
            time.sleep(0.5)
    peak = audio["fullPeak"]
    require(audio.get("renderer") == "isolated" and math.isfinite(peak) and peak > 1e-5, "bad_audio")
    mark("preset_save")
    preset = home / "测试 内容/CONTENT/Presets/第一组 测试.errasynth"
    preset.parent.mkdir(exist_ok=True)
    param = "osc_1_wave_frame"
    session.set(param, 37)
    require(abs(session.get(param)-37) < 0.001, "parameter_set_failed")
    require(session.save_preset(str(preset)).get("saved") is True and preset.stat().st_size > 100,
            "save_failed")
    mark("preset_reload")
    session.set(param, 193)
    require(abs(session.get(param)-193) < 0.001, "parameter_change_failed")
    restored = session.import_preset(str(preset))
    require(restored.get("imported") is True and restored.get("file") == preset.name
            and all(restored.get(k) == [] for k in ("missing", "dropped", "ambiguous"))
            and abs(session.get(param)-37) < 0.001, "reload_failed")
    return {"offline_peak": round(peak, 7), "window": "X11_mapped", "identity": "matched",
            "utf8_preset": "restored"}


def load_client(src):
    spec = importlib.util.spec_from_file_location("errasynth_client", src / "tools/errasynth_client.py")
    client = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = client
    spec.loader.exec_module(client)
    return client


def bridge_files(src):
    files = {"tools/" + f: src / "tools" / f for f in
             ("errasynth_mcp.py", "errasynth_client.py", "agent_feedback.py", "agent_draft.py")}
    files["docs/AGENT_QUICKSTART_ZH.md"] = HERE / "AGENT_LINUX.md"
    for name, path in files.items():
        require(path.is_file() and path.resolve() == path, "missing_bridge_resource")
        yield name, path.read_bytes()


def check_bridge(src, home, env, port, installed=False):
    root = src if installed else home / "测试 Bridge"
    for name, data in (() if installed else bridge_files(src)):
        target = root / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    args = ["/usr/bin/python3", "-I", "-B", "-X", "utf8", root / "tools/errasynth_mcp.py"]
    test = sp.run(args + ["--check", str(port)], env=dict(env, ERRASYNTH_HEARING="0", ERRASYNTH_PROFILE="sound"),
                  stdin=sp.DEVNULL, stdout=sp.DEVNULL, stderr=sp.DEVNULL, cwd=home, timeout=15)
    require(test.returncode == 0, "bridge_handshake_failed")


def standalone(app, src, home, env, log, mark, *, installed=False):
    # alsa-lib splits ALSA_CONFIG_PATH on spaces and colons. Only the test
    # configuration needs a simple path. Keep HOME, XDG and install names intact.
    with tempfile.TemporaryDirectory(prefix="erra-pcm-", dir="/tmp") as private:
        return run_app(app, src, home, env, log, mark, installed, Path(private))


def run_app(app, src, home, env, log, mark, installed, private):
    mark("display")
    require(os.access(app, os.X_OK), "not_executable")
    require(shutil.which("xprop") and shutil.which("xwininfo"), "need_x11_utils")
    output("xwininfo", "-root", env=env)
    # Xvfb supplies a display but no sound card. JUCE selects "default" and
    # skips devices named "null". Keep the PCM and its config private to this
    # child. The measured signal still comes from the synth's isolated render.
    if os.environ.get("ERRA_SMOKE_NULL_PCM") == "1":
        pcm = private / "smoke-alsa.conf"
        pcm.write_text('pcm.default { type null hint { show on description "ErraSynth CI" } }\n',
                       encoding="ascii")
        env["ALSA_CONFIG_PATH"] = str(pcm)
    client = load_client(src)
    # Only this short-lived checker process looks in the private app profile.
    old = os.environ.get("XDG_CONFIG_HOME")
    os.environ["XDG_CONFIG_HOME"] = env["XDG_CONFIG_HOME"]
    try:
        require(client.instance_dirs() == [str(home/"配置 XDG/ErraSynth/instances")], "unexpected_profile")
        mark("launch")
        app_process = sp.Popen([app], cwd=home, env=env, stdin=sp.DEVNULL, stdout=log, stderr=sp.STDOUT)
        try:
            mark("discovery")
            limit = time.monotonic() + 75
            while time.monotonic() < limit:
                require(app_process.poll() is None, "app_exited")
                own = [c for c in client.discover() if c.pid == app_process.pid]
                if len(own) == 1:
                    break
                time.sleep(0.4)
            else:
                raise Failed("no_registration")
            mark("mapped_window")
            limit = time.monotonic() + 35
            while time.monotonic() < limit:
                require(app_process.poll() is None, "app_exited")
                if visible(app_process.pid, env):
                    break
                time.sleep(0.5)
            else:
                raise Failed("no_visible_window")
            mark("hello")
            with client.Client(own[0].port) as session:
                session.expected_instance_id = own[0].info["instanceId"]
                try:
                    result = inspect_session(session, client, app_process.pid, own[0].port, home, mark)
                    if installed:
                        mark("factory_rack")
                        names = {"factory:" + name for name in
                                 ("color_machine", "duck_shape", "glitch_crush", "lofi_tape", "Tidefold", "tide_teeth")}
                        require(names == set(session.call(cmd="modules", action="list")["available"]),
                                "factory_catalog")
                        loaded = session.call(cmd="modules", action="load", key="factory:Tidefold")
                        rack = session.call(cmd="modules", action="list")["rack"]
                        require(any(r["moduleId"] == loaded["moduleId"] for r in rack), "factory_load")
                        result["factory"] = "six_discovered_Tidefold_loaded"
                except client.ErraSynthError as err:
                    # Do not expose server messages, file names or instance data.
                    allowed = ("AUDIO_NOT_READY", "CALLBACK_BUSY", "PATCH_BUSY", "SNAPSHOT_UNAVAILABLE",
                               "INSTANCE_CLOSING", "STALE_INSTANCE", "TIMEOUT", "BAD_ARGUMENT",
                               "UNAUTHORIZED", "COMMAND_FAILED", "PROTOCOL", "CONNECTION")
                    raise Failed(err.code if err.code in allowed else "client_error") from None
                result["audio_profile"] = "alsa_null" if "ALSA_CONFIG_PATH" in env else "system"
            mark("bridge_check")
            check_bridge(src, home, env, own[0].port, installed)
            result["bridge"] = "hello_and_guides"
            require(app_process.poll() is None and visible(app_process.pid, env), "window_lost")
            return result
        finally:
            if app_process.poll() is None:
                app_process.terminate()
                try:
                    app_process.wait(10)
                except sp.TimeoutExpired:
                    app_process.kill()
                    app_process.wait(5)
    finally:
        if old is None:
            os.environ.pop("XDG_CONFIG_HOME", None)
        else:
            os.environ["XDG_CONFIG_HOME"] = old


def five_ratios(stdout):
    rows = [x.split() for x in stdout.splitlines() if x.startswith(b"FIVE_AUDIO ")]
    require(len(rows) == 5, "missing_five_audio")
    ratios = []
    for i, row in enumerate(rows, 1):
        require(len(row) == 4 and row[1] == str(i).encode(), "bad_five_index")
        ratio, inside = map(float, row[2:])
        require(math.isfinite(inside) and inside > 0.01 and math.isfinite(ratio) and ratio >= 0,
                "invalid_five_audio")
        ratios.append(ratio)
    return ratios


def vst3(module, run, home, env, log, mark):
    mark("moduleinfo")
    metadata(module)
    if run is None:
        loader = HERE / "vst3-load"
    else:
        mark("compile_loader")
        sdk = run/"JUCE/modules/juce_audio_processors/format_types/VST3_SDK"
        loader = home/"vst3-load"
        sp.run([os.environ.get("CXX", "c++"), "-std=c++17", "-DNDEBUG", "-I", sdk,
                HERE/"vst3_load.cpp", "-ldl", "-o", loader],
               cwd=home, env=env, stdout=log, stderr=sp.STDOUT, timeout=90, check=True)
    mark("load_component")
    loaded = sp.run([loader, module], cwd=home, env=env, stdin=sp.DEVNULL, stdout=log, stderr=sp.STDOUT,
                    timeout=60)
    require(loaded.returncode == 0, "loader_exit_" + str(loaded.returncode))
    log.flush()
    log.seek(0)
    lines = log.read().splitlines()
    require(all(x in lines for x in (b"SMOKE_CLASS_OK", b"SMOKE_INSTANCE_OK", b"SMOKE_UNLOAD_OK")),
            "missing_loader_proof")
    result = {"cid": CID, "component": "initialized_and_released", "midi_in": True, "stereo_out": True}
    if os.environ.get("ERRA_SMOKE_HOST"):
        mark("midi_project")
        player = Path(os.environ["ERRA_SMOKE_HOST"]).resolve(strict=True)
        # The component loader has exited. This independent host opens the full bundle.
        test = sp.run([player, module.parents[2]], cwd=home, env=env, stdin=sp.DEVNULL,
                      stdout=sp.PIPE, stderr=log, timeout=90)
        require(test.returncode == 0, "host_exit_" + str(test.returncode))
        matches = [line.split() for line in test.stdout.splitlines() if line.startswith(b"HOST_PASS ")]
        require(len(matches) == 1 and len(matches[0]) == 4, "missing_host_proof")
        _, first, second, size = matches[0]
        peaks = [float(first), float(second)]
        require(all(math.isfinite(p) and p > 1e-5 for p in peaks) and 256 <= int(size) <= 134217728,
                "bad_host_proof")
        result.update(midi_peaks=peaks, state_bytes=int(size), macro1_restored=0.625)
        mark("five_instances_2x")
        # Fresh process, no previous state-recall instances in its registry.
        test = sp.run([player, module.parents[2], "--five"], cwd=home, env=env, stdin=sp.DEVNULL,
                      stdout=sp.PIPE, stderr=log, timeout=120)
        log.write(test.stdout)
        require(test.returncode in (0, 56), "five_exit_" + str(test.returncode))
        ratios = five_ratios(test.stdout)
        require(test.returncode == 0 and max(ratios) < 2.0, "five_discontinuity_" +
                "_".join("%.5g" % x for x in ratios))
        result.update(five_ratios_44100_2x=ratios)
    return result


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("run", type=Path, help="Exact erra-linux-* directory with status.json")
    ap.add_argument("--src", type=Path, default=Path.cwd())
    ap.add_argument("--scope", choices=["solo", "vst3", "both"], default="solo")
    ap.add_argument("--output", type=Path)
    args = ap.parse_args()
    os.umask(0o077)
    run = args.run.resolve()
    parent = args.output.resolve() if args.output else run.parent
    parent.mkdir(parents=True, exist_ok=True)
    dest = Path(tempfile.mkdtemp(prefix="linux-smoke-", dir=parent))
    report = dict(version=VERSION, result="failed", stage="preflight", physical_audio="not_tested",
                  daw="not_tested", native_wayland="not_tested")
    def save():
        temp = dest/"summary.tmp"
        temp.write_text(json.dumps(report, indent=2), encoding="ascii")
        temp.replace(dest/"summary.json")
    save()
    try:
        require(sys.platform == "linux" and platform.machine() == "x86_64", "need_linux_x86_64")
        require(os.environ.get("DISPLAY"), "need_x11_display")
        meta = json.loads((run/"status.json").read_bytes())
        complete = meta.get("status") == "built" and meta.get("stage") == "complete"
        # A later VST3 build/inspection failure can leave a verified solo artifact.
        partial = (args.scope == "solo" and meta.get("status") == "failed"
                   and meta.get("stage") in ("build-VST3", "inspect-VST3") and "Standalone" in meta)
        require(meta.get("machine") == "x86_64" and (complete or partial), "not_a_completed_build")
        report["full_build_complete"] = complete
        kinds = {"solo": ["Standalone"], "vst3": ["VST3"], "both": list(ARTIFACTS)}[args.scope]
        for kind in kinds:
            item = report[kind] = {"result": "failed"}
            def mark(stage):
                item["stage"] = stage
                report["stage"] = kind + "/" + stage
                save()
            try:
                mark("artifact")
                path = artifact(run, meta, kind)
                item["sha256"] = meta[kind]["sha256"]
                with tempfile.TemporaryDirectory(dir=dest) as folder, (dest/(kind+".log")).open("w+b") as log:
                    home = Path(folder)
                    env = environment(home)
                    if kind == "Standalone":
                        result = standalone(path, args.src.resolve(), home, env, log, mark)
                    else:
                        result = vst3(path, run, home, env, log, mark)
                item.update(result, result="passed", stage="complete")
            except Exception as err:
                item["reason"] = str(err) if isinstance(err, Failed) else type(err).__name__
            save()
        if all(report[k]["result"] == "passed" for k in kinds):
            report.update(result="passed", stage="complete")
        else:
            report["stage"] = next(k+"/"+report[k]["stage"] for k in kinds if report[k]["result"] != "passed")
    except Exception as err:
        report["reason"] = str(err) if isinstance(err, Failed) else type(err).__name__
    save()
    print(json.dumps(report))
    return 0 if report["result"] == "passed" else 1


if __name__ == "__main__":
    sys.exit(main())
