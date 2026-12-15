#ifndef PELAGIC_UI_INTERNAL_H
#define PELAGIC_UI_INTERNAL_H

#include <cairo/cairo.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pelagic_tree.h"
#include "pelagic_db.h"

#define UI_MAX_HISTORY 240
#define UI_HIST_STRIDE 8
#define MINIMAP_W      160
#define MINIMAP_H      96

// Action IDs returned by pelagic_ui_handle_mouse()
enum {
    UI_ACT_NONE            = 0,
    UI_ACT_CONSUMED        = 1,
    UI_ACT_TOGGLE_PAUSE    = 2,
    UI_ACT_SET_SPEED       = 3,
    UI_ACT_TOOL_1          = 4,  // 1 Inspect / Pan
    UI_ACT_TOOL_2          = 5,  // 2 Stir Fluid
    UI_ACT_TOOL_3          = 6,  // 3 Brush Algae
    UI_ACT_TOOL_4          = 7,  // 4 Drop Meat
    UI_ACT_TOOL_5          = 8,  // 5 Spawn Spore
    UI_ACT_OVERLAY_0       = 9,
    UI_ACT_OVERLAY_1       = 10,
    UI_ACT_OVERLAY_2       = 11,
    UI_ACT_OVERLAY_3       = 12,
    UI_ACT_TOGGLE_CHARTS   = 13,
    UI_ACT_TOGGLE_PLAST    = 14,
    UI_ACT_TOGGLE_HELP     = 15,
    UI_ACT_HIDE_UI         = 16,
    UI_ACT_BOOKMARK        = 17,
    UI_ACT_REWIND          = 18,
    UI_ACT_FORWARD         = 19,
    UI_ACT_TOGGLE_FOLLOW   = 20,
    UI_ACT_CLOSE_INSPECT   = 21,
    UI_ACT_TOGGLE_LAB      = 22,
    UI_ACT_LAB_SLIDER      = 23,
    UI_ACT_CYCLE_VSYNC     = 24,
    UI_ACT_TOGGLE_FULLSCR  = 25,
    UI_ACT_TOGGLE_CAUSTICS = 26,
    UI_ACT_EVENT_BLOOM     = 27,
    UI_ACT_EVENT_CULL      = 28,
    UI_ACT_EVENT_PREDS     = 29,
    UI_ACT_EVENT_HERBS     = 30,
    UI_ACT_RESET_LAB       = 31,
    UI_ACT_NEW_OCEAN       = 32,
    UI_ACT_TOGGLE_ABIO     = 33,
    UI_ACT_TOGGLE_TREE     = 34,
    UI_ACT_SET_WSIZE_0     = 35,
    UI_ACT_SET_WSIZE_1     = 36,
    UI_ACT_SET_WSIZE_2     = 37,
    UI_ACT_SET_WSTYLE_0    = 38,
    UI_ACT_SET_WSTYLE_1    = 39,
    UI_ACT_SET_WSTYLE_2    = 40,
    UI_ACT_LOCATE_CLADE    = 41,

