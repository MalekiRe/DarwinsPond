// Pelagic Automated SQLite + Zstd Persistence Module
//
// Zero-friction database persistence:
//   - Automatically opens/creates `pelagic.db` (WAL mode, crash-safe)
//   - Auto-resumes the latest saved snapshot on startup (unless `--new`)
//   - Saves zstd-compressed full GPU state (fluid, organisms, brains, weights, body, optional env)
//     automatically on interval, on F5, and on clean exit
//   - Rewinds cleanly through snapshot history (`F9` / `F10`) or jumps to any snapshot ID
//   - Persists phylogenetic clades, specimen zoo bank, milestone events, and run history
//   - Supports run switching, deletion, snapshot forking, and CSV census export
//   - Rolling autosave compaction: keeps 1 latest rolling autosave (`bookmarked=0`) per run
//     while preserving all manual F5 bookmarks (`bookmarked=1`) and daily 24h archives (`bookmarked=2`),
//     with SQLite incremental auto-vacuum reclaiming freed pages on disk

#include "pelagic_db.h"

#include <sqlite3.h>
#include <zstd.h>
#include <cuda.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct PelagicDb {
    sqlite3* db;
    int64_t  run_id;
    int64_t  cur_snap_id;
    int32_t  snap_count;
    uint32_t world_cfg;
    uint32_t sim_flags;
} PelagicDb;

static PelagicDb       g_db;
static PelagicRunInfo  g_runs_cache[DB_MAX_RUNS];
static int32_t         g_runs_count = 0;
static PelagicSpecimen g_spec_cache[DB_MAX_SPECIMENS];
static int32_t         g_spec_count = 0;
static PelagicEventRow g_ev_cache[DB_MAX_EVENTS];
static int32_t         g_ev_count = 0;

static void copy_str_trunc(char* dst, size_t dst_cap, const char* src) {
    if (!dst || dst_cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t n = strlen(src);
    if (n >= dst_cap) n = dst_cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void build_run_name(uint32_t world_cfg, char* out, size_t cap) {
    if (!out || cap == 0) return;
    uint32_t bcols  = world_cfg & 255u;
    uint32_t wstyle = (world_cfg >> 16u) & 15u;
    const char* sz_s = (bcols <= 12u) ? "Small 3.8k" :
                       (bcols <= 24u) ? "Med 15k" :
                       (bcols <= 34u) ? "Large 34k" : "Mega 65k";
    const char* st_s = (wstyle == 0u) ? "Archipelago" :
                       (wstyle == 1u) ? "Atolls" : "Open Sea";
    snprintf(out, cap, "%s · %s", sz_s, st_s);
}

static void build_lab_notebook_name(
    uint32_t world_cfg, int32_t genesis_mode, uint32_t sim_flags,
    char* out, size_t cap
) {
    if (!out || cap == 0) return;
    uint32_t bcols  = world_cfg & 255u;
    uint32_t wstyle = (world_cfg >> 16u) & 15u;

    const char* sz_s  = (bcols <= 12u) ? "3.8k" :
                        (bcols <= 24u) ? "15k" :
                        (bcols <= 34u) ? "34k" : "65k";
    const char* st_s  = (wstyle == 0u) ? "Archip" :
                        (wstyle == 1u) ? "Atolls" : "Open";
    const char* gen_s = (genesis_mode == GENESIS_RANDOM_SOUP) ? "Soup" :
                        (genesis_mode == GENESIS_CUSTOM_ZOO)  ? "Custom" : "LUCA";

    int n = snprintf(out, cap, "%s %s · %s", sz_s, st_s, gen_s);
    if (n < 0) {
        out[0] = '\0';
        return;
    }
    size_t pos = (size_t)n;
    if (pos >= cap - 1) return;

    static const uint32_t rule_bits[7] = {
        SIM_FLAG_BIOMES,
        SIM_FLAG_CLIMATE,
        SIM_FLAG_EGGS,
        SIM_FLAG_PLASTICITY,
        SIM_FLAG_DAY_NIGHT,
        SIM_FLAG_VENTS,
        SIM_FLAG_ABIOGENESIS
    };
    static const char* const rule_tags[7] = {
        "Biomes", "Clim", "Eggs", "Plast", "Day", "Vents", "Abio"
    };

    int added = 0;
    for (int i = 0; i < 7 && added < 3; i++) {
        if ((sim_flags & rule_bits[i]) == 0u) continue;
        const char* sep = (added == 0) ? " · " : "+";
        size_t slen = strlen(sep);
        size_t tlen = strlen(rule_tags[i]);
        if (pos + slen + tlen >= cap) break;
        memcpy(out + pos, sep, slen);
        pos += slen;
        memcpy(out + pos, rule_tags[i], tlen);
        pos += tlen;
        out[pos] = '\0';
        added++;
    }
    if (added == 0) {
        const char* classic = " · Classic";
        size_t clen = strlen(classic);
        if (pos + clen < cap) {
            memcpy(out + pos, classic, clen);
            pos += clen;
            out[pos] = '\0';
        }
    }
}

static int exec_sql(sqlite3* db, const char* sql) {
    char* err = NULL;
    int rc = sqlite3_exec(db, sql, NULL, NULL, &err);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "[pelagic-db] SQL error: %s\n", err ? err : sqlite3_errmsg(db));
        if (err) sqlite3_free(err);
        return -1;
    }
    return 0;
}

static int exec_delete_by_run(sqlite3* db, const char* sql, int64_t run_id) {
    sqlite3_stmt* st = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, run_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return (rc == SQLITE_DONE) ? 0 : -2;
}

