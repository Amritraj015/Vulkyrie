vulkyrie_add_library(application ALIAS Application
    PUBLIC_DEPS
        Vulkyrie::Platform
        Vulkyrie::Renderer
        Vulkyrie::RHI
    PRIVATE_DEPS
        Vulkyrie::Jobs
        Vulkyrie::Vulkan
)
