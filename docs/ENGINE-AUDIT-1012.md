# Engine audit, 2026-12-10

Branch: `dev/poiroux/engine-audit-1012` (local). Follows `docs/ENGINE-WEAK-0912.md`.

Status: the figures are from the measurement runs of 2026-12-10. The commands in section 8 were not re-run for this document.

## 1. Summary

- Regression vs one year ago is real but moderate: about 50 Elo.
- Main cause: the transposition DAG (introduced May 2026), worth about 90 Elo of loss in games. Fixed: games now run in tree mode. The fixed build scores 57.7% against 53.3% for the December 2025 build in the same batch (about +30 Elo, not significant).
- Game blunders come mostly from too little search: 39 of 40 decisive blunders change with 20x more iterations. They do not come mainly from evaluation blind spots (section 5.3 lists the 14 that remain).
- Speed: +6.7% nodes/s from three pure optimisations (identical results), +27% iterations/s from tree mode; about x1.37 iterations/s in games overall.

## 2. Method

- Match: `scripts/strength_match.py` vs Stockfish 17.1 with `UCI_LimitStrength`, `UCI_Elo 1800`, 10 s + 0.1 s. 25 openings x 2 colours x 6 rounds = 300 games per engine.
- 3 games in parallel per engine, 5 engines in parallel per batch. Machine load is shared within a batch: compare inside a batch only.
- Elo from the score. 95% interval from the per-game standard error.
- Old commits are GUI-only: their own UCI loop never prints `bestmove`. They were rebuilt with `scripts/old_build_uci_adapter.h`:
  - time formula of the current UCI: `time/30 + inc/2`, 50 ms floor, 10 s cap, clock clamp;
  - fresh tree per move;
  - the version's own GUI search parameters: alpha 0.00001, beta 5, gamma 1.10, quiescence depth 10, its own evaluator;
  - most visited root move.
- Old commits used:
  - `aeef7ef` (2025-12-20, "d1220"): Dec 2025;
  - `89c89c8` (2026-01-07): Jan 2026;
  - `e8f3451` (2026-07-31): same engine as `1316872` (2026-05-18), end of the DAG work: Jul 2026.
- Adapter limits:
  - promotions always to queen (old engines);
  - batch 1: one game in about 300 desynchronised, because the old move generator missed a legal move. Fixed in the adapter with a fallback before batches 2-3. The batch-1 drivers of the three old engines stopped one game early; their scores are computed from the per-game log.

## 3. Results

Score = points / games. Elo vs Stockfish 1800.

### Batch 1

| Engine | Games | Score | Elo | 95% CI |
|---|---|---|---|---|
| Dec 2025 `aeef7ef` | 299 | 50.5% | +3 | [-33, +40] |
| Jan 2026 `89c89c8` | 298 | 49.2% | -6 | [-41, +29] |
| Jul 2026 `e8f3451` | 297 | 39.2% | -76 | [-114, -40] |
| main `025d58c` | 300 | 46.2% | -27 | [-62, +9] |
| engine-weak-0912 `3295543` | 300 | 44.5% | -38 | [-74, -3] |

### Batch 2 (HEAD = engine-weak + `OPTI_NO_DAG` hook, env toggles)

| Engine | Games | Score | Elo | 95% CI |
|---|---|---|---|---|
| Dec 2025 `aeef7ef` | 300 | 52.3% | +16 | [-20, +53] |
| HEAD (DAG) | 300 | 43.3% | -47 | [-82, -12] |
| HEAD `OPTI_NO_DAG=1` | 300 | 56.5% | +45 | [+11, +81] |
| HEAD `OPTI_ALPHA=0.00001` | 300 | 43.7% | -44 | [-79, -10] |
| HEAD `OPTI_VALUE_PROP=0` | 300 | 43.3% | -47 | [-82, -12] |

### Batch 3 (final build: tree mode + 3 perf commits)

