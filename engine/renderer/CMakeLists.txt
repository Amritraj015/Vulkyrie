# spirv-reflect, assimp and stb (stb_image.cpp) have no callers yet.
vulkyrie_add_library(renderer ALIAS Renderer
    PUBLIC_DEPS
        Vulkyrie::Memory
        Vulkyrie::Jobs
        Vulkyrie::RHI
    PRIVATE_DEPS
        unofficial::spirv-reflect
        assimp::assimp
)

target_include_directories(vulkyrie_renderer PRIVATE ${STB_INCLUDE_DIRS})

# Only the files directly in shaders/. Those in its subfolders are for other shaders to import.
file(GLOB VULKYRIE_RENDERER_SHADERS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.slang)
vulkyrie_add_shaders(vulkyrie_renderer SOURCES ${VULKYRIE_RENDERER_SHADERS})
