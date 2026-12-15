// Pelagic Observatory 3.0 — Start / Scenario Setup Menu, Collapsible Lab Drawer &
// Live Rule Flags, 7-Tissue Modular Creature Designer & Specimen Zoo,
// Saved Runs / Forking & Auto-Milestone Timeline, and Help Modal
//
// Owns:
//   - init_designer_defaults()
//   - pelagic_ui_load_designer_from_clade()
//   - draw_start_menu_modal()
//   - draw_lab_drawer()
//   - draw_designer_modal()
//   - draw_runs_modal()
//   - draw_help_modal()
//   - handle_modals_mouse()

#include "pelagic_ui_internal.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// =========================================================================
// SHARED TISSUE PALETTE, RULE FLAGS & BODY BIT-PACKING HELPERS
// =========================================================================

static const char* const k_tis_full[TREE_TISSUE_COUNT] = {
    "Muscle", "Digest", "Armor", "Sensor", "Storage", "Venom", "Brood"
};

static const double k_tis_col[TREE_TISSUE_COUNT][3] = {
    {0.34, 0.88, 0.98}, // 0: Muscle Fin
    {0.36, 0.92, 0.56}, // 1: Digestive / Jaw
    {0.78, 0.86, 0.96}, // 2: Armor Plate
    {0.44, 0.94, 1.00}, // 3: Sensor Eye
    {0.98, 0.78, 0.28}, // 4: Storage Sac
    {0.82, 0.36, 1.00}, // 5: Venom Gland
    {0.98, 0.56, 0.74}  // 6: Brood / Egg Sac
};

static const uint32_t k_lab_flag_bits[9] = {
    SIM_FLAG_DAY_NIGHT,
    SIM_FLAG_CLIMATE,
    SIM_FLAG_BIOMES,
    SIM_FLAG_VENTS,
    SIM_FLAG_EGGS,
    SIM_FLAG_PLASTICITY,
    SIM_FLAG_ABIOGENESIS,
    SIM_FLAG_NUTRIENTS,
    SIM_FLAG_SEXUAL
};

static const char* const k_lab_flag_lbls[9] = {
    "Day/Night", "Climate", "Biomes",
    "Vents", "Eggs", "Plast",
    "Abio", "Nutrients", "Mutual Mate"
};

static const char* const k_lab_flag_tips[9] = {
    "Toggle live Solar Day/Night photosynthesis cycle & circadian waves",
    "Toggle live slow Climate Eras (Bloom / Drought / Ice Age)",
    "Toggle live Regional Biomes (Polar / Equatorial / Deep Trench)",
    "Toggle live Hydrothermal Vents & deep chemosynthetic plumes",
    "Toggle live Tissue 6 Brood/Egg Sacs & physical drifting eggs",
    "Toggle live Bounded Sensory Hebbian Plasticity (lifetime learning)",
    "Toggle live spontaneous abiogenesis near vents if population collapses",
    "Corpse decay & hydrothermal vents enrich local water nutrients; heavy grazing depletes them, driving migrating herds & upwelling blooms.",
    "Option 1 Sexual Selection: touching a neighbor also firing N4 shares ~18% egg energy & crosses genes; defaults to asexual when solo."
};

static const double k_flag_col[9][3] = {
    {1.00, 0.82, 0.34}, // 0: Day/Night
    {0.46, 0.78, 1.00}, // 1: Climate Eras
    {0.28, 0.94, 0.64}, // 2: Regional Biomes
    {1.00, 0.52, 0.32}, // 3: Hydro Vents
    {0.98, 0.56, 0.74}, // 4: Eggs & Brood
    {0.80, 0.52, 1.00}, // 5: Plasticity
    {0.32, 0.94, 0.88}, // 6: Abiogenesis
    {0.46, 0.96, 0.36}, // 7: Nutrients
    {1.00, 0.46, 0.82}  // 8: Mutual Mate
};

static const uint32_t k_start_flag_bits[9] = {
    SIM_FLAG_DAY_NIGHT,
    SIM_FLAG_CLIMATE,
    SIM_FLAG_BIOMES,
    SIM_FLAG_VENTS,
    SIM_FLAG_EGGS,
    SIM_FLAG_PLASTICITY,
    SIM_FLAG_ABIOGENESIS,
    SIM_FLAG_NUTRIENTS,
    SIM_FLAG_SEXUAL
};

static const char* const k_start_flag_lbls[9] = {
    "Day/Night", "Climate Eras", "Regional Biomes",
    "Hydro Vents", "Eggs & Brood", "Plasticity",
    "Abiogenesis", "Nutrients", "Mutual Mate"
};

static const char* const k_start_flag_tips[9] = {
    "Solar Day/Night cycle: oscillating sunlight drives diurnal grazing & ambush waves",
    "Climate Eras: slow multi-generation Bloom, Drought & Ice Age environmental cycles",
    "Regional Biomes: Polar, Equatorial & Deep Trench zones with distinct ecology",
    "Hydrothermal Vents: deep thermal oases sustaining chemosynthetic life",
    "Eggs & Brood: Tissue 6 Brood/Egg Sacs lay physical drifting eggs & tougher hatchlings",
    "Plasticity: bounded sensory Hebbian learning lets swimmers adapt within one lifetime",
    "Abiogenesis: spontaneously re-seeds primordial spores near vents if population collapses",
    "Corpse decay & hydrothermal vents enrich local water nutrients; heavy grazing depletes them, driving migrating herds & upwelling blooms.",
    "Option 1 Sexual Selection: touching a neighbor also firing N4 shares ~18% egg energy & crosses genes; defaults to asexual when solo."
};

static const char* const k_run_badge_lbls[9] = {
    "Day", "Clim", "Bio", "Vent", "Eggs", "Plast", "Abio", "Nutr", "Mate"
};

static int32_t start_pop_max_for_size(int32_t wsize) {
    if (wsize == 0) return 2300;
    if (wsize == 1) return 9200;
    if (wsize == 2) return 20000;
    return 40000;
}

static int32_t clamp_start_pop(int32_t pop, int32_t wsize) {
    int32_t hi = start_pop_max_for_size(wsize);
    if (pop < 32) pop = 32;
    if (pop > hi) pop = hi;
    return pop;
}

static double start_pop_to_slider(int32_t pop, int32_t wsize) {
    int32_t hi = start_pop_max_for_size(wsize);
    int32_t p  = clamp_start_pop(pop, wsize);
    if (hi <= 32) return 0.0;
    double frac = (double)(p - 32) / (double)(hi - 32);
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    return pow(frac, 1.0 / 1.5);
}

static int32_t start_pop_from_slider(double t, int32_t wsize) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    int32_t hi = start_pop_max_for_size(wsize);
    double curved = pow(t, 1.5);
    int32_t pop = 32 + (int32_t)(curved * (double)(hi - 32) + 0.5);
    return clamp_start_pop(pop, wsize);
}

static void format_age_short(float sim_min, char* out, size_t cap) {
    int tot_m = (int)(sim_min + 0.5f);
    if (tot_m < 0) tot_m = 0;
    int days = tot_m / 1440;
    int hrs  = (tot_m % 1440) / 60;
    int mins = tot_m % 60;
    if (days > 0)     snprintf(out, cap, "%dd %dh", days, hrs);
    else if (hrs > 0) snprintf(out, cap, "%dh %02dm", hrs, mins);
    else              snprintf(out, cap, "%dm", mins);
}

static inline uint32_t pack_body_node(
    uint32_t par, uint32_t tis, uint32_t aq, uint32_t lq,
    uint32_t rq, uint32_t sym, uint32_t jch
) {
    return (par & 7u)
         | ((tis & 7u) << 3u)
         | ((aq & 63u) << 6u)
         | ((lq & 31u) << 12u)
         | ((rq & 31u) << 17u)
         | ((sym & 1u) << 22u)
         | ((jch & 1u) << 23u);
}

static void compute_active_nodes(const uint32_t body8[8], int active[8]) {
    active[0] = 1;
    for (int k = 1; k < 8; k++) {
        uint32_t par = body8[k] & 7u;
        active[k] = ((int)par < k && active[par]) ? 1 : 0;
    }
}

static int clamp_sel_node(void) {
    if (g_ui.design_sel_node < 0) g_ui.design_sel_node = 0;
    if (g_ui.design_sel_node > 7) g_ui.design_sel_node = 7;
    return g_ui.design_sel_node;
}

// Local list scroll offsets (kept strictly clamped to valid range on draw/click)
static int32_t g_zoo_scroll        = 0;
static int32_t g_runs_scroll       = 0;
static int32_t g_events_scroll     = 0;
static int32_t g_start_runs_scroll = 0;

static int clamp_scroll(int scroll, int count, int vis) {
    if (vis < 1) vis = 1;
    int max_s = count - vis;
    if (max_s < 0) max_s = 0;
    if (scroll < 0) scroll = 0;
    if (scroll > max_s) scroll = max_s;
    return scroll;
}

static void list_scroll_btns(Rect list_r, Rect* out_up, Rect* out_dn) {
    double bw = 20.0;
    double bh = 18.0;
    *out_up = (Rect){ list_r.x + list_r.w - bw * 2.0 - 10.0, list_r.y + 4.0, bw, bh };
    *out_dn = (Rect){ list_r.x + list_r.w - bw - 6.0,        list_r.y + 4.0, bw, bh };
}

static void draw_scroll_controls(cairo_t* cr, Rect list_r, int scroll, int count, int vis) {
    if (count <= vis) return;
    Rect r_up, r_dn;
    list_scroll_btns(list_r, &r_up, &r_dn);
    draw_pill_btn(cr, r_up, "^", scroll > 0, pt_in(r_up, g_ui.mouse_x, g_ui.mouse_y),
                  0.32, 0.88, 1.00, 10.0);
    draw_pill_btn(cr, r_dn, "v", scroll + vis < count, pt_in(r_dn, g_ui.mouse_x, g_ui.mouse_y),
                  0.32, 0.88, 1.00, 10.0);
    set_tooltip_if_hovered(r_up, "Scroll list up");
    set_tooltip_if_hovered(r_dn, "Scroll list down");

    // Slim scrollbar thumb on the right edge
    double track_x = list_r.x + list_r.w - 5.0;
    double track_y = list_r.y + 26.0;
    double track_h = fmax(24.0, list_r.h - 32.0);
    rounded_rect(cr, track_x, track_y, 3.0, track_h, 1.5);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
    cairo_fill(cr);

    double thumb_h = fmax(16.0, track_h * ((double)vis / (double)count));
    double max_s = (double)(count - vis);
    double frac = (max_s > 0.0) ? ((double)scroll / max_s) : 0.0;
    double thumb_y = track_y + frac * (track_h - thumb_h);
    rounded_rect(cr, track_x, thumb_y, 3.0, thumb_h, 1.5);
    cairo_set_source_rgba(cr, 0.34, 0.88, 1.00, 0.65);
    cairo_fill(cr);
}

static void draw_slider_bar(
    cairo_t* cr, Rect r, const char* name, const char* vbuf,
    double norm, double cr_r, double cr_g, double cr_b,
    int dragging, int dimmed
) {
    if (norm < 0.0) norm = 0.0;
    if (norm > 1.0) norm = 1.0;
    double a_mul = dimmed ? 0.42 : 1.0;

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.2);
    cairo_set_source_rgba(cr, 0.82, 0.91, 0.98, 0.94 * a_mul);
    cairo_move_to(cr, r.x, r.y + 11.0);
    cairo_show_text(cr, name);

    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.8);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, vbuf, &ext);
    cairo_set_source_rgba(cr, cr_r, cr_g, cr_b, 0.96 * a_mul);
    cairo_move_to(cr, r.x + r.w - ext.width - 2.0, r.y + 11.0);
    cairo_show_text(cr, vbuf);

    double tx0 = r.x + 6.0;
    double tw  = fmax(16.0, r.w - 12.0);
    double ty  = r.y + fmin(r.h - 7.0, 23.0);

    rounded_rect(cr, tx0, ty - 2.5, tw, 5.0, 2.5);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12 * a_mul);
    cairo_fill(cr);

    rounded_rect(cr, tx0, ty - 2.5, fmax(4.0, tw * norm), 5.0, 2.5);
    cairo_set_source_rgba(cr, cr_r, cr_g, cr_b, 0.92 * a_mul);
    cairo_fill(cr);

    double kx = tx0 + tw * norm;
    cairo_arc(cr, kx, ty, dragging ? 6.6 : 5.2, 0.0, 2.0 * M_PI);
    cairo_set_source_rgba(cr, 0.97, 0.99, 1.0, 0.98 * a_mul);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.3);
    cairo_set_source_rgba(cr, cr_r, cr_g, cr_b, 0.95 * a_mul);
    cairo_stroke(cr);
}

// =========================================================================
// 1. MODULAR CREATURE DESIGNER DEFAULTS & EDITING HELPERS
// =========================================================================

void init_designer_defaults(void) {
    // Clean 5-node starter swimmer:
    //   N0: Storage core (root)
    //   N1: Muscle tail (-pi)
    //   N2: Digestive mouth (0 rad)
    //   N3: Bilateral Sensor eyes
    //   N4: Bilateral Muscle pectoral fins
    //   N5..N7: empty slots (par = 7)
    g_ui.design_body[0] = pack_body_node(0u, 4u, 32u, 10u, 13u, 0u, 0u);
    g_ui.design_body[1] = pack_body_node(0u, 0u,  0u, 18u,  9u, 0u, 0u);
    g_ui.design_body[2] = pack_body_node(0u, 1u, 32u,  9u,  8u, 0u, 1u);
    g_ui.design_body[3] = pack_body_node(0u, 3u, 40u,  8u,  5u, 1u, 0u);
    g_ui.design_body[4] = pack_body_node(0u, 0u, 49u, 11u,  5u, 1u, 1u);
    g_ui.design_body[5] = pack_body_node(7u, 2u, 24u,  9u,  7u, 1u, 0u);
    g_ui.design_body[6] = pack_body_node(7u, 5u, 54u, 10u,  5u, 1u, 0u);
    g_ui.design_body[7] = pack_body_node(7u, 0u, 12u, 10u,  5u, 1u, 1u);

    g_ui.design_diet     = 0.25f;
    g_ui.design_rgb[0]   = 0.28f;
    g_ui.design_rgb[1]   = 0.88f;
    g_ui.design_rgb[2]   = 0.96f;
    g_ui.des_longevity   = 1.45f;
    g_ui.des_repro_mat   = 0.65f;
    g_ui.des_mut_global  = 1.00f;
    g_ui.design_sel_node = 1;
}

static void load_designer_life_from_genes(uint32_t life_state, uint32_t evo_gene) {
    if (life_state != 0u) {
        uint32_t lq = (life_state >> 24u) & 255u;
        g_ui.des_longevity = 1.10f + (float)lq * (3.40f / 255.0f);
    } else {
        g_ui.des_longevity = 1.45f;
    }
    if (evo_gene != 0u) {
        uint32_t rq = evo_gene & 63u;
        uint32_t mq = (evo_gene >> 6u) & 63u;
        g_ui.des_repro_mat  = 0.35f + (float)rq * (0.60f / 63.0f);
        g_ui.des_mut_global = 0.15f + (float)mq * (3.35f / 63.0f);
    } else {
        g_ui.des_repro_mat  = 0.65f;
        g_ui.des_mut_global = 1.00f;
    }
}

static float decode_specimen_longevity(uint32_t life_state) {
    if (life_state == 0u) return 1.45f;
    uint32_t lq = (life_state >> 24u) & 255u;
    return 1.10f + (float)lq * (3.40f / 255.0f);
}

void pelagic_ui_load_designer_from_clade(int32_t clade_id) {
    const PelagicClade* c = pelagic_tree_find_by_id(clade_id);
    if (!c) return;
    for (int k = 0; k < 8; k++) {
        g_ui.design_body[k] = c->cur_body[k] & 0x00FFFFFFu;
    }
    g_ui.design_diet = c->cur_diet;
    if (g_ui.design_diet < 0.0f) g_ui.design_diet = 0.0f;
    if (g_ui.design_diet > 1.0f) g_ui.design_diet = 1.0f;
    g_ui.design_rgb[0]   = c->cur_rgb[0];
    g_ui.design_rgb[1]   = c->cur_rgb[1];
    g_ui.design_rgb[2]   = c->cur_rgb[2];
    g_ui.des_longevity   = 1.45f;
    g_ui.des_repro_mat   = 0.65f;
    g_ui.des_mut_global  = 1.00f;
    g_ui.design_sel_node = 0;
}

static void apply_designer_slider(int si, double t) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;

    if (si == 3) {
        g_ui.design_diet = (float)t;
        return;
    }
    if (si == 4) {
        g_ui.des_longevity = 1.10f + (float)t * (4.50f - 1.10f);
        return;
    }
    if (si == 5) {
        g_ui.des_repro_mat = 0.35f + (float)t * (0.95f - 0.35f);
        return;
    }
    if (si == 6) {
        g_ui.des_mut_global = 0.15f + (float)t * (3.50f - 0.15f);
        return;
    }

    int k = clamp_sel_node();
    int active[8];
    compute_active_nodes(g_ui.design_body, active);
    if (!active[k]) return;

    uint32_t nd  = g_ui.design_body[k];
    uint32_t hi  = nd & 0xFF000000u;
    uint32_t par = nd & 7u;
    uint32_t tis = (nd >> 3u) & 7u;
    uint32_t aq  = (nd >> 6u) & 63u;
    uint32_t lq  = (nd >> 12u) & 31u;
    uint32_t rq  = (nd >> 17u) & 31u;
    uint32_t sym = (nd >> 22u) & 1u;
    uint32_t jch = (nd >> 23u) & 1u;

    if (si == 0) {
        if (k > 0) aq = (uint32_t)(t * 63.0 + 0.5);
    } else if (si == 1) {
        lq = (uint32_t)(t * 31.0 + 0.5);
    } else if (si == 2) {
        rq = (uint32_t)(t * 31.0 + 0.5);
    }

    g_ui.design_body[k] = hi | pack_body_node(par, tis, aq, lq, rq, sym, jch);
}

