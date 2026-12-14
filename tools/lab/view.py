"""Open a dedicated remote X display via SSH, without publishing a VNC port."""
import argparse
import json
import os
from pathlib import Path
import shlex
import socket
import subprocess
import tempfile


# SSH provides two pipes. x11vnc -inetd expects a duplex socket on fd 0.
BRIDGE = """
import os, select, socket, subprocess, sys
local, server = socket.socketpair()
with subprocess.Popen(['x11vnc', '-inetd', '-noxdamage', '-quiet', '-nopw', '-display', sys.argv[1]],
                      stdin=server, stdout=server) as vnc:
    server.close()
    try:
        while True:
            for source in select.select([0, local.fileno()], [], [])[0]:
                data = os.read(source, 65536)
                if not data:
                    sys.exit()
                if source == 0:
                    local.sendall(data)
                else:
                    sys.stdout.buffer.write(data)
                    sys.stdout.buffer.flush()
    finally:
        local.close()
        vnc.terminate()
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("slot", type=int, choices=[1, 2])
    parser.add_argument("--config", type=Path, default=Path(__file__).resolve().parents[2] / "build/lab.json")
    args = parser.parse_args()
    node = json.loads(args.config.read_text())["remote"]
    display = node["displays"][args.slot - 1]
    command = node.get("exec", []) + ["python3", "-c", BRIDGE, display]
    viewer = args.config.parent / "lab/viewer/usr"
    env = os.environ.copy()
    binary = "xtigervncviewer"
    if (viewer / "bin" / binary).is_file():
        binary = str(viewer / "bin" / binary)
        env["LD_LIBRARY_PATH"] = str(viewer / "lib/x86_64-linux-gnu")
    with tempfile.TemporaryDirectory() as folder, socket.socket(socket.AF_UNIX) as sock:
        path = str(Path(folder) / "scc.sock")
        sock.bind(path)
        sock.listen()
        sock.settimeout(12)
        with subprocess.Popen([binary, path], env=env) as client:
            try:
                with sock.accept()[0] as conn:
                    subprocess.run(["ssh", "-T", "-oBatchMode=yes", "--", node["ssh"], shlex.join(command)],
                                   stdin=conn, stdout=conn, check=True)
            finally:
                if client.poll() is None:
                    client.terminate()


if __name__ == "__main__":
    main()
