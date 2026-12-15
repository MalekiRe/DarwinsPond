// Pelagic Observatory 2.0 — Core Cairo UI, Responsive Layout, HUD & Public C FFI
//
// Owns:
//   - Shared state `g_ui` and core drawing/layout primitives declared in `pelagic_ui_internal.h`
//   - Top status bar (formatted d/h/m clock, diet spectrum, 9 observatory pills + hover tooltips)
//   - Bottom interactive dock (Play/Pause, continuous speed slider + 4 speed presets, 8 tools,
//     6 overlays, Save/Rewind/Forward)
//   - Live Evolution Charts Card (Diet Spectrum & Trait Evolution)
//   - Interactive Toroidal Minimap / Ocean Radar (160x96 ARGB32 + wrapped camera viewport)
//   - Top-5 Living Species Leaderboard HUD (with live modular anatomy thumbnails)
//   - Floating Live Creature Hover Tag, Color-Coded Tool Brush Feedback (Stir vector, Sculpt hint,
//     Mutagen radiation, Grab reticle), Toast Banner & Global Floating Tooltip
//   - Dispatch to Inspector (`pelagic_ui_inspect.c`), Tree of Life (`pelagic_ui_tree.c`),
//     and Lab / Designer / Zoo / Runs / Help modals (`pelagic_ui_modals.c`)

#include "pelagic_ui_internal.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

PelagicUiState g_ui;

// =========================================================================
// SHARED DRAWING & GEOMETRY PRIMITIVES (declared in pelagic_ui_internal.h)
// =========================================================================

int pt_in(Rect r, double mx, double my) {
    return mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h;
}

void rounded_rect(cairo_t* cr, double x, double y, double w, double h, double r) {
    if (w < 0.0) w = 0.0;
    if (h < 0.0) h = 0.0;
    if (r > w * 0.5) r = w * 0.5;
    if (r > h * 0.5) r = h * 0.5;
    if (r < 0.0) r = 0.0;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI * 0.5, 0.0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0.0, M_PI * 0.5);
    cairo_arc(cr, x + r, y + h - r, r, M_PI * 0.5, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, M_PI * 1.5);
    cairo_close_path(cr);
}

void draw_glass_panel(cairo_t* cr, Rect r, double rad, double alpha) {
    rounded_rect(cr, r.x - 1.5, r.y + 2.0, r.w + 3.0, r.h + 3.0, rad + 1.5);
    cairo_set_source_rgba(cr, 0.01, 0.03, 0.06, 0.44);
    cairo_fill(cr);

    rounded_rect(cr, r.x, r.y, r.w, r.h, rad);
    cairo_pattern_t* bg = cairo_pattern_create_linear(r.x, r.y, r.x, r.y + r.h);
    cairo_pattern_add_color_stop_rgba(bg, 0.0, 0.055, 0.115, 0.195, alpha);
    cairo_pattern_add_color_stop_rgba(bg, 1.0, 0.025, 0.062, 0.115, fmin(0.98, alpha + 0.06));
    cairo_set_source(cr, bg);
    cairo_fill_preserve(cr);
    cairo_pattern_destroy(bg);

    cairo_set_line_width(cr, 1.15);
    cairo_set_source_rgba(cr, 0.36, 0.84, 1.0, 0.30);
    cairo_stroke(cr);
}

void draw_pill_btn(
    cairo_t* cr, Rect r, const char* label,
    int active, int hovered, double cr_r, double cr_g, double cr_b, double font_sz
) {
    double rad = fmin(8.0, r.h * 0.42);
    rounded_rect(cr, r.x, r.y, r.w, r.h, rad);
    if (active) {
        cairo_set_source_rgba(cr, cr_r, cr_g, cr_b, hovered ? 0.34 : 0.27);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 1.3);
        cairo_set_source_rgba(cr, cr_r, cr_g, cr_b, 0.90);
        cairo_stroke(cr);
    } else if (hovered) {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.13);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 1.0);
        cairo_set_source_rgba(cr, 0.65, 0.90, 1.0, 0.40);
        cairo_stroke(cr);
    } else {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.045);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.9);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12);
        cairo_stroke(cr);
    }

    if (!label || !label[0]) return;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL,
                           active ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, font_sz);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, label, &ext);
    if (active) cairo_set_source_rgba(cr, 0.96, 0.99, 1.0, 0.98);
    else        cairo_set_source_rgba(cr, 0.78, 0.88, 0.96, hovered ? 0.98 : 0.86);
    cairo_move_to(cr, r.x + (r.w - ext.width) * 0.5 - ext.x_bearing,
                      r.y + (r.h - ext.height) * 0.5 - ext.y_bearing);
    cairo_show_text(cr, label);
}

void draw_meter(cairo_t* cr, double x, double y, double w, const char* label, float frac,
                double r, double g, double b) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.2);
    cairo_set_source_rgba(cr, 0.78, 0.88, 0.96, 0.92);
    cairo_move_to(cr, x, y + 10.0);
    cairo_show_text(cr, label);

    double bx = x + 64.0;
    double bw = fmax(24.0, w - 102.0);
    rounded_rect(cr, bx, y + 2.0, bw, 9.0, 4.5);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
    cairo_fill(cr);

    if (frac > 0.01f) {
        rounded_rect(cr, bx, y + 2.0, fmax(6.0, bw * (double)frac), 9.0, 4.5);
        cairo_set_source_rgba(cr, r, g, b, 0.92);
        cairo_fill(cr);
    }

    char pct[16];
    snprintf(pct, sizeof(pct), "%d%%", (int)(frac * 100.0f + 0.5f));
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.2);
    cairo_set_source_rgba(cr, 0.72, 0.84, 0.94, 0.88);
    cairo_move_to(cr, bx + bw + 8.0, y + 10.0);
    cairo_show_text(cr, pct);
}

void set_tooltip_if_hovered(Rect r, const char* tip) {
    if (!tip || !tip[0]) return;
    if (pt_in(r, (double)g_ui.mouse_x, (double)g_ui.mouse_y)) {
        snprintf(g_ui.tooltip, sizeof(g_ui.tooltip), "%s", tip);
    }
}

double slider_t_from_x(Rect r, double mx) {
    double x0 = r.x + 8.0;
    double x1 = r.x + r.w - 8.0;
    double denom = x1 - x0;
    if (denom < 1.0) return 0.0;
    double t = (mx - x0) / denom;
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    return t;
}

// =========================================================================
// RESPONSIVE, COLLISION-FREE LAYOUT (1440x864 -> 4K)
// =========================================================================

