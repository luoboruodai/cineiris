cmake_minimum_required(VERSION 3.21)

if(CMAKE_HOST_APPLE)
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal macOS plugin architectures" FORCE)
    endif()
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS deployment target" FORCE)
    endif()
endif()

project(KinoLens VERSION 2.0.1 LANGUAGES CXX)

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
# KinoLens (电影光学镜头) bundle identity
# Repository and namespace stay luoboruodai/cineiris and aliris by contract.
# ============================================================================
set(KINOLENS_BUNDLE_NAME  "KinoLens")
set(KINOLENS_BUNDLE_ID    "com.luoboruodai.kinolens")
set(KINOLENS_DISPLAY_NAME "KinoLens 电影光学镜头")

set(MACOSX_BUNDLE_BUNDLE_NAME          "${KINOLENS_BUNDLE_NAME}")
set(MACOSX_BUNDLE_GUI_IDENTIFIER       "${KINOLENS_BUNDLE_ID}")
set(MACOSX_BUNDLE_EXECUTABLE_NAME      "${KINOLENS_BUNDLE_NAME}")
set(MACOSX_BUNDLE_DISPLAY_NAME         "${KINOLENS_DISPLAY_NAME}")
set(MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
set(MACOSX_BUNDLE_BUNDLE_VERSION       "${PROJECT_VERSION}")
set(MACOSX_BUNDLE_INFO_STRING          "${KINOLENS_DISPLAY_NAME} ${PROJECT_VERSION}")
set(MACOSX_BUNDLE_COPYRIGHT            "KinoLens Optical Lens Depth of Field for After Effects.")

# ============================================================================
# AE plugin build mode: -DKINOLENS_BUILD_AE_PLUGIN=ON | OFF | AUTO (default)
#   CINEIRIS_BUILD_AE_PLUGIN is retained as a compatible alias. Explicit -D of
#   either variable is honored; the legacy variable is mirrored to the result.
#   Legacy -DALIRIS_BUILD_PLUGIN=OFF is still honored when mode resolves to AUTO.
# ============================================================================
set(_kinolens_initial_ae_mode "AUTO")
if(DEFINED KINOLENS_BUILD_AE_PLUGIN)
    set(_kinolens_initial_ae_mode "${KINOLENS_BUILD_AE_PLUGIN}")
elseif(DEFINED CINEIRIS_BUILD_AE_PLUGIN)
    set(_kinolens_initial_ae_mode "${CINEIRIS_BUILD_AE_PLUGIN}")
endif()

set(KINOLENS_BUILD_AE_PLUGIN "${_kinolens_initial_ae_mode}" CACHE STRING
    "Build the native After Effects KinoLens.plugin bundle (ON, OFF, or AUTO)")
set_property(CACHE KINOLENS_BUILD_AE_PLUGIN PROPERTY STRINGS "AUTO" "ON" "OFF")
set(CINEIRIS_BUILD_AE_PLUGIN "${_kinolens_initial_ae_mode}" CACHE STRING
    "Alias for KINOLENS_BUILD_AE_PLUGIN (ON, OFF, or AUTO)" FORCE)
set_property(CACHE CINEIRIS_BUILD_AE_PLUGIN PROPERTY STRINGS "AUTO" "ON" "OFF")

string(TOUPPER "${KINOLENS_BUILD_AE_PLUGIN}" _kinolens_ae_mode)
if(NOT _kinolens_ae_mode MATCHES "^(AUTO|ON|OFF)$")
    message(FATAL_ERROR
        "Invalid KINOLENS_BUILD_AE_PLUGIN='${KINOLENS_BUILD_AE_PLUGIN}' (expected ON, OFF, or AUTO)")
endif()
set(KINOLENS_BUILD_AE_PLUGIN "${_kinolens_ae_mode}" CACHE STRING
    "Build the native After Effects KinoLens.plugin bundle (ON, OFF, or AUTO)" FORCE)
set(CINEIRIS_BUILD_AE_PLUGIN "${_kinolens_ae_mode}" CACHE STRING
    "Alias for KINOLENS_BUILD_AE_PLUGIN (ON, OFF, or AUTO)" FORCE)

if(_kinolens_ae_mode STREQUAL "AUTO" AND DEFINED ALIRIS_BUILD_PLUGIN AND NOT ALIRIS_BUILD_PLUGIN)
    message(STATUS "Legacy -DALIRIS_BUILD_PLUGIN=OFF detected; treating as KINOLENS_BUILD_AE_PLUGIN=OFF")
    set(_kinolens_ae_mode "OFF")
    set(KINOLENS_BUILD_AE_PLUGIN "OFF" CACHE STRING
        "Build the native After Effects KinoLens.plugin bundle (ON, OFF, or AUTO)" FORCE)
    set(CINEIRIS_BUILD_AE_PLUGIN "OFF" CACHE STRING
        "Alias for KINOLENS_BUILD_AE_PLUGIN (ON, OFF, or AUTO)" FORCE)
endif()

# ============================================================================
# After Effects SDK auto-detection
# Precedence: -DAE_SDK_ROOT=<path> > $ENV{AE_SDK_ROOT} > common local paths.
# A valid SDK must provide both AE_Effect.h and AE_EffectVers.h (PiPL eSVR).
# ============================================================================
function(_kinolens_probe_ae_sdk candidate out_headers)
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

set(_kinolens_explicit_sdk_root "")
if(DEFINED CACHE{AE_SDK_ROOT} AND NOT "$CACHE{AE_SDK_ROOT}" STREQUAL "")
    set(_kinolens_explicit_sdk_root "$CACHE{AE_SDK_ROOT}")
endif()

set(AE_SDK_HEADERS "")
set(_kinolens_sdk_source "")

if(_kinolens_explicit_sdk_root)
    _kinolens_probe_ae_sdk("${_kinolens_explicit_sdk_root}" AE_SDK_HEADERS)
    if(AE_SDK_HEADERS)
        set(AE_SDK_ROOT "${_kinolens_explicit_sdk_root}")
        set(_kinolens_sdk_source "-DAE_SDK_ROOT")
    elseif(_kinolens_ae_mode STREQUAL "ON")
        message(FATAL_ERROR
            "AE_SDK_ROOT='${_kinolens_explicit_sdk_root}' does not contain "
            "Headers/AE_Effect.h and Headers/AE_EffectVers.h")
    else()
        message(WARNING
            "AE_SDK_ROOT='${_kinolens_explicit_sdk_root}' does not contain "
            "Headers/AE_Effect.h and Headers/AE_EffectVers.h; trying environment AE_SDK_ROOT "
            "and common local SDK paths instead.")
    endif()
endif()

if(NOT AE_SDK_HEADERS AND DEFINED ENV{AE_SDK_ROOT} AND NOT "$ENV{AE_SDK_ROOT}" STREQUAL "")
    _kinolens_probe_ae_sdk("$ENV{AE_SDK_ROOT}" AE_SDK_HEADERS)
    if(AE_SDK_HEADERS)
        set(AE_SDK_ROOT "$ENV{AE_SDK_ROOT}" CACHE PATH
            "After Effects SDK root directory (containing Headers/AE_Effect.h)" FORCE)
        set(_kinolens_sdk_source "$ENV{AE_SDK_ROOT}")
    else()
        message(WARNING
            "Environment AE_SDK_ROOT='$ENV{AE_SDK_ROOT}' does not contain "
            "Headers/AE_Effect.h and Headers/AE_EffectVers.h; trying common local SDK paths.")
    endif()
endif()

if(NOT AE_SDK_HEADERS AND NOT _kinolens_ae_mode STREQUAL "OFF")
    set(_kinolens_sdk_candidates
        "${CMAKE_CURRENT_SOURCE_DIR}/work/ae_sdk_local"
        "$ENV{HOME}/Documents/Adobe/After Effects SDK"
        "$ENV{HOME}/Documents/Adobe/AfterEffectsSDK"
        "$ENV{HOME}/Documents/Adobe/AE_SDK"
        "$ENV{HOME}/Documents/AfterEffectsSDK"
        "$ENV{HOME}/Documents/AE_SDK"
        "$ENV{HOME}/Developer/AfterEffectsSDK"
        "$ENV{HOME}/Developer/AE_SDK"
        "$ENV{HOME}/SDKs/AfterEffectsSDK"
        "$ENV{HOME}/SDKs/AE_SDK"
        "/Applications/Adobe After Effects SDK"
        "/Applications/Adobe/After Effects SDK"
        "/Library/Application Support/Adobe/After Effects SDK"
        "/Library/Application Support/Adobe/AfterEffectsSDK"
        "/opt/adobe/AfterEffectsSDK"
        "/opt/ae_sdk"
        "/usr/local/ae_sdk"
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
        "C:/Program Files/Adobe/After Effects SDK"
        "C:/SDKs/AfterEffectsSDK"
        "C:/AE_SDK"
    )
    foreach(_cand IN LISTS _kinolens_sdk_candidates)
        _kinolens_probe_ae_sdk("${_cand}" _cand_headers)
        if(_cand_headers)
            get_filename_component(_cand_abs "${_cand}" ABSOLUTE)
            set(AE_SDK_ROOT "${_cand_abs}" CACHE PATH
                "After Effects SDK root directory (containing Headers/AE_Effect.h)" FORCE)
            set(AE_SDK_HEADERS "${_cand_headers}")
            set(_kinolens_sdk_source "auto-detected local path")
            break()
        endif()
    endforeach()
endif()

set(AE_SDK_ROOT "${AE_SDK_ROOT}" CACHE PATH
    "After Effects SDK root directory (containing Headers/AE_Effect.h)")

set(_kinolens_build_ae FALSE)
if(_kinolens_ae_mode STREQUAL "OFF")
    message(STATUS
        "KinoLens AE plugin target disabled (KINOLENS_BUILD_AE_PLUGIN=OFF); "
        "building kinolens_core, kinolens_cli_render, and CTest suites only.")
elseif(NOT APPLE AND NOT WIN32)
    if(_kinolens_ae_mode STREQUAL "ON")
        message(FATAL_ERROR "KinoLens native plugin target supports macOS and Windows only")
    endif()
    message(STATUS
        "KinoLens native plugin target supports macOS and Windows only; "
        "skipping KinoLens.plugin on this platform.")
elseif(AE_SDK_HEADERS)
    set(_kinolens_build_ae TRUE)
    message(STATUS "After Effects SDK found (${_kinolens_sdk_source}): ${AE_SDK_HEADERS}")
elseif(_kinolens_ae_mode STREQUAL "ON")
    message(FATAL_ERROR
        "KINOLENS_BUILD_AE_PLUGIN=ON, but the After Effects SDK was not found. "
        "Pass -DAE_SDK_ROOT=<path> or export AE_SDK_ROOT (expected Headers/AE_Effect.h "
        "and Headers/AE_EffectVers.h), or use -DKINOLENS_BUILD_AE_PLUGIN=AUTO / OFF.")
else()
    message(STATUS
        "After Effects SDK not found; skipping the KinoLens.plugin AE target "
        "(KINOLENS_BUILD_AE_PLUGIN=AUTO). kinolens_core, kinolens_cli_render, and "
        "CTest suites will still be built. Pass -DAE_SDK_ROOT=<path> or export "
        "AE_SDK_ROOT to enable the After Effects plug-in.")
endif()

set(KINOLENS_IDENTITY_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/src/ae/ali_iris_identity.h")
set(KINOLENS_REZ_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/ae/ali_iris.r")
set(KINOLENS_PLIST_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/src/ae/Info.plist.in")
set(KINOLENS_RC_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/ae/ali_iris.rc")
set(KINOLENS_CLI_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/tests/iris_cli_render.cpp")

# ============================================================================
# Shared per-target warnings + optimization flags.
# Never enable global -mavx2 or -ffast-math. x86_64 AVX2 kernels must live in an
# isolated translation unit or use per-function target attributes (e.g.
# __attribute__((target("avx2,fma")))) behind CPU + OS XGETBV dispatch so the
# baseline x86_64 slice and universal build remain safe on non-AVX2 CPUs.
# ============================================================================
function(kinolens_target_defaults target)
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
    if(WIN32 AND MINGW)
        get_target_property(_kinolens_target_type ${target} TYPE)
        if(NOT _kinolens_target_type STREQUAL "STATIC_LIBRARY")
            # Fully static MinGW runtime: avoid non-system libgcc/libstdc++/winpthread DLLs.
            # --strip-debug drops DWARF from prebuilt MinGW archives (and embedded toolchain paths).
            target_link_options(${target} PRIVATE
                -static -static-libgcc -static-libstdc++ -Wl,--strip-debug
            )
        endif()
    endif()
endfunction()

# ============================================================================
# Pure C++17 optical core (zero AE SDK dependency)
# New v2 module files are picked up as soon as their owning squads create them;
# once all three land they are unconditionally part of kinolens_core.
# ============================================================================
set(KINOLENS_CORE_SOURCES
    src/core/depth_focus.cpp
    src/core/aperture_iris.cpp
    src/core/aberrations.cpp
    src/core/breathing.cpp
    src/core/bokeh_finish.cpp
    src/core/render_pipeline.cpp
    src/ae/bilingual_ui.cpp
)
foreach(new_core_source
        src/core/gather_uniform.cpp
        src/core/lens_optics.cpp
        src/core/film_finish.cpp)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${new_core_source}")
        list(APPEND KINOLENS_CORE_SOURCES "${new_core_source}")
    else()
        message(STATUS "Core module not present yet (parallel wave): ${new_core_source}")
    endif()
endforeach()

add_library(kinolens_core STATIC ${KINOLENS_CORE_SOURCES})
target_include_directories(kinolens_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_features(kinolens_core PUBLIC cxx_std_17)
target_link_libraries(kinolens_core PUBLIC Threads::Threads)
kinolens_target_defaults(kinolens_core)

# ============================================================================
# Offline visual render CLI and paired benchmark runner (not CTest tests)
# ============================================================================
add_executable(kinolens_cli_render "${KINOLENS_CLI_SOURCE}")
target_compile_definitions(kinolens_cli_render PRIVATE KINOLENS_V2=1)
target_link_libraries(kinolens_cli_render PRIVATE kinolens_core Threads::Threads)
target_compile_features(kinolens_cli_render PRIVATE cxx_std_17)
kinolens_target_defaults(kinolens_cli_render)

add_executable(bench_render tests/bench_render.cpp)
target_link_libraries(bench_render PRIVATE kinolens_core Threads::Threads)
target_compile_features(bench_render PRIVATE cxx_std_17)
kinolens_target_defaults(bench_render)

# ============================================================================
# Unit & stress CTest suites
# ============================================================================
if(BUILD_TESTING)
    set(KINOLENS_TEST_SUITES
        test_depth_focus
        test_aperture_iris
        test_aberrations
        test_breathing
        test_bokeh_finish
        test_render_pipeline
        test_bilingual_ui
        test_pixel_convert
        test_stress_edge
    )
    foreach(new_suite
            test_gather_uniform
            test_lens_optics
            test_film_finish
            test_v2_parity)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/${new_suite}.cpp")
            list(APPEND KINOLENS_TEST_SUITES ${new_suite})
        else()
            message(STATUS "Test suite not present yet (parallel wave): ${new_suite}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES KINOLENS_TEST_SUITES)

    foreach(suite IN LISTS KINOLENS_TEST_SUITES)
        add_executable(${suite} "tests/${suite}.cpp")
        if(suite STREQUAL "test_v2_parity" OR suite STREQUAL "test_stress_edge")
            target_compile_definitions(${suite} PRIVATE KINOLENS_V2=1)
        endif()
        target_link_libraries(${suite} PRIVATE kinolens_core Threads::Threads)
        target_compile_features(${suite} PRIVATE cxx_std_17)
        kinolens_target_defaults(${suite})
        # test_v2_parity requires external v1 golden raw dumps; register it with
        # CTest only when the caller supplies KINOLENS_V1_GOLDEN_DIR.
        if(suite STREQUAL "test_v2_parity")
            if(KINOLENS_V1_GOLDEN_DIR)
                add_test(NAME ${suite}
                         COMMAND ${suite} --ref "${KINOLENS_V1_GOLDEN_DIR}")
                set_tests_properties(${suite} PROPERTIES TIMEOUT 600 LABELS "parity")
            else()
                message(STATUS
                    "test_v2_parity built but not added to default CTest; run it with "
                    "--ref <v1_raw_dir> or pass -DKINOLENS_V1_GOLDEN_DIR=<v1_raw_dir>.")
            endif()
        else()
            add_test(NAME ${suite} COMMAND ${suite})
        endif()
        if(suite STREQUAL "test_stress_edge")
            set_tests_properties(${suite} PROPERTIES TIMEOUT 300)
        elseif(NOT suite STREQUAL "test_v2_parity")
            set_tests_properties(${suite} PROPERTIES TIMEOUT 120)
        endif()
    endforeach()
endif()

# ============================================================================
# Native After Effects plugin MODULE -> KinoLens.plugin (macOS) / .aex (Windows)
# ============================================================================
if(_kinolens_build_ae)
    set(KINOLENS_PIPL_FILE "${CMAKE_BINARY_DIR}/kinolens.pipl")

    add_custom_command(
        OUTPUT "${KINOLENS_PIPL_FILE}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/make_pipl.py"
                --identity "${KINOLENS_IDENTITY_HEADER}"
                --sdk-headers "${AE_SDK_HEADERS}"
                --out "${KINOLENS_PIPL_FILE}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/make_pipl.py"
                "${KINOLENS_IDENTITY_HEADER}"
                "${AE_SDK_HEADERS}/AE_EffectVers.h"
        COMMENT "Generating KinoLens PiPL binary (kinolens.pipl)"
        VERBATIM
    )
    add_custom_target(kinolens_pipl DEPENDS "${KINOLENS_PIPL_FILE}")

    set_source_files_properties(
        "${KINOLENS_REZ_SOURCE}"
        "${KINOLENS_PLIST_TEMPLATE}"
        PROPERTIES HEADER_FILE_ONLY TRUE
    )

    set(KINOLENS_MODULE_SOURCES
        src/ae/ae_effect.cpp
        src/ae/bilingual_ui.cpp
        "${KINOLENS_REZ_SOURCE}"
        "${KINOLENS_PLIST_TEMPLATE}"
    )
    if(WIN32)
        list(APPEND KINOLENS_MODULE_SOURCES "${KINOLENS_RC_SOURCE}")
    endif()

    add_library(KinoLens MODULE ${KINOLENS_MODULE_SOURCES})
    add_dependencies(KinoLens kinolens_pipl)

    target_compile_definitions(KinoLens PRIVATE
        ALIRIS_WITH_AE_SDK=1
        KINOLENS_WITH_AE_SDK=1
    )
    target_include_directories(KinoLens PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_BINARY_DIR}"
    )
    target_include_directories(KinoLens SYSTEM PRIVATE
        "${AE_SDK_HEADERS}"
        "${AE_SDK_HEADERS}/SP"
        "${AE_SDK_ROOT}"
        "${AE_SDK_ROOT}/Headers"
        "${AE_SDK_ROOT}/Headers/SP"
    )
    target_compile_features(KinoLens PRIVATE cxx_std_17)
    target_link_libraries(KinoLens PRIVATE kinolens_core Threads::Threads)
    kinolens_target_defaults(KinoLens)

    set_target_properties(KinoLens PROPERTIES
        PREFIX ""
        SUFFIX ""
        OUTPUT_NAME "KinoLens"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/module"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/module"
        MACOSX_BUNDLE_BUNDLE_NAME "${KINOLENS_BUNDLE_NAME}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${KINOLENS_BUNDLE_ID}"
    )

    if(APPLE)
        find_program(XCRUN xcrun REQUIRED)
        find_program(CODESIGN codesign REQUIRED)
        find_program(PLUTIL plutil REQUIRED)

        target_compile_options(KinoLens PRIVATE -fvisibility=hidden -Wno-pragma-pack)
        target_link_options(KinoLens PRIVATE "-Wl,-exported_symbol,_EffectMain")
        target_link_libraries(KinoLens PRIVATE "-framework CoreGraphics" "-framework CoreFoundation")

        set(KINOLENS_BUNDLE "${CMAKE_BINARY_DIR}/KinoLens.plugin")
        set(KINOLENS_RSRC "${CMAKE_BINARY_DIR}/KinoLens.rsrc")
        set(KINOLENS_PIPL_R "${CMAKE_BINARY_DIR}/KinoLensPiPL.r")

        configure_file("${KINOLENS_PLIST_TEMPLATE}" "${CMAKE_BINARY_DIR}/Info.plist" @ONLY)
        file(WRITE "${CMAKE_BINARY_DIR}/PkgInfo" "eFKTFXTC")

        add_custom_command(TARGET KinoLens POST_BUILD
            COMMAND "${XCRUN}" clang -E -P -x c
                    -I "${CMAKE_CURRENT_SOURCE_DIR}/src/ae"
                    -I "${AE_SDK_HEADERS}"
                    "${KINOLENS_REZ_SOURCE}"
                    -o "${KINOLENS_PIPL_R}"
            COMMAND "${XCRUN}" Rez -useDF "${KINOLENS_PIPL_R}" -o "${KINOLENS_RSRC}"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/make_pipl.py"
                    --identity "${KINOLENS_IDENTITY_HEADER}"
                    --sdk-headers "${AE_SDK_HEADERS}"
                    --out "${KINOLENS_PIPL_FILE}"
                    --verify-rsrc "${KINOLENS_RSRC}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory
                    "${KINOLENS_BUNDLE}/Contents/MacOS"
                    "${KINOLENS_BUNDLE}/Contents/Resources"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "$<TARGET_FILE:KinoLens>"
                    "${KINOLENS_BUNDLE}/Contents/MacOS/KinoLens"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${KINOLENS_RSRC}"
                    "${KINOLENS_BUNDLE}/Contents/Resources/KinoLens.rsrc"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${CMAKE_BINARY_DIR}/Info.plist"
                    "${KINOLENS_BUNDLE}/Contents/Info.plist"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${CMAKE_BINARY_DIR}/PkgInfo"
                    "${KINOLENS_BUNDLE}/Contents/PkgInfo"
            COMMAND "${PLUTIL}" -lint "${KINOLENS_BUNDLE}/Contents/Info.plist"
            COMMAND "${CODESIGN}" --force --sign - "${KINOLENS_BUNDLE}"
            COMMAND "${CODESIGN}" --verify --strict "${KINOLENS_BUNDLE}"
            COMMENT "Assembling and signing universal KinoLens.plugin"
            VERBATIM
        )
    elseif(WIN32)
        target_compile_definitions(KinoLens PRIVATE
            _WINDOWS=1 AE_OS_WIN=1 WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS
        )
        set_target_properties(KinoLens PROPERTIES SUFFIX ".aex")
        # Make kinolens.pipl available beside the .rc compilation directory.
        add_custom_command(TARGET KinoLens PRE_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${KINOLENS_PIPL_FILE}" "${CMAKE_CURRENT_BINARY_DIR}/kinolens.pipl"
            VERBATIM
        )
    endif()
endif()
