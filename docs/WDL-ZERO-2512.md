# Nf3 shown with a WDL of 0 for no reason, 2026-12-25

Branch `dev/poiroux/nf3-wdl-2512`, from main `dddd549`. Report by Martin: start position, analysis
in the GUI, after about ten seconds the WDL of Nf3 went to 0; it did not happen a second time.

## Reproduced

GUI defaults (DAG on, main search TT off), `dddd549`.

| Setup | Result |
|---|---|
| Real GUI, 56 fresh starts, pools of 110,000 to 1.9 M nodes, about 25 s each | 1 hit: pool 185,000, 88,701 iterations, 12 s after Ctrl+G, Nf3 at +26 cp with WDL 54/945/0 |
| Same loop without a window, DAG on, 35 pool sizes | Nf3: 3 sizes out of 35, between 37,000 and 60,000 iterations |
| Same, DAG off | Nf3 0/995/4 at 14,600 iterations |

Other first moves are hit much more often: e4 from 800 iterations, c3 0/999/0, c4 0/995/4,
d4 "+40 (100%)" with WDL 99/900/0. The value does not change; the WDL jumps, for example from
151/721/126 to 54/945/0, and comes back with the next visits.

Why not every time: a fresh start gives the same search until the pools fill up. After that the
search depends on the pool size, and the GUI sizes its pools from the free memory at start.

## Cause

`tt_fixup_derived` (`exploration_diag.cpp`) set the uncertainty to 0 on every quiescence cutoff
from the transposition table (BUGFIXES #14). `get_WDL()` with a zero uncertainty treats the value
as a certain result: a small value becomes a certain draw, with 0 for one side. The panel printed
that WDL and "(100%)".

Ruled out: the DAG (it happens with the DAG off), a race between search and display (the panel
shows what the worker holds, 1 ms later), a draw by repetition or an old draw kept by the DAG
refresh (0 cases from the start position), the aborted leaf fixed by `b8e2f32` (another path, and
that fix is in `dddd549`).

## Fix

The table entry keeps the uncertainty of the stored value, in a byte that was padding.
`Evaluation::_tt_uncertainty` carries it and `Evaluation::shown()` puts it back. The variations
text, the header, the evaluation bar and the arrows of the GUI use `shown()`.

The search is unchanged: bench signature `05621b5e60302572`, the same as `dddd549`; the sizes of a
node (352 bytes) and of a table entry (12 bytes) do not change.

## Tried first, not kept: real uncertainty in the search too

Measured on the weights of card 1792, with and without the change:

| Measure | Result |
|---|---|
| Match at 1000 iterations per move, 186 start positions, both colours | 46.9% over 372 games, -22 Elo [-48, +5] |
| Puzzles, 500 iterations, seed 42 | 4092 against 4093 of 5000 (16 lost, 15 gained) |
| `Progress.WinningConversionsRatchet` | red: rook and king against king not won in 34 plies |

The loss is not proven, but nothing is gained. #14 trusts a searched table value on purpose; only
what the user reads was wrong.

## Checks

- `Search.TranspositionCutoffKeepsUncertainty` and `Search.RootMovesNeverTurnCertainWithoutReason`:
  red without the fix, green with it.
- Real GUI, 20 s after a fresh start, trace of every first move. Without the fix: pool 185,000 gives
  3 zeros on Nf3 and 2125 wrong "certain" readings over all moves, pool 110,000 gives 1198. With the
  fix, pools 185,000, 110,000, 300,000 and default: 0 and 0.
- CI test set 205/205, one process per test; perft-suite 7/7.
