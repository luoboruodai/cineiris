#!/usr/bin/env bash
# Build an instrumented v1 CLI harness from the frozen work/v1_ref_src worktree
# WITHOUT modifying that worktree or reusing v2 struct layouts.
#
# The harness uses the current F-owned tests/iris_cli_render.cpp compiled against
# v1 headers (KINOLENS_V2 is intentionally NOT defined). It supports --dump-raw,
# --repeat/--warmup, --threads and --bench-case for paired v1/v2 measurements.
#
# Usage:
#   ./scripts/build_v1_harness.sh [output_binary] [v1_src_root]
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
out_bin="${1:-$root/work/v2_bench/v1_cli_kinoharness}"
v1_root="${2:-$root/work/v1_ref_src}"
cxx="${CXX:-clang++}"

for f in "$v1_root/src/core/iris_types.h" "$v1_root/src/core/render_pipeline.cpp"; do
    if [[ ! -f "$f" ]]; then
        echo "[FAIL] Frozen v1 source root incomplete: $v1_root ($f missing)" >&2
        exit 1
    fi
done

mkdir -p "$(dirname "$out_bin")"

sources=(
    "$root/tests/iris_cli_render.cpp"
    "$v1_root/src/core/depth_focus.cpp"
    "$v1_root/src/core/aperture_iris.cpp"
    "$v1_root/src/core/aberrations.cpp"
    "$v1_root/src/core/breathing.cpp"
    "$v1_root/src/core/bokeh_finish.cpp"
    "$v1_root/src/core/render_pipeline.cpp"
    "$v1_root/src/ae/bilingual_ui.cpp"
)

compile_cmd=("$cxx" -std=c++17 -O3 -DNDEBUG
    -I"$v1_root/src" -I"$v1_root/tests" -I"$v1_root" -I"$root/tests")
if [[ "$(uname -s)" != "Darwin" ]]; then
    compile_cmd+=(-pthread)
fi
compile_cmd+=("${sources[@]}" -o "$out_bin")

echo "[v1-harness] Compiling $out_bin from $v1_root ($(git -C "$v1_root" rev-parse --short HEAD 2>/dev/null || echo unknown))"
"${compile_cmd[@]}"
chmod +x "$out_bin"
echo "[v1-harness] Ready: $out_bin"
