"""One Linux slot, run locally or streamed over SSH by playtest.py."""
import base64
import contextlib
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import select
import shutil
import signal
import subprocess
import sys
import time


def emit(**event):
    print(json.dumps(event), flush=True)


def hardware():
    cpu = next(line.split(":", 1)[1].strip() for line in Path("/proc/cpuinfo").read_text().splitlines()
               if line.startswith("model name"))
    gpu = "unknown"
    if shutil.which("nvidia-smi"):
        result = subprocess.run(["nvidia-smi", "--query-gpu=name,driver_version", "--format=csv,noheader"],
                                capture_output=True, text=True, timeout=10)
        if not result.returncode:
            gpu = result.stdout.strip()
    return dict(cpu=cpu, gpu=gpu)


def ini(path, section, key, value):
    # Preserve Mod Manager annotations and repeated keys in other sections.
    text = path.read_text()
    pattern = rf"(?ims)(^\[{re.escape(section)}\]\s*$.*?)(?=^\[|\Z)"
    match = re.search(pattern, text)
    if not match:
        raise ValueError(f"Missing [{section}] in {path.name}")
    body, n = re.subn(rf"(?im)^{re.escape(key)}[ \t]*=.*$", f"{key}={value}", match[1])
    if n != 1:
        raise ValueError(f"Expected one [{section}] {key} in {path.name}")
    path.write_text(text[:match.start()] + body + text[match.end():])


def prepare(cfg, slot):
    real = cfg["play"]
    system = slot / "src/system" if real else slot
    scripts = system / "scripts" if real else system
    if real:
        base = slot.parent / "base"
        if not (base / "data").is_dir():
            raise ValueError(f"Missing {base}/data")
        if not (slot / "data").exists():
            (slot / "data").symlink_to(base / "data")
        # All slots share data and the large map bundles. Never link scripts or saves.
        if not system.exists():
            shutil.copytree(base / "src", slot / "src", ignore=shutil.ignore_patterns("UMDS"))
            if (base / "src/system/UMDS").is_dir():
                (system / "UMDS").symlink_to(base / "src/system/UMDS")
        source = base / "src/system/scripts"
        # Forced teardown skips the plugin's normal lobby exit. A previous host's
        # restart-only pins would otherwise override the next A/B test's INIs.
        for name in ("Status.txt", "HostSettings.txt"):
            (scripts / ".sync" / name).unlink(missing_ok=True)
        for name in ("ConvictionDesyncFix.asi", "Conviction.Sync.asi"):
            if not (source / name).is_file():
                raise ValueError(f"Missing {source / name}")
        for file in source.iterdir():
            if file.suffix.lower() in (".asi", ".ini", ".lang"):
                shutil.copyfile(file, scripts / file.name)
        ini(scripts / "Conviction.Sync.ini", "Sync", "Port", cfg["sync"])
        ini(scripts / "Conviction.Sync.ini", "Sync", "Log", 1)
        ini(scripts / "ConvictionDesyncFix.ini", "MAIN", "Log", 1)
        if cfg["vanilla"]:
            for name in ("D3DXMath", "X87Trig", "CrtSse2"):
                ini(scripts / "ConvictionDesyncFix.ini", "MAIN", name, 0)
        if (scripts / "ConvictionNoSteam.ini").exists():
            ini(scripts / "ConvictionNoSteam.ini", "MAIN", "Username", cfg["label"].replace("-", ""))
        if cfg["lobby"]:
            # Keep the game's UI coordinates aligned with the dedicated display.
            ini(scripts / "ConvictionWindowed.ini", "Windowed", "StartMode", 1)
            for prefix in (slot / "compat/pfx", slot / "prefix"):
                video = prefix / "drive_c/ProgramData/Ubisoft/Conviction/ConvictionUserPC.ini"
                if video.is_file():
                    text = video.read_text()
                    for axis, size in (("X", 1280), ("Y", 720)):
                        text = re.sub(rf"(?m)^FullscreenViewport{axis}=\d+", f"FullscreenViewport{axis}={size}", text)
                    video.write_text(text, newline="\r\n")
        exe = system / "conviction_game.exe"
    else:
        exe = system / "game_test.exe"
    for name, data in cfg["files"].items():
        (scripts / name).write_bytes(base64.b64decode(data))
    online = scripts / "SCCOnline.ini"
    for key, value in dict(Log=1, Diagnostics=1, MultipleInstances=1, SyncPort=cfg["sync"]).items():
        ini(online, "Online", key, value)
    for section in ("Noray", "Nohub"):
        ini(online, section, "Enabled", 0)
    ini(online, "Direct", "Port", cfg["port"])
    ini(online, "Direct", "Host", int(cfg["host"]))
    ini(online, "Direct", "Address", cfg["address"])
    logs = scripts / ".log"
    logs.mkdir(exist_ok=True)
    for name in LOGS:
        (logs / name).unlink(missing_ok=True)
    files = [exe, *scripts.glob("*.asi"), *scripts.glob("*.ini")]
    if real:
        files.extend(system.glob("*.dll"))
    hashes = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in files}
    return exe, logs, hashes