    // Phase 8+ Observatory 2.0 Actions
    UI_ACT_TOOL_6          = 42, // 6 Sculpt Land (LMB=Raise, RMB=Carve)
    UI_ACT_TOOL_7          = 43, // 7 Mutagen Brush
    UI_ACT_TOOL_8          = 44, // 8 Grab & Transplant Creature
    UI_ACT_SPEED_PRESET_0  = 45, // 1x
    UI_ACT_SPEED_PRESET_1  = 46, // 10x
    UI_ACT_SPEED_PRESET_2  = 47, // 100x
    UI_ACT_SPEED_PRESET_3  = 48, // MAX (4500x)
    UI_ACT_MINIMAP_JUMP    = 49, // read pelagic_ui_minimap_norm_x/y()
    UI_ACT_HIGHLIGHT_CLADE = 50, // toggle ocean territory highlight for selected clade
    UI_ACT_OPEN_TREE_CLADE = 51, // Inspector -> open Tree of Life on selected creature's clade
    UI_ACT_INSPECT_CLONE   = 52, // Clone selected creature
    UI_ACT_INSPECT_MUTATE  = 53, // Mutate selected creature
    UI_ACT_INSPECT_FEED    = 54, // Feed selected creature
    UI_ACT_INSPECT_KILL    = 55, // Kill selected creature (into corpse)
    UI_ACT_INSPECT_SAVEZOO = 56, // Save selected creature to SQLite Specimen Bank!
    UI_ACT_TOGGLE_AUTOCHILD= 57, // Toggle Auto-Follow Offspring on death
    UI_ACT_TOGGLE_DESIGNER = 58, // Open/Close Modular Creature Designer modal
    UI_ACT_TOGGLE_RUNS     = 59, // Open/Close Runs & Milestones modal
    UI_ACT_DESIGNER_SPAWN  = 60, // Spawn designed creature pod at camera center
    UI_ACT_ZOO_SPAWN       = 61, // Spawn selected Zoo specimen at camera center
    UI_ACT_ZOO_DELETE      = 62, // Delete selected Zoo specimen
    UI_ACT_RUN_LOAD        = 63, // Switch to selected SQLite run
    UI_ACT_RUN_FORK        = 64, // Fork current snapshot into a new run
    UI_ACT_RUN_EXPORT_CSV  = 65, // Export census CSV
    UI_ACT_EVENT_JUMP      = 66, // Load snapshot for selected Milestone Event
    UI_ACT_TOGGLE_LEADERS  = 67, // Toggle Top-5 Species Leaderboard HUD
    UI_ACT_LEADER_LOCATE   = 68, // Click species in Leaderboard -> locate!
    UI_ACT_TOGGLE_MINIMAP  = 69, // Toggle Minimap HUD

    // Tree of Life 3.0 Actions
    UI_ACT_TREE_RESURRECT   = 70, // Load selected clade (living or extinct fossil!) into Designer & open [B]
    UI_ACT_TREE_SAVE_ZOO    = 71, // Save selected clade straight into SQLite Specimen Zoo

    // Pelagic 3.0 Start Menu, Collapsible Panes, Hall of Fame, Food Web & PNG Export
    UI_ACT_START_RESUME     = 72, // Resume selected saved run from Start Menu
    UI_ACT_START_NEW        = 73, // Create & launch new ocean with Start Menu genesis/rules config
    UI_ACT_START_DELETE     = 74, // Delete selected saved run from Start Menu
    UI_ACT_TOGGLE_START     = 75, // Open/Close Start / Scenario Setup Menu
    UI_ACT_TREE_EXPORT_PNG  = 76, // Export 2x high-res Tree / Muller / Spindle / Food Web PNG!
    UI_ACT_HALL_JUMP        = 77, // Jump Follow-Cam + Inspector to clicked Hall of Fame record holder!
    UI_ACT_SIM_FLAG_CHANGED = 78, // Live sim_flags toggle changed in Lab Drawer (read pelagic_ui_sim_flags())
    UI_ACT_TOGGLE_HALL      = 79, // Toggle Ocean Hall of Fame floating card

    // Wave 4 Actions: Extra GPU Overlays (Biomes & Scent) + Mega 65k World Size
    UI_ACT_OVERLAY_4        = 80, // Temp & Biomes heatmap overlay
    UI_ACT_OVERLAY_5        = 81, // Pheromones & Scent overlay
    UI_ACT_SET_WSIZE_3      = 82  // Mega 65k (40x26 = 1,040 tiles, 66,560 max swimmers!)
};

// Lab slider indices
enum {
    LAB_ALGAE_GROW = 0,
    LAB_MUT_RATE   = 1,
    LAB_UPKEEP     = 2,
    LAB_CURRENTS   = 3,
    LAB_PREDATION  = 4,
    LAB_BRUSH_SZ   = 5
};

static const float LAB_MIN[6] = { 0.20f, 0.25f, 0.30f, 0.00f, 0.00f, 0.02f };
static const float LAB_MAX[6] = { 3.00f, 4.00f, 2.50f, 2.50f, 2.00f, 0.18f };
static const float LAB_DEF[6] = { 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 0.065f };

typedef struct Rect {
    double x, y, w, h;
} Rect;

