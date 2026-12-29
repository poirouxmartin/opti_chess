#!/usr/bin/env python3
"""Find OptiChess blunders and mistakes in PGN files from strength_match.py.

For each OptiChess move after the first --skip-plies plies, the position
before the move is analysed at a fixed depth (best line), then the position
after the played move. Loss is the drop of the score from OptiChess's point
of view, in centipawns.
"""

import argparse
import csv
import os
import sys

import chess
import chess.engine
import chess.pgn

import reference_engine

ENGINE_NAME = "OptiChess"
MATE_SCORE = 10000
SCORE_CLIP = 2000
ACPL_CAP = 1000
BLUNDER_CP = 300
PHASES = ("opening", "middlegame", "endgame")
PIECE_VALUES = {chess.KNIGHT: 3, chess.BISHOP: 3, chess.ROOK: 5, chess.QUEEN: 9}
CSV_FIELDS = ["file", "round", "move_no", "side", "ply", "fen", "played", "best",
              "best_score", "after_score", "loss", "class", "phase", "capture",
              "best_tactical"]


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    parser.add_argument("--pgn", nargs="+", required=True, help="PGN files to scan")
    parser.add_argument("--stockfish", help="path to the Stockfish binary (default: the reference engine)")
    parser.add_argument("--depth", type=int, default=12, help="analysis depth (default 12)")
    parser.add_argument("--threshold", type=int, default=150,
                        help="mistake threshold in centipawns (default 150)")
    parser.add_argument("--threads", type=int, default=1,
                        help="Stockfish Threads option (default 1)")
    parser.add_argument("--csv", help="write every flagged move to this CSV file")
    parser.add_argument("--top", type=int, default=30,
                        help="number of worst mistakes to print (default 30)")
    parser.add_argument("--skip-plies", type=int, default=8,
                        help="plies at the start of each game not analysed (default 8)")
    return parser.parse_args()


def clip_score(score):
    """Convert a Score from OptiChess's point of view to clipped centipawns."""
    value = score.score(mate_score=MATE_SCORE)
    return max(-SCORE_CLIP, min(SCORE_CLIP, value))


def terminal_score(board, color):
    """Score of a finished position from color's point of view."""
    if board.is_checkmate():
        # The side to move is mated.
        return -SCORE_CLIP if board.turn == color else SCORE_CLIP
    return 0


def non_pawn_material(board):
    total = 0
    for piece_type, value in PIECE_VALUES.items():
        total += value * (len(board.pieces(piece_type, chess.WHITE))
                          + len(board.pieces(piece_type, chess.BLACK)))
    return total


def phase_of(board):
    if board.fullmove_number <= 12:
        return "opening"
    if non_pawn_material(board) <= 13:
        return "endgame"
    return "middlegame"


def engine_color(headers):
    """Return the color played by OptiChess, or None if it is not in the game."""
    if headers.get("White") == ENGINE_NAME:
        return chess.WHITE
    if headers.get("Black") == ENGINE_NAME:
        return chess.BLACK
    return None


def analyse_move(engine, board, move, color, args):
    """Return the record of one OptiChess move, or None if there is no best move."""
    info = engine.analyse(board, chess.engine.Limit(depth=args.depth))
    best_score = clip_score(info["score"].pov(color))
    pv = info.get("pv")
    if not pv:
        return None
    best = pv[0]
    record = {
        "move_no": board.fullmove_number,
        "side": "white" if color == chess.WHITE else "black",
        "fen": board.fen(),
        "played": board.san(move),
        "best": board.san(best),
        "best_score": best_score,
        "phase": phase_of(board),
        "capture": board.is_capture(move),
        "best_tactical": board.is_capture(best) or board.gives_check(best),
    }
    if move == best:
        # Same move as the engine's best line: no second analysis needed.
        after_score = best_score
    else:
        board.push(move)
        try:
            if board.is_game_over():
                after_score = terminal_score(board, color)
            else:
                info = engine.analyse(board, chess.engine.Limit(depth=args.depth))
                after_score = clip_score(info["score"].pov(color))
        finally:
            board.pop()
    record["after_score"] = after_score
    record["loss"] = max(0, best_score - after_score)
    if record["loss"] >= BLUNDER_CP:
        record["class"] = "blunder"
    elif record["loss"] >= args.threshold:
        record["class"] = "mistake"
    else:
        record["class"] = ""
    return record


