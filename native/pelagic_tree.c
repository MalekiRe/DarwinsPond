// Pelagic Phylogeny 3.0 — Live Phylogenetic Tree of Life, Speciation Detector,
// Procedural Latin Binomial Naming, Synchronized 48-Slice Muller History,
// Medoid Representatives, 20x12 Biogeography Range Maps & Era Milestones
//
// Tracks real cladogenetic speciation directly from modular 8-node body trees + trophic traits:
//   - Packs 32-bit entity_uid & parent_uid into upper 8 bits of body8[0..7]
//   - Starts with crisp primordial founder clades (C1..C6) with procedural Latin binomials
//   - Continuously scans living swimmers to measure morphological + trait divergence from their
//     clade's founding ancestor (added/pruned limbs, tissue differentiation, diet shift, mass shift)
//   - When enough diverged mutants accumulate (real speciation!), mints a new daughter clade
//     recording its exact founding anatomy (`anc_body`) vs evolving descendant anatomy (`cur_body`)
//   - Exposes Top-K living leaderboard, full ancestor chains, DB export/import, and auto-milestones

#include "pelagic_tree.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static PelagicClade g_clades[TREE_MAX_CLADES];
static int32_t g_clade_count = 0;
static int32_t g_next_clade_id = 1;
static float   g_max_sim_min = 0.0f;

// Tree 3.0: Synchronized 48-slice population history & in-memory Era Milestones
static float          g_hist_times[TREE_HIST_SAMPLES];
static int32_t        g_hist_count = 0;
static PelagicTreeEra g_eras[TREE_MAX_ERAS];
static int32_t        g_era_count = 0;

// Static scratch buffers for 2-pass medoid + 20x12 biogeography update (avoids large stack frames)
static uint16_t g_range_acc[TREE_MAX_CLADES][TREE_RANGE_CELLS];
static int32_t  g_prev_pop[TREE_MAX_CLADES];
static int32_t  g_div_count[TREE_MAX_CLADES];
static float    g_best_div[TREE_MAX_CLADES];
static uint32_t g_best_div_gid[TREE_MAX_CLADES];
static float    g_sum_diet[TREE_MAX_CLADES];
static float    g_sum_mass[TREE_MAX_CLADES];
static float    g_sum_arm[TREE_MAX_CLADES];
static float    g_sum_jaw[TREE_MAX_CLADES];
static float    g_sum_tox[TREE_MAX_CLADES];
static float    g_sum_segs[TREE_MAX_CLADES];
static float    g_best_med_d2[TREE_MAX_CLADES];
static uint32_t g_best_med_gid[TREE_MAX_CLADES];
static float    g_best_egg_med_d2[TREE_MAX_CLADES];
static uint32_t g_best_egg_med_gid[TREE_MAX_CLADES];

// Pelagic 3.0: Live Food Web ("Who Eats Whom") & Ocean Hall of Fame state
#define FOODWEB_POOL_CAP 256
static PelagicFoodEdge   g_fw_edges[FOODWEB_POOL_CAP];
static int32_t           g_fw_count = 0;
static PelagicHallRecord g_hall[HALL_COUNT];
static PelagicNicheDot   g_niche_dots[NICHE_MAX_DOTS];
static int32_t           g_niche_dot_count = 0;

static inline uint16_t clamp_u16(int32_t v) {
    if (v <= 0) return 0u;
    if (v > 65535) return 65535u;
    return (uint16_t)v;
}

static void normalize_range_map(const uint16_t src[TREE_RANGE_CELLS], uint8_t dst[TREE_RANGE_CELLS]) {
    uint16_t max_c = 0u;
    for (int c = 0; c < TREE_RANGE_CELLS; c++) {
        if (src[c] > max_c) max_c = src[c];
    }
    if (max_c == 0u) return;
    for (int c = 0; c < TREE_RANGE_CELLS; c++) {
        uint16_t v = src[c];
        if (v == 0u) {
            dst[c] = 0u;
        } else {
            int scaled = (int)(((uint32_t)v * 255u + (uint32_t)(max_c / 2u)) / (uint32_t)max_c);
            if (scaled < 28) scaled = 28;
            if (scaled > 255) scaled = 255;
            dst[c] = (uint8_t)scaled;
        }
    }
}

static inline int range_cell_index(float wx, float wy, float ww, float wh) {
    int rx = (int)((wx / ww) * (float)TREE_RANGE_W);
    int ry = (int)((wy / wh) * (float)TREE_RANGE_H);
    if (rx < 0) rx = 0;
    if (rx >= TREE_RANGE_W) rx = TREE_RANGE_W - 1;
    if (ry < 0) ry = 0;
    if (ry >= TREE_RANGE_H) ry = TREE_RANGE_H - 1;
    return ry * TREE_RANGE_W + rx;
}

// =========================================================================
// Auto-Milestone Event Ring Queue (16 entries)
// =========================================================================
#define MILESTONE_QUEUE_CAP 16
#define MILESTONE_TITLE_MAX 96

typedef struct PelagicMilestone {
    int32_t kind;
    char    title[MILESTONE_TITLE_MAX];
} PelagicMilestone;

static PelagicMilestone g_ms_queue[MILESTONE_QUEUE_CAP];
static int32_t g_ms_head = 0;
static int32_t g_ms_tail = 0;
static int32_t g_ms_count = 0;

static int32_t g_ms_first_carnivore = 0;
static int32_t g_ms_first_armored = 0;
static int32_t g_ms_first_venomous = 0;
static int32_t g_ms_next_gen_idx = 0;
static int32_t g_ms_total_minted = 0;
static int32_t g_ms_peak_total_pop = 0;
static float   g_ms_last_extinct_min = -100.0f;

static const int32_t k_gen_thresholds[6] = { 100, 500, 1000, 2500, 5000, 10000 };

static void milestone_reset(void) {
    memset(g_ms_queue, 0, sizeof(g_ms_queue));
    g_ms_head = 0;
    g_ms_tail = 0;
    g_ms_count = 0;
    g_ms_first_carnivore = 0;
    g_ms_first_armored = 0;
    g_ms_first_venomous = 0;
    g_ms_next_gen_idx = 0;
    g_ms_total_minted = 0;
    g_ms_peak_total_pop = 0;
    g_ms_last_extinct_min = -100.0f;
}

static void milestone_push(float sim_min, int32_t kind, const char* title) {
    if (g_ms_count >= MILESTONE_QUEUE_CAP) {
        g_ms_head = (g_ms_head + 1) % MILESTONE_QUEUE_CAP;
        g_ms_count--;
    }
    PelagicMilestone* slot = &g_ms_queue[g_ms_tail];
    slot->kind = kind;
    snprintf(slot->title, sizeof(slot->title), "%s", title ? title : "");
    g_ms_tail = (g_ms_tail + 1) % MILESTONE_QUEUE_CAP;
    g_ms_count++;
    pelagic_tree_push_era(sim_min, kind, title);
}

static uint32_t pcg32(uint32_t v) {
    v = v * 747796405u + 2891336453u;
    uint32_t w = ((v >> ((v >> 28u) + 4u)) ^ v) * 277803737u;
    return (w >> 22u) ^ w;
}

static inline float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static inline uint32_t pack_node(uint32_t par, uint32_t tis, uint32_t aq, uint32_t lq, uint32_t rq, uint32_t sym, uint32_t jch) {
    return (par & 7u) | ((tis & 7u) << 3u) | ((aq & 63u) << 6u)
         | ((lq & 31u) << 12u) | ((rq & 31u) << 17u)
         | ((sym & 1u) << 22u) | ((jch & 1u) << 23u);
}

// =========================================================================
// Packed entity_uid & parent_uid in body8[0..7] upper 8 bits (bits 24..31)
// =========================================================================
uint32_t pelagic_body_get_uid(const uint32_t* body8) {
    if (!body8) return 0u;
    return ((body8[0] >> 24u) & 255u)
         | (((body8[1] >> 24u) & 255u) << 8u)
         | (((body8[2] >> 24u) & 255u) << 16u)
         | (((body8[3] >> 24u) & 255u) << 24u);
}

uint32_t pelagic_body_get_parent_uid(const uint32_t* body8) {
    if (!body8) return 0u;
    return ((body8[4] >> 24u) & 255u)
         | (((body8[5] >> 24u) & 255u) << 8u)
         | (((body8[6] >> 24u) & 255u) << 16u)
         | (((body8[7] >> 24u) & 255u) << 24u);
}

void pelagic_body_set_uids(uint32_t* body8, uint32_t uid, uint32_t parent_uid) {
    if (!body8) return;
    body8[0] = (body8[0] & 0x00FFFFFFu) | ((uid & 255u) << 24u);
    body8[1] = (body8[1] & 0x00FFFFFFu) | (((uid >> 8u) & 255u) << 24u);
    body8[2] = (body8[2] & 0x00FFFFFFu) | (((uid >> 16u) & 255u) << 24u);
    body8[3] = (body8[3] & 0x00FFFFFFu) | (((uid >> 24u) & 255u) << 24u);
    body8[4] = (body8[4] & 0x00FFFFFFu) | ((parent_uid & 255u) << 24u);
    body8[5] = (body8[5] & 0x00FFFFFFu) | (((parent_uid >> 8u) & 255u) << 24u);
    body8[6] = (body8[6] & 0x00FFFFFFu) | (((parent_uid >> 16u) & 255u) << 24u);
    body8[7] = (body8[7] & 0x00FFFFFFu) | (((parent_uid >> 24u) & 255u) << 24u);
}

// Bit-identical to GPU `ocean_terrain(wx, wy, world_cfg)` in `src/main.glorious`!
float pelagic_terrain_eval(float wx, float wy, uint32_t world_cfg) {
    uint32_t wstyle = (world_cfg >> 16u) & 15u;
    if (wstyle >= 2u) return -0.55f;
    uint32_t bcols = world_cfg & 255u;
    uint32_t brows = (world_cfg >> 8u) & 255u;
    uint32_t wseed = (world_cfg >> 20u) & 4095u;
    if (bcols == 0u || brows == 0u) return -0.55f;
    float fs = (bcols >= 25u) ? 3.0f : ((bcols >= 15u) ? 2.0f : 1.0f);
    float px = (wx / (float)(bcols * 32u)) * 6.2831853f;
    float py = (wy / (float)(brows * 32u)) * 6.2831853f;
    float fx = px * fs;
    float fy = py * fs;
    float s1 = (float)(wseed & 63u) * 0.0981747f;
    float s2 = (float)((wseed >> 6u) & 63u) * 0.0981747f;
    if (wstyle == 1u) {
        float dome = cosf(fx * 2.0f + s1) * cosf(fy + s2);
        float ring = 0.24f - fabsf(dome - 0.52f);
        float wob  = sinf(px * 5.0f + py * 4.0f - s1) * 0.055f;
        float pass_s = sinf(px * 3.0f + py * 2.0f + s2);
        float pass = fmaxf(0.0f, pass_s - 0.58f) * 0.85f;
        return clampf((ring + wob - pass) * 1.50f - 0.06f, -0.95f, 0.85f);
    } else {
        float h1 = sinf(px * (fs + 1.0f) + s1) * cosf(py * fs - s2);
        float h2 = sinf(px * (fs + 2.0f) - py * (fs + 1.0f) + s2 * 1.3f) * 0.62f;
        float h3 = cosf(px * (fs * 2.0f + 1.0f) + py * (fs + 2.0f) - s1 * 1.7f) * 0.38f;
        float h4 = sinf(px * (fs * 3.0f + 2.0f) - py * (fs * 2.0f + 1.0f) + s1 + s2) * 0.18f;
        float h5 = cosf(px - py * 2.0f + s1 * 0.7f) * 0.28f;
        float h  = h1 + h2 + h3 + h4 + h5;
        return clampf((h - 0.76f) * 0.62f, -0.95f, 0.90f);
    }
}

void pelagic_analyze_body(const uint32_t* body8, int32_t out_tissues[TREE_TISSUE_COUNT], int32_t* out_segs) {
    if (out_tissues) {
        for (int t = 0; t < TREE_TISSUE_COUNT; t++) out_tissues[t] = 0;
    }
    if (!body8) {
        if (out_segs) *out_segs = 0;
        return;
    }
    int32_t segs = 0;
    uint32_t act_mask = 1u;
    for (uint32_t k = 0u; k < 8u; k++) {
        uint32_t nd = body8[k];
        uint32_t par = nd & 7u;
        int is_act = (k == 0u) ? 1 : ((par < k) && (((act_mask >> par) & 1u) != 0u));
        if (is_act) {
            act_mask |= (1u << k);
            uint32_t tis = (nd >> 3u) & 7u;
            int32_t mult = (k > 0u && (((nd >> 22u) & 1u) != 0u)) ? 2 : 1;
            if (out_tissues && tis < (uint32_t)TREE_TISSUE_COUNT) out_tissues[tis] += mult;
            segs += mult;
        }
    }
    if (out_segs) *out_segs = segs;
}