UiLayout compute_layout(double W, double H) {
    UiLayout L;
    memset(&L, 0, sizeof(L));

    // ---- 1. Top Status Bar (11 Observatory Pills + Left Telemetry) ----
    double tb_w = fmin(W - 24.0, 1416.0);
    L.top_bar = (Rect){ (W - tb_w) * 0.5, 10.0, tb_w, 40.0 };
    double rx = L.top_bar.x + L.top_bar.w - 8.0;
    double by = L.top_bar.y + 6.0;
    double bh = 28.0;
    double bgap = 4.0;
    L.btn_hide    = (Rect){ rx - 42.0, by, 42.0, bh }; rx -= 42.0 + bgap;
    L.btn_help    = (Rect){ rx - 54.0, by, 54.0, bh }; rx -= 54.0 + bgap;
    L.btn_fullscr = (Rect){ rx - 40.0, by, 40.0, bh }; rx -= 40.0 + bgap;
    L.btn_plast   = (Rect){ rx - 60.0, by, 60.0, bh }; rx -= 60.0 + bgap;
    L.btn_charts  = (Rect){ rx - 50.0, by, 50.0, bh }; rx -= 50.0 + bgap;
    L.btn_hall    = (Rect){ rx - 46.0, by, 46.0, bh }; rx -= 46.0 + bgap;
    L.btn_runs    = (Rect){ rx - 58.0, by, 58.0, bh }; rx -= 58.0 + bgap;
    L.btn_design  = (Rect){ rx - 66.0, by, 66.0, bh }; rx -= 66.0 + bgap;
    L.btn_tree    = (Rect){ rx - 56.0, by, 56.0, bh }; rx -= 56.0 + bgap;
    L.btn_lab     = (Rect){ rx - 52.0, by, 52.0, bh }; rx -= 52.0 + bgap;
    L.btn_menu    = (Rect){ rx - 48.0, by, 48.0, bh };

    // ---- 2. Bottom Interactive Dock (Play + Speed + 4 Presets + 8 Tools + 6 Overlays + Save/<</>>) ----
    double dk_w = fmin(W - 20.0, 1368.0);
    double dk_h = 56.0;
    L.dock = (Rect){ (W - dk_w) * 0.5, H - dk_h - 10.0, dk_w, dk_h };

    // Scale variable-width groups gently on narrower windows so all 8 tools + 6 overlays always fit
    double base_var = 182.0 + 530.0 + 368.0; // slider + 8 tools + 6 overlays
    double fixed_w  = 52.0 + 12.0 + 40.0 + 32.0 + 148.0; // pads, play, gaps, dividers, right buttons
    double sc = (dk_w - fixed_w) / base_var;
    if (sc > 1.0) sc = 1.0;
    if (sc < 0.62) sc = 0.62;

    double dx = L.dock.x + 10.0;
    double dy = L.dock.y + 11.0;
    L.btn_play = (Rect){ dx, L.dock.y + 10.0, 34.0, 36.0 };
    dx += 42.0;

    double s_w = 182.0 * sc;
    L.slider_track = (Rect){ dx, L.dock.y + 3.0, s_w, 28.0 };
    double sp_gap = 3.0;
    double sp_w = (s_w - sp_gap * 3.0) * 0.25;
    for (int i = 0; i < 4; i++) {
        L.btn_spd[i] = (Rect){ dx + (sp_w + sp_gap) * (double)i, L.dock.y + 33.0, sp_w, 18.0 };
    }
    dx += s_w + 12.0;

    const double base_tw[8] = { 78.0, 58.0, 64.0, 60.0, 70.0, 68.0, 72.0, 60.0 };
    for (int i = 0; i < 8; i++) {
        double w = base_tw[i] * sc;
        L.btn_tool[i] = (Rect){ dx, dy, w, 34.0 };
        dx += w + 4.0;
    }
    dx += 8.0;

    const double base_ow[6] = { 60.0, 68.0, 54.0, 58.0, 68.0, 60.0 };
    for (int i = 0; i < 6; i++) {
        double w = base_ow[i] * sc;
        L.btn_ov[i] = (Rect){ dx, dy, w, 34.0 };
        dx += w + 4.0;
    }

    double drx = L.dock.x + L.dock.w - 10.0;
    L.btn_f10 = (Rect){ drx - 36.0, dy, 36.0, 34.0 }; drx -= 40.0;
    L.btn_f9  = (Rect){ drx - 36.0, dy, 36.0, 34.0 }; drx -= 40.0;
    L.btn_f5  = (Rect){ drx - 58.0, dy, 58.0, 34.0 };

    // ---- 3. Lab Settings & Sandbox Drawer (top-left below top bar; collapsible pill!) ----
    if (g_ui.min_lab) {
        L.lab_card    = (Rect){ 14.0, 60.0, 164.0, 28.0 };
        L.btn_lab_min = L.lab_card;
    } else {
        double lab_w = 336.0;
        double spitch = (H >= 800.0) ? 31.0 : 29.0;
        double lab_x = 14.0;
        double lab_y = 60.0;
        double lx = lab_x + 14.0;
        double ly = lab_y + 34.0;
        double lw = lab_w - 28.0;
        for (int i = 0; i < 6; i++) {
            L.lab_slider[i] = (Rect){ lx, ly, lw, 29.0 };
            ly += spitch;
        }
        ly += 4.0;
        double bw2 = (lw - 8.0) * 0.5;
        double bw3 = (lw - 12.0) / 3.0;
        L.btn_vsync = (Rect){ lx,            ly, bw2, 24.0 };
        L.btn_caust = (Rect){ lx + bw2 + 8.0, ly, bw2, 24.0 };
        ly += 44.0; // space for Simulation Rules section header (3x3 grid of all 9 rules)
        for (int i = 0; i < 9; i++) {
            int col = i % 3;
            int row = i / 3;
            L.btn_lab_flag[i] = (Rect){ lx + (bw3 + 6.0) * (double)col, ly + (double)row * 28.0, bw3, 24.0 };
        }
        ly += 84.0 + 20.0; // space for World Events header
        L.btn_ev_bloom = (Rect){ lx,            ly, bw2, 24.0 };
        L.btn_ev_cull  = (Rect){ lx + bw2 + 8.0, ly, bw2, 24.0 };
        ly += 29.0;
        L.btn_ev_preds = (Rect){ lx,            ly, bw2, 24.0 };
        L.btn_ev_herbs = (Rect){ lx + bw2 + 8.0, ly, bw2, 24.0 };
        ly += 44.0; // space for New Scenario header (4 equal world-size pills)
        double bw4 = (lw - 12.0) * 0.25;
        for (int i = 0; i < 4; i++) {
            L.btn_wsize[i] = (Rect){ lx + (bw4 + 4.0) * (double)i, ly, bw4, 24.0 };
        }
        ly += 29.0;
        for (int i = 0; i < 3; i++) {
            L.btn_wstyle[i] = (Rect){ lx + (bw3 + 6.0) * (double)i, ly, bw3, 24.0 };
        }
        ly += 32.0;
        L.btn_lab_reset = (Rect){ lx,            ly, bw2, 26.0 };
        L.btn_new_ocean = (Rect){ lx + bw2 + 8.0, ly, bw2, 26.0 };
        double lab_h = (ly + 26.0 + 24.0) - lab_y;
        L.lab_card    = (Rect){ lab_x, lab_y, lab_w, lab_h };
        L.btn_lab_min = (Rect){ lab_x + lab_w - 30.0, lab_y + 7.0, 22.0, 19.0 };
    }

    // ---- 4. Live Evolution Charts Card (Minimizable Pill / Corner Card / Full Analytical Viewport) ----
    if (g_ui.min_charts) {
        double ch_w = 174.0;
        double ch_h = 28.0;
        double ch_y = L.dock.y - ch_h - 10.0;
        double ch_x = (g_ui.show_lab && !g_ui.min_lab && ch_y < L.lab_card.y + L.lab_card.h + 10.0)
                      ? (L.lab_card.x + L.lab_card.w + 10.0) : 14.0;
        L.charts_card    = (Rect){ ch_x, ch_y, ch_w, ch_h };
        L.btn_charts_min = L.charts_card;
    } else if (g_ui.max_pane == 1) {
        double ch_w = fmin(W - 80.0, 1180.0);
        double ch_h = fmin(H - 140.0, 640.0);
        double ch_x = (W - ch_w) * 0.5;
        double ch_y = (H - ch_h) * 0.5;
        L.charts_card       = (Rect){ ch_x, ch_y, ch_w, ch_h };
        L.btn_charts_max    = (Rect){ ch_x + ch_w - 30.0,        ch_y + 9.0, 22.0, 20.0 };
        L.btn_charts_min    = (Rect){ L.btn_charts_max.x - 26.0, ch_y + 9.0, 22.0, 20.0 };
        L.btn_chart_mode[0] = (Rect){ ch_x + 18.0, ch_y + 8.0, 68.0, 22.0 };
        L.btn_chart_mode[1] = (Rect){ ch_x + 92.0, ch_y + 8.0, 94.0, 22.0 };
        if (g_ui.chart_mode == 1) {
            double ax = ch_x + 202.0;
            L.btn_niche_axis[0] = (Rect){ ax,         ch_y + 8.0, 108.0, 22.0 };
            L.btn_niche_axis[1] = (Rect){ ax + 114.0, ch_y + 8.0, 118.0, 22.0 };
            L.btn_niche_axis[2] = (Rect){ ax + 238.0, ch_y + 8.0, 102.0, 22.0 };
        }
    } else {
        double ch_w = 396.0;
        double ch_h = (H >= 760.0) ? 314.0 : 292.0;
        double ch_y = L.dock.y - ch_h - 10.0;
        double ch_x = (g_ui.show_lab && !g_ui.min_lab && ch_y < L.lab_card.y + L.lab_card.h + 10.0)
                      ? (L.lab_card.x + L.lab_card.w + 10.0) : 14.0;
        L.charts_card       = (Rect){ ch_x, ch_y, ch_w, ch_h };
        L.btn_charts_max    = (Rect){ ch_x + ch_w - 28.0,        ch_y + 7.0, 21.0, 19.0 };
        L.btn_charts_min    = (Rect){ L.btn_charts_max.x - 24.0, ch_y + 7.0, 21.0, 19.0 };
        L.btn_chart_mode[0] = (Rect){ ch_x + 14.0, ch_y + 7.0, 56.0, 19.0 };
        L.btn_chart_mode[1] = (Rect){ ch_x + 74.0, ch_y + 7.0, 82.0, 19.0 };
        if (g_ui.chart_mode == 1) {
            double ay = ch_y + 30.0;
            double aw = (ch_w - 28.0 - 10.0) / 3.0;
            for (int i = 0; i < 3; i++) {
                L.btn_niche_axis[i] = (Rect){ ch_x + 14.0 + (aw + 5.0) * (double)i, ay, aw, 19.0 };
            }
        }
    }

    // ---- 5. Minimap / Ocean Radar Card (176x128 bottom-right above dock, or 132x28 pill) ----
    int ins_exp = (g_ui.max_pane == 2);
    double ins_w_est = ins_exp ? fmin(W - 48.0, 560.0) : 344.0;
    int shift_mm_left = (g_ui.has_selected && !g_ui.min_inspect && !ins_exp
                         && !g_ui.min_minimap && H < 820.0);
    if (g_ui.min_minimap) {
        double mm_w = 132.0;
        double mm_h = 28.0;
        L.minimap_card    = (Rect){ W - mm_w - 14.0, L.dock.y - mm_h - 10.0, mm_w, mm_h };
        L.btn_minimap_min = L.minimap_card;
    } else {
        double mm_w = 176.0;
        double mm_h = 128.0;
        double mm_x = shift_mm_left ? (W - ins_w_est - 14.0 - mm_w - 10.0) : (W - mm_w - 14.0);
        if (mm_x < 14.0) mm_x = 14.0;
        double mm_y = L.dock.y - mm_h - 10.0;
        L.minimap_card    = (Rect){ mm_x, mm_y, mm_w, mm_h };
        L.btn_minimap_min = (Rect){ mm_x + mm_w - 26.0, mm_y + 4.0, 19.0, 17.0 };
        L.minimap_img     = (Rect){ mm_x + 8.0, mm_y + 24.0, (double)MINIMAP_W, (double)MINIMAP_H };
    }

    // ---- 6. Creature Inspector Card (Minimizable Pill / Standard / Expanded Museum-Grade) ----
    if (g_ui.min_inspect) {
        L.inspect_card = (Rect){ W - 210.0 - 14.0, 60.0, 210.0, 28.0 };
        L.btn_ins_min  = L.inspect_card;
    } else {
        double ins_w = ins_w_est;
        double max_ins_bottom = (g_ui.show_minimap && !ins_exp && !shift_mm_left)
                                ? (L.minimap_card.y - 10.0)
                                : (L.dock.y - 10.0);
        double ins_h = ins_exp
                       ? fmin(fmin(H - 136.0, 760.0), fmax(440.0, L.dock.y - 70.0))
                       : fmin(660.0, fmax(420.0, max_ins_bottom - 60.0));
        L.inspect_card  = (Rect){ W - ins_w - 14.0, 60.0, ins_w, ins_h };
        double ins_rx   = L.inspect_card.x + L.inspect_card.w - 10.0;
        double ins_hy   = L.inspect_card.y + 10.0;
        double fw       = ins_exp ? 72.0 : 58.0;
        double cw       = ins_exp ? 62.0 : 46.0;
        L.btn_close_ins = (Rect){ ins_rx - 22.0,                  ins_hy, 22.0, 21.0 };
        L.btn_ins_max   = (Rect){ L.btn_close_ins.x - 25.0,       ins_hy, 22.0, 21.0 };
        L.btn_ins_min   = (Rect){ L.btn_ins_max.x - 25.0,         ins_hy, 22.0, 21.0 };
        L.btn_follow    = (Rect){ L.btn_ins_min.x - fw - 4.0,     ins_hy, fw,   21.0 };
        L.btn_autochild = (Rect){ L.btn_follow.x - cw - 4.0,      ins_hy, cw,   21.0 };

        double ix = L.inspect_card.x + 12.0;
        double iw = L.inspect_card.w - 24.0;
        double ins_row2_y = L.inspect_card.y + L.inspect_card.h - 34.0;
        double ins_row1_y = ins_row2_y - 30.0;
        double iw2 = (iw - 6.0) * 0.5;
        L.btn_ins_tree  = (Rect){ ix, ins_row1_y, iw2, 24.0 };
        L.btn_ins_zoo   = (Rect){ ix + iw2 + 6.0, ins_row1_y, iw2, 24.0 };
        double iw4 = (iw - 15.0) * 0.25;
        L.btn_ins_clone = (Rect){ ix,                     ins_row2_y, iw4, 24.0 };
        L.btn_ins_mut   = (Rect){ ix + (iw4 + 5.0) * 1.0, ins_row2_y, iw4, 24.0 };
        L.btn_ins_feed  = (Rect){ ix + (iw4 + 5.0) * 2.0, ins_row2_y, iw4, 24.0 };
        L.btn_ins_kill  = (Rect){ ix + (iw4 + 5.0) * 3.0, ins_row2_y, iw4, 24.0 };
    }

    // ---- 7. Top-5 Living Species Leaderboard Card (220x152 or 176x28 pill, zero overlap) ----
    if (g_ui.min_leaders) {
        double ld_w = 176.0;
        double ld_h = 28.0;
        double ld_x = W - ld_w - 14.0;
        double ld_y = g_ui.show_minimap ? (L.minimap_card.y - ld_h - 8.0) : (L.dock.y - ld_h - 10.0);
        if (g_ui.has_selected && !g_ui.min_inspect && ld_y < L.inspect_card.y + L.inspect_card.h + 10.0) {
            double lim_x = g_ui.show_minimap ? fmin(L.inspect_card.x, L.minimap_card.x) : L.inspect_card.x;
            ld_x = lim_x - ld_w - 10.0;
            ld_y = L.dock.y - ld_h - 10.0;
            if (ld_x < 14.0) ld_x = 14.0;
        }
        L.leaders_card    = (Rect){ ld_x, ld_y, ld_w, ld_h };
        L.btn_leaders_min = L.leaders_card;
    } else {
        double ld_w = 220.0;
        double ld_h = 152.0;
        double ld_x = W - ld_w - 14.0;
        double ld_y = g_ui.show_minimap ? (L.minimap_card.y - ld_h - 10.0) : (L.dock.y - ld_h - 10.0);
        if (g_ui.has_selected && !g_ui.min_inspect && ld_y < L.inspect_card.y + L.inspect_card.h + 10.0) {
            ld_x = L.inspect_card.x - ld_w - 10.0;
            ld_y = L.dock.y - ld_h - 10.0;
            if (g_ui.show_minimap && ld_x + ld_w > L.minimap_card.x - 10.0) {
                ld_x = L.minimap_card.x - ld_w - 10.0;
            }
            if (ld_x < 14.0) ld_x = 14.0;
        }
        L.leaders_card    = (Rect){ ld_x, ld_y, ld_w, ld_h };
        L.btn_leaders_min = (Rect){ ld_x + ld_w - 26.0, ld_y + 4.0, 19.0, 18.0 };
        for (int i = 0; i < 5; i++) {
            L.leader_row[i] = (Rect){ ld_x + 8.0, ld_y + 26.0 + (double)i * 24.0, ld_w - 16.0, 22.0 };
        }
    }

    // ---- 7b. Ocean Hall of Fame Floating Card (256x206 or 156x28 pill, zero overlap with Lab or Charts) ----
    {
        double hl_w = g_ui.min_hall ? 156.0 : 256.0;
        double hl_h = g_ui.min_hall ? 28.0  : 206.0;
        double hl_x = 14.0;
        double hl_y = L.dock.y - hl_h - 10.0;
        double right_lim = g_ui.show_leaders ? (L.leaders_card.x - 10.0)
                         : (g_ui.show_minimap ? (L.minimap_card.x - 10.0) : (W - 14.0));
        if (g_ui.show_charts && g_ui.min_charts && g_ui.max_pane != 1) {
            // Stack cleanly above the minimized Charts pill; shift beside Lab drawer if Lab would overlap
            hl_x = L.charts_card.x;
            hl_y = L.charts_card.y - hl_h - 10.0;
            if (g_ui.show_lab && !g_ui.min_lab
                && hl_x < L.lab_card.x + L.lab_card.w + 10.0
                && hl_y < L.lab_card.y + L.lab_card.h + 10.0) {
                hl_x = L.lab_card.x + L.lab_card.w + 10.0;
                hl_y = L.dock.y - hl_h - 10.0;
                if (hl_x < L.charts_card.x + L.charts_card.w + 10.0) {
                    hl_y = L.charts_card.y - hl_h - 10.0;
                }
            }
            if (hl_y < 60.0) hl_y = 60.0;
        } else if (g_ui.show_charts && g_ui.max_pane != 1) {
            hl_x = L.charts_card.x + L.charts_card.w + 10.0;
            if (hl_x + hl_w > right_lim) {
                hl_x = L.charts_card.x;
                hl_y = L.charts_card.y - hl_h - 10.0;
                if (g_ui.show_lab && !g_ui.min_lab
                    && hl_x < L.lab_card.x + L.lab_card.w + 10.0
                    && hl_y < L.lab_card.y + L.lab_card.h + 10.0) {
                    hl_x = L.lab_card.x + L.lab_card.w + 10.0;
                }
                if (hl_y < 60.0) hl_y = 60.0;
            }
        } else if (g_ui.show_lab && !g_ui.min_lab && hl_y < L.lab_card.y + L.lab_card.h + 10.0) {
            hl_x = L.lab_card.x + L.lab_card.w + 10.0;
        }
        L.hall_card = (Rect){ hl_x, hl_y, hl_w, hl_h };
        if (g_ui.min_hall) {
            L.btn_hall_min = L.hall_card;
        } else {
            L.btn_hall_min = (Rect){ hl_x + hl_w - 26.0, hl_y + 4.0, 19.0, 18.0 };
            for (int i = 0; i < HALL_COUNT; i++) {
                L.hall_row[i] = (Rect){ hl_x + 8.0, hl_y + 28.0 + (double)i * 28.5, hl_w - 16.0, 26.0 };
            }
        }
    }

    // ---- 8. Help Modal (centered) ----
    double hw = fmin(W - 60.0, 920.0);
    double hh = fmin(H - 100.0, 620.0);
    L.help_card = (Rect){ (W - hw) * 0.5, (H - hh) * 0.5, hw, hh };

    // ---- 9. Phylogenetic Tree of Life 3.0 Modal (centered, zero-overlap 2-row header) ----
    double tw_m = fmin(W - 36.0, 1380.0);
    double th_m = fmin(H - 76.0, 770.0);
    L.tree_card = (Rect){ (W - tw_m) * 0.5, (H - th_m) * 0.5, tw_m, th_m };
    double tpad = 16.0;
    double side_w = fmin(436.0, fmax(368.0, tw_m * 0.33));
    double plot_w = fmax(300.0, tw_m - side_w - 48.0);
    L.tree_plot = (Rect){ L.tree_card.x + tpad, L.tree_card.y + 78.0, plot_w, fmax(220.0, th_m - 94.0) };
    L.tree_side = (Rect){ L.tree_plot.x + L.tree_plot.w + tpad, L.tree_card.y + 44.0, side_w, fmax(260.0, th_m - 60.0) };

    // Row 1 (y = tree_card.y + 12): [Tree] [Muller] [Spindle] [Food Web] segmented view tabs + [Close]
    double r1_y = L.tree_card.y + 12.0;
    double trx  = L.tree_card.x + tw_m - tpad;
    L.btn_tree_close   = (Rect){ trx - 60.0, r1_y, 60.0, 26.0 }; trx -= 70.0;
    L.btn_tree_view[3] = (Rect){ trx - 80.0, r1_y, 80.0, 26.0 }; trx -= 84.0;
    L.btn_tree_view[2] = (Rect){ trx - 70.0, r1_y, 70.0, 26.0 }; trx -= 74.0;
    L.btn_tree_view[1] = (Rect){ trx - 68.0, r1_y, 68.0, 26.0 }; trx -= 72.0;
    L.btn_tree_view[0] = (Rect){ trx - 60.0, r1_y, 60.0, 26.0 };

    // Row 2 (y = tree_card.y + 44, strictly aligned above tree_plot): Filter, Color, TimeScale, %Bar + [-][+][Fit][PNG]
    double r2_y = L.tree_card.y + 44.0;
    double zrx  = L.tree_plot.x + L.tree_plot.w;
    L.btn_tree_export_png = (Rect){ zrx - 48.0, r2_y, 48.0, 26.0 }; zrx -= 52.0;
    L.btn_tree_reset_view = (Rect){ zrx - 42.0, r2_y, 42.0, 26.0 }; zrx -= 46.0;
    L.btn_tree_zoom_in    = (Rect){ zrx - 26.0, r2_y, 26.0, 26.0 }; zrx -= 30.0;
    L.btn_tree_zoom_out   = (Rect){ zrx - 26.0, r2_y, 26.0, 26.0 }; zrx -= 34.0;

    double avail_r2 = fmax(220.0, zrx - L.tree_plot.x);
    double r2_sc = avail_r2 / 476.0;
    if (r2_sc > 1.0) r2_sc = 1.0;
    double r2x = L.tree_plot.x;
    double wf = 134.0 * r2_sc;
    double wc = 124.0 * r2_sc;
    double ws = 106.0 * r2_sc;
    double wm = 92.0  * r2_sc;
    double r2g = 6.0 * r2_sc;
    L.btn_tree_filter      = (Rect){ r2x, r2_y, wf, 26.0 }; r2x += wf + r2g;
    L.btn_tree_color       = (Rect){ r2x, r2_y, wc, 26.0 }; r2x += wc + r2g;
    L.btn_tree_scale       = (Rect){ r2x, r2_y, ws, 26.0 }; r2x += ws + r2g;
    L.btn_tree_muller_norm = (Rect){ r2x, r2_y, wm, 26.0 };

    // Inside L.tree_side: Morph scrubber, Range Map, and 2-row Bottom Action Bar
    double tsx = L.tree_side.x + 12.0;
    double tsw = L.tree_side.w - 24.0;

    // Ancestor-Chain Morph Playback controls (directly below chain strip at tree_side.y + 98)
    L.btn_tree_morph_play = (Rect){ tsx, L.tree_side.y + 98.0, 68.0, 22.0 };
    L.tree_morph_track    = (Rect){ tsx + 74.0, L.tree_side.y + 98.0, fmax(80.0, tsw - 74.0), 22.0 };

    // Bottom 2-row action bar inside L.tree_side
    double side_bot = L.tree_side.y + L.tree_side.h;
    double act_r2_y = side_bot - 36.0;
    double act_r1_y = act_r2_y - 32.0;
    double tbw3 = (tsw - 12.0) / 3.0;
    L.btn_tree_cmp    = (Rect){ tsx,                      act_r1_y, tbw3, 26.0 };
    L.btn_tree_locate = (Rect){ tsx + tbw3 + 6.0,         act_r1_y, tbw3, 26.0 };
    L.btn_tree_hilite = (Rect){ tsx + (tbw3 + 6.0) * 2.0, act_r1_y, tbw3, 26.0 };

    double tbw2 = (tsw - 8.0) * 0.5;
    L.btn_tree_resurrect = (Rect){ tsx,              act_r2_y, tbw2, 26.0 };
    L.btn_tree_zoo       = (Rect){ tsx + tbw2 + 8.0, act_r2_y, tbw2, 26.0 };

    // Mini 20x12 Species-Range Biogeography Heatmap (cleanly above Row 1 actions)
    double rmap_h = fmin(138.0, fmax(76.0, L.tree_side.h * 0.195));
    double rmap_y = act_r1_y - 10.0 - rmap_h;
    L.tree_range_map = (Rect){ tsx, rmap_y, tsw, rmap_h };

    // ---- 10. Modular Creature Designer & Specimen Zoo Modal (centered) ----
    double dw = fmin(W - 48.0, 1180.0);
    double dh = fmin(H - 86.0, 680.0);
    L.design_card = (Rect){ (W - dw) * 0.5, (H - dh) * 0.5, dw, dh };
    double d_hy = L.design_card.y + 14.0;
    L.btn_design_close = (Rect){ L.design_card.x + dw - 80.0,     d_hy, 64.0,  28.0 };
    L.btn_design_reset = (Rect){ L.btn_design_close.x - 94.0,     d_hy, 86.0,  28.0 };
    L.btn_design_spawn = (Rect){ L.btn_design_reset.x - 146.0,    d_hy, 138.0, 28.0 };

    double d_by = L.design_card.y + 56.0;
    double d_bh = dh - 72.0;
    double d_pad = 16.0;
    double d_inner = dw - d_pad * 4.0;
    double prev_w = d_inner * 0.34;
    double edit_w = d_inner * 0.36;
    double zoo_w  = d_inner - prev_w - edit_w;

    double ex = L.design_card.x + d_pad + prev_w + d_pad;
    double nw = (edit_w - 18.0) * 0.25;
    for (int i = 0; i < 8; i++) {
        int col = i % 4;
        int row = i / 4;
        L.btn_design_node[i] = (Rect){ ex + (nw + 6.0) * (double)col, d_by + 20.0 + (double)row * 30.0, nw, 25.0 };
    }
    double e3 = (edit_w - 12.0) / 3.0;
    L.btn_design_add = (Rect){ ex,                  d_by + 83.0, e3, 24.0 };
    L.btn_design_del = (Rect){ ex + e3 + 6.0,       d_by + 83.0, e3, 24.0 };
    L.btn_design_sym = (Rect){ ex + (e3 + 6.0) * 2.0, d_by + 83.0, e3, 24.0 };

    L.btn_design_par_prev = (Rect){ ex,                d_by + 113.0, 42.0, 24.0 };
    L.btn_design_par_next = (Rect){ ex + edit_w - 42.0, d_by + 113.0, 42.0, 24.0 };

    // 7 Tissues: Row 1 has 4 pills (Muscle, Digest, Armor, Sensor), Row 2 has 3 pills (Storage, Venom, Brood)
    double e4 = (edit_w - 18.0) * 0.25;
    for (int i = 0; i < 4; i++) {
        L.btn_design_tis[i] = (Rect){ ex + (e4 + 6.0) * (double)i, d_by + 147.0, e4, 25.0 };
    }
    for (int i = 4; i < TREE_TISSUE_COUNT; i++) {
        L.btn_design_tis[i] = (Rect){ ex + (e3 + 6.0) * (double)(i - 4), d_by + 177.0, e3, 25.0 };
    }

    // 4 Body/Diet Sliders (0..3) + Section Header + 3 Life-History & Evolvability Sliders (4..6)
    double s_pitch = (d_bh >= 590.0) ? 40.0 : ((d_bh >= 530.0) ? 37.0 : 34.0);
    double s_h     = (d_bh >= 590.0) ? 33.0 : ((d_bh >= 530.0) ? 31.0 : 29.0);
    double s0_y    = d_by + 214.0;
    for (int i = 0; i < 4; i++) {
        L.design_slider[i] = (Rect){ ex, s0_y + (double)i * s_pitch, edit_w, s_h };
    }
    double s4_y = s0_y + 3.0 * s_pitch + s_h + 32.0;
    for (int i = 0; i < 3; i++) {
        L.design_slider[4 + i] = (Rect){ ex, s4_y + (double)i * s_pitch, edit_w, s_h };
    }

    double zx = ex + edit_w + d_pad;
    L.zoo_list_rect = (Rect){ zx, d_by + 24.0, zoo_w, fmax(120.0, d_bh - 72.0) };
    double zby = L.zoo_list_rect.y + L.zoo_list_rect.h + 10.0;
    double z_sp_w = (zoo_w - 8.0) * 0.62;
    L.btn_zoo_spawn = (Rect){ zx, zby, z_sp_w, 30.0 };
    L.btn_zoo_del   = (Rect){ zx + z_sp_w + 8.0, zby, zoo_w - z_sp_w - 8.0, 30.0 };

    // ---- 11. Runs & Milestones Manager Modal (centered) ----
    double rw = fmin(W - 48.0, 1120.0);
    double rh = fmin(H - 86.0, 640.0);
    L.runs_card = (Rect){ (W - rw) * 0.5, (H - rh) * 0.5, rw, rh };
    double r_hy = L.runs_card.y + 14.0;
    L.btn_runs_close = (Rect){ L.runs_card.x + rw - 80.0,    r_hy, 64.0,  28.0 };
    L.btn_runs_csv   = (Rect){ L.btn_runs_close.x - 118.0,   r_hy, 110.0, 28.0 };
    L.btn_runs_fork  = (Rect){ L.btn_runs_csv.x - 126.0,     r_hy, 118.0, 28.0 };

    double r_col_w = (rw - 48.0) * 0.5;
    double r_ly = L.runs_card.y + 76.0;
    double r_lh = rh - 92.0;
    L.runs_list_rect   = (Rect){ L.runs_card.x + 16.0, r_ly, r_col_w, r_lh };
    L.events_list_rect = (Rect){ L.runs_card.x + 32.0 + r_col_w, r_ly, r_col_w, r_lh };

    // ---- 12. Pelagic 3.0 Start / Scenario Setup Menu Modal (centered) ----
    double sw_m = fmin(W - 48.0, 1140.0);
    double sh_m = fmin(H - 80.0, 670.0);
    L.start_card      = (Rect){ (W - sw_m) * 0.5, (H - sh_m) * 0.5, sw_m, sh_m };
    L.btn_start_close = (Rect){ L.start_card.x + sw_m - 82.0, L.start_card.y + 16.0, 66.0, 28.0 };

    double s_pad = 20.0;
    double s_top = L.start_card.y + 68.0;
    double s_ch  = sh_m - 86.0;
    double sl_x  = L.start_card.x + s_pad;
    double sl_w  = (sw_m - s_pad * 3.0) * 0.42;
    L.start_runs_rect  = (Rect){ sl_x, s_top + 22.0, sl_w, fmax(160.0, s_ch - 68.0) };
    double s_bot_y     = L.start_runs_rect.y + L.start_runs_rect.h + 10.0;
    double s_res_w     = (sl_w - 8.0) * 0.66;
    L.btn_start_resume = (Rect){ sl_x, s_bot_y, s_res_w, 34.0 };
    L.btn_start_delete = (Rect){ sl_x + s_res_w + 8.0, s_bot_y, sl_w - s_res_w - 8.0, 34.0 };

    double sr_x = sl_x + sl_w + s_pad;
    double sr_w = sw_m - s_pad * 3.0 - sl_w;
    double sw3  = (sr_w - 12.0) / 3.0;
    double sw4  = (sr_w - 18.0) * 0.25;
    double sry  = s_top + 22.0;
    double gap_sc = (s_ch < 480.0) ? 0.86 : 1.0;

    for (int i = 0; i < 4; i++) {
        L.btn_start_wsize[i] = (Rect){ sr_x + (sw4 + 6.0) * (double)i, sry, sw4, 30.0 };
    }
    sry += 54.0 * gap_sc;
    for (int i = 0; i < 3; i++) {
        L.btn_start_wstyle[i] = (Rect){ sr_x + (sw3 + 6.0) * (double)i, sry, sw3, 30.0 };
    }
    sry += 56.0 * gap_sc;
    for (int i = 0; i < 3; i++) {
        L.btn_start_genesis[i] = (Rect){ sr_x + (sw3 + 6.0) * (double)i, sry, sw3, 46.0 };
    }
    sry += 72.0 * gap_sc;
    L.start_pop_slider = (Rect){ sr_x, sry, sr_w, 36.0 };
    sry += 62.0 * gap_sc;
    for (int i = 0; i < 9; i++) {
        int col = i % 3;
        int row = i / 3;
        L.btn_start_flag[i] = (Rect){ sr_x + (sw3 + 6.0) * (double)col, sry + (double)row * 36.0, sw3, 30.0 };
    }
    double launch_y = fmax(sry + 114.0, s_bot_y - 4.0);
    if (launch_y + 38.0 > L.start_card.y + sh_m - 12.0) {
        launch_y = L.start_card.y + sh_m - 50.0;
    }
    L.btn_start_launch = (Rect){ sr_x, launch_y, sr_w, 38.0 };

    return L;
}

// =========================================================================
// PUBLIC C API FOR GLORIOUS FFI
// =========================================================================

static int recreate_cairo_surface(uint32_t fb_w, uint32_t fb_h) {
    if (g_ui.cr) { cairo_destroy(g_ui.cr); g_ui.cr = NULL; }
    if (g_ui.surface) { cairo_surface_destroy(g_ui.surface); g_ui.surface = NULL; }
    uint32_t sc = 1u;
    if (fb_w > 3200u || fb_h > 1500u) sc = 2u;
    if (fb_w > 7800u || fb_h > 3600u) sc = 3u;
    uint32_t uw = fb_w / sc;
    uint32_t uh = fb_h / sc;
    if (uw < 320u) uw = 320u;
    if (uh < 240u) uh = 240u;
    g_ui.fb_width = fb_w;
    g_ui.fb_height = fb_h;
    g_ui.ui_scale = sc;
    g_ui.width = uw;
    g_ui.height = uh;
    g_ui.surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)uw, (int)uh);
    if (cairo_surface_status(g_ui.surface) != CAIRO_STATUS_SUCCESS) return -1;
    g_ui.cr = cairo_create(g_ui.surface);
    return 0;
}