typedef struct UiLayout {
    Rect top_bar;
    Rect btn_menu, btn_lab, btn_tree, btn_design, btn_runs, btn_hall, btn_charts, btn_plast, btn_fullscr, btn_help, btn_hide;

    Rect dock;
    Rect btn_play;
    Rect slider_track;
    Rect btn_spd[4];
    Rect btn_tool[8];
    Rect btn_ov[6]; // Ocean, Trophic, Flow, Algae, Biomes, Scent
    Rect btn_f5, btn_f9, btn_f10;

    Rect lab_card;
    Rect btn_lab_min;
    Rect lab_slider[6];
    Rect btn_lab_flag[9]; // Day/Night, Climate, Biomes, Vents, Eggs, Plasticity, Abiogenesis, Nutrients, Mutual Mate
    Rect btn_vsync, btn_caust, btn_abio, btn_lab_reset, btn_new_ocean;
    Rect btn_ev_bloom, btn_ev_cull, btn_ev_preds, btn_ev_herbs;
    Rect btn_wsize[4], btn_wstyle[3];

    Rect charts_card;
    Rect btn_charts_min, btn_charts_max;
    Rect btn_chart_mode[2];  // 0=Trends, 1=Niche Atlas
    Rect btn_niche_axis[3];  // 0=Diet x Long, 1=Size x Puberty, 2=Long x Mut
    Rect minimap_card;
    Rect btn_minimap_min;
    Rect minimap_img;
    Rect leaders_card;
    Rect btn_leaders_min;
    Rect leader_row[5];
    Rect hall_card;
    Rect btn_hall_min;
    Rect hall_row[HALL_COUNT];

    Rect inspect_card;
    Rect btn_ins_min, btn_ins_max;
    Rect btn_follow, btn_close_ins, btn_autochild;
    Rect btn_ins_tree, btn_ins_zoo, btn_ins_clone, btn_ins_mut, btn_ins_feed, btn_ins_kill;

    Rect help_card;

    Rect tree_card;
    Rect tree_plot;
    Rect tree_side;
    Rect btn_tree_close, btn_tree_filter, btn_tree_sort, btn_tree_cmp, btn_tree_locate, btn_tree_hilite;
    Rect btn_tree_zoom_in, btn_tree_zoom_out, btn_tree_reset_view;
    // Tree of Life 3.0 + Food Web + PNG Export controls
    Rect btn_tree_view[4];     // 0=Top-Down Tree, 1=Muller Flow (Bibites), 2=Spindle Tree, 3=Food Web
    Rect btn_tree_export_png;  // Export 2x high-res PNG!
    Rect btn_tree_color;       // Color-By cycle (Species / Diet / Armor / Venom / Segs)
    Rect btn_tree_scale;       // Time scale toggle (Linear / Recent)
    Rect btn_tree_muller_norm; // Muller mode toggle (% Share / Pop)
    Rect btn_tree_resurrect;   // Load clade (or fossil!) into Designer [B]
    Rect btn_tree_zoo;         // Save clade straight to SQLite Specimen Zoo
    Rect btn_tree_morph_play;  // Play/Pause Ancestor-Chain evolution morph
    Rect tree_morph_track;     // Interactive morph scrubber track
    Rect tree_range_map;       // Mini 20x12 Species Biogeography Range Heatmap

    Rect design_card;
    Rect btn_design_close, btn_design_spawn, btn_design_reset;
    Rect btn_design_node[8];
    Rect btn_design_tis[TREE_TISSUE_COUNT];
    Rect btn_design_sym, btn_design_add, btn_design_del;
    Rect btn_design_par_prev, btn_design_par_next;
    Rect design_slider[7]; // angle, length, radius, diet, longevity, puberty gate, mutability
    Rect zoo_list_rect;
    Rect btn_zoo_spawn, btn_zoo_del;

    Rect runs_card;
    Rect btn_runs_close, btn_runs_fork, btn_runs_csv;
    Rect runs_list_rect;
    Rect events_list_rect;

    // Pelagic 3.0 Start / Scenario Setup Menu Modal
    Rect start_card;
    Rect btn_start_close;
    Rect start_runs_rect;
    Rect btn_start_resume, btn_start_delete;
    Rect btn_start_wsize[4], btn_start_wstyle[3];
    Rect btn_start_genesis[3]; // 0=Single LUCA, 1=Random Soup, 2=Custom/Zoo
    Rect start_pop_slider;     // Starter creature count slider
    Rect btn_start_flag[9];    // Day/Night, Climate, Biomes, Vents, Eggs, Plasticity, Abiogenesis, Nutrients, Mutual Mate
    Rect btn_start_launch;
} UiLayout;

