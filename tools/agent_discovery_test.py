"""Offline discovery regression. Only temporary cards and fake sockets are used."""
import json
import os
from pathlib import Path
import tempfile
import threading
import time
import unittest
from concurrent.futures import ThreadPoolExecutor
from unittest.mock import MagicMock, patch

import errasynth_mcp as bridge

es = bridge.osx
MARK = "private-fixture"


class Discovery(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.addCleanup(bridge.reset_client)
        self.dirs = self.stub(es, "instance_dirs", return_value=[tmp.name, str(self.root / "missing")])
        self.stub(bridge.draft, "worker_path", return_value=None)
        self.stub(es, "registration_root_mismatch", return_value=False)
        self.stub(es.socket, "socket", side_effect=AssertionError("network"))
        self.connect = self.stub(es.socket, "create_connection")
        self.sock = self.connect.return_value.__enter__.return_value

    def stub(self, obj, name, **options):
        p = patch.object(obj, name, **options)
        self.addCleanup(p.stop)
        return p.start()

    def card(self, port=49001, name=MARK, token=MARK):
        path = self.root / (name + ".json")
        path.write_text(json.dumps(dict(port=port, token=token, pid=54321)), encoding="utf-8")
        return path

    def missing(self, seen, probes, cli=True, **failures):
        result = bridge._discovery(cli=True) if cli else json.loads(bridge.tool_list_instances({}))
        self.assertEqual((result["state"], result["count"], result["instances"]), ("no_instance", 0, []))
        self.assertEqual(result["diagnostics"], dict(cardsSeen=seen, probes=probes, **failures))
        self.assertIn("TEST CONNECTION" if bridge.sys.platform == "win32" else "Python path", result["next"])
        self.assertNotIn("instanceDir", result)
        for value in (MARK, self.root.name, "49001", "54321", "sessionArgs", "editTarget"):
            self.assertNotIn(value, json.dumps(result))
        return result

    def test_profile_hint_is_redacted_and_does_not_expand_discovery(self):
        with patch.object(es, "registration_root_mismatch", return_value=True):
            result = self.missing(0, 0, profilePathMismatch=1)
            self.assertIn("different roaming folders", result["next"])
            self.dirs.assert_called_once_with()
            self.connect.assert_not_called()

    def test_future_dated_leftover_cannot_shadow_current_instance(self):
        old = self.card(name="old", token="old")
        future = time.time() + 120
        os.utime(old, (future, future))
        self.assertEqual(es.token_for_port(49001), "old")  # sole card remains usable
        self.card(name="fresh", token="fresh")
        self.assertEqual(es.token_for_port(49001), "fresh")
        self.assertEqual(es.token_for_port(49001, 54321), "fresh")
        with patch.object(es, "_probe", return_value={"ok": True, "pid": 54321}) as probe:
            self.assertEqual(len(es.discover()), 1)
            self.assertEqual(probe.call_args.args, (49001, "fresh"))
            self.assertEqual(es.newest_card().pid, 54321)
            self.assertEqual(probe.call_args.args, (49001, "fresh"))
            self.assertEqual(probe.call_count, 2)
        self.assertTrue(old.is_file())

    def test_old_heartbeat_crossing_the_clock_boundary(self):
        old = self.card(name="54321-49001-" + "a"*32, token="old")
        recent = self.card(name="54321-49001-" + "b"*32, token="recent")
        now = time.time()
        os.utime(old, (now+6, now+6))
        original = os.stat
        def stat(path, **kw):
            if kw.get("follow_symlinks") is False:
                birth = now - (10 if Path(path) == old else 1)
                return MagicMock(st_birthtime_ns=int(birth*1e9))
            return original(path, **kw)
        with patch.object(es.sys, "platform", "win32"), patch.object(es.os, "stat", side_effect=stat):
            for t in (now, now+5, now+7, now+20):
                with self.subTest(t=t), patch.object(es.time, "time", return_value=t):
                    self.assertEqual(es.token_for_port(49001), "recent")
        self.assertTrue(old.exists() and recent.exists())
        self.connect.assert_not_called()

    def test_not_seen_or_unreadable(self):
        (self.root / "ignore.txt").write_text(MARK)
        self.assertIn("visible", self.missing(0, 0, cli=False)["next"])
        with patch.object(os, "listdir", side_effect=PermissionError(MARK)):
            self.missing(0, 0, unreadableDirs=2)
        self.card()
        with patch("builtins.open", side_effect=PermissionError(MARK)):
            self.missing(1, 0, unreadableCards=1)
        self.connect.assert_not_called()

    def test_invalid_cards_do_not_trigger_fallback(self):
        self.card().write_text("{")
        for i, port in enumerate((True, -1, 0, 65536, 1.5, None)):
            self.card(port, str(i))
        self.missing(7, 0, invalidCards=7)
        self.connect.assert_not_called()

    def test_three_timeout_phases_and_refusal(self):
        self.card()
        for fn, cause, category in (
                (self.connect, TimeoutError, "connectTimeout"),
                (self.sock.sendall, TimeoutError, "sendTimeout"),
                (self.sock.recv, TimeoutError, "replyTimeout"),
                (self.connect, ConnectionRefusedError, "connectionRefused"),
                (self.sock.recv, ConnectionResetError, "unreachable")):
            with self.subTest(category=category):
                fn.side_effect = cause(MARK)
                self.missing(1, 1, **{category: 1})
                fn.side_effect = None
        self.assertEqual(self.connect.call_count, 5)
        self.assertTrue(all(c.kwargs == {"timeout": .25} for c in self.connect.call_args_list))
        self.sock.settimeout.assert_called_with(.25)

    def test_failure_codes_are_allowlisted(self):
        self.card()
        for code, category in (("UNAUTHORIZED", "unauthorized"), ("STALE_INSTANCE", "staleInstance"),
                               (MARK, "rejected"), ([MARK], "rejected")):
            self.sock.recv.return_value = json.dumps(dict(ok=False, code=code, error=MARK, instanceId=MARK)).encode() + b"\n"
            self.missing(1, 1, cli=False, **{category: 1})
        for reply in (b"[]\n", b"invalid\n", b"{}\n", b'{"ok":"false"}\n',
                      b'{"ok":true,"capabilities":null}\n', b'{"ok":true,"pid":"private-fixture"}\n'):
            self.sock.recv.return_value = reply
            self.missing(1, 1, invalidReply=1)

    def test_one_probe_per_candidate_no_retry_or_cross_call_history(self):
        old = self.card(name="old", token="old")
        os.utime(old, (1500000000,) * 2)
        self.card()
        self.card(49002, "legacy", "")
        seen = {}
        def connect(address, timeout):
            _, port = address
            conn = MagicMock()
            sock = conn.__enter__.return_value
            seen[port] = sock
            sock.recv.return_value = b'{"ok":false,"code":"UNAUTHORIZED"}\n'
            if port == 49002:
                sock.recv.side_effect = TimeoutError(MARK)
            return conn
        self.connect.side_effect = connect
        self.missing(3, 2, unauthorized=1, replyTimeout=1)
        self.dirs.assert_called_once_with()
        self.assertEqual(self.connect.call_count, 2)
        self.assertEqual(json.loads(seen[49001].sendall.call_args.args[0]), dict(cmd="hello", token=MARK))
        self.assertEqual(json.loads(seen[49002].sendall.call_args.args[0]), dict(cmd="hello"))
        self.assertEqual(len(list(self.root.glob("*.json"))), 3)
        self.dirs.return_value = []
        self.missing(0, 0)

    def test_busy_legacy_and_live_states_unchanged(self):
        self.card()
        for body, state in ((dict(ok=False, code="TOO_MANY_CLIENTS"), "busy"),
                            (dict(ok=True), "legacy"), (dict(ok=True, instanceId="A"), "ready")):
            self.sock.recv.return_value = json.dumps(body).encode() + b"\n"
            with patch.object(bridge, "_first_patch", return_value={"capabilities": {"waveRank": False}}):
                result = bridge._discovery(cli=True)
            self.assertEqual(result["state"], state)
            self.assertNotIn("diagnostics", result)
            self.assertEqual("sessionArgs" in result["instances"][0], state == "ready")

    def test_overlapping_requests_do_not_share_counts(self):
        self.card()
        local = threading.local()
        together = threading.Barrier(2, timeout=5)
        self.dirs.side_effect = lambda: [local.root]
        self.connect.side_effect = TimeoutError(MARK)
        def run(live):
            local.root = str(self.root if live else self.root / "missing")
            together.wait()
            return bridge._discovery(cli=True)["diagnostics"]
        with ThreadPoolExecutor(max_workers=2) as pool:
            results = list(pool.map(run, (True, False)))
        self.assertEqual(results, [dict(cardsSeen=1, probes=1, connectTimeout=1), dict(cardsSeen=0, probes=0)])


if __name__ == "__main__":
    unittest.main()
