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

    /** @brief A buffer that the frame graph owns for the duration of a frame. It comes from `TransientPool`, like a
     * `FrameGraphTexture`.
     *
     * @tparam B The renderer backend that the buffer is acquired from. */
    template <RendererBackend B> class FrameGraphBuffer final {
    public:
        /** @brief The id of a registered descriptor. `FrameGraphTexture::Descriptor` explains why it isn't the
         * descriptor itself. */
        using Descriptor = TransientBufferID;

        FrameGraphBuffer() = default;

        /** @brief Acquires a buffer from the transient pool.
         * @param descriptor The id of the registered descriptor.
         * @param request When this buffer is in use, and how its last pass uses it. Two buffers with the same
         * descriptor share one allocation if their lifetimes don't overlap.
         * @param placement The position that the graph's aliasing plan gave this buffer. `FrameGraphTexture::Acquire`
         * explains when it is used.
         * @param context The frame context, which provides the pool. */
        void Acquire(const Descriptor &descriptor, const TransientRequest &request, ResourcePlacement placement, const FrameGraphContext<B> &context) {
            if constexpr (B::kHasMemoryAliasing) {
                // TODO: Use the placement. `FrameGraphTexture::Acquire` explains which RHI support is still missing for
                // that.
                VASSERT(!placement.IsAliased, "Byte-offset buffer placement needs RHI heap support that does not exist yet.");
            } else {
                (void)placement;
            }

            const auto acquisition = context.Device.Transients().Acquire(descriptor, request);

            mBuffer = acquisition.Buffer;
            mLastUsage = acquisition.LastUsage;
            mRequiresDiscard = acquisition.RequiresDiscard;
        }

        /** @brief Adds the barrier of this buffer to the barriers of a pass.
         * @param barrier The planned barrier.
         * @param batch The barrier is added to this batch, with the real buffer. */
        void AppendBarrier(const ResourceBarrier &barrier, BarrierBatch<B> &batch) const {
            ResourceUsage before = barrier.Before;

            // This is the first use in this frame, so wait for the last user of the buffer.
            if (ResourceUsage{} == before) {
                before = mLastUsage;
            }

            batch.BufferBarriers.push_back({
                .Buffer = mBuffer,
                .Before = before,
                .After = barrier.After,
            });
        }

        /** @brief Wraps a buffer that the graph doesn't own, so that it can be passed to `FrameGraph::Import`.
         * @param buffer The existing buffer. It must exist until the GPU has finished the frame.
         * @returns The wrapped buffer, which has no registered descriptor. */
        [[nodiscard]] static FrameGraphBuffer Wrap(const typename B::Buffer &buffer) {
            FrameGraphBuffer wrapped;
            wrapped.mBuffer = buffer;
            return wrapped;
        }

        /** @brief Returns how much memory this buffer needs.
         *
         * The driver was already asked when the descriptor was registered, so this only reads an array. The size of a
         * buffer is known from its descriptor, but only the driver knows the alignment and the possible memory types.
         * @param descriptor The id of the registered descriptor.
         * @param device The device, whose registry contains the answer. */
        [[nodiscard]] static ResourceMemoryRequirements GetMemoryRequirements(const Descriptor &descriptor, const Device<B> &device) {
            return device.GetTransientRegistry().Requirements(descriptor);
        }

        /** @brief Returns the backend's buffer. It is empty until the graph has acquired it. */
        [[nodiscard]] VE_INLINE const typename B::Buffer &Buffer() const noexcept {
            return mBuffer;
        }

        /** @brief Returns whether the buffer contains old data, either from another buffer or from an earlier frame.
         * This is only false if the pool has just created the buffer. A pass that overwrites the whole buffer can
         * ignore it, but a pass that adds to the existing data can't. For an imported buffer, this is always true,
         * because only its `ImportState` tells what it contains. */
        [[nodiscard]] VE_INLINE bool RequiresDiscard() const noexcept {
            return mRequiresDiscard;
        }

    private:
        typename B::Buffer mBuffer{};
        ResourceUsage mLastUsage{};
        bool mRequiresDiscard{ true };
    };

} // namespace Vulkyrie
