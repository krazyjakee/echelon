"""Linux-only checks for the paired playtest controller. No game or SSH required."""
import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from lab.worker import prepare, sync_status
from playtest import plan, report, sustained_traffic

NODES = {"local": {"ip": "192.0.2.10"}, "remote": {"ssh": "test", "ip": "192.0.2.11",
                                                    "displays": [":1", ":2"]}}


class Playtest(unittest.TestCase):
    def test_lobby_burst_is_not_sustained_traffic(self):
        samples = ["G=0/0", "G=78/78", "G=80/80", "G=91/80", "G=102/93", "G=117/110"]
        self.assertFalse(sustained_traffic(samples))
        self.assertTrue(sustained_traffic(samples + ["G=132/124"]))

    def test_pairs(self):
        jobs = plan(NODES, ["cross", "reverse"], 49103, True)
        self.assertEqual(jobs["1-local-guest"]["address"], "192.0.2.11:49103")
        self.assertEqual(jobs["2-remote-guest"]["address"], "192.0.2.10:49104")
        self.assertEqual([j["sync"] for j in jobs.values()], [9113, 9113, 9114, 9114])
        with self.assertRaises(ValueError):
            plan(NODES, ["cross", "remote"], 49103, True)
        with self.assertRaises(ValueError):
            plan(NODES, ["local", "local"], 65535, False)

    def test_private_slots(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp) / "base"
            (base / "data").mkdir(parents=True)
            scripts = base / "src/system/scripts"
            scripts.mkdir(parents=True)
            (scripts.parent / "conviction_game.exe").touch()
            for name in ("ConvictionDesyncFix", "Conviction.Sync"):
                (scripts / (name + ".asi")).touch()
            fix = scripts / "ConvictionDesyncFix.ini"
            fix.write_text("[MAIN]\nLog=0\nD3DXMath=2\nX87Trig=1\nCrtSse2=1\n")
            (scripts / "Conviction.Sync.ini").write_text("[Sync]\nPort=9113\nLog=0\n")
            import base64
            defaults = Path(__file__).resolve().parents[1] / "SCCOnline.ini"
            for job in plan(NODES, ["local"], 49103, True, vanilla=True).values():
                job["files"] = {"SCCOnline.ini": base64.b64encode(defaults.read_bytes())}
                slot = Path(tmp) / str(job["slot"])
                slot.mkdir()
                _, logs, _ = prepare(job, slot)
                self.assertIn("D3DXMath=0", (logs.parent / fix.name).read_text())
                self.assertIn("D3DXMath=2", fix.read_text())
                self.assertIn("MultipleInstances=1", (logs.parent / "SCCOnline.ini").read_text())
                self.assertIn("Host=" + str(int(job["host"])), (logs.parent / "SCCOnline.ini").read_text())
                (logs / "SCCOnline.log").write_text("stale")
                sync_dir = logs.parent / ".sync"
                sync_dir.mkdir()
                (sync_dir / "HostSettings.txt").write_text("stale")
                (sync_dir / "Status.txt").write_text("CompatReady=1")
                job["vanilla"] = False
                prepare(job, slot)
                self.assertIn("D3DXMath=2", (logs.parent / fix.name).read_text())
                self.assertFalse((logs / "SCCOnline.log").exists())
                self.assertFalse(list(sync_dir.iterdir()))

    def test_failures_survive_a_successful_handshake(self):
        with tempfile.TemporaryDirectory() as tmp, contextlib.redirect_stdout(io.StringIO()):
            jobs = plan(NODES, ["cross"], 49103, True)
            for label, value in zip(jobs, ("12345678", "87654321")):
                path = Path(tmp) / label
                path.mkdir()
                (path / "SCCOnline.log").write_text("Peer connected via Direct IP\nPeer timed out\n")
                (path / "Conviction.Sync.log").write_text("no settings sync")
                (path / "ConvictionDesyncFix.log").write_text("MathHash=" + value)
                (path / "metadata.json").write_text(json.dumps({"hashes": {"game.exe": value}}))
            self.assertFalse(report(Path(tmp), jobs, True, dict.fromkeys(jobs, 0)))
            issues = (Path(tmp) / "summary.json").read_text()
            for expected in ("MathHash differs", "different game.exe", "initialization failed", "timeout"):
                self.assertIn(expected, issues)

    def test_match_needs_compatibility_and_a_lock(self):
        with tempfile.TemporaryDirectory() as tmp, contextlib.redirect_stdout(io.StringIO()):
            folder = Path(tmp)
            jobs = plan(NODES, ["cross"], 49103, True, lobby=True)
            exits = dict.fromkeys(jobs, 0)
            for label, job in jobs.items():
                path = folder / label
                path.mkdir()
                (path / "ready").touch()
                (path / "SCCOnline.log").write_text(
                    "Peer connected via Direct IP\nOnline lobby opened\n" +
                    "".join(f"Tunnel totals tx/rx D=1/1 G={n}/{n} S=4/3 failed=0\n" for n in range(0, 80, 20)))
                (path / "Conviction.Sync.log").write_text("Hooks installed")
                (path / "ConvictionDesyncFix.log").write_text("MathHash=8105378F")
                status = path / "Status.txt"
                self.assertFalse(sync_status(status))
                role = "host" if job["host"] else "guest"
                status.write_text(f"Pid=43\nRole={role}\nMatch=0\nCompatReady=1\nLocked=0\n")
                state = sync_status(status)
                self.assertNotIn("Pid", state)
                (path / "sync.jsonl").write_text(json.dumps(state) + "\n")
            self.assertFalse(report(folder, jobs, True, exits, match=True))
            for label in jobs:
                with (folder / label / "sync.jsonl").open("a") as log:
                    print(json.dumps(dict(Match="1", CompatReady="1", Locked="1")), file=log)
            self.assertTrue(report(folder, jobs, True, exits, match=True))
            # A dropped match can leave the settings handshake and traffic intact.
            with (folder / "1-remote-host/sync.jsonl").open("a") as log:
                for active in ("0", "1"):
                    print(json.dumps(dict(Role="host", Match=active, CompatReady="1", Locked="1")), file=log)
            self.assertFalse(report(folder, jobs, True, exits, match=True))
            summary = json.loads((folder / "summary.json").read_text())
            self.assertEqual(summary["issues"], ["1-remote-host left a confirmed match during the run"])
            self.assertTrue(summary["peers"]["1-remote-host"]["match_ended"])
            self.assertFalse(summary["peers"]["1-local-guest"]["match_ended"])
            with (folder / "1-local-guest/sync.jsonl").open("a") as log:
                print(json.dumps(dict(Role="guest", Match="0", CompatReady="0")), file=log)
            self.assertFalse(report(folder, jobs, True, exits, match=True))
            self.assertIn("compatibility lost", (folder / "summary.json").read_text())


if __name__ == "__main__":
    unittest.main()
