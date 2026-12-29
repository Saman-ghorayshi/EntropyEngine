#pragma once

#include "ai/Solver.hpp"
#include "core/GameState.hpp"
#include "core/PhysicsEngine.hpp"
#include <algorithm>
#include <cmath>
#include <raylib.h>
#include <rlgl.h>
#include <string>
#include <vector>

struct BoardLayout {
    int count = 0;
    int cols = 0;
    int rows = 1;
    float flask_w = 64.0f;
    float flask_h = 200.0f;
    float gap_x = 26.0f;
    float gap_y = 44.0f;
    float lift_px = 26.0f;
    float origin_x = 0.0f;
    float origin_y = 0.0f;
    std::vector<Rectangle> rects;

    Rectangle rect_for(int idx, bool selected) const {
        if (idx < 0 || idx >= static_cast<int>(rects.size())) return {0, 0, 0, 0};
        Rectangle r = rects[static_cast<std::size_t>(idx)];
        if (selected) r.y -= lift_px;
        return r;
    }
};

struct PourAnimation {
    bool active = false;
    int from = -1;
    int to = -1;
    int color = 0;
    int count = 0;
    float elapsed = 0.0f;
    float duration = 0.36f;
    GameState pre_state;
    GameState post_state;

    float progress() const {
        if (duration <= 0.0f) return 1.0f;
        return std::clamp(elapsed / duration, 0.0f, 1.0f);
    }
};

class Renderer {
public:
    static Color palette_color(int id) {
        // 12 high-contrast, cohesive colors tuned for dark slate glass backgrounds.
        switch (id) {
            case 1: return {235, 87, 87, 255};   // Coral red
            case 2: return {76, 154, 255, 255};  // Sky blue
            case 3: return {66, 198, 134, 255};  // Emerald
            case 4: return {244, 196, 78, 255};  // Amber gold
            case 5: return {174, 118, 245, 255}; // Violet
            case 6: return {245, 139, 66, 255};  // Tangerine
            case 7: return {62, 206, 214, 255};  // Teal
            case 8: return {237, 116, 179, 255}; // Rose
            case 9: return {164, 210, 82, 255};  // Lime
            case 10: return {209, 173, 135, 255}; // Sand
            case 11: return {115, 132, 247, 255}; // Periwinkle
            case 12: return {176, 190, 206, 255}; // Silver mist
            default: {
                float hue = std::fmod(static_cast<float>(id) * 47.0f, 360.0f);
                return ColorFromHSV(hue, 0.58f, 0.88f);
            }
        }
    }

    static const char* color_symbol(int id) {
        static constexpr const char* kLabels[] = {
            "", "1", "2", "3", "4", "5", "6", "7", "8", "9", "A", "B", "C"
        };
        if (id >= 1 && id <= 12) return kLabels[id];
        return "?";
    }

    static BoardLayout compute_layout(int area_w, int area_h, int num_flasks) {
        BoardLayout layout;
        layout.count = num_flasks;
        if (num_flasks <= 0) return layout;

        layout.rows = (num_flasks <= 8) ? 1 : 2;
        layout.cols = (num_flasks + layout.rows - 1) / layout.rows;

        const float pad_x = 56.0f;
        const float top_reserved = 96.0f;
        const float bottom_reserved = 58.0f;
        const float avail_w = std::max(200.0f, static_cast<float>(area_w) - pad_x * 2.0f);
        const float avail_h = std::max(200.0f, static_cast<float>(area_h) - top_reserved - bottom_reserved);

        const float max_slot_w = avail_w / static_cast<float>(layout.cols);
        layout.flask_w = std::clamp(max_slot_w * 0.68f, 44.0f, 76.0f);
        layout.gap_x = std::clamp(max_slot_w - layout.flask_w, 16.0f, 34.0f);
        layout.gap_y = (layout.rows == 1) ? 0.0f : 56.0f;

        const float max_flask_h = (avail_h - layout.gap_y * static_cast<float>(layout.rows - 1)) /
                                  static_cast<float>(layout.rows);
        layout.flask_h = std::clamp(std::min(max_flask_h - 32.0f, layout.flask_w * 3.15f), 150.0f, 250.0f);
        layout.lift_px = std::clamp(layout.flask_h * 0.13f, 18.0f, 30.0f);

        const float total_h = layout.rows * layout.flask_h + (layout.rows - 1) * layout.gap_y;
        layout.origin_y = top_reserved + (avail_h - total_h) * 0.5f + layout.lift_px * 0.35f;

        layout.rects.reserve(static_cast<std::size_t>(num_flasks));
        for (int i = 0; i < num_flasks; ++i) {
            int row = i / layout.cols;
            int col = i % layout.cols;
            int cols_in_row = (row == layout.rows - 1) ? (num_flasks - row * layout.cols) : layout.cols;
            float row_w = cols_in_row * layout.flask_w + (cols_in_row - 1) * layout.gap_x;
            float row_x = (static_cast<float>(area_w) - row_w) * 0.5f;
            float x = row_x + col * (layout.flask_w + layout.gap_x);
            float y = layout.origin_y + row * (layout.flask_h + layout.gap_y);
            layout.rects.push_back({x, y, layout.flask_w, layout.flask_h});
        }
        return layout;
    }

