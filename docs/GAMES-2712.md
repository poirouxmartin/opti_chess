# Two games of 2026-12-26 and 2026-12-27

Engine of the test version `03fc973`. Reference: Stockfish 17.1. Values in centipawns, positive = good for
White, the bot plays Black. Iterations are search iterations of our engine.

## 1. 44+0 game: the clock stopped before the mate (P2237)

**Why the bot stopped playing.** The game was followed on chess.com. White had 2.3 s left; our copy of
White's clock reached zero before the one of the site. The flag stopped our game clock, and a bot whose clock
does not run never moves. White then played 25.Kh1 on the site. The PGN shows it: no clock on 25.Kh1 and
25...Rxh2#, and `TimeControl 44+0`, which `stop_time` rewrites with the time left.

**Why Rxh2# was missing.** The search never visits a finished position, so a mate in one has no visit. The
variations are sorted by visits: 25...Rxh2# and 25...Rg1# (also mate) came last of 46 moves. The table of
five lines and the arrows, which want at least 3 % of the visits, showed Rg1# only. The bot itself does pick a
mate in one when its clock runs.

**Fix.** On a site, the clock stays at zero and the game goes on; mates in one come first in the variations, the
table and the arrows. Tests, red before the fix: `GuiPanel.OurClockDoesNotStopAGameOfASite`,
`GuiPanel.EveryMateInOneIsShown`, `GuiMoveTree.BotFinishesASiteGameAfterZero`.

## 2. 10+0 game: the opening (P2238)

White after move 5 is at +192 (depth 22) or +244 (depth 26), not lost by one blunder but by four small ones:
2...Qxd5 (15), 3...Qe6+ (42), 4...Qg6 (40 to 64), 5...Nf6 (22 to 72). 6...Qxg2 is Stockfish's own choice.

**Cause: the evaluation, not the search.** The value barely moves with 80 times more search, and stays
far from Stockfish; the order of the moves stays wrong:

| Position after | Stockfish d26 | Static | 2k it. | 10k | 40k | 160k |
|---|---|---|---|---|---|---|
| 3...Qe6+ (played) | 108 | 71 | 64 | 67 | 68 | 72 |
| 3...Qd6 | 69 | 84 | 118 | 128 | 102 | 107 |
| 5...Nf6 (played) | 244 | 34 | 113 | 88 | 123 | 107 |
| 5...Qd6 | 172 | 116 | 193 | 174 | 193 | 193 |
| 10...Na6 (played) | 297 | 121 | 152 | 131 | 134 | 122 |

The queen that goes out early gains short-term mobility (72 cp between 5...Qd6 and 5...Nf6 on the activity
terms, half of it mobility) and nothing counts the time White gains by attacking it.

**General cause, measured.** On four sets of openings (8,300 positions), the short-term mobility counts about three
times too much at the start of the game: best factor 0.28 ± 0.04, 0.22 ± 0.04, 0.36 ± 0.11, 0.44 ± 0.09. A term
"queen out with undeveloped pieces" is not confirmed: the four sets disagree.

**Fix tried, not kept.** Mobility times 0.35 at the start, back to 1 at 25 % of progress:

| Measure | Result |
|---|---|
| Static error, 4633 openings not used for the tuning | 76.5 to 66.4 cp (-10.1 ± 0.8) |
| Moves played in 2400 openings, 2000 iterations | +0.9 ± 1.2 cp per move: no clear gain |
| This game | 5...Nf6 valued 56 instead of 123 at 40k: no better |
| Direct match, 1500 iterations per move | 309 games of 600 (stopped): 49.5 %, -3 Elo [-24, +17] |

The values shown in openings would be closer to Stockfish, but the engine does not play better: the change is not
in the code. To take it up again: multiply the short-term mobility of `eval_core.cpp` by
`0.35 + 0.65 * min(1, _adv / 0.25)`.

## 3. 10+0 game: the big errors (P2239)

Loss = Stockfish depth 22, against its best move. "From" = iterations from which our engine stops playing the
error. Time and iterations: the bot itself, on this PC, with a plausible clock (the PGN gives no clock, so the time
really used in the game is not known).

| Move | Loss | Best | From | Bot here | Cause |
|---|---|---|---|---|---|
| 10...Na6 | 104 | h6 | up to 12k only | 22.5 s, 80k | evaluation: more search makes it worse |
| 16...Bc6 | 223 | Bh6 | unstable | 4.8 s, 11k | evaluation: -38 at 160k, Stockfish +223 |
| 22...Rb8 | 85 | O-O-O | never | | evaluation: king left in the centre costs nothing |
| 23...e6 | 468 | Kd8 | 50k | 1.6 s, 8k | search: 24.Nf5 is a quiet sacrifice, found late |
| 25...Kd8 | 113 | Kf8 | 25k | 4.8 s, 19k | search |
| 26...Rf8 | 252 | Nd5 | 50k | 3.9 s, 11k | search: 27.Qg5 found at 40k |
| 31...exd5 | 208 | e5 | 25k | 5.0 s, 31k: plays e5 | search |
| 34...Rbe8 | 103 | Rb5 | 100k | 18.2 s, 114k | evaluation: all rook endings look alike |
| 38...gxf3 | 109 | Ke5 | never | | evaluation |
| 44...Bb5 | 164 | Ke6 | 50k | 6.4 s, 99k | evaluation, then search |
| 45...Bf1 | 279 | Ke4 | see below | 11.9 s, 180k | evaluation |

- **Search errors** (23, 25, 26, 31): the right value is there with enough iterations. The bot moves faster
  when one move takes most of the visits, so it plays 23...e6 after 1.6 s of a 400 s clock. Keeping half of the normal
  time would not be enough here (about 20k iterations, 50k needed).
- **45...Bf1**: a new search always plays Ke4. With the tree kept from the previous moves, as in a game, Bf1 wins in one
  run out of four: our engine sees 40 cp between the two moves, Stockfish 400.
- From move 27 on, Black is lost (above 400): the errors of moves 34 to 45 do not change the result. The draw came
  from the errors of White, 50.Nc3+ (362 to 41) and 53.a4 (47 to 0).

No fix for these: the search errors need more visits on quiet sacrifices, the evaluation errors are several and none
is general enough to be corrected without a risk for the strength.
