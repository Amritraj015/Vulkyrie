module;

#include "vulkyrie_macros.h"

#include <utility>

module vulkyrie.renderer.renderer;

import vulkyrie.core.logger;
import vulkyrie.types;
import vulkyrie.core.graphics_api;
import vulkyrie.core.types.static_string;
import vulkyrie.renderer.rhi.rhi_types;

namespace Vulkyrie {

    extern Scope<Renderer> CreateVulkanRenderer(const DeviceCreationInfo &);
    extern Scope<Renderer> CreateOpenGLRenderer(const DeviceCreationInfo &);

    Scope<Renderer> Renderer::Create(const GraphicsAPI api, const DeviceCreationInfo &info) {
        switch (api) {
            case GraphicsAPI::Vulkan:
                return CreateVulkanRenderer(info);
            case GraphicsAPI::OpenGL:
                return CreateOpenGLRenderer(info);
            default:
                VASSERT(false, "Invalid Renderer Type");
        };

        std::unreachable();
    }

} // namespace Vulkyrie
