vulkyrie_add_library(application ALIAS Application
    PUBLIC_DEPS
        Vulkyrie::Platform
        Vulkyrie::Renderer
    PRIVATE_DEPS
        Vulkyrie::Jobs
        Vulkyrie::RHI
        Vulkyrie::Vulkan
)