typedef struct PelagicUiState {
    uint32_t fb_width;
    uint32_t fb_height;
    uint32_t ui_scale;
    uint32_t width;
    uint32_t height;
    cairo_surface_t* surface;
    cairo_t* cr;

    // Live simulation metrics
    int32_t fps;
    int32_t sim_x;
    float   speed_target_x;
    float   speed_norm;
    int32_t paused;
    float   sim_min;
    int32_t pop;
    int32_t herbs;
    int32_t omnis;
    int32_t carns;
    int32_t corpses;
    int32_t max_gen;
    float   avg_arm;
    float   avg_jaw;
    float   avg_tox;
    int32_t plasticity;
    int32_t abiogenesis;
    int32_t active_tool;
    int32_t overlay;
    int32_t show_charts;
    int32_t show_lab;
    int32_t show_tree;
    int32_t show_help;
    int32_t show_designer;
    int32_t show_runs;
    int32_t show_minimap;
    int32_t show_leaders;
    int32_t show_hall;
    int32_t show_start_menu;
    int32_t hide_ui;

    // Collapsible / Minimizable / Maximizable Pane States (Ocean-First UX!)
    int32_t min_charts;
    int32_t min_leaders;
    int32_t min_minimap;
    int32_t min_inspect;
    int32_t min_lab;
    int32_t min_hall;
    int32_t max_pane; // 0=none, 1=Charts fullscreen, 2=Inspector expanded
    int32_t chart_mode; // 0=Trends, 1=Niche Atlas (r-vs-K Scatterplot)
    int32_t niche_axes; // 0=Diet x Long, 1=Size x Puberty, 2=Long x Mut
    float   solar_winter_rem_min; // > 0.0f while Disaster Lab Solar Winter is active

    // Pelagic 3.0 Optional Rules & Start Menu Setup
    uint32_t sim_flags;         // Active SIM_FLAG_* bitmask (live-toggleable!)
    uint32_t start_sim_flags;   // Setup bitmask for New Ocean in Start Menu
    int32_t  start_genesis;     // GENESIS_LUCA / GENESIS_RANDOM_SOUP / GENESIS_CUSTOM_ZOO
    int32_t  start_pop;         // Starter organism count (64 .. max_pop)
    int32_t  start_sel_run_idx; // Selected saved run row in Start Menu
    int32_t  hall_clicked_cat;  // Clicked Hall of Fame category (0..5)
    float    env_sun_cyc;       // Live solar Day/Night phase [0..1] for Top Bar badge
    float    env_climate_val;   // Live Climate Era value [-1=Ice Age .. 0=Temperate .. +1=Bloom]
    int32_t follow_cam;
    int32_t auto_follow_child;
    int32_t vsync_mode;
    int32_t is_fullscreen;
    int32_t show_caustics;
    int32_t cur_world_size;
    int32_t cur_world_style;
    int32_t next_world_size;
    int32_t next_world_style;
    uint32_t world_cfg;
    int32_t highlight_clade_id;
    int64_t db_run_id;
    int64_t db_snap_id;
    int32_t db_snap_count;
    float   cam_zoom;
    float   cam_u;      // camera center normalized [0..1] for minimap viewport box
    float   cam_v;
    float   view_du;    // camera viewport width normalized [0..1]
    float   view_dv;
    float   brush_radius_px;
    float   mouse_dx;
    float   mouse_dy;
    uint64_t total_births;
    uint64_t total_bites;
    float   anim_time_s;

    // 6 Lab parameters
    float lab_val[6];

    // Selected creature state
    int32_t  has_selected;
    int32_t  sel_alive;
    int32_t  sel_global_id;
    uint32_t sel_uid;
    int32_t  sel_gen;
    int32_t  sel_lineage;
    float    sel_age_s;
    float    sel_size;
    float    sel_energy_frac;
    float    sel_plant_gut;
    float    sel_meat_gut;
    float    sel_diet;
    float    sel_arm;
    float    sel_jaw;
    float    sel_tox;
    float    sel_brain[16];
    uint32_t sel_body[8];
    uint32_t sel_weights[128];
    int32_t  sel_has_weights;
    float    sel_chunk_sz;      // 0.00 .. 1.00 (0=Fine chewed nibbles, 1=Coarse giant chunks)
    int32_t  sel_is_healing;    // 1 when N5 > 0 actively repairing wear
    int32_t  sel_has_life;
    float    sel_cur_mat;       // 0.25 .. 1.00 (Growth / Maturity)
    float    sel_wear;          // 0.00 .. 1.00 (Somatic Wear; Integrity = 1 - wear)
    float    sel_longevity;     // 1.10 .. 4.50 (Repair/Longevity gene multiplier)
    float    sel_repro_mat_min; // 0.35 .. 0.95 (Genetic puberty gate)
    float    sel_mut_global;    // 0.15 .. 3.50 (Global mutability gene)
    float    sel_mut_bw;        // 0.15 .. 3.00 (Brain Weight mutability)
    float    sel_mut_bc;        // 0.15 .. 3.00 (Brain Connection/Rewire mutability)
    float    sel_mut_bg;        // 0.15 .. 3.00 (Body Geometry/Trait mutability)
    float    sel_mut_bs;        // 0.15 .. 3.00 (Body Structure/Organ mutability)

    // Hover creature mini-tag
    int32_t hover_active;
    float   hover_sx;
    float   hover_sy;
    int32_t hover_gid;
    int32_t hover_clade;
    int32_t hover_gen;
    int32_t hover_alive;
    float   hover_diet;
    float   hover_energy;
    int32_t hover_segs;

    // Minimap pixel buffer (MINIMAP_W x MINIMAP_H ARGB32)
    uint32_t minimap_px[MINIMAP_W * MINIMAP_H];
    int32_t  minimap_ready;
    float    minimap_click_u;
    float    minimap_click_v;

    // Top-5 Leaderboard click state
    int32_t leader_clade_ids[5];
    int32_t leader_clicked_clade;

    // Tree of Life 3.0 interactive state (Top-Down Tree + Bibites Muller Flow + Spindle Tree)
    int32_t tree_sel_clade_id;
    int32_t tree_cmp_clade_id;  // 0=Auto (Parent/Founder), >0=Compare Any Two target clade (Shift-click / RMB)
    int32_t tree_filter_mode;   // 0=Living+Anc, 1=Major Fossils, 2=All Clades, 3=Carnivores
    int32_t tree_view_mode;     // 0=Top-Down Tree, 1=Muller Flow (Bibites), 2=Spindle Tree
    int32_t tree_color_mode;    // 0=Species, 1=Diet, 2=Armor, 3=Venom, 4=Complexity
    int32_t tree_time_scale;    // 0=Linear, 1=Recent Focus
    int32_t tree_muller_norm;   // 1=% Share (100% bar), 0=Absolute Pop
    int32_t tree_cmp_root;      // 0=vs Parent, 1=vs Root Founder
    int32_t tree_morph_playing; // 0/1 animated Ancestor-Chain morph playback
    float   tree_morph_t;       // [0..1] scrubber along Ancestor Chain
    double  tree_zoom;
    double  tree_pan_x;
    double  tree_pan_y;
    int32_t tree_dragging;
    double  tree_drag_start_x;
    double  tree_drag_start_y;
    double  tree_node_x[TREE_MAX_CLADES];
    double  tree_node_y[TREE_MAX_CLADES];
    int32_t tree_node_vis[TREE_MAX_CLADES];

    // Creature Designer & Specimen Zoo state
    uint32_t design_body[8];
    float    design_diet;
    float    design_rgb[3];
    float    des_longevity;    // 1.10 .. 4.50 (default 1.45f)
    float    des_repro_mat;    // 0.35 .. 0.95 (default 0.65f)
    float    des_mut_global;   // 0.15 .. 3.50 (default 1.00f)
    int32_t  design_sel_node;
    int32_t  zoo_sel_idx;

    // Runs & Events Manager state
    int32_t  runs_sel_idx;
    int32_t  events_sel_idx;
    int64_t  req_run_id;
    int64_t  req_event_snap_id;

    // Toast & Hover Tooltip
    char    toast[160];
    int32_t toast_active;
    char    tooltip[160];

    // Live evolution chart ring buffer
    float   history[UI_MAX_HISTORY * UI_HIST_STRIDE];
    int32_t hist_count;
    float   history_life[UI_MAX_HISTORY * 3];
    int32_t hist_life_count;

    // Pointer / slider drag state (-1=none, 0=speed, 1..6=lab, 10..16=designer sliders)
    float   mouse_x;
    float   mouse_y;
    int32_t dragging_id;
} PelagicUiState;

