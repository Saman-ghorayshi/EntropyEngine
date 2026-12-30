#include <cassert>
#include <iostream>
#include <unordered_set>
#include "../include/ai/BitboardSolver.hpp"
#include "../include/core/BoardCodec.hpp"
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

static int bfs_optimal_length(const GameState& start, int max_states = 50000) {
    if (PhysicsEngine::is_won(start)) return 0;
    std::queue<std::pair<GameState, int>> q;
    std::unordered_set<CanonicalKey> seen;
    seen.insert(start.canonical_key());
    q.push({start, 0});
    int popped = 0;
    while (!q.empty() && popped < max_states) {
        auto [cur, dist] = q.front();
        q.pop();
        ++popped;
        const int n = static_cast<int>(cur.board.size());
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < n; ++j) {
                if (!PhysicsEngine::can_pour(cur, i, j)) continue;
                GameState next = PhysicsEngine::do_pour(cur, i, j);
                if (PhysicsEngine::is_won(next)) return dist + 1;
                CanonicalKey k = next.canonical_key();
                if (seen.insert(k).second) {
                    q.push({std::move(next), dist + 1});
                }
            }
        }
    }
    return -1;
}

static void test_solver_matches_bfs_optimal() {
    int suboptimal = 0;
    for (std::uint32_t seed = 1; seed <= 30; ++seed) {
        GameState s = LevelGen::make_level(3, 2, 25, seed);
        int opt = bfs_optimal_length(s);
        CHECK(opt >= 0);

        SolverOptions opt_opts;
        opt_opts.mode = SolverMode::Optimal;
        auto m = Solver::solve_astar(s, opt_opts);
        CHECK(m.success);
        CHECK(m.status == SolveStatus::Solved);
        if (static_cast<int>(m.path.size()) != opt) {
            std::cout << "seed " << seed << ": solver=" << m.path.size() << " bfs=" << opt << "\n";
            ++suboptimal;
        }
        GameState replay = s;
        for (const auto& mv : m.path) CHECK(PhysicsEngine::apply_pour(replay, mv.from, mv.to));
        CHECK(PhysicsEngine::is_won(replay));

        SolverOptions w_opts;
        w_opts.mode = SolverMode::Weighted;
        w_opts.weight = 2.0;
        auto mw = Solver::solve_astar(s, w_opts);
        CHECK(mw.success);
        CHECK(static_cast<int>(mw.path.size()) >= opt);
        GameState w_replay = s;
        for (const auto& mv : mw.path) CHECK(PhysicsEngine::apply_pour(w_replay, mv.from, mv.to));
        CHECK(PhysicsEngine::is_won(w_replay));
    }
    CHECK(suboptimal == 0);
}

static void test_heuristic_admissible_and_consistent() {
    // Extra bottom block rule: two half flasks of color 1 need 1 pour.
    CHECK(Solver::admissible_heuristic(make_board({{1,1}, {1,1}, {}})) == 1);
    // Two complete flasks of color 1 (8 units total, max_cap 4) are already solved.
    CHECK(Solver::admissible_heuristic(make_board({{1,1,1,1}, {1,1,1,1}, {}})) == 0);
    // Already won board has h == 0.
    CHECK(Solver::admissible_heuristic(make_board({{1,1,1,1}, {2,2,2,2}, {}})) == 0);

    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        GameState s = LevelGen::make_level(3, 2, 25, seed);
        int hs = Solver::admissible_heuristic(s);
        int opt = bfs_optimal_length(s);
        CHECK(hs <= opt);

        const int n = static_cast<int>(s.board.size());
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < n; ++j) {
                if (!PhysicsEngine::can_pour(s, i, j)) continue;
                GameState next = PhysicsEngine::do_pour(s, i, j);
                int hnext = Solver::admissible_heuristic(next);
                CHECK(hs <= 1 + hnext);
            }
        }
    }
}

static void test_solver_unsolvable_and_budgets() {
    // Empty board.
    auto empty_m = Solver::solve_astar(GameState{});
    CHECK(!empty_m.success);
    CHECK(empty_m.status == SolveStatus::Unsolvable);

    // Deadlocked board with no legal pours.
    GameState stuck = make_board({{1,2,1}, {2,1,2}});
    auto stuck_m = Solver::solve_astar(stuck);
    CHECK(!stuck_m.success);
    CHECK(stuck_m.status == SolveStatus::Unsolvable);

    // Hard node limit stops search cleanly.
    GameState s = LevelGen::make_level(5, 2, 60, 7u);
    SolverOptions tiny;
    tiny.max_nodes = 1;
    auto limit_m = Solver::solve_astar(s, tiny);
    CHECK(!limit_m.success);
    CHECK(limit_m.status == SolveStatus::LimitReached);
    CHECK(limit_m.nodes_explored == 1);
}

static void test_solver_canonical_reduces_nodes() {
    SolverOptions canon;
    canon.canonicalize = true;
    canon.prune_symmetry = true;
    SolverOptions raw;
    raw.canonicalize = false;
    raw.prune_symmetry = false;
    raw.max_nodes = 100000;

    GameState s = LevelGen::make_level(6, 2, 120, 1u);
    auto mc = Solver::solve_astar(s, canon);
    auto mr = Solver::solve_astar(s, raw);
    CHECK(mc.success);
    CHECK(mr.success);
    CHECK(mc.path.size() == mr.path.size());
    CHECK(mc.nodes_explored < mr.nodes_explored);
    CHECK(mc.nodes_generated < mr.nodes_generated);
}

