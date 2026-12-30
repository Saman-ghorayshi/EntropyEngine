#include "ai/BitboardSolver.hpp"
#include "ai/Solver.hpp"
#include "core/BoardCodec.hpp"
#include "core/GameState.hpp"
#include "core/LevelGen.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

struct BenchConfig {
    int seeds = 20;
    int empties = 2;
    int max_nodes = 100000;
    double max_time_ms = 5000.0;
    bool random_shuffle = false;
    bool compare_bfs = false;
    bool compare_idastar = false;
    bool compare_bitboard = false;
    bool json_output = false;
    std::string solve_board;
    SolverMode solve_mode = SolverMode::Optimal;
    std::vector<int> color_counts = {4, 6, 8, 10};
};

GameState make_random_shuffle(int colors, int empties, std::uint32_t seed) {
    std::vector<int> pool;
    pool.reserve(static_cast<std::size_t>(colors * 4));
    for (int c = 1; c <= colors; ++c) {
        for (int k = 0; k < 4; ++k) pool.push_back(c);
    }
    std::mt19937 rng(seed);
    std::shuffle(pool.begin(), pool.end(), rng);

    GameState s;
    for (int i = 0; i < colors; ++i) {
        Flask f;
        f.max_cap = 4;
        f.colors.assign(pool.begin() + i * 4, pool.begin() + (i + 1) * 4);
        s.board.push_back(std::move(f));
    }
    for (int i = 0; i < empties; ++i) {
        Flask f;
        f.max_cap = 4;
        s.board.push_back(std::move(f));
    }
    return s;
}

struct ModeStats {
    int solved = 0;
    int limits = 0;
    int unsolvable = 0;
    double total_explored = 0.0;
    double total_generated = 0.0;
    double total_len = 0.0;
    double total_ms = 0.0;

    void record(const AIMetrics& m) {
        if (m.status == SolveStatus::Solved) {
            ++solved;
            total_explored += m.nodes_explored;
            total_generated += m.nodes_generated;
            total_len += static_cast<double>(m.path.size());
            total_ms += m.compute_time_ms;
        } else if (m.status == SolveStatus::LimitReached) {
            ++limits;
        } else {
            ++unsolvable;
        }
    }

    double avg_explored() const { return solved ? total_explored / solved : 0.0; }
    double avg_generated() const { return solved ? total_generated / solved : 0.0; }
    double avg_len() const { return solved ? total_len / solved : 0.0; }
    double avg_ms() const { return solved ? total_ms / solved : 0.0; }
    double gen_nps() const { return total_ms > 0.0 ? (total_generated * 1000.0) / total_ms : 0.0; }
};

void print_row(int colors, const char* mode, int total, const ModeStats& st) {
    std::printf("| %2d | %-18s | %2d/%-2d | %8.1f | %9.1f | %5.1f | %7.3f ms | %7.2fM/s |\n",
                colors, mode, st.solved, total,
                st.avg_explored(), st.avg_generated(),
                st.avg_len(), st.avg_ms(),
                st.gen_nps() / 1e6);
}

void print_usage(const char* prog) {
    std::cout << "Usage: " << prog
              << " [--solve BOARD] [--mode optimal|weighted|idastar] [--json]\n"
              << "       " << prog
              << " [--seeds N] [--empties E] [--max-nodes M] [--random]"
              << " [--compare-bfs] [--compare-idastar] [--compare-bitboard] [--colors c1,c2,...]\n";
}

