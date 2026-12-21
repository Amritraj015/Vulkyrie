module;

#include "vulkyrie_macros.h"

export module vulkyrie.renderer.renderer;

import vulkyrie.core.graphics_api;
import vulkyrie.renderer.rhi.capabilities;
import vulkyrie.renderer.rhi.rhi_types;
import vulkyrie.types;
import vulkyrie.core.status_codes;

export namespace Vulkyrie {

    class Renderer {
    public:
        VE_DELETE_MOVE_AND_COPY(Renderer);

        virtual ~Renderer() = default;

        [[nodiscard]] static Scope<Renderer> Create(const GraphicsAPI api, const DeviceCreationInfo &info);

        [[nodiscard]] virtual StatusCode InitializeContext() = 0;
        [[nodiscard]] virtual GraphicsAPI BackendType() const noexcept = 0;
        [[nodiscard]] virtual const DeviceCapabilities &QueryCapabilities() const = 0;

        virtual void OnWindowResize(u32 width, u32 height) = 0;
        virtual void Render() = 0;
        virtual void WaitIdle() = 0;

        [[nodiscard]] virtual bool ContextCreated() const noexcept = 0;
        [[nodiscard]] virtual bool DeviceLost() const noexcept = 0;
        [[nodiscard]] virtual const RendererStatistics &GetStatistics() const noexcept = 0;

    protected:
        Renderer() = default;
    };

} // namespace Vulkyrie
