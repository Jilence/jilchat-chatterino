cmake_minimum_required(VERSION 3.15)
# CMake upgrade notes:
#  - In CMake >= 3.29, we should deprecate USE_ALTERNATE_LINKER in favour of CMake's CMAKE_LINKER_TYPE
set(CMAKE_EXPORT_NO_PACKAGE_REGISTRY On) # For rapidjson
cmake_policy(SET CMP0087 NEW) # evaluates generator expressions in `install(CODE/SCRIPT)`
cmake_policy(SET CMP0091 NEW) # select MSVC runtime library through `CMAKE_MSVC_RUNTIME_LIBRARY`
include(FeatureSummary)
include(FetchContent)
include(CMakeDependentOption)

list(APPEND CMAKE_MODULE_PATH
    "${CMAKE_SOURCE_DIR}/cmake"
    )

if(WIN32 AND NOT MINGW)
    include(EnableSegmentHeap)
endif()

option(BUILD_APP "Build Chatterino" ON)
option(BUILD_TESTS "Build the tests for Chatterino" OFF)
option(BUILD_BENCHMARKS "Build the benchmarks for Chatterino" OFF)
option(BUILD_EMBED "Build the chatterino-embed plugin" OFF)
option(USE_SYSTEM_PAJLADA_SETTINGS "Use system pajlada settings library" OFF)
option(USE_SYSTEM_LIBCOMMUNI "Use system communi library" OFF)
option(USE_SYSTEM_QTKEYCHAIN "Use system QtKeychain library" OFF)
option(BUILD_WITH_QTKEYCHAIN "Build Chatterino with support for your system key chain" ON)
option(USE_SYSTEM_MINIAUDIO "Build Chatterino with your system miniaudio" OFF)
option(BUILD_WITH_CRASHPAD "Build chatterino with crashpad" OFF)
option(USE_PRECOMPILED_HEADERS "Use precompiled headers (Temporarily not supported on macOS)" ON)
option(BUILD_WITH_QT6 "Build with Qt6" On)
option(BUILD_WITH_LIBNOTIFY "Build with libnotify" ON)
option(CHATTERINO_GENERATE_COVERAGE "Generate coverage files" OFF)

# We don't use translations, and we don't want qtkeychain to build translations
option(BUILD_TRANSLATIONS "" OFF)
option(BUILD_SHARED_LIBS "" OFF)
option(CHATTERINO_LTO "Enable LTO for all targets" OFF)
# CMake doesn't detect LTO for some compilers (e.g. clang-cl: https://gitlab.kitware.com/cmake/cmake/-/issues/21635),
# so this skips the check and assumes LTO works.
cmake_dependent_option(CHATTERINO_FORCE_LTO "Skip check if LTO is supported" OFF CHATTERINO_LTO OFF)
option(CHATTERINO_NO_AVIF_PLUGIN "Disable AVIF plugin" OFF)
option(CHATTERINO_PLUGINS "Enable ALPHA plugin support in Chatterino" ON)
option(CHATTERINO_USE_GDI_FONTENGINE "Use the legacy GDI fontengine instead of the new DirectWrite one on Windows (Qt 6.8.0 and later)" ON)
option(CHATTERINO_ALLOW_PRIVATE_QT_API "Allow uses of Qt's private API - when enabling this, Chatterino must use the EXACT Qt version it was compiled against" OFF)
set(CHATTERINO_THEME_VIDEO "AUTO" CACHE STRING "Enable video backgrounds for themes (requires libvpx, libwebm and libyuv): ON, OFF, or AUTO to enable it when they are found")
set_property(CACHE CHATTERINO_THEME_VIDEO PROPERTY STRINGS AUTO ON OFF)
option(CHATTERINO_CANVAS_PAINTER "Use Qt Canvas Painter for GPU chat rendering (Qt 6.11+); turned off when the module is missing" ON)
option(CHATTERINO_SPELLCHECK "Enable spellchecking in Chatterino (requires Hunspell)" OFF)
cmake_dependent_option(CHATTERINO_STREAM_PLAYER "Enable player splits for Twitch and Kick streams (requires Qt Multimedia)" ON BUILD_WITH_QT6 OFF)
option(CHATTERINO_NIGHTLY_BUILD "Specifies whether this is a nightly build." OFF)

