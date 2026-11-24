# Archive: feature/tt-main-search (May 2026, issue #11)

Imported on 2026-11-24 before the branch was deleted (Martin: "integrate everything, then delete").
Tip `987bbb4`, merge base with main `6ddecde`. Full history: git bundle
`C:/Users/poiro/Documents/opti_chess-archives/opti_chess-archives-2026-11-24.bundle`
(`git clone <bundle> -b feature/tt-main-search` restores it; it also holds `backup/main-local-20260905`,
whose 71 commits all have an equivalent in main).

## What this branch was

The scalar TT in the main search (plan A, kept in main behind `g_tt_main_search`, off by default) and
then a series of attempts to make repetition draws correct under the transposition DAG (graph history
interaction). On 2026-05-24 main was reset away from these attempts ("restart clean, no more
cycle-predicate patches"); the problem was later solved differently by the exact DAG
(`refresh_graph_values` / `solve_graph_game`, October 2026). The code of these commits targets
`exploration.cpp`, which no longer exists, and was therefore not ported: this folder keeps the
knowledge (designs, plans, repro positions), not the code. Its edits to existing notes
(opti_chess/BUGFIXES.md, ALGORITHMS.md, TODO_list.txt) are not re-applied either: main carries later
versions of those files; the branch text stays readable in the bundle.

## Documents

- [specs/2026-05-17-optichess-plan-b-dag-design.md](specs/2026-05-17-optichess-plan-b-dag-design.md)
- [specs/2026-05-17-optichess-tt-main-search-design.md](specs/2026-05-17-optichess-tt-main-search-design.md)
- [specs/2026-05-18-optichess-dag-true-draw-vs-transient-cycle.md](specs/2026-05-18-optichess-dag-true-draw-vs-transient-cycle.md)
- [specs/2026-05-19-optichess-dag-forced-draw-bubble-design.md](specs/2026-05-19-optichess-dag-forced-draw-bubble-design.md)
- [specs/2026-05-20-optichess-dag-ghi-path-local-revaluation-design.md](specs/2026-05-20-optichess-dag-ghi-path-local-revaluation-design.md)
- [specs/2026-05-20-optichess-dag-metrics-logging-design.md](specs/2026-05-20-optichess-dag-metrics-logging-design.md)
- [specs/2026-05-21-optichess-dag-all-cycle-verdict-design.md](specs/2026-05-21-optichess-dag-all-cycle-verdict-design.md)
- [specs/2026-05-22-optichess-dag-endgame-desharing-design.md](specs/2026-05-22-optichess-dag-endgame-desharing-design.md)
- [specs/2026-05-24-optichess-dag-ghi-repetition-design.md](specs/2026-05-24-optichess-dag-ghi-repetition-design.md)
- [plans/2026-05-16-optichess-memory-perf.md](plans/2026-05-16-optichess-memory-perf.md)
- [plans/2026-05-17-optichess-plan-b1-path-history.md](plans/2026-05-17-optichess-plan-b1-path-history.md)
- [plans/2026-05-17-optichess-tt-main-search.md](plans/2026-05-17-optichess-tt-main-search.md)
- [plans/2026-05-18-optichess-bug1-opt1-path-local-draw-backup.md](plans/2026-05-18-optichess-bug1-opt1-path-local-draw-backup.md)
- [plans/2026-05-18-optichess-plan-b2-dag.md](plans/2026-05-18-optichess-plan-b2-dag.md)
- [plans/2026-05-20-optichess-dag-metrics-logging.md](plans/2026-05-20-optichess-dag-metrics-logging.md)
- [plans/2026-05-23-optichess-dag-endgame-desharing.md](plans/2026-05-23-optichess-dag-endgame-desharing.md)
- [plans/2026-05-24-optichess-dag-ghi-repetition.md](plans/2026-05-24-optichess-dag-ghi-repetition.md)

## The 54 commits not in main (oldest first)

- `27a00f8` docs: add Fe6 transposition eval bug repro position (#11)
- `123120a` docs(search): add Bug 1 option 1 path-local draw backup plan (#11)
- `2d270d4` refactor(search): add inert path_local_eval out-param (#11)
- `acac6e7` feat(search): §3 cut emits canonical path-local draw value (#11)
- `77098de` feat(search): parent backup uses path-local draw value (spec 3) (#11)
- `47d3f22` fix(search): DAG path-aware draw in selection (option D) (#11)
- `6d45899` fix(search): DAG draw decision uses threefold, not twofold (#11)
- `6936055` Revert "fix(search): DAG draw decision uses threefold, not twofold (#11)"
- `3fc6280` Revert "fix(search): DAG path-aware draw in selection (option D) (#11)"
- `5593e8e` docs(search): brief - DAG true-draw vs transient-cycle core problem (#11)
- `e7b6297` docs(search): design - DAG forced-draw bubbled bool verdict (#11)
- `edc5b42` refactor(search): drop dead path_local_eval out-param, grogros_zero gets bool* path_forced_draw (#11)
- `7dbb99d` feat(search): get_best_score_move optional path-aware DagExcl ranking (#11, inert)
- `54e8db6` style(search): rename local dag_draw, fix French accents in get_best_score_move (#11)
- `cd0cb1e` feat(search): bubble forced-draw verdict via DagExcl-aware backup + post-loop verdict (#11)
- `9d2e514` docs(search): note conservative non-persistent forced-draw verdict (#11)
- `71be537` revert(search): drop DAG forced-draw value-bubbling (#11)
- `e11fc57` docs(search): design - DAG GHI path-local revaluation approach A (#11)
- `126e6a0` feat(search): plumbing for DAG GHI path-local revaluation - signatures, operator==, helper decl (#11, inert)
- `d376a9d` feat(search): implement compute_path_local_eval helper for GHI path-local revaluation (#11, inert)
- `12252ef` feat(search): GHI path-local revaluation - emission, persistence, TT guard (#11)
- `4b84496` style(search): fix French accent typos in new GHI comments (#11)
- `7ab4b66` docs(search): implementation plan for DAG GHI path-local revaluation (#11)
- `9e19252` revert(search): drop Approach A (GHI path-local revaluation) - regressed winning eval (#11)
- `bf4309d` docs(search): design - DAG metrics logging for #11 evidence gathering (#11)
- `4d12471` docs(search): fill in Position 2 FEN + non-regression target for #11 logging spec (#11)
- `e231385` docs(search): implementation plan for DAG metrics logging (#11)
- `6c1ce2a` docs(search): revise #11 metrics spec+plan after L-Task 1 codebase discovery (#11)
- `c9a73d1` feat(log): add dag_log TU + gitignore for #11 metrics logging (#11, inert)
- `690a7d1` feat(log): instrument exploration.cpp with DAG metrics events + counters (#11, inert)
- `76822d5` feat(log): gui+key bindings - session/batch around root grogros_zero + repro keys 1/2 (#11)
- `e6c15c2` build(vs): register dag_log.cpp + dag_log.h in opti_chess.vcxproj (#11)
- `ff02bb4` feat(log): bump repro budgets + per-batch event cap, robust log path (#11)
- `0cc401c` feat(log): run_dag_repro takes dag_on flag, keys 1/2 sequence ON+OFF per position (#11)
- `c7c7f3d` docs(search): design #11 attempt-7 - per-edge cycle flag + all-cycle verdict (#11)
- `42359c3` feat(search): scaffold for #11 attempt-7 - ChildLink._cycled_batch_seq, g_dag_batch_seq, Evaluation::operator== (#11, inert)
- `7fd228f` feat(search): #11 attempt-7 - all-cycle verdict + cascade + metrics (#11)
- `6425f84` fix(search): #11 attempt-7b - persist all-cycle draw at shared nodes too (#11)
- `a67cd70` fix(search): #11 attempt-7c - relaxed emission + strict persistence (#11)
- `b3bf61c` docs(search): design #11 attempt-8 - DAG selective de-sharing (endgame gate) (#11)
- `e8c4a52` test(search): #11 attempt-8 - headless DAG repro harness (--dag-test)
- `7957e3d` test(search): #11 attempt-8 - make harness header self-sufficient (include gui.h)
- `dfb5ba3` fix(search): #11 attempt-8 - de-share pawn-endgame nodes under DAG (#11)
- `0ac430f` refactor(search): #11 attempt-8 - remove dead attempt-7 all-cycle verdict (#11)
- `392ada9` docs(search): #11 attempt-8 - record de-sharing outcome, add plan, mark spec validated (#11)
- `06ca0ce` docs(search): design #11 - GHI-correct repetition, one mechanism (#11)
- `797f363` test(search): #11 - iterable harness (--dag-test [batches] [iters]) + per-batch trajectory
- `038eb65` docs(search): #11 - implementation plan for GHI-correct repetition (#11)
- `debe6ab` docs(search): #11 - fix out-channel + preserve TT store in GHI plan (#11)
- `0b602aa` test(search): #11 - add perpetual repros (OFF+ON) + sharing-active metric
- `1f85c3f` refactor(search): #11 - de-alias PositionHistory with first_ply, thread ply (inert)
- `b5ea031` fix(search): #11 - GHI-correct repetition via consumer draw value + cache guard (#11)
- `58a9fe3` perf(search): #11 - cache-keyed path-aware lookup in selection loops (#11)
- `987bbb4` docs(search): #11 - record GHI mechanism + 3-fold-under-DAG, refresh ALGORITHMS rep/transposition (#11)
