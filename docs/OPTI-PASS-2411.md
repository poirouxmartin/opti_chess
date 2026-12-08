# Optimisation and transposition pass, 2026-11-24

## Summary

- Branch `dev/poiroux/opti-pass-2411`, created from `main` fa3125b (= origin/main). Local commits only, nothing pushed.
- Transposition fixes: quiescence and the DAG no longer store or share path-dependent repetition draws.
- Bench signature changes (bench position 2 only). Puzzle score unchanged within noise.
- Speed: +1.8 % nodes/s on bench 2000 from two kept optimisations. The profile is flat; the large optimisations were not reached in this pass.
- Gtest CI set 176/176, perft-suite 7/7, UCI smoke OK.

## Branch state and merges

- All dev branches are already contained in main fa3125b: ab-1711, dag-exact, english-1911, fine70-exact-dag, fond-1911, revue-2026-10, tests-determinism-1911, integ-2311. Nothing to merge.
- Not merged, because they are archives:
  - `feature/tt-main-search` (104 commits, May 2026 TT saga). Main was reset away from it on 2026-05-24.
  - `backup/main-local-20260905` (71 commits, backup).
  - Both are kept (Martin, 2026-11-24: "docs only, delete nothing").
- Commits on this branch:
  - `82598fe` fix(search): keep path-local repetition draws out of the TT and the DAG
  - `dfcf00a` perf(eval): reuse per-thread scratch boards in check and queen safety terms
  - `8c14e32` perf(eval): generate each side's move list once per evaluation
  - `0f14601` test: remove the temporary leak census test
  - One docs commit: this report, AGENTS.md, docs/AUDIT.md, docs/ARCHITECTURE.md
  - `d91e65f` fix(search): flag leaves with a quiescence path draw for the TT and shared publish (also holds the shared-claim guard)
  - `4ba6cf6` fix(shared): release shared-tree claims on every exit (test Search.SharedTreeFourThreadsSane)
  - One docs commit for this update

- Archives (Martin, 2026-11-24, first "integrate everything, then delete", then "docs only, delete nothing"): backup/main-local-20260905 had all 71 commits already in main; feature/tt-main-search had 54 commits not in main: its 17 design notes and an index of the 54 commits are imported in docs/archive/2026-05-tt-main-search/ (ee5eb8f); its May code (attempts on exploration.cpp, abandoned on 2026-05-24 and superseded by the exact DAG) is not ported. Both branches are also saved in the verified bundle C:/Users/poiro/Documents/opti_chess-archives/opti_chess-archives-2026-11-24.bundle. They had been deleted on the first answer, then were restored from that bundle on the second (same tips 987bbb4 and 2fff765, feature/tt-main-search pushed back to GitHub).

## Transposition fixes

Scope, per Martin ("oui les deux"): the MCTS transposition DAG and the quiescence TT.
The scalar main-search TT (`g_tt_main_search`, GUI key I, off by default since May) was not touched. Martin's answer did not settle it.

Bug: graph history interaction. Quiescence scores a quiet move that repeats a position on the current path as a draw. That result depends on the path.

- (a) Quiescence TT. The parent stored the path-dependent result. A later quiescence of the same position from another path read the draw.
  - Test `TranspositionTable.QuiescenceRepetitionDrawNotStored`: history-free quiescence of the Qc6+ position returns 0 before the fix, -66 after.
  - Fix: thread_local counter `g_q_path_draws`. Quiescence skips its TT stores when a path-local draw occurred below the node.
- (b) DAG. A fresh DAG leaf whose leaf quiescence met such a draw stayed published in `node_map`, so transpositions adopted it.
  - Test `Search.DagLeafWithPathDrawNotShared`: shared leaf `3r1r2/2k5/8/1Q5P/1PP5/4P3/P4p2/2K5 w - - 7 6` holds 0 before the fix; its history-free value is -64.
  - Fix: `explore_new_move` unpublishes such a node.
- (c) B-21. `g_tt_probe_scale` (zobrist.cpp) was a plain static shared by all threads, while the TT is thread_local. Now thread_local.
  - Test `TranspositionTable.ProbeScaleIsPerThread` fails before, passes after.

All three tests fail before the fix and pass after.

Effect:
- 5000 Lichess puzzles, NODES-500, SEED-42: 4025 before, 4024 after. 1 vs 0 discordant. McNemar chi2 0.0, not significant.
- bench 2000 signature: `4036f83b6901fa85` -> `d15ff8d87b39ef8b`. Only bench position 2 changes (16833 -> 17146 nodes, same move).
- Path draws inside quiescence are rare.

## Optimisations

Kept. Both keep the bench signature identical to their base commit, i.e. same search.

1. Scratch boards (`dfcf00a`). `get_checks_value` and `get_queen_safety` built a full Board copy (648 bytes, default member initialisers) on every evaluation. `Board::Board` was 2.4 % of self time. Now two thread_local scratch boards.
   - A/B interleaved, 5 rounds, pinned on one core: bench nodes/s x1.016.
