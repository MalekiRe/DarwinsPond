# Pelagic

A GPU-resident fluid artificial-life & evolution observatory written in **Glorious** — combining a seamless multi-tile archipelago simulation megakernel (`sm_86` PTX, **0 bytes stack frame / 0 spills**), a pure-Glorious PTX articulated modular-body SDF renderer, **CUDA 13 Green Contexts** (`60 SMs` sim + `8 SMs` render), **zero-copy CUDA↔Vulkan** presentation, a **Cairo Observatory UI** with **Top-Down Tree of Life 3.0 & Bibites-style Muller Waterfall**, and **automated SQLite + Zstd persistence**.

## Build & Run

```bash
./build.sh
./target/pelagic
```

By default Pelagic automatically opens `pelagic.db` in the current directory:
- **Auto-resumes** the latest saved state (pass `--new` to start a fresh ocean).
- **Lean snapshot retention:** keeps **1 rolling latest auto-save** (overwritten in-place), up to **10 daily in-game archives** (1 per 24 simulated hours), and any manual `[F5]` bookmarks — while preserving the complete lightweight **Tree of Life**, **Bibites Muller population history**, **Specimen Zoo**, **Milestones**, and **Census** tables.

## Key Controls (Press `[H]` or `[F1]` anytime)

| Key / Mouse | Action |
|---|---|
| `WASD` / Arrows / Left-Drag | Pan camera smoothly across the continuous ocean |
| `Wheel` / `M` / `Home` | Zoom in/out, toggle Full-Ocean Overview, or recenter |
| `Left-Click` | Select & inspect swimmer (`entity_uid`-tracked across tiles!) |
| `F` | Follow selected swimmer (with optional **Auto-Follow Offspring**) |
| `Space` / `T` / `Up` / `Down` | Pause, toggle `1× ↔ MAX` Turbo, or double/halve speed |
| `1` – `8` | Interactive GPU Tools: **Inspect**, **Stir**, **Algae**, **Meat**, **Spawn**, **Sculpt** (LMB raise / RMB carve), **Mutagen**, **Grab & Transplant** |
| `V` | Cycle render overlay: **Ocean / Trophic / Flow / Algae** |
| `Y` | Open **Tree of Life 3.0** (**Top-Down Tree**, **Bibites Muller Waterfall**, **Spindle Tree**, Color-By, Limb-Diff, Evolution Morph, Mini Range Heatmap, Fossil Resurrection) |
| `B` | Open **Modular Creature Designer & SQLite Specimen Zoo** |
| `L` | Open **Ocean Lab & Sandbox Controls** (live physics sliders, world events, Small 3.8k / Med 15.4k / Large 34.6k scenarios) |
| `O` | Open **Saved Runs & Auto-Milestones** (with CSV export) |
| `N` / `C` / `P` | Toggle Minimap Radar, Evolution Charts, or Sensory Plasticity |
| `F5` / `F9` / `F10` | Bookmark snapshot, Rewind, or Step Forward |
| `F11` / `Tab` / `F12` | Toggle Fullscreen, Hide UI, or Save Screenshot |

## CLI Options

```bash
./target/pelagic [options]
  --db PATH            SQLite database path (default: pelagic.db)
  --new                Start a fresh ocean instead of auto-resuming
  --world small|med|large   Capacity: 3.8k / 15.4k / 34.6k max swimmers
  --style archipelago|atolls|open   Ocean topology
  --turbo              Launch directly in MAX Turbo mode
  --overview           Start zoomed out to full ocean overview
  --trophic | --flow | --algae      Start in specified render overlay
  --plasticity         Enable bounded sensory Hebbian plasticity on launch
  --inspect | --lab | --tree | --design | --runs | --help-screen
  --headless           Run without opening a window
  --frames N           Stop automatically after N frames
  --dump-ppm PATH      Dump final rendered frame to PATH
```

## Architecture

- **Pure-Glorious GPU Kernels (`src/main.glorious`, `0` PTX spills):**
  - `pelagic_sim_burst`: Coupled `32×32` Semi-Lagrangian Navier-Stokes fluid tiles (double-buffered ping-pong = zero tile seams), 6 modular tissues (Muscle, Digestive, Armor, Sensor, Storage, Venom) wired directly into physics, juvenile ontogeny, cross-tile 8-ray retina raycasting, 16-neuron INT8 CTRNN brains (`dp4a.s32.s32`), drifting corpses → algae reabsorption, hydrothermal vents, pheromone trails, and persistent 32-bit `entity_uid` / `parent_uid` tracking.
  - `pelagic_apply_tool`: Interactive GPU god tools (Stir, Algae, Meat, Spore, Sculpt Land/Water, Mutagen, Grab/Transplant, Targeted Clone/Mutate/Feed/Kill, Custom Blueprint Spawn).
  - `pelagic_render_frame` + `pelagic_composite_ui`: Articulated 8-node bilateral modular-body SDF renderer with live 8-ray retina fan, species territory spotlight, hydrothermal vent plumes, sun caustics, and zero-copy UI compositing.
- **Native Interop, Phylogeny & Observatory UI (`native/`):**
  - `vk_cuda_present.c`: CUDA 13 Green Contexts (`60 + 8 SMs`), zero-copy `VK_KHR_external_memory_fd` / `VK_KHR_external_semaphore_fd` presenter, and DPMS-safe GLFW input.
  - `pelagic_tree.c`: 512-clade phylogeny tracker with medoid representatives, synchronized 48-slice population history, `20×12` biogeography range heatmaps, fork mutation badges, extinction cause inference, and Latin binomial naming.
  - `pelagic_db.c`: SQLite WAL + Zstd snapshots, persisted clades/history/eras, Specimen Zoo, and census CSV export.
  - `pelagic_ui*.c`: Modular Cairo HUD, Inspector 2.0 (real unpacked INT8 CTRNN connectome), Tree of Life 3.0 (Top-Down Tree, Bibites Muller Waterfall, Spindle Tree), Creature Designer, Zoo, Lab, and Runs/Milestones modals.
