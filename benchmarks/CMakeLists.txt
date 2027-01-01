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

# The libraries the benchmarks import, not Vulkyrie::Engine, which brings in every library there is.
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
    # For the Vulkan headers that src/vulkan/ includes.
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

# Lets the benchmarks that load shaders find them, whatever folder they are started from.
set_source_files_properties(src/vulkan/renderer_benchmarks.cpp PROPERTIES
    COMPILE_DEFINITIONS "VULKYRIE_BENCHMARKS_DIRECTORY=\"$<TARGET_FILE_DIR:benchmarks>\""
)

# ---------------------------
# CTest Integration
# ---------------------------
# Deliberately none: benchmarks are a measuring tool, not a pass/fail gate, and registering them
# with CTest would put multi-second timing runs on the path of every `ctest` invocation. Run the
# binary directly - see benchmarks/README.md.