2. Per-evaluation move-list cache (`8c14e32`). The check term and the queen safety term generated the same two legal move lists twice per evaluation. `EvalControls` (one per `evaluate` call) now caches each side's list.
   - A/B 5 rounds: x1.007, 5/5 rounds above 1.0.

Rejected and reverted:
- Eval cache 2^17 -> 2^20 entries: x1.013, inside the noise, +48 MB per thread.
- `sort_moves` computing only the opponent's control map: no measurable gain (x1.00).

## Main-search TT and shared tree (Martin, 2026-11-24 16:23: keep and fix both)

- Martin decided to keep both the scalar main-search TT (`g_tt_main_search`, env `OPTI_TT_MAIN=1`, GUI key I) and the shared-tree mode (`OPTI_SHARED=1` with `OPTI_THREADS>1`), and to fix them.
- Measured on the final build (5000 puzzles, NODES-500, SEED-42):
  - Main-search TT on: 4025 vs 4024 off (1 vs 2 discordant, chi2 0.0): no harm. Under the exact DAG it is only probed on positions absent from `node_map`, so its effect is small.
  - Tree mode on Fine #70 (`OPTI_NO_DAG=1`, 100000 iterations): no longer spins, 0.72 s vs 0.83 s without TT. The May 2026 failure (14x iterations, NPS 40k -> 7k) came from frozen TT leaves, since replaced by seeded leaves.
  - Shared tree, 4 threads, same total budget (500 nodes split): 3723 vs 3664 for separate trees (chi2 7.81, shared significantly better). Both below single thread 4024, as expected at equal total budget. No crash over 5000 puzzles.
- Fixes (commits: see git log):
  - (a) A leaf (and the search root) whose quiescence met a path-local repetition draw is flagged (`_q_path_tainted`): never written to the main-search TT, never published in `node_map`.
  - (b) Shared mode published new nodes in `node_map` without the single-thread rule. Positions repeating the current path and flagged leaves are now excluded there too.
  - (c) Shared-tree claims (placeholder edges) are released on every exit of `explore_new_move` (RAII guard) and on the quiescence "no free board" exit. That exit left a placeholder that no thread could ever fill.
  - (d) New test `Search.SharedTreeFourThreadsSane`: first test of the shared mode. 4 threads, 4 positions, 3 rounds, legal move and no stall.
- Tried, not adopted:
  - Propagating the flag to every ancestor (so shared ancestors of a contaminated leaf are unpublished too). Correct in principle (test `DagAncestorsOfPathDrawNotShared` red before, green after), but it broke `Endgame.Fine70ExactDagSolvesLadder` (S4 played Kd3, S7 Kb2): it removed much of the DAG sharing in that ending. Reverted. The ancestors of a contaminated leaf stay shared. Open point.
  - Refunding shared-tree NODES budget. A descent that meets another thread's claim in flight returns without reaching the root but still uses one iteration of the thread's share. On the Rxe7 position the root got about 50 % of its budget (median 248 root iterations for a 500 budget, over the 5000 puzzles). Looping until the root reaches the budget gave it the full budget (median 543) but made puzzles worse: 3609 vs 3723 (chi2 22.9). Not adopted: at equal root iterations the shared tree is weaker (threads herd onto the same line), which the lost iterations were hiding. Open point.
- Validation of the kept fixes:
  - Single-thread puzzles 4024 = 4024 (identical). Main-search TT puzzles 4025 = 4025.
  - Shared-tree puzzles 3749 vs 3723 (chi2 2.14, not significant).
  - Bench signature unchanged `d15ff8d87b39ef8b`. Perft 7/7.
  - gtest CI set: 176/176 on this build.


Martin then confirmed the scope: all three tables (MCTS DAG, quiescence TT, main-search TT). Checks of the remaining card items:

- Quiescence TT "never cleared between searches": not the case for UCI, bench and puzzles, which clear it on every search (`reset_search_state`, puzzle.cpp:29-35, called by `PuzzleRunner::run`); the CLI runs one search per process and the GUI clears it on every played move (gui.cpp:1753, 3017). "Not thread safe": the table is thread_local and its probe scale too since 82598fe (B-21).
- Main-search TT "7 000 nodes/s instead of 40 000": no longer true. Pinned on one core, 3 rounds, build 4ba6cf6, OPTI_TT_MAIN off / on: bench 2000 60 242-63 875 / 63 703-64 092 nodes/s; tree mode (OPTI_NO_DAG=1) 300 000 iterations from an open position 122-130 s / 124-130 s; tree mode Fine #70 300 000 iterations 1.34-1.73 s / 1.19-1.32 s, and with the TT the tree plays the winning Kb1 (a1b1) instead of Ka2.
- MCTS DAG "stale WDL value": the three refresh_graph_values variants measured on 2026-11-19 (docs/fond-1911.md) were all neutral or worse on the puzzles; nothing new adopted. The unstable test (Fine70ExactDagSolvesLadder order dependence) was fixed by c294a10 (already in main); 176/176 here.

