# Pelagic

A **100% pure-Glorious** GPU-resident fluid artificial-life & evolution observatory (**0 custom C files, 0 Cairo**).

Pelagic pairs a seamless multi-tile coupled-fluid simulation megakernel (`sm_86` PTX, **128 regs / 0 bytes stack frame / 0 spills / 2 active blocks per SM**), a pure-Glorious PTX articulated modular-body SDF renderer, **CUDA 13 Green Contexts** (`60 SMs` compute + `8 SMs` render) & double-buffered **CUDA Graphs** via [`gpu_present`](../grandiose-lower/packages/gpu-present), a pure-Glorious **`covey_ui`** Observatory HUD, and direct pure-Glorious **SQLite + Zstd** persistence.

## Build & Run

```bash
GLORIOUS=glorious2 glorious-build build --release
./target/bin/pelagic
```

Audit PTX register pressure and zero-spill budget:

```bash
./ptx-check.sh
```

Launching `./target/bin/pelagic` opens into the **Main Menu & Scenario Setup** where you can resume a saved ocean or configure a fresh scenario (`Single LUCA`, `Random Soup`, or `Custom / Zoo`, world capacity up to `Mega 65k`, topology, and 9 live-toggleable environment/evolution rules).

- **Version-pooled SQLite persistence (`pelagic.db`, `fmt_ver = 4`):** Automatically purges incompatible legacy prototype runs while preserving Zoo specimens.
- **Rolling autosave compaction:** Maintains **1 rolling auto-save** (atomically compacted with `PRAGMA auto_vacuum = INCREMENTAL`) plus permanent **Daily 24-sim-hour archives** and manual `[F5]` bookmarks — keeping overnight runs lean while preserving full Tree of Life, Muller waterfall history, Specimen Zoo (with saved 128-word CTRNN brains), Milestones, and Census telemetry.

## Key Controls (Press `[H]` anytime)

| Key / Mouse | Action |
|---|---|
| `Esc` | Close open modal/selection, or open/close the **Main Menu** |
| `WASD` / Arrows / Left-Drag | Pan camera smoothly across the continuous ocean |
| `Wheel` / `M` / `Home` | Zoom in/out, toggle Full-Ocean Overview, or recenter |
| `Left-Click` | Select & inspect swimmer (`entity_uid`-tracked across tiles!) |
| `F` | Follow selected swimmer (with optional **Auto-Follow Offspring**) |
| `Space` / `T` / `Up` / `Down` | Pause, toggle `1× ↔ MAX` Turbo, or double/halve speed |
| `1` – `8` | Interactive GPU Tools: **Inspect**, **Stir**, **Algae**, **Meat**, **Spawn**, **Sculpt** (LMB raise / RMB carve), **Mutagen**, **Grab & Transplant** |
| `V` | Cycle 6 render overlays: **Ocean / Trophic / Flow / Algae / Biomes / Scent** |
| `Y` | Open **Tree of Life 3.0** (**Top-Down Cladogram**, **Bibites Muller Flow**, **Spindle Tree**, **Directed Food Web**, Ancestor-Diff, Morph Scrubber, Biogeography Heatmap, Fossil Resurrection, 2× pure-Glorious PNG Export) |
| `B` | Open **Modular Creature Designer & SQLite Specimen Zoo** (7 tissues, gene sliders, saved evolved 128w brains) |
| `L` | Open **Ocean Lab & Disaster Shocks** (6 sliders, 9 live rule toggles, **Solar Winter**, **Nutrient Drought**, **Mass Mutator**, **Apex Invasion**) |
| `O` | Open **Saved Runs & Auto-Milestones** (with CSV export) |
| `N` / `G` / `P` | Toggle Minimap Radar, Evolution Charts / **r-vs-K Niche Atlas**, or Sensory Plasticity |
| `F5` / `F9` / `F10` | Bookmark snapshot, Rewind, or Step Forward |
| `F11` / `Tab` / `F12` | Toggle Fullscreen, Pure Aquarium Mode (hide UI), or Save Screenshot |

## CLI Options

```bash
./target/bin/pelagic [options]
  --db PATH                        SQLite database path (default: pelagic.db)
  --new                            Start a fresh ocean instead of auto-resuming
  --start-menu                     Open directly into Main Menu
  --luca                           Seed from Single LUCA ancestor
  --world small|med|large|mega     Capacity: 3.8k / 15.4k / 34.6k / 66.6k max swimmers
  --style archipelago|atolls|open  Ocean topology
  --turbo                          Launch directly in MAX Turbo mode
  --overview                       Start zoomed out to full ocean overview
  --trophic | --flow | --algae | --biomes | --scent
  --plasticity                     Enable bounded sensory Hebbian plasticity
  --inspect | --lab | --tree | --foodweb | --hall | --design | --runs | --help-screen
  --tree-view tree|muller|spindle|foodweb
  --tree-color species|diet|armor|venom|segs
  --headless                       Run without opening a window
  --frames N                       Stop automatically after N frames
  --dump-ppm PATH                  Dump final rendered frame to PATH
```

