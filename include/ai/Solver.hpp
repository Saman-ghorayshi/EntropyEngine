#pragma once

#include "core/GameState.hpp"
#include "core/PhysicsEngine.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <unordered_map>
#include <vector>

struct Move {
    int from = -1;
    int to = -1;
};

enum class SolverMode {
    Optimal,
    Weighted,
    IDAStar
};

enum class SolveStatus {
    Solved,
    Unsolvable,
    LimitReached
};

struct SolverOptions {
    SolverMode mode = SolverMode::Optimal;
    double weight = 2.0; // used when mode == SolverMode::Weighted (clamped >= 1.0)
    int max_nodes = 250000; // <= 0 disables limit
    double max_time_ms = 5000.0; // <= 0 disables limit
    bool canonicalize = true;
    bool prune_symmetry = true;
    bool use_heuristic = true; // false runs uniform-cost / BFS (h = 0) baseline
};

struct AIMetrics {
    std::vector<Move> path;
    int nodes_explored = 0;
    int nodes_generated = 0;
    int peak_queue_size = 0;
    int heuristic_start = 0;
    double compute_time_ms = 0.0;
    SolveStatus status = SolveStatus::Unsolvable;
    SolverMode mode = SolverMode::Optimal;
    bool success = false;
};

struct RawStateKey {
    std::vector<int> data;
    std::uint64_t hash = 0;

    bool operator==(const RawStateKey& other) const noexcept {
        return hash == other.hash && data == other.data;
    }

    static RawStateKey from_state(const GameState& s) {
        RawStateKey key;
        std::size_t total = 0;
        for (const Flask& f : s.board) total += f.colors.size() + 2;
        key.data.reserve(total);
        std::uint64_t h = 0x243f6a8885a308d3ULL ^ s.board.size();
        for (const Flask& f : s.board) {
            key.data.push_back(f.max_cap);
            key.data.push_back(static_cast<int>(f.colors.size()));
            detail::hash_combine_u64(h, static_cast<std::uint64_t>(static_cast<std::uint32_t>(f.max_cap)));
            detail::hash_combine_u64(h, static_cast<std::uint64_t>(f.colors.size()));
            for (int c : f.colors) {
                key.data.push_back(c);
                detail::hash_combine_u64(h, static_cast<std::uint64_t>(static_cast<std::uint32_t>(c)));
            }
        }
        key.hash = h;
        return key;
    }
};

namespace std {
template <>
struct hash<RawStateKey> {
    std::size_t operator()(const RawStateKey& k) const noexcept {
        return static_cast<std::size_t>(k.hash);
    }
};
} // namespace std

class Solver {
public:
    // Admissible and consistent lower bound on remaining pours:
    //   1. Each adjacent color transition inside a flask takes >= 1 pour to clear.
    //   2. If color c occupies the bottom of B flasks and at least ceil(total_c / max_cap)
    //      flasks are needed to hold all units of c, at least B - ceil(total_c / max_cap)
    //      bottom blocks must be emptied.
    // A single legal pour can decrement either term by at most 1, never both.
    static int admissible_heuristic(const GameState& s) {
        int transitions = 0;
        int max_cap = 0;
        std::array<int, 64> small_total{};
        std::array<int, 64> small_bottom{};
        std::unordered_map<int, int> large_total;
        std::unordered_map<int, int> large_bottom;
        bool used_large = false;

        for (const Flask& f : s.board) {
            if (f.max_cap > max_cap) max_cap = f.max_cap;
            transitions += f.color_transitions();
            if (f.colors.empty()) continue;

            int bottom = f.colors[0];
            if (bottom >= 1 && bottom < 64) {
                ++small_bottom[static_cast<std::size_t>(bottom)];
            } else if (bottom > 0) {
                ++large_bottom[bottom];
                used_large = true;
            }
            for (int c : f.colors) {
                if (c >= 1 && c < 64) {
                    ++small_total[static_cast<std::size_t>(c)];
                } else if (c > 0) {
                    ++large_total[c];
                    used_large = true;
                }
            }
        }

        if (max_cap <= 0) return transitions;

        int extra_bottoms = 0;
        for (int c = 1; c < 64; ++c) {
            int b = small_bottom[static_cast<std::size_t>(c)];
            if (b <= 1) continue;
            int total = small_total[static_cast<std::size_t>(c)];
            int min_flasks = (total + max_cap - 1) / max_cap;
            if (b > min_flasks) extra_bottoms += (b - min_flasks);
        }
        if (used_large) {
            for (const auto& [c, b] : large_bottom) {
                if (b <= 1) continue;
                int total = large_total[c];
                int min_flasks = (total + max_cap - 1) / max_cap;
                if (b > min_flasks) extra_bottoms += (b - min_flasks);
            }
        }
        return transitions + extra_bottoms;
    }