int32_t pelagic_ui_init(uint32_t width, uint32_t height) {
    memset(&g_ui, 0, sizeof(g_ui));
    if (recreate_cairo_surface(width, height) != 0) return -1;
    g_ui.active_tool = 1;
    g_ui.show_charts = 1;
    g_ui.show_lab = 0;
    g_ui.show_caustics = 1;
    g_ui.abiogenesis = 1;
    g_ui.show_minimap = 1;
    g_ui.show_leaders = 1;
    g_ui.show_hall = 0;
    g_ui.show_start_menu = 0;
    // Ocean-First Startup Default: 85%+ Pure Living Ocean!
    g_ui.min_charts = 1;
    g_ui.min_leaders = 1;
    g_ui.min_minimap = 0;
    g_ui.min_inspect = 0;
    g_ui.min_lab = 0;
    g_ui.min_hall = 0;
    g_ui.max_pane = 0;
    // Pelagic 3.0 Optional Rules & Start Menu Defaults
    g_ui.sim_flags = SIM_FLAG_DEFAULT;
    g_ui.start_sim_flags = SIM_FLAG_DEFAULT;
    g_ui.start_genesis = GENESIS_RANDOM_SOUP;
    g_ui.start_pop = 4096;
    g_ui.start_sel_run_idx = 0;
    g_ui.hall_clicked_cat = -1;
    g_ui.env_sun_cyc = 0.85f;
    g_ui.env_climate_val = 0.0f;
    g_ui.auto_follow_child = 1;
    g_ui.speed_target_x = 1.0f;
    g_ui.speed_norm = 0.14f;
    g_ui.brush_radius_px = 42.0f;
    g_ui.dragging_id = -1;
    g_ui.cur_world_size = 1;
    g_ui.next_world_size = 1;
    g_ui.tree_sel_clade_id = 1;
    g_ui.tree_filter_mode = 0;
    g_ui.tree_view_mode = 0;
    g_ui.tree_color_mode = 0;
    g_ui.tree_time_scale = 0;
    g_ui.tree_muller_norm = 1;
    g_ui.tree_cmp_clade_id = 0;
    g_ui.tree_morph_playing = 0;
    g_ui.tree_morph_t = 1.0f;
    g_ui.tree_zoom = 1.0;
    g_ui.cam_u = 0.5f;
    g_ui.cam_v = 0.5f;
    g_ui.view_du = 0.25f;
    g_ui.view_dv = 0.25f;
    for (int i = 0; i < 6; i++) g_ui.lab_val[i] = LAB_DEF[i];
    g_ui.des_longevity = 1.45f;
    g_ui.des_repro_mat = 0.65f;
    g_ui.des_mut_global = 1.00f;
    init_designer_defaults();
    return 0;
}

int32_t pelagic_ui_resize(uint32_t fb_w, uint32_t fb_h) {
    if (fb_w == g_ui.fb_width && fb_h == g_ui.fb_height && g_ui.surface) return 0;
    return recreate_cairo_surface(fb_w, fb_h);
}

uint32_t pelagic_ui_width(void)  { return g_ui.width; }
uint32_t pelagic_ui_height(void) { return g_ui.height; }
uint32_t pelagic_ui_scale(void)  { return g_ui.ui_scale; }

void pelagic_ui_shutdown(void) {
    if (g_ui.cr) { cairo_destroy(g_ui.cr); g_ui.cr = NULL; }
    if (g_ui.surface) { cairo_surface_destroy(g_ui.surface); g_ui.surface = NULL; }
}

uint64_t pelagic_ui_pixels_ptr(void) {
    if (!g_ui.surface) return 0;
    cairo_surface_flush(g_ui.surface);
    return (uint64_t)(uintptr_t)cairo_image_surface_get_data(g_ui.surface);
}

uint64_t pelagic_ui_pixels_bytes(void) {
    return (uint64_t)g_ui.width * (uint64_t)g_ui.height * 4ull;
}

void pelagic_ui_set_metrics(
    int32_t fps, int32_t sim_x, float speed_target_x, float speed_norm, int32_t paused,
    float sim_min, int32_t pop, int32_t herbs, int32_t omnis, int32_t carns, int32_t corpses,
    int32_t max_gen, float avg_arm, float avg_jaw, float avg_tox,
    int32_t plasticity, int32_t abiogenesis, float upkeep_scale,
    int32_t active_tool, int32_t overlay,
    int32_t show_charts, int32_t show_lab, int32_t show_tree, int32_t show_help, int32_t hide_ui, int32_t follow_cam,
    int32_t vsync_mode, int32_t is_fullscreen, int32_t show_caustics,
    int32_t cur_world_size, int32_t cur_world_style, int32_t next_world_size, int32_t next_world_style,
    int64_t db_run_id, int64_t db_snap_id, int32_t db_snap_count,
    float cam_zoom, float brush_radius_px, uint64_t total_births, uint64_t total_bites
) {
    g_ui.fps = fps;
    g_ui.sim_x = sim_x;
    g_ui.speed_target_x = speed_target_x;
    g_ui.speed_norm = speed_norm;
    g_ui.paused = paused;
    g_ui.sim_min = sim_min;
    g_ui.pop = pop;
    g_ui.herbs = herbs;
    g_ui.omnis = omnis;
    g_ui.carns = carns;
    g_ui.corpses = corpses;
    g_ui.max_gen = max_gen;
    g_ui.avg_arm = avg_arm;
    g_ui.avg_jaw = avg_jaw;
    g_ui.avg_tox = avg_tox;
    g_ui.plasticity = plasticity;
    g_ui.abiogenesis = abiogenesis;
    g_ui.lab_val[LAB_UPKEEP] = upkeep_scale;
    g_ui.active_tool = active_tool;
    g_ui.overlay = overlay;
    g_ui.show_charts = show_charts;
    g_ui.show_lab = show_lab;
    g_ui.show_tree = show_tree;
    g_ui.show_help = show_help;
    g_ui.hide_ui = hide_ui;
    g_ui.follow_cam = follow_cam;
    g_ui.vsync_mode = vsync_mode;
    g_ui.is_fullscreen = is_fullscreen;
    g_ui.show_caustics = show_caustics;
    g_ui.cur_world_size = cur_world_size;
    g_ui.cur_world_style = cur_world_style;
    g_ui.next_world_size = next_world_size;
    g_ui.next_world_style = next_world_style;
    g_ui.db_run_id = db_run_id;
    g_ui.db_snap_id = db_snap_id;
    g_ui.db_snap_count = db_snap_count;
    g_ui.cam_zoom = cam_zoom;
    g_ui.brush_radius_px = brush_radius_px;
    g_ui.total_births = total_births;
    g_ui.total_bites = total_bites;
}

void pelagic_ui_set_lab_param(int32_t idx, float val) {
    if (idx < 0 || idx >= 6) return;
    if (val < LAB_MIN[idx]) val = LAB_MIN[idx];
    if (val > LAB_MAX[idx]) val = LAB_MAX[idx];
    g_ui.lab_val[idx] = val;
}

float pelagic_ui_get_lab_param(int32_t idx) {
    if (idx < 0 || idx >= 6) return 1.0f;
    return g_ui.lab_val[idx];
}

void pelagic_ui_set_selected(
    int32_t has_selected, int32_t alive, int32_t global_id,
    int32_t gen, int32_t lineage, float age_s, float size,
    float energy_frac, float plant_gut, float meat_gut,
    float diet, float arm, float jaw, float tox,
    const float* brain16, const uint32_t* body8,
    const uint32_t* weights128, uint32_t uid
) {
    int32_t prev_sel = g_ui.has_selected;
    int32_t prev_gid = g_ui.sel_global_id;
    g_ui.has_selected = has_selected;
    if (!has_selected) {
        g_ui.min_inspect = 0;
        g_ui.sel_has_life = 0;
        g_ui.sel_chunk_sz = 0.0f;
        g_ui.sel_is_healing = 0;
        if (g_ui.max_pane == 2) g_ui.max_pane = 0;
    } else if (!prev_sel || global_id != prev_gid) {
        g_ui.min_inspect = 0;
    }
    g_ui.sel_alive = alive;
    g_ui.sel_global_id = global_id;
    g_ui.sel_uid = uid;
    g_ui.sel_gen = gen;
    g_ui.sel_lineage = lineage;
    g_ui.sel_age_s = age_s;
    g_ui.sel_size = size;
    g_ui.sel_energy_frac = energy_frac;
    g_ui.sel_plant_gut = plant_gut;
    g_ui.sel_meat_gut = meat_gut;
    g_ui.sel_diet = diet;
    g_ui.sel_arm = arm;
    g_ui.sel_jaw = jaw;
    g_ui.sel_tox = tox;
    if (brain16) memcpy(g_ui.sel_brain, brain16, 16 * sizeof(float));
    if (body8)   memcpy(g_ui.sel_body, body8, 8 * sizeof(uint32_t));
    if (weights128) {
        memcpy(g_ui.sel_weights, weights128, 128 * sizeof(uint32_t));
        g_ui.sel_has_weights = 1;
    } else {
        g_ui.sel_has_weights = 0;
    }
}

void pelagic_ui_set_selected_digestion(float chunk_sz, int32_t is_healing) {
    if (chunk_sz < 0.0f) chunk_sz = 0.0f;
    if (chunk_sz > 1.0f) chunk_sz = 1.0f;
    g_ui.sel_chunk_sz   = chunk_sz;
    g_ui.sel_is_healing = is_healing ? 1 : 0;
}

void pelagic_ui_set_selected_life(
    float cur_mat, float wear, float longevity_mult, float repro_mat_min,
    float mut_global, float mut_bw, float mut_bc, float mut_bg, float mut_bs
) {
    g_ui.sel_cur_mat       = cur_mat;
    g_ui.sel_wear          = wear;
    g_ui.sel_longevity     = longevity_mult;
    g_ui.sel_repro_mat_min = repro_mat_min;
    g_ui.sel_mut_global    = mut_global;
    g_ui.sel_mut_bw        = mut_bw;
    g_ui.sel_mut_bc        = mut_bc;
    g_ui.sel_mut_bg        = mut_bg;
    g_ui.sel_mut_bs        = mut_bs;
    g_ui.sel_has_life      = 1;
}

void pelagic_ui_set_camera_box(
    float cam_u, float cam_v, float view_du, float view_dv,
    float anim_time_s, float mdx, float mdy
) {
    float inv_sc = (g_ui.ui_scale > 1u) ? (1.0f / (float)g_ui.ui_scale) : 1.0f;
    g_ui.cam_u = cam_u;
    g_ui.cam_v = cam_v;
    g_ui.view_du = view_du;
    g_ui.view_dv = view_dv;
    g_ui.anim_time_s = anim_time_s;
    g_ui.mouse_dx = mdx * inv_sc;
    g_ui.mouse_dy = mdy * inv_sc;
}

void pelagic_ui_set_extra_flags(
    int32_t show_designer, int32_t show_runs, int32_t show_minimap,
    int32_t show_leaders, int32_t auto_follow_child, int32_t highlight_clade_id
) {
    g_ui.show_designer = show_designer;
    g_ui.show_runs = show_runs;
    g_ui.show_minimap = show_minimap;
    g_ui.show_leaders = show_leaders;
    g_ui.auto_follow_child = auto_follow_child;
    g_ui.highlight_clade_id = highlight_clade_id;
}

void pelagic_ui_set_hover(
    int32_t active, float sx, float sy, int32_t gid, int32_t clade_id,
    int32_t gen, int32_t alive, float diet, float energy_frac, int32_t segs
) {
    float inv_sc = (g_ui.ui_scale > 1u) ? (1.0f / (float)g_ui.ui_scale) : 1.0f;
    g_ui.hover_active = active;
    g_ui.hover_sx = sx * inv_sc;
    g_ui.hover_sy = sy * inv_sc;
    g_ui.hover_gid = gid;
    g_ui.hover_clade = clade_id;
    g_ui.hover_gen = gen;
    g_ui.hover_alive = alive;
    g_ui.hover_diet = diet;
    g_ui.hover_energy = energy_frac;
    g_ui.hover_segs = segs;
}

void pelagic_ui_set_minimap_rgba(const uint32_t* rgba_160x96) {
    if (!rgba_160x96) {
        g_ui.minimap_ready = 0;
        return;
    }
    memcpy(g_ui.minimap_px, rgba_160x96, sizeof(g_ui.minimap_px));
    g_ui.minimap_ready = 1;
}

float pelagic_ui_minimap_click_u(void) { return g_ui.minimap_click_u; }
float pelagic_ui_minimap_click_v(void) { return g_ui.minimap_click_v; }

int32_t pelagic_ui_leader_clicked_clade(void) { return g_ui.leader_clicked_clade; }

int32_t pelagic_ui_tree_selected_clade(void) { return g_ui.tree_sel_clade_id; }

void pelagic_ui_select_tree_clade(int32_t clade_id) {
    if (clade_id > 0) g_ui.tree_sel_clade_id = clade_id;
}

void pelagic_ui_set_world_cfg(uint32_t world_cfg) {
    g_ui.world_cfg = world_cfg;
}

void pelagic_ui_set_tree_mode(int32_t view_mode, int32_t color_mode) {
    if (view_mode >= 0 && view_mode <= 3) g_ui.tree_view_mode = view_mode;
    if (color_mode >= 0 && color_mode <= 4) g_ui.tree_color_mode = color_mode;
}

void pelagic_ui_set_sim_flags(uint32_t flags) {
    g_ui.sim_flags = flags;
}

uint32_t pelagic_ui_sim_flags(void) {
    return g_ui.sim_flags;
}

uint32_t pelagic_ui_start_sim_flags(void) {
    return g_ui.start_sim_flags;
}

int32_t pelagic_ui_start_genesis(void) {
    return g_ui.start_genesis;
}

int32_t pelagic_ui_start_pop(void) {
    return g_ui.start_pop;
}

int32_t pelagic_ui_hall_clicked_cat(void) {
    return g_ui.hall_clicked_cat;
}

void pelagic_ui_set_show_start(int32_t show) {
    g_ui.show_start_menu = show ? 1 : 0;
}

void pelagic_ui_set_show_hall(int32_t show) {
    g_ui.show_hall = show ? 1 : 0;
    if (show) g_ui.min_hall = 0;
}

void pelagic_ui_set_env_status(float sun_cyc, float climate_val) {
    g_ui.env_sun_cyc = sun_cyc;
    g_ui.env_climate_val = climate_val;
}

void pelagic_ui_set_winter_rem(float rem_min) {
    g_ui.solar_winter_rem_min = (rem_min > 0.0f) ? rem_min : 0.0f;
}

static int32_t clamp_round_i32(float v, int32_t lo, int32_t hi) {
    int32_t q = (int32_t)floorf(v + 0.5f);
    if (q < lo) q = lo;
    if (q > hi) q = hi;
    return q;
}

const uint32_t* pelagic_ui_designer_body_ptr(void) { return g_ui.design_body; }
float pelagic_ui_designer_diet(void)               { return g_ui.design_diet; }
float pelagic_ui_designer_rgb(int32_t ch) {
    if (ch < 0 || ch > 2) return 0.5f;
    return g_ui.design_rgb[ch];
}
uint32_t pelagic_ui_designer_life_gene(void) {
    int32_t long_q = clamp_round_i32((g_ui.des_longevity - 1.1f) * (255.0f / 3.4f), 0, 255);
    return 4095u | ((uint32_t)long_q << 24u);
}
uint32_t pelagic_ui_designer_evo_gene(void) {
    int32_t rmat_q = clamp_round_i32((g_ui.des_repro_mat - 0.35f) * (63.0f / 0.60f), 0, 63);
    int32_t mutg_q = clamp_round_i32((g_ui.des_mut_global - 0.15f) * (63.0f / 3.35f), 0, 63);
    return (uint32_t)rmat_q
         | ((uint32_t)mutg_q << 6u)
         | (9u << 12u)
         | (9u << 17u)
         | (9u << 22u)
         | (9u << 27u);
}
int32_t pelagic_ui_zoo_selected_idx(void)          { return g_ui.zoo_sel_idx; }
int64_t pelagic_ui_req_run_id(void)                { return g_ui.req_run_id; }
int64_t pelagic_ui_req_event_snap_id(void)         { return g_ui.req_event_snap_id; }

void pelagic_ui_set_toast(const char* msg, int32_t active) {
    g_ui.toast_active = active;
    if (msg && active) snprintf(g_ui.toast, sizeof(g_ui.toast), "%s", msg);
    else g_ui.toast[0] = '\0';
}

void pelagic_ui_clear_history(void) {
    g_ui.hist_count = 0;
    g_ui.hist_life_count = 0;
}

void pelagic_ui_push_history(
    float sim_min, float herbs, float omnis, float carns,
    float avg_arm, float avg_jaw, float avg_tox, float max_gen
) {
    if (g_ui.hist_count >= UI_MAX_HISTORY) {
        memmove(g_ui.history, g_ui.history + UI_HIST_STRIDE,
                (size_t)(UI_MAX_HISTORY - 1) * UI_HIST_STRIDE * sizeof(float));
        g_ui.hist_count = UI_MAX_HISTORY - 1;
    }
    float* p = g_ui.history + g_ui.hist_count * UI_HIST_STRIDE;
    p[0] = sim_min; p[1] = herbs; p[2] = omnis; p[3] = carns;
    p[4] = avg_arm; p[5] = avg_jaw; p[6] = avg_tox; p[7] = max_gen;
    g_ui.hist_count++;
}

void pelagic_ui_load_history_buf(const float* buf, int32_t count) {
    if (!buf || count <= 0) { g_ui.hist_count = 0; return; }
    if (count > UI_MAX_HISTORY) {
        buf += (count - UI_MAX_HISTORY) * UI_HIST_STRIDE;
        count = UI_MAX_HISTORY;
    }
    memcpy(g_ui.history, buf, (size_t)count * UI_HIST_STRIDE * sizeof(float));
    g_ui.hist_count = count;
}

void pelagic_ui_push_history_life(float avg_long, float avg_rmat, float avg_mutg) {
    if (g_ui.hist_life_count >= UI_MAX_HISTORY) {
        memmove(g_ui.history_life, g_ui.history_life + 3,
                (size_t)(UI_MAX_HISTORY - 1) * 3 * sizeof(float));
        g_ui.hist_life_count = UI_MAX_HISTORY - 1;
    }
    float* p = g_ui.history_life + g_ui.hist_life_count * 3;
    p[0] = avg_long;
    p[1] = avg_rmat;
    p[2] = avg_mutg;
    g_ui.hist_life_count++;
}

void pelagic_ui_load_history_life_buf(const float* buf3, int32_t count) {
    if (!buf3 || count <= 0) { g_ui.hist_life_count = 0; return; }
    if (count > UI_MAX_HISTORY) {
        buf3 += (count - UI_MAX_HISTORY) * 3;
        count = UI_MAX_HISTORY;
    }
    memcpy(g_ui.history_life, buf3, (size_t)count * 3 * sizeof(float));
    g_ui.hist_life_count = count;
}

float pelagic_ui_slider_norm(void) { return g_ui.speed_norm; }

// =========================================================================
// MOUSE INPUT DISPATCH
// =========================================================================

static void update_minimap_click_uv(Rect img, double mx, double my) {
    double u = (img.w > 1.0) ? ((mx - img.x) / img.w) : 0.5;
    double v = (img.h > 1.0) ? ((my - img.y) / img.h) : 0.5;
    if (u < 0.0) u = 0.0; else if (u > 1.0) u = 1.0;
    if (v < 0.0) v = 0.0; else if (v > 1.0) v = 1.0;
    g_ui.minimap_click_u = (float)u;
    g_ui.minimap_click_v = (float)v;
}

