# ---------------------------
# Benchmark Sources
# ---------------------------
file(GLOB_RECURSE VULKYRIE_BENCHMARK_SOURCES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

add_executable(benchmarks ${VULKYRIE_BENCHMARK_SOURCES})

# ---------------------------
# Compile Settings
# ---------------------------
target_compile_features(benchmarks PRIVATE cxx_std_26)

# Link only the libraries that the benchmarks import. Vulkyrie::Engine would add all the others too.
target_link_libraries(benchmarks PRIVATE
    Catch2::Catch2WithMain
    Vulkyrie::Core
    Vulkyrie::Memory
    Vulkyrie::Jobs
    Vulkyrie::ECS
    Vulkyrie::RHI
    Vulkyrie::Renderer
    Vulkyrie::Vulkan
    Vulkyrie::Physics
    vulkyrie_test_support
    # src/vulkan/ includes the Vulkan headers.
    vulkyrie_vulkan_sdk
)

file(GLOB_RECURSE VULKYRIE_BENCHMARK_MODULES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cppm
)

target_sources(benchmarks
    PRIVATE
        FILE_SET CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/src
        FILES ${VULKYRIE_BENCHMARK_MODULES}
)

# ---------------------------
# Assets
# ---------------------------
vulkyrie_copy_shaders(benchmarks)

# The benchmarks that load shaders use this path, so they can be started from any folder.
set_source_files_properties(src/vulkan/renderer_benchmarks.cpp PROPERTIES
    COMPILE_DEFINITIONS "VULKYRIE_BENCHMARKS_DIRECTORY=\"$<TARGET_FILE_DIR:benchmarks>\""
)

# ---------------------------
# CTest Integration
# ---------------------------
# The benchmarks aren't registered with CTest. They measure times and can't pass or fail, and every run of `ctest`
# would take much longer. Run the program directly, as benchmarks/README.md describes.
