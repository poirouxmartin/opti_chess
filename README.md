# OptiChess

[![build](https://github.com/poirouxmartin/opti_chess/actions/workflows/build.yml/badge.svg)](https://github.com/poirouxmartin/opti_chess/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue)](https://en.cppreference.com/w/cpp/20)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64-lightgray)](opti_chess/CMakeLists.txt)
[![Build system](https://img.shields.io/badge/build-CMake-064F8C)](opti_chess/CMakeLists.txt)

![OptiChess analysis board](opti_chess/resources/readme/project_highlight.png)

**OptiChess** is a research-oriented chess engine and analysis GUI written in modern C++20, built solo over several years (~23,000 lines). Its main search is **GrogrosZero**, the project's own Monte Carlo tree search (MCTS) with UCT-style node selection, a quiescence search at the leaves and WDL (win/draw/loss) statistical evaluation. Alpha-beta is present but secondary: it bounds the leaf quiescence, and a separate classical alpha-beta search is available as an option (`opti_chess_cli absolve`). An MCTS-Solver (proven wins and losses propagated up the tree) is experimental: it is in the code but off by default, and is enabled with `OPTI_SOLVER=1`.

> **Note:** OptiChess is an experimental project focused on algorithmic research and performance work. It has a minimal UCI loop (see [Headless CLI and UCI](#headless-cli-and-uci)), but it is not a full UCI engine and it is not intended for competitive play. See [Project status](#project-status) for the honest limits.

---

## Performance

Measured on one machine on 2026-10-15 (AMD Ryzen 9 9900X, 12 cores / 24 threads, 32 GB RAM, Windows 11 build 26300, MSVC 19.51 Release `/Ox /Ob3 /fp:fast /GL /LTCG`), commit 7cb5af9. Speeds are medians of 5 interleaved runs; on this machine runs spread by about +-10 %. Node counts, perft results and the bench signature are deterministic.

| benchmark | result | command |
|---|---|---|
| Perft, copy-make: 7 positions, 597 236 237 nodes, all equal to the [reference counts](https://www.chessprogramming.org/Perft_Results) | 65.3 M nodes/s | `opti_chess_cli perft-suite full` |
| Perft, bulk counting at depth 1 (same positions, same counts) | 223.1 M nodes/s | `opti_chess_cli perft-suite full bulk` |
| Search, 1 thread: 8 positions x 2000 iterations, 835 175 nodes, signature `8a8961478e14dd47` | 52 321 nodes/s | `OPTI_SEED=42 opti_chess_cli bench 2000` |
| Search, 12 threads (separate trees), aggregate over the 100 ms puzzle run | 525 307 nodes/s | puzzle command below + `OPTI_THREADS=12` |
| Lichess puzzles, 500 iterations each, 1 thread | 4049 / 5000 (81.0 %) | `OPTI_SEED=42 OPTI_PUZZLE_NODES=500 opti_chess_tests --gtest_filter=Puzzle.LichessBenchmark5000` |
| Lichess puzzles, 100 ms each, 1 thread | 3636 / 5000 (72.7 %) | `OPTI_SEED=42 OPTI_PUZZLE_TIME=0.1 opti_chess_tests --gtest_filter=Puzzle.LichessBenchmark5000` |
| Lichess puzzles, 100 ms each, 12 threads | 3596 / 5000 (71.9 %) | same + `OPTI_THREADS=12` |

Since then the default search changed (value backup, exact DAG): on the current tree `bench 2000` gives 701 226 nodes, signature `29ae53c1996ef1e6`, and the NODES-500 puzzle run solves 4024/5000; speeds have not been re-measured.

- A search node is a tree node with its own full evaluation (about 40 heuristic terms) and a quiescence search, so these nodes/s are not comparable with alpha-beta engines that count every make-move. The search is evaluation-bound: 78 % of the time is in `Board::evaluate`.
- Multi-threading: 12 threads give 9x the single-thread throughput (525 307 vs 58 090 nodes/s over the two 100 ms puzzle runs) but do not solve more puzzles (3596 vs 3636, a significant loss on McNemar's test): the search is deterministic, so 12 separate trees explore nearly the same lines. A shared-tree mode solves more (3741) but has a known data race and is not counted here.
- Gains of the last optimisation session against 59d7939: search 46 951 -> 52 321 nodes/s (+11 %, interleaved runs), 100 ms puzzles 3559 -> 3636 (puzzle-by-puzzle McNemar chi2 = 42). Every optimisation is output-exact: the 500-iteration run picks the same move in all 5000 puzzles before and after.
- The CLI runs from `opti_chess/`, the puzzle test from the repository root (it reads `tests/lichess_5000.txt`). Step-by-step history, profiles and rejected attempts: [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md).

---

## What is actually interesting here

If you only read one section, read this one — these are the problems the project spends its time on:

- **Two score conventions, one codebase.** Public `Evaluation` values are *white-positive*; negamax, quiescence and the transposition table are *side-to-move*. Every boundary between the two is a conversion, and every missed conversion is a silent evaluation bug. The convention map is documented in [`ALGORITHMS.md`](opti_chess/ALGORITHMS.md).
- **Mate scores must be normalised by ply inside the TT.** A mate-in-N stored at one depth and read at another is wrong unless it is re-based on retrieval. This was a real bug, tracked and fixed — see [`BUGFIXES.md`](opti_chess/BUGFIXES.md).
- **Repetition state is path-local.** The same position reached by two different move orders does not share draw state during exploration, otherwise transpositions corrupt each other's threefold detection.
- **A bounded, zero-allocation search.** `Node` and `Board` objects are drawn from pools sized at startup from available physical memory. When a pool fills, the engine *refines* the existing tree instead of allocating — the process has a memory ceiling by construction.
- **A/B toggles.** Two search paths can be switched in the GUI with `I` (transposition table in the main search, off by default) and `O` (transposition **DAG** instead of a tree, on by default), so both branches are compared on the same position without a rebuild. In the DAG mode the stored values are periodically replaced by the exact value of the game graph, where a repetition cycle is a draw.

---

## Engine architecture

| Component | Description |
|-----------|-------------|
| **GrogrosZero** | Main search, used by the GUI, UCI, CLI and self-play: MCTS with UCT-style node selection + quiescence at the leaves (`exploration_diag.cpp`, declarations in `exploration.h`); an experimental MCTS-Solver is in the code, off by default (`OPTI_SOLVER=1`) |
| **Alpha-beta** | Secondary: alpha-beta bounds inside the leaf quiescence, plus a standalone classical alpha-beta with its own TT, used only by `opti_chess_cli absolve` (`cli.cpp`) |
| **Evaluation** | 30 weights in `Evaluator` — material, mobility, king safety, weak squares, trapped pieces, pawn structure… (`evaluation.h`, `eval_*.cpp`) |
| **Transposition table** | Zobrist-keyed, depth-aware, side-to-move scores (`zobrist.cpp`) |
| **Exact DAG values** | Finite two-player game graph with draw on infinite play, solved by `solve_graph_game` (`graph_game.h`); the DAG search refreshes its stored values with it (`refresh_graph_values` in `exploration_diag.cpp`) |
| **Move generation** | Legal generation from the array board with bitboards for attacks, pins and checks (`movegen.cpp`, `board.cpp`, `board_fen.cpp`) |
| **Memory management** | Preallocated pools (`NodeBuffer`, `BoardBuffer`) — no heap allocation in the search hot path (`buffer.cpp`) |
| **GUI** | raylib analysis board: variations, evaluation graph, game tree (`gui.cpp`), tabs and mouse controls (`gui_panel.cpp`, `ui.cpp`) |
| **Neural network** | Small MLP with random weights; not used by the evaluation (`neural_network.cpp`) |

A deeper, implementation-level account lives in [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

---

## Tech stack

| Technology | Purpose |
|------------|---------|
| **C++20** | Language standard (`cxx_std_20`) |
| **CMake 3.24+** | Build system, with presets for Debug/Release |
| **raylib 5.5** | GUI: board rendering, input, fonts, shaders, sound |
| **tsl::robin_map 1.3** | Hash maps for the transposition table and node children |
| **GoogleTest 1.14** | Test framework for `opti_chess_tests` |

Dependencies are fetched and pinned by CMake `FetchContent` — nothing to install by hand, and no third-party source in the repository.

---

## Building and running

### Prerequisites

- Windows 10/11 x64
- Visual Studio 2022 or newer with the **Desktop development with C++** workload (the local tree is generated by Visual Studio 18 Insiders, whose bundled `cmake.exe` is used)
- CMake 3.24 or later, and Git (CMake uses it to fetch dependencies on the first configure)
- Network access on the first configure only

### Build

All build commands run from the `opti_chess/` subdirectory, which is where `CMakeLists.txt` and `CMakePresets.json` live:

```powershell
cd opti_chess

# Release
cmake --preset windows-release
cmake --build --preset windows-release
.\build\windows-release\Release\opti_chess.exe

# Debug
cmake --preset windows-debug
cmake --build --preset windows-debug
.\build\windows-debug\Debug\opti_chess.exe
```

The first build fetches and compiles raylib from source. CMake copies `resources/` next to the executable after each build, so the binary runs directly from its output directory.

The `opti_chess` executable opens the analysis GUI. The test suite and the headless CLI are separate targets:

```powershell
cmake --build --preset windows-release --target opti_chess_tests opti_chess_cli
.\build\windows-release\Release\opti_chess_cli.exe perft-suite quick
```

### Configuration

The engine has no configuration file and no UCI options. Search parameters, evaluation tuning, thread count and diagnostics are set with `OPTI_*` environment variables, set before the process starts. For example, `OPTI_SEED=42` fixes the Zobrist keys, `OPTI_THREADS=12` sets the number of search threads, `OPTI_NO_DAG=1` selects the tree search everywhere except in the GUI. Every variable, with the file that reads it, its default and its effect, is listed in [`docs/ENVIRONMENT.md`](docs/ENVIRONMENT.md).

---

## Controls

Everything can be done with the mouse. The board stays on the left; the panel on the right has five tabs, and every button shows its shortcut. In a square or tall window the report goes under a larger board, in a very wide one the panel takes the whole width:

| Tab | Content |
|-----|---------|
| Play (`F1`) | Who plays each side (Human or Zero), the clocks, start / pause / reset, new game |
| Analysis (`F2`) | Analyze / stop, evaluation, score, depth, nodes, chances, every variation and the PGN, play best, clear. The static evaluation is one bar per theme (White to the right, Black to the left): a click on a theme shows its terms, "Report" the full text (search figures, evaluation, tables), which has its own column when the window has room. "Table" shows the five best lines instead of the variations |
| Position (`F3`) | Paste / copy the FEN, copy the PGN, save / load, promote a line, puzzle test, screenshot, chess.com, follow a board on screen |
| Settings (`F4`) | Arrows, boost, full screen, search options |
| Tests (`F5`) | Test positions with their expected value (a click puts one on the board, "Check all" runs them), the 5000 Lichess puzzles, replay of a PGN with the moves where the evaluation falls, match against an earlier version. See [`docs/TESTS-TAB.md`](docs/TESTS-TAB.md) |

The navigation buttons and "Flip" are always visible at the bottom of the panel. The interface is in English; `OPTI_LANG=fr` starts it in French.

The most useful bindings (key names are the ones raylib reads, which are physical QWERTY positions, so labels differ on other layouts; see `main_gui.h`):

| Key | Action |
|-----|--------|
| `G` (held) | GrogrosZero analysis of the current position, computed while the key is down |
| `Ctrl` + `G` / `Ctrl` + `H` | Start / stop the automatic GrogrosZero search (background worker) |
| `P` / `J` | Play the move GrogrosZero recommends (the most explored root move) |
| `←` / `→` | Step backward / forward through the game tree |
| `Home` / `End` | Go to the start of the game / the end of the line |
| `F1` to `F5` | Open a tab |
| `Ctrl` + `T` | In the Tests tab: check all the positions |
| `F` | Flip the board |
| `V` | Load a FEN from the clipboard |
| `X` / `C` | Copy the current FEN / PGN to the clipboard |
| `E` | Print the full evaluation breakdown to the console |
| `Space` | Start / stop the clock |
| Keypad `1` to `9` | Set both clocks to that many minutes |
| `Ctrl` + `↑` / `↓` | Toggle GrogrosZero as the player at the top / bottom of the board |
| `Del` | Delete the GrogrosZero search tree (the position and its history are kept) |
| `I` / `O` | A/B toggle: TT in the main search (default off) / transposition DAG (default on) |
| `H` | Show / hide the arrows (score of the side to move out of 100, from the win / draw / loss chances; colour by share of the visits) and the chances bar |
| `Y` / `Z` | Cycle forced exploration (round-robin on the least-visited child): off, every 1024, 256, 64, 16 refinements |
| `T` | Run the built-in test suite (see below) |
| `W` | Print the Zobrist key of the current position |
| `Ctrl` + `T` | Locate a chessboard on screen and bind to it, reading it live (see below) |
| `Ctrl` + `Q` | Follow a board on screen (reads every move, never clicks), or stop following it |
| `Ctrl` + `A` | Enable input injection: auto-play the engine's move on the bound board (Play-Computer games only, off by default) |

---

## Screen binding (Windows)

The engine can locate a chessboard rendered on screen and read the position from it, so a
game being played in a browser can be followed live without any integration with the site.

**How it works.** `locate_chessboard()` scans the screen for a board matching a known
`ChessSite` colour profile — light and dark square colours, piece colours, and the highlight
colour of the square just played. `bind_board_orientation()` then decides which side is at
the bottom, and `get_board_move()` samples one pixel per square to rebuild the position and
detect the move that was played. All of it works on the rendered image: no browser
extension, no network interception, no reading of another process's memory.

**What it is for.** The engine analyses the position as the game is played, so its evaluation
and its candidate moves can be compared, move by move, with what the players do and with what
other engines say. It turns any game on screen into a live test position for the evaluator,
which is considerably more interesting than a static FEN.

**Playing.** `click_move()` plays the engine's move with the mouse. It exists for one case:
engine-versus-engine games against the bots hosted on Chess.com, which issues no bot accounts
and exposes no bot API — I asked. Chess.com's Fair Play Policy covers this case explicitly: it
"does not apply to games that are not against other users, such as in the game mode versus
Chess.com computer (i.e. non-human, virtual) 'bots'", and lists games against the computer
personalities among its exceptions, where you are "free to experiment with whatever tools and
learn however you choose" ([Fair Play Policy](https://www.chess.com/legal/fair-play)). It is
never used in games against human opponents, rated or not. Where sanctioned automated play
against humans is available, that is the channel used instead: Lichess issues bot accounts and
exposes an API, and this engine has played there as
[Grogros_Zero](https://lichess.org/@/Grogros_Zero), though the bot is not run continuously. The
input path is off by default and has to be enabled explicitly at runtime.

---

## Headless CLI and UCI

`opti_chess_cli` runs without a window:

```text
opti_chess_cli perft <depth> [fen...]
opti_chess_cli perft-bulk <depth> [fen...]
opti_chess_cli divide <depth> [fen...]
opti_chess_cli perft-suite [quick|full] [bulk]
opti_chess_cli bench [iterations]
opti_chess_cli uci
opti_chess_cli search <iterations> [fen...]
opti_chess_cli solve <max_iterations> <uci,uci|-> <min_value> <fen...>
opti_chess_cli absolve <max_depth> <fen...>
```

With no FEN, `perft`, `perft-bulk`, `divide` and `search` use the start position. The FEN is given as separate arguments (`... w - - 0 1`).

- `perft` counts the leaf nodes at a depth (copy-make). `perft-bulk` does the same with bulk counting at depth 1. `divide` prints the count under each root move, in UCI notation.
- `perft-suite` checks the standard perft positions against reference counts and exits with status 1 on a mismatch. `full` searches deeper than `quick` (the default); `bulk` uses bulk counting.
- `bench` runs a fixed set of 8 positions (2000 iterations each by default) with `OPTI_SEED=42` (unless the variable is already set) and prints nodes per second and a signature of the results.
- `search` runs the GrogrosZero search for the given number of iterations, in 10 steps, and prints one line per step (iterations, ms, boards in use, root value, best move, depth, DAG counters), then the principal variation. It uses the DAG unless `OPTI_NO_DAG` is set. Extra dumps are controlled by `OPTI_SEARCH_*` variables ([`docs/ENVIRONMENT.md`](docs/ENVIRONMENT.md)).
- `solve` searches in chunks of 500 iterations up to `max_iterations` and reports the first iteration count from which, to the end, every legal root move is expanded, the most visited root move is in the expected (winning) UCI list with a value of at least `min_value` (side to move's point of view), and every move outside the list is below +200. With `-` the side to move is lost: every move must leave the opponent at `min_value` or more. Exit status 0 if solved, 1 otherwise. It uses the DAG unless `OPTI_NO_DAG` is set.
- `absolve` is an experimental classical alpha-beta with a transposition table, independent of GrogrosZero. Its evaluation is material plus pawn advancement only. It prints one line per depth up to `max_depth`.
- `uci` is a minimal UCI loop, described below.

**UCI dialogue.** Supported commands: `uci` (replies `id name OptiChess`, `id author Martin`, `uciok`), `isready`, `ucinewgame`, `position startpos` or `position fen <FEN>` followed by optional `moves ...`, `go`, `quit`. Anything else, including `stop`, is ignored. `position` with an unreadable FEN keeps the previous position and prints `info string bad fen`; an illegal move stops the move list and prints `info string illegal move <move>`.

`go` is synchronous and accepts `nodes`, `movetime`, `wtime`/`btime`/`winc`/`binc` and `infinite`. The budget takes `nodes` first, then `movetime`, then the clock of the side to move (`time / 30 + inc / 2`, clamped to 50 ms to 10 s), then `infinite` (20000 nodes). `depth` is parsed and has no effect. With none of them it searches 2000 iterations. It prints one `info` line, then the move:

```text
info nodes <n> time <ms> score cp <x>
bestmove <move>
```

`score cp` is from the side to move. A forced mate is reported as `score mate <n>`, with `n > 0` when the side to move mates (previously a mate was printed as a very large `cp` value). `bestmove 0000` is printed if the search returns no legal move. No streamed `info` during the search.

There are no UCI options: the engine advertises none and `setoption` is ignored. Tuning is done only through environment variables (`OPTI_*`), listed in [`docs/ENVIRONMENT.md`](docs/ENVIRONMENT.md).

Example session (full FEN with clocks):

```text
uci
isready
position startpos moves e2e4 e7e5
go nodes 500
position fen 4k3/8/8/K2pP2r/8/8/8/8 w - d6 0 1
go nodes 200
quit
```

The replies include `uciok`, `readyok`, `info nodes <n> time <ms> score cp <x>` and `bestmove <move>`.

Search mode: the search used by UCI `go`, `bench` and the puzzle tests (`PuzzleRunner::run` in `puzzle.cpp`) runs in DAG mode by default (`g_tt_node_dag` is set for the call). `search` and `solve` do too. `OPTI_NO_DAG=1` gives the pure tree search in all of them. The GUI also starts in DAG mode (`O` toggles it, `OPTI_NO_DAG` is not read). In DAG mode the stored values are refreshed with the exact value of the cyclic game graph, where a repetition cycle is a draw (`OPTI_DAG_EXACT_EVERY=<n>` sets the refresh interval in iterations; the refresh is skipped under the shared tree). On Fine #70 it finds the only winning move, 1.Kb1, in about 1 s. See [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md).

---

## Testing

**Automated tests** are a GoogleTest executable, `opti_chess_tests.exe`, built from three files in `opti_chess/tests/`: `unit_test.cpp` (FEN, perft, move generation, evaluation, search, puzzles), `rules_test.cpp` (stalemate, checkmate, fifty-move rule, threefold repetition in a game, incremental Zobrist key after castling and en passant) and `uci_test.cpp` (the `uci.h` functions: move conversion round trip, `position` handling, `go` budget precedence, `cp` and `mate` scores). Run the fast set from the release build:

```powershell
.\build\windows-release\Release\opti_chess_tests.exe --gtest_filter="-*Debug*:*Perf*"
```

CI runs ctest with this exclusion regex (the long benchmarks are left out):

```text
ctest --test-dir build/windows-release -C Release --output-on-failure -E "Debug\.|Perf\.|LichessBenchmark|CalibratedBatch|TestsTxtBatch|TimeBudgetLadder|ScalingBenchmark|TimeBenchmark|GuiLikeBench|ParamSweep|OFFvsDAG"
```

CI also runs `Puzzle.LichessBenchmark5000` as a GATE-500 check (500 puzzles, 2000 nodes each, `OPTI_SEED=42`), which fails if fewer than 400 puzzles are solved.

One test is order-dependent: `Puzzle.SessionAccumulation` passes when run alone but failed once in the full CI set (a node leak reported under the DAG, seen on both `main` and the review branch). See [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md), Known limitations.

**Perft.** Move generation is checked against reference node counts from [chessprogramming.org](https://www.chessprogramming.org/Perft_Results), not from the engine itself. `opti_chess_cli perft-suite` covers the start position, Kiwipete, positions 3 to 6 and a promotion-heavy position; it must report 7/7. `full` mode searches deeper than `quick`.

**Harness.** `scripts/harness.ps1` builds the tests, the GUI and the CLI from one tree, then runs `perft-suite`, the gtest set, a UCI smoke session and `bench`. Options: `-NoBuild`, `-NoGtest`, `-Full`, `-BenchIters 2000`. `scripts/perf_compare.ps1 -A old.exe -B new.exe` gives interleaved A/B medians for perft and bench.

**Legacy in-GUI suite.** Pressing `T` in the GUI runs the older suite in `tests.cpp`, which reads `Tests.txt` at runtime (additional puzzles can be appended there). It is not part of CI.

---

## Project structure

```
.
├── README.md
├── LICENSE
├── CONTRIBUTING.md
├── TECH_DEBT.md, BUGS-audit.md  # Debt ledger, GUI bug audit
├── docs/                    # AUDIT.md, AUDIT_TODO.md, ARCHITECTURE.md, ENVIRONMENT.md, BENCHMARKS.md
├── scripts/                 # harness.ps1, perf_compare.ps1, gui_drive.ps1, Lichess download scripts
├── tests/                   # Lichess puzzle and evaluation data files (lichess_*.txt)
├── .github/workflows/       # build.yml (CI)
└── opti_chess/
    ├── CMakeLists.txt       # Targets, FetchContent dependencies, post-build resource copy
    ├── CMakePresets.json    # windows-release / windows-debug presets
    ├── main.cpp             # GUI entry point
    ├── main_gui.h           # Application loop, input handling, engine actions
    ├── board.cpp/h          # Board state, bitboards, make_move, hashing
    ├── board_fen.cpp        # FEN import and export
    ├── board_display.cpp    # Console printing, SAN labels
    ├── movegen.cpp          # Legal move generation
    ├── exploration_diag.cpp # GrogrosZero search, quiescence, node tree and DAG
    ├── exploration.h        # Node, ChildLink, search globals and buffers
    ├── graph_game.h         # GraphGame: finite two-player game graph, draw on infinite play, solve_graph_game (exact DAG values)
    ├── evaluation.cpp/h     # Evaluator weights and the Evaluation result
    ├── eval_core/king/pawn/mobility/misc.cpp  # Evaluation terms
    ├── zobrist.cpp/h        # Zobrist keys and transposition table
    ├── buffer.cpp/h         # Node and Board memory pools
    ├── game_tree.cpp/h      # Played variations, independent of the search tree
    ├── gui.cpp/h            # raylib interface: board, worker thread, snapshot
    ├── gui_panel.cpp        # Tabs, player rows, chances bar
    ├── ui.cpp/h, ui_text.h  # Widgets, colours, strings (EN/FR)
    ├── neural_network.cpp/h # Small MLP with random weights, not used by the evaluation
    ├── puzzle.cpp/h         # PuzzleRunner: headless search driver for tests and the CLI
    ├── stockfish_adapter.cpp/h  # Subprocess client to an external Stockfish
    ├── uci.cpp/h            # UCI helpers: move text, position, go budget, score (cp or mate)
    ├── cli.cpp              # opti_chess_cli: perft, perft-bulk, divide, perft-suite, bench, uci, search, solve, absolve
    ├── selfplay.cpp         # opti_chess_selfplay: search parameter matches
    ├── tests.cpp/h          # Legacy in-GUI suite (perft, evaluation, puzzles)
    ├── windows_tests.cpp/h  # Win32 layer: physical memory probe, screen binding (see above)
    ├── useful_functions.cpp/h
    ├── tests/unit_test.cpp  # GoogleTest suite (opti_chess_tests)
    ├── tests/rules_test.cpp # GoogleTest: game-end rules, incremental Zobrist keys (opti_chess_tests)
    ├── tests/uci_test.cpp   # GoogleTest: uci.h functions (opti_chess_tests)
    ├── tests/sizeof_test.cpp # Not listed in CMakeLists.txt, so not built
    ├── ALGORITHMS.md        # Algorithm reference
    ├── BUGFIXES.md          # Bug ledger
    ├── BENCHMARKS.md        # Benchmark notes
    ├── ROADMAP.md, TODO_list.txt, Tests.txt
    ├── docs/                # DEVELOPMENT.md, older ARCHITECTURE.md
    └── resources/           # Images, fonts, sounds, shaders, opening book
```

---

## Performance design and memory model

Search speed is the main design constraint, and it drives most of the structural choices:

- **No heap allocation in the search hot path** — nodes and boards come from pools allocated once at startup.
- **No virtual functions** anywhere in the codebase, so search and evaluation make no virtual calls.
- **Compile-time constants** wherever the value allows it (constexpr attack tables, direction tables and limits in `board.h`).
- **A memory ceiling by construction** — pool capacity is derived from available physical memory and capped; a full pool deepens the existing tree instead of growing.
- **Cache-conscious layout** for the structures touched on every node.

Benchmarks are reproducible from the repository: `perft-suite full` and `bench` through `scripts/perf_compare.ps1`. Node counts and the bench signature are deterministic; nodes per second depend on the machine and on background load, so the audit's before/after numbers are medians over interleaved runs (see [`docs/AUDIT.md`](docs/AUDIT.md), section 6). Profiling before and after any change to `exploration_diag.cpp`, `eval_*.cpp` or `movegen.cpp` is the working rule.

---

## Documentation

| File | Contents |
|------|----------|
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | Architecture: build targets, board representation, move generation, search, evaluation, memory model, tools, known limitations |
| [`docs/ENVIRONMENT.md`](docs/ENVIRONMENT.md) | Every `OPTI_*` environment variable read by the engine, the tools and the tests: file, default, effect |
| [`opti_chess/docs/DEVELOPMENT.md`](opti_chess/docs/DEVELOPMENT.md) | Build, run, validate, troubleshoot |
| [`opti_chess/docs/ARCHITECTURE.md`](opti_chess/docs/ARCHITECTURE.md) | Older architecture note, superseded by `docs/ARCHITECTURE.md`, kept for history |
| [`opti_chess/ALGORITHMS.md`](opti_chess/ALGORITHMS.md) | Implementation-level reference: sign conventions, mate encoding, `Node` invariants, GrogrosZero loop, quiescence, TT semantics |
| [`opti_chess/BUGFIXES.md`](opti_chess/BUGFIXES.md) | Ledger of algorithmic bugs — symptom, root cause, fix — including the ones still open, ranked by severity |
| [`docs/RELEASE.md`](docs/RELEASE.md) | Puzzle results and estimated Elo of every version, and how to measure them |
| [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) | Reproducible perft and bench numbers, before/after each optimisation |
| [`opti_chess/BENCHMARKS.md`](opti_chess/BENCHMARKS.md) | Older benchmark notes |
| [`docs/AUDIT.md`](docs/AUDIT.md) | Engine audit of 2026-10-12: architecture map, bug table with status, headless harness, before/after speed, structure decision |
| [`docs/AUDIT_TODO.md`](docs/AUDIT_TODO.md) | TODO and FIXME inventory with file and line |
| [`CONTRIBUTING.md`](CONTRIBUTING.md) | Conventions and expectations for changes |

Most of the documentation is in English. Some source comments are still in French (for example in `exploration_diag.cpp`), and the two personal working notes listed under [Project status](#project-status) are in French.

---

## Screenshots

The three captures below predate the tabbed panel: they show the former single analysis screen, on three positions taken from the test suite (`tests.cpp`). The board carries the search's candidate moves as arrows scored by win rate; the right column holds the evaluation breakdown, the search and transposition-table statistics, and the ranked variations; the PGN of the game tree sits at the bottom.

**A tactical position — the search finds `1.Qxa7`, the move the suite expects here**

![GrogrosZero finding a queen sacrifice](opti_chess/resources/readme/search_tactical_sacrifice.png)

Evaluation `+311` at 96% confidence, WDL `834/153/12`, depth 14, 460k nodes at 27.1 kN/s. The transposition-table panel reports 387k entries and a 20% hit rate over 490k probes, against 71.2k overwrites.

**A middlegame position the engine judges lost for the side to move**

![GrogrosZero on a losing position](opti_chess/resources/readme/search_worse_position.png)

White to move at WDL `29/148/822` — 2.9% winning chances against 82.2% losing. The search still ranks the exchange sacrifice `21.Rxf6` first, ahead of the quiet alternatives: the ranking is driven by win rate, not by material.

**A trapped-piece reference position, seen from Black's side**

![Evaluation of the trapped-bishop position](opti_chess/resources/readme/evaluation_trapped_bishop.png)

The bishop on a2 is trapped in White's camp. The evaluator returns `+506` with WDL `887/101/10`, inside the `[300, 600]` band and the `[0.85, 0.95]` win-rate band that the evaluation test asserts for this position.

> Captured with the in-app screenshot key (`TAB`).

---

## Project status

Stated plainly, so nothing here is a surprise:

- **Windows only.** The CMake file carries Linux and macOS branches, but the Win32 integration layer (`windows_tests.*`, and console setup in `main_gui.h`) is not yet abstracted, so those targets do not compile today.
- **UCI is minimal.** `opti_chess_cli uci` covers the commands listed above and nothing more (no `stop`, no `setoption` and no advertised options, one `info` line per `go` and no streamed search info). The engine is not rated on a public list. Engine-vs-engine matches are the `selfplay.cpp` parameter matches; the optional click-based play path is described in [Screen binding](#screen-binding-windows).
- **Automated tests exist, but coverage is partial.** `opti_chess_tests` (GoogleTest) runs in CI on push to `main` and on pull requests, together with the GATE-500 puzzle check. The GUI itself is still checked by hand, and the in-GUI `T` suite is legacy.
- **`board.cpp` is still the largest engine file.** Move generation was split out into `movegen.cpp`; further splits are proposed in [`docs/AUDIT.md`](docs/AUDIT.md) (section 7).
- **Two working files are still in French**: `TODO_list.txt`, the development backlog, and the annotations in `Tests.txt`. They are personal working notes rather than documentation.
- **Known open engine bugs are tracked publicly** in [`BUGFIXES.md`](opti_chess/BUGFIXES.md) and [`docs/AUDIT.md`](docs/AUDIT.md) rather than left implicit.

---

## License

Released under the [MIT License](LICENSE).
