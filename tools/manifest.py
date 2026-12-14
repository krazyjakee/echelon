"""Writes mods.json: the list of mods in a release, as SCC Mod Manager reads it.

    python -I tools/manifest.py <folder> <mods.json> <owner/repo>

Every <stem>.ini in <folder> that has a ;@mod line and a <stem>.asi beside it becomes one entry:

    {"stem": "SCCHello", "title": "HELLO WORLD", "tip": "...", "server": false,
     "experimental": false, "hash": "<BLAKE3 of SCCHello.asi>", "repo": "owner/repo",
     "tr": {"fr": ["TITLE", "Tip."], ...}}

title, tip and the server / experimental flags come from the INI's ;@mod line. "tr" lists a
language only when <stem>.lang translates both the title and the tip.

"hash" needs the blake3 package (python -m pip install blake3). Without it the hash is left out
with a warning, except when the CI environment variable is set (GitHub Actions): then it is an
error, so a release never goes out without it.
"""

import json
import os
import re
import sys
from pathlib import Path

LANGS = ("fr", "it", "de", "es", "nb", "nl", "sv", "da", "ru", "uk", "zh")
MAX_MODS = 20  # SCC Mod Manager reads at most this many mods per repository
MAX_BYTES = 1 << 20  # ...and refuses a bigger mods.json
# A stem becomes a file name in the game's scripts folder: keep it plain.
STEM_RE = re.compile(r"[A-Za-z0-9_][A-Za-z0-9._-]{0,63}")
# Names Windows reserves for devices, also with an extension (NUL.txt).
RESERVED = {"CON", "PRN", "AUX", "NUL"} | {f"{d}{n}" for d in ("COM", "LPT") for n in range(10)}
NAME_CHARS = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")


class Problem(Exception):
    pass


def words(text, where):
    """Splits `flag name=bare name="quoted \\"text\\""` into [(name, value or None)]."""
    out = []
    i, n = 0, len(text)
    while True:
        while i < n and text[i].isspace():
            i += 1
        if i == n:
            return out
        start = i
        while i < n and text[i] in NAME_CHARS:
            i += 1
        name = text[start:i]
        if not name:
            raise Problem(f"{where}: can't read the line at {text[i]!r}")
        if i == n or text[i] != "=":
            out.append((name, None))
            continue
        i += 1
        if i < n and text[i] == '"':
            i += 1
            value = []
            while True:
                if i == n:
                    raise Problem(f"{where}: the quoted value of {name} never ends")
                c = text[i]
                i += 1
                if c == '"':
                    break
                if c == "\\":
                    if i == n or text[i] not in '"\\':
                        raise Problem(f"{where}: {name}: a backslash in quotes must escape a quote or a backslash")
                    c = text[i]
                    i += 1
                value.append(c)
            out.append((name, "".join(value)))
        else:
            start = i
            while i < n and not text[i].isspace():
                i += 1
            out.append((name, text[start:i]))


def read_ini(path):
    """The ;@mod words of an INI, {name: value or None}; None without a ;@mod line.
    INIs are Latin-1 (a UTF-8 BOM is skipped)."""
    raw = path.read_bytes()
    if raw.startswith(b"\xef\xbb\xbf"):
        raw = raw[3:]
    found = None
    for number, line in enumerate(raw.decode("latin-1").splitlines(), 1):
        line = line.strip()
        if not line.startswith(";@mod"):
            continue
        rest = line[len(";@mod"):]
        if rest and not rest[0].isspace():
            continue  # ;@modern... is not a ;@mod line
        found = found if found is not None else {}
        for name, value in words(rest, f"{path.name} line {number}"):
            if name in found:
                raise Problem(f"{path.name} line {number}: duplicate ;@mod word '{name}'")
            found[name] = value
    return found


