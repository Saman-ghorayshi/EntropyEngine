#include "ai/BitboardSolver.hpp"
#include "ai/Solver.hpp"
#include "core/BoardCodec.hpp"
#include "core/GameState.hpp"
#include "core/LevelGen.hpp"
#include "core/PhysicsEngine.hpp"
#include "ui/Dashboard.hpp"
#include "ui/Renderer.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

namespace {

constexpr int kWindowWidth = 1280;
constexpr int kWindowHeight = 720;
constexpr int kMinColors = 3;
constexpr int kMaxColors = 10;
constexpr int kDefaultColors = 6;
constexpr int kDefaultEmpties = 2;

Font load_ui_font() {
    static constexpr const char* kCandidates[] = {
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf"
    };
    for (const char* path : kCandidates) {
        if (FileExists(path)) {
            Font f = LoadFontEx(path, 36, nullptr, 0);
            if (f.texture.id != 0) {
                SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
                return f;
            }
        }
    }
    Font fallback = GetFontDefault();
    SetTextureFilter(fallback.texture, TEXTURE_FILTER_POINT);
    return fallback;
}

std::uint32_t random_seed() {
    std::random_device rd;
    return (rd() % 90000u) + 1000u;
}

struct AppState {
    int num_colors = kDefaultColors;
    int empty_flasks = kDefaultEmpties;
    std::uint32_t seed = 42u;
    GameState start_board;
    GameState board;
    std::vector<GameState> history;
    std::vector<GameState> redo_stack;
    bool custom_board = false;
    std::string toast;
    float toast_timer = 0.0f;

    int selected_flask = -1;
    int hovered_flask = -1;
    std::vector<float> lift_anim;
    PourAnimation pour;

    SolverMode mode = SolverMode::Optimal;
    bool has_metrics = false;
    AIMetrics latest_metrics;
    std::vector<Move> cached_path;
    std::size_t cached_idx = 0;

    bool show_hint = false;
    bool auto_play = false;
    bool show_labels = false;
    bool edit_mode = false;
    int editor_color = 1;
    std::string editor_status;
    bool editor_ok = true;

    bool has_eval = false;
    MoveGrade last_grade = MoveGrade::None;
    int eval_delta = 0;
    int eval_remaining = 0;
    int eval_start_opt = 0;
    float eval_bar_anim = 0.0f;

    float auto_cooldown = 0.0f;

    void clear_plan() {
        has_metrics = false;
        latest_metrics = AIMetrics{};
        cached_path.clear();
        cached_idx = 0;
        show_hint = false;
        auto_play = false;
    }

    void clear_eval() {
        has_eval = false;
        last_grade = MoveGrade::None;
        eval_delta = 0;
        eval_remaining = 0;
    }

    void refresh_eval_baseline() {
        if (PhysicsEngine::is_won(board)) {
            eval_start_opt = 0;
            eval_remaining = 0;
            eval_bar_anim = 1.0f;
            return;
        }
        SolverOptions opts;
        opts.mode = SolverMode::Optimal;
        opts.max_nodes = 25000;
        opts.max_time_ms = 60.0;
        auto m = BitboardSolver::solve(board, opts);
        if (m.status == SolveStatus::Solved) {
            eval_start_opt = std::max(1, static_cast<int>(m.path.size()));
            eval_remaining = static_cast<int>(m.path.size());
        } else {
            eval_start_opt = 0;
            eval_remaining = 0;
        }
        eval_bar_anim = 0.0f;
    }

