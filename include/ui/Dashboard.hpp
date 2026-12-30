#pragma once

#include "ai/Solver.hpp"
#include <cstdint>
#include <cstdio>
#include <raylib.h>

enum class MoveGrade {
    None,
    Optimal,
    Inaccuracy,
    Mistake,
    DeadEnd
};

struct DashboardData {
    int num_colors = 6;
    int empty_flasks = 2;
    std::uint32_t seed = 1;
    int moves_taken = 0;
    int remaining_ai_moves = 0;
    bool has_cached_path = false;
    bool auto_play = false;
    bool show_labels = false;
    bool edit_mode = false;
    bool won = false;
    bool has_metrics = false;
    bool has_eval = false;
    int eval_remaining = 0;
    int eval_delta = 0;
    MoveGrade last_grade = MoveGrade::None;
    std::string editor_status;
    bool editor_ok = true;
    SolverMode mode = SolverMode::Optimal;
    AIMetrics metrics;
};

class Dashboard {
public:
    static constexpr int kPanelWidth = 320;

    static void draw(int screen_w, int screen_h, const Font& font, const DashboardData& data) {
        const float px = static_cast<float>(screen_w - kPanelWidth);
        const float pw = static_cast<float>(kPanelWidth);
        const float pad = 24.0f;
        const float x = px + pad;
        const float inner_w = pw - pad * 2.0f;

        // Subtle dark slate side rail.
        DrawRectangleRec({px, 0, pw, static_cast<float>(screen_h)}, {21, 26, 35, 255});
        DrawLineEx({px, 0}, {px, static_cast<float>(screen_h)}, 1.0f, {42, 51, 66, 255});

        float y = 26.0f;
        DrawTextEx(font, "Entropy Engine", {x, y}, 24.0f, 0.5f, {236, 241, 248, 255});
        y += 30.0f;
        DrawTextEx(font, "Water-sort A* solver", {x, y}, 14.0f, 0.4f, {132, 146, 166, 255});
        y += 32.0f;

        // Mode pill.
        const char* mode_label = "OPTIMAL A*";
        Color mode_bg{34, 68, 108, 255};
        Color mode_fg{130, 194, 255, 255};
        if (data.mode == SolverMode::Weighted) {
            mode_label = "WEIGHTED 2x";
            mode_bg = {92, 62, 30, 255};
            mode_fg = {250, 196, 118, 255};
        } else if (data.mode == SolverMode::IDAStar) {
            mode_label = "IDA* (OPTIMAL)";
            mode_bg = {54, 46, 98, 255};
            mode_fg = {184, 166, 255, 255};
        }
        draw_pill(font, {x, y, inner_w, 30.0f}, mode_label, mode_bg, mode_fg);
        y += 42.0f;

        // Status pill.
        const char* status_text = "PLAYING";
        Color status_bg{40, 48, 62, 255};
        Color status_fg{206, 215, 228, 255};
        if (data.edit_mode) {
            status_text = "EDIT MODE";
            status_bg = {62, 52, 98, 255};
            status_fg = {196, 182, 255, 255};
        } else if (data.won) {
            status_text = "BOARD SOLVED";
            status_bg = {28, 74, 54, 255};
            status_fg = {104, 224, 164, 255};
        } else if (data.has_metrics && data.metrics.status == SolveStatus::Unsolvable) {
            status_text = "UNSOLVABLE";
            status_bg = {88, 36, 40, 255};
            status_fg = {246, 128, 128, 255};
        } else if (data.has_metrics && data.metrics.status == SolveStatus::LimitReached) {
            status_text = "NODE LIMIT HIT";
            status_bg = {88, 64, 28, 255};
            status_fg = {248, 198, 112, 255};
        } else if (data.auto_play) {
            status_text = "AUTO-PLAYING";
            status_bg = {28, 74, 54, 255};
            status_fg = {104, 224, 164, 255};
        } else if (data.has_cached_path) {
            status_text = "PATH CACHED";
            status_bg = {32, 62, 82, 255};
            status_fg = {126, 206, 240, 255};
        }
        draw_pill(font, {x, y, inner_w, 28.0f}, status_text, status_bg, status_fg);
        y += 44.0f;

        DrawLineEx({x, y}, {x + inner_w, y}, 1.0f, {42, 51, 66, 255});
        y += 18.0f;

        // Board & run stats.
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%d colors  /  %d empty", data.num_colors, data.empty_flasks);
        draw_row(font, x, y, inner_w, "Board", buf);
        y += 26.0f;

        std::snprintf(buf, sizeof(buf), "#%u", data.seed);
        draw_row(font, x, y, inner_w, "Seed", buf);
        y += 26.0f;

        std::snprintf(buf, sizeof(buf), "%d", data.moves_taken);
        draw_row(font, x, y, inner_w, "Moves taken", buf);
        y += 32.0f;

        DrawLineEx({x, y}, {x + inner_w, y}, 1.0f, {42, 51, 66, 255});
        y += 18.0f;

        if (data.edit_mode) {
            DrawTextEx(font, "BOARD CHECK", {x, y}, 12.0f, 0.9f, {118, 132, 152, 255});
            y += 24.0f;
            Color ec = data.editor_ok ? Color{104, 224, 164, 255} : Color{248, 176, 112, 255};
            DrawTextEx(font, data.editor_status.c_str(), {x, y}, 14.0f, 0.3f, ec);
            y += 30.0f;
            DrawTextEx(font, "L-click adds layer", {x, y}, 13.0f, 0.3f, {132, 146, 166, 255});
            y += 20.0f;
            DrawTextEx(font, "R-click pops top", {x, y}, 13.0f, 0.3f, {132, 146, 166, 255});
            y += 20.0f;
            DrawTextEx(font, "Keys 1-9 pick color", {x, y}, 13.0f, 0.3f, {132, 146, 166, 255});
            y += 55.0f;
        } else {
            DrawTextEx(font, "LAST SEARCH", {x, y}, 12.0f, 0.9f, {118, 132, 152, 255});
            y += 24.0f;

            if (data.has_metrics) {
                std::snprintf(buf, sizeof(buf), "%d", data.metrics.nodes_explored);
                draw_row(font, x, y, inner_w, "Nodes explored", buf);
                y += 24.0f;

                std::snprintf(buf, sizeof(buf), "%d", data.metrics.nodes_generated);
                draw_row(font, x, y, inner_w, "Nodes generated", buf);
                y += 24.0f;

                std::snprintf(buf, sizeof(buf), "%.2f ms", data.metrics.compute_time_ms);
                draw_row(font, x, y, inner_w, "Solve time", buf);
                y += 24.0f;

                if (data.metrics.status == SolveStatus::Solved) {
                    std::snprintf(buf, sizeof(buf), "%zu moves", data.metrics.path.size());
                    draw_row(font, x, y, inner_w, "Full path", buf);
                } else {
                    draw_row(font, x, y, inner_w, "Full path", "--");
                }
                y += 24.0f;

                if (data.has_cached_path) {
                    std::snprintf(buf, sizeof(buf), "%d left", data.remaining_ai_moves);
                    draw_row(font, x, y, inner_w, "Queue", buf);
                } else {
                    draw_row(font, x, y, inner_w, "Queue", "--");
                }
                y += 28.0f;
            } else {
                DrawTextEx(font, "Press SPACE or H to solve", {x, y}, 14.0f, 0.3f, {122, 136, 156, 255});
                y += 120.0f;
            }

            if (data.has_eval && data.last_grade != MoveGrade::None) {
                const char* g_txt = "OPTIMAL MOVE";
                Color g_bg{28, 74, 54, 255};
                Color g_fg{104, 224, 164, 255};
                if (data.last_grade == MoveGrade::Inaccuracy) {
                    std::snprintf(buf, sizeof(buf), "INACCURACY (+%d)", data.eval_delta);
                    g_txt = buf;
                    g_bg = {86, 66, 28, 255};
                    g_fg = {248, 206, 118, 255};
                } else if (data.last_grade == MoveGrade::Mistake) {
                    std::snprintf(buf, sizeof(buf), "MISTAKE (+%d)", data.eval_delta);
                    g_txt = buf;
                    g_bg = {96, 52, 28, 255};
                    g_fg = {250, 158, 96, 255};
                } else if (data.last_grade == MoveGrade::DeadEnd) {
                    g_txt = "DEAD END  (Z: undo)";
                    g_bg = {94, 34, 40, 255};
                    g_fg = {248, 128, 128, 255};
                }
                draw_pill(font, {x, y, inner_w, 26.0f}, g_txt, g_bg, g_fg);
            }
        }

        // Bottom keybind guide pinned cleanly to bottom of rail.
        float ky = static_cast<float>(screen_h) - 252.0f;
        DrawLineEx({x, ky}, {x + inner_w, ky}, 1.0f, {42, 51, 66, 255});
        ky += 14.0f;
        DrawTextEx(font, "CONTROLS", {x, ky}, 12.0f, 0.9f, {118, 132, 152, 255});
        ky += 22.0f;

        draw_key_pair(font, x, ky, inner_w, "Click", "Pour", "SPACE", "AI step"); ky += 23.0f;
        draw_key_pair(font, x, ky, inner_w, "A", "Auto-play", "H", "Hint"); ky += 23.0f;
        draw_key_pair(font, x, ky, inner_w, "Z", "Undo", "Y", "Redo"); ky += 23.0f;
        draw_key_pair(font, x, ky, inner_w, "R", "Restart", "N", "New seed"); ky += 23.0f;
        draw_key_pair(font, x, ky, inner_w, "M", "Mode", "B", "Copy"); ky += 23.0f;
        draw_key_pair(font, x, ky, inner_w, "E", "Editor", "C", data.show_labels ? "Labels on" : "Labels"); ky += 23.0f;
        draw_key_pair(font, x, ky, inner_w, "+/-", "Colors", "", "");
    }

private:
    static void draw_pill(const Font& font, Rectangle r, const char* text, Color bg, Color fg) {
        DrawRectangleRounded(r, 0.35f, 8, bg);
        Vector2 ts = MeasureTextEx(font, text, 14.0f, 0.7f);
        DrawTextEx(font, text, {r.x + (r.width - ts.x) * 0.5f, r.y + (r.height - ts.y) * 0.5f},
                   14.0f, 0.7f, fg);
    }

    static void draw_row(const Font& font, float x, float y, float w, const char* label, const char* value) {
        DrawTextEx(font, label, {x, y}, 15.0f, 0.3f, {146, 158, 178, 255});
        Vector2 vs = MeasureTextEx(font, value, 15.0f, 0.3f);
        DrawTextEx(font, value, {x + w - vs.x, y}, 15.0f, 0.3f, {230, 236, 244, 255});
    }

    static void draw_key_pair(const Font& font,
                              float x,
                              float y,
                              float w,
                              const char* k1,
                              const char* v1,
                              const char* k2,
                              const char* v2) {
        float half = w * 0.5f;
        DrawTextEx(font, k1, {x, y}, 13.0f, 0.3f, {144, 198, 255, 255});
        DrawTextEx(font, v1, {x + 50.0f, y}, 13.0f, 0.3f, {164, 176, 194, 255});
        DrawTextEx(font, k2, {x + half + 6.0f, y}, 13.0f, 0.3f, {144, 198, 255, 255});
        DrawTextEx(font, v2, {x + half + 58.0f, y}, 13.0f, 0.3f, {164, 176, 194, 255});
    }
};
