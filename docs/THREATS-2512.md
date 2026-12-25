# Missed threats, stability and old findings, 2026-12-25

Branch `dev/poiroux/threats-2512`, from main `dddd549`. Follow-up of
`docs/REGRESSION-AUDIT-1112.md`. Variant B of section 3 is the default evaluation since the end of 2026-12-25
(Martin approved it); the search is unchanged.

## 1. The lost game (P1400)

Stockfish 17.1 names four Black errors: 16...Qb8 (-129), 19...Qe5 (-296, 19...Be5 holds),
22...h6 (-277, 22...f6 holds), 24...hxg5 (mate). 12...dxc4, 17...gxf6, 18...Bxh2+ and
21...Bg5 were best or close to it.

`dddd549` still makes these errors at the number of iterations of a fast game: 19...Qe5 at
2000 to 5000 iterations, 22...h6 until about 4100.

Cause: the static evaluation, not a search bug.

- After 19...Qe5 20.Qh4 the static value is +336 for Black, Stockfish says -254. The king
  term finds 176 of weakness for the White king and 24 for the Black king, the one that gets
  mated: `get_king_safety` (`eval_king.cpp`) subtracts the defenders from the attackers, and
  the missing g-pawn costs almost nothing.
- The refutations are quiet moves (Rf3, Rg3, f4). Quiescence tries captures, checks and
  promotions only, so the search meets them only after enough iterations.

## 2. Error of the evaluation on ordinary positions

2100 quiet positions of 700 games, against Stockfish depth 12: mean error 225 cp,
correlation 0.64. Refitting the weights of the existing terms alone gives 148 cp. A second
sample (40,693 positions with Lichess evaluations) points the same way:

- the passed-pawn term reaches 300 cp in middlegames without any link to the result;
- trapped pieces, queen safety, long-term mobility, weak squares, open files and square
  controls weigh too much; short-term mobility weighs too little.

## 3. Rebalanced weights, measured

Same binary, weights given by `OPTI_EVAL_WEIGHTS` and `OPTI_PP_MID` (`docs/ENVIRONMENT.md`):

```
OPTI_PP_MID=0.1
OPTI_EVAL_WEIGHTS=king_safety=0.55,trapped_pieces=0.1,queen_safety=0.1,long_term_piece_mobility=0.05,short_term_piece_mobility=0.2,weak_squares=0,open_files=0,square_controls=0,alignments=0.9,attacks=0.6
```

Variant A is this line. Variant B keeps `king_safety=1.0`.

| Measure | Current | Variant A | Variant B |
|---|---|---|---|
| Match against the current weights, 600 games | | 56.2%, +43 Elo [+18, +68] | 59.6%, +67 Elo [+41, +94] |
| Puzzles, 500 iterations, first 4998 | 4068 | 4048 (chi2 1.15) | 4091 (chi2 1.87) |
| Average loss per move at 1000 iterations, 1347 positions | 46.5 cp | 44.7 cp | 44.5 cp |
| CI test set | 203 passed | 3 failed | 1 failed |

The matches use 1500 iterations per move for both sides, 300 balanced start positions (book
line plus 2 to 4 random plies, within 70 cp for Stockfish depth 12) played with both
colours. The start positions share no game with the samples of section 2. The interval is
computed on game pairs.

- Both variants are stronger. Neither puzzle difference is significant (chi2 below 3.84).
- Variant B fails `EvalIdentity.FullEvaluationGolden` only: a checksum of the evaluation, which
  any change of weight breaks. Its comment says to capture it again on an intentional change.
- Variant A also fails `Search.RootChoiceWonPositionPlaysValue` and `Puzzle.Dxh7MateAnnounced`.
- On the lost game, variant B plays 22...f6 from 1800 iterations (4100 before), but still
  hesitates on move 19: Qe5 or Qf4 up to 5000 iterations. Variant A avoids Qe5. The formula
  of the king term is the remaining cause; lowering its weight did not add strength in the match.

Variant B on the clock (10+0.1). The match against the current weights uses 150 new start
positions:

| Opponent | Current weights | Variant B |
|---|---|---|
| current weights, 300 games | | 62.7%, +90 Elo [+53, +129] |
| Stockfish 17.1 `UCI_Elo 1800`, 200 games each | 65.8%, +113 [+72, +157] | 66.0%, +115 [+71, +163] |
| may2023, 100 games each | 77.5% | 80.0% |
| dec2024 | 74.7% (97 games) | 83.5% |
| jul2025 | 94.0% | 94.9% (99 games) |
| dec2025 | 85.0% | 92.0% |

The gain is clear against the current version, much less against other opponents: +4.8 points
+-4.8 over the four old builds, +0.2 +-8.0 against Stockfish, +3.3 +-4.2 (z 1.54) for the five
together. A direct match between two close versions exaggerates the difference. Variant B is
not weaker anywhere, but its gain against a foreign engine is not proven: about 1000 games
each against Stockfish would be needed to see 30 Elo.

Recommendation: adopt variant B (no loss anywhere, one red checksum to capture again), then
rework the king term as a separate measured change.
Adopted by Martin on 2026-12-25: variant B is the default, "Current" in the tables above is the
former evaluation. `EvalIdentity.FullEvaluationGolden` is captured again (`b375602ab4cc4336`) and
the bench signature becomes `3384bac55740e95b`. The former weights still give the former values
(`bd5117c5586eaf3b`, `05621b5e60302572`), so nothing else changed:

```
OPTI_PP_MID=1.0
OPTI_EVAL_WEIGHTS=trapped_pieces=0.55,queen_safety=0.7,long_term_piece_mobility=0.2,short_term_piece_mobility=0.05,weak_squares=0.25,open_files=1,square_controls=0.2,alignments=0.7,attacks=0.5
```