    void validate_editor_board() {
        std::array<int, 16> counts{};
        bool invalid = false;
        int empties = 0;
        int max_color = 0;
        for (const Flask& f : board.board) {
            if (f.colors.empty()) ++empties;
            for (int c : f.colors) {
                if (c >= 1 && c <= 15) {
                    ++counts[static_cast<std::size_t>(c)];
                    if (c > max_color) max_color = c;
                } else {
                    invalid = true;
                }
            }
        }
        num_colors = std::max(1, max_color);
        empty_flasks = empties;

        if (invalid) {
            editor_ok = false;
            editor_status = "Invalid color slot";
            return;
        }
        if (max_color == 0) {
            editor_ok = false;
            editor_status = "Board is empty";
            return;
        }
        for (int c = 1; c <= max_color; ++c) {
            int cnt = counts[static_cast<std::size_t>(c)];
            if (cnt > 0 && cnt != 4) {
                editor_ok = false;
                char msg[64];
                std::snprintf(msg, sizeof(msg), "Color %d has %d/4 units", c, cnt);
                editor_status = msg;
                return;
            }
        }

        SolverOptions opts;
        opts.mode = SolverMode::Optimal;
        opts.max_nodes = 40000;
        opts.max_time_ms = 80.0;
        auto m = BitboardSolver::solve(board, opts);
        if (m.status == SolveStatus::Solved) {
            editor_ok = true;
            char msg[64];
            std::snprintf(msg, sizeof(msg), "Solvable in %zu moves", m.path.size());
            editor_status = msg;
        } else if (m.status == SolveStatus::Unsolvable) {
            editor_ok = false;
            editor_status = "Unsolvable layout";
        } else {
            editor_ok = true;
            editor_status = "Balanced (deep search)";
        }
    }

    void finish_active_pour() {
        if (!pour.active) return;
        board = pour.post_state;
        pour = PourAnimation{};
    }

    void set_toast(std::string msg) {
        toast = std::move(msg);
        toast_timer = 2.0f;
    }

    void load_level(std::uint32_t new_seed, int colors) {
        pour = PourAnimation{};
        custom_board = false;
        seed = new_seed;
        num_colors = std::clamp(colors, kMinColors, kMaxColors);
        start_board = LevelGen::make_level(num_colors, empty_flasks, num_colors * 20, seed);
        board = start_board;
        history.clear();
        redo_stack.clear();
        selected_flask = -1;
        lift_anim.assign(board.board.size(), 0.0f);
        clear_plan();
        clear_eval();
        refresh_eval_baseline();
    }

    bool load_custom_board(const std::string& code, std::string& out_err) {
        GameState decoded;
        if (!BoardCodec::decode(code, decoded, out_err)) {
            return false;
        }
        pour = PourAnimation{};
        custom_board = true;
        start_board = decoded;
        board = decoded;
        history.clear();
        redo_stack.clear();
        int max_color = 0;
        int empties = 0;
        for (const Flask& f : board.board) {
            if (f.colors.empty()) ++empties;
            for (int c : f.colors) {
                if (c > max_color) max_color = c;
            }
        }
        num_colors = std::max(1, max_color);
        empty_flasks = empties;
        selected_flask = -1;
        lift_anim.assign(board.board.size(), 0.0f);
        clear_plan();
        clear_eval();
        refresh_eval_baseline();
        return true;
    }

    void restart() {
        pour = PourAnimation{};
        board = start_board;
        history.clear();
        redo_stack.clear();
        selected_flask = -1;
        clear_plan();
        clear_eval();
        refresh_eval_baseline();
    }

    void undo() {
        finish_active_pour();
        if (history.empty()) return;
        redo_stack.push_back(board);
        board = std::move(history.back());
        history.pop_back();
        selected_flask = -1;
        clear_plan();
        clear_eval();
        if (eval_start_opt > 0) {
            SolverOptions opts{SolverMode::Optimal, 1.0, 25000, 60.0, true, true, true};
            auto m = BitboardSolver::solve(board, opts);
            if (m.status == SolveStatus::Solved) eval_remaining = static_cast<int>(m.path.size());
        }
    }

    void redo() {
        finish_active_pour();
        if (redo_stack.empty()) return;
        history.push_back(board);
        board = std::move(redo_stack.back());
        redo_stack.pop_back();
        selected_flask = -1;
        clear_plan();
        clear_eval();
        if (eval_start_opt > 0) {
            SolverOptions opts{SolverMode::Optimal, 1.0, 25000, 60.0, true, true, true};
            auto m = BitboardSolver::solve(board, opts);
            if (m.status == SolveStatus::Solved) eval_remaining = static_cast<int>(m.path.size());
        }
    }

