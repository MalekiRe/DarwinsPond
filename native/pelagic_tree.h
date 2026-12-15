#ifndef PELAGIC_TREE_H
#define PELAGIC_TREE_H

#include <stdint.h>

#define TREE_MAX_CLADES   512
#define TREE_HIST_SAMPLES 48
#define TREE_RANGE_W      20
#define TREE_RANGE_H      12
#define TREE_RANGE_CELLS  (TREE_RANGE_W * TREE_RANGE_H)
#define TREE_MAX_ERAS     32
#define TREE_TISSUE_COUNT 7
#define FOODWEB_MATRIX_N  64
#define FOODWEB_MAX_EDGES 48
#define HALL_COUNT        6
#define NICHE_MAX_DOTS    480

// Optional simulation rule bitmask (persisted per run & live-toggleable!)
enum {
    SIM_FLAG_DAY_NIGHT   = (1u << 0), // Solar Day/Night cycle
    SIM_FLAG_CLIMATE     = (1u << 1), // Slow Climate Eras (Boom / Drought / Ice Age)
    SIM_FLAG_BIOMES      = (1u << 2), // Regional Biomes (Polar / Equatorial / Deep Trench)
    SIM_FLAG_VENTS       = (1u << 3), // Hydrothermal Vents active
    SIM_FLAG_PLASTICITY  = (1u << 4), // Bounded Sensory Hebbian Plasticity
    SIM_FLAG_ABIOGENESIS = (1u << 5), // Spontaneous Abiogenesis if pop collapses
    SIM_FLAG_EGGS        = (1u << 6), // Tissue 6 Brood/Egg Sac + Physical Drifting Eggs
    SIM_FLAG_NUTRIENTS   = (1u << 7), // Local Nutrient Depletion & Corpse/Vent-to-Bloom Upwelling
    SIM_FLAG_SEXUAL      = (1u << 8)  // Option 1: Mutual N4 Contact + Gamete Energy-Share Sexual Selection
};
#define SIM_FLAG_DEFAULT (SIM_FLAG_DAY_NIGHT | SIM_FLAG_VENTS | SIM_FLAG_ABIOGENESIS | SIM_FLAG_EGGS | SIM_FLAG_NUTRIENTS | SIM_FLAG_SEXUAL)

// Genesis seeding modes in Start Menu
enum {
    GENESIS_LUCA        = 0, // Single hand-tuned barely-surviving ancestor
    GENESIS_RANDOM_SOUP = 1, // N randomized multi-founder creatures
    GENESIS_CUSTOM_ZOO  = 2  // Seed from Designer blueprint / Zoo specimen
};

// Inferred extinction cause tags for fossil clades
enum {
    EXTINCT_CAUSE_NONE       = 0,
    EXTINCT_CAUSE_STARVED    = 1,
    EXTINCT_CAUSE_PREDATED   = 2,
    EXTINCT_CAUSE_OUTCOMPETE = 3,
    EXTINCT_CAUSE_MASS_EXT   = 4
};

typedef struct PelagicTreeEra {
    float   sim_min;
    int32_t kind;      // 1=Carnivore, 2=Extinction, 3=Speciation, 4=Gen
    char    title[64];
} PelagicTreeEra;

typedef struct PelagicFoodEdge {
    int32_t pred_clade_id;
    int32_t prey_clade_id;
    float   bites_per_min;
    uint64_t total_bites;
} PelagicFoodEdge;

typedef struct PelagicHallRecord {
    int32_t  category;     // 0=Oldest, 1=Apex Hunter, 2=Prolific Parent, 3=Fastest, 4=Largest, 5=Most Complex
    int32_t  valid;
    uint32_t entity_uid;
    int32_t  gid;
    int32_t  clade_id;
    int32_t  gen;
    float    value;        // age_s, kills, births, speed, mass, segs
    float    wx;
    float    wy;
    float    diet;
    float    rgb[3];
    uint32_t body[8];
    char     sci_name[36];
} PelagicHallRecord;

typedef struct PelagicNicheDot {
    float    diet;       // 0.0 .. 1.0 (Plant -> Meat)
    float    mass;       // 0.35 .. 1.45 (adult body_scale)
    float    longevity;  // 1.10 .. 4.50
    float    repro_mat;  // 0.35 .. 0.95
    float    mut_global; // 0.15 .. 3.50
    int32_t  clade_id;
    float    rgb[3];
} PelagicNicheDot;