option(CHATTERINO_SANITIZER_SUPPORT "Attempt to enable Sanitizer support on the test and app targets. Actual sanitizers can then be enabled with the SANITIZE_* options." OFF)
mark_as_advanced(CHATTERINO_SANITIZER_SUPPORT)
add_feature_info("Chatterino code sanitizer support" CHATTERINO_SANITIZER_SUPPORT "")

option(FORCE_LUA_DEFINITIONS_GENERATION "Make sure docs/plugins-meta.lua is generated at build time" OFF)
option(SKIP_LUA_DEFINITIONS_GENERATION "Skip docs/plugin-meta.lua generation" OFF)

option(CHATTERINO_UPDATER "Check the GitHub releases for updates and install them" ON)
mark_as_advanced(CHATTERINO_UPDATER)

set(CHATTERINO_EXTRA_BUILD_STRING "" CACHE STRING "Provide an extra string to show in the about page under the Chatterino version. This string allows the use of Qt's HTML subset.")

set(USE_ALTERNATE_LINKER "" CACHE STRING "Use alternate linker. Leave empty for system default. CMake 3.29 users can use CMAKE_LINKER_TYPE instead.")

if(NOT DEFINED Boost_USE_STATIC_LIBS)
    # We prefer to default to Boost static libs
    # Users/packagers can still disable this with -DBoost_USE_STATIC_LIBS=Off
    message(STATUS "Enabling Boost static libs. Disable with -DBoost_USE_STATIC_LIBS=Off")
    set(Boost_USE_STATIC_LIBS ON)
endif()

if(BUILD_EMBED)
    # chatterino-embed is a shared library that needs all its sources to be
    # compiled with -fPIC. Because many of our libraries will be statically
    # linked, this enables PIC globally.
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

if(CHATTERINO_SANITIZER_SUPPORT)
    list(APPEND CMAKE_MODULE_PATH
        "${CMAKE_SOURCE_DIR}/cmake/sanitizers-cmake/cmake"
    )
    find_package(Sanitizers REQUIRED)
endif()

if(BUILD_TESTS)
    list(APPEND VCPKG_MANIFEST_FEATURES "tests")
endif()

if(BUILD_BENCHMARKS)
    list(APPEND VCPKG_MANIFEST_FEATURES "benchmarks")
endif()

# Chocolatey ccache on Windows may export CMAKE_RC_COMPILER_LAUNCHER. Launchers break
# llvm-rc (`cmake -E cmake_llvm_rc` + @response files). Clear before project() enables RC.
if(WIN32)
    unset(ENV{CMAKE_RC_COMPILER_LAUNCHER})
    set(CMAKE_RC_COMPILER_LAUNCHER "" CACHE STRING "RC compiler launcher" FORCE)
endif()

project(chatterino
    VERSION 2.5.6
    DESCRIPTION "Chat client for twitch.tv"
    HOMEPAGE_URL "https://chatterino.com/"
)

if(APPLE AND CHATTERINO_SPELLCHECK)
    message(STATUS "Spellcheck is disabled on macOS builds to avoid bundling Hunspell dylibs.")
    set(CHATTERINO_SPELLCHECK OFF CACHE BOOL "Enable spellchecking in Chatterino (requires Hunspell)" FORCE)
endif()

if(CHATTERINO_GENERATE_COVERAGE)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        add_compile_options(-fprofile-instr-generate -fcoverage-mapping)
        add_link_options(-fprofile-instr-generate -fcoverage-mapping)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
        add_compile_options(-coverage)
        add_link_options(-coverage)
    endif()
endif()

