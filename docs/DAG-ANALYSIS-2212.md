# DAG analysis (2026-12-22)

## 1. Summary

- Scope: general analysis of the transposition DAG search (mode g_tt_node_dag, default for the puzzle bench, opt-in for UCI via OPTI_DAG at the time, default everywhere since 2026-12-25). No fix is decided here; each candidate is behind an experiment switch on branch dev/poiroux/dag-analysis-2212 (commit "chore(dag): add experiment switches for the DAG visit accounting").
- Puzzles NODES-500 seed 42: no candidate changes the score significantly (main 4068/5000, every chi2 < 0.4).
- TIME-100: not conclusive. The machine was shared with a local LLM server; two runs of main gave 3940 and 4000 (chi2 20.7 between them) and the score follows the node total of each run, not the configuration (section 5.2).
- Fine #70 ladder, strict criterion of 2026-12-24 (section 2): main finds Kb1 at 13500 iterations (665 ms), +868 against +49 for the best other move; before that, from about 9000, Kb1 was already first but Kb2 and Ka2 sat at +204, which does not count. Dropping the visit import together with a 4x more frequent exact refresh (count+e256) finds every step S1-S7 within 6000 iterations (S7: 6000, 121 ms, +440 against 0). The selection half of the edge-visit fix hurts S4 and S7. Tree mode fails S4-S7 at 100000 iterations.
- Why Fine #70 is not solved in milliseconds: section 4.
- Decision of 2026-12-24: count+e256 is adopted as the default DAG search (section 8). Elsewhere in this document "main" means the engine before that change, except in sections 9 and 10.
- DAG vs tree match (section 9): over 1600 games DAG mode scores 46.4 %, -25 Elo (95 % CI -38 to -11), before the fix of section 10.
- Cause and fix (section 10): at equal iterations the DAG plays as well as the tree (400 endgames, 0 Elo, -25 to +25); it was slower, 21 to 25 % more time in endgames. With the fix (7 to 14 %) a new match of 1600 games gives DAG mode 52.2 %, +15 Elo (95 % CI +2 to +28).
- Decision of 2026-12-25 (Martin): the DAG is the default in UCI games and in the GUI (section 10.6).

## 2. Method

