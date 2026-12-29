#!/usr/bin/env python3
"""Writes tests/lichess_5000_ref.txt: the Lichess puzzles one version solves, for the Tests tab of the GUI
("+31 against 8e44cd9, same puzzles"). To run again at each version installed (docs/RELEASE.md).

  python scripts/puzzle_reference.py <opti_chess.exe> <name of the version>

Line 1: name of the version. Line 2: one character per puzzle of tests/lichess_5000.txt, 1 solved, 0 missed.
"""
import os
import re
import subprocess
import sys

ITERATIONS = 500  # PUZZLE_ITERATIONS of test_bench.h
TESTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tests")


def main():
    program, name = sys.argv[1], sys.argv[2]
    run = subprocess.run([program, "--job", "puzzles", os.path.join(TESTS, "lichess_5000.txt"), str(ITERATIONS)],
                         capture_output=True, text=True, check=True, creationflags=0x08000000)
    solved = {int(i): ok for i, ok in re.findall(r"^@puzzle (\d+) ([01])", run.stdout, re.M)}
    result = "".join(solved[i] for i in range(len(solved)))
    with open(os.path.join(TESTS, "lichess_5000_ref.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write(f"{name}\n{result}\n")
    print(f"{result.count('1')} of {len(result)} solved by {name}")


if __name__ == "__main__":
    main()
