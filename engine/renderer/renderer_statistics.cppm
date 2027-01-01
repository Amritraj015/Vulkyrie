export module vulkyrie.renderer.renderer_statistics;

import vulkyrie.core.types;
import vulkyrie.rhi.rendering_types;
import vulkyrie.renderer.frame_graph.frame_graph_types;

export namespace Vulkyrie {

    /** @brief The frame count and what the last of these frames consisted of. How long it took is in `Profiler`. */
    struct RendererStatistics final {
        /** @brief How many frames were submitted. A skipped frame counts only if it was submitted without its passes; see
         * `Renderer::Render`. */
        u64 FrameIndex{ 0 };

        /** @brief Frame graph statistics. */
        FrameGraphStatistics Graph{};

        /** @brief The GPU memory of the images and buffers that the frame graph created itself, also of those that the frame didn't use. */
        u64 TransientBytes{ 0 };

        /** @brief Command statistics for all the command lists combined. */
        CommandCounts Commands{};
    };

} // namespace Vulkyrie
