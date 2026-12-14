"""Run the PE32 SCCOnline test executables in isolated directories, optionally with upstream Noray/nohub."""
import argparse
import contextlib
import os
from pathlib import Path
import re
import secrets
import shutil
import socket
import subprocess
import tempfile
import threading
import time

parser = argparse.ArgumentParser()
parser.add_argument("build", type=Path)
parser.add_argument("--noray", type=Path, help="Noray checkout with Bun dependencies installed")
parser.add_argument("--nohub", type=Path, help="nohub server directory containing index.ts (requires --noray)")
parser.add_argument("--proton", type=Path, help="Path to Proton launcher")
parser.add_argument("--keys", action="store_true", help="Simulate input only inside an isolated Xvfb display")
parser.add_argument("--hosted", action="store_true",
                    help="Run a two-client check against the shipped Netfox services in a temporary pool")
args = parser.parse_args()
if args.hosted and (args.noray or args.nohub or args.keys):
    parser.error("--hosted runs separately from local integration tests")
if args.nohub and not args.noray:
    parser.error("--nohub requires --noray")


def log(directory):
    path = directory / ".log" / "SCCOnline.log"
    return path.read_text(errors="replace") if path.exists() else ""


@contextlib.contextmanager
def process(command, **kwargs):
    proc = subprocess.Popen(command, **kwargs)
    try:
        yield proc
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


@contextlib.contextmanager
def game(mode, config="", extra_env=None):
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        for file in ["game_test.exe", "SCCOnline.asi"]:
            shutil.copy2(args.build / file, directory)
        (directory / "SCCOnline.ini").write_text(config)
        launcher = [str(args.proton.resolve()), "run"] if args.proton else ["wine"]
        env = dict(os.environ, **(extra_env or {}))
        with process([*launcher, str(directory / "game_test.exe"), mode], cwd=directory, env=env) as proc:
            try:
                yield directory
                if proc.wait(timeout=35):
                    raise RuntimeError(f"{mode} failed")
            except BaseException:
                print(log(directory))
                raise


def wait_log(directory, pattern):
    for _ in range(300):
        match = re.search(pattern, log(directory))
        if match:
            return match
        time.sleep(.05)
    raise RuntimeError(f"Missing {pattern}")


def block_punch(listener):
    def forward(client):
        with client, socket.create_connection(("127.0.0.1", 28890)) as server:
            def requests():
                while data := client.recv(2048):
                    server.sendall(data)
                server.shutdown(socket.SHUT_WR)
            threading.Thread(target=requests, daemon=True).start()
            for line in server.makefile("rb"):
                if line.startswith(b"connect "):
                    line = b"connect 127.0.0.1:28999\n"
                client.sendall(line)
    for _ in range(2):
        threading.Thread(target=forward, args=(listener.accept()[0],), daemon=True).start()


def noray_test(fallback, menu=False):
    config = f"[Noray]\nHost=127.0.0.1\nPort={28891 if fallback else 28890}\nRegistrarPort=28809\n"
    host_config = "[Online]\nHotkeys=0\n" + config if menu else config + "AutoHost=1\n"
    with game("menu-host" if menu else "host", host_config) as host:
        wait_log(host, r"Noray host code \(copied\)")
        with game("menu-client" if menu else "noray-client", host_config if menu else config) as client:
            route = "relay" if fallback else "punch"
            wait_log(client, "Peer connected via Noray " + route)
            wait_log(host, "Peer connected via Noray " + route)
            if fallback:
                wait_log(client, "UDP punch timed out")
    print("PASS Noray", route, "through native menu fixture" if menu else "through INI")