    static int hit_test(const BoardLayout& layout, int selected_idx, float mx, float my) {
        for (int i = 0; i < layout.count; ++i) {
            Rectangle r = layout.rect_for(i, i == selected_idx);
            // Expand slightly upward to include the glass rim lip.
            r.y -= 10.0f;
            r.height += 16.0f;
            if (CheckCollisionPointRec({mx, my}, r)) {
                return i;
            }
        }
        return -1;
    }

    static void draw_board(const GameState& display_state,
                           const BoardLayout& layout,
                           const Font& font,
                           int selected_idx,
                           int hovered_idx,
                           const std::vector<float>& lift_anim,
                           const PourAnimation& pour,
                           bool show_labels,
                           bool show_hint,
                           Move hint_move,
                           bool won) {
        const GameState& base_state = pour.active ? pour.pre_state : display_state;
        const int n = static_cast<int>(base_state.board.size());

        // Soft ground shadows under all flasks.
        for (int i = 0; i < n && i < layout.count; ++i) {
            if (pour.active && i == pour.from) continue;
            Rectangle r = layout.rects[static_cast<std::size_t>(i)];
            DrawEllipse(static_cast<int>(r.x + r.width * 0.5f),
                        static_cast<int>(r.y + r.height + 10.0f),
                        r.width * 0.44f, 6.0f, {0, 0, 0, 90});
        }

        // Subtle hint arrow connecting source and destination flasks.
        if (show_hint && !pour.active && !won &&
            PhysicsEngine::is_valid_index(base_state, hint_move.from) &&
            PhysicsEngine::is_valid_index(base_state, hint_move.to) &&
            !base_state.board[static_cast<std::size_t>(hint_move.from)].colors.empty()) {
            draw_hint_arrow(layout.rects[static_cast<std::size_t>(hint_move.from)],
                            layout.rects[static_cast<std::size_t>(hint_move.to)],
                            palette_color(base_state.board[static_cast<std::size_t>(hint_move.from)].colors.back()));
        }

        // Compute pour interpolation values.
        const float p = pour.progress();
        float lift_t = 0.0f;
        float pour_t = 0.0f;
        if (pour.active) {
            if (p < 0.24f) {
                lift_t = ease_out_cubic(p / 0.24f);
            } else if (p < 0.78f) {
                lift_t = 1.0f;
                pour_t = std::clamp((p - 0.24f) / 0.54f, 0.0f, 1.0f);
            } else {
                lift_t = 1.0f - ease_out_cubic((p - 0.78f) / 0.22f);
                pour_t = 1.0f;
            }
        }

        // Draw static / destination flasks first.
        for (int i = 0; i < n && i < layout.count; ++i) {
            if (pour.active && i == pour.from) continue;
            Rectangle r = layout.rects[static_cast<std::size_t>(i)];
            float lift = (i < static_cast<int>(lift_anim.size())) ? lift_anim[static_cast<std::size_t>(i)] : 0.0f;
            r.y -= lift * layout.lift_px;

            bool is_sel = (i == selected_idx);
            bool is_hov = (i == hovered_idx);
            bool is_hint_src = (show_hint && !pour.active && !won && i == hint_move.from);
            bool is_hint_dst = (show_hint && !pour.active && !won && i == hint_move.to);
            bool valid_target = (selected_idx != -1 && i != selected_idx && !pour.active &&
                                 PhysicsEngine::can_pour(base_state, selected_idx, i));

            float fill_override = -1.0f;
            int extra_color = 0;
            if (pour.active && i == pour.to && pour.count > 0) {
                float base_cnt = static_cast<float>(base_state.board[static_cast<std::size_t>(i)].colors.size());
                fill_override = base_cnt + pour_t * static_cast<float>(pour.count);
                extra_color = pour.color;
            }

            Color hint_col = (show_hint && !pour.active && !won &&
                              PhysicsEngine::is_valid_index(base_state, hint_move.from) &&
                              !base_state.board[static_cast<std::size_t>(hint_move.from)].colors.empty())
                                 ? palette_color(base_state.board[static_cast<std::size_t>(hint_move.from)].colors.back())
                                 : Color{104, 211, 145, 245};

            draw_flask(base_state.board[static_cast<std::size_t>(i)], r, font,
                       is_sel, is_hov || valid_target, is_hint_src, is_hint_dst,
                       hint_col, valid_target, show_labels, 0.0f, fill_override, extra_color, false);

            // Subtle flask index under tube.
            std::string idx_str = std::to_string(i + 1);
            Vector2 ts = MeasureTextEx(font, idx_str.c_str(), 13.0f, 0.5f);
            DrawTextEx(font, idx_str.c_str(),
                       {layout.rects[static_cast<std::size_t>(i)].x + (r.width - ts.x) * 0.5f,
                        layout.rects[static_cast<std::size_t>(i)].y + r.height + 16.0f},
                       13.0f, 0.5f, {118, 130, 148, 255});
        }

        // Draw animated pouring flask and vertical liquid stream aligned to rotated mouth.
        if (pour.active &&
            PhysicsEngine::is_valid_index(base_state, pour.from) &&
            PhysicsEngine::is_valid_index(base_state, pour.to)) {
            Rectangle src_r = layout.rects[static_cast<std::size_t>(pour.from)];
            Rectangle dst_r = layout.rects[static_cast<std::size_t>(pour.to)];
            float dir = (dst_r.x >= src_r.x) ? 1.0f : -1.0f;

            // Keep tilted flask inside play area when pouring near the left or right edge.
            const float tilt_span = src_r.height * 0.92f;
            if (dir > 0.0f && dst_r.x + dst_r.width * 0.5f - tilt_span < 16.0f) {
                dir = -1.0f;
            } else if (dir < 0.0f && dst_r.x + dst_r.width * 0.5f + tilt_span >
                       static_cast<float>(layout.rects.back().x + layout.rects.back().width) + 48.0f) {
                dir = 1.0f;
            }

            const float target_angle = dir * 68.0f;
            const float angle_deg = target_angle * lift_t;

            // Compute top-left position such that the tilted mouth hovers directly over dst center.
            const float piv_lx = src_r.width * 0.5f;
            const float piv_ly = src_r.height * 0.35f;
            const float dx = dir * (src_r.width * 0.38f);
            const float dy = -4.0f - piv_ly;
            const float full_rad = target_angle * 0.0174532925f;
            const float mouth_off_x = piv_lx + dx * std::cos(full_rad) - dy * std::sin(full_rad);
            const float mouth_off_y = piv_ly + dx * std::sin(full_rad) + dy * std::cos(full_rad);

            const float target_mouth_x = dst_r.x + dst_r.width * 0.5f;
            const float target_mouth_y = dst_r.y - 54.0f;
            const float hover_x = target_mouth_x - mouth_off_x;
            const float hover_y = target_mouth_y - mouth_off_y;

            const float cur_x = lerp(src_r.x, hover_x, lift_t);
            const float cur_y = lerp(src_r.y, hover_y, lift_t);

            // Actual rotated mouth coordinate for the current frame.
            const float rad = angle_deg * 0.0174532925f;
            const float mouth_x = (cur_x + piv_lx) + dx * std::cos(rad) - dy * std::sin(rad);
            const float mouth_y = (cur_y + piv_ly) + dx * std::sin(rad) + dy * std::cos(rad);

            // Draw pouring liquid stream dropping cleanly into dst liquid surface.
            if (p >= 0.24f && p < 0.78f) {
                const Flask& dst_f = base_state.board[static_cast<std::size_t>(pour.to)];
                const float layer_h = (dst_r.height - 14.0f) / std::max(1, dst_f.max_cap);
                const float fill_units =
                    static_cast<float>(dst_f.colors.size()) + pour_t * static_cast<float>(pour.count);
                const float surface_y = dst_r.y + dst_r.height - 6.0f - fill_units * layer_h;
                const Color lc = palette_color(pour.color);
                const float stream_w = std::max(7.0f, src_r.width * 0.14f);
                DrawLineEx({mouth_x, mouth_y}, {target_mouth_x, surface_y}, stream_w, lc);
                DrawCircleV({mouth_x, mouth_y}, stream_w * 0.52f, lc);
                DrawCircleV({target_mouth_x, surface_y}, stream_w * 0.80f, brighten(lc, 0.22f));
            }

            const Flask& src_f = base_state.board[static_cast<std::size_t>(pour.from)];
            float src_fill = static_cast<float>(src_f.colors.size()) - pour_t * static_cast<float>(pour.count);
            Rectangle anim_r{cur_x, cur_y, src_r.width, src_r.height};
            draw_flask(src_f, anim_r, font, true, false, false, false, {244, 248, 255, 255},
                       false, show_labels, angle_deg, src_fill, 0, true);
        }
    }

private:
    static float lerp(float a, float b, float t) { return a + (b - a) * t; }

