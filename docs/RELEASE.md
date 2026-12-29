# Release figures

Rule (Martin, 2026-12-26): **every version handed over comes with its Lichess puzzle results and its
estimated Elo, compared with the previous version.** A version without these figures is not finished.

## What to give

1. Lichess puzzles: number, solved, rate, time per move, at 500 iterations (deterministic) and at 0.1 s
   per move, with the lost and won puzzles against the previous version.
2. Estimated Elo with its 95 % interval: a match on the clock against Stockfish limited to 1800, same
   openings for both versions, and, when the search or the evaluation changed, a direct match against the
   previous version.
3. The conditions: machine, games in parallel, pace, number of games, exact commits.
4. What is measured, what is estimated, what is not proven.

## Reference engine

Always the latest stable release of Stockfish, never a pre-release (Martin, 2026-12-29). Version and path are in one file,
`opti_chess/resources/tests/stockfish.txt`, read by the scripts and by the Tests tab. Now: Stockfish 19.

- Check before a series of measures: `python scripts/reference_engine.py` (fails when a newer stable release is out).
- Update: official Windows build in a new folder, the two lines of the file, then the values of `positions.txt` again.
- `UCI_Elo 1800` of one version is not the one of another. **Scores against 17 or 17.1 are never compared with scores against 19**:
  to compare a branch with main, play both against the current reference. The scripts refuse another version.

## How to measure

- Puzzles, from `opti_chess/`, `OPTI_SEED=42`: `opti_chess_tests --gtest_filter=Puzzle.LichessBenchmark5000`
  with `OPTI_PUZZLE_NODES=500`, then without it and with `OPTI_PUZZLE_TIME=0.1`. `OPTI_BENCH_LOG` gives one
  line per puzzle; `OPTI_PUZZLE_SKIP` and `OPTI_PUZZLE_MAX` split the run into parts. Compare two versions on
  the puzzles that changed: chi2 = (|lost - won| - 1)^2 / (lost + won), significant above 3.84.
- Elo: `python scripts/strength_match.py --engine <cli> --sf-elo 1800 --tc 10+0.1
  --rounds 4 --concurrency 4` (200 games). Direct match: `--opponent-uci <previous cli>`.
- Measures on the clock need a quiet machine: nothing heavy next to them, versions one after the other.

- Reference of the "Lichess puzzles" button of the GUI (`TESTS-TAB.md`), at each version installed:
  `python scripts/puzzle_reference.py <opti_chess.exe of that version> <its name>` writes `tests/lichess_5000_ref.txt`.

## How to read them

- 1800 is the scale of Stockfish's `UCI_Elo`, at a fast pace, between engines. The estimate is
  1800 + the measured difference. It is not a FIDE, chess.com or Lichess rating.
- 200 games give about ±45 Elo: a difference of 10 Elo between two versions cannot be seen. A few
  thousand games would be needed.
- The gap in direct matches is usually larger than the gap against another engine.
- At a fixed number of iterations the same opening gives the same game: only 50 games differ with the 25 openings. Give
  one start position per pair of games (`--fens`).

## Versions

No row is measured against Stockfish 19 yet: all the scores below are against 17 or 17.1, so the next version needs main measured
again next to it.

| Version | Puzzles, 500 iterations | Puzzles, 0.1 s per move | Against Stockfish 17 / 17.1 at 1800 (200 games) | Estimated Elo |
|---|---|---|---|---|
| `858f03c` (main, 2026-12-25) | 4093/5000, 81.9 % | 4087/5000, 81.7 % | 66.0 %, +115 [+71, +163] (measured on 2026-12-25) | about 1915 [1871, 1963] |
| `03fc973` (test, 2026-12-26) | 4088/5000, 81.8 % | 4081/5000, 81.6 % | 68.8 %, +137 [+91, +188] | about 1937 [1891, 1988] |
| `dev/poiroux/version-2712` (2026-12-27) | 4073/5000, 81.5 % | 4087/5000, 81.7 % | 68.2 %, +133 [+87, +183] | about 1933 [1887, 1983] |
| `dev/poiroux/fine70-clock-2912` (`6ee00a3`, 2026-12-29) | 4104/5000, 82.1 % | 4091/5000, 81.8 % | 76.2 %, +203 [+155, +258] | about 2003 [1955, 2058] |

Changes against the previous version:

- `03fc973`: 500 iterations, 5 puzzles lost and 0 won (chi2 3.20); 0.1 s, 38 lost and 32 won (chi2 0.36).
- `version-2712`: 500 iterations, 77 lost and 62 won (chi2 1.41); 0.1 s, 74 lost and 80 won (chi2 0.16). Direct
  match of 600 games at 1500 iterations per move: 54.6 %, +32 Elo [+8, +56].
- `fine70-clock-2912`, against its base `8e44cd9`: 500 iterations, 52 lost and 83 won (chi2 6.67); 0.1 s, 63 lost and 80
  won (chi2 1.79). `8e44cd9` played its 200 games at the same time: 69.2 %, +141 [+96, +191]. Direct match, 294 games from 147
  different positions: +83 Elo [+47, +121] at 1500 iterations per move, +69 [+34, +107] at 5+0.05.

Measured: the puzzles and the scores of the matches. Estimated: the Elo column. Not proven: any order between these
versions against Stockfish (the intervals overlap), and the level against humans.

Conditions of 2026-12-27: PC with 24 threads, Windows 11, one search thread per engine. Puzzles in 4 parts at the same
time, quiet machine. Matches against Stockfish 17.1, 10+0.1, 25 openings with both colours, 4 rounds, 6 games
at the same time, other programs using part of the processor. The commits after the evaluation change only
touch the interface, so the engine of `version-2712` is the one measured.

Conditions of 2026-12-29: same PC. For the puzzles at 0.1 s and for the matches against Stockfish 17 (10+0.1, 4 games at a
time for each version), both versions ran at the same time, so under the same load, next to other programs and to a build.
The load makes the level against Stockfish less comparable with the rows above; the pair is comparable.