int32_t pelagic_db_open(const char* path, int32_t force_new, uint64_t seed, uint32_t default_world_cfg) {
    memset(&g_db, 0, sizeof(g_db));
    g_runs_count = 0;
    g_spec_count = 0;
    g_ev_count = 0;
    g_db.world_cfg = default_world_cfg;
    g_db.sim_flags = SIM_FLAG_DEFAULT;
    if (!path || !path[0]) path = "pelagic.db";

    if (sqlite3_open(path, &g_db.db) != SQLITE_OK) {
        fprintf(stderr, "[pelagic-db] failed to open %s: %s\n", path, sqlite3_errmsg(g_db.db));
        if (g_db.db) {
            sqlite3_close(g_db.db);
            g_db.db = NULL;
        }
        return -1;
    }
    sqlite3_busy_timeout(g_db.db, 3000);

    const char* schema =
        "PRAGMA auto_vacuum=INCREMENTAL;"
        "PRAGMA journal_mode=WAL;"
        "PRAGMA synchronous=NORMAL;"
        "CREATE TABLE IF NOT EXISTS runs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  created_at INTEGER NOT NULL,"
        "  seed INTEGER NOT NULL,"
        "  world_cfg INTEGER NOT NULL DEFAULT 132618,"
        "  sim_flags INTEGER DEFAULT 105,"
        "  name TEXT NOT NULL DEFAULT '',"
        "  fmt_ver INTEGER DEFAULT 4"
        ");"
        "CREATE TABLE IF NOT EXISTS snapshots ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  run_id INTEGER NOT NULL,"
        "  tick INTEGER NOT NULL,"
        "  pop INTEGER NOT NULL,"
        "  max_gen INTEGER NOT NULL,"
        "  plasticity INTEGER NOT NULL,"
        "  upkeep_scale REAL NOT NULL,"
        "  bookmarked INTEGER NOT NULL DEFAULT 0,"
        "  created_at INTEGER NOT NULL,"
        "  fluid_zstd BLOB NOT NULL,"
        "  org_zstd BLOB NOT NULL,"
        "  brain_zstd BLOB NOT NULL,"
        "  weights_zstd BLOB NOT NULL,"
        "  body_zstd BLOB,"
        "  env_zstd BLOB,"
        "  stats_zstd BLOB,"
        "  fmt_ver INTEGER DEFAULT 4"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_snap_run ON snapshots(run_id, id DESC);"
        "CREATE TABLE IF NOT EXISTS census ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  run_id INTEGER NOT NULL,"
        "  tick INTEGER NOT NULL,"
        "  sim_min REAL NOT NULL,"
        "  pop INTEGER NOT NULL,"
        "  herbs INTEGER NOT NULL,"
        "  omnis INTEGER NOT NULL,"
        "  carns INTEGER NOT NULL,"
        "  avg_arm REAL NOT NULL,"
        "  avg_jaw REAL NOT NULL,"
        "  avg_tox REAL NOT NULL,"
        "  max_gen INTEGER NOT NULL,"
        "  births INTEGER NOT NULL,"
        "  bites INTEGER NOT NULL,"
        "  migs INTEGER NOT NULL,"
        "  plasticity INTEGER NOT NULL,"
        "  avg_long REAL DEFAULT 1.45,"
        "  avg_rmat REAL DEFAULT 0.65,"
        "  avg_mutg REAL DEFAULT 1.0"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_census_run ON census(run_id, id DESC);"
        "CREATE TABLE IF NOT EXISTS clades ("
        "  run_id INTEGER NOT NULL,"
        "  clade_id INTEGER NOT NULL,"
        "  data BLOB NOT NULL,"
        "  extinct_cause INTEGER NOT NULL DEFAULT 0,"
        "  mutation_note TEXT NOT NULL DEFAULT '',"
        "  pop_hist_blob BLOB,"
        "  range_blob BLOB,"
        "  PRIMARY KEY(run_id, clade_id)"
        ");"
        "CREATE TABLE IF NOT EXISTS tree_meta ("
        "  run_id INTEGER PRIMARY KEY,"
        "  hist_count INTEGER NOT NULL DEFAULT 0,"
        "  hist_times_blob BLOB"
        ");"
        "CREATE TABLE IF NOT EXISTS specimens ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  created_at INTEGER NOT NULL,"
        "  name TEXT NOT NULL,"
        "  gen INTEGER NOT NULL,"
        "  clade_id INTEGER NOT NULL,"
        "  diet REAL NOT NULL,"
        "  mass REAL NOT NULL,"
        "  r REAL NOT NULL,"
        "  g REAL NOT NULL,"
        "  b REAL NOT NULL,"
        "  body_blob BLOB NOT NULL,"
        "  weights_blob BLOB,"
        "  life_state INTEGER DEFAULT 436211711,"
        "  evo_gene INTEGER DEFAULT 1246925856"
        ");"
        "CREATE TABLE IF NOT EXISTS events ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  run_id INTEGER NOT NULL,"
        "  snap_id INTEGER NOT NULL DEFAULT 0,"
        "  sim_min REAL NOT NULL,"
        "  kind INTEGER NOT NULL,"
        "  title TEXT NOT NULL"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_events_run ON events(run_id, id DESC);";
    if (exec_sql(g_db.db, schema) != 0) return -2;

    // One-time upgrade for pre-existing DBs created without incremental auto-vacuum
    {
        sqlite3_stmt* av = NULL;
        int av_mode = 0;
        if (sqlite3_prepare_v2(g_db.db, "PRAGMA auto_vacuum;", -1, &av, NULL) == SQLITE_OK) {
            if (sqlite3_step(av) == SQLITE_ROW) av_mode = sqlite3_column_int(av, 0);
            sqlite3_finalize(av);
        }
        if (av_mode != 2) {
            sqlite3_exec(g_db.db, "PRAGMA auto_vacuum=INCREMENTAL; VACUUM;", NULL, NULL, NULL);
        }
    }

    // Safe idempotent schema migrations for pre-existing pelagic.db databases
    sqlite3_exec(g_db.db, "ALTER TABLE runs ADD COLUMN world_cfg INTEGER NOT NULL DEFAULT 132618;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE runs ADD COLUMN sim_flags INTEGER DEFAULT 105;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE runs ADD COLUMN name TEXT NOT NULL DEFAULT '';", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE snapshots ADD COLUMN body_zstd BLOB;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE snapshots ADD COLUMN env_zstd BLOB;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE snapshots ADD COLUMN stats_zstd BLOB;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE clades ADD COLUMN extinct_cause INTEGER NOT NULL DEFAULT 0;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE clades ADD COLUMN mutation_note TEXT NOT NULL DEFAULT '';", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE clades ADD COLUMN pop_hist_blob BLOB;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE clades ADD COLUMN range_blob BLOB;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE specimens ADD COLUMN life_state INTEGER DEFAULT 436211711;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE specimens ADD COLUMN evo_gene INTEGER DEFAULT 1246925856;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE census ADD COLUMN avg_long REAL DEFAULT 1.45;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE census ADD COLUMN avg_rmat REAL DEFAULT 0.65;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE census ADD COLUMN avg_mutg REAL DEFAULT 1.0;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE runs ADD COLUMN fmt_ver INTEGER DEFAULT 0;", NULL, NULL, NULL);
    sqlite3_exec(g_db.db, "ALTER TABLE snapshots ADD COLUMN fmt_ver INTEGER DEFAULT 0;", NULL, NULL, NULL);

    // Automatically eliminate incompatible old-version runs & snapshots (preserving Zoo specimens!)
    {
        int32_t purged_snaps = 0;
        int32_t purged_runs  = 0;
        if (exec_sql(g_db.db, "BEGIN IMMEDIATE;") == 0) {
            sqlite3_stmt* dst = NULL;
            if (sqlite3_prepare_v2(g_db.db,
                    "DELETE FROM snapshots WHERE COALESCE(fmt_ver, 0) != ?;",
                    -1, &dst, NULL) == SQLITE_OK) {
                sqlite3_bind_int(dst, 1, PELAGIC_FMT_VER);
                if (sqlite3_step(dst) == SQLITE_DONE) purged_snaps += sqlite3_changes(g_db.db);
                sqlite3_finalize(dst);
            }
            static const char* const orphan_sqls[5] = {
                "DELETE FROM census WHERE run_id IN (SELECT id FROM runs WHERE COALESCE(fmt_ver, 0) != ?);",
                "DELETE FROM clades WHERE run_id IN (SELECT id FROM runs WHERE COALESCE(fmt_ver, 0) != ?);",
                "DELETE FROM tree_meta WHERE run_id IN (SELECT id FROM runs WHERE COALESCE(fmt_ver, 0) != ?);",
                "DELETE FROM events WHERE run_id IN (SELECT id FROM runs WHERE COALESCE(fmt_ver, 0) != ?);",
                "DELETE FROM snapshots WHERE run_id IN (SELECT id FROM runs WHERE COALESCE(fmt_ver, 0) != ?);"
            };
            for (int i = 0; i < 5; i++) {
                sqlite3_stmt* ost = NULL;
                if (sqlite3_prepare_v2(g_db.db, orphan_sqls[i], -1, &ost, NULL) == SQLITE_OK) {
                    sqlite3_bind_int(ost, 1, PELAGIC_FMT_VER);
                    if (sqlite3_step(ost) == SQLITE_DONE && i == 4) {
                        purged_snaps += sqlite3_changes(g_db.db);
                    }
                    sqlite3_finalize(ost);
                }
            }
            if (sqlite3_prepare_v2(g_db.db,
                    "DELETE FROM runs WHERE COALESCE(fmt_ver, 0) != ?;",
                    -1, &dst, NULL) == SQLITE_OK) {
                sqlite3_bind_int(dst, 1, PELAGIC_FMT_VER);
                if (sqlite3_step(dst) == SQLITE_DONE) purged_runs = sqlite3_changes(g_db.db);
                sqlite3_finalize(dst);
            }
            // Defensive cleanup of any dangling child rows referencing deleted runs
            sqlite3_exec(g_db.db, "DELETE FROM snapshots WHERE run_id NOT IN (SELECT id FROM runs);", NULL, NULL, NULL);
            sqlite3_exec(g_db.db, "DELETE FROM census WHERE run_id NOT IN (SELECT id FROM runs);", NULL, NULL, NULL);
            sqlite3_exec(g_db.db, "DELETE FROM clades WHERE run_id NOT IN (SELECT id FROM runs);", NULL, NULL, NULL);
            sqlite3_exec(g_db.db, "DELETE FROM tree_meta WHERE run_id NOT IN (SELECT id FROM runs);", NULL, NULL, NULL);
            sqlite3_exec(g_db.db, "DELETE FROM events WHERE run_id NOT IN (SELECT id FROM runs);", NULL, NULL, NULL);
            if (exec_sql(g_db.db, "COMMIT;") != 0) {
                exec_sql(g_db.db, "ROLLBACK;");
            } else if (purged_snaps > 0 || purged_runs > 0) {
                sqlite3_exec(g_db.db, "PRAGMA incremental_vacuum(0);", NULL, NULL, NULL);
                fprintf(stderr, "[pelagic-db] Purged %d incompatible legacy run(s) & %d snapshot(s) (fmt_ver != %d; Zoo specimens preserved)\n",
                        purged_runs, purged_snaps, PELAGIC_FMT_VER);
            }
        }
    }

    if (!force_new) {
        sqlite3_stmt* st = NULL;
        if (sqlite3_prepare_v2(g_db.db,
                "SELECT s.run_id, s.id, COALESCE(r.world_cfg, 132618), COALESCE(r.sim_flags, 105) "
                "FROM snapshots s INNER JOIN runs r ON r.id = s.run_id "
                "WHERE s.fmt_ver = ? AND r.fmt_ver = ? "
                "ORDER BY s.id DESC LIMIT 1;", -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int(st, 1, PELAGIC_FMT_VER);
            sqlite3_bind_int(st, 2, PELAGIC_FMT_VER);
            if (sqlite3_step(st) == SQLITE_ROW) {
                g_db.run_id = sqlite3_column_int64(st, 0);
                g_db.cur_snap_id = sqlite3_column_int64(st, 1);
                g_db.world_cfg = (uint32_t)sqlite3_column_int64(st, 2);
                g_db.sim_flags = (uint32_t)sqlite3_column_int64(st, 3);
            }
            sqlite3_finalize(st);
        }
    }

    if (g_db.run_id == 0) {
        char def_name[48];
        build_run_name(default_world_cfg, def_name, sizeof(def_name));
        sqlite3_stmt* st = NULL;
        if (sqlite3_prepare_v2(g_db.db, "INSERT INTO runs(created_at, seed, world_cfg, sim_flags, name, fmt_ver) VALUES(?, ?, ?, ?, ?, ?);", -1, &st, NULL) != SQLITE_OK)
            return -3;
        sqlite3_bind_int64(st, 1, (int64_t)time(NULL));
        sqlite3_bind_int64(st, 2, (int64_t)seed);
        sqlite3_bind_int64(st, 3, (int64_t)default_world_cfg);
        sqlite3_bind_int64(st, 4, (int64_t)g_db.sim_flags);
        sqlite3_bind_text(st, 5, def_name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 6, PELAGIC_FMT_VER);
        if (sqlite3_step(st) != SQLITE_DONE) { sqlite3_finalize(st); return -4; }
        sqlite3_finalize(st);
        g_db.run_id = sqlite3_last_insert_rowid(g_db.db);
        g_db.cur_snap_id = 0;
        g_db.world_cfg = default_world_cfg;
        fprintf(stderr, "[pelagic-db] Opened %s (new run #%lld, fmt_ver=%d, world_cfg=0x%x, sim_flags=0x%x)\n",
                path, (long long)g_db.run_id, PELAGIC_FMT_VER, g_db.world_cfg, g_db.sim_flags);
    } else {
        sqlite3_stmt* st = NULL;
        if (sqlite3_prepare_v2(g_db.db, "SELECT COUNT(*) FROM snapshots WHERE run_id=? AND fmt_ver=?;", -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, g_db.run_id);
            sqlite3_bind_int(st, 2, PELAGIC_FMT_VER);
            if (sqlite3_step(st) == SQLITE_ROW) g_db.snap_count = sqlite3_column_int(st, 0);
            sqlite3_finalize(st);
        }
        fprintf(stderr, "[pelagic-db] Opened %s (resuming run #%lld, fmt_ver=%d, latest snapshot #%lld, %d saved, world_cfg=0x%x, sim_flags=0x%x)\n",
                path, (long long)g_db.run_id, PELAGIC_FMT_VER, (long long)g_db.cur_snap_id, g_db.snap_count, g_db.world_cfg, g_db.sim_flags);
    }

    pelagic_db_refresh_caches();
    return 0;
}

int32_t pelagic_db_fmt_ver(void) { return PELAGIC_FMT_VER; }
int32_t pelagic_db_has_resume(void) { return (g_db.cur_snap_id > 0) ? 1 : 0; }
int64_t pelagic_db_run_id(void) { return g_db.run_id; }
int64_t pelagic_db_cur_snap_id(void) { return g_db.cur_snap_id; }
int32_t pelagic_db_snap_count(void) { return g_db.snap_count; }
uint32_t pelagic_db_world_cfg(void) { return g_db.world_cfg; }
uint32_t pelagic_db_sim_flags(void) { return g_db.sim_flags; }

void pelagic_db_set_sim_flags(uint32_t sim_flags) {
    g_db.sim_flags = sim_flags;
    if (g_db.db && g_db.run_id > 0) {
        sqlite3_stmt* st = NULL;
        if (sqlite3_prepare_v2(g_db.db, "UPDATE runs SET sim_flags=? WHERE id=?;", -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, (int64_t)sim_flags);
            sqlite3_bind_int64(st, 2, g_db.run_id);
            sqlite3_step(st);
            sqlite3_finalize(st);
        }
        pelagic_db_refresh_caches();
    }
}

void pelagic_db_set_run_label(int32_t genesis_mode, uint32_t sim_flags) {
    g_db.sim_flags = sim_flags;
    if (!g_db.db || g_db.run_id <= 0) return;

    char label[48];
    build_lab_notebook_name(g_db.world_cfg, genesis_mode, sim_flags, label, sizeof(label));

    sqlite3_stmt* st = NULL;
    if (sqlite3_prepare_v2(g_db.db, "UPDATE runs SET name=?, sim_flags=? WHERE id=?;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, label, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(st, 2, (int64_t)sim_flags);
        sqlite3_bind_int64(st, 3, g_db.run_id);
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
    pelagic_db_refresh_caches();
}

int32_t pelagic_db_start_new_run(uint64_t seed, uint32_t world_cfg) {
    if (!g_db.db) return -1;
    char def_name[48];
    build_run_name(world_cfg, def_name, sizeof(def_name));
    sqlite3_stmt* st = NULL;
    if (sqlite3_prepare_v2(g_db.db, "INSERT INTO runs(created_at, seed, world_cfg, sim_flags, name, fmt_ver) VALUES(?, ?, ?, ?, ?, ?);", -1, &st, NULL) != SQLITE_OK)
        return -2;
    sqlite3_bind_int64(st, 1, (int64_t)time(NULL));
    sqlite3_bind_int64(st, 2, (int64_t)seed);
    sqlite3_bind_int64(st, 3, (int64_t)world_cfg);
    sqlite3_bind_int64(st, 4, (int64_t)g_db.sim_flags);
    sqlite3_bind_text(st, 5, def_name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 6, PELAGIC_FMT_VER);
    if (sqlite3_step(st) != SQLITE_DONE) { sqlite3_finalize(st); return -3; }
    sqlite3_finalize(st);
    g_db.run_id = sqlite3_last_insert_rowid(g_db.db);
    g_db.cur_snap_id = 0;
    g_db.snap_count = 0;
    g_db.world_cfg = world_cfg;
    pelagic_db_refresh_caches();
    return 0;
}

static int compress_dptr(uint64_t dptr, size_t raw_bytes, void** out_buf, size_t* out_len) {
    void* raw = malloc(raw_bytes);
    if (!raw) return -1;
    if (cuMemcpyDtoH(raw, (CUdeviceptr)dptr, raw_bytes) != CUDA_SUCCESS) {
        free(raw);
        return -2;
    }
    size_t cap = ZSTD_compressBound(raw_bytes);
    void* dst = malloc(cap);
    if (!dst) { free(raw); return -3; }
    size_t csz = ZSTD_compress(dst, cap, raw, raw_bytes, 1);
    free(raw);
    if (ZSTD_isError(csz)) { free(dst); return -4; }
    *out_buf = dst;
    *out_len = csz;
    return 0;
}

static int decompress_to_dptr(const void* blob, size_t blob_len, uint64_t dptr, size_t expected_bytes) {
    void* raw = malloc(expected_bytes);
    if (!raw) return -1;
    size_t dsz = ZSTD_decompress(raw, expected_bytes, blob, blob_len);
    if (ZSTD_isError(dsz) || dsz != expected_bytes) {
        free(raw);
        return -2;
    }
    CUresult rc = cuMemcpyHtoD((CUdeviceptr)dptr, raw, expected_bytes);
    free(raw);
    return (rc == CUDA_SUCCESS) ? 0 : -3;
}

int32_t pelagic_db_save_snapshot_ext(
    uint64_t tick,
    int32_t pop,
    int32_t max_gen,
    int32_t plasticity,
    float upkeep_scale,
    int32_t bookmarked,
    uint64_t d_fluid, size_t fluid_bytes,
    uint64_t d_org, size_t org_bytes,
    uint64_t d_brain, size_t brain_bytes,
    uint64_t d_weights, size_t weights_bytes,
    uint64_t d_body, size_t body_bytes,
    uint64_t d_env, size_t env_bytes
) {
    if (!g_db.db) return -1;

    void *cf = NULL, *co = NULL, *cb = NULL, *cw = NULL, *cbd = NULL, *ce = NULL;
    size_t lcf = 0, lco = 0, lcb = 0, lcw = 0, lcbd = 0, lce = 0;

    if (compress_dptr(d_fluid, fluid_bytes, &cf, &lcf) != 0) goto fail;
    if (compress_dptr(d_org, org_bytes, &co, &lco) != 0) goto fail;
    if (compress_dptr(d_brain, brain_bytes, &cb, &lcb) != 0) goto fail;
    if (compress_dptr(d_weights, weights_bytes, &cw, &lcw) != 0) goto fail;
    if (d_body != 0 && body_bytes > 0) {
        if (compress_dptr(d_body, body_bytes, &cbd, &lcbd) != 0) goto fail;
    }
    if (d_env != 0 && env_bytes > 0) {
        if (compress_dptr(d_env, env_bytes, &ce, &lce) != 0) goto fail;
    }

    // Atomic rolling autosave compaction inside a single transaction:
    //   bookmarked == 0: rolling autosave — delete prior rolling autosave(s) for this run
    //                    before inserting the new one so SQLite immediately reuses freed pages
    //                    while AUTOINCREMENT advances cur_snap_id monotonically.
    //   bookmarked == 1: explicit F5 user bookmark — NEVER auto-pruned.
    //   bookmarked == 2: daily 24-sim-hour archive — NEVER auto-pruned.
    if (exec_sql(g_db.db, "BEGIN IMMEDIATE;") != 0) goto fail;

    int32_t pruned_auto = 0;
    if (bookmarked == 0) {
        sqlite3_stmt* pr = NULL;
        if (sqlite3_prepare_v2(g_db.db,
                "DELETE FROM snapshots WHERE run_id=? AND bookmarked=0;",
                -1, &pr, NULL) != SQLITE_OK) {
            exec_sql(g_db.db, "ROLLBACK;");
            goto fail;
        }
        sqlite3_bind_int64(pr, 1, g_db.run_id);
        int prc = sqlite3_step(pr);
        sqlite3_finalize(pr);
        if (prc != SQLITE_DONE) {
            exec_sql(g_db.db, "ROLLBACK;");
            goto fail;
        }
        pruned_auto = sqlite3_changes(g_db.db);
    }

    sqlite3_stmt* st = NULL;
    const char* sql =
        "INSERT INTO snapshots(run_id, tick, pop, max_gen, plasticity, upkeep_scale, bookmarked, created_at,"
        " fluid_zstd, org_zstd, brain_zstd, weights_zstd, body_zstd, env_zstd, fmt_ver)"
        " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";
    if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) != SQLITE_OK) {
        exec_sql(g_db.db, "ROLLBACK;");
        goto fail;
    }
    sqlite3_bind_int64(st, 1, g_db.run_id);
    sqlite3_bind_int64(st, 2, (int64_t)tick);
    sqlite3_bind_int(st, 3, pop);
    sqlite3_bind_int(st, 4, max_gen);
    sqlite3_bind_int(st, 5, plasticity);
    sqlite3_bind_double(st, 6, (double)upkeep_scale);
    sqlite3_bind_int(st, 7, bookmarked);
    sqlite3_bind_int64(st, 8, (int64_t)time(NULL));
    sqlite3_bind_blob(st, 9, cf, (int)lcf, SQLITE_STATIC);
    sqlite3_bind_blob(st, 10, co, (int)lco, SQLITE_STATIC);
    sqlite3_bind_blob(st, 11, cb, (int)lcb, SQLITE_STATIC);
    sqlite3_bind_blob(st, 12, cw, (int)lcw, SQLITE_STATIC);
    if (cbd && lcbd > 0) {
        sqlite3_bind_blob(st, 13, cbd, (int)lcbd, SQLITE_STATIC);
    } else {
        sqlite3_bind_null(st, 13);
    }
    if (ce && lce > 0) {
        sqlite3_bind_blob(st, 14, ce, (int)lce, SQLITE_STATIC);
    } else {
        sqlite3_bind_null(st, 14);
    }
    sqlite3_bind_int(st, 15, PELAGIC_FMT_VER);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    free(cf); free(co); free(cb); free(cw); free(cbd); free(ce);
    if (rc != SQLITE_DONE) {
        exec_sql(g_db.db, "ROLLBACK;");
        return -5;
    }

    int64_t new_snap_id = sqlite3_last_insert_rowid(g_db.db);
    if (exec_sql(g_db.db, "COMMIT;") != 0) {
        exec_sql(g_db.db, "ROLLBACK;");
        return -6;
    }

    g_db.cur_snap_id = new_snap_id;

    // Reclaim any leftover freed pages back to disk when rolling autosave(s) were replaced
    if (pruned_auto > 0) {
        sqlite3_exec(g_db.db, "PRAGMA incremental_vacuum(0);", NULL, NULL, NULL);
    }

    sqlite3_stmt* cs = NULL;
    if (sqlite3_prepare_v2(g_db.db, "SELECT COUNT(*) FROM snapshots WHERE run_id=? AND fmt_ver=?;", -1, &cs, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(cs, 1, g_db.run_id);
        sqlite3_bind_int(cs, 2, PELAGIC_FMT_VER);
        if (sqlite3_step(cs) == SQLITE_ROW) g_db.snap_count = sqlite3_column_int(cs, 0);
        sqlite3_finalize(cs);
    }
    pelagic_db_refresh_caches();
    return (int32_t)((lcf + lco + lcb + lcw + lcbd + lce) / 1024u);

fail:
    free(cf); free(co); free(cb); free(cw); free(cbd); free(ce);
    return -10;
}

int32_t pelagic_db_save_snapshot(
    uint64_t tick,
    int32_t pop,
    int32_t max_gen,
    int32_t plasticity,
    float upkeep_scale,
    int32_t bookmarked,
    uint64_t d_fluid, size_t fluid_bytes,
    uint64_t d_org, size_t org_bytes,
    uint64_t d_brain, size_t brain_bytes,
    uint64_t d_weights, size_t weights_bytes,
    uint64_t d_body, size_t body_bytes
) {
    return pelagic_db_save_snapshot_ext(
        tick, pop, max_gen, plasticity, upkeep_scale, bookmarked,
        d_fluid, fluid_bytes,
        d_org, org_bytes,
        d_brain, brain_bytes,
        d_weights, weights_bytes,
        d_body, body_bytes,
        0, 0
    );
}

static int32_t load_snap_stmt(
    sqlite3_stmt* st,
    uint64_t* out_tick,
    int32_t* out_plasticity,
    float* out_upkeep,
    uint64_t d_fluid, size_t fluid_bytes,
    uint64_t d_org, size_t org_bytes,
    uint64_t d_brain, size_t brain_bytes,
    uint64_t d_weights, size_t weights_bytes,
    uint64_t d_body, size_t body_bytes,
    uint64_t d_env, size_t env_bytes
) {
    int64_t sid = sqlite3_column_int64(st, 0);
    int64_t tick = sqlite3_column_int64(st, 1);
    int32_t plast = sqlite3_column_int(st, 2);
    float upkeep = (float)sqlite3_column_double(st, 3);

    const void* bf = sqlite3_column_blob(st, 4); int lbf = sqlite3_column_bytes(st, 4);
    const void* bo = sqlite3_column_blob(st, 5); int lbo = sqlite3_column_bytes(st, 5);
    const void* bb = sqlite3_column_blob(st, 6); int lbb = sqlite3_column_bytes(st, 6);
    const void* bw = sqlite3_column_blob(st, 7); int lbw = sqlite3_column_bytes(st, 7);
    const void* bd = sqlite3_column_blob(st, 8); int lbd = sqlite3_column_bytes(st, 8);
    const void* be = sqlite3_column_blob(st, 9); int lbe = sqlite3_column_bytes(st, 9);

    if (decompress_to_dptr(bf, (size_t)lbf, d_fluid, fluid_bytes) != 0) return -11;
    if (decompress_to_dptr(bo, (size_t)lbo, d_org, org_bytes) != 0) return -12;
    if (decompress_to_dptr(bb, (size_t)lbb, d_brain, brain_bytes) != 0) return -13;
    if (decompress_to_dptr(bw, (size_t)lbw, d_weights, weights_bytes) != 0) return -14;

    int32_t legacy_body = 0;
    if (d_body != 0 && body_bytes > 0) {
        if (bd && lbd > 0) {
            if (decompress_to_dptr(bd, (size_t)lbd, d_body, body_bytes) != 0) legacy_body = 1;
        } else {
            legacy_body = 1;
        }
    }

    if (d_env != 0 && env_bytes > 0) {
        if (be && lbe > 0) {
            if (decompress_to_dptr(be, (size_t)lbe, d_env, env_bytes) != 0) {
                (void)cuMemsetD8((CUdeviceptr)d_env, 0, env_bytes);
            }
        } else {
            (void)cuMemsetD8((CUdeviceptr)d_env, 0, env_bytes);
        }
    }

    g_db.cur_snap_id = sid;
    if (out_tick) *out_tick = (uint64_t)tick;
    if (out_plasticity) *out_plasticity = plast;
    if (out_upkeep) *out_upkeep = upkeep;
    return legacy_body;
}

int32_t pelagic_db_load_snapshot_by_id(
    int64_t snap_id,
    uint64_t* out_tick,
    int32_t* out_plasticity,
    float* out_upkeep,
    uint64_t d_fluid, size_t fluid_bytes,
    uint64_t d_org, size_t org_bytes,
    uint64_t d_brain, size_t brain_bytes,
    uint64_t d_weights, size_t weights_bytes,
    uint64_t d_body, size_t body_bytes,
    uint64_t d_env, size_t env_bytes
) {
    if (!g_db.db) return -1;
    sqlite3_stmt* st = NULL;
    const char* sql = NULL;
    if (snap_id <= 0) {
        sql = "SELECT id, tick, plasticity, upkeep_scale, fluid_zstd, org_zstd, brain_zstd, weights_zstd, body_zstd, env_zstd "
              "FROM snapshots WHERE run_id=? AND fmt_ver=? ORDER BY id DESC LIMIT 1;";
    } else {
        sql = "SELECT id, tick, plasticity, upkeep_scale, fluid_zstd, org_zstd, brain_zstd, weights_zstd, body_zstd, env_zstd "
              "FROM snapshots WHERE id=? AND fmt_ver=? LIMIT 1;";
    }
    if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) != SQLITE_OK) return -2;
    sqlite3_bind_int64(st, 1, (snap_id <= 0) ? g_db.run_id : snap_id);
    sqlite3_bind_int(st, 2, PELAGIC_FMT_VER);

    int32_t rc = -3;
    if (sqlite3_step(st) == SQLITE_ROW) {
        rc = load_snap_stmt(st, out_tick, out_plasticity, out_upkeep,
                            d_fluid, fluid_bytes, d_org, org_bytes, d_brain, brain_bytes,
                            d_weights, weights_bytes, d_body, body_bytes, d_env, env_bytes);
    }
    sqlite3_finalize(st);
    return rc;
}