def read_lang(path):
    """{english: {code: text}} from a .lang file (UTF-8); empty if there is none."""
    if not path.exists():
        return {}
    groups, current = {}, None
    text = path.read_bytes().decode("utf-8-sig")
    for number, line in enumerate(text.splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        code, sep, value = line.partition("=")
        if not sep:
            raise Problem(f"{path.name} line {number}: expected <language>=<text>")
        code = code.strip().lower()
        if code == "en":
            current = groups.setdefault(value, {})
        elif code in LANGS:
            if current is None:
                raise Problem(f"{path.name} line {number}: a translation before the first en= line")
            current[code] = value
        else:
            raise Problem(f"{path.name} line {number}: '{code}' is not one of the manager's languages")
    return groups


def valid_stem(stem):
    return bool(STEM_RE.fullmatch(stem)) and not stem.endswith(".") and stem.split(".")[0].upper() not in RESERVED


def blake3_hex(data):
    try:
        import blake3
    except ImportError:
        return None
    return blake3.blake3(data).hexdigest()


def entry(ini, repo):
    stem = ini.stem
    if not valid_stem(stem):
        raise Problem(f"{ini.name}: '{stem}' is not a valid stem (letters, digits, . - _; up to 64)")
    meta = read_ini(ini)
    for flag in ("server", "experimental"):
        if meta.get(flag) is not None:
            raise Problem(f"{ini.name}: write ;@mod ... {flag} as a bare word, without a value")
    title, tip = (meta.get("title") or "").strip(), (meta.get("tip") or "").strip()
    if not title or not tip:
        raise Problem(f'{ini.name}: needs ;@mod title="..." tip="..."')

    lang = read_lang(ini.with_suffix(".lang"))
    tr = {}
    for code in LANGS:
        t, p = lang.get(title, {}).get(code), lang.get(tip, {}).get(code)
        if t and p:
            tr[code] = [t, p]
    missing = [code for code in LANGS if code not in tr]
    if missing:
        print(f"warning: {stem}: title or tip not translated to {', '.join(missing)}", file=sys.stderr)

    item = {
        "stem": stem,
        "title": title,
        "tip": tip,
        "server": "server" in meta,
        "experimental": "experimental" in meta,
    }
    digest = blake3_hex(ini.with_suffix(".asi").read_bytes())
    if digest:
        item["hash"] = digest
    elif os.environ.get("CI"):
        raise Problem("the blake3 package is missing (python -m pip install blake3)")
    else:
        print(f"warning: {stem}: no hash (python -m pip install blake3 to add it)", file=sys.stderr)
    item["repo"] = repo
    item["tr"] = tr
    return item


def main(argv):
    if len(argv) != 4:
        print("usage: " + __doc__.strip().splitlines()[2].strip(), file=sys.stderr)
        return 2
    folder, out, repo = Path(argv[1]), Path(argv[2]), argv[3].strip()
    if repo.count("/") != 1 or not all(repo.split("/")):
        raise Problem(f"repo must be owner/name, not '{repo}'")

    mods = []
    for ini in sorted(folder.glob("*.ini"), key=lambda p: p.stem.lower()):
        if ini.with_suffix(".asi").is_file() and read_ini(ini) is not None:
            mods.append(entry(ini, repo))
    if not mods:
        raise Problem(f"{folder}: no <stem>.ini with a ;@mod line and a <stem>.asi beside it")
    if len(mods) > MAX_MODS:
        raise Problem(f"{len(mods)} mods; SCC Mod Manager reads at most {MAX_MODS} per repository")

    data = (json.dumps(mods, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
    if len(data) > MAX_BYTES:
        raise Problem(f"mods.json would be {len(data)} bytes; the limit is {MAX_BYTES}")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    names = ", ".join(m["stem"] for m in mods)
    print(f"{out.name}: {len(mods)} mod(s): {names}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv))
    except (Problem, OSError, UnicodeDecodeError) as e:
        print(f"error: {e}", file=sys.stderr)
        sys.exit(1)
