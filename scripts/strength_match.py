#!/usr/bin/env python3
"""Strength match: opti_chess_cli (UCI) against a strength-limited Stockfish,
or (--opponent-uci) against another opti_chess_cli build for a direct A/B match.

Every opening is played twice, once with each colour. Clocks are kept by the
script (wall time around each `go`), a side whose clock goes negative loses on
time. Draws are claimed by python-chess rules (threefold, fifty moves,
insufficient material); games longer than --max-plies are scored as draws.

Example (from the repo root):
  python scripts/strength_match.py --engine opti_chess/build/windows-release/Release/opti_chess_cli.exe \
      --sf-elo 1800 --tc 10+0.1 --rounds 4 --concurrency 8 \
      --pgn C:/tmp/match.pgn

Stockfish is the one of reference_engine.py. A UCI_Elo of one version is not the one of another: scores
against two versions of Stockfish are never compared.

Requires python-chess (pip install chess).
"""
import argparse
import concurrent.futures
import math
import os
import threading
import time

import chess
import chess.engine
import chess.pgn

import reference_engine

# Short, common opening lines (SAN). Played with both colours.
OPENINGS = [
    "e4 e5 Nf3 Nc6 Bb5 a6",
    "e4 e5 Nf3 Nc6 Bc4 Bc5",
    "e4 c5 Nf3 d6 d4 cxd4 Nxd4 Nf6 Nc3 a6",
    "e4 c5 Nf3 Nc6 d4 cxd4 Nxd4 g6",
    "e4 e6 d4 d5 Nc3 Bb4",
    "e4 e6 d4 d5 Nd2 Nf6",
    "e4 c6 d4 d5 Nc3 dxe4 Nxe4 Bf5",
    "e4 d5 exd5 Qxd5 Nc3 Qa5",
    "e4 Nf6 e5 Nd5 d4 d6",
    "e4 d6 d4 Nf6 Nc3 g6",
    "d4 d5 c4 e6 Nc3 Nf6 Bg5 Be7",
    "d4 d5 c4 c6 Nf3 Nf6 Nc3 dxc4",
    "d4 Nf6 c4 e6 Nc3 Bb4",
    "d4 Nf6 c4 g6 Nc3 Bg7 e4 d6",
    "d4 Nf6 c4 e6 Nf3 b6",
    "d4 Nf6 c4 c5 d5 b5",
    "d4 f5 g3 Nf6 Bg2 g6",
    "c4 e5 Nc3 Nf6 Nf3 Nc6",
    "c4 c5 Nc3 Nc6 g3 g6",
    "Nf3 d5 g3 Nf6 Bg2 c6",
    "e4 e5 Nf3 Nf6 Nxe5 d6",
    "e4 e5 f4 exf4 Nf3 g5",
    "d4 d5 Bf4 Nf6 e3 c5",
    "e4 c5 c3 Nf6 e5 Nd5",
    "e4 e5 Nf3 Nc6 d4 exd4 Nxd4 Nf6",
]


def opening_board(line):
    board = chess.Board()
    for san in line.split():
        board.push_san(san)
    return board


def parse_tc(tc):
    base, _, inc = tc.partition("+")
    return float(base), float(inc or 0)


def play_game(args, start, opening_idx, opti_white, game_no, results_lock):
    board = start.copy()
    base, inc = parse_tc(args.tc) if args.tc else (0.0, 0.0)
    clocks = {chess.WHITE: base, chess.BLACK: base}
    opti = chess.engine.SimpleEngine.popen_uci(args.engine)
    sf = chess.engine.SimpleEngine.popen_uci(args.stockfish)
    try:
        if not args.opponent_uci:
            sf.configure({"Threads": 1, "Hash": 16, "UCI_LimitStrength": True, "UCI_Elo": args.sf_elo})
        opti_color = chess.WHITE if opti_white else chess.BLACK
        result, reason = None, None
        while True:
            if board.is_game_over(claim_draw=True):
                result = board.result(claim_draw=True)
                reason = board.outcome(claim_draw=True).termination.name.lower()
                break
            if board.ply() >= args.max_plies:
                result, reason = "1/2-1/2", "max_plies"
                break
            side = board.turn
            engine = opti if side == opti_color else sf
            if args.nodes and (side == opti_color or args.opponent_uci):
                limit = chess.engine.Limit(nodes=args.nodes)
            elif args.tc:
                limit = chess.engine.Limit(white_clock=clocks[chess.WHITE], black_clock=clocks[chess.BLACK],
                                           white_inc=inc, black_inc=inc)
            else:
                limit = chess.engine.Limit(time=args.movetime / 1000.0)
            t0 = time.perf_counter()
            played = engine.play(board, limit, game=game_no)
            elapsed = time.perf_counter() - t0
            if args.tc and not args.nodes:
                clocks[side] -= elapsed
                if clocks[side] < 0:
                    result = "0-1" if side == chess.WHITE else "1-0"
                    reason = "time_forfeit"
                    break
                clocks[side] += inc
            if played.move is None or played.move not in board.legal_moves:
                result = "0-1" if side == chess.WHITE else "1-0"
                reason = "illegal_move"
                break
            board.push(played.move)
    finally:
        opti.quit()
        sf.quit()

    game = chess.pgn.Game.from_board(board)  # sets the FEN header for non-standard starts
    game.headers["Event"] = "strength_match"
    game.headers["Round"] = str(game_no)
    game.headers["White"] = args.engine_label if opti_white else args.opp_label
    game.headers["Black"] = args.opp_label if opti_white else args.engine_label
    game.headers["Result"] = result
    game.headers["Termination"] = reason
    game.headers["TimeControl"] = args.tc or args.limit_label
    score = {"1-0": 1.0, "0-1": 0.0, "1/2-1/2": 0.5}[result]
    if not opti_white:
        score = 1.0 - score
    with results_lock:
        print(f"game {game_no:3d} opening {opening_idx:2d} opti={'W' if opti_white else 'B'} "
              f"{result:7s} {reason:22s} plies={board.ply()} opti_score={score}", flush=True)
    return score, reason, str(game)


