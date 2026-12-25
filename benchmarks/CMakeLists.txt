# ---------------------------
# Benchmark Sources
# ---------------------------
file(GLOB_RECURSE VULKYRIE_BENCHMARK_SOURCES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

# Out of the build until FrameGraphTexture and FrameGraphBuffer compile: they call Device<B>::GetRegistry() and
# GetTransients(), which Device does not have.
list(REMOVE_ITEM VULKYRIE_BENCHMARK_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/renderer/frame_graph/pooled_transients_benchmarks.cpp)

add_executable(benchmarks ${VULKYRIE_BENCHMARK_SOURCES})

# ---------------------------
# Compile Settings
# ---------------------------
target_compile_features(benchmarks PRIVATE cxx_std_26)

# The libraries the benchmarks import, not Vulkyrie::Engine: with the backends on the link line, Clang builds pull
# in vulkan_context.cpp and everything it references, to supply a weak copy of std::exception's type info.
target_link_libraries(benchmarks PRIVATE
    Catch2::Catch2WithMain
    Vulkyrie::Core
    Vulkyrie::Memory
    Vulkyrie::Jobs
    Vulkyrie::ECS
    Vulkyrie::RHI
    Vulkyrie::Renderer
    Vulkyrie::Physics
    vulkyrie_test_support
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
# CTest Integration
# ---------------------------
# Deliberately none: benchmarks are a measuring tool, not a pass/fail gate, and registering them
# with CTest would put multi-second timing runs on the path of every `ctest` invocation. Run the
# binary directly - see benchmarks/README.md.
