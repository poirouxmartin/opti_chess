# DAG in play: diagnosis, fix and measurement (2026-12-10)

Branch: `dev/poiroux/dag-play-1012` (local, from `main` f19e49e). Local commits only, not pushed.
Follows `docs/ENGINE-AUDIT-1012.md`.

## 1. Summary

- Goal: make the transposition DAG work in games (important for endgames) and measure it against tree mode.
- Root cause of the about -90 Elo DAG gap: the timed search re-solved the whole graph after every iteration. Fixed.
- After the fix the gap is -19 Elo pooled on 912 endgame games (z = -2.14). The agreed rule is not met.
- Decision: tree mode stays the default in UCI and GUI. The DAG is available with `OPTI_DAG=1` (UCI) or GUI key O.

## 2. Goal and decision rule

- Martin asked for the DAG to work in games and to measure it against tree mode over at least 300 games, with no Elo loss expected, especially in endgames.
- Rule agreed before the pooled result: the DAG becomes the default only if the pooled endgame result shows no significant loss (|z| < 2 and point estimate within about -10 Elo) and openings stay non-significant.

## 3. Root cause (see `docs/ENGINE-AUDIT-1012.md`)

- PuzzleRunner TIME mode (all UCI games) called `Node::grogros_zero` with one iteration per call (`puzzle.cpp`, TIME branch). The separate-trees worker loop did the same.
- In DAG mode every outermost `grogros_zero` call ends with a full `refresh_graph_values` (walk of the whole reachable graph, then `solve_graph_game`, `exploration_diag.cpp`, "Final exact refresh").
- A timed DAG search therefore re-solved the whole graph after every iteration. Test `Uci.RunnerTimeModeRefreshesDagPeriodically` measured 400 refreshes in a 0.5 s search instead of about 1.
- Bench and puzzles use NODES mode (one call), which is why their numbers never showed it.
- Measured: 3 s UCI search on the Ruy Lopez position, DAG root node count 20,774 before the fix vs 119,003 after (about 5.7x more search). Tree mode unchanged: 129,184 vs 127,831.

## 4. Changes

| Commit | Change |
|---|---|
| `ebe1f2c` | `fix(search)`: TIME mode runs one `grogros_zero` call bounded by `max_time` and the abort flag. Same for separate-trees workers. Tree behaviour unchanged. Adds `g_dag_refresh_count` and test `Uci.RunnerTimeModeRefreshesDagPeriodically` (red before the fix: 400 refreshes, limit 10). |
| `08a57c2` | `fix(gui)`: the GUI worker searches in batches of 100 iterations, so it refreshed the graph every 100 iterations. New flag `g_dag_skip_final_refresh` lets the worker skip the end-of-call refresh until `max(1024, reach/32)` iterations have passed (the in-call cadence). Test `Uci.DagFinalRefreshCanBeDeferred`. Not exercised in the GUI itself (no window allowed in this session). |
| `0abf296` | `test`: `scripts/move_quality.py` (fixed-node move quality scored by Stockfish 17.1 depth 14 centipawn loss, paired compare) and `strength_match.py --fens` (start positions from a FEN file). |

Defaults unchanged: UCI and GUI still play in tree mode. `OPTI_DAG=1` (UCI) or GUI key O enables the DAG.

## 5. Measurements

### 5.1 Game setup

- Stockfish 17.1, `UCI_LimitStrength`, `UCI_Elo 1800`, 10+0.1.
- Same binary for both modes. Both modes run at the same time (same load).
- Endgame series: 228 balanced endgame positions (non-pawn material of both sides <= 20, |Stockfish eval| <= 250 cp at depth 12), taken from Stockfish self-play. Each played with both colours.
- Paired difference: same start position and colour.

### 5.2 Results

Score vs SF1800; Elo vs SF1800.

| Series | Games per mode | Tree | DAG | DAG - tree (paired) |
|---|---|---|---|---|
| Openings (25 lines x 2 colours x 6) | 300 | 56.7% (+47, CI +13..+82) | 55.2% (+36, CI +1..+72) | -1.5 ± 3.3 pts, -11 Elo [-56..+36], z = -0.46 |
| Endgames series 1 | 456 | 61.1% (+78) | 58.2% (+58) | -2.9 ± 1.8 pts, -21 Elo, z = -1.60 |
| Endgames series 2 | 456 | 62.1% (+85) | 59.5% (+67) | -2.5 ± 1.8 pts, -18 Elo, z = -1.43 |
| Endgames pooled | 912 | 61.6% | 58.9% | -2.7 ± 1.3 pts, -19 Elo [-37..-2], z = -2.14 |

- Before the fix (audit, same opening setup): tree 57.7% vs DAG 45.2%, about -90 Elo.
- No time forfeit and no illegal move in any series.

### 5.3 Fixed-iteration move quality

Stockfish depth-14 centipawn loss, same positions, fixed iterations.

| Set | Iterations | Tree mean loss | DAG mean loss | Same move | Paired diff |
|---|---|---|---|---|---|
| 784 mixed positions | 1000 | 37.1 cp | 37.1 cp | 772/784 | +0.0 ± 0.1 cp |
| 228 endgames | 10000 | 23.2 cp | 20.4 cp | 160/228 | -2.8 ± 1.7 cp (z = -1.63) |

- Endgames: in favour of the DAG, not significant.