int32_t pelagic_db_load_snapshot(
    int32_t mode, // 0 = latest in run, -1 = previous (rewind!), +1 = next (forward!)
    uint64_t* out_tick,
    int32_t* out_plasticity,
    float* out_upkeep,
    uint64_t d_fluid, size_t fluid_bytes,
    uint64_t d_org, size_t org_bytes,
    uint64_t d_brain, size_t brain_bytes,
    uint64_t d_weights, size_t weights_bytes,
    uint64_t d_body, size_t body_bytes
) {
    if (mode == 0) {
        return pelagic_db_load_snapshot_by_id(
            0, out_tick, out_plasticity, out_upkeep,
            d_fluid, fluid_bytes, d_org, org_bytes, d_brain, brain_bytes,
            d_weights, weights_bytes, d_body, body_bytes, 0, 0
        );
    }
    if (!g_db.db) return -1;
    const char* sql = (mode < 0)
        ? "SELECT id FROM snapshots WHERE run_id=? AND fmt_ver=? AND id < ? ORDER BY id DESC LIMIT 1;"
        : "SELECT id FROM snapshots WHERE run_id=? AND fmt_ver=? AND id > ? ORDER BY id ASC LIMIT 1;";
    sqlite3_stmt* st = NULL;
    if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) != SQLITE_OK) return -2;
    sqlite3_bind_int64(st, 1, g_db.run_id);
    sqlite3_bind_int(st, 2, PELAGIC_FMT_VER);
    sqlite3_bind_int64(st, 3, g_db.cur_snap_id);
    int64_t target_id = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        target_id = sqlite3_column_int64(st, 0);
    }
    sqlite3_finalize(st);
    if (target_id <= 0) return -3;
    return pelagic_db_load_snapshot_by_id(
        target_id, out_tick, out_plasticity, out_upkeep,
        d_fluid, fluid_bytes, d_org, org_bytes, d_brain, brain_bytes,
        d_weights, weights_bytes, d_body, body_bytes, 0, 0
    );
}

