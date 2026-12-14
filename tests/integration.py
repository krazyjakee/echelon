"""Run the PE32 test executable in isolated directories, optionally with upstream Noray."""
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
parser.add_argument("--video", action="store_true")
parser.add_argument("--hosted", action="store_true",
                    help="Run a two-client check against the shipped Netfox services in a temporary game ID")
args = parser.parse_args()
if args.hosted and (args.noray or args.nohub or args.keys or args.video):
    parser.error("--hosted runs separately from local integration tests")
if args.nohub and not args.noray:
    parser.error("--nohub requires --noray")


def log(directory):
    path = directory / "echelon.log"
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
def game(mode, config=""):
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        for file in ["game_test.exe", "systemdetection.dll"]:
            shutil.copy2(args.build / file, directory)
        (directory / "echelon.ini").write_text(config)
        launcher = [str(args.proton.resolve()), "run"] if args.proton else ["wine"]
        with process([*launcher, str(directory / "game_test.exe"), mode], cwd=directory) as proc:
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
    # Substitute an unreachable punch endpoint in the two control replies.
    # Relay assignments and all UDP traffic still use the upstream server.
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
    host_config = "[Network]\nHotkeys=0\n" + config if menu else config + "AutoHost=1"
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
    config = ("[Network]\nHotkeys=0\n[Noray]\nHost=127.0.0.1\nPort=28890\nRegistrarPort=28809\n"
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
            assert query("session/set-game? echelon-c455-ech1") == b". ok"
            # Other protocol versions and locked games must never be joined.
            assert query("lobby/create? noray://wrong protocol=ech2").startswith(b". ")
            locked = query("lobby/create? noray://locked protocol=ech1").split()[1]
            assert query("lobby/lock? " + locked.decode()) == b". ok"
            assert query("lobby/create? noray://mismatch protocol=ech1 settings=2-1-1").startswith(b". ")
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
            assert query("lobby/list? protocol").endswith(b" protocol=ech2")
            assert stream.readline().strip().endswith(b" locked protocol=ech1")
            assert stream.readline().strip().endswith(b" protocol=ech1")
            assert stream.readline().strip() == b"|"
    with game("menu-public-failed", config):
        pass
    print("PASS nohub public host, quick match, filtering, cleanup and offline server")


def hosted_test():
    # Keep the listing out of normal searches. The server drops it on disconnect.
    ini = Path(__file__).resolve().parents[1] / "dist" / "echelon.ini"
    game_id = "echelon-test-" + secrets.token_hex(6)
    config, count = re.subn(r"(?m)^Game=.*$", f"Game={game_id}", ini.read_text())
    if count != 1:
        raise RuntimeError("Expected exactly one nohub game ID in the shipped INI")
    with game("menu-public-host", config) as host:
        wait_log(host, "Public game listed on nohub")
        with game("menu-public-client", config) as client:
            wait_log(client, "Found a public game via nohub")
            route = wait_log(client, r"Peer connected via Noray (punch|relay)").group(1)
            wait_log(host, "Peer connected via Noray " + route)
    print("PASS hosted nohub listing, lookup and two-client exchange via Noray", route)


def run():
    with game("local") as local:
        wait_log(local, "Hooked d3dx10_41.dll!D3DXCpuOptimizations")
    print("PASS loader, LAN configuration, D3DX import and affinity")
    with game("instances"):
        pass
    print("PASS second game copy, separate log and shared UDP ports")
    with game("defaults"):
        pass
    print("PASS launch resolution, video presets, profile inheritance and reset")
    with game("orbit") as orbit:
        wait_log(orbit, "Imported 1 Ubisoft Connect save")
        assert "tester" not in log(orbit)
    print("PASS local save import, list, read, write and remove")
    for mode, settings in [("menu-local", "[Noray]\nEnabled=0"), ("menu-off", "[Network]\nNativeMenu=0"),
                           ("menu-compact", "[Nohub]\nOriginalUI=0"),
                           ("menu-intros", "[General]\nSkipIntros=0"),
                           ("menu-nohub-off", "[Nohub]\nEnabled=0")]:
        with game(mode, settings):
            pass
    print("PASS startup movies, one-shot title advance, native menu, LAN, disconnect and opt-outs")
    if args.video:
        with game("video", "[Window]\nBorderless=1\nWidth=1080\nHeight=460\nMonitor=1"):
            pass
        print("PASS borderless D3D9 CreateDevice and Reset")
    with game("host", "[Network]\nHost=1\nDirectPort=29301") as host:
        wait_log(host, "Direct IP host waiting")
        with game("client", "[Network]\nDirectIP=127.0.0.1:29301"):
            pass
    print("PASS Direct IP discovery and gameplay")
    if args.keys:
        config = "[Network]\nHotkeys=0\nDirectPort=29303"
        with game("menu-empty", config):
            pass
        print("PASS missing invite and address instructions")
        with game("menu-ip-host", config) as host:
            wait_log(host, "Direct IP host waiting")
            with game("menu-ip-client", config):
                pass
        print("PASS Direct IP through native menu fixture")
    if args.noray:
        env = dict(os.environ, NORAY_SOCKET_HOST="127.0.0.1", NORAY_HTTP_HOST="127.0.0.1",
                   NORAY_SOCKET_PORT="28890", NORAY_HTTP_PORT="28892", NORAY_UDP_REGISTRAR_PORT="28809",
                   NORAY_UDP_RELAY_PORTS="29000-29009")
        with process(["bun", "bin/noray.ts"], cwd=args.noray, env=env, stdout=subprocess.DEVNULL) as server:
            for _ in range(100):
                with socket.socket() as probe:
                    if probe.connect_ex(("127.0.0.1", 28890)) == 0:
                        break
                time.sleep(.05)
            if server.poll() is not None:
                raise RuntimeError("Noray failed to start")
            if args.keys:
                with game("keys", "[Network]\nDirectPort=29302\n[Noray]\nHost=127.0.0.1\nPort=28890\nRegistrarPort=28809\n"):
                    pass
                print("PASS host, disconnect, clipboard and join hotkeys")
                noray_test(False, menu=True)
            if args.nohub:
                nohub_test()
            noray_test(False)
            with socket.create_server(("127.0.0.1", 28891)) as listener:
                threading.Thread(target=block_punch, args=(listener,), daemon=True).start()
                noray_test(True)


if __name__ == "__main__":
    # Never target an existing Wine prefix or the player's Steam compatdata.
    with tempfile.TemporaryDirectory(prefix="echelon-test-") as root:
        os.environ["ECHELON_TEST_PREFIX"] = "1"
        if args.proton:
            os.environ.pop("WINEPREFIX", None)
            os.environ["STEAM_COMPAT_DATA_PATH"] = root
        else:
            os.environ["WINEPREFIX"] = str(Path(root) / "prefix")
        try:
            if args.hosted:
                hosted_test()
            else:
                run()
        finally:
            # Wait for the runtime to finish writing its registry before cleanup.
            server = "wineserver"
            if args.proton:
                server = args.proton.resolve().parent / "files/bin/wineserver"
                os.environ["WINEPREFIX"] = str(Path(root) / "pfx")
            if Path(os.environ["WINEPREFIX"]).is_dir():
                subprocess.run([server, "-w"], timeout=45, check=True)
