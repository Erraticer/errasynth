"""Unload a disposable instance while its message thread cannot service a save."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
import tempfile
import time

import errasynth_client as es


def check(probe):
    with tempfile.TemporaryDirectory() as tmp:
        target = Path(tmp) / "cancelled.errasynth"
        proc = subprocess.Popen([probe, "--shutdown"], stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE, text=True)
        try:
            port = int(proc.stdout.readline().split()[-1])
            assert es.Client(port).hello()["pid"] == proc.pid
            # A stalled editor cannot supply optional table metadata.
            # The ordinary readout must still work and release the request.
            frame = es.Client(port).call(cmd="readout", name="osc_1_wave_frame", timeout=1)
            assert "raw" in frame and "driven" in frame and "sourceFrame" not in frame, frame
            assert frame.get("sourceFrameUnavailable") == "messageThreadUnavailable", frame
            with ThreadPoolExecutor(1) as pool:
                task = pool.submit(es.Client(port).save_preset, str(target), snapshot=True)
                try:
                    # A second request must observe the first holding the patch lock.
                    for _ in range(40):
                        time.sleep(0.025)
                        try:
                            es.Client(port).call(cmd="undo", timeout=0.2)
                        except es.ErraSynthError as e:
                            if e.code == "PATCH_BUSY":
                                break
                            raise
                    else:
                        raise AssertionError("queued save did not acquire the patch lock")
                    proc.stdin.write("\n")
                    proc.stdin.flush()
                    assert proc.wait(timeout=5) == 0
                    print(proc.stdout.read().strip())
                    assert not target.exists()
                    try:
                        task.result(timeout=2)
                    except (es.ErraSynthError, OSError):
                        pass
                    else:
                        raise AssertionError("shutdown save unexpectedly succeeded")
                finally:
                    if proc.poll() is None:
                        proc.kill()
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.wait()


def check_format(probe):
    proc = subprocess.Popen([probe, "--change-format"], stdout=subprocess.PIPE, text=True)
    try:
        port = int(proc.stdout.readline().split()[-1])
        client = es.Client(port)
        assert client.hello()["pid"] == proc.pid
        with tempfile.TemporaryDirectory() as tmp:
            first = client.listen_to_wav(str(Path(tmp) / "old.wav"), seconds=2)
            assert first["ended"] and first["reason"] == "format_changed", first
            assert first["sampleRate"] == 48000 and 0 < first["frames"] <= 8192, first
            second = client.listen_to_wav(str(Path(tmp) / "new.wav"), seconds=1.0)
            assert second["sampleRate"] == 44100 and second["frames"] == 44100, second
            print("PASS format change stops old stream and allows new capture")
    finally:
        proc.terminate()
        proc.wait()


if __name__ == "__main__":
    check_format(sys.argv[1])
    for _ in range(3):
        check(sys.argv[1])
    print("PASS stalled message queue, shutdown and cancelled save")