int32_t pelagic_ui_handle_mouse_ext(
    float fb_mx, float fb_my, uint32_t buttons,
    uint32_t click_edges, uint32_t release_edges, float scroll_dy
) {
    float inv_sc = (g_ui.ui_scale > 1u) ? (1.0f / (float)g_ui.ui_scale) : 1.0f;
    double mx = (double)(fb_mx * inv_sc);
    double my = (double)(fb_my * inv_sc);
    g_ui.mouse_x = (float)mx;
    g_ui.mouse_y = (float)my;

    if (g_ui.hide_ui) {
        g_ui.dragging_id = -1;
        return UI_ACT_NONE;
    }

    UiLayout L = compute_layout((double)g_ui.width, (double)g_ui.height);
    int left_click = (click_edges & 1u) != 0u;
    int left_rel   = (release_edges & 1u) != 0u;

    // 1. Active drags owned by core HUD (speed slider, lab sliders, minimap drag)
    if (g_ui.dragging_id == 0) {
        if ((buttons & 1u) == 0u || left_rel) {
            g_ui.dragging_id = -1;
            return UI_ACT_CONSUMED;
        }
        g_ui.speed_norm = (float)slider_t_from_x(L.slider_track, mx);
        return UI_ACT_SET_SPEED;
    }
    if (g_ui.dragging_id == 7) {
        if ((buttons & 1u) == 0u || left_rel) {
            g_ui.dragging_id = -1;
            return UI_ACT_CONSUMED;
        }
        update_minimap_click_uv(L.minimap_img, mx, my);
        return UI_ACT_MINIMAP_JUMP;
    }
    if (g_ui.dragging_id >= 1 && g_ui.dragging_id <= 6) {
        if ((buttons & 1u) == 0u || left_rel) {
            g_ui.dragging_id = -1;
            return UI_ACT_CONSUMED;
        }
        int si = g_ui.dragging_id - 1;
        double t = slider_t_from_x(L.lab_slider[si], mx);
        g_ui.lab_val[si] = LAB_MIN[si] + (float)t * (LAB_MAX[si] - LAB_MIN[si]);
        return UI_ACT_LAB_SLIDER;
    }
    if (g_ui.dragging_id == 20) {
        if (!g_ui.show_tree || (buttons & 1u) == 0u || left_rel) {
            g_ui.dragging_id = -1;
            return UI_ACT_CONSUMED;
        }
        g_ui.tree_morph_playing = 0;
        g_ui.tree_morph_t = (float)slider_t_from_x(L.tree_morph_track, mx);
        return UI_ACT_CONSUMED;
    }
    if (g_ui.dragging_id == 21 && !g_ui.show_start_menu) {
        g_ui.dragging_id = -1;
        return UI_ACT_CONSUMED;
    }
    if (g_ui.dragging_id >= 10 && g_ui.dragging_id <= 16 && !g_ui.show_designer) {
        g_ui.dragging_id = -1;
        return UI_ACT_CONSUMED;
    }

    // 2. Blocking Modals (Start Menu top priority, then Help, Designer, Runs, Tree of Life)
    if (g_ui.show_start_menu) {
        int32_t act = handle_modals_mouse(&L, mx, my, buttons, left_click, left_rel);
        return (act != UI_ACT_NONE) ? act : UI_ACT_CONSUMED;
    }
    if (g_ui.show_help || g_ui.show_designer || g_ui.show_runs) {
        int32_t act = handle_modals_mouse(&L, mx, my, buttons, left_click, left_rel);
        return (act != UI_ACT_NONE) ? act : UI_ACT_CONSUMED;
    }
    if (g_ui.show_tree) {
        int32_t act = handle_tree_mouse(&L, mx, my, buttons, left_click, left_rel, scroll_dy);
        return (act != UI_ACT_NONE) ? act : UI_ACT_CONSUMED;
    }

    // 3. Top Status Bar
    if (pt_in(L.top_bar, mx, my)) {
        if (left_click) {
            if (pt_in(L.btn_menu, mx, my))    return UI_ACT_TOGGLE_START;
            if (pt_in(L.btn_lab, mx, my)) {
                if (g_ui.show_lab && g_ui.min_lab) { g_ui.min_lab = 0; return UI_ACT_CONSUMED; }
                return UI_ACT_TOGGLE_LAB;
            }
            if (pt_in(L.btn_tree, mx, my))    return UI_ACT_TOGGLE_TREE;
            if (pt_in(L.btn_design, mx, my))  return UI_ACT_TOGGLE_DESIGNER;
            if (pt_in(L.btn_runs, mx, my))    return UI_ACT_TOGGLE_RUNS;
            if (pt_in(L.btn_hall, mx, my)) {
                if (g_ui.show_hall && g_ui.min_hall) { g_ui.min_hall = 0; return UI_ACT_CONSUMED; }
                return UI_ACT_TOGGLE_HALL;
            }
            if (pt_in(L.btn_charts, mx, my)) {
                if (g_ui.show_charts && g_ui.min_charts) { g_ui.min_charts = 0; return UI_ACT_CONSUMED; }
                return UI_ACT_TOGGLE_CHARTS;
            }
            if (pt_in(L.btn_plast, mx, my))   return UI_ACT_TOGGLE_PLAST;
            if (pt_in(L.btn_fullscr, mx, my)) return UI_ACT_TOGGLE_FULLSCR;
            if (pt_in(L.btn_help, mx, my))    return UI_ACT_TOGGLE_HELP;
            if (pt_in(L.btn_hide, mx, my))    return UI_ACT_HIDE_UI;
        }
        return UI_ACT_CONSUMED;
    }

    // 3b. Maximized Charts Viewport Overlay (takes precedence over floating cards)
    if (g_ui.show_charts && !g_ui.min_charts && g_ui.max_pane == 1) {
        if (pt_in(L.charts_card, mx, my)) {
            if (left_click) {
                if (pt_in(L.btn_charts_min, mx, my)) {
                    g_ui.min_charts = 1;
                    g_ui.max_pane = 0;
                    return UI_ACT_CONSUMED;
                }
                if (pt_in(L.btn_charts_max, mx, my)) {
                    g_ui.max_pane = 0;
                    return UI_ACT_CONSUMED;
                }
                for (int i = 0; i < 2; i++) {
                    if (pt_in(L.btn_chart_mode[i], mx, my)) {
                        g_ui.chart_mode = i;
                        return UI_ACT_CONSUMED;
                    }
                }
                if (g_ui.chart_mode == 1) {
                    for (int i = 0; i < 3; i++) {
                        if (pt_in(L.btn_niche_axis[i], mx, my)) {
                            g_ui.niche_axes = i;
                            return UI_ACT_CONSUMED;
                        }
                    }
                }
            }
            return UI_ACT_CONSUMED;
        }
        if (left_click && !pt_in(L.dock, mx, my)) {
            g_ui.max_pane = 0;
            return UI_ACT_CONSUMED;
        }
    }

    // 4. Bottom Dock
    if (pt_in(L.dock, mx, my)) {
        if (left_click) {
            if (pt_in(L.btn_play, mx, my)) return UI_ACT_TOGGLE_PAUSE;
            if (pt_in(L.slider_track, mx, my)) {
                g_ui.dragging_id = 0;
                g_ui.speed_norm = (float)slider_t_from_x(L.slider_track, mx);
                return UI_ACT_SET_SPEED;
            }
            for (int i = 0; i < 4; i++) {
                if (pt_in(L.btn_spd[i], mx, my)) return UI_ACT_SPEED_PRESET_0 + i;
            }
            static const int32_t TOOL_ACTS[8] = {
                UI_ACT_TOOL_1, UI_ACT_TOOL_2, UI_ACT_TOOL_3, UI_ACT_TOOL_4,
                UI_ACT_TOOL_5, UI_ACT_TOOL_6, UI_ACT_TOOL_7, UI_ACT_TOOL_8
            };
            for (int i = 0; i < 8; i++) {
                if (pt_in(L.btn_tool[i], mx, my)) return TOOL_ACTS[i];
            }
            static const int32_t OV_ACTS[6] = {
                UI_ACT_OVERLAY_0, UI_ACT_OVERLAY_1, UI_ACT_OVERLAY_2,
                UI_ACT_OVERLAY_3, UI_ACT_OVERLAY_4, UI_ACT_OVERLAY_5
            };
            for (int i = 0; i < 6; i++) {
                if (pt_in(L.btn_ov[i], mx, my)) return OV_ACTS[i];
            }
            if (pt_in(L.btn_f5, mx, my))  return UI_ACT_BOOKMARK;
            if (pt_in(L.btn_f9, mx, my))  return UI_ACT_REWIND;
            if (pt_in(L.btn_f10, mx, my)) return UI_ACT_FORWARD;
        }
        return UI_ACT_CONSUMED;
    }

    // 5. Lab Drawer (non-blocking, minimizable pill)
    if (g_ui.show_lab && pt_in(L.lab_card, mx, my)) {
        if (g_ui.min_lab) {
            if (left_click) g_ui.min_lab = 0;
            return UI_ACT_CONSUMED;
        }
        if (left_click && pt_in(L.btn_lab_min, mx, my)) {
            g_ui.min_lab = 1;
            return UI_ACT_CONSUMED;
        }
        int32_t act = handle_modals_mouse(&L, mx, my, buttons, left_click, left_rel);
        return (act != UI_ACT_NONE) ? act : UI_ACT_CONSUMED;
    }

    // 6. Creature Inspector Card (minimizable pill & expandable connectome view)
    if (g_ui.has_selected && pt_in(L.inspect_card, mx, my)) {
        if (g_ui.min_inspect) {
            if (left_click) g_ui.min_inspect = 0;
            return UI_ACT_CONSUMED;
        }
        if (left_click) {
            if (pt_in(L.btn_ins_min, mx, my)) {
                g_ui.min_inspect = 1;
                if (g_ui.max_pane == 2) g_ui.max_pane = 0;
                return UI_ACT_CONSUMED;
            }
            if (pt_in(L.btn_ins_max, mx, my)) {
                g_ui.max_pane = (g_ui.max_pane == 2) ? 0 : 2;
                return UI_ACT_CONSUMED;
            }
        }
        int32_t act = handle_inspector_mouse(&L, mx, my, left_click);
        return (act != UI_ACT_NONE) ? act : UI_ACT_CONSUMED;
    }

    // 7. Interactive Minimap / Ocean Radar (minimizable pill)
    if (g_ui.show_minimap && pt_in(L.minimap_card, mx, my)) {
        if (g_ui.min_minimap) {
            if (left_click) g_ui.min_minimap = 0;
            return UI_ACT_CONSUMED;
        }
        if (left_click && pt_in(L.btn_minimap_min, mx, my)) {
            g_ui.min_minimap = 1;
            return UI_ACT_CONSUMED;
        }
        if (left_click && pt_in(L.minimap_img, mx, my)) {
            g_ui.dragging_id = 7;
            update_minimap_click_uv(L.minimap_img, mx, my);
            return UI_ACT_MINIMAP_JUMP;
        }
        return UI_ACT_CONSUMED;
    }

    // 8. Top-5 Living Species Leaderboard HUD (minimizable pill)
    if (g_ui.show_leaders && pt_in(L.leaders_card, mx, my)) {
        if (g_ui.min_leaders) {
            if (left_click) g_ui.min_leaders = 0;
            return UI_ACT_CONSUMED;
        }
        if (left_click) {
            if (pt_in(L.btn_leaders_min, mx, my)) {
                g_ui.min_leaders = 1;
                return UI_ACT_CONSUMED;
            }
            for (int i = 0; i < 5; i++) {
                if (g_ui.leader_clade_ids[i] > 0 && pt_in(L.leader_row[i], mx, my)) {
                    g_ui.leader_clicked_clade = g_ui.leader_clade_ids[i];
                    return UI_ACT_LEADER_LOCATE;
                }
            }
        }
        return UI_ACT_CONSUMED;
    }

    // 8b. Ocean Hall of Fame Floating Card (minimizable pill + click-to-jump!)
    if (g_ui.show_hall && pt_in(L.hall_card, mx, my)) {
        if (g_ui.min_hall) {
            if (left_click) g_ui.min_hall = 0;
            return UI_ACT_CONSUMED;
        }
        if (left_click) {
            if (pt_in(L.btn_hall_min, mx, my)) {
                g_ui.min_hall = 1;
                return UI_ACT_CONSUMED;
            }
            for (int i = 0; i < HALL_COUNT; i++) {
                const PelagicHallRecord* rec = pelagic_hall_get(i);
                if (rec && rec->valid && pt_in(L.hall_row[i], mx, my)) {
                    g_ui.hall_clicked_cat = i;
                    return UI_ACT_HALL_JUMP;
                }
            }
        }
        return UI_ACT_CONSUMED;
    }

    // 9. Evolution Charts Card (minimizable pill & expandable viewport)
    if (g_ui.show_charts && pt_in(L.charts_card, mx, my)) {
        if (g_ui.min_charts) {
            if (left_click) g_ui.min_charts = 0;
            return UI_ACT_CONSUMED;
        }
        if (left_click) {
            if (pt_in(L.btn_charts_min, mx, my)) {
                g_ui.min_charts = 1;
                if (g_ui.max_pane == 1) g_ui.max_pane = 0;
                return UI_ACT_CONSUMED;
            }
            if (pt_in(L.btn_charts_max, mx, my)) {
                g_ui.max_pane = (g_ui.max_pane == 1) ? 0 : 1;
                return UI_ACT_CONSUMED;
            }
            for (int i = 0; i < 2; i++) {
                if (pt_in(L.btn_chart_mode[i], mx, my)) {
                    g_ui.chart_mode = i;
                    return UI_ACT_CONSUMED;
                }
            }
            if (g_ui.chart_mode == 1) {
                for (int i = 0; i < 3; i++) {
                    if (pt_in(L.btn_niche_axis[i], mx, my)) {
                        g_ui.niche_axes = i;
                        return UI_ACT_CONSUMED;
                    }
                }
            }
        }
        return UI_ACT_CONSUMED;
    }

    return UI_ACT_NONE;
}

int32_t pelagic_ui_handle_mouse(
    float fb_mx, float fb_my, uint32_t buttons,
    uint32_t click_edges, uint32_t release_edges
) {
    return pelagic_ui_handle_mouse_ext(fb_mx, fb_my, buttons, click_edges, release_edges, 0.0f);
}

// =========================================================================
// HUD RENDERING
// =========================================================================

static void format_sim_time(float sim_min, char* out, size_t cap) {
    int total_m = (sim_min > 0.0f) ? (int)(sim_min) : 0;
    int days = total_m / 1440;
    int hrs  = (total_m % 1440) / 60;
    int mins = total_m % 60;
    if (days > 0)      snprintf(out, cap, "%dd %dh %dm", days, hrs, mins);
    else if (hrs > 0)  snprintf(out, cap, "%dh %dm", hrs, mins);
    else               snprintf(out, cap, "%dm", mins);
}

static void draw_min_pill(
    cairo_t* cr, Rect r, const char* label,
    double ar, double ag, double ab, const char* tip
) {
    int hov = pt_in(r, (double)g_ui.mouse_x, (double)g_ui.mouse_y);
    cairo_new_path(cr);
    draw_glass_panel(cr, r, 9.0, hov ? 0.90 : 0.80);
    if (hov) {
        rounded_rect(cr, r.x, r.y, r.w, r.h, 9.0);
        cairo_set_line_width(cr, 1.25);
        cairo_set_source_rgba(cr, ar, ag, ab, 0.86);
        cairo_stroke(cr);
    }

    // Crisp vector right-chevron "▸"
    double cx = r.x + 11.0;
    double cy = r.y + r.h * 0.5;
    cairo_move_to(cr, cx - 2.5, cy - 4.0);
    cairo_line_to(cr, cx + 3.5, cy);
    cairo_line_to(cr, cx - 2.5, cy + 4.0);
    cairo_close_path(cr);
    cairo_set_source_rgba(cr, ar, ag, ab, 0.96);
    cairo_fill(cr);

    if (label && label[0]) {
        cairo_save(cr);
        cairo_rectangle(cr, r.x + 18.0, r.y + 1.0, fmax(10.0, r.w - 23.0), fmax(4.0, r.h - 2.0));
        cairo_clip(cr);
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        double fsz = 10.6;
        cairo_set_font_size(cr, fsz);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, label, &ext);
        double max_tw = fmax(10.0, r.w - 26.0);
        if (ext.width > max_tw && ext.width > 1.0) {
            fsz = fmax(8.8, fsz * (max_tw / ext.width));
            cairo_set_font_size(cr, fsz);
            cairo_text_extents(cr, label, &ext);
        }
        cairo_set_source_rgba(cr, 0.92, 0.97, 1.0, hov ? 1.0 : 0.94);
        cairo_move_to(cr, r.x + 20.0 - ext.x_bearing, r.y + (r.h - ext.height) * 0.5 - ext.y_bearing);
        cairo_show_text(cr, label);
        cairo_restore(cr);
    }

    set_tooltip_if_hovered(r, tip);
}

// Crisp vector minimize (kind=0: "—") & maximize/restore (kind=1: "⤢") header controls
static void draw_pane_ctrl_btn(cairo_t* cr, Rect r, int kind, int active, const char* tip) {
    if (r.w < 8.0 || r.h < 8.0) return;
    int hov = pt_in(r, (double)g_ui.mouse_x, (double)g_ui.mouse_y);
    double rad = fmin(5.0, r.h * 0.35);
    rounded_rect(cr, r.x, r.y, r.w, r.h, rad);
    if (active) {
        cairo_set_source_rgba(cr, 0.28, 0.88, 1.0, hov ? 0.34 : 0.24);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 1.0);
        cairo_set_source_rgba(cr, 0.38, 0.92, 1.0, 0.85);
        cairo_stroke(cr);
    } else if (hov) {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.16);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.95);
        cairo_set_source_rgba(cr, 0.62, 0.90, 1.0, 0.55);
        cairo_stroke(cr);
    } else {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.05);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.8);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.14);
        cairo_stroke(cr);
    }

    double cx = r.x + r.w * 0.5;
    double cy = r.y + r.h * 0.5;
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_width(cr, 1.4);
    cairo_set_source_rgba(cr, 0.86, 0.95, 1.0, hov || active ? 0.98 : 0.80);

    if (kind == 0) {
        // Minimize dash (—)
        cairo_move_to(cr, cx - 4.2, cy);
        cairo_line_to(cr, cx + 4.2, cy);
        cairo_stroke(cr);
    } else if (!active) {
        // Expand diagonal arrows (⤢)
        double d = 4.2;
        cairo_move_to(cr, cx - d, cy + d);
        cairo_line_to(cr, cx + d, cy - d);
        cairo_move_to(cr, cx + d - 3.6, cy - d);
        cairo_line_to(cr, cx + d, cy - d);
        cairo_line_to(cr, cx + d, cy - d + 3.6);
        cairo_move_to(cr, cx - d + 3.6, cy + d);
        cairo_line_to(cr, cx - d, cy + d);
        cairo_line_to(cr, cx - d, cy + d - 3.6);
        cairo_stroke(cr);
    } else {
        // Restore inward arrows (⤡)
        double d = 4.2;
        cairo_move_to(cr, cx + d, cy - d);
        cairo_line_to(cr, cx + 0.8, cy - 0.8);
        cairo_move_to(cr, cx + 0.8 + 3.2, cy - 0.8);
        cairo_line_to(cr, cx + 0.8, cy - 0.8);
        cairo_line_to(cr, cx + 0.8, cy - 0.8 - 3.2);
        cairo_move_to(cr, cx - d, cy + d);
        cairo_line_to(cr, cx - 0.8, cy + 0.8);
        cairo_move_to(cr, cx - 0.8 - 3.2, cy + 0.8);
        cairo_line_to(cr, cx - 0.8, cy + 0.8);
        cairo_line_to(cr, cx - 0.8, cy + 0.8 + 3.2);
        cairo_stroke(cr);
    }

    set_tooltip_if_hovered(r, tip);
}