    static AIMetrics solve_astar(const GameState& start_state, const SolverOptions& options = {}) {
        if (options.mode == SolverMode::IDAStar) {
            return solve_idastar(start_state, options);
        }
        if (options.canonicalize) {
            return solve_impl<CanonicalKey>(
                start_state,
                options,
                [](const GameState& s) { return s.canonical_key(); });
        }
        return solve_impl<RawStateKey>(
            start_state,
            options,
            [](const GameState& s) { return RawStateKey::from_state(s); });
    }

    // Optimal Iterative Deepening A* using O(depth) stack frames plus a
    // per-iteration canonical min-g transposition table to prune cycles and
    // dominated branches while preserving exact optimality.
    static AIMetrics solve_idastar(const GameState& start_state, const SolverOptions& options = {}) {
        AIMetrics metrics;
        metrics.mode = SolverMode::IDAStar;
        auto start_time = std::chrono::steady_clock::now();

        auto finish = [&](SolveStatus st) {
            auto end_time = std::chrono::steady_clock::now();
            metrics.compute_time_ms =
                std::chrono::duration<double, std::milli>(end_time - start_time).count();
            metrics.status = st;
            metrics.success = (st == SolveStatus::Solved);
            return metrics;
        };

        if (start_state.board.empty()) {
            return finish(SolveStatus::Unsolvable);
        }

        const int h_start = options.use_heuristic ? admissible_heuristic(start_state) : 0;
        metrics.heuristic_start = h_start;
        metrics.nodes_generated = 1;

        if (PhysicsEngine::is_won(start_state)) {
            metrics.nodes_explored = 1;
            return finish(SolveStatus::Solved);
        }

        static constexpr int kInf = std::numeric_limits<int>::max() / 4;
        static constexpr int kFound = -1;
        static constexpr int kLimit = -2;

        std::vector<Move> path;
        std::unordered_map<CanonicalKey, int> iter_min_g;
        int threshold = h_start;
        GameState work = start_state;

        auto dfs = [&](auto& self, int g, int bound) -> int {
            if (options.max_nodes > 0 && metrics.nodes_explored >= options.max_nodes) {
                return kLimit;
            }
            if (options.max_time_ms > 0.0 && (metrics.nodes_explored & 255) == 0) {
                auto now = std::chrono::steady_clock::now();
                double elapsed = std::chrono::duration<double, std::milli>(now - start_time).count();
                if (elapsed >= options.max_time_ms) return kLimit;
            }

            const int h = options.use_heuristic ? admissible_heuristic(work) : 0;
            const int f = g + h;
            if (f > bound) return f;

            ++metrics.nodes_explored;
            if (g + 1 > metrics.peak_queue_size) {
                metrics.peak_queue_size = g + 1;
            }

            if (PhysicsEngine::is_won(work)) {
                return kFound;
            }

            CanonicalKey key = work.canonical_key();
            auto it = iter_min_g.find(key);
            if (it != iter_min_g.end() && g >= it->second) {
                return kInf;
            }
            iter_min_g[std::move(key)] = g;

            int min_next = kInf;
            const int n = static_cast<int>(work.board.size());
            std::vector<int> seen_empty_caps;
            // Save snapshot for undo; IDA* keeps only O(depth) snapshots on the call stack.
            GameState saved;

            for (int i = 0; i < n; ++i) {
                const Flask& src = work.board[static_cast<std::size_t>(i)];
                if (src.colors.empty()) continue;
                const bool src_mono = src.is_mono();
                seen_empty_caps.clear();

                for (int j = 0; j < n; ++j) {
                    if (i == j) continue;
                    const Flask& dst = work.board[static_cast<std::size_t>(j)];
                    const bool dst_empty = dst.colors.empty();

                    if (options.prune_symmetry && dst_empty) {
                        if (src_mono) continue;
                        if (std::find(seen_empty_caps.begin(), seen_empty_caps.end(), dst.max_cap) !=
                            seen_empty_caps.end()) {
                            continue;
                        }
                    }

                    if (!PhysicsEngine::can_pour(work, i, j)) continue;
                    if (options.prune_symmetry && dst_empty) {
                        seen_empty_caps.push_back(dst.max_cap);
                    }

                    saved = work;
                    PhysicsEngine::apply_pour(work, i, j);
                    path.push_back(Move{i, j});
                    ++metrics.nodes_generated;

                    const int res = self(self, g + 1, bound);
                    if (res == kFound || res == kLimit) return res;
                    if (res < min_next) min_next = res;

                    path.pop_back();
                    work = std::move(saved);
                }
            }
            return min_next;
        };

        while (true) {
            iter_min_g.clear();
            const int res = dfs(dfs, 0, threshold);
            if (res == kFound) {
                metrics.path = std::move(path);
                return finish(SolveStatus::Solved);
            }
            if (res == kLimit) {
                return finish(SolveStatus::LimitReached);
            }
            if (res >= kInf) {
                return finish(SolveStatus::Unsolvable);
            }
            threshold = res;
        }
    }

private:
    struct ArenaNode {
        GameState state;
        int parent = -1;
        Move move{};
        int g = 0;
    };

