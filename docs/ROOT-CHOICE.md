# Root choice: visits vs value (audit 4.1, 2026-12-11)

Branch `dev/poiroux/root-choice`, from `main` (`27ee523`). Not pushed, not merged.
Open problem 4.1 of `docs/ENGINE-FIX-0812.md`: in

`r2nkb1r/p1pb1pp1/5n2/1pqBp1N1/3pPP2/1PP2QpP/P2P2P1/R1B2R1K b kq - 1 16`

the engine plays `Bxh3` while `Nxd5` has the better value (Stockfish: `Nxd5` +514 for Black, `Bxh3` +33).

## 1. Root statistics

`opti_chess_cli search N <fen>` with `OPTI_SEARCH_DUMP=1` (default settings: alpha 0.005, beta 5.0, gamma 1.10, DAG on). `search` runs N iterations in 10 chunks. Values are White POV (negative = good for Black), `avg` is the expected score for White, `unc` the stored uncertainty, `winnable` = white/black winnable factors (the dump now prints `unc` and `winnable`).

| N | played | root value |
|---|--------|-----------|
| 500 | `Bxh3` (d7h3) | -676 |
| 750 | `Bxh3` | -676 |
| 1000 | `Nxd5` (f6d5) | -676 |
| 3000 | `Nxd5` | -590 |
| 5000 | `Nxd5` | -560 |

At 750 iterations (the 08/12 match ran ~750 iterations per move at 300 ms), main children:

| move | visits | value | avg (White) | unc | winnable W/B | kids |
|------|--------|-------|-------------|-----|--------------|------|
| Bxh3 | 29 | -386 | 0.025 | 0.000 | 0.80 / 0.93 | 28/35 |
| Nxd5 | 28 | -567 | 0.073 | 0.093 | 0.59 / 0.59 | 27/29 |
| dxc3 | 28 | -676 | 0.080 | 0.114 | 0.51 / 0.52 | 28/34 |
| d3 | 27 | -550 | 0.091 | 0.102 | 0.52 / 0.51 | 26/31 |
| Rb8 | 27 | -452 | 0.101 | 0.110 | 0.85 / 0.61 | 26/34 |

43 legal moves, 750 visits: max 29, the six candidates all at 27-29. The played move is decided by one or two visits. The PV (`get_best_score_move`) is also `Bxh3 gxh3`.

At 3000 iterations, `Nxd5` has 1537 visits (-590, avg 0.069) and `Bxh3` 200 (-359, avg 0.100, unc 0.146): once the `Bxh3` subtree is refined its uncertainty stops being 0 and its WDL falls behind.

## 2. Cause

Three mechanisms add up. None is a crash-type bug; the first two are policy choices whose calibration is wrong, the third is an artefact.

1. **The selection score is dominated by the WDL term.** `Node::get_node_score` (`exploration_diag.cpp`) multiplies a value softmax `exp(alpha * (v - v_max))` by a WDL term `exp(-beta * (1 - a) / (1 - a_max) * a_max / a)`, `a` = expected score of the mover. The WDL term is normalised by `1 - a_max`. When the best move is nearly winning (`a_max` = 0.975 here), the normaliser is 0.025 and a 5-point WDL gap becomes huge: for Black, `Nxd5` (a = 0.927) gets a WDL term of exp(-15.4), `Bxh3` exp(-5), a factor 3e-5, while the 181 cp value gap only gives a factor 2.5 in favour of `Nxd5`. `OPTI_AVG_CAP` (cap at 12, off by default) does not help here. Ranking moves by winning chances rather than centipawns is a design choice; the explosion of the normaliser near a decided position is not intended.
2. **The WDL comes from a static, leaf-level uncertainty.** `Evaluation::get_WDL` (`eval_king.cpp`) turns (value, `_uncertainty`, `_winnable_*`) into W/D/L. `_uncertainty` is a hand-made heuristic of the leaf position (material vs non-material balance, pieces of the losing side), and `_winnable_black` 0.93 vs 0.59 rescales the winning threshold. Two winning lines are ranked by properties of whatever leaf their PV currently ends on.
3. **TT-derived values carry `_uncertainty = 0`.** `tt_fixup_derived` (`exploration_diag.cpp`) forces `_uncertainty = 0` on a value read from the quiescence TT. The `Bxh3` value at 750 iterations came through that path (`unc 0.000`), which makes it look like a certain win: avg 0.025 for White. Whether a child looks certain depends on whether its value went through a TT hit.

Root choice itself: `get_most_explored_child_move` plays the most visited child. Visits follow the selection score above, so the played move inherits its bias. At 500-750 iterations the root is still widening (a child gets about one visit per expanded grandchild), visits are nearly uniform, and a handful of iterations driven by that score decides the move.

Verdict: a policy choice (WDL-driven selection, most-visited final move) whose calibration breaks in won positions, amplified by the TT uncertainty artefact. Not a code defect in the narrow sense, but measurably harmful (section 3).

## 3. Variants

