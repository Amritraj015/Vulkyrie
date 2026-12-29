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

# For golden_image.cpp, which reads and writes PNG files.
target_include_directories(tests SYSTEM PRIVATE ${STB_INCLUDE_DIRS})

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

vulkyrie_copy_shaders(tests)

# Lets the tests that need this folder find it, whatever folder they are started from.
set_source_files_properties(src/platform/platform_tests.cpp src/renderer/shaders/shader_library_tests.cpp src/vulkan/headless_tests.cpp PROPERTIES
    COMPILE_DEFINITIONS "VULKYRIE_TESTS_DIRECTORY=\"$<TARGET_FILE_DIR:tests>\""
)

# Golden images are read from, and updated in, the source folder.
set_source_files_properties(src/support/golden_image.cpp PROPERTIES
    COMPILE_DEFINITIONS "VULKYRIE_GOLDEN_DIRECTORY=\"${CMAKE_CURRENT_SOURCE_DIR}/src/assets/golden\";VULKYRIE_GOLDEN_FAILURES_DIRECTORY=\"$<TARGET_FILE_DIR:tests>/golden_failures\""
)
