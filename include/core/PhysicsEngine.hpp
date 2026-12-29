#pragma once

#include "core/GameState.hpp"

class PhysicsEngine {
public:
    static bool is_valid_index(const GameState& state, int idx) noexcept {
        return idx >= 0 && idx < static_cast<int>(state.board.size());
    }

    static bool can_pour(const GameState& state, int from_idx, int to_idx) noexcept {
        if (from_idx == to_idx) return false;
        if (!is_valid_index(state, from_idx) || !is_valid_index(state, to_idx)) return false;

        const Flask& f1 = state.board[static_cast<std::size_t>(from_idx)];
        const Flask& f2 = state.board[static_cast<std::size_t>(to_idx)];

        if (f1.colors.empty()) return false;
        if (f2.max_cap <= 0) return false;
        if (static_cast<int>(f2.colors.size()) >= f2.max_cap) return false;

        if (f2.colors.empty()) return true;
        return f1.colors.back() == f2.colors.back();
    }

    // Mutates state in place when legal and returns true; returns false with no change otherwise.
    static bool apply_pour(GameState& state, int from_idx, int to_idx) {
        if (!can_pour(state, from_idx, to_idx)) return false;

        Flask& src = state.board[static_cast<std::size_t>(from_idx)];
        Flask& dst = state.board[static_cast<std::size_t>(to_idx)];
        int moving_color = src.colors.back();

        while (!src.colors.empty() &&
               src.colors.back() == moving_color &&
               static_cast<int>(dst.colors.size()) < dst.max_cap) {
            src.colors.pop_back();
            dst.colors.push_back(moving_color);
        }
        return true;
    }

    static GameState do_pour(const GameState& state, int from_idx, int to_idx) {
        GameState next = state;
        apply_pour(next, from_idx, to_idx);
        return next;
    }

    static bool is_won(const GameState& state) noexcept {
        if (state.board.empty()) return false;
        for (const Flask& f : state.board) {
            if (!f.is_done()) return false;
        }
        return true;
    }
};