static void designer_set_tissue(uint32_t new_tis) {
    if (new_tis >= (uint32_t)TREE_TISSUE_COUNT) new_tis = 0u;
    int k = clamp_sel_node();
    int active[8];
    compute_active_nodes(g_ui.design_body, active);

    uint32_t nd  = g_ui.design_body[k];
    uint32_t hi  = nd & 0xFF000000u;
    uint32_t par = nd & 7u;
    uint32_t aq  = (nd >> 6u) & 63u;
    uint32_t lq  = (nd >> 12u) & 31u;
    uint32_t rq  = (nd >> 17u) & 31u;
    uint32_t sym = (nd >> 22u) & 1u;
    uint32_t jch = (nd >> 23u) & 1u;

    if (!active[k] && k > 0) {
        par = 0u;
        if (lq < 4u) lq = 10u;
        if (rq < 3u) rq = 6u;
    }
    g_ui.design_body[k] = hi | pack_body_node(par, new_tis, aq, lq, rq, sym, jch);
}

static void designer_cycle_parent(int dir) {
    int k = clamp_sel_node();
    if (k <= 0) return;

    int active[8];
    compute_active_nodes(g_ui.design_body, active);
    if (!active[k]) return;

    uint32_t valid[8];
    int vcnt = 0;
    for (int p = 0; p < k; p++) {
        if (active[p]) valid[vcnt++] = (uint32_t)p;
    }
    if (vcnt <= 1) return;

    uint32_t nd  = g_ui.design_body[k];
    uint32_t hi  = nd & 0xFF000000u;
    uint32_t par = nd & 7u;
    int cur_i = 0;
    for (int i = 0; i < vcnt; i++) {
        if (valid[i] == par) { cur_i = i; break; }
    }
    int nxt = (cur_i + dir + vcnt) % vcnt;
    uint32_t new_par = valid[nxt];

    g_ui.design_body[k] = hi | (nd & ~7u) | (new_par & 7u);
}

static void designer_toggle_sym(void) {
    int k = clamp_sel_node();
    if (k <= 0) return;
    int active[8];
    compute_active_nodes(g_ui.design_body, active);
    if (!active[k]) return;
    g_ui.design_body[k] ^= (1u << 22u);
}

static void designer_add_node(void) {
    int active[8];
    compute_active_nodes(g_ui.design_body, active);
    int sel = clamp_sel_node();

    int target = -1;
    if (sel >= 1 && !active[sel]) {
        target = sel;
    } else {
        for (int j = 1; j < 8; j++) {
            if (!active[j]) { target = j; break; }
        }
    }
    if (target < 1) return;

    uint32_t par = (sel >= 0 && sel < target && active[sel]) ? (uint32_t)sel : 0u;
    static const uint32_t def_tis[8] = { 4u, 0u, 1u, 3u, 0u, 2u, 5u, 0u };
    static const uint32_t def_ang[8] = { 32u, 0u, 32u, 40u, 49u, 22u, 54u, 12u };
    uint32_t tis = def_tis[target];
    uint32_t aq  = def_ang[target];
    uint32_t sym = (target >= 3) ? 1u : 0u;
    uint32_t jch = (tis == 0u) ? 1u : 0u;
    uint32_t hi  = g_ui.design_body[target] & 0xFF000000u;

    g_ui.design_body[target] = hi | pack_body_node(par, tis, aq, 10u, 6u, sym, jch);
    g_ui.design_sel_node = target;
}

static void designer_prune_node(void) {
    int active[8];
    compute_active_nodes(g_ui.design_body, active);
    int k = clamp_sel_node();

    if (k <= 0 || !active[k]) {
        k = -1;
        for (int j = 7; j >= 1; j--) {
            if (active[j]) { k = j; break; }
        }
    }
    if (k < 1) return;

    // Deactivate target node (par = 7u) and cascade-clean any now-orphaned children
    g_ui.design_body[k] = (g_ui.design_body[k] & ~7u) | 7u;
    compute_active_nodes(g_ui.design_body, active);
    for (int j = 1; j < 8; j++) {
        if (!active[j]) {
            g_ui.design_body[j] = (g_ui.design_body[j] & ~7u) | 7u;
        }
    }

    // Move selection to nearest remaining active node
    for (int j = k - 1; j >= 0; j--) {
        if (active[j]) { g_ui.design_sel_node = j; break; }
    }
}

// =========================================================================
// 2. LAB SETTINGS & SANDBOX DRAWER (`draw_lab_drawer`)
// =========================================================================

void draw_lab_drawer(cairo_t* cr, const UiLayout* L) {
    if (!g_ui.show_lab) return;

    int allow_tips = !(g_ui.show_help || g_ui.show_start_menu || g_ui.show_tree || g_ui.show_designer || g_ui.show_runs);

    // Collapsible corner pill when minimized
    if (g_ui.min_lab == 1) {
        draw_glass_panel(cr, L->lab_card, 11.0, 0.88);
        int hov = pt_in(L->lab_card, g_ui.mouse_x, g_ui.mouse_y);
        if (hov) {
            rounded_rect(cr, L->lab_card.x, L->lab_card.y, L->lab_card.w, L->lab_card.h, 11.0);
            cairo_set_source_rgba(cr, 0.28, 0.94, 0.72, 0.16);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.2);
            cairo_set_source_rgba(cr, 0.28, 0.94, 0.72, 0.86);
            cairo_stroke(cr);
        }
        const char* plbl = "▸ Ocean Lab";
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 11.4);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, plbl, &ext);
        cairo_set_source_rgba(cr, 0.28, 0.94, 0.72, 0.98);
        cairo_move_to(cr, L->lab_card.x + (L->lab_card.w - ext.width) * 0.5 - ext.x_bearing,
                          L->lab_card.y + (L->lab_card.h - ext.height) * 0.5 - ext.y_bearing);
        cairo_show_text(cr, plbl);
        if (allow_tips) {
            set_tooltip_if_hovered(L->lab_card, "Expand Ocean Lab & Live Simulation Rules");
        }
        return;
    }

    draw_glass_panel(cr, L->lab_card, 14.0, 0.84);

    double x = L->lab_card.x + 14.0;
    double y = L->lab_card.y + 24.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 13.0);
    cairo_set_source_rgba(cr, 0.28, 0.94, 0.72, 0.98);
    cairo_move_to(cr, x, y);
    cairo_show_text(cr, "OCEAN LAB & SANDBOX CONTROLS");

    // Top-right minimize button ("—")
    if (L->btn_lab_min.w > 1.0) {
        draw_pill_btn(cr, L->btn_lab_min, "—", 0,
                      pt_in(L->btn_lab_min, g_ui.mouse_x, g_ui.mouse_y),
                      0.34, 0.88, 1.00, 11.0);
        if (allow_tips) {
            set_tooltip_if_hovered(L->btn_lab_min, "Minimize Ocean Lab to a compact corner pill");
        }
    }

    static const char* const s_names[6] = {
        "Algae Growth", "Mutation Rate", "Metabolic Tax",
        "Ocean Currents", "Bite Force", "Tool Brush Size"
    };
    static const char* const s_tips[6] = {
        "Phytoplankton photosynthesis & nutrient bloom speed (0.20x - 3.00x)",
        "Genome & modular body-plan mutation frequency (0.25x - 4.00x)",
        "Base metabolic energy upkeep cost per tick (30% - 250%)",
        "Ambient ocean gyre & hydrothermal current strength (0.00x - 2.50x)",
        "Predatory jaw-snap bite damage & scavenging yield (0.00x - 2.00x)",
        "Radius of interactive god-tool brushes (Stir, Algae, Meat, Sculpt, Mutate)"
    };
    static const double s_col[6][3] = {
        {0.24, 0.94, 0.56}, {0.82, 0.48, 1.00}, {1.00, 0.78, 0.24},
        {0.26, 0.88, 1.00}, {1.00, 0.36, 0.40}, {0.72, 0.88, 0.98}
    };

    for (int i = 0; i < 6; i++) {
        Rect r = L->lab_slider[i];
        float val = g_ui.lab_val[i];
        double norm = (double)((val - LAB_MIN[i]) / (LAB_MAX[i] - LAB_MIN[i]));
        char vbuf[32];
        if (i == LAB_UPKEEP)        snprintf(vbuf, sizeof(vbuf), "%d%%", (int)(val * 100.0f + 0.5f));
        else if (i == LAB_BRUSH_SZ) snprintf(vbuf, sizeof(vbuf), "%d px", (int)(val * (float)g_ui.width + 0.5f));
        else                        snprintf(vbuf, sizeof(vbuf), "%.2fx", (double)val);

        draw_slider_bar(cr, r, s_names[i], vbuf, norm,
                        s_col[i][0], s_col[i][1], s_col[i][2],
                        g_ui.dragging_id == 1 + i, 0);
        if (allow_tips) set_tooltip_if_hovered(r, s_tips[i]);
    }

    // Live Optional Rule Flags (3x3 grid of all 9 live-toggleable rules)
    if (L->btn_lab_flag[0].w > 1.0) {
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 10.2);
        cairo_set_source_rgba(cr, 0.54, 0.88, 1.00, 0.90);
        cairo_move_to(cr, x, L->btn_lab_flag[0].y - 5.0);
        cairo_show_text(cr, "LIVE SIMULATION RULES");

        for (int i = 0; i < 9; i++) {
            Rect fr = L->btn_lab_flag[i];
            int on = (g_ui.sim_flags & k_lab_flag_bits[i]) != 0u;
            draw_pill_btn(cr, fr, k_lab_flag_lbls[i], on,
                          pt_in(fr, g_ui.mouse_x, g_ui.mouse_y),
                          k_flag_col[i][0], k_flag_col[i][1], k_flag_col[i][2], 10.0);
            if (allow_tips) {
                set_tooltip_if_hovered(fr, k_lab_flag_tips[i]);
            }
        }
    }

    // Frame pacing & optics toggles (2-column row so "Caustics + Biolum" fits cleanly)
    const char* vs_lbl = (g_ui.vsync_mode == 0) ? "VSync" :
                         (g_ui.vsync_mode == 1) ? "Mailbox" : "Uncap";
    draw_pill_btn(cr, L->btn_vsync, vs_lbl, g_ui.vsync_mode == 0,
                  pt_in(L->btn_vsync, g_ui.mouse_x, g_ui.mouse_y), 0.28, 0.88, 1.0, 10.5);
    draw_pill_btn(cr, L->btn_caust, g_ui.show_caustics ? "Caustics + Biolum" : "No Caust + Biolum",
                  g_ui.show_caustics, pt_in(L->btn_caust, g_ui.mouse_x, g_ui.mouse_y), 0.28, 0.88, 1.0, 10.2);

    if (allow_tips) {
        set_tooltip_if_hovered(L->btn_vsync, "Cycle Vulkan present mode: VSync / Mailbox / Uncapped");
        set_tooltip_if_hovered(L->btn_caust, "Toggle daytime underwater solar caustics & nocturnal creature bioluminescence");
    }

    // Disaster Lab · Experimental Shocks header (+ active Solar Winter countdown badge!)
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.5);
    cairo_set_source_rgba(cr, 0.98, 0.72, 0.44, 0.92);
    cairo_move_to(cr, x, L->btn_ev_bloom.y - 6.0);
    cairo_show_text(cr, "DISASTER LAB · SHOCKS");

    int winter_on = (g_ui.solar_winter_rem_min > 0.01f);
    if (winter_on) {
        char wbadge[36];
        snprintf(wbadge, sizeof(wbadge), "WINTER %.1fm", (double)g_ui.solar_winter_rem_min);
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.2);
        cairo_text_extents_t wext;
        cairo_text_extents(cr, wbadge, &wext);
        double bw = wext.width + 14.0;
        double bh = 15.0;
        double bx = L->btn_ev_cull.x + L->btn_ev_cull.w - bw;
        double by = L->btn_ev_bloom.y - 17.5;
        rounded_rect(cr, bx, by, bw, bh, 7.5);
        cairo_set_source_rgba(cr, 0.16, 0.48, 0.78, 0.38);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.9);
        cairo_set_source_rgba(cr, 0.44, 0.86, 1.00, 0.85);
        cairo_stroke(cr);
        cairo_set_source_rgba(cr, 0.78, 0.95, 1.00, 0.98);
        cairo_move_to(cr, bx + 7.0 - wext.x_bearing, by + 11.0);
        cairo_show_text(cr, wbadge);
    }

    char wbtn_lbl[32];
    if (winter_on) {
        snprintf(wbtn_lbl, sizeof(wbtn_lbl), "Winter (%.0fm)", (double)g_ui.solar_winter_rem_min);
    } else {
        snprintf(wbtn_lbl, sizeof(wbtn_lbl), "Solar Winter");
    }
    draw_pill_btn(cr, L->btn_ev_bloom, wbtn_lbl,           winter_on, pt_in(L->btn_ev_bloom, g_ui.mouse_x, g_ui.mouse_y), 0.36, 0.80, 1.00, 10.8);
    draw_pill_btn(cr, L->btn_ev_cull,  "Nutrient Drought", 0,         pt_in(L->btn_ev_cull,  g_ui.mouse_x, g_ui.mouse_y), 0.98, 0.64, 0.24, 10.6);
    draw_pill_btn(cr, L->btn_ev_preds, "Mass Mutator",     0,         pt_in(L->btn_ev_preds, g_ui.mouse_x, g_ui.mouse_y), 0.82, 0.44, 1.00, 10.8);
    draw_pill_btn(cr, L->btn_ev_herbs, "Apex Invasion",    0,         pt_in(L->btn_ev_herbs, g_ui.mouse_x, g_ui.mouse_y), 1.00, 0.34, 0.38, 10.8);

    if (allow_tips) {
        set_tooltip_if_hovered(L->btn_ev_bloom, "30-min Solar Winter: dims algae growth & boosts cold upkeep, then auto-restores (logs Tree Era)");
        set_tooltip_if_hovered(L->btn_ev_cull,  "Nutrient Drought: strips 90% dissolved nutrients & 65% ocean algae to drive starvation selection");
        set_tooltip_if_hovered(L->btn_ev_preds, "Mass Mutator: global radiation pulse mutating ~35% of living brains, bodies & life genes");
        set_tooltip_if_hovered(L->btn_ev_herbs, "Apex Invasion: unleash a hunting pod of saved Zoo apex predators (or built-in carnivores)");
    }

    // New Scenario World Size & Map Style Setup
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.5);
    cairo_set_source_rgba(cr, 1.00, 0.80, 0.34, 0.92);
    cairo_move_to(cr, x, L->btn_wsize[0].y - 6.0);
    const char* cur_sz_s = (g_ui.cur_world_size == 0) ? "3.8k" :
                           (g_ui.cur_world_size == 1) ? "15.4k" :
                           (g_ui.cur_world_size == 2) ? "34.6k" : "66.6k";
    const char* cur_st_s = (g_ui.cur_world_style == 0) ? "Archip." : (g_ui.cur_world_style == 1 ? "Atolls" : "Open");
    char sc_hdr[80];
    snprintf(sc_hdr, sizeof(sc_hdr), "NEW SCENARIO (Now: %s %s)", cur_sz_s, cur_st_s);
    cairo_show_text(cr, sc_hdr);

    static const char* const sz_lbls[4] = { "Small 3.8k", "Med 15k", "Large 34k", "Mega 65k" };
    static const char* const sz_tips[4] = {
        "Next ocean capacity: Small (3,840 max swimmers — ultra-fast generations)",
        "Next ocean capacity: Medium (15,360 max swimmers — balanced observatory)",
        "Next ocean capacity: Large (34,560 max swimmers — vast archipelago)",
        "Next ocean capacity: Mega (66,560 max swimmers — epic multi-biome archipelago)"
    };
    static const char* const st_lbls[3] = { "Archipelago", "Atolls", "Open Sea" };
    static const char* const st_tips[3] = {
        "Next ocean topology: Winding volcanic archipelago islands & straits",
        "Next ocean topology: Ringed coral atoll lagoons with narrow passes",
        "Next ocean topology: Unbounded open pelagic sea with deep gyres"
    };
    for (int i = 0; i < 4; i++) {
        draw_pill_btn(cr, L->btn_wsize[i], sz_lbls[i], g_ui.next_world_size == i,
                      pt_in(L->btn_wsize[i], g_ui.mouse_x, g_ui.mouse_y), 0.28, 0.90, 1.00, 9.6);
        if (allow_tips) {
            set_tooltip_if_hovered(L->btn_wsize[i], sz_tips[i]);
        }
    }
    for (int i = 0; i < 3; i++) {
        draw_pill_btn(cr, L->btn_wstyle[i], st_lbls[i], g_ui.next_world_style == i,
                      pt_in(L->btn_wstyle[i], g_ui.mouse_x, g_ui.mouse_y), 0.24, 0.94, 0.64, 10.2);
        if (allow_tips) {
            set_tooltip_if_hovered(L->btn_wstyle[i], st_tips[i]);
        }
    }

    draw_pill_btn(cr, L->btn_lab_reset, "Reset Sliders", 0, pt_in(L->btn_lab_reset, g_ui.mouse_x, g_ui.mouse_y), 0.65, 0.82, 0.96, 11.0);
    draw_pill_btn(cr, L->btn_new_ocean, "New Ocean [R]", 1, pt_in(L->btn_new_ocean, g_ui.mouse_x, g_ui.mouse_y), 1.00, 0.78, 0.26, 11.0);

    if (allow_tips) {
        set_tooltip_if_hovered(L->btn_lab_reset, "Restore all 6 lab physics & ecology sliders to defaults");
        set_tooltip_if_hovered(L->btn_new_ocean, "Generate a fresh SQLite ocean run using selected Size & Map Style [R]");
    }

    // Telemetry footer
    char tbuf[96];
    snprintf(tbuf, sizeof(tbuf), "Births %llu · Bites %llu",
             (unsigned long long)g_ui.total_births, (unsigned long long)g_ui.total_bites);
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgba(cr, 0.58, 0.76, 0.88, 0.82);
    cairo_move_to(cr, x, L->lab_card.y + L->lab_card.h - 10.0);
    cairo_show_text(cr, tbuf);
}

