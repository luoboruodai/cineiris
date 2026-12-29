cmake_minimum_required(VERSION 3.21)

if(CMAKE_HOST_APPLE)
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal macOS plugin architectures" FORCE)
    endif()
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS deployment target" FORCE)
    endif()
endif()

project(CineIris VERSION 1.0.0 LANGUAGES CXX)

# Default to an optimized Release build on single-config generators (Makefiles,
# Ninja) when the caller did not pass -DCMAKE_BUILD_TYPE=... Explicit Debug /
# RelWithDebInfo / sanitizer configurations are always honored.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING
        "Build type (Release, RelWithDebInfo, Debug, MinSizeRel)" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)
find_package(Threads REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# ============================================================================
# CineIris (电影光学景深) bundle identity
# These variables are substituted into src/ae/Info.plist.in via configure_file
# (@ONLY) and mirrored onto the CineIris MODULE target properties below.
# ============================================================================
set(CINEIRIS_BUNDLE_NAME  "CineIris")
set(CINEIRIS_BUNDLE_ID    "com.luoboruodai.cineiris")
set(CINEIRIS_DISPLAY_NAME "CineIris 电影光学景深")

set(MACOSX_BUNDLE_BUNDLE_NAME          "${CINEIRIS_BUNDLE_NAME}")
set(MACOSX_BUNDLE_GUI_IDENTIFIER       "${CINEIRIS_BUNDLE_ID}")
set(MACOSX_BUNDLE_EXECUTABLE_NAME      "${CINEIRIS_BUNDLE_NAME}")
set(MACOSX_BUNDLE_DISPLAY_NAME         "${CINEIRIS_DISPLAY_NAME}")
set(MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
set(MACOSX_BUNDLE_BUNDLE_VERSION       "${PROJECT_VERSION}")
set(MACOSX_BUNDLE_INFO_STRING          "${CINEIRIS_DISPLAY_NAME} ${PROJECT_VERSION}")
set(MACOSX_BUNDLE_COPYRIGHT            "CineIris Optical Lens Depth of Field for After Effects.")

# ============================================================================
# AE plugin build mode: -DCINEIRIS_BUILD_AE_PLUGIN=ON | OFF | AUTO (default)
#   AUTO : build CineIris.plugin when the After Effects SDK is detected;
#          otherwise skip it with a STATUS message so CI (e.g. GitHub Actions
#          macos-14) still builds cineiris_core, cineiris_cli_render, and all
#          CTest suites.
#   ON   : require the After Effects SDK; fail configuration if it is missing.
#   OFF  : never configure the AE plugin target (core + CLI + tests only).
# Legacy -DALIRIS_BUILD_PLUGIN=OFF is still honored when this option is AUTO.
# ============================================================================
set(CINEIRIS_BUILD_AE_PLUGIN "AUTO" CACHE STRING
    "Build the native After Effects CineIris.plugin bundle (ON, OFF, or AUTO)")
set_property(CACHE CINEIRIS_BUILD_AE_PLUGIN PROPERTY STRINGS "AUTO" "ON" "OFF")

string(TOUPPER "${CINEIRIS_BUILD_AE_PLUGIN}" _cineiris_ae_mode)
if(NOT _cineiris_ae_mode MATCHES "^(AUTO|ON|OFF)$")
    message(FATAL_ERROR
        "Invalid CINEIRIS_BUILD_AE_PLUGIN='${CINEIRIS_BUILD_AE_PLUGIN}' (expected ON, OFF, or AUTO)")
endif()
if(_cineiris_ae_mode STREQUAL "AUTO" AND DEFINED ALIRIS_BUILD_PLUGIN AND NOT ALIRIS_BUILD_PLUGIN)
    message(STATUS "Legacy -DALIRIS_BUILD_PLUGIN=OFF detected; treating as CINEIRIS_BUILD_AE_PLUGIN=OFF")
    set(_cineiris_ae_mode "OFF")
endif()

# ============================================================================
# After Effects SDK auto-detection
# Precedence: -DAE_SDK_ROOT=<path> > $ENV{AE_SDK_ROOT} > common local paths.
# AE_SDK_ROOT may point at the SDK root (Headers/AE_Effect.h), the Examples
# directory (Examples/Headers/AE_Effect.h), or the Headers directory itself.
# A valid SDK must provide both AE_Effect.h and AE_EffectVers.h (PiPL eSVR).
# ============================================================================
function(_cineiris_probe_ae_sdk candidate out_headers)
    set(_headers "")
    if(candidate)
        foreach(_sub "Headers" "Examples/Headers" ".")
            if(EXISTS "${candidate}/${_sub}/AE_Effect.h" AND EXISTS "${candidate}/${_sub}/AE_EffectVers.h")
                get_filename_component(_headers "${candidate}/${_sub}" ABSOLUTE)
                break()
            endif()
        endforeach()
    endif()
    set(${out_headers} "${_headers}" PARENT_SCOPE)
endfunction()

set(_cineiris_explicit_sdk_root "")
if(DEFINED CACHE{AE_SDK_ROOT} AND NOT "$CACHE{AE_SDK_ROOT}" STREQUAL "")
    set(_cineiris_explicit_sdk_root "$CACHE{AE_SDK_ROOT}")
endif()

set(AE_SDK_HEADERS "")
set(_cineiris_sdk_source "")

# 1. Explicit -DAE_SDK_ROOT=... (cache / command line)
if(_cineiris_explicit_sdk_root)
    _cineiris_probe_ae_sdk("${_cineiris_explicit_sdk_root}" AE_SDK_HEADERS)
    if(AE_SDK_HEADERS)
        set(AE_SDK_ROOT "${_cineiris_explicit_sdk_root}")
        set(_cineiris_sdk_source "-DAE_SDK_ROOT")
    elseif(_cineiris_ae_mode STREQUAL "ON")
        message(FATAL_ERROR
            "AE_SDK_ROOT='${_cineiris_explicit_sdk_root}' does not contain "
            "Headers/AE_Effect.h and Headers/AE_EffectVers.h")
    else()
        message(WARNING
            "AE_SDK_ROOT='${_cineiris_explicit_sdk_root}' does not contain "
            "Headers/AE_Effect.h and Headers/AE_EffectVers.h; trying $ENV{AE_SDK_ROOT} "
            "and common local SDK paths instead.")
    endif()
endif()

# 2. $ENV{AE_SDK_ROOT}
if(NOT AE_SDK_HEADERS AND DEFINED ENV{AE_SDK_ROOT} AND NOT "$ENV{AE_SDK_ROOT}" STREQUAL "")
    _cineiris_probe_ae_sdk("$ENV{AE_SDK_ROOT}" AE_SDK_HEADERS)
    if(AE_SDK_HEADERS)
        set(AE_SDK_ROOT "$ENV{AE_SDK_ROOT}" CACHE PATH
            "After Effects SDK root directory (containing Headers/AE_Effect.h)" FORCE)
        set(_cineiris_sdk_source "$ENV{AE_SDK_ROOT}")
    else()
        message(WARNING
            "Environment AE_SDK_ROOT='$ENV{AE_SDK_ROOT}' does not contain "
            "Headers/AE_Effect.h and Headers/AE_EffectVers.h; trying common local SDK paths.")
    endif()
endif()

# 3. Common local paths (dev workstation, user Adobe folders, vendored/sibling
#    checkouts for CI, and common Windows SDK locations).
if(NOT AE_SDK_HEADERS AND NOT _cineiris_ae_mode STREQUAL "OFF")
    set(_cineiris_sdk_candidates
        # Gitignored local SDK drop-in inside the repo (work/ is ignored)
        "${CMAKE_CURRENT_SOURCE_DIR}/work/ae_sdk_local"
        # Common per-user Adobe / SDK locations
        "$ENV{HOME}/Documents/Adobe/After Effects SDK"
        "$ENV{HOME}/Documents/Adobe/AfterEffectsSDK"
        "$ENV{HOME}/Documents/Adobe/AE_SDK"
        "$ENV{HOME}/Documents/AfterEffectsSDK"
        "$ENV{HOME}/Documents/AE_SDK"
        "$ENV{HOME}/Developer/AfterEffectsSDK"
        "$ENV{HOME}/Developer/AE_SDK"
        "$ENV{HOME}/SDKs/AfterEffectsSDK"
        "$ENV{HOME}/SDKs/AE_SDK"
        # System-wide macOS / Unix locations
        "/Applications/Adobe After Effects SDK"
        "/Applications/Adobe/After Effects SDK"
        "/Library/Application Support/Adobe/After Effects SDK"
        "/Library/Application Support/Adobe/AfterEffectsSDK"
        "/opt/adobe/AfterEffectsSDK"
        "/opt/ae_sdk"
        "/usr/local/ae_sdk"
        # In-repo, vendored, or sibling checkouts (convenient for CI)
        "${CMAKE_CURRENT_SOURCE_DIR}/SDK"
        "${CMAKE_CURRENT_SOURCE_DIR}/ae_sdk"
        "${CMAKE_CURRENT_SOURCE_DIR}/AfterEffectsSDK"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/AE_SDK"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/AfterEffectsSDK"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/AE_SDK"
        "${CMAKE_CURRENT_SOURCE_DIR}/../AfterEffectsSDK"
        "${CMAKE_CURRENT_SOURCE_DIR}/../AE_SDK"
        "${CMAKE_CURRENT_SOURCE_DIR}/../SDK"
        "${CMAKE_CURRENT_SOURCE_DIR}/../ae_sdk"
        # Common Windows SDK locations
        "C:/Program Files/Adobe/After Effects SDK"
        "C:/SDKs/AfterEffectsSDK"
        "C:/AE_SDK"
    )
    foreach(_cand IN LISTS _cineiris_sdk_candidates)
        _cineiris_probe_ae_sdk("${_cand}" _cand_headers)
        if(_cand_headers)
            get_filename_component(_cand_abs "${_cand}" ABSOLUTE)
            set(AE_SDK_ROOT "${_cand_abs}" CACHE PATH
                "After Effects SDK root directory (containing Headers/AE_Effect.h)" FORCE)
            set(AE_SDK_HEADERS "${_cand_headers}")
            set(_cineiris_sdk_source "auto-detected local path")
            break()
        endif()
    endforeach()
endif()

set(AE_SDK_ROOT "${AE_SDK_ROOT}" CACHE PATH
    "After Effects SDK root directory (containing Headers/AE_Effect.h)")

# Decide whether to configure the native AE plugin target.
set(_cineiris_build_ae FALSE)
if(_cineiris_ae_mode STREQUAL "OFF")
    message(STATUS
        "CineIris AE plugin target disabled (CINEIRIS_BUILD_AE_PLUGIN=OFF); "
        "building cineiris_core, cineiris_cli_render, and CTest suites only.")
elseif(NOT APPLE AND NOT WIN32)
    if(_cineiris_ae_mode STREQUAL "ON")
        message(FATAL_ERROR "CineIris native plugin target supports macOS and Windows only")
    endif()
    message(STATUS
        "CineIris native plugin target supports macOS and Windows only; "
        "skipping CineIris.plugin on this platform.")
elseif(AE_SDK_HEADERS)
    set(_cineiris_build_ae TRUE)
    message(STATUS "After Effects SDK found (${_cineiris_sdk_source}): ${AE_SDK_HEADERS}")
elseif(_cineiris_ae_mode STREQUAL "ON")
    message(FATAL_ERROR
        "CINEIRIS_BUILD_AE_PLUGIN=ON, but the After Effects SDK was not found. "
        "Pass -DAE_SDK_ROOT=<path> or export AE_SDK_ROOT (expected Headers/AE_Effect.h "
        "and Headers/AE_EffectVers.h), or use -DCINEIRIS_BUILD_AE_PLUGIN=AUTO / OFF.")
else()
    message(STATUS
        "After Effects SDK not found; skipping the CineIris.plugin AE target "
        "(CINEIRIS_BUILD_AE_PLUGIN=AUTO). cineiris_core, cineiris_cli_render, and "
        "CTest suites will still be built. Pass -DAE_SDK_ROOT=<path> or export "
        "AE_SDK_ROOT to enable the After Effects plug-in.")
endif()

# ============================================================================
# Source path resolution
# Prefer CineIris-branded filenames if the AE-bridge / test squads rename them;
# otherwise fall back to the existing filenames.
# ============================================================================
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ae/cineiris_identity.h")
    set(CINEIRIS_IDENTITY_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/src/ae/cineiris_identity.h")
else()
    set(CINEIRIS_IDENTITY_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/src/ae/ali_iris_identity.h")
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ae/cineiris.r")
    set(CINEIRIS_REZ_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/ae/cineiris.r")
else()
    set(CINEIRIS_REZ_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/ae/ali_iris.r")
endif()

set(CINEIRIS_PLIST_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/src/ae/Info.plist.in")

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/cineiris_cli_render.cpp")
    set(CINEIRIS_CLI_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/tests/cineiris_cli_render.cpp")
else()
    set(CINEIRIS_CLI_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/tests/iris_cli_render.cpp")
endif()

# ============================================================================
# Shared per-target warnings + optimization flags
# Release keeps -O3 / /O2 (matching CMake's Release defaults even if a toolchain
# overrides CMAKE_CXX_FLAGS_RELEASE); Debug/sanitizer builds are untouched.
# ============================================================================
function(cineiris_target_defaults target)
    if(MSVC)
        target_compile_options(${target} PRIVATE
            /W4
            $<$<CONFIG:Release>:/O2>
            $<$<CONFIG:RelWithDebInfo>:/O2>
        )
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra
            $<$<CONFIG:Release>:-O3>
            $<$<CONFIG:RelWithDebInfo>:-O2>
        )
    endif()
endfunction()

# ============================================================================
# Pure C++17 optical core (zero AE SDK dependency; bilingual_ui.cpp is compiled
# WITHOUT ALIRIS_WITH_AE_SDK so offline tests exercise pure string/format logic)
# ============================================================================
add_library(cineiris_core STATIC
    src/core/depth_focus.cpp
    src/core/aperture_iris.cpp
    src/core/aberrations.cpp
    src/core/breathing.cpp
    src/core/bokeh_finish.cpp
    src/core/render_pipeline.cpp
    src/ae/bilingual_ui.cpp
)
target_include_directories(cineiris_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_features(cineiris_core PUBLIC cxx_std_17)
target_link_libraries(cineiris_core PUBLIC Threads::Threads)
cineiris_target_defaults(cineiris_core)

# ============================================================================
# Offline visual render CLI (binary: build/cineiris_cli_render)
# ============================================================================
add_executable(cineiris_cli_render "${CINEIRIS_CLI_SOURCE}")
target_link_libraries(cineiris_cli_render PRIVATE cineiris_core Threads::Threads)
target_compile_features(cineiris_cli_render PRIVATE cxx_std_17)
cineiris_target_defaults(cineiris_cli_render)

# ============================================================================
# CTest unit test suites (all linked against pure cineiris_core)
# ============================================================================
if(BUILD_TESTING)
    set(CINEIRIS_TEST_SUITES
        test_depth_focus
        test_aperture_iris
        test_aberrations
        test_breathing
        test_bokeh_finish
        test_render_pipeline
        test_bilingual_ui
        test_pixel_convert
    )

    # ------------------------------------------------------------------------
    # [MASTER / SQUAD 5] Stress & edge-case suite hook
    # tests/test_stress_edge.cpp is owned by Squad 5. It is auto-registered as
    # soon as the file exists (guarded by EXISTS so configure succeeds both
    # before and after it lands). Master may append further suites to
    # CINEIRIS_TEST_SUITES in this block.
    # ------------------------------------------------------------------------
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stress_edge.cpp")
        list(APPEND CINEIRIS_TEST_SUITES test_stress_edge)
    endif()

    foreach(suite IN LISTS CINEIRIS_TEST_SUITES)
        add_executable(${suite} "tests/${suite}.cpp")
        target_link_libraries(${suite} PRIVATE cineiris_core Threads::Threads)
        target_compile_features(${suite} PRIVATE cxx_std_17)
        cineiris_target_defaults(${suite})
        add_test(NAME ${suite} COMMAND ${suite})
        if(suite STREQUAL "test_stress_edge")
            # Sanitizer / stress runs need more headroom than pure unit suites.
            set_tests_properties(${suite} PROPERTIES TIMEOUT 300)
        else()
            set_tests_properties(${suite} PROPERTIES TIMEOUT 120)
        endif()
    endforeach()
endif()

# ============================================================================
# Native After Effects plugin MODULE -> CineIris.plugin
# Compiled WITH ALIRIS_WITH_AE_SDK=1 (and CINEIRIS_WITH_AE_SDK=1).
# ============================================================================
if(_cineiris_build_ae)
    set(CINEIRIS_PIPL_FILE "${CMAKE_BINARY_DIR}/cineiris.pipl")

    add_custom_command(
        OUTPUT "${CINEIRIS_PIPL_FILE}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/make_pipl.py"
                --identity "${CINEIRIS_IDENTITY_HEADER}"
                --sdk-headers "${AE_SDK_HEADERS}"
                --out "${CINEIRIS_PIPL_FILE}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/make_pipl.py"
                "${CINEIRIS_IDENTITY_HEADER}"
                "${AE_SDK_HEADERS}/AE_EffectVers.h"
        COMMENT "Generating CineIris PiPL binary"
        VERBATIM
    )
    add_custom_target(cineiris_pipl DEPENDS "${CINEIRIS_PIPL_FILE}")

    set_source_files_properties(
        "${CINEIRIS_REZ_SOURCE}"
        "${CINEIRIS_PLIST_TEMPLATE}"
        PROPERTIES HEADER_FILE_ONLY TRUE
    )

    add_library(CineIris MODULE
        src/ae/ae_effect.cpp
        src/ae/bilingual_ui.cpp
        "${CINEIRIS_REZ_SOURCE}"
        "${CINEIRIS_PLIST_TEMPLATE}"
    )
    add_dependencies(CineIris cineiris_pipl)

    # ALIRIS_WITH_AE_SDK is intentionally retained: `grep -rn ALIRIS_WITH_AE_SDK
    # src tests` shows ae_effect.cpp, ae_params.h, ae_pixel_convert.h,
    # bilingual_ui.h/.cpp, and tests/test_bilingual_ui.cpp still guard on it
    # (owned by the AE-bridge squads). CINEIRIS_WITH_AE_SDK is defined alongside
    # it as a forward-compatible alias for any future source migration.
    target_compile_definitions(CineIris PRIVATE
        ALIRIS_WITH_AE_SDK=1
        CINEIRIS_WITH_AE_SDK=1
    )
    target_include_directories(CineIris PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_BINARY_DIR}"
    )
    target_include_directories(CineIris SYSTEM PRIVATE
        "${AE_SDK_HEADERS}"
        "${AE_SDK_HEADERS}/SP"
        "${AE_SDK_ROOT}"
        "${AE_SDK_ROOT}/Headers"
        "${AE_SDK_ROOT}/Headers/SP"
    )
    target_compile_features(CineIris PRIVATE cxx_std_17)
    target_link_libraries(CineIris PRIVATE cineiris_core Threads::Threads)
    cineiris_target_defaults(CineIris)

    set_target_properties(CineIris PROPERTIES
        PREFIX ""
        SUFFIX ""
        OUTPUT_NAME "CineIris"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/module"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/module"
        MACOSX_BUNDLE_BUNDLE_NAME "${CINEIRIS_BUNDLE_NAME}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${CINEIRIS_BUNDLE_ID}"
    )

    if(APPLE)
        find_program(XCRUN xcrun REQUIRED)
        find_program(CODESIGN codesign REQUIRED)
        find_program(PLUTIL plutil REQUIRED)

        target_compile_options(CineIris PRIVATE -fvisibility=hidden -Wno-pragma-pack)
        target_link_options(CineIris PRIVATE "-Wl,-exported_symbol,_EffectMain")
        target_link_libraries(CineIris PRIVATE "-framework CoreGraphics" "-framework CoreFoundation")

        set(CINEIRIS_BUNDLE "${CMAKE_BINARY_DIR}/CineIris.plugin")
        set(CINEIRIS_RSRC "${CMAKE_BINARY_DIR}/CineIris.rsrc")
        set(CINEIRIS_PIPL_R "${CMAKE_BINARY_DIR}/CineIrisPiPL.r")

        configure_file("${CINEIRIS_PLIST_TEMPLATE}" "${CMAKE_BINARY_DIR}/Info.plist" @ONLY)
        file(WRITE "${CMAKE_BINARY_DIR}/PkgInfo" "eFKTFXTC")

        add_custom_command(TARGET CineIris POST_BUILD
            COMMAND "${XCRUN}" clang -E -P -x c
                    -I "${CMAKE_CURRENT_SOURCE_DIR}/src/ae"
                    -I "${AE_SDK_HEADERS}"
                    "${CINEIRIS_REZ_SOURCE}"
                    -o "${CINEIRIS_PIPL_R}"
            COMMAND "${XCRUN}" Rez -useDF "${CINEIRIS_PIPL_R}" -o "${CINEIRIS_RSRC}"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/make_pipl.py"
                    --identity "${CINEIRIS_IDENTITY_HEADER}"
                    --sdk-headers "${AE_SDK_HEADERS}"
                    --out "${CINEIRIS_PIPL_FILE}"
                    --verify-rsrc "${CINEIRIS_RSRC}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory
                    "${CINEIRIS_BUNDLE}/Contents/MacOS"
                    "${CINEIRIS_BUNDLE}/Contents/Resources"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "$<TARGET_FILE:CineIris>"
                    "${CINEIRIS_BUNDLE}/Contents/MacOS/CineIris"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${CINEIRIS_RSRC}"
                    "${CINEIRIS_BUNDLE}/Contents/Resources/CineIris.rsrc"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${CMAKE_BINARY_DIR}/Info.plist"
                    "${CINEIRIS_BUNDLE}/Contents/Info.plist"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${CMAKE_BINARY_DIR}/PkgInfo"
                    "${CINEIRIS_BUNDLE}/Contents/PkgInfo"
            COMMAND "${PLUTIL}" -lint "${CINEIRIS_BUNDLE}/Contents/Info.plist"
            COMMAND "${CODESIGN}" --force --sign - "${CINEIRIS_BUNDLE}"
            COMMAND "${CODESIGN}" --verify --strict "${CINEIRIS_BUNDLE}"
            COMMENT "Assembling and signing universal CineIris.plugin"
            VERBATIM
        )
    elseif(WIN32)
        target_compile_definitions(CineIris PRIVATE
            _WINDOWS=1 AE_OS_WIN=1 WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS
        )
        set_target_properties(CineIris PROPERTIES SUFFIX ".aex")
    endif()
endif()
