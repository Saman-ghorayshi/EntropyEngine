#pragma once

#include "ai/Solver.hpp"
#include "core/GameState.hpp"
#include "core/PhysicsEngine.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <limits>
#include <queue>
#include <vector>

// Zero-heap-per-node packed solver for standard boards:
//   - 2..16 flasks
//   - uniform max_cap == 4
//   - color IDs in 1..15 (4 bits per layer -> 16 bits per flask -> 32 bytes per board)
// Uses a flat open-addressing hash table (linear probing) instead of std::unordered_map.
// Boards outside those bounds fall back transparently to Solver::solve_astar.
class BitboardSolver {
public:
    static constexpr int kMaxFlasks = 16;
    static constexpr int kMaxColors = 15;
    static constexpr int kCap = 4;

    using Tubes = std::array<std::uint16_t, kMaxFlasks>;

    static bool can_pack(const GameState& s) noexcept {
        if (s.board.size() < 2 || s.board.size() > kMaxFlasks) return false;
        for (const Flask& f : s.board) {
            if (f.max_cap != kCap) return false;
            if (f.colors.size() > kCap) return false;
            for (int c : f.colors) {
                if (c < 1 || c > kMaxColors) return false;
            }
        }
        return true;
    }

    static Tubes pack(const GameState& s) noexcept {
        Tubes tubes{};
        for (std::size_t i = 0; i < s.board.size(); ++i) {
            std::uint16_t t = 0;
            for (std::size_t j = 0; j < s.board[i].colors.size(); ++j) {
                t |= static_cast<std::uint16_t>(static_cast<std::uint16_t>(s.board[i].colors[j]) << (j * 4));
            }
            tubes[i] = t;
        }
        return tubes;
    }

    static AIMetrics solve(const GameState& start_state, const SolverOptions& options = {}) {
        if (!can_pack(start_state) || options.mode == SolverMode::IDAStar || !options.canonicalize) {
            return Solver::solve_astar(start_state, options);
        }
        return solve_packed(pack(start_state), static_cast<int>(start_state.board.size()), options);
    }

private:
    static inline int tube_len(std::uint16_t t) noexcept {
        if (t == 0) return 0;
        if ((t & 0xF000u) != 0) return 4;
        if ((t & 0x0F00u) != 0) return 3;
        if ((t & 0x00F0u) != 0) return 2;
        return 1;
    }

    static inline std::uint8_t nibble(std::uint16_t t, int slot) noexcept {
        return static_cast<std::uint8_t>((t >> (slot * 4)) & 0xFu);
    }

    static inline bool tube_is_done(std::uint16_t t) noexcept {
        if (t == 0) return true;
        const std::uint16_t c = static_cast<std::uint16_t>(t & 0xFu);
        if (c == 0) return false;
        const std::uint16_t full = static_cast<std::uint16_t>(c | (c << 4) | (c << 8) | (c << 12));
        return t == full;
    }

    static inline bool tube_is_mono(std::uint16_t t, int len) noexcept {
        if (len <= 0) return false;
        const std::uint8_t c0 = nibble(t, 0);
        for (int i = 1; i < len; ++i) {
            if (nibble(t, i) != c0) return false;
        }
        return true;
    }

    static inline bool is_won(const Tubes& tubes, int n) noexcept {
        for (int i = 0; i < n; ++i) {
            if (!tube_is_done(tubes[static_cast<std::size_t>(i)])) return false;
        }
        return true;
    }

    static inline int heuristic(const Tubes& tubes, int n) noexcept {
        int transitions = 0;
        std::array<std::uint8_t, 16> total{};
        std::array<std::uint8_t, 16> bottoms{};

        for (int i = 0; i < n; ++i) {
            const std::uint16_t t = tubes[static_cast<std::size_t>(i)];
            if (t == 0) continue;
            const std::uint8_t c0 = nibble(t, 0);
            ++bottoms[c0];
            ++total[c0];

            const std::uint8_t c1 = nibble(t, 1);
            if (c1 == 0) continue;
            if (c1 != c0) ++transitions;
            ++total[c1];

            const std::uint8_t c2 = nibble(t, 2);
            if (c2 == 0) continue;
            if (c2 != c1) ++transitions;
            ++total[c2];

            const std::uint8_t c3 = nibble(t, 3);
            if (c3 == 0) continue;
            if (c3 != c2) ++transitions;
            ++total[c3];
        }

        int extra_bottoms = 0;
        for (int c = 1; c <= kMaxColors; ++c) {
            const int b = bottoms[static_cast<std::size_t>(c)];
            if (b <= 1) continue;
            const int min_flasks = (total[static_cast<std::size_t>(c)] + kCap - 1) / kCap;
            if (b > min_flasks) extra_bottoms += (b - min_flasks);
        }
        return transitions + extra_bottoms;
    }

