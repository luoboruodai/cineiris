#!/usr/bin/env bash
# KinoLens 电影光学镜头 v2.0.0 — clean configure, universal build, CTest run,
# and .plugin bundle verification (macOS).
#
# Targets produced by CMake:
#   kinolens_core        static optical core library
#   kinolens_cli_render  offline visual render CLI (build/kinolens_cli_render)
#   bench_render         paired v1/v2 benchmark runner (not a CTest test)
#   test_*               CTest unit / stress suites
#   KinoLens             After Effects MODULE -> build/KinoLens.plugin
#
# The After Effects plug-in target requires the licensed Adobe AE SDK. CMake
# auto-detects it via -DAE_SDK_ROOT, $AE_SDK_ROOT, or common local paths. When
# the SDK is absent and KINOLENS_BUILD_AE_PLUGIN=AUTO (the default), CMake skips
# KinoLens.plugin with a STATUS message and this script verifies the core, CLI,
# and CTest suites only (matching GitHub Actions).
#
# Environment:
#   AE_SDK_ROOT               Path to the Adobe After Effects SDK (optional)
#   KINOLENS_BUILD_AE_PLUGIN  AUTO (default) | ON | OFF
#                             (CINEIRIS_BUILD_AE_PLUGIN is accepted as a fallback)
#   JOBS                      Parallel build jobs (default: hw.ncpu)
#   BUNDLE_NAME               Bundle stem without ".plugin" (default: KinoLens)
#
# Usage:
#   ./scripts/build_macos.sh                 # clean Release build in ./build
#   ./scripts/build_macos.sh build-asan      # build into ./build-asan (not wiped)
#   AE_SDK_ROOT=/path/to/AE_SDK ./scripts/build_macos.sh
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

build_dir="${1:-build}"
bundle_stem="${BUNDLE_NAME:-${PLUGIN_NAME:-KinoLens}}"
ae_mode="${KINOLENS_BUILD_AE_PLUGIN:-${CINEIRIS_BUILD_AE_PLUGIN:-AUTO}}"
ae_mode_upper="$(printf '%s' "$ae_mode" | tr '[:lower:]' '[:upper:]')"
jobs="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}"

if [[ "$build_dir" == "build" ]]; then
    rm -rf "$root/build"
fi

cmake_args=(
    -S . -B "$build_dir"
    -DCMAKE_BUILD_TYPE=Release
    -DBUILD_TESTING=ON
    -DKINOLENS_BUILD_AE_PLUGIN="$ae_mode_upper"
)
if [[ -n "${AE_SDK_ROOT:-}" ]]; then
    cmake_args+=(-DAE_SDK_ROOT="$AE_SDK_ROOT")
fi

cmake "${cmake_args[@]}"
cmake --build "$build_dir" -j"$jobs"
ctest --test-dir "$build_dir" --output-on-failure --no-tests=error

bundle_path="$build_dir/${bundle_stem}.plugin"
if [[ ! -d "$bundle_path" ]]; then
    # Fall back to the sole *.plugin produced by CMake (e.g. after a rename).
    shopt -s nullglob
    found=("$build_dir"/*.plugin)
    shopt -u nullglob
    if [[ ${#found[@]} -eq 1 ]]; then
        bundle_path="${found[0]}"
    fi
fi

if [[ -d "$bundle_path" ]]; then
    python3 scripts/verify_bundle.py --bundle "$bundle_path"
elif [[ "$ae_mode_upper" == "ON" ]]; then
    echo "[FAIL] KINOLENS_BUILD_AE_PLUGIN=ON but no .plugin bundle was produced in $build_dir" >&2
    exit 1
else
    echo "[SKIP] No ${bundle_stem}.plugin in $build_dir (After Effects SDK absent or KINOLENS_BUILD_AE_PLUGIN=$ae_mode_upper)."
    echo "       kinolens_core, kinolens_cli_render, bench_render, and CTest suites were built and tested."
    echo "       Set AE_SDK_ROOT=<path-to-After-Effects-SDK> and re-run to build and verify ${bundle_stem}.plugin."
fi
