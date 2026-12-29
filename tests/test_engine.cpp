#include <cassert>
#include <iostream>
#include "../include/core/GameState.hpp"
#include "../include/core/PhysicsEngine.hpp"
#include "../include/core/LevelGen.hpp"
#include "../include/ai/Solver.hpp"

static int failed = 0;
#define CHECK(cond) do { \
    if(!(cond)) { std::cout << "FAIL line " << __LINE__ << ": " #cond << std::endl; failed++; } \
} while(0)

static GameState make_board(const std::vector<std::vector<int>>& flasks) {
    GameState s;
    for(const auto& c : flasks) {
        Flask f;
        f.colors = c;
        s.board.push_back(f);
    }
    return s;
}

static bool is_won(const GameState& s) {
    for(const auto& f : s.board) if(!f.is_done()) return false;
    return true;
}

static void test_flask_done() {
    CHECK(Flask{}.is_done());
    CHECK((Flask{{1,1,1,1}}).is_done());
    CHECK(!(Flask{{1,1,1}}).is_done());
    CHECK(!(Flask{{1,2,1,1}}).is_done());
    CHECK((Flask{{2,2,2,2}}).is_done());
}

static void test_can_pour_basic() {
    GameState s = make_board({{1,1,1,1},{2,2,2,2},{}});
    CHECK(!PhysicsEngine::can_pour(s, 0, 0));
    CHECK(!PhysicsEngine::can_pour(s, 2, 0));
    CHECK(!PhysicsEngine::can_pour(s, 0, 1));
    CHECK(PhysicsEngine::can_pour(s, 0, 2));
    CHECK(!PhysicsEngine::can_pour(s, 1, 0));
    CHECK(PhysicsEngine::can_pour(s, 1, 2));
}

static void test_can_pour_match_only() {
    // colors vec: back() is the top. {2,1} = bottom 2, top 1.
    GameState s = make_board({{2,1},{1}});
    CHECK(PhysicsEngine::can_pour(s, 0, 1));
    GameState s2 = make_board({{1,2},{1}});
    CHECK(!PhysicsEngine::can_pour(s2, 0, 1));
}

static void test_pour_moves_block() {
    GameState s = make_board({{1,1,1,1},{2,2,2,2},{}});
    GameState n = PhysicsEngine::do_pour(s, 0, 2);
    CHECK(n.board[0].colors.empty());
    std::vector<int> expected = {1,1,1,1};
    CHECK(n.board[2].colors == expected);
    CHECK(n.board[1].colors == s.board[1].colors);
}

static void test_pour_stops_at_cap() {
    // from has 5 ones, to has cap 4 with 1 already in it. pour stops
    // when to fills (4 ones in), leaving 2 ones behind in from.
    GameState s = make_board({{1,1,1,1,1},{1}});
    s.board[0].max_cap = 5;
    GameState n = PhysicsEngine::do_pour(s, 0, 1);
    CHECK((int)n.board[0].colors.size() == 2);
    CHECK((int)n.board[1].colors.size() == 4);
}

static void test_pour_bounds_checks() {
    GameState s = make_board({{1,1},{}});
    CHECK(!PhysicsEngine::can_pour(s, -1, 0));
    CHECK(!PhysicsEngine::can_pour(s, 0, -1));
    CHECK(!PhysicsEngine::can_pour(s, 0, 2));
    CHECK(!PhysicsEngine::can_pour(s, 5, 0));
    GameState unchanged = PhysicsEngine::do_pour(s, -1, 99);
    CHECK(unchanged == s);

    GameState zero_cap = make_board({{1,1},{}});
    zero_cap.board[1].max_cap = 0;
    CHECK(!PhysicsEngine::can_pour(zero_cap, 0, 1));

    GameState mut = s;
    CHECK(!PhysicsEngine::apply_pour(mut, 0, 5));
    CHECK(mut == s);
    CHECK(PhysicsEngine::apply_pour(mut, 0, 1));
    CHECK(mut.board[0].colors.empty());
    CHECK(mut.board[1].colors == (std::vector<int>{1, 1}));

    CHECK(!PhysicsEngine::is_won(GameState{}));
    CHECK(PhysicsEngine::is_won(make_board({{1,1,1,1},{}})));
    CHECK(!PhysicsEngine::is_won(s));
}

static void test_canonical_eq() {
    GameState a = make_board({{1,1},{2,2},{}});
    GameState b = make_board({{},{1,1},{2,2}});
    GameState c = make_board({{2,2},{1,1},{}});
    CHECK(a == b);
    CHECK(a == c);
    CHECK(b == c);
    std::hash<GameState> h;
    CHECK(h(a) == h(b));
    CHECK(h(a) == h(c));
}

static void test_canonical_neq() {
    GameState a = make_board({{1,2},{},{}});
    GameState b = make_board({{2,1},{},{}});
    CHECK(!(a == b));
}

static void test_flask_done_rejects_zero_and_bad_cap() {
    CHECK(!(Flask{{0,0,0,0}, 4}).is_done());
    CHECK(!(Flask{{}, 0}).is_done());
    CHECK(!(Flask{{}, -2}).is_done());
}

static void test_canonical_respects_max_cap() {
    GameState a = make_board({{1,1},{}});
    GameState b = make_board({{1,1},{}});
    b.board[0].max_cap = 5;
    CHECK(!(a == b));
}