    static float ease_out_cubic(float t) {
        float inv = 1.0f - std::clamp(t, 0.0f, 1.0f);
        return 1.0f - inv * inv * inv;
    }

    static Color brighten(Color c, float amount) {
        return {
            static_cast<unsigned char>(std::min(255.0f, c.r + (255 - c.r) * amount)),
            static_cast<unsigned char>(std::min(255.0f, c.g + (255 - c.g) * amount)),
            static_cast<unsigned char>(std::min(255.0f, c.b + (255 - c.b) * amount)),
            c.a
        };
    }

    static Color darken(Color c, float factor) {
        return {
            static_cast<unsigned char>(c.r * factor),
            static_cast<unsigned char>(c.g * factor),
            static_cast<unsigned char>(c.b * factor),
            c.a
        };
    }

    static void draw_hint_arrow(Rectangle from, Rectangle to, Color accent) {
        Vector2 p0{from.x + from.width * 0.5f, from.y - 16.0f};
        Vector2 p2{to.x + to.width * 0.5f, to.y - 16.0f};
        float arc_lift = std::clamp(std::abs(p2.x - p0.x) * 0.18f + 26.0f, 32.0f, 72.0f);
        Vector2 p1{(p0.x + p2.x) * 0.5f, std::min(p0.y, p2.y) - arc_lift};

        Color line_col = {accent.r, accent.g, accent.b, 210};
        Vector2 prev = p0;
        constexpr int kSteps = 22;
        for (int s = 1; s <= kSteps; ++s) {
            float t = static_cast<float>(s) / static_cast<float>(kSteps);
            float u = 1.0f - t;
            Vector2 pt{
                u * u * p0.x + 2.0f * u * t * p1.x + t * t * p2.x,
                u * u * p0.y + 2.0f * u * t * p1.y + t * t * p2.y
            };
            DrawLineEx(prev, pt, 3.0f, line_col);
            prev = pt;
        }
        // Arrowhead near destination.
        Vector2 dir{p2.x - p1.x, p2.y - p1.y};
        float len = std::hypot(dir.x, dir.y);
        if (len > 0.001f) {
            dir.x /= len;
            dir.y /= len;
            Vector2 left{p2.x - dir.x * 11.0f - dir.y * 6.0f, p2.y - dir.y * 11.0f + dir.x * 6.0f};
            Vector2 right{p2.x - dir.x * 11.0f + dir.y * 6.0f, p2.y - dir.y * 11.0f - dir.x * 6.0f};
            DrawTriangle(p2, right, left, line_col);
            DrawTriangle(p2, left, right, line_col);
        }
        DrawCircleV(p0, 4.0f, line_col);
    }