static void draw_top_bar(cairo_t* cr, const UiLayout* L) {
    draw_glass_panel(cr, L->top_bar, 12.0, 0.80);
    double cy = L->top_bar.y + 25.0;
    double x  = L->top_bar.x + 14.0;
    double max_x = L->btn_menu.x - 10.0;
    cairo_text_extents_t ext;

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 15.0);
    cairo_set_source_rgba(cr, 0.32, 0.90, 1.0, 0.98);
    cairo_move_to(cr, x, cy);
    cairo_show_text(cr, "PELAGIC");
    x += 72.0;

    char buf[96];
    if (g_ui.paused) {
        snprintf(buf, sizeof(buf), "PAUSED · %d FPS", g_ui.fps);
    } else if (g_ui.sim_x >= 10) {
        snprintf(buf, sizeof(buf), "%dx RT · %d FPS", g_ui.sim_x, g_ui.fps);
    } else {
        snprintf(buf, sizeof(buf), "%.2fx RT · %d FPS", (double)g_ui.speed_target_x, g_ui.fps);
    }
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.8);
    cairo_text_extents(cr, buf, &ext);
    if (x + ext.x_advance < max_x) {
        cairo_set_source_rgba(cr, 0.92, 0.97, 1.0, 0.96);
        cairo_move_to(cr, x, cy - 0.5);
        cairo_show_text(cr, buf);
        x += ext.x_advance + 16.0;
    }

    char tstr[40];
    format_sim_time(g_ui.sim_min, tstr, sizeof(tstr));
    snprintf(buf, sizeof(buf), "%s  G%d", tstr, g_ui.max_gen);
    cairo_text_extents(cr, buf, &ext);
    if (x + ext.x_advance < max_x) {
        cairo_set_source_rgba(cr, 0.68, 0.84, 0.96, 0.92);
        cairo_move_to(cr, x, cy - 0.5);
        cairo_show_text(cr, buf);
        x += ext.x_advance + 16.0;
    }

    snprintf(buf, sizeof(buf), "Pop %d", g_ui.pop);
    cairo_text_extents(cr, buf, &ext);
    if (x + ext.x_advance < max_x) {
        cairo_set_source_rgba(cr, 0.94, 0.98, 1.0, 0.96);
        cairo_move_to(cr, x, cy - 0.5);
        cairo_show_text(cr, buf);
        x += ext.x_advance + 14.0;
    }

    // Diet spectrum dots (Plant / Mix / Meat) + Drifting Corpses (bone-pearl)
    if (x + 190.0 < max_x) {
        double spec_x0 = x;
        const double cols[4][3] = {
            {0.24, 0.92, 0.56}, {1.00, 0.78, 0.24}, {1.00, 0.36, 0.38}, {0.82, 0.80, 0.68}
        };
        const int vals[4] = { g_ui.herbs, g_ui.omnis, g_ui.carns, g_ui.corpses };
        for (int i = 0; i < 4; i++) {
            cairo_arc(cr, x + 4.0, L->top_bar.y + 20.0, 3.8, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, cols[i][0], cols[i][1], cols[i][2], 0.96);
            cairo_fill(cr);
            snprintf(buf, sizeof(buf), "%d", vals[i]);
            cairo_text_extents(cr, buf, &ext);
            cairo_set_source_rgba(cr, 0.85, 0.93, 0.99, 0.92);
            cairo_move_to(cr, x + 11.0, cy - 0.5);
            cairo_show_text(cr, buf);
            x += fmax(42.0, ext.x_advance + 19.0);
        }
        Rect spec_r = { spec_x0 - 4.0, L->top_bar.y + 4.0, x - spec_x0, 32.0 };
        set_tooltip_if_hovered(spec_r, "Population: Plant-eaters (green), Mixed (gold), Predators (coral), Corpses (pearl)");
    }

    // Live Solar Day/Night & Climate Era Status Chip (strictly clipped before btn_menu)
    uint32_t env_mask = g_ui.sim_flags & (SIM_FLAG_DAY_NIGHT | SIM_FLAG_CLIMATE);
    if (env_mask != 0u && x + 42.0 < max_x) {
        int has_dn = (env_mask & SIM_FLAG_DAY_NIGHT) != 0u;
        int has_cl = (env_mask & SIM_FLAG_CLIMATE) != 0u;

        float sun = g_ui.env_sun_cyc;
        if (sun < 0.0f) sun = 0.0f;
        if (sun > 1.0f) sun = 1.0f;
        float clim = g_ui.env_climate_val;
        if (clim < -1.0f) clim = -1.0f;
        if (clim > 1.0f) clim = 1.0f;

        const char* dn_lbl = "DAY";
        double dn_r = 1.00, dn_g = 0.84, dn_b = 0.30; // warm gold
        int dn_kind = 0; // 0=DAY sun, 1=DUSK horizon, 2=NIGHT crescent
        if (sun < 0.30f) {
            dn_lbl = "NIGHT";
            dn_r = 0.46; dn_g = 0.72; dn_b = 1.00; // deep indigo-cyan
            dn_kind = 2;
        } else if (sun < 0.55f) {
            dn_lbl = "DUSK";
            dn_r = 1.00; dn_g = 0.50; dn_b = 0.36; // coral
            dn_kind = 1;
        }

        const char* cl_lbl = "TEMP";
        double cl_r = 0.42, cl_g = 0.78, cl_b = 0.98; // calm blue
        int cl_kind = 0; // 0=TEMP, 1=BLOOM, 2=ICE AGE
        if (clim > 0.35f) {
            cl_lbl = "BLOOM";
            cl_r = 0.26; cl_g = 0.94; cl_b = 0.58; // emerald
            cl_kind = 1;
        } else if (clim < -0.35f) {
            cl_lbl = "ICE AGE";
            cl_r = 0.48; cl_g = 0.92; cl_b = 1.00; // icy cyan
            cl_kind = 2;
        }

        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.6);
        cairo_text_extents_t dn_ext, sep_ext, cl_ext;
        memset(&dn_ext, 0, sizeof(dn_ext));
        memset(&sep_ext, 0, sizeof(sep_ext));
        memset(&cl_ext, 0, sizeof(cl_ext));
        if (has_dn) cairo_text_extents(cr, dn_lbl, &dn_ext);
        if (has_dn && has_cl) cairo_text_extents(cr, " · ", &sep_ext);
        if (has_cl) cairo_text_extents(cr, cl_lbl, &cl_ext);

        double text_w = (has_dn ? dn_ext.x_advance : 0.0)
                      + ((has_dn && has_cl) ? sep_ext.x_advance : 0.0)
                      + (has_cl ? cl_ext.x_advance : 0.0);
        double icon_pad = 19.0;
        double want_w = icon_pad + text_w + 8.0;
        double avail_w = max_x - x;
        double chip_w = fmin(want_w, avail_w);
        Rect chip_r = { x, L->top_bar.y + 8.0, chip_w, 24.0 };
        int chip_hov = pt_in(chip_r, (double)g_ui.mouse_x, (double)g_ui.mouse_y);

        double ar = has_dn ? dn_r : cl_r;
        double ag = has_dn ? dn_g : cl_g;
        double ab = has_dn ? dn_b : cl_b;
        double br = has_cl ? cl_r : dn_r;
        double bg = has_cl ? cl_g : dn_g;
        double bb = has_cl ? cl_b : dn_b;

        rounded_rect(cr, chip_r.x, chip_r.y, chip_r.w, chip_r.h, 8.0);
        cairo_pattern_t* cbg = cairo_pattern_create_linear(chip_r.x, chip_r.y, chip_r.x + chip_r.w, chip_r.y);
        cairo_pattern_add_color_stop_rgba(cbg, 0.0, ar, ag, ab, chip_hov ? 0.24 : 0.16);
        cairo_pattern_add_color_stop_rgba(cbg, 1.0, br, bg, bb, chip_hov ? 0.24 : 0.16);
        cairo_set_source(cr, cbg);
        cairo_fill_preserve(cr);
        cairo_pattern_destroy(cbg);

        cairo_pattern_t* cbd = cairo_pattern_create_linear(chip_r.x, chip_r.y, chip_r.x + chip_r.w, chip_r.y);
        cairo_pattern_add_color_stop_rgba(cbd, 0.0, ar, ag, ab, chip_hov ? 0.92 : 0.72);
        cairo_pattern_add_color_stop_rgba(cbd, 1.0, br, bg, bb, chip_hov ? 0.92 : 0.72);
        cairo_set_line_width(cr, 1.05);
        cairo_set_source(cr, cbd);
        cairo_stroke(cr);
        cairo_pattern_destroy(cbd);

        // Strictly clip icon & labels inside chip_r so it NEVER overlaps btn_menu
        cairo_save(cr);
        rounded_rect(cr, chip_r.x + 1.0, chip_r.y + 1.0, fmax(1.0, chip_r.w - 2.0), chip_r.h - 2.0, 7.0);
        cairo_clip(cr);

        double icx = chip_r.x + 10.5;
        double icy = chip_r.y + chip_r.h * 0.5;
        if (has_dn) {
            cairo_set_source_rgba(cr, dn_r, dn_g, dn_b, 0.98);
            if (dn_kind == 0) {
                // DAY: sun disc + 8 rays
                cairo_arc(cr, icx, icy, 2.8, 0.0, 2.0 * M_PI);
                cairo_fill(cr);
                cairo_set_line_width(cr, 1.05);
                cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
                for (int r_i = 0; r_i < 8; r_i++) {
                    double ang = (double)r_i * (M_PI * 0.25);
                    cairo_move_to(cr, icx + cos(ang) * 4.1, icy + sin(ang) * 4.1);
                    cairo_line_to(cr, icx + cos(ang) * 5.6, icy + sin(ang) * 5.6);
                }
                cairo_stroke(cr);
            } else if (dn_kind == 1) {
                // DUSK: half-sun setting over horizon
                cairo_arc(cr, icx, icy + 1.4, 3.6, M_PI, 2.0 * M_PI);
                cairo_close_path(cr);
                cairo_fill(cr);
                cairo_set_line_width(cr, 1.2);
                cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
                cairo_move_to(cr, icx - 5.2, icy + 2.2);
                cairo_line_to(cr, icx + 5.2, icy + 2.2);
                cairo_stroke(cr);
            } else {
                // NIGHT: crisp vector crescent moon
                cairo_arc(cr, icx, icy, 4.5, 0.697, 4.970);
                cairo_arc_negative(cr, icx + 2.2, icy - 0.7, 3.8, 4.431, 1.235);
                cairo_close_path(cr);
                cairo_fill(cr);
            }
        } else {
            // Climate-only glyph (ice diamond, bloom disc, or temperate wave)
            cairo_set_source_rgba(cr, cl_r, cl_g, cl_b, 0.98);
            if (cl_kind == 2) {
                cairo_move_to(cr, icx, icy - 4.4);
                cairo_line_to(cr, icx + 4.0, icy);
                cairo_line_to(cr, icx, icy + 4.4);
                cairo_line_to(cr, icx - 4.0, icy);
                cairo_close_path(cr);
                cairo_fill(cr);
            } else if (cl_kind == 1) {
                cairo_arc(cr, icx, icy, 3.6, 0.0, 2.0 * M_PI);
                cairo_fill(cr);
            } else {
                cairo_set_line_width(cr, 1.35);
                cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
                cairo_move_to(cr, icx - 4.5, icy + 1.0);
                cairo_curve_to(cr, icx - 1.5, icy - 3.0, icx + 1.5, icy + 3.0, icx + 4.5, icy - 1.0);
                cairo_stroke(cr);
            }
        }

        double tx = chip_r.x + icon_pad;
        double ty = chip_r.y + 15.3;
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.6);
        if (has_dn) {
            cairo_set_source_rgba(cr, dn_r, dn_g, dn_b, 0.98);
            cairo_move_to(cr, tx, ty);
            cairo_show_text(cr, dn_lbl);
            tx += dn_ext.x_advance;
        }
        if (has_dn && has_cl) {
            cairo_set_source_rgba(cr, 0.74, 0.86, 0.96, 0.72);
            cairo_move_to(cr, tx, ty);
            cairo_show_text(cr, " · ");
            tx += sep_ext.x_advance;
        }
        if (has_cl) {
            cairo_set_source_rgba(cr, cl_r, cl_g, cl_b, 0.98);
            cairo_move_to(cr, tx, ty);
            cairo_show_text(cr, cl_lbl);
        }
        cairo_restore(cr);

        char env_tip[160];
        int sun_pct = (int)(sun * 100.0f + 0.5f);
        int clim_pct = (int)(clim * 100.0f + (clim >= 0.0f ? 0.5f : -0.5f));
        if (has_dn && has_cl) {
            snprintf(env_tip, sizeof(env_tip),
                     "Solar: %s (%d%% intensity) · Climate: %s (%+d%% modifier)",
                     dn_lbl, sun_pct, cl_lbl, clim_pct);
        } else if (has_dn) {
            snprintf(env_tip, sizeof(env_tip),
                     "Solar Cycle: %s (%d%% sunlight intensity driving photosynthesis)",
                     dn_lbl, sun_pct);
        } else {
            snprintf(env_tip, sizeof(env_tip),
                     "Climate Era: %s (%+d%% modifier to ocean productivity & temp)",
                     cl_lbl, clim_pct);
        }
        set_tooltip_if_hovered(chip_r, env_tip);
    }

    double mx = (double)g_ui.mouse_x;
    double my = (double)g_ui.mouse_y;

    draw_pill_btn(cr, L->btn_menu,    "Menu",       g_ui.show_start_menu, pt_in(L->btn_menu, mx, my),    0.34, 0.92, 1.00, 10.4);
    draw_pill_btn(cr, L->btn_lab,     "Lab [L]",    g_ui.show_lab && !g_ui.min_lab, pt_in(L->btn_lab, mx, my), 0.24, 0.94, 0.68, 10.4);
    draw_pill_btn(cr, L->btn_tree,    "Tree [Y]",   g_ui.show_tree,     pt_in(L->btn_tree, mx, my),    0.98, 0.72, 0.24, 10.4);
    draw_pill_btn(cr, L->btn_design,  "Design [B]", g_ui.show_designer, pt_in(L->btn_design, mx, my),  0.86, 0.46, 1.00, 10.2);
    draw_pill_btn(cr, L->btn_runs,    "Runs [O]",   g_ui.show_runs,     pt_in(L->btn_runs, mx, my),    0.34, 0.86, 1.00, 10.4);
    draw_pill_btn(cr, L->btn_hall,    "Fame",       g_ui.show_hall && !g_ui.min_hall, pt_in(L->btn_hall, mx, my), 1.00, 0.80, 0.28, 10.4);
    draw_pill_btn(cr, L->btn_charts,  "Charts",     g_ui.show_charts && !g_ui.min_charts, pt_in(L->btn_charts, mx, my), 0.24, 0.84, 1.00, 10.4);
    draw_pill_btn(cr, L->btn_plast,   g_ui.plasticity ? "Plast ON" : "Plast",
                  g_ui.plasticity, pt_in(L->btn_plast, mx, my), 0.76, 0.42, 1.00, 10.2);
    draw_pill_btn(cr, L->btn_fullscr, g_ui.is_fullscreen ? "Win" : "Full",
                  g_ui.is_fullscreen, pt_in(L->btn_fullscr, mx, my), 0.34, 0.88, 1.00, 10.2);
    draw_pill_btn(cr, L->btn_help,    "Help [H]",   g_ui.show_help,     pt_in(L->btn_help, mx, my),    1.00, 0.78, 0.26, 10.2);
    draw_pill_btn(cr, L->btn_hide,    "Hide",       0,                  pt_in(L->btn_hide, mx, my),    0.50, 0.80, 1.00, 10.2);

    set_tooltip_if_hovered(L->btn_menu,    "Start & Scenario Setup Menu: Resume Run or New Ocean [Esc]");
    set_tooltip_if_hovered(L->btn_lab,     "Ocean Lab: physics sliders, rules, world events & new scenario [L]");
    set_tooltip_if_hovered(L->btn_tree,    "Tree of Life: cladogram, Muller flow, spindle & food web [Y]");
    set_tooltip_if_hovered(L->btn_design,  "Creature Designer & SQLite Specimen Zoo [B]");
    set_tooltip_if_hovered(L->btn_runs,    "Simulation Runs, Timeline Forks, Milestones & CSV Export [O]");
    set_tooltip_if_hovered(L->btn_hall,    "Ocean Hall of Fame: live record holders (Oldest, Apex, Giant...)");
    set_tooltip_if_hovered(L->btn_charts,  "Expand or toggle live Diet, Trait & Life-History Evolution charts [C]");
    set_tooltip_if_hovered(L->btn_plast,   "Toggle lifetime Hebbian neural learning plasticity [P]");
    set_tooltip_if_hovered(L->btn_fullscr, "Toggle native fullscreen mode [F11]");
    set_tooltip_if_hovered(L->btn_help,    "Observatory controls & ecology field guide [H]");
    set_tooltip_if_hovered(L->btn_hide,    "Pure Aquarium Mode — hide all UI panels [Tab]");
}

static void draw_dock(cairo_t* cr, const UiLayout* L) {
    draw_glass_panel(cr, L->dock, 14.0, 0.84);
    double mx = (double)g_ui.mouse_x;
    double my = (double)g_ui.mouse_y;

    // Play / Pause button
    int hp = pt_in(L->btn_play, mx, my);
    rounded_rect(cr, L->btn_play.x, L->btn_play.y, L->btn_play.w, L->btn_play.h, 10.0);
    cairo_set_source_rgba(cr, 0.22, 0.84, 1.0, g_ui.paused ? 0.34 : (hp ? 0.24 : 0.14));
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.2);
    cairo_set_source_rgba(cr, 0.34, 0.88, 1.0, 0.74);
    cairo_stroke(cr);

    cairo_set_source_rgba(cr, 0.95, 0.99, 1.0, 0.96);
    double px = L->btn_play.x + L->btn_play.w * 0.5;
    double py = L->btn_play.y + L->btn_play.h * 0.5;
    if (g_ui.paused) {
        cairo_move_to(cr, px - 4.5, py - 6.5);
        cairo_line_to(cr, px + 6.5, py);
        cairo_line_to(cr, px - 4.5, py + 6.5);
        cairo_close_path(cr);
        cairo_fill(cr);
    } else {
        cairo_rectangle(cr, px - 5.5, py - 6.5, 3.6, 13.0);
        cairo_rectangle(cr, px + 1.8, py - 6.5, 3.6, 13.0);
        cairo_fill(cr);
    }
    set_tooltip_if_hovered(L->btn_play, g_ui.paused ? "Resume simulation [Space]" : "Pause simulation [Space]");

    // Continuous Speed Slider
    double sx0 = L->slider_track.x + 8.0;
    double sx1 = L->slider_track.x + L->slider_track.w - 8.0;
    double sy  = L->slider_track.y + 21.0;
    double sw  = fmax(10.0, sx1 - sx0);
    double snorm = (double)g_ui.speed_norm;
    if (snorm < 0.0) snorm = 0.0;
    if (snorm > 1.0) snorm = 1.0;
    double knob_x = sx0 + snorm * sw;

    char sbuf[48];
    if (g_ui.speed_target_x >= 10.0f) snprintf(sbuf, sizeof(sbuf), "SPEED %dx", (int)(g_ui.speed_target_x + 0.5f));
    else                              snprintf(sbuf, sizeof(sbuf), "SPEED %.2fx", (double)g_ui.speed_target_x);
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgba(cr, 0.70, 0.88, 0.98, 0.92);
    cairo_move_to(cr, sx0, L->slider_track.y + 11.0);
    cairo_show_text(cr, sbuf);

    rounded_rect(cr, sx0, sy - 2.3, sw, 4.6, 2.3);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.14);
    cairo_fill(cr);

    rounded_rect(cr, sx0, sy - 2.3, fmax(4.0, knob_x - sx0), 4.6, 2.3);
    cairo_pattern_t* sg = cairo_pattern_create_linear(sx0, sy, sx1, sy);
    cairo_pattern_add_color_stop_rgba(sg, 0.0, 0.22, 0.86, 1.0, 0.95);
    cairo_pattern_add_color_stop_rgba(sg, 0.6, 0.34, 0.96, 0.66, 0.95);
    cairo_pattern_add_color_stop_rgba(sg, 1.0, 1.0, 0.68, 0.22, 0.95);
    cairo_set_source(cr, sg);
    cairo_fill(cr);
    cairo_pattern_destroy(sg);

    cairo_arc(cr, knob_x, sy, (g_ui.dragging_id == 0) ? 6.6 : 5.5, 0.0, 2.0 * M_PI);
    cairo_set_source_rgba(cr, 0.96, 0.99, 1.0, 0.98);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.4);
    cairo_set_source_rgba(cr, 0.22, 0.82, 1.0, 0.95);
    cairo_stroke(cr);
    set_tooltip_if_hovered(L->slider_track, "Drag to smoothly dial simulation speed (0.25x - 4500x)");

    // 4 Crisp Speed Preset Mini-Pills
    static const char* spd_lbls[4] = { "1x", "10x", "100x", "MAX" };
    static const char* spd_tips[4] = {
        "Real-time 1x speed", "Fast-forward 10x speed",
        "Evolution warp 100x speed", "Maximum GPU warp speed"
    };
    int spd_act[4] = {
        (g_ui.speed_target_x >= 0.8f && g_ui.speed_target_x <= 1.4f),
        (g_ui.speed_target_x >= 8.0f && g_ui.speed_target_x <= 14.0f),
        (g_ui.speed_target_x >= 80.0f && g_ui.speed_target_x <= 140.0f),
        (g_ui.speed_target_x >= 1000.0f)
    };
    for (int i = 0; i < 4; i++) {
        draw_pill_btn(cr, L->btn_spd[i], spd_lbls[i],
                      spd_act[i], pt_in(L->btn_spd[i], mx, my),
                      (i == 3) ? 1.00 : 0.30, (i == 3) ? 0.68 : 0.88, (i == 3) ? 0.24 : 1.00, 9.2);
        set_tooltip_if_hovered(L->btn_spd[i], spd_tips[i]);
    }

    // 8 Interactive Tools
    static const char* tnames[8] = {
        "1 Inspect", "2 Stir", "3 Algae", "4 Meat",
        "5 Spawn", "6 Sculpt", "7 Mutate", "8 Grab"
    };
    static const char* ttips[8] = {
        "Inspect creatures, drag to pan camera, scroll to zoom [1]",
        "Stir fluid currents with directional momentum [2]",
        "Brush phytoplankton blooms onto the water [3]",
        "Drop carrion meat biomass for scavengers & predators [4]",
        "Spawn a living spore pod at cursor [5]",
        "Sculpt terrain: LMB raise islands/reefs, RMB carve deep water [6]",
        "Mutagen brush: induce rapid genetic mutations in nearby swimmers [7]",
        "Grab & transplant a living swimmer across the ocean [8]"
    };
    static const double tcol[8][3] = {
        {0.26, 0.84, 1.00}, {0.36, 0.92, 0.96}, {0.24, 0.94, 0.56}, {1.00, 0.36, 0.40},
        {0.82, 0.48, 1.00}, {0.98, 0.78, 0.34}, {0.96, 0.32, 0.96}, {1.00, 0.86, 0.28}
    };
    double tfont = (L->btn_tool[0].w < 64.0) ? 9.6 : 10.6;
    for (int i = 0; i < 8; i++) {
        draw_pill_btn(cr, L->btn_tool[i], tnames[i],
                      g_ui.active_tool == (i + 1),
                      pt_in(L->btn_tool[i], mx, my),
                      tcol[i][0], tcol[i][1], tcol[i][2], tfont);
        set_tooltip_if_hovered(L->btn_tool[i], ttips[i]);
    }

    // 6 Overlays (Ocean, Trophic, Flow, Algae, Biomes, Scent)
    static const char* onames[6] = { "Ocean", "Trophic", "Flow", "Algae", "Biomes", "Scent" };
    static const char* otips[6] = {
        "Natural bioluminescent ocean view [V]",
        "Trophic diet overlay: green=plant, gold=mixed, coral=meat",
        "Navier-Stokes fluid velocity & current streamlines",
        "Phytoplankton & nutrient detritus heatmap",
        "Regional Biomes & Temperature heatmap: Polar cold, Equatorial warm & Deep Trench",
        "Chemical Scent & Pheromone trails: blood plumes, prey odors & kin signals"
    };
    static const double ocol[6][3] = {
        {0.28, 0.84, 1.00}, // Ocean (cyan)
        {1.00, 0.62, 0.32}, // Trophic (coral-gold)
        {0.34, 0.94, 0.96}, // Flow (streamline aqua)
        {0.24, 0.94, 0.56}, // Algae (emerald)
        {0.92, 0.78, 0.36}, // Biomes (warm teal-amber)
        {0.72, 0.48, 1.00}  // Scent (electric violet-cyan)
    };
    double ofont = (L->btn_ov[0].w < 50.0) ? 9.4 : 10.4;
    for (int i = 0; i < 6; i++) {
        draw_pill_btn(cr, L->btn_ov[i], onames[i],
                      g_ui.overlay == i,
                      pt_in(L->btn_ov[i], mx, my),
                      ocol[i][0], ocol[i][1], ocol[i][2], ofont);
        set_tooltip_if_hovered(L->btn_ov[i], otips[i]);
    }

    // Bookmark & Snapshot Time-Travel
    draw_pill_btn(cr, L->btn_f5,  "Save*", 0, pt_in(L->btn_f5, mx, my),  1.00, 0.82, 0.25, 10.8);
    draw_pill_btn(cr, L->btn_f9,  "<<",    0, pt_in(L->btn_f9, mx, my),  0.30, 0.86, 1.00, 11.5);
    draw_pill_btn(cr, L->btn_f10, ">>",    0, pt_in(L->btn_f10, mx, my), 0.30, 0.86, 1.00, 11.5);
    set_tooltip_if_hovered(L->btn_f5,  "Save bookmarked SQLite world snapshot [F5]");
    set_tooltip_if_hovered(L->btn_f9,  "Rewind to previous SQLite snapshot [F9]");
    set_tooltip_if_hovered(L->btn_f10, "Step forward to next SQLite snapshot [F10]");
}

