# False mates and the useless cycle (2026-12-30)

Position reported: `8/8/7k/5K2/8/6P1/8/8 w - - 6 4`, mate in 20 (Stockfish 19). After a long analysis the GUI showed +M9;
the moves played one by one led to `6k1/8/6K1/6P1/8/8/8/8 w - - 3 16`, where Kf6 was shown as +M1.

## 1. False mates

### Reproduced on e037dec (code path of the GUI: `GUI::search_batch`, `GUI::play_move_keep`)

| | Before | After |
|---|---|---|
| First mate shown | M13 at 522,900 iterations | M38 at 355,000 |
| Then | M11, M10, M9 (608,800), M7 | down to M21 at 1,000,000 |
| Moves played in the same tree | M1, then M-1 to M-13, the king goes round, no mate | the count goes down to a real mate |

The final position is won, but far from M1: Stockfish 19 gives Kh6 mate in 14, Kf6 mate in 17. Searched from scratch
(200,000 iterations), it showed no mate at all: +17.2, Kh6 best. So here the distance was wrong, not the result.

### Causes

1. **The move number inside the value.** A mate was `-mate_value + move number * mate_ply`: the number of the move that
   mates. The graph shares a position between paths of different lengths and the exact refresh copies the value of a mate
   to every ancestor unchanged. The number then means nothing for the other paths. All the winning moves also had the same
   value, so going back was as good as going forward: the king went round. This is the reported bug.
2. **A node in check with only some of its evasions.** Such a node, valued from the table, has no child. When its first
   evasion got one and lost, `backup_value` ignored the value of the node (no stand pat in check) and took the evasion:
   "M1" with one evasion out of four, mate in 6 for Stockfish 19. This announces a mate that is not proved.
3. **Buffers full.** `Node::quiescence` in check returned its alpha, minus infinity at worst. The parent read it as a mate
   and stored it in the table, where later searches found it.

Not a cause: the reuse of the tree after a move, the recycling of the buffers, the display (it showed the stored value).

### Fix

- A mate is a distance from its own position: `mate_value - N * mate_ply`. The value of a child seen from its parent goes
  through `value_from_child` (`board.h`): one `mate_ply` less when the parent plays for the mate. Same step in the
  backup, the quiescence (bounds included), the graph refresh (`mate_step`, nearest mates first) and the display.
  Table entries need no conversion any more.
- In check, a node keeps its own value until every evasion has a child.
- Buffers full: quiescence returns `max(alpha, stand_pat)`.

### Check over other positions

`GuiAnalysis.AMateShownIsReallyForced` analyses eight positions (KQK, KRK, pawn endings, two rooks, a back rank, a
middlegame) and checks every node that shows a mate: the winner has a move to a shorter mate, the loser has nothing else.
Mates read from the table without a subtree are played out by brute force up to 7 moves.

| | e037dec | Fixed |
|---|---|---|
| Mates not backed (about 30,000 shown) | 975 | 0 |

Same result with seeds 1 to 4. Of 151 table mates without a subtree, Stockfish 19 confirmed 149; the two others came from
causes 2 and 3. `GuiAnalysis.TheMateShownIsPlayedInTime` plays the best moves in the same tree until the mate. Both tests
are red on e037dec.

## 2. The cycle Kf6 Kh5 Kf5 Kh6

**Twofold is already a draw in the search.** `search_repetition_limit` is 2: a position seen on the path from the root is
a draw. `display_repetition_limit` (3) is only for the displayed line.

- 100,000 iterations: g4 gets 88 % of the visits, Kf6 0.3 % (263). 858 repetition cuts, under 1 % of the iterations.
- At 400,000 iterations Kf6 gets up to 5.7 %.
- g4 is the best move from 10,000 iterations.
- No line shown repeats the root position.

The cycle came from cause 1: with equal mates, going back cost nothing. The shorter mate is now preferred.

**Lc0** has the same rule (`TwoFoldDraws`, on by default, `src/search/classic/params.cc:590`). `search.cc:1964-1978`: a
position repeated once is a draw when its first occurrence is in the search tree, root included, at depth 4 or more.
`EnsureNodeTwoFoldCorrectForDepth` (1525-1560) takes these draws back when a move is played and the first occurrence is
now before the root. In Grogros the rule is applied on the path and not stored in shared nodes.

**The old mode** (`OPTI_NO_DAG=1`: a tree, the twofold draw stored in a leaf), 60,000 iterations:

| Position | Graph (current) | Old mode |
|---|---|---|
| Reported position | g4 from 10,000 | never (Kf4 +5.69, also at 100,000) |
| Fine #70 | Kb1, stable from 16,000 (+11.79) | never (Kb2 +1.59) |
| Final position | 2,000 | 4,000 |
| Lucena | 22,000 | 2,000 |

**Recommendation: no change.** The rule asked for is in place, its cost is about 1 % of the iterations, and going back to
the old mode loses the reported position and Fine #70.

## 3. Seen, not changed

- Kf6 is shown as 0.00 although it wins (mate in 22): its way to the win goes back through the root, a draw on the path.
- Kg4 and Ke4 are shown at +5.80 although they draw.
- The numbers of the moves in a displayed variation can be wrong when a node is shared.
- The 50 % rule of the move played can choose a mate one move longer. It does not lose it.

## 4. Non-regression

| Check | e037dec | Fixed |
|---|---|---|
| Puzzles, 5,000 at 500 iterations | 4101 | 4102 (won 1, lost 0) |
| Puzzles, 5,000 at 2,000 iterations | 4321 | 4320 (won 1, lost 2, chi2 0.00) |
| Search speed, 11 paired rounds on one core | 119,531 nodes/s | 118,039 (-1.5 %) |
| Perft | 84.2 Mnps, 7/7 | 83.8 Mnps, 7/7 |

In the real window on the reported position: +M20 at 1,000,000 iterations, then the moves shown played in the same tree:
the count never goes up and Qb2# comes at move 20, the 17th move, for 20 announced.
