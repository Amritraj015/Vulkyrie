vulkyrie_add_library(open_gl ALIAS OpenGL
    PUBLIC_DEPS
        Vulkyrie::RHI
        Vulkyrie::Renderer
    PRIVATE_DEPS
        glad::glad
        vulkyrie_glfw
)
