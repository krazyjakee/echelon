"""Run paired SCCOnline fixtures or games locally and over SSH. See docs/playtest.md."""
import argparse
import asyncio
import base64
from datetime import datetime, timezone
import ipaddress
import json
import os
from pathlib import Path
import re
import shlex
import signal
import sys
import time

from lab.worker import LOGS

ROOT = Path(__file__).resolve().parents[1]
WORKER = ROOT / "tools/lab/worker.py"
PAIRS = {"local": ("local", "local"), "remote": ("remote", "remote"),
         "cross": ("remote", "local"), "reverse": ("local", "remote")}


def plan(config, cases, port, play, lobby=False, vanilla=False):
    slots = {"local": 0, "remote": 0}
    jobs = {}
    for i, case in enumerate(cases):
        host, guest = PAIRS[case]
        ip = "127.0.0.1" if host == guest else str(ipaddress.IPv4Address(config[host]["ip"]))
        if not 1024 <= port + i <= 65535:
            raise ValueError("Direct port out of range")
        for role, node in (("host", host), ("guest", guest)):
            if node == "remote" and not config[node].get("ssh"):
                raise ValueError("Set remote.ssh to an SSH destination")
            slots[node] += 1
            if config[node].get("displays") and slots[node] > len(config[node]["displays"]):
                raise ValueError(f"Not enough dedicated displays on {node}")
            label = f"{i+1}-{node}-{role}"
            jobs[label] = dict(config[node], slot=slots[node], label=label, play=play, lobby=lobby,
                               host=role == "host", port=port+i, vanilla=vanilla,
                               sync=9112+slots[node] if play else 9113,
                               address="" if role == "host" else f"{ip}:{port+i}")
    return jobs


def read(folder, name):
    path = folder / name
    return path.read_text(errors="replace") if path.exists() else ""


def sustained_traffic(samples):
    # Discovery can produce a single large burst even when both peers stay in the lobby.
    previous = None
    streak = 0
    for sample in samples:
        match = re.search(r"\bG=(\d+)/(\d+)", sample)
        if not match:
            continue
        current = tuple(map(int, match.groups()))
        if previous and all(n - old >= 10 for n, old in zip(current, previous)):
            streak += 1
            if streak >= 3:
                return True
        else:
            streak = 0
        previous = current
    return False