Both are environment-tunable. They were measured as opt-in variants (unset = main, bench signature `dd5bfc678821ad47` unchanged, MSVC 195237032), then adopted as defaults (section 4).

- **V1 `OPTI_ROOT_ROBUST=f`** (`get_most_explored_child_move`): among the non-terminal children with at least `f` x the visits of the most visited one (solver-lost children excluded), play the best value. Final choice only; the search is unchanged (identical node counts).
- **V2 `OPTI_AVG_FLOOR=x`** (`get_node_score`): the normaliser `1 - a_max` of the WDL term is floored at `x`. Changes selection everywhere in the tree.

On the case: V2 (0.25) plays `Nxd5` from 600 iterations; V1 (0.5) plays `dxc3` (-676, a partially expanded stand-pat value) up to 600 iterations, then `Nxd5`; V1 + V2 plays `Nxd5` at 500, 750, 1000 and 5000 iterations.

### 3.1 Puzzle gate, NODES-500

`Puzzle.LichessBenchmark5000`, `OPTI_PUZZLE_NODES=500`, `OPTI_SEED=42`, split into two halves (`OPTI_PUZZLE_SKIP`/`OPTI_PUZZLE_MAX` 0-2500 and 2500-5000), six runs in parallel, about 7 minutes each. One binary for all configurations (only the environment differs). McNemar with continuity correction, significant iff chi2 > 3.84. Main reproduces the 4036/5000 of `docs/B15-RESIDUALS.md` (canary).

| config | solved | lost vs main | gained | different move | chi2 | nodes |
|--------|--------|--------------|--------|----------------|------|-------|
| main | 4036 | - | - | - | - | 53 971 340 |
| V1 f=0.5 | 4058 | 10 | 32 | 120 | 10.50 | 53 971 340 |
| V1 f=0.3 | 4062 | 16 | 42 | 167 | 10.78 | 53 971 340 |
| V2 x=0.25 | 4051 | 5 | 20 | 37 | 7.84 | 53 697 478 |
| V2 x=0.5 | 4058 | 13 | 35 | 63 | 9.19 | 53 810 325 |
| V1 0.5 + V2 0.25 | 4069 | 12 | 45 | 135 | 17.96 | 53 697 478 |

The combination is also significant against each part: vs V1 alone 4069 vs 4058 (lost 6, gained 17, chi2 4.35), vs V2 alone 4069 vs 4051 (lost 12, gained 30, chi2 6.88).

### 3.2 Puzzle gate, NODES-2000

Same setup, `OPTI_PUZZLE_NODES=2000`, split into four quarters of 1250 puzzles (8 runs in parallel, about 11 minutes each). Main vs V1 0.5 + V2 0.25 only.

| config | solved | lost | gained | different move | chi2 | nodes |
|--------|--------|------|--------|----------------|------|-------|
| main | 4266 | - | - | - | - | 204 484 439 |
| V1 0.5 + V2 0.25 | 4283 | 23 | 40 | 134 | 4.06 | 198 014 726 |

Significant (4.06 > 3.84), with a smaller margin than at 500 nodes: the bias matters most while the root is still widening. Same iteration budget, 3.2 % fewer nodes.

## 4. Recommendation

Adopted on this branch: V1 `f = 0.5` and V2 `x = 0.25` are the defaults (`g_root_robust_frac`, `g_avg_norm_floor` in `exploration_diag.cpp`); setting either variable to 0 restores the former behaviour. Significant at both budgets (NODES-500 +33, chi2 17.96; NODES-2000 +17, chi2 4.06). Merging to main is Martin's decision.

- V1 fixes the symptom at the root (value decides between well-visited moves); V2 fixes the cause in selection (the WDL term no longer explodes when a move is nearly winning). They are complementary: each alone is weaker than both.
- Known side effect of V1: at very low budgets it can play a partially expanded stand-pat value (here `dxc3` up to 600 iterations without V2). With V2 this did not happen on the case.
- Regression test `Search.RootChoiceWonPositionPlaysValue` (`tests/unit_test.cpp`): `Nxd5` at NODES 500 and 750. Red with `OPTI_ROOT_ROBUST=0 OPTI_AVG_FLOOR=0` (plays `Bxh3` at both budgets), green with the new defaults.
- Validation of the adopted build: `scripts/harness.ps1 -NoBuild` ALL OK, perft-suite 7/7, CI gtest set 186/186 passed, UCI smoke OK. Bench signature `dd5bfc678821ad47` -> `4e665a246af0ecc5` (expected: search behaviour changed), 751 779 nodes at 70 506 nodes/s (main 723 371).
- Next steps: mechanism 3 (`tt_fixup_derived` zeroing uncertainty), then a game match to check the effect on play.

## 5. Not done

- A third candidate, keeping a node's own uncertainty on TT-derived values instead of forcing 0 in `tt_fixup_derived`, targets mechanism 3 directly. Not measured (the brief asked for one or two variants).
- No game match: the puzzle gate measures tactical move choice only. The 08/12 Stockfish match script is not in the repo.
- Parameters were picked from two points each (f 0.3/0.5, x 0.25/0.5), no sweep.