// =========================================================================
// 3. MODULAR CREATURE DESIGNER & SPECIMEN BANK / ZOO (`draw_designer_modal`)
// =========================================================================

static void zoo_list_metrics(Rect list_r, int count, int* out_vis, double* out_top_y, double* out_pitch) {
    double top_y = list_r.y + ((count > 0) ? 26.0 : 8.0);
    double pitch = 66.0;
    int vis = (int)((list_r.y + list_r.h - top_y - 6.0) / pitch);
    if (vis < 1) vis = 1;
    if (out_vis)   *out_vis   = vis;
    if (out_top_y) *out_top_y = top_y;
    if (out_pitch) *out_pitch = pitch;
}

static Rect zoo_card_rect(Rect list_r, double top_y, double pitch, int slot, int has_scroll) {
    double pad_r = has_scroll ? 12.0 : 8.0;
    return (Rect){ list_r.x + 8.0, top_y + (double)slot * pitch, fmax(40.0, list_r.w - 8.0 - pad_r), pitch - 6.0 };
}

void draw_designer_modal(cairo_t* cr, const UiLayout* L) {
    if (!g_ui.show_designer) return;

    // Dimmed backdrop
    cairo_set_source_rgba(cr, 0.01, 0.025, 0.055, 0.64);
    cairo_rectangle(cr, 0.0, 0.0, (double)g_ui.width, (double)g_ui.height);
    cairo_fill(cr);

    draw_glass_panel(cr, L->design_card, 16.0, 0.92);

    // Header
    double hx = L->design_card.x + 20.0;
    double hy = L->design_card.y + 32.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 17.5);
    cairo_set_source_rgba(cr, 0.34, 0.94, 0.86, 0.98);
    cairo_move_to(cr, hx, hy);
    cairo_show_text(cr, "MODULAR CREATURE DESIGNER & SPECIMEN ZOO");

    draw_pill_btn(cr, L->btn_design_close, "Close", 0,
                  pt_in(L->btn_design_close, g_ui.mouse_x, g_ui.mouse_y),
                  1.00, 0.42, 0.42, 11.5);
    set_tooltip_if_hovered(L->btn_design_close, "Close Creature Designer & Specimen Zoo [B] or [Esc]");

    // ---- LEFT HALF: INTERACTIVE 8-NODE MODULAR CREATURE BUILDER ----
    int active[8];
    compute_active_nodes(g_ui.design_body, active);
    int sel = clamp_sel_node();

    int32_t tis_cnt[TREE_TISSUE_COUNT];
    int32_t total_segs = 0;
    pelagic_analyze_body(g_ui.design_body, tis_cnt, &total_segs);

    double left_x = L->design_card.x + 16.0;
    double left_w = fmax(220.0, L->btn_design_node[0].x - left_x - 16.0);
    double prev_y = L->design_card.y + 56.0;
    double prev_h = fmax(220.0, L->design_card.h - 72.0);
    Rect prev_box = { left_x, prev_y, left_w, prev_h };

    // Live animated blueprint viewport (Left column: top 58% = animated stage, bottom 42% = anatomy telemetry)
    rounded_rect(cr, prev_box.x, prev_box.y, prev_box.w, prev_box.h, 12.0);
    cairo_set_source_rgba(cr, 0.012, 0.032, 0.068, 0.82);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.30, 0.84, 1.00, 0.28);
    cairo_stroke(cr);

    // Subtle blueprint grid lines inside upper preview stage
    double stage_h = prev_box.h * 0.52;
    cairo_save(cr);
    rounded_rect(cr, prev_box.x + 1.0, prev_box.y + 1.0, prev_box.w - 2.0, prev_box.h - 2.0, 11.0);
    cairo_clip(cr);

    cairo_set_line_width(cr, 0.7);
    cairo_set_source_rgba(cr, 0.34, 0.82, 1.0, 0.06);
    for (double gx = prev_box.x + 24.0; gx < prev_box.x + prev_box.w; gx += 24.0) {
        cairo_move_to(cr, gx, prev_box.y);
        cairo_line_to(cr, gx, prev_box.y + stage_h);
    }
    for (double gy = prev_box.y + 24.0; gy < prev_box.y + stage_h; gy += 24.0) {
        cairo_move_to(cr, prev_box.x, gy);
        cairo_line_to(cr, prev_box.x + prev_box.w, gy);
    }
    cairo_stroke(cr);

    // Stage header label
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.5);
    cairo_set_source_rgba(cr, 0.56, 0.84, 0.96, 0.86);
    cairo_move_to(cr, prev_box.x + 12.0, prev_box.y + 19.0);
    cairo_show_text(cr, "LIVE MODULAR BLUEPRINT");

    // Large live animated swimmer preview
    double pcx = prev_box.x + prev_box.w * 0.50;
    double pcy = prev_box.y + stage_h * 0.54;
    double psc = fmin(prev_box.w * 0.64, stage_h * 0.70);
    if (psc < 52.0) psc = 52.0;
    draw_modular_body_animated(cr, pcx, pcy, psc, g_ui.design_body,
                               g_ui.design_diet, g_ui.design_rgb, 1.0,
                               g_ui.anim_time_s * 4.8f);

    // Horizontal divider between animated preview stage and tissue telemetry
    double div_y = prev_box.y + stage_h;
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.34, 0.84, 1.0, 0.18);
    cairo_move_to(cr, prev_box.x + 12.0, div_y);
    cairo_line_to(cr, prev_box.x + prev_box.w - 12.0, div_y);
    cairo_stroke(cr);

    // Live computed tissue summary
    double sx = prev_box.x + 14.0;
    double sy = div_y + 18.0;
    char sbuf[96];
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 12.0);
    cairo_set_source_rgba(cr, 0.34, 0.92, 1.00, 0.96);
    snprintf(sbuf, sizeof(sbuf), "ANATOMY (%d SEGS)", total_segs);
    cairo_move_to(cr, sx, sy);
    cairo_show_text(cr, sbuf);

    sy += 17.0;
    const char* d_tag = (g_ui.design_diet < 0.35f) ? "Plant-Lean" :
                        (g_ui.design_diet > 0.65f) ? "Meat-Lean" : "Omnivore";
    double dr = 0.24 + (double)g_ui.design_diet * 0.76;
    double dg = 0.92 - (double)g_ui.design_diet * 0.54;
    double db = 0.54 - (double)g_ui.design_diet * 0.20;
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.8);
    cairo_set_source_rgba(cr, dr, dg, db, 0.96);
    snprintf(sbuf, sizeof(sbuf), "%s (%.0f%% meat)", d_tag, (double)(g_ui.design_diet * 100.0f));
    cairo_move_to(cr, sx, sy);
    cairo_show_text(cr, sbuf);

    // 7 Tissue counters (2 cols x 4 rows, including Tissue 6 Brood/Egg Sac)
    double tcol_w = fmax(90.0, (prev_box.w - 28.0) * 0.5);
    double ty0 = sy + 18.0;
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.4);
    for (int t = 0; t < TREE_TISSUE_COUNT; t++) {
        double tx = sx + (double)(t % 2) * tcol_w;
        double ty = ty0 + (double)(t / 2) * 17.5;
        cairo_arc(cr, tx + 4.5, ty - 3.6, 3.5, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, k_tis_col[t][0], k_tis_col[t][1], k_tis_col[t][2],
                              tis_cnt[t] > 0 ? 0.96 : 0.28);
        cairo_fill(cr);
        snprintf(sbuf, sizeof(sbuf), "%s: %d", k_tis_full[t], tis_cnt[t]);
        cairo_set_source_rgba(cr, k_tis_col[t][0], k_tis_col[t][1], k_tis_col[t][2],
                              tis_cnt[t] > 0 ? 0.96 : 0.36);
        cairo_move_to(cr, tx + 13.0, ty);
        cairo_show_text(cr, sbuf);
    }

    // Compact Life-History & Evolvability summary badges inside preview box
    double lhy = ty0 + 4.0 * 17.5 + 8.0;
    if (lhy + 18.0 < prev_box.y + prev_box.h - 24.0) {
        char lh_txt[3][28];
        snprintf(lh_txt[0], sizeof(lh_txt[0]), "Long %.2f\xc3\x97", (double)g_ui.des_longevity);
        snprintf(lh_txt[1], sizeof(lh_txt[1]), "Pub %d%%",           (int)(g_ui.des_repro_mat * 100.0f + 0.5f));
        snprintf(lh_txt[2], sizeof(lh_txt[2]), "Mut %.2f\xc3\x97",  (double)g_ui.des_mut_global);
        static const double lh_col[3][3] = {
            {0.965, 0.788, 0.341}, // #F6C957 warm gold
            {0.239, 0.898, 0.627}, // #3DE5A0 emerald
            {0.784, 0.486, 1.000}  // #C87CFF violet-magenta
        };
        double bw3 = (prev_box.w - 28.0 - 10.0) / 3.0;
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.6);
        for (int b = 0; b < 3; b++) {
            double bx = sx + (bw3 + 5.0) * (double)b;
            rounded_rect(cr, bx, lhy, bw3, 19.0, 4.5);
            cairo_set_source_rgba(cr, lh_col[b][0], lh_col[b][1], lh_col[b][2], 0.14);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 0.85);
            cairo_set_source_rgba(cr, lh_col[b][0], lh_col[b][1], lh_col[b][2], 0.52);
            cairo_stroke(cr);

            cairo_text_extents_t be;
            cairo_text_extents(cr, lh_txt[b], &be);
            cairo_set_source_rgba(cr, lh_col[b][0], lh_col[b][1], lh_col[b][2], 0.98);
            cairo_move_to(cr, bx + (bw3 - be.width) * 0.5 - be.x_bearing,
                              lhy + (19.0 - be.height) * 0.5 - be.y_bearing);
            cairo_show_text(cr, lh_txt[b]);
        }
    }

    // Selected node info footer inside preview box
    uint32_t sel_nd  = g_ui.design_body[sel];
    uint32_t sel_par = sel_nd & 7u;
    uint32_t sel_tis = (sel_nd >> 3u) & 7u;
    if (sel_tis >= (uint32_t)TREE_TISSUE_COUNT) sel_tis = 0u;
    uint32_t sel_aq  = (sel_nd >> 6u) & 63u;
    uint32_t sel_lq  = (sel_nd >> 12u) & 31u;
    uint32_t sel_rq  = (sel_nd >> 17u) & 31u;
    int      sel_sym = (sel > 0) ? (int)((sel_nd >> 22u) & 1u) : 0;

    if (active[sel]) {
        if (sel == 0) {
            snprintf(sbuf, sizeof(sbuf), "Selected: N0 Root (%s)", k_tis_full[sel_tis]);
        } else {
            snprintf(sbuf, sizeof(sbuf), "Selected: N%d -> Parent N%u (%s%s)",
                     sel, sel_par, k_tis_full[sel_tis], sel_sym ? " x2" : "");
        }
    } else {
        snprintf(sbuf, sizeof(sbuf), "Selected: N%d (Empty — click Add Node)", sel);
    }
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgba(cr, 0.88, 0.95, 1.00, 0.94);
    cairo_move_to(cr, sx, prev_box.y + prev_box.h - 16.0);
    cairo_show_text(cr, sbuf);
    cairo_restore(cr);

    // Middle column section label above N0..N7
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgba(cr, 0.34, 0.90, 1.00, 0.94);
    cairo_move_to(cr, L->btn_design_node[0].x, L->btn_design_node[0].y - 8.0);
    cairo_show_text(cr, "BODY TREE NODES (N0..N7) & TISSUE EDITOR");

    // 8 Clickable Node Pills (N0..N7)
    for (int k = 0; k < 8; k++) {
        Rect nr = L->btn_design_node[k];
        uint32_t nd = g_ui.design_body[k];
        uint32_t tis = (nd >> 3u) & 7u;
        if (tis >= (uint32_t)TREE_TISSUE_COUNT) tis = 0u;
        char nlbl[16];
        if (active[k]) snprintf(nlbl, sizeof(nlbl), "N%d", k);
        else           snprintf(nlbl, sizeof(nlbl), "N%d·", k);

        double cr_r = active[k] ? k_tis_col[tis][0] : 0.48;
        double cr_g = active[k] ? k_tis_col[tis][1] : 0.58;
        double cr_b = active[k] ? k_tis_col[tis][2] : 0.68;
        int is_sel = (k == sel);
        int hov = pt_in(nr, g_ui.mouse_x, g_ui.mouse_y);

        draw_pill_btn(cr, nr, nlbl, is_sel, hov, cr_r, cr_g, cr_b, 11.0);

        // Colored tissue dot on active nodes so users see anatomy at a glance
        if (active[k]) {
            cairo_arc(cr, nr.x + 8.0, nr.y + nr.h * 0.5, 3.0, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, cr_r, cr_g, cr_b, 0.95);
            cairo_fill(cr);
        }

        if (hov) {
            char tip[96];
            if (k == 0) {
                snprintf(tip, sizeof(tip), "Node N0 (Root Core · %s) — click to edit", k_tis_full[tis]);
            } else if (active[k]) {
                snprintf(tip, sizeof(tip), "Node N%d (%s, Parent N%u%s) — click to edit",
                         k, k_tis_full[tis], nd & 7u, ((nd >> 22u) & 1u) ? ", Mirrored" : "");
            } else {
                snprintf(tip, sizeof(tip), "Node N%d (Empty slot) — click then Add Node or pick a tissue", k);
            }
            set_tooltip_if_hovered(nr, tip);
        }
    }

    // 7 Tissue Type Pills (including Tissue 6: Brood / Egg Sac)
    static const char* const tis_tips[TREE_TISSUE_COUNT] = {
        "Muscle Fin: increases swim thrust, speed & maneuvering",
        "Digestive / Jaw: dual-mode grazing & actuated carnivorous bite yield",
        "Armor Plate: hardens carapace against bites (adds mass)",
        "Sensor Eye: expands vision range & sensory awareness",
        "Storage Sac: expands energy reserve & starvation buffer",
        "Venom Gland: adds toxic sting potency on bite & contact",
        "Brood / Egg Sac: invests energy into larger, tougher hatchlings (small = rapid drifting eggs)"
    };
    for (int t = 0; t < TREE_TISSUE_COUNT; t++) {
        Rect tr = L->btn_design_tis[t];
        int is_act = (active[sel] && (uint32_t)t == sel_tis);
        draw_pill_btn(cr, tr, k_tis_full[t], is_act,
                      pt_in(tr, g_ui.mouse_x, g_ui.mouse_y),
                      k_tis_col[t][0], k_tis_col[t][1], k_tis_col[t][2], 10.6);
        set_tooltip_if_hovered(tr, tis_tips[t]);
    }

    // Parent selector (< Par, Par >), Mirror: ON/OFF, Add Node, Prune Node
    char par_prev_lbl[20], par_next_lbl[20];
    if (sel == 0) {
        snprintf(par_prev_lbl, sizeof(par_prev_lbl), "< Root");
        snprintf(par_next_lbl, sizeof(par_next_lbl), "Root >");
    } else if (active[sel]) {
        snprintf(par_prev_lbl, sizeof(par_prev_lbl), "< Par %u", sel_par);
        snprintf(par_next_lbl, sizeof(par_next_lbl), "Par >");
    } else {
        snprintf(par_prev_lbl, sizeof(par_prev_lbl), "< Par");
        snprintf(par_next_lbl, sizeof(par_next_lbl), "Par >");
    }

    draw_pill_btn(cr, L->btn_design_par_prev, par_prev_lbl, 0,
                  pt_in(L->btn_design_par_prev, g_ui.mouse_x, g_ui.mouse_y),
                  0.34, 0.88, 1.00, 10.5);
    draw_pill_btn(cr, L->btn_design_par_next, par_next_lbl, 0,
                  pt_in(L->btn_design_par_next, g_ui.mouse_x, g_ui.mouse_y),
                  0.34, 0.88, 1.00, 10.5);
    set_tooltip_if_hovered(L->btn_design_par_prev, "Attach selected node to previous active parent (0..k-1)");
    set_tooltip_if_hovered(L->btn_design_par_next, "Attach selected node to next active parent (0..k-1)");

    const char* sym_lbl = (sel == 0) ? "Mirror: Root" : (sel_sym ? "Mirror: ON" : "Mirror: OFF");
    draw_pill_btn(cr, L->btn_design_sym, sym_lbl, (sel > 0 && active[sel] && sel_sym),
                  pt_in(L->btn_design_sym, g_ui.mouse_x, g_ui.mouse_y),
                  0.30, 0.92, 0.82, 10.5);
    set_tooltip_if_hovered(L->btn_design_sym, "Toggle bilateral symmetry (paired left/right limbs)");

    draw_pill_btn(cr, L->btn_design_add, "Add Node", 0,
                  pt_in(L->btn_design_add, g_ui.mouse_x, g_ui.mouse_y),
                  0.24, 0.94, 0.56, 10.5);
    draw_pill_btn(cr, L->btn_design_del, "Prune Node", 0,
                  pt_in(L->btn_design_del, g_ui.mouse_x, g_ui.mouse_y),
                  1.00, 0.38, 0.42, 10.5);
    set_tooltip_if_hovered(L->btn_design_add, "Add a new limb segment (up to 8 modular nodes)");
    set_tooltip_if_hovered(L->btn_design_del, "Remove selected limb node and any attached children");

    // 4 Draggable Sliders: Angle, Length, Radius, Diet
    double ang_deg = ((double)sel_aq - 32.0) * 5.625;
    double len_val = 0.18 + (double)sel_lq * 0.024;
    double rad_val = 0.09 + (double)sel_rq * 0.011;

    char v0[32], v1[32], v2[32], v3[32];
    if (sel == 0) snprintf(v0, sizeof(v0), "0 deg (root)");
    else          snprintf(v0, sizeof(v0), "%+.0f deg", ang_deg);
    snprintf(v1, sizeof(v1), "%.2f", len_val);
    snprintf(v2, sizeof(v2), "%.2f", rad_val);
    snprintf(v3, sizeof(v3), "%d%% Meat", (int)(g_ui.design_diet * 100.0f + 0.5f));

    draw_slider_bar(cr, L->design_slider[0], "Angle", v0,
                    (double)sel_aq / 63.0, 0.34, 0.88, 1.00,
                    g_ui.dragging_id == 10, (!active[sel] || sel == 0));
    draw_slider_bar(cr, L->design_slider[1], "Length", v1,
                    (double)sel_lq / 31.0, 0.24, 0.94, 0.68,
                    g_ui.dragging_id == 11, !active[sel]);
    draw_slider_bar(cr, L->design_slider[2], "Radius", v2,
                    (double)sel_rq / 31.0, 0.98, 0.78, 0.28,
                    g_ui.dragging_id == 12, !active[sel]);
    draw_slider_bar(cr, L->design_slider[3], "Diet (0% Plant -> 100% Meat)", v3,
                    (double)g_ui.design_diet, dr, dg, db,
                    g_ui.dragging_id == 13, 0);

    set_tooltip_if_hovered(L->design_slider[0], "Attachment angle relative to parent limb (-180 deg to +174 deg)");
    set_tooltip_if_hovered(L->design_slider[1], "Capsule length of the selected body segment");
    set_tooltip_if_hovered(L->design_slider[2], "Capsule thickness / radius of the selected body segment");
    set_tooltip_if_hovered(L->design_slider[3], "Trophic specialization: 0% Herbivore -> 50% Omnivore -> 100% Carnivore");

    // ---- LIFE-HISTORY & EVOLVABILITY GENES (3 Draggable Sliders: 4..6) ----
    double lh_div_y = L->design_slider[3].y + L->design_slider[3].h + 8.0;
    cairo_set_line_width(cr, 0.95);
    cairo_set_source_rgba(cr, 0.965, 0.788, 0.341, 0.24);
    cairo_move_to(cr, L->design_slider[4].x, lh_div_y);
    cairo_line_to(cr, L->design_slider[4].x + L->design_slider[4].w, lh_div_y);
    cairo_stroke(cr);

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.6);
    cairo_set_source_rgba(cr, 0.965, 0.788, 0.341, 0.96);
    cairo_move_to(cr, L->design_slider[4].x, L->design_slider[4].y - 7.0);
    cairo_show_text(cr, "LIFE-HISTORY & EVOLVABILITY GENES");

    float des_long = g_ui.des_longevity;
    if (des_long < 1.10f) des_long = 1.10f;
    if (des_long > 4.50f) des_long = 4.50f;
    float des_rmat = g_ui.des_repro_mat;
    if (des_rmat < 0.35f) des_rmat = 0.35f;
    if (des_rmat > 0.95f) des_rmat = 0.95f;
    float des_mutg = g_ui.des_mut_global;
    if (des_mutg < 0.15f) des_mutg = 0.15f;
    if (des_mutg > 3.50f) des_mutg = 3.50f;

    char v4[32], v5[32], v6[32];
    snprintf(v4, sizeof(v4), "%.2f\xc3\x97", (double)des_long);
    snprintf(v5, sizeof(v5), "%d%%",         (int)(des_rmat * 100.0f + 0.5f));
    snprintf(v6, sizeof(v6), "%.2f\xc3\x97", (double)des_mutg);

    draw_slider_bar(cr, L->design_slider[4], "Repair / Longevity", v4,
                    (double)((des_long - 1.10f) / (4.50f - 1.10f)),
                    0.965, 0.788, 0.341, g_ui.dragging_id == 14, 0);
    draw_slider_bar(cr, L->design_slider[5], "Puberty Gate", v5,
                    (double)((des_rmat - 0.35f) / (0.95f - 0.35f)),
                    0.239, 0.898, 0.627, g_ui.dragging_id == 15, 0);
    draw_slider_bar(cr, L->design_slider[6], "Global Mutability", v6,
                    (double)((des_mutg - 0.15f) / (3.50f - 0.15f)),
                    0.784, 0.486, 1.000, g_ui.dragging_id == 16, 0);

    set_tooltip_if_hovered(L->design_slider[4], "Somatic repair & longevity gene (1.10x - 4.50x): slows aging entropy & boosts N5 Heal yield");
    set_tooltip_if_hovered(L->design_slider[5], "Genetic puberty maturity gate (35% - 95%): minimum growth required before N4 Repro can fire");
    set_tooltip_if_hovered(L->design_slider[6], "Global evolvability / mutation rate multiplier (0.15x conservative proofreading - 3.50x hyper-mutator)");

    // Bottom Builder Actions
    draw_pill_btn(cr, L->btn_design_reset, "Reset Blueprint", 0,
                  pt_in(L->btn_design_reset, g_ui.mouse_x, g_ui.mouse_y),
                  0.66, 0.84, 0.98, 11.2);
    draw_pill_btn(cr, L->btn_design_spawn, "Release Pod (6) into Ocean", 1,
                  pt_in(L->btn_design_spawn, g_ui.mouse_x, g_ui.mouse_y),
                  0.24, 0.94, 0.64, 11.4);
    set_tooltip_if_hovered(L->btn_design_reset, "Reset blueprint to the 5-node starter swimmer");
    set_tooltip_if_hovered(L->btn_design_spawn, "Spawn a pod of 6 swimmers with this exact modular anatomy at camera center");

    // ---- RIGHT HALF: SQLITE SPECIMEN BANK / ZOO ----
    int32_t scnt = pelagic_db_specimen_count();
    if (scnt <= 0) {
        g_ui.zoo_sel_idx = 0;
    } else {
        if (g_ui.zoo_sel_idx < 0) g_ui.zoo_sel_idx = 0;
        if (g_ui.zoo_sel_idx >= scnt) g_ui.zoo_sel_idx = scnt - 1;
    }

    Rect zr = L->zoo_list_rect;
    rounded_rect(cr, zr.x, zr.y, zr.w, zr.h, 12.0);
    cairo_set_source_rgba(cr, 0.012, 0.032, 0.068, 0.80);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.34, 0.84, 1.00, 0.24);
    cairo_stroke(cr);

    char zhdr[64];
    snprintf(zhdr, sizeof(zhdr), "SQLITE SPECIMEN BANK / ZOO (%d)", scnt);
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.2);
    cairo_set_source_rgba(cr, 1.00, 0.80, 0.34, 0.96);
    cairo_move_to(cr, zr.x + 12.0, zr.y + 18.0);
    cairo_show_text(cr, zhdr);

    int vis_z = 1;
    double z_top_y = zr.y + 26.0;
    double z_pitch = 66.0;
    zoo_list_metrics(zr, scnt, &vis_z, &z_top_y, &z_pitch);
    g_zoo_scroll = clamp_scroll(g_zoo_scroll, scnt, vis_z);

    if (scnt <= 0) {
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 12.0);
        cairo_set_source_rgba(cr, 0.64, 0.78, 0.90, 0.82);
        cairo_move_to(cr, zr.x + 16.0, zr.y + 52.0);
        cairo_show_text(cr, "No specimens saved in the Zoo yet.");
        cairo_set_font_size(cr, 11.0);
        cairo_set_source_rgba(cr, 0.56, 0.72, 0.86, 0.75);
        cairo_move_to(cr, zr.x + 16.0, zr.y + 72.0);
        cairo_show_text(cr, "Select any swimmer in the ocean and click 'Save Zoo'");
        cairo_move_to(cr, zr.x + 16.0, zr.y + 88.0);
        cairo_show_text(cr, "in the Inspector to archive its body & CTRNN brain!");
    } else {
        int has_scroll = (scnt > vis_z);
        draw_scroll_controls(cr, zr, g_zoo_scroll, scnt, vis_z);

        cairo_save(cr);
        rounded_rect(cr, zr.x + 2.0, z_top_y - 2.0, zr.w - 4.0, zr.y + zr.h - z_top_y - 2.0, 8.0);
        cairo_clip(cr);

        for (int slot = 0; slot < vis_z && (g_zoo_scroll + slot) < scnt; slot++) {
            int idx = g_zoo_scroll + slot;
            const PelagicSpecimen* sp = pelagic_db_get_specimen_cached(idx);
            if (!sp) continue;

            Rect card = zoo_card_rect(zr, z_top_y, z_pitch, slot, has_scroll);
            int is_sel = (idx == g_ui.zoo_sel_idx);
            int hov = pt_in(card, g_ui.mouse_x, g_ui.mouse_y);

            rounded_rect(cr, card.x, card.y, card.w, card.h, 9.0);
            if (is_sel) {
                cairo_set_source_rgba(cr, 0.24, 0.86, 1.00, 0.18);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 1.3);
                cairo_set_source_rgba(cr, 0.34, 0.92, 1.00, 0.88);
                cairo_stroke(cr);
            } else if (hov) {
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.09);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 1.0);
                cairo_set_source_rgba(cr, 0.65, 0.90, 1.00, 0.36);
                cairo_stroke(cr);
            } else {
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.035);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 0.85);
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
                cairo_stroke(cr);
            }

            // Miniature modular anatomy icon
            draw_modular_body_cairo(cr, card.x + 34.0, card.y + card.h * 0.5,
                                    40.0, sp->body, sp->diet, sp->rgb, 0.98);

            int32_t stis[TREE_TISSUE_COUNT];
            int32_t ssegs = 0;
            pelagic_analyze_body(sp->body, stis, &ssegs);

            double tx = card.x + 70.0;
            char nm[64];
            if (sp->name[0] != '\0') snprintf(nm, sizeof(nm), "%s", sp->name);
            else                     snprintf(nm, sizeof(nm), "Specimen #%lld", (long long)sp->id);

            float sp_long = decode_specimen_longevity(sp->life_state);
            double name_max_x = card.x + card.w - 8.0;

            // Subtle badge pill when evolved CTRNN brain or custom longevity is stored
            if (sp->has_weights || sp->life_state != 0u) {
                char btxt[32];
                if (sp->has_weights) {
                    snprintf(btxt, sizeof(btxt), "Brain + %.1f\xc3\x97", (double)sp_long);
                } else {
                    snprintf(btxt, sizeof(btxt), "Long %.1f\xc3\x97", (double)sp_long);
                }
                cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
                cairo_set_font_size(cr, 8.6);
                cairo_text_extents_t bext;
                cairo_text_extents(cr, btxt, &bext);
                double bw = bext.width + (sp->has_weights ? 16.0 : 10.0);
                double bh = 16.0;
                double bx = card.x + card.w - bw - 7.0;
                double by = card.y + 8.0;
                if (bx > tx + 42.0) {
                    double br = sp->has_weights ? 0.784 : 0.965;
                    double bg = sp->has_weights ? 0.486 : 0.788;
                    double bb = sp->has_weights ? 1.000 : 0.341;
                    rounded_rect(cr, bx, by, bw, bh, 4.5);
                    cairo_set_source_rgba(cr, br, bg, bb, 0.17);
                    cairo_fill_preserve(cr);
                    cairo_set_line_width(cr, 0.8);
                    cairo_set_source_rgba(cr, br, bg, bb, 0.62);
                    cairo_stroke(cr);

                    double btx = bx + 5.0;
                    if (sp->has_weights) {
                        // Crisp vector neural spark dot
                        cairo_arc(cr, bx + 6.5, by + bh * 0.5, 2.3, 0.0, 2.0 * M_PI);
                        cairo_set_source_rgba(cr, 0.965, 0.788, 0.341, 0.98);
                        cairo_fill(cr);
                        btx = bx + 11.5;
                    }
                    cairo_set_source_rgba(cr, 0.92, 0.88, 1.00, 0.96);
                    cairo_move_to(cr, btx - bext.x_bearing, by + (bh - bext.height) * 0.5 - bext.y_bearing);
                    cairo_show_text(cr, btxt);
                    name_max_x = bx - 6.0;
                }
            }

            // Specimen name strictly clipped left of badge pill
            cairo_save(cr);
            cairo_rectangle(cr, tx - 1.0, card.y + 4.0, fmax(16.0, name_max_x - tx + 1.0), 22.0);
            cairo_clip(cr);
            cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 11.8);
            cairo_set_source_rgba(cr, is_sel ? 0.98 : 0.88, 0.96, 1.00, 0.96);
            cairo_move_to(cr, tx, card.y + 21.0);
            cairo_show_text(cr, nm);
            cairo_restore(cr);

            char meta[80];
            snprintf(meta, sizeof(meta), "Gen %d · Diet %.0f%% · %d Segs",
                     sp->gen, (double)(sp->diet * 100.0f), ssegs);
            cairo_save(cr);
            cairo_rectangle(cr, tx - 1.0, card.y + 26.0, fmax(16.0, card.x + card.w - tx - 6.0), 22.0);
            cairo_clip(cr);
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 10.0);
            cairo_set_source_rgba(cr, 0.68, 0.84, 0.94, 0.88);
            cairo_move_to(cr, tx, card.y + 40.0);
            cairo_show_text(cr, meta);
            cairo_restore(cr);

            if (hov) {
                char tip[156];
                if (sp->has_weights) {
                    snprintf(tip, sizeof(tip),
                             "Click to load '%s' into Designer (preserves CTRNN brain & %.2fx longevity)",
                             nm, (double)sp_long);
                } else {
                    snprintf(tip, sizeof(tip),
                             "Click to load '%s' into Designer (%.2fx longevity)",
                             nm, (double)sp_long);
                }
                set_tooltip_if_hovered(card, tip);
            }
        }
        cairo_restore(cr);
    }

    int has_sel_spec = (scnt > 0 && g_ui.zoo_sel_idx >= 0 && g_ui.zoo_sel_idx < scnt);
    draw_pill_btn(cr, L->btn_zoo_spawn, "Spawn Specimen", has_sel_spec,
                  pt_in(L->btn_zoo_spawn, g_ui.mouse_x, g_ui.mouse_y),
                  0.26, 0.90, 1.00, 11.2);
    draw_pill_btn(cr, L->btn_zoo_del, "Delete", 0,
                  pt_in(L->btn_zoo_del, g_ui.mouse_x, g_ui.mouse_y),
                  1.00, 0.36, 0.40, 11.2);
    set_tooltip_if_hovered(L->btn_zoo_spawn, "Spawn selected Zoo specimen (body + saved CTRNN brain) into the ocean");
    set_tooltip_if_hovered(L->btn_zoo_del,   "Permanently delete selected specimen from SQLite Zoo");
}