| Engine | Games | Score | Elo | 95% CI |
|---|---|---|---|---|
| Dec 2025 `aeef7ef` | 299 | 53.3% | +23 | [-13, +60] |
| final build | 300 | 57.7% | +54 | [+18, +90] |
| final build `OPTI_DAG=1` | 300 | 45.2% | -34 | [-70, +2] |
| final + `OPTI_MOVES_LEFT=20` | 300 | 60.7% | +75 | [+41, +112] |
| final + `OPTI_MOVES_LEFT=40` | 300 | 54.0% | +28 | [-7, +64] |

### Readings

- Dec 2025 pooled (898 games): about 52.0%.
- Current DAG builds pooled (main, weak, HEAD, DAG build: 1200 games): about 44.8%. About 50 Elo regression, about 3.3 standard errors.
- The July 2026 dip coincides with the DAG introduction.
- Tree vs DAG on the same build: +12.5 points in batch 3, +13.2 in batch 2. About +90 Elo, about 3 standard errors each.
- Alpha 0.00001 (old GUI value) and the legacy backup (`OPTI_VALUE_PROP=0`): no measurable effect.
- Time horizon 20 moves: +3 points vs 30, not significant (about 1 standard error). Candidate, not adopted.

## 4. Fixes

Commits on `dev/poiroux/engine-audit-1012`.

1. `8f5095e` fix(search): play games in tree mode instead of the transposition DAG.
   - `PuzzleRunner` keeps the DAG by default: puzzles, bench signature and tests unchanged.
   - UCI `go` turns the DAG off through `g_runner_use_dag`. `OPTI_DAG=1` restores it.
   - `OPTI_NO_DAG=1` forces tree mode everywhere.
   - GUI default is now tree mode. Key `O` toggles. The GUI was not driven in this session.
   - Test `Uci.RunnerTreeModeKeepsNodeMapEmpty`.
   - Measured: batches 2 and 3 above.
2. `377b024` feat(uci): `OPTI_MOVES_LEFT` knob (diagnostic; default unchanged, 30).
3. `2cd76db`, `cf3b066`, `5ecaeb2`: three perf commits (section 6.2).

Validation of the final build (`scripts/harness.ps1 -NoBuild -Full`):

- ALL OK;
- perft-suite 7/7;
- gtest CI set 183/183;
- UCI smoke OK;
- bench 2000 signature `dd5bfc678821ad47` unchanged (723 371 nodes).

## 5. Blunder analysis

Sample: main, 300 games of batch 1.

### 5.1 Scan

`scripts/blunder_scan.py`: Stockfish depth 12 on every OptiChess move after ply 8.

- ACPL 48.5.
- 433 moves losing >= 300 cp, 849 losing 150-300 cp. Most are in already lost positions.
- Decisive blunders (from >= -100 to <= -300): 103 in 300 games, about one game in three. 82 middlegame, 15 opening, 6 endgame.
- 85 of the 103 are quiet moves. The best move was a capture or a check in only 23.

### 5.2 Diagnosis

`scripts/blunder_diagnose.py` on the first 40 decisive blunders.

- Stockfish refutation types: quiet 18, capture 16, check 4, mate 2.
- OptiChess re-searched each position with 20 000 iterations (a game move gets about 1 000 at 10+0.1).
  - It changes its move in 39 of 40.
  - It finds Stockfish's best move in 26 of 40.
- Conclusion: the main limit is search volume (speed and time use).
- 45% of refutations are quiet moves, which quiescence cannot see (see 4.2 of `docs/ENGINE-FIX-0812.md`). Only the tree search finds them.

### 5.3 Positions still different at 20 000 iterations

14 of 40. FEN, move played, Stockfish best, OptiChess move at 20 000 iterations.