def report(folder, jobs, play, statuses, match=False, interrupted=False):
    results = {}
    issues = ["Controller received SIGTERM. Run interrupted."] if interrupted else []
    for label, job in jobs.items():
        path = folder / label
        online, sync, fix = (read(path, name) for name in LOGS[:3])
        hashes = re.findall(r"MathHash=([0-9a-fA-F]{8})", fix)
        samples = re.findall(r"Tunnel totals (.*)", online)
        runtime = read(path, "runtime.log")
        states = [json.loads(line) for line in read(path, "sync.jsonl").splitlines()]
        compatible = match_confirmed = match_ended = lost_sync = False
        for state in states:
            if match_confirmed and state.get("Match") == "0":
                match_ended = True
            if state.get("CompatReady") == "1":
                compatible = True
                if state.get("Match") == "1" and state.get("Locked") == "1":
                    match_confirmed = True
            elif compatible and state.get("Role") in ("guest", "host"):
                lost_sync = True
        if "Presenter: Failed" in runtime:
            issues.append(f"{label} Vulkan presentation failed")
        if play and not sync:
            issues.append(f"{label} missing Conviction.Sync log")
        if re.search(r"Peer (handshake )?timed out|UDP transport send failed|failed=[1-9]|\[ERROR\]", online):
            issues.append(f"{label} transport error or timeout")
        if play and re.search(r"nothing patched|[1-9]\d* skipped|bytes differ", fix):
            issues.append(f"{label} DesyncFix skipped patches")
        if play and statuses.get(label) not in (0, -15):
            issues.append(f"{label} unexpected exit or lost worker")
        traffic = sustained_traffic(samples)
        if match:
            if not compatible:
                issues.append(f"{label} settings compatibility unconfirmed")
            elif not match_confirmed:
                issues.append(f"{label} Sync never confirmed a locked match")
            if match_ended:
                issues.append(f"{label} left a confirmed match during the run")
            if lost_sync:
                issues.append(f"{label} settings compatibility lost during play")
            if not (path / "ready").exists():
                issues.append(f"{label} Ready click unconfirmed")
            elif not traffic:
                issues.append(f"{label} no sustained gameplay traffic observed")
        results[label] = dict(connected="Peer connected via Direct IP" in online,
                              lobby="Online lobby opened" in online,
                              sustained_traffic=traffic,
                              compatible=compatible, match_confirmed=match_confirmed,
                              match_ended=match_ended,
                              port=job["port"], sync_port=job["sync"],
                              math=hashes[-1] if hashes else None,
                              sync_failed=bool(re.search("no settings sync|Unsupported setup", sync, re.I)),
                              last_sample=samples[-1] if samples else None,
                              exit=statuses.get(label))
    names = list(jobs)
    for a, b in zip(names[::2], names[1::2]):
        left, right = results[a], results[b]
        for name in (a, b):
            result = results[name]
            if not result["connected"]:
                issues.append(f"{name} did not connect")
            if result["sync_failed"]:
                issues.append(f"{name} Conviction.Sync initialization failed")
            if play and not result["math"]:
                issues.append(f"{name} missing MathHash")
            if jobs[name]["lobby"] and not result["lobby"]:
                issues.append(f"{name} did not log an open lobby")
            if not play and result["exit"] != 0:
                issues.append(f"{name} fixture failed")
        if left["math"] != right["math"]:
            issues.append(f"{a} / {b} MathHash differs")
        metadata = [json.loads(read(folder / name, "metadata.json") or "{}") for name in (a, b)]
        if metadata[0].get("proton") != metadata[1].get("proton"):
            issues.append(f"{a} / {b} different Proton versions")
        files = [m.get("hashes", {}) for m in metadata]
        for file in sorted(files[0].keys() | files[1].keys()):
            if file not in ("SCCOnline.ini", "Conviction.Sync.ini", "ConvictionNoSteam.ini") and (
                    files[0].get(file) != files[1].get(file)):
                issues.append(f"{a} / {b} different {file}")
    summary = dict(mode="match" if match else "play" if play else "smoke",
                   vanilla=any(job["vanilla"] for job in jobs.values()), peers=results, issues=issues)
    (folder / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    for issue in issues:
        print("!", issue)
    return not issues


async def launch(label, cfg, folder, files, start, ready, controls, statuses, record, compatible):
    path = folder / label
    path.mkdir()
    code = WORKER.read_bytes()
    # The remote never needs a checkout. All paths and binary data travel via stdin.
    command = ["python3", "-u", "-c", f"import sys;exec(sys.stdin.buffer.read({len(code)}))"]
    if cfg.get("ssh"):
        command = ["ssh", "-T", "-oBatchMode=yes", "-oConnectTimeout=8", "--", cfg["ssh"],
                   shlex.join(cfg.get("exec", []) + command)]
    else:
        command[0] = sys.executable
    with (path / "worker.log").open("wb") as err:
        # Only the controller handles Ctrl-C. Workers need time to stop their isolated prefixes on EOF.
        proc = await asyncio.create_subprocess_exec(*command, stdin=asyncio.subprocess.PIPE,
                                                   stdout=asyncio.subprocess.PIPE, stderr=err,
                                                   limit=524288, start_new_session=True)
        try:
            proc.stdin.write(code + json.dumps(dict(cfg, files=files)).encode() + b"\n")
            await proc.stdin.drain()
            while line := await proc.stdout.readline():
                event = json.loads(line)
                if "ready" in event:
                    controls[label] = proc.stdin
                    (path / "metadata.json").write_text(json.dumps(event, indent=2) + "\n")
                    record(label, "cpu", event["cpu"] + " / " + event["gpu"])
                    ready.set()
                    await start.wait()
                    proc.stdin.write(b"go\n")
                    await proc.stdin.drain()
                elif "log" in event:
                    name = event["log"]
                    if name not in LOGS:
                        raise ValueError("Unexpected log name")
                    with (path / name).open("a") as log:
                        log.write(event["data"])
                    for text in event["data"].splitlines():
                        record(label, name, text)
                elif "status" in event:
                    state = event["status"]
                    with (path / "sync.jsonl").open("a") as log:
                        print(json.dumps(state), file=log)
                    record(label, "sync", json.dumps(state))
                    if state.get("CompatReady") == "1":
                        compatible.set()
                    else:
                        compatible.clear()
                elif "toggled" in event:
                    (path / "ready").touch()
                    record(label, "mark", "Clicked Toggle Status")
                elif "exit" in event:
                    statuses[label] = event["exit"]
                    record(label, "exit", str(event["exit"]))
            if await proc.wait() or label not in statuses:
                raise RuntimeError(f"{label} worker failed, see {path}/worker.log")
        finally:
            proc.stdin.close()
            try:
                await asyncio.wait_for(proc.wait(), 7)
            except asyncio.TimeoutError:
                proc.kill()
                await proc.wait()


async def run(args, jobs, folder):
    files = [args.build / "SCCOnline.asi", ROOT / "SCCOnline.ini", ROOT / "SCCOnline.lang"]
    if not args.play:
        files.append(args.build / "game_test.exe")
    payload = {p.name: base64.b64encode(p.read_bytes()).decode() for p in files}
    if args.sync_asi:
        payload["Conviction.Sync.asi"] = base64.b64encode(args.sync_asi.read_bytes()).decode()
    statuses = {}
    begin = time.monotonic()
    start, stop = asyncio.Event(), asyncio.Event()
    ready = {name: asyncio.Event() for name in jobs}
    lobby = {name: asyncio.Event() for name in jobs}
    compatible = {name: asyncio.Event() for name in jobs}
    controls = {}

    def record(label, source, text):
        if source == "SCCOnline.log" and "Online lobby opened" in text and not lobby[label].is_set():
            lobby[label].set()
            if args.lobby and jobs[label]["host"]:
                # Delay the guest's finite discovery window until its own host has a lobby.
                guest = next(n for n, job in jobs.items()
                             if job["port"] == jobs[label]["port"] and not job["host"])
                if not controls[guest].is_closing():
                    controls[guest].write(b"join\n")
        msg = f"{time.monotonic()-begin:8.3f} {label} {source} {text}"
        with (folder / "timeline.log").open("a") as log:
            print(msg, file=log)
        if source in ("cpu", "exit", "mark", "sync") or re.search(
                r"connected via|lobby opened|MathHash=|no settings sync|\[ERROR\]|\[WARN\]", text):
            print(msg, flush=True)

    def keyboard():
        line = sys.stdin.readline()
        if not line or line.strip() == "quit":
            stop.set()
        else:
            record("operator", "mark", line.strip())

    async def control():
        await asyncio.gather(*(event.wait() for event in ready.values()))
        start.set()
        if args.play and sys.stdin.isatty():
            print("Enter notes to mark the timeline. Type quit to stop.")
            asyncio.get_running_loop().add_reader(sys.stdin, keyboard)
        if args.match:
            await asyncio.gather(*(event.wait() for event in lobby.values()))
            await asyncio.sleep(2)
            if not args.allow_unsynced:
                try:
                    async with asyncio.timeout(30):
                        while not all(event.is_set() for event in compatible.values()):
                            await asyncio.gather(*(event.wait() for event in compatible.values()))
                except TimeoutError:
                    record("controller", "mark", "Settings unconfirmed after 30s in lobby. Check sync.jsonl.")
                    stop.set()
                    return
            for stream in controls.values():
                stream.write(b"ready\n")

    tasks = [asyncio.create_task(launch(n, cfg, folder, payload, start, ready[n], controls, statuses, record, compatible[n]))
             for n, cfg in jobs.items()]
    monitor = asyncio.create_task(control())
    quit_task = asyncio.create_task(stop.wait())
    interrupted = False

    def terminate():
        nonlocal interrupted
        interrupted = True
        stop.set()

    loop = asyncio.get_running_loop()
    loop.add_signal_handler(signal.SIGTERM, terminate)
    try:
        async with asyncio.timeout(args.seconds or (3600 if args.play else 70)):
            while tasks:
                watched = [quit_task, *tasks]
                if monitor:
                    watched.append(monitor)
                done, _ = await asyncio.wait(watched, return_when=asyncio.FIRST_COMPLETED)
                for task in done:
                    task.result()
                if monitor in done:
                    done.remove(monitor)
                    monitor = None
                tasks = [t for t in tasks if t not in done]
                if quit_task in done or (args.play and done):
                    break
    except TimeoutError:
        print("Time limit reached")
    finally:
        if args.play and sys.stdin.isatty():
            asyncio.get_running_loop().remove_reader(sys.stdin)
        quit_task.cancel()
        if monitor:
            monitor.cancel()
        if start.is_set() and tasks:
            for stream in controls.values():
                stream.close()
            await asyncio.wait(tasks, timeout=6)
        for task in tasks:
            task.cancel()
        await asyncio.gather(quit_task, *tasks, return_exceptions=True)
        loop.remove_signal_handler(signal.SIGTERM)
        ok = report(folder, jobs, args.play, statuses, args.match, interrupted)
        print("Report", folder / "summary.json")
    return ok


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cases", nargs="+", choices=PAIRS)
    parser.add_argument("--play", action="store_true", help="Run the actual game instead of the fixture")
    parser.add_argument("--lobby", action="store_true", help="Play and navigate to Status on dedicated displays")
    parser.add_argument("--match", action="store_true", help="Also click Ready after every lobby opens")
    sync = parser.add_mutually_exclusive_group()
    sync.add_argument("--sync-asi", type=Path, help="Try a local Conviction.Sync.asi build on both peers")
    sync.add_argument("--stock-sync", action="store_true", help="Use the Sync binary from each base copy")
    parser.add_argument("--allow-unsynced", action="store_true", help="Click Ready even without confirmed settings")
    parser.add_argument("--vanilla", action="store_true", help="Disable all three DesyncFix math options on both peers")
    parser.add_argument("--config", type=Path, default=ROOT / "build/lab.json")
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    parser.add_argument("--port", type=int, default=49103)
    parser.add_argument("--seconds", type=int)
    args = parser.parse_args()
    args.lobby |= args.match
    args.play |= args.lobby
    if args.vanilla and not args.play:
        parser.error("--vanilla requires a real game")
    if args.sync_asi and not args.play:
        parser.error("--sync-asi requires a real game")
    os.umask(0o077)
    config = json.loads(args.config.read_text()) if args.config.exists() else {
        "local": {"root": str(args.build.resolve() / "lab")}}
    if args.play and not args.stock_sync and not args.sync_asi and config.get("sync_asi"):
        args.sync_asi = args.config.parent / config["sync_asi"]
    try:
        jobs = plan(config, args.cases, args.port, args.play, args.lobby, args.vanilla)
    except (ValueError, KeyError) as exc:
        parser.error(f"Check {args.config} and arguments: {exc}")
    folder = args.build / "runs" / datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ")
    folder.mkdir(parents=True)
    print("Collecting in", folder, flush=True)
    try:
        return 0 if asyncio.run(run(args, jobs, folder)) else 1
    except KeyboardInterrupt:
        return 130
    except (RuntimeError, OSError) as exc:
        print(exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
