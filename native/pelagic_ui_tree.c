#include "pelagic_ui_internal.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// =========================================================================
// TREE OF LIFE 3.0 — TOP-DOWN EVOLUTIONARY OBSERVATORY & LIVE FOOD WEB
//   View 0: Top-Down Family Tree (Origins-style) + Fork Badges + Fossil Tips
//   View 1: Bibites-Style Nested Population Waterfall (Muller Plot)
//   View 2: Top-Down Spindle Tree (Hybrid Population-Width Branches)
//   View 3: Live Directed Food Web (Trophic Tiers, Predation & Grazing Web)
//   + 1-Click 2x High-Res PNG Export (2760x1540)
//   + Color-By (Species/Diet/Armor/Venom/Complexity)
//   + Era Milestone Horizons, Visual Limb-Diff, Ancestor-Chain Morph Scrubber,
//     RMB Compare Any Two, Mini 20x12 Biogeography Heatmap, Resurrect & Zoo
// =========================================================================

#define TREE_ZOOM_MIN      0.6
#define TREE_ZOOM_MAX      4.5
#define TREE_MAX_CHAIN     8
#define MULLER_MAX_SLICES  (TREE_HIST_SAMPLES + 2)
#define TERRAIN_CACHE_W    60
#define TERRAIN_CACHE_H    36
#define FW_MAX_NODES       24

// File-local interaction & layout caches updated each frame by draw_tree_modal()
static double  s_tree_born_y[TREE_MAX_CLADES];
static double  s_tree_half_w[TREE_MAX_CLADES];
static double  s_fw_node_r[TREE_MAX_CLADES];
static Rect    s_chain_rects[TREE_MAX_CHAIN];
static int32_t s_chain_ids[TREE_MAX_CHAIN];
static int32_t s_chain_count = 0;

// Muller waterfall static buffers (kept off the stack & reused for exact hit-testing!)
static double  s_muller_t[MULLER_MAX_SLICES];
static double  s_muller_sy[MULLER_MAX_SLICES];
static double  s_muller_pop[TREE_MAX_CLADES][MULLER_MAX_SLICES];
static double  s_muller_sub[TREE_MAX_CLADES][MULLER_MAX_SLICES];
static double  s_muller_xL[TREE_MAX_CLADES][MULLER_MAX_SLICES];
static double  s_muller_xR[TREE_MAX_CLADES][MULLER_MAX_SLICES];
static uint8_t s_muller_act[TREE_MAX_CLADES][MULLER_MAX_SLICES];
static int32_t s_muller_dfs[TREE_MAX_CLADES];
static int32_t s_muller_dfs_n = 0;
static int32_t s_muller_H     = 0;

// Cached 60x36 ocean/island silhouette for the mini 20x12 Species-Range Heatmap
static uint8_t  s_terrain_buf[TERRAIN_CACHE_W * TERRAIN_CACHE_H];
static uint32_t s_terrain_cfg   = 0xFFFFFFFFu;
static int      s_terrain_valid = 0;

// Drag pan & RMB edge tracking
static double   s_pan_origin_x = 0.0;
static double   s_pan_origin_y = 0.0;
static int      s_drag_moved   = 0;
static uint32_t s_prev_rmb     = 0u;
static float    s_last_anim_s  = 0.0f;

// =========================================================================
// SHARED HELPERS: TIME, COLOR-BY, STATUS & ZOOM/PAN
// =========================================================================

static double clamp01_d(double v) {
    if (v < 0.0) return 0.0;
    if (v > 1.0) return 1.0;
    return v;
}

static double lerp_d(double a, double b, double t) {
    return a + (b - a) * t;
}

static const char* spec_tag_name(int32_t tag) {
    switch (tag) {
        case 0: return "Primordial Founder";
        case 1: return "Limb Radiated";
        case 2: return "Armored Carapace";
        case 3: return "Venomous Stinger";
        case 4: return "Predatory Hunter";
        case 5: return "Swift Swimmer";
        case 6: return "Enhanced Sensor";
        case 8: return "Brood Evolution";
        default: return "Morphological Shift";
    }
}

static const char* extinct_cause_badge(int32_t cause) {
    switch (cause) {
        case EXTINCT_CAUSE_STARVED:    return "† Starved";
        case EXTINCT_CAUSE_PREDATED:   return "† Predated";
        case EXTINCT_CAUSE_OUTCOMPETE: return "† Outcompeted";
        case EXTINCT_CAUSE_MASS_EXT:   return "† Mass Extinction";
        default:                       return "† Extinct Fossil";
    }
}

static const char* clade_display_name(const PelagicClade* c, char* fallback, size_t cap) {
    if (c && c->sci_name[0] != '\0') return c->sci_name;
    snprintf(fallback, cap, "Species #C%d", c ? c->id : 0);
    return fallback;
}

static void format_tree_time(double mins, double max_t, char* out, size_t cap) {
    if (mins < 0.0) mins = 0.0;
    int total_m = (int)(mins + 0.5);
    if (total_m >= 1440) {
        int d = total_m / 1440;
        int h = (total_m % 1440) / 60;
        snprintf(out, cap, "%dd %dh", d, h);
    } else if (total_m >= 60) {
        int h = total_m / 60;
        int m = total_m % 60;
        snprintf(out, cap, "%dh %dm", h, m);
    } else if (max_t < 10.0) {
        snprintf(out, cap, "%.1fm", mins);
    } else {
        snprintf(out, cap, "%.0fm", mins);
    }
}

static double time_to_y(double t, double max_t, double y0, double y1) {
    double u = (max_t > 1e-6) ? clamp01_d(t / max_t) : 0.0;
    if (g_ui.tree_time_scale == 1) {
        u = pow(u, 2.2);
    }
    return y0 + u * (y1 - y0);
}

static void clade_color_rgb(
    const PelagicClade* c, int32_t color_mode,
    double* out_r, double* out_g, double* out_b
) {
    if (!c) { *out_r = 0.4; *out_g = 0.8; *out_b = 0.95; return; }
    int cm = ((color_mode % 5) + 5) % 5;
    if (cm == 1) {
        // Diet: emerald -> amber -> crimson
        double d = clamp01_d((double)c->cur_diet);
        if (d < 0.5) {
            double u = d * 2.0;
            *out_r = lerp_d(0.18, 1.00, u);
            *out_g = lerp_d(0.90, 0.78, u);
            *out_b = lerp_d(0.50, 0.22, u);
        } else {
            double u = (d - 0.5) * 2.0;
            *out_r = lerp_d(1.00, 0.98, u);
            *out_g = lerp_d(0.78, 0.28, u);
            *out_b = lerp_d(0.22, 0.34, u);
        }
    } else if (cm == 2) {
        // Armor: slate-blue -> bright metallic silver-ice
        double a = clamp01_d((double)c->cur_arm * 1.45);
        *out_r = lerp_d(0.24, 0.78, a);
        *out_g = lerp_d(0.36, 0.90, a);
        *out_b = lerp_d(0.52, 1.00, a);
    } else if (cm == 3) {
        // Venom: deep teal -> electric violet
        double v = clamp01_d((double)c->cur_tox * 1.60);
        *out_r = lerp_d(0.14, 0.84, v);
        *out_g = lerp_d(0.48, 0.32, v);
        *out_b = lerp_d(0.56, 1.00, v);
    } else if (cm == 4) {
        // Complexity: soft sky -> gold -> magenta by (cur_segs - 2)/10
        double k = clamp01_d(((double)c->cur_segs - 2.0) / 10.0);
        if (k < 0.5) {
            double u = k * 2.0;
            *out_r = lerp_d(0.28, 1.00, u);
            *out_g = lerp_d(0.74, 0.80, u);
            *out_b = lerp_d(0.98, 0.28, u);
        } else {
            double u = (k - 0.5) * 2.0;
            *out_r = lerp_d(1.00, 0.96, u);
            *out_g = lerp_d(0.80, 0.32, u);
            *out_b = lerp_d(0.28, 0.84, u);
        }
    } else {
        // 0 = Species: cur_rgb lifted slightly so dark lineages stay vivid
        double r = clamp01_d((double)c->cur_rgb[0]);
        double g = clamp01_d((double)c->cur_rgb[1]);
        double b = clamp01_d((double)c->cur_rgb[2]);
        double lum = 0.299 * r + 0.587 * g + 0.114 * b;
        double lift = (lum < 0.32) ? (0.32 - lum) * 0.85 : 0.08;
        *out_r = clamp01_d(r * 0.90 + lift + 0.06);
        *out_g = clamp01_d(g * 0.90 + lift + 0.06);
        *out_b = clamp01_d(b * 0.90 + lift + 0.08);
    }
}

static double tree_ensure_zoom(void) {
    if (g_ui.tree_zoom < 0.01) g_ui.tree_zoom = 1.0;
    if (g_ui.tree_zoom < TREE_ZOOM_MIN) g_ui.tree_zoom = TREE_ZOOM_MIN;
    if (g_ui.tree_zoom > TREE_ZOOM_MAX) g_ui.tree_zoom = TREE_ZOOM_MAX;
    return g_ui.tree_zoom;
}

static void tree_clamp_pan(const UiLayout* L) {
    double z = tree_ensure_zoom();
    double max_px = fmax(180.0, L->tree_plot.w * 0.55 * z);
    double max_py = fmax(180.0, L->tree_plot.h * 0.55 * z);
    if (g_ui.tree_pan_x < -max_px) g_ui.tree_pan_x = -max_px;
    if (g_ui.tree_pan_x >  max_px) g_ui.tree_pan_x =  max_px;
    if (g_ui.tree_pan_y < -max_py) g_ui.tree_pan_y = -max_py;
    if (g_ui.tree_pan_y >  max_py) g_ui.tree_pan_y =  max_py;
}

static void tree_apply_zoom(const UiLayout* L, double new_z) {
    double old_z = tree_ensure_zoom();
    if (new_z < TREE_ZOOM_MIN) new_z = TREE_ZOOM_MIN;
    if (new_z > TREE_ZOOM_MAX) new_z = TREE_ZOOM_MAX;
    double ratio = new_z / old_z;
    g_ui.tree_zoom = new_z;
    g_ui.tree_pan_x *= ratio;
    g_ui.tree_pan_y *= ratio;
    tree_clamp_pan(L);
}

static int find_clade_idx(int32_t id, int32_t cnt) {
    if (id <= 0) return -1;
    for (int32_t i = 0; i < cnt && i < TREE_MAX_CLADES; i++) {
        const PelagicClade* c = pelagic_tree_get_clade(i);
        if (c && c->id == id) return (int)i;
    }
    return -1;
}

static void mark_with_ancestors(int idx, int32_t cnt, int* vis) {
    int cur = idx;
    for (int guard = 0; guard < 64 && cur >= 0 && cur < cnt && cur < TREE_MAX_CLADES; guard++) {
        if (vis[cur]) break;
        vis[cur] = 1;
        const PelagicClade* c = pelagic_tree_get_clade(cur);
        if (!c || c->parent_id <= 0) break;
        int pidx = find_clade_idx(c->parent_id, cnt);
        if (pidx < 0 || pidx == cur) break;
        cur = pidx;
    }
}

static void sort_children_by_birth(int* children, int child_cnt) {
    for (int a = 1; a < child_cnt; a++) {
        int key = children[a];
        const PelagicClade* ck = pelagic_tree_get_clade(key);
        int b = a - 1;
        while (b >= 0) {
            const PelagicClade* cb = pelagic_tree_get_clade(children[b]);
            int greater = 0;
            if (cb && ck) {
                if (cb->born_min > ck->born_min) greater = 1;
                else if (cb->born_min == ck->born_min && cb->id > ck->id) greater = 1;
            }
            if (!greater) break;
            children[b + 1] = children[b];
            b--;
        }
        children[b + 1] = key;
    }
}

// Assign unique horizontal column index to EVERY visible clade (half children left, clade middle, half right)
static void tree_dfs_layout_x(
    int idx, int32_t cnt, const int* vis, int* visited,
    double* col_pos, int* next_col
) {
    if (idx < 0 || idx >= cnt || idx >= TREE_MAX_CLADES || visited[idx]) return;
    visited[idx] = 1;

    const PelagicClade* c = pelagic_tree_get_clade(idx);
    if (!c) return;

    int children[TREE_MAX_CLADES];
    int child_cnt = 0;
    for (int j = 0; j < cnt && j < TREE_MAX_CLADES; j++) {
        if (!vis[j] || visited[j]) continue;
        const PelagicClade* ch = pelagic_tree_get_clade(j);
        if (ch && ch->parent_id == c->id) {
            children[child_cnt++] = j;
        }
    }
    if (child_cnt > 1) sort_children_by_birth(children, child_cnt);

    int half = child_cnt / 2;
    for (int k = 0; k < half; k++) {
        tree_dfs_layout_x(children[k], cnt, vis, visited, col_pos, next_col);
    }
    col_pos[idx] = (double)(*next_col);
    (*next_col)++;
    for (int k = half; k < child_cnt; k++) {
        tree_dfs_layout_x(children[k], cnt, vis, visited, col_pos, next_col);
    }
}

// =========================================================================
// HIT-TESTING (TOP-DOWN TREE, MULLER WATERFALL & SPINDLE TREE)
// =========================================================================

static int32_t pick_clade_muller(double mx, double my, int* out_slice) {
    if (s_muller_H < 2 || s_muller_dfs_n <= 0) return -1;
    if (my < s_muller_sy[0] - 8.0 || my > s_muller_sy[s_muller_H - 1] + 8.0) return -1;

    int s = 0;
    for (int k = 0; k < s_muller_H - 1; k++) {
        if (my >= s_muller_sy[k] && my <= s_muller_sy[k + 1]) {
            s = k;
            break;
        }
        if (my > s_muller_sy[k + 1]) s = k;
    }
    double y0 = s_muller_sy[s];
    double y1 = s_muller_sy[s + 1];
    double frac = (fabs(y1 - y0) > 1e-4) ? clamp01_d((my - y0) / (y1 - y0)) : 0.0;
    if (out_slice) *out_slice = (frac >= 0.5) ? (s + 1) : s;

    // Reverse DFS order: deepest nested daughter wins over enclosing parent!
    for (int k = s_muller_dfs_n - 1; k >= 0; k--) {
        int idx = s_muller_dfs[k];
        if (idx < 0 || idx >= TREE_MAX_CLADES) continue;
        if (!s_muller_act[idx][s] && !s_muller_act[idx][s + 1]) continue;
        double xL = lerp_d(s_muller_xL[idx][s], s_muller_xL[idx][s + 1], frac);
        double xR = lerp_d(s_muller_xR[idx][s], s_muller_xR[idx][s + 1], frac);
        if (xR - xL < 1.5) {
            double mid = 0.5 * (xL + xR);
            xL = mid - 1.5;
            xR = mid + 1.5;
        }
        if (mx >= xL && mx <= xR) {
            const PelagicClade* c = pelagic_tree_get_clade(idx);
            if (c) return c->id;
        }
    }
    return -1;
}

static int32_t pick_clade_at(const UiLayout* L, double mx, double my) {
    if (!pt_in(L->tree_plot, mx, my)) return -1;

    if (g_ui.tree_view_mode == 1) {
        return pick_clade_muller(mx, my, NULL);
    }

    int32_t cnt = pelagic_tree_clade_count();
    if (cnt > TREE_MAX_CLADES) cnt = TREE_MAX_CLADES;

    if (g_ui.tree_view_mode == 3) {
        // Food Web: pick closest species orb (or its label pill just below)
        int32_t best_id = -1;
        double best_d2 = 1e18;
        for (int32_t i = 0; i < cnt; i++) {
            if (!g_ui.tree_node_vis[i]) continue;
            const PelagicClade* c = pelagic_tree_get_clade(i);
            if (!c) continue;
            double nr = fmax(22.0, s_fw_node_r[i] + 10.0);
            double dx = mx - g_ui.tree_node_x[i];
            double dy = my - g_ui.tree_node_y[i];
            double d2 = dx * dx + dy * dy;
            int hit_orb = (d2 <= nr * nr);
            int hit_lbl = (fabs(dx) <= fmax(34.0, nr * 1.45) &&
                           dy >= 0.0 && dy <= nr + 24.0);
            if ((hit_orb || hit_lbl) && d2 < best_d2) {
                best_d2 = d2;
                best_id = c->id;
            }
        }
        return best_id;
    }

    // Pass 1: closest tip node (living body icon or extinct fossil tip) within 26px
    int32_t best_id = -1;
    double best_d2 = 26.0 * 26.0;
    for (int32_t i = 0; i < cnt; i++) {
        if (!g_ui.tree_node_vis[i]) continue;
        const PelagicClade* c = pelagic_tree_get_clade(i);
        if (!c) continue;
        double dx = mx - g_ui.tree_node_x[i];
        double dy = my - g_ui.tree_node_y[i];
        double d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best_id = c->id;
        }
    }
    if (best_id > 0) return best_id;

    // Pass 2: clicking on a vertical lineage trunk, spindle ribbon, or bottom tip label
    double best_dx = 16.0;
    for (int32_t i = 0; i < cnt; i++) {
        if (!g_ui.tree_node_vis[i]) continue;
        const PelagicClade* c = pelagic_tree_get_clade(i);
        if (!c) continue;
        double ex = g_ui.tree_node_x[i];
        double sy = s_tree_born_y[i];
        double ey = g_ui.tree_node_y[i];
        double tol_x = fmax(12.0, s_tree_half_w[i] + 5.0);
        double dx = fabs(mx - ex);
        if (dx <= tol_x && dx < best_dx && my >= sy - 6.0 && my <= ey + 38.0) {
            best_dx = dx;
            best_id = c->id;
        }
    }
    return best_id;
}

// =========================================================================
// MOUSE INPUT HANDLER (VIEWS, FILTERS, COLOR-BY, PAN/ZOOM, RMB COMPARE,
//                      MORPH SCRUBBER, RESURRECT & SAVE TO ZOO)
// =========================================================================

int32_t handle_tree_mouse(
    const UiLayout* L, double mx, double my,
    uint32_t buttons, int left_click, int left_rel, float scroll_dy
) {
    if (!g_ui.show_tree) {
        g_ui.tree_dragging = 0;
        s_prev_rmb = 0u;
        return UI_ACT_NONE;
    }

    uint32_t rmb_now = (buttons & 2u) != 0u ? 1u : 0u;
    int right_click  = (rmb_now != 0u && s_prev_rmb == 0u);
    s_prev_rmb = rmb_now;

    // Right-click on any clade inside tree_plot -> Compare Any Two!
    if (right_click && pt_in(L->tree_plot, mx, my)) {
        int32_t picked = pick_clade_at(L, mx, my);
        if (picked > 0) {
            if (g_ui.tree_cmp_clade_id == picked || picked == g_ui.tree_sel_clade_id) {
                g_ui.tree_cmp_clade_id = 0;
            } else {
                g_ui.tree_cmp_clade_id = picked;
                g_ui.tree_morph_playing = 0;
            }
        }
        return UI_ACT_CONSUMED;
    }

    // Active pan drag inside plot
    if (g_ui.tree_dragging) {
        double dx = mx - g_ui.tree_drag_start_x;
        double dy = my - g_ui.tree_drag_start_y;
        if (dx * dx + dy * dy >= 25.0) {
            s_drag_moved = 1;
        }
        if ((buttons & 1u) != 0u && !left_rel) {
            if (s_drag_moved) {
                g_ui.tree_pan_x = s_pan_origin_x + dx;
                g_ui.tree_pan_y = s_pan_origin_y + dy;
                tree_clamp_pan(L);
            }
            return UI_ACT_CONSUMED;
        }
        g_ui.tree_dragging = 0;
        if (!s_drag_moved) {
            int32_t picked = pick_clade_at(L, mx, my);
            if (picked > 0) {
                if (g_ui.tree_sel_clade_id != picked) {
                    g_ui.tree_sel_clade_id = picked;
                    g_ui.tree_morph_playing = 0;
                    g_ui.tree_morph_t = 1.0f;
                    if (g_ui.tree_cmp_clade_id == picked) g_ui.tree_cmp_clade_id = 0;
                }
            }
        }
        return UI_ACT_CONSUMED;
    }

    // Mousewheel zoom smoothly over plot
    if (scroll_dy != 0.0f && pt_in(L->tree_plot, mx, my)) {
        double dy = (double)scroll_dy;
        if (dy < -4.0) dy = -4.0;
        if (dy >  4.0) dy =  4.0;
        double old_z = tree_ensure_zoom();
        tree_apply_zoom(L, old_z * pow(1.16, dy));
        return UI_ACT_CONSUMED;
    }

    if (left_click) {
        // Close on backdrop click or Close button
        if (!pt_in(L->tree_card, mx, my) ||
            (L->btn_tree_close.w > 1.0 && pt_in(L->btn_tree_close, mx, my))) {
            g_ui.tree_dragging = 0;
            g_ui.tree_morph_playing = 0;
            return UI_ACT_TOGGLE_TREE;
        }

        // Row 1 segmented view tabs: [Tree] [Muller] [Spindle] [Food Web]
        for (int v = 0; v < 4; v++) {
            if (L->btn_tree_view[v].w > 1.0 && pt_in(L->btn_tree_view[v], mx, my)) {
                g_ui.tree_view_mode = v;
                return UI_ACT_CONSUMED;
            }
        }

        // Row 2 plot toolbar controls
        if (L->btn_tree_export_png.w > 1.0 && pt_in(L->btn_tree_export_png, mx, my)) {
            return UI_ACT_TREE_EXPORT_PNG;
        }
        if (L->btn_tree_filter.w > 1.0 && pt_in(L->btn_tree_filter, mx, my)) {
            g_ui.tree_filter_mode = (g_ui.tree_filter_mode + 1) % 4;
            return UI_ACT_CONSUMED;
        }
        if (L->btn_tree_color.w > 1.0 && pt_in(L->btn_tree_color, mx, my)) {
            g_ui.tree_color_mode = (g_ui.tree_color_mode + 1) % 5;
            return UI_ACT_CONSUMED;
        }
        if (L->btn_tree_scale.w > 1.0 && pt_in(L->btn_tree_scale, mx, my)) {
            g_ui.tree_time_scale = !g_ui.tree_time_scale;
            return UI_ACT_CONSUMED;
        }
        if (g_ui.tree_view_mode == 1 && L->btn_tree_muller_norm.w > 1.0 &&
            pt_in(L->btn_tree_muller_norm, mx, my)) {
            g_ui.tree_muller_norm = !g_ui.tree_muller_norm;
            return UI_ACT_CONSUMED;
        }
        if (L->btn_tree_zoom_in.w > 1.0 && pt_in(L->btn_tree_zoom_in, mx, my)) {
            tree_apply_zoom(L, tree_ensure_zoom() * 1.25);
            return UI_ACT_CONSUMED;
        }
        if (L->btn_tree_zoom_out.w > 1.0 && pt_in(L->btn_tree_zoom_out, mx, my)) {
            tree_apply_zoom(L, tree_ensure_zoom() / 1.25);
            return UI_ACT_CONSUMED;
        }
        if (L->btn_tree_reset_view.w > 1.0 && pt_in(L->btn_tree_reset_view, mx, my)) {
            g_ui.tree_zoom  = 1.0;
            g_ui.tree_pan_x = 0.0;
            g_ui.tree_pan_y = 0.0;
            return UI_ACT_CONSUMED;
        }

        // Morph playback button & interactive scrubber track
        if (L->btn_tree_morph_play.w > 1.0 && pt_in(L->btn_tree_morph_play, mx, my)) {
            g_ui.tree_cmp_clade_id = 0;
            g_ui.tree_morph_playing = !g_ui.tree_morph_playing;
            if (g_ui.tree_morph_playing && g_ui.tree_morph_t >= 0.98f) {
                g_ui.tree_morph_t = 0.0f;
            }
            return UI_ACT_CONSUMED;
        }
        if (L->tree_morph_track.w > 1.0 && pt_in(L->tree_morph_track, mx, my)) {
            g_ui.tree_cmp_clade_id = 0;
            g_ui.tree_morph_playing = 0;
            g_ui.tree_morph_t = (float)slider_t_from_x(L->tree_morph_track, mx);
            g_ui.dragging_id = 20;
            return UI_ACT_CONSUMED;
        }

        // Side panel Row 1 actions: Ref Toggle / Clear Compare, Locate Ocean, Highlight
        if (L->btn_tree_cmp.w > 1.0 && pt_in(L->btn_tree_cmp, mx, my)) {
            if (g_ui.tree_cmp_clade_id > 0) {
                g_ui.tree_cmp_clade_id = 0;
            } else {
                g_ui.tree_cmp_root = !g_ui.tree_cmp_root;
                g_ui.tree_morph_playing = 0;
                g_ui.tree_morph_t = 1.0f;
            }
            return UI_ACT_CONSUMED;
        }
        if (L->btn_tree_locate.w > 1.0 && pt_in(L->btn_tree_locate, mx, my)) {
            return UI_ACT_LOCATE_CLADE;
        }
        if (L->btn_tree_hilite.w > 1.0 && pt_in(L->btn_tree_hilite, mx, my)) {
            return UI_ACT_HIGHLIGHT_CLADE;
        }

        // Side panel Row 2 actions: Resurrect / Edit [B], Save to Zoo
        if (L->btn_tree_resurrect.w > 1.0 && pt_in(L->btn_tree_resurrect, mx, my)) {
            const PelagicClade* sel_cl = pelagic_tree_find_by_id(g_ui.tree_sel_clade_id);
            if (sel_cl) {
                pelagic_ui_load_designer_from_clade(sel_cl->id);
                return UI_ACT_TREE_RESURRECT;
            }
            return UI_ACT_CONSUMED;
        }
        if (L->btn_tree_zoo.w > 1.0 && pt_in(L->btn_tree_zoo, mx, my)) {
            if (pelagic_tree_find_by_id(g_ui.tree_sel_clade_id) != NULL) {
                return UI_ACT_TREE_SAVE_ZOO;
            }
            return UI_ACT_CONSUMED;
        }

        // Clicking a mini-pill in the Ancestor Chain Strip selects it
        for (int32_t i = 0; i < s_chain_count && i < TREE_MAX_CHAIN; i++) {
            if (s_chain_rects[i].w > 1.0 && pt_in(s_chain_rects[i], mx, my)) {
                if (s_chain_ids[i] > 0) {
                    g_ui.tree_sel_clade_id = s_chain_ids[i];
                    g_ui.tree_morph_playing = 0;
                    g_ui.tree_morph_t = 1.0f;
                    if (g_ui.tree_cmp_clade_id == s_chain_ids[i]) g_ui.tree_cmp_clade_id = 0;
                }
                return UI_ACT_CONSUMED;
            }
        }

        // Start potential pan drag / click inside plot
        if (pt_in(L->tree_plot, mx, my)) {
            if (left_rel) {
                int32_t picked = pick_clade_at(L, mx, my);
                if (picked > 0) {
                    g_ui.tree_sel_clade_id = picked;
                    g_ui.tree_morph_playing = 0;
                    g_ui.tree_morph_t = 1.0f;
                    if (g_ui.tree_cmp_clade_id == picked) g_ui.tree_cmp_clade_id = 0;
                }
            } else {
                g_ui.tree_dragging     = 1;
                g_ui.tree_drag_start_x = mx;
                g_ui.tree_drag_start_y = my;
                s_pan_origin_x         = g_ui.tree_pan_x;
                s_pan_origin_y         = g_ui.tree_pan_y;
                s_drag_moved           = 0;
            }
            return UI_ACT_CONSUMED;
        }
    }

    return UI_ACT_CONSUMED;
}

