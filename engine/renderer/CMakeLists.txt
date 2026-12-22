# spirv-reflect, assimp and stb (internal/stb_image.cpp) have no callers yet.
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
