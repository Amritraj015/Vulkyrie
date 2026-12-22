# ------------------------------------------------
# Third-party dependencies (vcpkg provided ports)
# ------------------------------------------------
find_package(Threads REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_package(glad CONFIG REQUIRED)
find_package(volk CONFIG REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)
find_package(unofficial-spirv-reflect CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_path(GLM_MODULE_DIR "glm/glm.cppm" REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(assimp CONFIG REQUIRED)
find_package(OpenAL CONFIG REQUIRED)
# find_package(slang CONFIG REQUIRED)

# STB Image header path.
find_path(STB_INCLUDE_DIRS "stb_image.h")
# find_package(Stb REQUIRED)

# Catch2 (test framework, and the harness the benchmarks are written against)
if(VULKYRIE_BUILD_TESTS OR VULKYRIE_BUILD_BENCHMARKS)
    find_package(Catch2 CONFIG REQUIRED)
endif()

# glm's own module, `import glm;`. Nothing in the project includes a glm header: a module that includes glm while
# importing another that does merges the two copies, which cost 15-30 s per file.
add_library(glm_module STATIC)
target_sources(glm_module
    PUBLIC
        FILE_SET CXX_MODULES
        BASE_DIRS ${GLM_MODULE_DIR}
        FILES ${GLM_MODULE_DIR}/glm/glm.cppm
)
target_link_libraries(glm_module PUBLIC glm::glm)
# The inline namespaces export the gtc and gtx extensions (`length2`, `to_string`) as `glm::` rather than
# `glm::gtx::`, as glm's headers declare them.
target_compile_definitions(glm_module
    PUBLIC
        GLM_ENABLE_EXPERIMENTAL
        GLM_GTC_INLINE_NAMESPACE
        GLM_GTX_INLINE_NAMESPACE
)

# GLFW without the OpenGL or Vulkan header it otherwise includes, which must not come before glad or volk.
add_library(vulkyrie_glfw INTERFACE)
target_link_libraries(vulkyrie_glfw INTERFACE glfw)
target_compile_definitions(vulkyrie_glfw INTERFACE GLFW_INCLUDE_NONE)

# volk and VMA. volk loads every Vulkan function at run time, so no file may declare the Vulkan prototypes.
add_library(vulkyrie_vulkan_sdk INTERFACE)
target_link_libraries(vulkyrie_vulkan_sdk
    INTERFACE
        volk::volk
        volk::volk_headers
        GPUOpen::VulkanMemoryAllocator
)
target_compile_definitions(vulkyrie_vulkan_sdk INTERFACE VK_NO_PROTOTYPES)
