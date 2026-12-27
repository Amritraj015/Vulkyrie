file(GLOB_RECURSE SANDBOX_SOURCES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

add_executable(sandbox ${SANDBOX_SOURCES})

# Require C++26 properly
target_compile_features(sandbox PRIVATE cxx_std_26)

# Link engine
target_link_libraries(sandbox PRIVATE Vulkyrie::Engine Vulkyrie::Main imgui::imgui)

file(GLOB_RECURSE SANDBOX_MODULES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cppm
)

target_sources(sandbox
    PRIVATE
        FILE_SET CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/src
        FILES ${SANDBOX_MODULES}
)

# Copy assets after build
add_custom_command(
    TARGET sandbox
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/src/assets
        $<TARGET_FILE_DIR:sandbox>/assets
    COMMENT "Copying sandbox assets"
)

vulkyrie_copy_shaders(sandbox)
