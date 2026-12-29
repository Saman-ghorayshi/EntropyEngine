#include "ai/Solver.hpp"
#include "core/BoardCodec.hpp"
#include "core/GameState.hpp"
#include "core/LevelGen.hpp"
#include "core/PhysicsEngine.hpp"
#include "ui/Dashboard.hpp"
#include "ui/Renderer.hpp"
#include <algorithm>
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
    float auto_cooldown = 0.0f;

    void clear_plan() {
        has_metrics = false;
        latest_metrics = AIMetrics{};
        cached_path.clear();
        cached_idx = 0;
        show_hint = false;
        auto_play = false;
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
        return true;
    }

    void restart() {
        pour = PourAnimation{};
        board = start_board;
        history.clear();
        redo_stack.clear();
        selected_flask = -1;
        clear_plan();
    }

    void undo() {
        finish_active_pour();
        if (history.empty()) return;
        redo_stack.push_back(board);
        board = std::move(history.back());
        history.pop_back();
        selected_flask = -1;
        clear_plan();
    }

    void redo() {
        finish_active_pour();
        if (redo_stack.empty()) return;
        history.push_back(board);
        board = std::move(redo_stack.back());
        redo_stack.pop_back();
        selected_flask = -1;
        clear_plan();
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

        latest_metrics = Solver::solve_astar(board, opts);
        has_metrics = true;
        cached_path = latest_metrics.path;
        cached_idx = 0;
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
        d.won = PhysicsEngine::is_won(board);
        d.has_metrics = has_metrics;
        d.mode = mode;
        d.metrics = latest_metrics;
        return d;
    }

    Move current_hint() const {
        if (cached_idx < cached_path.size()) return cached_path[cached_idx];
        return Move{-1, -1};
    }
};

void render_scene(int width, int height, const Font& font, const AppState& app) {
    ClearBackground({17, 21, 28, 255});

    const int play_w = width - Dashboard::kPanelWidth;
    const BoardLayout layout = Renderer::compute_layout(play_w, height, static_cast<int>(app.board.board.size()));

    // Subtle top header bar in play area.
    DrawTextEx(font, "Click a flask to pour, or press SPACE to watch A* solve.",
               {32.0f, 28.0f}, 16.0f, 0.3f, {158, 172, 192, 255});

    const bool won = PhysicsEngine::is_won(app.board);
    Renderer::draw_board(app.board,
                         layout,
                         font,
                         app.selected_flask,
                         app.hovered_flask,
                         app.lift_anim,
                         app.pour,
                         app.show_labels,
                         app.show_hint,
                         app.current_hint(),
                         won);

    if (won && !app.pour.active) {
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
