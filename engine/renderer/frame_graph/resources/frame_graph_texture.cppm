module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.frame_graph.resources.frame_graph_texture;

import vulkyrie.core.logger;
import vulkyrie.renderer.frame_graph.frame_graph;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.formats;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.renderer.common.resource_lifetime;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.rhi.memory_types;

export namespace Vulkyrie {

    /** @brief A texture that the frame graph owns for the duration of a frame. It comes from `TransientPool`.
     *
     * The pool provides an existing `B::Image` and takes it back in `ResetFrame`, so no GPU resource is created or
     * destroyed in every frame. Two textures with the same descriptor use the same image if their lifetimes don't
     * overlap.
     *
     * @tparam B The renderer backend that the image is acquired from. */
    template <RendererBackend B> class FrameGraphTexture final {
    public:
        /** @brief The id of a registered descriptor, which is used to declare a texture.
         *
         * It is an id instead of a `TextureDescriptor`, so that finding the memory requirements and an image in the
         * pool only needs an array index, without any hashing. If a pass needs the extent,
         * `Device::GetTransientRegistry().Descriptor(id)` returns the descriptor. */
        using Descriptor = TransientTextureID;

        FrameGraphTexture() = default;

        /** @brief Acquires an image from the transient pool.
         * @param descriptor The id of the registered descriptor.
         * @param request When this texture is in use, and how its last pass uses it. Two textures with the same
         * descriptor share one image if their lifetimes don't overlap.
         * @param placement The position that the graph's aliasing plan gave this texture. It is only set if the backend
         * can bind two resources to the same memory.
         * @param context The frame context, which provides the pool. */
        void Acquire(const Descriptor &descriptor, const TransientRequest &request, ResourcePlacement placement, const FrameGraphContext<B> &context) {
            if constexpr (B::kHasMemoryAliasing) {
                // TODO: Bind the image into heap `placement.BlockIndex` at `placement.Offset`, once the RHI supports
                // heaps (HeapDescriptor in rhi/memory_types.cppm is still commented out). Until then, the offset can't
                // be used, and the pool can only use whole images again.
                VASSERT(!placement.IsAliased, "Byte-offset texture placement needs RHI heap support that does not exist yet.");
            } else {
                (void)placement;
            }

            const auto acquisition = context.Device.Transients().Acquire(descriptor, request);

            mImage = acquisition.Image;
            mLastUsage = acquisition.LastUsage;
            mRequiresDiscard = acquisition.RequiresDiscard;
        }

        /** @brief Adds the barrier of this texture to the barriers of a pass.
         * @param barrier The planned barrier.
         * @param batch The barrier is added to this batch, with the real image. */
        void AppendBarrier(const ResourceBarrier &barrier, BarrierBatch<B> &batch) const {
            ResourceUsage before = barrier.Before;

            // This is the first use in this frame, so wait for the last user of the image and discard its old contents.
            if (ResourceUsage{} == before) {
                before = mLastUsage;
                before.Layout = ImageLayout::Undefined;
            }

            batch.ImageBarriers.push_back({
                .Image = mImage,
                .Before = before,
                .After = barrier.After,
            });
        }

        /** @brief Wraps an image that the graph doesn't own, so that it can be passed to `FrameGraph::Import`.
         * @param image The existing image. It must exist until the GPU has finished the frame.
         * @returns The wrapped texture, which has no registered descriptor. */
        [[nodiscard]] static FrameGraphTexture Wrap(const typename B::Image &image) {
            FrameGraphTexture wrapped;
            wrapped.mImage = image;
            return wrapped;
        }

        /** @brief Returns how much memory this texture needs.
         *
         * The driver was already asked when the descriptor was registered, so this only reads an array. Adding up the
         * sizes of the mips instead would give a result that is 20 to 50% too small on real hardware, because it
         * ignores the padding of optimal tiling, the packing of the mip tail and the alignment. The aliasing plan would
         * then let two resources overlap.
         * @param descriptor The id of the registered descriptor.
         * @param device The device, whose registry contains the answer. */
        [[nodiscard]] static ResourceMemoryRequirements GetMemoryRequirements(const Descriptor &descriptor, const Device<B> &device) {
            return device.GetTransientRegistry().Requirements(descriptor);
        }

        /** @brief Returns the backend's image. It is empty until the graph has acquired it. */
        [[nodiscard]] VE_INLINE const typename B::Image &Image() const noexcept {
            return mImage;
        }

        /** @brief Returns whether the image contains old pixels, either from another texture or from an earlier frame.
         * This is only false if the pool has just created the image. A pass that overwrites the whole texture can
         * ignore it, but a pass that blends into it can't. For an imported image, this is always true, because only its
         * `ImportState` tells what it contains. */
        [[nodiscard]] VE_INLINE bool RequiresDiscard() const noexcept {
            return mRequiresDiscard;
        }

    private:
        typename B::Image mImage{};
        ResourceUsage mLastUsage{};
        bool mRequiresDiscard{ true };
    };

} // namespace Vulkyrie
