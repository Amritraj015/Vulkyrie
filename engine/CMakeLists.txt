# ---------------------------
# Sources
# ---------------------------
file(GLOB_RECURSE ENGINE_SOURCES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
)

add_library(engine STATIC ${ENGINE_SOURCES})

# ---------------------------
# C++ Standard
# ---------------------------
target_compile_features(engine PUBLIC cxx_std_26)

# ---------------------------
# Engine Version Constants (Generated)
# ---------------------------
# Generated as the module `vulkyrie.core.version`, added to the public module set below.
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/core/version.cppm.in
    ${CMAKE_CURRENT_BINARY_DIR}/generated/core/version.cppm
    @ONLY
)

# ---------------------------
# Include Paths
# ---------------------------
target_include_directories(engine
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/core>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/vulkan/internal
        # ${Stb_INCLUDE_DIR}
        ${STB_INCLUDE_DIRS} # Defined in cmake/Dependencies.cmake.
)

# ---------------------------
# Dependencies
# ---------------------------
target_link_libraries(engine
    PUBLIC
        Threads::Threads
        vulkyrie_glfw
        glad::glad
        vulkyrie_vulkan_sdk
        unofficial::spirv-reflect
        glm_module
        assimp::assimp
        OpenAL::OpenAL
        # slang::slang
)

# ---------------------------
# Compile Definitions (Propagate to all dependents)
# ---------------------------
target_compile_definitions(engine
    PUBLIC
        VE_EXPORTS
        $<$<CONFIG:Debug>:VE_DEBUG>
        VE_LOG_LEVEL=${VE_LOG_LEVEL}
        VE_VK_ENABLE_VALIDATION
)

# ---------------------------
# Modules
# ---------------------------
file(GLOB_RECURSE ENGINE_PUBLIC_MODULES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cppm)

# Modules under a library's internal/ folder are private.
set(ENGINE_PRIVATE_MODULES ${ENGINE_PUBLIC_MODULES})
list(FILTER ENGINE_PRIVATE_MODULES INCLUDE REGEX "^${CMAKE_CURRENT_SOURCE_DIR}/[^/]+/internal/")
list(REMOVE_ITEM ENGINE_PUBLIC_MODULES ${ENGINE_PRIVATE_MODULES})

target_sources(engine
    PUBLIC
        FILE_SET CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/generated
        FILES ${ENGINE_PUBLIC_MODULES} ${CMAKE_CURRENT_BINARY_DIR}/generated/core/version.cppm
)

target_sources(engine
    PRIVATE
        FILE_SET engine_private_modules
        TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES ${ENGINE_PRIVATE_MODULES}
)

# ---------------------------
# Compile shaders, use ${SLANG_EXECUTABLE}
# ---------------------------

# ---------------------------
# Warnings & Errors
# ---------------------------
vulkyrie_set_warnings(engine)

if(MSVC)
    target_compile_options(engine PUBLIC /Zc:preprocessor /EHsc)
endif()
