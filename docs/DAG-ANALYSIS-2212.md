# DAG analysis (2026-12-22)

## 1. Summary

- Scope: general analysis of the transposition DAG search (mode g_tt_node_dag, default for the puzzle bench, opt-in for UCI via OPTI_DAG). No fix is decided here; each candidate is behind an experiment switch on branch dev/poiroux/dag-analysis-2212 (commit "chore(dag): add experiment switches for the DAG visit accounting").
- Puzzles NODES-500 seed 42: no candidate changes the score significantly (main 4068/5000, every chi2 < 0.4).
- TIME-100: not conclusive. The machine was shared with a local LLM server; two runs of main gave 3940 and 4000 (chi2 20.7 between them) and the score follows the node total of each run, not the configuration (section 5.2).
- Fine #70 ladder: dropping the visit import (count half) proves mates at S1-S3 and S5 and solves S7 at 5500 iterations instead of 9000; combined with a 4x more frequent exact refresh (count+e256) every step S1-S5 is proven by a mate score. The selection half of the edge-visit fix hurts S4 and S7.
- Why Fine #70 is not solved in milliseconds: section 4.

## 2. Method

- One binary built from main 4b6d67d plus switches (all off = main: each change is gated on g_tt_node_dag and its flag and falls back to the original expression; NODES-500 results are identical as well): OPTI_DAGX_EDGE_COUNT (parent adds 1 per visit through a linked transposition instead of the child's whole count, exploration_diag.cpp:1498), OPTI_DAGX_EDGE_SELECT (selection uses the edge visit count only, exploration_diag.cpp:3489), existing OPTI_DAG_EXACT_EVERY (exact refresh period), OPTI_TIE_RANK, OPTI_NO_DAG (tree mode).
- Puzzles: Puzzle.LichessBenchmark5000, NODES-500 seed 42 and TIME-100, run as two halves of 2500. McNemar with continuity correction against main, significant iff chi2 > 3.84.
- Fine #70 ladder: opti_chess_cli solve, OPTI_SEED=42, up to 100000 iterations, steps S1 (closest to the end) to S7 (the initial position). "Solved at N" = the right move from iteration N and held until the end. "mate" = the root value is a proven mate score. Ladder FENs:
  - S1 `8/8/3p1k2/p2P1p2/P2P1P1K/8/8/8 w - - 20 11` (h4h5)
  - S2 `8/4k3/3p4/p2P1p2/P2P1P2/6K1/8/8 w - - 18 10` (g3h4)
  - S3 `8/3k4/3p4/p2P1p2/P2P1P2/6K1/8/8 b - - 17 9` (black to move, white value >= 50)
  - S4 `8/2k5/3p4/p2P1p2/P2P1P2/4K3/8/8 w - - 14 8` (e3f2 or e3f3)
  - S5 `8/8/1k1p4/p2P1p2/P2P1P2/3K4/8/8 w - - 12 7` (d3e3 or d3e2)
  - S6 `8/2k5/3p4/p2P1p2/P2P1P2/8/3K4/8 w - - 10 6` (d2d3)
  - S7 `8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1` (a1b1, Fine #70, Lasker-Reichhelm 1901)
  The gtest Endgame.Fine70ExactDagSolvesLadder steps S1..S4 are the ladder steps S4..S7.
- Timings in ms were taken under parallel load and are indicative only.

## 3. Defect inventory

| # | Defect | Cause (code) | Measured impact | Proposed order |
|---|---|---|---|---|
| 1 | Visit import through transpositions | Linking an existing child adds child->_iterations to the parent (exploration_diag.cpp:1498): a shared node visited 5000 times from another path makes the parent look explored, UCT starves the line | Ladder: removing it proves mates S1-S3, S5; S7 9000 -> 5500; S4 18000 -> 48500 (worse). Puzzles NODES-500: 4068, chi2 0.12 | 1 (with #2) |
| 2 | Exact refresh cadence | refresh_graph_values (exploration_diag.cpp:672) runs every 1024 iterations, then max(1024, reach/32) (:858, :958), plus once at the end of each outer call; with 500-iteration chunks only the final refresh fires | OPTI_DAG_EXACT_EVERY=256: S4 18000 -> 11500; with #1: S4 14000 with mate, S5 1000 mate. Puzzles NODES-500 4065, chi2 0.16 | 1 (with #1) |
| 3 | Selection on the shared node count | Selection uses max(edge visits, child->_iterations) (exploration_diag.cpp:3489); the edge-visit fix (branch dev/poiroux/dag-work-2212, 1d2e93a) switches it to edge visits | Edge-only selection re-explores shared nodes: S4 90000, S7 25000; repetition descents on S4 26 -> 471. Puzzles 4068, chi2 0.17. The full fix (both halves) turns the gtest red; count+e256, without this half, is red too; select alone was not run in the gtest | Drop |
| 4 | Quiescence nodes not shared | Quiescence nodes are never registered in node_map ("No TT sharing", exploration_diag.cpp:3030) | S7 census at 22333 nodes: 2743 keys present more than once, up to 12 copies of one position; work duplicated, values not shared | 3 |
| 5 | Leaves are heuristic, not proven | Refresh leaves take the quiescence value, partially expanded nodes a static stand-pat floor (refresh_graph_values) | Fine #70 stays at a heuristic +664 at 12000 iterations on main, never a mate score; see section 4 | 2 (needs design) |
| 6 | Twofold repetition draw in search | search_repetition_limit = 2 (exploration_diag.cpp:160); the refresh scores a game-history repetition as a draw | Correct for a blocked ending but a graph value then depends on the path; the PV display loops into repetition. Not measured separately | 5 |
| 7 | Key ignores the 50-move clock below 70 | dag_key (exploration_diag.cpp:75-77) adds a clock term only when halfmove >= DAG_CLOCK_SPLIT = 70; the TT ignores the clock | Positions near the 50-move limit from below share a node with fresh ones; the ladder starts at halfmove 0-20, so not triggered there. Not measured | 6 |
| 8 | Single-slot path value cache | _path_sig (exploration_diag.cpp:386) keeps one path value per node; another path overwrites it | Not measured separately | 7 |
| 9 | Node map eviction | enforce_node_map_cap (exploration_diag.cpp:983) erases one entry in 8 only when the map is full | Not triggered in the measured runs | 8 |
| 10 | Stalemate scored as a quiescence path draw | Stalemate handled as a path draw (around exploration_diag.cpp:3109), which marks nodes as path-dependent | Not measured | 4 |
| 11 | Quiescence node counter not DAG-guarded | The quiescence _nodes update is not guarded for shared nodes | Accounting only. Not measured | 9 |
| 12 | Top-5 bonus tie order | Tied scores take the bonus in hash order (OPTI_TIE_RANK, exploration_diag.cpp:3408) | OPTI_TIE_RANK=1: S7 9000 -> 6500, S6 7000 -> 8000; puzzles 4068, chi2 0.12 | 4 |
| 13 | Edge count gap on re-expansion | Possible missed edge count when explore_new_move re-expands an existing child | Unverified | Verify first |

## 4. Why Fine #70 is not solved in a few milliseconds

In theory, all pawns are blocked, so the game graph reduces to the king positions: 5167 legal positions with all 7 pawns (python-chess count), and a pawn capture decides. A complete retrograde or graph solve over that set is a few thousand nodes, which takes milliseconds.

In practice the DAG is a UCT search with heuristic leaves. A node receives a proven value only when its whole subtree is closed by mates, by captures leading to a won quiescence, or by repetitions. Most leaves keep a quiescence value, so the refresh propagates heuristic numbers (+664 on main at 12000 iterations) and never a mate score.

Coverage is also limited. Main at 8000 iterations has 2720 node_map entries. A census of all nodes at 12000 iterations, quiescence nodes included, found 18204 distinct keys; node_map never holds quiescence nodes, so the two counts measure different sets. The search spends visits on many positions repeatedly.

The cost is about 20-30 microseconds per iteration (profile of a pawn ending: quiescence 42 %, refresh 20 %, selection 19 %). 9000 iterations on S7 take about 220-250 ms on main; count+e256 about 130 ms.

Three defects compound this. Visit import (defect 1) starves the lines that reach a shared node from a second path. Refresh cadence (defect 2) delays the propagation of the values that do exist. Duplicated quiescence nodes (defect 4) waste work.

### 4.1 Measured search dynamics on S7 (added 2026-12-23)

Backup is minimax, not a mean: after each descent, backup_value (call at exploration_diag.cpp:1637, consider_standpat false) sets the parent's value to its best child's value for the path (pick, exploration_diag.cpp:1731-1753). The stand-pat floor applies only in explore_new_move while some moves are still unexpanded and the side to move is not in check (exploration_diag.cpp:1513-1515, :1726-1727). This holds with g_search_value_propagation on, the default (exploration_diag.cpp:56); off, get_best_score_move is used (exploration_diag.cpp:1735). Selection multiplies a softmax of the child values by a top-5 rank bonus (x25, x8, x4, x3, x2, exploration_diag.cpp:3367) and an exploration term (N/n)^gamma (exploration_diag.cpp:3493).

Measured with `OPTI_SOLVE_DIAG=1 OPTI_SOLVE_TRACE=2 OPTI_SEED=42 opti_chess_cli solve`, 500-iteration chunks, 12000 iterations (main) and 8000 (count+e256). "Expanded" = search nodes with _iterations > 0 (set to 1 at expansion); depth = shortest distance from the root in the graph, so it is not directly comparable with the nominal absolve depth. Timings taken with the diag on include the graph walk and are not used.

| | main | count+e256 | absolve (alpha-beta + TT) |
|---|---|---|---|
| First expanded node where Black has one pawn less | between 1001 and 1500, depth 9 | between 501 and 1000, depth 9 | |
| Root value before the switch | +57 to +218 | +47 to +166 | +130 up to depth 20 |
| Kb1 first in front, held to the end of the run | 9000 (value +622) | 5500 (+279), run to 8000 | depth 21, 12 ms cumulative |
| Max expanded depth at the switch | 28 (already 28 at 7500) | 20 (already 20 at 5000) | 21 |
| Expanded nodes at the switch | 3915 | 1512 | 78670 nodes searched, depths 1-21 summed |
| Root visits just before the switch (b2 / a2 / b1) | 3819 / 2419 / 2262 | 2334 / 1358 / 1308 | |

What holds the selection back:
- The early pawn wins at depth 9 are not forced: the minimax backup takes Black's refutation, so the root value stays at the level of a small heuristic edge. The forced pawn win only appears deep: absolve switches to Kb1 at depth 21. Main had expanded to depth 21 at 5000 iterations, 4000 before its switch; count+e256 reached depth 20 at 5000, 500 before; so depth alone is not the trigger; which line got the visits matters (next point). Hypothesis, not measured: the switch comes when the deep win along Kb1 is expanded and propagated by an exact refresh.
- The three root moves transpose into the same subgraph (at the switch each root child has 4 to 7 parents, 1 to 3 at 500 iterations). Their values are identical to the unit for thousands of iterations (main: 204 / 204 / 204 from 6000 to 8500; count+e256: 47 / 47 / 47 at 5000). The softmax then gives no preference; the top-5 bonus goes in hash order (defect 12) and Kb1 gets the fewest root visits on main.
- No prior helps before a pawn is won: the passed-pawn prior (is_passed_push, exploration_diag.cpp:3296-3315) cannot fire while all pawns are blocked; it can only fire in subtrees where a pawn is already won. Before that, only values and visit counts drive the selection.
- Visit import (defect 1) keeps the shared children looking explored: count+e256, which removes it and refreshes 4x more often, reaches the switch with 1512 expanded nodes instead of 3915.
- In node count the MCTS is not behind: 9000 iterations (main) or 5500 (count+e256) against 78670 alpha-beta nodes up to depth 21. The gap is the cost per node: absolve searches about 6.5 M nodes/s, the MCTS about 40000 iterations/s (from the 220-250 ms for 9000 iterations of section 4; quiescence and refresh in every iteration).

What would give milliseconds: a dedicated graph solve for blocked pawn endings (enumerate king positions, retrograde analysis), or proof-number style leaves. That is a design change, not a fix.

## 5. Measurements

### 5.1 NODES-500 seed 42 (McNemar vs main)

| Config | Switches | Solved /5000 | Lost | Gained | chi2 |
|---|---|---|---|---|---|
| main | none | 4068 | - | - | - |
| tree | OPTI_NO_DAG=1 | 4064 | 15 | 11 | 0.35 |
| count | OPTI_DAGX_EDGE_COUNT=1 | 4068 | 4 | 4 | 0.12 |
| select | OPTI_DAGX_EDGE_SELECT=1 | 4068 | 3 | 3 | 0.17 |
| both (edge-visit fix) | both switches | 4068 | 3 | 3 | 0.17 |
| e256 | OPTI_DAG_EXACT_EVERY=256 | 4065 | 14 | 11 | 0.16 |
| tie | OPTI_TIE_RANK=1 | 4068 | 4 | 4 | 0.12 |
| count+e256 | OPTI_DAGX_EDGE_COUNT=1, OPTI_DAG_EXACT_EVERY=256 | 4067 | 15 | 14 | 0.00 |

No difference is significant.

### 5.2 TIME-100

Ten single runs, in the order of the table (first seven on 22/12 evening, last three on 23/12 night), on a machine shared with a local LLM server (not part of this work). The total search nodes per run vary by 60 % with the load, and the score follows the nodes, not the configuration: main itself gives 3940 and 4000 in two runs (chi2 20.7 between them), tie rank gives 4060 and 3951.

| Config | Solved /5000 | Total nodes (M) |
|---|---|---|
| main (run 1) | 3940 | 32.1 |
| tree | 3927 | 34.2 |
| count | 4019 | 44.6 |
| both | 4072 | 52.5 |
| select | 4071 | 52.8 |
| e256 | 4059 | 50.5 |
| tie (run 1) | 4060 | 51.3 |
| main (run 2) | 4000 | 39.6 |
| count+e256 | 3936 | 32.6 |
| tie (run 2) | 3951 | 34.3 |

At similar node totals (about 32-34 M) main, tree, count+e256 and tie are within 3927-3951. No TIME conclusion can be drawn from these runs: the McNemar tests against main are significant in both directions for the same configuration. A valid TIME comparison needs an idle machine and interleaved runs. The time cost of the shorter refresh period is therefore not measured here.

### 5.3 Fine #70 ladder

Cells give the iterations until the move is solved and held to 100000; "no (move)" = not solved, final move; "mate" = proven mate score.

| Config | S1 | S2 | S3 | S4 | S5 | S6 | S7 |
|---|---|---|---|---|---|---|---|
| main | 500 | 1000 | 5000 | 18000 | 5500 | 7000 | 9000 |
| tree | 500 | 1500 | 500 | no (e3e2) | 98500 | no | no (a1a2) |
| count | 500 mate | 1500 mate | 500 mate | 48500 | 500 mate | 5500 | 5500 |
| select | 500 mate | 1000 mate | 500 | 90000 | 5000 | 4500 | 25000 |
| both | 500 mate | 1000 mate | 500 mate | 52000 | 5000 | 4500 | 22500 |
| e256 | 500 | 1000 | 5000 | 11500 | 5500 | 5500 | 10500 |
| e4096 | same as main (only the final refresh fires) | | | | | | |
| tie | 500 mate | 1000 | 500 mate | 17000 | 5500 | 8000 | 6500 |
| count+e256 | 500 mate | 1000 mate | 500 mate | 14000 mate | 1000 mate | 5000 | 5500 |

gtest Endgame.Fine70ExactDagSolvesLadder: main green; both (edge-visit fix) red at its S1 (ladder S4); e256 alone: green, same gtest solved_at as main at gtest steps S1-S4 = ladder S4-S7 (18000, 1000, 7000, 9000; the gtest S2 value differs from the CLI ladder S5 value because the gtest runs its own parameters); count+e256: red, ladder S4 plays e3d3 after 20000 iterations (S5 500, S6 5500, S7 5500). The gtest calls grogros_zero in 500-iteration chunks with its own parameters and picks the most explored child, while the ladder uses the solve CLI: count+e256 proves S4 at 14000 in the CLI but not within the gtest budget. Any candidate that keeps the count half must therefore pass this test before a merge; the test is not to be changed.

## 6. Proposed correction order

1. Count half of the edge-visit fix together with a shorter refresh period (count+e256): best ladder, puzzles unchanged at NODES-500. Not mergeable yet: it turns Endgame.Fine70ExactDagSolvesLadder red at ladder S4 (section 5.3), so the S4 slowdown of the count half (48500 alone) must be understood first. Still to measure: TIME cost on an idle machine (the refresh is 20 % of a pawn-ending profile and runs 4x more often) and a DAG vs tree match.
2. Drop the selection half (edge-only selection).
3. Tie rank (OPTI_TIE_RANK) as a cheap follow-up, separately measured.
4. Stalemate scoring and quiescence node sharing (defects 10, 4).
5. Design work for proven leaves in blocked endings (defect 5), the real path to a millisecond Fine #70.
6. Remaining items (6-9, 11, 13): verify, measure, fix only on evidence.

## 7. Not measured

- Elo in games for any candidate.
- Defects 6-11 and 13 individually.
- TIME runs on an idle machine.
