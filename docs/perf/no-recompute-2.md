# Removing recomputations outside the evaluation (branch dev/poiroux/no-recompute-2)

Base: main 74ea279. Follows `docs/perf/no-recompute.md` (evaluation). Goal: remove the work repeated
in quiescence, move generation and ordering, and MCTS selection, with strictly identical results.

## Result

| Measure (median of 5 pinned interleaved rounds) | Main 74ea279 | Final 7b5b410 | Ratio |
|---|---|---|---|
| `bench 2000`, nodes/s | 86 895 | 105 350 | **1.212** (rounds 1.214, 1.212, 1.211, 1.214, 1.206) |
| `perft-suite full`, Mnps | 79.96 | 83.51 | 1.044 |

Bench signature `cec795c719099c2b` and perft 7/7 in every run.

Main moved to fe917bd during the work (exact DAG refresh fix, DAG by default). A trial merge of that
commit, not recorded on the branch, has no conflict, gives the signature of the new main
(`05621b5e60302572`) and runs at 107 908 against 90 399 nodes/s: ratio 1.189 (4 calm rounds:
1.209, 1.198, 1.174, 1.181).

## Identity guard

- Bench signature, equal on the base and after every step: `bench 500` e4c72319a24fca40,
  `bench 2000` cec795c719099c2b (exact DAG, the default), `bench 1500` with `OPTI_NO_DAG=1`
  070c92117db7d9ce (plain tree).
- `perft-suite` 7/7 after every step, `perft-suite full` 7/7 in every run of the recorded measure.
- The three evaluation goldens (`EvalMaps`, `FullEvaluationGolden`, `RewrittenTermsGolden`), unchanged.
- New `MoveGenIdentity.OrderAndFlagsGolden`: order out of `get_moves`, check state, capture /
  promotion / check / mate flags and sorted order, both sides, over 20 397 positions of fixed-seed
  playouts (40 203 checks, 884 mates, 88 lists cut at `max_moves`). Constant 0xc8eec1b85bbf64a3
  captured on the engine sources of 74ea279. The emission order matters: `std::sort` is unstable, so
  two generators that emit the same moves in another order give another search.
- `MayGiveCheckNeverMissesACheck` extended (nothing removed): the per-position and per-move versions
  agree on every move of its trees.
- CI gtest set: 200 of 200 on the final commit, 202 of 202 on the trial merge. A UCI session on three
  positions gives the same moves, node counts and score as main.

While writing the new golden, one of its start positions was illegal (the side not to move was in
check). A playout could capture that king, after which `_array` and the king position disagree, and the
checksum then depended on the code path. The position was replaced, an assertion now rejects such
starts, and the constant was captured again on the base sources. No existing check was changed.

## Profile of the base (sampling, `bench 2000`, inclusive)

| Function | Base | After all steps (s6 and s8 included) |
|---|---|---|
| `Board::evaluate` | 70.6 % | 74.8 % |
| `Node::init_node` (move generation, flags, sort) | 15.0 % | 3.2 % (sort now outside) |
| `Board::get_moves` (search and evaluation callers) | 13.6 % | 10.6 % |
| `Board::sort_moves` | 12.1 % | 5.5 % |
| `Board::get_checks_value` (evaluation, uses the move generator) | 11.9 % | 7.9 % |
| `Board::assign_move_flags` | 6.0 % | 1.6 % |
| `Board::move_may_give_check` | 5.9 % | < 0.8 % |
| `refresh_graph_values` (exact DAG, not touched) | 3.8 % | 5.1 % |
| `Node::pick_random_child` | 3.0 % | 2.3 % |

The shares are of a shorter total, so an untouched function goes up. The two profiles were not taken
under the same machine load; the speed table is the measure, this one only chose the targets.

Quiescence census (`OPTI_QSTATS=1 bench 500`): of 243 634 entries, 12 475 end on the transposition
table, 22 002 on the depth limit and 78 502 on the stand pat: 46 % never read the move list that had
been flagged and sorted for them.

