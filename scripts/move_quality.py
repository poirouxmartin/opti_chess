#!/usr/bin/env python3
"""Fixed-node move quality bench: OptiChess moves scored by Stockfish centipawn loss.

Faster and less noisy than a match for comparing two search variants at the same
iteration budget (speed differences are measured separately with perf_compare).

  positions  build a position file from Stockfish self-play (opening, middlegame, endgame)
  score      run `go nodes N` on every position, score each move by Stockfish loss
  compare    paired comparison of two score CSVs (same position file)

Examples (from the repo root):
  python scripts/move_quality.py positions --games 120 --out C:/tmp/mq/pos.txt
  python scripts/move_quality.py score --engine opti_chess_cli.exe \
      --positions C:/tmp/mq/pos.txt --nodes 1000 --env OPTI_NO_DAG=1 --out C:/tmp/mq/tree.csv
  python scripts/move_quality.py compare C:/tmp/mq/tree.csv C:/tmp/mq/dag.csv

The engine is launched with the 'uci' argument. Stockfish is the one of reference_engine.py. Stockfish scores are cached in
<positions>.sfcache.json so every variant is scored against the same numbers.
Requires python-chess (pip install chess).
"""
import argparse
import concurrent.futures
import csv
import json
import math
import os
import random
import threading

import chess
import chess.engine

import reference_engine
from strength_match import OPENINGS, opening_board

PIECE_VALUE = {chess.KNIGHT: 3, chess.BISHOP: 3, chess.ROOK: 5, chess.QUEEN: 9}
CP_CLAMP = 1000


def phase_of(board):
    """opening (ply < 20), endgame (non-pawn material of both sides <= 20), else middlegame."""
    if board.ply() < 20:
        return "opening"
    material = sum(PIECE_VALUE.get(p.piece_type, 0) for p in board.piece_map().values())
    return "endgame" if material <= 20 else "middlegame"


def cp(score, turn):
    """Centipawns from the point of view of `turn`, mates clamped to +-CP_CLAMP."""
    v = score.pov(turn).score(mate_score=100000)
    return max(-CP_CLAMP, min(CP_CLAMP, v))


def cmd_positions(args):
    rng = random.Random(args.seed)
    sf = chess.engine.SimpleEngine.popen_uci(args.stockfish)
    sf.configure({"Threads": 1, "Hash": 16, "UCI_LimitStrength": True, "UCI_Elo": args.play_elo})
    judge = chess.engine.SimpleEngine.popen_uci(args.stockfish)
    judge.configure({"Threads": 1, "Hash": 64})
    out = []
    try:
        for g in range(args.games):
            board = opening_board(OPENINGS[g % len(OPENINGS)])
            next_sample = board.ply() + rng.randint(2, 6)
            while not board.is_game_over(claim_draw=True) and board.ply() < 300:
                if board.ply() >= next_sample:
                    next_sample = board.ply() + rng.randint(4, 10)
                    info = judge.analyse(board, chess.engine.Limit(depth=args.depth))
                    v = cp(info["score"], board.turn)
                    if abs(v) <= args.max_abs:
                        out.append((board.fen(), phase_of(board)))
                board.push(sf.play(board, chess.engine.Limit(time=args.movetime / 1000.0)).move)
            print(f"game {g + 1}/{args.games}: {len(out)} positions", flush=True)
    finally:
        sf.quit()
        judge.quit()
    with open(args.out, "w", encoding="utf-8") as f:
        for fen, phase in out:
            f.write(f"{fen};{phase}\n")
    counts = {p: sum(1 for _, q in out if q == p) for p in ("opening", "middlegame", "endgame")}
    print(f"wrote {len(out)} positions to {args.out}: {counts}")


def load_positions(path):
    rows = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line:
                fen, phase = line.rsplit(";", 1)
                rows.append((fen, phase))
    return rows


class SfCache:
    """Stockfish centipawns (side to move of the scored position) keyed by FEN, depth and version."""

    def __init__(self, path, stockfish, depth):
        self.path, self.stockfish, self.depth = path, stockfish, depth
        self.version = reference_engine.reference()[0]
        self.lock = threading.Lock()
        self.data = {}
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                self.data = json.load(f)
        self.local = threading.local()
        self.engines = []

    def engine(self):
        if not hasattr(self.local, "sf"):
            sf = chess.engine.SimpleEngine.popen_uci(self.stockfish)
            sf.configure({"Threads": 1, "Hash": 64})
            self.local.sf = sf
            with self.lock:
                self.engines.append(sf)
        return self.local.sf

    def value(self, board):
        key = f"{board.fen()}|{self.depth}|{self.version}"
        with self.lock:
            if key in self.data:
                return self.data[key]
        if board.is_game_over(claim_draw=True):
            outcome = board.outcome(claim_draw=True)
            v = 0 if outcome.winner is None else (CP_CLAMP if outcome.winner == board.turn else -CP_CLAMP)
        else:
            v = cp(self.engine().analyse(board, chess.engine.Limit(depth=self.depth))["score"], board.turn)
        with self.lock:
            self.data[key] = v
        return v

    def save(self):
        with self.lock:
            with open(self.path, "w", encoding="utf-8") as f:
                json.dump(self.data, f)

    def close(self):
        for sf in self.engines:
            sf.quit()