extern PelagicUiState g_ui;

// Shared drawing & geometry helpers (defined in pelagic_ui.c)
int    pt_in(Rect r, double mx, double my);
void   rounded_rect(cairo_t* cr, double x, double y, double w, double h, double r);
void   draw_glass_panel(cairo_t* cr, Rect r, double rad, double alpha);
void   draw_pill_btn(cairo_t* cr, Rect r, const char* label, int active, int hovered,
                     double cr_r, double cr_g, double cr_b, double font_sz);
void   draw_meter(cairo_t* cr, double x, double y, double w, const char* label, float frac,
                  double r, double g, double b);
void   set_tooltip_if_hovered(Rect r, const char* tip);
double slider_t_from_x(Rect r, double mx);
UiLayout compute_layout(double W, double H);

// Modular body blueprint & Inspector 2.0 (pelagic_ui_inspect.c)
void draw_modular_body_cairo(cairo_t* cr, double cx, double cy, double scale_px,
                             const uint32_t body8[8], float diet, const float rgb[3], double alpha);
void draw_modular_body_animated(cairo_t* cr, double cx, double cy, double scale_px,
                                const uint32_t body8[8], float diet, const float rgb[3], double alpha, float phase);
void draw_modular_body_diff(cairo_t* cr, double cx, double cy, double scale_px,
                            const uint32_t ref_body[8], const uint32_t cur_body[8],
                            float diet, const float rgb[3], double alpha, float phase);
