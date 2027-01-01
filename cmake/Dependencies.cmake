# ------------------------------------------------
# Third-party dependencies (vcpkg provided ports)
# ------------------------------------------------
find_package(Threads REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_package(volk CONFIG REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)
find_package(unofficial-spirv-reflect CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_path(GLM_MODULE_DIR "glm/glm.cppm" REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(assimp CONFIG REQUIRED)
find_package(OpenAL CONFIG REQUIRED)
find_package(slang CONFIG REQUIRED)

# STB Image header path.
find_path(STB_INCLUDE_DIRS "stb_image.h")
# find_package(Stb REQUIRED)

# Catch2, which the tests and the benchmarks use.
if(VULKYRIE_BUILD_TESTS OR VULKYRIE_BUILD_BENCHMARKS)
    find_package(Catch2 CONFIG REQUIRED)
endif()

# Builds glm as a module, for `import glm;`. No file of this project may include a glm header. If a module includes glm
# and imports another module that also includes it, the compiler has to merge both copies, which takes 15 to 30 seconds
# per file.
add_library(glm_module STATIC)
target_sources(glm_module
    PUBLIC
        FILE_SET CXX_MODULES
        BASE_DIRS ${GLM_MODULE_DIR}
        FILES ${GLM_MODULE_DIR}/glm/glm.cppm
)
target_link_libraries(glm_module PUBLIC glm::glm)
# With inline namespaces, the functions of the gtc and gtx extensions are in `glm::`, such as `glm::length2`. glm's
# headers declare them there too. Without these definitions, the module exports them in `glm::gtc::` and `glm::gtx::`.
target_compile_definitions(glm_module
    PUBLIC
        GLM_ENABLE_EXPERIMENTAL
        GLM_GTC_INLINE_NAMESPACE
        GLM_GTX_INLINE_NAMESPACE
)

# GLFW includes the Vulkan header by default. That must not happen before volk is included, so turn it off.
add_library(vulkyrie_glfw INTERFACE)
target_link_libraries(vulkyrie_glfw INTERFACE glfw)
target_compile_definitions(vulkyrie_glfw INTERFACE GLFW_INCLUDE_NONE)

# volk and the Vulkan Memory Allocator (VMA). volk loads all Vulkan functions at run time and declares them itself, so
# the Vulkan headers must not declare them (VK_NO_PROTOTYPES).
add_library(vulkyrie_vulkan_sdk INTERFACE)
target_link_libraries(vulkyrie_vulkan_sdk
    INTERFACE
        volk::volk
        volk::volk_headers
        GPUOpen::VulkanMemoryAllocator
)
target_compile_definitions(vulkyrie_vulkan_sdk INTERFACE VK_NO_PROTOTYPES)
