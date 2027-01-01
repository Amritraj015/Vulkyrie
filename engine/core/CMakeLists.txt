# Generates the module `vulkyrie.core.version`, which contains the version of the engine.
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/version.cppm.in ${CMAKE_CURRENT_BINARY_DIR}/generated/version.cppm @ONLY)

vulkyrie_add_library(core ALIAS Core
    PUBLIC_DEPS
        Threads::Threads
        glm_module
    EXTRA_MODULES ${CMAKE_CURRENT_BINARY_DIR}/generated/version.cppm
    EXTRA_BASE_DIRS ${CMAKE_CURRENT_BINARY_DIR}/generated
)

# This folder contains vulkyrie_macros.hpp.
target_include_directories(vulkyrie_core PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>)

# These definitions change the code of public modules, so every file must be compiled with the same values. They are
# PUBLIC for this reason. VE_PROFILING must be 0 or 1, because `#if` treats ON as 0.
target_compile_definitions(vulkyrie_core
    PUBLIC
        VE_EXPORTS
        $<$<CONFIG:Debug>:VE_DEBUG>
        VE_LOG_LEVEL=${VE_LOG_LEVEL}
        VE_PROFILING=$<BOOL:${VE_PROFILING}>
)

if(MSVC)
    target_compile_options(vulkyrie_core PUBLIC /Zc:preprocessor /EHsc)
endif()

# The engine replaces operator new, and its version reads the current VE_MEMORY_SCOPE. By default, GCC assumes that
# operator new reads no variables of the program, and removes the scopes in Release. This option turns that off.
#
# It is set on the module of glm, which all files get through core. If the options of glm were different from ours,
# CMake would compile glm a second time with our warnings, and that fails.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(glm_module PUBLIC -fno-assume-sane-operators-new-delete)
endif()