    bool start_pour(int from, int to, bool from_ai) {
        if (!PhysicsEngine::can_pour(board, from, to)) return false;

        GameState next = board;
        const Flask& src = board.board[static_cast<std::size_t>(from)];
        const Flask& dst = board.board[static_cast<std::size_t>(to)];
        int color = src.colors.back();
        int free_space = dst.max_cap - static_cast<int>(dst.colors.size());
        int moved = std::min(src.top_run_length(), free_space);

        PhysicsEngine::apply_pour(next, from, to);
        history.push_back(board);
        redo_stack.clear();

        pour.active = true;
        pour.from = from;
        pour.to = to;
        pour.color = color;
        pour.count = moved;
        pour.elapsed = 0.0f;
        pour.duration = 0.36f;
        pour.pre_state = board;
        pour.post_state = std::move(next);
        selected_flask = -1;

        if (!from_ai) {
            clear_plan();
            SolverOptions eopts{SolverMode::Optimal, 1.0, 25000, 60.0, true, true, true};
            auto m_pre = BitboardSolver::solve(pour.pre_state, eopts);
            auto m_post = BitboardSolver::solve(pour.post_state, eopts);
            if (m_post.status == SolveStatus::Unsolvable) {
                has_eval = true;
                last_grade = MoveGrade::DeadEnd;
                eval_delta = 0;
            } else if (m_pre.status == SolveStatus::Solved && m_post.status == SolveStatus::Solved) {
                int pre_len = static_cast<int>(m_pre.path.size());
                int post_len = static_cast<int>(m_post.path.size());
                int delta = post_len - (pre_len - 1);
                has_eval = true;
                eval_delta = std::max(0, delta);
                eval_remaining = post_len;
                if (delta <= 0) last_grade = MoveGrade::Optimal;
                else if (delta == 1) last_grade = MoveGrade::Inaccuracy;
                else last_grade = MoveGrade::Mistake;
            } else {
                clear_eval();
            }
        } else {
            if (cached_idx < cached_path.size()) {
                eval_remaining = static_cast<int>(cached_path.size() - cached_idx - 1);
            }
            if (PhysicsEngine::is_won(pour.post_state)) {
                eval_remaining = 0;
            }
            has_eval = false;
            last_grade = MoveGrade::None;
        }
        return true;
    }

    bool ensure_solution() {
        if (PhysicsEngine::is_won(board)) return false;
        if (cached_idx < cached_path.size()) return true;

        SolverOptions opts;
        opts.mode = mode;
        opts.weight = 2.0;
        opts.max_nodes = 250000;
        opts.max_time_ms = 2000.0;
        opts.canonicalize = true;
        opts.prune_symmetry = true;

        latest_metrics = BitboardSolver::solve(board, opts);
        has_metrics = true;
        cached_path = latest_metrics.path;
        cached_idx = 0;
        if (latest_metrics.status == SolveStatus::Solved) {
            eval_remaining = static_cast<int>(cached_path.size());
            if (eval_start_opt == 0) eval_start_opt = std::max(1, eval_remaining);
        }
        return latest_metrics.status == SolveStatus::Solved && !cached_path.empty();
    }

    void step_ai_move() {
        finish_active_pour();
        if (PhysicsEngine::is_won(board)) {
            auto_play = false;
            return;
        }
        if (!ensure_solution()) {
            auto_play = false;
            return;
        }
        Move mv = cached_path[cached_idx];
        if (!start_pour(mv.from, mv.to, true)) {
            // Cached path became invalid; clear so next press recomputes cleanly.
            clear_plan();
            return;
        }
        ++cached_idx;
        show_hint = false;
        auto_cooldown = 0.14f;
    }

    void toggle_hint() {
        finish_active_pour();
        if (PhysicsEngine::is_won(board)) return;
        if (show_hint) {
            show_hint = false;
            return;
        }
        if (ensure_solution()) {
            show_hint = true;
        }
    }

    void toggle_mode() {
        finish_active_pour();
        if (mode == SolverMode::Optimal) mode = SolverMode::Weighted;
        else if (mode == SolverMode::Weighted) mode = SolverMode::IDAStar;
        else mode = SolverMode::Optimal;
        clear_plan();
    }

