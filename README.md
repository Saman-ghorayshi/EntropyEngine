# Entropy Engine

A C++20 water-sort puzzle solver and visualizer using optimal A\* with canonical state deduplication.

![Entropy Engine solving a 6-color water-sort board](assets/demo.gif)

Click flasks to pour manually, or press `SPACE` / `A` to watch A\* solve the board while showing nodes explored, nodes generated, solve time, and remaining queued moves.

## Build and Run

### Solve any board from the CLI (or run headless benchmarks)

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DENTROPY_BUILD_APP=OFF -DENTROPY_BUILD_BENCH=ON -DENTROPY_BUILD_TESTS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/entropy_bench --solve "1234-2341-3412-4123--" --mode optimal
./build/entropy_bench --random --compare-idastar --seeds 15 --colors 4,6,8,10,12
```

Compact board codes list each flask bottom-to-top separated by `-` (`1`–`9` and `A`–`Z` for colors 1–35, empty segment for empty flasks). Pass `--board "<code>"` on desktop or `?board=<code>` in the WebAssembly URL to open a specific puzzle directly.

### Desktop visualizer (raylib 5.5)

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target EntropyEngine -j
./build/EntropyEngine
```

raylib is fetched at tag `5.5` via CMake `FetchContent`. On Linux, install the standard X11/OpenGL dev packages (`libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-dev libasound2-dev`). Pass `--capture <dir>` to render a reproducible seeded solve into PNG frames offscreen.

## Controls

| Key | Action | Key | Action |
| :--- | :--- | :--- | :--- |
| `Click` | Select / pour flask | `SPACE` | Solve once and step one AI move |
| `A` | Toggle auto-play | `H` | Toggle next-move hint arrow |
| `Z` / `←` | Undo last move | `Y` / `→` | Redo move |
| `R` | Restart current seed | `N` | New random seed |
| `M` | Cycle Optimal A\* / Weighted 2x / IDA\* | `B` | Copy board code to clipboard |
| `+` / `-` | Change color count (3–10) | `C` | Toggle colorblind labels |

## How It Works

- **Canonical state packing (`include/core/GameState.hpp`).** Flask order does not affect the puzzle, so swapping two slots produces the same logical state. For standard boards (up to 16 flasks, 4 layers, colors 1–63), each flask packs `max_cap` and its four color slots into a single `uint32_t`, sorted on the stack and mixed with `splitmix64` — avoiding heap allocations during hashing and equality checks. Larger boards fall back to an exact length-prefixed `std::vector<int>` encoding.
- **Invertible level generator (`include/core/LevelGen.hpp`).** Levels start solved and apply seeded `std::mt19937` reverse pours where each step leaves the source either empty or matching the poured color and places it onto an empty or non-matching top. Every forward `PhysicsEngine::do_pour(to, from)` strictly undoes its reverse step, guaranteeing solvability by induction (including with 1 empty flask).
- **Admissible heuristic (`include/ai/Solver.hpp`).**
  `h(s) = color_transitions(s) + sum_c max(0, bottom_flasks(c) - ceil(total_c / max_cap))`.
  Every legal pour clears at most one adjacent color boundary or reduces an extra bottom block of color `c` by one, never both (pouring a non-bottom block into an empty flask increases `bottom_flasks` by 1 while removing 1 transition). That makes `h` admissible and consistent, so `Optimal` A\* finds shortest solutions.
- **Flat arena search (`include/ai/Solver.hpp`).** Queue entries store only `(f, h, g, node_idx)` instead of copying full move vectors. A `best_g` map with per-node `superseded` flags lets Weighted A\* (`w = 2.0`) re-open cheaper paths safely, skips pouring mono-color flasks into empty flasks and duplicate empty targets, and enforces `max_nodes` / `max_time_ms` budgets so hard or unsolvable boards return `LimitReached` or `Unsolvable`.

## Benchmarks

Measured in Release (`g++ 12.2`, `-O3`) via `entropy_bench` across 25 seeds with 2 empty flasks (`max_nodes=100000`):

### Uniform random shuffles (A\* vs Weighted A\* vs IDA\*)

Measured in Release (`g++ 12.2`, `-O3`) via `entropy_bench --random --compare-idastar --seeds 15 --max-nodes 100000`:

