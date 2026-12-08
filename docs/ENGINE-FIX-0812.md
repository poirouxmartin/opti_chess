# Engine strength check and fixes, 2026-12-08

Branch: `dev/poiroux/engine-fix-0812`

## 1. Merge

- `main` is merge commit `797a058` of `dev/poiroux/opti-pass-2411` (12 commits: TT, quiescence, MCTS and shared-tree fixes, two eval speedups, docs).
- Pushed to `origin/main` after `harness -Full` was green:
  - build OK
  - `perft-suite` 7/7 (55.0 Mnps)
  - gtest CI set 176/176
  - UCI smoke OK
  - bench signature `d15ff8d87b39ef8b` (same as the 2026-11-24 reference)
- Other branches, 0 commits ahead of `main` (already merged): `dev/poiroux/{ab-1711, dag-exact, english-1911, fine70-exact-dag, fond-1911, integ-2311, revue-2026-10, tests-determinism-1911}`, `research/dag-solver`, `freeze/r1-hunt-20260917`, `main-backup`.
- Archives, kept per commit `3222216` (design notes in `docs/archive`), not merged: `feature/tt-main-search`, `backup/main-local-20260905`, `backup/pre-coauthor-strip`.
- GUI smoke: the exe starts and stays alive. Keyboard driving (`scripts/gui_drive.ps1`) was impossible because the desktop was locked.

## 2. Strength measurement

Method:

- `opti_chess_cli uci` vs Stockfish 19 with `UCI_LimitStrength`, 300 ms per move each.
- 10 openings x 2 colours, throwaway python-chess script (not kept in the repo).
- Every OptiChess move judged by Stockfish depth 12. Blunder = loss >= 200 cp, ending below +300.

Results (main `797a058`):

| Stockfish level | Score | Blunders |
|-----------------|-------|----------|
| SF 1320         | 10/10 | 12       |
| SF 1800         | 3/10  | 45       |
| SF 2200         | 3/10  | 24       |

Rough level: about 1700-1900 at 300 ms per move. Samples are small (+-150 Elo).

Time budget:

- At 300 ms the engine runs only about 750 MCTS iterations (about 2500 iterations/s, 56k nodes/s).
- Re-search at 20 000 iterations:
  - SF 1320 blunders (12): 5 fixed by more time, 7 persist (the engine still prefers the bad move).
  - SF 1800 blunders (45): 29 fixed by more time, 16 persist.

## 3. Bugs found and fixed

Commit on `dev/poiroux/engine-fix-0812`.

### 3.1 UCI lost the game history

`uci_apply_position` flattened the move list into a FEN. `PuzzleRunner` rebuilt the root from it, so repetitions with earlier game positions were invisible.

- Evidence: game vs SF 1800 drawn from +790 cp.
- Repro: `position fen k7/8/8/8/8/1q6/7K/8 w - - 0 1 moves h2g1 a8b8 g1h1 b8a8 h1g1 a8b8 g1h1 b8a8`. The engine played `h1g2` and reported a loss, although `h1g1` is a threefold draw.
- Fix: the repetition history reaches the root board (`uci.cpp`, `cli.cpp`, `puzzle.h`, `puzzle.cpp`, including the multi-thread path). The GUI already passed the history.

### 3.2 Exact draws were never played at the root

`get_most_explored_child_move` picks the most visited child. Terminal children get no visits, and only a terminal mate for the side to move was rescued.

- Evidence: `7k/8/8/6q1/8/5N2/8/7K w - - 0 1`, 3000 iterations. `Nxg5` (takes the last queen, K+N vs K = draw, value 0) had 0 visits. The engine played `Kh2` (1000 visits, -1159) while reporting a root value of 0.
- Fix: an exact value (terminal child, or a threefold repetition from the root history) that beats the value of the most visited child is played. This also applies to the GUI (same function).

Tests (all red before the fix, where `h1h2` / `h1g2` were played):

- `Search.PlaysTerminalDrawWhenLost`
- `Uci.SearchSeesGameRepetition`
- `Uci.PositionReturnsRepetitionHistory`

Validation:

- `harness -NoBuild -Full`: perft 7/7, gtest 179/179, bench signature unchanged `d15ff8d87b39ef8b`.
- Lichess 5000 puzzles, `NODES-500`, `SEED-42`: main 4024, fix 4024. 0 discordant puzzles, 0 different moves (chi2 = 0).
- Match after the fix vs SF 1800, 20 games: 7/20. 3 of the 6 draws were saved from lost positions (-836, -828, and a mate score ten plies before the end).

## 4. Open findings

Not fixed. These need a decision or a gated experiment.

### 4.1 Visit/value split at the root

In `r2nkb1r/p1pb1pp1/5n2/1pqBp1N1/3pPP2/1PP2QpP/P2P2P1/R1B2R1K b kq - 1 16`, the engine values `Nxd5` at -560 (White POV, better for Black) but plays `Bxh3` (-330). The WDL score used by selection rates `Nxd5` lower (uncertainty 91% vs 100%).

- Code: `get_node_score` (`exploration_diag.cpp:3579`), `Evaluation::get_WDL` (`eval_king.cpp:1896`).
- Stockfish: `Nxd5` +514 for Black, `Bxh3` +33.

### 4.2 Quiet threats missed by quiescence

In `r3kb1r/p1q2ppp/2P1pn2/1Qn1p3/8/2N5/PPP2PPP/R1B1KB1R w KQkq - 3 11`, after `Bd3` the reply `...Rb8` traps the white queen (SF -590). The engine's `Bd3` subtree (4.9k visits) only sees `...Rc8` (+89).

### 4.3 B-15 (docs/AUDIT.md)

Stand-pat is used while in check in quiescence (`exploration_diag.cpp:2699-2703`, in-check beta cutoff at beta+500). Open. Needs the NODES-500/2000 McNemar gate.

### 4.4 GUI time management

- `time_to_play_move` (`board_display.cpp:221`) ignores the increment and uses 5% of the remaining time.
- `gui.cpp:2819` assumes 5000 iterations/s, while the engine runs about 2500.

### 4.5 Non-determinism under load

`opti_chess_cli search 20000` on the Bd3 position above returned `f1d3` while two matches were running, and `a2a3` on an idle machine (same binary).

### 4.6 UCI time allocation

`wtime/30 + winc/2`, capped at 10 s (`uci.cpp:99`).
