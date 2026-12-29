# Entropy Engine

A C++20 water-sort puzzle solver and visualizer using optimal A\* with canonical state deduplication.

![Entropy Engine solving a 6-color water-sort board](assets/demo.gif)

Click flasks to pour manually, or press `SPACE` / `A` to watch A\* solve the board while showing nodes explored, nodes generated, solve time, and remaining queued moves.

## Build and Run

### Headless tests and benchmark (no GUI, no raylib)

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DENTROPY_BUILD_APP=OFF -DENTROPY_BUILD_BENCH=ON -DENTROPY_BUILD_TESTS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/entropy_bench --random --seeds 25 --colors 4,6,8,10
```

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
| `Z` / `U` | Undo last move | `R` | Restart current seed |
| `N` | New random seed | `M` | Toggle Optimal A\* / Weighted 2x |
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

### Uniform random shuffles

| Colors | Variant | Solved | Avg Explored | Avg Generated | Avg Moves | Avg Time |
| ---: | :--- | :---: | ---: | ---: | ---: | ---: |
| 4 | Raw Optimal | 25/25 | 16.7 | 84.1 | 10.8 | 0.140 ms |
| 4 | Canon+Sym Optimal | 25/25 | 14.1 | 44.7 | 10.8 | 0.083 ms |
| 4 | Canon+Sym W=2.0 | 25/25 | 12.2 | 37.6 | 11.0 | 0.059 ms |
| 6 | Raw Optimal | 25/25 | 65.0 | 250.0 | 17.6 | 0.468 ms |
| 6 | Canon+Sym Optimal | 25/25 | 46.2 | 138.0 | 17.6 | 0.286 ms |
| 6 | Canon+Sym W=2.0 | 25/25 | 19.3 | 67.4 | 18.0 | 0.129 ms |
| 8 | Raw Optimal | 25/25 | 105.1 | 387.9 | 24.3 | 0.725 ms |
| 8 | Canon+Sym Optimal | 25/25 | 68.2 | 185.6 | 24.3 | 0.484 ms |
| 8 | Canon+Sym W=2.0 | 25/25 | 29.3 | 88.6 | 25.1 | 0.175 ms |
| 10 | Raw Optimal | 25/25 | 319.2 | 831.0 | 31.2 | 2.428 ms |
| 10 | Canon+Sym Optimal | 25/25 | 192.8 | 408.7 | 31.2 | 1.083 ms |
| 10 | Canon+Sym W=2.0 | 25/25 | 58.8 | 142.0 | 32.6 | 0.372 ms |

Because the admissible heuristic already prunes most dead ends, canonical deduplication plus symmetry pruning gives a measured **~2.0×–2.2×** speedup on 10-color random boards (while against unguided `h=0` BFS on 5 colors it cuts explored nodes **22.6×** — see [docs/benchmark-note.md](docs/benchmark-note.md)), and Weighted A\* (`w = 2.0`) drops average 10-color solve time to **0.37 ms** at roughly +1.4 moves.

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
include/core/GameState.hpp      Flask, GameState, CanonicalKey, hash
include/core/PhysicsEngine.hpp  bounds-checked can_pour / apply_pour / is_won
include/core/LevelGen.hpp       seeded mt19937 invertible reverse-pour generator
include/ai/Solver.hpp           arena A* (Optimal / Weighted), heuristic, budgets
include/ui/Renderer.hpp         shared layout, hit-testing, glass flasks, pour anim
include/ui/Dashboard.hpp        side rail telemetry and controls legend
src/main.cpp                    desktop loop and --capture offscreen exporter
src/bench_main.cpp              headless CLI benchmark runner
tests/test_engine.cpp           engine, BFS-optimality, heuristic, and budget checks
```

## License

MIT — see [LICENSE](LICENSE).
