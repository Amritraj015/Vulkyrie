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

add_executable(tests ${VULKYRIE_TEST_SOURCES})

# ---------------------------
# Compile Settings
# ---------------------------
target_compile_features(tests PRIVATE cxx_std_26)

target_link_libraries(tests PRIVATE
    # Not Catch2WithMain, because src/main.cpp has its own main function with additional options.
    Catch2::Catch2
    Vulkyrie::Engine
    vulkyrie_test_support
    # tests/src/vulkan/ includes the Vulkan headers.
    vulkyrie_vulkan_sdk
    # tests/src/vulkan/swapchain_tests.cpp opens a hidden window.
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

# golden_image.cpp uses stb to read and write PNG files.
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

# These tests use files from this folder. With its path, they can be started from any folder.
set_source_files_properties(src/platform/platform_tests.cpp src/renderer/shaders/shader_library_tests.cpp src/vulkan/headless_renderer.cppm PROPERTIES
    COMPILE_DEFINITIONS "VULKYRIE_TESTS_DIRECTORY=\"$<TARGET_FILE_DIR:tests>\""
)

# The golden images are read from the source folder, and an update writes them there too.
set_source_files_properties(src/support/golden_image.cpp PROPERTIES
    COMPILE_DEFINITIONS "VULKYRIE_GOLDEN_DIRECTORY=\"${CMAKE_CURRENT_SOURCE_DIR}/src/assets/golden\";VULKYRIE_GOLDEN_FAILURES_DIRECTORY=\"$<TARGET_FILE_DIR:tests>/golden_failures\""
)