int32_t pelagic_db_save_stats_blob(uint64_t stats_dptr, size_t stats_bytes) {
    if (!g_db.db || g_db.cur_snap_id <= 0 || stats_dptr == 0 || stats_bytes == 0) return -1;

    void* cs = NULL;
    size_t lcs = 0;
    if (compress_dptr(stats_dptr, stats_bytes, &cs, &lcs) != 0) return -2;

    sqlite3_stmt* st = NULL;
    if (sqlite3_prepare_v2(g_db.db, "UPDATE snapshots SET stats_zstd=? WHERE id=?;", -1, &st, NULL) != SQLITE_OK) {
        free(cs);
        return -3;
    }
    sqlite3_bind_blob(st, 1, cs, (int)lcs, SQLITE_STATIC);
    sqlite3_bind_int64(st, 2, g_db.cur_snap_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    free(cs);
    if (rc != SQLITE_DONE) return -4;
    // Updating a row with large BLOB columns rewrites its overflow pages in SQLite;
    // reclaim the old overflow pages immediately so disk usage stays minimal.
    sqlite3_exec(g_db.db, "PRAGMA incremental_vacuum(0);", NULL, NULL, NULL);
    return 0;
}

int32_t pelagic_db_load_stats_blob(uint64_t stats_dptr, size_t stats_bytes) {
    if (!g_db.db || g_db.cur_snap_id <= 0 || stats_dptr == 0 || stats_bytes == 0) return -1;

    sqlite3_stmt* st = NULL;
    if (sqlite3_prepare_v2(g_db.db, "SELECT stats_zstd FROM snapshots WHERE id=? LIMIT 1;", -1, &st, NULL) != SQLITE_OK) {
        return -2;
    }
    sqlite3_bind_int64(st, 1, g_db.cur_snap_id);

    int32_t rc = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        const void* bs = sqlite3_column_blob(st, 0);
        int lbs = sqlite3_column_bytes(st, 0);
        if (bs && lbs > 0) {
            rc = (decompress_to_dptr(bs, (size_t)lbs, stats_dptr, stats_bytes) == 0) ? 1 : -3;
        }
    }
    sqlite3_finalize(st);
    return rc;
}

int32_t pelagic_db_log_census(
    uint64_t tick, float sim_min,
    int32_t pop, int32_t herbs, int32_t omnis, int32_t carns,
    float avg_arm, float avg_jaw, float avg_tox,
    int32_t max_gen, uint64_t births, uint64_t bites, uint64_t migs,
    int32_t plasticity
) {
    if (!g_db.db) return -1;
    sqlite3_stmt* st = NULL;
    const char* sql =
        "INSERT INTO census(run_id, tick, sim_min, pop, herbs, omnis, carns,"
        " avg_arm, avg_jaw, avg_tox, max_gen, births, bites, migs, plasticity)"
        " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";
    if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) != SQLITE_OK) return -2;
    sqlite3_bind_int64(st, 1, g_db.run_id);
    sqlite3_bind_int64(st, 2, (int64_t)tick);
    sqlite3_bind_double(st, 3, (double)sim_min);
    sqlite3_bind_int(st, 4, pop);
    sqlite3_bind_int(st, 5, herbs);
    sqlite3_bind_int(st, 6, omnis);
    sqlite3_bind_int(st, 7, carns);
    sqlite3_bind_double(st, 8, (double)avg_arm);
    sqlite3_bind_double(st, 9, (double)avg_jaw);
    sqlite3_bind_double(st, 10, (double)avg_tox);
    sqlite3_bind_int(st, 11, max_gen);
    sqlite3_bind_int64(st, 12, (int64_t)births);
    sqlite3_bind_int64(st, 13, (int64_t)bites);
    sqlite3_bind_int64(st, 14, (int64_t)migs);
    sqlite3_bind_int(st, 15, plasticity);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return (rc == SQLITE_DONE) ? 0 : -3;
}

int32_t pelagic_db_load_census_history(float* out_buf, int32_t max_points) {
    if (!g_db.db || !out_buf || max_points <= 0) return 0;
    sqlite3_stmt* st = NULL;
    const char* sql =
        "SELECT sim_min, herbs, omnis, carns, avg_arm, avg_jaw, avg_tox, max_gen FROM ("
        "  SELECT id, sim_min, herbs, omnis, carns, avg_arm, avg_jaw, avg_tox, max_gen"
        "  FROM census WHERE run_id=? ORDER BY id DESC LIMIT ?"
        ") ORDER BY id ASC;";
    if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, g_db.run_id);
    sqlite3_bind_int(st, 2, max_points);
    int32_t count = 0;
    while (count < max_points && sqlite3_step(st) == SQLITE_ROW) {
        int base = count * 8;
        out_buf[base + 0] = (float)sqlite3_column_double(st, 0);
        out_buf[base + 1] = (float)sqlite3_column_int(st, 1);
        out_buf[base + 2] = (float)sqlite3_column_int(st, 2);
        out_buf[base + 3] = (float)sqlite3_column_int(st, 3);
        out_buf[base + 4] = (float)sqlite3_column_double(st, 4);
        out_buf[base + 5] = (float)sqlite3_column_double(st, 5);
        out_buf[base + 6] = (float)sqlite3_column_double(st, 6);
        out_buf[base + 7] = (float)sqlite3_column_int(st, 7);
        count++;
    }
    sqlite3_finalize(st);
    return count;
}

int32_t pelagic_db_log_census_life(float avg_long, float avg_rmat, float avg_mutg) {
    if (!g_db.db || g_db.run_id <= 0) return -1;
    sqlite3_stmt* st = NULL;
    const char* sql =
        "UPDATE census SET avg_long=?, avg_rmat=?, avg_mutg=?"
        " WHERE id = (SELECT MAX(id) FROM census WHERE run_id = ?);";
    if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) != SQLITE_OK) return -2;
    sqlite3_bind_double(st, 1, (double)avg_long);
    sqlite3_bind_double(st, 2, (double)avg_rmat);
    sqlite3_bind_double(st, 3, (double)avg_mutg);
    sqlite3_bind_int64(st, 4, g_db.run_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return (rc == SQLITE_DONE) ? 0 : -3;
}

int32_t pelagic_db_load_census_life_history(float* out_buf3, int32_t max_points) {
    if (!g_db.db || !out_buf3 || max_points <= 0) return 0;
    sqlite3_stmt* st = NULL;
    const char* sql =
        "SELECT COALESCE(avg_long, 1.45), COALESCE(avg_rmat, 0.65), COALESCE(avg_mutg, 1.0) FROM ("
        "  SELECT id, avg_long, avg_rmat, avg_mutg"
        "  FROM census WHERE run_id=? ORDER BY id DESC LIMIT ?"
        ") ORDER BY id ASC;";
    if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, g_db.run_id);
    sqlite3_bind_int(st, 2, max_points);
    int32_t count = 0;
    while (count < max_points && sqlite3_step(st) == SQLITE_ROW) {
        int base = count * 3;
        out_buf3[base + 0] = (float)sqlite3_column_double(st, 0);
        out_buf3[base + 1] = (float)sqlite3_column_double(st, 1);
        out_buf3[base + 2] = (float)sqlite3_column_double(st, 2);
        count++;
    }
    sqlite3_finalize(st);
    return count;
}

// ============================================================================
// Clade Phylogeny Persistence (Tree of Life 3.0)
// ============================================================================

int32_t pelagic_db_save_clades(const PelagicClade* clades, int32_t count) {
    if (!g_db.db || g_db.run_id <= 0) return -1;
    if (count < 0 || (count > 0 && !clades)) return -2;

    if (exec_sql(g_db.db, "BEGIN IMMEDIATE;") != 0) return -3;

    if (exec_delete_by_run(g_db.db, "DELETE FROM clades WHERE run_id=?;", g_db.run_id) != 0) {
        exec_sql(g_db.db, "ROLLBACK;");
        return -4;
    }

    if (count > 0) {
        sqlite3_stmt* st = NULL;
        if (sqlite3_prepare_v2(g_db.db,
                "INSERT OR REPLACE INTO clades("
                "  run_id, clade_id, data, extinct_cause, mutation_note, pop_hist_blob, range_blob"
                ") VALUES(?,?,?,?,?,?,?);",
                -1, &st, NULL) != SQLITE_OK) {
            exec_sql(g_db.db, "ROLLBACK;");
            return -5;
        }
        for (int32_t i = 0; i < count; i++) {
            sqlite3_reset(st);
            sqlite3_clear_bindings(st);
            sqlite3_bind_int64(st, 1, g_db.run_id);
            sqlite3_bind_int(st, 2, clades[i].id);
            sqlite3_bind_blob(st, 3, &clades[i], (int)sizeof(PelagicClade), SQLITE_STATIC);
            sqlite3_bind_int(st, 4, clades[i].extinct_cause);
            sqlite3_bind_text(st, 5, clades[i].mut_badge, -1, SQLITE_TRANSIENT);
            sqlite3_bind_blob(st, 6, clades[i].pop_hist, (int)sizeof(clades[i].pop_hist), SQLITE_STATIC);
            sqlite3_bind_blob(st, 7, clades[i].range_map, (int)sizeof(clades[i].range_map), SQLITE_STATIC);
            if (sqlite3_step(st) != SQLITE_DONE) {
                sqlite3_finalize(st);
                exec_sql(g_db.db, "ROLLBACK;");
                return -6;
            }
        }
        sqlite3_finalize(st);
    }

    // Persist synchronized history timeline metadata into tree_meta
    {
        float hist_times[TREE_HIST_SAMPLES];
        memset(hist_times, 0, sizeof(hist_times));
        int32_t hcnt = pelagic_tree_export_hist(hist_times, TREE_HIST_SAMPLES);
        sqlite3_stmt* mst = NULL;
        if (sqlite3_prepare_v2(g_db.db,
                "INSERT OR REPLACE INTO tree_meta(run_id, hist_count, hist_times_blob) VALUES(?,?,?);",
                -1, &mst, NULL) != SQLITE_OK) {
            exec_sql(g_db.db, "ROLLBACK;");
            return -8;
        }
        sqlite3_bind_int64(mst, 1, g_db.run_id);
        sqlite3_bind_int(mst, 2, hcnt);
        if (hcnt > 0) {
            sqlite3_bind_blob(mst, 3, hist_times, (int)((size_t)hcnt * sizeof(float)), SQLITE_STATIC);
        } else {
            sqlite3_bind_null(mst, 3);
        }
        int mrc = sqlite3_step(mst);
        sqlite3_finalize(mst);
        if (mrc != SQLITE_DONE) {
            exec_sql(g_db.db, "ROLLBACK;");
            return -9;
        }
    }

    if (exec_sql(g_db.db, "COMMIT;") != 0) {
        exec_sql(g_db.db, "ROLLBACK;");
        return -7;
    }
    return count;
}