static void draw_curve(
    cairo_t* cr, double x, double y, double w, double h,
    int field_idx, double max_val, double r, double g, double b, int fill_area
) {
    if (g_ui.hist_count < 2) return;
    int n = g_ui.hist_count;
    if (max_val < 1e-4) max_val = 1.0;

    cairo_new_path(cr);
    for (int i = 0; i < n; i++) {
        double px = x + ((double)i / (double)(n - 1)) * w;
        double v = (double)g_ui.history[i * UI_HIST_STRIDE + field_idx];
        double norm = v / max_val;
        if (norm < 0.0) norm = 0.0;
        if (norm > 1.0) norm = 1.0;
        double py = y + h - norm * h;
        if (i == 0) cairo_move_to(cr, px, py);
        else cairo_line_to(cr, px, py);
    }
    cairo_set_line_width(cr, 1.85);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_source_rgba(cr, r, g, b, 0.96);
    cairo_stroke_preserve(cr);

    if (fill_area) {
        cairo_line_to(cr, x + w, y + h);
        cairo_line_to(cr, x, y + h);
        cairo_close_path(cr);
        cairo_pattern_t* fg = cairo_pattern_create_linear(x, y, x, y + h);
        cairo_pattern_add_color_stop_rgba(fg, 0.0, r, g, b, 0.24);
        cairo_pattern_add_color_stop_rgba(fg, 1.0, r, g, b, 0.01);
        cairo_set_source(cr, fg);
        cairo_fill(cr);
        cairo_pattern_destroy(fg);
    } else {
        cairo_new_path(cr);
    }
}

static void draw_life_curve(
    cairo_t* cr, double x, double y, double w, double h,
    int field_idx, double vmin, double vmax, double r, double g, double b, int fill_area
) {
    if (g_ui.hist_life_count < 2) return;
    int n = g_ui.hist_life_count;
    double span = vmax - vmin;
    if (span < 1e-4) span = 1.0;

    double last_px = x;
    double last_py = y + h;
    cairo_new_path(cr);
    for (int i = 0; i < n; i++) {
        double px = x + ((double)i / (double)(n - 1)) * w;
        double v = (double)g_ui.history_life[i * 3 + field_idx];
        double norm = (v - vmin) / span;
        if (norm < 0.0) norm = 0.0;
        if (norm > 1.0) norm = 1.0;
        double py = y + h - norm * h;
        if (i == 0) cairo_move_to(cr, px, py);
        else cairo_line_to(cr, px, py);
        last_px = px;
        last_py = py;
    }
    cairo_set_line_width(cr, 1.85);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_source_rgba(cr, r, g, b, 0.96);
    cairo_stroke_preserve(cr);

    if (fill_area) {
        cairo_line_to(cr, x + w, y + h);
        cairo_line_to(cr, x, y + h);
        cairo_close_path(cr);
        cairo_pattern_t* fg = cairo_pattern_create_linear(x, y, x, y + h);
        cairo_pattern_add_color_stop_rgba(fg, 0.0, r, g, b, 0.16);
        cairo_pattern_add_color_stop_rgba(fg, 1.0, r, g, b, 0.01);
        cairo_set_source(cr, fg);
        cairo_fill(cr);
        cairo_pattern_destroy(fg);
    } else {
        cairo_new_path(cr);
    }

    // Crisp endpoint dot on latest sample
    cairo_arc(cr, last_px, last_py, 2.5, 0.0, 2.0 * M_PI);
    cairo_set_source_rgba(cr, r, g, b, 0.98);
    cairo_fill(cr);
}

static double draw_legend_chip_rtl(
    cairo_t* cr, double rx, double cy, const char* text,
    double r, double g, double b, double font_sz
) {
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, font_sz);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, text, &ext);
    double pad_x = 4.5;
    double cw = ext.width + pad_x * 2.0 + 7.5;
    double ch = font_sz + 4.8;
    double cx0 = rx - cw;
    double cy0 = cy - ch * 0.5;

    rounded_rect(cr, cx0, cy0, cw, ch, 4.0);
    cairo_set_source_rgba(cr, r, g, b, 0.15);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.8);
    cairo_set_source_rgba(cr, r, g, b, 0.55);
    cairo_stroke(cr);

    cairo_arc(cr, cx0 + 5.2, cy, 2.1, 0.0, 2.0 * M_PI);
    cairo_set_source_rgba(cr, r, g, b, 0.98);
    cairo_fill(cr);

    cairo_set_source_rgba(cr, r, g, b, 0.98);
    cairo_move_to(cr, cx0 + 9.8 - ext.x_bearing, cy - ext.height * 0.5 - ext.y_bearing);
    cairo_show_text(cr, text);
    return cx0 - 4.0;
}

static void draw_niche_atlas(cairo_t* cr, const UiLayout* L, int is_max) {
    static const char* const ax_lbls[3] = {
        "Diet \xc3\x97 Long",
        "Size \xc3\x97 Puberty",
        "Long \xc3\x97 Mut"
    };
    static const char* const ax_tips[3] = {
        "Plot Trophic Diet (0% Plant -> 100% Meat) vs Longevity Gene (1.1x -> 4.5x)",
        "Plot Adult Body Size (0.35 -> 1.45) vs Genetic Puberty Gate (35% -> 95%)",
        "Plot Longevity Gene (1.1x -> 4.5x) vs Global Mutability Gene (0.15x -> 3.5x)"
    };
    for (int i = 0; i < 3; i++) {
        int hov = pt_in(L->btn_niche_axis[i], (double)g_ui.mouse_x, (double)g_ui.mouse_y);
        draw_pill_btn(cr, L->btn_niche_axis[i], ax_lbls[i], g_ui.niche_axes == i, hov,
                      0.965, 0.788, 0.341, is_max ? 10.6 : 9.6);
        set_tooltip_if_hovered(L->btn_niche_axis[i], ax_tips[i]);
    }

    double pad_x    = is_max ? 18.0 : 14.0;
    double pad_bot  = is_max ? 16.0 : 10.0;
    double top_y    = is_max ? (L->charts_card.y + 40.0) : (L->charts_card.y + 54.0);
    double y_tick_w = is_max ? 46.0 : 36.0;
    double x_tick_h = is_max ? 30.0 : 24.0;

    double px = L->charts_card.x + pad_x + y_tick_w;
    double py = top_y;
    double pw = L->charts_card.w - pad_x * 2.0 - y_tick_w;
    double ph = (L->charts_card.y + L->charts_card.h - pad_bot - x_tick_h) - py;
    if (pw < 60.0 || ph < 50.0) return;

    // Axis metadata for selected preset
    const char* x_name = "DIET (Plant \xe2\x86\x92 Meat)";
    const char* y_name = "LONGEVITY";
    const char* x_ticks[3] = { "0%", "50%", "100%" };
    const char* y_ticks[3] = { "1.1\xc3\x97", "2.8\xc3\x97", "4.5\xc3\x97" };
    const char* q_bl = "r-Grazers";
    const char* q_tl = "K-Grazers";
    const char* q_br = "Ambushers";
    const char* q_tr = "Apex Titans";
    double x_min = 0.0, x_max = 1.0;
    double y_min = 1.10, y_max = 4.50;

    if (g_ui.niche_axes == 1) {
        x_name = "ADULT SIZE (Body Scale)";
        y_name = "PUBERTY";
        x_ticks[0] = "0.35"; x_ticks[1] = "0.90"; x_ticks[2] = "1.45";
        y_ticks[0] = "35%";  y_ticks[1] = "65%";  y_ticks[2] = "95%";
        q_bl = "Tiny Fast";  q_tl = "Tiny Late";
        q_br = "Giant Fast"; q_tr = "Giant Late";
        x_min = 0.35; x_max = 1.45;
        y_min = 0.35; y_max = 0.95;
    } else if (g_ui.niche_axes == 2) {
        x_name = "LONGEVITY GENE";
        y_name = "MUTABILITY";
        x_ticks[0] = "1.1\xc3\x97";  x_ticks[1] = "2.8\xc3\x97";  x_ticks[2] = "4.5\xc3\x97";
        y_ticks[0] = "0.15\xc3\x97"; y_ticks[1] = "1.8\xc3\x97";  y_ticks[2] = "3.5\xc3\x97";
        q_bl = "Stable Fast";   q_tl = "Volatile Fast";
        q_br = "Stable Elders"; q_tr = "Volatile Elders";
        x_min = 1.10; x_max = 4.50;
        y_min = 0.15; y_max = 3.50;
    }

    // Plot canvas background + crisp frame
    Rect plot_r = { px, py, pw, ph };
    rounded_rect(cr, px, py, pw, ph, 7.0);
    cairo_set_source_rgba(cr, 0.01, 0.03, 0.06, 0.64);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.32, 0.72, 0.96, 0.18);
    cairo_stroke(cr);

    // 4x4 dark grid
    cairo_set_line_width(cr, 0.7);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.055);
    for (int i = 1; i < 4; i++) {
        double frac = (double)i * 0.25;
        double gx = px + pw * frac;
        double gy = py + ph * frac;
        cairo_move_to(cr, gx, py + 2.0); cairo_line_to(cr, gx, py + ph - 2.0);
        cairo_move_to(cr, px + 2.0, gy); cairo_line_to(cr, px + pw - 2.0, gy);
    }
    cairo_stroke(cr);

    // Subtle dashed center quadrant guide lines
    static const double dash_q[2] = { 4.0, 4.0 };
    cairo_save(cr);
    cairo_set_dash(cr, dash_q, 2, 0.0);
    cairo_set_line_width(cr, 0.95);
    cairo_set_source_rgba(cr, 0.45, 0.80, 1.00, 0.18);
    cairo_move_to(cr, px + pw * 0.5, py + 3.0);
    cairo_line_to(cr, px + pw * 0.5, py + ph - 3.0);
    cairo_move_to(cr, px + 3.0, py + ph * 0.5);
    cairo_line_to(cr, px + pw - 3.0, py + ph * 0.5);
    cairo_stroke(cr);
    cairo_restore(cr);

    // Faint ecological guild watermarks tucked in the 4 quadrant corners
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, is_max ? 12.0 : 9.4);
    cairo_set_source_rgba(cr, 0.64, 0.84, 0.98, 0.30);
    cairo_text_extents_t ext;
    double wm_pad = is_max ? 10.0 : 7.0;
    // Top-left
    cairo_move_to(cr, px + wm_pad, py + (is_max ? 18.0 : 14.0));
    cairo_show_text(cr, q_tl);
    // Top-right
    cairo_text_extents(cr, q_tr, &ext);
    cairo_move_to(cr, px + pw - wm_pad - ext.width - ext.x_bearing, py + (is_max ? 18.0 : 14.0));
    cairo_show_text(cr, q_tr);
    // Bottom-left
    cairo_move_to(cr, px + wm_pad, py + ph - (is_max ? 9.0 : 6.0));
    cairo_show_text(cr, q_bl);
    // Bottom-right
    cairo_text_extents(cr, q_br, &ext);
    cairo_move_to(cr, px + pw - wm_pad - ext.width - ext.x_bearing, py + ph - (is_max ? 9.0 : 6.0));
    cairo_show_text(cr, q_br);

    // Render live RGB scatterplot dots (clipped inside plot canvas)
    int32_t ndots = pelagic_niche_dot_count();
    if (ndots > 0) {
        cairo_save(cr);
        rounded_rect(cr, px + 1.0, py + 1.0, pw - 2.0, ph - 2.0, 6.0);
        cairo_clip(cr);

        double inv_xr = 1.0 / fmax(1e-6, x_max - x_min);
        double inv_yr = 1.0 / fmax(1e-6, y_max - y_min);
        double r_halo = is_max ? 5.6 : 3.6;
        double r_core = is_max ? 2.9 : 1.9;
        double inner_pad = is_max ? 6.0 : 4.0;
        double ipw = fmax(10.0, pw - inner_pad * 2.0);
        double iph = fmax(10.0, ph - inner_pad * 2.0);

        for (int32_t i = 0; i < ndots; i++) {
            const PelagicNicheDot* d = pelagic_niche_dot_get(i);
            if (!d) continue;
            double xv = (g_ui.niche_axes == 0) ? (double)d->diet
                      : (g_ui.niche_axes == 1) ? (double)d->mass
                      : (double)d->longevity;
            double yv = (g_ui.niche_axes == 0) ? (double)d->longevity
                      : (g_ui.niche_axes == 1) ? (double)d->repro_mat
                      : (double)d->mut_global;
            double tx = (xv - x_min) * inv_xr;
            double ty = (yv - y_min) * inv_yr;
            if (tx < 0.0) tx = 0.0;
            if (tx > 1.0) tx = 1.0;
            if (ty < 0.0) ty = 0.0;
            if (ty > 1.0) ty = 1.0;

            double dx = px + inner_pad + tx * ipw;
            double dy = py + inner_pad + (1.0 - ty) * iph;

            double dr = fmax(0.18, fmin(1.0, (double)d->rgb[0]));
            double dg = fmax(0.18, fmin(1.0, (double)d->rgb[1]));
            double db = fmax(0.18, fmin(1.0, (double)d->rgb[2]));

            // Soft glow halo
            cairo_set_source_rgba(cr, dr, dg, db, 0.24);
            cairo_arc(cr, dx, dy, r_halo, 0.0, 2.0 * M_PI);
            cairo_fill(cr);

            // Crisp luminous core
            double cr_c = fmin(1.0, dr * 1.14 + 0.14);
            double cg_c = fmin(1.0, dg * 1.14 + 0.14);
            double cb_c = fmin(1.0, db * 1.14 + 0.14);
            cairo_set_source_rgba(cr, cr_c, cg_c, cb_c, 0.94);
            cairo_arc(cr, dx, dy, r_core, 0.0, 2.0 * M_PI);
            cairo_fill(cr);
        }
        cairo_restore(cr);
    } else {
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, is_max ? 12.0 : 10.2);
        cairo_set_source_rgba(cr, 0.58, 0.76, 0.88, 0.76);
        const char* msg = "Sampling live swimmers for r-vs-K Niche Atlas...";
        cairo_text_extents(cr, msg, &ext);
        cairo_move_to(cr, px + (pw - ext.width) * 0.5 - ext.x_bearing, py + ph * 0.52);
        cairo_show_text(cr, msg);
    }

    // Y-axis numeric ticks (left of plot)
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, is_max ? 9.8 : 8.4);
    cairo_set_source_rgba(cr, 0.66, 0.82, 0.94, 0.82);
    double y_tick_pos[3] = { py + ph - 2.0, py + ph * 0.5 + 3.0, py + 9.0 };
    for (int i = 0; i < 3; i++) {
        cairo_text_extents(cr, y_ticks[i], &ext);
        cairo_move_to(cr, px - 5.0 - ext.width - ext.x_bearing, y_tick_pos[i]);
        cairo_show_text(cr, y_ticks[i]);
    }

    // Rotated Y-axis title along far left margin (in maximized mode) or compact label
    if (is_max) {
        cairo_save(cr);
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 10.2);
        cairo_set_source_rgba(cr, 0.74, 0.88, 0.98, 0.84);
        cairo_text_extents(cr, y_name, &ext);
        cairo_translate(cr, L->charts_card.x + 13.0, py + ph * 0.5 + ext.width * 0.5);
        cairo_rotate(cr, -M_PI * 0.5);
        cairo_move_to(cr, 0.0, 0.0);
        cairo_show_text(cr, y_name);
        cairo_restore(cr);
    }

    // X-axis numeric ticks + centered X-axis label below plot
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, is_max ? 9.8 : 8.4);
    cairo_set_source_rgba(cr, 0.66, 0.82, 0.94, 0.82);
    double ty_lbl = py + ph + (is_max ? 12.0 : 10.0);
    // Left tick
    cairo_move_to(cr, px + 2.0, ty_lbl);
    cairo_show_text(cr, x_ticks[0]);
    // Mid tick
    cairo_text_extents(cr, x_ticks[1], &ext);
    cairo_move_to(cr, px + pw * 0.5 - ext.width * 0.5 - ext.x_bearing, ty_lbl);
    cairo_show_text(cr, x_ticks[1]);
    // Right tick
    cairo_text_extents(cr, x_ticks[2], &ext);
    cairo_move_to(cr, px + pw - 2.0 - ext.width - ext.x_bearing, ty_lbl);
    cairo_show_text(cr, x_ticks[2]);

    // Centered X-axis title
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, is_max ? 10.6 : 9.2);
    cairo_set_source_rgba(cr, 0.78, 0.92, 1.00, 0.90);
    char axis_footer[80];
    if (is_max) {
        snprintf(axis_footer, sizeof(axis_footer), "%s", x_name);
    } else {
        snprintf(axis_footer, sizeof(axis_footer), "%s  vs  %s", x_name, y_name);
    }
    cairo_text_extents(cr, axis_footer, &ext);
    cairo_move_to(cr, px + (pw - ext.width) * 0.5 - ext.x_bearing,
                  py + ph + (is_max ? 25.0 : 21.0));
    cairo_show_text(cr, axis_footer);

    set_tooltip_if_hovered(plot_r,
        "Live r-vs-K Ecological Niche Atlas: each glowing dot is a living swimmer colored by its species RGB");
}