// =========================================================================
// MULLER PLOT RECURSIVE HELPERS (BIBITES-STYLE NESTED WATERFALL)
// =========================================================================

static void muller_compute_subtree(
    int idx, int32_t cnt, const int* vis, int* visited, int H
) {
    if (idx < 0 || idx >= cnt || visited[idx]) return;
    visited[idx] = 1;
    const PelagicClade* c = pelagic_tree_get_clade(idx);
    if (!c) return;

    for (int s = 0; s < H; s++) {
        s_muller_sub[idx][s] = s_muller_pop[idx][s];
    }

    int children[TREE_MAX_CLADES];
    int child_cnt = 0;
    for (int j = 0; j < cnt; j++) {
        if (!vis[j] || visited[j]) continue;
        const PelagicClade* ch = pelagic_tree_get_clade(j);
        if (ch && ch->parent_id == c->id) {
            children[child_cnt++] = j;
        }
    }
    if (child_cnt > 1) sort_children_by_birth(children, child_cnt);

    for (int k = 0; k < child_cnt; k++) {
        int ch = children[k];
        muller_compute_subtree(ch, cnt, vis, visited, H);
        for (int s = 0; s < H; s++) {
            s_muller_sub[idx][s] += s_muller_sub[ch][s];
        }
    }
}

static void muller_record_dfs(
    int idx, int32_t cnt, const int* vis, int* visited
) {
    if (idx < 0 || idx >= cnt || visited[idx]) return;
    visited[idx] = 1;
    if (s_muller_dfs_n < TREE_MAX_CLADES) {
        s_muller_dfs[s_muller_dfs_n++] = idx;
    }
    const PelagicClade* c = pelagic_tree_get_clade(idx);
    if (!c) return;

    int children[TREE_MAX_CLADES];
    int child_cnt = 0;
    for (int j = 0; j < cnt; j++) {
        if (!vis[j] || visited[j]) continue;
        const PelagicClade* ch = pelagic_tree_get_clade(j);
        if (ch && ch->parent_id == c->id) {
            children[child_cnt++] = j;
        }
    }
    if (child_cnt > 1) sort_children_by_birth(children, child_cnt);
    for (int k = 0; k < child_cnt; k++) {
        muller_record_dfs(children[k], cnt, vis, visited);
    }
}

static void muller_alloc_slice(
    int idx, int32_t cnt, const int* vis, int* visited,
    int s, double Lx, double Rx
) {
    if (idx < 0 || idx >= cnt || visited[idx]) return;
    visited[idx] = 1;

    s_muller_xL[idx][s] = Lx;
    s_muller_xR[idx][s] = Rx;
    double sub_v = s_muller_sub[idx][s];
    s_muller_act[idx][s] = (sub_v > 0.001) ? 1u : 0u;

    const PelagicClade* c = pelagic_tree_get_clade(idx);
    if (!c) return;

    int children[TREE_MAX_CLADES];
    int child_cnt = 0;
    for (int j = 0; j < cnt; j++) {
        if (!vis[j] || visited[j]) continue;
        const PelagicClade* ch = pelagic_tree_get_clade(j);
        if (ch && ch->parent_id == c->id) {
            children[child_cnt++] = j;
        }
    }
    if (child_cnt == 0) return;
    if (child_cnt > 1) sort_children_by_birth(children, child_cnt);

    double mid = 0.5 * (Lx + Rx);
    if (sub_v <= 0.001) {
        for (int k = 0; k < child_cnt; k++) {
            muller_alloc_slice(children[k], cnt, vis, visited, s, mid, mid);
        }
        return;
    }

    double own_v = s_muller_pop[idx][s];
    double own_frac = clamp01_d(own_v / sub_v);
    double child_tot = sub_v - own_v;
    double width = Rx - Lx;
    double flank = 0.5 * own_frac * width;
    double cur = Lx + flank;
    double inner_w = fmax(0.0, width - 2.0 * flank);

    for (int k = 0; k < child_cnt; k++) {
        int ch = children[k];
        double cw = (child_tot > 0.001) ? (inner_w * (s_muller_sub[ch][s] / child_tot)) : 0.0;
        muller_alloc_slice(ch, cnt, vis, visited, s, cur, cur + cw);
        cur += cw;
    }
}

// =========================================================================
// SUB-RENDERER: TIME GRID + ERA HORIZONS + COLOR LEGEND
// =========================================================================

static void draw_topdown_time_axis_and_eras(
    cairo_t* cr, const UiLayout* L, double max_t,
    double base_y0, double base_y1, double plot_cy, double z
) {
    double px0 = L->tree_plot.x;
    double py0 = L->tree_plot.y;
    double pw  = L->tree_plot.w;
    double ph  = L->tree_plot.h;
    double gutter_x = px0 + 52.0;

    // Subtle horizontal time gridlines
    int n_ticks = (z >= 2.0) ? 8 : 5;
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 8.8);

    for (int g = 0; g <= n_ticks; g++) {
        double frac = (double)g / (double)n_ticks;
        double t_val = max_t * frac;
        double by = time_to_y(t_val, max_t, base_y0, base_y1);
        double gy = plot_cy + (by - plot_cy) * z + g_ui.tree_pan_y;
        if (gy < py0 - 12.0 || gy > py0 + ph + 12.0) continue;

        int is_now = (g == n_ticks);
        cairo_set_line_width(cr, is_now ? 1.1 : 0.75);
        if (is_now) cairo_set_source_rgba(cr, 0.34, 0.92, 0.80, 0.28);
        else        cairo_set_source_rgba(cr, 0.45, 0.78, 1.00, 0.08);
        cairo_move_to(cr, gutter_x, gy);
        cairo_line_to(cr, px0 + pw - 8.0, gy);
        cairo_stroke(cr);

        char tlbl[24];
        if (is_now) {
            snprintf(tlbl, sizeof(tlbl), "NOW");
            cairo_set_source_rgba(cr, 0.38, 0.96, 0.80, 0.92);
        } else {
            format_tree_time(t_val, max_t, tlbl, sizeof(tlbl));
            cairo_set_source_rgba(cr, 0.62, 0.80, 0.94, 0.78);
        }
        cairo_move_to(cr, px0 + 7.0, gy + 3.0);
        cairo_show_text(cr, tlbl);
    }

    // Horizontal dashed Era Milestone Horizon Lines
    int32_t era_cnt = pelagic_tree_era_count();
    if (era_cnt > TREE_MAX_ERAS) era_cnt = TREE_MAX_ERAS;
    static const double dash_era[2] = { 4.5, 4.0 };
    double last_pill_y = -1e9;

    for (int32_t e = 0; e < era_cnt; e++) {
        const PelagicTreeEra* era = pelagic_tree_era_get(e);
        if (!era) continue;
        double by = time_to_y((double)era->sim_min, max_t, base_y0, base_y1);
        double ey = plot_cy + (by - plot_cy) * z + g_ui.tree_pan_y;
        if (ey < py0 + 8.0 || ey > py0 + ph - 12.0) continue;

        double er = 0.34, eg = 0.86, eb = 1.00;
        if (era->kind == 1)      { er = 1.00; eg = 0.42; eb = 0.42; } // Carnivore
        else if (era->kind == 2) { er = 1.00; eg = 0.62; eb = 0.28; } // Extinction
        else if (era->kind == 3) { er = 0.30; eg = 0.92; eb = 0.84; } // Speciation
        else if (era->kind == 4) { er = 1.00; eg = 0.84; eb = 0.34; } // Generation

        cairo_save(cr);
        cairo_set_dash(cr, dash_era, 2, 0.0);
        cairo_set_line_width(cr, 0.95);
        cairo_set_source_rgba(cr, er, eg, eb, 0.34);
        cairo_move_to(cr, gutter_x, ey);
        cairo_line_to(cr, px0 + pw - 8.0, ey);
        cairo_stroke(cr);
        cairo_restore(cr);

        if (era->title[0] != '\0' && fabs(ey - last_pill_y) >= 16.0) {
            last_pill_y = ey;
            char short_t[28];
            snprintf(short_t, sizeof(short_t), "%.24s", era->title);
            cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 8.0);
            cairo_text_extents_t te;
            cairo_text_extents(cr, short_t, &te);
            double bw = fmin(148.0, te.width + 10.0);
            double bx = gutter_x + 4.0;
            double bh = 13.0;
            rounded_rect(cr, bx, ey - bh * 0.5, bw, bh, 4.0);
            cairo_set_source_rgba(cr, 0.015, 0.04, 0.08, 0.84);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 0.75);
            cairo_set_source_rgba(cr, er, eg, eb, 0.56);
            cairo_stroke(cr);

            cairo_save(cr);
            cairo_rectangle(cr, bx + 2.0, ey - bh * 0.5, bw - 4.0, bh);
            cairo_clip(cr);
            cairo_set_source_rgba(cr, er, eg, eb, 0.94);
            cairo_move_to(cr, bx + 5.0, ey + 2.8);
            cairo_show_text(cr, short_t);
            cairo_restore(cr);
        }
    }

    // Left vertical time-axis spine
    cairo_set_line_width(cr, 0.9);
    cairo_set_source_rgba(cr, 0.36, 0.78, 1.00, 0.22);
    cairo_move_to(cr, gutter_x, py0 + 10.0);
    cairo_line_to(cr, gutter_x, py0 + ph - 10.0);
    cairo_stroke(cr);
}

static void draw_color_legend_strip(cairo_t* cr, const UiLayout* L) {
    int cm = ((g_ui.tree_color_mode % 5) + 5) % 5;
    if (cm == 0) return;

    const char* lo_lbl = "";
    const char* hi_lbl = "";
    double c0[3], c1[3], c2[3];
    int has_mid = 0;

    if (cm == 1) {
        lo_lbl = "Herbivore"; hi_lbl = "Carnivore";
        c0[0]=0.18; c0[1]=0.90; c0[2]=0.50;
        c1[0]=1.00; c1[1]=0.78; c1[2]=0.22;
        c2[0]=0.98; c2[1]=0.28; c2[2]=0.34;
        has_mid = 1;
    } else if (cm == 2) {
        lo_lbl = "Soft"; hi_lbl = "Armored";
        c0[0]=0.24; c0[1]=0.36; c0[2]=0.52;
        c2[0]=0.78; c2[1]=0.90; c2[2]=1.00;
    } else if (cm == 3) {
        lo_lbl = "Non-Toxic"; hi_lbl = "Venomous";
        c0[0]=0.14; c0[1]=0.48; c0[2]=0.56;
        c2[0]=0.84; c2[1]=0.32; c2[2]=1.00;
    } else {
        lo_lbl = "2 Segs"; hi_lbl = "12+ Segs";
        c0[0]=0.28; c0[1]=0.74; c0[2]=0.98;
        c1[0]=1.00; c1[1]=0.80; c1[2]=0.28;
        c2[0]=0.96; c2[1]=0.32; c2[2]=0.84;
        has_mid = 1;
    }

    double lx = L->tree_plot.x + 60.0;
    double ly = L->tree_plot.y + L->tree_plot.h - 24.0;
    double lw = 216.0;
    double lh = 18.0;

    rounded_rect(cr, lx, ly, lw, lh, 5.0);
    cairo_set_source_rgba(cr, 0.012, 0.032, 0.068, 0.88);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.8);
    cairo_set_source_rgba(cr, 0.36, 0.82, 1.0, 0.28);
    cairo_stroke(cr);

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 8.6);
    cairo_set_source_rgba(cr, c0[0], c0[1], c0[2], 0.96);
    cairo_move_to(cr, lx + 7.0, ly + 12.2);
    cairo_show_text(cr, lo_lbl);

    cairo_text_extents_t he;
    cairo_text_extents(cr, hi_lbl, &he);
    cairo_set_source_rgba(cr, c2[0], c2[1], c2[2], 0.96);
    cairo_move_to(cr, lx + lw - he.width - 7.0, ly + 12.2);
    cairo_show_text(cr, hi_lbl);

    double bx = lx + 64.0;
    double bw = lw - 128.0;
    cairo_pattern_t* pat = cairo_pattern_create_linear(bx, ly, bx + bw, ly);
    cairo_pattern_add_color_stop_rgba(pat, 0.0, c0[0], c0[1], c0[2], 0.95);
    if (has_mid) cairo_pattern_add_color_stop_rgba(pat, 0.5, c1[0], c1[1], c1[2], 0.95);
    cairo_pattern_add_color_stop_rgba(pat, 1.0, c2[0], c2[1], c2[2], 0.95);
    rounded_rect(cr, bx, ly + 5.5, bw, 7.0, 3.5);
    cairo_set_source(cr, pat);
    cairo_fill(cr);
    cairo_pattern_destroy(pat);
}

// =========================================================================
// SUB-RENDERER: MINI 20x12 SPECIES-RANGE BIOGEOGRAPHY HEATMAP
// =========================================================================

static void ensure_terrain_cache(uint32_t world_cfg) {
    if (s_terrain_valid && s_terrain_cfg == world_cfg) return;
    s_terrain_cfg = world_cfg;
    s_terrain_valid = 1;

    uint32_t bcols = world_cfg & 255u;
    uint32_t brows = (world_cfg >> 8u) & 255u;
    if (bcols == 0u) bcols = 16u;
    if (brows == 0u) brows = 12u;
    float ww = (float)(bcols * 32u);
    float wh = (float)(brows * 32u);

    for (int py = 0; py < TERRAIN_CACHE_H; py++) {
        float wy = ((float)py + 0.5f) * (wh / (float)TERRAIN_CACHE_H);
        for (int px = 0; px < TERRAIN_CACHE_W; px++) {
            float wx = ((float)px + 0.5f) * (ww / (float)TERRAIN_CACHE_W);
            float el = (world_cfg != 0u) ? pelagic_terrain_eval(wx, wy, world_cfg) : -0.55f;
            uint8_t cls = 0u;
            if (el > 0.08f)       cls = 3u; // island land
            else if (el > 0.0f)   cls = 2u; // coastal sand
            else if (el > -0.26f) cls = 1u; // shallow shelf
            s_terrain_buf[py * TERRAIN_CACHE_W + px] = cls;
        }
    }
}

static void draw_species_range_heatmap(
    cairo_t* cr, Rect r, const PelagicClade* cl, double pulse
) {
    if (r.w < 40.0 || r.h < 32.0 || !cl) return;

    rounded_rect(cr, r.x, r.y, r.w, r.h, 8.0);
    cairo_set_source_rgba(cr, 0.010, 0.026, 0.058, 0.88);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.9);
    cairo_set_source_rgba(cr, 0.30, 0.80, 1.0, 0.26);
    cairo_stroke(cr);

    // Header inside top of range box
    double hdr_h = 16.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 8.8);
    int is_alive = (cl->live_pop > 0);
    if (is_alive) cairo_set_source_rgba(cr, 0.34, 0.96, 0.78, 0.94);
    else          cairo_set_source_rgba(cr, 0.96, 0.76, 0.42, 0.92);
    cairo_move_to(cr, r.x + 8.0, r.y + 11.8);
    cairo_show_text(cr, is_alive ? "OCEAN RANGE (LIVE)" : "FOSSIL RANGE (LAST KNOWN)");

    // Compute 20x12 map inner box preserving 5:3 world aspect ratio cleanly
    double avail_w = r.w - 14.0;
    double avail_h = r.h - hdr_h - 6.0;
    if (avail_w < 20.0 || avail_h < 12.0) return;

    double map_w = avail_w;
    double map_h = map_w * ((double)TREE_RANGE_H / (double)TREE_RANGE_W);
    if (map_h > avail_h) {
        map_h = avail_h;
        map_w = map_h * ((double)TREE_RANGE_W / (double)TREE_RANGE_H);
    }
    double mx0 = r.x + (r.w - map_w) * 0.5;
    double my0 = r.y + hdr_h + (avail_h - map_h) * 0.5;

    // Clipped ocean + island silhouette backdrop
    cairo_save(cr);
    rounded_rect(cr, mx0, my0, map_w, map_h, 4.0);
    cairo_clip(cr);

    cairo_set_source_rgba(cr, 0.018, 0.056, 0.115, 1.0);
    cairo_rectangle(cr, mx0, my0, map_w, map_h);
    cairo_fill(cr);

    ensure_terrain_cache(g_ui.world_cfg);
    double tw = map_w / (double)TERRAIN_CACHE_W;
    double th = map_h / (double)TERRAIN_CACHE_H;
    for (int py = 0; py < TERRAIN_CACHE_H; py++) {
        for (int px = 0; px < TERRAIN_CACHE_W; px++) {
            uint8_t cls = s_terrain_buf[py * TERRAIN_CACHE_W + px];
            if (cls == 0u) continue;
            if (cls == 1u)      cairo_set_source_rgba(cr, 0.04, 0.14, 0.22, 0.78);
            else if (cls == 2u) cairo_set_source_rgba(cr, 0.34, 0.36, 0.30, 0.85);
            else                cairo_set_source_rgba(cr, 0.14, 0.24, 0.22, 0.92);
            cairo_rectangle(cr, mx0 + (double)px * tw, my0 + (double)py * th, tw + 0.4, th + 0.4);
            cairo_fill(cr);
        }
    }

    // Overlay 20x12 Species-Range heat cells
    uint8_t max_v = 0u;
    int occupied = 0;
    for (int i = 0; i < TREE_RANGE_CELLS; i++) {
        if (cl->range_map[i] > max_v) max_v = cl->range_map[i];
        if (cl->range_map[i] > 0u) occupied++;
    }

    double sr, sg, sb;
    clade_color_rgb(cl, g_ui.tree_color_mode, &sr, &sg, &sb);
    if (!is_alive) {
        // Warm amber-fossil tint for extinct range maps
        sr = lerp_d(sr, 1.00, 0.55);
        sg = lerp_d(sg, 0.74, 0.55);
        sb = lerp_d(sb, 0.32, 0.55);
    }

    double cw = map_w / (double)TREE_RANGE_W;
    double ch = map_h / (double)TREE_RANGE_H;
    if (max_v > 0u) {
        for (int ry = 0; ry < TREE_RANGE_H; ry++) {
            for (int rx = 0; rx < TREE_RANGE_W; rx++) {
                uint8_t v = cl->range_map[ry * TREE_RANGE_W + rx];
                if (v == 0u) continue;
                double norm = sqrt((double)v / (double)max_v);
                double cx = mx0 + ((double)rx + 0.5) * cw;
                double cy = my0 + ((double)ry + 0.5) * ch;
                // Soft glow + bright core cell
                cairo_set_source_rgba(cr, sr, sg, sb, 0.22 + 0.62 * norm);
                cairo_rectangle(cr, mx0 + (double)rx * cw + 0.5, my0 + (double)ry * ch + 0.5,
                                fmax(1.5, cw - 1.0), fmax(1.5, ch - 1.0));
                cairo_fill(cr);
                if (norm > 0.55) {
                    cairo_arc(cr, cx, cy, fmin(cw, ch) * 0.28, 0.0, 2.0 * M_PI);
                    cairo_set_source_rgba(cr, 1.0, 0.98, 0.84, 0.35 + 0.45 * norm);
                    cairo_fill(cr);
                }
            }
        }
    }

    // Pulsing representative beacon on live species
    if (is_alive && g_ui.world_cfg != 0u) {
        uint32_t bcols = g_ui.world_cfg & 255u;
        uint32_t brows = (g_ui.world_cfg >> 8u) & 255u;
        if (bcols > 0u && brows > 0u) {
            double u = clamp01_d((double)cl->sample_wx / (double)(bcols * 32u));
            double v = clamp01_d((double)cl->sample_wy / (double)(brows * 32u));
            double bx = mx0 + u * map_w;
            double by = my0 + v * map_h;
            cairo_arc(cr, bx, by, 3.0 + pulse * 2.0, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 0.26, 1.0, 0.72, 0.28 + 0.30 * pulse);
            cairo_fill(cr);
            cairo_arc(cr, bx, by, 2.0, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 0.96, 1.0, 0.92, 0.96);
            cairo_fill(cr);
        }
    }
    cairo_restore(cr);

    // Subtle crisp frame around map
    rounded_rect(cr, mx0, my0, map_w, map_h, 4.0);
    cairo_set_line_width(cr, 0.8);
    cairo_set_source_rgba(cr, 0.38, 0.84, 1.0, 0.30);
    cairo_stroke(cr);

    // Compact coverage percentage on right side of range header
    char cov[24];
    int pct = (occupied * 100 + TREE_RANGE_CELLS / 2) / TREE_RANGE_CELLS;
    snprintf(cov, sizeof(cov), "%d%% sea", pct);
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 8.4);
    cairo_text_extents_t ce;
    cairo_text_extents(cr, cov, &ce);
    cairo_set_source_rgba(cr, 0.68, 0.84, 0.95, 0.82);
    cairo_move_to(cr, r.x + r.w - ce.width - 8.0, r.y + 11.8);
    cairo_show_text(cr, cov);

    set_tooltip_if_hovered(r, is_alive
        ? "Live 20x12 ocean biogeography range heatmap (click Locate Ocean to jump to a live member)"
        : "Frozen 20x12 fossil range heatmap recorded before extinction");
}