typedef struct LegacyPelagicClade6 {
    int32_t  id;
    int32_t  parent_id;
    int32_t  depth;
    float    born_min;
    float    extinct_min;
    int32_t  extinct_cause;
    int32_t  live_pop;
    int32_t  peak_pop;
    int32_t  max_gen;
    float    sample_wx;
    float    sample_wy;
    char     sci_name[36];
    char     mut_badge[20];
    uint32_t anc_body[8];
    float    anc_diet;
    float    anc_mass;
    float    anc_arm;
    float    anc_jaw;
    float    anc_tox;
    float    anc_rgb[3];
    int32_t  anc_tissues[6];
    int32_t  anc_segs;
    int32_t  anc_gen;
    uint32_t cur_body[8];
    float    cur_diet;
    float    cur_mass;
    float    cur_arm;
    float    cur_jaw;
    float    cur_tox;
    float    cur_rgb[3];
    int32_t  cur_tissues[6];
    int32_t  cur_segs;
    float    div_from_parent;
    int32_t  spec_tag;
    uint16_t pop_hist[TREE_HIST_SAMPLES];
    uint8_t  range_map[TREE_RANGE_CELLS];
} LegacyPelagicClade6;

int32_t pelagic_db_load_clades(PelagicClade* out_clades, int32_t max_count) {
    if (!g_db.db || g_db.run_id <= 0 || !out_clades || max_count <= 0) return 0;
    sqlite3_stmt* st = NULL;
    if (sqlite3_prepare_v2(g_db.db,
            "SELECT data, extinct_cause, mutation_note, pop_hist_blob, range_blob "
            "FROM clades WHERE run_id=? ORDER BY clade_id ASC LIMIT ?;",
            -1, &st, NULL) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_int64(st, 1, g_db.run_id);
    sqlite3_bind_int(st, 2, max_count);

    int32_t count = 0;
    while (count < max_count && sqlite3_step(st) == SQLITE_ROW) {
        const void* blob = sqlite3_column_blob(st, 0);
        int bytes = sqlite3_column_bytes(st, 0);
        PelagicClade* dst = &out_clades[count];
        int loaded = 0;
        if (blob && bytes == (int)sizeof(PelagicClade)) {
            memcpy(dst, blob, sizeof(PelagicClade));
            loaded = 1;
        } else if (blob && bytes == (int)sizeof(LegacyPelagicClade6)) {
            LegacyPelagicClade6 oldc;
            memcpy(&oldc, blob, sizeof(oldc));
            memset(dst, 0, sizeof(*dst));
            dst->id              = oldc.id;
            dst->parent_id       = oldc.parent_id;
            dst->depth           = oldc.depth;
            dst->born_min        = oldc.born_min;
            dst->extinct_min     = oldc.extinct_min;
            dst->extinct_cause   = oldc.extinct_cause;
            dst->live_pop        = oldc.live_pop;
            dst->peak_pop        = oldc.peak_pop;
            dst->max_gen         = oldc.max_gen;
            dst->sample_wx       = oldc.sample_wx;
            dst->sample_wy       = oldc.sample_wy;
            memcpy(dst->sci_name,  oldc.sci_name,  sizeof(dst->sci_name));
            memcpy(dst->mut_badge, oldc.mut_badge, sizeof(dst->mut_badge));
            memcpy(dst->anc_body,  oldc.anc_body,  sizeof(dst->anc_body));
            dst->anc_diet        = oldc.anc_diet;
            dst->anc_mass        = oldc.anc_mass;
            dst->anc_arm         = oldc.anc_arm;
            dst->anc_jaw         = oldc.anc_jaw;
            dst->anc_tox         = oldc.anc_tox;
            memcpy(dst->anc_rgb,   oldc.anc_rgb,   sizeof(dst->anc_rgb));
            dst->anc_segs        = oldc.anc_segs;
            dst->anc_gen         = oldc.anc_gen;
            memcpy(dst->cur_body,  oldc.cur_body,  sizeof(dst->cur_body));
            dst->cur_diet        = oldc.cur_diet;
            dst->cur_mass        = oldc.cur_mass;
            dst->cur_arm         = oldc.cur_arm;
            dst->cur_jaw         = oldc.cur_jaw;
            dst->cur_tox         = oldc.cur_tox;
            memcpy(dst->cur_rgb,   oldc.cur_rgb,   sizeof(dst->cur_rgb));
            dst->cur_segs        = oldc.cur_segs;
            dst->div_from_parent = oldc.div_from_parent;
            dst->spec_tag        = oldc.spec_tag;
            memcpy(dst->pop_hist,  oldc.pop_hist,  sizeof(dst->pop_hist));
            memcpy(dst->range_map, oldc.range_map, sizeof(dst->range_map));
            loaded = 1;
        }
        if (loaded) {
            dst->extinct_cause = sqlite3_column_int(st, 1);
            const char* mn = (const char*)sqlite3_column_text(st, 2);
            if (mn && mn[0]) {
                copy_str_trunc(dst->mut_badge, sizeof(dst->mut_badge), mn);
            }
            const void* ph = sqlite3_column_blob(st, 3);
            int ph_bytes = sqlite3_column_bytes(st, 3);
            if (ph && ph_bytes == (int)sizeof(dst->pop_hist)) {
                memcpy(dst->pop_hist, ph, sizeof(dst->pop_hist));
            }
            const void* rg = sqlite3_column_blob(st, 4);
            int rg_bytes = sqlite3_column_bytes(st, 4);
            if (rg && rg_bytes == (int)sizeof(dst->range_map)) {
                memcpy(dst->range_map, rg, sizeof(dst->range_map));
            }
            // Re-derive all TREE_TISSUE_COUNT (7) tissue counts cleanly from body trees
            pelagic_analyze_body(dst->anc_body, dst->anc_tissues, &dst->anc_segs);
            pelagic_analyze_body(dst->cur_body, dst->cur_tissues, &dst->cur_segs);
            count++;
        }
    }
    sqlite3_finalize(st);
    return count;
}

int32_t pelagic_db_save_clade_to_zoo(int32_t clade_id) {
    const PelagicClade* c = pelagic_tree_find_by_id(clade_id);
    if (!c) return -1;
    int32_t id = pelagic_db_save_specimen(
        c->sci_name, c->max_gen, c->id, c->cur_diet, c->cur_mass,
        c->cur_rgb[0], c->cur_rgb[1], c->cur_rgb[2], c->cur_body, NULL
    );
    return (id > 0) ? id : -1;
}

// ============================================================================
// Specimen Bank / Zoo Persistence
// ============================================================================

static int32_t save_specimen_with_genes(
    const char* name, int32_t gen, int32_t clade_id, float diet, float mass,
    float r, float g, float b, const uint32_t* body8, const uint32_t* weights128,
    uint32_t life_state, uint32_t evo_gene
) {
    if (!g_db.db || !body8) return -1;
    const char* sname = (name && name[0]) ? name : "Specimen";
    uint32_t ls = life_state ? life_state : 436211711u;
    uint32_t eg = evo_gene   ? evo_gene   : 1246925856u;

    sqlite3_stmt* st = NULL;
    const char* sql =
        "INSERT INTO specimens(created_at, name, gen, clade_id, diet, mass, r, g, b, body_blob, weights_blob, life_state, evo_gene)"
        " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?);";
    if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) != SQLITE_OK) return -2;

    sqlite3_bind_int64(st, 1, (int64_t)time(NULL));
    sqlite3_bind_text(st, 2, sname, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 3, gen);
    sqlite3_bind_int(st, 4, clade_id);
    sqlite3_bind_double(st, 5, (double)diet);
    sqlite3_bind_double(st, 6, (double)mass);
    sqlite3_bind_double(st, 7, (double)r);
    sqlite3_bind_double(st, 8, (double)g);
    sqlite3_bind_double(st, 9, (double)b);
    sqlite3_bind_blob(st, 10, body8, (int)(8u * sizeof(uint32_t)), SQLITE_STATIC);
    if (weights128) {
        sqlite3_bind_blob(st, 11, weights128, (int)(128u * sizeof(uint32_t)), SQLITE_STATIC);
    } else {
        sqlite3_bind_null(st, 11);
    }
    sqlite3_bind_int64(st, 12, (int64_t)ls);
    sqlite3_bind_int64(st, 13, (int64_t)eg);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -3;

    int64_t new_id = sqlite3_last_insert_rowid(g_db.db);
    pelagic_db_refresh_caches();
    return (int32_t)new_id;
}

int32_t pelagic_db_save_specimen(
    const char* name, int32_t gen, int32_t clade_id, float diet, float mass,
    float r, float g, float b, const uint32_t* body8, const uint32_t* weights128
) {
    return save_specimen_with_genes(
        name, gen, clade_id, diet, mass, r, g, b, body8, weights128,
        436211711u, 1246925856u
    );
}

int32_t pelagic_db_list_specimens(PelagicSpecimen* out_list, int32_t max_count) {
    if (!g_db.db || !out_list || max_count <= 0) return 0;
    sqlite3_stmt* st = NULL;
    const char* sql =
        "SELECT id, name, gen, clade_id, diet, mass, r, g, b, body_blob, weights_blob,"
        " COALESCE(life_state, 436211711), COALESCE(evo_gene, 1246925856) "
        "FROM specimens ORDER BY id DESC LIMIT ?;";
    if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(st, 1, max_count);

    int32_t count = 0;
    while (count < max_count && sqlite3_step(st) == SQLITE_ROW) {
        PelagicSpecimen* sp = &out_list[count];
        memset(sp, 0, sizeof(*sp));
        sp->id = sqlite3_column_int64(st, 0);
        copy_str_trunc(sp->name, sizeof(sp->name), (const char*)sqlite3_column_text(st, 1));
        sp->gen = sqlite3_column_int(st, 2);
        sp->clade_id = sqlite3_column_int(st, 3);
        sp->diet = (float)sqlite3_column_double(st, 4);
        sp->mass = (float)sqlite3_column_double(st, 5);
        sp->rgb[0] = (float)sqlite3_column_double(st, 6);
        sp->rgb[1] = (float)sqlite3_column_double(st, 7);
        sp->rgb[2] = (float)sqlite3_column_double(st, 8);

        const void* bblob = sqlite3_column_blob(st, 9);
        int bbytes = sqlite3_column_bytes(st, 9);
        if (bblob && bbytes > 0) {
            size_t n = (size_t)bbytes;
            if (n > sizeof(sp->body)) n = sizeof(sp->body);
            memcpy(sp->body, bblob, n);
        }

        const void* wblob = sqlite3_column_blob(st, 10);
        int wbytes = sqlite3_column_bytes(st, 10);
        memset(sp->weights, 0, sizeof(sp->weights));
        if (wblob && wbytes == (int)sizeof(sp->weights)) {
            memcpy(sp->weights, wblob, sizeof(sp->weights));
            sp->has_weights = 1;
        } else if (wblob && wbytes == (int)(112u * sizeof(uint32_t))) {
            // Legacy 112-word (448 B, 7 words/neuron) Zoo blob -> repack into 8-word/neuron stride (w7 = 0)
            uint32_t raw112[112];
            memcpy(raw112, wblob, sizeof(raw112));
            for (uint32_t sub = 0u; sub < 4u; sub++) {
                for (uint32_t k = 0u; k < 4u; k++) {
                    memcpy(&sp->weights[sub * 32u + k * 8u], &raw112[sub * 28u + k * 7u], 7u * sizeof(uint32_t));
                }
            }
            sp->has_weights = 1;
        } else if (wblob && wbytes == (int)(96u * sizeof(uint32_t))) {
            // Legacy 96-word (384 B, 6 words/neuron) Zoo blob -> repack into 8-word/neuron stride (w6, w7 = 0)
            uint32_t raw96[96];
            memcpy(raw96, wblob, sizeof(raw96));
            for (uint32_t sub = 0u; sub < 4u; sub++) {
                for (uint32_t k = 0u; k < 4u; k++) {
                    memcpy(&sp->weights[sub * 32u + k * 8u], &raw96[sub * 24u + k * 6u], 6u * sizeof(uint32_t));
                }
            }
            sp->has_weights = 1;
        } else {
            sp->has_weights = 0;
        }

        uint32_t ls = (uint32_t)sqlite3_column_int64(st, 11);
        uint32_t eg = (uint32_t)sqlite3_column_int64(st, 12);
        sp->life_state = ls ? ls : 436211711u;
        sp->evo_gene   = eg ? eg : 1246925856u;
        count++;
    }
    sqlite3_finalize(st);
    return count;
}