static void draw_charts_card(cairo_t* cr, const UiLayout* L) {
    if (!g_ui.show_charts) return;
    if (g_ui.min_charts) {
        char plbl[48];
        if (g_ui.pop >= 1000) {
            snprintf(plbl, sizeof(plbl), "Charts · Pop %.1fk", (double)g_ui.pop / 1000.0);
        } else {
            snprintf(plbl, sizeof(plbl), "Charts · Pop %d", g_ui.pop);
        }
        draw_min_pill(cr, L->charts_card, plbl, 0.24, 0.86, 1.00,
                      "Click to expand live Evolution Trends & r-vs-K Niche Atlas");
        return;
    }

    int is_max = (g_ui.max_pane == 1);
    if (is_max) {
        cairo_set_source_rgba(cr, 0.01, 0.025, 0.055, 0.56);
        cairo_rectangle(cr, 0.0, 0.0, (double)g_ui.width, (double)g_ui.height);
        cairo_fill(cr);
    }

    draw_glass_panel(cr, L->charts_card, is_max ? 16.0 : 12.0, is_max ? 0.90 : 0.78);

    // Top Header Controls: [Trends] [Niche Atlas] mode tabs + right status badge + Min/Max buttons
    draw_pill_btn(cr, L->btn_chart_mode[0], "Trends", g_ui.chart_mode == 0,
                  pt_in(L->btn_chart_mode[0], (double)g_ui.mouse_x, (double)g_ui.mouse_y),
                  0.24, 0.86, 1.00, is_max ? 10.8 : 9.6);
    draw_pill_btn(cr, L->btn_chart_mode[1], "Niche Atlas", g_ui.chart_mode == 1,
                  pt_in(L->btn_chart_mode[1], (double)g_ui.mouse_x, (double)g_ui.mouse_y),
                  0.965, 0.788, 0.341, is_max ? 10.8 : 9.6);
    set_tooltip_if_hovered(L->btn_chart_mode[0], "Time-series evolution curves: Diet Spectrum, Traits & Life-History");
    set_tooltip_if_hovered(L->btn_chart_mode[1], "Live r-vs-K Ecological Niche Scatterplot of living swimmers");

    draw_pane_ctrl_btn(cr, L->btn_charts_min, 0, 0, "Minimize Charts to compact corner pill");
    draw_pane_ctrl_btn(cr, L->btn_charts_max, 1, is_max,
                       is_max ? "Restore Charts to corner card"
                              : "Expand Charts to full analytical viewport");

    char hdr_badge[64];
    if (g_ui.chart_mode == 1) {
        snprintf(hdr_badge, sizeof(hdr_badge), "%d live pts", pelagic_niche_dot_count());
    } else {
        snprintf(hdr_badge, sizeof(hdr_badge), "Run #%lld · S %lld/%d",
                 (long long)g_ui.db_run_id, (long long)g_ui.db_snap_id, g_ui.db_snap_count);
    }
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, is_max ? 10.4 : 9.0);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, hdr_badge, &ext);
    double lbl_rx = L->btn_charts_min.x - 8.0;
    double left_lim = (g_ui.chart_mode == 1 && is_max)
                      ? (L->btn_niche_axis[2].x + L->btn_niche_axis[2].w + 10.0)
                      : (L->btn_chart_mode[1].x + L->btn_chart_mode[1].w + 8.0);
    if (lbl_rx - ext.width > left_lim) {
        if (g_ui.chart_mode == 1) {
            cairo_set_source_rgba(cr, 0.965, 0.84, 0.44, 0.90);
        } else {
            cairo_set_source_rgba(cr, 0.56, 0.76, 0.88, 0.84);
        }
        cairo_move_to(cr, lbl_rx - ext.width - ext.x_bearing,
                      L->charts_card.y + (is_max ? 22.0 : 19.5));
        cairo_show_text(cr, hdr_badge);
    }

    if (g_ui.chart_mode == 1) {
        draw_niche_atlas(cr, L, is_max);
        return;
    }

    double pad_x   = is_max ? 18.0 : 14.0;
    double pad_top = is_max ? 38.0 : 30.0;
    double pad_bot = is_max ? 14.0 : 10.0;
    double hdr_h   = is_max ? 21.0 : 16.0;
    double sec_gap = is_max ? 10.0 : 6.0;

    double x = L->charts_card.x + pad_x;
    double y = L->charts_card.y + pad_top;
    double w = L->charts_card.w - pad_x * 2.0;

    double plots_total = L->charts_card.h - pad_top - pad_bot - hdr_h * 3.0 - sec_gap * 2.0;
    double ph = fmax(40.0, plots_total / 3.0);
    int grid_n = is_max ? 4 : 3;

    // ---- PLOT 1: DIET SPECTRUM (Plant / Mix / Meat) ----
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, is_max ? 12.2 : 10.2);
    cairo_set_source_rgba(cr, 0.72, 0.88, 0.98, 0.96);
    cairo_move_to(cr, x, y + (is_max ? 12.0 : 10.0));
    cairo_show_text(cr, is_max ? "DIET SPECTRUM & LOTKA-VOLTERRA DYNAMICS (Plant / Mix / Meat)"
                               : "DIET SPECTRUM (Plant / Mix / Meat)");

    double p1y = y + hdr_h;
    double p1h = ph;
    rounded_rect(cr, x, p1y, w, p1h, 6.0);
    cairo_set_source_rgba(cr, 0.01, 0.03, 0.06, 0.54);
    cairo_fill(cr);

    cairo_set_line_width(cr, 0.7);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.07);
    for (int i = 1; i < grid_n; i++) {
        double gy = p1y + p1h * ((double)i / (double)grid_n);
        cairo_move_to(cr, x + 2.0, gy); cairo_line_to(cr, x + w - 2.0, gy);
    }
    cairo_stroke(cr);

    double max_pop = 600.0;
    for (int i = 0; i < g_ui.hist_count; i++) {
        for (int k = 1; k <= 3; k++) {
            double v = (double)g_ui.history[i * UI_HIST_STRIDE + k];
            if (v > max_pop) max_pop = v;
        }
    }
    max_pop *= 1.12;
    if (g_ui.hist_count >= 2) {
        draw_curve(cr, x + 2.0, p1y + 4.0, w - 4.0, p1h - 6.0, 1, max_pop, 0.24, 0.94, 0.56, 1);
        draw_curve(cr, x + 2.0, p1y + 4.0, w - 4.0, p1h - 6.0, 2, max_pop, 1.00, 0.78, 0.24, 1);
        draw_curve(cr, x + 2.0, p1y + 4.0, w - 4.0, p1h - 6.0, 3, max_pop, 1.00, 0.36, 0.38, 1);
        if (is_max) {
            char ylbl[24];
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 9.6);
            cairo_set_source_rgba(cr, 0.62, 0.80, 0.92, 0.76);
            snprintf(ylbl, sizeof(ylbl), "%d", (int)(max_pop + 0.5));
            cairo_move_to(cr, x + 6.0, p1y + 13.0);
            cairo_show_text(cr, ylbl);
            snprintf(ylbl, sizeof(ylbl), "%d", (int)(max_pop * 0.5 + 0.5));
            cairo_move_to(cr, x + 6.0, p1y + p1h * 0.5 + 4.0);
            cairo_show_text(cr, ylbl);
        }
    } else {
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 10.4);
        cairo_set_source_rgba(cr, 0.55, 0.72, 0.85, 0.72);
        cairo_move_to(cr, x + 12.0, p1y + p1h * 0.54);
        cairo_show_text(cr, "Collecting live census history (SQLite auto-logged)...");
    }

    // ---- PLOT 2: TRAIT EVOLUTION (Armor / Jaws / Venom) ----
    double t2y = p1y + p1h + sec_gap;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, is_max ? 12.6 : 10.4);
    cairo_set_source_rgba(cr, 0.72, 0.88, 0.98, 0.96);
    cairo_move_to(cr, x, t2y + (is_max ? 13.0 : 11.0));
    cairo_show_text(cr, is_max ? "TRAIT EVOLUTION (Armor / Jaws / Venom)" : "TRAIT EVOLUTION");

    char tleg[96];
    snprintf(tleg, sizeof(tleg), "Arm %d%%  Jaw %d%%  Tox %d%%",
             (int)(g_ui.avg_arm * 100.0f + 0.5f),
             (int)(g_ui.avg_jaw * 100.0f + 0.5f),
             (int)(g_ui.avg_tox * 100.0f + 0.5f));
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, is_max ? 10.6 : 9.4);
    cairo_text_extents(cr, tleg, &ext);
    cairo_set_source_rgba(cr, 0.74, 0.86, 0.96, 0.88);
    cairo_move_to(cr, x + w - ext.width - ext.x_bearing, t2y + (is_max ? 13.0 : 11.0));
    cairo_show_text(cr, tleg);

    double p2y = t2y + hdr_h;
    double p2h = ph;
    rounded_rect(cr, x, p2y, w, p2h, 6.0);
    cairo_set_source_rgba(cr, 0.01, 0.03, 0.06, 0.54);
    cairo_fill(cr);

    cairo_set_line_width(cr, 0.7);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.07);
    for (int i = 1; i < grid_n; i++) {
        double gy = p2y + p2h * ((double)i / (double)grid_n);
        cairo_move_to(cr, x + 2.0, gy); cairo_line_to(cr, x + w - 2.0, gy);
    }
    cairo_stroke(cr);

    if (g_ui.hist_count >= 2) {
        draw_curve(cr, x + 2.0, p2y + 4.0, w - 4.0, p2h - 6.0, 4, 1.0, 0.72, 0.84, 0.96, 0);
        draw_curve(cr, x + 2.0, p2y + 4.0, w - 4.0, p2h - 6.0, 5, 1.0, 1.00, 0.38, 0.42, 0);
        draw_curve(cr, x + 2.0, p2y + 4.0, w - 4.0, p2h - 6.0, 6, 1.0, 0.76, 0.44, 1.00, 0);
        if (is_max) {
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 9.6);
            cairo_set_source_rgba(cr, 0.62, 0.80, 0.92, 0.76);
            cairo_move_to(cr, x + 6.0, p2y + 13.0);
            cairo_show_text(cr, "100%");
            cairo_move_to(cr, x + 6.0, p2y + p2h * 0.5 + 4.0);
            cairo_show_text(cr, "50%");
        }
    }

    // ---- PLOT 3: LIFE-HISTORY & EVOLVABILITY (Longevity / Puberty Gate / Mutability) ----
    double t3y = p2y + p2h + sec_gap;
    double chip_cy = t3y + hdr_h * 0.5 - 1.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, is_max ? 12.6 : 10.4);
    cairo_set_source_rgba(cr, 0.965, 0.788, 0.341, 0.96);
    cairo_move_to(cr, x, t3y + (is_max ? 13.0 : 11.0));
    cairo_show_text(cr, is_max ? "LIFE-HISTORY & EVOLVABILITY (Longevity / Puberty / Mutability)"
                               : "LIFE-HISTORY & EVO");

    // Right-aligned live legend chips showing exact latest values
    char c_long[24], c_pub[24], c_mut[24];
    if (g_ui.hist_life_count > 0) {
        const float* last = g_ui.history_life + (g_ui.hist_life_count - 1) * 3;
        snprintf(c_long, sizeof(c_long), "Long %.1f\xc3\x97", (double)last[0]);
        snprintf(c_pub,  sizeof(c_pub),  "Pub %d%%",           (int)(last[1] * 100.0f + 0.5f));
        snprintf(c_mut,  sizeof(c_mut),  "Mut %.2f\xc3\x97",   (double)last[2]);
    } else {
        snprintf(c_long, sizeof(c_long), "Long --");
        snprintf(c_pub,  sizeof(c_pub),  "Pub --");
        snprintf(c_mut,  sizeof(c_mut),  "Mut --");
    }
    double chip_fsz = is_max ? 10.2 : 8.6;
    double chip_rx  = x + w;
    chip_rx = draw_legend_chip_rtl(cr, chip_rx, chip_cy, c_mut,  0.784, 0.486, 1.000, chip_fsz); // #C87CFF
    chip_rx = draw_legend_chip_rtl(cr, chip_rx, chip_cy, c_pub,  0.239, 0.898, 0.627, chip_fsz); // #3DE5A0
    (void)    draw_legend_chip_rtl(cr, chip_rx, chip_cy, c_long, 0.965, 0.788, 0.341, chip_fsz); // #F6C957

    double p3y = t3y + hdr_h;
    double p3h = fmax(40.0, L->charts_card.y + L->charts_card.h - p3y - pad_bot);
    Rect p3_rect = { x, p3y, w, p3h };
    rounded_rect(cr, p3_rect.x, p3_rect.y, p3_rect.w, p3_rect.h, 6.0);
    cairo_set_source_rgba(cr, 0.01, 0.03, 0.06, 0.54);
    cairo_fill(cr);

    cairo_set_line_width(cr, 0.7);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.07);
    for (int i = 1; i < grid_n; i++) {
        double gy = p3y + p3h * ((double)i / (double)grid_n);
        cairo_move_to(cr, x + 2.0, gy); cairo_line_to(cr, x + w - 2.0, gy);
    }
    cairo_stroke(cr);

    if (g_ui.hist_life_count >= 2) {
        // Longevity (1.1..4.5x) in warm gold #F6C957
        draw_life_curve(cr, x + 2.0, p3y + 4.0, w - 4.0, p3h - 6.0, 0, 1.10, 4.50, 0.965, 0.788, 0.341, 1);
        // Puberty Gate (0.35..0.95) in emerald #3DE5A0
        draw_life_curve(cr, x + 2.0, p3y + 4.0, w - 4.0, p3h - 6.0, 1, 0.35, 0.95, 0.239, 0.898, 0.627, 0);
        // Mutability (0.15..3.50x) in violet-magenta #C87CFF
        draw_life_curve(cr, x + 2.0, p3y + 4.0, w - 4.0, p3h - 6.0, 2, 0.15, 3.50, 0.784, 0.486, 1.000, 0);
        if (is_max) {
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 9.4);
            cairo_set_source_rgba(cr, 0.62, 0.80, 0.92, 0.76);
            cairo_move_to(cr, x + 6.0, p3y + 13.0);
            cairo_show_text(cr, "4.5\xc3\x97 | 95% | 3.5\xc3\x97");
            cairo_move_to(cr, x + 6.0, p3y + p3h - 5.0);
            cairo_show_text(cr, "1.1\xc3\x97 | 35% | 0.15\xc3\x97");
        }
    } else {
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 10.2);
        cairo_set_source_rgba(cr, 0.55, 0.72, 0.85, 0.72);
        cairo_move_to(cr, x + 12.0, p3y + p3h * 0.54);
        cairo_show_text(cr, "Collecting life-history & evolvability telemetry...");
    }
    set_tooltip_if_hovered(p3_rect,
        "Population averages: Longevity (gold 1.1-4.5x), Puberty Gate (emerald 35-95%), Mutability (violet 0.15-3.5x)");
}

static void draw_minimap_card(cairo_t* cr, const UiLayout* L) {
    if (!g_ui.show_minimap) return;
    if (g_ui.min_minimap) {
        draw_min_pill(cr, L->minimap_card, "Ocean Radar", 0.34, 0.90, 1.00,
                      "Click to expand Ocean Radar minimap");
        return;
    }
    draw_glass_panel(cr, L->minimap_card, 12.0, 0.82);

    // Header
    double hx = L->minimap_card.x + 10.0;
    double hy = L->minimap_card.y + 16.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgba(cr, 0.34, 0.90, 1.0, 0.96);
    cairo_move_to(cr, hx, hy);
    cairo_show_text(cr, "OCEAN RADAR");

    char zbuf[24];
    snprintf(zbuf, sizeof(zbuf), "%.1fx", (double)(g_ui.cam_zoom > 0.01f ? g_ui.cam_zoom : 1.0f));
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 9.4);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, zbuf, &ext);
    cairo_set_source_rgba(cr, 0.68, 0.84, 0.95, 0.86);
    cairo_move_to(cr, L->btn_minimap_min.x - 6.0 - ext.width - ext.x_bearing, hy);
    cairo_show_text(cr, zbuf);

    draw_pane_ctrl_btn(cr, L->btn_minimap_min, 0, 0, "Minimize Ocean Radar to compact pill");

    // Image & wrapped camera viewport clipped cleanly to minimap_img
    Rect img = L->minimap_img;
    cairo_save(cr);
    rounded_rect(cr, img.x, img.y, img.w, img.h, 5.0);
    cairo_clip(cr);

    if (g_ui.minimap_ready) {
        cairo_surface_t* ms = cairo_image_surface_create_for_data(
            (unsigned char*)g_ui.minimap_px,
            CAIRO_FORMAT_ARGB32,
            MINIMAP_W, MINIMAP_H,
            MINIMAP_W * 4
        );
        if (cairo_surface_status(ms) == CAIRO_STATUS_SUCCESS) {
            cairo_set_source_surface(cr, ms, img.x, img.y);
            cairo_paint(cr);
        }
        cairo_surface_destroy(ms);
    } else {
        cairo_set_source_rgba(cr, 0.02, 0.08, 0.14, 0.92);
        cairo_rectangle(cr, img.x, img.y, img.w, img.h);
        cairo_fill(cr);
        cairo_set_line_width(cr, 0.6);
        cairo_set_source_rgba(cr, 0.30, 0.78, 0.96, 0.16);
        for (int gx = 1; gx < 4; gx++) {
            double x = img.x + img.w * ((double)gx * 0.25);
            cairo_move_to(cr, x, img.y); cairo_line_to(cr, x, img.y + img.h);
        }
        for (int gy = 1; gy < 3; gy++) {
            double y = img.y + img.h * ((double)gy / 3.0);
            cairo_move_to(cr, img.x, y); cairo_line_to(cr, img.x + img.w, y);
        }
        cairo_stroke(cr);
    }

    // Wrapped toroidal camera viewport rectangle
    double du = fmin(1.0, fmax(0.025, (double)g_ui.view_du));
    double dv = fmin(1.0, fmax(0.025, (double)g_ui.view_dv));
    double cu = fmod((double)g_ui.cam_u, 1.0); if (cu < 0.0) cu += 1.0;
    double cv = fmod((double)g_ui.cam_v, 1.0); if (cv < 0.0) cv += 1.0;
    double u0 = fmod(cu - du * 0.5, 1.0);      if (u0 < 0.0) u0 += 1.0;
    double v0 = fmod(cv - dv * 0.5, 1.0);      if (v0 < 0.0) v0 += 1.0;

    for (int ox = -1; ox <= 0; ox++) {
        for (int oy = -1; oy <= 0; oy++) {
            double rx = img.x + (u0 + (double)ox) * img.w;
            double ry = img.y + (v0 + (double)oy) * img.h;
            double rw = du * img.w;
            double rh = dv * img.h;
            if (rx + rw < img.x || rx > img.x + img.w || ry + rh < img.y || ry > img.y + img.h) continue;
            cairo_rectangle(cr, rx, ry, rw, rh);
            cairo_set_source_rgba(cr, 0.30, 0.92, 1.0, 0.14);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.35);
            cairo_set_source_rgba(cr, 0.84, 0.98, 1.0, 0.94);
            cairo_stroke(cr);
        }
    }

    // Camera center reticle dot
    double cx = img.x + cu * img.w;
    double cy = img.y + cv * img.h;
    cairo_arc(cr, cx, cy, 2.0, 0.0, 2.0 * M_PI);
    cairo_set_source_rgba(cr, 1.0, 0.86, 0.32, 0.95);
    cairo_fill(cr);

    cairo_restore(cr);

    // Crisp outer frame
    rounded_rect(cr, img.x, img.y, img.w, img.h, 5.0);
    cairo_set_line_width(cr, 1.1);
    int hov = pt_in(img, (double)g_ui.mouse_x, (double)g_ui.mouse_y);
    cairo_set_source_rgba(cr, 0.36, 0.88, 1.0, hov ? 0.78 : 0.40);
    cairo_stroke(cr);

    set_tooltip_if_hovered(img, "Click or drag Ocean Radar to jump camera anywhere");
}

static void draw_leaders_card(cairo_t* cr, const UiLayout* L) {
    if (!g_ui.show_leaders) return;
    int32_t live_sp = pelagic_tree_living_count();
    if (g_ui.min_leaders) {
        char plbl[40];
        snprintf(plbl, sizeof(plbl), "Top Species (%d)", live_sp);
        draw_min_pill(cr, L->leaders_card, plbl, 1.00, 0.78, 0.28,
                      "Click to expand Top-5 Living Species Leaderboard");
        return;
    }
    draw_glass_panel(cr, L->leaders_card, 12.0, 0.82);

    double hx = L->leaders_card.x + 10.0;
    double hy = L->leaders_card.y + 17.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.4);
    cairo_set_source_rgba(cr, 1.00, 0.78, 0.28, 0.96);
    cairo_move_to(cr, hx, hy);
    cairo_show_text(cr, "TOP SPECIES");

    char lbuf[32];
    snprintf(lbuf, sizeof(lbuf), "%d live", live_sp);
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 9.4);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, lbuf, &ext);
    cairo_set_source_rgba(cr, 0.66, 0.84, 0.96, 0.86);
    cairo_move_to(cr, L->btn_leaders_min.x - 6.0 - ext.width - ext.x_bearing, hy);
    cairo_show_text(cr, lbuf);

    draw_pane_ctrl_btn(cr, L->btn_leaders_min, 0, 0, "Minimize Top Species to compact pill");

    int32_t top_idx[5];
    int32_t n = pelagic_tree_top_living(top_idx, 5);
    for (int i = 0; i < 5; i++) g_ui.leader_clade_ids[i] = 0;

    if (n <= 0) {
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 10.8);
        cairo_set_source_rgba(cr, 0.60, 0.76, 0.88, 0.75);
        cairo_move_to(cr, hx + 8.0, L->leaders_card.y + 82.0);
        cairo_show_text(cr, "Awaiting living clades...");
        return;
    }

    int32_t max_pop = 1;
    for (int i = 0; i < n && i < 5; i++) {
        const PelagicClade* c = pelagic_tree_get_clade(top_idx[i]);
        if (c && c->live_pop > max_pop) max_pop = c->live_pop;
    }

    double mx = (double)g_ui.mouse_x;
    double my = (double)g_ui.mouse_y;

    for (int i = 0; i < n && i < 5; i++) {
        const PelagicClade* c = pelagic_tree_get_clade(top_idx[i]);
        if (!c) continue;
        g_ui.leader_clade_ids[i] = c->id;

        Rect row = L->leader_row[i];
        int hov = pt_in(row, mx, my);
        int hil = (g_ui.highlight_clade_id > 0 && g_ui.highlight_clade_id == c->id);

        rounded_rect(cr, row.x, row.y, row.w, row.h, 5.0);
        if (hil) {
            cairo_set_source_rgba(cr, 1.00, 0.78, 0.26, 0.22);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.0);
            cairo_set_source_rgba(cr, 1.00, 0.80, 0.30, 0.78);
            cairo_stroke(cr);
        } else if (hov) {
            cairo_set_source_rgba(cr, 0.34, 0.86, 1.0, 0.16);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 0.9);
            cairo_set_source_rgba(cr, 0.44, 0.90, 1.0, 0.55);
            cairo_stroke(cr);
        } else {
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.03);
            cairo_fill(cr);
        }

        // Miniature modular body thumbnail
        draw_modular_body_cairo(cr, row.x + 14.0, row.y + row.h * 0.5, 17.0,
                                c->cur_body, c->cur_diet, c->cur_rgb, 0.96);

        // Diet color accent
        double dr = 0.24 + (double)c->cur_diet * 0.76;
        double dg = (c->cur_diet < 0.5f) ? (0.94 - (double)c->cur_diet * 0.32)
                                         : (0.78 - ((double)c->cur_diet - 0.5) * 0.84);
        double db = (c->cur_diet < 0.5f) ? (0.56 - (double)c->cur_diet * 0.64)
                                         : (0.24 + ((double)c->cur_diet - 0.5) * 0.28);

        // Latin species name (clamped cleanly so it never overlaps count)
        double tx = row.x + 28.0;
        char nbuf[32];
        snprintf(nbuf, sizeof(nbuf), "%.18s", c->sci_name[0] ? c->sci_name : "Clade");
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC,
                               (hov || hil) ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 10.2);
        cairo_set_source_rgba(cr, 0.90, 0.96, 1.0, (hov || hil) ? 0.98 : 0.90);
        cairo_move_to(cr, tx, row.y + 12.2);
        cairo_show_text(cr, nbuf);

        // Population count
        char pbuf[16];
        snprintf(pbuf, sizeof(pbuf), "%d", c->live_pop);
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.8);
        cairo_text_extents(cr, pbuf, &ext);
        cairo_set_source_rgba(cr, dr, dg, db, 0.96);
        cairo_move_to(cr, row.x + row.w - 6.0 - ext.width - ext.x_bearing, row.y + 12.2);
        cairo_show_text(cr, pbuf);

        // Mini live population bar under label
        double bar_w = row.w - 34.0;
        double frac = (double)c->live_pop / (double)max_pop;
        if (frac < 0.05) frac = 0.05;
        if (frac > 1.0) frac = 1.0;
        rounded_rect(cr, tx, row.y + 16.5, bar_w, 2.8, 1.4);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.08);
        cairo_fill(cr);
        rounded_rect(cr, tx, row.y + 16.5, bar_w * frac, 2.8, 1.4);
        cairo_set_source_rgba(cr, dr, dg, db, 0.88);
        cairo_fill(cr);

        set_tooltip_if_hovered(row, "Click to locate species in ocean & highlight its territory");
    }
}