// =========================================================================
// VIEW 1 RENDERER: BIBITES-STYLE NESTED POPULATION WATERFALL (MULLER PLOT)
// =========================================================================

static void draw_muller_waterfall(
    cairo_t* cr, const UiLayout* L,
    int32_t cnt, const int* vis, double max_t,
    double base_x0, double base_x1, double base_y0, double base_y1,
    double plot_cx, double plot_cy, double z, double pulse
) {
    // 1. Build synchronized timeline slices
    int32_t raw_h = pelagic_tree_hist_count();
    if (raw_h > TREE_HIST_SAMPLES) raw_h = TREE_HIST_SAMPLES;

    int H = 0;
    if (raw_h >= 2) {
        for (int s = 0; s < raw_h; s++) {
            s_muller_t[s] = (double)pelagic_tree_hist_time(s);
            for (int32_t i = 0; i < cnt; i++) {
                const PelagicClade* c = pelagic_tree_get_clade(i);
                s_muller_pop[i][s] = (vis[i] && c) ? (double)c->pop_hist[s] : 0.0;
            }
        }
        H = raw_h;
        // Append a crisp live NOW slice if latest snapshot lags max_t
        if (s_muller_t[H - 1] < max_t - 0.02 && H < MULLER_MAX_SLICES) {
            s_muller_t[H] = max_t;
            for (int32_t i = 0; i < cnt; i++) {
                const PelagicClade* c = pelagic_tree_get_clade(i);
                s_muller_pop[i][H] = (vis[i] && c && c->live_pop > 0) ? (double)c->live_pop : 0.0;
            }
            H++;
        }
    } else {
        // Frame-1 synthetic 3-slice fallback so Muller mode ALWAYS looks rich immediately!
        H = 3;
        s_muller_t[0] = 0.0;
        s_muller_t[1] = max_t * 0.5;
        s_muller_t[2] = max_t;
        for (int32_t i = 0; i < cnt; i++) {
            const PelagicClade* c = pelagic_tree_get_clade(i);
            for (int s = 0; s < H; s++) {
                if (!vis[i] || !c) {
                    s_muller_pop[i][s] = 0.0;
                } else {
                    double t = s_muller_t[s];
                    int alive_at_t = ((double)c->born_min <= t + 0.05) &&
                                     (c->live_pop > 0 || c->extinct_min < 0.0f || (double)c->extinct_min >= t);
                    double p = (double)(c->live_pop > 0 ? c->live_pop : (c->peak_pop > 0 ? c->peak_pop : 1));
                    s_muller_pop[i][s] = alive_at_t ? p : 0.0;
                }
            }
        }
    }
    s_muller_H = H;

    // Map each slice time to transformed screen Y
    for (int s = 0; s < H; s++) {
        double by = time_to_y(s_muller_t[s], max_t, base_y0, base_y1);
        s_muller_sy[s] = plot_cy + (by - plot_cy) * z + g_ui.tree_pan_y;
    }

    // 2. Identify visible roots (parent_id == 0 or parent not visible)
    int roots[TREE_MAX_CLADES];
    int root_cnt = 0;
    for (int32_t i = 0; i < cnt; i++) {
        if (!vis[i]) continue;
        const PelagicClade* c = pelagic_tree_get_clade(i);
        if (!c) continue;
        int pidx = (c->parent_id > 0) ? find_clade_idx(c->parent_id, cnt) : -1;
        if (pidx < 0 || !vis[pidx]) {
            roots[root_cnt++] = (int)i;
        }
    }
    if (root_cnt > 1) sort_children_by_birth(roots, root_cnt);

    // 3. Subtree population aggregation & DFS pre-order recording
    int visited[TREE_MAX_CLADES];
    memset(visited, 0, sizeof(visited));
    for (int r = 0; r < root_cnt; r++) {
        muller_compute_subtree(roots[r], cnt, vis, visited, H);
    }
    for (int32_t i = 0; i < cnt; i++) {
        if (vis[i] && !visited[i]) muller_compute_subtree((int)i, cnt, vis, visited, H);
    }

    s_muller_dfs_n = 0;
    memset(visited, 0, sizeof(visited));
    for (int r = 0; r < root_cnt; r++) {
        muller_record_dfs(roots[r], cnt, vis, visited);
    }
    for (int32_t i = 0; i < cnt; i++) {
        if (vis[i] && !visited[i]) muller_record_dfs((int)i, cnt, vis, visited);
    }

    // 4. Total population per slice & nested interval allocation across [bar_x0, bar_x1]
    double bar_x0 = plot_cx + (base_x0 - plot_cx) * z + g_ui.tree_pan_x;
    double bar_x1 = plot_cx + (base_x1 - plot_cx) * z + g_ui.tree_pan_x;
    double bar_w  = fmax(24.0, bar_x1 - bar_x0);
    double bar_cx = 0.5 * (bar_x0 + bar_x1);

    double tot_pop[MULLER_MAX_SLICES];
    double global_max_tot = 1.0;
    for (int s = 0; s < H; s++) {
        double sum = 0.0;
        for (int r = 0; r < root_cnt; r++) sum += s_muller_sub[roots[r]][s];
        tot_pop[s] = sum;
        if (sum > global_max_tot) global_max_tot = sum;
    }

    for (int s = 0; s < H; s++) {
        memset(visited, 0, sizeof(visited));
        double slice_w = g_ui.tree_muller_norm ? bar_w : (bar_w * (tot_pop[s] / global_max_tot));
        double cur = bar_cx - slice_w * 0.5;
        for (int r = 0; r < root_cnt; r++) {
            int ri = roots[r];
            double rw = (tot_pop[s] > 0.001) ? (slice_w * (s_muller_sub[ri][s] / tot_pop[s])) : 0.0;
            muller_alloc_slice(ri, cnt, vis, visited, s, cur, cur + rw);
            cur += rw;
        }
    }

    // Determine currently hovered Muller ribbon for live highlight & tooltip
    int hov_slice = -1;
    int32_t hov_id = (pt_in(L->tree_plot, g_ui.mouse_x, g_ui.mouse_y) && !g_ui.tree_dragging)
                     ? pick_clade_muller(g_ui.mouse_x, g_ui.mouse_y, &hov_slice)
                     : -1;

    // 5. Render ribbons in DFS pre-order (parents first, daughter ribbons cleanly layered inside!)
    for (int k = 0; k < s_muller_dfs_n; k++) {
        int idx = s_muller_dfs[k];
        const PelagicClade* c = pelagic_tree_get_clade(idx);
        if (!c) continue;

        int first_s = -1, last_s = -1;
        for (int s = 0; s < H; s++) {
            if (s_muller_act[idx][s]) {
                if (first_s < 0) first_s = s;
                last_s = s;
            }
        }
        if (first_s < 0) continue;

        // Extend one slice before birth / after extinction so bands pinch smoothly from/to a point!
        int s_start = (first_s > 0) ? (first_s - 1) : first_s;
        int s_end   = (last_s < H - 1) ? (last_s + 1) : last_s;

        double r_c, g_c, b_c;
        clade_color_rgb(c, g_ui.tree_color_mode, &r_c, &g_c, &b_c);
        int is_sel   = (c->id == g_ui.tree_sel_clade_id);
        int is_cmp   = (g_ui.tree_cmp_clade_id > 0 && c->id == g_ui.tree_cmp_clade_id);
        int is_hl    = (g_ui.highlight_clade_id > 0 && c->id == g_ui.highlight_clade_id);
        int is_hov   = (c->id == hov_id);
        int is_alive = (c->live_pop > 0);

        // Build closed vertical polygon: down right edge, up left edge
        cairo_new_path(cr);
        for (int s = s_start; s <= s_end; s++) {
            double x = s_muller_xR[idx][s];
            double y = s_muller_sy[s];
            if (s == s_start) cairo_move_to(cr, x, y);
            else              cairo_line_to(cr, x, y);
        }
        for (int s = s_end; s >= s_start; s--) {
            cairo_line_to(cr, s_muller_xL[idx][s], s_muller_sy[s]);
        }
        cairo_close_path(cr);

        double base_a = is_sel ? 0.94 : (is_hov ? 0.90 : (is_alive ? 0.82 : 0.56));
        double dim    = is_alive ? 1.0 : 0.72;
        cairo_pattern_t* grad = cairo_pattern_create_linear(0.0, s_muller_sy[s_start], 0.0, s_muller_sy[s_end]);
        cairo_pattern_add_color_stop_rgba(grad, 0.0, r_c * 0.78 * dim, g_c * 0.78 * dim, b_c * 0.82 * dim, base_a * 0.88);
        cairo_pattern_add_color_stop_rgba(grad, 1.0, r_c * dim,        g_c * dim,        b_c * dim,        base_a);
        cairo_set_source(cr, grad);
        cairo_fill_preserve(cr);
        cairo_pattern_destroy(grad);

        // Crisp 1px dark separator edge
        cairo_set_line_width(cr, 0.95);
        cairo_set_source_rgba(cr, 0.01, 0.025, 0.055, 0.76);
        cairo_stroke(cr);

        // Special highlight rim for Selected, Compare target, Highlighted, or Hovered ribbon
        if (is_sel || is_cmp || is_hl || is_hov) {
            cairo_new_path(cr);
            for (int s = s_start; s <= s_end; s++) {
                if (s == s_start) cairo_move_to(cr, s_muller_xR[idx][s], s_muller_sy[s]);
                else              cairo_line_to(cr, s_muller_xR[idx][s], s_muller_sy[s]);
            }
            for (int s = s_end; s >= s_start; s--) {
                cairo_line_to(cr, s_muller_xL[idx][s], s_muller_sy[s]);
            }
            cairo_close_path(cr);
            if (is_sel) {
                cairo_set_line_width(cr, 2.2);
                cairo_set_source_rgba(cr, 1.00, 0.88, 0.32, 0.98);
            } else if (is_hl) {
                cairo_set_line_width(cr, 2.0);
                cairo_set_source_rgba(cr, 0.22, 1.00, 0.68, 0.72 + 0.28 * pulse);
            } else if (is_cmp) {
                cairo_set_line_width(cr, 1.9);
                cairo_set_source_rgba(cr, 0.34, 0.94, 1.00, 0.94);
            } else {
                cairo_set_line_width(cr, 1.4);
                cairo_set_source_rgba(cr, 0.92, 0.98, 1.00, 0.78);
            }
            cairo_stroke(cr);
        }

        // Update node coordinates for consistency
        g_ui.tree_node_x[idx] = 0.5 * (s_muller_xL[idx][last_s] + s_muller_xR[idx][last_s]);
        g_ui.tree_node_y[idx] = s_muller_sy[last_s];
        g_ui.tree_node_vis[idx] = 1;
    }

    // 6. Inline species labels + miniature body icons inside every wide-enough ribbon
    for (int k = 0; k < s_muller_dfs_n; k++) {
        int idx = s_muller_dfs[k];
        const PelagicClade* c = pelagic_tree_get_clade(idx);
        if (!c) continue;

        // Compute own visible band width (prefer bottom NOW slice if living and wide, else widest slice)
        int best_s = -1;
        double best_w = 0.0;
        double best_cx = 0.0;
        for (int s = 0; s < H; s++) {
            if (!s_muller_act[idx][s]) continue;
            double sub_w = s_muller_xR[idx][s] - s_muller_xL[idx][s];
            double own_frac = (s_muller_sub[idx][s] > 0.001)
                              ? clamp01_d(s_muller_pop[idx][s] / s_muller_sub[idx][s])
                              : 0.0;
            // If parent has children inside, its widest unobstructed band is either full (if no children) or one flank
            int has_child_here = (s_muller_sub[idx][s] - s_muller_pop[idx][s] > 0.5);
            double usable_w = has_child_here ? (sub_w * own_frac * 0.5) : sub_w;
            double usable_cx = has_child_here
                               ? (s_muller_xL[idx][s] + usable_w * 0.5)
                               : (0.5 * (s_muller_xL[idx][s] + s_muller_xR[idx][s]));
            if (usable_w > best_w) {
                best_w = usable_w;
                best_s = s;
                best_cx = usable_cx;
            }
        }
        // Prefer bottom slice when living and comfortably wide
        if (c->live_pop > 0 && s_muller_act[idx][H - 1]) {
            int s = H - 1;
            double sub_w = s_muller_xR[idx][s] - s_muller_xL[idx][s];
            double own_frac = (s_muller_sub[idx][s] > 0.001)
                              ? clamp01_d(s_muller_pop[idx][s] / s_muller_sub[idx][s])
                              : 0.0;
            int has_child_here = (s_muller_sub[idx][s] - s_muller_pop[idx][s] > 0.5);
            double usable_w = has_child_here ? (sub_w * own_frac * 0.5) : sub_w;
            if (usable_w >= 54.0) {
                best_w = usable_w;
                best_s = s;
                best_cx = has_child_here
                          ? (s_muller_xL[idx][s] + usable_w * 0.5)
                          : (0.5 * (s_muller_xL[idx][s] + s_muller_xR[idx][s]));
            }
        }

        if (best_s < 0 || best_w < 48.0) continue;

        double ly = (best_s == H - 1) ? (s_muller_sy[best_s] - 18.0) : s_muller_sy[best_s];
        if (ly < L->tree_plot.y + 18.0 || ly > L->tree_plot.y + L->tree_plot.h - 14.0) continue;

        char fb[40];
        const char* sname = clade_display_name(c, fb, sizeof(fb));
        char lbl[44];
        if (best_w >= 96.0) {
            snprintf(lbl, sizeof(lbl), "%s", sname);
        } else {
            snprintf(lbl, sizeof(lbl), "C%d%s", c->id, c->live_pop > 0 ? "" : "†");
        }

        if (best_w >= 64.0) {
            draw_modular_body_cairo(cr, best_cx, ly - 10.0, fmin(20.0, best_w * 0.24),
                                    c->cur_body, c->cur_diet, c->cur_rgb, c->live_pop > 0 ? 0.96 : 0.65);
            ly += 10.0;
        }

        cairo_select_font_face(cr, "Fira Sans",
                               (best_w >= 96.0) ? CAIRO_FONT_SLANT_ITALIC : CAIRO_FONT_SLANT_NORMAL,
                               CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.2);
        cairo_text_extents_t te;
        cairo_text_extents(cr, lbl, &te);
        double pill_w = fmin(best_w - 6.0, te.width + 10.0);
        double px = best_cx - pill_w * 0.5;
        rounded_rect(cr, px, ly - 7.5, pill_w, 14.0, 4.0);
        cairo_set_source_rgba(cr, 0.01, 0.025, 0.055, 0.72);
        cairo_fill(cr);

        cairo_save(cr);
        cairo_rectangle(cr, px + 2.0, ly - 7.5, pill_w - 4.0, 14.0);
        cairo_clip(cr);
        cairo_set_source_rgba(cr, 0.95, 0.98, 1.0, 0.96);
        cairo_move_to(cr, px + (pill_w - te.width) * 0.5 - te.x_bearing, ly + 2.8);
        cairo_show_text(cr, lbl);
        cairo_restore(cr);
    }

    // 7. Rich hover tooltip on Muller ribbon
    if (hov_id > 0) {
        const PelagicClade* hc = pelagic_tree_find_by_id(hov_id);
        if (hc) {
            char fb[40], tip[160];
            const char* hname = clade_display_name(hc, fb, sizeof(fb));
            int hidx = find_clade_idx(hov_id, cnt);
            int slice_pop = (hidx >= 0 && hov_slice >= 0 && hov_slice < H)
                            ? (int)(s_muller_pop[hidx][hov_slice] + 0.5)
                            : hc->live_pop;
            if (hc->live_pop > 0) {
                snprintf(tip, sizeof(tip), "%s (#C%d) · Pop@t: %d · Live %d (Peak %d) · LMB: Select · RMB: Compare",
                         hname, hc->id, slice_pop, hc->live_pop, hc->peak_pop);
            } else {
                snprintf(tip, sizeof(tip), "%s (#C%d †) · Pop@t: %d · Peak %d · %s · RMB: Compare",
                         hname, hc->id, slice_pop, hc->peak_pop, extinct_cause_badge(hc->extinct_cause));
            }
            set_tooltip_if_hovered(L->tree_plot, tip);
        }
    }
}

// =========================================================================
// VIEW 0 & VIEW 2 RENDERER: TOP-DOWN FAMILY TREE & SPINDLE TREE
// =========================================================================

