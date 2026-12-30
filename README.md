# Entropy Engine

A C++20 water-sort puzzle solver and visualizer using optimal A\* with canonical state deduplication.

![Entropy Engine solving a 6-color water-sort board](assets/demo.gif)

Click flasks to pour manually (with live move grading — `Optimal`, `Inaccuracy`, `Mistake`, or `Dead End`), press `E` to edit or paste any puzzle, or press `SPACE` / `A` to watch the packed `BitboardSolver` solve it.

![Entropy Engine interactive board editor](assets/editor.png)

## Build and Run

### Solve any board from the CLI (or run headless benchmarks)

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DENTROPY_BUILD_APP=OFF -DENTROPY_BUILD_BENCH=ON -DENTROPY_BUILD_TESTS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/entropy_bench --solve "1234-2341-3412-4123--" --mode optimal --json
./build/entropy_bench --random --compare-bitboard --seeds 20 --colors 6,8,10,12,14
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
| `E` | Toggle interactive board editor (`Paste`, `+`/`-` tube, `1`–`9` color) | `C` | Toggle colorblind labels |
| `+` / `-` | Change color count (3–10) | | |

## How It Works

- **Canonical state packing (`include/core/GameState.hpp`).** Flask order does not affect the puzzle, so swapping two slots produces the same logical state. For standard boards (up to 16 flasks, 4 layers, colors 1–63), each flask packs `max_cap` and its four color slots into a single `uint32_t`, sorted on the stack and mixed with `splitmix64` — avoiding heap allocations during hashing and equality checks. Larger boards fall back to an exact length-prefixed `std::vector<int>` encoding.
- **Invertible level generator (`include/core/LevelGen.hpp`).** Levels start solved and apply seeded `std::mt19937` reverse pours where each step leaves the source either empty or matching the poured color and places it onto an empty or non-matching top. Every forward `PhysicsEngine::do_pour(to, from)` strictly undoes its reverse step, guaranteeing solvability by induction (including with 1 empty flask).
- **Admissible heuristic (`include/ai/Solver.hpp`).**
  `h(s) = color_transitions(s) + sum_c max(0, bottom_flasks(c) - ceil(total_c / max_cap))`.
  Every legal pour clears at most one adjacent color boundary or reduces an extra bottom block of color `c` by one, never both (pouring a non-bottom block into an empty flask increases `bottom_flasks` by 1 while removing 1 transition). That makes `h` admissible and consistent, so `Optimal` A\* finds shortest solutions.
- **Packed bitboard engine (`include/ai/BitboardSolver.hpp`).** Standard boards (up to 16 flasks, 4 layers, colors 1–15) pack each flask into 16 bits (`uint16_t`, 4 nibbles) — **32 bytes per board** — and track `best_g` in a flat linear-probing hash table (256-slot initial table) instead of `std::unordered_map`, avoiding per-node heap allocations. Boards outside those bounds fall back transparently to `Solver::solve_astar`.
- **Live move grading and editor (`src/main.cpp`).** Every manual pour runs a 60 ms `BitboardSolver` check before and after the move to grade it (`Optimal`, `Inaccuracy`, `Mistake`, or `Dead End`) and update the evaluation bar on the left rail. Press `E` to build custom boards, paste a board code from the clipboard, and check color balance and solvability live.

## Benchmarks

Measured in Release (`g++ 12.2`, `-O3`) via `entropy_bench` across 25 seeds with 2 empty flasks (`max_nodes=100000`):

### Packed bitboard A\* vs `std::vector<Flask>` A\* (6–14 colors)

Measured in Release (`g++ 12.2`, `-O3`) via `entropy_bench --random --compare-bitboard --seeds 20 --max-nodes 100000`:

| Colors | Variant | Solved | Avg Explored | Avg Generated | Avg Moves | Avg Time | Gen NPS |
| ---: | :--- | :---: | ---: | ---: | ---: | ---: | ---: |
| 6 | Vector A\* Optimal | 20/20 | 49.6 | 144.2 | 17.4 | 0.230 ms | 0.63M/s |
| 6 | Bitboard A\* Opt | 20/20 | 49.6 | 144.2 | 17.4 | 0.087 ms | 1.67M/s |
| 6 | Bitboard W=2.0 | 20/20 | 19.1 | 67.1 | 17.8 | 0.024 ms | 2.74M/s |
| 8 | Vector A\* Optimal | 20/20 | 60.1 | 179.8 | 24.1 | 0.289 ms | 0.62M/s |
| 8 | Bitboard A\* Opt | 20/20 | 60.1 | 179.8 | 24.1 | 0.143 ms | 1.26M/s |
| 8 | Bitboard W=2.0 | 20/20 | 29.1 | 88.3 | 24.9 | 0.046 ms | 1.92M/s |
| 10 | Vector A\* Optimal | 20/20 | 184.3 | 385.6 | 31.1 | 0.938 ms | 0.41M/s |
| 10 | Bitboard A\* Opt | 20/20 | 184.3 | 385.6 | 31.1 | 0.413 ms | 0.93M/s |
| 10 | Bitboard W=2.0 | 20/20 | 61.6 | 145.4 | 32.5 | 0.124 ms | 1.17M/s |
| 12 | Vector A\* Optimal | 20/20 | 475.2 | 899.0 | 38.0 | 2.646 ms | 0.34M/s |
| 12 | Bitboard A\* Opt | 20/20 | 475.2 | 899.0 | 38.0 | 1.196 ms | 0.75M/s |
| 12 | Bitboard W=2.0 | 20/20 | 126.7 | 232.2 | 39.7 | 0.302 ms | 0.77M/s |
| 14 | Vector A\* Optimal | 20/20 | 1562.2 | 2711.3 | 45.2 | 11.551 ms | 0.23M/s |
| 14 | Bitboard A\* Opt | 20/20 | 1562.2 | 2711.3 | 45.2 | 5.307 ms | 0.51M/s |
| 14 | Bitboard W=2.0 | 20/20 | 710.5 | 840.9 | 47.6 | 1.901 ms | 0.44M/s |

Bit-packing plus linear probing produces identical node counts and optimal path lengths while cutting solve time by **2.1×–2.6×** (solving random 14-color puzzles optimally in **5.31 ms** avg, and Weighted `w = 2.0` in **1.90 ms**).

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
include/ai/BitboardSolver.hpp   32-byte packed bitboard A* + flat linear-probing table
include/ai/Solver.hpp           generic arena A* / Weighted A* / IDA*, heuristic, budgets
include/ui/Renderer.hpp         shared layout, hit-testing, glass flasks, pour anim
include/ui/Dashboard.hpp        side rail telemetry and controls legend
src/main.cpp                    desktop/WASM loop, --board/?board=, --capture
src/shell.html                  minimal WebAssembly shell with OpenGraph metadata
src/bench_main.cpp              CLI solver (--solve) and benchmark runner
tests/test_engine.cpp           engine, BFS-optimality, heuristic, and budget checks
```

## License

MIT — see [LICENSE](LICENSE).
