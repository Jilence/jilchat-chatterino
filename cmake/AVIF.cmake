find_package(libavif)

if (libavif_FOUND)
    set(kimageformats_SRC "${CMAKE_SOURCE_DIR}/lib/kimageformats/src/imageformats")

    # The upstream handler gives every decoder idealThreadCount() codec
    # threads. libavif opens one dav1d context for the color planes and one
    # for alpha, each starting that many worker threads, so every emote being
    # decoded starts 2 * idealThreadCount threads (32 on a 16-thread CPU).
    # Emotes are tiny (a single AV1 tile), these threads have nothing to share
    # and only cost thread creation, stacks, per-thread scratch buffers and
    # context switches. Chatterino already decodes different images in
    # parallel on its own bounded pool, so each decoder runs on one thread.
    # The submodule is left untouched: a patched copy is compiled instead.
    set(_avif_original "${kimageformats_SRC}/avif.cpp")
    set(_avif_patched "${CMAKE_BINARY_DIR}/kimageformats-patched/avif.cpp")
    set(_avif_needle "m_decoder->maxThreads = qBound(1, QThread::idealThreadCount(), 64);")
    set(_avif_replacement "m_decoder->maxThreads = 1; // JilChat: see cmake/AVIF.cmake")

    file(READ "${_avif_original}" _avif_contents)
    string(FIND "${_avif_contents}" "${_avif_needle}" _avif_needle_pos)
    if (_avif_needle_pos EQUAL -1)
        message(FATAL_ERROR
            "cmake/AVIF.cmake: the decoder thread setting in ${_avif_original} "
            "changed upstream, update the patch")
    endif()
    string(REPLACE "${_avif_needle}" "${_avif_replacement}" _avif_contents "${_avif_contents}")
    # Write through a temporary file so the copy (and everything depending on
    # it) is only touched when its contents change
    file(WRITE "${_avif_patched}.tmp" "${_avif_contents}")
    configure_file("${_avif_patched}.tmp" "${_avif_patched}" COPYONLY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_avif_original}")

    add_library(kimageformats STATIC
        "${_avif_patched}"
        # listed so AUTOMOC generates moc_avif_p.cpp for the copied source
        "${kimageformats_SRC}/avif_p.h"
        "${kimageformats_SRC}/microexif.cpp"
    )
    target_include_directories(kimageformats PRIVATE "${kimageformats_SRC}")
    set_target_properties(kimageformats PROPERTIES AUTOMOC ON)
    target_link_libraries(kimageformats PRIVATE Qt${MAJOR_QT_VERSON}::Gui)

    target_link_libraries(kimageformats PRIVATE avif)
    target_compile_definitions(kimageformats PRIVATE QT_STATICPLUGIN)
endif()