| # | FEN | Played | Stockfish | OptiChess 20k |
|---|---|---|---|---|
| 1 | `8/1B2p3/pk4p1/2pQ1n2/2p2P1p/PqPP2PP/1r4R1/4RK2 w - - 0 35` | Rc1 | Rxb2 | Qf3 |
| 2 | `2k3rr/1bp1bQ1p/pq2pn2/2p5/3P4/P1NB4/1PPB1PPP/R4RK1 w - - 1 16` | Nb5 | g3 | f3 |
| 3 | `2Q5/4r1kp/6p1/1B1R1pK1/5P2/4q3/6PP/8 w - - 4 42` | g3 | Qc4 | Rxf5 |
| 4 | `2Qq1k1r/4bp2/1p2p2p/4rP2/2Rn2pP/P7/1P3PP1/5KNR b - - 3 22` | Re1+ | Nxf5 | Kg7 |
| 5 | `3k3r/2R5/3B3p/2p2bb1/8/2P2K2/1rP5/R7 b - - 3 34` | Rf8 | Rb8 | Bc8 |
| 6 | `1rb1kb1r/p4p1p/2p2n2/3pn3/3Q1p2/1NP1P3/1q2BPPP/R4RK1 b k - 2 15` | Qc2 | Ned7 | Neg4 |
| 7 | `2krr3/5p2/2p2p2/1pN5/3pP1Pp/5Qb1/7q/R1R2K2 b - - 1 39` | Bd6 | d3 | Re6 |
| 8 | `rnb1kb1r/1p3ppp/3pq3/8/2Bp4/1QP5/PP1B1PPP/R2K3R b kq - 2 13` | Qe7 | Qf5 | Qg6 |
| 9 | `2rqkb1r/1p3pp1/p3bn1p/3pp3/4PP1P/P1N1B3/1PPQ2P1/R3KB1R b KQk - 0 13` | Qd6 | Rxc3 | exf4 |
| 10 | `rn2kb2/p3ppp1/3p2p1/2pq3r/2N2B2/8/P1Q2PPP/1R3RK1 b q - 1 16` | Qe6 | Nd7 | e5 |
| 11 | `3r2k1/2r4p/p3p1p1/1p6/6QP/P2B4/1PPq4/1K4R1 b - - 1 28` | Rcc8 | Rxd3 | Kh8 |
| 12 | `6r1/k7/2n4p/Pp1qPQ2/2pPN3/2P3r1/1P1R4/R6K w - - 4 47` | Kh2 | Re1 | Re2 |
| 13 | `rn3rk1/p3Bpp1/2p1p3/7p/Pp6/3P1N2/1P4PP/R2nK2R b KQ - 1 19` | Nxb2 | Re8 | Nxb2 |
| 14 | `rn1q1rk1/4ppb1/b2p1npp/1NpP2N1/P6P/4P3/1P3PP1/R1BQKB1R w KQ - 0 12` | Nxd6 | Nh3 | Nf3 |

These are the evaluation / deep-tactics candidates. Not investigated further: evaluation is frozen by Martin's decision.

## 6. Performance

### 6.1 Profile

Own sampler, symbolized Release build, bench 2000, 16 939 samples. Inclusive time:

- `Board::evaluate` 73.5%
- `Node::quiescence` 88.8%
- `get_king_safety` 24.2% (`get_checks_value` about 10%, `get_queen_safety` 7.1%)
- `get_moves` 10.3%
- `get_long_term_piece_mobility` 7.7%
- `get_pawn_structure` 6.1%
- `add_piece_controls` 5.9%
- `assign_move_flags` 5.3%
- DAG refresh 2.7%
- `make_move` 0.7%

Self time is flat. Top: `add_piece_controls` 5.6%, `get_weak_squares` 3.8%.

### 6.2 Kept (bench signature identical)

- `2cd76db`: checking moves on a scratch board instead of save/restore and a `Board` copy in `get_checks_value`.
- `cf3b066`: walking only friendly pieces, and passing control maps by reference, in blocked-piece detection.
- `5ecaeb2`: skipping king-safety terms multiplied by a zero attacking potential.

### 6.3 Rejected

- Shielding pawns from the pawn bitboard: perf_compare x0.988, below the 1.01 bar. Left on branch `worktree-agent-a908645d3ee95dff1`, commit `824d035`.
- Lazy per-ray `move_may_give_check`: x0.98-1.01.

### 6.4 Before / after

`scripts/perf_compare.ps1`, 5 interleaved rounds pinned on one core, machine loaded by matches.

- bench 2000: 55 902 -> 60 210 nodes/s, x1.067 [1.019-1.090], 5/5 rounds above 1. Signature `dd5bfc678821ad47` on both.
- perft-suite: 72.01 -> 68.55 Mnps (x0.945, 5/5 rounds below). The perft path is not touched by these commits (eval helpers only, per the audit notes). Hypothesis: code layout. Not checked on an idle machine.