// Seeds a neutral primordial modular 8-node body plan, packs deterministic UID,
// & strictly derives org24 stats [12,13,15,16,17] matching GPU `compute_body_stats_into_org`!
void pelagic_seed_body_plan(uint32_t* body8, float* org24, uint32_t seed) {
    if (!body8) return;
    uint32_t h = pcg32(seed);
    uint32_t r_tis  = ((h & 3u) == 0u) ? 1u : 4u; // Storage or Digestive core
    uint32_t l_tail = 12u + ((h >> 4u) & 11u);
    uint32_t r_tail = 6u + ((h >> 9u) & 7u);
    uint32_t r_head = 10u + ((h >> 13u) & 7u);
    uint32_t l_eye  = 5u + ((h >> 17u) & 7u);
    uint32_t a_eye  = 37u + ((h >> 21u) & 7u);

    body8[0] = pack_node(0u, r_tis, 32u, 10u, r_head, 0u, 0u);
    body8[1] = pack_node(0u, 0u,    0u,  l_tail, r_tail, 0u, 0u); // Muscle tail (-pi)
    body8[2] = pack_node(0u, 1u,    32u, 9u,  8u, 0u, 1u);        // Digestive mouth (0 rad)
    body8[3] = pack_node(0u, 3u,    a_eye, l_eye, 5u, 1u, 0u);    // Paired bilateral Sensor eyes
    if (((h >> 25u) & 1u) != 0u) {
        // Optional 5th starter lateral pectoral fin (symmetric Muscle pair)
        body8[4] = pack_node(0u, 0u, 46u + ((h >> 26u) & 7u), 9u + ((h >> 29u) & 3u), 4u, 1u, 1u);
    } else {
        body8[4] = pack_node(7u, 0u, 32u, 8u, 6u, 0u, 0u);
    }
    body8[5] = pack_node(7u, 0u, 32u, 8u, 6u, 0u, 0u);
    body8[6] = pack_node(7u, 0u, 32u, 8u, 6u, 0u, 0u);
    body8[7] = pack_node(7u, 0u, 32u, 8u, 6u, 0u, 0u);

    // Pack deterministic non-zero entity_uid and root parent_uid = 0 into upper 8 bits
    pelagic_body_set_uids(body8, h | 1u, 0u);

    if (!org24) return;

    // Strictly derive physical traits identical to GPU `compute_body_stats_into_org`!
    float tot_v = 0.0f, v_mus = 0.0f, v_dig = 0.0f, v_arm = 0.0f, v_sen = 0.0f, v_sto = 0.0f, v_ven = 0.0f;
    uint32_t act_mask = 1u;
    for (uint32_t k = 0u; k < 8u; k++) {
        uint32_t nd = body8[k];
        uint32_t par = nd & 7u;
        int is_act = (k == 0u) ? 1 : ((par < k) && (((act_mask >> par) & 1u) != 0u));
        if (is_act) {
            act_mask |= (1u << k);
            uint32_t tis = (nd >> 3u) & 7u;
            float len = 0.18f + (float)((nd >> 12u) & 31u) * 0.024f;
            float rad = 0.09f + (float)((nd >> 17u) & 31u) * 0.011f;
            float sym = (k > 0u && (((nd >> 22u) & 1u) != 0u)) ? 2.0f : 1.0f;
            float vol = len * rad * (rad + 0.12f) * sym;
            tot_v += vol;
            if (tis == 0u) v_mus += vol;
            else if (tis == 1u) v_dig += vol;
            else if (tis == 2u) v_arm += vol;
            else if (tis == 3u) v_sen += vol;
            else if (tis == 4u) v_sto += vol;
            else if (tis == 5u) v_ven += vol;
        }
    }
    org24[12] = clampf(0.38f + tot_v * 1.15f, 0.42f, 1.38f);
    org24[13] = clampf(0.18f + v_mus * 3.80f, 0.18f, 1.55f);
    org24[15] = clampf((v_arm / (tot_v + 0.05f)) * 1.85f, 0.0f, 1.0f);
    org24[16] = clampf(v_dig * 3.60f, 0.0f, 1.0f);
    org24[17] = clampf(v_ven * 4.20f, 0.0f, 1.0f);
    // Account cleanly for Sensor (subtle initial awareness glow) and Storage (initial energy reserve)
    // on living organisms without disturbing corpse/dead slots or GPU-derived stats [12,13,15,16,17].
    if (org24[11] > 0.0f) {
        if (v_sto > 0.0f && org24[6] > 0.0f) {
            org24[6] = clampf(org24[6] + v_sto * 0.40f, 0.50f, 2.20f);
        }
        if (v_sen > 0.0f) {
            org24[11] = clampf(org24[11] + v_sen * 0.15f, 0.50f, 1.0f);
        }
    }
}

// Hand-tuned minimalist 4-segment LUCA primordial ancestor (barely-surviving pure plant grazer)
void pelagic_seed_luca_body_plan(uint32_t* body8, float* org24, uint32_t seed) {
    if (!body8) return;
    uint32_t h = pcg32(seed);

    body8[0] = pack_node(0u, 1u, 32u,  8u, 9u, 0u, 0u); // Small Digestive core
    body8[1] = pack_node(0u, 0u,  0u, 13u, 5u, 0u, 0u); // Simple Muscle tail (-pi)
    body8[2] = pack_node(0u, 3u, 40u,  5u, 4u, 1u, 0u); // Tiny paired Sensor eyes
    body8[3] = pack_node(7u, 0u, 32u,  8u, 6u, 0u, 0u); // Inactive
    body8[4] = pack_node(7u, 0u, 32u,  8u, 6u, 0u, 0u); // Inactive
    body8[5] = pack_node(7u, 0u, 32u,  8u, 6u, 0u, 0u); // Inactive
    body8[6] = pack_node(7u, 0u, 32u,  8u, 6u, 0u, 0u); // Inactive
    body8[7] = pack_node(7u, 0u, 32u,  8u, 6u, 0u, 0u); // Inactive

    // Pack unique entity_uid (non-zero) and root parent_uid = 0
    pelagic_body_set_uids(body8, h | 1u, 0u);

    if (!org24) return;

    float tot_v = 0.0f, v_mus = 0.0f;
    uint32_t act_mask = 1u;
    for (uint32_t k = 0u; k < 8u; k++) {
        uint32_t nd = body8[k];
        uint32_t par = nd & 7u;
        int is_act = (k == 0u) ? 1 : ((par < k) && (((act_mask >> par) & 1u) != 0u));
        if (is_act) {
            act_mask |= (1u << k);
            uint32_t tis = (nd >> 3u) & 7u;
            float ang_rel = ((float)((nd >> 6u) & 63u) - 32.0f) * 0.098175f;
            float ca = cosf(ang_rel);
            float sa = fabsf(sinf(ang_rel));
            float len = 0.18f + (float)((nd >> 12u) & 31u) * 0.024f;
            float rad = 0.09f + (float)((nd >> 17u) & 31u) * 0.011f;
            float sym = (k > 0u && (((nd >> 22u) & 1u) != 0u)) ? 2.0f : 1.0f;
            float vol = len * rad * (rad + 0.12f) * sym;
            tot_v += vol;
            if (tis == 0u) {
                float rear_w = fmaxf(0.0f, -ca) * 0.65f + 0.70f;
                float lat_w  = sa * 0.35f;
                v_mus += vol * (rear_w + lat_w);
            }
        }
    }

    org24[12] = clampf(0.38f + tot_v * 1.15f, 0.42f, 1.38f); // mass
    org24[13] = clampf(0.18f + v_mus * 3.45f, 0.18f, 1.55f); // directional muscle thrust
    org24[14] = 0.08f; // pure plant grazer
    org24[15] = 0.0f;  // armor
    org24[16] = 0.08f; // jaw
    org24[17] = 0.0f;  // toxin

    // Gentle cyan-emerald primordial hue
    uint32_t hc = pcg32(h ^ 0x517CC1B7u);
    float vr = ((float)(hc & 255u) / 255.0f - 0.5f) * 0.06f;
    float vg = ((float)((hc >> 8u) & 255u) / 255.0f - 0.5f) * 0.06f;
    float vb = ((float)((hc >> 16u) & 255u) / 255.0f - 0.5f) * 0.06f;
    org24[18] = clampf(0.26f + vr, 0.18f, 0.36f);
    org24[19] = clampf(0.86f + vg, 0.76f, 0.94f);
    org24[20] = clampf(0.72f + vb, 0.62f, 0.82f);
}

// =========================================================================
// Procedural Latin Binomial Species Naming
// =========================================================================
static int sci_name_in_use(const PelagicClade* self, const char* candidate) {
    for (int i = 0; i < g_clade_count; i++) {
        if (&g_clades[i] == self || g_clades[i].id == self->id) continue;
        if (g_clades[i].sci_name[0] != '\0' && strcmp(g_clades[i].sci_name, candidate) == 0) {
            return 1;
        }
    }
    return 0;
}

