# Search non-determinism under load (ENGINE-FIX-0812 § 4.5)

Branch `dev/poiroux/nondeterminism` (from `main` `27ee523`), 2026-12-11. MSVC toolset of the
`build/windows-release` tree, Release.

## 1. Verdict

`opti_chess_cli search N` is deterministic. It was not reproduced, on today's `main` or on the
2026-12-08 binary, idle or under full CPU load. No red test was written because there is no failing
behaviour to pin. No code was changed.

The 12/08 observation (`f1d3` under load, `a2a3` idle) is explained by a difference in what was run,
not by the load. Two settings give `f1d3` on the same binary (measured below):

- the `iters 10000` line of the output instead of the `iters 20000` line, or
- `OPTI_NO_DAG=1` in the environment (tree mode, as in a shell set up for matches).

Which of the two happened on 12/08 cannot be recovered: the 12/08 match script is not in the repo,
and no log of that run remains.

## 2. Measurements

Position `r3kb1r/p1q2ppp/2P1pn2/1Qn1p3/8/2N5/PPP2PPP/R1B1KB1R w KQkq - 3 11`,
`opti_chess_cli search 20000`. "Load" = 24 busy PowerShell loops (one per logical core), started
3 s before the runs.

| Binary | Condition | Runs | `iters 10000` | `iters 20000` |
|---|---|---|---|---|
| `main` `27ee523` | idle, no `OPTI_SEED` | 6 | — | `a2a3` 225, boards 133557, all identical |
| `main` | load | 4 | `f1d3` 184 | `a2a3` 225, boards 133557, all identical |
| `main` | `OPTI_SEED` = 1, 2, 77 | 3 | `f1d3` 184 | `a2a3` 225, identical |
| `main` | cwd `C:\tmp` | 1 | `f1d3` 184 | `a2a3` 225 |
| `main` | `OPTI_NO_DAG=1` | 1 | `f1d3` 184 | **`f1d3`** 197 |
| `main` | `OPTI_TT_MAIN=1` | 1 | `f1d3` 184 | `b5c4` 197 |
| 12/08 `3ec3fbf` | idle | 3 | `f1d3` 117 | `a2a3` 209, boards 46878, all identical |
| 12/08 `3ec3fbf` | load | 4 | `f1d3` 117 | `a2a3` 209, boards 46878, all identical |
| 12/08 `3ec3fbf` | `OPTI_NO_DAG=1` | 1 | `f1d3` 86 | **`f1d3`** 145 |

Identical means every printed field matched (value, best, boards, depth, pruned, map, hits,
misses), except the wall-clock `ms`. `docs/ENGINE-WEAK-0912.md` § 5 already reported the same
result on 12/09 (two loaded runs identical).

## 3. Sources reviewed

None of these makes `search` depend on load, time or process state:

- Wall-clock budget: `max_time` check at `exploration_diag.cpp:853` and the quiescence deadline at
  `exploration_diag.cpp:2519`. `cmd_search` passes `max_time = 0` (`cli.cpp:258`) and never sets
  `g_search_deadline` (it stays 0, `exploration_diag.cpp:84`). Both are off.
- DAG refresh cadence: counted in iterations (`exploration_diag.cpp:940-946`), not time.
- `_time_spent` (`exploration_diag.cpp:821, 831, 959`): accounting and display only
  (`get_iterations_per_second`, `exploration_diag.cpp:2511`), never read by selection.
- Zobrist keys: random per process unless `OPTI_SEED` is set (`zobrist.cpp:20-21`). Three seeds
  gave bit-identical searches here. With 64-bit keys a collision is the only way keys could change
  a search, so this is a latent, not observed, source.
- Pools: `reset_search_state` allocates a fixed 500000 slots (`puzzle.cpp:29-31`, default in
  `puzzle.h`), independent of RAM. This matters: the 20000-iteration search fills the arenas
  (`pruned 483699`), so pool size changes the result.
- Threads: `search` is single-threaded (no `OPTI_THREADS`, no shared tree).
- Data files relative to cwd: none affect the search (cwd test above).

## 4. One real load-dependent path (GUI only)

`compute_pool_sizing` (`buffer.cpp:130-170`) sizes the node and board pools from the free physical
RAM at that moment (`get_available_physical_memory`, `windows_tests.cpp:81-87`). It is called by
the GUI (`gui.cpp:222-263`) and some tests, not by the CLI, UCI or `PuzzleRunner`. In the GUI, a long
analysis that fills the pools therefore depends on how much memory other processes use. This is
intended (use the RAM that is free). It is outside the scope of § 4.5. A fixed size would make GUI
analyses reproducible, at the cost of a smaller tree on large machines or allocation failures on small
ones. That is Martin's call, not a fix.

## 5. Recommendation

- Close § 4.5 as not reproducible.
- When comparing `search` outputs, quote the `iters N` line and the `OPTI_*` environment with
  the result.