LOGS = ("SCCOnline.log", "Conviction.Sync.log", "ConvictionDesyncFix.log",
        "ConvictionSystem.log", "ConvictionWindowed.log", "runtime.log")


def tail(logs, offsets):
    for name in LOGS:
        path = logs / name
        if not path.exists():
            continue
        with path.open("rb") as stream:
            stream.seek(offsets.get(name, 0))
            data = stream.read(65536)
            if data:
                emit(log=name, data=data.decode(errors="replace"))
                offsets[name] = stream.tell()


def sync_status(path):
    try:
        lines = path.read_text(errors="replace").splitlines()
    except (FileNotFoundError, PermissionError):
        return {}
    fields = ("Role", "Match", "Locked", "CompatReady", "Compatibility")
    return {k: v for line in lines for k, sep, v in [line.partition("=")] if sep and k in fields}


@contextlib.contextmanager
def display(cfg):
    if cfg.get("displays"):
        # Dedicated X displays, one per slot.
        yield cfg["displays"][cfg["slot"] - 1]
    elif not cfg["lobby"]:
        yield os.environ.get("DISPLAY", "")
    else:
        # Never send menu input to the operator's desktop.
        read, write = os.pipe()
        command = ["Xephyr", "-noreset", "-nolisten", "tcp", "-screen", "1280x720",
                   "-title", cfg["label"], "-displayfd", str(write)]
        with os.fdopen(read) as pipe, subprocess.Popen(command, pass_fds=(write,), stdin=subprocess.DEVNULL,
                                                       stdout=subprocess.DEVNULL) as screen:
            os.close(write)
            try:
                if not select.select([pipe], [], [], 10)[0]:
                    raise RuntimeError("Xephyr failed to start")
                yield ":" + str(int(pipe.readline()))
            finally:
                screen.terminate()


def open_lobby(env):
    for step in range(2):
        # COOP & MULTIPLAYER, then STATUS in the Direct-only menu.
        subprocess.run(["xdotool", "search", "--onlyvisible", "--name", "^Conviction$",
                        "windowfocus", "key", "--delay", "220", "Down", "Down", "Down", "Return"],
                       env=env, check=True, stdout=subprocess.DEVNULL, timeout=5)
        if step == 0:
            time.sleep(1)


def toggle_ready(env):
    def xdo(*args):
        return subprocess.check_output(["xdotool", *args], env=env, timeout=5, text=True)

    window = xdo("search", "--onlyvisible", "--name", "^Conviction( - .*)?$").strip()
    if not window.isdigit():
        raise RuntimeError("Expected a single SCC lobby window")
    if "1280x720" not in xdo("getwindowgeometry", window):
        raise RuntimeError("Expected a 1280x720 lobby for automatic ready")
    xdo("windowfocus", window, "mousemove", "--window", window, "940", "644",
        "sleep", ".5", "mousedown", "1", "sleep", ".2", "mouseup", "1")