## Steps

Every binary ran in each of the 5 rounds, so each ratio is against the previous line, same round.

| Step | Commit | What was recomputed | Technique | bench ratio [min-max] |
|---|---|---|---|---|
| s1 | f6719ec | Every node flagged and sorted its moves on creation; 46 % of the quiescence nodes never read them | sort at the first read; `_adv` keeps the value it had with the immediate sort | 1.063 [1.049-1.065] |
| s3 | af020b6 | Each slider ray: a branch on the empty ray, then a second table read from the blocker | ray cut by a mask, no data-dependent branch, one table read | 1.039 [1.033-1.054] |
| s4 | d54cf81 | The lines from the enemy king, cast again for every move tested for check | `CheckTargets`: check squares per piece type and possible discoverers, once per position | 1.050 [1.049-1.052] |
| s5 | 55d5543 | Pin, check and occupancy tested square by square for each piece | target set from the attack tables, masked once; same emission order | 1.036 [1.033-1.043], perft 1.025 |
| s7 | 7b5b410 | Position saved and restored around each trial move, the whole move list twice for a check | trial move on a scratch board | 1.006 [1.004-1.010] |

s7 is the smallest gain kept. It was positive in all 5 rounds here and in 7 of 7 rounds of an earlier
run (1.013 [1.002-1.020], on top of the rejected s6), and it removes 57 lines.

## Rejected

| Step | Idea | bench ratio [min-max] | Why |
|---|---|---|---|
| s2 | `sort_moves`: control counts of one side through bit planes instead of two square maps | 0.990 [0.969-1.009], 4 calm rounds | not faster |
| s6 | `pick_random_child`: path value of each child looked up once instead of three times, scores read by index | 1.004 [1.000-1.009], 7 rounds | within the noise |
| s8 | Skip `_positions_history.clear()` when the history is already empty | 0.999 [0.900-1.010], 7 rounds | within the noise |

All three kept the signatures; they were dropped on speed alone and are not in the branch.

## Not attempted, with reasons

- `repetition_count` recomputes the full Zobrist key (< 0.9 % of the time): reusing the incremental key
  needs a proof that it is never stale at that point.
- `clock()` at each quiescence entry and exit (about 0.5 %): dropping it changes the displayed times.
- Growth of the `_children` hash map (1.3 %): reserving changes the bucket count, hence the iteration
  order and the choice between tied moves. Not identical.
- `count_children_nodes` (1.5 % of the bench): only called for the node count of the bench report.
- Generating only the captures in quiescence: the unstable sort sees another list, so ties change.
- `refresh_graph_values`, path history and the graph solver: see below.

## Overlap with dev/poiroux/dag-gap-2412

That branch (6930901, merged into main as fe917bd during this work) changes `refresh_graph_values` and
the path history: node map replaced by indices, stop at unexpanded nodes, a small filter in front of the
history lookup. Nothing of it is redone here. s6 was the only step close to it (`pick_random_child`) and
it is rejected. The trial merge above includes it.

## Limits

- Identity is proven by the goldens and signatures for this toolset (MSVC 195237032, `/fp:fast`).
- The signatures are single-threaded. In shared-tree mode (several search threads) the sort stays
  immediate, as before; that mode has no reference signature because it is not deterministic.
- Invalid positions (no king, side not to move in check, castling rights without the king on e1/e8)
  are outside the identity claim.

## Measurement conditions

The machine was shared (an Android emulator, frame-rate runs, other test suites), with load swinging
between 4 % and 99 %. Runs taken under visible load were discarded: two series of 8 binaries and the first
timings of s4. The recorded series starts each round when three load samples average at most 35 %,
samples the load during the round, and drops the round when its average is above 35 %. The choice looks at
the load only, never at the speeds. Average load of the 5 kept rounds: 25, 18, 21, 18, 21 %.
Each round is `perf_compare.ps1 -Rounds 1 -Pin 0x800000` on all binaries, their order rotated by one
position from round to round.