// =========================================================================
// 4. RUNS, FORKING & AUTO-MILESTONE MANAGER MODAL (`draw_runs_modal`)
// =========================================================================

static void runs_list_metrics(Rect list_r, int* out_vis, double* out_top_y, double* out_pitch) {
    double top_y = list_r.y + 28.0;
    double pitch = 56.0;
    int vis = (int)((list_r.y + list_r.h - top_y - 6.0) / pitch);
    if (vis < 1) vis = 1;
    if (out_vis)   *out_vis   = vis;
    if (out_top_y) *out_top_y = top_y;
    if (out_pitch) *out_pitch = pitch;
}

static void events_list_metrics(Rect list_r, int* out_vis, double* out_top_y, double* out_pitch) {
    double top_y = list_r.y + 28.0;
    double pitch = 48.0;
    int vis = (int)((list_r.y + list_r.h - top_y - 6.0) / pitch);
    if (vis < 1) vis = 1;
    if (out_vis)   *out_vis   = vis;
    if (out_top_y) *out_top_y = top_y;
    if (out_pitch) *out_pitch = pitch;
}

static Rect list_row_rect(Rect list_r, double top_y, double pitch, int slot, int has_scroll) {
    double pad_r = has_scroll ? 12.0 : 8.0;
    return (Rect){ list_r.x + 8.0, top_y + (double)slot * pitch, fmax(40.0, list_r.w - 8.0 - pad_r), pitch - 6.0 };
}

static void decode_world_cfg(uint32_t cfg, const char** out_size, const char** out_style) {
    uint32_t bcols  = cfg & 255u;
    uint32_t wstyle = (cfg >> 16u) & 15u;
    if (out_size) {
        if (bcols > 34u)       *out_size = "Mega 65k";
        else if (bcols >= 25u) *out_size = "Large 34k";
        else if (bcols >= 15u) *out_size = "Med 15k";
        else                   *out_size = "Small 3.8k";
    }
    if (out_style) {
        if (wstyle == 0u)      *out_style = "Archipelago";
        else if (wstyle == 1u) *out_style = "Atolls";
        else                   *out_style = "Open Sea";
    }
}