    static inline std::uint64_t canonicalize_and_hash(Tubes key, int n, Tubes& out_key) noexcept {
        for (int i = 1; i < n; ++i) {
            const std::uint16_t cur = key[static_cast<std::size_t>(i)];
            int j = i;
            while (j > 0 && key[static_cast<std::size_t>(j - 1)] > cur) {
                key[static_cast<std::size_t>(j)] = key[static_cast<std::size_t>(j - 1)];
                --j;
            }
            key[static_cast<std::size_t>(j)] = cur;
        }
        out_key = key;

        std::uint64_t h = 0x517cc1b727220a95ULL ^ static_cast<std::uint64_t>(n);
        const int words = (n + 3) / 4;
        for (int w = 0; w < words; ++w) {
            const std::size_t base = static_cast<std::size_t>(w * 4);
            std::uint64_t packed =
                static_cast<std::uint64_t>(key[base]) |
                (static_cast<std::uint64_t>(key[base + 1]) << 16) |
                (static_cast<std::uint64_t>(key[base + 2]) << 32) |
                (static_cast<std::uint64_t>(key[base + 3]) << 48);
            detail::hash_combine_u64(h, packed);
        }
        return h;
    }

    static inline bool apply_pour(Tubes& tubes, int from, int to) noexcept {
        std::uint16_t src = tubes[static_cast<std::size_t>(from)];
        std::uint16_t dst = tubes[static_cast<std::size_t>(to)];
        if (src == 0) return false;
        int src_len = tube_len(src);
        int dst_len = tube_len(dst);
        if (dst_len >= kCap) return false;

        const std::uint8_t top = nibble(src, src_len - 1);
        if (dst_len > 0 && nibble(dst, dst_len - 1) != top) return false;

        while (src_len > 0 && dst_len < kCap && nibble(src, src_len - 1) == top) {
            --src_len;
            src &= static_cast<std::uint16_t>(~(0xFu << (src_len * 4)));
            dst |= static_cast<std::uint16_t>(static_cast<std::uint16_t>(top) << (dst_len * 4));
            ++dst_len;
        }
        tubes[static_cast<std::size_t>(from)] = src;
        tubes[static_cast<std::size_t>(to)] = dst;
        return true;
    }

    // Flat linear-probing table mapping canonical 32-byte board -> (best_g, arena_idx).
    struct FlatBestTable {
        struct Slot {
            std::uint64_t hash = 0;
            Tubes key{};
            std::int32_t g = 0;
            std::int32_t node_idx = -1; // -1 = empty
        };

        std::vector<Slot> slots;
        std::size_t count = 0;
        std::size_t n_flasks = 0;

        explicit FlatBestTable(std::size_t initial_pow2 = 256, std::size_t n = 0)
            : slots(initial_pow2), n_flasks(n) {}

        bool keys_equal(const Tubes& a, const Tubes& b) const noexcept {
            for (std::size_t i = 0; i < n_flasks; ++i) {
                if (a[i] != b[i]) return false;
            }
            return true;
        }

        void rehash(std::size_t new_cap) {
            std::vector<Slot> next(new_cap);
            const std::size_t mask = new_cap - 1;
            for (const Slot& s : slots) {
                if (s.node_idx < 0) continue;
                std::size_t idx = static_cast<std::size_t>(s.hash) & mask;
                while (next[idx].node_idx >= 0) idx = (idx + 1) & mask;
                next[idx] = s;
            }
            slots.swap(next);
        }

        bool insert_or_improve(const Tubes& key,
                               std::uint64_t hash,
                               int g,
                               int new_node_idx,
                               int& prev_idx) {
            if ((count + 1) * 10 >= slots.size() * 6) {
                rehash(slots.size() * 2);
            }
            const std::size_t mask = slots.size() - 1;
            std::size_t idx = static_cast<std::size_t>(hash) & mask;
            while (true) {
                Slot& s = slots[idx];
                if (s.node_idx < 0) {
                    s.hash = hash;
                    s.key = key;
                    s.g = g;
                    s.node_idx = new_node_idx;
                    ++count;
                    prev_idx = -1;
                    return true;
                }
                if (s.hash == hash && keys_equal(s.key, key)) {
                    if (g >= s.g) return false;
                    prev_idx = s.node_idx;
                    s.g = g;
                    s.node_idx = new_node_idx;
                    return true;
                }
                idx = (idx + 1) & mask;
            }
        }
    };

