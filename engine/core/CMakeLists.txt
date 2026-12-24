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
target_compile_definitions(vulkyrie_core
    PUBLIC
        VE_EXPORTS
        $<$<CONFIG:Debug>:VE_DEBUG>
        VE_LOG_LEVEL=${VE_LOG_LEVEL}
)

if(MSVC)
    target_compile_options(vulkyrie_core PUBLIC /Zc:preprocessor /EHsc)
endif()