static void test_board_codec_and_idastar() {
    // Round-trip encode/decode including colors >= 10 (A..Z) and trailing empties.
    GameState orig = make_board({{1, 2, 10, 11}, {11, 10, 2, 1}, {}, {}});
    std::string encoded;
    CHECK(BoardCodec::encode(orig, encoded));
    CHECK(encoded == "12AB-BA21--");

    GameState decoded;
    std::string err;
    CHECK(BoardCodec::decode(encoded, decoded, err));
    CHECK(decoded == orig);

    // Lowercase letters accepted cleanly.
    CHECK(BoardCodec::decode("12ab-ba21--", decoded, err));
    CHECK(decoded == orig);

    // Invalid board strings fail loudly with a message.
    CHECK(!BoardCodec::decode("", decoded, err) && !err.empty());
    CHECK(!BoardCodec::decode("1234", decoded, err) && !err.empty());
    CHECK(!BoardCodec::decode("12?4--", decoded, err) && !err.empty());
    CHECK(!BoardCodec::decode("1204--", decoded, err) && !err.empty());

    // IDA* matches exact BFS optimal length across 30 seeded 3-color boards.
    for (std::uint32_t seed = 1; seed <= 30; ++seed) {
        GameState s = LevelGen::make_level(3, 2, 25, seed);
        int opt = bfs_optimal_length(s);
        SolverOptions opts;
        opts.mode = SolverMode::IDAStar;
        auto m = Solver::solve_astar(s, opts);
        CHECK(m.success);
        CHECK(m.status == SolveStatus::Solved);
        CHECK(static_cast<int>(m.path.size()) == opt);
        GameState replay = s;
        for (const auto& mv : m.path) CHECK(PhysicsEngine::apply_pour(replay, mv.from, mv.to));
        CHECK(PhysicsEngine::is_won(replay));
    }

    // IDA* detects unsolvable boards and respects node budget.
    auto stuck = Solver::solve_idastar(make_board({{1, 2, 1}, {2, 1, 2}}));
    CHECK(!stuck.success && stuck.status == SolveStatus::Unsolvable);

    SolverOptions tiny;
    tiny.mode = SolverMode::IDAStar;
    tiny.max_nodes = 1;
    auto lim = Solver::solve_idastar(LevelGen::make_level(5, 2, 60, 7u), tiny);
    CHECK(!lim.success && lim.status == SolveStatus::LimitReached);
}

static void test_bitboard_solver_parity() {
    CHECK(BitboardSolver::can_pack(make_board({{1, 2, 15, 1}, {}, {}})));
    GameState cap5 = make_board({{1, 1}, {}});
    cap5.board[0].max_cap = 5;
    CHECK(!BitboardSolver::can_pack(cap5));
    CHECK(!BitboardSolver::can_pack(make_board({{16}, {}})));

    // Exact optimal parity against Solver::solve_astar across 30 seeded 3- and 6-color boards.
    for (std::uint32_t seed = 1; seed <= 30; ++seed) {
        GameState s = LevelGen::make_level(3, 2, 25, seed);
        auto ma = Solver::solve_astar(s);
        auto mb = BitboardSolver::solve(s);
        CHECK(ma.success && mb.success);
        CHECK(ma.path.size() == mb.path.size());
        CHECK(ma.heuristic_start == mb.heuristic_start);
        GameState replay = s;
        for (const auto& mv : mb.path) CHECK(PhysicsEngine::apply_pour(replay, mv.from, mv.to));
        CHECK(PhysicsEngine::is_won(replay));
    }

    for (std::uint32_t seed = 1; seed <= 10; ++seed) {
        GameState s = LevelGen::make_level(6, 2, 120, seed);
        auto ma = Solver::solve_astar(s);
        auto mb = BitboardSolver::solve(s);
        CHECK(ma.success && mb.success);
        CHECK(ma.path.size() == mb.path.size());
        GameState replay = s;
        for (const auto& mv : mb.path) CHECK(PhysicsEngine::apply_pour(replay, mv.from, mv.to));
        CHECK(PhysicsEngine::is_won(replay));
    }

    // Deadlocked / unsolvable + budget limit + weighted mode.
    auto stuck = BitboardSolver::solve(make_board({{1, 2, 1}, {2, 1, 2}}));
    CHECK(!stuck.success && stuck.status == SolveStatus::Unsolvable);

    SolverOptions tiny;
    tiny.max_nodes = 1;
    auto lim = BitboardSolver::solve(LevelGen::make_level(6, 2, 80, 3u), tiny);
    CHECK(!lim.success && lim.status == SolveStatus::LimitReached);

    SolverOptions wopts;
    wopts.mode = SolverMode::Weighted;
    wopts.weight = 2.0;
    GameState w_start = LevelGen::make_level(8, 2, 160, 5u);
    auto mw = BitboardSolver::solve(w_start, wopts);
    CHECK(mw.success);
    GameState w_replay = w_start;
    for (const auto& mv : mw.path) CHECK(PhysicsEngine::apply_pour(w_replay, mv.from, mv.to));
    CHECK(PhysicsEngine::is_won(w_replay));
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
    test_solver_matches_bfs_optimal();
    test_heuristic_admissible_and_consistent();
    test_solver_unsolvable_and_budgets();
    test_solver_canonical_reduces_nodes();
    test_board_codec_and_idastar();
    test_bitboard_solver_parity();

    if(failed) {
        std::cout << failed << " test(s) failed\n";
        return 1;
    }
    std::cout << "all tests passed\n";
    return 0;
}