int32_t pelagic_db_delete_specimen(int64_t spec_id) {
    if (!g_db.db || spec_id <= 0) return -1;
    sqlite3_stmt* st = NULL;
    if (sqlite3_prepare_v2(g_db.db, "DELETE FROM specimens WHERE id=?;", -1, &st, NULL) != SQLITE_OK) return -2;
    sqlite3_bind_int64(st, 1, spec_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -3;
    pelagic_db_refresh_caches();
    return 0;
}

int32_t pelagic_db_specimen_count(void) {
    return g_spec_count;
}

const PelagicSpecimen* pelagic_db_get_specimen_cached(int32_t index) {
    if (index < 0 || index >= g_spec_count) return NULL;
    return &g_spec_cache[index];
}

// ============================================================================
// Milestone Event Log
// ============================================================================

int32_t pelagic_db_log_event(float sim_min, int32_t kind, const char* title, int64_t snap_id) {
    if (!g_db.db || g_db.run_id <= 0) return -1;
    const char* etitle = title ? title : "";
    int64_t sid = (snap_id > 0) ? snap_id : g_db.cur_snap_id;

    sqlite3_stmt* st = NULL;
    const char* sql =
        "INSERT INTO events(run_id, snap_id, sim_min, kind, title) VALUES(?,?,?,?,?);";
    if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) != SQLITE_OK) return -2;
    sqlite3_bind_int64(st, 1, g_db.run_id);
    sqlite3_bind_int64(st, 2, sid);
    sqlite3_bind_double(st, 3, (double)sim_min);
    sqlite3_bind_int(st, 4, kind);
    sqlite3_bind_text(st, 5, etitle, -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -3;

    pelagic_db_refresh_caches();
    return 0;
}

int32_t pelagic_db_event_count(void) {
    return g_ev_count;
}

const PelagicEventRow* pelagic_db_get_event_cached(int32_t index) {
    if (index < 0 || index >= g_ev_count) return NULL;
    return &g_ev_cache[index];
}

// ============================================================================
// Cached Lists Refresh (Runs, Specimens, Events)
// ============================================================================

void pelagic_db_refresh_caches(void) {
    g_runs_count = 0;
    g_spec_count = 0;
    g_ev_count = 0;
    if (!g_db.db) return;

    // 1. Refresh runs cache (joins runs with snapshots & census aggregates)
    {
        sqlite3_stmt* st = NULL;
        const char* sql =
            "SELECT"
            "  r.id,"
            "  r.created_at,"
            "  COALESCE(r.world_cfg, 132618),"
            "  COALESCE(r.sim_flags, 105),"
            "  COALESCE(r.name, ''),"
            "  COALESCE((SELECT COUNT(*) FROM snapshots s WHERE s.run_id = r.id AND s.fmt_ver = ?), 0),"
            "  MAX("
            "    COALESCE((SELECT MAX(s.max_gen) FROM snapshots s WHERE s.run_id = r.id AND s.fmt_ver = ?), 0),"
            "    COALESCE((SELECT MAX(c.max_gen) FROM census c WHERE c.run_id = r.id), 0)"
            "  ),"
            "  COALESCE("
            "    (SELECT c.pop FROM census c WHERE c.run_id = r.id ORDER BY c.id DESC LIMIT 1),"
            "    (SELECT s.pop FROM snapshots s WHERE s.run_id = r.id AND s.fmt_ver = ? ORDER BY s.id DESC LIMIT 1),"
            "    0"
            "  ),"
            "  COALESCE((SELECT MAX(c.sim_min) FROM census c WHERE c.run_id = r.id), 0.0)"
            " FROM runs r"
            " WHERE r.fmt_ver = ?"
            " ORDER BY r.id DESC"
            " LIMIT ?;";
        if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int(st, 1, PELAGIC_FMT_VER);
            sqlite3_bind_int(st, 2, PELAGIC_FMT_VER);
            sqlite3_bind_int(st, 3, PELAGIC_FMT_VER);
            sqlite3_bind_int(st, 4, PELAGIC_FMT_VER);
            sqlite3_bind_int(st, 5, DB_MAX_RUNS);
            while (g_runs_count < DB_MAX_RUNS && sqlite3_step(st) == SQLITE_ROW) {
                PelagicRunInfo* ri = &g_runs_cache[g_runs_count];
                memset(ri, 0, sizeof(*ri));
                ri->id = sqlite3_column_int64(st, 0);
                ri->created_at = sqlite3_column_int64(st, 1);
                ri->world_cfg = (uint32_t)sqlite3_column_int64(st, 2);
                ri->sim_flags = (uint32_t)sqlite3_column_int64(st, 3);
                copy_str_trunc(ri->name, sizeof(ri->name), (const char*)sqlite3_column_text(st, 4));
                ri->snap_count = sqlite3_column_int(st, 5);
                ri->max_gen = sqlite3_column_int(st, 6);
                ri->last_pop = sqlite3_column_int(st, 7);
                ri->max_sim_min = (float)sqlite3_column_double(st, 8);
                g_runs_count++;
            }
            sqlite3_finalize(st);
        }
    }

    // 2. Refresh specimen zoo cache
    g_spec_count = pelagic_db_list_specimens(g_spec_cache, DB_MAX_SPECIMENS);

    // 3. Refresh milestone events cache for current run
    if (g_db.run_id > 0) {
        sqlite3_stmt* st = NULL;
        const char* sql =
            "SELECT id, run_id, snap_id, sim_min, kind, title "
            "FROM events WHERE run_id=? ORDER BY id DESC LIMIT ?;";
        if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, g_db.run_id);
            sqlite3_bind_int(st, 2, DB_MAX_EVENTS);
            while (g_ev_count < DB_MAX_EVENTS && sqlite3_step(st) == SQLITE_ROW) {
                PelagicEventRow* ev = &g_ev_cache[g_ev_count];
                memset(ev, 0, sizeof(*ev));
                ev->id = sqlite3_column_int64(st, 0);
                ev->run_id = sqlite3_column_int64(st, 1);
                ev->snap_id = sqlite3_column_int64(st, 2);
                ev->sim_min = (float)sqlite3_column_double(st, 3);
                ev->kind = sqlite3_column_int(st, 4);
                copy_str_trunc(ev->title, sizeof(ev->title), (const char*)sqlite3_column_text(st, 5));
                g_ev_count++;
            }
            sqlite3_finalize(st);
        }
    }
}

// ============================================================================
// Run Manager, Snapshot Forking & CSV Export
// ============================================================================

int32_t pelagic_db_run_count(void) {
    return g_runs_count;
}

const PelagicRunInfo* pelagic_db_get_run_cached(int32_t index) {
    if (index < 0 || index >= g_runs_count) return NULL;
    return &g_runs_cache[index];
}

int32_t pelagic_db_switch_run(int64_t run_id) {
    if (!g_db.db || run_id <= 0) return -1;

    uint32_t wcfg = g_db.world_cfg;
    uint32_t sflags = SIM_FLAG_DEFAULT;
    {
        sqlite3_stmt* st = NULL;
        if (sqlite3_prepare_v2(g_db.db,
                "SELECT COALESCE(world_cfg, 132618), COALESCE(sim_flags, 105) FROM runs WHERE id=? AND fmt_ver=? LIMIT 1;",
                -1, &st, NULL) != SQLITE_OK) {
            return -2;
        }
        sqlite3_bind_int64(st, 1, run_id);
        sqlite3_bind_int(st, 2, PELAGIC_FMT_VER);
        if (sqlite3_step(st) != SQLITE_ROW) {
            sqlite3_finalize(st);
            return -3;
        }
        wcfg = (uint32_t)sqlite3_column_int64(st, 0);
        sflags = (uint32_t)sqlite3_column_int64(st, 1);
        sqlite3_finalize(st);
    }

    int64_t latest_snap = 0;
    int32_t scount = 0;
    {
        sqlite3_stmt* st = NULL;
        if (sqlite3_prepare_v2(g_db.db,
                "SELECT COALESCE(MAX(id), 0), COUNT(*) FROM snapshots WHERE run_id=? AND fmt_ver=?;",
                -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, run_id);
            sqlite3_bind_int(st, 2, PELAGIC_FMT_VER);
            if (sqlite3_step(st) == SQLITE_ROW) {
                latest_snap = sqlite3_column_int64(st, 0);
                scount = sqlite3_column_int(st, 1);
            }
            sqlite3_finalize(st);
        }
    }

    g_db.run_id = run_id;
    g_db.world_cfg = wcfg;
    g_db.sim_flags = sflags;
    g_db.cur_snap_id = latest_snap;
    g_db.snap_count = scount;
    pelagic_db_refresh_caches();
    return 0;
}

int32_t pelagic_db_delete_run(int64_t run_id) {
    if (!g_db.db || run_id <= 0) return -1;
    if (run_id == g_db.run_id) return -2;

    if (exec_sql(g_db.db, "BEGIN IMMEDIATE;") != 0) return -3;

    if (exec_delete_by_run(g_db.db, "DELETE FROM snapshots WHERE run_id=?;", run_id) != 0 ||
        exec_delete_by_run(g_db.db, "DELETE FROM census WHERE run_id=?;", run_id) != 0 ||
        exec_delete_by_run(g_db.db, "DELETE FROM clades WHERE run_id=?;", run_id) != 0 ||
        exec_delete_by_run(g_db.db, "DELETE FROM tree_meta WHERE run_id=?;", run_id) != 0 ||
        exec_delete_by_run(g_db.db, "DELETE FROM events WHERE run_id=?;", run_id) != 0 ||
        exec_delete_by_run(g_db.db, "DELETE FROM runs WHERE id=?;", run_id) != 0) {
        exec_sql(g_db.db, "ROLLBACK;");
        return -4;
    }

    if (exec_sql(g_db.db, "COMMIT;") != 0) {
        exec_sql(g_db.db, "ROLLBACK;");
        return -5;
    }

    sqlite3_exec(g_db.db, "PRAGMA incremental_vacuum(0);", NULL, NULL, NULL);
    pelagic_db_refresh_caches();
    return 0;
}