void pelagic_clade_make_name(PelagicClade* c) {
    if (!c) return;

    int32_t tis[TREE_TISSUE_COUNT];
    int32_t segs = c->anc_segs;
    if (segs <= 0) {
        pelagic_analyze_body(c->anc_body, tis, &segs);
    } else {
        memcpy(tis, c->anc_tissues, sizeof(tis));
    }

    uint32_t id_u = (c->id > 0) ? (uint32_t)c->id : 1u;
    uint32_t h1 = pcg32(id_u * 2654435761u ^ ((uint32_t)c->parent_id * 40503u) ^ ((uint32_t)c->depth * 7919u));
    uint32_t h2 = pcg32(h1 ^ ((uint32_t)segs * 1597u) ^ ((uint32_t)c->spec_tag * 31337u));

    static const char* const k_venom_gen[5]   = { "Venomys", "Toxodon", "Viperis", "Scorpis", "Cnidara" };
    static const char* const k_armor_gen[5]   = { "Armora",  "Carapax", "Loricus", "Scutella", "Ostracon" };
    static const char* const k_brood_gen[5]   = { "Ovipara", "Broodis", "Ootheca", "Natalis",  "Embryon" };
    static const char* const k_hunter_gen[5]  = { "Raptora", "Carchara","Voracis", "Mordax",   "Denteon" };
    static const char* const k_swift_gen[5]   = { "Veloxis", "Thalassa","Dromaeus","Tachys",   "Remaea" };
    static const char* const k_sensor_gen[5]  = { "Oculis",  "Specula", "Opticon", "Vigilax",  "Lumena" };
    static const char* const k_storage_gen[5] = { "Globula", "Baleena", "Aurelia", "Vesica",   "Physala" };
    static const char* const k_grazer_gen[6]  = { "Pelagis", "Phyton",  "Ciliata", "Algaea",   "Plankta", "Necton" };
    static const char* const k_founder_gen[6] = { "Pelagis", "Phyton",  "Ciliata", "Algaea",   "Aurelia", "Thalassa" };

    const char* genus = NULL;
    if (c->depth == 0 && c->spec_tag == 0 && tis[5] == 0 && tis[2] == 0 && tis[6] == 0 && c->anc_diet < 0.50f) {
        genus = k_founder_gen[(id_u - 1u) % 6u];
    } else if (c->spec_tag == 8) {
        genus = k_brood_gen[h1 % 5u];
    } else if (tis[5] > 0 || c->anc_tox >= 0.14f || c->spec_tag == 3) {
        genus = k_venom_gen[h1 % 5u];
    } else if (tis[2] > 0 || c->anc_arm >= 0.16f || c->spec_tag == 2) {
        genus = k_armor_gen[h1 % 5u];
    } else if (tis[6] > 0) {
        genus = k_brood_gen[h1 % 5u];
    } else if (c->anc_diet >= 0.52f || tis[1] >= 3 || c->spec_tag == 4) {
        genus = k_hunter_gen[h1 % 5u];
    } else if (tis[0] >= 4 || c->spec_tag == 5) {
        genus = k_swift_gen[h1 % 5u];
    } else if (tis[3] >= 3 || c->spec_tag == 6) {
        genus = k_sensor_gen[h1 % 5u];
    } else if (tis[4] >= 2 || (tis[4] >= 1 && c->anc_mass >= 0.82f)) {
        genus = k_storage_gen[h1 % 5u];
    } else {
        genus = k_grazer_gen[h1 % 6u];
    }

    static const char* const k_ep_pred[4]  = { "vorax",   "ferox",    "rapax",    "mordax" };
    static const char* const k_ep_ven[4]   = { "spinosa", "aculea",   "noxia",    "stygia" };
    static const char* const k_ep_arm[4]   = { "lorica",  "cristata", "tecta",    "scutata" };
    static const char* const k_ep_brood[4] = { "fecunda", "ovata",    "ovipara",  "genita" };
    static const char* const k_ep_swift[4] = { "rapida",  "velox",    "bifin",    "celer" };
    static const char* const k_ep_octa[4]  = { "octa",    "ramosa",   "polyfin",  "multa" };
    static const char* const k_ep_large[4] = { "grandis", "magna",    "titan",    "pelagica" };
    static const char* const k_ep_small[4] = { "minuta",  "parva",    "gracilis", "nana" };
    static const char* const k_ep_tetra[4] = { "tetra",   "brevis",   "simplex",  "monos" };
    static const char* const k_ep_deep[4]  = { "abyssi",  "profunda", "ultima",   "nova" };
    static const char* const k_ep_reef[8]  = { "reefi",   "bifin",    "marina",   "viva",
                                               "aurea",   "caerula",  "lucida",   "viridis" };

    const char* epithet = NULL;
    if (c->depth == 0 && c->spec_tag == 0 && tis[5] == 0 && tis[2] == 0 && tis[6] == 0 && c->anc_diet < 0.50f) {
        static const char* const k_ep_founder[6] = { "reefi", "marina", "aurea", "caerula", "viridis", "lucida" };
        epithet = (segs >= 6 && (h2 & 1u) != 0u) ? "bifin" : k_ep_founder[(id_u - 1u) % 6u];
    } else if (c->spec_tag == 8) {
        epithet = k_ep_brood[h2 & 3u];
    } else if (c->anc_diet >= 0.55f) {
        epithet = k_ep_pred[h2 & 3u];
    } else if (tis[5] > 0 || c->anc_tox >= 0.14f) {
        epithet = k_ep_ven[h2 & 3u];
    } else if (tis[2] > 0 || c->anc_arm >= 0.16f) {
        epithet = k_ep_arm[h2 & 3u];
    } else if (tis[6] > 0) {
        epithet = k_ep_brood[h2 & 3u];
    } else if (tis[0] >= 4) {
        epithet = k_ep_swift[h2 & 3u];
    } else if (segs >= 8) {
        epithet = k_ep_octa[h2 & 3u];
    } else if (c->anc_mass >= 0.92f) {
        epithet = k_ep_large[h2 & 3u];
    } else if (c->anc_mass <= 0.48f) {
        epithet = k_ep_small[h2 & 3u];
    } else if (segs <= 4) {
        epithet = k_ep_tetra[h2 & 3u];
    } else if (c->depth >= 4) {
        epithet = k_ep_deep[h2 & 3u];
    } else {
        epithet = k_ep_reef[h2 & 7u];
    }

    char cand[36];
    snprintf(cand, sizeof(cand), "%s %s", genus, epithet);

    if (sci_name_in_use(c, cand)) {
        static const char* const k_fallback_ep[26] = {
            "vorax", "rapida", "bifin", "spinosa", "grandis", "minuta",
            "reefi", "abyssi", "octa", "tetra", "marina", "aurea",
            "viridis", "caerula", "pelagica", "profunda", "gracilis", "cristata",
            "lucida", "nova", "velox", "ferox", "simplex", "viva",
            "fecunda", "ovata"
        };
        int resolved = 0;
        for (uint32_t k = 0u; k < 26u; k++) {
            const char* ep2 = k_fallback_ep[(h2 + k) % 26u];
            snprintf(cand, sizeof(cand), "%s %s", genus, ep2);
            if (!sci_name_in_use(c, cand)) {
                resolved = 1;
                break;
            }
        }
        if (!resolved) {
            snprintf(cand, sizeof(cand), "%s %s-%d", genus, epithet, (int)c->id);
        }
    }

    snprintf(c->sci_name, sizeof(c->sci_name), "%s", cand);
}

static float compute_divergence(
    const PelagicClade* ref,
    const float* o,
    const uint32_t* b,
    const int32_t tis[TREE_TISSUE_COUNT],
    int32_t segs
) {
    float d_segs = fabsf((float)(segs - ref->anc_segs)) * 0.14f;
    float d_tis  = 0.0f;
    for (int t = 0; t < TREE_TISSUE_COUNT; t++) {
        d_tis += fabsf((float)(tis[t] - ref->anc_tissues[t])) * 0.11f;
    }
    float d_struct = 0.0f;
    for (int k = 0; k < 8; k++) {
        uint32_t p1 = ref->anc_body[k] & 7u;
        uint32_t p2 = b[k] & 7u;
        uint32_t t1 = (ref->anc_body[k] >> 3u) & 7u;
        uint32_t t2 = (b[k] >> 3u) & 7u;
        if ((p1 == 7u) != (p2 == 7u)) d_struct += 0.16f;
        else if (p1 != 7u && t1 != t2) d_struct += 0.14f;
        else if (p1 != 7u && p1 != p2) d_struct += 0.10f;
    }
    float d_diet = fabsf(o[14] - ref->anc_diet) * 0.95f;
    float d_mass = fabsf(o[12] - ref->anc_mass) * 0.65f;
    float d_col  = (fabsf(o[18] - ref->anc_rgb[0]) + fabsf(o[19] - ref->anc_rgb[1]) + fabsf(o[20] - ref->anc_rgb[2])) * 0.18f;
    return d_segs + d_tis + d_struct + d_diet + d_mass + d_col;
}

static int32_t classify_speciation_tag(const PelagicClade* par, const PelagicClade* child) {
    if (!par) return 0;
    if (child->anc_tissues[5] > par->anc_tissues[5] || child->anc_tox - par->anc_tox > 0.12f) return 3; // Venomous
    if (child->anc_tissues[2] > par->anc_tissues[2] || child->anc_arm - par->anc_arm > 0.12f) return 2; // Armored
    if (child->anc_tissues[6] > par->anc_tissues[6]) return 8; // Brood
    if (child->anc_diet - par->anc_diet > 0.16f || child->anc_tissues[1] > par->anc_tissues[1]) return 4; // Hunter
    if (child->anc_tissues[0] > par->anc_tissues[0] + 1) return 5; // Swift Fin
    if (child->anc_tissues[3] > par->anc_tissues[3]) return 6; // Sensor
    if (child->anc_segs > par->anc_segs) return 1; // New Limb
    return 7; // Morph Shift
}

static void compute_mut_badge(const PelagicClade* par, const PelagicClade* child, char out[20]) {
    const char* badge = "Morph";
    if (!par) {
        badge = "Founder";
    } else if (child->anc_tissues[5] > par->anc_tissues[5] || child->anc_tox - par->anc_tox > 0.12f) {
        badge = "+Venom";
    } else if (child->anc_tissues[2] > par->anc_tissues[2] || child->anc_arm - par->anc_arm > 0.12f) {
        badge = "+Armor";
    } else if (child->anc_tissues[6] > par->anc_tissues[6]) {
        badge = "+Brood";
    } else if (child->anc_diet - par->anc_diet > 0.15f || (child->anc_tissues[1] > par->anc_tissues[1] && child->anc_diet >= 0.48f)) {
        badge = "+Carn";
    } else if (par->anc_diet - child->anc_diet > 0.15f) {
        badge = "+Herb";
    } else if (child->anc_tissues[0] > par->anc_tissues[0]) {
        badge = "+Fin";
    } else if (child->anc_tissues[3] > par->anc_tissues[3]) {
        badge = "+Eye";
    } else if (child->anc_tissues[4] > par->anc_tissues[4]) {
        badge = "+Storage";
    } else if (child->anc_segs > par->anc_segs) {
        badge = "+Limb";
    } else if (child->anc_segs < par->anc_segs) {
        badge = "-Limb";
    }
    snprintf(out, 20, "%s", badge);
}

static int find_prunable_extinct_leaf(void) {
    int best_micro = -1;
    int32_t best_micro_peak = INT32_MAX;
    int best_micro_depth_pref = -1;
    float best_micro_span = 1e30f;

    int best_any = -1;
    int32_t best_any_peak = INT32_MAX;
    int best_any_depth_pref = -1;
    float best_any_span = 1e30f;

    for (int k = 0; k < g_clade_count; k++) {
        if (g_clades[k].live_pop > 0) continue;
        int32_t kid = g_clades[k].id;
        int has_child = 0;
        for (int m = 0; m < g_clade_count; m++) {
            if (m != k && g_clades[m].parent_id == kid) {
                has_child = 1;
                break;
            }
        }
        if (has_child) continue;

        int32_t pk = g_clades[k].peak_pop;
        int depth_pref = (g_clades[k].depth > 0) ? 1 : 0;
        float span = (g_clades[k].extinct_min >= g_clades[k].born_min)
                   ? (g_clades[k].extinct_min - g_clades[k].born_min)
                   : 0.0f;

        if (pk < 25) {
            if (best_micro < 0 ||
                pk < best_micro_peak ||
                (pk == best_micro_peak && depth_pref > best_micro_depth_pref) ||
                (pk == best_micro_peak && depth_pref == best_micro_depth_pref && span < best_micro_span)) {
                best_micro = k;
                best_micro_peak = pk;
                best_micro_depth_pref = depth_pref;
                best_micro_span = span;
            }
        }
        if (best_any < 0 ||
            pk < best_any_peak ||
            (pk == best_any_peak && depth_pref > best_any_depth_pref) ||
            (pk == best_any_peak && depth_pref == best_any_depth_pref && span < best_any_span)) {
            best_any = k;
            best_any_peak = pk;
            best_any_depth_pref = depth_pref;
            best_any_span = span;
        }
    }
    return (best_micro >= 0) ? best_micro : best_any;
}

static void compact_pop_history(void) {
    const int half = TREE_HIST_SAMPLES / 2;
    for (int k = 0; k < half; k++) {
        if (k > 0) {
            g_hist_times[k] = g_hist_times[2 * k + 1];
        }
        for (int i = 0; i < g_clade_count; i++) {
            uint16_t a = g_clades[i].pop_hist[2 * k];
            uint16_t b = g_clades[i].pop_hist[2 * k + 1];
            g_clades[i].pop_hist[k] = (a > b) ? a : b;
        }
    }
    for (int k = half; k < TREE_HIST_SAMPLES; k++) {
        g_hist_times[k] = 0.0f;
        for (int i = 0; i < g_clade_count; i++) {
            g_clades[i].pop_hist[k] = 0u;
        }
    }
    g_hist_count = half;
}

static void init_clade_from_specimen(
    PelagicClade* c, int32_t id, int32_t parent_id, int32_t depth, float born_min,
    const float* o, const uint32_t* b, float wx, float wy
) {
    memset(c, 0, sizeof(*c));
    c->id = id;
    c->parent_id = parent_id;
    c->depth = depth;
    c->born_min = born_min;
    c->extinct_min = -1.0f;
    c->extinct_cause = EXTINCT_CAUSE_NONE;
    c->live_pop = 1;
    c->peak_pop = 1;
    c->max_gen = (int32_t)o[21];
    c->sample_wx = wx;
    c->sample_wy = wy;

    memcpy(c->anc_body, b, sizeof(uint32_t) * 8);
    c->anc_diet = o[14];
    c->anc_mass = o[12];
    c->anc_arm  = o[15];
    c->anc_jaw  = o[16];
    c->anc_tox  = o[17];
    c->anc_rgb[0] = o[18]; c->anc_rgb[1] = o[19]; c->anc_rgb[2] = o[20];
    c->anc_gen = (int32_t)o[21];
    pelagic_analyze_body(b, c->anc_tissues, &c->anc_segs);

    memcpy(c->cur_body, c->anc_body, sizeof(uint32_t) * 8);
    c->cur_diet = c->anc_diet;
    c->cur_mass = c->anc_mass;
    c->cur_arm  = c->anc_arm;
    c->cur_jaw  = c->anc_jaw;
    c->cur_tox  = c->anc_tox;
    c->cur_rgb[0] = c->anc_rgb[0]; c->cur_rgb[1] = c->anc_rgb[1]; c->cur_rgb[2] = c->anc_rgb[2];
    memcpy(c->cur_tissues, c->anc_tissues, sizeof(c->cur_tissues));
    c->cur_segs = c->anc_segs;
}

static int find_clade_idx_by_id(int32_t id) {
    for (int i = 0; i < g_clade_count; i++) {
        if (g_clades[i].id == id) return i;
    }
    return -1;
}