static void draw_topdown_tree_or_spindle(
    cairo_t* cr, const UiLayout* L,
    int32_t cnt, const int* vis, const int* in_sel_lineage,
    double max_t, double base_x0, double base_x1, double base_y0, double base_y1,
    double plot_cx, double plot_cy, double z, double pulse, int is_spindle
) {
    // 1. Tidy horizontal DFS column assignment (ZERO horizontal lineage overlaps!)
    double col_pos[TREE_MAX_CLADES];
    int visited[TREE_MAX_CLADES];
    memset(col_pos, 0, sizeof(col_pos));
    memset(visited, 0, sizeof(visited));
    int next_col = 0;

    int roots[TREE_MAX_CLADES];
    int root_cnt = 0;
    for (int32_t i = 0; i < cnt; i++) {
        if (!vis[i]) continue;
        const PelagicClade* c = pelagic_tree_get_clade(i);
        if (!c) continue;
        int pidx = (c->parent_id > 0) ? find_clade_idx(c->parent_id, cnt) : -1;
        if (pidx < 0 || !vis[pidx]) roots[root_cnt++] = (int)i;
    }
    if (root_cnt > 1) sort_children_by_birth(roots, root_cnt);

    for (int r = 0; r < root_cnt; r++) {
        tree_dfs_layout_x(roots[r], cnt, vis, visited, col_pos, &next_col);
    }
    for (int32_t i = 0; i < cnt; i++) {
        if (vis[i] && !visited[i]) {
            tree_dfs_layout_x((int)i, cnt, vis, visited, col_pos, &next_col);
        }
    }
    if (next_col < 1) next_col = 1;

    double base_pw  = fmax(80.0, base_x1 - base_x0);
    double col_step = (next_col > 1) ? ((base_pw * z) / (double)(next_col - 1)) : (base_pw * z);

    // 2. Compute exact screen coordinates for every visible clade
    int32_t hist_cnt = pelagic_tree_hist_count();
    if (hist_cnt > TREE_HIST_SAMPLES) hist_cnt = TREE_HIST_SAMPLES;
    double global_max_pop = 1.0;
    for (int32_t i = 0; i < cnt; i++) {
        if (!vis[i]) continue;
        const PelagicClade* c = pelagic_tree_get_clade(i);
        if (!c) continue;
        if ((double)c->live_pop > global_max_pop) global_max_pop = (double)c->live_pop;
        if ((double)c->peak_pop > global_max_pop) global_max_pop = (double)c->peak_pop;
        for (int32_t s = 0; s < hist_cnt; s++) {
            if ((double)c->pop_hist[s] > global_max_pop) global_max_pop = (double)c->pop_hist[s];
        }
    }
    double max_spindle_hw = fmax(3.5, fmin(col_step * 0.40, 32.0 * z));

    for (int32_t i = 0; i < cnt; i++) {
        if (!vis[i]) continue;
        const PelagicClade* c = pelagic_tree_get_clade(i);
        if (!c) continue;

        double born_t = clamp01_d((double)c->born_min / max_t) * max_t;
        double end_t  = (c->live_pop > 0 || c->extinct_min < 0.0f) ? max_t : (double)c->extinct_min;
        if (end_t < born_t) end_t = born_t;
        if (end_t > max_t)  end_t = max_t;

        double bex = (next_col == 1)
                     ? (base_x0 + base_pw * 0.5)
                     : (base_x0 + (col_pos[i] / (double)(next_col - 1)) * base_pw);
        double bsy = time_to_y(born_t, max_t, base_y0, base_y1);
        double bey = time_to_y(end_t,  max_t, base_y0, base_y1);

        double ex = plot_cx + (bex - plot_cx) * z + g_ui.tree_pan_x;
        double sy = plot_cy + (bsy - plot_cy) * z + g_ui.tree_pan_y;
        double ey = plot_cy + (bey - plot_cy) * z + g_ui.tree_pan_y;
        if (sy > ey) sy = ey;

        s_tree_born_y[i]     = sy;
        g_ui.tree_node_x[i]  = ex;
        g_ui.tree_node_y[i]  = ey;
        g_ui.tree_node_vis[i] = 1;
        s_tree_half_w[i]     = is_spindle
                               ? fmax(3.0, max_spindle_hw * sqrt((double)fmax(1, c->peak_pop) / global_max_pop))
                               : 4.0;
    }

    int mouse_in_plot = pt_in(L->tree_plot, g_ui.mouse_x, g_ui.mouse_y) && !g_ui.tree_dragging;

    // 3. Draw vertical Bezier forks + trunks (or Spindle polygons in View 2!)
    for (int32_t i = 0; i < cnt; i++) {
        if (!vis[i]) continue;
        const PelagicClade* c = pelagic_tree_get_clade(i);
        if (!c) continue;

        double ex = g_ui.tree_node_x[i];
        double sy = s_tree_born_y[i];
        double ey = g_ui.tree_node_y[i];
        double fork_end_y = sy;

        double cr_c, cg_c, cb_c;
        clade_color_rgb(c, g_ui.tree_color_mode, &cr_c, &cg_c, &cb_c);

        int is_sel   = (c->id == g_ui.tree_sel_clade_id);
        int is_cmp   = (g_ui.tree_cmp_clade_id > 0 && c->id == g_ui.tree_cmp_clade_id);
        int is_hl    = (g_ui.highlight_clade_id > 0 && c->id == g_ui.highlight_clade_id);
        int is_chain = in_sel_lineage[i];
        int is_alive = (c->live_pop > 0);
        int is_hov   = mouse_in_plot &&
                       fabs((double)g_ui.mouse_x - ex) <= fmax(12.0, s_tree_half_w[i] + 4.0) &&
                       (double)g_ui.mouse_y >= sy - 8.0 && (double)g_ui.mouse_y <= ey + 28.0;

        double b_alpha = is_sel ? 1.0 : (is_hl ? 0.96 : (is_cmp ? 0.94 : (is_chain ? 0.90 : (is_alive ? 0.84 : 0.42))));
        double thick   = is_alive ? fmin(5.6, 1.5 + log2((double)c->live_pop + 1.0) * 0.42) : 1.45;

        // Smooth top-down cubic Bezier fork from parent's X at born_y
        if (c->parent_id > 0) {
            int pidx = find_clade_idx(c->parent_id, cnt);
            if (pidx >= 0 && vis[pidx]) {
                double px_par = g_ui.tree_node_x[pidx];
                double span_y = fmax(0.0, ey - sy);
                fork_end_y = sy + fmin(26.0 * z, span_y * 0.42);
                double c1y = sy + (fork_end_y - sy) * 0.72;
                double c2y = sy + (fork_end_y - sy) * 0.28;

                if (is_sel || is_chain) {
                    cairo_move_to(cr, px_par, sy);
                    cairo_curve_to(cr, px_par, c1y, ex, c2y, ex, fork_end_y);
                    cairo_set_line_width(cr, thick + (is_sel ? 4.2 : 2.4));
                    cairo_set_source_rgba(cr, 1.0, 0.84, 0.30, is_sel ? 0.25 : 0.14);
                    cairo_stroke(cr);
                }

                cairo_move_to(cr, px_par, sy);
                cairo_curve_to(cr, px_par, c1y, ex, c2y, ex, fork_end_y);
                cairo_set_line_width(cr, is_sel ? thick + 1.1 : fmin(thick, 2.6));
                cairo_set_source_rgba(cr, cr_c, cg_c, cb_c, b_alpha);
                cairo_stroke(cr);

                // Speciation fork node dot on parent trunk
                cairo_arc(cr, px_par, sy, is_chain ? 3.5 : 2.7, 0.0, 2.0 * M_PI);
                cairo_set_source_rgba(cr, 1.0, 0.88, 0.44, b_alpha);
                cairo_fill(cr);

                // Fork mutation innovation pill badge (e.g. +Armor, +Venom, +Carn, +Fin)
                if (c->mut_badge[0] != '\0' && (is_sel || is_hov || is_cmp || col_step >= 48.0)) {
                    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
                    cairo_set_font_size(cr, 7.8);
                    cairo_text_extents_t be;
                    cairo_text_extents(cr, c->mut_badge, &be);
                    double bw = be.width + 8.0;
                    double bh = 12.5;
                    double mid_x = 0.5 * (px_par + ex);
                    double bx = (ex >= px_par) ? (mid_x + 3.0) : (mid_x - bw - 3.0);
                    double by = sy - bh * 0.5 - 1.0;

                    rounded_rect(cr, bx, by, bw, bh, 3.8);
                    cairo_set_source_rgba(cr, 0.014, 0.036, 0.074, 0.88);
                    cairo_fill_preserve(cr);
                    cairo_set_line_width(cr, 0.75);
                    cairo_set_source_rgba(cr, cr_c, cg_c, cb_c, is_sel ? 0.95 : 0.65);
                    cairo_stroke(cr);

                    cairo_set_source_rgba(cr, cr_c * 0.4 + 0.6, cg_c * 0.4 + 0.6, cb_c * 0.4 + 0.6, 0.96);
                    cairo_move_to(cr, bx + 4.0, by + 9.2);
                    cairo_show_text(cr, c->mut_badge);
                }
            }
        }

        // Main vertical descent: either Spindle Polygon (View 2) or Crisp Line Trunk (View 0)
        if (is_spindle) {
            double pts_y[MULLER_MAX_SLICES + 2];
            double pts_hw[MULLER_MAX_SLICES + 2];
            int np = 0;

            pts_y[np] = fork_end_y;
            pts_hw[np] = 0.8;
            np++;

            if (hist_cnt >= 2) {
                double born_t = (double)c->born_min;
                double end_t  = (c->live_pop > 0 || c->extinct_min < 0.0f) ? max_t : (double)c->extinct_min;
                for (int32_t s = 0; s < hist_cnt; s++) {
                    double ht = (double)pelagic_tree_hist_time(s);
                    if (ht <= born_t || ht >= end_t) continue;
                    double by = time_to_y(ht, max_t, base_y0, base_y1);
                    double py = plot_cy + (by - plot_cy) * z + g_ui.tree_pan_y;
                    if (py <= fork_end_y + 1.0 || py >= ey - 1.0) continue;
                    double pop_v = (double)c->pop_hist[s];
                    double hw = (pop_v > 0.0) ? fmax(1.4, max_spindle_hw * sqrt(pop_v / global_max_pop)) : 0.9;
                    pts_y[np]  = py;
                    pts_hw[np] = hw;
                    np++;
                }
            } else {
                // Smooth synthetic spindle bulge on frame 1
                double mid_y = 0.5 * (fork_end_y + ey);
                double pk = (double)(c->peak_pop > 0 ? c->peak_pop : (c->live_pop > 0 ? c->live_pop : 1));
                pts_y[np]  = mid_y;
                pts_hw[np] = fmax(2.2, max_spindle_hw * sqrt(pk / global_max_pop));
                np++;
            }

            pts_y[np]  = ey;
            pts_hw[np] = is_alive
                         ? fmax(2.0, max_spindle_hw * sqrt((double)c->live_pop / global_max_pop))
                         : 0.6;
            np++;

            cairo_new_path(cr);
            for (int p = 0; p < np; p++) {
                double x = ex + pts_hw[p];
                if (p == 0) cairo_move_to(cr, x, pts_y[p]);
                else        cairo_line_to(cr, x, pts_y[p]);
            }
            for (int p = np - 1; p >= 0; p--) {
                cairo_line_to(cr, ex - pts_hw[p], pts_y[p]);
            }
            cairo_close_path(cr);

            cairo_set_source_rgba(cr, cr_c, cg_c, cb_c, is_alive ? (is_sel ? 0.68 : 0.46) : 0.24);
            cairo_fill_preserve(cr);
            if (is_sel) {
                cairo_set_line_width(cr, 1.8);
                cairo_set_source_rgba(cr, 1.00, 0.86, 0.30, 0.98);
            } else if (is_hl) {
                cairo_set_line_width(cr, 1.8);
                cairo_set_source_rgba(cr, 0.20, 1.00, 0.66, 0.72 + 0.28 * pulse);
            } else if (is_cmp) {
                cairo_set_line_width(cr, 1.6);
                cairo_set_source_rgba(cr, 0.34, 0.94, 1.00, 0.94);
            } else {
                cairo_set_line_width(cr, 1.0);
                cairo_set_source_rgba(cr, cr_c, cg_c, cb_c, b_alpha);
            }
            cairo_stroke(cr);

            // Subtle central spine axis inside spindle
            cairo_move_to(cr, ex, fork_end_y);
            cairo_line_to(cr, ex, ey);
            cairo_set_line_width(cr, 0.7);
            cairo_set_source_rgba(cr, 0.95, 0.99, 1.0, is_alive ? 0.26 : 0.14);
            cairo_stroke(cr);
        } else {
            if (is_hl) {
                cairo_move_to(cr, ex, fork_end_y);
                cairo_line_to(cr, ex, ey);
                cairo_set_line_width(cr, thick + 6.0);
                cairo_set_source_rgba(cr, 0.14, 0.98, 0.62, 0.14 + 0.18 * pulse);
                cairo_stroke(cr);
            }
            if (is_sel || is_chain) {
                cairo_move_to(cr, ex, fork_end_y);
                cairo_line_to(cr, ex, ey);
                cairo_set_line_width(cr, thick + (is_sel ? 4.8 : 2.6));
                cairo_set_source_rgba(cr, 1.0, 0.84, 0.30, is_sel ? 0.26 : 0.13);
                cairo_stroke(cr);
            }
            if (is_cmp) {
                cairo_move_to(cr, ex, fork_end_y);
                cairo_line_to(cr, ex, ey);
                cairo_set_line_width(cr, thick + 4.2);
                cairo_set_source_rgba(cr, 0.30, 0.92, 1.00, 0.28);
                cairo_stroke(cr);
            }
            cairo_move_to(cr, ex, fork_end_y);
            cairo_line_to(cr, ex, ey);
            cairo_set_line_width(cr, is_sel ? thick + 1.1 : thick);
            cairo_set_source_rgba(cr, cr_c, cg_c, cb_c, b_alpha);
            cairo_stroke(cr);
        }
    }

    // 4. Draw living bottom tips (animated mini icons + non-overlapping labels) & extinct fossil tips (†)
    double icon_sz = fmin(28.0, fmax(12.0, col_step * 0.56));
    int living_col_idx = 0;

    for (int32_t i = 0; i < cnt; i++) {
        if (!vis[i]) continue;
        const PelagicClade* c = pelagic_tree_get_clade(i);
        if (!c) continue;
        double ex = g_ui.tree_node_x[i];
        double ey = g_ui.tree_node_y[i];

        if (ex < L->tree_plot.x - 40.0 || ex > L->tree_plot.x + L->tree_plot.w + 40.0) continue;

        int is_sel   = (c->id == g_ui.tree_sel_clade_id);
        int is_cmp   = (g_ui.tree_cmp_clade_id > 0 && c->id == g_ui.tree_cmp_clade_id);
        int is_hl    = (g_ui.highlight_clade_id > 0 && c->id == g_ui.highlight_clade_id);
        int is_alive = (c->live_pop > 0);
        int is_hov   = mouse_in_plot &&
                       fabs((double)g_ui.mouse_x - ex) <= fmax(13.0, icon_sz * 0.62) &&
                       fabs((double)g_ui.mouse_y - ey) <= fmax(16.0, icon_sz * 0.72 + 10.0);

        char name_fb[40];
        const char* sname = clade_display_name(c, name_fb, sizeof(name_fb));

        if (is_hov) {
            char tip[160];
            if (is_alive) {
                snprintf(tip, sizeof(tip), "%s (#C%d) · Live %d (Peak %d) · %s · LMB: Select · RMB: Compare",
                         sname, c->id, c->live_pop, c->peak_pop, spec_tag_name(c->spec_tag));
            } else {
                snprintf(tip, sizeof(tip), "%s (#C%d †) · Extinct %.1fm (Peak %d) · %s · RMB: Compare",
                         sname, c->id, (double)c->extinct_min, c->peak_pop, extinct_cause_badge(c->extinct_cause));
            }
            Rect hr = { ex - 22.0, ey - 20.0, 44.0, 52.0 };
            set_tooltip_if_hovered(hr, tip);
        }

        if (is_hl) {
            double hrad = icon_sz * 0.72 + 4.5 + pulse * 3.0;
            cairo_arc(cr, ex, ey, hrad, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 0.14, 0.98, 0.62, 0.14 + 0.18 * pulse);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.7);
            cairo_set_source_rgba(cr, 0.22, 1.00, 0.68, 0.72 + 0.28 * pulse);
            cairo_stroke(cr);
        }
        if (is_sel) {
            cairo_arc(cr, ex, ey, icon_sz * 0.68 + 3.5, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 1.0, 0.84, 0.28, 0.24);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.6);
            cairo_set_source_rgba(cr, 1.0, 0.88, 0.34, 0.98);
            cairo_stroke(cr);
        } else if (is_cmp) {
            cairo_arc(cr, ex, ey, icon_sz * 0.66 + 3.0, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 0.28, 0.90, 1.0, 0.22);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.5);
            cairo_set_source_rgba(cr, 0.34, 0.96, 1.0, 0.94);
            cairo_stroke(cr);
        } else if (is_hov) {
            cairo_arc(cr, ex, ey, icon_sz * 0.64 + 2.5, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 0.42, 0.90, 1.0, 0.18);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.1);
            cairo_set_source_rgba(cr, 0.56, 0.94, 1.0, 0.80);
            cairo_stroke(cr);
        }

        if (is_alive) {
            draw_modular_body_cairo(cr, ex, ey, icon_sz, c->cur_body, c->cur_diet, c->cur_rgb, is_sel ? 1.0 : 0.95);

            double ly = ey + icon_sz * 0.56 + 11.0;
            char pop_buf[24];
            snprintf(pop_buf, sizeof(pop_buf), "C%d·%d", c->id, c->live_pop);

            if (col_step >= 78.0) {
                // Spacious centered 2-line label: italic binomial over mono C<id>·<pop>
                cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC,
                                       is_sel ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
                cairo_set_font_size(cr, is_sel ? 10.0 : 9.2);
                cairo_text_extents_t se;
                cairo_text_extents(cr, sname, &se);
                if (is_hl)       cairo_set_source_rgba(cr, 0.36, 1.00, 0.74, 0.98);
                else if (is_sel) cairo_set_source_rgba(cr, 1.00, 0.92, 0.52, 0.98);
                else if (is_cmp) cairo_set_source_rgba(cr, 0.42, 0.96, 1.00, 0.98);
                else             cairo_set_source_rgba(cr, 0.86, 0.95, 1.00, 0.94);
                double sx_lbl = ex - se.width * 0.5 - se.x_bearing;
                double min_lx = L->tree_plot.x + 56.0;
                double max_lx = L->tree_plot.x + L->tree_plot.w - se.width - 8.0;
                if (sx_lbl < min_lx) sx_lbl = min_lx;
                if (sx_lbl > max_lx) sx_lbl = max_lx;
                cairo_move_to(cr, sx_lbl, ly);
                cairo_show_text(cr, sname);

                cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
                cairo_set_font_size(cr, 8.6);
                cairo_text_extents_t pe;
                cairo_text_extents(cr, pop_buf, &pe);
                cairo_set_source_rgba(cr, 0.64, 0.82, 0.94, is_sel ? 0.96 : 0.82);
                double px_lbl = ex - pe.width * 0.5 - pe.x_bearing;
                double max_px = L->tree_plot.x + L->tree_plot.w - pe.width - 8.0;
                if (px_lbl < min_lx) px_lbl = min_lx;
                if (px_lbl > max_px) px_lbl = max_px;
                cairo_move_to(cr, px_lbl, ly + 10.5);
                cairo_show_text(cr, pop_buf);
            } else if (col_step >= 42.0) {
                // Staggered compact horizontal label so adjacent columns NEVER touch
                double stag = (living_col_idx & 1) ? 10.5 : 0.0;
                char compact[20];
                snprintf(compact, sizeof(compact), "C%d·%d", c->id, c->live_pop);
                cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL,
                                       is_sel ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
                cairo_set_font_size(cr, 8.5);
                cairo_text_extents_t pe;
                cairo_text_extents(cr, compact, &pe);
                if (is_sel)      cairo_set_source_rgba(cr, 1.00, 0.92, 0.50, 0.98);
                else if (is_hl)  cairo_set_source_rgba(cr, 0.36, 1.00, 0.74, 0.98);
                else if (is_cmp) cairo_set_source_rgba(cr, 0.42, 0.96, 1.00, 0.98);
                else             cairo_set_source_rgba(cr, 0.80, 0.92, 1.00, 0.90);
                cairo_move_to(cr, ex - pe.width * 0.5 - pe.x_bearing, ly + stag);
                cairo_show_text(cr, compact);
            } else {
                // Dense tree: crisp -38 deg rotated micro-labels (zero collision even at 40+ lineages!)
                char micro[20];
                snprintf(micro, sizeof(micro), "C%d", c->id);
                cairo_save(cr);
                cairo_translate(cr, ex, ly - 1.0);
                cairo_rotate(cr, -0.66);
                cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL,
                                       is_sel ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
                cairo_set_font_size(cr, is_sel ? 8.8 : 7.8);
                if (is_sel)      cairo_set_source_rgba(cr, 1.00, 0.92, 0.50, 0.98);
                else if (is_hl)  cairo_set_source_rgba(cr, 0.36, 1.00, 0.74, 0.98);
                else if (is_cmp) cairo_set_source_rgba(cr, 0.42, 0.96, 1.00, 0.98);
                else             cairo_set_source_rgba(cr, 0.72, 0.86, 0.96, 0.82);
                cairo_move_to(cr, -14.0, 4.0);
                cairo_show_text(cr, micro);
                cairo_restore(cr);
            }
            living_col_idx++;
        } else {
            // Extinct Fossil Tip: horizontal cross-tick + muted silhouette + crisp amber-slate † badge
            cairo_set_line_width(cr, is_sel ? 1.8 : 1.2);
            cairo_set_source_rgba(cr, 0.92, 0.70, 0.38, is_sel ? 0.96 : 0.62);
            cairo_move_to(cr, ex - 6.5, ey);
            cairo_line_to(cr, ex + 6.5, ey);
            cairo_stroke(cr);

            if (is_sel || is_hov || is_cmp || col_step >= 30.0) {
                draw_modular_body_cairo(cr, ex, ey - 10.0, fmin(15.0, icon_sz * 0.72),
                                        c->cur_body, c->cur_diet, c->cur_rgb,
                                        (is_sel || is_hov) ? 0.88 : 0.38);
            }

            char flbl[24];
            if (is_sel || is_hov || col_step >= 40.0) snprintf(flbl, sizeof(flbl), "†C%d", c->id);
            else                                       snprintf(flbl, sizeof(flbl), "†");

            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, is_sel ? 9.4 : 8.4);
            cairo_text_extents_t fe;
            cairo_text_extents(cr, flbl, &fe);
            cairo_set_source_rgba(cr, 0.92, 0.76, 0.48, (is_sel || is_hov) ? 0.98 : 0.70);
            cairo_move_to(cr, ex - fe.width * 0.5 - fe.x_bearing, ey + 11.0);
            cairo_show_text(cr, flbl);
        }
    }
}

// =========================================================================
// VIEW 3 RENDERER: LIVE DIRECTED FOOD WEB (TROPHIC STRATIFIED GRAPH)
// =========================================================================

static void fw_eval_cubic(
    double x0, double y0, double x1, double y1,
    double x2, double y2, double x3, double y3,
    double t, double* out_x, double* out_y
) {
    double u = 1.0 - t;
    double tt = t * t;
    double uu = u * u;
    double uuu = uu * u;
    double ttt = tt * t;
    *out_x = uuu * x0 + 3.0 * uu * t * x1 + 3.0 * u * tt * x2 + ttt * x3;
    *out_y = uuu * y0 + 3.0 * uu * t * y1 + 3.0 * u * tt * y2 + ttt * y3;
}

static void fw_draw_arrowhead(
    cairo_t* cr, double tip_x, double tip_y, double dir_x, double dir_y,
    double len, double half_w, double r, double g, double b, double alpha
) {
    double d = hypot(dir_x, dir_y);
    if (d < 1e-4) return;
    double ux = dir_x / d;
    double uy = dir_y / d;
    double nx = -uy;
    double ny = ux;
    double bx = tip_x - ux * len;
    double by = tip_y - uy * len;

    cairo_move_to(cr, tip_x, tip_y);
    cairo_line_to(cr, bx + nx * half_w, by + ny * half_w);
    cairo_line_to(cr, bx + ux * (len * 0.22), by + uy * (len * 0.22));
    cairo_line_to(cr, bx - nx * half_w, by - ny * half_w);
    cairo_close_path(cr);
    cairo_set_source_rgba(cr, r, g, b, alpha);
    cairo_fill(cr);
}

static void fw_sort_tier_center_out(int* arr, int n) {
    // First sort descending by live_pop (then peak_pop, then id)
    for (int a = 1; a < n; a++) {
        int key = arr[a];
        const PelagicClade* ck = pelagic_tree_get_clade(key);
        int kp = ck ? (ck->live_pop * 1000 + ck->peak_pop) : 0;
        int b = a - 1;
        while (b >= 0) {
            const PelagicClade* cb = pelagic_tree_get_clade(arr[b]);
            int bp = cb ? (cb->live_pop * 1000 + cb->peak_pop) : 0;
            if (bp >= kp) break;
            arr[b + 1] = arr[b];
            b--;
        }
        arr[b + 1] = key;
    }
    // Reorder center-out so largest species anchor the center of each trophic arc
    int tmp[FW_MAX_NODES];
    int mid = n / 2;
    for (int k = 0; k < n && k < FW_MAX_NODES; k++) {
        int off = (k + 1) / 2;
        int pos = (k & 1) ? (mid - off) : (mid + off);
        if (pos < 0) pos = 0;
        if (pos >= n) pos = n - 1;
        tmp[pos] = arr[k];
    }
    for (int k = 0; k < n && k < FW_MAX_NODES; k++) arr[k] = tmp[k];
}