int32_t pelagic_db_fork_current_snapshot(uint64_t seed) {
    if (!g_db.db || g_db.run_id <= 0) return -1;

    int64_t old_run_id = g_db.run_id;
    int64_t src_snap_id = g_db.cur_snap_id;
    if (src_snap_id <= 0) {
        sqlite3_stmt* st = NULL;
        if (sqlite3_prepare_v2(g_db.db,
                "SELECT id FROM snapshots WHERE run_id=? AND fmt_ver=? ORDER BY id DESC LIMIT 1;",
                -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, old_run_id);
            sqlite3_bind_int(st, 2, PELAGIC_FMT_VER);
            if (sqlite3_step(st) == SQLITE_ROW) {
                src_snap_id = sqlite3_column_int64(st, 0);
            }
            sqlite3_finalize(st);
        }
    }

    int64_t now_ts = (int64_t)time(NULL);
    char fork_name[48];
    snprintf(fork_name, sizeof(fork_name), "Fork #%lld", (long long)old_run_id);

    if (exec_sql(g_db.db, "BEGIN IMMEDIATE;") != 0) return -2;

    int64_t new_run_id = 0;
    {
        sqlite3_stmt* st = NULL;
        if (sqlite3_prepare_v2(g_db.db,
                "INSERT INTO runs(created_at, seed, world_cfg, sim_flags, name, fmt_ver) VALUES(?,?,?,?,?,?);",
                -1, &st, NULL) != SQLITE_OK) {
            exec_sql(g_db.db, "ROLLBACK;");
            return -3;
        }
        sqlite3_bind_int64(st, 1, now_ts);
        sqlite3_bind_int64(st, 2, (int64_t)seed);
        sqlite3_bind_int64(st, 3, (int64_t)g_db.world_cfg);
        sqlite3_bind_int64(st, 4, (int64_t)g_db.sim_flags);
        sqlite3_bind_text(st, 5, fork_name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 6, PELAGIC_FMT_VER);
        int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) {
            exec_sql(g_db.db, "ROLLBACK;");
            return -4;
        }
        new_run_id = sqlite3_last_insert_rowid(g_db.db);
    }

    int64_t new_snap_id = 0;
    int32_t new_snap_count = 0;
    if (src_snap_id > 0) {
        sqlite3_stmt* st = NULL;
        const char* copy_snap_sql =
            "INSERT INTO snapshots("
            "  run_id, tick, pop, max_gen, plasticity, upkeep_scale, bookmarked, created_at,"
            "  fluid_zstd, org_zstd, brain_zstd, weights_zstd, body_zstd, env_zstd, stats_zstd, fmt_ver"
            ")"
            "SELECT"
            "  ?, tick, pop, max_gen, plasticity, upkeep_scale, 1, ?,"
            "  fluid_zstd, org_zstd, brain_zstd, weights_zstd, body_zstd, env_zstd, stats_zstd, ? "
            "FROM snapshots WHERE id=? AND fmt_ver=?;";
        if (sqlite3_prepare_v2(g_db.db, copy_snap_sql, -1, &st, NULL) != SQLITE_OK) {
            exec_sql(g_db.db, "ROLLBACK;");
            return -5;
        }
        sqlite3_bind_int64(st, 1, new_run_id);
        sqlite3_bind_int64(st, 2, now_ts);
        sqlite3_bind_int(st, 3, PELAGIC_FMT_VER);
        sqlite3_bind_int64(st, 4, src_snap_id);
        sqlite3_bind_int(st, 5, PELAGIC_FMT_VER);
        int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) {
            exec_sql(g_db.db, "ROLLBACK;");
            return -6;
        }
        if (sqlite3_changes(g_db.db) > 0) {
            new_snap_id = sqlite3_last_insert_rowid(g_db.db);
            new_snap_count = 1;
        }
    }

    {
        sqlite3_stmt* st = NULL;
        const char* copy_clades_sql =
            "INSERT INTO clades(run_id, clade_id, data, extinct_cause, mutation_note, pop_hist_blob, range_blob) "
            "SELECT ?, clade_id, data, extinct_cause, mutation_note, pop_hist_blob, range_blob "
            "FROM clades WHERE run_id=?;";
        if (sqlite3_prepare_v2(g_db.db, copy_clades_sql, -1, &st, NULL) != SQLITE_OK) {
            exec_sql(g_db.db, "ROLLBACK;");
            return -7;
        }
        sqlite3_bind_int64(st, 1, new_run_id);
        sqlite3_bind_int64(st, 2, old_run_id);
        int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) {
            exec_sql(g_db.db, "ROLLBACK;");
            return -8;
        }
    }

    {
        sqlite3_stmt* st = NULL;
        const char* copy_meta_sql =
            "INSERT OR REPLACE INTO tree_meta(run_id, hist_count, hist_times_blob) "
            "SELECT ?, hist_count, hist_times_blob FROM tree_meta WHERE run_id=?;";
        if (sqlite3_prepare_v2(g_db.db, copy_meta_sql, -1, &st, NULL) != SQLITE_OK) {
            exec_sql(g_db.db, "ROLLBACK;");
            return -10;
        }
        sqlite3_bind_int64(st, 1, new_run_id);
        sqlite3_bind_int64(st, 2, old_run_id);
        int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) {
            exec_sql(g_db.db, "ROLLBACK;");
            return -11;
        }
    }

    if (exec_sql(g_db.db, "COMMIT;") != 0) {
        exec_sql(g_db.db, "ROLLBACK;");
        return -9;
    }

    g_db.run_id = new_run_id;
    g_db.cur_snap_id = new_snap_id;
    g_db.snap_count = new_snap_count;
    pelagic_db_refresh_caches();
    fprintf(stderr, "[pelagic-db] Forked run #%lld (snap #%lld) -> run #%lld (snap #%lld)\n",
            (long long)old_run_id, (long long)src_snap_id,
            (long long)new_run_id, (long long)new_snap_id);
    return 0;
}

int32_t pelagic_db_export_census_csv(const char* csv_path) {
    if (!g_db.db || g_db.run_id <= 0 || !csv_path || !csv_path[0]) return -1;

    FILE* fp = fopen(csv_path, "w");
    if (!fp) return -2;

    sqlite3_stmt* st = NULL;
    const char* sql =
        "SELECT id, run_id, tick, sim_min, pop, herbs, omnis, carns,"
        " avg_arm, avg_jaw, avg_tox, max_gen, births, bites, migs, plasticity "
        "FROM census WHERE run_id=? ORDER BY id ASC;";
    if (sqlite3_prepare_v2(g_db.db, sql, -1, &st, NULL) != SQLITE_OK) {
        fclose(fp);
        return -3;
    }
    sqlite3_bind_int64(st, 1, g_db.run_id);

    fprintf(fp, "id,run_id,tick,sim_min,pop,herbs,omnis,carns,avg_arm,avg_jaw,avg_tox,max_gen,births,bites,migs,plasticity\n");

    int32_t rows = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        fprintf(fp, "%lld,%lld,%lld,%.4f,%d,%d,%d,%d,%.4f,%.4f,%.4f,%d,%lld,%lld,%lld,%d\n",
            (long long)sqlite3_column_int64(st, 0),
            (long long)sqlite3_column_int64(st, 1),
            (long long)sqlite3_column_int64(st, 2),
            sqlite3_column_double(st, 3),
            sqlite3_column_int(st, 4),
            sqlite3_column_int(st, 5),
            sqlite3_column_int(st, 6),
            sqlite3_column_int(st, 7),
            sqlite3_column_double(st, 8),
            sqlite3_column_double(st, 9),
            sqlite3_column_double(st, 10),
            sqlite3_column_int(st, 11),
            (long long)sqlite3_column_int64(st, 12),
            (long long)sqlite3_column_int64(st, 13),
            (long long)sqlite3_column_int64(st, 14),
            sqlite3_column_int(st, 15)
        );
        rows++;
    }
    sqlite3_finalize(st);

    if (fclose(fp) != 0) return -4;
    return rows;
}

void pelagic_db_close(void) {
    if (g_db.db) {
        sqlite3_close(g_db.db);
        g_db.db = NULL;
    }
    g_db.run_id = 0;
    g_db.cur_snap_id = 0;
    g_db.snap_count = 0;
    g_db.sim_flags = SIM_FLAG_DEFAULT;
    g_runs_count = 0;
    g_spec_count = 0;
    g_ev_count = 0;
}

// ============================================================================
// Stage 3 Host Bridge Helpers (Clade Sync, Strided Brain Extract, Zoo Pack)
// ============================================================================

int32_t pelagic_db_sync_tree_save(void) {
    PelagicClade* buf = (PelagicClade*)calloc((size_t)TREE_MAX_CLADES, sizeof(PelagicClade));
    if (!buf) return -1;
    int32_t n = pelagic_tree_export_all(buf, TREE_MAX_CLADES);
    int32_t rc = 0;
    if (n > 0) {
        rc = pelagic_db_save_clades(buf, n);
    }
    free(buf);
    return rc;
}

