# Best value or most explored move? (2026-12-29)

Two positions of the same game, analysed in the GUI:

1. `1r2qrk1/p1p2p2/6p1/2bP4/P5Q1/1P3N2/2P3P1/R1B2K1R b - - 2 22`: the value is stable, but some moves show a
   score of 0.85 instead of 0.99.
2. `4kr2/prp3Q1/3b1ppB/3P4/P7/1P3N2/2P3P1/R4K2 w - - 4 29`, at the end of one of its variations: the move shown is
   Qe7+, which loses the queen.

The choice between best value and most explored move is not the cause. Both come from the quiescence search.

## Cause

Quiescence was fail-hard. When a bound read from the transposition table cut the search, the node stored **the bound of
the window** (alpha or beta) as its value, not the bound found. After the best move is searched, alpha is its value: every
refuted move cut by the table then got exactly the value of the best move, with the uncertainty of the table entry, which
belongs to another line. The hash order of the children decided which of the tied moves was "the best".

- The value stays right: the tie is on the value of the best move.
- The score (win probability) is wrong: it is computed from the value **and** the uncertainty, taken from the refuted move.
- The main move is wrong: the refuted move can be the one shown.

Position 1, before the fix, 92,000 iterations, arena of 150,000 boards: Qe3 shown at 0.950, f5 at 0.879 for +16.17, Qe7
and f6 at 0.819 for about +15. The line of Qe7 ended on a tied quiescence node with an uncertainty of 0.38, against 0.013
for the position searched alone. White is winning after every move (Stockfish 19, depth 20: -9.4 for Black at best).

Position 2, as found in that tree: 1 visit, no child, value read from the table: +17.79, static +14.59, score 0.845,
uncertainty 0.318. Qe7+ searched alone by quiescence is worth -0.58, with an uncertainty of 0.317. Stockfish 19, depth 20:
Qxg6 +16.3, Re1 +16.2, Nd4 +15.6, Qe7+ +3.7.

## Fix

Fail-soft quiescence (`Node::quiescence`): the bound found is kept, stored and returned, with its own uncertainty. When
no move reaches alpha the node returns the best score found; a move skipped by delta pruning counts for its optimistic
estimate, so the result stays an upper bound. If two moves still tie, the one that scored best is kept.

| | Before | After |
|---|---|---|
| Position 1, scores under 0.97 shown for a won value (2,000 to 24,000 iterations) | 365 of 7,772, lowest 0.879 | 0 of 7,833, lowest 0.982 |
| Same, up to 92,000 iterations, arenas of 150,000 and 500,000 boards | 869 and 965 | 0 and 0 |
| Quiescence nodes whose shown move is tied with another (sample of 3,000) | 293 and 361 | 68 and 31 |
| Position 2 in the tree of position 1 | +17.79, score 0.845 | +17.79, score 0.996 |
| Position 2 from two moves earlier, move shown | Qxf8+ (worth +6.48 alone) | Qxg6 |

## Strength

Reference: `a2d061a`.

| Check | Before | After |
|---|---|---|
| Puzzles, 500 iterations | 4,104 | 4,101 (12 won, 15 lost, chi2 0.15) |
| Puzzles, 2,000 iterations | 4,313 | 4,321 (28 won, 20 lost, chi2 1.02) |
| Nodes on the 2,000-iteration run | 195,482,153 | 193,927,225 |
| Bench speed, 7 interleaved runs | 1 | 0.984 (0.942 to 1.035) |

Matches, 1,500 iterations per move, each opening played with both colours:

| Match | Games | Result | Score | Elo (95 %) |
|---|---|---|---|---|
| 1 | 400 | +133 =119 -148 | 48.1 % | -13 (-42 to +16) |
| 2, other openings | 1,200 | +447 =322 -431 | 50.7 % | +5 (-12 to +21) |
| Both | 1,600 | +580 =441 -579 | 50.03 % | 0 (-14 to +15) |

No measurable difference in strength. The fix corrects the score and the move shown; it is not a gain in Elo. The matches
are at a fixed number of iterations: no match on the clock was played.

## Best value or most explored: three questions

Measured on the fixed engine, 5,000 puzzles, 500 iterations, seed 42.

**Move played**: best value among the moves with at least half the visits of the most visited one. Kept.

| Rule | Solved | Against the current rule |
|---|---|---|
| Most explored | 4,088 | 14 won, 27 lost, chi2 3.51 |
| Best value among 50 % of the visits (current) | 4,101 | |
| Best value | 4,109 | 16 won, 8 lost, chi2 2.04 |

No difference is significant (threshold 3.84). The 50 % rule protects from a move hardly searched.

**Value backed up**: the value of the best child. Kept. Backing up the most visited child solves 3,300 (133 won, 934 lost,
chi2 600); that variant also turns the exact refresh off, so the figure is an order of magnitude.

**Variation shown**: the most visited move, ties by value. Not changed here. 240 balanced positions, 5,000 iterations,
plies 2 to 8 of the variation, each move judged by Stockfish 19 at depth 12 (measured again on 2026-12-30, with other
positions: the first measure used Stockfish 17, same order of the three rules):

| Rule | Mean loss (cp) | Moves losing 300 or more | Value of the move differs from the value shown |
|---|---|---|---|
| Most visited (current) | 48.4 | 2.6 % | 21.0 % |
| Best value | 59.5 | 4.7 % | 7.5 % |
| Best value among 50 % of the visits | 50.3 | 3.1 % | 14.6 % |

The pure best value shows more blunders. The rule of the move played is as good as the current one and agrees more often
with the value shown.

## Not changed

`refresh_graph_values` rewrites the value of a node and keeps the uncertainty of its previous best line. In position 1 it
leaves 2 or 3 nodes of about 2,750 with a score more than 0.02 away from the child giving the value, none above 0.1.
