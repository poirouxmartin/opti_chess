# Direct match: stability pass (259a025) vs previous main (d64e299), 2026-12-22

## Question

The stability pass (dev/poiroux/stability-1612, merged into main at 259a025) contains one change
that acts in timed games: a quiescence search cut short by a deadline abort no longer publishes
its partial value (b8e2f32). The claimable-draw reopening never fires in strength_match games
(the script ends the game first) and the DAG fixes do not apply (games run in tree mode).
Does the pass change playing strength?

## Setup

- A = `opti_chess_cli` built from 259a025, B = built from d64e299 (same machine, same VS18 build tree setup).
- `scripts/strength_match.py --engine A --opponent-uci B --tc 10+0.1 --concurrency 2`
  (new `--opponent-uci` option: plain UCI opponent, no strength limit).
- 25 openings x 2 colours = 50 games per batch, 12 batches = 600 games.
- Another session was running perf measurements on the same machine; the match was paused for
  them and interrupted batches were rerun from scratch (only complete batches are counted).

## Result

| Games | A wins | Draws | B wins | Score A | Elo A-B | 95% CI | LOS |
|---|---|---|---|---|---|---|---|
| 600 | 249 | 112 | 239 | 50.8% | +5.8 | -19.3 .. +31.0 | 67.5% |

Per batch (score of A, %): 48.0, 57.0, 49.0, 48.0, 57.0, 48.0, 53.0, 52.0, 52.0, 54.0, 47.0, 45.0.
The script prints per-batch results with whole-number Elo; the totals above pool the 600 game
lines of the 12 batch logs: Elo from the mean score, 95% CI from the per-game standard error
(same formula as the script), LOS = 0.5 * (1 + erf((W - L) / sqrt(2 (W + L)))).
Terminations: checkmate 488, threefold 56, insufficient material 35, fifty moves 15, stalemate 6.
No time forfeit and no illegal move on either side.

## Conclusion

No measurable strength difference at 10+0.1: +5.8 Elo with a 95% interval of -19 .. +31,
so a loss larger than about 19 Elo is excluded but a gain of up to about 31 Elo is not. It is a correctness change (no corrupted values after an abort, always a legal
move), not a strength change. Resolving a difference below 20 Elo would need several thousand
games or an SPRT run.
