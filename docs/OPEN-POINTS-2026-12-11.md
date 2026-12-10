# Open points of 2026-10-26, status on 2026-12-11

Report only: no code and no test changed. Base: local `main` at `27ee523`.
Source of the points: review of 2026-10-25/26 (pre-existing findings 3 and 6) and memory note on the
quiescence TT clearing.

Binaries used: `opti_chess/build/windows-release/Release/opti_chess.exe` and `opti_chess_cli.exe`,
built 2026-12-10 23:14, after the last code commit on main (`08a57c2`, 2026-12-10 15:23). No rebuild.

| # | Point | Status |
|---|---|---|
| 1 | `Puzzle.OFFvsDAG_Endgame` has no assertion | Fixed (`b5a1ba6`) |
| 2 | B-16 still listed open in `docs/AUDIT.md` | Code fixed (`a328976`), AUDIT.md row still open (doc only) |
| 3 | GUI scenario `engine_window`, step 56 | Still open, root cause found (D key) |
| 4 | Quiescence TT cleared between two CLI/UCI searches | Fixed / not a bug: cleared at every search |

## 1. `Puzzle.OFFvsDAG_Endgame` has no assertion: fixed

Settled by `b5a1ba6` (2026-11-17, "test: assert the Fine #70 ladder and isolate SessionAccumulation").
The test now asserts:

- `opti_chess/tests/unit_test.cpp:7193` every expected SAN resolves to a legal move (`ASSERT_FALSE`).
- `opti_chess/tests/unit_test.cpp:7241` the DAG plays an accepted move at the largest budget (5 s), per position.
- `opti_chess/tests/unit_test.cpp:7260` the DAG solves all 6 ladder positions at the largest budget.
- `opti_chess/tests/unit_test.cpp:7261` DAG passes >= tree passes over all budgets.

Stale text left behind: `docs/BENCHMARKS.md:459` still says "the test asserts nothing". The test is
time-based (budget * 50000 iterations, `unit_test.cpp:7229`) and excluded from the CI gtest set
(`*OFFvsDAG*` filter); it was not run tonight.

## 2. B-16 listed open in `docs/AUDIT.md`: code fixed, doc stale

- `docs/AUDIT.md:129` still reads "open, tied to the TD-009 decision" for `pick_random_child`
  dereferencing `child_link._node` without a null check.
- The code guards every child loop of `Node::pick_random_child` (`opti_chess/exploration_diag.cpp:3221`):
  `:3249` and `:3382` (`if (child == nullptr) continue; // shared-tree claim placeholder`), `:3340`
  (passer prior lookup), `:3418` (grandchild loop). Guards added by `a328976` (2026-10-15).
- `docs/ARCHITECTURE.md:208` already says "B-16: fixed in the code ... AUDIT.md still lists it as open".

Remaining action: a one-line doc edit of `docs/AUDIT.md:129` (status -> fixed, `a328976`). Not done here:
this task is report only.

## 3. GUI scenario `engine_window`, step 56: still open, cause found

Run tonight: `scripts/gui_drive.ps1 -Script scripts/gui_scenarios/engine_window.txt` -> PASS=8 FAIL=3.
Step 56 is `expect_log \[url\] https://www.chess.com/analysis` (`scripts/gui_scenarios/engine_window.txt:63`):
FAIL, as on 2026-10-26.

The Q handler is not the problem (`opti_chess/main_gui.h:413-421`). Probes with short scripts:

- `wait 2000, key Q, key W, key Q`: the second Q logs `[url] https://www.chess.com/analysis`. The Q path works.
- The scenario's misc block (`engine_window.txt:48-58`: CTRL+N, A, ENTER, D, E, W, Y x5) then Q, with
  4.5 s of waits and a second Q: no `[url]` line, and none of the five Y presses logs its
  `[key] Y/Z pressed` line (`main_gui.h:634`). The GUI thread stops handling input.
- ENTER and A alone: each followed by Y, all Y lines logged (inputs keep flowing).
- `D` then Y: no Y line, nothing more in the log. D is the key that blocks.

Cause: D (`main_gui.h:510-516`) calls `monte_board_buffer.display_buffer_state()`, which prints every
board of the pool to the console, active or not (`opti_chess/buffer.cpp:104-115`: one header line plus
`_boards[i].display()` per slot). The GUI pool has 1,963,189 boards (debug log `[worker] arenas init
boards=1963189`), so D keeps the GUI thread busy far longer than the scenario's remaining 1-2 s, and Q
is never processed. The per-board dump dates back at least to `7d4b764` (2026-07-30); it became
blocking with the large GUI pool. `NodeBuffer::display_buffer_state` (`exploration_diag.cpp:3978`)
only counts, it is not the problem.

Fix options (not applied): make `BoardBuffer::display_buffer_state` count only, like the node
version; or drop D from the scenario. The first fixes the GUI, the second only hides it.

Other failures seen in the same run, not investigated: step 4 (`expect_log iter=`) and step 17
(`expect_log exit iters=`). The debug log shows no reaction to any input between window setup
(t+1.1 s) and CTRL+N at t+22 s: CTRL+G, the three clicks, J and CTRL+H were all lost. The Q-only probe
also lost its first key. Likely a focus/first-input issue of the driver at session start
(hypothesis; cost to resolve: one probe run with a warm-up key and a foreground check before step 2).

## 4. Quiescence TT clearing between two CLI/UCI searches: cleared every time

`transposition_table` is `thread_local` (`opti_chess/zobrist.cpp:106`); `TranspositionTable::clear`
empties the map and the stats (`zobrist.cpp:183-186`).

- UCI: each `go` calls `cmd_go` (`opti_chess/cli.cpp:779-780`) -> `PuzzleRunner::run`
  (`cli.cpp:220`) -> `reset_search_state()` (`opti_chess/puzzle.cpp:274`) -> `transposition_table.clear()`
  (`puzzle.cpp:35`), plus node/board pools and `node_map`.
- CLI `search` and `solve`: `reset_search_state()` at `cli.cpp:246` and `cli.cpp:524`. `bench` goes
  through `PuzzleRunner::run` (`cli.cpp:176`).
- Worker threads (`OPTI_THREADS` > 1): each share clears its own thread's table (`puzzle.cpp:105-106`,
  separate trees) or once per puzzle epoch (`puzzle.cpp:87-93`, shared tree).
- The clear inside the runner exists since `68845fd` (2026-09-04); `8b7d95e` (2026-10-26) factored it
  into `reset_search_state`.

Run check (verified): one UCI session, Kiwipete
`r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1`, `go nodes 3000` twice:
both print `info nodes 427293 ... score cp -76`, `bestmove e2a6`, identical to the same search in a
fresh process. A warm table would be expected to change the second search.

Not covered: the GUI keeps its own lifecycle (`gui.cpp:1753`, `gui.cpp:3030`, worker epoch
"cleared node_map/TT" in the debug log); out of scope of the CLI/UCI question.