int32_t pelagic_tree_reset(const float* org_buf, const uint32_t* body_buf, uint32_t num_basins, uint32_t bcols) {
    memset(g_clades, 0, sizeof(g_clades));
    g_clade_count = 0;
    g_next_clade_id = 1;
    g_max_sim_min = 0.0f;
    memset(g_hist_times, 0, sizeof(g_hist_times));
    g_hist_count = 1;
    g_hist_times[0] = 0.0f;
    milestone_reset();
    pelagic_tree_clear_eras();
    pelagic_foodweb_reset();
    pelagic_hall_reset();
    if (!org_buf || !body_buf || num_basins == 0u || bcols == 0u) return 0;

    uint32_t brows = num_basins / bcols;
    if (brows == 0u) brows = 1u;
    float ww = (float)(bcols * 32u);
    float wh = (float)(brows * 32u);
    memset(g_range_acc, 0, sizeof(g_range_acc));

    uint32_t total = num_basins * 64u;
    for (uint32_t gid = 0u; gid < total; gid++) {
        const float* o = org_buf + (size_t)gid * 24u;
        if (o[11] <= 0.0f) continue;
        int32_t cid = (int32_t)(o[23] + 0.5f);
        if (cid <= 0) cid = 1;
        int idx = find_clade_idx_by_id(cid);
        uint32_t bi = gid >> 6u;
        float wx = (float)((bi % bcols) * 32u) + o[0];
        float wy = (float)((bi / bcols) * 32u) + o[1];
        if (idx < 0) {
            if (g_clade_count >= TREE_MAX_CLADES) continue;
            idx = g_clade_count;
            PelagicClade* fc = &g_clades[idx];
            init_clade_from_specimen(fc, cid, 0, 0, 0.0f, o, body_buf + (size_t)gid * 8u, wx, wy);
            fc->spec_tag = 0;
            compute_mut_badge(NULL, fc, fc->mut_badge);
            pelagic_clade_make_name(fc);
            g_clade_count++;
            if (cid >= g_next_clade_id) g_next_clade_id = cid + 1;
        } else {
            g_clades[idx].live_pop++;
            if (g_clades[idx].live_pop > g_clades[idx].peak_pop)
                g_clades[idx].peak_pop = g_clades[idx].live_pop;
            if ((int32_t)o[21] > g_clades[idx].max_gen)
                g_clades[idx].max_gen = (int32_t)o[21];
        }
        int cell = range_cell_index(wx, wy, ww, wh);
        if (g_range_acc[idx][cell] < 65535u) g_range_acc[idx][cell]++;
    }

    int32_t init_total_pop = 0;
    for (int i = 0; i < g_clade_count; i++) {
        init_total_pop += g_clades[i].live_pop;
        g_clades[i].pop_hist[0] = clamp_u16(g_clades[i].live_pop);
        normalize_range_map(g_range_acc[i], g_clades[i].range_map);
    }
    g_ms_peak_total_pop = init_total_pop;

    return g_clade_count;
}

int32_t pelagic_tree_update(float sim_min, float* org_buf, const uint32_t* body_buf, uint32_t num_basins, uint32_t bcols) {
    if (!org_buf || !body_buf || num_basins == 0u || bcols == 0u) return 0;
    if (sim_min > g_max_sim_min) g_max_sim_min = sim_min;
    if (g_clade_count <= 0) {
        pelagic_tree_reset(org_buf, body_buf, num_basins, bcols);
        return 0;
    }

    uint32_t brows = num_basins / bcols;
    if (brows == 0u) brows = 1u;
    float ww = (float)(bcols * 32u);
    float wh = (float)(brows * 32u);

    for (int i = 0; i < g_clade_count; i++) {
        g_prev_pop[i] = g_clades[i].live_pop;
        g_clades[i].live_pop = 0;
        g_div_count[i] = 0;
        g_best_div[i] = 0.0f;
        g_best_div_gid[i] = UINT32_MAX;
        g_sum_diet[i] = 0.0f;
        g_sum_mass[i] = 0.0f;
        g_sum_arm[i]  = 0.0f;
        g_sum_jaw[i]  = 0.0f;
        g_sum_tox[i]  = 0.0f;
        g_sum_segs[i] = 0.0f;
        g_best_med_d2[i] = 1e30f;
        g_best_med_gid[i] = UINT32_MAX;
        g_best_egg_med_d2[i] = 1e30f;
        g_best_egg_med_gid[i] = UINT32_MAX;
    }
    memset(g_range_acc, 0, (size_t)g_clade_count * sizeof(g_range_acc[0]));

    // Pass 1: accumulate per-clade means, live_pop, max_gen, 20x12 range heatmap, and speciation candidates
    uint32_t total = num_basins * 64u;
    int32_t global_carn_pop = 0;
    for (uint32_t gid = 0u; gid < total; gid++) {
        float* o = org_buf + (size_t)gid * 24u;
        if (o[11] <= 0.0f) continue;
        int32_t cid = (int32_t)(o[23] + 0.5f);
        int idx = find_clade_idx_by_id(cid);
        if (idx < 0) {
            // Map unknown/freshly spawned organism into nearest active founder clade
            idx = 0;
            o[23] = (float)g_clades[0].id;
        }
        PelagicClade* cl = &g_clades[idx];
        cl->live_pop++;
        if (o[14] >= 0.55f) global_carn_pop++;
        int32_t gen = (int32_t)o[21];
        if (gen > cl->max_gen) cl->max_gen = gen;

        const uint32_t* b = body_buf + (size_t)gid * 8u;
        int32_t tis[TREE_TISSUE_COUNT];
        int32_t segs = 0;
        pelagic_analyze_body(b, tis, &segs);

        g_sum_diet[idx] += o[14];
        g_sum_mass[idx] += o[12];
        g_sum_arm[idx]  += o[15];
        g_sum_jaw[idx]  += o[16];
        g_sum_tox[idx]  += o[17];
        g_sum_segs[idx] += (float)segs;

        uint32_t bi = gid >> 6u;
        float wx = (float)((bi % bcols) * 32u) + o[0];
        float wy = (float)((bi / bcols) * 32u) + o[1];
        int cell = range_cell_index(wx, wy, ww, wh);
        if (g_range_acc[idx][cell] < 65535u) g_range_acc[idx][cell]++;

        // Detect real morphological + trait speciation threshold from hatched adults (ignore incubating eggs o[22] < 0)
        if (o[22] >= 0.0f) {
            float div = compute_divergence(cl, o, b, tis, segs);
            if (div >= 0.50f && gen >= cl->anc_gen + 2) {
                g_div_count[idx]++;
                if (div > g_best_div[idx]) {
                    g_best_div[idx] = div;
                    g_best_div_gid[idx] = gid;
                }
            }
        }
    }

    // Convert per-clade sums into exact clade means (stored in g_sum_* in-place)
    int32_t total_pop = 0;
    int32_t global_max_gen = 0;
    for (int i = 0; i < g_clade_count; i++) {
        PelagicClade* cl = &g_clades[i];
        total_pop += cl->live_pop;
        if (cl->max_gen > global_max_gen) global_max_gen = cl->max_gen;
        if (cl->live_pop > cl->peak_pop) cl->peak_pop = cl->live_pop;
        if (cl->live_pop > 0) {
            float inv = 1.0f / (float)cl->live_pop;
            g_sum_diet[i] *= inv;
            g_sum_mass[i] *= inv;
            g_sum_arm[i]  *= inv;
            g_sum_jaw[i]  *= inv;
            g_sum_tox[i]  *= inv;
            g_sum_segs[i] *= inv;
        }
    }

    // Pass 2: select the medoid representative minimizing squared distance to clade mean (diet, arm, jaw, tox, segs*0.15)
    for (uint32_t gid = 0u; gid < total; gid++) {
        const float* o = org_buf + (size_t)gid * 24u;
        if (o[11] <= 0.0f) continue;
        int32_t cid = (int32_t)(o[23] + 0.5f);
        int idx = find_clade_idx_by_id(cid);
        if (idx < 0 || g_clades[idx].live_pop <= 0) continue;

        const uint32_t* b = body_buf + (size_t)gid * 8u;
        int32_t segs = 0;
        pelagic_analyze_body(b, NULL, &segs);

        float dd = o[14] - g_sum_diet[idx];
        float da = o[15] - g_sum_arm[idx];
        float dj = o[16] - g_sum_jaw[idx];
        float dt = o[17] - g_sum_tox[idx];
        float ds = ((float)segs - g_sum_segs[idx]) * 0.15f;
        float d2 = dd * dd + da * da + dj * dj + dt * dt + ds * ds;
        if (o[22] >= 0.0f) {
            if (d2 < g_best_med_d2[idx]) {
                g_best_med_d2[idx] = d2;
                g_best_med_gid[idx] = gid;
            }
        } else {
            if (d2 < g_best_egg_med_d2[idx]) {
                g_best_egg_med_d2[idx] = d2;
                g_best_egg_med_gid[idx] = gid;
            }
        }
    }

    // Check if an ocean-wide mass extinction (> 28% drop from peak recently) is active
    int mass_ext_active =
        (g_ms_peak_total_pop >= 40 && (float)total_pop < (float)g_ms_peak_total_pop * 0.72f) ||
        (g_ms_last_extinct_min >= 0.0f && (sim_min - g_ms_last_extinct_min) <= 1.5f);

    // Apply medoid anatomy + clade mean traits + 20x12 range heatmap (frozen on extinction!)
    for (int i = 0; i < g_clade_count; i++) {
        PelagicClade* cl = &g_clades[i];
        if (cl->live_pop > 0) {
            cl->extinct_min = -1.0f;
            cl->extinct_cause = EXTINCT_CAUSE_NONE;
            uint32_t rgid = (g_best_med_gid[i] != UINT32_MAX) ? g_best_med_gid[i] : g_best_egg_med_gid[i];
            if (rgid != UINT32_MAX) {
                const float* o = org_buf + (size_t)rgid * 24u;
                const uint32_t* b = body_buf + (size_t)rgid * 8u;
                uint32_t bi = rgid >> 6u;
                cl->sample_wx = (float)((bi % bcols) * 32u) + o[0];
                cl->sample_wy = (float)((bi / bcols) * 32u) + o[1];
                memcpy(cl->cur_body, b, sizeof(uint32_t) * 8);
                cl->cur_rgb[0] = o[18];
                cl->cur_rgb[1] = o[19];
                cl->cur_rgb[2] = o[20];
                pelagic_analyze_body(b, cl->cur_tissues, &cl->cur_segs);
            }
            cl->cur_diet = g_sum_diet[i];
            cl->cur_mass = g_sum_mass[i];
            cl->cur_arm  = g_sum_arm[i];
            cl->cur_jaw  = g_sum_jaw[i];
            cl->cur_tox  = g_sum_tox[i];
            normalize_range_map(g_range_acc[i], cl->range_map);

            if (!g_ms_first_carnivore && cl->cur_diet >= 0.60f && cl->live_pop >= 20) {
                g_ms_first_carnivore = 1;
                char buf[MILESTONE_TITLE_MAX];
                snprintf(buf, sizeof(buf), "First Carnivore: %s (pop %d)", cl->sci_name, (int)cl->live_pop);
                milestone_push(sim_min, 1, buf);
            }
        }
    }

    // Infer extinction cause for clades transitioning prev_pop > 0 -> live_pop == 0 (range_map stays frozen!)
    for (int i = 0; i < g_clade_count; i++) {
        PelagicClade* cl = &g_clades[i];
        if (cl->live_pop == 0 && g_prev_pop[i] > 0 && cl->extinct_min < 0.0f) {
            cl->extinct_min = sim_min;
            if (mass_ext_active) {
                cl->extinct_cause = EXTINCT_CAUSE_MASS_EXT;
            } else {
                int outcompeted = 0;
                for (int j = 0; j < g_clade_count; j++) {
                    if (j == i || g_clades[j].live_pop <= 0) continue;
                    if (g_clades[j].parent_id == cl->id) {
                        outcompeted = 1;
                        break;
                    }
                    if (g_clades[j].parent_id == cl->parent_id &&
                        g_clades[j].live_pop >= 15 &&
                        fabsf(g_clades[j].cur_diet - cl->cur_diet) < 0.25f) {
                        outcompeted = 1;
                        break;
                    }
                }
                if (outcompeted) {
                    cl->extinct_cause = EXTINCT_CAUSE_OUTCOMPETE;
                } else if (global_carn_pop > 40 && cl->cur_diet < 0.45f && cl->cur_arm < 0.15f) {
                    cl->extinct_cause = EXTINCT_CAUSE_PREDATED;
                } else {
                    cl->extinct_cause = EXTINCT_CAUSE_STARVED;
                }
            }
        }
    }

    // Record synchronized 48-slice population history (with automatic 48 -> 24 peak-preserving compaction!)
    if (g_hist_count == 0 || sim_min > g_hist_times[g_hist_count - 1] + 0.01f) {
        if (g_hist_count >= TREE_HIST_SAMPLES) {
            compact_pop_history();
        }
        int32_t s = g_hist_count++;
        g_hist_times[s] = sim_min;
        for (int i = 0; i < g_clade_count; i++) {
            g_clades[i].pop_hist[s] = clamp_u16(g_clades[i].live_pop);
        }
    } else if (g_hist_count > 0) {
        int32_t s = g_hist_count - 1;
        for (int i = 0; i < g_clade_count; i++) {
            g_clades[i].pop_hist[s] = clamp_u16(g_clades[i].live_pop);
        }
    }

    // Milestone kind 4: Major generation thresholds (100, 500, 1000, 2500, 5000, 10000)
    while (g_ms_next_gen_idx < 6 && global_max_gen >= k_gen_thresholds[g_ms_next_gen_idx]) {
        char buf[MILESTONE_TITLE_MAX];
        snprintf(buf, sizeof(buf), "Generation %d Reached", (int)k_gen_thresholds[g_ms_next_gen_idx]);
        milestone_push(sim_min, 4, buf);
        g_ms_next_gen_idx++;
    }

    // Milestone kind 2: Mass extinction drop (> 35% drop from rolling peak)
    if (total_pop > g_ms_peak_total_pop) {
        g_ms_peak_total_pop = total_pop;
    } else if (g_ms_peak_total_pop >= 80 &&
               (float)total_pop < (float)g_ms_peak_total_pop * 0.65f &&
               (sim_min - g_ms_last_extinct_min) >= 2.0f) {
        int32_t drop_pct = (int32_t)(((float)(g_ms_peak_total_pop - total_pop) / (float)g_ms_peak_total_pop) * 100.0f + 0.5f);
        char buf[MILESTONE_TITLE_MAX];
        snprintf(buf, sizeof(buf), "Mass Extinction: -%d%% Population", (int)drop_pct);
        milestone_push(sim_min, 2, buf);
        g_ms_peak_total_pop = total_pop;
        g_ms_last_extinct_min = sim_min;
    }

    // Mint at most 2 new daughter species per update cycle so cladogenesis stays clean and organic!
    int32_t minted = 0;
    int orig_cnt = g_clade_count;
    for (int i = 0; i < orig_cnt && minted < 2; i++) {
        // Require a viable diverged mutant cluster (or dramatic macro-mutation with >= 2 mutants)
        int enough = (g_div_count[i] >= 5) || (g_div_count[i] >= 2 && g_best_div[i] >= 0.78f);
        if (!enough || g_best_div_gid[i] == UINT32_MAX) continue;
        // Avoid rapid double-branching in the same minute from the exact same parent
        if (sim_min - g_clades[i].born_min < 0.35f && g_clades[i].depth > 0) continue;

        // Smart micro-twig pruning before refusing a new speciation when nearing TREE_MAX_CLADES
        if (g_clade_count >= TREE_MAX_CLADES - 2) {
            int victim = find_prunable_extinct_leaf();
            if (victim >= 0 && victim != i) {
                if (victim < g_clade_count - 1) {
                    size_t tail_n = (size_t)(g_clade_count - 1 - victim);
                    memmove(&g_clades[victim], &g_clades[victim + 1], tail_n * sizeof(PelagicClade));
                    memmove(&g_div_count[victim], &g_div_count[victim + 1], tail_n * sizeof(g_div_count[0]));
                    memmove(&g_best_div[victim], &g_best_div[victim + 1], tail_n * sizeof(g_best_div[0]));
                    memmove(&g_best_div_gid[victim], &g_best_div_gid[victim + 1], tail_n * sizeof(g_best_div_gid[0]));
                }
                g_clade_count--;
                if (victim < orig_cnt) orig_cnt--;
                if (victim < i) i--;
            }
        }
        if (g_clade_count >= TREE_MAX_CLADES) break;

        uint32_t fgid = g_best_div_gid[i];
        const float* fo = org_buf + (size_t)fgid * 24u;
        const uint32_t* fb = body_buf + (size_t)fgid * 8u;
        uint32_t fbi = fgid >> 6u;
        float fwx = (float)((fbi % bcols) * 32u) + fo[0];
        float fwy = (float)((fbi / bcols) * 32u) + fo[1];

        int32_t new_id = g_next_clade_id++;
        PelagicClade* child = &g_clades[g_clade_count];
        init_clade_from_specimen(child, new_id, g_clades[i].id, g_clades[i].depth + 1, sim_min, fo, fb, fwx, fwy);
        child->div_from_parent = g_best_div[i];
        child->spec_tag = classify_speciation_tag(&g_clades[i], child);
        compute_mut_badge(&g_clades[i], child, child->mut_badge);
        pelagic_clade_make_name(child);
        g_clade_count++;

        // Reassign all individuals in parent clade `g_clades[i].id` that are closer to the new species than the parent!
        uint16_t ch_range[TREE_RANGE_CELLS];
        memset(ch_range, 0, sizeof(ch_range));
        int32_t reassigned = 0;
        for (uint32_t gid = 0u; gid < total; gid++) {
            float* o = org_buf + (size_t)gid * 24u;
            if (o[11] <= 0.0f) continue;
            if ((int32_t)(o[23] + 0.5f) != g_clades[i].id) continue;
            const uint32_t* b = body_buf + (size_t)gid * 8u;
            int32_t tis[TREE_TISSUE_COUNT]; int32_t segs = 0;
            pelagic_analyze_body(b, tis, &segs);
            float d_par = compute_divergence(&g_clades[i], o, b, tis, segs);
            float d_ch  = compute_divergence(child, o, b, tis, segs);
            if (gid == fgid || (d_par >= 0.44f && d_ch < d_par * 0.92f)) {
                o[23] = (float)new_id;
                reassigned++;
                uint32_t bi = gid >> 6u;
                float wx = (float)((bi % bcols) * 32u) + o[0];
                float wy = (float)((bi / bcols) * 32u) + o[1];
                int cell = range_cell_index(wx, wy, ww, wh);
                if (ch_range[cell] < 65535u) ch_range[cell]++;
            }
        }
        child->live_pop = reassigned;
        child->peak_pop = reassigned;
        normalize_range_map(ch_range, child->range_map);
        if (g_clades[i].live_pop >= reassigned) g_clades[i].live_pop -= reassigned;
        else g_clades[i].live_pop = 0;

        // Synchronize current history slice between parent and newly minted daughter
        if (g_hist_count > 0) {
            int32_t s = g_hist_count - 1;
            child->pop_hist[s] = clamp_u16(reassigned);
            int32_t pcur = (int32_t)g_clades[i].pop_hist[s];
            g_clades[i].pop_hist[s] = clamp_u16(pcur - reassigned);
        }
        minted++;

        // Milestone kind 3: First armored/venomous clade & every 10th new clade minted
        g_ms_total_minted++;
        if (!g_ms_first_armored && (child->spec_tag == 2 || child->anc_tissues[2] > 0 || child->anc_arm >= 0.16f)) {
            g_ms_first_armored = 1;
            char buf[MILESTONE_TITLE_MAX];
            snprintf(buf, sizeof(buf), "First Armored Species: %s", child->sci_name);
            milestone_push(sim_min, 3, buf);
        }
        if (!g_ms_first_venomous && (child->spec_tag == 3 || child->anc_tissues[5] > 0 || child->anc_tox >= 0.14f)) {
            g_ms_first_venomous = 1;
            char buf[MILESTONE_TITLE_MAX];
            snprintf(buf, sizeof(buf), "First Venomous Species: %s", child->sci_name);
            milestone_push(sim_min, 3, buf);
        }
        if ((g_ms_total_minted % 10) == 0) {
            char buf[MILESTONE_TITLE_MAX];
            snprintf(buf, sizeof(buf), "Speciation Wave: %d Species (%s)", (int)g_clade_count, child->sci_name);
            milestone_push(sim_min, 3, buf);
        }
    }
    return minted;
}