typedef struct FwEdgePill {
    double x, y;
    double r, g, b;
    char   txt[20];
} FwEdgePill;

static void draw_food_web_view(
    cairo_t* cr, const UiLayout* L, int32_t cnt,
    double plot_cx, double plot_cy, double z, double pulse
) {
    memset(s_fw_node_r, 0, sizeof(s_fw_node_r));

    double px0 = L->tree_plot.x;
    double py0 = L->tree_plot.y;
    double pw  = L->tree_plot.w;
    double ph  = L->tree_plot.h;

    // 1. Collect active predation edges & participating clades + top 16 living species
    int32_t edge_cnt = pelagic_foodweb_edge_count();
    if (edge_cnt > FOODWEB_MAX_EDGES) edge_cnt = FOODWEB_MAX_EDGES;

    uint8_t in_web[TREE_MAX_CLADES];
    memset(in_web, 0, sizeof(in_web));
    int fw_nodes[FW_MAX_NODES];
    int fw_n = 0;
    int active_pred_edges = 0;

    for (int32_t k = 0; k < edge_cnt; k++) {
        const PelagicFoodEdge* e = pelagic_foodweb_get_edge(k);
        if (!e || e->bites_per_min <= 0.1f) continue;
        int pi = find_clade_idx(e->pred_clade_id, cnt);
        int qi = find_clade_idx(e->prey_clade_id, cnt);
        if (pi < 0 || qi < 0) continue;
        active_pred_edges++;
        if (!in_web[pi] && fw_n < FW_MAX_NODES) { in_web[pi] = 1u; fw_nodes[fw_n++] = pi; }
        if (!in_web[qi] && fw_n < FW_MAX_NODES) { in_web[qi] = 1u; fw_nodes[fw_n++] = qi; }
    }

    int32_t top_living[16];
    int32_t top_n = pelagic_tree_top_living(top_living, 16);
    for (int32_t k = 0; k < top_n && fw_n < FW_MAX_NODES; k++) {
        int idx = (int)top_living[k];
        if (idx >= 0 && idx < cnt && !in_web[idx]) {
            in_web[idx] = 1u;
            fw_nodes[fw_n++] = idx;
        }
    }

    // Fallback if all clades are extinct
    if (fw_n == 0 && cnt > 0) {
        for (int32_t i = 0; i < cnt && fw_n < 12; i++) {
            in_web[i] = 1u;
            fw_nodes[fw_n++] = (int)i;
        }
    }

    // 2. Partition into 3 trophic tiers: 0=Grazers (<0.35), 1=Omnivores (0.35..0.65), 2=Carnivores (>0.65)
    int tier_idx[3][FW_MAX_NODES];
    int tier_cnt[3] = { 0, 0, 0 };
    for (int k = 0; k < fw_n; k++) {
        int idx = fw_nodes[k];
        const PelagicClade* c = pelagic_tree_get_clade(idx);
        if (!c) continue;
        int t = (c->cur_diet < 0.35f) ? 0 : ((c->cur_diet > 0.65f) ? 2 : 1);
        if (tier_cnt[t] < FW_MAX_NODES) {
            tier_idx[t][tier_cnt[t]++] = idx;
        }
    }
    for (int t = 0; t < 3; t++) {
        if (tier_cnt[t] > 1) fw_sort_tier_center_out(tier_idx[t], tier_cnt[t]);
    }

    // 3. Compute adaptive trophic stratified layout (un-zoomed coords first)
    double algae_bx = plot_cx;
    double algae_by = py0 + ph - 54.0;
    double top_y    = py0 + (active_pred_edges == 0 ? 64.0 : 52.0);
    double bot_y    = algae_by - 58.0;
    double span_y   = fmax(160.0, bot_y - top_y);

    double tw_band[3];
    double tw_sum = 0.0;
    for (int t = 0; t < 3; t++) {
        if (tier_cnt[t] == 0)      tw_band[t] = 0.50;
        else if (tier_cnt[t] > 7)  tw_band[t] = 1.85;
        else                       tw_band[t] = 1.00;
        tw_sum += tw_band[t];
    }

    // Top-to-bottom order: Tier 2 (Carnivores), Tier 1 (Omnivores), Tier 0 (Grazers)
    double band_y0[3], band_y1[3];
    double cur_y = top_y;
    for (int ord = 2; ord >= 0; ord--) {
        double bh = span_y * (tw_band[ord] / tw_sum);
        band_y0[ord] = cur_y;
        band_y1[ord] = cur_y + bh;
        cur_y += bh;
    }

    // Draw subtle horizontal trophic zone dividers & left labels
    static const char* const k_tier_lbl[3] = {
        "GRAZERS", "OMNIVORES", "APEX & CARNIVORES"
    };
    static const double k_tier_col[3][3] = {
        {0.24, 0.94, 0.56}, {1.00, 0.78, 0.26}, {1.00, 0.38, 0.44}
    };
    static const double dash_tier[2] = { 3.5, 5.5 };
    for (int t = 0; t < 3; t++) {
        double sy0 = plot_cy + (band_y0[t] - plot_cy) * z + g_ui.tree_pan_y;
        double sy1 = plot_cy + (band_y1[t] - plot_cy) * z + g_ui.tree_pan_y;
        double sym = 0.5 * (sy0 + sy1);

        if (t < 2 && sy0 > py0 + 18.0 && sy0 < py0 + ph - 18.0) {
            cairo_save(cr);
            cairo_set_dash(cr, dash_tier, 2, 0.0);
            cairo_set_line_width(cr, 0.8);
            cairo_set_source_rgba(cr, 0.42, 0.78, 1.00, 0.11);
            cairo_move_to(cr, px0 + 12.0, sy0);
            cairo_line_to(cr, px0 + pw - 12.0, sy0);
            cairo_stroke(cr);
            cairo_restore(cr);
        }
        if (sym > py0 + 24.0 && sym < py0 + ph - 24.0) {
            cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 8.2);
            cairo_set_source_rgba(cr, k_tier_col[t][0], k_tier_col[t][1], k_tier_col[t][2],
                                  tier_cnt[t] > 0 ? 0.52 : 0.24);
            cairo_move_to(cr, px0 + 12.0, sy0 + 13.0);
            cairo_show_text(cr, k_tier_lbl[t]);
        }
    }

    // Place species along graceful concentric arcs per trophic tier
    double base_x[FW_MAX_NODES], base_y[FW_MAX_NODES], base_r[FW_MAX_NODES];
    int    node_slot[TREE_MAX_CLADES];
    for (int i = 0; i < TREE_MAX_CLADES; i++) node_slot[i] = -1;
    for (int k = 0; k < fw_n; k++) node_slot[fw_nodes[k]] = k;

    double x_left  = px0 + 96.0;
    double x_right = px0 + pw - 74.0;
    double avail_x = fmax(120.0, x_right - x_left);

    for (int t = 0; t < 3; t++) {
        int n = tier_cnt[t];
        if (n <= 0) continue;
        double yc = 0.5 * (band_y0[t] + band_y1[t]);
        double bh = band_y1[t] - band_y0[t];
        int two_rows = (n > 7);
        int n0 = two_rows ? ((n + 1) / 2) : n;
        int n1 = n - n0;

        for (int k = 0; k < n; k++) {
            int idx = tier_idx[t][k];
            int slot = node_slot[idx];
            if (slot < 0) continue;
            const PelagicClade* c = pelagic_tree_get_clade(idx);
            int pop_v = (c && c->live_pop > 0) ? c->live_pop : 1;
            double nr = 15.0 + log2((double)pop_v + 1.0) * 1.80;
            if (nr > 24.5) nr = 24.5;
            if (nr < 15.0) nr = 15.0;

            int row = (two_rows && k >= n0) ? 1 : 0;
            int rk  = row ? (k - n0) : k;
            int rn  = row ? n1 : n0;
            double u = (rn <= 1) ? 0.5 : ((double)rk / (double)(rn - 1));

            double margin = 0.0;
            if (rn == 2)      margin = 0.24;
            else if (rn == 3) margin = 0.12;
            else if (rn == 4) margin = 0.06;
            else if (row == 1) margin = 0.06;

            double bx = x_left + (margin + u * (1.0 - 2.0 * margin)) * avail_x;
            double row_off = two_rows ? ((row == 0 ? -0.23 : 0.23) * bh) : 0.0;
            double arch_h  = fmin(18.0, bh * 0.14);
            double by = yc + row_off - arch_h * sin(u * M_PI);

            base_x[slot] = bx;
            base_y[slot] = by;
            base_r[slot] = nr;
        }
    }

    // 4-pass gentle pairwise separation guarantee so ZERO nodes ever overlap
    for (int iter = 0; iter < 4; iter++) {
        for (int a = 0; a < fw_n; a++) {
            for (int b = a + 1; b < fw_n; b++) {
                double dx = base_x[b] - base_x[a];
                double dy = base_y[b] - base_y[a];
                double dist = hypot(dx, dy);
                double min_d = base_r[a] + base_r[b] + 28.0;
                if (dist < min_d) {
                    if (dist < 1e-3) { dx = 1.0; dy = 0.0; dist = 1.0; }
                    double push = (min_d - dist) * 0.52;
                    double ux = dx / dist;
                    double uy = dy / dist;
                    base_x[a] -= ux * push; base_y[a] -= uy * push * 0.55;
                    base_x[b] += ux * push; base_y[b] += uy * push * 0.55;
                }
            }
        }
        for (int a = 0; a < fw_n; a++) {
            if (base_x[a] < px0 + 58.0)       base_x[a] = px0 + 58.0;
            if (base_x[a] > px0 + pw - 58.0)  base_x[a] = px0 + pw - 58.0;
            if (base_y[a] < py0 + 48.0)       base_y[a] = py0 + 48.0;
            if (base_y[a] > algae_by - 52.0)  base_y[a] = algae_by - 52.0;
        }
    }

    // Transform nodes & Phytoplankton base orb to screen space
    double rad_sc = fmin(1.45, fmax(0.78, sqrt(z)));
    double algae_x = plot_cx + (algae_bx - plot_cx) * z + g_ui.tree_pan_x;
    double algae_y = plot_cy + (algae_by - plot_cy) * z + g_ui.tree_pan_y;
    double algae_r = 24.0 * rad_sc;

    for (int k = 0; k < fw_n; k++) {
        int idx = fw_nodes[k];
        g_ui.tree_node_x[idx]   = plot_cx + (base_x[k] - plot_cx) * z + g_ui.tree_pan_x;
        g_ui.tree_node_y[idx]   = plot_cy + (base_y[k] - plot_cy) * z + g_ui.tree_pan_y;
        g_ui.tree_node_vis[idx] = 1;
        s_fw_node_r[idx]        = base_r[k] * rad_sc;
    }

    // 4. Determine hovered node & spotlight focus
    int mouse_in_plot = pt_in(L->tree_plot, g_ui.mouse_x, g_ui.mouse_y) && !g_ui.tree_dragging;
    int32_t hov_id = mouse_in_plot ? pick_clade_at(L, g_ui.mouse_x, g_ui.mouse_y) : -1;
    int hov_algae = mouse_in_plot && hov_id <= 0 &&
                    (hypot((double)g_ui.mouse_x - algae_x, (double)g_ui.mouse_y - algae_y) <= algae_r + 12.0);

    int32_t focus_id = -1;
    int spotlight_active = 0;
    if (hov_id > 0) {
        focus_id = hov_id;
        spotlight_active = 1;
    } else if (g_ui.tree_sel_clade_id > 0) {
        int sidx = find_clade_idx(g_ui.tree_sel_clade_id, cnt);
        if (sidx >= 0 && g_ui.tree_node_vis[sidx]) {
            focus_id = g_ui.tree_sel_clade_id;
            for (int32_t k = 0; k < edge_cnt; k++) {
                const PelagicFoodEdge* e = pelagic_foodweb_get_edge(k);
                if (e && e->bites_per_min > 0.1f &&
                    (e->pred_clade_id == focus_id || e->prey_clade_id == focus_id)) {
                    spotlight_active = 1;
                    break;
                }
            }
        }
    }

    // Mark nodes directly connected to focus_id for crisp visual spotlight
    uint8_t focus_peer[TREE_MAX_CLADES];
    memset(focus_peer, 0, sizeof(focus_peer));
    if (focus_id > 0) {
        int fidx = find_clade_idx(focus_id, cnt);
        if (fidx >= 0) focus_peer[fidx] = 1u;
        for (int32_t k = 0; k < edge_cnt; k++) {
            const PelagicFoodEdge* e = pelagic_foodweb_get_edge(k);
            if (!e || e->bites_per_min <= 0.1f) continue;
            if (e->pred_clade_id == focus_id || e->prey_clade_id == focus_id) {
                int pi = find_clade_idx(e->pred_clade_id, cnt);
                int qi = find_clade_idx(e->prey_clade_id, cnt);
                if (pi >= 0) focus_peer[pi] = 1u;
                if (qi >= 0) focus_peer[qi] = 1u;
            }
        }
    }

    // 5. Render soft emerald grazing arcs from Plant-Lean / Omnivore species down to Phytoplankton base
    for (int k = 0; k < fw_n; k++) {
        int idx = fw_nodes[k];
        const PelagicClade* c = pelagic_tree_get_clade(idx);
        if (!c || c->live_pop <= 0 || c->cur_diet >= 0.65f) continue;

        double pa = clamp01_d((0.65 - (double)c->cur_diet) / 0.65);
        double nx = g_ui.tree_node_x[idx];
        double ny = g_ui.tree_node_y[idx];
        double nr = s_fw_node_r[idx];

        double dx = algae_x - nx;
        double dy = algae_y - ny;
        double dist = hypot(dx, dy);
        if (dist < nr + algae_r + 6.0) continue;

        double ux = dx / dist;
        double uy = dy / dist;
        double x0 = nx + ux * (nr + 3.0);
        double y0 = ny + uy * (nr + 3.0);
        double x3 = algae_x - ux * (algae_r + 4.0);
        double y3 = algae_y - uy * (algae_r + 4.0);

        double bow = (nx - algae_x) * 0.18;
        double c1x = lerp_d(x0, x3, 0.35) + bow;
        double c1y = lerp_d(y0, y3, 0.25) + 14.0 * z;
        double c2x = lerp_d(x0, x3, 0.68) + bow * 0.65;
        double c2y = lerp_d(y0, y3, 0.78);

        int is_foc = (focus_id > 0 && c->id == focus_id) || hov_algae;
        double ga = is_foc ? (0.48 + 0.36 * pa)
                           : (spotlight_active ? (0.06 + 0.06 * pa) : (0.14 + 0.26 * pa));
        double glw = 0.95 + pa * 1.45 + fmin(1.4, log2((double)c->live_pop + 1.0) * 0.18);

        if (is_foc) {
            cairo_move_to(cr, x0, y0);
            cairo_curve_to(cr, c1x, c1y, c2x, c2y, x3, y3);
            cairo_set_line_width(cr, glw + 4.0);
            cairo_set_source_rgba(cr, 0.18, 0.96, 0.56, 0.14 * pa);
            cairo_stroke(cr);
        }

        cairo_move_to(cr, x0, y0);
        cairo_curve_to(cr, c1x, c1y, c2x, c2y, x3, y3);
        cairo_set_line_width(cr, glw);
        cairo_set_source_rgba(cr, 0.22, 0.94, 0.56, ga);
        cairo_stroke(cr);

        // Soft animated emerald plankton shimmer rising from algae -> grazer
        if (is_foc || (!spotlight_active && c->cur_diet < 0.35f)) {
            int ndots = is_foc ? 2 : 1;
            for (int d = 0; d < ndots; d++) {
                double phase = fmod((double)g_ui.anim_time_s * 0.38 + (double)k * 0.17 + (double)d * 0.5, 1.0);
                double tt = 1.0 - phase; // flow upward from algae (t=1) to grazer (t=0)
                double px, py;
                fw_eval_cubic(x0, y0, c1x, c1y, c2x, c2y, x3, y3, tt, &px, &py);
                cairo_arc(cr, px, py, is_foc ? 2.5 : 1.9, 0.0, 2.0 * M_PI);
                cairo_set_source_rgba(cr, 0.42, 1.00, 0.68, is_foc ? 0.90 : 0.48);
                cairo_fill(cr);
            }
        }
    }

    // 6. Render directed curved cubic Bezier predation arrows (Pass 0: background, Pass 1: spotlighted)
    FwEdgePill pills[FOODWEB_MAX_EDGES];
    int pill_n = 0;

    for (int pass = 0; pass < 2; pass++) {
        for (int32_t k = 0; k < edge_cnt; k++) {
            const PelagicFoodEdge* e = pelagic_foodweb_get_edge(k);
            if (!e || e->bites_per_min <= 0.1f) continue;

            int pi = find_clade_idx(e->pred_clade_id, cnt);
            int qi = find_clade_idx(e->prey_clade_id, cnt);
            if (pi < 0 || qi < 0 || !g_ui.tree_node_vis[pi] || !g_ui.tree_node_vis[qi]) continue;

            int is_out = (focus_id > 0 && e->pred_clade_id == focus_id);
            int is_in  = (focus_id > 0 && e->prey_clade_id == focus_id);
            int is_rel = is_out || is_in;

            if (pass == 0 && is_rel)  continue;
            if (pass == 1 && !is_rel) continue;

            double x_pred = g_ui.tree_node_x[pi];
            double y_pred = g_ui.tree_node_y[pi];
            double r_pred = s_fw_node_r[pi];
            double x_prey = g_ui.tree_node_x[qi];
            double y_prey = g_ui.tree_node_y[qi];
            double r_prey = s_fw_node_r[qi];

            double x0, y0, c1x, c1y, c2x, c2y, x3, y3;
            if (pi == qi) {
                // Cannibalism self-loop arcing neatly above-right of the species orb
                double lr = r_pred + 26.0 * rad_sc;
                double a0 = -2.25;
                double a3 = -0.78;
                x0  = x_pred + cos(a0) * (r_pred + 3.0);
                y0  = y_pred + sin(a0) * (r_pred + 3.0);
                c1x = x_pred + cos(a0 - 0.35) * (r_pred + lr);
                c1y = y_pred + sin(a0 - 0.35) * (r_pred + lr);
                c2x = x_pred + cos(a3 + 0.35) * (r_pred + lr);
                c2y = y_pred + sin(a3 + 0.35) * (r_pred + lr);
                x3  = x_pred + cos(a3) * (r_pred + 6.5);
                y3  = y_pred + sin(a3) * (r_pred + 6.5);
            } else {
                double dx = x_prey - x_pred;
                double dy = y_prey - y_pred;
                double dist = hypot(dx, dy);
                if (dist < 1.0) continue;
                double ux = dx / dist;
                double uy = dy / dist;
                // Directed right-hand normal separates reciprocal A->B and B->A arrows automatically!
                double nx = -uy;
                double ny = ux;
                double bow = fmin(72.0 * z, fmax(22.0, dist * 0.22));

                double raw_c1x = lerp_d(x_pred, x_prey, 0.32) + nx * bow;
                double raw_c1y = lerp_d(y_pred, y_prey, 0.32) + ny * bow;
                double raw_c2x = lerp_d(x_pred, x_prey, 0.68) + nx * bow;
                double raw_c2y = lerp_d(y_pred, y_prey, 0.68) + ny * bow;

                double t0x = raw_c1x - x_pred, t0y = raw_c1y - y_pred;
                double t0d = fmax(1e-4, hypot(t0x, t0y));
                x0 = x_pred + (t0x / t0d) * (r_pred + 3.5);
                y0 = y_pred + (t0y / t0d) * (r_pred + 3.5);

                double t3x = x_prey - raw_c2x, t3y = y_prey - raw_c2y;
                double t3d = fmax(1e-4, hypot(t3x, t3y));
                x3 = x_prey - (t3x / t3d) * (r_prey + 6.5);
                y3 = y_prey - (t3y / t3d) * (r_prey + 6.5);

                c1x = raw_c1x; c1y = raw_c1y;
                c2x = raw_c2x; c2y = raw_c2y;
            }

            double lw = 1.35 + fmin(5.2, log2((double)e->bites_per_min + 1.0) * 0.92);
            double alpha = is_rel ? 0.96 : (spotlight_active ? 0.16 : 0.78);

            // Color coding: outgoing ("Preys on") vivid crimson->amber; incoming ("Preyed on by") warm gold->crimson
            double sr, sg, sb, er, eg, eb;
            if (is_in && !is_out) {
                sr = 1.00; sg = 0.68; sb = 0.22;
                er = 1.00; eg = 0.32; eb = 0.38;
            } else {
                sr = 1.00; sg = 0.34; sb = 0.42;
                er = 1.00; eg = 0.74; eb = 0.28;
            }

            if (is_rel) {
                cairo_move_to(cr, x0, y0);
                cairo_curve_to(cr, c1x, c1y, c2x, c2y, x3, y3);
                cairo_set_line_width(cr, lw + 5.0);
                cairo_set_source_rgba(cr, sr, sg, sb, 0.20 + 0.08 * pulse);
                cairo_stroke(cr);
            }

            cairo_pattern_t* epat = cairo_pattern_create_linear(x0, y0, x3, y3);
            cairo_pattern_add_color_stop_rgba(epat, 0.0, sr, sg, sb, alpha);
            cairo_pattern_add_color_stop_rgba(epat, 1.0, er, eg, eb, alpha);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            cairo_move_to(cr, x0, y0);
            cairo_curve_to(cr, c1x, c1y, c2x, c2y, x3, y3);
            cairo_set_line_width(cr, is_rel ? (lw + 0.7) : lw);
            cairo_set_source(cr, epat);
            cairo_stroke(cr);
            cairo_pattern_destroy(epat);

            // Crisp arrowhead pointing at prey
            double ah_len = fmin(14.5, fmax(8.5, 7.5 + lw * 1.15));
            double ah_hw  = ah_len * 0.46;
            fw_draw_arrowhead(cr, x3, y3, x3 - c2x, y3 - c2y, ah_len, ah_hw, er, eg, eb, alpha);

            // Animated flowing energy dots along the predation curve
            if (is_rel || !spotlight_active) {
                int ndots = (e->bites_per_min >= 8.0f) ? 3 : 2;
                double spd = 0.42 + fmin(0.60, log2((double)e->bites_per_min + 1.0) * 0.12);
                for (int d = 0; d < ndots; d++) {
                    double tt = fmod((double)g_ui.anim_time_s * spd + (double)k * 0.19 + (double)d / (double)ndots, 1.0);
                    double et = 0.06 + tt * 0.84;
                    double px, py;
                    fw_eval_cubic(x0, y0, c1x, c1y, c2x, c2y, x3, y3, et, &px, &py);
                    double dr = is_rel ? (2.2 + fmin(1.6, lw * 0.25)) : 2.0;
                    cairo_arc(cr, px, py, dr, 0.0, 2.0 * M_PI);
                    cairo_set_source_rgba(cr, 1.00, 0.94, 0.74, is_rel ? 0.96 : 0.74);
                    cairo_fill(cr);
                }
            }

            // Collect exact bites/m pill labels for spotlighted edges (or sparse webs)
            if ((is_rel || (!spotlight_active && active_pred_edges <= 6)) && pill_n < FOODWEB_MAX_EDGES) {
                double mx_e, my_e;
                fw_eval_cubic(x0, y0, c1x, c1y, c2x, c2y, x3, y3, 0.50, &mx_e, &my_e);
                FwEdgePill* pl = &pills[pill_n++];
                pl->x = mx_e;
                pl->y = my_e;
                pl->r = is_in && !is_out ? 1.00 : 1.00;
                pl->g = is_in && !is_out ? 0.72 : 0.44;
                pl->b = is_in && !is_out ? 0.26 : 0.48;
                if (e->bites_per_min >= 100.0f) snprintf(pl->txt, sizeof(pl->txt), "%.0f/m", (double)e->bites_per_min);
                else                            snprintf(pl->txt, sizeof(pl->txt), "%.1f/m", (double)e->bites_per_min);
            }
        }
    }

    // 7. Render Phytoplankton & Detritus Base Orb at bottom center
    {
        cairo_pattern_t* aglow = cairo_pattern_create_radial(
            algae_x, algae_y, algae_r * 0.35, algae_x, algae_y, algae_r * 2.15
        );
        cairo_pattern_add_color_stop_rgba(aglow, 0.0, 0.16, 0.96, 0.56, 0.30 + 0.10 * pulse);
        cairo_pattern_add_color_stop_rgba(aglow, 1.0, 0.16, 0.96, 0.56, 0.0);
        cairo_arc(cr, algae_x, algae_y, algae_r * 2.15, 0.0, 2.0 * M_PI);
        cairo_set_source(cr, aglow);
        cairo_fill(cr);
        cairo_pattern_destroy(aglow);

        cairo_arc(cr, algae_x, algae_y, algae_r, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, 0.025, 0.145, 0.105, 0.94);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, hov_algae ? 2.2 : 1.5);
        cairo_set_source_rgba(cr, 0.24, 0.98, 0.62, hov_algae ? 0.98 : 0.82);
        cairo_stroke(cr);

        // Drifting luminous phytoplankton dots inside orb
        for (int p = 0; p < 7; p++) {
            double ang = (double)p * 0.8976 + (double)g_ui.anim_time_s * 0.42;
            double rad = algae_r * (0.24 + 0.36 * (double)((p * 37) % 10) / 10.0);
            double px = algae_x + cos(ang) * rad;
            double py = algae_y + sin(ang * 1.15) * rad;
            cairo_arc(cr, px, py, 2.0 + (p & 1), 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 0.44, 1.00, 0.68, 0.85);
            cairo_fill(cr);
        }

        const char* albl = "PHYTOPLANKTON & DETRITUS";
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.2);
        cairo_text_extents_t ae;
        cairo_text_extents(cr, albl, &ae);
        double apw = ae.width + 14.0;
        double apx = algae_x - apw * 0.5;
        double apy = algae_y + algae_r + 5.0;
        rounded_rect(cr, apx, apy, apw, 15.0, 4.5);
        cairo_set_source_rgba(cr, 0.010, 0.048, 0.042, 0.88);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.8);
        cairo_set_source_rgba(cr, 0.24, 0.96, 0.58, 0.58);
        cairo_stroke(cr);
        cairo_set_source_rgba(cr, 0.46, 1.00, 0.72, 0.98);
        cairo_move_to(cr, apx + (apw - ae.width) * 0.5 - ae.x_bearing, apy + 10.6);
        cairo_show_text(cr, albl);

        if (hov_algae) {
            set_tooltip_if_hovered(L->tree_plot,
                "Phytoplankton & Detritus — Primary energy base feeding Plant-Lean grazers & Omnivores");
        }
    }

    // 8. Render Species Nodes + Modular Body Blueprints + Non-Overlapping Labels
    for (int k = 0; k < fw_n; k++) {
        int idx = fw_nodes[k];
        const PelagicClade* c = pelagic_tree_get_clade(idx);
        if (!c) continue;

        double nx = g_ui.tree_node_x[idx];
        double ny = g_ui.tree_node_y[idx];
        double nr = s_fw_node_r[idx];

        double r_c, g_c, b_c;
        clade_color_rgb(c, g_ui.tree_color_mode, &r_c, &g_c, &b_c);

        int is_sel  = (c->id == g_ui.tree_sel_clade_id);
        int is_cmp  = (g_ui.tree_cmp_clade_id > 0 && c->id == g_ui.tree_cmp_clade_id);
        int is_hl   = (g_ui.highlight_clade_id > 0 && c->id == g_ui.highlight_clade_id);
        int is_hov  = (c->id == hov_id);
        int is_peer = (focus_peer[idx] != 0u);
        double node_a = (!spotlight_active || is_peer || is_sel || is_cmp || is_hov) ? 1.0 : 0.36;

        // Outer state halos
        if (is_hl) {
            cairo_arc(cr, nx, ny, nr + 5.5 + pulse * 3.0, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 0.14, 0.98, 0.62, 0.14 + 0.16 * pulse);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.7);
            cairo_set_source_rgba(cr, 0.22, 1.00, 0.68, 0.78 + 0.22 * pulse);
            cairo_stroke(cr);
        }
        if (is_sel) {
            cairo_arc(cr, nx, ny, nr + 4.0, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 1.00, 0.84, 0.28, 0.22);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.9);
            cairo_set_source_rgba(cr, 1.00, 0.88, 0.34, 0.98);
            cairo_stroke(cr);
        } else if (is_cmp) {
            cairo_arc(cr, nx, ny, nr + 3.5, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 0.28, 0.90, 1.00, 0.20);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.7);
            cairo_set_source_rgba(cr, 0.34, 0.96, 1.00, 0.95);
            cairo_stroke(cr);
        } else if (is_hov) {
            cairo_arc(cr, nx, ny, nr + 3.5, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 0.80, 0.95, 1.00, 0.18);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.4);
            cairo_set_source_rgba(cr, 0.92, 0.98, 1.00, 0.88);
            cairo_stroke(cr);
        }

        // Glass orb body tinted by clade color
        cairo_pattern_t* orb = cairo_pattern_create_radial(
            nx - nr * 0.28, ny - nr * 0.28, nr * 0.12, nx, ny, nr
        );
        cairo_pattern_add_color_stop_rgba(orb, 0.0, r_c * 0.28 + 0.04, g_c * 0.28 + 0.06, b_c * 0.32 + 0.10, 0.94 * node_a);
        cairo_pattern_add_color_stop_rgba(orb, 1.0, 0.014, 0.036, 0.072, 0.95 * node_a);
        cairo_arc(cr, nx, ny, nr, 0.0, 2.0 * M_PI);
        cairo_set_source(cr, orb);
        cairo_fill_preserve(cr);
        cairo_pattern_destroy(orb);
        cairo_set_line_width(cr, (is_sel || is_hov) ? 1.8 : 1.25);
        cairo_set_source_rgba(cr, r_c, g_c, b_c, (c->live_pop > 0 ? 0.86 : 0.45) * node_a);
        cairo_stroke(cr);

        // Creature modular anatomy inside orb
        draw_modular_body_cairo(cr, nx, ny, nr * 1.38, c->cur_body, c->cur_diet, c->cur_rgb,
                                (c->live_pop > 0 ? 0.98 : 0.58) * node_a);

        // Compact species label pill directly under orb
        char fb[40], lbl[36];
        const char* sname = clade_display_name(c, fb, sizeof(fb));
        if (fw_n <= 12) snprintf(lbl, sizeof(lbl), "%.16s", sname);
        else            snprintf(lbl, sizeof(lbl), "C%d·%d%s", c->id, c->live_pop, c->live_pop > 0 ? "" : "†");

        cairo_select_font_face(cr, "Fira Sans",
                               (fw_n <= 12) ? CAIRO_FONT_SLANT_ITALIC : CAIRO_FONT_SLANT_NORMAL,
                               (is_sel || is_hov) ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, (fw_n <= 12) ? 9.0 : 8.4);
        cairo_text_extents_t te;
        cairo_text_extents(cr, lbl, &te);
        double pill_w = te.width + 10.0;
        double pill_h = 13.5;
        double lx = nx - pill_w * 0.5;
        if (lx < px0 + 6.0) lx = px0 + 6.0;
        if (lx + pill_w > px0 + pw - 6.0) lx = px0 + pw - pill_w - 6.0;
        double ly = ny + nr + 3.5;

        rounded_rect(cr, lx, ly, pill_w, pill_h, 4.0);
        cairo_set_source_rgba(cr, 0.010, 0.026, 0.056, 0.82 * node_a);
        cairo_fill(cr);
        if (is_sel)      cairo_set_source_rgba(cr, 1.00, 0.92, 0.50, 0.98);
        else if (is_hl)  cairo_set_source_rgba(cr, 0.36, 1.00, 0.74, 0.98);
        else if (is_cmp) cairo_set_source_rgba(cr, 0.42, 0.96, 1.00, 0.98);
        else             cairo_set_source_rgba(cr, 0.88, 0.95, 1.00, 0.92 * node_a);
        cairo_move_to(cr, lx + (pill_w - te.width) * 0.5 - te.x_bearing, ly + 9.8);
        cairo_show_text(cr, lbl);

        // Rich trophic tooltip on hover
        if (is_hov) {
            int out_cnt = 0, in_cnt = 0;
            float out_rate = 0.0f, in_rate = 0.0f;
            for (int32_t ek = 0; ek < edge_cnt; ek++) {
                const PelagicFoodEdge* e = pelagic_foodweb_get_edge(ek);
                if (!e || e->bites_per_min <= 0.1f) continue;
                if (e->pred_clade_id == c->id) { out_cnt++; out_rate += e->bites_per_min; }
                if (e->prey_clade_id == c->id) { in_cnt++;  in_rate  += e->bites_per_min; }
            }
            const char* role = (c->cur_diet > 0.65f) ? "Carnivore"
                             : (c->cur_diet < 0.35f) ? "Grazer" : "Omnivore";
            char tip[160];
            if (out_cnt > 0 || in_cnt > 0) {
                snprintf(tip, sizeof(tip),
                         "%s (#C%d · %s · Pop %d) · Preys on %d (%.1f/m) · Preyed by %d (%.1f/m) · RMB: Compare",
                         sname, c->id, role, c->live_pop, out_cnt, (double)out_rate, in_cnt, (double)in_rate);
            } else {
                snprintf(tip, sizeof(tip),
                         "%s (#C%d · %s · Pop %d · %.0f%% meat) · Grazing Phytoplankton · LMB: Select · RMB: Compare",
                         sname, c->id, role, c->live_pop, (double)(c->cur_diet * 100.0f));
            }
            set_tooltip_if_hovered(L->tree_plot, tip);
        }
    }

    // 9. Draw crisp bites/m pill labels on spotlighted predation edges (on top of arrows & nodes)
    for (int i = 0; i < pill_n; i++) {
        // Gentle nudge if overlapping an earlier pill
        for (int j = 0; j < i; j++) {
            if (fabs(pills[i].x - pills[j].x) < 42.0 && fabs(pills[i].y - pills[j].y) < 16.0) {
                pills[i].y += (pills[i].y >= pills[j].y) ? 15.0 : -15.0;
            }
        }
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 8.4);
        cairo_text_extents_t pe;
        cairo_text_extents(cr, pills[i].txt, &pe);
        double bw = pe.width + 10.0;
        double bh = 14.0;
        double bx = pills[i].x - bw * 0.5;
        double by = pills[i].y - bh * 0.5;
        if (bx < px0 + 6.0) bx = px0 + 6.0;
        if (bx + bw > px0 + pw - 6.0) bx = px0 + pw - bw - 6.0;
        if (by < py0 + 28.0) by = py0 + 28.0;
        if (by + bh > py0 + ph - 24.0) by = py0 + ph - bh - 24.0;

        rounded_rect(cr, bx, by, bw, bh, 4.5);
        cairo_set_source_rgba(cr, 0.012, 0.026, 0.056, 0.92);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.9);
        cairo_set_source_rgba(cr, pills[i].r, pills[i].g, pills[i].b, 0.85);
        cairo_stroke(cr);

        cairo_set_source_rgba(cr, pills[i].r * 0.4 + 0.6, pills[i].g * 0.4 + 0.6, pills[i].b * 0.4 + 0.6, 0.98);
        cairo_move_to(cr, bx + (bw - pe.width) * 0.5 - pe.x_bearing, by + 10.2);
        cairo_show_text(cr, pills[i].txt);
    }

    // 10. Top-left Food Web direction legend pill
    {
        double lx = px0 + 10.0;
        double ly = py0 + 8.0;
        const char* leg1 = "PREDATOR";
        const char* leg2 = "PREY (bites/m)";
        const char* leg3 = "GRAZING";
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 8.6);
        cairo_text_extents_t e1, e2, e3;
        cairo_text_extents(cr, leg1, &e1);
        cairo_text_extents(cr, leg2, &e2);
        cairo_text_extents(cr, leg3, &e3);
        double lw = 12.0 + e1.width + 26.0 + e2.width + 26.0 + e3.width + 10.0;
        rounded_rect(cr, lx, ly, lw, 19.0, 5.5);
        cairo_set_source_rgba(cr, 0.012, 0.032, 0.068, 0.86);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.8);
        cairo_set_source_rgba(cr, 0.36, 0.82, 1.00, 0.28);
        cairo_stroke(cr);

        double cx = lx + 8.0;
        cairo_set_source_rgba(cr, 1.00, 0.44, 0.48, 0.96);
        cairo_move_to(cr, cx, ly + 12.8);
        cairo_show_text(cr, leg1);
        cx += e1.width + 5.0;

        cairo_set_line_width(cr, 1.6);
        cairo_set_source_rgba(cr, 1.00, 0.56, 0.36, 0.94);
        cairo_move_to(cr, cx, ly + 9.5);
        cairo_line_to(cr, cx + 13.0, ly + 9.5);
        cairo_stroke(cr);
        fw_draw_arrowhead(cr, cx + 16.0, ly + 9.5, 1.0, 0.0, 6.0, 3.0, 1.00, 0.72, 0.28, 0.96);
        cx += 20.0;

        cairo_set_source_rgba(cr, 1.00, 0.82, 0.46, 0.94);
        cairo_move_to(cr, cx, ly + 12.8);
        cairo_show_text(cr, leg2);
        cx += e2.width + 14.0;

        cairo_arc(cr, cx, ly + 9.5, 3.0, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, 0.24, 0.96, 0.58, 0.95);
        cairo_fill(cr);
        cairo_set_source_rgba(cr, 0.44, 0.98, 0.72, 0.94);
        cairo_move_to(cr, cx + 6.5, ly + 12.8);
        cairo_show_text(cr, leg3);
    }

    // 11. Calm fresh-run note when no carnivore predation arrows have occurred yet
    if (active_pred_edges == 0) {
        const char* note = "Grazing web active — predation arrows will appear as carnivores evolve!";
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 10.6);
        cairo_text_extents_t ne;
        cairo_text_extents(cr, note, &ne);
        double nw = ne.width + 22.0;
        double nx = plot_cx - nw * 0.5;
        double ny = py0 + 34.0;
        rounded_rect(cr, nx, ny, nw, 22.0, 6.5);
        cairo_set_source_rgba(cr, 0.014, 0.048, 0.080, 0.86);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.85);
        cairo_set_source_rgba(cr, 0.26, 0.94, 0.66, 0.44);
        cairo_stroke(cr);
        cairo_set_source_rgba(cr, 0.68, 0.96, 0.84, 0.94);
        cairo_move_to(cr, nx + (nw - ne.width) * 0.5 - ne.x_bearing, ny + 14.6);
        cairo_show_text(cr, note);
    }
}

