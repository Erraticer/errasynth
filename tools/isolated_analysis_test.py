"""Exercise the shared renderer with two processors in one probe process."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import wave
import struct

import errasynth_client as es


def run(probe):
    proc = subprocess.Popen([probe, "--pair"], stdout=subprocess.PIPE, text=True)
    try:
        tag, first, second = proc.stdout.readline().split()
        assert tag == "PAIR" and first != second
        a, b = es.Client(int(first)), es.Client(int(second))
        for client in (a, b):
            assert client.hello()["pid"] == proc.pid
        try:
            es.instance_for_pid(proc.pid)
        except es.ErraSynthError as error:
            assert error.code == "AMBIGUOUS_INSTANCE"
        else:
            raise AssertionError("shared PID silently selected a sibling")
        time.sleep(.15)
        a.note_on(45)
        with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(1) as pool:
            path = str(Path(tmp) / "live.wav")
            capture = pool.submit(es.Client(int(first)).listen_to_wav, path, seconds=3)
            time.sleep(.3)
            cold = a.analyze(seconds=14, isolated=True)
            assert not cold["engineReused"] and cold["bpm"] == 137
            assert cold["sampleRate"] == 48000 and len(cold["segments"]) == 14
            warm = a.analyze(seconds=1, isolated=True)
            assert warm["engineReused"] and not warm["includesUserRack"]
            result = capture.result()
            a.note_off(45)
            assert not result["dropped"] and result["frames"] == 144000, result
            with wave.open(path) as audio:
                while audio.tell() < audio.getnframes():
                    samples = audio.readframes(256)
                    assert any(v[0] for v in struct.iter_unpack("<h", samples))
            print("PASS held note through analysis, 137 BPM, snapshot ms", cold["captureMs"], warm["captureMs"])
        other = b.analyze(seconds=1, isolated=True)
        assert other["sampleRate"] == 44100 and other["bpm"] == 120 and not other["engineReused"]
        assert not a.analyze(seconds=1, isolated=True)["engineReused"]
        print("PASS same-process instance switch and rate isolation")
        time.sleep(16)
        assert not a.analyze(seconds=1, isolated=True)["engineReused"]
        print("PASS idle eviction")
    finally:
        proc.terminate()
        proc.wait()


if __name__ == "__main__":
    run(sys.argv[1])
