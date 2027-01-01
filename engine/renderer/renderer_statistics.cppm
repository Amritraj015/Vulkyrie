export module vulkyrie.renderer.renderer_statistics;

import vulkyrie.core.types;
import vulkyrie.rhi.rendering_types;
import vulkyrie.renderer.frame_graph.frame_graph_types;

export namespace Vulkyrie {

    /** @brief The number of frames, and what the last one consisted of. `Profiler` provides how long it took. */
    struct RendererStatistics final {
        /** @brief How many frames were submitted. A skipped frame only counts if it was submitted without its passes,
         * which `Renderer::Render` explains. */
        u64 FrameIndex{ 0 };

        /** @brief The frame graph statistics. */
        FrameGraphStatistics Graph{};

        /** @brief The GPU memory of the images and buffers that the frame graph created, including those that the last
         * frame didn't use. */
        u64 TransientBytes{ 0 };

        /** @brief The command statistics of all command lists together. */
        CommandStatistics Commands{};
    };

} // namespace Vulkyrie