int32_t pelagic_tree_get_locate(int32_t clade_id, float* out_wx, float* out_wy) {
    int idx = find_clade_idx_by_id(clade_id);
    if (idx < 0 || g_clades[idx].live_pop <= 0) return 0;
    if (out_wx) *out_wx = g_clades[idx].sample_wx;
    if (out_wy) *out_wy = g_clades[idx].sample_wy;
    return 1;
}

int32_t pelagic_tree_clade_count(void) { return g_clade_count; }

int32_t pelagic_tree_living_count(void) {
    int32_t n = 0;
    for (int i = 0; i < g_clade_count; i++) if (g_clades[i].live_pop > 0) n++;
    return n;
}

const PelagicClade* pelagic_tree_get_clade(int32_t index) {
    if (index < 0 || index >= g_clade_count) return NULL;
    return &g_clades[index];
}

const PelagicClade* pelagic_tree_find_by_id(int32_t id) {
    int idx = find_clade_idx_by_id(id);
    return (idx >= 0) ? &g_clades[idx] : NULL;
}

float pelagic_tree_max_time(void) {
    return (g_max_sim_min > 1.0f) ? g_max_sim_min : 1.0f;
}

// =========================================================================
// Phylogeny 2.0 Queries: Leaderboard, Ancestor Chain, DB Export/Import & Milestones
// =========================================================================

int32_t pelagic_tree_top_living(int32_t* out_indices, int32_t max_k) {
    if (!out_indices || max_k <= 0) return 0;
    int32_t cap = (max_k > TREE_MAX_CLADES) ? TREE_MAX_CLADES : max_k;
    int32_t n = 0;
    for (int32_t i = 0; i < g_clade_count; i++) {
        if (g_clades[i].live_pop <= 0) continue;
        int32_t pos = n;
        while (pos > 0) {
            int32_t prev = out_indices[pos - 1];
            int better = 0;
            if (g_clades[i].live_pop > g_clades[prev].live_pop) {
                better = 1;
            } else if (g_clades[i].live_pop == g_clades[prev].live_pop) {
                if (g_clades[i].peak_pop > g_clades[prev].peak_pop) better = 1;
                else if (g_clades[i].peak_pop == g_clades[prev].peak_pop && g_clades[i].id < g_clades[prev].id) better = 1;
            }
            if (!better) break;
            if (pos < cap) out_indices[pos] = out_indices[pos - 1];
            pos--;
        }
        if (pos < cap) {
            out_indices[pos] = i;
            if (n < cap) n++;
        }
    }
    return n;
}

int32_t pelagic_tree_ancestor_chain(int32_t clade_id, int32_t* out_ids, int32_t max_len) {
    if (!out_ids || max_len <= 0 || clade_id <= 0) return 0;
    int32_t tmp[TREE_MAX_CLADES];
    int32_t len = 0;
    int32_t cur_id = clade_id;
    while (cur_id > 0 && len < TREE_MAX_CLADES) {
        int idx = find_clade_idx_by_id(cur_id);
        if (idx < 0) break;
        int seen = 0;
        for (int32_t j = 0; j < len; j++) {
            if (tmp[j] == cur_id) { seen = 1; break; }
        }
        if (seen) break;
        tmp[len++] = cur_id;
        int32_t pid = g_clades[idx].parent_id;
        if (pid <= 0 || pid == cur_id) break;
        cur_id = pid;
    }
    if (len == 0) return 0;

    if (len <= max_len) {
        for (int32_t i = 0; i < len; i++) {
            out_ids[i] = tmp[len - 1 - i];
        }
        return len;
    }

    // Truncate middle if chain exceeds max_len, preserving root founder at [0] and clade_id at [max_len - 1]
    if (max_len == 1) {
        out_ids[0] = tmp[0];
        return 1;
    }
    out_ids[0] = tmp[len - 1];
    for (int32_t i = 1; i < max_len; i++) {
        out_ids[i] = tmp[max_len - 1 - i];
    }
    return max_len;
}

int32_t pelagic_tree_export_all(PelagicClade* out_buf, int32_t max_count) {
    if (!out_buf || max_count <= 0 || g_clade_count <= 0) return 0;
    int32_t n = (g_clade_count < max_count) ? g_clade_count : max_count;
    memcpy(out_buf, g_clades, (size_t)n * sizeof(PelagicClade));
    return n;
}