int32_t pelagic_db_sync_tree_load(void) {
    PelagicClade* buf = (PelagicClade*)calloc((size_t)TREE_MAX_CLADES, sizeof(PelagicClade));
    if (!buf) return -1;
    int32_t n = pelagic_db_load_clades(buf, TREE_MAX_CLADES);
    if (n <= 0) {
        free(buf);
        return 0;
    }
    int32_t imported = pelagic_tree_import_all(buf, n);
    free(buf);

    // Restore synchronized population history timeline from tree_meta
    if (g_db.db && g_db.run_id > 0) {
        sqlite3_stmt* st = NULL;
        if (sqlite3_prepare_v2(g_db.db,
                "SELECT hist_count, hist_times_blob FROM tree_meta WHERE run_id=? LIMIT 1;",
                -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, g_db.run_id);
            if (sqlite3_step(st) == SQLITE_ROW) {
                int32_t hcnt = sqlite3_column_int(st, 0);
                const void* blob = sqlite3_column_blob(st, 1);
                int bytes = sqlite3_column_bytes(st, 1);
                if (hcnt > TREE_HIST_SAMPLES) hcnt = TREE_HIST_SAMPLES;
                if (hcnt > 0 && blob && bytes >= (int)((size_t)hcnt * sizeof(float))) {
                    pelagic_tree_import_hist((const float*)blob, hcnt);
                }
            }
            sqlite3_finalize(st);
        }

        // Populate in-memory Era Milestone Horizon Lines from DB events for this run
        pelagic_tree_clear_eras();
        sqlite3_stmt* est = NULL;
        const char* esql =
            "SELECT sim_min, kind, title FROM ("
            "  SELECT id, sim_min, kind, title FROM events"
            "  WHERE run_id=? ORDER BY id DESC LIMIT ?"
            ") ORDER BY id ASC;";
        if (sqlite3_prepare_v2(g_db.db, esql, -1, &est, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(est, 1, g_db.run_id);
            sqlite3_bind_int(est, 2, TREE_MAX_ERAS);
            while (sqlite3_step(est) == SQLITE_ROW) {
                float smin = (float)sqlite3_column_double(est, 0);
                int32_t kind = sqlite3_column_int(est, 1);
                const char* title = (const char*)sqlite3_column_text(est, 2);
                pelagic_tree_push_era(smin, kind, title);
            }
            sqlite3_finalize(est);
        }
    }

    return imported;
}

// Downloads ONLY the 128 u32 INT8 weights (512 bytes) of a single organism across GPU strided lanes!
int32_t pelagic_db_extract_org_weights(uint64_t d_weights, uint32_t gid, uint32_t* out_128) {
    if (!d_weights || !out_128) return -1;
    uint32_t bid = gid >> 6u;
    uint32_t slot = gid & 63u;
    uint64_t basin_base = (uint64_t)bid * 256ull * 32ull;
    uint32_t quad[4];
    for (uint32_t wi = 0u; wi < 32u; wi++) {
        uint64_t off_words = basin_base + (uint64_t)wi * 256ull + (uint64_t)(slot * 4u);
        if (cuMemcpyDtoH(quad, (CUdeviceptr)(d_weights + off_words * 4ull), 16u) != CUDA_SUCCESS) {
            return -2;
        }
        out_128[0u * 32u + wi] = quad[0];
        out_128[1u * 32u + wi] = quad[1];
        out_128[2u * 32u + wi] = quad[2];
        out_128[3u * 32u + wi] = quad[3];
    }
    return 0;
}

// Uploads the 128 u32 INT8 weights (512 bytes) of a single organism across GPU strided lanes!
int32_t pelagic_db_upload_org_weights(uint64_t d_weights, uint32_t gid, const uint32_t* in_128) {
    if (!d_weights || !in_128) return -1;
    uint32_t bid = gid >> 6u;
    uint32_t slot = gid & 63u;
    uint64_t basin_base = (uint64_t)bid * 256ull * 32ull;
    uint32_t quad[4];
    for (uint32_t wi = 0u; wi < 32u; wi++) {
        quad[0] = in_128[0u * 32u + wi];
        quad[1] = in_128[1u * 32u + wi];
        quad[2] = in_128[2u * 32u + wi];
        quad[3] = in_128[3u * 32u + wi];
        uint64_t off_words = basin_base + (uint64_t)wi * 256ull + (uint64_t)(slot * 4u);
        if (cuMemcpyHtoD((CUdeviceptr)(d_weights + off_words * 4ull), quad, 16u) != CUDA_SUCCESS) {
            return -2;
        }
    }
    return 0;
}

static uint32_t pack_i8x4_host(int32_t b0, int32_t b1, int32_t b2, int32_t b3) {
    return ((uint32_t)(b0 & 255))
         | (((uint32_t)(b1 & 255)) << 8u)
         | (((uint32_t)(b2 & 255)) << 16u)
         | (((uint32_t)(b3 & 255)) << 24u);
}

static uint32_t pack_body_node_host(
    uint32_t par, uint32_t tis, uint32_t ang_q, uint32_t len_q, uint32_t rad_q, uint32_t sym, uint32_t jch
) {
    return (par & 7u) | ((tis & 7u) << 3u) | ((ang_q & 63u) << 6u)
         | ((len_q & 31u) << 12u) | ((rad_q & 31u) << 17u)
         | ((sym & 1u) << 22u) | ((jch & 1u) << 23u);
}

static void build_apex_predator_weights(uint32_t out_128[128]) {
    memset(out_128, 0, 128u * sizeof(uint32_t));
    // Sub 0 (Motors: k=0 Thrust, k=1 Turn, k=2 Sprint/Burst, k=3 Jaw Snap)
    // w[0..3]=recurrent pn0..pn3, w[4..7]=sensory pi0..pi3
    // Thrust (k=0): strong pursuit on visual prey (i0..i2) + blood scent (i7) + adult cruise bias (i9)
    out_128[0 * 32 + 0 * 8 + 0] = pack_i8x4_host(28, 0, 18, 0);
    out_128[0 * 32 + 0 * 8 + 4] = pack_i8x4_host(42, 46, 26, 0);   // vis_r, vis_g, vis_b
    out_128[0 * 32 + 0 * 8 + 5] = pack_i8x4_host(-10, 0, -14, 58); // blood scent boosts chase
    out_128[0 * 32 + 0 * 8 + 6] = pack_i8x4_host(0, 44, 0, 0);     // baseline adult swim drive
    out_128[0 * 32 + 0 * 8 + 7] = pack_i8x4_host(8, -16, 0, -24);  // chase non-kin prey

    // Turn (k=1): sharp visual steering toward prey (i3 = vis_s)
    out_128[0 * 32 + 1 * 8 + 0] = pack_i8x4_host(0, 14, 0, 0);
    out_128[0 * 32 + 1 * 8 + 4] = pack_i8x4_host(0, 0, 0, 88);     // vis_s -> turn toward prey
    out_128[0 * 32 + 1 * 8 + 5] = pack_i8x4_host(0, -16, 0, 0);    // resist lateral drift

    // Sprint / Burst (k=2): surge on prey sight & blood scent
    out_128[0 * 32 + 2 * 8 + 4] = pack_i8x4_host(38, 44, 24, 0);
    out_128[0 * 32 + 2 * 8 + 5] = pack_i8x4_host(0, 0, 18, 52);
    out_128[0 * 32 + 2 * 8 + 7] = pack_i8x4_host(0, -18, 0, -32);

    // Jaw Open/Snap (k=3): oscillatory bite cycle coupled with sub3 k0 when prey/blood detected!
    out_128[0 * 32 + 3 * 8 + 0] = pack_i8x4_host(12, 0, 16, -24);
    out_128[0 * 32 + 3 * 8 + 3] = pack_i8x4_host(-72, 0, 0, 0);    // negative feedback from sub3 k0 -> snap oscillation
    out_128[0 * 32 + 3 * 8 + 4] = pack_i8x4_host(56, 62, 34, 0);   // snap when seeing prey
    out_128[0 * 32 + 3 * 8 + 5] = pack_i8x4_host(0, 0, 0, 64);     // snap on blood scent
    out_128[0 * 32 + 3 * 8 + 7] = pack_i8x4_host(0, -12, 0, -48);  // don't bite kin!

    // Sub 3 k=0 (Oscillator partner for Jaw Snap)
    out_128[3 * 32 + 0 * 8 + 0] = pack_i8x4_host(0, 0, 0, 76);     // driven by k3 jaw open
    out_128[3 * 32 + 0 * 8 + 3] = pack_i8x4_host(18, 0, 0, 0);

    // Sub 1: k=0 Repro N4, k=1 Heal N5, k=2 Grow N6, k=3 Pheromone N7
    out_128[1 * 32 + 0 * 8 + 5] = pack_i8x4_host(0, 0, 68, 0);     // breed when energy high
    out_128[1 * 32 + 0 * 8 + 6] = pack_i8x4_host(-24, 48, 0, 0);   // mature & healthy
    out_128[1 * 32 + 1 * 8 + 5] = pack_i8x4_host(0, 0, 32, 0);     // heal when energy positive
    out_128[1 * 32 + 1 * 8 + 6] = pack_i8x4_host(74, 0, 0, 0);     // heal on somatic wear (i8)
    out_128[1 * 32 + 2 * 8 + 5] = pack_i8x4_host(0, 0, 56, 0);     // grow when fed
    out_128[1 * 32 + 2 * 8 + 6] = pack_i8x4_host(0, -32, 0, 0);    // grow when juvenile
    out_128[1 * 32 + 3 * 8 + 5] = pack_i8x4_host(0, 0, 0, 42);     // emit hunting pheromone on blood

    // Sub 2: k=0 Stomach Acid N8 (digest meat chunks efficiently when stomach has food)
    out_128[2 * 32 + 0 * 8 + 7] = pack_i8x4_host(0, 66, 48, 0);    // i13 stomach fullness + i14 chunk size
}

int32_t pelagic_db_pack_apex_invader(uint32_t* out_16, uint32_t* out_weights128, uint32_t spawn_cnt) {
    if (!out_16 || !out_weights128) return -1;
    uint32_t cnt = (spawn_cnt > 0u) ? spawn_cnt : 6u;
    if (cnt > 6u) cnt = 6u;

    // Pick highest-diet Zoo specimen (preferring one with real 128w brain weights!)
    int32_t best_idx = -1;
    float   best_diet = -1.0f;
    int32_t best_has_w = -1;
    float   best_mass = -1.0f;
    for (int32_t i = 0; i < g_spec_count; i++) {
        const PelagicSpecimen* sp = &g_spec_cache[i];
        int better = 0;
        if (sp->diet > best_diet + 0.02f) {
            better = 1;
        } else if (sp->diet >= best_diet - 0.02f) {
            if (sp->has_weights > best_has_w) better = 1;
            else if (sp->has_weights == best_has_w && sp->mass > best_mass) better = 1;
        }
        if (better) {
            best_idx   = i;
            best_diet  = sp->diet;
            best_has_w = sp->has_weights;
            best_mass  = sp->mass;
        }
    }

    if (best_idx >= 0) {
        const PelagicSpecimen* sp = &g_spec_cache[best_idx];
        pelagic_db_pack_zoo_custom(best_idx, out_16, cnt);
        if (sp->has_weights) {
            memcpy(out_weights128, sp->weights, 128u * sizeof(uint32_t));
        } else {
            build_apex_predator_weights(out_weights128);
        }
        return 1;
    }

    // Fallback when Zoo is empty: fierce built-in Apex Carnivore blueprint!
    // Tissues: 0=Muscle, 1=Jaw/Digest, 2=Armor, 3=Sensor, 4=Storage, 5=Venom
    out_16[0] = pack_body_node_host(0u, 0u, 32u, 18u, 16u, 0u, 0u); // Root Muscle Torso
    out_16[1] = pack_body_node_host(0u, 1u, 36u, 20u, 14u, 1u, 0u); // Forward Paired Mandibles
    out_16[2] = pack_body_node_host(0u, 3u, 38u, 10u,  9u, 1u, 0u); // Forward Predator Eyes
    out_16[3] = pack_body_node_host(0u, 2u, 32u, 14u, 13u, 0u, 0u); // Armored Dorsal Carapace
    out_16[4] = pack_body_node_host(0u, 0u, 50u, 20u,  9u, 1u, 0u); // Swept Pectoral Pursuit Fins
    out_16[5] = pack_body_node_host(0u, 0u,  0u, 24u, 11u, 0u, 1u); // Powerful Caudal Tail Fin
    out_16[6] = pack_body_node_host(1u, 5u, 34u, 11u,  8u, 1u, 0u); // Venom Fang Glands
    out_16[7] = pack_body_node_host(0u, 4u,  4u, 12u, 10u, 0u, 0u); // Hunting Stamina Storage Sac

    float diet = 0.92f;
    float r = 0.96f, g = 0.20f, b = 0.16f;
    memcpy(&out_16[8],  &diet, 4u);
    memcpy(&out_16[9],  &r,    4u);
    memcpy(&out_16[10], &g,    4u);
    memcpy(&out_16[11], &b,    4u);
    out_16[12] = cnt;
    out_16[13] = (60u << 24u) | 4095u; // Adult, 0 wear, ~1.90x longevity
    out_16[14] = 1246925856u;          // Balanced DEFAULT_EVO_GENE
    out_16[15] = 0u;

    build_apex_predator_weights(out_weights128);
    return 0;
}

int32_t pelagic_db_get_zoo_weights(int32_t zoo_idx, uint32_t* out_128) {
    if (!out_128) return 0;
    const PelagicSpecimen* sp = pelagic_db_get_specimen_cached(zoo_idx);
    if (!sp || !sp->has_weights) return 0;
    memcpy(out_128, sp->weights, 128u * sizeof(uint32_t));
    return 1;
}

int32_t pelagic_db_save_selected_to_zoo_ext(
    int32_t gen, int32_t clade_id, float diet, float mass,
    float r, float g, float b, const uint32_t* body8, const uint32_t* weights128,
    uint32_t life_state, uint32_t evo_gene
) {
    char nm[48];
    const PelagicClade* cl = pelagic_tree_find_by_id(clade_id);
    if (cl && cl->sci_name[0]) snprintf(nm, sizeof(nm), "%s G%d", cl->sci_name, gen);
    else snprintf(nm, sizeof(nm), "Specimen C%d G%d", clade_id, gen);
    return save_specimen_with_genes(nm, gen, clade_id, diet, mass, r, g, b, body8, weights128, life_state, evo_gene);
}

int32_t pelagic_db_save_selected_to_zoo(
    int32_t gen, int32_t clade_id, float diet, float mass,
    float r, float g, float b, const uint32_t* body8, const uint32_t* weights128
) {
    return pelagic_db_save_selected_to_zoo_ext(
        gen, clade_id, diet, mass, r, g, b, body8, weights128,
        436211711u, 1246925856u
    );
}

int32_t pelagic_db_pack_zoo_custom(int32_t zoo_idx, uint32_t* out_16, uint32_t spawn_cnt) {
    const PelagicSpecimen* sp = pelagic_db_get_specimen_cached(zoo_idx);
    if (!sp || !out_16) return -1;
    for (int i = 0; i < 8; i++) out_16[i] = sp->body[i] & 0x00FFFFFFu;
    memcpy(&out_16[8],  &sp->diet,   4u);
    memcpy(&out_16[9],  &sp->rgb[0], 4u);
    memcpy(&out_16[10], &sp->rgb[1], 4u);
    memcpy(&out_16[11], &sp->rgb[2], 4u);
    out_16[12] = (spawn_cnt > 0u) ? spawn_cnt : 4u;
    out_16[13] = sp->life_state ? sp->life_state : 436211711u;
    out_16[14] = sp->evo_gene ? sp->evo_gene : 1246925856u;
    out_16[15] = (uint32_t)(zoo_idx + 1);
    return 0;
}

int32_t pelagic_db_delete_zoo_by_idx(int32_t zoo_idx) {
    const PelagicSpecimen* sp = pelagic_db_get_specimen_cached(zoo_idx);
    if (!sp) return -1;
    return pelagic_db_delete_specimen(sp->id);
}

void pelagic_pack_custom_blueprint(
    const uint32_t* body8, float diet, float r, float g, float b, uint32_t spawn_cnt, uint32_t* out_16
) {
    if (!body8 || !out_16) return;
    for (int i = 0; i < 8; i++) out_16[i] = body8[i] & 0x00FFFFFFu;
    memcpy(&out_16[8],  &diet, 4u);
    memcpy(&out_16[9],  &r,    4u);
    memcpy(&out_16[10], &g,    4u);
    memcpy(&out_16[11], &b,    4u);
    out_16[12] = (spawn_cnt > 0u) ? spawn_cnt : 6u;
    out_16[13] = 0u; out_16[14] = 0u; out_16[15] = 0u;
}

int32_t pelagic_db_drain_tree_milestones(float sim_min, int64_t snap_id) {
    int32_t kind = 0;
    char title[72];
    int32_t logged = 0;
    while (pelagic_tree_pop_milestone(&kind, title, (int32_t)sizeof(title)) > 0) {
        pelagic_db_log_event(sim_min, kind, title, snap_id);
        logged++;
    }
    return logged;
}