static void draw_hall_card(cairo_t* cr, const UiLayout* L) {
    if (!g_ui.show_hall) return;
    if (g_ui.min_hall) {
        draw_min_pill(cr, L->hall_card, "Hall of Fame", 1.00, 0.80, 0.30,
                      "Click to expand Ocean Hall of Fame record holders");
        return;
    }

    draw_glass_panel(cr, L->hall_card, 12.0, 0.82);

    double hx = L->hall_card.x + 10.0;
    double hy = L->hall_card.y + 17.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.4);
    cairo_set_source_rgba(cr, 1.00, 0.82, 0.30, 0.98);
    cairo_move_to(cr, hx, hy);
    cairo_show_text(cr, "OCEAN HALL OF FAME");

    draw_pane_ctrl_btn(cr, L->btn_hall_min, 0, 0, "Minimize Hall of Fame to compact pill");

    static const char* const h_badge[HALL_COUNT] = {
        "OLD", "APEX", "MOM", "FAST", "GIANT", "MORPH"
    };
    static const char* const h_tip[HALL_COUNT] = {
        "Oldest living swimmer — click to jump Follow-Cam & inspect",
        "Apex Hunter (most kills) — click to jump Follow-Cam & inspect",
        "Most Prolific Parent (most births) — click to jump Follow-Cam & inspect",
        "Fastest living swimmer — click to jump Follow-Cam & inspect",
        "Largest biomass giant — click to jump Follow-Cam & inspect",
        "Most complex modular anatomy — click to jump Follow-Cam & inspect"
    };
    static const double h_col[HALL_COUNT][3] = {
        {1.00, 0.82, 0.28}, // OLD   (gold)
        {1.00, 0.38, 0.40}, // APEX  (coral)
        {0.28, 0.94, 0.58}, // MOM   (emerald)
        {0.30, 0.92, 1.00}, // FAST  (cyan)
        {0.98, 0.66, 0.26}, // GIANT (amber)
        {0.82, 0.46, 1.00}  // MORPH (violet)
    };

    double mx = (double)g_ui.mouse_x;
    double my = (double)g_ui.mouse_y;

    for (int cat = 0; cat < HALL_COUNT; cat++) {
        Rect row = L->hall_row[cat];
        const PelagicHallRecord* rec = pelagic_hall_get(cat);
        int valid = (rec && rec->valid);
        int hov = valid && pt_in(row, mx, my);

        rounded_rect(cr, row.x, row.y, row.w, row.h, 6.0);
        if (hov) {
            cairo_set_source_rgba(cr, h_col[cat][0], h_col[cat][1], h_col[cat][2], 0.18);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.0);
            cairo_set_source_rgba(cr, h_col[cat][0], h_col[cat][1], h_col[cat][2], 0.70);
            cairo_stroke(cr);
        } else {
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.035);
            cairo_fill(cr);
        }

        // Colored category badge pill
        Rect badge = { row.x + 3.0, row.y + 4.5, 40.0, 17.0 };
        rounded_rect(cr, badge.x, badge.y, badge.w, badge.h, 4.5);
        cairo_set_source_rgba(cr, h_col[cat][0], h_col[cat][1], h_col[cat][2], valid ? 0.22 : 0.09);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.85);
        cairo_set_source_rgba(cr, h_col[cat][0], h_col[cat][1], h_col[cat][2], valid ? 0.78 : 0.28);
        cairo_stroke(cr);

        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 8.4);
        cairo_text_extents_t bext;
        cairo_text_extents(cr, h_badge[cat], &bext);
        cairo_set_source_rgba(cr, h_col[cat][0], h_col[cat][1], h_col[cat][2], valid ? 0.98 : 0.45);
        cairo_move_to(cr, badge.x + (badge.w - bext.width) * 0.5 - bext.x_bearing,
                          badge.y + (badge.h - bext.height) * 0.5 - bext.y_bearing);
        cairo_show_text(cr, h_badge[cat]);

        if (!valid) {
            cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 9.6);
            cairo_set_source_rgba(cr, 0.56, 0.70, 0.82, 0.55);
            cairo_move_to(cr, row.x + 50.0, row.y + 16.5);
            cairo_show_text(cr, "Awaiting record holder...");
            continue;
        }

        // Miniature live modular creature icon
        draw_modular_body_cairo(cr, row.x + 56.0, row.y + row.h * 0.5, 19.0,
                                rec->body, rec->diet, rec->rgb, 0.96);

        // Stat value right-aligned
        char vbuf[28];
        if (cat == 0) {
            snprintf(vbuf, sizeof(vbuf), "%ds", (int)(rec->value + 0.5f));
        } else if (cat == 1) {
            int k = (int)(rec->value + 0.5f);
            snprintf(vbuf, sizeof(vbuf), "%d kill%s", k, (k == 1) ? "" : "s");
        } else if (cat == 2) {
            int b = (int)(rec->value + 0.5f);
            snprintf(vbuf, sizeof(vbuf), "%d kid%s", b, (b == 1) ? "" : "s");
        } else if (cat == 3) {
            snprintf(vbuf, sizeof(vbuf), "%.2f u/s", (double)rec->value);
        } else if (cat == 4) {
            snprintf(vbuf, sizeof(vbuf), "%.2f m", (double)rec->value);
        } else {
            snprintf(vbuf, sizeof(vbuf), "%d segs", (int)(rec->value + 0.5f));
        }
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.2);
        cairo_text_extents_t vext;
        cairo_text_extents(cr, vbuf, &vext);
        double vx = row.x + row.w - 6.0 - vext.width - vext.x_bearing;
        cairo_set_source_rgba(cr, h_col[cat][0], h_col[cat][1], h_col[cat][2], 0.96);
        cairo_move_to(cr, vx, row.y + 16.2);
        cairo_show_text(cr, vbuf);

        // Latin species name clipped cleanly left of stat value
        char nbuf[40];
        if (rec->sci_name[0] != '\0') snprintf(nbuf, sizeof(nbuf), "%s", rec->sci_name);
        else                          snprintf(nbuf, sizeof(nbuf), "Clade #C%d", rec->clade_id);
        double nx = row.x + 70.0;
        double nw = fmax(16.0, vx - nx - 5.0);
        cairo_save(cr);
        cairo_rectangle(cr, nx - 1.0, row.y, nw + 2.0, row.h);
        cairo_clip(cr);
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC,
                               hov ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 9.8);
        cairo_set_source_rgba(cr, 0.90, 0.96, 1.0, hov ? 1.0 : 0.90);
        cairo_move_to(cr, nx, row.y + 16.2);
        cairo_show_text(cr, nbuf);
        cairo_restore(cr);

        set_tooltip_if_hovered(row, h_tip[cat]);
    }
}

static int pointer_over_hud(const UiLayout* L, double mx, double my) {
    if (pt_in(L->top_bar, mx, my)) return 1;
    if (pt_in(L->dock, mx, my)) return 1;
    if (g_ui.show_lab && pt_in(L->lab_card, mx, my)) return 1;
    if (g_ui.show_charts && pt_in(L->charts_card, mx, my)) return 1;
    if (g_ui.has_selected && pt_in(L->inspect_card, mx, my)) return 1;
    if (g_ui.show_minimap && pt_in(L->minimap_card, mx, my)) return 1;
    if (g_ui.show_leaders && pt_in(L->leaders_card, mx, my)) return 1;
    if (g_ui.show_hall && pt_in(L->hall_card, mx, my)) return 1;
    return 0;
}

static void draw_hover_tag(cairo_t* cr, const UiLayout* L) {
    if (g_ui.hide_ui || !g_ui.hover_active) return;
    if (g_ui.show_start_menu || g_ui.show_tree || g_ui.show_help || g_ui.show_designer || g_ui.show_runs) return;
    if (g_ui.show_charts && !g_ui.min_charts && g_ui.max_pane == 1) return;
    if (pointer_over_hud(L, (double)g_ui.mouse_x, (double)g_ui.mouse_y)) return;

    const PelagicClade* cl = (g_ui.hover_clade > 0) ? pelagic_tree_find_by_id(g_ui.hover_clade) : NULL;
    char title[64];
    char sub[64];
    double dr, dg, db;

    if (g_ui.hover_alive < 0) {
        snprintf(title, sizeof(title), "Drifting Corpse #%d", g_ui.hover_gid);
        snprintf(sub, sizeof(sub), "Carrion · %d%% biomass", (int)(g_ui.hover_energy * 100.0f + 0.5f));
        dr = 0.84; dg = 0.80; db = 0.64;
    } else {
        if (cl && cl->sci_name[0]) snprintf(title, sizeof(title), "%s", cl->sci_name);
        else                       snprintf(title, sizeof(title), "Swimmer #%d", g_ui.hover_gid);
        snprintf(sub, sizeof(sub), "Gen %d · %d segs", g_ui.hover_gen, g_ui.hover_segs);
        if (g_ui.hover_diet < 0.35f)      { dr = 0.24; dg = 0.94; db = 0.56; }
        else if (g_ui.hover_diet > 0.65f) { dr = 1.00; dg = 0.36; db = 0.40; }
        else                              { dr = 1.00; dg = 0.78; db = 0.24; }
    }

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.4);
    cairo_text_extents_t e1;
    cairo_text_extents(cr, title, &e1);

    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 9.8);
    cairo_text_extents_t e2;
    cairo_text_extents(cr, sub, &e2);

    double tw = fmax(122.0, fmax(e1.width, e2.width) + 26.0);
    double th = 44.0;
    double tx = (double)g_ui.hover_sx + 16.0;
    double ty = (double)g_ui.hover_sy - 28.0;
    if (tx + tw > (double)g_ui.width - 10.0) tx = (double)g_ui.hover_sx - tw - 16.0;
    if (tx < 10.0) tx = 10.0;
    if (ty < 56.0) ty = (double)g_ui.hover_sy + 18.0;
    if (ty + th > L->dock.y - 8.0) ty = L->dock.y - th - 8.0;

    Rect tr = { tx, ty, tw, th };
    draw_glass_panel(cr, tr, 9.0, 0.88);

    // Diet indicator dot
    cairo_arc(cr, tx + 10.0, ty + 13.0, 3.6, 0.0, 2.0 * M_PI);
    cairo_set_source_rgba(cr, dr, dg, db, 0.98);
    cairo_fill(cr);

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.4);
    cairo_set_source_rgba(cr, 0.96, 0.99, 1.0, 0.98);
    cairo_move_to(cr, tx + 18.0, ty + 16.5);
    cairo_show_text(cr, title);

    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 9.6);
    cairo_set_source_rgba(cr, 0.72, 0.86, 0.96, 0.88);
    cairo_move_to(cr, tx + 10.0, ty + 30.0);
    cairo_show_text(cr, sub);

    // Tiny Energy bar
    float ef = g_ui.hover_energy;
    if (ef < 0.0f) ef = 0.0f;
    if (ef > 1.0f) ef = 1.0f;
    double bw = tw - 20.0;
    rounded_rect(cr, tx + 10.0, ty + 35.5, bw, 4.0, 2.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12);
    cairo_fill(cr);
    if (ef > 0.01f) {
        rounded_rect(cr, tx + 10.0, ty + 35.5, fmax(4.0, bw * (double)ef), 4.0, 2.0);
        cairo_set_source_rgba(cr, dr, dg, db, 0.95);
        cairo_fill(cr);
    }
}

static void draw_toast_and_brush(cairo_t* cr, const UiLayout* L) {
    int modal_open = g_ui.show_start_menu || g_ui.show_help || g_ui.show_tree
                  || g_ui.show_designer || g_ui.show_runs;
    double mx = (double)g_ui.mouse_x;
    double my = (double)g_ui.mouse_y;

    // Color-coded visual tool brush feedback (Tools 2..8)
    if (!g_ui.hide_ui && !modal_open && g_ui.active_tool >= 2 && g_ui.active_tool <= 8) {
        if (!pointer_over_hud(L, mx, my)) {
            static const double bc[7][3] = {
                {0.34, 0.92, 1.00}, // 2 Stir
                {0.24, 0.96, 0.56}, // 3 Algae
                {1.00, 0.36, 0.40}, // 4 Meat
                {0.82, 0.48, 1.00}, // 5 Spawn
                {0.98, 0.78, 0.34}, // 6 Sculpt
                {0.96, 0.32, 0.96}, // 7 Mutate
                {1.00, 0.86, 0.28}  // 8 Grab
            };
            int bi = g_ui.active_tool - 2;
            double sc_div = (double)(g_ui.ui_scale > 0u ? g_ui.ui_scale : 1u);
            double rad = (g_ui.active_tool == 5) ? 18.0
                       : (g_ui.active_tool == 8) ? 22.0
                       : ((double)g_ui.brush_radius_px / sc_div);
            if (rad < 10.0) rad = 10.0;

            cairo_arc(cr, mx, my, rad, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, bc[bi][0], bc[bi][1], bc[bi][2], 0.075);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.45);
            cairo_set_source_rgba(cr, bc[bi][0], bc[bi][1], bc[bi][2], 0.72);
            cairo_stroke(cr);

            // Tool 2 Stir: directional velocity vector arrow
            if (g_ui.active_tool == 2) {
                double vx = (double)g_ui.mouse_dx * 3.2;
                double vy = (double)g_ui.mouse_dy * 3.2;
                double vlen = hypot(vx, vy);
                if (vlen > 4.0) {
                    double cap = fmax(rad * 1.15, 56.0);
                    if (vlen > cap) {
                        vx *= cap / vlen;
                        vy *= cap / vlen;
                        vlen = cap;
                    }
                    double ex = mx + vx;
                    double ey = my + vy;
                    double ang = atan2(vy, vx);
                    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
                    cairo_set_line_width(cr, 2.2);
                    cairo_set_source_rgba(cr, 0.50, 0.96, 1.0, 0.92);
                    cairo_move_to(cr, mx, my);
                    cairo_line_to(cr, ex, ey);
                    cairo_stroke(cr);

                    double ah = 9.0;
                    cairo_move_to(cr, ex, ey);
                    cairo_line_to(cr, ex - cos(ang - 0.52) * ah, ey - sin(ang - 0.52) * ah);
                    cairo_move_to(cr, ex, ey);
                    cairo_line_to(cr, ex - cos(ang + 0.52) * ah, ey - sin(ang + 0.52) * ah);
                    cairo_stroke(cr);
                }
            }

            // Tool 6 Sculpt: LMB Raise / RMB Carve micro-hint
            if (g_ui.active_tool == 6) {
                const char* hint = "LMB Raise / RMB Carve";
                cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
                cairo_set_font_size(cr, 9.6);
                cairo_text_extents_t he;
                cairo_text_extents(cr, hint, &he);
                double hw = he.width + 14.0;
                double hh = 19.0;
                double hx = mx - hw * 0.5;
                double hy = my + rad + 8.0;
                if (hy + hh > L->dock.y - 6.0) hy = my - rad - hh - 8.0;
                if (hx < 8.0) hx = 8.0;
                if (hx + hw > (double)g_ui.width - 8.0) hx = (double)g_ui.width - hw - 8.0;
                rounded_rect(cr, hx, hy, hw, hh, 6.0);
                cairo_set_source_rgba(cr, 0.04, 0.09, 0.15, 0.84);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 0.9);
                cairo_set_source_rgba(cr, 0.98, 0.78, 0.34, 0.65);
                cairo_stroke(cr);
                cairo_set_source_rgba(cr, 1.0, 0.88, 0.56, 0.96);
                cairo_move_to(cr, hx + 7.0 - he.x_bearing, hy + 13.0);
                cairo_show_text(cr, hint);
            }

            // Tool 7 Mutagen: animated dashed radiation ring
            if (g_ui.active_tool == 7) {
                cairo_save(cr);
                double dashes[2] = { 6.0, 5.0 };
                cairo_set_dash(cr, dashes, 2, (double)g_ui.anim_time_s * 24.0);
                cairo_arc(cr, mx, my, rad * 0.72, 0.0, 2.0 * M_PI);
                cairo_set_line_width(cr, 1.3);
                cairo_set_source_rgba(cr, 1.0, 0.48, 1.0, 0.80);
                cairo_stroke(cr);
                cairo_restore(cr);
            }

            // Tool 8 Grab: 4 crosshair ticks
            if (g_ui.active_tool == 8) {
                cairo_set_line_width(cr, 1.5);
                cairo_set_source_rgba(cr, 1.0, 0.90, 0.42, 0.90);
                for (int k = 0; k < 4; k++) {
                    double a = (double)k * (M_PI * 0.5);
                    cairo_move_to(cr, mx + cos(a) * (rad - 6.0), my + sin(a) * (rad - 6.0));
                    cairo_line_to(cr, mx + cos(a) * (rad + 4.0), my + sin(a) * (rad + 4.0));
                }
                cairo_stroke(cr);
            }
        }
    }

    // Toast notification banner
    if (g_ui.toast_active && g_ui.toast[0] != '\0' && !modal_open) {
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 12.2);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, g_ui.toast, &ext);
        double tw = ext.width + 32.0;
        double tx = ((double)g_ui.width - tw) * 0.5;
        double ty = g_ui.hide_ui ? 16.0 : (L->top_bar.y + L->top_bar.h + 10.0);
        Rect tr = { tx, ty, tw, 30.0 };
        draw_glass_panel(cr, tr, 10.0, 0.88);
        cairo_set_source_rgba(cr, 0.34, 0.96, 0.72, 0.98);
        cairo_move_to(cr, tx + 16.0 - ext.x_bearing, ty + 19.5);
        cairo_show_text(cr, g_ui.toast);
    }
}

static void draw_tooltip(cairo_t* cr) {
    if (g_ui.hide_ui || g_ui.tooltip[0] == '\0') return;

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.0);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, g_ui.tooltip, &ext);

    double tw = ext.width + 18.0;
    double th = 24.0;
    double tx = (double)g_ui.mouse_x + 14.0;
    double ty = (double)g_ui.mouse_y - 32.0;
    if (ty < 8.0) ty = (double)g_ui.mouse_y + 20.0;
    if (tx + tw > (double)g_ui.width - 8.0) tx = (double)g_ui.width - tw - 8.0;
    if (tx < 8.0) tx = 8.0;
    if (ty + th > (double)g_ui.height - 8.0) ty = (double)g_ui.height - th - 8.0;

    Rect tr = { tx, ty, tw, th };
    draw_glass_panel(cr, tr, 7.0, 0.93);
    cairo_set_source_rgba(cr, 0.92, 0.97, 1.0, 0.98);
    cairo_move_to(cr, tx + 9.0 - ext.x_bearing, ty + 15.8);
    cairo_show_text(cr, g_ui.tooltip);
}

void pelagic_ui_render(void) {
    if (!g_ui.cr) return;
    cairo_t* cr = g_ui.cr;

    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);

    g_ui.tooltip[0] = '\0';
    UiLayout L = compute_layout((double)g_ui.width, (double)g_ui.height);

    if (g_ui.show_start_menu) {
        // Pure Main Menu title screen over the live ocean backdrop (no in-game HUD clutter!)
        draw_start_menu_modal(cr, &L);
        draw_tooltip(cr);
        cairo_surface_flush(g_ui.surface);
        return;
    }

    if (!g_ui.hide_ui) {
        draw_top_bar(cr, &L);
        if (g_ui.show_lab) {
            if (g_ui.min_lab) {
                draw_min_pill(cr, L.lab_card, "Ocean Lab", 0.24, 0.94, 0.68,
                              "Click to expand Ocean Lab & Sandbox Controls");
            } else {
                draw_lab_drawer(cr, &L);
                draw_pane_ctrl_btn(cr, L.btn_lab_min, 0, 0, "Minimize Ocean Lab to compact pill");
            }
        }
        draw_dock(cr, &L);
        if (g_ui.min_charts || g_ui.max_pane != 1) {
            draw_charts_card(cr, &L);
        }
        draw_minimap_card(cr, &L);
        draw_leaders_card(cr, &L);
        draw_hall_card(cr, &L);
        if (g_ui.has_selected) {
            if (g_ui.min_inspect) {
                char ilbl[48];
                if (g_ui.sel_lineage > 0) {
                    snprintf(ilbl, sizeof(ilbl), "Inspect #C%d · G%d", g_ui.sel_lineage, g_ui.sel_gen);
                } else {
                    snprintf(ilbl, sizeof(ilbl), "Inspect #%d · G%d", g_ui.sel_global_id, g_ui.sel_gen);
                }
                draw_min_pill(cr, L.inspect_card, ilbl, 0.34, 0.90, 1.00,
                              "Click to expand Creature Inspector");
            } else {
                draw_inspector_card(cr, &L);
                draw_pane_ctrl_btn(cr, L.btn_ins_min, 0, 0, "Minimize Inspector to compact pill");
                draw_pane_ctrl_btn(cr, L.btn_ins_max, 1, g_ui.max_pane == 2,
                                   (g_ui.max_pane == 2) ? "Restore Inspector card size"
                                                        : "Expand Inspector for large Connectome & Anatomy");
            }
        }

        // Maximized Charts overlay sits cleanly above normal HUD cards
        if (g_ui.show_charts && !g_ui.min_charts && g_ui.max_pane == 1) {
            g_ui.tooltip[0] = '\0';
            draw_charts_card(cr, &L);
        }

        if (g_ui.show_start_menu || g_ui.show_tree || g_ui.show_designer
            || g_ui.show_runs || g_ui.show_help) {
            g_ui.tooltip[0] = '\0';
        }
        draw_tree_modal(cr, &L);
        draw_designer_modal(cr, &L);
        draw_runs_modal(cr, &L);
        draw_help_modal(cr, &L);
        draw_start_menu_modal(cr, &L);
    }

    draw_hover_tag(cr, &L);
    draw_toast_and_brush(cr, &L);
    draw_tooltip(cr);

    cairo_surface_flush(g_ui.surface);
}