## Pure-Glorious Architecture

Zero C files live in this repository — every layer is written in Glorious:

- **GPU Megakernel & SDF Renderer (`src/main.glorious`, `0` PTX spills):**
  - `pelagic_sim_burst` (`128 regs`, `48 B` packed `d_org`, `f16x2` packed fluid, `16 B` `d_stats`, `512 B` `d_weights`):
    - Coupled `32×32` Semi-Lagrangian Navier-Stokes fluid tiles with closed-loop **corpse/vent-to-bloom Nutrient Upwelling** and regional biomes/climate eras.
    - **7 Modular Tissues** (Muscle, Digest/Jaw, Armor, Sensor, Storage, Venom, Brood/Egg Sac) + physical drifting eggs & dual-mode jaws (continuous graze vs. heavy snap bite).
    - **16-Sense / 9-Motor INT8 DP4A CTRNN (`512` synapses):** 8 external (`VisR/G/B`, `Prox`, `FlwF/L`, size-normalized `Enrg`, pure `Blood`) + 8 interoceptive/social (`Wear/Pain`, `Maturity`, asymptotic `Age`, `Sun`, pure `Phero`, `GutFull`, `Chunk`, visual `Kin`) → 7 hidden interneurons + 9 motors (`Swim`, `Turn`, `Fin`, `Jaw`, `Repro`, `Heal`, `Grow`, `Signal`, `Acid`).
    - **Emergent Life-History 2.0 & Digestion 2.0:** Rising-entropy aging with brain-controlled `N5 Heal` (flat tax + repair fuel), genetic `Repair/Longevity (1.1×–4.5×)`, genetic `Puberty Gate (35%–95%)`, energy-conserving `N6 Grow`, bite-size surface-area chunk digestion + `N8 Acid` speed/efficiency/ulcer tradeoff, **5-gene modular evolvable mutability** (`Global`, `Brain W`, `Brain Conn`, `Body Geom`, `Body Struct`), and minimalist **Mutual `N4` Contact + Gamete Energy-Share Sexual Selection** (with asexual fallback).
  - `pelagic_render_frame` (`102 regs`) + `pelagic_composite_ui` (`13 regs`): Articulated 8-node bilateral SDF renderer with visible somatic scars, pulsing cyan `N5` healing halos, growing embryo eggs, daytime reef caustics, and bioluminescent night mode on 8 isolated render SMs.
  - `pelagic_apply_tool` (`56 regs`): Interactive God tools + Disaster Lab shocks (`Nutrient Drought`, `Mass Mutator`, `Apex Invasion`).
- **Phylogeny, Food Web, Hall of Fame & Niche Atlas (`src/sim_tree.glorious`):**
  - 512-clade speciation tracker with medoid representatives, synchronized 48-slice Muller history, `20×12` biogeography heatmaps, fork mutation badges, extinction cause inference, Latin binomials, 480-dot `r-vs-K` Niche Scatterplot sampling, minimap builder, and lossless 48B `f32↔f16` organism codec.
- **Persistence & Specimen Bank (`src/db.glorious`):**
  - Direct `extern "C"` bindings to `libsqlite3`, `libzstd`, and `libcuda` (`cuMemcpyDtoH_v2`/`HtoD_v2`) — WAL + incremental auto-vacuum, `fmt_ver = 4` version pool, atomic rolling autosave compaction, Zoo specimens with 128-word brains & life-history genes, and census CSV export.
- **Observatory HUD (`src/ui/` + `covey_ui`):**
  - `src/ui/{ui,ctx,state,ffi_data,hud,inspect,tree,modals}.glorious`: Pure-Glorious software-rasterized obsidian-glass HUD via `covey_ui` (premultiplied `0xAARRGGBB` uploaded straight to `d_ui` CUDA composite), featuring the Interactive 16S/7H/9M Brain Probe with Auto-Translated **Evolved Reflex** pills, 3-plot Telemetry + **r-vs-K Niche Atlas**, Tree 3.0 + Food Web + pure-Glorious 2× PNG export, Creature Designer, Ocean Lab & Disaster Shocks, Runs Manager, and Main Menu.
- **Presentation & CUDA Runtime (`gpu_present` package):**
  - Imports `gpu_present` from `../grandiose-lower/packages/gpu-present` for zero-copy Vulkan↔CUDA swapchain interop, CUDA 13 Green Contexts, double-buffered ping-pong CUDA Graphs, and GLFW input.
