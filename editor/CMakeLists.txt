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

vulkyrie_copy_shaders(editor)
