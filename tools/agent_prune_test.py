"""Offline registration maintenance tests. Live directories and sockets are never used."""
from contextlib import redirect_stdout
import io
import json
import os
from pathlib import Path
import tempfile
import time
import unittest
from unittest.mock import patch

import errasynth as cli
import errasynth_client as es
import errasynth_mcp as mcp


def refused(*args, **kwargs):
    raise es.ErraSynthError("fixture", "UNREACHABLE") from ConnectionRefusedError()


class Maintenance(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.root = Path(tmp.name)
        self.addCleanup(tmp.cleanup)
        mcp.reset_client()
        self.addCleanup(mcp.reset_client)
        self.stub(es, "instance_dirs", return_value=[tmp.name])
        self.stub(es.socket, "socket", side_effect=AssertionError("network"))
        self.stub(os, "environ", new={})
        self.talk = self.stub(es, "_talk", side_effect=refused)

    def stub(self, obj, key, **options):
        p = patch.object(obj, key, **options)
        self.addCleanup(p.stop)
        return p.start()

    def card(self, pid, port=51543, name=None, age=180, **kwargs):
        path = self.root / (name or f"{pid}.json")
        body = dict(pid=pid, port=port, app="ErraSynth", token="fixture")
        body.update(kwargs)
        path.write_text(json.dumps(body), encoding="utf-8")
        stamp = time.time() - age
        os.utime(path, (stamp, stamp))
        return path

    def test_no_maintenance_on_first_client(self):
        self.card(11)
        count = self.stub(es, "card_count", return_value=201)
        prune = self.stub(es, "prune_cards")
        self.talk.side_effect = None
        self.talk.return_value = dict(ok=True, pid=11, instanceId="A")
        self.assertEqual(mcp.get_client().expected_instance_id, "A")
        count.assert_not_called()
        prune.assert_not_called()
        self.assertEqual([c.args[1]["cmd"] for c in self.talk.call_args_list], ["hello"])

    def test_uncertainty_retains_every_record(self):
        paths = [self.card(11), self.card(12)]
        for reply in (es.ErraSynthError("fixture", "TIMEOUT"), es.ErraSynthError("fixture", "PROTOCOL"),
                      es.ErraSynthError("fixture", "UNREACHABLE"), [], {}, dict(ok=True),
                      dict(ok=False, code="UNAUTHORIZED"), dict(ok=False, code="STALE_INSTANCE"),
                      dict(ok=False, code="TOO_MANY_CLIENTS", pid=11)):
            with self.subTest(reply=reply):
                self.talk.side_effect = [reply, reply]
                es.discover(clean_stale=True)
                self.assertEqual(es.prune_cards(), dict(removed=0, kept=2))
                self.assertTrue(all(p.exists() for p in paths))

    def test_only_refused_old_recognized_cards_are_eligible(self):
        first = self.card(11, port=65535)
        sibling = self.card(11, name="11-51543-sibling.json")
        protected = [self.card(12, age=0), self.card(13, app="Other"),
                     self.card(14, name="unrelated.json"), self.card(15, name="15-9876-other.json")]
        self.assertEqual(es.prune_cards(), dict(removed=2, kept=4))
        self.assertFalse(first.exists() or sibling.exists())
        self.assertTrue(all(p.exists() for p in protected))

    def test_recheck_after_probe_and_count_failed_deletions(self):
        refreshed, replaced, locked = [self.card(i) for i in (11, 12, 13)]
        def change(*args, **kwargs):
            stamp = replaced.stat().st_mtime
            os.utime(refreshed, None)
            self.card(12, token="changed")
            os.utime(replaced, (stamp, stamp))
            refused()
        self.talk.side_effect = change
        with patch.object(os, "remove", side_effect=PermissionError) as remove:
            self.assertEqual(es.prune_cards(), dict(removed=0, kept=3))
            remove.assert_called_once_with(str(locked))

    def test_confirmed_owner_and_shared_pid(self):
        owned = self.card(11)
        obsolete = self.card(12)
        sibling = self.card(11, port=31500, name="11-31500-abc.json")
        self.talk.side_effect = lambda *a, **kw: dict(ok=True, pid=11)
        self.assertEqual(es.prune_cards(), dict(removed=1, kept=2))
        self.assertTrue(owned.exists() and sibling.exists())
        self.assertFalse(obsolete.exists())

    def test_clean_cli_preserves_target_and_busy_response(self):
        self.card(11)
        old = self.card(12, port=51544)
        fresh = self.card(13, port=51544, age=0)
        self.card(14, port=51545)
        def reply(port, *args, **kwargs):
            if port == 51543:
                return dict(ok=True, pid=11, instanceId="A")
            if port == 51545:
                return dict(ok=False, code="TOO_MANY_CLIENTS")
            refused()
        self.talk.side_effect = reply
        out = io.StringIO()
        with redirect_stdout(out):
            self.assertEqual(cli.main(["instances", "--clean"]), 0)
        result = json.loads(out.getvalue())
        self.assertEqual([(r["pid"], r.get("instanceId")) for r in result], [(14, None), (11, "A")])
        self.assertEqual(result[0]["code"], "TOO_MANY_CLIENTS")
        self.assertFalse(old.exists())
        self.assertTrue(fresh.exists())
        self.assertEqual(self.talk.call_count, 3)


if __name__ == "__main__":
    unittest.main()