    static void draw_flask(const Flask& f,
                           Rectangle r,
                           const Font& font,
                           bool is_selected,
                           bool is_highlighted,
                           bool is_hint_src,
                           bool is_hint_dst,
                           Color hint_color,
                           bool valid_target,
                           bool show_labels,
                           float angle_deg,
                           float fill_override,
                           int extra_color,
                           bool draining_source) {
        const float radius = r.width * 0.44f;
        const float pad = 5.0f;
        const float inner_x = r.x + pad;
        const float inner_w = r.width - pad * 2.0f;
        const float inner_bottom = r.y + r.height - 6.0f;
        const float inner_h = r.height - 14.0f;
        const int cap = std::max(1, f.max_cap);
        const float layer_h = inner_h / static_cast<float>(cap);

        // Simple rotation via rlgl when pouring.
        if (std::abs(angle_deg) > 0.1f) {
            Vector2 pivot{r.x + r.width * 0.5f, r.y + r.height * 0.35f};
            rlPushMatrix();
            rlTranslatef(pivot.x, pivot.y, 0.0f);
            rlRotatef(angle_deg, 0.0f, 0.0f, 1.0f);
            rlTranslatef(-pivot.x, -pivot.y, 0.0f);
        }

        // Glass interior backdrop (more translucent when lifted/tilted over other tubes).
        unsigned char glass_alpha = draining_source ? 132 : 185;
        DrawRectangleRounded({r.x, r.y, r.width, r.height}, 0.32f, 12, {25, 32, 44, glass_alpha});

        // Compute effective color units to render.
        const int base_count = static_cast<int>(f.colors.size());
        float total_units = (fill_override >= 0.0f) ? fill_override : static_cast<float>(base_count);
        total_units = std::clamp(total_units, 0.0f, static_cast<float>(cap));

        for (int i = 0; i < cap; ++i) {
            float unit_start = static_cast<float>(i);
            if (unit_start >= total_units) break;
            float frac = std::min(1.0f, total_units - unit_start);

            int color_id = 0;
            if (i < base_count) {
                color_id = f.colors[static_cast<std::size_t>(i)];
            } else if (extra_color > 0) {
                color_id = extra_color;
            }
            if (color_id <= 0) continue;

            Color c = palette_color(color_id);
            float lh = layer_h * frac;
            float ly = inner_bottom - (unit_start + frac) * layer_h;
            bool is_bottom = (i == 0);
            bool is_top = (unit_start + frac >= total_units - 0.01f);

            if (is_bottom) {
                Rectangle bot_rect{inner_x, ly, inner_w, lh + 1.0f};
                DrawRectangleRounded(bot_rect, 0.42f, 10, c);
                // Flatten upper edge of bottom rounded slice.
                if (lh > radius * 0.45f) {
                    DrawRectangleRec({inner_x, ly, inner_w, lh * 0.55f}, c);
                }
            } else {
                DrawRectangleRec({inner_x, ly, inner_w, lh + 0.8f}, c);
            }

            // Subtle lower shadow band between different adjacent colors.
            if (!is_bottom && i < base_count && f.colors[static_cast<std::size_t>(i - 1)] != color_id) {
                DrawRectangleRec({inner_x, ly + lh - 2.0f, inner_w, 2.0f}, darken(c, 0.78f));
            }

            // Top liquid meniscus highlight.
            if (is_top) {
                DrawRectangleRec({inner_x + 2.0f, ly, inner_w - 4.0f, std::min(4.0f, lh)}, brighten(c, 0.30f));
            }

            // Optional colorblind label inside full-enough layer.
            if (show_labels && lh >= 20.0f && !draining_source) {
                const char* lbl = color_symbol(color_id);
                Vector2 ts = MeasureTextEx(font, lbl, 16.0f, 0.5f);
                DrawTextEx(font, lbl,
                           {inner_x + (inner_w - ts.x) * 0.5f, ly + (lh - ts.y) * 0.5f},
                           16.0f, 0.5f, {12, 16, 22, 210});
            }
        }

        // Glass reflection highlight along left inner wall.
        DrawRectangleRounded({r.x + 8.0f, r.y + 14.0f, std::max(4.0f, r.width * 0.08f), r.height - 34.0f},
                             0.9f, 6, {255, 255, 255, 34});

        // Glass outline + rim lip.
        Color border_col = {130, 145, 168, 220};
        float border_w = 2.5f;
        if (is_selected) {
            border_col = {244, 248, 255, 255};
            border_w = 3.2f;
        } else if (is_hint_src) {
            border_col = {hint_color.r, hint_color.g, hint_color.b, 245};
            border_w = 3.0f;
        } else if (is_hint_dst) {
            border_col = {104, 211, 145, 245};
            border_w = 3.0f;
        } else if (valid_target) {
            border_col = {112, 184, 255, 235};
            border_w = 2.8f;
        } else if (is_highlighted) {
            border_col = {184, 198, 220, 240};
            border_w = 2.8f;
        }

        DrawRectangleRoundedLinesEx({r.x, r.y, r.width, r.height}, 0.32f, 12, border_w, border_col);

        // Clean top rim lip.
        Rectangle rim{r.x - 4.0f, r.y - 6.0f, r.width + 8.0f, 8.0f};
        DrawRectangleRounded(rim, 0.7f, 8, {40, 50, 66, 255});
        DrawRectangleRoundedLinesEx(rim, 0.7f, 8, 1.8f, border_col);

        // Completed flask check badge right below rim.
        if (f.is_done() && !f.colors.empty() && !draining_source) {
            Vector2 center{r.x + r.width * 0.5f, r.y - 16.0f};
            DrawCircleV(center, 8.5f, {66, 198, 134, 245});
            DrawLineEx({center.x - 3.5f, center.y + 0.3f}, {center.x - 0.8f, center.y + 3.0f}, 2.0f, {15, 23, 30, 255});
            DrawLineEx({center.x - 0.8f, center.y + 3.0f}, {center.x + 4.0f, center.y - 2.6f}, 2.0f, {15, 23, 30, 255});
        }

        if (std::abs(angle_deg) > 0.1f) {
            rlPopMatrix();
        }
    }
};