int32_t pelagic_tree_import_all(const PelagicClade* in_buf, int32_t count) {
    memset(g_clades, 0, sizeof(g_clades));
    g_clade_count = 0;
    g_next_clade_id = 1;
    g_max_sim_min = 0.0f;
    memset(g_hist_times, 0, sizeof(g_hist_times));
    g_hist_count = 0;
    milestone_reset();
    pelagic_tree_clear_eras();
    pelagic_foodweb_reset();
    pelagic_hall_reset();

    if (!in_buf || count <= 0) return 0;
    int32_t n = (count > TREE_MAX_CLADES) ? TREE_MAX_CLADES : count;
    memcpy(g_clades, in_buf, (size_t)n * sizeof(PelagicClade));
    g_clade_count = n;

    int32_t max_gen_seen = 0;
    int32_t total_pop = 0;
    int32_t daughter_count = 0;
    for (int32_t i = 0; i < g_clade_count; i++) {
        PelagicClade* c = &g_clades[i];
        pelagic_analyze_body(c->anc_body, c->anc_tissues, &c->anc_segs);
        pelagic_analyze_body(c->cur_body, c->cur_tissues, &c->cur_segs);
        if (c->id >= g_next_clade_id) g_next_clade_id = c->id + 1;
        if (c->born_min > g_max_sim_min) g_max_sim_min = c->born_min;
        if (c->extinct_min > g_max_sim_min) g_max_sim_min = c->extinct_min;
        c->sci_name[sizeof(c->sci_name) - 1] = '\0';
        if (c->sci_name[0] == '\0') {
            pelagic_clade_make_name(c);
        }
        c->mut_badge[sizeof(c->mut_badge) - 1] = '\0';
        if (c->mut_badge[0] == '\0') {
            int pidx = (c->parent_id > 0) ? find_clade_idx_by_id(c->parent_id) : -1;
            compute_mut_badge((pidx >= 0) ? &g_clades[pidx] : NULL, c, c->mut_badge);
        }

        // Sync milestone watermarks so reloading a saved world won't replay historical events
        if (c->max_gen > max_gen_seen) max_gen_seen = c->max_gen;
        if (c->live_pop > 0) total_pop += c->live_pop;
        if (c->depth > 0 || c->parent_id > 0) daughter_count++;
        if (c->cur_diet >= 0.60f && c->peak_pop >= 20) g_ms_first_carnivore = 1;
        if (c->spec_tag == 2 || c->anc_tissues[2] > 0 || c->anc_arm >= 0.16f) g_ms_first_armored = 1;
        if (c->spec_tag == 3 || c->anc_tissues[5] > 0 || c->anc_tox >= 0.14f) g_ms_first_venomous = 1;
    }

    while (g_ms_next_gen_idx < 6 && max_gen_seen >= k_gen_thresholds[g_ms_next_gen_idx]) {
        g_ms_next_gen_idx++;
    }
    g_ms_total_minted = daughter_count;
    g_ms_peak_total_pop = total_pop;

    return g_clade_count;
}

int32_t pelagic_tree_pop_milestone(int32_t* out_kind, char* out_title, int32_t cap) {
    if (g_ms_count <= 0) return 0;
    const PelagicMilestone* m = &g_ms_queue[g_ms_head];
    if (out_kind) *out_kind = m->kind;
    if (out_title && cap > 0) {
        snprintf(out_title, (size_t)cap, "%s", m->title);
    }
    g_ms_head = (g_ms_head + 1) % MILESTONE_QUEUE_CAP;
    g_ms_count--;
    return 1;
}

// =========================================================================
// Tree 3.0 Synchronized Population Timeline & Era Milestones API
// =========================================================================

int32_t pelagic_tree_hist_count(void) {
    return g_hist_count;
}

float pelagic_tree_hist_time(int32_t idx) {
    if (idx < 0 || idx >= g_hist_count) return 0.0f;
    return g_hist_times[idx];
}

int32_t pelagic_tree_export_hist(float* out_times, int32_t max_n) {
    if (!out_times || max_n <= 0 || g_hist_count <= 0) return 0;
    int32_t n = (g_hist_count < max_n) ? g_hist_count : max_n;
    memcpy(out_times, g_hist_times, (size_t)n * sizeof(float));
    return n;
}

void pelagic_tree_import_hist(const float* in_times, int32_t count) {
    memset(g_hist_times, 0, sizeof(g_hist_times));
    g_hist_count = 0;
    if (!in_times || count <= 0) return;
    int32_t n = (count > TREE_HIST_SAMPLES) ? TREE_HIST_SAMPLES : count;
    memcpy(g_hist_times, in_times, (size_t)n * sizeof(float));
    g_hist_count = n;
    if (g_hist_times[n - 1] > g_max_sim_min) {
        g_max_sim_min = g_hist_times[n - 1];
    }
}

int32_t pelagic_tree_era_count(void) {
    return g_era_count;
}

const PelagicTreeEra* pelagic_tree_era_get(int32_t idx) {
    if (idx < 0 || idx >= g_era_count) return NULL;
    return &g_eras[idx];
}

void pelagic_tree_clear_eras(void) {
    memset(g_eras, 0, sizeof(g_eras));
    g_era_count = 0;
}

void pelagic_tree_push_era(float sim_min, int32_t kind, const char* title) {
    const char* t = title ? title : "";
    for (int32_t i = 0; i < g_era_count; i++) {
        if (g_eras[i].kind == kind &&
            fabsf(g_eras[i].sim_min - sim_min) < 0.001f &&
            strcmp(g_eras[i].title, t) == 0) {
            return;
        }
    }
    if (g_era_count >= TREE_MAX_ERAS) {
        memmove(&g_eras[0], &g_eras[1], (size_t)(TREE_MAX_ERAS - 1) * sizeof(PelagicTreeEra));
        g_era_count = TREE_MAX_ERAS - 1;
    }
    PelagicTreeEra* slot = &g_eras[g_era_count++];
    slot->sim_min = sim_min;
    slot->kind = kind;
    snprintf(slot->title, sizeof(slot->title), "%s", t);
}

// =========================================================================
// STAGE 3 HOST BRIDGE HELPERS (Hydrothermal Vents, Minimap, UID Tracking, Picker)
// =========================================================================

// Seed deep-ocean hydrothermal vents into d_env channel 1 (`vent_heat`, stride 3072/tile)
void pelagic_seed_env_vents(float* env_buf, uint32_t num_basins, uint32_t bcols, uint32_t brows, uint32_t world_cfg) {
    if (!env_buf || num_basins == 0u || bcols == 0u || brows == 0u) return;
    memset(env_buf, 0, (size_t)num_basins * 3072u * sizeof(float));
    float ww = (float)(bcols * 32u);
    float wh = (float)(brows * 32u);
    uint32_t n_vents = (bcols >= 25u) ? 12u : ((bcols >= 15u) ? 7u : 4u);
    float vx[16], vy[16];
    uint32_t placed = 0u;
    uint32_t seed = ((world_cfg >> 20u) ^ 0x9E3779B9u) + 31337u;
    for (uint32_t attempt = 0u; attempt < 240u && placed < n_vents; attempt++) {
        seed = pcg32(seed + attempt * 7919u);
        float rx = ((float)(seed & 65535u) / 65536.0f) * ww;
        float ry = ((float)((seed >> 16u) & 65535u) / 65536.0f) * wh;
        float el = pelagic_terrain_eval(rx, ry, world_cfg);
        if (el < -0.44f) {
            vx[placed] = rx;
            vy[placed] = ry;
            placed++;
        }
    }
    for (uint32_t bi = 0u; bi < num_basins; bi++) {
        uint32_t bc = bi % bcols;
        uint32_t br = bi / bcols;
        float tx0 = (float)(bc * 32u);
        float ty0 = (float)(br * 32u);
        float* vent_ch = env_buf + (size_t)bi * 3072u + 1024u;
        for (uint32_t c = 0u; c < 1024u; c++) {
            float wx = tx0 + (float)(c & 31u);
            float wy = ty0 + (float)(c >> 5u);
            float sum = 0.0f;
            for (uint32_t k = 0u; k < placed; k++) {
                float dx = wx - vx[k];
                if (dx > ww * 0.5f) dx -= ww;
                if (dx < -ww * 0.5f) dx += ww;
                float dy = wy - vy[k];
                if (dy > wh * 0.5f) dy -= wh;
                if (dy < -wh * 0.5f) dy += wh;
                float d2 = dx * dx + dy * dy;
                if (d2 < 144.0f) {
                    float v = expf(-d2 * 0.045f);
                    if (v > sum) sum = v;
                }
            }
            vent_ch[c] = sum;
        }
    }
}

// Fast 160x96 ARGB32 Minimap Radar builder (islands, reefs, vents, grazers, carnivores, highlighted species!)
void pelagic_build_minimap_rgba(
    uint32_t* out_px, const float* org_buf, const float* env_buf,
    uint32_t num_basins, uint32_t bcols, uint32_t brows, uint32_t world_cfg,
    int32_t highlight_clade_id
) {
    if (!out_px || bcols == 0u || brows == 0u) return;
    const int MW = 160, MH = 96;
    float ww = (float)(bcols * 32u);
    float wh = (float)(brows * 32u);

    for (int py = 0; py < MH; py++) {
        float wy = ((float)py + 0.5f) * (wh / (float)MH);
        uint32_t ty = ((uint32_t)wy >> 5u) % brows;
        uint32_t ly = (uint32_t)wy & 31u;
        for (int px = 0; px < MW; px++) {
            float wx = ((float)px + 0.5f) * (ww / (float)MW);
            uint32_t tx = ((uint32_t)wx >> 5u) % bcols;
            uint32_t lx = (uint32_t)wx & 31u;
            uint32_t bi = ty * bcols + tx;
            uint32_t ci = (ly << 5u) | lx;
            float ed = env_buf ? env_buf[(size_t)bi * 3072u + ci] : 0.0f;
            float vh = env_buf ? env_buf[(size_t)bi * 3072u + 1024u + ci] : 0.0f;
            float el = pelagic_terrain_eval(wx, wy, world_cfg) + ed;
            uint32_t r, g, b;
            if (el > 0.0f) {
                if (el < 0.05f) { r = 178; g = 160; b = 112; }
                else if (el < 0.21f) { r = 46; g = 104; b = 62; }
                else { r = 82; g = 80; b = 82; }
            } else {
                float sh = clampf(1.0f + el * 2.8f, 0.0f, 1.0f);
                r = (uint32_t)(10.0f + sh * 18.0f + vh * 210.0f);
                g = (uint32_t)(24.0f + sh * 72.0f + vh * 96.0f);
                b = (uint32_t)(48.0f + sh * 86.0f + vh * 20.0f);
                if (r > 255u) r = 255u;
                if (g > 255u) g = 255u;
                if (b > 255u) b = 255u;
            }
            out_px[py * MW + px] = (255u << 24u) | (r << 16u) | (g << 8u) | b;
        }
    }

    if (!org_buf) return;
    uint32_t total = num_basins * 64u;
    for (uint32_t gid = 0u; gid < total; gid++) {
        const float* o = org_buf + (size_t)gid * 24u;
        if (o[11] <= 0.0f) continue;
        uint32_t bi = gid >> 6u;
        float wx = (float)((bi % bcols) * 32u) + o[0];
        float wy = (float)((bi / bcols) * 32u) + o[1];
        int px = (int)((wx / ww) * (float)MW);
        int py = (int)((wy / wh) * (float)MH);
        if (px < 0) px = 0;
        if (px >= MW) px = MW - 1;
        if (py < 0) py = 0;
        if (py >= MH) py = MH - 1;
        int32_t cid = (int32_t)(o[23] + 0.5f);
        if (highlight_clade_id > 0) {
            if (cid == highlight_clade_id) {
                out_px[py * MW + px] = 0xFFFFE040u;
                if (px + 1 < MW) out_px[py * MW + px + 1] = 0xFF40FFA0u;
            }
        } else {
            float diet = o[14];
            if (diet > 0.62f) out_px[py * MW + px] = 0xFFFF5258u;
            else if (diet > 0.36f) out_px[py * MW + px] = 0xFFFFCC44u;
            else out_px[py * MW + px] = 0xFF3CE896u;
        }
    }
}

// Persistent entity_uid tracker (fixes Follow-Cam & selection dropping across tile boundaries + slot-reuse hijack!)
int32_t pelagic_find_entity_by_uid(
    const float* org_buf, const uint32_t* body_buf,
    uint32_t num_basins, uint32_t target_uid, int32_t find_child
) {
    if (!org_buf || !body_buf || target_uid == 0u) return -1;
    uint32_t total = num_basins * 64u;
    int32_t child_gid = -1;
    for (uint32_t gid = 0u; gid < total; gid++) {
        const float* o = org_buf + (size_t)gid * 24u;
        if (fabsf(o[11]) < 0.0001f) continue;
        const uint32_t* b = body_buf + (size_t)gid * 8u;
        if (pelagic_body_get_uid(b) == target_uid) return (int32_t)gid;
        if (find_child && child_gid < 0 && o[11] > 0.0f && pelagic_body_get_parent_uid(b) == target_uid) {
            child_gid = (int32_t)gid;
        }
    }
    return child_gid;
}