| Colors | Variant | Solved | Avg Explored | Avg Generated | Avg Moves | Avg Time |
| ---: | :--- | :---: | ---: | ---: | ---: | ---: |
| 4 | Raw Optimal A\* | 15/15 | 15.3 | 78.7 | 10.5 | 0.081 ms |
| 4 | Canon+Sym Optimal A\* | 15/15 | 13.6 | 43.7 | 10.5 | 0.053 ms |
| 4 | Canon+Sym W=2.0 | 15/15 | 12.0 | 37.5 | 10.8 | 0.037 ms |
| 4 | Canon+Sym IDA\* | 15/15 | 15.6 | 33.5 | 10.5 | 0.022 ms |
| 6 | Canon+Sym Optimal A\* | 15/15 | 52.3 | 137.7 | 17.3 | 0.192 ms |
| 6 | Canon+Sym W=2.0 | 15/15 | 18.9 | 66.9 | 17.7 | 0.083 ms |
| 6 | Canon+Sym IDA\* | 15/15 | 90.5 | 162.4 | 17.3 | 0.124 ms |
| 8 | Canon+Sym Optimal A\* | 15/15 | 70.0 | 210.7 | 24.1 | 0.392 ms |
| 8 | Canon+Sym W=2.0 | 15/15 | 29.0 | 88.5 | 24.8 | 0.129 ms |
| 8 | Canon+Sym IDA\* | 15/15 | 200.1 | 374.6 | 24.1 | 0.327 ms |
| 10 | Raw Optimal A\* | 15/15 | 309.2 | 787.3 | 31.1 | 1.647 ms |
| 10 | Canon+Sym Optimal A\* | 15/15 | 174.6 | 379.4 | 31.1 | 0.769 ms |
| 10 | Canon+Sym W=2.0 | 15/15 | 68.1 | 155.1 | 32.5 | 0.299 ms |
| 10 | Canon+Sym IDA\* | 15/15 | 483.1 | 752.5 | 31.1 | 0.834 ms |
| 12 | Raw Optimal A\* | 15/15 | 772.9 | 1745.6 | 38.1 | 4.734 ms |
| 12 | Canon+Sym Optimal A\* | 15/15 | 437.3 | 828.8 | 38.1 | 2.101 ms |
| 12 | Canon+Sym W=2.0 | 15/15 | 126.7 | 233.0 | 39.7 | 0.579 ms |
| 12 | Canon+Sym IDA\* | 15/15 | 2016.3 | 3023.4 | 38.1 | 4.015 ms |

Because the admissible heuristic already prunes most dead ends, canonical deduplication plus symmetry pruning gives a measured **~2.1×–2.3×** speedup on 10–12 color random boards (while against unguided `h=0` BFS on 5 colors it cuts explored nodes **22.6×** — see [docs/benchmark-note.md](docs/benchmark-note.md)). `IDA*` beats `A*` up to 8 colors by avoiding heap overhead; past 10 colors, `A*` wins because it never re-expands earlier thresholds.

Run `./build/entropy_bench --random --compare-bfs --seeds 15 --colors 3,4,5` to reproduce the `h=0` BFS comparison.

### Reverse-pour generated levels

| Colors | Variant | Solved | Avg Explored | Avg Generated | Avg Moves | Avg Time |
| ---: | :--- | :---: | ---: | ---: | ---: | ---: |
| 4 | Canon+Sym Optimal | 25/25 | 10.9 | 43.8 | 9.1 | 0.101 ms |
| 6 | Canon+Sym Optimal | 25/25 | 22.5 | 93.2 | 13.1 | 0.232 ms |
| 8 | Canon+Sym Optimal | 25/25 | 35.6 | 131.1 | 17.4 | 0.366 ms |
| 10 | Canon+Sym Optimal | 25/25 | 37.2 | 126.1 | 20.4 | 0.258 ms |

## Known Limitations

- The solver runs synchronously on the UI thread with a 250k-node / 2-second cap; normal 3–10 color boards solve in ~1 ms, though adversarial custom boards hitting the cap will pause briefly before showing `NODE LIMIT HIT`.
- UI text loads a system sans-serif font (`Segoe UI`, `Arial`, `DejaVu Sans`, or `Liberation Sans`) when available and falls back to raylib's default bitmap font otherwise.
- `empty_flasks` is fixed to `2` in the GUI (the core library and `entropy_bench --empties` support arbitrary counts).

## Layout

```text
include/core/BoardCodec.hpp     compact hyphenated board encoder/decoder
include/core/GameState.hpp      Flask, GameState, CanonicalKey, hash
include/core/PhysicsEngine.hpp  bounds-checked can_pour / apply_pour / is_won
include/core/LevelGen.hpp       seeded mt19937 invertible reverse-pour generator
include/ai/Solver.hpp           arena A* / Weighted A* / IDA*, heuristic, budgets
include/ui/Renderer.hpp         shared layout, hit-testing, glass flasks, pour anim
include/ui/Dashboard.hpp        side rail telemetry and controls legend
src/main.cpp                    desktop/WASM loop, --board/?board=, --capture
src/shell.html                  minimal WebAssembly shell with OpenGraph metadata
src/bench_main.cpp              CLI solver (--solve) and benchmark runner
tests/test_engine.cpp           engine, BFS-optimality, heuristic, and budget checks
```

## License

MIT — see [LICENSE](LICENSE).
