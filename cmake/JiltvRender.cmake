# Builds jiltv-render (Rust/wgpu chat renderer) with cargo as jiltv::render.
if(NOT CARGO_EXECUTABLE)
    find_program(CARGO_EXECUTABLE cargo HINTS "$ENV{CARGO_HOME}/bin" "$ENV{USERPROFILE}/.cargo/bin" "$ENV{HOME}/.cargo/bin")
endif()
if(CARGO_EXECUTABLE)
    set(_jr_default ON)
else()
    set(_jr_default OFF)
endif()
option(JILTV_RENDER "Build the jiltv-render wgpu chat renderer (needs cargo)" ${_jr_default})
if(NOT JILTV_RENDER)
    message(STATUS "jiltv-render: off")
    return()
endif()

set(_jr_crate "${CMAKE_SOURCE_DIR}/jiltv-render")
set(_jr_target_dir "${CMAKE_BINARY_DIR}/jiltv-render")
if(MSVC)
    set(_jr_lib "${_jr_target_dir}/release/jiltv_render.lib")
else()
    set(_jr_lib "${_jr_target_dir}/release/libjiltv_render.a")
endif()
set(_jr_args build --release --locked --target-dir "${_jr_target_dir}")
if(JILTV_CORE_OFFLINE)
    list(APPEND _jr_args --offline)
endif()
if(APPLE AND CMAKE_OSX_DEPLOYMENT_TARGET)
    set(_jr_env MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET})
endif()
file(GLOB_RECURSE _jr_sources CONFIGURE_DEPENDS "${_jr_crate}/src/*")
include("${CMAKE_CURRENT_LIST_DIR}/JiltvCargo.cmake")
jiltv_cargo_commands(_jr_commands "${CARGO_EXECUTABLE}" "${_jr_args}" "${_jr_env}"
    "${_jr_target_dir}" release libjiltv_render.a "${_jr_lib}")
add_custom_command(
    OUTPUT "${_jr_lib}"
    ${_jr_commands}
    WORKING_DIRECTORY "${_jr_crate}"
    DEPENDS ${_jr_sources} "${_jr_crate}/Cargo.toml" "${_jr_crate}/Cargo.lock"
    COMMENT "Building jiltv-render"
    USES_TERMINAL
    VERBATIM
)
add_custom_target(jiltv-render-build DEPENDS "${_jr_lib}")
add_library(jiltv_render STATIC IMPORTED GLOBAL)
set_target_properties(jiltv_render PROPERTIES
    IMPORTED_LOCATION "${_jr_lib}"
    INTERFACE_INCLUDE_DIRECTORIES "${_jr_crate}/include"
    INTERFACE_COMPILE_DEFINITIONS CHATTERINO_WGPU_RENDERER
)
if(WIN32)
    set_property(TARGET jiltv_render PROPERTY INTERFACE_LINK_LIBRARIES kernel32 ntdll userenv ws2_32 dbghelp synchronization)
elseif(APPLE)
    set_property(TARGET jiltv_render PROPERTY INTERFACE_LINK_LIBRARIES
        "-framework Metal" "-framework QuartzCore" "-framework CoreGraphics" "-framework Foundation" "-framework AppKit" objc)
else()
    set_property(TARGET jiltv_render PROPERTY INTERFACE_LINK_LIBRARIES pthread dl m)
endif()
add_dependencies(jiltv_render jiltv-render-build)
add_library(jiltv::render ALIAS jiltv_render)
message(STATUS "jiltv-render: on")
