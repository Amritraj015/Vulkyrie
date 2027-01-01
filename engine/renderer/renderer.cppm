module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.renderer;

import vulkyrie.core.graphics_api;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.core.status_codes;
import vulkyrie.rhi.capabilities;
import vulkyrie.renderer.renderer_statistics;

export namespace Vulkyrie {

    /** @brief The result of a frame. */
    enum class FrameResult : u8 {
        /** @brief The frame was drawn and submitted. */
        Rendered,

        /** @brief The frame couldn't be drawn, for example because the window is hidden or was just resized. Try again
         * shortly. */
        Skipped,

        /** @brief The GPU can't be used anymore. Save everything and stop. */
        DeviceLost,
    };

    /** @brief Draws the frames of the application. This is the only interface between the application and a graphics
     * API such as Vulkan.
     *
     * Call `InitializeContext` first. All other functions must then be called from the same thread. */
    class Renderer {
    public:
        VE_DELETE_MOVE_AND_COPY(Renderer);

        /** @brief Waits for the GPU to finish, then destroys everything the renderer created. */
        virtual ~Renderer() = default;

        /** @brief Selects a GPU and creates everything that is needed to draw. Call it once. It also succeeds if the
         * window is hidden.
         * @returns `Successful`, or the status code of the first step that failed. After a failure, the renderer can
         * only be destroyed. */
        [[nodiscard]] virtual StatusCode InitializeContext() = 0;

        /** @brief Returns the graphics API that this renderer uses. */
        [[nodiscard]] virtual GraphicsAPI BackendType() const noexcept = 0;

        /** @brief Returns what the selected GPU supports. */
        [[nodiscard]] virtual const DeviceCapabilities &QueryCapabilities() const = 0;

        /** @brief Uses the new size of the window, starting with the next frame.
         * @param extents The size in pixels. It is 0x0 while the window is hidden. */
        virtual void OnFrameBufferResized(Extent2D extents) noexcept = 0;

        /** @brief Turns VSync on or off, starting with the next frame.
         * @param enable True to wait for the refresh of the display when presenting. */
        virtual void SetVSync(bool enable) noexcept = 0;

        /** @brief Draws one frame and shows it in the window, if there is one. If the GPU is too many frames behind,
         * this waits for it.
         * @returns The result of the frame. */
        virtual FrameResult Render() = 0;

        /** @brief Blocks until the GPU has finished all its work. This is too slow to call in every frame. */
        virtual void WaitIdle() = 0;

        /** @brief Returns whether the GPU is ready to use. `InitializeContext` may still fail after that point. */
        [[nodiscard]] virtual bool ContextCreated() const noexcept = 0;

        /** @brief Returns whether rendering has stopped for good, either because the GPU was lost or because its work
         * failed. */
        [[nodiscard]] virtual bool DeviceLost() const noexcept = 0;

        /** @brief Returns the number of frames and the statistics of the last one. All values are 0 before the first
         * frame. */
        [[nodiscard]] virtual const RendererStatistics &GetStatistics() const noexcept = 0;

    protected:
        /** @brief Only derived classes can use this. `CreateRenderer` creates the renderer for the chosen graphics API.
         */
        Renderer() = default;
    };

} // namespace Vulkyrie
