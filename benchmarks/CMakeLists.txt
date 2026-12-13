project(chatterino-benchmark)

set(benchmark_SOURCES
    src/main.cpp
    resources/bench.qrc

    src/Emojis.cpp
    src/FormatTime.cpp
    src/Helpers.cpp
    src/LimitedQueue.cpp
    src/LinkParser.cpp
    src/RecentMessages.cpp
    src/MessageBuilding.cpp
    src/Filters.cpp
    src/Baseline.cpp
    # Add your new file above this line!
    )

add_executable(${PROJECT_NAME} ${benchmark_SOURCES})

if(CHATTERINO_SANITIZER_SUPPORT)
    add_sanitizers(${PROJECT_NAME})
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE chatterino-lib)
target_link_libraries(${PROJECT_NAME} PRIVATE chatterino-mocks)

target_link_libraries(${PROJECT_NAME} PRIVATE benchmark::benchmark)

set_target_properties(${PROJECT_NAME}
    PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/bin"
    AUTORCC ON
    )

if (CHATTERINO_STATIC_QT_BUILD)
    qt_import_plugins(${PROJECT_NAME} INCLUDE_BY_TYPE
        platforms Qt::QXcbIntegrationPlugin
        Qt::QMinimalIntegrationPlugin
    )
endif ()

# Rust/C++ A/B benchmarks, separate so the baseline benchmark is unchanged
add_executable(jiltv-core-benchmark src/JiltvCoreAB.cpp)
target_link_libraries(jiltv-core-benchmark PRIVATE chatterino-lib benchmark::benchmark)
target_include_directories(jiltv-core-benchmark PRIVATE
    "${CMAKE_BINARY_DIR}/libcommuni-patched"
    "${CMAKE_SOURCE_DIR}/cmake/libcommuni"
    "${CMAKE_SOURCE_DIR}/jiltv-core/include")
set_target_properties(jiltv-core-benchmark PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/bin")

# Supplementary Phase 3 comparisons. The baseline target/workloads stay intact.
add_executable(phase3-benchmark src/main.cpp src/Phase3.cpp
    "${CMAKE_SOURCE_DIR}/tests/reference/phase2-jiltv/Phase2JiltvPaint.cpp")
target_link_libraries(phase3-benchmark PRIVATE chatterino-lib chatterino-mocks benchmark::benchmark)
set_target_properties(phase3-benchmark PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/bin")