    void update_animations(float dt) {
        if (toast_timer > 0.0f) {
            toast_timer = std::max(0.0f, toast_timer - dt);
        }
        float target_bar = 0.0f;
        if (PhysicsEngine::is_won(board)) {
            target_bar = 1.0f;
        } else if (last_grade == MoveGrade::DeadEnd) {
            target_bar = 0.02f;
        } else if (eval_start_opt > 0) {
            target_bar = std::clamp(1.0f - static_cast<float>(eval_remaining) / static_cast<float>(eval_start_opt),
                                    0.05f, 0.98f);
        }
        eval_bar_anim += (target_bar - eval_bar_anim) * std::min(1.0f, dt * 8.0f);
        if (lift_anim.size() != board.board.size()) {
            lift_anim.assign(board.board.size(), 0.0f);
        }
        for (std::size_t i = 0; i < lift_anim.size(); ++i) {
            float target = (static_cast<int>(i) == selected_flask) ? 1.0f : 0.0f;
            float speed = 14.0f;
            lift_anim[i] += (target - lift_anim[i]) * std::min(1.0f, dt * speed);
        }

        if (pour.active) {
            pour.elapsed += dt;
            if (pour.elapsed >= pour.duration) {
                finish_active_pour();
            }
        } else if (auto_play) {
            auto_cooldown -= dt;
            if (auto_cooldown <= 0.0f) {
                if (PhysicsEngine::is_won(board)) {
                    auto_play = false;
                } else {
                    step_ai_move();
                }
            }
        }
    }

    DashboardData to_dashboard_data() const {
        DashboardData d;
        d.num_colors = num_colors;
        d.empty_flasks = empty_flasks;
        d.seed = seed;
        d.moves_taken = static_cast<int>(history.size());
        d.has_cached_path = (cached_idx < cached_path.size());
        d.remaining_ai_moves = d.has_cached_path
                                   ? static_cast<int>(cached_path.size() - cached_idx)
                                   : 0;
        d.auto_play = auto_play;
        d.show_labels = show_labels;
        d.edit_mode = edit_mode;
        d.won = PhysicsEngine::is_won(board);
        d.has_metrics = has_metrics;
        d.has_eval = has_eval;
        d.eval_remaining = eval_remaining;
        d.eval_delta = eval_delta;
        d.last_grade = last_grade;
        d.editor_status = editor_status;
        d.editor_ok = editor_ok;
        d.mode = mode;
        d.metrics = latest_metrics;
        return d;
    }