    struct QueueItem {
        double f = 0.0;
        int h = 0;
        int g = 0;
        int node_idx = 0;

        bool operator>(const QueueItem& other) const noexcept {
            if (f != other.f) return f > other.f;
            if (h != other.h) return h > other.h;
            return g < other.g;
        }
    };

    struct BestEntry {
        int g = std::numeric_limits<int>::max();
        int node_idx = -1;
    };

    template <typename KeyT, typename KeyFn>
    static AIMetrics solve_impl(const GameState& start_state,
                                const SolverOptions& options,
                                KeyFn make_key) {
        AIMetrics metrics;
        metrics.mode = options.mode;
        auto start_time = std::chrono::steady_clock::now();

        auto finish = [&](SolveStatus st) {
            auto end_time = std::chrono::steady_clock::now();
            metrics.compute_time_ms =
                std::chrono::duration<double, std::milli>(end_time - start_time).count();
            metrics.status = st;
            metrics.success = (st == SolveStatus::Solved);
            return metrics;
        };

        if (start_state.board.empty()) {
            return finish(SolveStatus::Unsolvable);
        }

        const int h_start = options.use_heuristic ? admissible_heuristic(start_state) : 0;
        metrics.heuristic_start = h_start;

        if (PhysicsEngine::is_won(start_state)) {
            metrics.nodes_explored = 1;
            return finish(SolveStatus::Solved);
        }

        const double weight = (options.mode == SolverMode::Weighted)
                                  ? std::max(1.0, options.weight)
                                  : 1.0;

        std::vector<ArenaNode> arena;
        std::vector<std::uint8_t> superseded;
        arena.reserve(1024);
        superseded.reserve(1024);

        std::priority_queue<QueueItem, std::vector<QueueItem>, std::greater<QueueItem>> pq;
        std::unordered_map<KeyT, BestEntry> best;

        arena.push_back(ArenaNode{start_state, -1, Move{}, 0});
        superseded.push_back(0);
        best.emplace(make_key(start_state), BestEntry{0, 0});
        pq.push(QueueItem{weight * static_cast<double>(h_start), h_start, 0, 0});
        metrics.nodes_generated = 1;
        metrics.peak_queue_size = 1;

        std::vector<int> seen_empty_caps;

        while (!pq.empty()) {
            const QueueItem curr = pq.top();
            pq.pop();

            if (superseded[static_cast<std::size_t>(curr.node_idx)]) continue;

            if (options.max_nodes > 0 && metrics.nodes_explored >= options.max_nodes) {
                return finish(SolveStatus::LimitReached);
            }
            if (options.max_time_ms > 0.0 && (metrics.nodes_explored & 255) == 0) {
                auto now = std::chrono::steady_clock::now();
                double elapsed = std::chrono::duration<double, std::milli>(now - start_time).count();
                if (elapsed >= options.max_time_ms) {
                    return finish(SolveStatus::LimitReached);
                }
            }

            ++metrics.nodes_explored;

            const GameState curr_state = arena[static_cast<std::size_t>(curr.node_idx)].state;
            if (PhysicsEngine::is_won(curr_state)) {
                int idx = curr.node_idx;
                while (idx != -1 && arena[static_cast<std::size_t>(idx)].parent != -1) {
                    metrics.path.push_back(arena[static_cast<std::size_t>(idx)].move);
                    idx = arena[static_cast<std::size_t>(idx)].parent;
                }
                std::reverse(metrics.path.begin(), metrics.path.end());
                return finish(SolveStatus::Solved);
            }

            const int n = static_cast<int>(curr_state.board.size());
            const int next_g = curr.g + 1;

            for (int i = 0; i < n; ++i) {
                const Flask& src = curr_state.board[static_cast<std::size_t>(i)];
                if (src.colors.empty()) continue;

                const bool src_mono = src.is_mono();
                seen_empty_caps.clear();

                for (int j = 0; j < n; ++j) {
                    if (i == j) continue;
                    const Flask& dst = curr_state.board[static_cast<std::size_t>(j)];
                    const bool dst_empty = dst.colors.empty();

                    if (options.prune_symmetry && dst_empty) {
                        if (src_mono) continue;
                        if (std::find(seen_empty_caps.begin(), seen_empty_caps.end(), dst.max_cap) !=
                            seen_empty_caps.end()) {
                            continue;
                        }
                    }

                    if (!PhysicsEngine::can_pour(curr_state, i, j)) continue;
                    if (options.prune_symmetry && dst_empty) {
                        seen_empty_caps.push_back(dst.max_cap);
                    }

                    GameState next_state = curr_state;
                    PhysicsEngine::apply_pour(next_state, i, j);
                    KeyT next_key = make_key(next_state);

                    auto it = best.find(next_key);
                    if (it != best.end() && next_g >= it->second.g) continue;

                    const int new_idx = static_cast<int>(arena.size());
                    if (it != best.end()) {
                        superseded[static_cast<std::size_t>(it->second.node_idx)] = 1;
                        it->second = BestEntry{next_g, new_idx};
                    } else {
                        best.emplace(std::move(next_key), BestEntry{next_g, new_idx});
                    }

                    const int next_h = options.use_heuristic ? admissible_heuristic(next_state) : 0;
                    arena.push_back(ArenaNode{std::move(next_state), curr.node_idx, Move{i, j}, next_g});
                    superseded.push_back(0);

                    pq.push(QueueItem{
                        static_cast<double>(next_g) + weight * static_cast<double>(next_h),
                        next_h,
                        next_g,
                        new_idx});
                    ++metrics.nodes_generated;
                    if (static_cast<int>(pq.size()) > metrics.peak_queue_size) {
                        metrics.peak_queue_size = static_cast<int>(pq.size());
                    }
                }
            }
        }

        return finish(SolveStatus::Unsolvable);
    }
};