def nohub_test():
    env = dict(os.environ, NOHUB_TCP_HOST="127.0.0.1", NOHUB_TCP_PORT="29881",
               NOHUB_METRICS_ENABLED="false", NOHUB_LOG_LEVEL="silent")
    config = ("[Online]\nHotkeys=0\n[Noray]\nHost=127.0.0.1\nPort=28890\nRegistrarPort=28809\n"
              "[Nohub]\nHost=127.0.0.1\nPort=29881\n")
    with process(["bun", "index.ts"], cwd=args.nohub, env=env) as hub:
        for _ in range(100):
            with socket.socket() as probe:
                if probe.connect_ex(("127.0.0.1", 29881)) == 0:
                    break
            time.sleep(.05)
        if hub.poll() is not None:
            raise RuntimeError("nohub failed to start")
        with socket.create_connection(("127.0.0.1", 29881), 3) as sock, sock.makefile("rb") as stream:
            def query(command):
                sock.sendall((command + "\n").encode())
                return stream.readline().strip()
            assert query("session/set-game? scc-online-custom-ech2") == b". ok"
            assert query("lobby/create? noray://wrong protocol=ech1").startswith(b". ")
            locked = query("lobby/create? noray://locked protocol=ech2").split()[1]
            assert query("lobby/lock? " + locked.decode()) == b". ok"
            assert query("lobby/create? noray://mismatch protocol=ech2 settings=2-1-1").startswith(b". ")
            with game("menu-private", config) as private:
                wait_log(private, "Noray host code")
                assert "Public game listed" not in log(private)
            with game("menu-public-empty", config):
                pass
            with game("menu-public-cancel", config):
                pass
            with game("menu-public-host", config) as host:
                wait_log(host, "Public game listed on nohub")
                assert "Noray host code" not in log(host)
                with game("menu-public-client", config) as client:
                    wait_log(client, "Found a public game via nohub")
                    wait_log(host, "Peer connected via Noray punch")
                    wait_log(client, "Peer connected via Noray punch")
            assert query("lobby/list? protocol").endswith(b" protocol=ech1")
            assert stream.readline().strip().endswith(b" locked protocol=ech2")
            assert stream.readline().strip().endswith(b" protocol=ech2")
            assert stream.readline().strip() == b"|"
    with game("menu-public-failed", config):
        pass
    print("PASS nohub public host, quick match, filtering, cleanup and offline server")


def hosted_test():
    ini = Path(__file__).resolve().parents[1] / "SCCOnline.ini"
    game_id = "scc-online-test-" + secrets.token_hex(6)
    config, count = re.subn(r"(?m)^Game=.*$", f"Game={game_id}", ini.read_text())
    if count != 1:
        raise RuntimeError("Expected exactly one nohub Game= line in SCCOnline.ini")
    with game("menu-public-host", config) as host:
        wait_log(host, "Public game listed on nohub")
        with game("menu-public-client", config) as client:
            wait_log(client, "Found a public game via nohub")
            route = wait_log(client, r"Peer connected via Noray (punch|relay)").group(1)
            wait_log(host, "Peer connected via Noray " + route)
    print("PASS hosted nohub listing, lookup and two-client exchange via Noray", route)


