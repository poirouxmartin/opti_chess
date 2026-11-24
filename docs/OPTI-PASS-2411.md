# Optimisation and transposition pass, 2026-11-24

## Summary

- Branch `dev/poiroux/opti-pass-2411`, created from `main` fa3125b (= origin/main). Local commits only, nothing pushed.
- Transposition fixes: quiescence and the DAG no longer store or share path-dependent repetition draws.
- Bench signature changes (bench position 2 only). Puzzle score unchanged within noise.
- Speed: +1.8 % nodes/s on bench 2000 from two kept optimisations. The profile is flat; the large optimisations were not reached in this pass.
- Gtest CI set 175/175, perft-suite 7/7, UCI smoke OK.

## Branch state and merges

- All dev branches are already contained in main fa3125b: ab-1711, dag-exact, english-1911, fine70-exact-dag, fond-1911, revue-2026-10, tests-determinism-1911, integ-2311. Nothing to merge.
- Not merged, because they are archives:
  - `feature/tt-main-search` (104 commits, May 2026 TT saga). Main was reset away from it on 2026-05-24.
  - `backup/main-local-20260905` (71 commits, backup).
  - Deleting them is Martin's call.
- Commits on this branch:
  - `82598fe` fix(search): keep path-local repetition draws out of the TT and the DAG
  - `dfcf00a` perf(eval): reuse per-thread scratch boards in check and queen safety terms
  - `8c14e32` perf(eval): generate each side's move list once per evaluation
  - `0f14601` test: remove the temporary leak census test
  - One docs commit: this report, AGENTS.md, docs/AUDIT.md, docs/ARCHITECTURE.md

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

## Before/after

Clean builds, toolset MSVC 195237032. Speed = interleaved A/B, 5 rounds, pinned on one core, median [min-max].

| Metric | Before (main fa3125b) | After (0f14601) | Change |
|---|---:|---:|---|
| perft-suite full | 7/7, 78.91 Mnps [68.97-79.97] | 7/7, 80.00 Mnps [78.41-80.44] | x1.017 (perft code unchanged: noise) |
| bench 2000 nodes/s | 62 935 [61 266-64 477] | 64 054 [62 853-64 460] | x1.018 [1.000-1.033] |
| bench 2000 nodes / signature | 676 248 / 4036f83b6901fa85 | 676 561 / d15ff8d87b39ef8b | TT fix only |
| search startpos 50 000 iterations (median of 3, pinned) | 10.46 s | 10.45 s | same tree (488 646 boards, e2e4, +49) |
| gtest CI set | 173/173 | 175/175 | +3 TT tests, -1 diagnostic test |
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
- Waiting for Martin's decisions:
  - Remove or keep the scalar main-search TT (`g_tt_main_search`) and the shared-tree mode `OPTI_SHARED`.
  - Commented-out code in eval_*.cpp.
  - `GraphGame::drain` has no caller.
  - FEN without king (TD-015).
- Scalar main-search TT: not settled by Martin's answer.
- Archive branches `feature/tt-main-search` and `backup/main-local-20260905`: deletion is Martin's call.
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
