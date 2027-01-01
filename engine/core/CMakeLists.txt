# The engine version, generated as the module `vulkyrie.core.version`.
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/version.cppm.in ${CMAKE_CURRENT_BINARY_DIR}/generated/version.cppm @ONLY)

vulkyrie_add_library(core ALIAS Core
    PUBLIC_DEPS
        Threads::Threads
        glm_module
    EXTRA_MODULES ${CMAKE_CURRENT_BINARY_DIR}/generated/version.cppm
    EXTRA_BASE_DIRS ${CMAKE_CURRENT_BINARY_DIR}/generated
)

# For `#include "vulkyrie_macros.hpp"`.
target_include_directories(vulkyrie_core PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>)

# Every library and consumer gets the same set: these change code in public modules, so all files must agree on them.
# VE_PROFILING has to arrive as 0 or 1, because `#if` reads ON as 0.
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

# The engine's own operator new reads which VE_MEMORY_SCOPE it runs in. GCC assumes that it reads nothing, and leaves such scopes out in Release.
# The option is on glm's module, which every file gets through core. If glm's options differed from ours, CMake would compile glm once more with
# our warnings, and that fails.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(glm_module PUBLIC -fno-assume-sane-operators-new-delete)
endif()
