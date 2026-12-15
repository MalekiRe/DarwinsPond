#ifndef PELAGIC_DB_H
#define PELAGIC_DB_H

#include <stddef.h>
#include <stdint.h>
#include "pelagic_tree.h"

#define PELAGIC_FMT_VER  4  // v4: 48B packed d_org + 128w d_weights + 16B d_stats + 16-float census

#define DB_MAX_RUNS      64
#define DB_MAX_SPECIMENS 64
#define DB_MAX_EVENTS    128

typedef struct PelagicRunInfo {
    int64_t  id;
    int64_t  created_at;
    uint32_t world_cfg;
    uint32_t sim_flags;
    char     name[48];
    int32_t  snap_count;
    int32_t  max_gen;
    int32_t  last_pop;
    float    max_sim_min;
} PelagicRunInfo;

typedef struct PelagicSpecimen {
    int64_t  id;
    char     name[48];
    int32_t  gen;
    int32_t  clade_id;
    float    diet;
    float    mass;
    float    rgb[3];
    uint32_t body[8];
    uint32_t weights[128];
    int32_t  has_weights;
    uint32_t life_state;
    uint32_t evo_gene;
} PelagicSpecimen;

typedef struct PelagicEventRow {
    int64_t id;
    int64_t run_id;
    int64_t snap_id;
    float   sim_min;
    int32_t kind;      // 0=Milestone, 1=Carnivore, 2=Extinction, 3=Speciation, 4=Gen, 5=User
    char    title[72];
} PelagicEventRow;

// Core DB lifecycle
int32_t  pelagic_db_open(const char* path, int32_t force_new, uint64_t seed, uint32_t default_world_cfg);
void     pelagic_db_close(void);
int32_t  pelagic_db_fmt_ver(void);
int32_t  pelagic_db_has_resume(void);
int32_t  pelagic_db_start_new_run(uint64_t seed, uint32_t world_cfg);
int64_t  pelagic_db_run_id(void);
int64_t  pelagic_db_cur_snap_id(void);
int32_t  pelagic_db_snap_count(void);
uint32_t pelagic_db_world_cfg(void);
uint32_t pelagic_db_sim_flags(void);
void     pelagic_db_set_sim_flags(uint32_t sim_flags);
void     pelagic_db_set_run_label(int32_t genesis_mode, uint32_t sim_flags);

// Snapshots (with optional env_zstd for sculptable terrain & hydrothermal vents!)
int32_t pelagic_db_save_snapshot(
    uint64_t tick, int32_t pop, int32_t max_gen, int32_t plasticity, float upkeep_scale, int32_t bookmarked,
    uint64_t d_fluid, size_t fluid_bytes,
    uint64_t d_org, size_t org_bytes,
    uint64_t d_brain, size_t brain_bytes,
    uint64_t d_weights, size_t weights_bytes,
    uint64_t d_body, size_t body_bytes
);
int32_t pelagic_db_save_snapshot_ext(
    uint64_t tick, int32_t pop, int32_t max_gen, int32_t plasticity, float upkeep_scale, int32_t bookmarked,
    uint64_t d_fluid, size_t fluid_bytes,
    uint64_t d_org, size_t org_bytes,
    uint64_t d_brain, size_t brain_bytes,
    uint64_t d_weights, size_t weights_bytes,
    uint64_t d_body, size_t body_bytes,
    uint64_t d_env, size_t env_bytes
);
int32_t pelagic_db_load_snapshot(
    int32_t mode,
    uint64_t* out_tick, int32_t* out_plasticity, float* out_upkeep,
    uint64_t d_fluid, size_t fluid_bytes,
    uint64_t d_org, size_t org_bytes,
    uint64_t d_brain, size_t brain_bytes,
    uint64_t d_weights, size_t weights_bytes,
    uint64_t d_body, size_t body_bytes
);
int32_t pelagic_db_load_snapshot_by_id(
    int64_t snap_id,
    uint64_t* out_tick, int32_t* out_plasticity, float* out_upkeep,
    uint64_t d_fluid, size_t fluid_bytes,
    uint64_t d_org, size_t org_bytes,
    uint64_t d_brain, size_t brain_bytes,
    uint64_t d_weights, size_t weights_bytes,
    uint64_t d_body, size_t body_bytes,
    uint64_t d_env, size_t env_bytes
);
int32_t pelagic_db_save_stats_blob(uint64_t stats_dptr, size_t stats_bytes);
int32_t pelagic_db_load_stats_blob(uint64_t stats_dptr, size_t stats_bytes);

// Census
int32_t pelagic_db_log_census(
    uint64_t tick, float sim_min,
    int32_t pop, int32_t herbs, int32_t omnis, int32_t carns,
    float avg_arm, float avg_jaw, float avg_tox,
    int32_t max_gen, uint64_t births, uint64_t bites, uint64_t migs,
    int32_t plasticity
);
int32_t pelagic_db_load_census_history(float* out_buf, int32_t max_points);
int32_t pelagic_db_log_census_life(float avg_long, float avg_rmat, float avg_mutg);
int32_t pelagic_db_load_census_life_history(float* out_buf3, int32_t max_points);

// Clade Phylogeny Persistence (Tree of Life 3.0 survives restarts & rewinds!)
int32_t pelagic_db_save_clades(const PelagicClade* clades, int32_t count);
int32_t pelagic_db_load_clades(PelagicClade* out_clades, int32_t max_count);
int32_t pelagic_db_save_clade_to_zoo(int32_t clade_id);

// Specimen Bank / Zoo Persistence
int32_t pelagic_db_save_specimen(
    const char* name, int32_t gen, int32_t clade_id, float diet, float mass,
    float r, float g, float b, const uint32_t* body8, const uint32_t* weights128
);
int32_t pelagic_db_save_selected_to_zoo_ext(
    int32_t gen, int32_t clade_id, float diet, float mass,
    float r, float g, float b, const uint32_t* body8, const uint32_t* weights128,
    uint32_t life_state, uint32_t evo_gene
);
int32_t pelagic_db_get_zoo_weights(int32_t zoo_idx, uint32_t* out_128);
int32_t pelagic_db_pack_zoo_custom(int32_t zoo_idx, uint32_t* out_16, uint32_t spawn_cnt);
int32_t pelagic_db_pack_apex_invader(uint32_t* out_16, uint32_t* out_weights128, uint32_t spawn_cnt);
int32_t pelagic_db_extract_org_weights(uint64_t d_weights, uint32_t gid, uint32_t* out_128);
int32_t pelagic_db_upload_org_weights(uint64_t d_weights, uint32_t gid, const uint32_t* in_128);
int32_t pelagic_db_list_specimens(PelagicSpecimen* out_list, int32_t max_count);
int32_t pelagic_db_delete_specimen(int64_t spec_id);
int32_t pelagic_db_specimen_count(void);
const PelagicSpecimen* pelagic_db_get_specimen_cached(int32_t index);
void    pelagic_db_refresh_caches(void);

// Milestone Event Log
int32_t pelagic_db_log_event(float sim_min, int32_t kind, const char* title, int64_t snap_id);
int32_t pelagic_db_event_count(void);
const PelagicEventRow* pelagic_db_get_event_cached(int32_t index);

// Run Manager, Forking & CSV Export
int32_t pelagic_db_run_count(void);
const PelagicRunInfo* pelagic_db_get_run_cached(int32_t index);
int32_t pelagic_db_switch_run(int64_t run_id);
int32_t pelagic_db_delete_run(int64_t run_id);
int32_t pelagic_db_fork_current_snapshot(uint64_t seed);
int32_t pelagic_db_export_census_csv(const char* csv_path);

#endif