### 5.4 Speed

- Interleaved per position, idle machine, `go nodes 3000`, 40 endgame positions x 2.
- Tree 9,748 it/s; DAG 9,011 it/s (-7.6%); DAG without periodic refresh (`OPTI_DAG_EXACT_EVERY=100000000`) 9,220 it/s.
- Non-interleaved runs varied by ±15% with machine load. Not used.

### 5.5 Validation

- Harness ALL OK after each commit: perft 7/7, gtest 185/185 (CI set), UCI smoke, bench signature `dd5bfc678821ad47` unchanged.

## 6. Decision

- Pooled endgames: -19 Elo, z = -2.14. The agreed rule (|z| < 2) is not met.
- Tree mode stays the default in UCI and GUI.
- The DAG is no longer broken: the gap went from about -90 Elo to about -11 Elo (openings) and -19 Elo (endgames pooled).
- Not significant in openings (z = -0.46). Significant at the pooled endgame level only.

## 7. What remains

- Speed cost explains the remaining gap (hypothesis, not isolated by a run). At equal iterations the DAG is as good (mixed) or slightly better (endgames at 10k iterations), but it runs about 7.6% fewer iterations per second.
- Game budgets are about 2,000-3,000 iterations per move at 10+0.1, where transpositions help little.
- Cost split:
  - periodic refresh: about 2% (DAG vs DAG without periodic refresh, section 5.4);
  - the rest, from code reading (not profiled): per-iteration DAG path bookkeeping (`position_history_count` lookups for repetition checks, `path_child_eval` called several times per child in `pick_random_child`, `get_move_scores` and `backup_value`, `node_map` lookups).
- Candidate: compute `path_child_eval` once per child per selection step.
- The DAG benefit should grow with longer searches (GUI analysis, longer time controls). A match at a longer time control (e.g. 60+0.6) would test that. Not run.
- GUI cadence change (`08a57c2`) not tested in a window. Required before any GUI hand-off: launch, CTRL-G, CTRL-H/P, check `opti_chess_debug.log`.
- Only one opponent (Stockfish UCI_Elo 1800) and one time control (10+0.1) were tested.

## 8. Follow-up: endgame gap (branch `dev/poiroux/dag-endgame-1012`)

Context: Martin merged `dev/poiroux/dag-play-1012` into main (pushed, `27ee523`) and asked to close the -19 Elo endgame gap.

### 8.1 Is the gap in move choice or in speed?

- New position set: 316 balanced endgames from Stockfish self-play (seeds 11-14), independent from the 228 used in section 5.
- Fixed 2500 iterations (game-like budget), Stockfish depth 14 loss: tree 26.5 cp, DAG 24.0 cp, paired -2.5 ± 1.5 cp (z = -1.62, DAG better, not significant), same move 271/316.
- Speed, interleaved, `go nodes 3000`, 40 endgames x 2: tree 8,226 it/s, DAG 7,703 it/s (-6.4%).
- Probe build with all path evaluations disabled (`path_child_eval` returning nothing): 7,654 it/s. The path bookkeeping is not the cost.
- Periodic refresh is about 2% (section 5.4). The rest is not identified. Hypothesis: DAG iterations descend deeper through shared subtrees.
- Skipping the final refresh of a timed search (it runs after the deadline): DAG search volume at 0.3 s per move 2,064,592 nodes vs 2,099,306 with it, within noise. Not kept.

### 8.2 Endgame match on the new positions

- Same setup as section 5 (Stockfish 17.1 UCI_Elo 1800, 10+0.1, main binary `27ee523`, both modes at the same time).

| Series | Games per mode | Tree | DAG | DAG - tree (paired) |
|---|---|---|---|---|
| New endgames (316 x 2 colours) | 632 | 61.9% | 61.3% (+80 vs SF1800, CI +61..+100) | -0.6 ± 1.5 pts, -5 Elo [-26..+18], z = -0.41 |
| Both position sets (old set counted once, inverse-variance weights) | 1088 distinct start/colour pairs | | | -1.5 ± 1.2 pts, -11 Elo [-27..+6], z = -1.29 |

- The two series of section 5 replayed the same 228 positions, so they were not independent. The pooled z = -2.14 overstated the evidence. On new positions the gap is -5 Elo and not significant.

### 8.3 Change

- Commit `fix(search): never link a DAG child to a node_map entry holding another position`.
- Cause: `node_map` is keyed by `dag_key` (Zobrist plus the half-move clock from 70 half-moves on), but `recycle_detached_node` erases by the raw Zobrist key. A recycled slot could stay registered and, once reused for another position, be linked as the child of an unrelated move.
- Fix: the link now checks the position.
- Test `Uci.DagNodeMapEntryOfAnotherPositionIsNotLinked`: red before the fix (the decoy node was linked).
- Only reachable when arenas fill and nodes are recycled (long GUI analyses). No effect expected in 10+0.1 games.

### 8.4 Status

- Defaults unchanged (tree in UCI and GUI, DAG with `OPTI_DAG=1` or key `O`).
- Measured DAG vs tree in endgames: -5 Elo on new positions, -11 Elo combined, neither significant.
- At equal iterations the DAG plays slightly better endgame moves; it runs about 6% fewer iterations per second.
- Switching the default is Martin's decision. The earlier rule asked for a point estimate within about -10 Elo; combined is -11, new set alone -5.
