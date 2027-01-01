export module vulkyrie.renderer.frame_graph.frame_graph:frame_graph_context;

import std;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.frame_context;
import vulkyrie.rhi.barrier_types;
import vulkyrie.jobs.job;

export namespace Vulkyrie {

    // This declaration is enough, because only a reference is stored below. Importing the partition would create a
    // cycle: frame_graph_resources -> resource_entry -> frame_graph_concepts -> this partition.
    template <RendererBackend B> class FrameGraphResources;

    /** @brief Everything that is needed to acquire a frame graph resource: the device, which owns the transient pool,
     * and the frame that the resources belong to.
     *
     * It deliberately contains no command list, because acquiring a resource must not record any commands. Only passes
     * do that, and they receive a `FrameGraphPassContext`. Both structs contain references, so they can't be
     * default-constructed, and a resource type never receives an empty context.
     *
     * @tparam B The renderer backend. */
    template <RendererBackend B> struct FrameGraphContext final {
    public:
        /** @brief The device, which owns the transient pool. */
        Vulkyrie::Device<B> &Device;

        /** @brief The frame in flight that the graph is recorded into. */
        Vulkyrie::FrameContext<B> &Frame;
    };

    /** @brief What the execute function of a pass receives: the device, the declared resources and the command list.
     *
     * With `RecordParallel`, several of these exist at the same time, each with its own command list. If a pass needs
     * separate memory for each thread, use `JobSystem::CurrentWorkerIndex()` as the index.
     *
     * @tparam B The renderer backend. */
    template <RendererBackend B> struct FrameGraphPassContext final {
    public:
        /** @brief The device, which provides the caches and the capabilities during recording. */
        Vulkyrie::Device<B> &Device;

        /** @brief Returns the resources behind the handles in the pass data. It is const, so a pass can use a resource
         * but can't change its lifetime. */
        const FrameGraphResources<B> &Resources;

        /** @brief The command list that this pass records into. It belongs to the frame and not to the pass. */
        typename B::CommandList &Commands;
    };

    /** @brief The barriers of one pass, for real images and buffers. The same object is used for one pass after
     * another, because an emptied list keeps its memory. It is aligned to prevent false sharing, because threads that
     * record at the same time use neighboring elements of an array.
     * @tparam B The renderer backend. */
    template <typename B> struct alignas(VE_CACHE_LINE_SIZE) BarrierBatch final {
        std::vector<ImageBarrier<typename B::Image>> ImageBarriers{};
        std::vector<BufferBarrier<typename B::Buffer>> BufferBarriers{};

        BarrierBatch() {
            ImageBarriers.reserve(32);
            BufferBarriers.reserve(32);
        }
    };

} // namespace Vulkyrie
