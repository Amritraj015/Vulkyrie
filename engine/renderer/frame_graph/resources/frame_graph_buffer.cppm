module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.frame_graph.resources.frame_graph_buffer;

import vulkyrie.core.logger;
import vulkyrie.renderer.frame_graph.frame_graph;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.renderer.common.resource_lifetime;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.rhi.barrier_types;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.rhi.memory_types;

export namespace Vulkyrie {

    /** @brief A buffer the frame graph owns for the duration of a frame, backed by `TransientPool`. The buffer
     * counterpart of `FrameGraphTexture`.
     *
     * @tparam B The renderer backend the buffer is acquired from. */
    template <RendererBackend B> class FrameGraphBuffer final {
    public:
        /** @brief A registered descriptor's id rather than the descriptor; see `FrameGraphTexture::Descriptor`. */
        using Descriptor = TransientBufferID;

        FrameGraphBuffer() = default;

        /** @brief Takes a buffer from the frame's transient pool.
         * @param descriptor The registered descriptor; the pool keys its buckets on its id.
         * @param request When this buffer is used and how it's left, passed on to the pool. Two buffers with the same
         * descriptor and disjoint lifetimes share one allocation.
         * @param placement Where the graph's byte-packing plan put this buffer; see `FrameGraphTexture::Acquire`.
         * @param context The frame context, for reaching the pool. */
        void Acquire(const Descriptor &descriptor, const TransientRequest &request, ResourcePlacement placement, const FrameGraphContext<B> &context) {
            if constexpr (B::kHasMemoryAliasing) {
                // TODO: see FrameGraphTexture::Acquire - suballocating from a heap needs RHI support that does not
                // exist yet.
                VASSERT(!placement.IsAliased, "Byte-offset buffer placement needs RHI heap support that does not exist yet.");
            } else {
                (void)placement;
            }

            const auto acquisition = context.Device.Transients().Acquire(descriptor, request);

            mBuffer = acquisition.Buffer;
            mLastUsage = acquisition.LastUsage;
            mRequiresDiscard = acquisition.RequiresDiscard;
        }

        /** @brief Adds this buffer's barrier to the pass's batch.
         * @param barrier The planned barrier.
         * @param batch Receives it, naming the real buffer. */
        void AppendBarrier(const ResourceBarrier &barrier, BarrierBatch<B> &batch) const {
            ResourceUsage before = barrier.Before;

            // The first use in this frame: wait for whoever had the buffer last.
            if (ResourceUsage{} == before) {
                before = mLastUsage;
            }

            batch.BufferBarriers.push_back({
                .Buffer = mBuffer,
                .Before = before,
                .After = barrier.After,
            });
        }

        /** @brief Makes one from a buffer that the graph doesn't own, for `FrameGraph::Import`.
         * @param buffer The existing buffer. It must exist until the GPU has finished the frame.
         * @returns The buffer, which has no registered descriptor. */
        [[nodiscard]] static FrameGraphBuffer Wrap(const typename B::Buffer &buffer) {
            FrameGraphBuffer wrapped;
            wrapped.mBuffer = buffer;
            return wrapped;
        }

        /** @brief Reports the storage this buffer needs, as the driver reports it.
         *
         * An array read: the backend was asked once, when the descriptor was registered. A buffer's size is its
         * descriptor's size, but its alignment and the memory types that can back it are the allocator's answer,
         * not a constant this type can assume.
         * @param descriptor The registered descriptor to size.
         * @param device The device holding the registry that has the answer. */
        [[nodiscard]] static ResourceMemoryRequirements GetMemoryRequirements(const Descriptor &descriptor, const Device<B> &device) {
            return device.GetTransientRegistry().Requirements(descriptor);
        }

        /** @brief Returns the underlying backend buffer. Empty until the graph acquires it. */
        [[nodiscard]] VE_INLINE const typename B::Buffer &Buffer() const noexcept {
            return mBuffer;
        }

        /** @brief Whether the buffer holds old data: another buffer's, or its own from an earlier frame. False only if the pool
         * just created it. A pass that fully overwrites it can ignore this; one that accumulates into it must not.
         * Always true for a wrapped buffer, because only its `ImportState` says what it holds. */
        [[nodiscard]] VE_INLINE bool RequiresDiscard() const noexcept {
            return mRequiresDiscard;
        }

    private:
        typename B::Buffer mBuffer{};
        ResourceUsage mLastUsage{};
        bool mRequiresDiscard{ true };
    };

} // namespace Vulkyrie
