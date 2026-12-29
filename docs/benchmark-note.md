# Why Fixing the Heuristic Broke Our Own Benchmark

The original README for Entropy Engine claimed canonical state deduplication cut explored nodes by about `100x`. Once we actually measured it, the truth turned out to be much more interesting.

## The two bugs hiding the real numbers

First, the original heuristic charged `h = 2 * color_transitions`. That overestimates remaining pours whenever a flask holds two color blocks separated by a single pour boundary. Worse, the solver used a binary `visited` set with no `best_g` tracking. On 30 seeded 3-color boards compared against BFS, the old solver returned suboptimal paths on **19 out of 30** (each one move longer than optimal).

Second, `LevelGen::make_level` called `srand(time(NULL))` inside the generator function itself, so repeated test calls within the same wall-clock second produced the same board over and over.

## What happened after fixing the search

We replaced the heuristic with an admissible and consistent lower bound:

```text
h(s) = color_transitions(s)
     + sum_c max(0, bottom_flasks(c) - ceil(total_units(c) / max_cap))
```

On the same 30 seeded 3-color boards, `Optimal` A\* now matched exact BFS length 30/30 times. Then we ran `entropy_bench --random --compare-bfs --seeds 15 --colors 3,4,5` (`g++ 12.2 -O3`, 2 empty flasks):

| Colors | Variant | Avg Explored | Avg Generated | Avg Time |
| ---: | :--- | ---: | ---: | ---: |
| 3 | Raw BFS (`h=0`) | 688.9 | 1013.7 | 1.853 ms |
| 3 | Canon+Sym BFS (`h=0`) | 111.3 | 115.4 | 0.310 ms |
| 3 | Raw Optimal A\* | 11.5 | 50.7 | 0.063 ms |
| 3 | Canon+Sym Optimal A\* | 9.9 | 26.7 | 0.037 ms |
| 4 | Raw BFS (`h=0`) | 4071.3 | 6107.3 | 11.831 ms |
| 4 | Canon+Sym BFS (`h=0`) | 371.1 | 376.8 | 0.936 ms |
| 4 | Raw Optimal A\* | 15.3 | 78.7 | 0.126 ms |
| 4 | Canon+Sym Optimal A\* | 13.6 | 43.7 | 0.059 ms |
| 5 | Raw BFS (`h=0`) | 22863.2 | 35996.3 | 126.579 ms |
| 5 | Canon+Sym BFS (`h=0`) | 1010.8 | 1022.9 | 4.125 ms |
| 5 | Raw Optimal A\* | 18.0 | 105.4 | 0.245 ms |
| 5 | Canon+Sym Optimal A\* | 16.5 | 59.7 | 0.123 ms |

## The takeaway

Canonical deduplication really *does* kill combinatorial explosion against unguided search: on 5-color random boards with `h=0`, it cuts explored nodes **22.6x** (`22,863` down to `1,011`) and runtime **30.7x**.

But the heuristic does almost all of the pruning. Going from `Raw BFS` (`22,863` nodes) to `Raw Optimal A*` (`18.0` nodes) drops search work by over **1,200x** before deduplication even matters. Once the heuristic is tight, canonicalization still pays off — especially on harder 10-color random boards (`319.2 -> 192.8` explored, `2.428 ms -> 1.083 ms`) — just by **~2x**, not `100x`.

The lesson generalizes past puzzles: if a single optimization looks like a 100x win, double-check whether your baseline is missing something obvious.