def analyse_game(engine, game, color, args):
    """Return one record per analysed OptiChess move of the game."""
    records = []
    board = game.board()
    for ply, node in enumerate(game.mainline(), start=1):
        move = node.move
        if board.turn == color and ply > args.skip_plies:
            record = analyse_move(engine, board, move, color, args)
            if record is not None:
                record["ply"] = ply
                records.append(record)
        board.push(move)
    return records


def report_file(name, games, records):
    moves = len(records)
    blunders = [r for r in records if r["class"] == "blunder"]
    mistakes = [r for r in records if r["class"] == "mistake"]
    if moves:
        acpl = "%.1f" % (sum(min(r["loss"], ACPL_CAP) for r in records) / moves)
        per_100 = "%.2f" % (100.0 * len(blunders) / moves)
    else:
        acpl = per_100 = "n/a"
    by_phase = " ".join("%s=%d" % (p, sum(1 for r in blunders if r["phase"] == p))
                        for p in PHASES)
    print("%s: games=%d moves=%d ACPL=%s blunders=%d mistakes=%d "
          "blunders/100=%s blunders by phase: %s"
          % (name, games, moves, acpl, len(blunders), len(mistakes), per_100, by_phase))


def print_top(flagged, top):
    flagged.sort(key=lambda r: r["loss"], reverse=True)
    print("top %d of %d flagged moves (sorted by loss)" % (min(top, len(flagged)), len(flagged)))
    for r in flagged[:top]:
        dots = "." if r["side"] == "white" else "..."
        print("%s r%s %d%s %s %s best %s score %d/%d loss %d %s %s %s"
              % (r["file"], r["round"], r["move_no"], dots, r["side"], r["played"],
                 r["best"], r["best_score"], r["after_score"], r["loss"],
                 r["class"], r["phase"], r["fen"]))


def write_csv(path, flagged):
    with open(path, "w", newline="", encoding="utf-8") as handle:
        writer = csv.DictWriter(handle, fieldnames=CSV_FIELDS)
        writer.writeheader()
        for r in flagged:
            writer.writerow({k: r[k] for k in CSV_FIELDS})


def main():
    args = parse_args()
    flagged = []
    total_games = 0
    engine = chess.engine.SimpleEngine.popen_uci(reference_engine.resolve(args.stockfish))
    try:
        engine.configure({"Threads": args.threads, "Hash": 64})
        if "UCI_LimitStrength" in engine.options:
            engine.configure({"UCI_LimitStrength": False})
        for path in args.pgn:
            name = os.path.basename(path)
            file_games = 0
            records = []
            with open(path, encoding="utf-8", errors="replace") as handle:
                while True:
                    game = chess.pgn.read_game(handle)
                    if game is None:
                        break
                    file_games += 1
                    total_games += 1
                    if total_games % 20 == 0:
                        print("progress: %d games" % total_games, file=sys.stderr)
                    color = engine_color(game.headers)
                    if color is None:
                        continue
                    for record in analyse_game(engine, game, color, args):
                        record["file"] = name
                        record["round"] = game.headers.get("Round", "?")
                        records.append(record)
            report_file(name, file_games, records)
            flagged.extend(r for r in records if r["class"])
    finally:
        engine.quit()
    print_top(flagged, args.top)
    if args.csv:
        write_csv(args.csv, flagged)


if __name__ == "__main__":
    main()
