# ---------------------------
# Enable Testing.
# ---------------------------
enable_testing()

# ---------------------------
# Test Sources
# ---------------------------
file(GLOB_RECURSE VULKYRIE_TEST_SOURCES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

# Out of the build until FrameGraphTexture and FrameGraphBuffer compile: they call Device<B>::GetRegistry() and
# GetTransients(), which Device does not have.
list(REMOVE_ITEM VULKYRIE_TEST_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/renderer/frame_graph/frame_graph_resource_tests.cpp)

add_executable(tests ${VULKYRIE_TEST_SOURCES})

# ---------------------------
# Compile Settings
# ---------------------------
target_compile_features(tests PRIVATE cxx_std_26)

target_link_libraries(tests PRIVATE
    Catch2::Catch2WithMain
    Vulkyrie::Engine
    vulkyrie_test_support
    # For the Vulkan headers that tests/src/vulkan/ includes.
    vulkyrie_vulkan_sdk
    # For the hidden window that tests/src/vulkan/swapchain_tests.cpp opens.
    vulkyrie_glfw
)

file(GLOB_RECURSE VULKYRIE_TEST_MODULES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cppm
)

target_sources(tests
    PRIVATE
        FILE_SET CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/src
        FILES ${VULKYRIE_TEST_MODULES}
)

# ---------------------------
# CTest Integration
# ---------------------------
include(CTest)
include(Catch)

catch_discover_tests(tests)

# ---------------------------
# Assets (if needed)
# ---------------------------
add_custom_command(
    TARGET tests
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/src/assets
        $<TARGET_FILE_DIR:tests>/assets
    COMMENT "Copying test assets"
)

# TODO: Delete in phase 2 of the renderer plan (.claude/plans/renderer-engine-integration/), which builds the shaders.
# VulkanContext reads the triangle's shaders from assets/shaders/ in the working directory.
add_custom_command(
    TARGET tests
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:tests>/assets/shaders
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${PROJECT_SOURCE_DIR}/examples/sandbox/src/assets/shaders/triangle.vert.spv
        ${PROJECT_SOURCE_DIR}/examples/sandbox/src/assets/shaders/triangle.frag.spv
        $<TARGET_FILE_DIR:tests>/assets/shaders
    COMMENT "Copying the triangle's shaders for the tests"
)

# Lets the tests that draw find those shaders whatever folder they are started from.
set_source_files_properties(src/vulkan/headless_tests.cpp PROPERTIES
    COMPILE_DEFINITIONS "VULKYRIE_TESTS_DIRECTORY=\"$<TARGET_FILE_DIR:tests>\""
)