    Move current_hint() const {
        if (cached_idx < cached_path.size()) return cached_path[cached_idx];
        return Move{-1, -1};
    }
};

struct EditorButtons {
    std::array<Rectangle, 12> swatches{};
    Rectangle add_tube{};
    Rectangle rem_tube{};
    Rectangle paste_btn{};
    Rectangle clear_btn{};
    Rectangle done_btn{};
};

EditorButtons compute_editor_buttons(int play_w, int height) {
    EditorButtons b;
    const float tray_y = static_cast<float>(height) - 96.0f;
    const float swatch_sz = 30.0f;
    const float gap = 8.0f;
    const float total_sw_w = 12.0f * swatch_sz + 11.0f * gap;
    const float btn_gap = 8.0f;
    const float btns_w = 64.0f + 64.0f + 66.0f + 64.0f + 66.0f + 4.0f * btn_gap;
    const float start_x = (static_cast<float>(play_w) - (total_sw_w + 26.0f + btns_w)) * 0.5f;

    for (int i = 0; i < 12; ++i) {
        b.swatches[static_cast<std::size_t>(i)] = {
            start_x + static_cast<float>(i) * (swatch_sz + gap), tray_y, swatch_sz, swatch_sz};
    }

    float bx = start_x + total_sw_w + 26.0f;
    b.add_tube = {bx, tray_y, 64.0f, swatch_sz}; bx += 64.0f + btn_gap;
    b.rem_tube = {bx, tray_y, 64.0f, swatch_sz}; bx += 64.0f + btn_gap;
    b.paste_btn = {bx, tray_y, 66.0f, swatch_sz}; bx += 66.0f + btn_gap;
    b.clear_btn = {bx, tray_y, 64.0f, swatch_sz}; bx += 64.0f + btn_gap;
    b.done_btn = {bx, tray_y, 66.0f, swatch_sz};
    return b;
}

void draw_editor_button(const Font& font, Rectangle r, const char* label, Color bg, Color fg) {
    DrawRectangleRounded(r, 0.35f, 8, bg);
    Vector2 ts = MeasureTextEx(font, label, 13.0f, 0.3f);
    DrawTextEx(font, label, {r.x + (r.width - ts.x) * 0.5f, r.y + (r.height - ts.y) * 0.5f},
               13.0f, 0.3f, fg);
}

void render_scene(int width, int height, const Font& font, const AppState& app) {
    ClearBackground({17, 21, 28, 255});

    const int play_w = width - Dashboard::kPanelWidth;
    const BoardLayout layout = Renderer::compute_layout(play_w, height, static_cast<int>(app.board.board.size()));

    const char* headline = app.edit_mode
                               ? "EDIT MODE  |  Left-click add layer, right-click pop, E to play."
                               : "Click a flask to pour, or press SPACE to watch A* solve.";
    DrawTextEx(font, headline, {40.0f, 28.0f}, 16.0f, 0.3f, {158, 172, 192, 255});

    if (!app.edit_mode && (app.eval_start_opt > 0 || PhysicsEngine::is_won(app.board))) {
        const float bar_x = 18.0f;
        const float bar_y = 148.0f;
        const float bar_w = 10.0f;
        const float bar_h = static_cast<float>(height) - 296.0f;
        DrawRectangleRounded({bar_x, bar_y, bar_w, bar_h}, 0.8f, 6, {34, 42, 56, 255});
        const float frac = std::clamp(app.eval_bar_anim, 0.02f, 1.0f);
        const float fill_h = bar_h * frac;
        Color fill_col{82, 186, 134, 255};
        if (app.last_grade == MoveGrade::DeadEnd) fill_col = {235, 87, 87, 255};
        else if (app.last_grade == MoveGrade::Mistake) fill_col = {245, 139, 66, 255};
        else if (app.last_grade == MoveGrade::Inaccuracy) fill_col = {244, 196, 78, 255};
        DrawRectangleRounded({bar_x, bar_y + (bar_h - fill_h), bar_w, fill_h}, 0.8f, 6, fill_col);
    }

    const bool won = !app.edit_mode && PhysicsEngine::is_won(app.board);
    Renderer::draw_board(app.board,
                         layout,
                         font,
                         app.edit_mode ? -1 : app.selected_flask,
                         app.hovered_flask,
                         app.lift_anim,
                         app.pour,
                         app.show_labels || app.edit_mode,
                         !app.edit_mode && app.show_hint,
                         app.current_hint(),
                         won);

    if (app.edit_mode) {
        const EditorButtons btns = compute_editor_buttons(play_w, height);
        const float panel_pad = 14.0f;
        Rectangle tray{btns.swatches[0].x - panel_pad,
                       btns.swatches[0].y - panel_pad,
                       (btns.done_btn.x + btns.done_btn.width) - btns.swatches[0].x + panel_pad * 2.0f,
                       btns.swatches[0].height + panel_pad * 2.0f};
        DrawRectangleRounded(tray, 0.3f, 10, {24, 30, 42, 240});
        DrawRectangleRoundedLinesEx(tray, 0.3f, 10, 1.2f, {48, 60, 80, 255});

        for (int i = 0; i < 12; ++i) {
            Rectangle sw = btns.swatches[static_cast<std::size_t>(i)];
            const int cid = i + 1;
            Color c = Renderer::palette_color(cid);
            DrawRectangleRounded(sw, 0.45f, 8, c);
            if (cid == app.editor_color) {
                DrawRectangleRoundedLinesEx({sw.x - 2.0f, sw.y - 2.0f, sw.width + 4.0f, sw.height + 4.0f},
                                            0.45f, 8, 2.6f, {245, 248, 255, 255});
            }
            const char* lbl = Renderer::color_symbol(cid);
            Vector2 ts = MeasureTextEx(font, lbl, 13.0f, 0.3f);
            DrawTextEx(font, lbl, {sw.x + (sw.width - ts.x) * 0.5f, sw.y + (sw.height - ts.y) * 0.5f},
                       13.0f, 0.3f, {12, 16, 22, 220});
        }
        draw_editor_button(font, btns.add_tube, "+ Tube", {40, 52, 70, 255}, {222, 232, 244, 255});
        draw_editor_button(font, btns.rem_tube, "- Tube", {40, 52, 70, 255}, {222, 232, 244, 255});
        draw_editor_button(font, btns.paste_btn, "Paste", {40, 52, 70, 255}, {222, 232, 244, 255});
        draw_editor_button(font, btns.clear_btn, "Clear", {78, 38, 44, 255}, {248, 178, 178, 255});
        draw_editor_button(font, btns.done_btn, "Done", {28, 74, 54, 255}, {122, 232, 178, 255});
    } else if (won && !app.pour.active) {
        Rectangle banner{static_cast<float>(play_w) * 0.5f - 170.0f,
                         static_cast<float>(height) - 86.0f,
                         340.0f,
                         48.0f};
        DrawRectangleRounded(banner, 0.45f, 10, {28, 74, 54, 240});
        DrawRectangleRoundedLinesEx(banner, 0.45f, 10, 1.8f, {84, 206, 146, 255});
        char msg[64];
        std::snprintf(msg, sizeof(msg), "Solved in %zu moves  |  N: new   R: replay", app.history.size());
        Vector2 ts = MeasureTextEx(font, msg, 15.0f, 0.4f);
        DrawTextEx(font, msg,
                   {banner.x + (banner.width - ts.x) * 0.5f, banner.y + (banner.height - ts.y) * 0.5f},
                   15.0f, 0.4f, {226, 248, 236, 255});
    }

    Dashboard::draw(width, height, font, app.to_dashboard_data());

    if (app.toast_timer > 0.0f && !app.toast.empty()) {
        Vector2 ts = MeasureTextEx(font, app.toast.c_str(), 14.0f, 0.3f);
        Rectangle pill{static_cast<float>(play_w) * 0.5f - (ts.x + 28.0f) * 0.5f,
                       64.0f,
                       ts.x + 28.0f,
                       32.0f};
        DrawRectangleRounded(pill, 0.5f, 8, {34, 46, 64, 235});
        DrawRectangleRoundedLinesEx(pill, 0.5f, 8, 1.2f, {104, 152, 214, 240});
        DrawTextEx(font, app.toast.c_str(), {pill.x + 14.0f, pill.y + 8.0f},
                   14.0f, 0.3f, {226, 236, 248, 255});
    }
}

#ifndef __EMSCRIPTEN__
int run_capture(const std::string& out_dir) {
    std::filesystem::create_directories(out_dir);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(kWindowWidth, kWindowHeight, "Entropy Engine - Capture");
    Font font = load_ui_font();
    RenderTexture2D target = LoadRenderTexture(kWindowWidth, kWindowHeight);

    AppState app;
    // Choose a visually interesting 6-color seed with a clean 12-18 move solve.
    app.load_level(1u, 6);
    app.ensure_solution();
    app.show_hint = true;

    int frame_idx = 0;
    auto save_frame = [&]() {
        BeginTextureMode(target);
        render_scene(kWindowWidth, kWindowHeight, font, app);
        EndTextureMode();

        Image img = LoadImageFromTexture(target.texture);
        ImageFlipVertical(&img);
        char path[512];
        std::snprintf(path, sizeof(path), "%s/frame_%03d.png", out_dir.c_str(), frame_idx++);
        ExportImage(img, path);
        UnloadImage(img);
    };

    // Brief opening hold showing the starting board + first AI hint arrow.
    for (int i = 0; i < 12; ++i) save_frame();

    // Animate every AI pour at 15 fps (dt = 1/15s gives crisp smooth GIF playback).
    const float dt = 1.0f / 15.0f;
    app.show_hint = false;
    app.auto_play = true;
    int guard = 0;
    while (guard < 420 && (!PhysicsEngine::is_won(app.board) || app.pour.active)) {
        app.update_animations(dt);
        save_frame();
        ++guard;
    }

    // Hold on the solved state.
    for (int i = 0; i < 18; ++i) save_frame();

    UnloadRenderTexture(target);
    if (font.texture.id != GetFontDefault().texture.id) UnloadFont(font);
    CloseWindow();
    std::printf("Captured %d frames to %s\n", frame_idx, out_dir.c_str());
    return 0;
}

int run_capture_editor(const std::string& out_path) {
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(kWindowWidth, kWindowHeight, "Entropy Engine - Editor Capture");
    Font font = load_ui_font();
    RenderTexture2D target = LoadRenderTexture(kWindowWidth, kWindowHeight);

    AppState app;
    app.load_level(1u, 6);
    app.edit_mode = true;
    app.editor_color = 2;
    app.validate_editor_board();

    BeginTextureMode(target);
    render_scene(kWindowWidth, kWindowHeight, font, app);
    EndTextureMode();

    Image img = LoadImageFromTexture(target.texture);
    ImageFlipVertical(&img);
    ExportImage(img, out_path.c_str());
    UnloadImage(img);

    UnloadRenderTexture(target);
    if (font.texture.id != GetFontDefault().texture.id) UnloadFont(font);
    CloseWindow();
    std::printf("Captured editor screenshot to %s\n", out_path.c_str());
    return 0;
}
#endif

struct FrameContext {
    Font font{};
    AppState app;
};

void update_and_draw_frame(void* arg) {
    auto* ctx = static_cast<FrameContext*>(arg);
    AppState& app = ctx->app;

    const float dt = std::min(GetFrameTime(), 0.05f);
    const int play_w = kWindowWidth - Dashboard::kPanelWidth;
    const BoardLayout layout =
        Renderer::compute_layout(play_w, kWindowHeight, static_cast<int>(app.board.board.size()));

    const Vector2 mouse = GetMousePosition();
    app.hovered_flask = Renderer::hit_test(layout, app.selected_flask, mouse.x, mouse.y);

    if (IsKeyPressed(KEY_E)) {
        app.finish_active_pour();
        app.edit_mode = !app.edit_mode;
        app.selected_flask = -1;
        app.clear_plan();
        if (app.edit_mode) {
            app.validate_editor_board();
        } else {
            app.start_board = app.board;
            app.history.clear();
            app.redo_stack.clear();
            app.custom_board = true;
            app.clear_eval();
            app.refresh_eval_baseline();
        }
    }

    if (app.edit_mode) {
        for (int k = 0; k < 9; ++k) {
            if (IsKeyPressed(KEY_ONE + k)) app.editor_color = k + 1;
        }
        const EditorButtons btns = compute_editor_buttons(play_w, kWindowHeight);
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            bool consumed = false;
            for (int i = 0; i < 12; ++i) {
                if (CheckCollisionPointRec(mouse, btns.swatches[static_cast<std::size_t>(i)])) {
                    app.editor_color = i + 1;
                    consumed = true;
                    break;
                }
            }
            if (!consumed && CheckCollisionPointRec(mouse, btns.add_tube)) {
                if (app.board.board.size() < 16) {
                    app.board.board.push_back(Flask{{}, 4});
                    app.lift_anim.assign(app.board.board.size(), 0.0f);
                    app.validate_editor_board();
                }
                consumed = true;
            } else if (!consumed && CheckCollisionPointRec(mouse, btns.rem_tube)) {
                if (app.board.board.size() > 2) {
                    app.board.board.pop_back();
                    app.lift_anim.assign(app.board.board.size(), 0.0f);
                    app.validate_editor_board();
                }
                consumed = true;
            } else if (!consumed && CheckCollisionPointRec(mouse, btns.paste_btn)) {
                const char* clip = GetClipboardText();
                if (clip && *clip) {
                    std::string err;
                    if (app.load_custom_board(clip, err)) {
                        app.validate_editor_board();
                        app.set_toast("Loaded board from clipboard");
                    } else {
                        app.set_toast("Paste error: " + err);
                    }
                } else {
                    app.set_toast("Clipboard is empty");
                }
                consumed = true;
            } else if (!consumed && CheckCollisionPointRec(mouse, btns.clear_btn)) {
                for (Flask& f : app.board.board) f.colors.clear();
                app.validate_editor_board();
                consumed = true;
            } else if (!consumed && CheckCollisionPointRec(mouse, btns.done_btn)) {
                app.edit_mode = false;
                app.start_board = app.board;
                app.history.clear();
                app.redo_stack.clear();
                app.custom_board = true;
                app.clear_eval();
                app.refresh_eval_baseline();
                consumed = true;
            }
            if (!consumed) {
                const int clicked = Renderer::hit_test(layout, -1, mouse.x, mouse.y);
                if (clicked >= 0) {
                    Flask& f = app.board.board[static_cast<std::size_t>(clicked)];
                    if (static_cast<int>(f.colors.size()) < f.max_cap) {
                        f.colors.push_back(app.editor_color);
                        app.validate_editor_board();
                    }
                }
            }
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
            const int clicked = Renderer::hit_test(layout, -1, mouse.x, mouse.y);
            if (clicked >= 0) {
                Flask& f = app.board.board[static_cast<std::size_t>(clicked)];
                if (!f.colors.empty()) {
                    f.colors.pop_back();
                    app.validate_editor_board();
                }
            }
        }
        app.update_animations(dt);
        BeginDrawing();
        render_scene(kWindowWidth, kWindowHeight, ctx->font, app);
        EndDrawing();
        return;
    }

