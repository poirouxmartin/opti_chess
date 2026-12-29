# Fine #70, the stopped bot and two games of 2026-12-27

Base: `8e44cd9`. Reference: Stockfish 17. Values in centipawns, positive = good for White. Iterations are search
iterations of our engine.

## 1. Fine #70: values that never settled

`8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1`. Only 1.Kb1 wins.

**Reproduced** with the batches of the GUI worker (100 iterations, `GUI::search_batch`), 10 000 to 230 000 iterations:
129 values of 3003 were wrong. Kb1 fell to 0 while Ka2 and Kb2 rose to +974, again and again, whatever the time
spent. In played games (stop, then moves shown as winning), 35 drawing moves were shown as winning and 19 lost
positions of Black as holding.

**Cause 1.** In the DAG a node is shared by several lines. Between two exact refreshes, its stored value was computed
from the line of the moment: a child that repeated a position of that line counted as a draw, and the result was kept
for every other line. A won node reached through its own winning line was stored as a draw; a position held by a
repetition was stored as won. The refresh repaired the graph, the next iterations broke it again: more time did not help,
and the state kept when the analysis was stopped was a matter of luck.

**Cause 2.** In analysis, a position already played once counted as a draw. The rule asks for the third occurrence: a
winning move back to a known position was shown as 0.

**Fix** (`ab30786`). A shared node stores the best *stored* value of its children, whatever the line. The exact refresh
already satisfies that rule, so a visit that learns nothing changes nothing. The value for the line goes up apart
(`BackupResult`). While the user analyses without a bot, a played position is a draw at its third occurrence
(`g_game_threefold`); games keep the second occurrence, measured stronger.

| `GuiAnalysis.*` | `3ff5ac5` (before) | now |
|---|---|---|
| Wrong values, one long analysis | 129 of 3003 | 0 of 6603, up to 230 004 nodes |
| Lowest Kb1 / highest other move | 0 / +974 | +568 / 0 |
| Draws shown as wins, played games | 35 | 0 of 792 |
| Losses shown as holding, played games | 19 | 0 of 792 |

The limit is the first 10 000 iterations: before Kb1 is found (5500 iterations), the values are those of a search that has
not seen the win yet.

**In the real window**, driven by a script: 214 300 iterations then stop, Kb1 +12.59 (score 0.999), Ka2 and Kb2 0.
Second run, 11 moves played after a stop at 144 000 iterations: the 67 values shown agree with Stockfish and with
the table of the test.

**Not changed.** The variation shown under a drawing move can still end with a win for White: only its value is right.

## 2. The bot stopped when its opponent's clock reached zero

In a local game the clock stopped as soon as one flag fell, and a bot plays only while the clock runs. When the user plays
by hand the moves of another program, our clock of that side reaches zero first. Only the bot's own flag ends the
game now (`GUI::check_flag`, `cfc3d4b`). The same commit keeps the move number and the 50-move clock of the game: the board
taken from the search graph had those of the line that created it (PGN without moves 29 and 44, two moves 33).

## 3. The two games of 2026-12-27

White is the current engine (`8e44cd9`), Black a version of 2023, then one of 2025. White won both. Moves where White
lost 40 centipawns or more:

| Game | Move | Best | Before | After |
|---|---|---|---|---|
| 2023 | 11.Qf3 | Be2 | 211 | 118 |
| 2023 | 12.Nb5 | Nxd5 | 297 | 110 |
| 2023 | 14.Qxf4 | exf4 | 142 | 20 |
| 2023 | 15.b3 | c4 | 164 | 82 |
| 2023 | 18.Qe5 | O-O | 126 | 0 |
| 2023 | 22.Kf1 | g4 | 77 | 1 |
| 2023 | 24.Qe5 | g4 | 267 | 124 |
| 2023 | 25.f4 | Bxh5 | 130 | -37 |
| 2023 | 26.Kf2 | Bxh5 | 325 | 4 |
| 2023 | 29.Rbc1 | Rhc1 | -17 | -84 |
| 2023 | 44.Rh7 | Kd4 | 326 | 241 |
| 2023 | 46.Kf3 | Kd4 | 429 | 249 |
| 2025 | 23.Rd6 | Rxd8 | 322 | -94 |
| 2025 | 29.Rc8 | f3 | -89 | -199 |
| 2025 | 31.Rh8 | a5 | -123 | -344 |

In the 2023 game White is never worse than -84. In the 2025 game White is lost after 31.Rh8 (-344); Black gives it back at
once.

**Causes.**

- *Evaluation.* 12.Nb5, 14.Qxf4 and 26.Kf2 are chosen by both versions of the search at nearly every budget up to 64 000
  iterations. 26.Bxh5 is valued -156 where Stockfish gives +325; 31.Rh8 is valued -64 where Stockfish gives -330.
  More time does not change them.
- *Search.* 23.Rd6 was played on a value of +152 given by 23...Rxd6. That reply had 166 visits of 9134, and its
  refutation 24...Rc2+ 2 visits of 139.

## 4. Search: check the reply that gives the value

The value of a node is the one of its best child, but the visits followed the scores only: the value could rest on a reply hardly
searched. Now, while the child giving the value has less than half of the visits of the node, it is the next one
searched (`VALUE_CHILD_SHARE`, `Node::pick_random_child`). When two children tie for the value, or when
that child repeats the line, the scores decide as before.

