# ---------------------------
# Sources
# ---------------------------
file(GLOB_RECURSE ENGINE_SOURCES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

add_library(engine STATIC ${ENGINE_SOURCES})

# ---------------------------
# C++ Standard
# ---------------------------
target_compile_features(engine PUBLIC cxx_std_26)

# ---------------------------
# Engine Version Constants (Generated)
# ---------------------------
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/include/version.h.in
    ${CMAKE_CURRENT_BINARY_DIR}/generated/vulkyrie_version.h
    @ONLY
)

# ---------------------------
# Include Paths
# ---------------------------
target_include_directories(engine
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_BINARY_DIR}/generated
        # ${Stb_INCLUDE_DIR}
        ${STB_INCLUDE_DIRS} # Defined in Dependencies.cmake in the root directory.
)

# ---------------------------
# Dependencies
# ---------------------------
target_link_libraries(engine
    PUBLIC
        Threads::Threads
        glfw
        glad::glad
        volk::volk
        volk::volk_headers
        GPUOpen::VulkanMemoryAllocator
        unofficial::spirv-reflect
        glm::glm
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
        VK_NO_PROTOTYPES
        GLM_ENABLE_EXPERIMENTAL
        GLFW_INCLUDE_NONE
)

# ---------------------------
# Modules
# ---------------------------
file(GLOB_RECURSE ENGINE_PUBLIC_MODULES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/*.cppm)
file(GLOB_RECURSE ENGINE_PRIVATE_MODULES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cppm)

# Private modules the tests import directly, so they go in the public set.
set(ENGINE_TEST_VISIBLE_MODULES_REGEX "/src/core/(jobs/job_queue|log_formatting)\\.cppm$")
set(ENGINE_TEST_VISIBLE_MODULES ${ENGINE_PRIVATE_MODULES})
list(FILTER ENGINE_TEST_VISIBLE_MODULES INCLUDE REGEX ${ENGINE_TEST_VISIBLE_MODULES_REGEX})
list(FILTER ENGINE_PRIVATE_MODULES EXCLUDE REGEX ${ENGINE_TEST_VISIBLE_MODULES_REGEX})

# Each set only when non-empty: CMake builds the engine's modules again for each importing target, and generation fails
# when that copy has no sources.
if(ENGINE_PUBLIC_MODULES OR ENGINE_TEST_VISIBLE_MODULES)
    target_sources(engine
        PUBLIC
            FILE_SET CXX_MODULES
            BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src
            FILES ${ENGINE_PUBLIC_MODULES} ${ENGINE_TEST_VISIBLE_MODULES}
    )
endif()

if(ENGINE_PRIVATE_MODULES)
    target_sources(engine
        PRIVATE
            FILE_SET engine_private_modules
            TYPE CXX_MODULES
            BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/src
            FILES ${ENGINE_PRIVATE_MODULES}
    )
endif()

# ---------------------------
# Precompiled Headers
# ---------------------------
vulkyrie_use_prelude(engine)

# Its VMA_IMPLEMENTATION define must reach the VMA header, which the prelude has already included.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/src/renderer/vulkan/vulkan_memory_allocator_impl.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

# ---------------------------
# Compile shaders, use ${SLANG_EXECUTABLE}
# ---------------------------

# ---------------------------
# Warnings & Errors (Propagate)
# ---------------------------
if (MSVC)
    target_compile_options(engine
       PRIVATE 
            /W4
            /WX
       PUBLIC
            /Zc:preprocessor
            /EHsc
    )
else()
    target_compile_options(engine
        PRIVATE
            -Wall
            -Wextra
            -Wconversion 
            -Wsign-conversion 
            -Wpedantic
            -Werror
            # CMake recompiles each module interface for every importing target and passes Clang an unused -c.
            $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-unused-command-line-argument>
    )
endif()