### 6.5 Tree mode vs DAG

Search 20 000 iterations, QGD position `r1bq1rk1/pp2bppp/2n1pn2/3p4/2PP4/2N1PN2/PP2BPPP/R2QKB1R w KQ - 0 8`, pinned core.

- DAG: 16.6-17.1 s. Tree mode: 13.0-13.2 s. x1.27 iterations/s.
- With the perf commits: about x1.37 iterations/s in games vs the previous build.

### 6.6 Not reached

A large speedup of the evaluation itself. It is 73% of the time, spread over many 2-6% terms. Next steps are structural (one attack-map computation shared by all terms; incremental evaluation). Each needs its own measured session.

## 7. Audit findings (open, ranked)

1. **Transpositions.** The DAG costs about 90 Elo in games. It was adopted on puzzle counts (+8/5000). Untested hypotheses: shared nodes mix visit statistics of different paths (UCT exploration terms wrong at shared nodes); periodic exact refresh cost (2.7% of time); path-dependent values. Options: drop the DAG from play for good, or redesign. Any change is validated by matches, not puzzles.
2. **Puzzle-driven tuning.** Several defaults were chosen on puzzle counts or self-play (DAG +8/5000; alpha 0.005 "+126 Elo self-play"). Game matches against an external anchor now exist (`scripts/strength_match.py`) and must gate search changes.
3. **Search volume.** About 1 000 iterations per move at 10+0.1; blunders mostly disappear with 20x more. The UCI front end rebuilds the tree from scratch every move (no tree reuse). Reusing the subtree of the played reply is the next search improvement to try. Time horizon 20 moves is a candidate (+3 points, not significant).
4. **Root move choice.** Most visited child. The visit/value split (4.1 of `ENGINE-FIX-0812.md`) remains.
5. **Quiescence ignores quiet threats.** 45% of refutations of decisive blunders are quiet moves.
6. **Evaluation (listed only, frozen).** The 14 positions of 5.3. In the QGD position of 6.5, the engine plays h2h4 after 20 000 iterations in both modes: a sign of evaluation bias (king-side pawn storm terms) to examine with Martin.
7. **Emergency cutoff lines.** Old engines printed many "emergency cutoff" lines (quiescence depth guard) in games. The current engine keeps the depth -4 guard (B-15 pass). Not a measured problem.
8. **GUI.** Time management and the tree/DAG default changed, but the GUI was not driven in this session (no window allowed). Manual check needed.

## 8. Reproduce

Run from the repo root `C:\Users\poiro\Projects\opti_chess`. Engine: `opti_chess/build/windows-release/Release/opti_chess_cli.exe`.

Build and gate (tests + GUI + CLI, then perft, gtest CI set, UCI smoke, bench):

```
scripts\harness.ps1 -Full
```

Old-commit builds: see the usage header of `scripts/old_build_uci_adapter.h`.

Match (Stockfish 17.1, UCI_Elo 1800):

```
python scripts/strength_match.py --engine opti_chess/build/windows-release/Release/opti_chess_cli.exe --stockfish <stockfish.exe> --sf-elo 1800 --tc 10+0.1 --rounds 6 --concurrency 3 --pgn out.pgn
```

Env toggles, set before the match (PowerShell):

```
$env:OPTI_DAG = "1"           # restore the transposition DAG in UCI games
$env:OPTI_NO_DAG = "1"        # force tree mode everywhere
$env:OPTI_MOVES_LEFT = "20"   # time horizon in moves (default 30)
```

Blunders:

```
python scripts/blunder_scan.py --pgn out.pgn --stockfish <stockfish.exe> --depth 12 --csv b.csv
python scripts/blunder_diagnose.py --csv b.csv --stockfish <stockfish.exe> --engine opti_chess/build/windows-release/Release/opti_chess_cli.exe --limit 40
```

Performance (A/B, interleaved, pinned core mask 0x800000):

```
scripts\perf_compare.ps1 -Exes old.exe,new.exe -Rounds 5 -Pin 0x800000
```