typedef struct PelagicClade {
    int32_t  id;            // 1-based clade ID (stored in org[23]!)
    int32_t  parent_id;     // 0 for primordial founder clades
    int32_t  depth;         // phylogenetic depth from founder (0 = founder)
    float    born_min;      // simulation minute when this species branched off
    float    extinct_min;   // < 0.0f while alive; sim_min when last individual died
    int32_t  extinct_cause; // EXTINCT_CAUSE_* (0 while alive)
    int32_t  live_pop;      // current living population
    int32_t  peak_pop;      // highest recorded living population
    int32_t  max_gen;       // highest generation reached in this clade
    float    sample_wx;     // world X of an active representative (for "Locate in Ocean")
    float    sample_wy;     // world Y of an active representative
    char     sci_name[36];  // Procedural Latin binomial (e.g. "Armora bifin", "Venomys rapida")
    char     mut_badge[20]; // Concise fork innovation badge (e.g. "+Armor", "+Venom", "+Carn", "+Brood")

    // Founding Ancestor Anatomy & Traits (frozen when this species branched off!)
    uint32_t anc_body[8];
    float    anc_diet;
    float    anc_mass;
    float    anc_arm;
    float    anc_jaw;
    float    anc_tox;
    float    anc_rgb[3];
    int32_t  anc_tissues[TREE_TISSUE_COUNT];
    int32_t  anc_segs;
    int32_t  anc_gen;

    // Current Evolved Medoid Representative (rock-steady species average!)
    uint32_t cur_body[8];
    float    cur_diet;
    float    cur_mass;
    float    cur_arm;
    float    cur_jaw;
    float    cur_tox;
    float    cur_rgb[3];
    int32_t  cur_tissues[TREE_TISSUE_COUNT];
    int32_t  cur_segs;

    // Divergence & Ecological Tag
    float    div_from_parent;
    int32_t  spec_tag;      // 0=Founder, 1=New Limb, 2=Armored, 3=Venomous, 4=Hunter, 5=Swift Fin, 6=Sensor, 7=Morph, 8=Brood

    // Tree 3.0: Synchronized Population History (for Bibites Muller Waterfall & Spindle Tree!)
    uint16_t pop_hist[TREE_HIST_SAMPLES];
    // Tree 3.0: Compact 20x12 Biogeography Range Heatmap (frozen at extinction for fossils!)
    uint8_t  range_map[TREE_RANGE_CELLS];
} PelagicClade;

// Shared terrain + modular body plan + UID helpers
float    pelagic_terrain_eval(float wx, float wy, uint32_t world_cfg);
void     pelagic_seed_body_plan(uint32_t* body8, float* org24, uint32_t seed);
void     pelagic_seed_luca_body_plan(uint32_t* body8, float* org24, uint32_t seed);
void     pelagic_analyze_body(const uint32_t* body8, int32_t out_tissues[TREE_TISSUE_COUNT], int32_t* out_segs);
uint32_t pelagic_body_get_uid(const uint32_t* body8);
uint32_t pelagic_body_get_parent_uid(const uint32_t* body8);
void     pelagic_body_set_uids(uint32_t* body8, uint32_t uid, uint32_t parent_uid);
void     pelagic_clade_make_name(PelagicClade* c);

// Live Phylogenetic Speciation Tracker API
int32_t pelagic_tree_reset(const float* org_buf, const uint32_t* body_buf, uint32_t num_basins, uint32_t bcols);
int32_t pelagic_tree_update(float sim_min, float* org_buf, const uint32_t* body_buf, uint32_t num_basins, uint32_t bcols);
int32_t pelagic_tree_get_locate(int32_t clade_id, float* out_wx, float* out_wy);
int32_t pelagic_tree_clade_count(void);
int32_t pelagic_tree_living_count(void);
const PelagicClade* pelagic_tree_get_clade(int32_t index);
const PelagicClade* pelagic_tree_find_by_id(int32_t id);
float   pelagic_tree_max_time(void);

// Phylogeny 2.0/3.0 queries (Leaderboard, Ancestor Chain, Muller History, Era Milestones, DB Sync)
int32_t pelagic_tree_top_living(int32_t* out_indices, int32_t max_k);
int32_t pelagic_tree_ancestor_chain(int32_t clade_id, int32_t* out_ids, int32_t max_len);
int32_t pelagic_tree_export_all(PelagicClade* out_buf, int32_t max_count);
int32_t pelagic_tree_import_all(const PelagicClade* in_buf, int32_t count);
int32_t pelagic_tree_pop_milestone(int32_t* out_kind, char* out_title, int32_t cap);

// Tree 3.0 Synchronized Population Timeline & Era Horizons
int32_t pelagic_tree_hist_count(void);
float   pelagic_tree_hist_time(int32_t idx);
int32_t pelagic_tree_export_hist(float* out_times, int32_t max_n);
void    pelagic_tree_import_hist(const float* in_times, int32_t count);
int32_t pelagic_tree_era_count(void);
const PelagicTreeEra* pelagic_tree_era_get(int32_t idx);
void    pelagic_tree_clear_eras(void);
void    pelagic_tree_push_era(float sim_min, int32_t kind, const char* title);

// Pelagic 3.0: Live Food Web ("Who Eats Whom") & Ocean Hall of Fame!
void    pelagic_foodweb_reset(void);
void    pelagic_foodweb_ingest(const uint32_t* matrix4096, float dt_min);
int32_t pelagic_foodweb_edge_count(void);
const PelagicFoodEdge* pelagic_foodweb_get_edge(int32_t idx);

void    pelagic_hall_reset(void);
void    pelagic_hall_update(
    const float* org_buf, const uint32_t* body_buf, const uint32_t* stats4_buf,
    uint32_t num_basins, uint32_t bcols
);
const PelagicHallRecord* pelagic_hall_get(int32_t category);

// Live Ecological Niche Scatterplot (r-vs-K Atlas, zero extra GPU downloads!)
int32_t pelagic_niche_dot_count(void);
const PelagicNicheDot* pelagic_niche_dot_get(int32_t idx);

// Packed d_org pack/unpack helpers (48B u32[12] <-> 96B f32[24] host pick buffer)
void    pelagic_unpack_packed_orgs(const uint32_t* packed12_buf, float* out_org24_buf, uint32_t total_orgs);
void    pelagic_pack_orgs_f32_to_u32(const float* in_org24_buf, uint32_t* out_packed12_buf, uint32_t total_orgs);

#endif
