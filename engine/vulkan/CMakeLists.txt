vulkyrie_add_library(vulkan ALIAS Vulkan
    PUBLIC_DEPS
        Vulkyrie::RHI
        Vulkyrie::Renderer
    PRIVATE_DEPS
        Vulkyrie::Memory
        vulkyrie_vulkan_sdk
        vulkyrie_glfw
)

# For `#include "vulkan_macros.h"`.
target_include_directories(vulkyrie_vulkan PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/internal)
