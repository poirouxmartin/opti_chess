# Engine weak points, 2026-12-09

Branch: `dev/poiroux/engine-weak-0912` (local, not pushed, not merged). Follows `docs/ENGINE-FIX-0812.md` section 4.

## 1. Cleanup

- Worktrees removed: `C:\tmp\fond-1911`, `C:\tmp\opti_chess-integ-2311`, `C:\tmp\optichess-revue` (all clean).
- Local branches deleted (all in `git branch --merged main`): `dev/poiroux/{ab-1711, dag-exact, engine-fix-0812, english-1911, fine70-exact-dag, fond-1911, integ-2311, opti-pass-2411, revue-2026-10, tests-determinism-1911}`.
  - `fine70-exact-dag` was 3 commits ahead of its remote. Those commits are in `main` (`git rev-list --count main..dev/poiroux/fine70-exact-dag` = 0, tip is an ancestor of `main`), so it was deleted with `-D`. Its remote branch is kept.
- Archive branches and remote branches untouched.
- Untracked `build/gui_audit/` (GUI audit screenshots and log slices) and `.playwright-mcp/` (Playwright logs) deleted and added to `.gitignore`.

## 2. Strength match script

`scripts/strength_match.py` (python-chess): `opti_chess_cli uci` against Stockfish with `UCI_LimitStrength`.

- 25 opening lines, each played with both colours, `--rounds` passes.
- Clocks kept by the script (wall time around each `go`), loss on time when a clock goes negative.
- Draws claimed by python-chess rules; `--max-plies` adjudicates a draw.
- Prints W/D/L, score, Elo estimate with a 95 % interval, terminations; `--pgn` saves the games.

```
python scripts/strength_match.py --engine opti_chess/build/windows-release/Release/opti_chess_cli.exe --stockfish <stockfish.exe> --sf-elo 1800 --tc 10+0.1 --rounds 4 --concurrency 8 --pgn C:/tmp/match.pgn
```

Settings used below: Stockfish 17.1 (`chess-spike/stockfish/stockfish/stockfish-windows-x86-64-avx2.exe`; Stockfish 19 from 2026-12-08 is not on this machine), `UCI_Elo 1800`, 10 s + 0.1 s, 200 games per run. Matches are time based: two runs compare only under the same machine load.

## 3. Changes

### 3.1 B-15: no stand pat in check (4.3)

`Node::quiescence` (`exploration_diag.cpp`):

- The stand-pat beta cutoff applied in check with a 500 margin (`stand_pat >= beta + 500` returned `beta` without searching an evasion). It now applies only out of check.
- Delta pruning could skip evasions against the static eval. It is now skipped in check.
- Kept: the depth -4 emergency cutoff still returns the static eval in check (recursion bound).

Test `Quiescence.NoStandPatCutoffInCheck`: `7k/7p/6p1/8/8/2Q5/4nPPP/RR4K1 w - - 0 1`, White in check from a knight forking king and queen. Window 600 below the static eval. Red before the fix (returned `beta` = 2106), green after.

### 3.2 UCI time allocation (4.6)

`uci_go_budget` (`uci.cpp`):

- `movestogo` is honoured: clock / (movestogo + 2), at most 30 moves.
- The budget never exceeds half of the clock left after a 50 ms lag margin. Before, `winc/2` or the 50 ms floor alone could exceed a short clock (example: 1 s left, 3 s increment gave 1.53 s).
- Unchanged, because `Uci.GoBudgetPrecedence` pins them: `wtime/30 + winc/2`, 50 ms floor, 10 s cap. The 10 s cap wastes time at long time controls (15 min: 30 s per move would be the formula). Changing it means changing that test: decision for Martin.

Test `Uci.GoBudgetFitsTheClock` (short clock with a large increment, 30 ms left, movestogo 5).

### 3.3 GUI time management (4.4)

- `time_to_play_move(my_time, my_increment, k)` (`board_display.cpp`) adds 3/4 of the increment. It used 2 % of the clock and ignored the increment.
- New `max_time_for_move`: a tenth of the clock plus that increment, at most half of the clock (was a tenth of the clock).
- The time-to-iterations conversion (`gui.cpp`, both the snapshot gate and the full decision) assumed 5000 iterations/s; the engine runs about 2500 (`gui_assumed_ips`). Moves overran their budget by up to 65 %.

Test `TimeManagement.GuiBudgetUsesIncrement`.

GUI drive (`scripts/gui_drive.ps1`, CTRL+G, J, CTRL+H, P): the process stays alive and logs no TIMEOUT/CRITICAL, but CTRL+G starts no search in this session (no `iter=` line). The baseline GUI (`main` 025d58c) fails the same way with the same script, so the synthetic keys do not reach the GUI here. Play with a clock in the GUI is not verified by hand.

