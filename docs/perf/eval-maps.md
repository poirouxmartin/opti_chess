# Shared evaluation attack maps (branch `dev/poiroux/eval-maps`, 2026-12-22)

Base: `main` 259a025. Goal: compute the attack and control maps once per evaluation and share
them between the piece control maps (`add_piece_controls` semantics), short-term mobility and the
king attacker/defender terms. Constraint: evaluation strictly identical.

## Change

- `attacks.h` (new): the constexpr attack tables and classical-ray slider attacks of
  `movegen.cpp`, moved to a header (move generation code unchanged), plus king zones
  (Chebyshev distance 1 and 2), row masks and diagonal/straight line masks.
- `EvalControls` (board.h) gains, filled once by `compute_eval_controls`:
  - `attacks[sq]`: attack bitboard of the piece on `sq`, stopping on the first piece met;
  - `pawn_rays[sq]`: slider rays stopping on the first pawn met (what the king scans walk);
  - `pawn_controls[2]`: pawn control bitboards.
- `compute_piece_controls_bb<WithAttacks>` (eval_mobility.cpp) builds the control maps from the
  bitboards, with the same battery x-ray rule as `add_piece_controls` (a slider sees through
  friendly sliders of its line type). Used by `compute_eval_controls` and `sort_moves`.
  The mailbox `compute_piece_controls` / `add_piece_controls` stay for the callers that patch
  `_array` in place without updating the bitboards (eval_pawn.cpp x-ray recompute, queen safety).
- `get_short_term_piece_mobility`: knights, sliders and kings are one popcount
  (`attacks & ~own & ~enemy pawn controls`); pawns unchanged.
- `get_king_attackers` / `get_king_defenders` take the context: knights and sliders are popcounts
  of the shared bitboards against the king zones (front rows for defenders); pawns and kings keep
  their existing code.
- Long-term mobility is untouched: its blocking factors are floating-point products along each
  ray, not expressible as a popcount without changing the rounding.

## Identity checks

- `EvalMaps.TermsMatchGolden` (new gtest): FNV checksum of the four control maps, short-term
  mobility, the four king attacker/defender values, `sort_moves` order and the full evaluation
  over 4289 positions of fixed-seed random playouts from 7 start positions. Golden value captured
  on the base build (`0x88c4f335e2f3d03d`, identical with and without the eval cache, and on
  repeat); the branch reproduced it. After review the full evaluation value was dropped from
  the checksum (so that later evaluation tuning does not break the test) and the golden was
  re-taken on the branch, whose value sequence had matched the base one; the test also compares
  the bitboard control maps with the mailbox `compute_piece_controls` square by square (0
  mismatches).
- `opti_chess_cli bench 2000` signature `4e665a246af0ecc5` on base and branch, in all 20 runs below.
- CI gtest set (filter of AGENTS.md / harness.ps1): 193 tests, 193 passed.
- `scripts/harness.ps1 -NoBuild -NoGtest`: perft 7/7, UCI smoke `bestmove d2d4, bestmove a5b6`, ALL OK.
- `perft-suite`: 7/7 OK (chessprogramming.org counts).

## Measurements

MSVC 195237032, Release, both binaries built from the same tree; base = 259a025, branch =
final state of `dev/poiroux/eval-maps`. Every run pinned to logical core 23 (`-Pin 0x800000`)
at High priority, sides interleaved and alternated per round. The machine is shared with other
sessions: CPU load sampled at 9-28 % before the final runs (33-65 % during a first identical
pass on the pre-review binary, which gave bench ratio 1.083 [1.081-1.085] and eval ratio 0.941).

### Search speed: `scripts/perf_compare.ps1 -Rounds 5 -Pin 0x800000` (bench 2000)

| Round | base nodes/s | branch nodes/s | ratio |
|---|---|---|---|
| 1 | 67654 | 72842 | 1.077 |
| 2 | 66569 | 72766 | 1.093 |
| 3 | 67042 | 73202 | 1.092 |
| 4 | 66672 | 73259 | 1.099 |
| 5 | 67357 | 73564 | 1.092 |
| mean | 67059 (range 66569-67654) | 73127 (range 72766-73564) | **1.090 (1.077-1.099)** |

Perft (move generation, code moved, not changed): base median 79.07 Mnps [73.55-80.05],
branch 79.31 [76.01-79.61], paired ratio median 0.998 [0.993-1.033]: unchanged.

### Time per evaluation: `Perf.EvalNPS`, `OPTI_EVAL_CACHE=0`

Mean over the 8 positions of the test of 1 / evals-per-second, 10000 evaluations each.

| Round | base µs/eval | branch µs/eval | ratio |
|---|---|---|---|
| 1 | 6.275 | 5.900 | 0.940 |
| 2 | 6.325 | 5.913 | 0.935 |
| 3 | 6.313 | 5.900 | 0.935 |
| 4 | 6.300 | 5.900 | 0.937 |
| 5 | 6.338 | 5.963 | 0.941 |
| mean | 6.310 (range 6.275-6.338) | 5.915 (range 5.900-5.963) | **0.938 (0.935-0.941)** |

## Result

- Search: +9.0 % nodes/s on the bench (paired ratio 1.077 to 1.099 over 5 rounds), same
  signature, so the same tree is searched faster.
- Evaluation: -6.3 % time per evaluation (0.935 to 0.941). The bench gains more than the
  evaluation alone because `sort_moves` also builds its control maps from the bitboards.
