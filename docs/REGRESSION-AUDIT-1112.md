# Regression audit, 2026-12-11

Branch `dev/poiroux/regression-audit-1112` (from main `d64e299`). Trigger: the latest
build plays weakly, a move takes a long time to appear in the GUI after a long think,
the search looks unstable (missed tactics, eval flipping). Measure first, fix only the
GUI freeze.

"Current" below is main `d64e299` (no release tag or GitHub release exists; the newest
exe in `builds/` is `Grogros_Chess_20260731.exe`).

## 1. Strength across versions (P1392)

Method: each build plays Stockfish 17.1 at `UCI_Elo 1800`, 10+0.1, 50 games per round,
3 rounds, concurrency 2, BelowNormal priority (`scripts/strength_match.py`, same
openings for every engine). Old GUI-only commits were made UCI-capable with an adapter
`main.cpp` (search in chunks of 10 iterations, stop on the UCI clock):

| Build | Commit | Date | Note |
|---|---|---|---|
| may2023 | `ceca8eb` | 2023-05-16 | Board API; promotions are always to a queen |
| dec2024 | `e11fe02` | 2024-12-04 | built from source (no 2024 exe in `builds/`); `#include <ranges>` added to compile |
| jul2025 | `4ff4667` | 2025-07-14 | |
| dec2025 | `aeef7ef` | 2025-12 | same adapter as `scripts/old_build_uci_adapter.h` |
| current | `d64e299` | 2026-12 | native UCI (`opti_chess_cli uci`) |

Totals counted from the game files (2026-12-25):

| Build | Games | Score | Elo vs SF1800 [95% CI] |
|---|---|---|---|
| current `d64e299` | 150 | 63.7% | +97 [+47, +152] |
| dec2024 | 150 | 52.0% | +14 [-35, +64] |
| dec2025 | 150 | 46.0% | -28 [-79, +22] |
| may2023 | 150 | 40.0% | -70 [-126, -19] |
| jul2025 | 100 | 30.0% | -147 [-222, -84] |

jul2025: the games of its first round were not saved, only rounds 2 and 3 count. The
current build is the strongest of the five: no strength regression against the old ones.

## 2. Puzzle suites (P1395)

- Harness on main `d64e299`: perft-suite 7/7, gtest CI set 187/187, bench signature
  `4e665a246af0ecc5` (751,779 nodes). The CI puzzle suites (Tactical, Mate, Strategic,
  Defensive, Evaluation, Endgame) are part of that set and pass.
- `Puzzle.LichessBenchmark5000` NODES-500 SEED-42 on `d64e299`: **4069/5000 (81.4%)**,
  identical to the reference in `docs/ROOT-CHOICE.md` (4069). No puzzle regression
  since that reference.

Cross-version puzzles: every 12th puzzle of `tests/lichess_5000.txt` (417), each
engine over UCI at `go movetime 500`, first move must match. McNemar vs current,
significant iff chi2 > 3.84:

| Build | Solved | Current only | Old only | chi2 |
|---|---|---|---|---|
| may2023 | 322 | 59 | 16 | 23.5, current better |
| dec2024 | 361 | 23 | 19 | 0.2, same |
| jul2025 | 342 | 36 | 13 | 9.9, current better |
| dec2025 | 356 | 25 | 16 | 1.6, same |
| current | 365 | | | |

No puzzle regression: the current build is the best of the five, significantly ahead
of 2023 and July 2025, level with December 2024 and December 2025.

## 3. GUI: the played move appears late (P1393), fixed

Cause (measured): `GUI::play_move_keep` reset and recycled every non-played root subtree
on the UI thread before the move was shown. Cost about 0.5 us per node in tree mode and
1.5 us in DAG mode (`Node::reset(true)` builds hash sets and runs the cycle collection
per subtree). After a long think the arena holds up to about 1.77M nodes: 0.5 s to
several seconds of frozen UI, on top of `stop_compute`.

Fix (`471c2e4`): the UI thread only detaches the dropped subtrees (`DeferredFree`,
`exploration.h`); `compute_worker` frees them under `_tree_mutex` before its next
search. Rendering reads the snapshot and never takes `_tree_mutex`, so the drain does
not freeze the screen. In DAG mode the drain also sweeps nodes the live root no longer
reaches (cycles spanning several dropped subtrees); this closes a leak of about 530k
nodes per played move that the per-subtree reset left behind.

Test `GuiMovePerf.RecycleAfterLongThinkIsFast` (30,000 iterations, red first in
`dfe5a59`):

| Mode | UI work before | UI work after | Worker drain | Arenas reclaimed |
|---|---|---|---|---|
| tree | 540 ms | 4.6 ms | 505 ms | yes |
| DAG | 1.1-1.3 s | 4.6 ms | 1212 ms | yes |

Not verified: driving the real GUI window. The window could not take the foreground
(another app held it), so the keystrokes went elsewhere; the check was done headless.

Residual: if the user plays a move during the worker drain (up to about 1.2 s right
after the engine moves), that move waits for the drain.

## 4. Unstable thinking (P1394)

Method: `opti_chess_cli search 20000 <FEN>` with `OPTI_SEARCH_STEPS=50` (one line every
400 iterations) on 40 Lichess puzzles (every 125th of `tests/lichess_5000.txt`). Each
line now also prints the GUI header value (deep value of `get_best_score_move`, the
rule of `TreeSnapshot::display_evaluation`, `gui.h:361`), the root expansion and the
root static value. Instability = a sign flip of at least 200 cp or a step of at least
300 cp between two consecutive lines (values clipped to +-2000).

