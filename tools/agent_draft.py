"""Bridge-owned, headless Windows instrument. Never use live discovery here."""
from __future__ import annotations

import atexit
import json
import os
from pathlib import Path
import secrets
import subprocess
import sys
import tempfile
import threading
import time

from errasynth_client import Client, ErraSynthError

IDLE_SECONDS = 300
START_SECONDS = 15
STEPS = ("list_parameters", "get_parameter", "wavetable", "wave_frame", "lfo_shape",
         "set_parameters", "list_modulation_connections", "connect_modulation",
         "set_modulation", "disconnect_modulation", "analyze_preset", "undo")
SCHEMA = {
    "type": "object", "additionalProperties": False,
    "properties": {
        "steps": {"type": "array", "maxItems": 32, "items": {
            "type": "object", "required": ["tool"], "additionalProperties": False,
            "properties": {"tool": {"type": "string", "enum": list(STEPS)},
                           "arguments": {"type": "object"}}}},
        "draftId": {"type": "string", "description": "Continue only this retained draft."},
        "keep": {"type": "boolean", "description": "Retain for another call. Default false closes after success."},
        "saveAs": {"type": "string", "description": "New absolute .errasynth path in an existing folder. Filename sets the preset name."},
        "close": {"type": "boolean", "description": "Discard. Supply only draftId and close=true."},
    },
}


def worker_path():
    if sys.platform != "win32":
        return None
    if getattr(sys, "frozen", False):
        path = Path(sys.executable).with_name("ErraDraft.exe")
    else:
        path = Path(os.environ.get("ERRA_DEV_DRAFT_WORKER", ""))
    return path if path.is_absolute() and path.is_file() else None


class PrivateClient(Client):
    def _refresh_token(self):
        # A stale private credential must never be replaced with a public card.
        return False


def profile_env(root):
    env = {k: v for k, v in os.environ.items() if not k.startswith(("ERRA_", "ERRASYNTH_"))}
    for key, sub in {"USERPROFILE": ".", "HOME": ".", "APPDATA": "AppData/Roaming",
                     "LOCALAPPDATA": "AppData/Local", "TMP": "Temp", "TEMP": "Temp",
                     "ERRA_SYNTH_CONTENT_DIR": "content", "ERRA_SYNTH_SETTINGS_DIR": "settings",
                     "ERRA_AI_SESSION_DIR": "sessions", "ERRA_SYNTH_SERUM_DIR": "serum",
                     "ERRA_SYNTH_SERUM2_DIR": "serum2", "ERRA_SYNTH_VITAL_DIR": "vital"}.items():
        (root / sub).mkdir(parents=True, exist_ok=True)
        env[key] = str(root / sub)
    env.update(HOMEDRIVE=root.drive, HOMEPATH=str(root)[len(root.drive):],
               ERRA_DRAFT_PROFILE=str(root), ERRA_SYNTH_PORT=str(49000 + secrets.randbelow(15000)),
               ERRA_SYNTH_SPLASH="0", ERRA_SYNTH_UPDATE_URL=str(root / "offline.json"))
    return env


class Worker:
    def __init__(self, exe):
        self.key = secrets.token_hex(16)
        self.profile = tempfile.TemporaryDirectory(prefix="ErraDraft-")
        root = Path(self.profile.name).resolve()
        self.process = None
        # Register after TemporaryDirectory so interpreter shutdown stops the
        # child before weakref finalizers try to remove its working directory.
        atexit.register(self.stop)
        try:
            env = profile_env(root)
            self.process = p = subprocess.Popen(
                [str(exe)], cwd=root, env=env, creationflags=subprocess.CREATE_NO_WINDOW,
                stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            card = root / "AppData/Roaming/ErraSynth/instances" / f"{p.pid}.json"
            deadline = time.monotonic() + START_SECONDS
            while time.monotonic() < deadline:
                if p.poll() is not None:
                    raise ErraSynthError(f"Draft worker exited during startup ({p.returncode})", "DRAFT_START")
                try:
                    data = json.loads(card.read_bytes())
                except (OSError, ValueError):
                    time.sleep(.025)
                    continue
                if (data.get("pid") != p.pid or not data.get("token")
                        or type(data.get("port")) is not int or not 1024 < data["port"] < 65536):
                    raise ErraSynthError("Invalid private registration", "DRAFT_START")
                self.client = PrivateClient(data["port"], token=data["token"])
                self.verify()
                return
            raise ErraSynthError("Timed out opening draft", "DRAFT_START")
        except BaseException:
            self.stop()
            raise

    def verify(self):
        p = self.process
        if p.poll() is not None:
            raise ErraSynthError("Draft worker exited", "DRAFT_EXPIRED")
        hello = self.client.hello()
        if hello.get("pid") != p.pid or not self.client.expected_instance_id:
            raise ErraSynthError("Draft identity changed", "DRAFT_EXPIRED")
        p.stdin.write(b".")
        p.stdin.flush()

    def stop(self):
        atexit.unregister(self.stop)
        p = self.process
        if p is not None:
            try:
                p.stdin.close()
            except OSError:
                pass
            try:
                p.wait(3)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()
        self.profile.cleanup()


class DraftSlot:
    """One retained instrument per stdio Bridge. Never queue a conflicting request."""
    def __init__(self):
        self.lock = threading.Lock()
        self.closing = threading.Event()
        self.worker = None
        self.timer = None

    def _close(self):
        if self.timer:
            self.timer.cancel()
            self.timer = None
        old, self.worker = self.worker, None
        if old:
            old.stop()

    def shutdown(self):
        with self.lock:
            self._close()

    def disconnect(self):
        self.closing.set()
        self.shutdown()

    def _expire(self):
        with self.lock:
            if self.timer is threading.current_thread():
                self._close()

    def run(self, args, execute):
        exe = worker_path()
        if not exe:
            raise ErraSynthError("Windows draft worker unavailable", "DRAFT_UNAVAILABLE")
        if not self.lock.acquire(False):
            raise ErraSynthError("Another draft request is running", "PATCH_BUSY")
        try:
            if self.closing.is_set():
                raise ErraSynthError("Bridge disconnected", "DRAFT_EXPIRED")
            key = args.get("draftId")
            if key is not None:
                if not self.worker or self.worker.key != key:
                    raise ErraSynthError("Draft not found in this Bridge", "DRAFT_EXPIRED")
            elif self.worker:
                raise ErraSynthError("Use the retained draftId or close it first", "PATCH_BUSY")
            if args.get("close"):
                self._close()
                return {"closed": True}
            if not self.worker:
                self.worker = Worker(exe)
            try:
                self.worker.verify()
                result = execute(self.worker.client)
                if args.get("keep"):
                    if self.timer:
                        self.timer.cancel()
                    self.timer = threading.Timer(IDLE_SECONDS, self._expire)
                    self.timer.daemon = True
                    self.timer.start()
                    result.update(draftId=self.worker.key, idleSeconds=IDLE_SECONDS)
                else:
                    self._close()
                return result
            except BaseException:
                # A partially executed batch never becomes the next baseline.
                self._close()
                raise
        finally:
            self.lock.release()


slot = DraftSlot()