void pelagic_ui_set_selected_life(
    float cur_mat, float wear, float longevity_mult, float repro_mat_min,
    float mut_global, float mut_bw, float mut_bc, float mut_bg, float mut_bs
);
void pelagic_ui_set_selected_digestion(float chunk_sz, int32_t is_healing);
void draw_inspector_card(cairo_t* cr, const UiLayout* L);
int32_t handle_inspector_mouse(const UiLayout* L, double mx, double my, int left_click);

// Tree of Life 3.0 + Food Web + 2x PNG Export (pelagic_ui_tree.c)
void draw_tree_modal(cairo_t* cr, const UiLayout* L);
int32_t handle_tree_mouse(const UiLayout* L, double mx, double my, uint32_t buttons, int left_click, int left_rel, float scroll_dy);
int32_t pelagic_ui_export_tree_png(const char* png_path);

// Lab Drawer, Start Menu, Designer, Zoo, Runs/Events & Help Modals (pelagic_ui_modals.c)
void init_designer_defaults(void);
void draw_start_menu_modal(cairo_t* cr, const UiLayout* L);
void pelagic_ui_load_designer_from_clade(int32_t clade_id);
void pelagic_ui_set_world_cfg(uint32_t world_cfg);
void pelagic_ui_set_tree_mode(int32_t view_mode, int32_t color_mode);
void pelagic_ui_set_sim_flags(uint32_t flags);
uint32_t pelagic_ui_sim_flags(void);
uint32_t pelagic_ui_start_sim_flags(void);
int32_t  pelagic_ui_start_genesis(void);
int32_t  pelagic_ui_start_pop(void);
int32_t  pelagic_ui_hall_clicked_cat(void);
void     pelagic_ui_set_show_start(int32_t show);
void     pelagic_ui_set_show_hall(int32_t show);
void     pelagic_ui_set_env_status(float sun_cyc, float climate_val);
void     pelagic_ui_set_winter_rem(float rem_min);
void     pelagic_ui_push_history_life(float avg_long, float avg_rmat, float avg_mutg);
void     pelagic_ui_load_history_life_buf(const float* buf3, int32_t count);
uint32_t pelagic_ui_designer_life_gene(void);
uint32_t pelagic_ui_designer_evo_gene(void);
void draw_lab_drawer(cairo_t* cr, const UiLayout* L);
void draw_designer_modal(cairo_t* cr, const UiLayout* L);
void draw_runs_modal(cairo_t* cr, const UiLayout* L);
void draw_help_modal(cairo_t* cr, const UiLayout* L);
int32_t handle_modals_mouse(const UiLayout* L, double mx, double my, uint32_t buttons, int left_click, int left_rel);

#endif
