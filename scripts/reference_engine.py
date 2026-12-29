#!/usr/bin/env python3
"""The reference Stockfish: version and path of opti_chess/resources/tests/stockfish.txt.

  python scripts/reference_engine.py    checks the engine, and that it is the latest stable release

The other scripts call resolve(): results of two versions are never mixed, so another version is refused.
"""
import json
import os
import re
import subprocess
import sys
import urllib.request

FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "opti_chess", "resources", "tests", "stockfish.txt")
LATEST = "https://api.github.com/repos/official-stockfish/Stockfish/releases/latest"  # leaves pre-releases aside


def reference():
    """(version, path)"""
    with open(FILE, encoding="utf-8") as f:
        values = dict(re.findall(r"^(\w+)\s*=\s*(.+?)\s*$", f.read(), re.M))
    return values["version"], values["path"]


def version_of(path):
    """What the engine says: "19" for "id name Stockfish 19"."""
    run = subprocess.run([path], input="uci\nquit\n", capture_output=True, text=True, timeout=60)
    name = re.search(r"^id name Stockfish (\S+)", run.stdout, re.M)
    return name.group(1) if name else "unknown"


def resolve(path=None):
    """Path of the reference, or `path` (another machine) when it is the same version."""
    version, default = reference()
    path = path or default
    if not os.path.exists(path):
        sys.exit(f"Stockfish not found: {path}")
    found = version_of(path)
    if found != version:
        sys.exit(f"{path} is Stockfish {found}, the reference is Stockfish {version} ({os.path.normpath(FILE)})")
    return path


def main():
    path = resolve()
    version = reference()[0]
    print(f"Stockfish {version}: {path}")
    with urllib.request.urlopen(LATEST, timeout=30) as answer:
        latest = json.load(answer)["tag_name"].removeprefix("sf_")
    print("latest stable release" if latest == version else f"to update: Stockfish {latest} is out")
    return 0 if latest == version else 1


if __name__ == "__main__":
    sys.exit(main())