`Puzzle.DisplayRepetitionCut` turned red with these weights, for a pool of 30000 nodes only (20000,
40000, 60000, 100000, 200000 and 500000 pass). Its pool was already full before the step where it
fills it, and the played move changed by the 50% rule of `docs/ROOT-CHOICE.md`: Qd3 (value 100) went
from 559 to 733 visits against 1347 for Qe1 (value 56). The test now starts from a pool with free
room, with the same checks; it passes with the former and the new weights.

## 4. Unstable thinking (P1394)

The GUI-only defect (a quiescence cut short stored as an exact value, up to 1100 cp off) is
fixed on main by `b8e2f32`; `Search.AbortedLeafValueNotPublished` passes: 0 wrong value out
of 408.

Same measure as `docs/REGRESSION-AUDIT-1112.md` section 4 (40 positions, 20,000 iterations,
number of positions with a sign flip of 200 cp or more, or a step of 300 cp or more):

| | Flips after 2000 it. | Steps after 2000 it. | Flips, whole search | Steps, whole search |
|---|---|---|---|---|
| December 11, DAG | 2 | 3 | 3 | 9 |
| `dddd549`, DAG (default) | 1 | 3 | 2 | 9 |
| `dddd549`, tree | 1 | 5 | 2 | 8 |
| `dddd549`, DAG, variant A | 1 | 3 | 1 | 5 |

The search value is stable after about 2000 iterations. What remains are swings at the start
of each search.

## 5. Puzzles (P1395)

`Puzzle.LichessBenchmark5000`, 500 iterations, seed 42: 4070/5000 on `dddd549`, 4069 on
December 11 (12 puzzles changed each way among the first 4998). CI test set, which holds the
tactical, mate, strategic, defensive and endgame suites: all passed. perft-suite 7/7.

## 6. GUI: a move played while the memory is freed (P1393)

The first move after a long think shows in 33 to 92 ms (fix `471c2e4`, on main). A second
move played right after waited until the worker had freed the dropped subtrees: 2314 ms
after 60,000 iterations, measured in the real GUI. The worker now frees them in one sweep of
the arena (2760 ms before, 40 ms now) and stops as soon as the search is stopped. The second
move takes 6.6 ms. Test: `GuiMovePerf.DrainStopsForTheNextMove`.

## 7. Status of the 17 findings of the December review (P1396)

| # | Finding | Status |
|---|---|---|
| 1 | Aborted quiescence stored as exact | fixed, `b8e2f32` |
| 2 | Refuted-looking moves starved | open, strength work: `OPTI_AVG_CAP` and `OPTI_TRUST_PRIOR` never measured by a match |
| 3 | Quiescence expensive, hardly pruned, no quiet threat | open, strength work |
| 4 | Quiescence children searched again on expansion | open, speed |
| 5 | Stand-pat floor on partly expanded nodes | in check: fixed, `31252d8`; otherwise by design until every move is expanded |
| 6 | Passed-pawn prior active, comment says off | documented in `docs/ENVIRONMENT.md`, value never measured by a match |
| 7 | Backup is a correct minimax | no defect |
| 8 | TT and `node_map` cleared on every move | open: early swings of section 4 |
| 9 | Cost of `Node::reset` | fixed for a played move, section 6 |
| 10 | Recycled slot linked by the DAG | fixed, `0aa2cd1` |
| 11 | Two full arenas and one allocation per board at start | open, start-up time and memory only |
| 12, 14 | Stale key and stale move list after a partial copy | no reader of the stale data (`docs/STABILITY-1612.md`) |
| 13 | Evaluation cache generation never bumped | harmless: no evaluator changes after construction |
| 15 | TT key without the half-move clock | harmless: the table is cleared for each search |
| 16 | `_parent_refs`, `_parent_moves` never filled | open, dead memory in each node |
| 17 | Slot freed into the arena of another thread | fixed for a played move, `471c2e4` |

New in this pass:

- the evaluation errors of sections 1 and 2: open, see section 3;
- `eval_king.cpp` reads the square left of the a-file before it checks the column. The value
  is not used in that case: no effect on the result.

`docs/AUDIT.md` listed B-14, B-15 and B-16 as open although they were fixed (B-14 only for the
abort case): corrected.

## 8. Strength against the old builds (P1392)

Direct matches of `dddd549`, 10+0.1, 50 balanced start positions with both colours:

| Opponent | Games | Score of `dddd549` | Elo [95% CI] |
|---|---|---|---|
| may2023 `ceca8eb` | 100 | 77.5% | +215 [+148, +301] |
| dec2024 `e11fe02` | 97 | 74.7% | +188 [+119, +275] |
| jul2025 `4ff4667` | 100 | 94.0% | +478 [+375, +708] |
| dec2025 `aeef7ef` | 100 | 85.0% | +301 [+224, +414] |

The current version beats every old build. The December matches against Stockfish also put the
current version first (`docs/REGRESSION-AUDIT-1112.md` section 1). No strength regression.

Four games are missing (three against dec2024, one of variant B against jul2025): an illegal
move stopped them. In the two positions that the logs keep, the old build was to move. The
matches without an old build lost no game.

## 9. Level of play (P1401)

`dddd549` scores 65.8% over 200 games against Stockfish 17.1 limited to `UCI_Elo 1800`
(+113 [+72, +157]) at 10+0.1; it was 63.7% over 150 games on December 11 (another set of start
positions). This is a level among engines at a fast pace. No game against a human was
measured, and the quiet threats of section 1 can still be missed in a fast game.

## 10. DAG by default

`87854b0` (merge `fe917bd`) is on `origin/main`; `Uci.GamesUseTheDagByDefault` passes.
