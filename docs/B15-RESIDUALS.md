# B-15 residuals: stand pat while in check (2026-12-11)

Branch `dev/poiroux/b15-standpat`, from `main`. Not pushed, not merged.

Update 2026-12-22: on Martin's request the fix was cherry-picked onto `dev/poiroux/integ-1812` (from main 259a025) with three docs commits; perft 7/7 and the gtest CI set (193 tests) pass there, bench signature `0bd89694a6cd7c10`. Not merged into main yet.

## 1. Starting point

B-15 itself (the quiescence stand-pat beta cutoff and delta pruning in check) was fixed on 2026-12-09 in commit `2979110`, test `Quiescence.NoStandPatCutoffInCheck`, measured in `docs/ENGINE-WEAK-0912.md` (3.1, 4.2). Three places where a side in check can still keep a stand-pat value remained. This pass fixes one and documents the other two.

## 2. Residues

| # | Where (`exploration_diag.cpp`) | Reachable by default | Action |
|---|-------------------------------|----------------------|--------|
| R1 | `Node::quiescence`, emergency cutoff at `depth <= -4` | yes | kept on purpose, documented |
| R2 | `Node::quiescence` post-loop, stand pat when `!all_moves_explored` | no, only with `OPTI_SHARED` | documented, no code change |
| R3 | `Node::backup_value`, stand-pat floor of an MCTS node (`grogros_zero` passes `!all_moves_explored`) | yes | fixed |

### R1: emergency cutoff

At quiescence depth -4 the static eval is returned and stored as `TT_STANDPAT`, in check too. It is the only recursion bound once checks and evasions chain: the check extension is off and evasions are never depth-pruned. Without it, in-check recursion would run until the node buffer is full. Kept as an intentional bound (decision of 2026-12-11).

### R2: quiescence post-loop (shared tree only)

In the default single-tree mode, quiescence in check never reaches its post-loop with a missing evasion:

- the abort check and both buffer-full exits `return alpha` before the post-loop;
- in check no move is depth-pruned (`new_depth <= 0 && !in_check`) or delta-pruned (`!in_check`).

So every evasion has a child and `all_moves_explored` is true. With `OPTI_SHARED` (shared tree, off by default, TD-009), a move whose child is another thread's placeholder is skipped with `continue`. A placeholder counts in `children_count()`, so skipping some evasions does not trigger the stand pat. If every evasion is a placeholder, `move_index` stays 0: the post-loop is skipped, the node keeps its static evaluation, and the unchanged `alpha` is stored as `TT_ALPHA`, an upper bound that no search supports. Not fixed (decision of 2026-12-11): it belongs to the shared-tree work.

### R3: MCTS stand-pat floor (fixed)

`grogros_zero` backs a node up with `backup_value(..., consider_standpat = !all_moves_explored, ...)`. With stand pat on, the node keeps its own `_deep_evaluation` when it beats the best child. For a node in check that value is the earlier quiescence result over the same evasions: once deeper search shows that every evasion is worse, the node does not follow, and the stale value propagates upward.

Fix: `backup_value` turns `consider_standpat` off when the side to move is in check. Usually quiescence has created every evasion as a child, so the best child covers every legal move. Not always: the R1 emergency cutoff and the buffer-full exits return before every evasion has a child, and `grogros_zero` then adds the missing evasions one at a time. Until they exist the node takes the best of the evasions explored so far, which can be pessimistic (one bad evasion reads as a loss) where the old floor was optimistic (a static eval taken in check). This is the plain minimax over the expanded children; it is not separately tested or measured.

Test `Quiescence.NoStandPatFloorInCheckBackup`, position `7k/7p/6p1/8/8/2Q5/4nPPP/RR4K1 w - - 0 1` (White in check from Ne2): quiescence creates all evasions, every child value is then lowered by 3000, and `backup_value` is called with stand pat requested. Red before the fix (null move returned, node value stayed at 1323 instead of -1677), green after.

## 3. Measurements

### 3.1 Puzzles

`Puzzle.LichessBenchmark5000`, `OPTI_PUZZLE_NODES=500`, `OPTI_SEED=42`. Split in two halves (`OPTI_PUZZLE_SKIP=0 OPTI_PUZZLE_MAX=2500`, then `OPTI_PUZZLE_SKIP=2500 OPTI_PUZZLE_MAX=5000`) to keep each run under 20 minutes. Main and fix ran side by side (NODES mode is deterministic); each half took about 9.5 minutes.

| Puzzles | main | fix | lost | gained | different move |
|---------|------|-----|------|--------|----------------|
| 1-2500 | 2014 | 2013 | 3 | 2 | 10 |
| 2501-5000 | 2022 | 2022 | 1 | 1 | 5 |
| total | 4036 | 4035 | 4 | 3 | 15 |

- McNemar with continuity correction (as in ENGINE-WEAK-0912): chi2 = (abs(4 - 3) - 1)^2 / 7 = 0.00. Not significant (threshold 3.84).
- Nodes: 53 971 340 (main) vs 53 828 293 (fix), -0.3 %.
- Canary: main reproduces the 4036/5000 of `docs/ENGINE-WEAK-0912.md` 4.2. The main binary also fails the new test, the fix binary passes it.

### 3.2 Bench signature

`opti_chess_cli bench 2000`, MSVC 195237032, single runs:

| Binary | Nodes | nodes/s | Signature |
|--------|-------|---------|-----------|
| main | 723 371 | 66 024 | `dd5bfc678821ad47` |
| fix | 724 412 | 67 053 | `ad3e05f0e68c9cce` |

The signature changes (expected: search behaviour changed). The 8 best moves and evals are identical; node counts differ on positions 3 (103 281 -> 103 578) and 4 (90 276 -> 91 020).

### 3.3 Harness

`scripts/harness.ps1 -NoBuild -Full` on the fix build: ALL OK. perft-suite 7/7 (75.96 Mnps), gtest CI set 186/186 passed (including the new test), UCI smoke OK, bench signature `ad3e05f0e68c9cce`.

## 4. Verdict

Not adopted: no significant difference (chi2 0.00, 4035 vs 4036 of 5000). The change stays on its branch with its test. It removes a value that is unsound in principle (a side in check has no null move) at no measured cost; adopting it anyway is Martin's decision. (2026-12-22: Martin asked for it to be prepared for integration, see the update at the top.)