// =========================================================================
// MAIN TREE OF LIFE 3.0 MODAL RENDERER
// =========================================================================

void draw_tree_modal(cairo_t* cr, const UiLayout* L) {
    if (!g_ui.show_tree) return;

    // Advance Ancestor-Chain Morph playback smoothly when active
    float dt_s = g_ui.anim_time_s - s_last_anim_s;
    if (dt_s < 0.0f || dt_s > 0.25f) dt_s = 0.016f;
    s_last_anim_s = g_ui.anim_time_s;
    if (g_ui.tree_morph_playing) {
        g_ui.tree_morph_t += dt_s * 0.28f;
        if (g_ui.tree_morph_t > 1.0f) g_ui.tree_morph_t = 0.0f;
    }

    double z = tree_ensure_zoom();
    tree_clamp_pan(L);

    // Backdrop dim
    cairo_set_source_rgba(cr, 0.01, 0.025, 0.055, 0.66);
    cairo_rectangle(cr, 0.0, 0.0, (double)g_ui.width, (double)g_ui.height);
    cairo_fill(cr);

    draw_glass_panel(cr, L->tree_card, 16.0, 0.94);

    int32_t cnt = pelagic_tree_clade_count();
    if (cnt > TREE_MAX_CLADES) cnt = TREE_MAX_CLADES;
    int32_t liv = pelagic_tree_living_count();

    // Compute exact max_t >= max(sim_min, tree_max_time, born_min, extinct_min, hist_time)
    double max_t = (double)pelagic_tree_max_time();
    if ((double)g_ui.sim_min > max_t) max_t = (double)g_ui.sim_min;
    for (int32_t i = 0; i < cnt; i++) {
        const PelagicClade* c = pelagic_tree_get_clade(i);
        if (!c) continue;
        if ((double)c->born_min > max_t) max_t = (double)c->born_min;
        if ((double)c->extinct_min > max_t) max_t = (double)c->extinct_min;
    }
    int32_t hcnt_chk = pelagic_tree_hist_count();
    if (hcnt_chk > 0) {
        double ht_last = (double)pelagic_tree_hist_time(hcnt_chk - 1);
        if (ht_last > max_t) max_t = ht_last;
    }
    if (max_t < 1.0) max_t = 1.0;

    // ---- ROW 1 HEADER: TITLE + STATS (LEFT) | [Tree] [Muller] [Spindle] + [Close] (RIGHT) ----
    double hx = L->tree_card.x + 18.0;
    double hy = L->tree_card.y + 30.0;
    double r1_right_limit = (L->btn_tree_view[0].w > 1.0) ? (L->btn_tree_view[0].x - 10.0) : (L->tree_card.x + L->tree_card.w - 90.0);

    cairo_save(cr);
    cairo_rectangle(cr, L->tree_card.x + 12.0, L->tree_card.y + 4.0,
                    fmax(80.0, r1_right_limit - (L->tree_card.x + 12.0)), 36.0);
    cairo_clip(cr);

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 17.5);
    cairo_set_source_rgba(cr, 1.00, 0.78, 0.28, 0.98);
    cairo_move_to(cr, hx, hy);
    cairo_show_text(cr, "TREE OF LIFE");

    char st_buf[160];
    snprintf(st_buf, sizeof(st_buf), "%d Living · %d Total · %d Extinct † · Wheel: Zoom · Drag: Pan · RMB: Compare Any Two",
             liv, cnt, cnt - liv);
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.2);
    cairo_set_source_rgba(cr, 0.70, 0.86, 0.96, 0.88);
    cairo_move_to(cr, hx + 126.0, hy - 1.0);
    cairo_show_text(cr, st_buf);
    cairo_restore(cr);

    // Segmented View Mode Tabs: [Tree] [Muller] [Spindle] [Food Web]
    static const char* const k_view_lbl[4] = { "Tree", "Muller", "Spindle", "Food Web" };
    static const char* const k_view_tip[4] = {
        "Top-Down Family Tree (Origins-style): t=0 at top to NOW at bottom, fork badges & fossil tips",
        "Bibites-Style Nested Population Waterfall (Muller Plot): daughter clades emerge inside parents!",
        "Top-Down Spindle Tree: separated phylogenetic branches swelling & pinching with population",
        "Live Directed Food Web: trophic layers, curved predation arrows (bites/min) & grazing links"
    };
    const double vcol[4][3] = {
        {0.34, 0.90, 1.00},
        {0.26, 0.96, 0.68},
        {1.00, 0.78, 0.30},
        {1.00, 0.44, 0.48}
    };
    int vmode = ((g_ui.tree_view_mode % 4) + 4) % 4;
    for (int v = 0; v < 4; v++) {
        if (L->btn_tree_view[v].w > 1.0) {
            draw_pill_btn(cr, L->btn_tree_view[v], k_view_lbl[v], vmode == v,
                          pt_in(L->btn_tree_view[v], g_ui.mouse_x, g_ui.mouse_y),
                          vcol[v][0], vcol[v][1], vcol[v][2], 10.6);
            set_tooltip_if_hovered(L->btn_tree_view[v], k_view_tip[v]);
        }
    }
    if (L->btn_tree_close.w > 1.0) {
        draw_pill_btn(cr, L->btn_tree_close, "Close", 0,
                      pt_in(L->btn_tree_close, g_ui.mouse_x, g_ui.mouse_y),
                      1.00, 0.42, 0.42, 11.0);
        set_tooltip_if_hovered(L->btn_tree_close, "Close Phylogenetic Tree of Life [Y / Esc]");
    }

    // ---- ROW 2 PLOT TOOLBAR (DIRECTLY ABOVE tree_plot) ----
    int fmode = ((g_ui.tree_filter_mode % 4) + 4) % 4;
    static const char* const k_filter_lbl[4] = {
        "Living + Anc.", "Major Fossils", "All Clades", "Carnivores"
    };
    const double fcol[4][3] = {
        {0.26, 0.88, 1.00}, {1.00, 0.80, 0.28}, {0.72, 0.84, 0.96}, {1.00, 0.42, 0.44}
    };
    if (L->btn_tree_filter.w > 1.0) {
        char flbl[32];
        if (L->btn_tree_filter.w >= 118.0) snprintf(flbl, sizeof(flbl), "Show: %s", k_filter_lbl[fmode]);
        else                               snprintf(flbl, sizeof(flbl), "%s", k_filter_lbl[fmode]);
        draw_pill_btn(cr, L->btn_tree_filter, flbl, 1,
                      pt_in(L->btn_tree_filter, g_ui.mouse_x, g_ui.mouse_y),
                      fcol[fmode][0], fcol[fmode][1], fcol[fmode][2], 10.2);
        set_tooltip_if_hovered(L->btn_tree_filter, "Cycle clade filter: Living+Ancestors / Major Fossils / All Clades / Carnivores");
    }

    int cmode = ((g_ui.tree_color_mode % 5) + 5) % 5;
    static const char* const k_color_lbl[5] = { "Species", "Diet", "Armor", "Venom", "Segs" };
    const double ccol[5][3] = {
        {0.34, 0.90, 1.00}, {1.00, 0.56, 0.32}, {0.76, 0.88, 1.00}, {0.84, 0.36, 1.00}, {1.00, 0.78, 0.30}
    };
    if (L->btn_tree_color.w > 1.0) {
        char clbl[32];
        snprintf(clbl, sizeof(clbl), "Color: %s", k_color_lbl[cmode]);
        draw_pill_btn(cr, L->btn_tree_color, clbl, cmode != 0,
                      pt_in(L->btn_tree_color, g_ui.mouse_x, g_ui.mouse_y),
                      ccol[cmode][0], ccol[cmode][1], ccol[cmode][2], 10.2);
        set_tooltip_if_hovered(L->btn_tree_color, "Cycle Color-By trait mapping: Species / Diet / Armor / Venom / Complexity");
    }

    if (L->btn_tree_scale.w > 1.0) {
        const char* slbl = g_ui.tree_time_scale ? "Time: Recent" : "Time: Linear";
        draw_pill_btn(cr, L->btn_tree_scale, slbl, g_ui.tree_time_scale,
                      pt_in(L->btn_tree_scale, g_ui.mouse_x, g_ui.mouse_y),
                      0.34, 0.88, 1.00, 10.2);
        set_tooltip_if_hovered(L->btn_tree_scale, "Toggle vertical time axis: Linear vs. Recent Focus (expands modern era)");
    }

    if (vmode == 1 && L->btn_tree_muller_norm.w > 1.0) {
        const char* mlbl = g_ui.tree_muller_norm ? "% Share" : "Abs Pop";
        draw_pill_btn(cr, L->btn_tree_muller_norm, mlbl, g_ui.tree_muller_norm,
                      pt_in(L->btn_tree_muller_norm, g_ui.mouse_x, g_ui.mouse_y),
                      0.26, 0.96, 0.68, 10.2);
        set_tooltip_if_hovered(L->btn_tree_muller_norm, "Toggle Muller Waterfall width: 100% Share Bar vs. Absolute Total Population");
    }

    if (L->btn_tree_export_png.w > 1.0) {
        draw_pill_btn(cr, L->btn_tree_export_png, "PNG", 0,
                      pt_in(L->btn_tree_export_png, g_ui.mouse_x, g_ui.mouse_y),
                      0.26, 0.96, 0.78, 10.2);
        set_tooltip_if_hovered(L->btn_tree_export_png,
                               "Export crisp 2x high-resolution PNG of current Tree / Muller / Spindle / Food Web");
    }

    if (L->btn_tree_zoom_out.w > 1.0) {
        draw_pill_btn(cr, L->btn_tree_zoom_out, "-", 0,
                      pt_in(L->btn_tree_zoom_out, g_ui.mouse_x, g_ui.mouse_y), 0.34, 0.86, 1.00, 12.2);
        set_tooltip_if_hovered(L->btn_tree_zoom_out, "Zoom out (or scroll down)");
    }
    if (L->btn_tree_zoom_in.w > 1.0) {
        draw_pill_btn(cr, L->btn_tree_zoom_in, "+", 0,
                      pt_in(L->btn_tree_zoom_in, g_ui.mouse_x, g_ui.mouse_y), 0.34, 0.86, 1.00, 12.2);
        set_tooltip_if_hovered(L->btn_tree_zoom_in, "Zoom in (or scroll up)");
    }
    if (L->btn_tree_reset_view.w > 1.0) {
        int is_tr = (fabs(z - 1.0) > 0.02 || fabs(g_ui.tree_pan_x) > 2.0 || fabs(g_ui.tree_pan_y) > 2.0);
        draw_pill_btn(cr, L->btn_tree_reset_view, "Fit", is_tr,
                      pt_in(L->btn_tree_reset_view, g_ui.mouse_x, g_ui.mouse_y), 0.34, 0.88, 1.00, 10.4);
        set_tooltip_if_hovered(L->btn_tree_reset_view, "Reset pan & zoom to Fit view");
    }

    // ---- LEFT PLOT CANVAS ----
    rounded_rect(cr, L->tree_plot.x, L->tree_plot.y, L->tree_plot.w, L->tree_plot.h, 12.0);
    cairo_set_source_rgba(cr, 0.011, 0.030, 0.064, 0.82);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.30, 0.78, 1.0, 0.26);
    cairo_stroke(cr);

    // Filter visible clades (preserving connected ancestor paths)
    int vis[TREE_MAX_CLADES];
    memset(vis, 0, sizeof(vis));
    memset(g_ui.tree_node_vis, 0, sizeof(g_ui.tree_node_vis));
    int empty_carnivores = 0;

    if (cnt > 0) {
        if (fmode == 2) {
            // All Clades
            for (int32_t i = 0; i < cnt; i++) vis[i] = 1;
        } else if (fmode == 1) {
            // Major Fossils + Living (peak_pop >= 25 or living, plus ancestors; fallback to top 24 peak)
            int any = 0;
            for (int32_t i = 0; i < cnt; i++) {
                const PelagicClade* c = pelagic_tree_get_clade(i);
                if (c && (c->live_pop > 0 || c->peak_pop >= 25)) {
                    mark_with_ancestors((int)i, cnt, vis);
                    any = 1;
                }
            }
            if (!any) {
                for (int32_t i = 0; i < cnt; i++) vis[i] = 1;
            }
        } else if (fmode == 3) {
            // Carnivores (diet >= 0.55 or Predatory Hunter tag, plus ancestors)
            int found_carn = 0;
            for (int32_t i = 0; i < cnt; i++) {
                const PelagicClade* c = pelagic_tree_get_clade(i);
                if (c && (c->cur_diet >= 0.55f || c->anc_diet >= 0.55f || c->spec_tag == 4)) {
                    mark_with_ancestors((int)i, cnt, vis);
                    found_carn = 1;
                }
            }
            if (!found_carn) empty_carnivores = 1;
        } else {
            // Mode 0: Living + Ancestors
            int any = 0;
            for (int32_t i = 0; i < cnt; i++) {
                const PelagicClade* c = pelagic_tree_get_clade(i);
                if (c && c->live_pop > 0) {
                    mark_with_ancestors((int)i, cnt, vis);
                    any = 1;
                }
            }
            if (!any) {
                for (int32_t i = 0; i < cnt; i++) vis[i] = 1;
            }
        }
    }

    // Ensure valid selection
    const PelagicClade* sel_cl = pelagic_tree_find_by_id(g_ui.tree_sel_clade_id);
    if (!sel_cl && cnt > 0) {
        int32_t best_id = pelagic_tree_get_clade(0)->id;
        int32_t best_score = -1;
        for (int32_t i = 0; i < cnt; i++) {
            const PelagicClade* c = pelagic_tree_get_clade(i);
            if (!c) continue;
            int32_t sc = (c->live_pop > 0 ? 10000 : 0) + c->depth * 400 + c->live_pop;
            if (sc > best_score) { best_score = sc; best_id = c->id; }
        }
        g_ui.tree_sel_clade_id = best_id;
        sel_cl = pelagic_tree_find_by_id(best_id);
    }

    // Build selected ancestor-lineage highlight mask
    int in_sel_lineage[TREE_MAX_CLADES];
    memset(in_sel_lineage, 0, sizeof(in_sel_lineage));
    if (sel_cl) {
        int32_t cur_id = sel_cl->id;
        for (int guard = 0; guard < 64 && cur_id > 0; guard++) {
            int idx = find_clade_idx(cur_id, cnt);
            if (idx < 0 || in_sel_lineage[idx]) break;
            in_sel_lineage[idx] = 1;
            const PelagicClade* ck = pelagic_tree_get_clade(idx);
            cur_id = ck ? ck->parent_id : 0;
        }
    }

    double left_pad  = (vmode == 1) ? 62.0 : 78.0;
    double right_pad = (vmode == 1) ? 22.0 : 68.0;
    double base_x0 = L->tree_plot.x + left_pad;
    double base_x1 = L->tree_plot.x + L->tree_plot.w - right_pad;
    double base_y0 = L->tree_plot.y + 24.0;
    double base_y1 = L->tree_plot.y + L->tree_plot.h - (vmode == 1 ? 28.0 : 58.0);
    double plot_cx = L->tree_plot.x + L->tree_plot.w * 0.5;
    double plot_cy = L->tree_plot.y + L->tree_plot.h * 0.5;
    double pulse   = 0.5 + 0.5 * sin((double)g_ui.anim_time_s * 5.2);

    // Strictly clip plot rendering to L->tree_plot
    cairo_save(cr);
    rounded_rect(cr, L->tree_plot.x + 1.0, L->tree_plot.y + 1.0,
                 L->tree_plot.w - 2.0, L->tree_plot.h - 2.0, 11.0);
    cairo_clip(cr);

    if (vmode == 3) {
        if (cnt > 0) {
            draw_food_web_view(cr, L, cnt, plot_cx, plot_cy, z, pulse);
        }
    } else {
        draw_topdown_time_axis_and_eras(cr, L, max_t, base_y0, base_y1, plot_cy, z);

        if (empty_carnivores) {
            cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 13.5);
            cairo_set_source_rgba(cr, 1.00, 0.62, 0.54, 0.88);
            const char* emsg = "No carnivore lineages (diet >= 55%) have evolved yet.";
            cairo_text_extents_t ext;
            cairo_text_extents(cr, emsg, &ext);
            cairo_move_to(cr, plot_cx - ext.width * 0.5, plot_cy);
            cairo_show_text(cr, emsg);
        } else if (cnt > 0) {
            if (vmode == 1) {
                draw_muller_waterfall(cr, L, cnt, vis, max_t,
                                      base_x0, base_x1, base_y0, base_y1,
                                      plot_cx, plot_cy, z, pulse);
            } else {
                draw_topdown_tree_or_spindle(cr, L, cnt, vis, in_sel_lineage, max_t,
                                             base_x0, base_x1, base_y0, base_y1,
                                             plot_cx, plot_cy, z, pulse, (vmode == 2));
            }
        }
    }

    draw_color_legend_strip(cr, L);

    // Subtle zoom indicator pill in top-right of plot
    {
        char zbuf[24];
        snprintf(zbuf, sizeof(zbuf), "%.1fx", z);
        double zw = 38.0;
        double zx = L->tree_plot.x + L->tree_plot.w - zw - 8.0;
        double zy = L->tree_plot.y + 8.0;
        rounded_rect(cr, zx, zy, zw, 17.0, 5.0);
        cairo_set_source_rgba(cr, 0.015, 0.045, 0.095, 0.78);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.8);
        cairo_set_source_rgba(cr, 0.34, 0.84, 1.0, 0.28);
        cairo_stroke(cr);
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 8.8);
        cairo_set_source_rgba(cr, 0.74, 0.92, 1.0, 0.88);
        cairo_move_to(cr, zx + 7.0, zy + 11.8);
        cairo_show_text(cr, zbuf);
    }

    cairo_restore(cr); // End L->tree_plot clip

    // =====================================================================
    // RIGHT PANEL: INSPECTOR 3.0 (VISUAL LIMB-DIFF, MORPH SCRUBBER,
    //              20x12 SPECIES RANGE MAP, RESURRECT & SAVE TO ZOO)
    // =====================================================================
    rounded_rect(cr, L->tree_side.x, L->tree_side.y, L->tree_side.w, L->tree_side.h, 12.0);
    cairo_set_source_rgba(cr, 0.016, 0.040, 0.082, 0.88);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.34, 0.84, 1.0, 0.28);
    cairo_stroke(cr);

    s_chain_count = 0;

    if (!sel_cl) {
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 13.0);
        cairo_set_source_rgba(cr, 0.68, 0.84, 0.95, 0.85);
        cairo_move_to(cr, L->tree_side.x + 20.0, L->tree_side.y + 44.0);
        cairo_show_text(cr, "Waiting for lineages to evolve...");
        return;
    }

    double sx = L->tree_side.x + 12.0;
    double sy = L->tree_side.y + 22.0;
    double sw = L->tree_side.w - 24.0;

    // 1. Header: Italic Latin Binomial + #C<id> + Ecological / Extinction Status Badge
    char sel_fb[40];
    const char* sel_name = clade_display_name(sel_cl, sel_fb, sizeof(sel_fb));
    const char* status_badge;
    int is_extinct_sel = (sel_cl->live_pop <= 0);
    if (is_extinct_sel) {
        status_badge = extinct_cause_badge(sel_cl->extinct_cause);
    } else if (sel_cl->parent_id == 0 && sel_cl->depth == 0) {
        status_badge = "Primordial Founder";
    } else if (sel_cl->mut_badge[0] != '\0') {
        status_badge = sel_cl->mut_badge;
    } else {
        status_badge = spec_tag_name(sel_cl->spec_tag);
    }

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 9.4);
    cairo_text_extents_t bext;
    cairo_text_extents(cr, status_badge, &bext);
    double badge_w = fmin(sw * 0.42, bext.width + 14.0);
    double badge_x = sx + sw - badge_w;

    rounded_rect(cr, badge_x, sy - 13.5, badge_w, 18.0, 5.5);
    if (is_extinct_sel) {
        cairo_set_source_rgba(cr, 1.00, 0.48, 0.34, 0.18);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.9);
        cairo_set_source_rgba(cr, 1.00, 0.56, 0.38, 0.68);
        cairo_stroke(cr);
        cairo_set_source_rgba(cr, 1.00, 0.72, 0.54, 0.98);
    } else {
        cairo_set_source_rgba(cr, 1.00, 0.78, 0.28, 0.18);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.9);
        cairo_set_source_rgba(cr, 1.00, 0.80, 0.32, 0.65);
        cairo_stroke(cr);
        cairo_set_source_rgba(cr, 1.00, 0.88, 0.48, 0.98);
    }
    cairo_move_to(cr, badge_x + (badge_w - bext.width) * 0.5 - bext.x_bearing, sy - 1.0);
    cairo_show_text(cr, status_badge);

    cairo_save(cr);
    cairo_rectangle(cr, sx - 2.0, sy - 17.0, fmax(40.0, badge_x - sx - 6.0), 23.0);
    cairo_clip(cr);
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 14.8);
    cairo_set_source_rgba(cr, 0.38, 0.94, 1.0, 0.98);
    cairo_move_to(cr, sx, sy);
    cairo_show_text(cr, sel_name);

    cairo_text_extents_t next_e;
    cairo_text_extents(cr, sel_name, &next_e);
    char id_tag[20];
    snprintf(id_tag, sizeof(id_tag), "#C%d", sel_cl->id);
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 9.8);
    cairo_set_source_rgba(cr, 0.72, 0.90, 1.0, 0.86);
    cairo_move_to(cr, sx + next_e.x_advance + 5.0, sy - 0.5);
    cairo_show_text(cr, id_tag);
    cairo_restore(cr);

    // 2. Stats line
    sy += 16.0;
    char t_b[20], t_e[20], chdr[128];
    format_tree_time((double)sel_cl->born_min, max_t, t_b, sizeof(t_b));
    if (!is_extinct_sel) {
        format_tree_time(max_t, max_t, t_e, sizeof(t_e));
        snprintf(chdr, sizeof(chdr), "Live %d (Peak %d) · G%d->G%d · Era %s->%s",
                 sel_cl->live_pop, sel_cl->peak_pop, sel_cl->anc_gen, sel_cl->max_gen, t_b, t_e);
    } else {
        format_tree_time((double)sel_cl->extinct_min, max_t, t_e, sizeof(t_e));
        snprintf(chdr, sizeof(chdr), "Extinct † at %s · Peak %d · Era %s->%s",
                 t_e, sel_cl->peak_pop, t_b, t_e);
    }
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 9.3);
    cairo_set_source_rgba(cr, 0.72, 0.86, 0.96, 0.90);
    cairo_move_to(cr, sx, sy);
    cairo_show_text(cr, chdr);

    // 3. Ancestor Chain Strip (y = tree_side.y + 52 .. 92) + Play Evolution Morph Scrubber (y = 98 .. 120)
    int32_t chain_ids[TREE_MAX_CHAIN];
    int32_t chain_len = pelagic_tree_ancestor_chain(sel_cl->id, chain_ids, TREE_MAX_CHAIN);
    if (chain_len <= 0) {
        chain_ids[0] = sel_cl->id;
        chain_len = 1;
    }
    s_chain_count = chain_len;

    int is_morph_active = (g_ui.tree_cmp_clade_id <= 0) &&
                          (chain_len > 1) &&
                          (g_ui.tree_morph_playing || g_ui.tree_morph_t < 0.98f);
    int morph_idx = 0;
    if (chain_len > 1) {
        double mt = clamp01_d((double)g_ui.tree_morph_t);
        morph_idx = (int)floor(mt * (double)(chain_len - 1) + 0.0001);
        if (morph_idx < 0) morph_idx = 0;
        if (morph_idx >= chain_len) morph_idx = chain_len - 1;
    }

    // Choose Reference specimen for comparison & limb-diff
    const PelagicClade* ref_cl = NULL;
    const PelagicClade* cmp_cl = (g_ui.tree_cmp_clade_id > 0 && g_ui.tree_cmp_clade_id != sel_cl->id)
                                 ? pelagic_tree_find_by_id(g_ui.tree_cmp_clade_id)
                                 : NULL;
    const char* ref_title = "FOUNDER (t=0)";
    int use_ref_cur = 0; // Use cur_body when comparing any two clades or morphing adult steps!

    if (cmp_cl) {
        ref_cl = cmp_cl;
        ref_title = "COMPARE";
        use_ref_cur = 1;
    } else if (is_morph_active) {
        ref_cl = pelagic_tree_find_by_id(chain_ids[morph_idx]);
        ref_title = "EVOL STEP";
        use_ref_cur = (morph_idx == chain_len - 1) ? 1 : 0;
    } else if (g_ui.tree_cmp_root) {
        ref_cl = pelagic_tree_find_by_id(chain_ids[0]);
        ref_title = "ROOT FOUNDER";
    } else if (sel_cl->parent_id > 0) {
        ref_cl = pelagic_tree_find_by_id(sel_cl->parent_id);
        ref_title = "PARENT";
    }
    if (!ref_cl) {
        ref_cl = sel_cl;
        ref_title = "FOUNDER (t=0)";
        use_ref_cur = 0;
    }

    const uint32_t* ref_body = use_ref_cur ? ref_cl->cur_body    : ref_cl->anc_body;
    float           ref_diet = use_ref_cur ? ref_cl->cur_diet    : ref_cl->anc_diet;
    const float*    ref_rgb  = use_ref_cur ? ref_cl->cur_rgb     : ref_cl->anc_rgb;
    const int32_t*  ref_tis  = use_ref_cur ? ref_cl->cur_tissues : ref_cl->anc_tissues;
    int32_t         ref_segs = use_ref_cur ? ref_cl->cur_segs    : ref_cl->anc_segs;
    float           ref_arm  = use_ref_cur ? ref_cl->cur_arm     : ref_cl->anc_arm;
    float           ref_tox  = use_ref_cur ? ref_cl->cur_tox     : ref_cl->anc_tox;

    // Draw Ancestor Chain Strip box
    double chain_y = L->tree_side.y + 49.0;
    double chain_h = 44.0;
    rounded_rect(cr, sx, chain_y, sw, chain_h, 7.0);
    cairo_set_source_rgba(cr, 0.010, 0.025, 0.055, 0.78);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.9);
    cairo_set_source_rgba(cr, 0.30, 0.80, 1.0, 0.22);
    cairo_stroke(cr);

    double cgap = (chain_len >= 7) ? 5.0 : 8.0;
    double cpad = 6.0;
    double node_w = (sw - cpad * 2.0 - cgap * (double)(chain_len - 1)) / (double)chain_len;
    if (node_w > 60.0) node_w = 60.0;
    double total_cw = node_w * (double)chain_len + cgap * (double)(chain_len - 1);
    double cx_start = sx + (sw - total_cw) * 0.5;

    for (int32_t k = 0; k < chain_len; k++) {
        Rect nr = { cx_start + (double)k * (node_w + cgap), chain_y + 4.0, node_w, chain_h - 8.0 };
        s_chain_rects[k] = nr;
        s_chain_ids[k]   = chain_ids[k];

        const PelagicClade* nc = pelagic_tree_find_by_id(chain_ids[k]);
        int is_cur  = (chain_ids[k] == sel_cl->id);
        int is_mpos = (is_morph_active && k == morph_idx);
        int is_ref  = (!is_cur && ref_cl && chain_ids[k] == ref_cl->id);
        int is_nhov = pt_in(nr, g_ui.mouse_x, g_ui.mouse_y);

        rounded_rect(cr, nr.x, nr.y, nr.w, nr.h, 5.0);
        if (is_mpos)      cairo_set_source_rgba(cr, 1.00, 0.80, 0.28, 0.22);
        else if (is_cur)  cairo_set_source_rgba(cr, 0.20, 0.92, 0.72, 0.18);
        else if (is_ref)  cairo_set_source_rgba(cr, 0.30, 0.82, 1.00, 0.14);
        else if (is_nhov) cairo_set_source_rgba(cr, 1.00, 1.00, 1.00, 0.10);
        else              cairo_set_source_rgba(cr, 1.00, 1.00, 1.00, 0.035);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, (is_cur || is_mpos) ? 1.2 : 0.8);
        if (is_mpos)      cairo_set_source_rgba(cr, 1.00, 0.84, 0.30, 0.92);
        else if (is_cur)  cairo_set_source_rgba(cr, 0.30, 0.98, 0.78, 0.85);
        else if (is_ref)  cairo_set_source_rgba(cr, 0.40, 0.88, 1.00, 0.65);
        else if (is_nhov) cairo_set_source_rgba(cr, 0.80, 0.94, 1.00, 0.62);
        else              cairo_set_source_rgba(cr, 0.54, 0.74, 0.88, 0.26);
        cairo_stroke(cr);

        if (nc) {
            double mini_sc = fmin(node_w - 8.0, 20.0);
            draw_modular_body_cairo(cr, nr.x + nr.w * 0.5, nr.y + 12.5, mini_sc,
                                    is_cur ? nc->cur_body : nc->anc_body,
                                    is_cur ? nc->cur_diet : nc->anc_diet,
                                    is_cur ? nc->cur_rgb  : nc->anc_rgb,
                                    is_cur ? 0.98 : 0.88);
            char nlbl[16];
            snprintf(nlbl, sizeof(nlbl), "C%d", nc->id);
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL,
                                   (is_cur || is_mpos) ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 8.0);
            cairo_text_extents_t le;
            cairo_text_extents(cr, nlbl, &le);
            cairo_set_source_rgba(cr, is_mpos ? 1.0 : (is_cur ? 0.36 : 0.74),
                                      is_mpos ? 0.88 : (is_cur ? 1.00 : 0.88),
                                      is_mpos ? 0.42 : (is_cur ? 0.80 : 0.98), 0.94);
            cairo_move_to(cr, nr.x + (nr.w - le.width) * 0.5 - le.x_bearing, nr.y + nr.h - 2.5);
            cairo_show_text(cr, nlbl);

            char nfb[40], ntip[140];
            const char* nname = clade_display_name(nc, nfb, sizeof(nfb));
            snprintf(ntip, sizeof(ntip), "Ancestor Chain: %s (#C%d) · %d segs · Click to jump",
                     nname, nc->id, is_cur ? nc->cur_segs : nc->anc_segs);
            set_tooltip_if_hovered(nr, ntip);
        }

        if (k + 1 < chain_len) {
            double ax = nr.x + nr.w + cgap * 0.5;
            double ay = nr.y + nr.h * 0.5;
            cairo_set_source_rgba(cr, 1.0, 0.82, 0.34, 0.72);
            cairo_move_to(cr, ax - 2.0, ay - 2.8);
            cairo_line_to(cr, ax + 2.0, ay);
            cairo_line_to(cr, ax - 2.0, ay + 2.8);
            cairo_close_path(cr);
            cairo_fill(cr);
        }
    }

    // Play Evolution Morph Scrubber bar
    if (L->btn_tree_morph_play.w > 1.0) {
        const char* plbl = g_ui.tree_morph_playing ? "|| Stop" : "> Evol";
        draw_pill_btn(cr, L->btn_tree_morph_play, plbl, g_ui.tree_morph_playing,
                      pt_in(L->btn_tree_morph_play, g_ui.mouse_x, g_ui.mouse_y),
                      1.00, 0.80, 0.28, 9.8);
        set_tooltip_if_hovered(L->btn_tree_morph_play,
                               "Play/Pause Ancestor-Chain evolution morph from Root Founder to Selected");
    }
    if (L->tree_morph_track.w > 1.0) {
        Rect tr = L->tree_morph_track;
        double tx0 = tr.x + 8.0;
        double tw  = fmax(12.0, tr.w - 16.0);
        double ty  = tr.y + tr.h * 0.5;
        double mt  = clamp01_d((double)g_ui.tree_morph_t);

        rounded_rect(cr, tr.x, tr.y, tr.w, tr.h, 6.0);
        cairo_set_source_rgba(cr, 0.010, 0.025, 0.055, 0.72);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.8);
        cairo_set_source_rgba(cr, 0.34, 0.80, 1.0, 0.22);
        cairo_stroke(cr);

        rounded_rect(cr, tx0, ty - 2.0, tw, 4.0, 2.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12);
        cairo_fill(cr);

        rounded_rect(cr, tx0, ty - 2.0, fmax(4.0, tw * mt), 4.0, 2.0);
        cairo_set_source_rgba(cr, 1.00, 0.80, 0.28, 0.88);
        cairo_fill(cr);

        // Step tick dots along ancestor chain
        if (chain_len > 1) {
            for (int32_t k = 0; k < chain_len; k++) {
                double tick_x = tx0 + tw * ((double)k / (double)(chain_len - 1));
                cairo_arc(cr, tick_x, ty, 2.2, 0.0, 2.0 * M_PI);
                cairo_set_source_rgba(cr, 0.78, 0.92, 1.0, 0.55);
                cairo_fill(cr);
            }
        }

        double kx = tx0 + tw * mt;
        cairo_arc(cr, kx, ty, (g_ui.dragging_id == 20) ? 6.0 : 4.8, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, 1.00, 0.96, 0.82, 0.98);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 1.2);
        cairo_set_source_rgba(cr, 1.00, 0.78, 0.26, 0.96);
        cairo_stroke(cr);

        set_tooltip_if_hovered(tr, "Scrub along the Ancestor Chain from Founder (left) to Selected (right)");
    }

    // 4. Side-by-Side Comparison Stage (with Visual Limb-Diff!)
    double stage_y = L->tree_morph_track.y + L->tree_morph_track.h + 7.0;
    double rmap_top = (L->tree_range_map.h > 1.0) ? (L->tree_range_map.y - 6.0) : (L->btn_tree_cmp.y - 8.0);
    double below_stage_needed = 148.0; // 6-tissue chips (66px) + 4 trait diffs (68px) + spacing
    double box_h = fmin(152.0, fmax(96.0, rmap_top - stage_y - below_stage_needed));
    double box_w = (sw - 10.0) * 0.5;
    Rect b_ref = { sx, stage_y, box_w, box_h };
    Rect b_sel = { sx + box_w + 10.0, stage_y, box_w, box_h };

    // Left: Reference box
    rounded_rect(cr, b_ref.x, b_ref.y, b_ref.w, b_ref.h, 9.0);
    cairo_set_source_rgba(cr, 0.010, 0.025, 0.055, 0.88);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.0);
    if (cmp_cl) cairo_set_source_rgba(cr, 0.34, 0.94, 1.00, 0.72);
    else        cairo_set_source_rgba(cr, 0.54, 0.76, 0.92, 0.38);
    cairo_stroke(cr);

    // Right: Selected Diff box
    rounded_rect(cr, b_sel.x, b_sel.y, b_sel.w, b_sel.h, 9.0);
    cairo_set_source_rgba(cr, 0.010, 0.025, 0.055, 0.88);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.2);
    cairo_set_source_rgba(cr, 0.28, 0.94, 0.78, 0.68);
    cairo_stroke(cr);

    // Subtle blueprint crosshairs
    cairo_set_line_width(cr, 0.6);
    cairo_set_source_rgba(cr, 0.36, 0.84, 1.0, 0.07);
    for (int b = 0; b < 2; b++) {
        Rect br = (b == 0) ? b_ref : b_sel;
        double bcx = br.x + br.w * 0.5;
        double bcy = br.y + br.h * 0.52;
        cairo_move_to(cr, br.x + 8.0, bcy);
        cairo_line_to(cr, br.x + br.w - 8.0, bcy);
        cairo_move_to(cr, bcx, br.y + 18.0);
        cairo_line_to(cr, bcx, br.y + br.h - 18.0);
        cairo_stroke(cr);
    }

    char albl[48];
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 9.2);
    cairo_set_source_rgba(cr, cmp_cl ? 0.38 : 0.74, cmp_cl ? 0.94 : 0.86, cmp_cl ? 1.00 : 0.96, 0.94);
    snprintf(albl, sizeof(albl), "%s (#C%d)", ref_title, ref_cl->id);
    cairo_move_to(cr, b_ref.x + 7.0, b_ref.y + 13.5);
    cairo_show_text(cr, albl);

    cairo_set_source_rgba(cr, 0.30, 0.96, 0.76, 0.98);
    snprintf(albl, sizeof(albl), "DIFF (#C%d)", sel_cl->id);
    cairo_move_to(cr, b_sel.x + 7.0, b_sel.y + 13.5);
    cairo_show_text(cr, albl);

    float swim_phase = g_ui.anim_time_s * 4.5f;
    double body_scale = fmin(box_w - 24.0, fmax(46.0, box_h - 42.0));
    draw_modular_body_animated(cr, b_ref.x + box_w * 0.5, b_ref.y + box_h * 0.52, body_scale,
                               ref_body, ref_diet, ref_rgb, 0.96, swim_phase);
    draw_modular_body_diff(cr, b_sel.x + box_w * 0.5, b_sel.y + box_h * 0.52, body_scale,
                           ref_body, sel_cl->cur_body, sel_cl->cur_diet, sel_cl->cur_rgb,
                           1.00, swim_phase + 0.85f);

    // Arrow between Reference -> Selected
    double arx = b_ref.x + box_w + 5.0;
    double ary = b_ref.y + box_h * 0.52;
    cairo_set_source_rgba(cr, 1.0, 0.84, 0.32, 0.94);
    cairo_move_to(cr, arx - 3.5, ary - 5.5);
    cairo_line_to(cr, arx + 3.5, ary);
    cairo_line_to(cr, arx - 3.5, ary + 5.5);
    cairo_close_path(cr);
    cairo_fill(cr);

    // Bottom footers inside comparison boxes (Left: segs/diet, Right: Limb-Diff color legend!)
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 8.6);
    cairo_set_source_rgba(cr, 0.66, 0.80, 0.92, 0.88);
    snprintf(albl, sizeof(albl), "%d segs · %.0f%% meat", ref_segs, (double)(ref_diet * 100.0f));
    cairo_move_to(cr, b_ref.x + 7.0, b_ref.y + box_h - 6.0);
    cairo_show_text(cr, albl);

    // Tiny crisp Limb-Diff Legend inside right box bottom: New (green), Swap (gold), Lost (red)
    {
        double lx = b_sel.x + 7.0;
        double ly = b_sel.y + box_h - 6.0;
        const double lcol[3][3] = { {0.24, 1.00, 0.64}, {1.00, 0.84, 0.28}, {1.00, 0.42, 0.48} };
        const char*  ltxt[3]    = { "New", "Swap", "Lost" };
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 8.2);
        for (int li = 0; li < 3; li++) {
            cairo_arc(cr, lx + 3.0, ly - 2.8, 2.5, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, lcol[li][0], lcol[li][1], lcol[li][2], 0.95);
            cairo_fill(cr);
            cairo_move_to(cr, lx + 8.0, ly);
            cairo_show_text(cr, ltxt[li]);
            lx += (box_w - 14.0) / 3.0;
        }
    }

    // 5. Compact 7-Tissue Delta Pills (Row 0: 4 chips, Row 1: 3 chips including Tissue 6 Brood!)
    double ty_sec = stage_y + box_h + 13.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 9.6);
    cairo_set_source_rgba(cr, 1.00, 0.80, 0.32, 0.96);
    cairo_move_to(cr, sx, ty_sec);
    cairo_show_text(cr, cmp_cl ? "COMPARISON DIFF (RMB TARGET -> SELECTED)" : "MUTATION DIFF (REF -> SELECTED)");

    ty_sec += 6.0;
    static const char* const t_full[TREE_TISSUE_COUNT] = {
        "Muscle", "Digest", "Armor", "Sensor", "Storage", "Venom", "Brood"
    };
    static const double t_col[TREE_TISSUE_COUNT][3] = {
        {0.34, 0.88, 0.98}, {0.36, 0.92, 0.56}, {0.78, 0.86, 0.96},
        {0.44, 0.94, 1.00}, {0.98, 0.78, 0.28}, {0.82, 0.36, 1.00},
        {0.98, 0.56, 0.74}
    };
    double cw4 = (sw - 12.0) / 4.0;
    double cw3 = (sw - 8.0) / 3.0;
    double chip_h = 24.0;
    for (int t = 0; t < TREE_TISSUE_COUNT; t++) {
        int row = (t < 4) ? 0 : 1;
        int col = (t < 4) ? t : (t - 4);
        double cw = (row == 0) ? cw4 : cw3;
        double cx = sx + (double)col * (cw + 4.0);
        double cy = ty_sec + (double)row * (chip_h + 4.0);
        int d = sel_cl->cur_tissues[t] - ref_tis[t];

        rounded_rect(cr, cx, cy, cw, chip_h, 5.5);
        if (d > 0)      cairo_set_source_rgba(cr, 0.20, 0.92, 0.56, 0.16);
        else if (d < 0) cairo_set_source_rgba(cr, 1.00, 0.34, 0.40, 0.15);
        else            cairo_set_source_rgba(cr, 1.00, 1.00, 1.00, 0.04);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.85);
        cairo_set_source_rgba(cr, t_col[t][0], t_col[t][1], t_col[t][2], d != 0 ? 0.74 : 0.20);
        cairo_stroke(cr);

        cairo_arc(cr, cx + 7.5, cy + chip_h * 0.5, 2.8, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, t_col[t][0], t_col[t][1], t_col[t][2], 0.96);
        cairo_fill(cr);

        cairo_save(cr);
        cairo_rectangle(cr, cx + 12.0, cy + 1.0, fmax(12.0, cw - 14.0), chip_h - 2.0);
        cairo_clip(cr);

        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 8.6);
        cairo_set_source_rgba(cr, 0.88, 0.95, 1.0, 0.92);
        cairo_move_to(cr, cx + 13.5, cy + 10.0);
        cairo_show_text(cr, t_full[t]);

        char dbuf[28];
        if (cw < 94.0) {
            if (d > 0)      snprintf(dbuf, sizeof(dbuf), "%d->%d(+%d)", ref_tis[t], sel_cl->cur_tissues[t], d);
            else if (d < 0) snprintf(dbuf, sizeof(dbuf), "%d->%d(%d)",  ref_tis[t], sel_cl->cur_tissues[t], d);
            else            snprintf(dbuf, sizeof(dbuf), "%d (=)",      sel_cl->cur_tissues[t]);
        } else {
            if (d > 0)      snprintf(dbuf, sizeof(dbuf), "%d->%d (+%d)", ref_tis[t], sel_cl->cur_tissues[t], d);
            else if (d < 0) snprintf(dbuf, sizeof(dbuf), "%d->%d (%d)",  ref_tis[t], sel_cl->cur_tissues[t], d);
            else            snprintf(dbuf, sizeof(dbuf), "%d (same)",     sel_cl->cur_tissues[t]);
        }
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 8.2);
        if (d > 0)      cairo_set_source_rgba(cr, 0.32, 0.98, 0.64, 0.98);
        else if (d < 0) cairo_set_source_rgba(cr, 1.00, 0.44, 0.48, 0.98);
        else            cairo_set_source_rgba(cr, 0.62, 0.76, 0.86, 0.76);
        cairo_move_to(cr, cx + 13.5, cy + 20.5);
        cairo_show_text(cr, dbuf);
        cairo_restore(cr);
    }

    // 6. Key Trait Diffs (4 crisp rows: Segments, Meat Diet, Armor, Venom)
    double tr_y = ty_sec + (chip_h + 4.0) * 2.0 + 5.0;
    const char* rnames[4] = { "Segments", "Meat Diet", "Armor", "Venom" };
    float avals[4] = { (float)ref_segs, ref_diet * 100.0f, ref_arm * 100.0f, ref_tox * 100.0f };
    float dvals[4] = { (float)sel_cl->cur_segs, sel_cl->cur_diet * 100.0f, sel_cl->cur_arm * 100.0f, sel_cl->cur_tox * 100.0f };
    const char* units[4] = { "", "%", "%", "%" };

    double avail_rows = rmap_top - tr_y;
    double row_h = fmin(17.5, fmax(13.0, avail_rows / 4.0));
    for (int r = 0; r < 4; r++) {
        double ry = tr_y + (double)r * row_h;
        if (ry + 11.0 > rmap_top) break;
        float diff = dvals[r] - avals[r];

        if ((r & 1) == 0) {
            rounded_rect(cr, sx - 2.0, ry - 0.5, sw + 4.0, row_h - 1.0, 3.5);
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.025);
            cairo_fill(cr);
        }

        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 10.0);
        cairo_set_source_rgba(cr, 0.78, 0.89, 0.98, 0.92);
        cairo_move_to(cr, sx + 2.0, ry + row_h * 0.70);
        cairo_show_text(cr, rnames[r]);

        char vline[56];
        snprintf(vline, sizeof(vline), "%.0f%s -> %.0f%s (%+.0f%s)",
                 (double)avals[r], units[r], (double)dvals[r], units[r], (double)diff, units[r]);
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.4);
        if (diff > 0.04f)       cairo_set_source_rgba(cr, 0.32, 0.96, 0.64, 0.98);
        else if (diff < -0.04f) cairo_set_source_rgba(cr, 1.00, 0.44, 0.48, 0.98);
        else                    cairo_set_source_rgba(cr, 0.66, 0.80, 0.90, 0.82);

        cairo_text_extents_t ve;
        cairo_text_extents(cr, vline, &ve);
        cairo_move_to(cr, sx + sw - ve.width - 2.0 - ve.x_bearing, ry + row_h * 0.70);
        cairo_show_text(cr, vline);
    }

    // 7. Mini 20x12 Species-Range Biogeography Heatmap
    draw_species_range_heatmap(cr, L->tree_range_map, sel_cl, pulse);

    // 8. Bottom 2-Row Action Bar
    // Row 1: Ref Toggle/Clear | Locate Ocean | Highlight
    if (L->btn_tree_cmp.w > 1.0) {
        const char* clbl;
        int c_act = (cmp_cl != NULL) || g_ui.tree_cmp_root;
        if (cmp_cl)             clbl = "Clear Cmp";
        else if (g_ui.tree_cmp_root) clbl = "Ref: Root";
        else                    clbl = "Ref: Parent";
        draw_pill_btn(cr, L->btn_tree_cmp, clbl, c_act,
                      pt_in(L->btn_tree_cmp, g_ui.mouse_x, g_ui.mouse_y),
                      cmp_cl ? 1.00 : 0.32, cmp_cl ? 0.62 : 0.86, cmp_cl ? 0.34 : 1.00, 10.0);
        set_tooltip_if_hovered(L->btn_tree_cmp, cmp_cl
            ? "Clear custom RMB comparison target and return to Parent/Root diff"
            : "Toggle comparison reference: Immediate Parent vs. Root Founder (or RMB any species!)");
    }

    if (L->btn_tree_locate.w > 1.0) {
        const char* llbl = (sel_cl->live_pop > 0) ? "Locate Ocean" : "Extinct †";
        draw_pill_btn(cr, L->btn_tree_locate, llbl, sel_cl->live_pop > 0,
                      pt_in(L->btn_tree_locate, g_ui.mouse_x, g_ui.mouse_y),
                      0.24, 0.94, 0.62, 10.0);
        set_tooltip_if_hovered(L->btn_tree_locate, sel_cl->live_pop > 0
            ? "Jump camera directly to a living representative in the ocean"
            : "This clade is extinct — click Resurrect below to revive it in the Designer!");
    }

    if (L->btn_tree_hilite.w > 1.0) {
        int is_hl = (g_ui.highlight_clade_id > 0 && g_ui.highlight_clade_id == sel_cl->id);
        if (is_hl) {
            rounded_rect(cr, L->btn_tree_hilite.x - 2.0, L->btn_tree_hilite.y - 2.0,
                         L->btn_tree_hilite.w + 4.0, L->btn_tree_hilite.h + 4.0, 9.0);
            cairo_set_source_rgba(cr, 0.14, 0.98, 0.62, 0.16 + 0.18 * pulse);
            cairo_fill(cr);
        }
        draw_pill_btn(cr, L->btn_tree_hilite, is_hl ? "Highlight*" : "Highlight", is_hl,
                      pt_in(L->btn_tree_hilite, g_ui.mouse_x, g_ui.mouse_y),
                      0.14, 0.98, 0.62, 10.0);
        set_tooltip_if_hovered(L->btn_tree_hilite,
                               "Highlight this species' territory live on the ocean with a pulsing emerald beacon");
    }

    // Row 2: Resurrect / Edit [B] | Save to Zoo
    if (L->btn_tree_resurrect.w > 1.0) {
        const char* rlbl = is_extinct_sel ? "Resurrect Fossil [B]" : "Edit in Designer [B]";
        draw_pill_btn(cr, L->btn_tree_resurrect, rlbl, 1,
                      pt_in(L->btn_tree_resurrect, g_ui.mouse_x, g_ui.mouse_y),
                      is_extinct_sel ? 1.00 : 0.84,
                      is_extinct_sel ? 0.72 : 0.48,
                      is_extinct_sel ? 0.26 : 1.00, 10.4);
        set_tooltip_if_hovered(L->btn_tree_resurrect, is_extinct_sel
            ? "Load this extinct fossil's anatomy into the Modular Creature Designer [B] to resurrect it!"
            : "Load this living species' anatomy into the Modular Creature Designer [B] to edit or clone it");
    }

    if (L->btn_tree_zoo.w > 1.0) {
        draw_pill_btn(cr, L->btn_tree_zoo, "Save to Zoo", 0,
                      pt_in(L->btn_tree_zoo, g_ui.mouse_x, g_ui.mouse_y),
                      0.34, 0.90, 1.00, 10.4);
        set_tooltip_if_hovered(L->btn_tree_zoo,
                               "Save this species straight into the SQLite Specimen Bank / Zoo");
    }
}