static void event_kind_style(int32_t kind, const char** out_lbl, double* r, double* g, double* b) {
    switch (kind) {
        case 1:  *out_lbl = "CARNIVORE";  *r = 1.00; *g = 0.36; *b = 0.40; break;
        case 2:  *out_lbl = "EXTINCTION"; *r = 1.00; *g = 0.50; *b = 0.24; break;
        case 3:  *out_lbl = "SPECIATION"; *r = 0.24; *g = 0.94; *b = 0.60; break;
        case 4:  *out_lbl = "GENERATION"; *r = 1.00; *g = 0.80; *b = 0.28; break;
        case 5:  *out_lbl = "BOOKMARK";   *r = 0.80; *g = 0.48; *b = 1.00; break;
        default: *out_lbl = "MILESTONE";  *r = 0.30; *g = 0.88; *b = 1.00; break;
    }
}

void draw_runs_modal(cairo_t* cr, const UiLayout* L) {
    if (!g_ui.show_runs) return;

    // Dimmed backdrop
    cairo_set_source_rgba(cr, 0.01, 0.025, 0.055, 0.64);
    cairo_rectangle(cr, 0.0, 0.0, (double)g_ui.width, (double)g_ui.height);
    cairo_fill(cr);

    draw_glass_panel(cr, L->runs_card, 16.0, 0.92);

    // Header
    double hx = L->runs_card.x + 20.0;
    double hy = L->runs_card.y + 32.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 17.5);
    cairo_set_source_rgba(cr, 1.00, 0.80, 0.30, 0.98);
    cairo_move_to(cr, hx, hy);
    cairo_show_text(cr, "SAVED OCEAN RUNS, FORKING & AUTO-MILESTONES");

    draw_pill_btn(cr, L->btn_runs_close, "Close", 0,
                  pt_in(L->btn_runs_close, g_ui.mouse_x, g_ui.mouse_y),
                  1.00, 0.42, 0.42, 11.5);
    set_tooltip_if_hovered(L->btn_runs_close, "Close Runs & Milestones Manager [O] or [Esc]");

    // ---- LEFT HALF: SAVED OCEAN RUNS ----
    Rect rl = L->runs_list_rect;
    rounded_rect(cr, rl.x, rl.y, rl.w, rl.h, 12.0);
    cairo_set_source_rgba(cr, 0.012, 0.032, 0.068, 0.80);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.32, 0.84, 1.00, 0.24);
    cairo_stroke(cr);

    int32_t rcnt = pelagic_db_run_count();
    char hdr[80];
    snprintf(hdr, sizeof(hdr), "SAVED OCEAN RUNS (%d) · Click to Switch", rcnt);
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.2);
    cairo_set_source_rgba(cr, 0.34, 0.90, 1.00, 0.96);
    cairo_move_to(cr, rl.x + 12.0, rl.y + 19.0);
    cairo_show_text(cr, hdr);

    int vis_r = 1;
    double r_top_y = rl.y + 28.0;
    double r_pitch = 56.0;
    runs_list_metrics(rl, &vis_r, &r_top_y, &r_pitch);
    g_runs_scroll = clamp_scroll(g_runs_scroll, rcnt, vis_r);

    if (rcnt <= 0) {
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 12.0);
        cairo_set_source_rgba(cr, 0.64, 0.78, 0.90, 0.82);
        cairo_move_to(cr, rl.x + 16.0, rl.y + 52.0);
        cairo_show_text(cr, "No saved ocean runs found in pelagic.db yet.");
    } else {
        int has_scroll = (rcnt > vis_r);
        draw_scroll_controls(cr, rl, g_runs_scroll, rcnt, vis_r);

        cairo_save(cr);
        rounded_rect(cr, rl.x + 2.0, r_top_y - 2.0, rl.w - 4.0, rl.y + rl.h - r_top_y - 2.0, 8.0);
        cairo_clip(cr);

        for (int slot = 0; slot < vis_r && (g_runs_scroll + slot) < rcnt; slot++) {
            int idx = g_runs_scroll + slot;
            const PelagicRunInfo* r = pelagic_db_get_run_cached(idx);
            if (!r) continue;

            Rect row = list_row_rect(rl, r_top_y, r_pitch, slot, has_scroll);
            int is_active = (r->id == g_ui.db_run_id);
            int hov = pt_in(row, g_ui.mouse_x, g_ui.mouse_y);

            rounded_rect(cr, row.x, row.y, row.w, row.h, 9.0);
            if (is_active) {
                cairo_set_source_rgba(cr, 0.22, 0.94, 0.66, 0.16);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 1.35);
                cairo_set_source_rgba(cr, 0.28, 0.96, 0.70, 0.88);
                cairo_stroke(cr);
            } else if (hov) {
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.09);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 1.0);
                cairo_set_source_rgba(cr, 0.64, 0.90, 1.00, 0.36);
                cairo_stroke(cr);
            } else {
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.035);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 0.85);
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
                cairo_stroke(cr);
            }

            const char* sz_s = "Med 15k";
            const char* st_s = "Archipelago";
            decode_world_cfg(r->world_cfg, &sz_s, &st_s);

            char line1[128];
            if (r->name[0] != '\0') {
                if (strstr(r->name, "·") != NULL) {
                    snprintf(line1, sizeof(line1), "#%lld · %s", (long long)r->id, r->name);
                } else {
                    snprintf(line1, sizeof(line1), "#%lld %s · %s %s",
                             (long long)r->id, r->name, sz_s, st_s);
                }
            } else {
                snprintf(line1, sizeof(line1), "Run #%lld · %s %s",
                         (long long)r->id, sz_s, st_s);
            }
            cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 11.8);
            cairo_set_source_rgba(cr, is_active ? 0.42 : 0.90, is_active ? 1.00 : 0.95,
                                  is_active ? 0.78 : 1.00, 0.96);
            cairo_move_to(cr, row.x + 12.0, row.y + 20.0);
            cairo_show_text(cr, line1);

            if (is_active) {
                double bw = 54.0;
                rounded_rect(cr, row.x + row.w - bw - 8.0, row.y + 6.0, bw, 17.0, 5.0);
                cairo_set_source_rgba(cr, 0.22, 0.94, 0.62, 0.25);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 0.9);
                cairo_set_source_rgba(cr, 0.28, 0.96, 0.68, 0.85);
                cairo_stroke(cr);
                cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
                cairo_set_font_size(cr, 9.2);
                cairo_set_source_rgba(cr, 0.48, 1.00, 0.78, 0.98);
                cairo_move_to(cr, row.x + row.w - bw + 2.0, row.y + 18.0);
                cairo_show_text(cr, "ACTIVE");
            }

            int tot_m = (int)(r->max_sim_min + 0.5f);
            if (tot_m < 0) tot_m = 0;
            int hrs = tot_m / 60;
            int mins = tot_m % 60;
            char line2[96];
            snprintf(line2, sizeof(line2), "Gen %d · Pop %d · %dh %02dm · %d snaps",
                     r->max_gen, r->last_pop, hrs, mins, r->snap_count);
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 10.2);
            cairo_set_source_rgba(cr, 0.68, 0.84, 0.94, 0.88);
            cairo_move_to(cr, row.x + 12.0, row.y + 39.0);
            cairo_show_text(cr, line2);

            if (hov) {
                char tip[128];
                if (is_active) snprintf(tip, sizeof(tip), "Currently active Run #%lld (click to reload latest snapshot)", (long long)r->id);
                else           snprintf(tip, sizeof(tip), "Click to switch to Run #%lld (%s %s)", (long long)r->id, sz_s, st_s);
                set_tooltip_if_hovered(row, tip);
            }
        }
        cairo_restore(cr);
    }

    // Bottom Run Actions
    draw_pill_btn(cr, L->btn_runs_fork, "Fork Current Snapshot", 1,
                  pt_in(L->btn_runs_fork, g_ui.mouse_x, g_ui.mouse_y),
                  1.00, 0.78, 0.28, 11.2);
    draw_pill_btn(cr, L->btn_runs_csv, "Export Census CSV", 0,
                  pt_in(L->btn_runs_csv, g_ui.mouse_x, g_ui.mouse_y),
                  0.28, 0.90, 1.00, 11.2);
    set_tooltip_if_hovered(L->btn_runs_fork, "Branch the current snapshot into a new independent evolutionary timeline");
    set_tooltip_if_hovered(L->btn_runs_csv,  "Export full trophic & trait census history of current run to CSV");

    // ---- RIGHT HALF: AUTO-MILESTONE EVENT LOG ----
    Rect el = L->events_list_rect;
    rounded_rect(cr, el.x, el.y, el.w, el.h, 12.0);
    cairo_set_source_rgba(cr, 0.012, 0.032, 0.068, 0.80);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.80, 0.56, 1.00, 0.24);
    cairo_stroke(cr);

    int32_t ecnt = pelagic_db_event_count();
    snprintf(hdr, sizeof(hdr), "AUTO-MILESTONE EVENT LOG (%d) · Click to Time-Travel", ecnt);
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.2);
    cairo_set_source_rgba(cr, 0.84, 0.58, 1.00, 0.96);
    cairo_move_to(cr, el.x + 12.0, el.y + 19.0);
    cairo_show_text(cr, hdr);

    int vis_e = 1;
    double e_top_y = el.y + 28.0;
    double e_pitch = 48.0;
    events_list_metrics(el, &vis_e, &e_top_y, &e_pitch);
    g_events_scroll = clamp_scroll(g_events_scroll, ecnt, vis_e);

    if (ecnt <= 0) {
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 12.0);
        cairo_set_source_rgba(cr, 0.64, 0.78, 0.90, 0.82);
        cairo_move_to(cr, el.x + 16.0, el.y + 52.0);
        cairo_show_text(cr, "No evolutionary milestones recorded yet.");
        cairo_set_font_size(cr, 11.0);
        cairo_set_source_rgba(cr, 0.56, 0.72, 0.86, 0.75);
        cairo_move_to(cr, el.x + 16.0, el.y + 72.0);
        cairo_show_text(cr, "First Carnivore, Armor, Venom, Gen milestones &");
        cairo_move_to(cr, el.x + 16.0, el.y + 88.0);
        cairo_show_text(cr, "Mass Extinctions auto-log here with snapshot links!");
    } else {
        int has_scroll = (ecnt > vis_e);
        draw_scroll_controls(cr, el, g_events_scroll, ecnt, vis_e);

        cairo_save(cr);
        rounded_rect(cr, el.x + 2.0, e_top_y - 2.0, el.w - 4.0, el.y + el.h - e_top_y - 2.0, 8.0);
        cairo_clip(cr);

        for (int slot = 0; slot < vis_e && (g_events_scroll + slot) < ecnt; slot++) {
            int idx = g_events_scroll + slot;
            const PelagicEventRow* ev = pelagic_db_get_event_cached(idx);
            if (!ev) continue;

            Rect row = list_row_rect(el, e_top_y, e_pitch, slot, has_scroll);
            int is_sel = (idx == g_ui.events_sel_idx);
            int hov = pt_in(row, g_ui.mouse_x, g_ui.mouse_y);
            int has_snap = (ev->snap_id > 0);

            const char* k_lbl = "MILESTONE";
            double kr = 0.30, kg = 0.88, kb = 1.00;
            event_kind_style(ev->kind, &k_lbl, &kr, &kg, &kb);

            rounded_rect(cr, row.x, row.y, row.w, row.h, 8.0);
            if (is_sel) {
                cairo_set_source_rgba(cr, kr, kg, kb, 0.16);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 1.2);
                cairo_set_source_rgba(cr, kr, kg, kb, 0.82);
                cairo_stroke(cr);
            } else if (hov) {
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.09);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 1.0);
                cairo_set_source_rgba(cr, kr, kg, kb, 0.45);
                cairo_stroke(cr);
            } else {
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.035);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 0.85);
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
                cairo_stroke(cr);
            }

            // Color-coded kind badge
            double badge_w = 74.0;
            rounded_rect(cr, row.x + 8.0, row.y + 6.0, badge_w, 16.0, 4.5);
            cairo_set_source_rgba(cr, kr, kg, kb, 0.22);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 0.85);
            cairo_set_source_rgba(cr, kr, kg, kb, 0.78);
            cairo_stroke(cr);

            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 8.8);
            cairo_set_source_rgba(cr, kr, kg, kb, 0.98);
            cairo_move_to(cr, row.x + 13.0, row.y + 17.0);
            cairo_show_text(cr, k_lbl);

            // Timestamp
            int tot_m = (int)ev->sim_min;
            int hrs = tot_m / 60;
            int mins = tot_m % 60;
            char tstr[32];
            if (hrs > 0) snprintf(tstr, sizeof(tstr), "t=%dh%02dm", hrs, mins);
            else         snprintf(tstr, sizeof(tstr), "t=%.1fm", (double)ev->sim_min);
            cairo_set_font_size(cr, 9.6);
            cairo_set_source_rgba(cr, 0.66, 0.82, 0.94, 0.86);
            cairo_move_to(cr, row.x + badge_w + 16.0, row.y + 17.0);
            cairo_show_text(cr, tstr);

            // Snapshot tag pill on top-right
            char stag[32];
            if (has_snap) snprintf(stag, sizeof(stag), "Snap #%lld >", (long long)ev->snap_id);
            else          snprintf(stag, sizeof(stag), "Log");
            double sw = has_snap ? 78.0 : 34.0;
            rounded_rect(cr, row.x + row.w - sw - 8.0, row.y + 5.0, sw, 17.0, 4.5);
            cairo_set_source_rgba(cr, has_snap ? 0.26 : 0.55, has_snap ? 0.88 : 0.65,
                                  has_snap ? 1.00 : 0.75, has_snap ? 0.18 : 0.10);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 0.85);
            cairo_set_source_rgba(cr, has_snap ? 0.34 : 0.55, has_snap ? 0.92 : 0.65,
                                  has_snap ? 1.00 : 0.75, has_snap ? 0.75 : 0.25);
            cairo_stroke(cr);
            cairo_set_font_size(cr, 9.0);
            cairo_set_source_rgba(cr, has_snap ? 0.68 : 0.60, has_snap ? 0.96 : 0.72,
                                  has_snap ? 1.00 : 0.82, 0.95);
            cairo_move_to(cr, row.x + row.w - sw - 2.0, row.y + 16.5);
            cairo_show_text(cr, stag);

            // Event title on second line
            cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 11.4);
            cairo_set_source_rgba(cr, 0.90, 0.96, 1.00, 0.95);
            cairo_move_to(cr, row.x + 10.0, row.y + 35.0);
            cairo_show_text(cr, ev->title);

            if (hov) {
                char tip[144];
                if (has_snap) {
                    snprintf(tip, sizeof(tip), "Click to time-travel directly to Snapshot #%lld (%s)",
                             (long long)ev->snap_id, ev->title);
                } else {
                    snprintf(tip, sizeof(tip), "Milestone logged at %s (no linked snapshot)", tstr);
                }
                set_tooltip_if_hovered(row, tip);
            }
        }
        cairo_restore(cr);
    }
}

// =========================================================================
// 5. START / SCENARIO SETUP MENU MODAL (`draw_start_menu_modal`)
// =========================================================================

static void start_runs_metrics(Rect list_r, int* out_vis, double* out_top_y, double* out_pitch) {
    double top_y = list_r.y + 28.0;
    double pitch = 68.0;
    int vis = (int)((list_r.y + list_r.h - top_y - 6.0) / pitch);
    if (vis < 1) vis = 1;
    if (out_vis)   *out_vis   = vis;
    if (out_top_y) *out_top_y = top_y;
    if (out_pitch) *out_pitch = pitch;
}

static void draw_launch_cta_btn(cairo_t* cr, Rect r, const char* label, int hovered) {
    double rad = fmin(10.0, r.h * 0.42);

    // Outer emerald-gold ambient aura
    rounded_rect(cr, r.x - 2.5, r.y - 2.5, r.w + 5.0, r.h + 5.0, rad + 2.5);
    cairo_pattern_t* glow = cairo_pattern_create_linear(r.x, r.y, r.x + r.w, r.y);
    cairo_pattern_add_color_stop_rgba(glow, 0.0, 0.16, 0.94, 0.66, hovered ? 0.34 : 0.20);
    cairo_pattern_add_color_stop_rgba(glow, 1.0, 1.00, 0.80, 0.24, hovered ? 0.34 : 0.20);
    cairo_set_source(cr, glow);
    cairo_fill(cr);
    cairo_pattern_destroy(glow);

    // Rich emerald-to-gold gradient fill
    rounded_rect(cr, r.x, r.y, r.w, r.h, rad);
    cairo_pattern_t* fill = cairo_pattern_create_linear(r.x, r.y, r.x + r.w, r.y + r.h * 0.35);
    if (hovered) {
        cairo_pattern_add_color_stop_rgba(fill, 0.0,  0.16, 0.86, 0.62, 0.96);
        cairo_pattern_add_color_stop_rgba(fill, 0.55, 0.34, 0.88, 0.52, 0.96);
        cairo_pattern_add_color_stop_rgba(fill, 1.0,  1.00, 0.82, 0.28, 0.98);
    } else {
        cairo_pattern_add_color_stop_rgba(fill, 0.0,  0.12, 0.72, 0.52, 0.90);
        cairo_pattern_add_color_stop_rgba(fill, 0.55, 0.26, 0.76, 0.46, 0.90);
        cairo_pattern_add_color_stop_rgba(fill, 1.0,  0.94, 0.72, 0.22, 0.92);
    }
    cairo_set_source(cr, fill);
    cairo_fill_preserve(cr);
    cairo_pattern_destroy(fill);

    // Specular highlight rim
    cairo_set_line_width(cr, hovered ? 1.6 : 1.25);
    cairo_pattern_t* rim = cairo_pattern_create_linear(r.x, r.y, r.x + r.w, r.y);
    cairo_pattern_add_color_stop_rgba(rim, 0.0, 0.54, 1.00, 0.84, 0.95);
    cairo_pattern_add_color_stop_rgba(rim, 1.0, 1.00, 0.92, 0.56, 0.95);
    cairo_set_source(cr, rim);
    cairo_stroke(cr);
    cairo_pattern_destroy(rim);

    // Bold crisp label with subtle contrast shadow
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 13.0);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, label, &ext);
    double tx = r.x + (r.w - ext.width) * 0.5 - ext.x_bearing;
    double ty = r.y + (r.h - ext.height) * 0.5 - ext.y_bearing;

    cairo_set_source_rgba(cr, 0.01, 0.05, 0.08, 0.58);
    cairo_move_to(cr, tx, ty + 1.0);
    cairo_show_text(cr, label);

    cairo_set_source_rgba(cr, 0.98, 1.00, 0.99, 0.99);
    cairo_move_to(cr, tx, ty);
    cairo_show_text(cr, label);
}

