"""Check the release ZIP against the source tree and the game's DLL contract."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import zipfile


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def check_package(build):
    root = Path(__file__).resolve().parents[1]
    archive = build / "Echelon-win32.zip"
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    checksum = archive.with_suffix(".zip.sha256").read_text().split()
    require(checksum == [digest, archive.name], "Missing or incorrect ZIP checksum")

    dll = build / "systemdetection.dll"
    files = {name: root / name for name in (
        "LICENSE", "README.md", "CHANGELOG.md", "CONTRIBUTING.md", "SECURITY.md",
        "docs/guide.md", "docs/development.md",
    )}
    files.update({
        "licenses/MinHook.txt": root / "third_party/minhook/LICENSE.txt",
        "src/system/systemdetection.dll": dll,
        "src/system/echelon.ini": root / "dist/echelon.ini",
        "src/system/dxvk.conf": root / "dist/dxvk.conf",
    })
    with zipfile.ZipFile(archive) as package:
        names = [item.filename for item in package.infolist() if not item.is_dir()]
        require(len(names) == len(set(names)), "Duplicate archive entry")
        require(set(names) == set(files), f"Unexpected or missing files: {set(names) ^ set(files)}")
        for name, source in files.items():
            require(package.read(name) == source.read_bytes(), f"Stale or modified file: {name}")

    info = subprocess.check_output(["i686-w64-mingw32-objdump", "-p", dll],
                                   env=dict(os.environ, LC_ALL="C"), text=True)
    require("file format pei-i386" in info and re.search(r"(?m)^\s*DLL$", info), "Expected an x86 DLL")
    require(re.search(r"Export Address Table\s+00000002\b", info), "Expected exactly two exports")
    require("Export Address Table -- Ordinal Base 1" in info, "Incorrect export ordinal base")
    exports = re.findall(r"(?m)^\s*\[\s*(\d+)\]\s+(\w+)$", info)
    require(exports == [("0", "GetHardwareInstance"), ("1", "GetScoreInstance")],
            f"Unexpected exports: {exports}")
    imports = set(re.findall(r"dll name: (\S+)", info.lower()))
    allowed = {"advapi32.dll", "bcrypt.dll", "d3d9.dll", "dxgi.dll", "kernel32.dll",
               "msvcrt.dll", "shell32.dll", "user32.dll", "ws2_32.dll"}
    require(imports and imports <= allowed, f"Unexpected DLL dependencies: {imports - allowed}")
    print("PASS release checksum, contents, x86 DLL, exports and system imports")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    check_package(parser.parse_args().build)