static void test_canonical_no_char_truncation_or_sep_collision() {
    GameState a = make_board({{1},{}});
    GameState b = make_board({{257},{}});
    CHECK(!(a == b));

    GameState c = make_board({{0},{}});
    GameState d = make_board({{256},{}});
    CHECK(!(c == d));

    GameState e = make_board({{1, 255},{}});
    GameState f = make_board({{255, 1},{}});
    CHECK(!(e == f));

    // Also ensure distinct large boards don't falsely equate across max_cap > 4
    GameState g = make_board({{1,2,3,4,5},{}});
    g.board[0].max_cap = 5;
    g.board[1].max_cap = 5;
    GameState h = make_board({{1,2,3,4,261},{}});
    h.board[0].max_cap = 5;
    h.board[1].max_cap = 5;
    CHECK(!(g == h));
}

static void test_canonical_many_flasks() {
    std::vector<std::vector<int>> f1, f2;
    for (int i = 1; i <= 18; i++) f1.push_back({i, i, i, i});
    f2 = f1;
    std::swap(f2[0], f2[17]);
    f2[5] = {5, 6, 5, 6};
    f1[5] = {5, 6, 5, 6};
    GameState a = make_board(f1);
    GameState b = make_board(f2);
    CHECK(a == b);
    CHECK(std::hash<GameState>{}(a) == std::hash<GameState>{}(b));
    f2[5] = {6, 5, 6, 5};
    GameState c = make_board(f2);
    CHECK(!(a == c));
}

static void test_solver_wins_solvable() {
    // a minimal scrambled level: swap top of two solved flasks
    GameState s = make_board({{1,1,1,2},{2,2,2,1},{},{}});
    auto m = Solver::solve_astar(s);
    CHECK(m.success);
    CHECK(!m.path.empty());
    // replay path, must reach a won state
    GameState cur = s;
    for(const auto& mv : m.path)
        cur = PhysicsEngine::do_pour(cur, mv.from, mv.to);
    CHECK(is_won(cur));
}

static void test_solver_already_won() {
    GameState s = make_board({{1,1,1,1},{2,2,2,2},{3,3,3,3},{}});
    auto m = Solver::solve_astar(s);
    CHECK(m.success);
    CHECK(m.path.empty());
    CHECK(m.nodes_explored <= 1);
}

static void test_levelgen_solvable() {
    // Explicit seed must be strictly deterministic, and different seeds must differ.
    GameState a1 = LevelGen::make_level(5, 2, 50, 42u);
    GameState a2 = LevelGen::make_level(5, 2, 50, 42u);
    GameState b1 = LevelGen::make_level(5, 2, 50, 43u);
    CHECK(a1 == a2);
    CHECK(!(a1 == b1));

    // Unseeded overload must not collapse to identical boards within the same second.
    int distinct = 1;
    GameState first = LevelGen::make_level(4, 2, 40);
    for (int i = 1; i < 5; i++) {
        GameState s = LevelGen::make_level(4, 2, 40);
        if (!(s == first)) distinct++;
    }
    CHECK(distinct >= 2);

    // Invalid dimensions must not crash / divide by zero.
    CHECK(LevelGen::make_level(0, 0, 10, 1u).board.empty());
    CHECK(LevelGen::make_level(3, -1, 10, 1u).board.empty());
    CHECK(LevelGen::make_level(3, 2, 10, 1u, 0).board.empty());

    // Exact inverse witness must solve every generated board, including 1 empty flask.
    for (std::uint32_t seed = 1; seed <= 10; ++seed) {
        for (int empties : {1, 2}) {
            std::vector<std::pair<int, int>> witness;
            GameState s = LevelGen::make_level(4, empties, 60, seed, 4, &witness);
            CHECK(!PhysicsEngine::is_won(s));
            CHECK(!witness.empty());
            int transitions = 0;
            for (const auto& f : s.board) transitions += f.color_transitions();
            CHECK(transitions >= 2);

            GameState replay = s;
            for (const auto& mv : witness) {
                CHECK(PhysicsEngine::apply_pour(replay, mv.first, mv.second));
            }
            CHECK(PhysicsEngine::is_won(replay));
        }
    }

    // Solver also solves seeded 4-color 2-empty boards.
    for (std::uint32_t seed = 100; seed < 105; ++seed) {
        GameState s = LevelGen::make_level(4, 2, 30, seed);
        auto m = Solver::solve_astar(s);
        CHECK(m.success);
    }
}

static void test_solver_fast_won_small() {
    // 3 colors, 4 units each, 2 empties: a real solvable layout.
    GameState s = make_board({{1,2,3,1},{3,1,2,3},{2,3,1,2},{},{}});
    auto m = Solver::solve_astar(s);
    CHECK(m.success);
    CHECK(m.compute_time_ms < 1000.0);
}

int main() {
    test_flask_done();
    test_can_pour_basic();
    test_can_pour_match_only();
    test_pour_moves_block();
    test_pour_stops_at_cap();
    test_pour_bounds_checks();
    test_canonical_eq();
    test_canonical_neq();
    test_flask_done_rejects_zero_and_bad_cap();
    test_canonical_respects_max_cap();
    test_canonical_no_char_truncation_or_sep_collision();
    test_canonical_many_flasks();
    test_solver_wins_solvable();
    test_solver_already_won();
    test_levelgen_solvable();
    test_solver_fast_won_small();

    if(failed) {
        std::cout << failed << " test(s) failed\n";
        return 1;
    }
    std::cout << "all tests passed\n";
    return 0;
}
