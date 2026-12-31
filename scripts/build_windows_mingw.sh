#!/usr/bin/env bash
# Cross-compile KinoLens v2.0.1 for Windows x86-64 with MinGW (self-contained runtime).
#
# Output:
#   build-win/module/KinoLens.aex   (static libgcc/libstdc++/winpthread; system DLLs only)
#
# Environment:
#   AE_SDK_ROOT      Adobe After Effects SDK root (auto-probed if omitted)
#   MINGW_TRIPLE     Toolchain triple (default: x86_64-w64-mingw32)
#   BUILD_DIR        Build directory (default: build-win; wiped unless KEEP_BUILD_DIR=1)
#   BUILD_TESTING    ON to also cross-build CTest executables (default: OFF; not run under Wine)
#   JOBS             Parallel build jobs (default: hw.ncpu or 8)
#
# Usage:
#   ./scripts/build_windows_mingw.sh
#   AE_SDK_ROOT=/path/to/AE_SDK BUILD_TESTING=ON ./scripts/build_windows_mingw.sh
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

mingw_triple="${MINGW_TRIPLE:-x86_64-w64-mingw32}"
build_dir="${BUILD_DIR:-${1:-build-win}}"
build_testing="${BUILD_TESTING:-OFF}"
jobs="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 8)}"

for tool in "${mingw_triple}-g++" "${mingw_triple}-windres" "${mingw_triple}-objdump"; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "[FAIL] Required MinGW tool not found in PATH: $tool" >&2
        exit 1
    fi
done

if [[ "$build_dir" == "build-win" && "${KEEP_BUILD_DIR:-0}" != "1" ]]; then
    rm -rf "$root/build-win"
fi

ae_sdk_root="${AE_SDK_ROOT:-}"
if [[ -z "$ae_sdk_root" && -f "$HOME/Documents/EdgeViz/plugin/SDK/Headers/AE_Effect.h" ]]; then
    ae_sdk_root="$HOME/Documents/EdgeViz/plugin/SDK"
fi

cmake_args=(
    -S .
    -B "$build_dir"
    -DCMAKE_SYSTEM_NAME=Windows
    -DCMAKE_CXX_COMPILER="${mingw_triple}-g++"
    -DCMAKE_RC_COMPILER="${mingw_triple}-windres"
    -DCMAKE_BUILD_TYPE=Release
    -DBUILD_TESTING="$build_testing"
    -DKINOLENS_BUILD_AE_PLUGIN=ON
)
if [[ -n "$ae_sdk_root" ]]; then
    cmake_args+=(-DAE_SDK_ROOT="$ae_sdk_root")
fi

echo "=== Configuring Windows x86-64 MinGW cross-build ($build_dir) ==="
cmake "${cmake_args[@]}"

if [[ "$(printf '%s' "$build_testing" | tr '[:lower:]' '[:upper:]')" == "ON" ]]; then
    echo "=== Building KinoLens.aex and test executables ==="
    cmake --build "$build_dir" -j"$jobs"
else
    echo "=== Building KinoLens.aex ==="
    cmake --build "$build_dir" --target KinoLens -j"$jobs"
fi

aex_path="$build_dir/module/KinoLens.aex"
if [[ ! -f "$aex_path" ]]; then
    echo "[FAIL] Expected plug-in not produced: $aex_path" >&2
    exit 1
fi

verify_args=("$aex_path" "--pipl" "$build_dir/kinolens.pipl")
if [[ -n "$ae_sdk_root" ]]; then
    verify_args+=("--sdk-root" "$ae_sdk_root")
fi
python3 scripts/verify_windows_aex.py "${verify_args[@]}"

# Confirm any cross-built executables also link only system DLLs (never run under Wine).
if [[ "$(printf '%s' "$build_testing" | tr '[:lower:]' '[:upper:]')" == "ON" ]]; then
    shopt -s nullglob
    for exe in "$build_dir"/*.exe; do
        bad_dlls="$("${mingw_triple}-objdump" -p "$exe" | grep -i 'DLL Name:' | grep -Ei 'libstdc\+\+|libgcc|libwinpthread|libpthread' || true)"
        if [[ -n "$bad_dlls" ]]; then
            echo "[FAIL] $exe links non-system MinGW DLLs:" >&2
            echo "$bad_dlls" >&2
            exit 1
        fi
        echo "[PASS] $exe static runtime check (no MinGW runtime DLLs)"
    done
    shopt -u nullglob
fi

echo "=== Imported DLLs of $aex_path (proof) ==="
"${mingw_triple}-objdump" -p "$aex_path" | grep 'DLL Name:'