    struct ArenaNode {
        Tubes tubes{};
        std::int32_t parent = -1;
        std::int16_t g = 0;
        std::uint8_t from = 0;
        std::uint8_t to = 0;
    };

    struct QueueItem {
        float f = 0.0f;
        std::int16_t h = 0;
        std::int16_t g = 0;
        std::int32_t node_idx = 0;

        bool operator>(const QueueItem& other) const noexcept {
            if (f != other.f) return f > other.f;
            if (h != other.h) return h > other.h;
            return g < other.g;
        }
    };

    static AIMetrics solve_packed(const Tubes& start, int n, const SolverOptions& options) {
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

        const int h_start = options.use_heuristic ? heuristic(start, n) : 0;
        metrics.heuristic_start = h_start;

        if (is_won(start, n)) {
            metrics.nodes_explored = 1;
            metrics.nodes_generated = 1;
            return finish(SolveStatus::Solved);
        }

        const float weight = (options.mode == SolverMode::Weighted)
                                 ? static_cast<float>(std::max(1.0, options.weight))
                                 : 1.0f;

        std::vector<ArenaNode> arena;
        std::vector<std::uint8_t> superseded;
        arena.reserve(512);
        superseded.reserve(512);

        FlatBestTable best(256, static_cast<std::size_t>(n));
        std::priority_queue<QueueItem, std::vector<QueueItem>, std::greater<QueueItem>> pq;

        Tubes canon_start{};
        const std::uint64_t h0 = canonicalize_and_hash(start, n, canon_start);
        int prev_idx = -1;
        best.insert_or_improve(canon_start, h0, 0, 0, prev_idx);

        arena.push_back(ArenaNode{start, -1, 0, 0, 0});
        superseded.push_back(0);
        pq.push(QueueItem{weight * static_cast<float>(h_start),
                          static_cast<std::int16_t>(h_start),
                          0,
                          0});
        metrics.nodes_generated = 1;
        metrics.peak_queue_size = 1;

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
            const Tubes curr_tubes = arena[static_cast<std::size_t>(curr.node_idx)].tubes;

            if (is_won(curr_tubes, n)) {
                int idx = curr.node_idx;
                while (idx != -1 && arena[static_cast<std::size_t>(idx)].parent != -1) {
                    const ArenaNode& node = arena[static_cast<std::size_t>(idx)];
                    metrics.path.push_back(Move{node.from, node.to});
                    idx = node.parent;
                }
                std::reverse(metrics.path.begin(), metrics.path.end());
                return finish(SolveStatus::Solved);
            }

            const int next_g = curr.g + 1;
            for (int i = 0; i < n; ++i) {
                const std::uint16_t src = curr_tubes[static_cast<std::size_t>(i)];
                if (src == 0) continue;
                const int src_len = tube_len(src);
                const bool src_mono = tube_is_mono(src, src_len);
                const std::uint8_t src_top = nibble(src, src_len - 1);
                bool seen_empty = false;

                for (int j = 0; j < n; ++j) {
                    if (i == j) continue;
                    const std::uint16_t dst = curr_tubes[static_cast<std::size_t>(j)];
                    const bool dst_empty = (dst == 0);

                    if (dst_empty) {
                        if (options.prune_symmetry && (src_mono || seen_empty)) continue;
                        if (options.prune_symmetry) seen_empty = true;
                    } else {
                        const int dst_len = tube_len(dst);
                        if (dst_len >= kCap) continue;
                        if (nibble(dst, dst_len - 1) != src_top) continue;
                    }

                    Tubes next_tubes = curr_tubes;
                    apply_pour(next_tubes, i, j);

                    Tubes next_canon{};
                    const std::uint64_t next_hash = canonicalize_and_hash(next_tubes, n, next_canon);
                    const int new_idx = static_cast<int>(arena.size());
                    if (!best.insert_or_improve(next_canon, next_hash, next_g, new_idx, prev_idx)) {
                        continue;
                    }
                    if (prev_idx >= 0) {
                        superseded[static_cast<std::size_t>(prev_idx)] = 1;
                    }

                    const int next_h = options.use_heuristic ? heuristic(next_tubes, n) : 0;
                    arena.push_back(ArenaNode{
                        next_tubes,
                        curr.node_idx,
                        static_cast<std::int16_t>(next_g),
                        static_cast<std::uint8_t>(i),
                        static_cast<std::uint8_t>(j)});
                    superseded.push_back(0);
                    pq.push(QueueItem{
                        static_cast<float>(next_g) + weight * static_cast<float>(next_h),
                        static_cast<std::int16_t>(next_h),
                        static_cast<std::int16_t>(next_g),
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
