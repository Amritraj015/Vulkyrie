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

    /** @brief What happened to one frame. */
    enum class FrameResult : u8 {
        /** @brief The frame was drawn and submitted. */
        Rendered,

        /** @brief The frame couldn't be drawn, for example because the window is hidden or was just resized. Try again soon. */
        Skipped,

        /** @brief The GPU can't be used any more. Save and stop. */
        DeviceLost,
    };

    /** @brief Draws the application's frames. The only interface between the application and a graphics API such as Vulkan.
     *
     * Call `InitializeContext` first, and call everything from the thread that did. */
    class Renderer {
    public:
        VE_DELETE_MOVE_AND_COPY(Renderer);

        /** @brief Waits for the GPU to finish, then destroys everything the renderer created. */
        virtual ~Renderer() = default;

        /** @brief Selects a GPU and creates everything needed to draw. Call it once. A hidden window isn't an error.
         * @returns `Successful`, or the status code of the first step that failed, after which the renderer can only be destroyed. */
        [[nodiscard]] virtual StatusCode InitializeContext() = 0;

        /** @brief Returns the graphics API that this renderer uses. */
        [[nodiscard]] virtual GraphicsAPI BackendType() const noexcept = 0;

        /** @brief Returns what the selected GPU supports. */
        [[nodiscard]] virtual const DeviceCapabilities &QueryCapabilities() const = 0;

        /** @brief Makes the next frame use the window's new size.
         * @param extents The size in pixels. 0x0 while the window is hidden. */
        virtual void OnFrameBufferResized(Extent2D extents) noexcept = 0;

        /** @brief Turns VSync on or off from the next frame on.
         * @param enable True to wait for the display's refresh when presenting. */
        virtual void SetVSync(bool enable) noexcept = 0;

        /** @brief Draws one frame and shows it in the window, if there is one. Waits if the GPU is too many frames behind.
         * @returns What happened to the frame. */
        virtual FrameResult Render() = 0;

        /** @brief Blocks until the GPU has finished all its work. Too slow to call every frame. */
        virtual void WaitIdle() = 0;

        /** @brief Returns whether the GPU is ready to use. `InitializeContext` can still have failed after that point. */
        [[nodiscard]] virtual bool ContextCreated() const noexcept = 0;

        /** @brief Returns whether rendering has stopped for good, because the GPU was lost or work for it failed. */
        [[nodiscard]] virtual bool DeviceLost() const noexcept = 0;

        /** @brief Returns the frame count and what the last frame consisted of. Only `FrameIndex` is filled in so far. */
        [[nodiscard]] virtual const RendererStatistics &GetStatistics() const noexcept = 0;

    protected:
        /** @brief Only for derived classes. `CreateRenderer` creates the one for the chosen graphics API. */
        Renderer() = default;
    };

} // namespace Vulkyrie