def cmd_score(args):
    positions = load_positions(args.positions)
    if args.limit:
        positions = positions[:args.limit]
    env = dict(os.environ)
    for kv in args.env or []:
        k, _, v = kv.partition("=")
        env[k] = v
    cache = SfCache(args.positions + ".sfcache.json", args.stockfish, args.depth)
    local = threading.local()
    engines = []
    engines_lock = threading.Lock()

    def opti():
        if not hasattr(local, "e"):
            local.e = chess.engine.SimpleEngine.popen_uci([args.engine, "uci"], env=env)
            with engines_lock:
                engines.append(local.e)
        return local.e

    def run(i):
        fen, phase = positions[i]
        board = chess.Board(fen)
        move = opti().play(board, chess.engine.Limit(nodes=args.nodes), game=i).move
        best = cache.value(board)
        after = board.copy()
        after.push(move)
        loss = max(0, best + cache.value(after))  # value(after) is from the opponent's side
        return i, fen, phase, move.uci(), best, loss

    rows = [None] * len(positions)
    try:
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as pool:
            for n, (i, *row) in enumerate(pool.map(run, range(len(positions))), 1):
                rows[i] = row
                if n % 50 == 0:
                    print(f"{n}/{len(positions)}", flush=True)
                    cache.save()
    finally:
        cache.save()
        cache.close()
        for e in engines:
            e.quit()
    with open(args.out, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["fen", "phase", "move", "best_cp", "loss_cp"])
        w.writerows(rows)
    summarize({args.out: rows})


def mean_se(xs):
    if not xs:
        return 0.0, 0.0
    m = sum(xs) / len(xs)
    if len(xs) < 2:
        return m, 0.0
    var = sum((x - m) ** 2 for x in xs) / (len(xs) - 1)
    return m, math.sqrt(var / len(xs))


def summarize(tables):
    for name, rows in tables.items():
        print(name)
        for phase in ("all", "opening", "middlegame", "endgame"):
            losses = [r[4] for r in rows if phase == "all" or r[1] == phase]
            m, se = mean_se(losses)
            blunders = sum(1 for x in losses if x >= 200)
            print(f"  {phase:10s} n={len(losses):4d} mean_loss={m:6.1f} +-{se:4.1f} blunders>=200={blunders}")


def read_csv(path):
    with open(path, encoding="utf-8") as f:
        return [(r["fen"], r["phase"], r["move"], int(r["best_cp"]), int(r["loss_cp"])) for r in csv.DictReader(f)]


def cmd_compare(args):
    a, b = read_csv(args.a), read_csv(args.b)
    summarize({args.a: a, args.b: b})
    bmap = {r[0]: r for r in b}
    print("paired difference (b - a, negative = b better)")
    for phase in ("all", "opening", "middlegame", "endgame"):
        rows = [r for r in a if r[0] in bmap and (phase == "all" or r[1] == phase)]
        diffs = [bmap[r[0]][4] - r[4] for r in rows]
        m, se = mean_se(diffs)
        same = sum(1 for r in rows if bmap[r[0]][2] == r[2])
        print(f"  {phase:10s} n={len(diffs):4d} diff={m:+6.1f} +-{se:4.1f} (z={m / se if se else 0:+.2f}) same_move={same}")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    q = sub.add_parser("positions")
    q.add_argument("--stockfish", help="default: the reference engine")
    q.add_argument("--games", type=int, default=120)
    q.add_argument("--play-elo", type=int, default=2200)
    q.add_argument("--movetime", type=int, default=50, help="ms per self-play move")
    q.add_argument("--depth", type=int, default=12, help="judge depth for the balance filter")
    q.add_argument("--max-abs", type=int, default=250, help="keep positions with |eval| <= this")
    q.add_argument("--seed", type=int, default=1)
    q.add_argument("--out", required=True)
    s = sub.add_parser("score")
    s.add_argument("--engine", required=True)
    s.add_argument("--stockfish", help="default: the reference engine")
    s.add_argument("--positions", required=True)
    s.add_argument("--nodes", type=int, default=1000)
    s.add_argument("--depth", type=int, default=14, help="Stockfish scoring depth")
    s.add_argument("--env", action="append", help="KEY=VALUE for the engine process (repeatable)")
    s.add_argument("--workers", type=int, default=6)
    s.add_argument("--limit", type=int, default=0)
    s.add_argument("--out", required=True)
    c = sub.add_parser("compare")
    c.add_argument("a")
    c.add_argument("b")
    args = p.parse_args()
    if args.cmd != "compare":
        args.stockfish = reference_engine.resolve(args.stockfish)
    {"positions": cmd_positions, "score": cmd_score, "compare": cmd_compare}[args.cmd](args)


if __name__ == "__main__":
    main()