void draw_start_menu_modal(cairo_t* cr, const UiLayout* L) {
    if (!g_ui.show_start_menu) return;

    // Dim deep-ocean backdrop
    cairo_set_source_rgba(cr, 0.008, 0.024, 0.055, 0.72);
    cairo_rectangle(cr, 0.0, 0.0, (double)g_ui.width, (double)g_ui.height);
    cairo_fill(cr);

    draw_glass_panel(cr, L->start_card, 18.0, 0.94);

    // ---- HEADER ----
    double hx = L->start_card.x + 22.0;
    double hy = L->start_card.y + 29.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 17.2);
    cairo_set_source_rgba(cr, 0.34, 0.94, 0.92, 0.99);
    cairo_move_to(cr, hx, hy);
    cairo_show_text(cr, "PELAGIC — MAIN MENU & SCENARIO SETUP");

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.4);
    cairo_set_source_rgba(cr, 0.66, 0.84, 0.95, 0.90);
    cairo_move_to(cr, hx, hy + 18.0);
    cairo_show_text(cr, "Resume an evolving ocean or configure genesis, rules & biomes");

    draw_pill_btn(cr, L->btn_start_close, "Close", 0,
                  pt_in(L->btn_start_close, g_ui.mouse_x, g_ui.mouse_y),
                  1.00, 0.42, 0.42, 11.4);
    set_tooltip_if_hovered(L->btn_start_close, "Close Start Menu and return to ocean [Esc]");

    // Subtle header divider
    double hdiv_y = fmin(L->start_runs_rect.y - 8.0, L->start_card.y + 56.0);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.34, 0.86, 1.00, 0.16);
    cairo_move_to(cr, L->start_card.x + 18.0, hdiv_y);
    cairo_line_to(cr, L->start_card.x + L->start_card.w - 18.0, hdiv_y);
    cairo_stroke(cr);

    // ---- LEFT COLUMN: SAVED WORLDS ----
    Rect rl = L->start_runs_rect;
    rounded_rect(cr, rl.x, rl.y, rl.w, rl.h, 12.0);
    cairo_set_source_rgba(cr, 0.012, 0.032, 0.068, 0.82);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.32, 0.84, 1.00, 0.24);
    cairo_stroke(cr);

    int32_t rcnt = pelagic_db_run_count();
    if (rcnt <= 0) {
        g_ui.start_sel_run_idx = 0;
    } else {
        if (g_ui.start_sel_run_idx < 0) g_ui.start_sel_run_idx = 0;
        if (g_ui.start_sel_run_idx >= rcnt) g_ui.start_sel_run_idx = rcnt - 1;
    }

    char rhdr[80];
    snprintf(rhdr, sizeof(rhdr), "SAVED WORLDS (%d)", rcnt);
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.2);
    cairo_set_source_rgba(cr, 0.34, 0.90, 1.00, 0.96);
    cairo_move_to(cr, rl.x + 12.0, rl.y + 19.0);
    cairo_show_text(cr, rhdr);

    int vis_r = 1;
    double r_top_y = rl.y + 28.0;
    double r_pitch = 68.0;
    start_runs_metrics(rl, &vis_r, &r_top_y, &r_pitch);
    g_start_runs_scroll = clamp_scroll(g_start_runs_scroll, rcnt, vis_r);

    if (rcnt <= 0) {
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 12.0);
        cairo_set_source_rgba(cr, 0.64, 0.78, 0.90, 0.84);
        cairo_move_to(cr, rl.x + 16.0, rl.y + 56.0);
        cairo_show_text(cr, "No saved ocean worlds in pelagic.db yet.");
        cairo_set_font_size(cr, 11.0);
        cairo_set_source_rgba(cr, 0.54, 0.72, 0.86, 0.76);
        cairo_move_to(cr, rl.x + 16.0, rl.y + 76.0);
        cairo_show_text(cr, "Configure a scenario on the right and click");
        cairo_move_to(cr, rl.x + 16.0, rl.y + 92.0);
        cairo_show_text(cr, "Launch New Ocean to begin evolution!");
    } else {
        int has_scroll = (rcnt > vis_r);
        draw_scroll_controls(cr, rl, g_start_runs_scroll, rcnt, vis_r);

        cairo_save(cr);
        rounded_rect(cr, rl.x + 2.0, r_top_y - 2.0, rl.w - 4.0, rl.y + rl.h - r_top_y - 2.0, 8.0);
        cairo_clip(cr);

        for (int slot = 0; slot < vis_r && (g_start_runs_scroll + slot) < rcnt; slot++) {
            int idx = g_start_runs_scroll + slot;
            const PelagicRunInfo* r = pelagic_db_get_run_cached(idx);
            if (!r) continue;

            Rect row = list_row_rect(rl, r_top_y, r_pitch, slot, has_scroll);
            int is_sel    = (idx == g_ui.start_sel_run_idx);
            int is_active = (r->id == g_ui.db_run_id);
            int hov       = pt_in(row, g_ui.mouse_x, g_ui.mouse_y);

            rounded_rect(cr, row.x, row.y, row.w, row.h, 9.0);
            if (is_sel) {
                cairo_set_source_rgba(cr, 0.24, 0.88, 1.00, 0.18);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 1.35);
                cairo_set_source_rgba(cr, 0.34, 0.94, 1.00, 0.90);
                cairo_stroke(cr);
            } else if (hov) {
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.09);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 1.0);
                cairo_set_source_rgba(cr, 0.64, 0.90, 1.00, 0.38);
                cairo_stroke(cr);
            } else {
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.035);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 0.85);
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
                cairo_stroke(cr);
            }

            const char* sz_s = "Med 15.4k";
            const char* st_s = "Archipelago";
            decode_world_cfg(r->world_cfg, &sz_s, &st_s);

            // Line 1: Run #id + Lab-Notebook label (or World Size / Style fallback)
            char line1[128];
            if (r->name[0] != '\0') {
                if (strstr(r->name, "·") != NULL) {
                    snprintf(line1, sizeof(line1), "#%lld · %s", (long long)r->id, r->name);
                } else {
                    snprintf(line1, sizeof(line1), "Run #%lld · %s · %s %s",
                             (long long)r->id, r->name, sz_s, st_s);
                }
            } else {
                snprintf(line1, sizeof(line1), "Run #%lld · %s %s",
                         (long long)r->id, sz_s, st_s);
            }
            cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 11.6);
            cairo_set_source_rgba(cr, is_sel ? 0.98 : 0.88, 0.96, 1.00, 0.98);
            cairo_move_to(cr, row.x + 10.0, row.y + 17.5);
            cairo_show_text(cr, line1);

            if (is_active) {
                double bw = 50.0;
                rounded_rect(cr, row.x + row.w - bw - 8.0, row.y + 5.0, bw, 15.5, 4.5);
                cairo_set_source_rgba(cr, 0.22, 0.94, 0.62, 0.24);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 0.85);
                cairo_set_source_rgba(cr, 0.28, 0.96, 0.68, 0.85);
                cairo_stroke(cr);
                cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
                cairo_set_font_size(cr, 8.6);
                cairo_set_source_rgba(cr, 0.48, 1.00, 0.78, 0.98);
                cairo_move_to(cr, row.x + row.w - bw + 1.0, row.y + 16.0);
                cairo_show_text(cr, "ACTIVE");
            }

            // Line 2: Age (e.g. 4d 14h), Gen, Pop, snaps
            char age_buf[32];
            format_age_short(r->max_sim_min, age_buf, sizeof(age_buf));
            char line2[112];
            snprintf(line2, sizeof(line2), "%s · Gen %d · Pop %d · %d snaps",
                     age_buf, r->max_gen, r->last_pop, r->snap_count);
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 9.8);
            cairo_set_source_rgba(cr, 0.68, 0.84, 0.94, 0.88);
            cairo_move_to(cr, row.x + 10.0, row.y + 33.0);
            cairo_show_text(cr, line2);

            // Line 3: Crisp tiny Active Rule Badges from r->sim_flags
            double bx = row.x + 10.0;
            double by = row.y + 40.5;
            int any_badge = 0;
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 8.4);
            for (int f = 0; f < 9; f++) {
                if ((r->sim_flags & k_lab_flag_bits[f]) == 0u) continue;
                any_badge = 1;
                cairo_text_extents_t bext;
                cairo_text_extents(cr, k_run_badge_lbls[f], &bext);
                double bw = bext.width + 9.0;
                if (bx + bw > row.x + row.w - 8.0) break;

                rounded_rect(cr, bx, by, bw, 14.5, 3.8);
                cairo_set_source_rgba(cr, k_flag_col[f][0], k_flag_col[f][1], k_flag_col[f][2], 0.18);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 0.75);
                cairo_set_source_rgba(cr, k_flag_col[f][0], k_flag_col[f][1], k_flag_col[f][2], 0.68);
                cairo_stroke(cr);

                cairo_set_source_rgba(cr, k_flag_col[f][0], k_flag_col[f][1], k_flag_col[f][2], 0.98);
                cairo_move_to(cr, bx + (bw - bext.width) * 0.5 - bext.x_bearing, by + 10.5);
                cairo_show_text(cr, k_run_badge_lbls[f]);
                bx += bw + 4.0;
            }
            if (!any_badge) {
                cairo_set_source_rgba(cr, 0.56, 0.70, 0.82, 0.66);
                cairo_move_to(cr, bx, by + 10.5);
                cairo_show_text(cr, "Classic Rules");
            }

            if (hov) {
                char tip[144];
                snprintf(tip, sizeof(tip), "Select Run #%lld (%s %s · %s · Gen %d)",
                         (long long)r->id, sz_s, st_s, age_buf, r->max_gen);
                set_tooltip_if_hovered(row, tip);
            }
        }
        cairo_restore(cr);
    }

    int has_sel_run = (rcnt > 0 && g_ui.start_sel_run_idx >= 0 && g_ui.start_sel_run_idx < rcnt);
    draw_pill_btn(cr, L->btn_start_resume, "Resume Selected Ocean", has_sel_run,
                  pt_in(L->btn_start_resume, g_ui.mouse_x, g_ui.mouse_y),
                  0.24, 0.92, 0.74, 11.4);
    draw_pill_btn(cr, L->btn_start_delete, "Delete", 0,
                  pt_in(L->btn_start_delete, g_ui.mouse_x, g_ui.mouse_y),
                  1.00, 0.36, 0.40, 11.2);
    set_tooltip_if_hovered(L->btn_start_resume, "Load latest snapshot, phylogeny & rules from the selected ocean");
    set_tooltip_if_hovered(L->btn_start_delete, "Permanently delete the selected saved ocean from pelagic.db");

    // ---- RIGHT COLUMN: CREATE NEW OCEAN SCENARIO ----
    double rx0 = L->btn_start_wsize[0].x;
    double rx1 = fmax(L->btn_start_wsize[3].x + L->btn_start_wsize[3].w,
                      L->btn_start_wstyle[2].x + L->btn_start_wstyle[2].w);
    if (rx1 > rx0 + 40.0) {
        Rect rbox = {
            fmax(L->start_card.x + 12.0, rx0 - 12.0),
            rl.y,
            fmin(L->start_card.x + L->start_card.w - 12.0, rx1 + 12.0) - fmax(L->start_card.x + 12.0, rx0 - 12.0),
            fmax(120.0, (L->btn_start_launch.y + L->btn_start_launch.h + 10.0) - rl.y)
        };
        if (rbox.y + rbox.h > L->start_card.y + L->start_card.h - 10.0) {
            rbox.h = L->start_card.y + L->start_card.h - 10.0 - rbox.y;
        }
        rounded_rect(cr, rbox.x, rbox.y, rbox.w, rbox.h, 12.0);
        cairo_set_source_rgba(cr, 0.012, 0.032, 0.068, 0.62);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 1.0);
        cairo_set_source_rgba(cr, 0.28, 0.92, 0.76, 0.20);
        cairo_stroke(cr);
    }

    // World Size
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.6);
    cairo_set_source_rgba(cr, 0.34, 0.90, 1.00, 0.94);
    cairo_move_to(cr, L->btn_start_wsize[0].x, L->btn_start_wsize[0].y - 6.0);
    cairo_show_text(cr, "WORLD SIZE");

    static const char* const s_wsize_lbl[4] = { "Small 3.8k", "Med 15k", "Large 34k", "Mega 65k" };
    static const char* const s_wsize_tip[4] = {
        "Small Ocean (3,840 max swimmers — blazing-fast evolution & generations)",
        "Medium Ocean (15,360 max swimmers — balanced multi-species ecosystem)",
        "Large Ocean (34,560 max swimmers — vast archipelago & deep biodiversity)",
        "Mega (66,560 max swimmers — epic multi-biome archipelago)"
    };
    for (int i = 0; i < 4; i++) {
        draw_pill_btn(cr, L->btn_start_wsize[i], s_wsize_lbl[i], g_ui.next_world_size == i,
                      pt_in(L->btn_start_wsize[i], g_ui.mouse_x, g_ui.mouse_y),
                      0.28, 0.90, 1.00, 10.4);
        set_tooltip_if_hovered(L->btn_start_wsize[i], s_wsize_tip[i]);
    }

    // Map Topology
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.6);
    cairo_set_source_rgba(cr, 0.26, 0.94, 0.66, 0.94);
    cairo_move_to(cr, L->btn_start_wstyle[0].x, L->btn_start_wstyle[0].y - 6.0);
    cairo_show_text(cr, "MAP TOPOLOGY");

    static const char* const s_wstyle_lbl[3] = { "Archipelago", "Atolls", "Open Sea" };
    static const char* const s_wstyle_tip[3] = {
        "Archipelago: winding volcanic islands, coves & narrow channels driving speciation",
        "Atolls: ringed coral lagoons creating natural evolutionary refuges & bottlenecks",
        "Open Sea: wide pelagic expanse with sweeping gyres & hydrothermal oases"
    };
    for (int i = 0; i < 3; i++) {
        draw_pill_btn(cr, L->btn_start_wstyle[i], s_wstyle_lbl[i], g_ui.next_world_style == i,
                      pt_in(L->btn_start_wstyle[i], g_ui.mouse_x, g_ui.mouse_y),
                      0.24, 0.94, 0.64, 10.8);
        set_tooltip_if_hovered(L->btn_start_wstyle[i], s_wstyle_tip[i]);
    }

    // Genesis / Seeding Mode
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.6);
    cairo_set_source_rgba(cr, 1.00, 0.82, 0.34, 0.96);
    cairo_move_to(cr, L->btn_start_genesis[0].x, L->btn_start_genesis[0].y - 6.0);
    cairo_show_text(cr, "GENESIS / SEEDING MODE");

    static const char* const s_gen_lbl[3] = { "Single LUCA", "Random Soup", "Custom / Zoo" };
    static const char* const s_gen_tip[3] = {
        "Single LUCA: start from 1 barely-surviving common ancestor for a unified Tree of Life (defaults to 128)",
        "Random Soup: seed diverse randomized creatures across 6 primordial founders (defaults to 4096)",
        "Custom / Zoo: populate the new ocean from your Creature Designer blueprint or Zoo specimen"
    };
    static const char* const s_gen_desc[3] = {
        "Hand-tuned barely-surviving ancestor — 1 unified Tree of Life!",
        "N randomized creatures seeded across 6 diverse primordial founders.",
        "Seed the ocean directly from your Designer blueprint / Zoo specimen."
    };
    for (int i = 0; i < 3; i++) {
        draw_pill_btn(cr, L->btn_start_genesis[i], s_gen_lbl[i], g_ui.start_genesis == i,
                      pt_in(L->btn_start_genesis[i], g_ui.mouse_x, g_ui.mouse_y),
                      1.00, 0.80, 0.30, 10.8);
        set_tooltip_if_hovered(L->btn_start_genesis[i], s_gen_tip[i]);
    }

    int gidx = g_ui.start_genesis;
    if (gidx < 0 || gidx > 2) gidx = 0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.6);
    cairo_set_source_rgba(cr, 0.74, 0.89, 0.98, 0.90);
    cairo_move_to(cr, L->btn_start_genesis[0].x + 2.0,
                      L->btn_start_genesis[0].y + L->btn_start_genesis[0].h + 14.0);
    cairo_show_text(cr, s_gen_desc[gidx]);

    // Starter Population Slider
    int32_t spop = clamp_start_pop(g_ui.start_pop > 0 ? g_ui.start_pop : 128, g_ui.next_world_size);
    int32_t smax = start_pop_max_for_size(g_ui.next_world_size);
    double snorm = start_pop_to_slider(spop, g_ui.next_world_size);
    char slbl[64], svbuf[32];
    snprintf(slbl, sizeof(slbl), "Starter Population: %d creatures", spop);
    snprintf(svbuf, sizeof(svbuf), "32 .. %d", smax);
    draw_slider_bar(cr, L->start_pop_slider, slbl, svbuf, snorm,
                    0.30, 0.94, 0.78, g_ui.dragging_id == 21, 0);
    set_tooltip_if_hovered(L->start_pop_slider,
                           "Drag to set initial population seeded at t=0 (32 up to 60% of world cap)");

    // Optional Environment & Evolution Rules (3x3 grid of 9 toggle pills)
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.6);
    cairo_set_source_rgba(cr, 0.80, 0.64, 1.00, 0.96);
    cairo_move_to(cr, L->btn_start_flag[0].x, L->btn_start_flag[0].y - 6.0);
    cairo_show_text(cr, "OPTIONAL ENVIRONMENT & EVOLUTION RULES");

    for (int i = 0; i < 9; i++) {
        Rect fr = L->btn_start_flag[i];
        int on = (g_ui.start_sim_flags & k_start_flag_bits[i]) != 0u;
        draw_pill_btn(cr, fr, k_start_flag_lbls[i], on,
                      pt_in(fr, g_ui.mouse_x, g_ui.mouse_y),
                      k_flag_col[i][0], k_flag_col[i][1], k_flag_col[i][2], 10.4);
        set_tooltip_if_hovered(fr, k_start_flag_tips[i]);
    }

    // Primary CTA Button: Glowing Emerald-Gold "Launch New Ocean"
    draw_launch_cta_btn(cr, L->btn_start_launch, "Launch New Ocean",
                        pt_in(L->btn_start_launch, g_ui.mouse_x, g_ui.mouse_y));
    set_tooltip_if_hovered(L->btn_start_launch,
                           "Create & launch a brand-new SQLite ocean with your selected genesis, size & rules");
}