| Tree mode, 40 positions | Sign flip | Step >= 300 cp |
|---|---|---|
| after the first 10% (2000 iterations) | 1 | 3 |
| whole search (first lines included) | 2 | 8 |

| DAG mode, same 40 positions | Sign flip | Step >= 300 cp |
|---|---|---|
| after the first 10% | 2 | 3 |
| whole search | 3 | 9 |

DAG mode adds late flips: `lichess_00R8C` flips twice after 15,600 iterations
(+478 at the start, -354 at the end; tree mode ends at +18 without a flip).

Reading:

- With a fixed iteration budget the searched value is stable once the search has about
  2000 iterations (about 1.3 s at the measured 1500 iterations/s). The header value is
  the same as the root value: the header rule is not the cause.
- The swings are concentrated in the first 2000 iterations of each search, and every
  search starts cold (TT and `node_map` cleared on every move, finding 8). In the GUI
  that is "one value, then the opposite a second later" on each new move.
- The root is fully expanded after a few dozen iterations (37/37 at 1000 iterations),
  so the static-value floor of `gui.cpp:2401` only acts at the very start.
- GUI-only defect, verified: a deadline or stop abort inside the quiescence of a
  freshly expanded node keeps a partial bound as the node's exact value (finding 1).
  Red test `DebugProbe.AbortedLeafValue`: 24 forced aborts on 4 positions, 15 root
  children keep a wrong value, 12 of them by at least 200 cp, up to 1100 cp
  (Kiwipete: +46 instead of -451). UCI never sets `g_search_deadline`
  (`cli.cpp:561` stops between chunks), so matches and NODES puzzles do not see it; the
  GUI worker does on every timed move (`gui.cpp:1813`) and on every stop, and the kept
  subtree carries the wrong value into the next search.
- Missed tactics: findings 2 and 3 (starved refutations, expensive unpruned
  quiescence) reduce the effective depth; not measured separately here.

## 5. Algorithm and data-structure review (P1396)

Two read-only reviews (search/eval, data structures) plus my own reads. Ranked by
expected impact on play. "Read" = cited from code, not measured.

Search and evaluation:

1. Aborted quiescence values are stored as exact (verified, red test
   `DebugProbe.AbortedLeafValue`, section 4). On abort, `Node::quiescence`
   returns `alpha`, a partial bound (`exploration_diag.cpp:2842-2846`); the expansion
   path stores it as the child's deep value, keeps the requested quiescence depth and
   sets `_fully_explored` (`exploration_diag.cpp:1331-1354`), with no abort check. The
   GUI worker ends every engine move on a deadline abort (`gui.cpp:1813`) and
   `play_move_keep` keeps the played subtree, so each move can carry one wrong leaf
   into the next search. Proposed fix (not applied, it changes the iteration
   protocol): when the abort flag is set after the leaf quiescence, undo the
   expansion (drop the child, skip the backup) instead of publishing the bound; then
   measure with a GUI-like TIME benchmark, since NODES and UCI runs never hit it.
2. Refuted-looking moves are starved: `OPTI_AVG_CAP` and `OPTI_TRUST_PRIOR` are off by
   default (`exploration_diag.cpp:57`, `:87`, `:3671`). `get_node_score` has no
   exploration term (about `:3678`), so a move whose first leaves look bad is almost
   never revisited: matches "basic tactics missed" when the refutation of the
   refutation is a quiet move.
3. Quiescence is expensive and barely pruned: delta margin 500 and check value 500 make
   delta pruning nearly inactive, there is no SEE, quiet checks are generated down to
   depth >= 8. Kiwipete bench: 173 nodes per iteration (2001 iterations, 345,816
   nodes, 8.4 s). Fewer iterations per second means a shallower tree at equal time.
4. Quiescence children are re-searched when they are later expanded as tree nodes.
5. Stand-pat is used as a floor on partially expanded nodes.
6. The passed-pawn prior defaults to 5.0 while its comment says it is off.
7. The value backup itself is a correct minimax (checked).

Data structures:

8. The worker clears the TT and `node_map` on every played move (`reset_buffers`,
   `gui.cpp` `play_move_keep`): each move starts cold apart from the kept subtree.
9. `Node::reset` cost: per-call `unordered_set`s plus an arena scan for the cycle
   collection (the GUI freeze of section 3; still paid, now on the worker).
10. DAG link liveness is checked with `_is_active` only: a recycled slot reused for
    another position can be linked. Fixed by `2a45350` on `dev/poiroux/dag-default`,
    not on main.
11. Two full arenas plus one malloc per Board at init (slow start, large footprint).
12. `_zobrist_key` goes stale when a move is made without `add_to_history`.
13. The eval cache generation is never bumped.
14. `Board::copy_data(full=false)` copies `_got_moves` but not `_moves`.
15. The TT key ignores the half-move clock (50-move draws can be mixed up).
16. `Node::_parent_refs` and `_parent_moves` are declared but never filled.
17. Freeing from another thread pushed onto the free list of a foreign arena (removed
    for the played-move path by section 3).

## 6. Not done

- Status of the findings of section 5 on `dddd549`, stability and puzzles measured
  again, the wait of a move played during the worker drain, and the lost game:
  `docs/THREATS-2512.md`.
