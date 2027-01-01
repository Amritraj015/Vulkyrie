export module vulkyrie.renderer.renderer_statistics;

import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief The frame count and what the last frame consisted of. Only `FrameIndex` is filled in so far. How long it took is in `Profiler`. */
    struct RendererStatistics {
        /** @brief How many frames were submitted. A skipped frame counts only if it was submitted without its passes; see
         * `Renderer::Render`. */
        u64 FrameIndex{ 0 };

        /** @brief The most GPU memory the frame graph's own resources took at once. */
        u64 TransientBytesPeak{ 0 };

        /** @brief How many passes were added to the frame graph. */
        u32 PassesDeclared{ 0 };

        /** @brief How many of them were left out, because nothing used their results. */
        u32 PassesCulled{ 0 };

        /** @brief How many times barriers were recorded. One batch can hold many. */
        u32 BarrierBatches{ 0 };

        /** @brief How many draw commands were recorded. */
        u32 DrawCalls{ 0 };

        /** @brief How many times a pipeline was bound. */
        u32 PipelineBinds{ 0 };

        /** @brief Whether the frame graph reused the plan of an earlier frame. */
        bool PlanCacheHit{ false };
    };

} // namespace Vulkyrie
