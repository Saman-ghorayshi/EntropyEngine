#pragma once

#include "core/GameState.hpp"
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

// Compact hyphen-separated board notation (bottom layer -> top layer per flask):
//   Colors 1..9  -> '1'..'9'
//   Colors 10..35 -> 'A'..'Z'
//   Empty flask  -> empty segment between hyphens
// Example (4 colors + 2 empty): "1234-2341-3412-4123--"
class BoardCodec {
public:
    static bool color_to_char(int color, char& out) noexcept {
        if (color >= 1 && color <= 9) {
            out = static_cast<char>('0' + color);
            return true;
        }
        if (color >= 10 && color <= 35) {
            out = static_cast<char>('A' + (color - 10));
            return true;
        }
        return false;
    }

    static bool char_to_color(char ch, int& out) noexcept {
        if (ch >= '1' && ch <= '9') {
            out = ch - '0';
            return true;
        }
        unsigned char uch = static_cast<unsigned char>(ch);
        if (std::isalpha(uch)) {
            char up = static_cast<char>(std::toupper(uch));
            if (up >= 'A' && up <= 'Z') {
                out = 10 + (up - 'A');
                return true;
            }
        }
        return false;
    }

    static bool encode(const GameState& state, std::string& out) {
        out.clear();
        if (state.board.empty()) return false;
        for (std::size_t i = 0; i < state.board.size(); ++i) {
            if (i > 0) out.push_back('-');
            for (int c : state.board[i].colors) {
                char ch = 0;
                if (!color_to_char(c, ch)) return false;
                out.push_back(ch);
            }
        }
        return true;
    }

    static bool decode(std::string_view text, GameState& out, std::string& err, int default_cap = 4) {
        out.board.clear();
        err.clear();

        if (text.empty()) {
            err = "board string is empty";
            return false;
        }
        if (default_cap <= 0) {
            err = "flask capacity must be positive";
            return false;
        }

        int max_len = default_cap;
        std::size_t start = 0;
        while (start <= text.size()) {
            std::size_t dash = text.find('-', start);
            std::string_view seg =
                (dash == std::string_view::npos) ? text.substr(start) : text.substr(start, dash - start);

            Flask f;
            f.max_cap = default_cap;
            f.colors.reserve(seg.size());
            for (char ch : seg) {
                int color = 0;
                if (!char_to_color(ch, color)) {
                    out.board.clear();
                    err = std::string("invalid color character '") + ch + "' (use 1-9 or A-Z)";
                    return false;
                }
                f.colors.push_back(color);
            }
            if (static_cast<int>(f.colors.size()) > max_len) {
                max_len = static_cast<int>(f.colors.size());
            }
            out.board.push_back(std::move(f));

            if (dash == std::string_view::npos) break;
            start = dash + 1;
        }

        if (out.board.size() < 2) {
            out.board.clear();
            err = "board must contain at least 2 flasks";
            return false;
        }

        // Uniform capacity matching the tallest flask encountered (at least default_cap).
        for (Flask& f : out.board) {
            f.max_cap = max_len;
        }
        return true;
    }
};
