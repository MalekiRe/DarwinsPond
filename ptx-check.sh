#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
GLORIOUS_DIR="${GLORIOUS_DIR:-/home/malek/Projects/grandiose-lower}"
PTXAS="${PTXAS:-$HOME/.local/cuda-13.3/bin/ptxas}"

mkdir -p "$ROOT/target"
echo "[ptx-check] Staging package dependencies via glorious-build..."
(cd "$ROOT" && glorious-build check --release >/dev/null)
echo "[ptx-check] Emitting sm_86 PTX..."
(cd "$GLORIOUS_DIR" && glorious2 ptx "$ROOT/target/src/pelagic/main.glorious" -o "$ROOT/target/pelagic.ptx" --sm sm_86 --opt 3)
echo "[ptx-check] Auditing register pressure & spills with ptxas..."
"$PTXAS" --gpu-name=sm_86 -v "$ROOT/target/pelagic.ptx" -o "$ROOT/target/pelagic.cubin" 2>&1 \
    | grep -E "Compiling entry|stack frame|Used |error" || true