// =========================================================================
// 1-CLICK 2x HIGH-RESOLUTION PNG EXPORT (2760 x 1540)
// =========================================================================

int32_t pelagic_ui_export_tree_png(const char* png_path) {
    if (!png_path || png_path[0] == '\0') return -1;

    const int img_w = 2760;
    const int img_h = 1540;
    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, img_w, img_h);
    if (!surf || cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
        if (surf) cairo_surface_destroy(surf);
        return -1;
    }

    cairo_t* ecr = cairo_create(surf);
    if (!ecr || cairo_status(ecr) != CAIRO_STATUS_SUCCESS) {
        if (ecr) cairo_destroy(ecr);
        cairo_surface_destroy(surf);
        return -1;
    }

    // Fill with crisp deep abyssal navy backdrop (#040c18)
    cairo_set_source_rgba(ecr, 4.0 / 255.0, 12.0 / 255.0, 24.0 / 255.0, 1.0);
    cairo_rectangle(ecr, 0.0, 0.0, (double)img_w, (double)img_h);
    cairo_fill(ecr);

    cairo_scale(ecr, 2.0, 2.0);

    // Save live UI state, render clean 1380x770 Tree / Muller / Spindle / Food Web, then restore
    int32_t  saved_show   = g_ui.show_tree;
    uint32_t saved_w      = g_ui.width;
    uint32_t saved_h      = g_ui.height;
    float    saved_mx     = g_ui.mouse_x;
    float    saved_my     = g_ui.mouse_y;
    float    saved_anim_s = s_last_anim_s;
    char     saved_tip[160];
    memcpy(saved_tip, g_ui.tooltip, sizeof(saved_tip));

    g_ui.show_tree = 1;
    g_ui.width     = 1380u;
    g_ui.height    = 770u;
    g_ui.mouse_x   = -9999.0f;
    g_ui.mouse_y   = -9999.0f;
    s_last_anim_s  = g_ui.anim_time_s;

    UiLayout export_L = compute_layout(1380.0, 770.0);
    draw_tree_modal(ecr, &export_L);

    g_ui.show_tree = saved_show;
    g_ui.width     = saved_w;
    g_ui.height    = saved_h;
    g_ui.mouse_x   = saved_mx;
    g_ui.mouse_y   = saved_my;
    s_last_anim_s  = saved_anim_s;
    memcpy(g_ui.tooltip, saved_tip, sizeof(saved_tip));

    cairo_surface_flush(surf);
    cairo_status_t st = cairo_surface_write_to_png(surf, png_path);

    cairo_destroy(ecr);
    cairo_surface_destroy(surf);
    return (st == CAIRO_STATUS_SUCCESS) ? 0 : -1;
}