def run(cfg, slot, screen):
    exe, logs, hashes = prepare(cfg, slot)
    env = dict(os.environ, WINEDEBUG="-all", WINEDLLOVERRIDES="dinput8=n,b;mscoree,mshtml=")
    env.update(cfg.get("env", {}))
    env["DISPLAY"] = screen
    prefix = slot / "prefix"
    env["WINEPREFIX"] = str(prefix)
    env["STEAM_COMPAT_DATA_PATH"] = str(slot / "compat")
    (slot / "compat").mkdir(exist_ok=True)
    launcher = [os.path.expanduser(part) for part in cfg.get("launcher", ["wine"])]
    proton = None
    if Path(launcher[0]).name == "proton":
        version = Path(launcher[0]).with_name("version")
        if version.is_file():
            proton = version.read_text().strip()
    command = [*launcher, str(exe)]
    if not cfg["play"]:
        command.append("host" if cfg["host"] else "client")
    emit(ready=True, hashes=hashes, **hardware(), launcher=launcher, proton=proton, display=screen)
    if sys.stdin.buffer.readline() != b"go\n":
        return
    offsets = {}
    navigate = cfg["lobby"]
    host_ready = cfg["host"]
    menu_time = None
    status = {}
    with (logs / "runtime.log").open("wb") as out:
        game = subprocess.Popen(command, cwd=exe.parent, env=env, stdin=subprocess.DEVNULL,
                                stdout=out, stderr=out, start_new_session=True)
        try:
            while game.poll() is None:
                tail(logs, offsets)
                if cfg["play"]:
                    current = sync_status(logs.parent / ".sync/Status.txt")
                    if current and current != status:
                        status = current
                        emit(status=current)
                if navigate and "SCCOnline.log" in offsets:
                    text = (logs / "SCCOnline.log").read_text(errors="replace")
                    if "Multiplayer menu populated" in text and "Peer connected" in text:
                        if menu_time is None:
                            menu_time = time.monotonic() + 2.5
                        if host_ready and time.monotonic() >= menu_time:
                            open_lobby(env)
                            navigate = False
                if select.select([sys.stdin], [], [], .2)[0]:
                    # EOF also stops our copy if the controller disconnects.
                    command_line = sys.stdin.buffer.readline()
                    if command_line == b"join\n":
                        host_ready = True
                    elif command_line == b"ready\n" and cfg["lobby"]:
                        toggle_ready(env)
                        emit(toggled=True)
                    else:
                        break
        finally:
            if game.poll() is None:
                # Proton's Wine child may be in another process group.
                server = Path(launcher[0]).parent / "files/bin/wineserver"
                if server.is_file() and (slot / "compat/pfx").is_dir():
                    subprocess.run([server, "-k"], env=dict(env, WINEPREFIX=str(slot / "compat/pfx")),
                                   timeout=4, stdout=out, stderr=out)
                if game.poll() is None:
                    os.killpg(game.pid, signal.SIGTERM)
                try:
                    game.wait(4)
                except subprocess.TimeoutExpired:
                    os.killpg(game.pid, signal.SIGKILL)
                    game.wait()
            tail(logs, offsets)
    emit(exit=game.returncode)


def main():
    os.umask(0o077)
    cfg = json.loads(sys.stdin.buffer.readline())
    slot = Path(cfg["root"]).expanduser().resolve() / (("play" if cfg["play"] else "probe") + str(cfg["slot"]))
    slot.mkdir(parents=True, exist_ok=True)
    with (slot / ".lock").open("w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        with display(cfg) as screen:
            run(cfg, slot, screen)


if __name__ == "__main__":
    main()
