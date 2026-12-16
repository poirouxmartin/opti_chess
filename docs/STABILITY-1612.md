# Stability pass, 2026-12-16

Branch `dev/poiroux/stability-1612`, from `dev/poiroux/regression-audit-1112` (`ec3ac2c`:
GUI freeze fix `471c2e4`, audit `docs/REGRESSION-AUDIT-1112.md`). Goal (card 1327): fix bugs
and global errors across all algorithms, each fix with a test, no puzzle regression, Elo check.

## Fixes

| Commit | Bug | Test (red first) |
|---|---|---|
| `0aa2cd1` (cherry-pick of `2a45350`) | DAG: a recycled node slot reused for another position could be linked through `node_map` (audit finding 10) | `uci_test.cpp`, from the original commit |
| fix 1 | A deadline abort inside a leaf quiescence stored a partial bound as the exact child value and marked it fully explored (audit finding 1). UCI `go` (TIME mode, `puzzle.cpp` deadline) and the GUI worker both hit it. Now the fresh child is freed (an existing one gets its value back) and no backup runs; quiescence never cuts, stores in the TT or propagates a score cut short | `Search.AbortedLeafValueNotPublished` (was `DebugProbe.AbortedLeafValue`, red: 15 wrong children up to 1100 cp; now 0/408) |
| fix 2 | UCI answered `bestmove 0000` (forfeit) when the root is a claimable draw: halfmove clock >= 100 or third repetition. The root is now searched as the position before the claim (`uci_reopen_claimable_draw`) | `Uci.ClaimableDrawRootStillGetsAMove` |
| fix 3 | With `OPTI_THREADS=2`, a TIME budget that ends before any thread finishes an iteration gave a null move (`0000`). `PuzzleRunner::run` falls back to an 8-node search | `Uci.ShortTimeBudgetAlwaysGivesALegalMove` (red: 30/30 null at 2 ms) |
| guard | NODES search after an aborted TIME search still iterates | `Uci.NodesSearchIgnoresAStaleAbortFlag` (passes on the current code) |

Fixes 2 and 3 were found by a UCI fuzz run: random game positions with history, odd
clocks (60-99), budgets from 1 node to a 30 s clock; checks legal move, no crash, no
overrun.

| Fuzz | Before | After |
|---|---|---|
| tree, 1 thread, 300 positions | 1 forfeit (clock 141) | 0 |
| tree, 2 threads, 200 positions | 18 forfeits | 0 |
| DAG, 2 threads, 200 positions | 17 forfeits | 0 |

## Checked, no runtime bug

Audit findings 12-15: no reader of the stale `_moves` after `copy_data(full=false)` (12, 14),
no Evaluator is modified after construction, so the never-bumped eval cache generation is
harmless (13), the quiescence TT key without the clock is moot (the fortress term reads
the root clock and the TT is cleared per search) (15). GUI: the timed move path skips a null
move (`gui.cpp:2725`) and the play keys check `children_count() > 0`.

## Measurements

- Harness: perft 7/7, gtest CI set 191/191, bench signature `4e665a246af0ecc5` (same as
  main `d64e299`: NODES search unchanged).
- `Puzzle.LichessBenchmark5000` NODES-500 SEED-42: 4069/5000 (81.4%), equal to the reference.
- Speed (`perf_compare.ps1`, 3 rounds, one core): bench x1.049, perft x1.013 vs main.
- Elo vs Stockfish 17.1 `UCI_Elo 1800`, 10+0.1, 2 games at a time per engine, same load:

| Engine | Games | Score | Elo vs SF1800 [95% CI] |
|---|---|---|---|
| main `d64e299` | 543 | 62.7% | about +90 [+57..+130] per batch |
| this branch | 539 | 58.9% | about +63 [+23..+102] per batch |

Difference -27 Elo, z = 1.45: not significant, and not yet within the -10 Elo rule. The
second batch was stopped at about 240 games (machine kept light). At fixed nodes both
binaries play identically; in TIME mode they differ only by the last aborted expansion and
by positions with a clock >= 100, so noise is the likely reading. A further 600+ games per
engine would settle it.

## Remains

- Elo difference above: needs more games.
- Audit findings 2-5 (starved refutations, expensive quiescence, quiet threats): strength
  work, not bugs; each needs its own match.
- Cold start each move (TT and `node_map` cleared per played move, finding 8): early value
  swings in the first ~2000 iterations.
- DAG endgame gap vs tree (card 1249): open.
