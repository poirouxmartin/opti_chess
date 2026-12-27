# Largest evaluation errors, 2026-12-26

Branch `dev/poiroux/eval-outliers-2612`, from the test version `03fc973`. Reference everywhere:
Stockfish 17.1, depth 20 on the game, both values cut at 1000 cp. Values in centipawns,
positive = good for White.

## 1. The 1+0 game

97 positions. Mean error of `03fc973`: static evaluation 146, quiescence 119, search of 2000
iterations 95, search of 20,000 iterations 79.

An error that goes away with more iterations is counted as a search error; one that stays while the
static value is also wrong is counted as an evaluation error.

| Position after | Stockfish | Search 2k | Search 20k | Static | Cause |
|---|---|---|---|---|---|
| 39.Re2 | -365 | -3 | -232 | -34 | search: 39...f5 found late |
| 40...Kd6 | -394 | -131 | -277 | +50 | search and evaluation: Black passed pawns too low |
| 21...Bxf5 | +357 | +130 | +29 | +30 | search: misses the quiet move 23.Kh1 |
| 22.Bxf5 | +395 | +52 | +108 | +493 | search: the static value is right |
| 22...Qxd4+ | +395 | +52 | +108 | +345 | search: the static value is right |
| 15...Ra7 | +362 | +144 | +276 | +135 | evaluation: uncastled Black king too cheap |
| 15.e4 | +266 | +88 | | | evaluation: same |
| 12...b6 | +242 | +87 | | | evaluation: same |
| 24 to 25 | about +190 | | | +12 to +30 | evaluation: minor piece against pawns |
| 44...Kxd5 | -554 | -349 | -354 | -302 | evaluation: Black passed pawns too low |
| 46.Ng5 | -536 | | | -319 | evaluation: same |

One game does not show a general cause: here the passed pawns are too low, on thousands of
positions they are too high (section 2).

## 2. Causes confirmed on other positions

For each term, the factor that fits Stockfish best, by robust regression on all terms together
(1.0 = the term is right, 0 = useless, negative = wrong way), on two independent sets:

| Term | Phase | Set 1 | Lichess set |
|---|---|---|---|
| King safety | attacking potential below 0.20 | -0.21 ± 0.17 | -0.68 ± 0.14 |
| Passed pawns | progress from 75 %, four bands | 0.29 / 0.50 / 0.53 / 0.48 | 0.02 / 0.07 / 0.69 / 0.65 |

- King danger was counted even when the other side had too little left to mate: an active king in an
  ending was read as an attacked one, up to 200 cp the wrong way.
- Passed pawns in endings were worth about twice too much while a piece could stop them.
- Middlegame: the two sets disagree, no term stands out, nothing was changed. The lukewarm values with
  an uncastled king (moves 12 to 20 of the game) are **not fixed**.

## 3. Changes

- `eval_king.cpp`: king danger fades out between attacking potential 0.3 and 0.1. A lone king facing
  mating material keeps the whole term, which drives it to the edge.
- `eval_pawn.cpp`: passed pawns times 0.6 in endings while a piece remains (`OPTI_PP_PIECES`).
- Tests, written first and red before the fixes: `EvalKing.KingDangerNeedsMaterialToMate`,
  `EvalPawnStructure.PassedPawnsWorthLessWithPieces`.

## 4. Static error before and after

6521 positions never used for the tuning:

| | `03fc973` | After |
|---|---|---|
| All | 157.8 | 152.5 (-5.3 ± 0.8) |
| Endings (progress from 75 %) | 188.6 | 175.6 (-13.0 ± 2.1) |
| Endings within 400 cp for Stockfish | 152.5 | 136.8 (-15.6 ± 5.0) |
| Middlegames | 137.7 | 137.4 |
| Positions more than 300 cp off | 994 | 900 |

The Lichess set was used to choose the phases, so it is only a cross-check: 161.7 to 157.0, endings
261.1 to 249.6.

**The 1+0 game itself does not improve**: static 146.5 to 147.2, search of 2000 iterations 95.2 to 99.3.

## 5. Strength

| Match | Games | Score | Elo [95 % CI] |
|---|---|---|---|
| New against `03fc973`, 1500 iterations per move, 300 start positions with both colours | 600 | 54.6 % | +32 [+8, +56] |
| `03fc973` against Stockfish 1800, 10+0.1 | 200 | 68.8 % | +137 [+91, +188] |
| New against Stockfish 1800, 10+0.1 | 200 | 68.2 % | +133 [+87, +183] |

The direct match shows a gain. Against Stockfish the two versions are level: the difference of 4 Elo is far
below what 200 games can show (about ±65 on the difference), so -10 Elo cannot be excluded by that match alone.

Lichess puzzles, 5000: 4088 to 4073 at 500 iterations (chi2 1.41), 4081 to 4087 at 0.1 s (chi2 0.23): no
significant change.

## 6. Tests

Perft 7/7, Fine #70 solved at 5500 iterations as before. Two tests of the CI set are red, both left as they are:

- `EvalIdentity.FullEvaluationGolden`: checksum of the evaluation, broken by any change of the evaluation. To capture
  again if this version is adopted.
- `TranspositionTable.QuiescenceRepetitionDrawNotStored`: it needs a position where White wants the
  repetition. The new evaluation moves that position from -122 to +89 (Stockfish: 0.00), so White no longer wants it. The
  rule it checks was not seen broken: the test is green with `OPTI_PP_PIECES=1.0`. It needs another position.