def run():
    # 1. Self-contained online_test.exe (the same test run by Windows CI tests\run.bat)
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        for file in ["online_test.exe", "SCCOnline.asi"]:
            shutil.copy2(args.build / file, d)
        launcher = [str(args.proton.resolve()), "run"] if args.proton else ["wine"]
        res = subprocess.run([*launcher, str(d / "online_test.exe")], cwd=d)
        if res.returncode:
            raise RuntimeError("online_test.exe failed")

    # 2. Master switch disabled check
    with game("disabled", "[Online]\nEnabled=0\n"):
        pass
    print("PASS master switch [Online] Enabled=0")

    # 3. Local config server, LAN session normalization, and live ConvictionReload
    with game("local") as local:
        wait_log(local, "Winsock transport hooks installed")
    print("PASS loader, LAN configuration, session normalization and ConvictionReload")

    # 4. Multi-instance toggle
    with game("instances", "[Online]\nMultipleInstances=1\n"):
        pass
    print("PASS second game copy, separate log and shared UDP ports")

    # 5. Native Flash menu modes including Split Screen coexistence
    with game("menu-full", "[Online]\nHotkeys=0\n"):
        pass
    with game("menu-compact", "[Online]\nHotkeys=0\n[Nohub]\nOriginalUI=0\n"):
        pass
    with game("menu-nohub-off", "[Online]\nHotkeys=0\n[Nohub]\nEnabled=0\n"):
        pass
    with game("menu-local", "[Online]\nHotkeys=0\n[Noray]\nEnabled=0\n"):
        pass
    with game("menu-off", "[Online]\nNativeMenu=0\n"):
        pass
    with game("menu-splitscreen", "[Online]\nHotkeys=0\n", {"SCCONLINE_TEST_SPLITSCREEN": "1"}):
        pass
    with game("menu-empty", "[Online]\nHotkeys=0\n"):
        pass
    print("PASS native Multiplayer menu, compact/local/disabled modes and Split Screen coexistence")

    # 6. Two-process Direct IP with pre-bound Conviction.Sync sockets (9113 & 9114)
    with game("sync-prebound-host", "[Online]\nDiagnostics=1\nSyncPort=9113\n[Direct]\nHost=1\nPort=29301\n") as host:
        wait_log(host, "Direct IP host waiting on UDP 29301")
        with game("sync-prebound-client", "[Online]\nSyncPort=9114\n[Direct]\nAddress=127.0.0.1:29301\n") as client:
            wait_log(client, "Peer connected via Direct IP")
            wait_log(host, "Peer connected via Direct IP")
    print("PASS Direct IP 3-channel exchange (LAN + Game + pre-bound Conviction.Sync)")

    # 7. Menu-driven Direct IP with Hotkeys=0
    with game("menu-ip-host", "[Online]\nHotkeys=0\n[Direct]\nPort=29303\n") as host:
        wait_log(host, "Direct IP host waiting on UDP 29303")
        with game("menu-ip-client", "[Online]\nHotkeys=0\n[Direct]\nPort=29303\n") as client:
            wait_log(client, "Peer connected via Direct IP")
            wait_log(host, "Peer connected via Direct IP")
    print("PASS menu-driven Direct IP with hotkeys disabled")

    if args.keys:
        extra = {"SCCONLINE_TEST_NORAY": "1"} if args.noray else None
        with game("keys", "[Direct]\nPort=29302\n[Noray]\nHost=127.0.0.1\nPort=28890\nRegistrarPort=28809\n", extra):
            pass
        print("PASS hotkeys F7-F10" + (" and clipboard invite code" if args.noray else " (Direct IP)"))

    if args.noray:
        env = dict(os.environ, NORAY_HOST="127.0.0.1", NORAY_PORT="28890", NORAY_REGISTRAR_PORT="28809",
                   NORAY_RELAY_PORTS="29000-29009", NORAY_METRICS_PORT="28892", NORAY_LOG_LEVEL="error")
        with process(["bun", "run", "src/index.ts"], cwd=args.noray, env=env) as server:
            for _ in range(100):
                with socket.socket() as probe:
                    if probe.connect_ex(("127.0.0.1", 28890)) == 0:
                        break
                time.sleep(.05)
            if server.poll() is not None:
                raise RuntimeError("Noray failed to start")
            noray_test(False)
            noray_test(False, menu=True)
            with socket.create_server(("127.0.0.1", 28891)) as proxy:
                threading.Thread(target=block_punch, args=(proxy,), daemon=True).start()
                noray_test(True)
            if args.nohub:
                nohub_test()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as runtime:
        os.environ["WINEPREFIX"] = str(Path(runtime) / "wine")
        os.environ["STEAM_COMPAT_DATA_PATH"] = str(Path(runtime) / "proton")
        os.environ.setdefault("WINEDEBUG", "-all")
        if args.hosted:
            hosted_test()
        else:
            run()
