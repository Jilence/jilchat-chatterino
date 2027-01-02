# The cargo commands that build a Rust static library at `lib`.
#
# A macOS build for several architectures (CMAKE_OSX_ARCHITECTURES
# "arm64;x86_64", the universal release) builds the crate once per Rust target
# and merges the archives with lipo; cargo alone builds only the host
# architecture, and the other slice's link fails on missing symbols. The same
# goes for a build for only the other architecture.
function(jiltv_cargo_commands out cargo args env target_dir profile name lib)
    list(LENGTH CMAKE_OSX_ARCHITECTURES _count)
    if(NOT APPLE OR _count EQUAL 0 OR CMAKE_OSX_ARCHITECTURES STREQUAL CMAKE_HOST_SYSTEM_PROCESSOR)
        set(${out} COMMAND ${CMAKE_COMMAND} -E env ${env} "${cargo}" ${args} PARENT_SCOPE)
        return()
    endif()
    set(_commands)
    set(_slices)
    foreach(_arch IN LISTS CMAKE_OSX_ARCHITECTURES)
        if(_arch STREQUAL "arm64")
            set(_triple aarch64-apple-darwin)
        elseif(_arch STREQUAL "x86_64")
            set(_triple x86_64-apple-darwin)
        else()
            message(FATAL_ERROR "no Rust target for macOS architecture ${_arch}")
        endif()
        list(APPEND _commands COMMAND ${CMAKE_COMMAND} -E env ${env} "${cargo}" ${args} --target ${_triple})
        list(APPEND _slices "${target_dir}/${_triple}/${profile}/${name}")
    endforeach()
    get_filename_component(_dir "${lib}" DIRECTORY)
    list(APPEND _commands COMMAND ${CMAKE_COMMAND} -E make_directory "${_dir}")
    list(APPEND _commands COMMAND lipo -create ${_slices} -output "${lib}")
    set(${out} ${_commands} PARENT_SCOPE)
endfunction()
