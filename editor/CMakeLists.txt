file(GLOB_RECURSE VULKYRIE_EDITOR_SOURCES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

# Declare the editor executable
add_executable(editor ${VULKYRIE_EDITOR_SOURCES})

# Require C++26 properly
target_compile_features(editor PRIVATE cxx_std_26)

# Link engine and other dependencies
target_link_libraries(editor PRIVATE Vulkyrie::Engine Vulkyrie::Main imgui::imgui)

file(GLOB_RECURSE VULKYRIE_EDITOR_MODULES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cppm
)

target_sources(editor
    PRIVATE
        FILE_SET CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/src
        FILES ${VULKYRIE_EDITOR_MODULES}
)

# TODO: Delete in phase 2 of the renderer plan (.claude/plans/renderer-engine-integration/), which builds the shaders.
# VulkanContext reads the triangle's shaders from assets/shaders/ in the working directory.
add_custom_command(
    TARGET editor
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:editor>/assets/shaders
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${PROJECT_SOURCE_DIR}/examples/sandbox/src/assets/shaders/triangle.vert.spv
        ${PROJECT_SOURCE_DIR}/examples/sandbox/src/assets/shaders/triangle.frag.spv
        $<TARGET_FILE_DIR:editor>/assets/shaders
    COMMENT "Copying the triangle's shaders for the editor"
)