std::vector<int> parse_color_list(const std::string& s) {
    std::vector<int> out;
    std::size_t pos = 0;
    while (pos < s.size()) {
        std::size_t comma = s.find(',', pos);
        std::string tok = (comma == std::string::npos) ? s.substr(pos) : s.substr(pos, comma - pos);
        int val = std::atoi(tok.c_str());
        if (val >= 2 && val <= 16) out.push_back(val);
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}

const char* mode_name(SolverMode m) {
    switch (m) {
        case SolverMode::Optimal: return "Optimal A*";
        case SolverMode::Weighted: return "Weighted A* (w=2.0)";
        case SolverMode::IDAStar: return "IDA* (Optimal)";
    }
    return "Optimal A*";
}

int run_single_solve(const BenchConfig& cfg) {
    GameState board;
    std::string err;
    if (!BoardCodec::decode(cfg.solve_board, board, err)) {
        std::cerr << "Invalid board: " << err << "\n";
        return 2;
    }

    SolverOptions opts;
    opts.mode = cfg.solve_mode;
    opts.weight = 2.0;
    opts.max_nodes = cfg.max_nodes;
    opts.max_time_ms = cfg.max_time_ms;
    opts.canonicalize = true;
    opts.prune_symmetry = true;
    opts.use_heuristic = true;

    const AIMetrics m = BitboardSolver::solve(board, opts);
    if (cfg.json_output) {
        const char* status_s = (m.status == SolveStatus::Solved)
                                   ? "solved"
                                   : (m.status == SolveStatus::LimitReached ? "limit_reached" : "unsolvable");
        std::printf("{\"status\":\"%s\",\"mode\":\"%s\",\"moves\":%zu,\"nodes_explored\":%d,"
                    "\"nodes_generated\":%d,\"time_ms\":%.4f,\"path\":[",
                    status_s, mode_name(cfg.solve_mode), m.path.size(),
                    m.nodes_explored, m.nodes_generated, m.compute_time_ms);
        for (std::size_t i = 0; i < m.path.size(); ++i) {
            if (i > 0) std::printf(",");
            std::printf("{\"from\":%d,\"to\":%d}", m.path[i].from + 1, m.path[i].to + 1);
        }
        std::printf("]}\n");
        return m.success ? 0 : 1;
    }
    if (m.status == SolveStatus::Unsolvable) {
        std::cout << "UNSOLVABLE (" << m.nodes_explored << " explored, "
                  << m.compute_time_ms << " ms)\n";
        return 1;
    }
    if (m.status == SolveStatus::LimitReached) {
        std::cout << "LIMIT_REACHED (" << m.nodes_explored << " explored, "
                  << m.compute_time_ms << " ms)\n";
        return 1;
    }

    std::printf("SOLVED with %s in %zu moves (%d explored, %d generated, %.3f ms)\n",
                mode_name(cfg.solve_mode), m.path.size(),
                m.nodes_explored, m.nodes_generated, m.compute_time_ms);
    for (std::size_t i = 0; i < m.path.size(); ++i) {
        std::printf("%2zu. flask %d -> flask %d\n",
                    i + 1, m.path[i].from + 1, m.path[i].to + 1);
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    BenchConfig cfg;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--seeds" && i + 1 < argc) {
            cfg.seeds = std::max(1, std::atoi(argv[++i]));
        } else if (arg == "--empties" && i + 1 < argc) {
            cfg.empties = std::max(1, std::atoi(argv[++i]));
        } else if (arg == "--max-nodes" && i + 1 < argc) {
            cfg.max_nodes = std::max(1, std::atoi(argv[++i]));
        } else if (arg == "--random") {
            cfg.random_shuffle = true;
        } else if (arg == "--compare-bfs") {
            cfg.compare_bfs = true;
        } else if (arg == "--compare-idastar") {
            cfg.compare_idastar = true;
        } else if (arg == "--compare-bitboard") {
            cfg.compare_bitboard = true;
        } else if (arg == "--json") {
            cfg.json_output = true;
        } else if (arg == "--solve" && i + 1 < argc) {
            cfg.solve_board = argv[++i];
        } else if (arg == "--mode" && i + 1 < argc) {
            std::string m = argv[++i];
            if (m == "optimal") cfg.solve_mode = SolverMode::Optimal;
            else if (m == "weighted") cfg.solve_mode = SolverMode::Weighted;
            else if (m == "idastar") cfg.solve_mode = SolverMode::IDAStar;
            else {
                std::cerr << "Unknown mode: " << m << "\n";
                return 2;
            }
        } else if (arg == "--colors" && i + 1 < argc) {
            auto parsed = parse_color_list(argv[++i]);
            if (!parsed.empty()) cfg.color_counts = std::move(parsed);
        } else if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        } else {
            std::cerr << "Unknown argument: " << arg << "\n";
            print_usage(argv[0]);
            return 2;
        }
    }

    if (!cfg.solve_board.empty()) {
        return run_single_solve(cfg);
    }

    std::cout << "EntropyEngine benchmark ("
              << (cfg.random_shuffle ? "uniform random shuffles" : "reverse-pour levels")
              << ", " << cfg.seeds << " seeds, "
              << cfg.empties << " empty flasks, max_nodes=" << cfg.max_nodes << ")\n\n";
    std::cout << "| Colors | Variant | Solved | Avg Exp | Avg Gen | Len | Avg Time | Gen NPS |\n";
    std::cout << "| ---: | :--- | :---: | ---: | ---: | ---: | ---: | ---: |\n";

    for (int colors : cfg.color_counts) {
        ModeStats raw_bfs;
        ModeStats canon_bfs;
        ModeStats raw_opt;
        ModeStats canon_opt;
        ModeStats bitboard_opt;
        ModeStats canon_weighted;
        ModeStats bitboard_wt;
        ModeStats canon_idastar;

        const SolverOptions o_raw_bfs{SolverMode::Optimal, 1.0, cfg.max_nodes, cfg.max_time_ms, false, false, false};
        const SolverOptions o_canon_bfs{SolverMode::Optimal, 1.0, cfg.max_nodes, cfg.max_time_ms, true, true, false};
        const SolverOptions o_raw{SolverMode::Optimal, 1.0, cfg.max_nodes, cfg.max_time_ms, false, false, true};
        const SolverOptions o_opt{SolverMode::Optimal, 1.0, cfg.max_nodes, cfg.max_time_ms, true, true, true};
        const SolverOptions o_wt{SolverMode::Weighted, 2.0, cfg.max_nodes, cfg.max_time_ms, true, true, true};
        const SolverOptions o_ida{SolverMode::IDAStar, 1.0, cfg.max_nodes, cfg.max_time_ms, true, true, true};

        const int mix_steps = colors * 20;
        for (int seed = 1; seed <= cfg.seeds; ++seed) {
            GameState board = cfg.random_shuffle
                                  ? make_random_shuffle(colors, cfg.empties, static_cast<std::uint32_t>(seed))
                                  : LevelGen::make_level(colors, cfg.empties, mix_steps, static_cast<std::uint32_t>(seed));
            if (cfg.compare_bfs) {
                raw_bfs.record(Solver::solve_astar(board, o_raw_bfs));
                canon_bfs.record(Solver::solve_astar(board, o_canon_bfs));
            }
            if (!cfg.compare_bitboard) {
                raw_opt.record(Solver::solve_astar(board, o_raw));
            }
            canon_opt.record(Solver::solve_astar(board, o_opt));
            if (cfg.compare_bitboard) {
                bitboard_opt.record(BitboardSolver::solve(board, o_opt));
                bitboard_wt.record(BitboardSolver::solve(board, o_wt));
            } else {
                canon_weighted.record(Solver::solve_astar(board, o_wt));
            }
            if (cfg.compare_idastar) {
                canon_idastar.record(Solver::solve_astar(board, o_ida));
            }
        }

        if (cfg.compare_bfs) {
            print_row(colors, "Raw BFS (h=0)", cfg.seeds, raw_bfs);
            print_row(colors, "Canon+Sym BFS", cfg.seeds, canon_bfs);
        }
        if (cfg.compare_bitboard) {
            print_row(colors, "Vector A* Optimal", cfg.seeds, canon_opt);
            print_row(colors, "Bitboard A* Opt", cfg.seeds, bitboard_opt);
            print_row(colors, "Bitboard W=2.0", cfg.seeds, bitboard_wt);
        } else {
            print_row(colors, "Raw Optimal", cfg.seeds, raw_opt);
            print_row(colors, "Canon+Sym Optimal", cfg.seeds, canon_opt);
            print_row(colors, "Canon+Sym W=2.0", cfg.seeds, canon_weighted);
        }
        if (cfg.compare_idastar) {
            print_row(colors, "Canon+Sym IDA*", cfg.seeds, canon_idastar);
        }
    }
    return 0;
}