    if (IsKeyPressed(KEY_SPACE)) app.step_ai_move();
    if (IsKeyPressed(KEY_A)) {
        app.auto_play = !app.auto_play;
        app.auto_cooldown = 0.0f;
        if (app.auto_play && !app.ensure_solution()) app.auto_play = false;
    }
    if (IsKeyPressed(KEY_H)) app.toggle_hint();
    if (IsKeyPressed(KEY_Z) || IsKeyPressed(KEY_U) || IsKeyPressed(KEY_LEFT)) app.undo();
    if (IsKeyPressed(KEY_Y) || IsKeyPressed(KEY_RIGHT)) app.redo();
    if (IsKeyPressed(KEY_R)) app.restart();
    if (IsKeyPressed(KEY_N)) {
        if (app.custom_board) app.empty_flasks = kDefaultEmpties;
        app.load_level(random_seed(), app.num_colors);
    }
    if (IsKeyPressed(KEY_M)) app.toggle_mode();
    if (IsKeyPressed(KEY_B)) {
        std::string code;
        if (BoardCodec::encode(app.board, code)) {
            SetClipboardText(code.c_str());
            app.set_toast("Copied board: " + code);
        }
    }
    if (IsKeyPressed(KEY_C)) app.show_labels = !app.show_labels;
    if (IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD) || IsKeyPressed(KEY_UP)) {
        if (app.custom_board) app.empty_flasks = kDefaultEmpties;
        if (app.num_colors < kMaxColors) app.load_level(app.seed, app.num_colors + 1);
    }
    if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT) || IsKeyPressed(KEY_DOWN)) {
        if (app.custom_board) app.empty_flasks = kDefaultEmpties;
        if (app.num_colors > kMinColors) app.load_level(app.seed, app.num_colors - 1);
    }

    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        app.finish_active_pour();
        app.auto_play = false;
        const int clicked = Renderer::hit_test(layout, app.selected_flask, mouse.x, mouse.y);
        if (clicked == -1) {
            app.selected_flask = -1;
        } else if (app.selected_flask == -1) {
            if (!app.board.board[static_cast<std::size_t>(clicked)].colors.empty()) {
                app.selected_flask = clicked;
            }
        } else if (clicked == app.selected_flask) {
            app.selected_flask = -1;
        } else if (!app.start_pour(app.selected_flask, clicked, false)) {
            if (!app.board.board[static_cast<std::size_t>(clicked)].colors.empty()) {
                app.selected_flask = clicked;
            } else {
                app.selected_flask = -1;
            }
        }
    }

    app.update_animations(dt);

    BeginDrawing();
    render_scene(kWindowWidth, kWindowHeight, ctx->font, app);
    EndDrawing();
}

} // namespace

