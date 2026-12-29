# Tests tab of the GUI

`F5`, or the tab "Tests". Mockup chosen by Martin on 2026-12-29: version B, the list and the detail. Code: `test_bench.h`
(lists, criteria, results), `test_jobs.cpp` (computations), `gui_tests_tab.cpp` (drawing), `child_process.h`.

## What it does

| Page | Use |
|---|---|
| Positions | A click on a line puts the position on the board. The detail gives the move and value of GrogrosZero beside those of Stockfish, what is expected, the value during the search and the values of the moves. "Check all" (`Ctrl+T`) runs the whole list, "Check" one position, for 5 000, 20 000 or 100 000 iterations (kept for each position). "Copy bug report" puts everything needed to replay the bug on the clipboard. "Add this position" adds the board to the list. |
| Lichess puzzles | The 5000 puzzles of `tests/lichess_5000.txt`, 500 iterations each, compared puzzle by puzzle with the last version. A click on a missed puzzle puts it on the board. |
| Replay | A game (PGN pasted, dropped on the window, or the game on the board): the value of every position, and the moves that lose 0.40 pawn or more. A click opens the game at that move. |
| Match | 10, 20 or 50 games against an earlier version, 10 s + 0.1 s, 25 openings with both colours. A click on a game opens it. |

## Files

- `resources/tests/positions.txt`: the list. The format and the criteria are explained at the top of the file. Position 18
  is `known failure: best Qc2` (Martin, 2026-12-29): it counts as bad until the engine finds Qc2, at 20 000 iterations it still plays Qb5.
- `resources/tests/stockfish.txt`: version and path of the reference engine (`RELEASE.md`, "Reference engine").
- `data/test_positions.txt`, `data/test_iterations.txt`: positions added and iterations chosen, written by the program.
- `engines/`, beside the program or in a folder above it (or `OPTI_ENGINES`): the opponents of the match, any UCI
  `.exe`. The name of the file is the name shown. A file whose name starts with `stockfish` is not an opponent: the one with the
  version of `stockfish.txt` replaces its path on another machine, the other ones are left aside. The reference engine gives the
  values of the replay (depth 16) and of the added positions (depth 22). Without it GrogrosZero judges the replay itself, at 4 000 iterations per
  position. For an old version without UCI see `scripts/old_build_uci_adapter.h`.
- `tests/lichess_5000_ref.txt`: puzzles solved by the last version, written by `scripts/puzzle_reference.py`.

## How it works

Every computation is a job: the same program started again, hidden, as `opti_chess --job <kind> ...`. It prints one line per
result (`@step`, `@move`, `@puzzle`, `@pos`, `@game`), read at each frame. The analysis on the board can go on meanwhile, the
memory is given back at the end, "Stop" ends the process, and closing the window ends it too. One job at a time.

The search of a position is the one of the window (batches of 100 iterations, `GUI::search_batch`), with fixed keys
(`OPTI_SEED=42`): the same check gives the same values, as long as the memory is not full. A middlegame needs up to 65 nodes per iteration:
1.5 GB are reserved at 20 000 iterations, and never more than the board itself takes (`compute_pool_sizing`, about 1.8 GB). When
this is not enough, at 100 000 iterations in a rich position, the bug report says from which iteration. The puzzles use `PuzzleRunner`, as `Puzzle.LichessBenchmark5000`:
the number solved does not depend on the number of threads (a quarter of those of the machine, 4 at most, or `OPTI_JOB_THREADS`).

A puzzle is solved when the move is the right one and its value shows the gain: this is the measure of every figure of
`RELEASE.md`. A right move with a value too low is listed as "value too low".

The value of a move is the one shown on the board. A match of 10 games gives a very wide interval: see `RELEASE.md` for the figures
of a version.
