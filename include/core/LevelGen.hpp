#pragma once

#include "core/GameState.hpp"
#include "core/PhysicsEngine.hpp"
#include <algorithm>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

class LevelGen {
public:
    static GameState make_level(int num_colors,
                                int empty_flasks,
                                int mix_steps,
                                std::uint32_t seed,
                                int flask_cap = 4,
                                std::vector<std::pair<int, int>>* out_solution = nullptr) {
        if (out_solution) out_solution->clear();
        GameState s;
        if (num_colors <= 0 || empty_flasks < 0 || flask_cap <= 0) {
            return s;
        }

        s.board.reserve(static_cast<std::size_t>(num_colors + empty_flasks));
        for (int c = 1; c <= num_colors; ++c) {
            Flask f;
            f.max_cap = flask_cap;
            f.colors.assign(static_cast<std::size_t>(flask_cap), c);
            s.board.push_back(std::move(f));
        }
        for (int i = 0; i < empty_flasks; ++i) {
            Flask f;
            f.max_cap = flask_cap;
            s.board.push_back(std::move(f));
        }

        if (mix_steps <= 0 || s.board.size() < 2) {
            return s;
        }

        std::mt19937 rng(seed);
        struct ReverseMove {
            int from;
            int to;
            int count;
        };

        std::vector<ReverseMove> candidates;
        std::vector<ReverseMove> fallback_undo;
        std::vector<std::pair<int, int>> witness;
        witness.reserve(static_cast<std::size_t>(mix_steps));

        int prev_from = -1;
        int prev_to = -1;
        const int n = static_cast<int>(s.board.size());

        // Each reverse move (from -> to, k units of top color c) requires:
        //   1. to is empty or to.top != c (so forward do_pour stops at k units)
        //   2. either from is mono-color and emptied completely (k == run == size),
        //      or at least one unit of c stays on top of from (k <= run - 1).
        // Therefore forward PhysicsEngine::do_pour(to, from) is the exact inverse,
        // proving solvability by induction for every generated level.
        int max_extra = (num_colors >= 2 && empty_flasks >= 1) ? 16 : 0;
        for (int step = 0; step < mix_steps + max_extra; ++step) {
            if (step >= mix_steps && !PhysicsEngine::is_won(s)) break;

            candidates.clear();
            fallback_undo.clear();
            for (int from = 0; from < n; ++from) {
                const Flask& src = s.board[static_cast<std::size_t>(from)];
                if (src.colors.empty()) continue;

                const int c = src.colors.back();
                const int run = src.top_run_length();
                const bool is_mono = (run == static_cast<int>(src.colors.size()));

                for (int to = 0; to < n; ++to) {
                    if (from == to) continue;
                    const Flask& dst = s.board[static_cast<std::size_t>(to)];
                    const int free_space = dst.max_cap - static_cast<int>(dst.colors.size());
                    if (free_space <= 0) continue;
                    if (!dst.colors.empty() && dst.colors.back() == c) continue;

                    const int max_partial = std::min(run - 1, free_space);
                    const bool is_immediate_undo = (from == prev_to && to == prev_from);
                    auto& bucket = is_immediate_undo ? fallback_undo : candidates;

                    for (int k = 1; k <= max_partial; ++k) {
                        bucket.push_back({from, to, k});
                    }
                    if (is_mono && run <= free_space) {
                        bucket.push_back({from, to, run});
                    }
                }
            }

            const auto& pool = candidates.empty() ? fallback_undo : candidates;
            if (pool.empty()) break;

            std::uniform_int_distribution<std::size_t> dist(0, pool.size() - 1);
            const ReverseMove mv = pool[dist(rng)];

            Flask& src = s.board[static_cast<std::size_t>(mv.from)];
            Flask& dst = s.board[static_cast<std::size_t>(mv.to)];
            for (int k = 0; k < mv.count; ++k) {
                dst.colors.push_back(src.colors.back());
                src.colors.pop_back();
            }
            witness.push_back({mv.to, mv.from});
            prev_from = mv.from;
            prev_to = mv.to;
        }

        if (out_solution) {
            std::reverse(witness.begin(), witness.end());
            *out_solution = std::move(witness);
        }
        return s;
    }

    static GameState make_level(int num_colors, int empty_flasks, int mix_steps) {
        std::random_device rd;
        return make_level(num_colors, empty_flasks, mix_steps, rd());
    }
};