## 4. Measurements

### 4.1 Strength vs Stockfish 1800, 10 s + 0.1 s

| Run | Binary | Load | Result | Score | Elo vs SF1800 (95 % CI) |
|-----|--------|------|--------|-------|--------------------------|
| A | main 025d58c | match alone, 8 games at a time | +54 =42 -104 | 37.5 % | -89 (-134 .. -46) |
| B | B-15 only | 8 games + 2 puzzle runs | +64 =36 -100 | 41.0 % | -63 (-109 .. -20) |
| C | main 025d58c | C and D together, 4 games each | +66 =33 -101 | 41.2 % | -61 (-107 .. -18) |
| D | final (B-15 + time) | C and D together, 4 games each | +67 =40 -93 | 43.5 % | -45 (-90 .. -2) |

- Same-load comparison C vs D: +2.3 points, about +16 Elo. Pooled (A+C vs B+D, 400 games each): 39.4 % vs 42.3 %, about +20 Elo. Not significant: the standard error of the difference is about 3.4 points.
- No loss on time in any run (800 games).
- Level: about 1720-1760 Elo at this time control, consistent with the 2026-12-08 estimate.

### 4.2 Puzzles

`Puzzle.LichessBenchmark5000`, `NODES-500`, `SEED-42`:

- main 4024/5000, B-15 4036/5000.
- McNemar: 18 lost, 30 gained, chi2 = 2.52 (not significant, threshold 3.84). 43 puzzles with a different move.
- Nodes per puzzle +12 % (9601 -> 10794), wall time +14 % (1070 s -> 1222 s).

### 4.3 Speed and signature

`opti_chess_cli bench 2000`, idle machine, single runs:

| Binary | Nodes | ms | nodes/s | Signature |
|--------|-------|----|---------|-----------|
| main 025d58c | 676 561 | 10 787 | 62 720 | `d15ff8d87b39ef8b` |
| final | 723 371 | 11 720 | 61 721 | `dd5bfc678821ad47` |

- The signature changes (expected: B-15 searches evasions). The 8 best moves are the same.
- Cost: +6.9 % nodes and +8.6 % time at equal iterations. Speed per node is unchanged. No speed optimisation was kept: none was measured as a win in this session.

### 4.4 Harness

`scripts/harness.ps1 -NoBuild -Full` on the final build: ALL OK. perft-suite 7/7 (54.2 Mnps), gtest CI set 182/182 (179 + 3 new tests), UCI smoke OK, bench signature `dd5bfc678821ad47`.

## 5. Open findings of ENGINE-FIX-0812 section 4

- 4.1 Visit/value split at the root (`r2nkb1r/p1pb1pp1/5n2/1pqBp1N1/3pPP2/1PP2QpP/P2P2P1/R1B2R1K b kq - 1 16`): with B-15 the engine plays `Nxd5` from about 1400 iterations (`opti_chess_cli search 2000`); `main` still plays `Bxh3` at 2000. Around the 300 ms budget (about 750 iterations) the B-15 build still alternates (`Bxh3` at 600 and 1200 iterations, `Nxd5` at 800 and 1000). No change to root move selection: the split comes from too few iterations, not from a scoring bug seen in this position. Open.
- 4.2 Quiet threats missed by quiescence (`r3kb1r/p1q2ppp/2P1pn2/1Qn1p3/8/2N5/PPP2PPP/R1B1KB1R w KQkq - 3 11`): unchanged, both binaries play `Bd3` at 5000 iterations. `...Rb8` is a quiet move that traps the queen; quiescence searches only captures, checks and promotions, and the static eval does not score a trapped queen. A fix needs a trapped/attacked-piece eval term or quiet-threat moves in quiescence, both in the hot path (eval is over 50 % of the time): needs its own gated experiment. Open.
- 4.3 B-15: fixed (3.1).
- 4.4 GUI time management: fixed (3.3), not verified by hand.
- 4.5 Non-determinism under load: not reproduced. `opti_chess_cli search 20000` on the 4.2 position, twice while matches and puzzle runs loaded the machine: identical output (`f1d3` at 10 000, `a2a3` at 20 000, same node and board counts). The 2026-12-08 observation compared different stopping points or a stale binary (hypothesis).
- 4.6 UCI time allocation: fixed within the pinned test values (3.2); the 10 s cap stays.

## 6. Commits

- `chore: ignore GUI audit captures and Playwright logs`
- `test: add a reproducible strength match script against Stockfish`
- `fix(time): keep UCI budgets inside the clock and count the GUI increment`
- `fix(quiescence): no stand pat while in check (B-15)`
- `docs: report the 2026-12-09 engine weak-point pass`