## Before/after

Clean builds, toolset MSVC 195237032. Speed = interleaved A/B, 5 rounds, pinned on one core, median [min-max].

| Metric | Before (main fa3125b) | After (0f14601; 4ba6cf6 keeps the same default search) | Change |
|---|---:|---:|---|
| perft-suite full | 7/7, 78.91 Mnps [68.97-79.97] | 7/7, 80.00 Mnps [78.41-80.44] | x1.017 (perft code unchanged: noise) |
| bench 2000 nodes/s | 62 935 [61 266-64 477] | 64 054 [62 853-64 460] | x1.018 [1.000-1.033] |
| bench 2000 nodes / signature | 676 248 / 4036f83b6901fa85 | 676 561 / d15ff8d87b39ef8b | TT fix only |
| search startpos 50 000 iterations (median of 3, pinned) | 10.46 s | 10.45 s | same tree (488 646 boards, e2e4, +49) |
| gtest CI set | 173/173 | 176/176 | +4 tests (3 TT, 1 shared tree), -1 diagnostic test |
| 5000 puzzles NODES-500 | 4025 | 4024 | chi2 0.0 (n.s.) |
| UCI smoke | OK | OK (d2d4, a5b4) | |

Honest conclusion: +1.8 % nodes/s. The requested large optimisations were not reached in this session.

## Profile and next targets

Profile (VS collector, symbolized Release build, bench 2000, self time):

- Board::get_moves 7.7 %, add_piece_controls 5.8 %, get_long_term_piece_mobility 4.2 %
- get_weak_squares 3.9 %, get_blocked_and_unblocked_pieces 3.5 %, get_alignments 3.3 %
- Board::evaluate 3.3 %, get_king_safety 3.2 %, get_winnable 3.1 %, get_trapped_pieces 3.0 %
- get_king_attackers 2.9 %, move_may_give_check 2.8 %, get_king_defenders 2.8 %, get_pawn_structure 2.7 %
- Board::Board 2.4 % (before the scratch-board fix), sort_moves + std::sort 3.1 %, refresh_graph_values 1.5 %

Evaluation is over 50 % of self time, spread over many functions of 2-4 % each. OPTI_QSTATS: evaluation is ~70 % of quiescence time.

Next targets (not done; each needs its own measured session):
- Compute control/attack maps once per evaluation and share them. add_piece_controls, get_attacks_and_defenses, mobility and king attackers/defenders all recompute attacks.
- Incremental or lazy evaluation: skip expensive terms when stand pat is far outside the quiescence window.
- Bitboard attack generator for get_moves and move_may_give_check.
- Call-stack profiling. Needs an admin shell for xperf.

## Cleanup

- Removed temporary diagnostic test `Puzzle.TempLeakCensus` (195 lines, no assertion, 30000-iteration search in every CI run).
- AGENTS.md said the engine is in Rust. Fixed: C++20.
- docs/AUDIT.md and docs/ARCHITECTURE.md: B-21 marked fixed.
- Source-dir CLAUDE.md rewritten (build, validation, benchmarks, profiling, hot-path rules). It is gitignored (`.gitignore` line 11, `**/CLAUDE.md`), so it stays local.
- Build: the CMake cache pointed to the removed MSVC 14.51 toolset. Tree regenerated with:
  `cmake --fresh -S . -B build/windows-release -G "Visual Studio 18 2026" -A x64`

## Not done / open questions

- Full code cleanup not done.
- Martin decided to keep and fix both (see section above). Open: shared ancestors of a contaminated leaf; shared-tree herding at equal budget; the remaining TEMPORARY bisection switches in the shared path (`OPTI_NOHEADSTART`, `OPTI_MAIN_IDLE`, `OPTI_NOPLACEHOLDER`) were kept.
- Waiting for Martin's decisions:
  - Commented-out code in eval_*.cpp.
  - `GraphGame::drain` has no caller.
  - FEN without king (TD-015).
- Archive branches `feature/tt-main-search` and `backup/main-local-20260905`: kept (Martin: delete nothing).
- Ratios are the median of the per-round paired ratios (perf_compare.ps1), not the ratio of the medians (80.00 / 78.91 = 1.014 for perft).

## Reproduce

Run from `opti_chess/` (PowerShell):

```powershell
# build (bundled VS18 cmake)
cmake --build build/windows-release --config Release --target opti_chess_tests opti_chess opti_chess_cli

# harness
powershell -File ..\scripts\harness.ps1 -NoBuild -NoGtest -Full

# speed A/B
..\scripts\perf_compare.ps1 -Exes base.exe,final.exe -Rounds 5 -Pin 0x800000

# puzzles
$env:OPTI_PUZZLE_NODES=500; $env:OPTI_SEED=42; $env:OPTI_BENCH_LOG="x.csv"
opti_chess_tests.exe --gtest_filter=Puzzle.LichessBenchmark5000
```

Raw logs and binaries: `C:\tmp\opti-chess-2411\` (`base\`, `tt\`, `final\`, `prof\`).