#ifdef __EMSCRIPTEN__
static std::string read_url_board_param() {
    const char* val = emscripten_run_script_string(
        "(function(){return new URLSearchParams(window.location.search).get('board')||'';})()");
    return val ? std::string(val) : std::string{};
}
#endif

int main(int argc, char** argv) {
    std::string initial_board_code;
#ifndef __EMSCRIPTEN__
    if (argc >= 3 && std::string(argv[1]) == "--capture") {
        return run_capture(argv[2]);
    }
    if (argc >= 3 && std::string(argv[1]) == "--capture-editor") {
        return run_capture_editor(argv[2]);
    }
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == "--board") {
            initial_board_code = argv[i + 1];
        }
    }
#else
    (void)argc;
    (void)argv;
    initial_board_code = read_url_board_param();
#endif

    SetConfigFlags(FLAG_MSAA_4X_HINT);
    InitWindow(kWindowWidth, kWindowHeight, "Entropy Engine");

    FrameContext ctx;
    ctx.font = load_ui_font();
    if (!initial_board_code.empty()) {
        std::string err;
        if (!ctx.app.load_custom_board(initial_board_code, err)) {
            ctx.app.load_level(1u, kDefaultColors);
            ctx.app.set_toast("Bad board code — loaded default");
        }
    } else {
        ctx.app.load_level(1u, kDefaultColors);
    }

#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop_arg(update_and_draw_frame, &ctx, 0, 1);
#else
    SetTargetFPS(60);
    while (!WindowShouldClose()) {
        update_and_draw_frame(&ctx);
    }
#endif

    if (ctx.font.texture.id != GetFontDefault().texture.id) UnloadFont(ctx.font);
    CloseWindow();
    return 0;
}
