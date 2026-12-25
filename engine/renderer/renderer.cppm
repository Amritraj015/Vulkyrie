module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.renderer;

import vulkyrie.core.graphics_api;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.core.status_codes;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.rhi_types;

export namespace Vulkyrie {

    enum class FrameResult : u8 { Rendered, Skipped, DeviceLost };

    class Renderer {
    public:
        VE_DELETE_MOVE_AND_COPY(Renderer);

        virtual ~Renderer() = default;

        [[nodiscard]] virtual StatusCode InitializeContext() = 0;
        [[nodiscard]] virtual GraphicsAPI BackendType() const noexcept = 0;
        [[nodiscard]] virtual const DeviceCapabilities &QueryCapabilities() const = 0;

        virtual bool OnFrameBufferResized(Extent2D extents) = 0;
        virtual FrameResult Render() = 0;
        virtual void WaitIdle() = 0;

        [[nodiscard]] virtual bool ContextCreated() const noexcept = 0;
        [[nodiscard]] virtual bool DeviceLost() const noexcept = 0;
        [[nodiscard]] virtual const RendererStatistics &GetStatistics() const noexcept = 0;

    protected:
        Renderer() = default;
    };

} // namespace Vulkyrie