// Fast host nearest-organism picker (used for left-click selection AND live mouseover hover tag!)
int32_t pelagic_pick_nearest_org(
    const float* org_buf, const uint32_t* body_buf,
    uint32_t num_basins, uint32_t bcols, uint32_t brows,
    float wx, float wy, float max_r,
    uint32_t* out_uid, int32_t* out_segs
) {
    if (!org_buf || !body_buf || bcols == 0u || brows == 0u) return -1;
    float ww = (float)(bcols * 32u);
    float wh = (float)(brows * 32u);
    float best_live_d2 = max_r * max_r;
    int32_t best_live_gid = -1;
    float best_corpse_d2 = max_r * max_r;
    int32_t best_corpse_gid = -1;
    for (uint32_t bi = 0u; bi < num_basins; bi++) {
        float tx0 = (float)((bi % bcols) * 32u);
        float ty0 = (float)((bi / bcols) * 32u);
        float dtx = (tx0 + 16.0f) - wx;
        if (dtx > ww * 0.5f) dtx -= ww;
        if (dtx < -ww * 0.5f) dtx += ww;
        float dty = (ty0 + 16.0f) - wy;
        if (dty > wh * 0.5f) dty -= wh;
        if (dty < -wh * 0.5f) dty += wh;
        if (fabsf(dtx) > 22.0f + max_r || fabsf(dty) > 22.0f + max_r) continue;
        for (uint32_t oi = 0u; oi < 64u; oi++) {
            uint32_t gid = bi * 64u + oi;
            const float* o = org_buf + (size_t)gid * 24u;
            if (fabsf(o[11]) < 0.0001f) continue;
            float dx = (tx0 + o[0]) - wx;
            if (dx > ww * 0.5f) dx -= ww;
            if (dx < -ww * 0.5f) dx += ww;
            float dy = (ty0 + o[1]) - wy;
            if (dy > wh * 0.5f) dy -= wh;
            if (dy < -wh * 0.5f) dy += wh;
            float d2 = dx * dx + dy * dy;
            if (o[11] > 0.0f) {
                if (d2 < best_live_d2) {
                    best_live_d2 = d2;
                    best_live_gid = (int32_t)gid;
                }
            } else {
                if (d2 < best_corpse_d2) {
                    best_corpse_d2 = d2;
                    best_corpse_gid = (int32_t)gid;
                }
            }
        }
    }
    int32_t best_gid = (best_live_gid >= 0) ? best_live_gid : best_corpse_gid;
    if (best_gid >= 0) {
        const uint32_t* b = body_buf + (size_t)best_gid * 8u;
        if (out_uid) *out_uid = pelagic_body_get_uid(b);
        if (out_segs) {
            int32_t tis[TREE_TISSUE_COUNT];
            pelagic_analyze_body(b, tis, out_segs);
        }
    }
    return best_gid;
}

// =========================================================================
// Pelagic 3.0: Live Food Web ("Who Eats Whom")
// =========================================================================

void pelagic_foodweb_reset(void) {
    memset(g_fw_edges, 0, sizeof(g_fw_edges));
    g_fw_count = 0;
}

static int32_t foodweb_find_edge(int32_t pred_id, int32_t prey_id) {
    for (int32_t i = 0; i < g_fw_count; i++) {
        if (g_fw_edges[i].pred_clade_id == pred_id && g_fw_edges[i].prey_clade_id == prey_id) {
            return i;
        }
    }
    return -1;
}

static int foodweb_edge_cmp(const void* a, const void* b) {
    const PelagicFoodEdge* ea = (const PelagicFoodEdge*)a;
    const PelagicFoodEdge* eb = (const PelagicFoodEdge*)b;
    if (ea->bites_per_min > eb->bites_per_min) return -1;
    if (ea->bites_per_min < eb->bites_per_min) return 1;
    if (ea->total_bites > eb->total_bites) return -1;
    if (ea->total_bites < eb->total_bites) return 1;
    if (ea->pred_clade_id != eb->pred_clade_id) return (ea->pred_clade_id < eb->pred_clade_id) ? -1 : 1;
    if (ea->prey_clade_id != eb->prey_clade_id) return (ea->prey_clade_id < eb->prey_clade_id) ? -1 : 1;
    return 0;
}

void pelagic_foodweb_ingest(const uint32_t* matrix4096, float dt_min) {
    if (!matrix4096) return;
    if (dt_min < 1e-4f) dt_min = 1e-4f;

    // Map each modulo-64 bucket to its highest-population living clade
    int32_t bucket_cid[FOODWEB_MATRIX_N];
    int32_t bucket_pop[FOODWEB_MATRIX_N];
    for (int b = 0; b < FOODWEB_MATRIX_N; b++) {
        bucket_cid[b] = 0;
        bucket_pop[b] = 0;
    }
    for (int i = 0; i < g_clade_count; i++) {
        if (g_clades[i].live_pop <= 0 || g_clades[i].id <= 0) continue;
        int b = g_clades[i].id & (FOODWEB_MATRIX_N - 1);
        if (g_clades[i].live_pop > bucket_pop[b] ||
            (g_clades[i].live_pop == bucket_pop[b] && g_clades[i].id < bucket_cid[b])) {
            bucket_pop[b] = g_clades[i].live_pop;
            bucket_cid[b] = g_clades[i].id;
        }
    }

    // EMA decay for existing edges before ingesting fresh predation matrix
    float alpha = 1.0f - expf(-dt_min / 0.35f);
    alpha = clampf(alpha, 0.10f, 0.75f);
    float keep = 1.0f - alpha;
    for (int32_t i = 0; i < g_fw_count; i++) {
        g_fw_edges[i].bites_per_min *= keep;
    }

    // Ingest all non-zero (pred_bucket, prey_bucket) pairs (including cannibalism when pred == prey)
    for (int pb = 0; pb < FOODWEB_MATRIX_N; pb++) {
        int32_t pred_id = bucket_cid[pb];
        if (pred_id <= 0) continue;
        const uint32_t* row = matrix4096 + pb * FOODWEB_MATRIX_N;
        for (int qb = 0; qb < FOODWEB_MATRIX_N; qb++) {
            uint32_t bites = row[qb];
            if (bites == 0u) continue;
            int32_t prey_id = bucket_cid[qb];
            if (prey_id <= 0) continue;

            float inst_rate = (float)bites / dt_min;
            int32_t idx = foodweb_find_edge(pred_id, prey_id);
            if (idx >= 0) {
                g_fw_edges[idx].bites_per_min += alpha * inst_rate;
                g_fw_edges[idx].total_bites += (uint64_t)bites;
            } else if (g_fw_count < FOODWEB_POOL_CAP) {
                PelagicFoodEdge* e = &g_fw_edges[g_fw_count++];
                e->pred_clade_id = pred_id;
                e->prey_clade_id = prey_id;
                e->bites_per_min = inst_rate;
                e->total_bites   = (uint64_t)bites;
            } else {
                // Replace the weakest edge in pool if new edge is stronger
                int32_t worst = 0;
                for (int32_t k = 1; k < g_fw_count; k++) {
                    if (g_fw_edges[k].bites_per_min < g_fw_edges[worst].bites_per_min) {
                        worst = k;
                    }
                }
                if (inst_rate > g_fw_edges[worst].bites_per_min) {
                    PelagicFoodEdge* e = &g_fw_edges[worst];
                    e->pred_clade_id = pred_id;
                    e->prey_clade_id = prey_id;
                    e->bites_per_min = inst_rate;
                    e->total_bites   = (uint64_t)bites;
                }
            }
        }
    }

    // Prune dead (extinct predator or prey) and stale edges
    int32_t w = 0;
    for (int32_t i = 0; i < g_fw_count; i++) {
        int pidx = find_clade_idx_by_id(g_fw_edges[i].pred_clade_id);
        int qidx = find_clade_idx_by_id(g_fw_edges[i].prey_clade_id);
        if (pidx < 0 || qidx < 0) continue;
        if (g_clades[pidx].live_pop <= 0 || g_clades[qidx].live_pop <= 0) continue;
        if (g_fw_edges[i].bites_per_min < 0.05f) continue;
        if (w != i) g_fw_edges[w] = g_fw_edges[i];
        w++;
    }
    g_fw_count = w;

    if (g_fw_count > 1) {
        qsort(g_fw_edges, (size_t)g_fw_count, sizeof(PelagicFoodEdge), foodweb_edge_cmp);
    }
    if (g_fw_count > FOODWEB_MAX_EDGES) {
        g_fw_count = FOODWEB_MAX_EDGES;
    }
}

int32_t pelagic_foodweb_edge_count(void) {
    return (g_fw_count > FOODWEB_MAX_EDGES) ? FOODWEB_MAX_EDGES : g_fw_count;
}

const PelagicFoodEdge* pelagic_foodweb_get_edge(int32_t idx) {
    if (idx < 0 || idx >= g_fw_count || idx >= FOODWEB_MAX_EDGES) return NULL;
    return &g_fw_edges[idx];
}

// =========================================================================
// Pelagic 3.0: Live Ocean Hall of Fame (HALL_COUNT = 6)
// =========================================================================

void pelagic_hall_reset(void) {
    memset(g_hall, 0, sizeof(g_hall));
    for (int32_t c = 0; c < HALL_COUNT; c++) {
        g_hall[c].category = c;
        g_hall[c].valid = 0;
        g_hall[c].gid = -1;
    }
    g_niche_dot_count = 0;
}

static void hall_fill_record(
    int32_t category,
    uint32_t gid,
    float value,
    const float* org_buf,
    const uint32_t* body_buf,
    uint32_t bcols
) {
    PelagicHallRecord* r = &g_hall[category];
    const float* o = org_buf + (size_t)gid * 24u;
    const uint32_t* b = body_buf + (size_t)gid * 8u;
    uint32_t bi = gid >> 6u;
    int32_t cid = (int32_t)(o[23] + 0.5f);

    r->category   = category;
    r->valid      = 1;
    r->entity_uid = pelagic_body_get_uid(b);
    r->gid        = (int32_t)gid;
    r->clade_id   = cid;
    r->gen        = (int32_t)o[21];
    r->value      = value;
    r->wx         = (float)((bi % bcols) * 32u) + o[0];
    r->wy         = (float)((bi / bcols) * 32u) + o[1];
    r->diet       = o[14];
    r->rgb[0]     = o[18];
    r->rgb[1]     = o[19];
    r->rgb[2]     = o[20];
    memcpy(r->body, b, sizeof(r->body));

    const PelagicClade* cl = pelagic_tree_find_by_id(cid);
    if (cl && cl->sci_name[0] != '\0') {
        snprintf(r->sci_name, sizeof(r->sci_name), "%s", cl->sci_name);
    } else if (cid > 0) {
        snprintf(r->sci_name, sizeof(r->sci_name), "Clade C%d", (int)cid);
    } else {
        snprintf(r->sci_name, sizeof(r->sci_name), "Unknown");
    }
}

