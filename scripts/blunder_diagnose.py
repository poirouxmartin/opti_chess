#!/usr/bin/env python3
"""Diagnose OptiChess blunders listed by blunder_scan.py.

For each kept row, Stockfish gives the refutation of the played move (best
line at --depth). OptiChess is then re-run with a larger node budget through
the `search` command of opti_chess_cli. The report tells whether the larger
budget plays a different move (fixed_by_time) and whether it plays the move
Stockfish prefers (good_long).
"""

import argparse
import collections
import csv
import os
import re
import subprocess

import chess
import chess.engine

import reference_engine

UCI_MOVE_RE = re.compile(r"\b([a-h][1-8][a-h][1-8][qrbn]?)\b")
BEST_LINE_RE = re.compile(r"\bbest", re.IGNORECASE)
SEARCH_TIMEOUT = 300
MATE_LIMIT = 5
OUT_FIELDS = ["file", "round", "move_no", "phase", "played", "best", "refutation",
              "refutation_type", "refutation_pv4", "long_search_move",
              "fixed_by_time", "good_long", "fen"]


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    parser.add_argument("--csv", required=True, help="CSV written by blunder_scan.py")
    parser.add_argument("--stockfish", help="path to the Stockfish binary (default: the reference engine)")
    parser.add_argument("--engine", required=True, help="path to opti_chess_cli.exe")
    parser.add_argument("--min-best", type=int, default=-100,
                        help="keep rows with best_score >= this (default -100)")
    parser.add_argument("--max-after", type=int, default=-300,
                        help="keep rows with after_score <= this (default -300)")
    parser.add_argument("--limit", type=int, default=40,
                        help="number of kept rows, first in file order (default 40)")
    parser.add_argument("--depth", type=int, default=14, help="Stockfish depth (default 14)")
    parser.add_argument("--iters", type=int, default=20000,
                        help="OptiChess search budget (default 20000)")
    parser.add_argument("--out", help="write the diagnosis to this CSV file")
    return parser.parse_args()


def load_rows(path, min_best, max_after, limit):
    """Return the first `limit` rows with best_score >= min_best and after_score <= max_after."""
    kept = []
    with open(path, newline="", encoding="utf-8") as handle:
        for row in csv.DictReader(handle):
            if float(row["best_score"]) >= min_best and float(row["after_score"]) <= max_after:
                kept.append(row)
                if len(kept) == limit:
                    break
    return kept


def stockfish_refutation(sf, board, played_move, depth):
    """Return (refutation SAN, refutation type, length-4 PV in SAN) after played_move."""
    after = board.copy()
    after.push(played_move)
    info = sf.analyse(after, chess.engine.Limit(depth=depth))
    pv = info.get("pv", [])
    if not pv:
        return "", "none", ""
    # Score is relative to the side to move, i.e. the opponent of OptiChess.
    mate = info["score"].relative.mate()
    refutation = pv[0]
    if mate is not None and 0 < mate <= MATE_LIMIT:
        kind = "mate"
    elif after.is_capture(refutation):
        kind = "capture"
    elif after.gives_check(refutation):
        kind = "check"
    else:
        kind = "quiet"
    pv4 = []
    line = after.copy()
    for move in pv[:4]:
        pv4.append(line.san(move))
        line.push(move)
    return after.san(refutation), kind, " ".join(pv4)


def optichess_long_search(engine, fen, iters):
    """Run `opti_chess_cli search` and return the UCI move of the last 'best' line, or None."""
    cmd = [engine, "search", str(iters), *fen.split()]
    try:
        result = subprocess.run(cmd, cwd=os.path.dirname(engine), capture_output=True,
                                text=True, encoding="utf-8", errors="replace", timeout=SEARCH_TIMEOUT)
    except subprocess.TimeoutExpired:
        return None
    best_lines = [line for line in result.stdout.splitlines() if BEST_LINE_RE.search(line)]
    if not best_lines:
        return None
    match = UCI_MOVE_RE.search(best_lines[-1])
    return match.group(1) if match else None


def to_san(board, uci):
    """SAN of a UCI move if it is legal in board, else empty string."""
    if uci is None:
        return ""
    move = chess.Move.from_uci(uci)
    return board.san(move) if move in board.legal_moves else ""


def main():
    args = parse_args()
    engine = os.path.abspath(args.engine)
    rows = load_rows(args.csv, args.min_best, args.max_after, args.limit)
    results = []
    types = collections.Counter()
    with chess.engine.SimpleEngine.popen_uci(reference_engine.resolve(args.stockfish)) as sf:
        sf.configure({"Threads": 1, "Hash": 64})
        for row in rows:
            board = chess.Board(row["fen"])
            played_move = board.parse_san(row["played"])
            best_move = board.parse_san(row["best"])
            played_san = board.san(played_move)
            best_san = board.san(best_move)
            refutation, kind, pv4 = stockfish_refutation(sf, board, played_move, args.depth)
            types[kind] += 1
            long_san = to_san(board, optichess_long_search(engine, row["fen"], args.iters))
            fixed = long_san != "" and long_san != played_san
            good = long_san == best_san
            results.append({
                "file": row["file"], "round": row["round"], "move_no": row["move_no"],
                "phase": row["phase"], "played": played_san, "best": best_san,
                "refutation": refutation, "refutation_type": kind,
                "refutation_pv4": pv4, "long_search_move": long_san or "-",
                "fixed_by_time": fixed, "good_long": good, "fen": row["fen"],
            })
            print(f"{row['round']} {row['move_no']} {row['phase']} {played_san} {best_san} "
                  f"{refutation} {kind} {long_san or '-'} {fixed} {row['fen']}")
    print("refutation types:")
    for kind, count in types.most_common():
        print(f"  {kind}: {count}")
    print(f"fixed_by_time: {sum(r['fixed_by_time'] for r in results)}")
    print(f"good_long: {sum(r['good_long'] for r in results)}")
    print(f"out of {len(results)}")
    if args.out:
        with open(args.out, "w", newline="", encoding="utf-8") as handle:
            writer = csv.DictWriter(handle, fieldnames=OUT_FIELDS)
            writer.writeheader()
            writer.writerows(results)


if __name__ == "__main__":
    main()