def elo(score):
    score = min(max(score, 1e-3), 1 - 1e-3)
    return -400.0 * math.log10(1.0 / score - 1.0)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--engine", required=True, help="opti_chess_cli.exe (run with the 'uci' argument)")
    opp = p.add_mutually_exclusive_group()
    opp.add_argument("--stockfish", help="path of Stockfish (default: the reference engine)")
    opp.add_argument("--opponent-uci", help="another opti_chess_cli.exe as opponent (run with 'uci', no "
                                            "strength limit): direct A/B match between two builds")
    p.add_argument("--sf-elo", type=int, help="Stockfish UCI_Elo (default 1800; Stockfish only)")
    p.add_argument("--tc", default="10+0.1", help="base+inc in seconds; empty string to use --movetime")
    p.add_argument("--movetime", type=int, default=300, help="ms per move when --tc is empty")
    p.add_argument("--nodes", type=int, default=0,
                   help="OptiChess (and an --opponent-uci build) searches this many iterations per move "
                        "(no clock); Stockfish uses --movetime")
    p.add_argument("--rounds", type=int, default=1, help="passes over the opening list (2 games per opening each)")
    p.add_argument("--openings", type=int, default=len(OPENINGS), help="use the first N openings")
    p.add_argument("--fens", help="start positions file (one FEN per line, text after ';' ignored) "
                                  "instead of the opening list")
    p.add_argument("--concurrency", type=int, default=4)
    p.add_argument("--max-plies", type=int, default=400)
    p.add_argument("--pgn", help="write all games to this PGN file")
    args = p.parse_args()
    if args.opponent_uci:
        if args.sf_elo is not None:
            p.error("--sf-elo applies to Stockfish only")
        # Name both sides after their binaries so the PGN tells the builds apart
        args.engine_label = os.path.splitext(os.path.basename(args.engine))[0]
        args.opp_label = os.path.splitext(os.path.basename(args.opponent_uci))[0]
        if args.opp_label == args.engine_label:
            args.engine_label, args.opp_label = "A_" + args.engine_label, "B_" + args.opp_label
        args.stockfish = [args.opponent_uci, "uci"]
    else:
        args.sf_elo = 1800 if args.sf_elo is None else args.sf_elo
        args.stockfish = reference_engine.resolve(args.stockfish)
        args.engine_label, args.opp_label = "OptiChess", f"Stockfish {reference_engine.reference()[0]} ({args.sf_elo})"
    args.engine = [args.engine, "uci"]
    if args.nodes:
        args.tc = ""  # no clock: both OptiChess builds play --nodes, Stockfish plays --movetime
        args.limit_label = f"nodes {args.nodes}" + ("" if args.opponent_uci else f" vs movetime {args.movetime}ms")
    else:
        args.limit_label = f"tc {args.tc}" if args.tc else f"movetime {args.movetime}ms"

    if args.fens:
        with open(args.fens, encoding="utf-8") as f:
            starts = [chess.Board(line.split(";")[0].strip()) for line in f if line.strip()]
    else:
        starts = [opening_board(o) for o in OPENINGS[:args.openings]]

    jobs = []
    game_no = 0
    for _ in range(args.rounds):
        for i in range(len(starts)):
            for opti_white in (True, False):
                game_no += 1
                jobs.append((i, opti_white, game_no))

    lock = threading.Lock()
    t0 = time.time()
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.concurrency) as pool:
        futures = [pool.submit(play_game, args, starts[i], i, w, n, lock) for i, w, n in jobs]
        outcomes = [f.result() for f in futures]

    scores = [s for s, _, _ in outcomes]
    n = len(scores)
    wins = sum(1 for s in scores if s == 1.0)
    draws = sum(1 for s in scores if s == 0.5)
    losses = n - wins - draws
    mean = sum(scores) / n
    var = sum((s - mean) ** 2 for s in scores) / max(1, n - 1)
    se = math.sqrt(var / n)
    reasons = {}
    for _, r, _ in outcomes:
        reasons[r] = reasons.get(r, 0) + 1
    print(f"\n{args.engine_label} vs {args.opp_label}, {args.limit_label}, "
          f"{n} games in {time.time() - t0:.0f} s")
    print(f"+{wins} ={draws} -{losses}  score {sum(scores):.1f}/{n} = {100 * mean:.1f}%")
    print(f"Elo vs {args.opp_label}: {elo(mean):+.0f} (95% CI {elo(mean - 1.96 * se):+.0f} .. {elo(mean + 1.96 * se):+.0f})")
    print("terminations: " + ", ".join(f"{k}={v}" for k, v in sorted(reasons.items())))
    if args.pgn:
        with open(args.pgn, "w", encoding="utf-8") as f:
            for _, _, g in outcomes:
                f.write(g + "\n\n")


if __name__ == "__main__":
    main()
