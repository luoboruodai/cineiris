#!/usr/bin/env bash
# CineIris (电影光学景深) — clean configure, universal build, CTest run, and
# .plugin bundle verification (macOS).
#
# Targets produced by CMake:
#   cineiris_core        static optical core library
#   cineiris_cli_render  offline visual render CLI (build/cineiris_cli_render)
#   test_*               CTest unit / stress suites
#   CineIris             After Effects MODULE -> build/CineIris.plugin
#
# The After Effects plug-in target requires the licensed Adobe AE SDK. CMake
# auto-detects it via -DAE_SDK_ROOT, $AE_SDK_ROOT, or common local paths. When
# the SDK is absent and CINEIRIS_BUILD_AE_PLUGIN=AUTO (the default), CMake skips
# CineIris.plugin with a STATUS message and this script verifies the core, CLI,
# and CTest suites only (matching GitHub Actions macos-14).
#
# Environment:
#   AE_SDK_ROOT               Path to the Adobe After Effects SDK (optional)
#   CINEIRIS_BUILD_AE_PLUGIN  AUTO (default) | ON | OFF
#   JOBS                      Parallel build jobs (default: hw.ncpu)
#   BUNDLE_NAME               Bundle stem without ".plugin" (default: CineIris)
#
# Usage:
#   ./scripts/build_macos.sh                 # clean Release build in ./build
#   ./scripts/build_macos.sh build-asan      # build into ./build-asan (not wiped)
#   AE_SDK_ROOT=/path/to/AE_SDK ./scripts/build_macos.sh
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

build_dir="${1:-build}"
bundle_stem="${BUNDLE_NAME:-${PLUGIN_NAME:-CineIris}}"
ae_mode="${CINEIRIS_BUILD_AE_PLUGIN:-AUTO}"
ae_mode_upper="$(printf '%s' "$ae_mode" | tr '[:lower:]' '[:upper:]')"
jobs="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}"

if [[ "$build_dir" == "build" ]]; then
    rm -rf "$root/build"
fi

cmake_args=(
    -S . -B "$build_dir"
    -DCMAKE_BUILD_TYPE=Release
    -DBUILD_TESTING=ON
    -DCINEIRIS_BUILD_AE_PLUGIN="$ae_mode_upper"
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
    echo "[FAIL] CINEIRIS_BUILD_AE_PLUGIN=ON but no .plugin bundle was produced in $build_dir" >&2
    exit 1
else
    echo "[SKIP] No ${bundle_stem}.plugin in $build_dir (After Effects SDK absent or CINEIRIS_BUILD_AE_PLUGIN=$ae_mode_upper)."
    echo "       cineiris_core, cineiris_cli_render, and all CTest suites were built and verified."
    echo "       Set AE_SDK_ROOT=<path-to-After-Effects-SDK> and re-run to build and verify ${bundle_stem}.plugin."
fi
