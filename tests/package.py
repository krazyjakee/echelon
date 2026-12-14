"""Package and verify SCCOnline.asi, SCCOnline.zip, and mods.json against SCC Mod Manager rules."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import zipfile


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def check_package(build, repo):
    root = Path(__file__).resolve().parents[1]
    asi = build / "SCCOnline.asi"
    require(asi.is_file(), f"Missing {asi}")

    stage = build / "stage"
    release = build / "release"
    if stage.exists():
        shutil.rmtree(stage)
    if release.exists():
        shutil.rmtree(release)
    stage.mkdir(parents=True)
    release.mkdir(parents=True)

    shutil.copy2(asi, stage / "SCCOnline.asi")
    shutil.copy2(root / "SCCOnline.ini", stage / "SCCOnline.ini")
    shutil.copy2(root / "SCCOnline.lang", stage / "SCCOnline.lang")

    archive = release / "SCCOnline.zip"
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for name in ("SCCOnline.asi", "SCCOnline.ini", "SCCOnline.lang"):
            zf.write(stage / name, arcname=name)

    manifest = release / "mods.json"
    subprocess.run([sys.executable, "-I", str(root / "tools" / "manifest.py"),
                    str(stage), str(manifest), repo], check=True)

    # Verify mods.json schema
    data = json.loads(manifest.read_text(encoding="utf-8"))
    require(isinstance(data, list) and len(data) == 1, f"Unexpected mods.json: {data}")
    entry = data[0]
    require(entry["stem"] == "SCCOnline", f"Unexpected stem: {entry}")
    require(entry["title"] == "ONLINE CO-OP", f"Unexpected title: {entry}")
    require(entry["server"] is False, f"Expected local (server=false) mod: {entry}")
    require(entry["experimental"] is True, f"Expected experimental=true: {entry}")
    require(entry["repo"] == repo, f"Unexpected repo: {entry}")
    require("tr" in entry and len(entry["tr"]) == 11, f"Expected 11 translations, got {len(entry.get('tr', {}))}")

    # Verify ZIP contents at root
    with zipfile.ZipFile(archive) as zf:
        names = [item.filename for item in zf.infolist() if not item.is_dir()]
        require(set(names) == {"SCCOnline.asi", "SCCOnline.ini", "SCCOnline.lang"},
                f"Unexpected zip entries: {names}")

    # Verify PE32 x86 DLL, exports, and system-only imports
    info = subprocess.check_output(["i686-w64-mingw32-objdump", "-p", asi],
                                   env=dict(os.environ, LC_ALL="C"), text=True)
    require("file format pei-i386" in info and re.search(r"(?m)^\s*DLL$", info), "Expected an x86 DLL")
    exports = set(re.findall(r"(?m)^\s*\[\s*\d+\]\s+(\w+)$", info))
    require({"InitializeASI", "ConvictionReload"} <= exports, f"Missing required exports: {exports}")
    imports = set(re.findall(r"dll name: (\S+)", info.lower()))
    allowed = {"bcrypt.dll", "kernel32.dll", "msvcrt.dll", "user32.dll", "ws2_32.dll"}
    require(imports and imports <= allowed, f"Unexpected DLL dependencies: {imports - allowed}")
    print("PASS SCCOnline.asi PE32 exports/imports, SCCOnline.zip, and mods.json")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--repo", default="krazyjakee/scc-online")
    args = parser.parse_args()
    check_package(args.build, args.repo)