- One binary built from main 4b6d67d plus switches (all off = main: each change is gated on g_tt_node_dag and its flag and falls back to the original expression; NODES-500 results are identical as well): OPTI_DAGX_EDGE_COUNT (parent adds 1 per visit through a linked transposition instead of the child's whole count, exploration_diag.cpp:1498), OPTI_DAGX_EDGE_SELECT (selection uses the edge visit count only, exploration_diag.cpp:3489), existing OPTI_DAG_EXACT_EVERY (exact refresh period), OPTI_TIE_RANK, OPTI_NO_DAG (tree mode).
- Puzzles: Puzzle.LichessBenchmark5000, NODES-500 seed 42 and TIME-100, run as two halves of 2500. McNemar with continuity correction against main, significant iff chi2 > 3.84.
- Fine #70 ladder: opti_chess_cli solve, OPTI_SEED=42, up to 100000 iterations, steps S1 (closest to the end) to S7 (the initial position). "Found at N" (strict criterion, Martin 2026-12-24, replaces "right move from N" used before): at every 500-iteration checkpoint from N to the end, every legal root move is expanded, the most explored root move is a winning move valued >= +400 and every other non-winning root move is valued below +200, so the engine holds no drawing move as winning. At S7 the only winning move is Kb1, so Kb1 >= +400 and every other move < +200. At S1-S6 the winning moves are those Stockfish 17.1 finds winning (20 s, MultiPV 8; rule confirmed on 2026-12-24, can be changed): other mating moves may exceed +400, moves Stockfish holds as drawn must stay below +200. At S3 Black is to move and every Black move is mated: found = White's value >= +400 after every Black move. Ladder FENs and Stockfish winning moves:
  - S1 `8/8/3p1k2/p2P1p2/P2P1P1K/8/8/8 w - - 20 11` (h4h5; g3, h3 draw)
  - S2 `8/4k3/3p4/p2P1p2/P2P1P2/6K1/8/8 w - - 18 10` (g3h4; all others draw)
  - S3 `8/3k4/3p4/p2P1p2/P2P1P2/6K1/8/8 b - - 17 9` (black to move, every move loses)
  - S4 `8/2k5/3p4/p2P1p2/P2P1P2/4K3/8/8 w - - 14 8` (e3f3, e3f2, e3d3; e3d2, e3e2 draw)
  - S5 `8/8/1k1p4/p2P1p2/P2P1P2/3K4/8/8 w - - 12 7` (d3e3, d3e2, d3c4, d3d2, d3c2; d3c3 draws)
  - S6 `8/2k5/3p4/p2P1p2/P2P1P2/8/3K4/8 w - - 10 6` (d2d3, d2d1; the six others draw)
  - S7 `8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1` (a1b1 only, mate in 32; a1a2, a1b2 draw; Fine #70, Lasker-Reichhelm 1901)
  The gtest Endgame.Fine70ExactDagSolvesLadder steps S1..S4 are the ladder steps S4..S7.
- Timings in ms were taken under parallel load and are indicative only.

## 3. Defect inventory

| # | Defect | Cause (code) | Measured impact | Proposed order |
|---|---|---|---|---|
| 1 | Visit import through transpositions | Linking an existing child adds child->_iterations to the parent (exploration_diag.cpp:1498): a shared node visited 5000 times from another path makes the parent look explored, UCT starves the line | Ladder, strict criterion (section 5.3): removing it finds S7 at 5500 instead of 13500, S3 at 3500 instead of 6000, S4 6000 instead of 6500. Puzzles NODES-500: 4068, chi2 0.12 | 1 (with #2) |
| 2 | Exact refresh cadence | refresh_graph_values (exploration_diag.cpp:672) runs every 1024 iterations, then max(1024, reach/32) (:858, :958), plus once at the end of each outer call; with 500-iteration chunks only the final refresh fires | OPTI_DAG_EXACT_EVERY=256 alone: S4 6000, S7 not found (Kb1 >= +551 from 10500 but Kb2/Ka2 at +206 at the end); with #1 (count+e256): every step found within 6000, S7 6000. Puzzles NODES-500 4065, chi2 0.16 | 1 (with #1) |
| 3 | Selection on the shared node count | Selection uses max(edge visits, child->_iterations) (exploration_diag.cpp:3489); the edge-visit fix (branch dev/poiroux/dag-work-2212, 1d2e93a) switches it to edge visits | Edge-only selection re-explores shared nodes: strict ladder S4 13000, S7 25000; repetition descents on S4 26 -> 471. Puzzles 4068, chi2 0.17. The full fix (both halves) turns the gtest red; count+e256, without this half, is red too; select alone was not run in the gtest | Drop |
| 4 | Quiescence nodes not shared | Quiescence nodes are never registered in node_map ("No TT sharing", exploration_diag.cpp:3030) | S7 census at 22333 nodes: 2743 keys present more than once, up to 12 copies of one position; work duplicated, values not shared | 3 |
| 5 | Leaves are heuristic, not proven | Refresh leaves take the quiescence value, partially expanded nodes a static stand-pat floor (refresh_graph_values) | Fine #70 stays at a heuristic +664 at 12000 iterations on main, never a mate score; see section 4 | 2 (needs design) |
| 6 | Twofold repetition draw in search | search_repetition_limit = 2 (exploration_diag.cpp:160); the refresh scores a game-history repetition as a draw | Correct for a blocked ending but a graph value then depends on the path; the PV display loops into repetition. Not measured separately | 5 |
| 7 | Key ignores the 50-move clock below 70 | dag_key (exploration_diag.cpp:75-77) adds a clock term only when halfmove >= DAG_CLOCK_SPLIT = 70; the TT ignores the clock | Positions near the 50-move limit from below share a node with fresh ones; the ladder starts at halfmove 0-20, so not triggered there. Not measured | 6 |
| 8 | Single-slot path value cache | _path_sig (exploration_diag.cpp:386) keeps one path value per node; another path overwrites it | Not measured separately | 7 |
| 9 | Node map eviction | enforce_node_map_cap (exploration_diag.cpp:983) erases one entry in 8 only when the map is full | Not triggered in the measured runs | 8 |
| 10 | Stalemate scored as a quiescence path draw | Stalemate handled as a path draw (around exploration_diag.cpp:3109), which marks nodes as path-dependent | Not measured | 4 |
| 11 | Quiescence node counter not DAG-guarded | The quiescence _nodes update is not guarded for shared nodes | Accounting only. Not measured | 9 |
| 12 | Top-5 bonus tie order | Tied scores take the bonus in hash order (OPTI_TIE_RANK, exploration_diag.cpp:3408) | OPTI_TIE_RANK=1, strict ladder: S7 13500 -> 6500 (best other +197, just below the limit), S6 7000 -> 8500; puzzles 4068, chi2 0.12 | 4 |
| 13 | Edge count gap on re-expansion | Possible missed edge count when explore_new_move re-expands an existing child | Unverified | Verify first |

## 4. Why Fine #70 is not solved in a few milliseconds

In theory, all pawns are blocked, so the game graph reduces to the king positions: 5167 legal positions with all 7 pawns (python-chess count), and a pawn capture decides. A complete retrograde or graph solve over that set is a few thousand nodes, which takes milliseconds.

In practice the DAG is a UCT search with heuristic leaves. A node receives a proven value only when its whole subtree is closed by mates, by captures leading to a won quiescence, or by repetitions. Most leaves keep a quiescence value, so the refresh propagates heuristic numbers (+664 on main at 12000 iterations) and never a mate score.

Coverage is also limited. Main at 8000 iterations has 2720 node_map entries. A census of all nodes at 12000 iterations, quiescence nodes included, found 18204 distinct keys; node_map never holds quiescence nodes, so the two counts measure different sets. The search spends visits on many positions repeatedly.

The cost is about 20-30 microseconds per iteration (profile of a pawn ending: quiescence 42 %, refresh 20 %, selection 19 %). 9000 iterations on S7 take about 220-250 ms on main. Under the strict criterion main finds S7 at 13500 iterations in 665 ms, count+e256 at 6000 in 121 ms (section 5.3).

Three defects compound this. Visit import (defect 1) starves the lines that reach a shared node from a second path. Refresh cadence (defect 2) delays the propagation of the values that do exist. Duplicated quiescence nodes (defect 4) waste work.

### 4.1 Measured search dynamics on S7 (added 2026-12-23)

Backup is minimax, not a mean: after each descent, backup_value (call at exploration_diag.cpp:1637, consider_standpat false) sets the parent's value to its best child's value for the path (pick, exploration_diag.cpp:1731-1753). The stand-pat floor applies only in explore_new_move while some moves are still unexpanded and the side to move is not in check (exploration_diag.cpp:1513-1515, :1726-1727). This holds with g_search_value_propagation on, the default (exploration_diag.cpp:56); off, get_best_score_move is used (exploration_diag.cpp:1735). Selection multiplies a softmax of the child values by a top-5 rank bonus (x25, x8, x4, x3, x2, exploration_diag.cpp:3367) and an exploration term (N/n)^gamma (exploration_diag.cpp:3493).

Measured with `OPTI_SOLVE_DIAG=1 OPTI_SOLVE_TRACE=2 OPTI_SEED=42 opti_chess_cli solve`, 500-iteration chunks, 12000 iterations (main) and 8000 (count+e256). "Expanded" = search nodes with _iterations > 0 (set to 1 at expansion); depth = shortest distance from the root in the graph, so it is not directly comparable with the nominal absolve depth. Timings taken with the diag on include the graph walk and are not used.

| | main | count+e256 | absolve (alpha-beta + TT) |
|---|---|---|---|
| First expanded node where Black has one pawn less | between 1001 and 1500, depth 9 | between 501 and 1000, depth 9 | |
| Root value before the switch | +57 to +218 | +47 to +166 | +130 up to depth 20 |
| Kb1 first in front, held to the end of the run (most explored move only; not "found" under the strict criterion) | 9000 (value +622, Kb2/Ka2 at +204) | 5500 (+279), run to 8000 | depth 21, 12 ms cumulative |
| Kb1 found, strict criterion (Kb1 >= +400, others < +200), separate run to 100000 | 13500 (+868, best other +49), 665 ms, max expanded depth 40 | 6000 (+440, best other 0), 121 ms, max expanded depth 22 | |
| Max expanded depth at the switch | 28 (already 28 at 7500) | 20 (already 20 at 5000) | 21 |
| Expanded nodes at the switch | 3915 | 1512 | 78670 nodes searched, depths 1-21 summed |
| Root visits just before the switch (b2 / a2 / b1) | 3819 / 2419 / 2262 | 2334 / 1358 / 1308 | |

What holds the selection back:
- The early pawn wins at depth 9 are not forced: the minimax backup takes Black's refutation, so the root value stays at the level of a small heuristic edge. The forced pawn win only appears deep: absolve switches to Kb1 at depth 21. Main had expanded to depth 21 at 5000 iterations, 4000 before its switch; count+e256 reached depth 20 at 5000, 500 before; so depth alone is not the trigger; which line got the visits matters (next point). Hypothesis, not measured: the switch comes when the deep win along Kb1 is expanded and propagated by an exact refresh.
- The three root moves transpose into the same subgraph (at the switch each root child has 4 to 7 parents, 1 to 3 at 500 iterations). Their values are identical to the unit for thousands of iterations (main: 204 / 204 / 204 from 6000 to 8500; count+e256: 47 / 47 / 47 at 5000). The softmax then gives no preference; the top-5 bonus goes in hash order (defect 12) and Kb1 gets the fewest root visits on main.
- No prior helps before a pawn is won: the passed-pawn prior (is_passed_push, exploration_diag.cpp:3296-3315) cannot fire while all pawns are blocked; it can only fire in subtrees where a pawn is already won. Before that, only values and visit counts drive the selection.
- Visit import (defect 1) keeps the shared children looking explored: count+e256, which removes it and refreshes 4x more often, reaches the switch with 1512 expanded nodes instead of 3915.
- In node count the MCTS is not behind: 13500 iterations (main) or 6000 (count+e256) to find Kb1 under the strict criterion, against 78670 alpha-beta nodes up to depth 21. The gap is the cost per node: absolve searches about 6.5 M nodes/s, the MCTS about 20000-40000 iterations/s (220-250 ms for 9000 iterations, 665 ms for 13500 on main: the cost per iteration grows with the graph; quiescence and refresh in every iteration).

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

Strict criterion (section 2), re-measured on 2026-12-24 with `opti_chess_cli solve 100000 <winners> 400 <fen>`, OPTI_SEED=42, 500-iteration chunks. Each cell: iterations at which the step is found and stays found to 100000 / ms to reach it / value of the played winning move / best value among the non-winning moves / max expanded depth at that point. S3: White's minimum value over Black's moves (Black has no non-winning move). "not found (move value)" = the criterion never holds to the end; final most explored move and its value. The ms come from runs without diag; the depth from a separate OPTI_SOLVE_DIAG=1 run stopped at N. Values like 97100000 at the end are proven mate scores.

| Config | S1 | S2 | S3 | S4 | S5 | S6 | S7 |
|---|---|---|---|---|---|---|---|
| main | 500 / 6 / +439 / +98 / 13 | 1000 / 10 / +414 / +126 / 11 | 6000 / 107 / +520 / - / 16 | 6500 / 119 / +419 / +191 / 19 | 7000 / 118 / +477 / +42 / 25 | 7000 / 151 / +440 / +54 / 18 | 13500 / 665 / +868 / +49 / 40 |
| tree | 76500 / 630 / +437 / +110 / 23 | 88500 / 723 / +475 / +129 / 23 | 47500 / 302 / +437 / - / 15 | not found (e3e2 +136) | not found (d3e3 +169) | not found (d2c1 +190) | not found (a1a2 +186) |
| count | 500 / 9 / +412 / +98 / 13 | 1500 / 22 / +448 / +135 / 13 | 3500 / 39 / +420 / - / 15 | 6000 / 82 / +412 / +182 / 17 | 6500 / 131 / +401 / +101 / 19 | 7000 / 131 / +454 / 0 / 19 | 5500 / 89 / +401 / 0 / 21 |
| select | 500 / 4 / +439 / +98 / 13 | 1500 / 17 / +508 / +147 / 15 | 5500 / 92 / +420 / - / 15 | 13000 / 592 / +461 / 0 / 33 | 6500 / 179 / +422 / +93 / 19 | 7000 / 174 / +410 / 0 / 19 | 25000 / 3371 / +789 / 0 / 46 |
| both | 2000 / 29 / +436 / +119 / 16 | 1500 / 18 / +508 / +147 / 15 | 5500 / 79 / +420 / - / 15 | 13000 / 782 / +566 / 0 / 36 | 6500 / 187 / +422 / +93 / 19 | 7000 / 162 / +410 / 0 / 19 | 22500 / 1781 / +909 / 0 / 40 |
| e256 | 500 / 4 / +435 / +98 / 13 | 1000 / 9 / +403 / +129 / 11 | 6500 / 114 / +494 / - / 16 | 6000 / 349 / +474 / +39 / 16 | 6000 / 115 / +446 / +64 / 21 | 7000 / 128 / +526 / +126 / 21 | not found (a1b1 +1355, Kb2/Ka2 +206 at the end; Kb1 >= +551 from 10500) |
| tie | 500 / 6 / +435 / +98 / 13 | 2000 / 23 / +570 / +130 / 15 | 8000 / 123 / +469 / - / 17 | 6500 / 79 / +539 / +121 / 19 | 6500 / 89 / +551 / +66 / 21 | 8500 / 171 / +622 / 0 / 21 | 6500 / 135 / +438 / +197 / 23 |
| count+e256 | 500 / 6 / +435 / +98 / 13 | 1500 / 18 / +483 / +117 / 15 | 3500 / 39 / +489 / - / 14 | 5500 / 117 / +434 / +159 / 18 | 6000 / 101 / +444 / 0 / 19 | 5500 / 78 / +424 / +119 / 17 | 6000 / 121 / +440 / 0 / 22 |

Main S7: Kb1 is the most explored move from about 9000 iterations (the former "solved at 9000"), but Kb2 and Ka2 stay at +204 until about 13000, so under the strict rule it is found at 13500 only. For reference absolve (alpha-beta + TT) finds Kb1 at depth 21 in 12 ms (78670 nodes). The previous ladder table (criterion "right move held", 2026-12-22/23) is superseded by this one; numbers quoted from it elsewhere (docs/BENCHMARKS.md, docs/fond-1911.md, docs/DAG_EXACT_VERIFICATION.md, docs/tests-determinism-1911.md, docs/AB-1711.md, opti_chess/BUGFIXES.md) used the older criterion and are historical.

gtests under the strict criterion (helper fine70_found, opti_chess/tests/unit_test.cpp): Endgame.Fine70LadderEasySteps and Endgame.Fine70ExactDagSolvesLadder green on main (gtest solved_at at ladder S4-S7: 6500, 7000, 7000, 13500; S7 a1b1 +1259, best other +118 at 40000) and green with count+e256 (6000, 6500, 7000, 5500; S4 plays e3d3, a Stockfish winning move, +684 against +182). Under the former test (expected moves e3f2/e3f3 only) count+e256 was red at S4 for playing e3d3. Puzzle.OFFvsDAG_Endgame (manual DAG vs tree bench, 5000/50000/250000 iterations): tree 6/18 (S1, S2 only; S4-S7 fail at every budget, best value +185), DAG 13/18, 6/6 at 250000 (S7 Kb1 +1093 against +139).

## 6. Proposed correction order

1. DONE 2026-12-24 (section 8). Count half of the edge-visit fix together with a shorter refresh period (count+e256): best strict ladder (every step within 6000 iterations, S7 in 121 ms against 665 ms on main), puzzles unchanged at NODES-500, Fine #70 gtests green under the strict criterion. The DAG vs tree match is in section 9 (DAG mode about 25 Elo weaker), the cause and the fix in section 10.
2. DONE 2026-12-24: selection half (edge-only selection) dropped.
3. Tie rank (OPTI_TIE_RANK) as a cheap follow-up, separately measured.
4. Stalemate scoring and quiescence node sharing (defects 10, 4).
5. Design work for proven leaves in blocked endings (defect 5), the real path to a millisecond Fine #70.
6. Remaining items (6-9, 11, 13): verify, measure, fix only on evidence.

## 7. Not measured

- Elo in games for the candidates other than count+e256.
- Defects 6-11 and 13 individually.
- TIME runs on an idle machine.

## 8. Adopted change (2026-12-24)

- A parent counts one visit when it links an existing shared child (Node::explore_new_move). The refresh period is `max(256, reach/32)` instead of `max(1024, reach/32)` (dag_refresh_period, used by grogros_zero and by the GUI worker, which had its own copy of the old value). It equals the measured fixed 256 up to 8192 reachable nodes and caps the cost above.
- The switches OPTI_DAGX_EDGE_COUNT and OPTI_DAGX_EDGE_SELECT are removed; commit 1fb6503 is the last one with them. Tree mode, the UCI default, is unchanged.
- Ladder: every step gives the iterations and values of the count+e256 row of section 5.3 (S7 found at 6000, +440 against 0).
- Puzzles NODES-500 seed 42: 4067/5000, as count+e256 in section 5.1.
- Time for the same number of iterations, new/old, median of 4 interleaved runs, after 2000 and 10000 iterations: middlegame 1.06 and 1.10, Kiwipete 1.03 and 1.09, rook ending 1.01 and 1.31, Fine #70 1.09 and 0.90.
- Match new vs old, both in DAG mode (OPTI_DAG=1), 2+0.02, 400 games: +166 =67 -167, 49.9 %, -1 Elo (95 % CI -32 to +30). No measurable gain or loss in games.
- Known limit: the first refresh of each call comes after 256 iterations whatever the graph size, so callers that re-enter a large tree in chunks of 256 iterations or more pay one extra refresh per chunk (`solve`).

## 9. DAG vs tree match (2026-12-24)

Setup: main f4a3ce1, one binary (CI build) on both sides, DAG side with OPTI_DAG=1, tree side with the defaults. 3 s + 0.03 s per move, one thread per engine, 4 games at once, each start position played with both colours. 400 openings (10 plies of near-best random moves, at most 60 cp for either side) and 400 endgames (from Stockfish self-play, at most 20 points of non-pawn material in total, at most 250 cp for either side), all generated with Stockfish 17 at depth 14. The number of games (1600) was fixed in advance. The pair of games from one position is one sample for the margin.

| Set | Games | DAG wins / draws / losses | DAG score | Elo (95 % CI) | z |
|---|---|---|---|---|---|
| Openings | 800 | 314 / 122 / 364 | 46.9 % | -22 (-43 to -1) | -2.1 |
| Endgames | 800 | 258 / 220 / 322 | 46.0 % | -28 (-45 to -11) | -3.2 |
| All | 1600 | 572 / 342 / 686 | 46.4 % | -25 (-38 to -11) | -3.6 |

DAG mode is weaker than tree mode at this time control. The endgame set alone shows it clearly; the openings result is close to the edge of its margin.

Time per move: both sides use the same clock, so the time per move is equal and the cost of the DAG appears as fewer nodes.

| Set | ms per move, DAG / tree | Nodes per move, DAG / tree | Nodes per second |
|---|---|---|---|
| Openings | 72.8 / 72.1 | 6058 / 6515 | -8 % |
| Endgames | 86.1 / 85.9 | 8161 / 9362 | -13 % |

(Superseded by section 10.2: the best of 2 runs is measured with a warm evaluation cache.) Time for the same number of iterations, measured separately after the match with OPTI_SEED=42 (one search at a time, modes interleaved, best of 2 runs, geometric mean of the DAG/tree ratio per position, 95 % CI):

| Set | 500 iterations (60 positions) | 5000 iterations (24 positions) |
|---|---|---|
| Openings | 1.07 (1.03 to 1.12) | 1.04 (1.01 to 1.08) |
| Endgames | 1.16 (1.09 to 1.23) | 1.32 (1.27 to 1.38) |

Notes and limits:

- 38 games ended on time (22 lost by DAG, 16 by tree), 34 of them between games 201 and 600. The machine was shared with other work; a temporary load is a likely cause but was not verified. Without the pairs that contain such a game (1544 games left): openings -19 (-39 to +2), endgames -29 (-47 to -12), all -24 (-38 to -10). The openings result alone is then not significant.
- No illegal move, and no game reached the 400-ply limit.
- How much of the loss comes from the lower speed and how much from the choice of moves was not measured. A match at equal iterations would separate the two (done in section 10).
- One fast time control only. The better Fine #70 ladder in DAG mode (section 5.3) concerns blocked pawn endings and does not contradict this result.
- No engine change and no change of default follow from this match: tree mode stays the UCI default.

## 10. Cause of the gap and fix (2026-12-24, branch dev/poiroux/dag-gap-2412)

Question left open by section 9: is the DAG weaker because it is slower, or because it chooses worse moves?

### 10.1 Same number of iterations: the choice of moves is not the cause

At the section 9 time control a move gets about 700 iterations from an opening start and about 2000 from an endgame start. These budgets are used below, so speed plays no part.

- Move quality, 1200 endgame positions, 2000 iterations, each move scored by Stockfish 17 at depth 14 (expected points lost per move, x1000): tree 20.6, DAG 19.5, paired difference +1.1 +- 1.3 (standard error) in favour of the DAG. 16 % of the moves differ.
- Move quality, 2200 positions of all phases, 700 iterations: tree 33.8, DAG 33.5, difference +0.4 +- 0.5. 5 % of the moves differ.
- Match, endgame starts, 2000 iterations per move, engine of section 9: 400 games, +151 =98 -151, 50.0 %, 0 Elo (95 % CI -25 to +25).

Variants of the DAG search, same 1200 endgames and 2000 iterations. None differs from the others or from the tree by more than the noise (difference to the tree, standard error 1.0 to 1.3):

| Variant | Loss | Difference to the tree |
|---|---|---|
| DAG of section 9 | 19.5 | +1.1 |
| Unexpanded nodes as leaves (adopted, 10.3) | 19.7 | +0.9 |
| same, refresh every 64 iterations instead of 256 | 19.7 | +0.9 |
| same, refresh copies the whole evaluation (WDL included) of the node that gives the value | 19.1 | +1.4 |
| same, a repetition links the existing node instead of a private copy | 19.8 | +0.7 |
| same, selection on edge visits only | 19.6 | +0.9 |
| same, root choice on the visits of the node instead of the edge | 19.7 | +0.9 |
| no refresh at all | 20.1 | +0.4 |

### 10.2 Same number of iterations: the DAG was slower

Time measured by replaying games of the endgame match (every second ply up to ply 70, 2000 iterations, games interleaved between the engines), so that the evaluation cache is as warm as in play. Two sets of 8 games, tree = 1, 95 % margin over the games:

| Engine | Set 1 | Set 2 |
|---|---|---|
| Tree | 1.00 | 1.00 |
| DAG of section 9 | 1.25 (+- 0.04) | 1.21 (+- 0.06) |
| DAG with the fix | 1.14 (+- 0.04) | 1.07 (+- 0.04) |

Correction to section 9: its table of times at equal iterations keeps the best of 2 runs of the same position. The second run finds the evaluation cache already filled by the first, about three times faster than a new position, so that table does not describe a game. The nodes per second of section 9 come from the games and stand.

Where the extra time went (cycle counters, same replay):

- The refresh walked the whole graph, quiescence nodes included, through a hash table of node addresses. Quiescence nodes are most of the graph, belong to one parent and never change after their creation.
- Every selection and every backup looked up each child in the hash table of the path history, to detect repetitions. Nearly every lookup answers no.
- What remains after the fix is mostly not waste. The tree searches a transposition again and gets its quiescence from the transposition table at once; the DAG links the existing node and spends its iterations on other positions. For the same iterations it runs 14 % more quiescence work on new positions. The refresh is down to about 1 % of the time.

### 10.3 Fix

- `refresh_graph_values`: a node never expanded by the search (`_iterations <= 1`) is a leaf with its own quiescence value; the quiescence nodes below it are not walked. The node number is kept in the node instead of a hash table, and the child maps are read once instead of three times.
- Repetition test: a 1024-slot counter filter on the low bits of the keys of the search history. An empty slot answers "not in the history" without a hash lookup.
- The filter and the numbering alone give the same moves, node counts and scores as the DAG of section 9 (80 of 80 searches). The leaf rule changes some searches, because the refresh no longer recomputes quiescence values that the quiescence had already settled; the move quality is unchanged (10.1).
- Tree mode: same moves and node counts (same `bench` signature 957df3cd2f59a9c9, 80 of 80 searches identical).

### 10.4 Checks

- Harness steps run one by one (harness.ps1 stops every opti_chess process of the machine): CI gtest set 200/200, perft-suite 7/7, UCI session as expected, `bench` exit 0. New test GraphGame.RefreshTakesUnexpandedNodesAsLeaves. No existing test was changed.
- `bench 2000` signature in DAG mode: cec795c719099c2b before, 05621b5e60302572 after.
- Fine #70, strict criterion: every step S1-S7 found at the same iteration with the same values as the count+e256 row of section 5.3. S7: Kb1 +440, every other move at most 0, at 6000 iterations, held to 100000.
- Puzzles NODES-500 seed 42: 4070/5000 (4067 before).
- Not run: the GUI by hand. Its worker uses the same refresh and the same cadence function.

### 10.5 DAG vs tree match with the fix

Same conditions as section 9 (one binary on both sides, DAG side with OPTI_DAG=1, 3 s + 0.03 s, one thread, each start with both colours, 1600 games fixed in advance) with two differences: 2 games at once instead of 4, and new start positions. 400 openings (plies 10 to 23 of Stockfish self-play with near-best random moves, at most 250 cp) and 400 endgames (middlegames of Stockfish self-play with equal pieces of both sides removed, at most 20 points of non-pawn material, then 6 near-best plies, at most 250 cp).

| Set | Games | DAG wins / draws / losses | DAG score | Elo (95 % CI) | z |
|---|---|---|---|---|---|
| Openings | 800 | 356 / 128 / 316 | 52.5 % | +17 (-2 to +37) | 1.8 |
| Endgames | 800 | 307 / 216 / 277 | 51.9 % | +13 (-4 to +31) | 1.5 |
| All | 1600 | 663 / 344 / 593 | 52.2 % | +15 (+2 to +28) | 2.3 |

Time per move 78.3 ms on both sides. No loss on time, no illegal move.

Reading:

- The gap of section 9 (-25, -38 to -11) is closed: DAG mode is no longer weaker than tree mode at this time control. The lower bound (+2) is close to zero, so "at least equal" is safe, "stronger" is likely but not established for each set alone.
- The change between the two matches (about 40 Elo) is more than the speed gain alone would suggest. The start positions and the load of the machine differ, and both results carry a margin; no direct match between the old and the new DAG was played.
- One fast time control. At 20000 iterations per move (6 endgames, cold cache) the DAG with the fix still needs more time than the tree, 1.27 against 1.41 before; longer time controls were not played.
- Tree mode was still the UCI default for this match. The change of default is section 10.6.

### 10.6 DAG as the default (2026-12-25)

Martin decided to merge the fix and to make the DAG the default.

- UCI `go` no longer turns the DAG off: a plain `opti_chess_cli uci` plays exactly as the DAG side of the match of 10.5 (the OPTI_DAG=1 binary). OPTI_DAG is no longer read. `OPTI_NO_DAG=1` gives the tree.
- GUI: starts in DAG mode, key `O` toggles.
- `bench`, `search`, `solve` and the puzzle tests already used the DAG: same signature 05621b5e60302572.
- Checks on this change: CI gtest set 201/201 (new test Uci.GamesUseTheDagByDefault), perft-suite 7/7, UCI session as expected. Plain UCI at 6000 iterations plays Kb1 on Fine #70 (+432, Kb2 and Ka2 at 0: strict criterion met); with `OPTI_NO_DAG=1` it plays Kb2 (`bench 2000` signature 957df3cd2f59a9c9, the tree of 10.3).
- GUI driven with simulated keys on a hidden desktop: analysis start and stop, four moves played during analysis, switch to the tree and back, normal exit; no crash. One defect found, not caused by the DAG (same in tree mode, present since 2026-09-06): CTRL-P (puzzle run) blocks, because `run_puzzle_headless` holds `_tree_mutex` while it waits for the worker that needs it. Fixed on 2026-12-25: the mutex is released before the wait (test GuiPuzzle.PuzzleRunSearchesAndReturns).
- Fine #70 by size of the search calls (each call ends with an exact refresh). One call of N, as UCI `go nodes N`: Kb1 +236 and best other +91 at 5000, +432 and 0 at 6000, then +521 to +689 and 0 at each budget tried from 7000 to 50000. Repeated calls of 100, 250, 500, 1000, 2000 or 3000 iterations: criterion met at 6000 and held to 30000 (best other at most +142 at 6000). Calls of 600 are the exception: at 6000 Kb2 is still the most visited move, Kb1 +479, Kb2 and Ka2 +217; met from 6600.
- Not measured: time controls longer than 3 s + 0.03 s, where the DAG needs more time per iteration (10.5).