// =========================================================================
// 6. UPDATED HELP MODAL (`draw_help_modal`)
// =========================================================================

static void draw_help_row(cairo_t* cr, double x, double y, const char* key, const char* desc) {
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.0);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, key, &ext);
    double kw = fmax(42.0, ext.width + 12.0);
    rounded_rect(cr, x, y - 11.5, kw, 16.5, 4.5);
    cairo_set_source_rgba(cr, 0.24, 0.78, 1.0, 0.16);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.85);
    cairo_set_source_rgba(cr, 0.34, 0.86, 1.0, 0.45);
    cairo_stroke(cr);

    cairo_set_source_rgba(cr, 0.88, 0.97, 1.0, 0.98);
    cairo_move_to(cr, x + (kw - ext.width) * 0.5 - ext.x_bearing, y - 0.5);
    cairo_show_text(cr, key);

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgba(cr, 0.82, 0.90, 0.97, 0.94);
    cairo_move_to(cr, x + fmax(92.0, kw + 8.0), y - 0.5);
    cairo_show_text(cr, desc);
}

void draw_help_modal(cairo_t* cr, const UiLayout* L) {
    if (!g_ui.show_help) return;

    cairo_set_source_rgba(cr, 0.01, 0.03, 0.06, 0.56);
    cairo_rectangle(cr, 0.0, 0.0, (double)g_ui.width, (double)g_ui.height);
    cairo_fill(cr);

    draw_glass_panel(cr, L->help_card, 16.0, 0.91);

    double x0   = L->help_card.x + 26.0;
    double y0   = L->help_card.y + 30.0;
    double col2 = L->help_card.x + L->help_card.w * 0.508;

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 18.6);
    cairo_set_source_rgba(cr, 0.34, 0.92, 1.0, 0.98);
    cairo_move_to(cr, x0, y0);
    cairo_show_text(cr, "PELAGIC — Living Ocean Evolution Observatory 3.0");

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.2);
    cairo_set_source_rgba(cr, 0.66, 0.82, 0.94, 0.90);
    cairo_move_to(cr, x0, y0 + 19.0);
    cairo_show_text(cr, "16-Sense/9-Motor CTRNN (512 syn) · Acid & Chunk Digestion · Emergent Aging & Repair · Tree 3.0");

    // ---- LEFT COLUMN: CAMERA/SPEED/PANES + 8 GOD TOOLS + 16S/9M BIOLOGY ----
    double ly = y0 + 42.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.4);
    cairo_set_source_rgba(cr, 1.0, 0.80, 0.28, 0.98);
    cairo_move_to(cr, x0, ly);
    cairo_show_text(cr, "CAMERA, NAVIGATION & COLLAPSIBLE PANES");
    ly += 19.0;
    draw_help_row(cr, x0, ly, "WASD/Drag", "Pan ocean (WASD, L-Drag in Inspect, or R-Drag)");    ly += 19.0;
    draw_help_row(cr, x0, ly, "Wheel",     "Zoom smoothly (macro chase <-> full ocean)");        ly += 19.0;
    draw_help_row(cr, x0, ly, "F",         "Toggle smooth Follow-Cam on selected swimmer");      ly += 19.0;
    draw_help_row(cr, x0, ly, "Space / T", "Pause / Resume  |  Toggle 1x <-> Turbo speed");      ly += 19.0;
    draw_help_row(cr, x0, ly, "— / Expand","Per-pane — Minimize to corner pill & Expand view");  ly += 19.0;
    draw_help_row(cr, x0, ly, "F11 / F12", "Native Fullscreen  |  Save clean PNG Screenshot");   ly += 24.0;

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.4);
    cairo_set_source_rgba(cr, 0.26, 0.94, 0.60, 0.98);
    cairo_move_to(cr, x0, ly);
    cairo_show_text(cr, "INTERACTIVE GOD TOOLS (KEYS 1..8)");
    ly += 19.0;
    draw_help_row(cr, x0, ly, "1 Inspect", "Click swimmer/corpse to inspect & drag to pan");     ly += 19.0;
    draw_help_row(cr, x0, ly, "2 Stir",    "Stir Fluid — swirl currents, eddies & plumes");      ly += 19.0;
    draw_help_row(cr, x0, ly, "3 Algae",   "Brush Algae — paint lush phytoplankton blooms");     ly += 19.0;
    draw_help_row(cr, x0, ly, "4 Meat",    "Drop Meat — release blood & carrion plumes");        ly += 19.0;
    draw_help_row(cr, x0, ly, "5 Spawn",   "Spawn Spore — seed new swimmers into currents");     ly += 19.0;
    draw_help_row(cr, x0, ly, "6 Sculpt",  "Sculpt Land — LMB raises islands, RMB carves sea");  ly += 19.0;
    draw_help_row(cr, x0, ly, "7 Mutate",  "Mutagen Brush — induce rapid body/brain mutations"); ly += 19.0;
    draw_help_row(cr, x0, ly, "8 Grab",    "Grab & Transplant — pick up and relocate swimmers"); ly += 24.0;

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.3);
    cairo_set_source_rgba(cr, 0.98, 0.56, 0.74, 0.98);
    cairo_move_to(cr, x0, ly);
    cairo_show_text(cr, "16-SENSE / 9-MOTOR CTRNN (512 SYN) & DIGESTION");
    ly += 17.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.1);
    cairo_set_source_rgba(cr, 0.78, 0.90, 0.97, 0.94);
    cairo_move_to(cr, x0, ly);
    cairo_show_text(cr, "• 16 Senses: 8 ext (RGB, Prox, Flow, Enrg, Blood) + 8 intero/social");
    ly += 14.5;
    cairo_move_to(cr, x0, ly);
    cairo_show_text(cr, "  (Wear, Mat, Age, Sun, Phero, Gut, Chunk, Kin) -> 7 Hidden + 9 Motors.");
    ly += 16.5;
    cairo_move_to(cr, x0, ly);
    cairo_show_text(cr, "• N8 Acid & Bite-Size Digestion: Surface-area chunk digestion (Fine vs");
    ly += 14.5;
    cairo_move_to(cr, x0, ly);
    cairo_show_text(cr, "  Coarse) trades speed vs efficiency; high acid on empty gut causes ulcers.");
    ly += 16.5;
    cairo_move_to(cr, x0, ly);
    cairo_show_text(cr, "• Visual Biology & Repair: Visible wounds, cyan N5 Heal aura & embryo eggs;");
    ly += 14.5;
    cairo_move_to(cr, x0, ly);
    cairo_show_text(cr, "  Repair/Longevity gene (1.1x-4.5x) slows entropy & boosts heal yield.");

    // ---- RIGHT COLUMN: OBSERVATORY 3.0 MODALS + SQLITE + EVOLVABILITY ----
    double ry = y0 + 42.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.4);
    cairo_set_source_rgba(cr, 0.34, 0.90, 1.0, 0.98);
    cairo_move_to(cr, col2, ry);
    cairo_show_text(cr, "OBSERVATORY 3.0 PANELS & MODALS");
    ry += 19.0;
    draw_help_row(cr, col2, ry, "[Menu]",  "Start / Scenario Setup (LUCA, Rules, Biomes, Mega 65k)"); ry += 18.0;
    draw_help_row(cr, col2, ry, "Y",       "Top-Down Tree / Bibites Muller / Spindle / Food Web");  ry += 18.0;
    draw_help_row(cr, col2, ry, "Hall",    "Ocean Hall of Fame (Oldest, Apex, Fastest, Largest)");  ry += 18.0;
    draw_help_row(cr, col2, ry, "B",       "7-Tissue Creature Designer & SQLite Specimen Zoo");     ry += 18.0;
    draw_help_row(cr, col2, ry, "O",       "Saved Ocean Runs, Forking & Auto-Milestones");          ry += 18.0;
    draw_help_row(cr, col2, ry, "L",       "Ocean Lab (6 sliders, live rule flags & events)");      ry += 18.0;
    draw_help_row(cr, col2, ry, "N / G",   "Interactive Ocean Minimap  |  Evolution Charts");       ry += 18.0;
    draw_help_row(cr, col2, ry, "V",       "6 Overlays: Ocean, Trophic, Flow, Algae, Biomes, Scent"); ry += 18.0;
    draw_help_row(cr, col2, ry, "Brain",   "16S/9M Brain Probe — Reflexes, hover/pin synapses");     ry += 18.0;
    draw_help_row(cr, col2, ry, "Tab / P", "Pure Aquarium Mode (hide UI)  |  Hebbian Plasticity");  ry += 23.0;

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.4);
    cairo_set_source_rgba(cr, 0.78, 0.48, 1.0, 0.98);
    cairo_move_to(cr, col2, ry);
    cairo_show_text(cr, "SQLITE PERSISTENCE & TIME-TRAVEL (pelagic.db)");
    ry += 18.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.4);
    cairo_set_source_rgba(cr, 0.70, 0.84, 0.94, 0.90);
    cairo_move_to(cr, col2, ry);
    cairo_show_text(cr, "Persists runs, clades, rule flags, terrain & charts (--new resets)");
    ry += 15.0;
    cairo_move_to(cr, col2, ry);
    cairo_show_text(cr, "Auto-saves zstd snapshots + logs evolutionary milestone events");
    ry += 20.0;
    draw_help_row(cr, col2, ry, "F5",       "Bookmark snapshot now (never auto-pruned)");         ry += 18.5;
    draw_help_row(cr, col2, ry, "F9 / F10", "Rewind / Step forward through saved history");       ry += 18.5;
    draw_help_row(cr, col2, ry, "R",        "Start a New Ocean with selected Lab scenario");      ry += 18.5;
    draw_help_row(cr, col2, ry, "PNG",      "Export 2x high-res Tree / Muller / Spindle / Web");  ry += 24.0;

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.3);
    cairo_set_source_rgba(cr, 0.34, 0.96, 0.74, 0.98);
    cairo_move_to(cr, col2, ry);
    cairo_show_text(cr, "EVOLVABLE LIFE-HISTORY & MODULAR MUTABILITY");
    ry += 17.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.1);
    cairo_set_source_rgba(cr, 0.78, 0.90, 0.97, 0.94);
    cairo_move_to(cr, col2, ry);
    cairo_show_text(cr, "• Puberty & Growth: Genetic puberty gate (repro_mat_min) gates N4 Repro;");
    ry += 14.5;
    cairo_move_to(cr, col2, ry);
    cairo_show_text(cr, "  energy-conserving N6 Grow builds maturity; Brood scales egg incubation.");
    ry += 16.5;
    cairo_move_to(cr, col2, ry);
    cairo_show_text(cr, "• 5 Modular Mutability Genes: Global, Brain W, Brain Conn, Body Geom,");
    ry += 14.5;
    cairo_move_to(cr, col2, ry);
    cairo_show_text(cr, "  & Body Struct let lineages evolve their own evolvability tempo.");

    // Full-width 1-line Biology/Ecology note cleanly centered above the 7-tissue legend bar
    double eco_y = L->help_card.y + L->help_card.h - 95.0;
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.2);
    cairo_set_source_rgba(cr, 0.46, 0.96, 0.62, 0.96);
    cairo_move_to(cr, x0, eco_y);
    cairo_show_text(cr, "• Ecology & Mating: Corpse/Vent Nutrient Upwelling  ·  Mutual N4 Gamete-Share Mating  ·  Day/Night Caustics & Bioluminescence");

    // ---- BOTTOM 7-TISSUE FUNCTIONAL LEGEND BAR ----
    double bar_w = L->help_card.w - 52.0;
    double by = L->help_card.y + L->help_card.h - 54.0;
    rounded_rect(cr, x0, by - 16.0, bar_w, 32.0, 8.0);
    cairo_set_source_rgba(cr, 0.02, 0.05, 0.09, 0.70);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.9);
    cairo_set_source_rgba(cr, 0.34, 0.84, 1.0, 0.22);
    cairo_stroke(cr);

    static const char* const ltxt[TREE_TISSUE_COUNT] = {
        "Muscle Fin", "Digest/Jaw", "Armor Plate", "Sensor Eye",
        "Storage Sac", "Venom Gland", "Brood/Egg"
    };
    double step_x = (bar_w - 20.0) / (double)TREE_TISSUE_COUNT;
    for (int i = 0; i < TREE_TISSUE_COUNT; i++) {
        double lx = x0 + 13.0 + (double)i * step_x;
        cairo_arc(cr, lx, by, 4.4, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, k_tis_col[i][0], k_tis_col[i][1], k_tis_col[i][2], 0.96);
        cairo_fill(cr);
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 10.2);
        cairo_set_source_rgba(cr, 0.88, 0.95, 1.0, 0.94);
        cairo_move_to(cr, lx + 8.0, by + 3.6);
        cairo_show_text(cr, ltxt[i]);
    }

    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.6);
    cairo_set_source_rgba(cr, 1.0, 0.82, 0.32, 0.95);
    const char* foot = "Press [H], [Esc], or click outside to return to the Ocean";
    cairo_text_extents_t fext;
    cairo_text_extents(cr, foot, &fext);
    cairo_move_to(cr, L->help_card.x + (L->help_card.w - fext.width) * 0.5 - fext.x_bearing,
                      L->help_card.y + L->help_card.h - 13.0);
    cairo_show_text(cr, foot);
}

// =========================================================================
// 7. UNIFIED MODAL & LAB DRAWER MOUSE HANDLER (`handle_modals_mouse`)
// =========================================================================

