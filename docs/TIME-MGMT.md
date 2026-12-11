# Time management check, 2026-12-10

Scope: `docs/ENGINE-FIX-0812.md` 4.4 (GUI time management) and 4.6 (UCI time allocation). Branch `dev/poiroux/time-mgmt` from `main` 27ee523. No code change in this pass: the three listed problems were already fixed on `main`.

## 1. What 2b40113 fixed (2026-12-09)

Commit `2b40113` "fix(time): keep UCI budgets inside the clock and count the GUI increment", reported in `docs/ENGINE-WEAK-0912.md` 3.2 and 3.3.

| Problem (ENGINE-FIX-0812) | State on main |
|---|---|
| `time_to_play_move` ignores the increment | Adds 3/4 of the increment (`board_display.cpp:223`). New `max_time_for_move`: a tenth of the clock plus that increment, at most half the clock (`board_display.cpp:235`), applied in `gui.cpp:2826`. |
| GUI assumes 5000 iterations/s | `gui_assumed_ips = 2500.0` (`gui.cpp:2611`), used by the snapshot gate (`gui.cpp:2681`) and the full decision (`gui.cpp:2832`). |
| UCI `wtime/30 + winc/2`, capped at 10 s | Honours `movestogo` (clock / (movestogo + 2), at most 30 moves), never more than half the clock left after a 50 ms lag margin (`uci.cpp:100-112`). The base formula, the 50 ms floor and the 10 s cap are unchanged: `Uci.GoBudgetPrecedence` pins them. |

Tests added with the fix: `TimeManagement.GuiBudgetUsesIncrement` (`tests/unit_test.cpp:2091`), `Uci.GoBudgetFitsTheClock` (`tests/uci_test.cpp:154`).

## 2. Verification (this pass)

Binary built from `main` 27ee523 by `scripts/harness.ps1 -BenchIters 500` (tests, GUI and CLI in one build).

- Harness: build OK, perft-suite 7/7, CI gtest set 185 passed, UCI smoke OK, bench signature `542757ce117c119b`. `ALL OK`.
- Time tests alone (`--gtest_filter=Uci.GoBudget*:TimeManagement.*`): 3/3 passed.
- GUI clock drive (`scripts/gui_drive.ps1`, desktop unlocked): KP1 (1 min each), GrogrosZero on both sides (CTRL+DOWN, CTRL+UP), CTRL+G, SPACE, 45 s of play. 6/6 checks passed: worker `iter=` lines, moves played, no `[flag]`, no TIMEOUT/CRITICAL, process alive. 45 moves in about 47 s, about 1 s per move: the decision runs at most once per second (`gui.cpp:2658`) and the budget shrinks when the most explored move is also the best (`gui.cpp:2811`). Each side used about 23 s of its 60 s.
- Not verified: a GUI game with an increment (the increment is set through the clock text boxes, not by a key); covered only by `TimeManagement.GuiBudgetUsesIncrement`.

## 3. Question for Martin: the 10 s UCI cap (answered, see 4)

`uci.cpp:108` caps the clock budget at 10 s. `Uci.GoBudgetPrecedence` (`tests/uci_test.cpp:186-188`) pins it: `go wtime 3600000` must give 10 s. Changing the cap means changing that test, so it is your decision.

Effect of the cap: none at the match time control used so far (10 s + 0.1 s gives about 0.38 s per move). It binds when `wtime/30 + winc/2` > 10 s, that is from about 5 min of clock with no increment (15 min: the formula gives 30 s, the engine spends 10 s and finishes with most of its clock).

- Keep it: no strength change expected at blitz, no risk. All strength measurements so far are at 10 s + 0.1 s, so there is no data showing a gain from longer thinking.
- Lift it (or raise it, for example to 60 s): uses the clock at rapid and classical time controls. Costs: the `Uci.GoBudgetPrecedence` assertion changes; longer searches reach the node and board pool limits sooner (hypothesis: at about 2500 iterations/s, 30 s is about 75 000 iterations; the pool sizes must be read before choosing a value); a gain would need a match at a longer time control to be shown, which is hours of CPU.

## 4. Decision and change, 2026-12-11

Martin (card 1166): remove the cap; UCI uses the thinking time GrogrosZero has always used in the GUI. Clarified through Octave: the GUI share really used (2 %, `gui.h:769`, not the unused 5 % default of `time_to_play_move`), the `(1 + adv)` game-phase factor included, the GUI in-search adjustments (wait when the best move changes, play earlier when it is sure) left out until card 1187 is answered.

UCI clock budget now (`uci.cpp`, `uci_go_budget`):

- `time_to_play_move(clock, inc, grogros_time_share)` (2 % of the clock + 3/4 of the increment), times `1 + adv`, capped by `max_time_for_move` (a tenth of the clock + 3/4 of the increment, at most half the clock). Same steps as `gui.cpp:2752-2758` and `:2826`.
- `adv` is the position's game advancement (`Board::game_advancement`, 0 in the opening, 1 in the endgame): `cli.cpp` computes it and passes it in.
- No 10 s cap. Kept: the 50 ms floor and the half-clock-after-50-ms-lag bound (`Uci.GoBudgetFitsTheClock`).
- `movestogo` (UCI only, the GUI has no such clock): share = max(2 %, 1 / (movestogo + 2)), bounded by half the clock instead of `max_time_for_move`, whose tenth-of-clock cap assumes sudden death. Needed by `Uci.GoBudgetFitsTheClock` (10 s for 5 moves gives 10/7 s), which was not changed.
- Removed: the `OPTI_MOVES_LEFT` override of the old 30-move horizon (no script uses it).
- `grogros_time_share = 0.02f` is named in `board.h` and is the default of `play_grogros_zero_move` (same value as before, no GUI behaviour change).

Examples: 10 s + 0.1 s gives 0.275 s per move in the opening (was 0.38 s), 15 min gives 18 s (was 10 s), one hour gives 72 s (was 10 s); a pure endgame doubles the base until `max_time_for_move` binds.

Tests (red commit first, then the fix):

- `Uci.GoBudgetPrecedence`: two assertions changed with the requirement, 60 s + 1 s gives 1.95 s (was 2.5 s) and one hour gives 72 s (was 10 s). No other assertion changed.
- New `Uci.GoBudgetFollowsGrogrosZero`: 15 min, 10 s + 0.1 s, endgame factor, `max_time_for_move` cap, equality with the GUI helpers.
- Red run (fix not applied): 2 passed, 2 failed (`GoBudgetFollowsGrogrosZero`, 5 assertions; `GoBudgetPrecedence`, 2 assertions). Green run: 4/4.

UCI check (`opti_chess_cli uci`, 20 s each, no increment): start position 410 ms and 402 ms for a 400 ms budget; rook endgame `8/5k2/8/8/8/8/3K4/4R3 w - - 0 1` 813 ms for 800 ms. The first `go` of a session takes about 200-300 ms more than its budget (610 and 699 ms for 400 ms). Hypothesis: one-time setup, independent of the budget formula; not checked on the previous binary.

Not measured: playing strength. Matches so far run at 10 s + 0.1 s, where the opening budget drops from 0.38 s to 0.275 s per move; a match against the previous binary would show the effect.