Shares of 0.1, 0.25, 0.4, 0.5, 0.65 and 0.8 gave 4085, 4084, 4091, 4110, 4088 and 4048 puzzles; 0.5 was kept, then the rule on
tied values was added (4104). The share was chosen on these puzzles, so the matches of section 5 are the independent check.

| Measure | Before | After |
|---|---|---|
| Puzzles, 500 iterations | 4073 of 5000 | 4104 of 5000 (52 lost, 83 won, chi2 6.67) |
| Fine #70 ladder, S1 S2 S4 S5 S6 S7 | 1000 2000 6000 6000 5500 7000 | 500 1500 6500 6000 6500 5500 |

Matches: section 5. Test: `GuiAnalysis.TheReplyGivingTheValueIsCheckedFirst`, on four positions of the games (without the
rule, 64 searches of 188 go to another reply).

**What it does not do.** On the fifteen positions of section 3 the average loss does not move: 129 cp before and 130 cp after at 64 000
iterations, 152 and 137 at 16 000. Single moves get better (24.g4, 29.Rhc1, 46.Rh7+ keeping the win),
others worse.

**23.Rd6, still open.** The move is still played at 64 000 iterations (+153, Stockfish -94). In a search of 30 000
iterations from the position after 23.Rd6, 23...Rxd6 gets 8101 visits and stays at +134 (Stockfish -97), because of one node: after
24.cxd6 Rc2+ 25.Ke1 (827 visits, +134, Stockfish -276), 25...Rc6 is valued +507 after 10 visits. That value comes from
26.d7, seen once: its quiescence search does not find the quiet check 26...Rd6+, which wins the pawn back. Alone, the position after
25...Rc6 falls to -43 in 100 iterations. A reply that looks bad at first gets too few visits to be corrected, and the new rule
does not help there: it only acts inside a node that is visited. This is the next thing to work on in the search.

**Tried, not kept.** Final choice of the move among those with 30 % or 15 % of the visits of the most visited one instead of 50 %
(`OPTI_ROOT_ROBUST`): 5 puzzles lost and 7 won at 30 %.

Checking the reply that gives the value before all the moves of a node are opened: 23.Rd6 falls to +22, as it should, but
310 puzzles are lost and 120 won with a share of 0.3, 209 and 107 with 0.15, 177 and 107 with 0.1. Limited to replies worth
200 more than the static evaluation it is neutral (11 lost, 13 won) and 23.Rd6 stays at +126. The idea is right for long searches and costs
too much in short ones: the way to go is a check that costs less.

## 5. Matches

`8e44cd9` is "before", `6ee00a3` "after". Both versions played at the same time, so under the same load.

| Opponent | Games | Before | After |
|---|---|---|---|
| Stockfish 1800, 10+0.1 | 200 | 69.2 %, +141 [+96, +191] | 76.2 %, +203 [+155, +258] |
| Version of 2023 (`ceca8eb`), 10+0.1 | 50 | 77.0 % (35 won, 7 drawn, 8 lost) | 89.0 % (43, 3, 4) |
| Version of July 2025 (`4ff4667`), 10+0.1 | 50 | 96.0 % (46, 4, 0) | 96.0 % (47, 2, 1) |
| Version of December 2025 (`aeef7ef`), 10+0.1 | 50 | 94.0 % (45, 4, 1) | 94.0 % (46, 2, 2) |

"After" against "before", 147 balanced start positions, both colours, 294 games each: 61.7 % at 1500 iterations per move, +83 Elo
[+47, +121]; 59.9 % at 5+0.05, +69 Elo [+34, +107].

How often our engine stands worse in the games against the old versions (Stockfish 17, 60 ms after each of its moves, 50 games
each):

| Opponent | Games worse than -100 at some point | Games worse than -300 | Moves played worse than -100 |
|---|---|---|---|
| 2023 | 29 to 28 | 17 to 9 | 21.1 % to 17.3 % |
| July 2025 | 30 to 29 | 7 to 11 | 8.8 % to 14.9 % |
| December 2025 | 31 to 24 | 12 to 12 | 9.0 % to 14.6 % |

So the engine wins more, but still goes through a bad position in about half of its games. Not proven: any difference
against the versions of 2025, and the difference against the version of 2023 (50 games, the intervals overlap).

**Repeated games.** At a fixed number of iterations the engine plays the same game again from the same opening: with the 25 openings of
`strength_match.py`, only 50 games of a longer match are different. A first match here gave +87 on such copies and is void. Use
`--fens` with one position per pair of games. The match of 600 games of 2026-12-27 in `RELEASE.md` was played the same way; it
was not checked. On the clock the games differ (192 of 200).

## 6. Two tests already red on the base

Both were adapted afterwards, with Martin's agreement of 2026-12-29: new checksum for the first one, another start position
(without the pawns b4 and h5) for the second one. The reasons are in the commit message.

- `EvalIdentity.FullEvaluationGolden`: the evaluation changed on purpose. With the king evaluation of `858f03c` (before `47d7614`,
  `a26a969`, `a077117`) and `OPTI_PP_PIECES=1` (before `4b26341`, `8de0c39`) the checksum is again the expected
  `b375602ab4cc4336`. Today it is `1f899d9146d9c75a`. The expected value has to follow the evaluation kept in the release.
- `TranspositionTable.QuiescenceRepetitionDrawNotStored`: green with `OPTI_PP_PIECES=1`. The new weight of passed pawns
  gives the two lines of the test the same value (89), so the test no longer tells them apart. It needs another position.
