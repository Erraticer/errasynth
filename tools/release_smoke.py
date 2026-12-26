"""Private Windows profile for each check_release --smoke command."""
import base64
import json
import math
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile


def write_table(folder):
    # Two distinct end keys exercise the full multi-frame loader without a user bank.
    keys = []
    for position, partial in ((0, 2), (255, 5)):
        samples = [0.6 * math.sin(x) + 0.3 * math.sin(partial * x)
                   for x in (math.tau * i / 2048 for i in range(2048))]
        data = base64.b64encode(struct.pack("<2048f", *samples)).decode("ascii")
        keys.append(dict(position=position, interpolation=1, wave_data=data))
    source = dict(type="Wave Source", interpolation=1, interpolation_style=1, keyframes=keys)
    table = dict(name="GrowlVowel fixture", version="1.5.5", author="", full_normalize=False,
                 remove_all_dc=False, groups=[dict(components=[source])])
    folder.mkdir(parents=True)
    (folder / "GrowlVowel fixture.errawt").write_text(
        json.dumps(dict(format="errasynth.wavetable", formatVersion=1, wavetable=table)),
        encoding="utf-8")


def profile(home):
    env = {k: v for k, v in os.environ.items()
           if not k.upper().startswith(("ERRA_", "ERRASYNTH_", "OPENAI_", "ANTHROPIC_", "PYTHON"))}
    for key, sub in {
        "USERPROFILE": ".", "HOME": ".", "CODEX_HOME": ".codex",
        "APPDATA": "AppData/Roaming", "LOCALAPPDATA": "AppData/Local", "TEMP": "tmp", "TMP": "tmp",
        "ERRA_SYNTH_SETTINGS_DIR": "settings", "ERRA_SYNTH_CONTENT_DIR": "content",
        "ERRA_AI_SESSION_DIR": "sessions", "ERRA_SYNTH_SERUM_DIR": "serum",
        "ERRA_SYNTH_SERUM2_DIR": "serum2", "ERRA_SYNTH_VITAL_DIR": "vital",
    }.items():
        path = home / sub
        path.mkdir(parents=True, exist_ok=True)
        env[key] = str(path)
    for bank in ("serum", "serum2", "vital"):
        for child in ("Tables", "Presets"):
            (home / bank / child).mkdir()
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        env["ERRA_SYNTH_PORT"] = str(sock.getsockname()[1])
    env.update(HOMEDRIVE=home.drive, HOMEPATH=str(home)[len(home.drive):], TMPDIR=env["TMP"],
               ERRA_SYNTH_SPLASH="0", ERRA_SYNTH_UPDATE_URL=str(home / "offline.json"),
               PYTHONDONTWRITEBYTECODE="1", PYTHONUTF8="1", PYTHONNOUSERSITE="1")
    # The native probe uses Windows shell folders. Verify them in a child
    # before launching anything that can write settings or instance cards.
    subprocess.run([sys.executable, "-B", "-c", """
import ctypes, os, pathlib
for folder, variable in ((26, 'APPDATA'), (28, 'LOCALAPPDATA')):
    buf = ctypes.create_unicode_buffer(32768)
    if (not ctypes.windll.shell32.SHGetSpecialFolderPathW(None, buf, folder, False)
            or pathlib.Path(buf.value) != pathlib.Path(os.environ[variable])):
        raise SystemExit('Smoke profile not isolated: ' + variable)
"""], cwd=home, env=env, check=True)
    return env


def run(build, root, *args):
    # A killed probe may leave an instance card. Never share its profile with
    # the next test, or clean up cards belonging to another process.
    with tempfile.TemporaryDirectory(prefix="smoke-", dir=build) as tmp:
        home = Path(tmp).resolve()
        env = profile(home)
        if "tools/agent_workflow_test.py" in args:
            write_table(home / "content" / "Wavetables")
        subprocess.run(args, cwd=root, env=env, check=True)
