# Removing recomputations in the evaluation (branch dev/poiroux/no-recompute)

Base: main ed1dfe8 (eval-maps merged). Goal: remove work recomputed on every evaluation
or every node, with strictly identical results.

## Result

| Measure | Base ed1dfe8 | Final 3ff5b67 | Ratio |
|---|---|---|---|
| `bench` nodes/s (median of 5 pinned interleaved rounds) | 68 457 | 86 738 | **1.255** (rounds 1.241, 1.547*, 1.291, 1.255, 1.250) |
| `Perf.EvalNPS`, mean us per evaluation (eval cache off) | 8.74 | 7.58 | **0.861** (rounds 0.861, 0.910, 0.793, 0.841, 0.897) |
| perft (move generation untouched) | 77.54 Mnps | 77.78 Mnps | 1.006 |

\* round 2 disturbed by other load on the A side; the median ignores it.
Bench signature `4e665a246af0ecc5` identical in every run of every step.
Speed was measured on 3ff5b67. The later commits (tests, comments, removal of an orphan
brace block in the fianchetto loop) were checked for identity only, not re-timed.

## Identity guard

- New test `EvalIdentity.FullEvaluationGolden` (commit c0dbca5): 19 627 positions from
  random games over 10 start FENs; checksums value, uncertainty, both winnable factors,
  average score (float bits) and the move order after `sort_moves`. Reference 0xbd5117c5586eaf3b
  captured on the base binary.
- `EvalIdentity.RewrittenTermsGolden`: raw (pre-weighting, pre-truncation) values of every
  rewritten term over 7 426 positions from random games. The starts include positions where
  a promotion facing or capturing a queen is legal (b8=Q at the root of
  `4k3/1P6/8/8/8/8/q7/4K3 w - - 0 1`; c7xd8 or c7-c8 after Black's reply in
  `3qk3/2P5/8/8/QQ6/8/8/4K3 b - - 0 1`), whether a given game plays it depends on the random
  moves. Constant 0xa7e764d9d166ef7b captured on a build of c0dbca5 (before any rewrite)
  running this test with the one call adapted to the old
  signature, `get_attacks_and_defenses()` instead of `get_attacks_and_defenses(ctx)`; the
  same build also reproduced the full-evaluation constant above.
- `EvalMaps.TermsMatchGolden` (0xf2b9e56a173a710c), bench signature, `perft-suite` 7/7:
  checked after every step.
- Exactness rules: float accumulations keep their order; only integer sums are reordered;
  paths that patch `_array` without updating bitboards keep the mailbox code. Release builds
  use `/fp:fast`, which lets the compiler reorder float operations, so bit-identity is proven
  by the goldens for this toolset, not by the source order alone; a toolset change can
  require re-capturing them on the base.
- Invalid positions (a pawn on rank 1 or 8, or `_array` out of sync with the bitboards) are
  outside the identity claim: the old and new code both read out of range there.

## Inventory (sampling profile of the base, self time)

get_moves 9.8 %, get_winnable 5.2 %, evaluate 4.9 %, get_weak_squares 4.4 %, long-term
mobility 4.3 %, move_may_give_check 3.7 %, queen safety 3.2 %, pawn structure 2.95 %,
alignments 2.7 %, king safety 2.7 %, pick_random_child 2.4 %, sliders on open files 2.2 %,
trapped pieces, attacks and defences, blocked pieces (64-square mailbox scans).

## Steps (each measured against the previous one, 5 pinned rounds, bench median ratio)

| Step | Commit | What was recomputed | Technique | Ratio |
|---|---|---|---|---|
| s1 | a5f5ec5 | Queen safety: per opponent move, a full control map on a patched scratch board | `piece_controls_bb` (attack tables + `diag_attacks`/`rect_attacks`), bit test on queen squares | 1.015 |
| s2 | 7f28a36 | Alignments: square-by-square ray walks | pieces on a ray from `ray[d][sq] & occupancy`, nearest first | 1.020 |
| s3 | a6f35ef | Trapped pieces: per piece, recomputed move squares | bits of the shared `attacks[sq]` | 1.034 |
| s4 | d328d6c | Attacks/defences: per piece control walk | targets = `attacks[sq] & occupancy` | 1.026 |
| s5 | e7047a4 | Blocked pieces: fixed point on the mailbox | same fixed point on bitboards | 0.999 (neutral) |
| s6 | 20ce308 | Winnability and passed-pawn count: 64-square scans | popcounts and file masks | 1.057 |
| s7 | 6b24848 | Sliders on open files, fianchetto: 64-square scans | per-file counts on bitboards | 1.007 |
| s8 | 7c6d77e | King terms: piece counts, queen positions by scan | popcounts, queen bitboard | 1.025 (one disturbed round 0.77) |
| s9 | 03a406e, reverted by 3ff5b67 | Check/queen-safety terms regenerate the side-to-move's legal moves | seed the eval move cache with the node's list | 0.987; lazy variant 0.993 -> reverted |

s5 is kept: it is neutral on speed and replaces ~80 lines of mailbox logic by a shorter
bitboard version. s9 is reverted: the seeded list is consumed too rarely to pay for itself.

## Deferred, with reasons

- Long-term mobility: sequential double accumulation; a popcount rewrite changes rounding.
- Weak squares: masks already cached by the pawn structure; the residual per-square loop is
  float multiplications in a fixed order.
- Pawn structure: sub-terms are scaled by the material-dependent `_adv`, so a pawn-hash
  cache is not exact without a redesign of the term.
- `repetition_count` -> full `get_zobrist_key`: the key is only incremental inside
  `add_to_history`; reuse needs a staleness flag. Estimated <= 0.9 %.
- `move_may_give_check`: already a tight bitboard test.
- Remaining 64-square scans in `get_space`/square controls and some pawn terms: float or
  order-sensitive accumulations, same constraint as long-term mobility.

## Measurement conditions

Another session ran an engine match (concurrency 2); it was paused for each measurement
batch. CPU load was sampled before each run (waited for < 30 %, observed 12-37 %).
Interleaved A/B rounds pinned to one core (`perf_compare.ps1 -Rounds 5 -Pin 0x800000`).