option(CHATTERINO_MIMALLOC "Use mimalloc with runtime allocation redirection" OFF)
option(CHATTERINO_SEGMENT_HEAP "Use the Windows segment heap (returns freed memory; used when mimalloc is off)" ON)
set(CHATTERINO_MIMALLOC_SOURCE "" CACHE PATH "Path to mimalloc source checkout")
if(CHATTERINO_MIMALLOC)
    if(NOT EXISTS "${CHATTERINO_MIMALLOC_SOURCE}/CMakeLists.txt")
        message(FATAL_ERROR "Set CHATTERINO_MIMALLOC_SOURCE to a mimalloc checkout")
    endif()
    set(MI_BUILD_SHARED ON CACHE BOOL "" FORCE)
    set(MI_BUILD_STATIC OFF CACHE BOOL "" FORCE)
    set(MI_BUILD_OBJECT OFF CACHE BOOL "" FORCE)
    set(MI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(MI_OVERRIDE ON CACHE BOOL "" FORCE)
    add_subdirectory("${CHATTERINO_MIMALLOC_SOURCE}" "${CMAKE_BINARY_DIR}/mimalloc")
endif()

# LLVM instrumentation PGO is opt-in: GENERATE, train, then USE a merged profile.
set(CHATTERINO_PGO "OFF" CACHE STRING "LLVM PGO mode: OFF, GENERATE, USE")
set_property(CACHE CHATTERINO_PGO PROPERTY STRINGS OFF GENERATE USE)
set(CHATTERINO_PGO_PROFILE "" CACHE FILEPATH "Merged LLVM profdata for PGO USE")
if(NOT CHATTERINO_PGO STREQUAL "OFF")
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "CHATTERINO_PGO currently requires Clang")
    endif()
    if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        set(_pgo_prefix "/clang:")
        execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -print-resource-dir
            OUTPUT_VARIABLE _clang_resources OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE _clang_resources_result)
        if(NOT _clang_resources_result EQUAL 0)
            message(FATAL_ERROR "Cannot locate Clang PGO runtime")
        endif()
        add_link_options("/LIBPATH:${_clang_resources}/lib/windows")
    else()
        set(_pgo_prefix "")
    endif()
    if(CHATTERINO_PGO STREQUAL "GENERATE")
        add_compile_options("${_pgo_prefix}-fprofile-instr-generate")
        if(NOT MSVC)
            add_link_options(-fprofile-instr-generate)
        endif()
    elseif(CHATTERINO_PGO STREQUAL "USE" AND EXISTS "${CHATTERINO_PGO_PROFILE}")
        add_compile_options("${_pgo_prefix}-fprofile-instr-use=${CHATTERINO_PGO_PROFILE}")
    else()
        message(FATAL_ERROR "PGO USE requires an existing merged profdata file")
    endif()
endif()

if(CHATTERINO_LTO)
    if (CHATTERINO_FORCE_LTO)
        set(CHATTERINO_ENABLE_LTO ON)
        message(STATUS "LTO: Enabled (Force)")
    else()
        include(CheckIPOSupported)
        check_ipo_supported(RESULT CHATTERINO_ENABLE_LTO OUTPUT IPO_ERROR)
        message(STATUS "LTO: Enabled (Supported: ${CHATTERINO_ENABLE_LTO} - ${IPO_ERROR})")
    endif()
else()
    message(STATUS "LTO: Disabled")
endif()

if(BUILD_WITH_QT6)
    set(MAJOR_QT_VERSION "6")
else()
    message(WARNING "Qt5 is not supported, continue building at your own risk")
    set(MAJOR_QT_VERSION "5")
endif()

find_program(SCCACHE_PROGRAM sccache)
if(SCCACHE_PROGRAM)
    set(_compiler_launcher ${SCCACHE_PROGRAM})
else()
    find_program(CCACHE_PROGRAM ccache)
    if(CCACHE_PROGRAM)
        set(_compiler_launcher ${CCACHE_PROGRAM})
    endif()
endif()

if(USE_ALTERNATE_LINKER)
    find_program(LINKER_EXECUTABLE ld.${USE_ALTERNATE_LINKER} ${USE_ALTERNATE_LINKER})
    if(LINKER_EXECUTABLE)
        message(STATUS "Using alternate linker '${USE_ALTERNATE_LINKER}'")
        add_link_options("-fuse-ld=${USE_ALTERNATE_LINKER}")
    else()
        message(FATAL_ERROR "Alternate linker ${USE_ALTERNATE_LINKER} could not be found under ld.${USE_ALTERNATIVE_LINKER} or ${USE_ALTERNATE_LINKER}")
    endif()
endif()

