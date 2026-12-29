#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

// One bottle in the puzzle. Bottom is index 0; top (pour end) is back().
struct Flask {
    std::vector<int> colors; // valid fluid colors are > 0; 0 is reserved for empty
    int max_cap = 4;

    bool is_done() const noexcept {
        if (max_cap <= 0) return false;
        if (colors.empty()) return true;
        if (static_cast<int>(colors.size()) != max_cap) return false;
        int c = colors[0];
        if (c <= 0) return false;
        for (std::size_t i = 1; i < colors.size(); ++i) {
            if (colors[i] != c) return false;
        }
        return true;
    }

    bool is_mono() const noexcept {
        if (colors.empty()) return false;
        int c = colors[0];
        for (std::size_t i = 1; i < colors.size(); ++i) {
            if (colors[i] != c) return false;
        }
        return true;
    }

    int top_run_length() const noexcept {
        if (colors.empty()) return 0;
        int top = colors.back();
        int run = 1;
        for (std::size_t i = colors.size() - 1; i > 0; --i) {
            if (colors[i - 1] != top) break;
            ++run;
        }
        return run;
    }

    int color_transitions() const noexcept {
        int t = 0;
        for (std::size_t i = 1; i < colors.size(); ++i) {
            if (colors[i] != colors[i - 1]) ++t;
        }
        return t;
    }
};

namespace detail {
inline std::uint64_t splitmix64(std::uint64_t x) noexcept {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

inline void hash_combine_u64(std::uint64_t& seed, std::uint64_t v) noexcept {
    seed = splitmix64(seed ^ (v + 0x9e3779b97f4a7c15ULL));
}
} // namespace detail

// Permutation-invariant canonical representation of a GameState.
// Fast path packs up to 16 flasks (max_cap 0..255, <=4 layers, colors 1..63)
// into stack-allocated uint32_t words with zero heap allocations.
// Boards outside those bounds fall back to an exact length-prefixed int vector.
struct CanonicalKey {
    static constexpr std::size_t kMaxFastFlasks = 16;

    std::array<std::uint32_t, kMaxFastFlasks> fast_words{};
    std::uint8_t fast_count = 0;
    bool is_fast = true;
    std::uint64_t hash = 0;
    std::unique_ptr<std::vector<int>> slow_data;

    CanonicalKey() = default;

    CanonicalKey(const CanonicalKey& other)
        : fast_words(other.fast_words),
          fast_count(other.fast_count),
          is_fast(other.is_fast),
          hash(other.hash),
          slow_data(other.slow_data ? std::make_unique<std::vector<int>>(*other.slow_data) : nullptr) {}

    CanonicalKey& operator=(const CanonicalKey& other) {
        if (this == &other) return *this;
        fast_words = other.fast_words;
        fast_count = other.fast_count;
        is_fast = other.is_fast;
        hash = other.hash;
        slow_data = other.slow_data ? std::make_unique<std::vector<int>>(*other.slow_data) : nullptr;
        return *this;
    }

    CanonicalKey(CanonicalKey&&) noexcept = default;
    CanonicalKey& operator=(CanonicalKey&&) noexcept = default;

    bool operator==(const CanonicalKey& other) const noexcept {
        if (hash != other.hash || is_fast != other.is_fast) return false;
        if (is_fast) {
            if (fast_count != other.fast_count) return false;
            for (std::size_t i = 0; i < fast_count; ++i) {
                if (fast_words[i] != other.fast_words[i]) return false;
            }
            return true;
        }
        if (!slow_data || !other.slow_data) return slow_data == other.slow_data;
        return *slow_data == *other.slow_data;
    }
};

struct GameState {
    std::vector<Flask> board;

    CanonicalKey canonical_key() const {
        CanonicalKey key;
        if (can_use_fast_key()) {
            key.is_fast = true;
            key.fast_count = static_cast<std::uint8_t>(board.size());
            for (std::size_t i = 0; i < board.size(); ++i) {
                const Flask& f = board[i];
                std::uint32_t word = static_cast<std::uint32_t>(f.max_cap) << 24;
                for (std::size_t j = 0; j < f.colors.size(); ++j) {
                    word |= static_cast<std::uint32_t>(f.colors[j]) << (j * 6);
                }
                key.fast_words[i] = word;
            }
            // Insertion sort is faster than std::sort for <= 16 words.
            for (std::size_t i = 1; i < key.fast_count; ++i) {
                std::uint32_t cur = key.fast_words[i];
                std::size_t j = i;
                while (j > 0 && key.fast_words[j - 1] > cur) {
                    key.fast_words[j] = key.fast_words[j - 1];
                    --j;
                }
                key.fast_words[j] = cur;
            }
            std::uint64_t h = 0x517cc1b727220a95ULL ^ key.fast_count;
            for (std::size_t i = 0; i < key.fast_count; ++i) {
                detail::hash_combine_u64(h, key.fast_words[i]);
            }
            key.hash = h;
            return key;
        }

        // Exact fallback: sort per-flask tuples (max_cap, len, c0, ...) and
        // flatten into a single vector without delimiter bytes that could collide.
        key.is_fast = false;
        std::vector<std::vector<int>> flasks;
        flasks.reserve(board.size());
        std::size_t total_ints = 0;
        for (const Flask& f : board) {
            std::vector<int> tuple;
            tuple.reserve(f.colors.size() + 2);
            tuple.push_back(f.max_cap);
            tuple.push_back(static_cast<int>(f.colors.size()));
            tuple.insert(tuple.end(), f.colors.begin(), f.colors.end());
            total_ints += tuple.size();
            flasks.push_back(std::move(tuple));
        }
        std::sort(flasks.begin(), flasks.end());

        auto flat = std::make_unique<std::vector<int>>();
        flat->reserve(total_ints);
        std::uint64_t h = 0x9e3779b97f4a7c15ULL ^ board.size();
        for (const auto& tuple : flasks) {
            for (int v : tuple) {
                flat->push_back(v);
                detail::hash_combine_u64(h, static_cast<std::uint64_t>(static_cast<std::uint32_t>(v)));
            }
        }
        key.hash = h;
        key.slow_data = std::move(flat);
        return key;
    }

    bool operator==(const GameState& other) const {
        if (board.size() != other.board.size()) return false;
        return canonical_key() == other.canonical_key();
    }

private:
    bool can_use_fast_key() const noexcept {
        if (board.size() > CanonicalKey::kMaxFastFlasks) return false;
        for (const Flask& f : board) {
            if (f.max_cap < 0 || f.max_cap > 255) return false;
            if (f.colors.size() > 4) return false;
            for (int c : f.colors) {
                if (c < 1 || c > 63) return false;
            }
        }
        return true;
    }
};

namespace std {
template <>
struct hash<CanonicalKey> {
    std::size_t operator()(const CanonicalKey& k) const noexcept {
        return static_cast<std::size_t>(k.hash);
    }
};

template <>
struct hash<GameState> {
    std::size_t operator()(const GameState& s) const {
        return static_cast<std::size_t>(s.canonical_key().hash);
    }
};
} // namespace std
