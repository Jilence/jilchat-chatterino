# Builds jiltv-core (Rust) with cargo and exposes it as jiltv::core.
find_program(CARGO_EXECUTABLE cargo HINTS "$ENV{CARGO_HOME}/bin" "$ENV{USERPROFILE}/.cargo/bin" "$ENV{HOME}/.cargo/bin")
if(CARGO_EXECUTABLE)
    set(_jiltv_default ON)
else()
    set(_jiltv_default OFF)
endif()
option(JILTV_CORE "Use the jiltv-core Rust library (needs cargo)" ${_jiltv_default})
option(JILTV_CORE_LTO "Build jiltv-core with fat LTO (cargo profile 'max')" OFF)
option(JILTV_CORE_OFFLINE "Run cargo with --offline" OFF)

if(NOT JILTV_CORE)
    message(STATUS "jiltv-core: off (C++ fallbacks only)")
    return()
endif()
if(NOT CARGO_EXECUTABLE)
    message(FATAL_ERROR "JILTV_CORE is ON but cargo was not found")
endif()

set(_crate "${CMAKE_SOURCE_DIR}/jiltv-core")
set(_target_dir "${CMAKE_BINARY_DIR}/jiltv-core")
if(JILTV_CORE_LTO)
    set(_profile max)
else()
    set(_profile release)
endif()
if(MSVC)
    set(_lib "${_target_dir}/${_profile}/jiltv_core.lib")
else()
    set(_lib "${_target_dir}/${_profile}/libjiltv_core.a")
endif()

set(_cargo_args build --profile ${_profile} --locked --target-dir "${_target_dir}")
if(JILTV_CORE_OFFLINE)
    list(APPEND _cargo_args --offline)
endif()
if(APPLE AND CMAKE_OSX_DEPLOYMENT_TARGET)
    set(_cargo_env MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET})
endif()

file(GLOB_RECURSE _sources CONFIGURE_DEPENDS "${_crate}/src/*.rs")
include("${CMAKE_CURRENT_LIST_DIR}/JiltvCargo.cmake")
jiltv_cargo_commands(_commands "${CARGO_EXECUTABLE}" "${_cargo_args}" "${_cargo_env}"
    "${_target_dir}" "${_profile}" libjiltv_core.a "${_lib}")
add_custom_command(
    OUTPUT "${_lib}"
    ${_commands}
    WORKING_DIRECTORY "${_crate}"
    DEPENDS ${_sources} "${_crate}/Cargo.toml" "${_crate}/Cargo.lock"
    COMMENT "Building jiltv-core (${_profile})"
    USES_TERMINAL
    VERBATIM
)
add_custom_target(jiltv-core-build DEPENDS "${_lib}")

add_library(jiltv_core STATIC IMPORTED GLOBAL)
set_target_properties(jiltv_core PROPERTIES
    IMPORTED_LOCATION "${_lib}"
    INTERFACE_INCLUDE_DIRECTORIES "${_crate}/include"
    INTERFACE_COMPILE_DEFINITIONS JILTV_CORE_ENABLED
)
# system libraries Rust's std needs
if(WIN32)
    set_property(TARGET jiltv_core PROPERTY INTERFACE_LINK_LIBRARIES ws2_32 userenv ntdll bcrypt advapi32 synchronization)
elseif(APPLE)
    set_property(TARGET jiltv_core PROPERTY INTERFACE_LINK_LIBRARIES "-framework CoreFoundation" "-framework Security" iconv)
else()
    set_property(TARGET jiltv_core PROPERTY INTERFACE_LINK_LIBRARIES pthread dl m)
endif()
add_dependencies(jiltv_core jiltv-core-build)
add_library(jiltv::core ALIAS jiltv_core)
message(STATUS "jiltv-core: on (${_profile})")