if(_compiler_launcher)
    # FORCE so env CMAKE_*_COMPILER_LAUNCHER=ccache (e.g. chocolatey) cannot win over sccache
    set(CMAKE_CXX_COMPILER_LAUNCHER "${_compiler_launcher}" CACHE STRING "CXX compiler launcher" FORCE)
    set(CMAKE_C_COMPILER_LAUNCHER "${_compiler_launcher}" CACHE STRING "C compiler launcher" FORCE)
    message(STATUS "Using ${_compiler_launcher} for speeding up build")

    if(MSVC)
        # /Zi can't be used with (s)ccache
        # Use /Z7 instead (debug info in object files)
        if(CMAKE_BUILD_TYPE STREQUAL "Debug")
            string(REPLACE "/Zi" "/Z7" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
        elseif(CMAKE_BUILD_TYPE STREQUAL "Release")
            string(REPLACE "/Zi" "/Z7" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
        elseif(CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
            string(REPLACE "/Zi" "/Z7" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
        endif()
    endif()
endif()

include(${CMAKE_CURRENT_LIST_DIR}/cmake/GIT.cmake)

find_package(Qt${MAJOR_QT_VERSION} REQUIRED
    COMPONENTS
    Core
    Widgets
    Gui
    Network
    Svg
    Concurrent
    Charts
)
find_package(Qt${MAJOR_QT_VERSION} COMPONENTS Multimedia)

if(CHATTERINO_STREAM_PLAYER)
    find_package(Qt${MAJOR_QT_VERSION} REQUIRED COMPONENTS Multimedia)
endif()

find_package(Qt${MAJOR_QT_VERSION} COMPONENTS WidgetsPrivate QUIET)
find_package(Qt${MAJOR_QT_VERSION} COMPONENTS NetworkPrivate QUIET)
if(CHATTERINO_ALLOW_PRIVATE_QT_API)
    # Only exists since 6.10 and prints a warning regarding private headers
    find_package(Qt${MAJOR_QT_VERSION} COMPONENTS GuiPrivate)
endif()

message(STATUS "Qt version: ${Qt${MAJOR_QT_VERSION}_VERSION}")

if(WIN32)
    add_subdirectory(lib/WinToast EXCLUDE_FROM_ALL)
endif()

# Find boost on the system
find_package(Boost REQUIRED CONFIG OPTIONAL_COMPONENTS headers)

# Find OpenSSL on the system
find_package(OpenSSL REQUIRED)

find_package(Threads REQUIRED)

# Video backgrounds of themes are played with libwebm, libvpx and libyuv.
# Without them the build works as before, just without videos.
set(CHATTERINO_HAVE_THEME_VIDEO OFF)
if(CHATTERINO_THEME_VIDEO)
    find_package(libvpx QUIET CONFIG)
    find_package(webm QUIET CONFIG)
    find_package(libyuv QUIET CONFIG)
    if(NOT TARGET libvpx::libvpx)
        find_path(VPX_INCLUDE_DIR vpx/vpx_decoder.h)
        find_library(VPX_LIBRARY NAMES vpx)
        if(VPX_INCLUDE_DIR AND VPX_LIBRARY)
            add_library(libvpx::libvpx UNKNOWN IMPORTED)
            set_target_properties(libvpx::libvpx PROPERTIES
                IMPORTED_LOCATION "${VPX_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${VPX_INCLUDE_DIR}")
        endif()
    endif()
    if(NOT TARGET webm::webm)
        find_path(WEBM_INCLUDE_DIR webm/webm_parser.h)
        find_library(WEBM_LIBRARY NAMES webm)
        if(WEBM_INCLUDE_DIR AND WEBM_LIBRARY)
            add_library(webm::webm UNKNOWN IMPORTED)
            set_target_properties(webm::webm PROPERTIES
                IMPORTED_LOCATION "${WEBM_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${WEBM_INCLUDE_DIR}")
        endif()
    endif()
    if(NOT TARGET libyuv::libyuv)
        find_path(YUV_INCLUDE_DIR libyuv/convert_argb.h)
        find_library(YUV_LIBRARY NAMES yuv)
        if(YUV_INCLUDE_DIR AND YUV_LIBRARY)
            add_library(libyuv::libyuv UNKNOWN IMPORTED)
            set_target_properties(libyuv::libyuv PROPERTIES
                IMPORTED_LOCATION "${YUV_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${YUV_INCLUDE_DIR}")
        endif()
    endif()
    if(TARGET libvpx::libvpx AND TARGET webm::webm AND TARGET libyuv::libyuv)
        set(CHATTERINO_HAVE_THEME_VIDEO ON)
        message(STATUS "Theme video backgrounds: enabled")
    elseif(CHATTERINO_THEME_VIDEO STREQUAL "AUTO")
        message(STATUS "Theme video backgrounds: disabled (libvpx, libwebm or libyuv not found)")
    else()
        message(FATAL_ERROR "CHATTERINO_THEME_VIDEO is ON but libvpx, libwebm or libyuv wasn't found")
    endif()
endif()

if(CHATTERINO_SPELLCHECK)
    # Find from package manager
    find_package(hunspell QUIET CONFIG)
    if(NOT hunspell_FOUND)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(hunspell REQUIRED IMPORTED_TARGET hunspell)
        add_library(hunspell::hunspell ALIAS PkgConfig::hunspell)
    endif()
endif()

find_library(LIBRT rt)

include(cmake/JiltvCore.cmake)
include(cmake/JiltvRender.cmake)

if(USE_SYSTEM_LIBCOMMUNI)
    find_package(LibCommuni REQUIRED)
else()
    set(LIBCOMMUNI_ROOT_LIB_FOLDER "${CMAKE_SOURCE_DIR}/lib/libcommuni")

    if(NOT EXISTS "${LIBCOMMUNI_ROOT_LIB_FOLDER}/CMakeLists.txt")
        message(FATAL_ERROR "Submodules probably not loaded, unable to find lib/libcommuni/CMakeLists.txt")
    endif()

    add_subdirectory("${LIBCOMMUNI_ROOT_LIB_FOLDER}" EXCLUDE_FROM_ALL)
    include(cmake/LibCommuni.cmake)
endif()

if(BUILD_WITH_QTKEYCHAIN)
    # Link QtKeychain statically
    if(USE_SYSTEM_QTKEYCHAIN)
        find_package(Qt${MAJOR_QT_VERSION}Keychain REQUIRED)
    else()
        set(QTKEYCHAIN_ROOT_LIB_FOLDER "${CMAKE_SOURCE_DIR}/lib/qtkeychain")

        if(NOT EXISTS "${QTKEYCHAIN_ROOT_LIB_FOLDER}/CMakeLists.txt")
            message(FATAL_ERROR "Submodules probably not loaded, unable to find lib/qtkeychain/CMakeLists.txt")
        endif()

        set(_prev_testing ${BUILD_TESTING})
        set(BUILD_TESTING Off)
        add_subdirectory("${QTKEYCHAIN_ROOT_LIB_FOLDER}" EXCLUDE_FROM_ALL)
        set(BUILD_TESTING ${_prev_testing})

        if(NOT TARGET qt${MAJOR_QT_VERSION}keychain)
            message(FATAL_ERROR "qt${MAJOR_QT_VERSION}keychain target was not created :@")
        endif()

        if(MSVC AND "${MAJOR_QT_VERSION}" STREQUAL "5")
            target_compile_definitions(qt5keychain PRIVATE UNICODE)
            target_compile_options(qt5keychain PRIVATE /utf-8)
            set_target_properties(qt5keychain PROPERTIES CXX_STANDARD 17)
        endif()
    endif()
endif()

if (BUILD_TESTS OR BUILD_BENCHMARKS)
    # the mocks used by the benchmarks need gmock as well
    include(GoogleTest)

    # For MSVC: Prevent overriding the parent project's compiler/linker settings
    # See https://github.com/google/googletest/blob/main/googletest/README.md#visual-studio-dynamic-vs-static-runtimes
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/lib/googletest" "lib/googletest"
                     EXCLUDE_FROM_ALL)

    mark_as_advanced(
        BUILD_GMOCK BUILD_GTEST BUILD_SHARED_LIBS
        gmock_build_tests gtest_build_samples gtest_build_tests
        gtest_disable_pthreads gtest_force_shared_crt gtest_hide_internal_symbols
    )

    set_target_properties(gtest PROPERTIES FOLDER lib)
    set_target_properties(gtest_main PROPERTIES FOLDER lib)
    set_target_properties(gmock PROPERTIES FOLDER lib)
    set_target_properties(gmock_main PROPERTIES FOLDER lib)
endif()

if(BUILD_BENCHMARKS)
    # Include system benchmark (Google Benchmark)
    find_package(benchmark QUIET)
    if(NOT benchmark_FOUND)
        # Fallback for local Windows baselines without a packaged benchmark
        message(STATUS "Google Benchmark not found, fetching v1.9.1")
        set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
        set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
        set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
        set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
            googlebenchmark
            URL https://github.com/google/benchmark/archive/refs/tags/v1.9.1.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP ON
        )
        FetchContent_MakeAvailable(googlebenchmark)
    endif()
endif()

FetchContent_Declare(
    RapidJSON
    SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/lib/rapidjson
    EXCLUDE_FROM_ALL
    FIND_PACKAGE_ARGS
)
set(RAPIDJSON_BUILD_EXAMPLES Off CACHE INTERNAL "")
set(RAPIDJSON_BUILD_TESTS Off CACHE INTERNAL "")

FetchContent_Declare(
    PajladaSignals
    SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/lib/signals
    EXCLUDE_FROM_ALL
    FIND_PACKAGE_ARGS CONFIG
)
FetchContent_Declare(
    PajladaSerialize
    SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/lib/serialize
    EXCLUDE_FROM_ALL
    FIND_PACKAGE_ARGS CONFIG
)
FetchContent_Declare(
    PajladaSettings
    SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/lib/settings
    EXCLUDE_FROM_ALL
    FIND_PACKAGE_ARGS CONFIG
)

FetchContent_MakeAvailable(RapidJSON PajladaSignals PajladaSerialize PajladaSettings)

find_package(LRUCache REQUIRED)
find_package(MagicEnum REQUIRED)
find_package(Doxygen)
find_package(BoostCertify REQUIRED)

if (CHATTERINO_PLUGINS)
    set(LUA_INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/lib/lua/src")
    add_subdirectory(lib/lua)

    find_package(Sol2 REQUIRED)
endif()

if(BUILD_WITH_CRASHPAD)
    add_subdirectory("${CMAKE_SOURCE_DIR}/tools/crash-handler")
endif()

if(NOT CHATTERINO_NO_AVIF_PLUGIN)
    include(${CMAKE_SOURCE_DIR}/cmake/AVIF.cmake)
endif()

if(libavif_FOUND AND NOT CHATTERINO_NO_AVIF_PLUGIN)
    message(STATUS "Adding AVIF plugin")
    set(CHATTERINO_WITH_AVIF_PLUGIN ON)
endif()

add_subdirectory(lib/twitch-eventsub-ws)

# Used to provide a date of build in the About page (for nightly builds). Getting the actual time of
# compilation in CMake is a more involved, as documented in https://stackoverflow.com/q/24292898.
# For CI runs, however, the date of build file generation should be consistent with the date of
# compilation so this approximation is "good enough" for our purpose.
if(DEFINED ENV{CHATTERINO_SKIP_DATE_GEN})
    set(cmake_gen_date "1970-01-01")
else()
    string(TIMESTAMP cmake_gen_date "%Y-%m-%d")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (MSVC)
    # Change flags for RelWithDebInfo

    # Default: "/debug /INCREMENTAL"
    # Changes:
    #   - Disable incremental linking to reduce padding
    #   - Enable all optimizations - by default when /DEBUG is specified,
    #     these optimizations will be disabled. We need /DEBUG to generate a PDB.
    # See https://gitlab.kitware.com/cmake/cmake/-/issues/20812 for more details.
    set(CMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO "/DEBUG /INCREMENTAL:NO /OPT:REF,ICF,LBR")

    # Use the function inlining level from 'Release' mode (2).
    string(REPLACE "/Ob1" "/Ob2" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")

    # Configure warnings

    # Someone adds /W3 before we add /W4.
    # This makes sure, only /W4 is specified.
    string(REPLACE "/W3" "/W4" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
endif()

# Generate resource files
include(cmake/resources/generate_resources.cmake)

if(CHATTERINO_CANVAS_PAINTER)
    find_package(Qt6 6.11 QUIET COMPONENTS CanvasPainter)
    if(NOT Qt6CanvasPainter_FOUND)
        message(WARNING "Qt Canvas Painter not found: the chat is drawn on the CPU")
        set(CHATTERINO_CANVAS_PAINTER OFF)
    endif()
endif()

add_subdirectory(src)

if(BUILD_TESTS OR BUILD_BENCHMARKS)
    add_subdirectory(mocks)
    # Exercise the actual font engine and both name rendering paths without
    # rebuilding the application with CHATTERINO_WITH_TESTS.
    add_executable(font-baseline-test EXCLUDE_FROM_ALL tests/src/FontBaseline.cpp)
    target_link_libraries(font-baseline-test PRIVATE chatterino-lib chatterino-mocks gtest gmock)
    set_target_properties(font-baseline-test PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

if(BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()

if (BUILD_EMBED)
    add_subdirectory(tools/chatterino-embed)
endif ()

feature_summary(WHAT ALL)