int32_t handle_modals_mouse(
    const UiLayout* L, double mx, double my,
    uint32_t buttons, int left_click, int left_rel
) {
    // Active Lab slider drag (dragging_id 1..6)
    if (g_ui.dragging_id >= 1 && g_ui.dragging_id <= 6) {
        if ((buttons & 1u) == 0u || left_rel) {
            g_ui.dragging_id = -1;
            return UI_ACT_CONSUMED;
        }
        int si = g_ui.dragging_id - 1;
        double t = slider_t_from_x(L->lab_slider[si], mx);
        g_ui.lab_val[si] = LAB_MIN[si] + (float)t * (LAB_MAX[si] - LAB_MIN[si]);
        return UI_ACT_LAB_SLIDER;
    }

    // Active Creature Designer slider drag (dragging_id 10..16)
    if (g_ui.dragging_id >= 10 && g_ui.dragging_id <= 16) {
        if (!g_ui.show_designer || (buttons & 1u) == 0u || left_rel) {
            g_ui.dragging_id = -1;
            return UI_ACT_CONSUMED;
        }
        int si = g_ui.dragging_id - 10;
        double t = slider_t_from_x(L->design_slider[si], mx);
        apply_designer_slider(si, t);
        return UI_ACT_CONSUMED;
    }

    // Active Start Menu Starter Population slider drag (dragging_id 21)
    if (g_ui.dragging_id == 21) {
        if (!g_ui.show_start_menu || (buttons & 1u) == 0u || left_rel) {
            g_ui.dragging_id = -1;
            return UI_ACT_CONSUMED;
        }
        double t = slider_t_from_x(L->start_pop_slider, mx);
        g_ui.start_pop = start_pop_from_slider(t, g_ui.next_world_size);
        return UI_ACT_CONSUMED;
    }

    // 1. Help Modal (highest priority modal)
    if (g_ui.show_help) {
        if (left_click && !pt_in(L->help_card, mx, my)) return UI_ACT_TOGGLE_HELP;
        return UI_ACT_CONSUMED;
    }

    // 2. Start / Scenario Setup Menu Modal
    if (g_ui.show_start_menu) {
        if (left_click) {
            if (!pt_in(L->start_card, mx, my) || pt_in(L->btn_start_close, mx, my)) {
                return UI_ACT_TOGGLE_START;
            }

            // Left Column: Saved Worlds list & scroll controls
            int32_t rcnt = pelagic_db_run_count();
            if (rcnt > 0) {
                if (g_ui.start_sel_run_idx < 0) g_ui.start_sel_run_idx = 0;
                if (g_ui.start_sel_run_idx >= rcnt) g_ui.start_sel_run_idx = rcnt - 1;
            } else {
                g_ui.start_sel_run_idx = 0;
            }

            if (pt_in(L->start_runs_rect, mx, my) && rcnt > 0) {
                int vis_r = 1;
                double r_top_y = L->start_runs_rect.y + 28.0;
                double r_pitch = 68.0;
                start_runs_metrics(L->start_runs_rect, &vis_r, &r_top_y, &r_pitch);
                g_start_runs_scroll = clamp_scroll(g_start_runs_scroll, rcnt, vis_r);

                if (rcnt > vis_r) {
                    Rect r_up, r_dn;
                    list_scroll_btns(L->start_runs_rect, &r_up, &r_dn);
                    if (pt_in(r_up, mx, my)) {
                        g_start_runs_scroll = clamp_scroll(g_start_runs_scroll - 1, rcnt, vis_r);
                        return UI_ACT_CONSUMED;
                    }
                    if (pt_in(r_dn, mx, my)) {
                        g_start_runs_scroll = clamp_scroll(g_start_runs_scroll + 1, rcnt, vis_r);
                        return UI_ACT_CONSUMED;
                    }
                }

                int has_scroll = (rcnt > vis_r);
                for (int slot = 0; slot < vis_r && (g_start_runs_scroll + slot) < rcnt; slot++) {
                    Rect row = list_row_rect(L->start_runs_rect, r_top_y, r_pitch, slot, has_scroll);
                    if (pt_in(row, mx, my)) {
                        g_ui.start_sel_run_idx = g_start_runs_scroll + slot;
                        return UI_ACT_CONSUMED;
                    }
                }
            }

            if (pt_in(L->btn_start_resume, mx, my)) {
                if (rcnt > 0 && g_ui.start_sel_run_idx >= 0 && g_ui.start_sel_run_idx < rcnt) {
                    const PelagicRunInfo* r = pelagic_db_get_run_cached(g_ui.start_sel_run_idx);
                    if (r) {
                        g_ui.req_run_id = r->id;
                        return UI_ACT_START_RESUME;
                    }
                }
                return UI_ACT_CONSUMED;
            }
            if (pt_in(L->btn_start_delete, mx, my)) {
                if (rcnt > 0 && g_ui.start_sel_run_idx >= 0 && g_ui.start_sel_run_idx < rcnt) {
                    const PelagicRunInfo* r = pelagic_db_get_run_cached(g_ui.start_sel_run_idx);
                    if (r) {
                        g_ui.req_run_id = r->id;
                        return UI_ACT_START_DELETE;
                    }
                }
                return UI_ACT_CONSUMED;
            }

            // Right Column: World Size (4), Topology (3), Genesis (3), Starter Pop, Rules & Launch
            static const int32_t start_wsize_acts[4] = {
                UI_ACT_SET_WSIZE_0, UI_ACT_SET_WSIZE_1, UI_ACT_SET_WSIZE_2, UI_ACT_SET_WSIZE_3
            };
            for (int i = 0; i < 4; i++) {
                if (pt_in(L->btn_start_wsize[i], mx, my)) {
                    g_ui.next_world_size = i;
                    g_ui.start_pop = clamp_start_pop(g_ui.start_pop > 0 ? g_ui.start_pop : 128, i);
                    return start_wsize_acts[i];
                }
            }
            for (int i = 0; i < 3; i++) {
                if (pt_in(L->btn_start_wstyle[i], mx, my)) {
                    g_ui.next_world_style = i;
                    return UI_ACT_SET_WSTYLE_0 + i;
                }
                if (pt_in(L->btn_start_genesis[i], mx, my)) {
                    g_ui.start_genesis = i;
                    if (i == GENESIS_LUCA) {
                        g_ui.start_pop = clamp_start_pop(128, g_ui.next_world_size);
                    } else if (i == GENESIS_RANDOM_SOUP) {
                        g_ui.start_pop = clamp_start_pop(4096, g_ui.next_world_size);
                    } else {
                        g_ui.start_pop = clamp_start_pop(g_ui.start_pop > 0 ? g_ui.start_pop : 128, g_ui.next_world_size);
                    }
                    return UI_ACT_CONSUMED;
                }
            }

            if (pt_in(L->start_pop_slider, mx, my)) {
                g_ui.dragging_id = 21;
                double t = slider_t_from_x(L->start_pop_slider, mx);
                g_ui.start_pop = start_pop_from_slider(t, g_ui.next_world_size);
                return UI_ACT_CONSUMED;
            }

            for (int i = 0; i < 9; i++) {
                if (pt_in(L->btn_start_flag[i], mx, my)) {
                    g_ui.start_sim_flags ^= k_start_flag_bits[i];
                    return UI_ACT_CONSUMED;
                }
            }

            if (pt_in(L->btn_start_launch, mx, my)) {
                g_ui.start_pop = clamp_start_pop(g_ui.start_pop > 0 ? g_ui.start_pop : 128, g_ui.next_world_size);
                return UI_ACT_START_NEW;
            }
        }
        return UI_ACT_CONSUMED;
    }

    // 3. Modular Creature Designer & Specimen Zoo Modal
    if (g_ui.show_designer) {
        if (left_click) {
            if (!pt_in(L->design_card, mx, my) || pt_in(L->btn_design_close, mx, my)) {
                return UI_ACT_TOGGLE_DESIGNER;
            }
            if (pt_in(L->btn_design_reset, mx, my)) {
                init_designer_defaults();
                return UI_ACT_CONSUMED;
            }
            if (pt_in(L->btn_design_spawn, mx, my)) {
                return UI_ACT_DESIGNER_SPAWN;
            }
            for (int k = 0; k < 8; k++) {
                if (pt_in(L->btn_design_node[k], mx, my)) {
                    g_ui.design_sel_node = k;
                    return UI_ACT_CONSUMED;
                }
            }
            for (int t = 0; t < TREE_TISSUE_COUNT; t++) {
                if (pt_in(L->btn_design_tis[t], mx, my)) {
                    designer_set_tissue((uint32_t)t);
                    return UI_ACT_CONSUMED;
                }
            }
            if (pt_in(L->btn_design_par_prev, mx, my)) {
                designer_cycle_parent(-1);
                return UI_ACT_CONSUMED;
            }
            if (pt_in(L->btn_design_par_next, mx, my)) {
                designer_cycle_parent(+1);
                return UI_ACT_CONSUMED;
            }
            if (pt_in(L->btn_design_sym, mx, my)) {
                designer_toggle_sym();
                return UI_ACT_CONSUMED;
            }
            if (pt_in(L->btn_design_add, mx, my)) {
                designer_add_node();
                return UI_ACT_CONSUMED;
            }
            if (pt_in(L->btn_design_del, mx, my)) {
                designer_prune_node();
                return UI_ACT_CONSUMED;
            }
            for (int i = 0; i < 7; i++) {
                if (pt_in(L->design_slider[i], mx, my)) {
                    g_ui.dragging_id = 10 + i;
                    double t = slider_t_from_x(L->design_slider[i], mx);
                    apply_designer_slider(i, t);
                    return UI_ACT_CONSUMED;
                }
            }

            int32_t scnt = pelagic_db_specimen_count();
            if (pt_in(L->zoo_list_rect, mx, my) && scnt > 0) {
                int vis_z = 1;
                double z_top_y = L->zoo_list_rect.y + 26.0;
                double z_pitch = 66.0;
                zoo_list_metrics(L->zoo_list_rect, scnt, &vis_z, &z_top_y, &z_pitch);
                g_zoo_scroll = clamp_scroll(g_zoo_scroll, scnt, vis_z);

                if (scnt > vis_z) {
                    Rect r_up, r_dn;
                    list_scroll_btns(L->zoo_list_rect, &r_up, &r_dn);
                    if (pt_in(r_up, mx, my)) {
                        g_zoo_scroll = clamp_scroll(g_zoo_scroll - 1, scnt, vis_z);
                        return UI_ACT_CONSUMED;
                    }
                    if (pt_in(r_dn, mx, my)) {
                        g_zoo_scroll = clamp_scroll(g_zoo_scroll + 1, scnt, vis_z);
                        return UI_ACT_CONSUMED;
                    }
                }

                int has_scroll = (scnt > vis_z);
                for (int slot = 0; slot < vis_z && (g_zoo_scroll + slot) < scnt; slot++) {
                    Rect card = zoo_card_rect(L->zoo_list_rect, z_top_y, z_pitch, slot, has_scroll);
                    if (pt_in(card, mx, my)) {
                        int idx = g_zoo_scroll + slot;
                        g_ui.zoo_sel_idx = idx;
                        const PelagicSpecimen* sp = pelagic_db_get_specimen_cached(idx);
                        if (sp) {
                            memcpy(g_ui.design_body, sp->body, sizeof(g_ui.design_body));
                            g_ui.design_diet = sp->diet;
                            memcpy(g_ui.design_rgb, sp->rgb, sizeof(g_ui.design_rgb));
                            load_designer_life_from_genes(sp->life_state, sp->evo_gene);
                            g_ui.design_sel_node = 0;
                        }
                        return UI_ACT_CONSUMED;
                    }
                }
            }

            if (pt_in(L->btn_zoo_spawn, mx, my)) {
                if (scnt > 0 && g_ui.zoo_sel_idx >= 0 && g_ui.zoo_sel_idx < scnt) {
                    return UI_ACT_ZOO_SPAWN;
                }
                return UI_ACT_CONSUMED;
            }
            if (pt_in(L->btn_zoo_del, mx, my)) {
                if (scnt > 0 && g_ui.zoo_sel_idx >= 0 && g_ui.zoo_sel_idx < scnt) {
                    return UI_ACT_ZOO_DELETE;
                }
                return UI_ACT_CONSUMED;
            }
        }
        return UI_ACT_CONSUMED;
    }

    // 4. Runs, Forking & Auto-Milestones Modal
    if (g_ui.show_runs) {
        if (left_click) {
            if (!pt_in(L->runs_card, mx, my) || pt_in(L->btn_runs_close, mx, my)) {
                return UI_ACT_TOGGLE_RUNS;
            }
            if (pt_in(L->btn_runs_fork, mx, my)) return UI_ACT_RUN_FORK;
            if (pt_in(L->btn_runs_csv, mx, my))  return UI_ACT_RUN_EXPORT_CSV;

            // Left list: Saved Ocean Runs
            int32_t rcnt = pelagic_db_run_count();
            if (pt_in(L->runs_list_rect, mx, my) && rcnt > 0) {
                int vis_r = 1;
                double r_top_y = L->runs_list_rect.y + 28.0;
                double r_pitch = 56.0;
                runs_list_metrics(L->runs_list_rect, &vis_r, &r_top_y, &r_pitch);
                g_runs_scroll = clamp_scroll(g_runs_scroll, rcnt, vis_r);

                if (rcnt > vis_r) {
                    Rect r_up, r_dn;
                    list_scroll_btns(L->runs_list_rect, &r_up, &r_dn);
                    if (pt_in(r_up, mx, my)) {
                        g_runs_scroll = clamp_scroll(g_runs_scroll - 1, rcnt, vis_r);
                        return UI_ACT_CONSUMED;
                    }
                    if (pt_in(r_dn, mx, my)) {
                        g_runs_scroll = clamp_scroll(g_runs_scroll + 1, rcnt, vis_r);
                        return UI_ACT_CONSUMED;
                    }
                }

                int has_scroll = (rcnt > vis_r);
                for (int slot = 0; slot < vis_r && (g_runs_scroll + slot) < rcnt; slot++) {
                    Rect row = list_row_rect(L->runs_list_rect, r_top_y, r_pitch, slot, has_scroll);
                    if (pt_in(row, mx, my)) {
                        int idx = g_runs_scroll + slot;
                        const PelagicRunInfo* r = pelagic_db_get_run_cached(idx);
                        if (r) {
                            g_ui.runs_sel_idx = idx;
                            g_ui.req_run_id = r->id;
                            return UI_ACT_RUN_LOAD;
                        }
                        return UI_ACT_CONSUMED;
                    }
                }
            }

            // Right list: Auto-Milestone Event Log
            int32_t ecnt = pelagic_db_event_count();
            if (pt_in(L->events_list_rect, mx, my) && ecnt > 0) {
                int vis_e = 1;
                double e_top_y = L->events_list_rect.y + 28.0;
                double e_pitch = 48.0;
                events_list_metrics(L->events_list_rect, &vis_e, &e_top_y, &e_pitch);
                g_events_scroll = clamp_scroll(g_events_scroll, ecnt, vis_e);

                if (ecnt > vis_e) {
                    Rect r_up, r_dn;
                    list_scroll_btns(L->events_list_rect, &r_up, &r_dn);
                    if (pt_in(r_up, mx, my)) {
                        g_events_scroll = clamp_scroll(g_events_scroll - 1, ecnt, vis_e);
                        return UI_ACT_CONSUMED;
                    }
                    if (pt_in(r_dn, mx, my)) {
                        g_events_scroll = clamp_scroll(g_events_scroll + 1, ecnt, vis_e);
                        return UI_ACT_CONSUMED;
                    }
                }

                int has_scroll = (ecnt > vis_e);
                for (int slot = 0; slot < vis_e && (g_events_scroll + slot) < ecnt; slot++) {
                    Rect row = list_row_rect(L->events_list_rect, e_top_y, e_pitch, slot, has_scroll);
                    if (pt_in(row, mx, my)) {
                        int idx = g_events_scroll + slot;
                        const PelagicEventRow* ev = pelagic_db_get_event_cached(idx);
                        g_ui.events_sel_idx = idx;
                        if (ev && ev->snap_id > 0) {
                            g_ui.req_event_snap_id = ev->snap_id;
                            return UI_ACT_EVENT_JUMP;
                        }
                        return UI_ACT_CONSUMED;
                    }
                }
            }
        }
        return UI_ACT_CONSUMED;
    }

    // 5. Lab Settings Drawer (floating non-modal panel; ignored if Tree modal is open)
    if (g_ui.show_lab && !g_ui.show_tree && pt_in(L->lab_card, mx, my)) {
        if (g_ui.min_lab == 1) {
            if (left_click) g_ui.min_lab = 0;
            return UI_ACT_CONSUMED;
        }
        if (left_click) {
            if (L->btn_lab_min.w > 1.0 && pt_in(L->btn_lab_min, mx, my)) {
                g_ui.min_lab = 1;
                return UI_ACT_CONSUMED;
            }
            for (int i = 0; i < 6; i++) {
                if (pt_in(L->lab_slider[i], mx, my)) {
                    g_ui.dragging_id = 1 + i;
                    double t = slider_t_from_x(L->lab_slider[i], mx);
                    g_ui.lab_val[i] = LAB_MIN[i] + (float)t * (LAB_MAX[i] - LAB_MIN[i]);
                    return UI_ACT_LAB_SLIDER;
                }
            }
            for (int i = 0; i < 9; i++) {
                if (L->btn_lab_flag[i].w > 1.0 && pt_in(L->btn_lab_flag[i], mx, my)) {
                    g_ui.sim_flags ^= k_lab_flag_bits[i];
                    if (k_lab_flag_bits[i] == SIM_FLAG_PLASTICITY) {
                        g_ui.plasticity = (g_ui.sim_flags & SIM_FLAG_PLASTICITY) ? 1 : 0;
                    } else if (k_lab_flag_bits[i] == SIM_FLAG_ABIOGENESIS) {
                        g_ui.abiogenesis = (g_ui.sim_flags & SIM_FLAG_ABIOGENESIS) ? 1 : 0;
                    }
                    return UI_ACT_SIM_FLAG_CHANGED;
                }
            }
            if (pt_in(L->btn_vsync, mx, my))     return UI_ACT_CYCLE_VSYNC;
            if (pt_in(L->btn_caust, mx, my))     return UI_ACT_TOGGLE_CAUSTICS;
            if (L->btn_abio.w > 1.0 && pt_in(L->btn_abio, mx, my)) return UI_ACT_TOGGLE_ABIO;
            if (pt_in(L->btn_ev_bloom, mx, my))  return UI_ACT_EVENT_BLOOM;
            if (pt_in(L->btn_ev_cull, mx, my))   return UI_ACT_EVENT_CULL;
            if (pt_in(L->btn_ev_preds, mx, my))  return UI_ACT_EVENT_PREDS;
            if (pt_in(L->btn_ev_herbs, mx, my))  return UI_ACT_EVENT_HERBS;
            static const int32_t wsize_acts[4] = {
                UI_ACT_SET_WSIZE_0, UI_ACT_SET_WSIZE_1, UI_ACT_SET_WSIZE_2, UI_ACT_SET_WSIZE_3
            };
            for (int i = 0; i < 4; i++) {
                if (pt_in(L->btn_wsize[i], mx, my))  return wsize_acts[i];
            }
            for (int i = 0; i < 3; i++) {
                if (pt_in(L->btn_wstyle[i], mx, my)) return UI_ACT_SET_WSTYLE_0 + i;
            }
            if (pt_in(L->btn_lab_reset, mx, my)) return UI_ACT_RESET_LAB;
            if (pt_in(L->btn_new_ocean, mx, my)) return UI_ACT_NEW_OCEAN;
        }
        return UI_ACT_CONSUMED;
    }

    return UI_ACT_NONE;
}