void pelagic_hall_update(
    const float* org_buf, const uint32_t* body_buf, const uint32_t* stats4_buf,
    uint32_t num_basins, uint32_t bcols
) {
    pelagic_hall_reset();
    if (!org_buf || !body_buf || num_basins == 0u || bcols == 0u) return;

    uint32_t total = num_basins * 64u;

    // 0: Oldest Survivor
    uint32_t best_old_gid = UINT32_MAX;
    float    best_old_age = -1.0f;
    int32_t  best_old_gen = -1;

    // 1: Apex Hunter (kills, fallback to highest diet * jaw)
    uint32_t best_kill_gid   = UINT32_MAX;
    uint32_t best_kills      = 0u;
    float    best_kill_tie   = -1.0f;
    uint32_t best_pred_gid   = UINT32_MAX;
    float    best_pred_score = -1.0f;
    float    best_pred_diet  = -1.0f;

    // 2: Prolific Parent (births, fallback to highest gen)
    uint32_t best_birth_gid  = UINT32_MAX;
    uint32_t best_births     = 0u;
    int32_t  best_birth_gen  = -1;
    uint32_t best_gen_gid    = UINT32_MAX;
    int32_t  best_gen_val    = -1;
    float    best_gen_age    = -1.0f;

    // 3: Fastest Swimmer
    uint32_t best_spd_gid    = UINT32_MAX;
    float    best_spd        = -1.0f;

    // 4: Largest Giant
    uint32_t best_mass_gid   = UINT32_MAX;
    float    best_mass       = -1.0f;

    // 5: Most Complex Body (segs, tie-break by gen)
    uint32_t best_cplx_gid   = UINT32_MAX;
    int32_t  best_cplx_segs  = -1;
    int32_t  best_cplx_gen   = -1;

    uint32_t live_swimmers = 0u;

    for (uint32_t gid = 0u; gid < total; gid++) {
        const float* o = org_buf + (size_t)gid * 24u;
        if (o[11] <= 0.0f || o[22] < 0.0f) continue; // only living hatched swimmers
        live_swimmers++;

        const uint32_t* b = body_buf + (size_t)gid * 8u;
        int32_t gen = (int32_t)o[21];

        // 0: Oldest Survivor
        float age_s = o[22] * 0.04f;
        if (age_s > best_old_age || (age_s == best_old_age && gen > best_old_gen)) {
            best_old_age = age_s;
            best_old_gen = gen;
            best_old_gid = gid;
        }

        // 1: Apex Hunter
        uint32_t kills = stats4_buf ? stats4_buf[(size_t)gid * 4u] : 0u;
        float pred_score = o[14] * o[16]; // diet * jaw
        if (kills > 0u) {
            if (kills > best_kills || (kills == best_kills && pred_score > best_kill_tie)) {
                best_kills    = kills;
                best_kill_tie = pred_score;
                best_kill_gid = gid;
            }
        }
        if (pred_score > best_pred_score || (pred_score == best_pred_score && o[14] > best_pred_diet)) {
            best_pred_score = pred_score;
            best_pred_diet  = o[14];
            best_pred_gid   = gid;
        }

        // 2: Prolific Parent
        uint32_t births = stats4_buf ? stats4_buf[(size_t)gid * 4u + 1u] : 0u;
        if (births > 0u) {
            if (births > best_births || (births == best_births && gen > best_birth_gen)) {
                best_births    = births;
                best_birth_gen = gen;
                best_birth_gid = gid;
            }
        }
        if (gen > best_gen_val || (gen == best_gen_val && age_s > best_gen_age)) {
            best_gen_val = gen;
            best_gen_age = age_s;
            best_gen_gid = gid;
        }

        // 3: Fastest Swimmer
        float speed = sqrtf(o[2] * o[2] + o[3] * o[3]);
        if (speed > best_spd) {
            best_spd     = speed;
            best_spd_gid = gid;
        }

        // 4: Largest Giant
        float mass = o[12];
        if (mass > best_mass) {
            best_mass     = mass;
            best_mass_gid = gid;
        }

        // 5: Most Complex Body
        int32_t segs = 0;
        pelagic_analyze_body(b, NULL, &segs);
        if (segs > best_cplx_segs || (segs == best_cplx_segs && gen > best_cplx_gen)) {
            best_cplx_segs = segs;
            best_cplx_gen  = gen;
            best_cplx_gid  = gid;
        }
    }

    if (best_old_gid != UINT32_MAX) {
        hall_fill_record(0, best_old_gid, best_old_age, org_buf, body_buf, bcols);
    }
    if (best_kill_gid != UINT32_MAX) {
        hall_fill_record(1, best_kill_gid, (float)best_kills, org_buf, body_buf, bcols);
    } else if (best_pred_gid != UINT32_MAX) {
        hall_fill_record(1, best_pred_gid, 0.0f, org_buf, body_buf, bcols);
    }
    if (best_birth_gid != UINT32_MAX) {
        hall_fill_record(2, best_birth_gid, (float)best_births, org_buf, body_buf, bcols);
    } else if (best_gen_gid != UINT32_MAX) {
        hall_fill_record(2, best_gen_gid, 0.0f, org_buf, body_buf, bcols);
    }
    if (best_spd_gid != UINT32_MAX) {
        hall_fill_record(3, best_spd_gid, best_spd, org_buf, body_buf, bcols);
    }
    if (best_mass_gid != UINT32_MAX) {
        hall_fill_record(4, best_mass_gid, best_mass, org_buf, body_buf, bcols);
    }
    if (best_cplx_gid != UINT32_MAX) {
        hall_fill_record(5, best_cplx_gid, (float)best_cplx_segs, org_buf, body_buf, bcols);
    }

    // Populate up to NICHE_MAX_DOTS evenly-strided living swimmers for the r-vs-K Niche Atlas!
    if (live_swimmers > 0u) {
        int32_t want = (live_swimmers < (uint32_t)NICHE_MAX_DOTS) ? (int32_t)live_swimmers : NICHE_MAX_DOTS;
        uint32_t seen = 0u;
        int32_t out_i = 0;
        for (uint32_t gid = 0u; gid < total && out_i < want; gid++) {
            const float* o = org_buf + (size_t)gid * 24u;
            if (o[11] <= 0.0f || o[22] < 0.0f) continue;
            if ((uint64_t)seen * (uint64_t)want >= (uint64_t)out_i * (uint64_t)live_swimmers) {
                PelagicNicheDot* d = &g_niche_dots[out_i++];
                d->diet = clampf(o[14], 0.0f, 1.0f);
                d->mass = clampf(o[12], 0.35f, 1.45f);
                if (stats4_buf) {
                    uint32_t ls = stats4_buf[(size_t)gid * 4u + 2u];
                    uint32_t eg = stats4_buf[(size_t)gid * 4u + 3u];
                    if (ls == 0u) ls = 436211711u;
                    if (eg == 0u) eg = 1246925856u;
                    d->longevity  = clampf(1.10f + (float)((ls >> 24u) & 255u) * 0.013333334f, 1.10f, 4.50f);
                    d->repro_mat  = clampf(0.35f + (float)(eg & 63u) * 0.00952381f, 0.35f, 0.95f);
                    d->mut_global = clampf(0.15f + (float)((eg >> 6u) & 63u) * 0.053174603f, 0.15f, 3.50f);
                } else {
                    d->longevity  = 1.45f;
                    d->repro_mat  = 0.65f;
                    d->mut_global = 1.00f;
                }
                d->clade_id = (int32_t)(o[23] + 0.5f);
                d->rgb[0]   = clampf(o[18], 0.0f, 1.0f);
                d->rgb[1]   = clampf(o[19], 0.0f, 1.0f);
                d->rgb[2]   = clampf(o[20], 0.0f, 1.0f);
            }
            seen++;
        }
        g_niche_dot_count = out_i;
    }
}

const PelagicHallRecord* pelagic_hall_get(int32_t category) {
    if (category < 0 || category >= HALL_COUNT) return NULL;
    return &g_hall[category];
}

int32_t pelagic_niche_dot_count(void) {
    return g_niche_dot_count;
}

const PelagicNicheDot* pelagic_niche_dot_get(int32_t idx) {
    if (idx < 0 || idx >= g_niche_dot_count || idx >= NICHE_MAX_DOTS) return NULL;
    return &g_niche_dots[idx];
}

// =========================================================================
// Packed d_org Pack/Unpack Helpers (48B u32[12] <-> 96B f32[24] host buffer)
// =========================================================================

static inline float f16_to_f32(uint16_t h) {
    uint32_t sign = (uint32_t)(h & 0x8000u) << 16u;
    uint32_t exp  = (uint32_t)(h >> 10u) & 0x1Fu;
    uint32_t mant = (uint32_t)(h & 0x03FFu);
    uint32_t bits;
    if (exp == 0u) {
        if (mant == 0u) {
            bits = sign;
        } else {
            exp = 127u - 14u;
            while ((mant & 0x0400u) == 0u) {
                mant <<= 1u;
                exp--;
            }
            mant &= 0x03FFu;
            bits = sign | (exp << 23u) | (mant << 13u);
        }
    } else if (exp == 31u) {
        bits = sign | 0x7F800000u | (mant << 13u);
    } else {
        bits = sign | ((exp + (127u - 15u)) << 23u) | (mant << 13u);
    }
    float out;
    memcpy(&out, &bits, sizeof(out));
    return out;
}

static inline uint16_t f32_to_f16(float f) {
    uint32_t bits;
    memcpy(&bits, &f, sizeof(bits));
    uint32_t sign = (bits >> 16u) & 0x8000u;
    uint32_t abs_bits = bits & 0x7FFFFFFFu;

    // NaN -> quiet NaN
    if (abs_bits > 0x7F800000u) {
        return (uint16_t)(sign | 0x7E00u);
    }
    // Clamp Inf and values >= 65520.0f (which would round to Inf) to finite f16 max (65504.0f)
    if (abs_bits >= 0x477FF000u) {
        return (uint16_t)(sign | 0x7BFFu);
    }
    // Zero or underflow below 2^-25
    if (abs_bits < 0x33000000u) {
        return (uint16_t)sign;
    }
    // Subnormal f16 range: [2^-25, 2^-14)
    if (abs_bits < 0x38800000u) {
        uint32_t exp = abs_bits >> 23u;
        uint32_t mant = (abs_bits & 0x007FFFFFu) | 0x00800000u;
        uint32_t shift = 126u - exp; // 14..24
        uint32_t q = mant >> shift;
        uint32_t rem = mant & ((1u << shift) - 1u);
        uint32_t half = 1u << (shift - 1u);
        if (rem > half || (rem == half && (q & 1u) != 0u)) {
            q++;
        }
        return (uint16_t)(sign | q);
    }
    // Normal f16 range: [2^-14, 65520.0f)
    uint32_t exp = (abs_bits >> 23u) - 112u;
    uint32_t mant = abs_bits & 0x007FFFFFu;
    uint32_t h = (exp << 10u) | (mant >> 13u);
    uint32_t rem = mant & 0x1FFFu;
    if (rem > 0x1000u || (rem == 0x1000u && (h & 1u) != 0u)) {
        h++;
    }
    return (uint16_t)(sign | h);
}

void pelagic_unpack_packed_orgs(const uint32_t* packed12_buf, float* out_org24_buf, uint32_t total_orgs) {
    if (!packed12_buf || !out_org24_buf || total_orgs == 0u) return;
    for (uint32_t i = 0u; i < total_orgs; i++) {
        const uint32_t* p = packed12_buf + (size_t)i * 12u;
        float* o = out_org24_buf + (size_t)i * 24u;
        for (uint32_t w = 0u; w < 9u; w++) {
            uint32_t word = p[w];
            o[w * 2u]      = f16_to_f32((uint16_t)(word & 0xFFFFu));
            o[w * 2u + 1u] = f16_to_f32((uint16_t)(word >> 16u));
        }
        uint32_t w9  = p[9];
        uint32_t w10 = p[10];
        uint32_t w11 = p[11];
        // w9 bits 24..31 hold GPU chunk_sz_q + is_healing_bit; mask each RGB byte cleanly with & 0xFFu.
        o[18] = (float)(w9 & 0xFFu) / 255.0f;
        o[19] = (float)((w9 >> 8u) & 0xFFu) / 255.0f;
        o[20] = (float)((w9 >> 16u) & 0xFFu) / 255.0f;
        o[21] = (float)(w10 & 0xFFFFu);
        memcpy(&o[22], &w11, sizeof(float));
        o[23] = (float)(w10 >> 16u);
    }
}

void pelagic_pack_orgs_f32_to_u32(const float* in_org24_buf, uint32_t* out_packed12_buf, uint32_t total_orgs) {
    if (!in_org24_buf || !out_packed12_buf || total_orgs == 0u) return;
    for (uint32_t i = 0u; i < total_orgs; i++) {
        const float* o = in_org24_buf + (size_t)i * 24u;
        uint32_t* p = out_packed12_buf + (size_t)i * 12u;
        for (uint32_t w = 0u; w < 9u; w++) {
            uint32_t lo = (uint32_t)f32_to_f16(o[w * 2u]);
            uint32_t hi = (uint32_t)f32_to_f16(o[w * 2u + 1u]);
            p[w] = lo | (hi << 16u);
        }
        uint32_t r8 = (uint32_t)(clampf(o[18], 0.0f, 1.0f) * 255.0f + 0.5f);
        uint32_t g8 = (uint32_t)(clampf(o[19], 0.0f, 1.0f) * 255.0f + 0.5f);
        uint32_t b8 = (uint32_t)(clampf(o[20], 0.0f, 1.0f) * 255.0f + 0.5f);
        // Leave w9 bits 24..31 (chunk_sz_q + is_healing_bit) cleanly 0 on host pack to avoid stale bit leaks across resets.
        p[9] = (r8 & 0xFFu) | ((g8 & 0xFFu) << 8u) | ((b8 & 0xFFu) << 16u);

        uint32_t gen_u16   = (uint32_t)clampf(o[21] + 0.5f, 0.0f, 65535.0f);
        uint32_t clade_u16 = (uint32_t)clampf(o[23] + 0.5f, 0.0f, 65535.0f);
        p[10] = (gen_u16 & 0xFFFFu) | ((clade_u16 & 0xFFFFu) << 16u);

        memcpy(&p[11], &o[22], sizeof(uint32_t));
    }
}
