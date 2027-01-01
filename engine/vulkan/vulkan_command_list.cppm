module;

#include "vulkyrie_macros.hpp"

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_command_list;

import std;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.rhi.barrier_types;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.rendering_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.viewport_types;
import :internal.vulkan_timestamp_pool;
import :internal.vulkan_types;

namespace Vulkyrie {

    class VulkanContext;

    class VulkanCommandList {
        using ImageBarriers = std::span<const ImageBarrier<VulkanImage>>;
        using BufferBarriers = std::span<const BufferBarrier<VulkanBuffer>>;

    public:
        VulkanCommandList() = default;

        VE_DELETE_COPY(VulkanCommandList);

        VE_DEFAULT_MOVE(VulkanCommandList);

        ~VulkanCommandList() = default;

        [[nodiscard]] static std::expected<VulkanCommandList, StatusCode> Create(VulkanContext *context, VkCommandPool pool, enum QueueType queueType);

        /** @brief Opens the list for recording and sets its counts to 0. If it was used before, its pool must have been reset since. */
        void Begin();
        void End();

        /** @brief Sends the draws until `EndRendering` to these images. Each must be in the layout of its kind of attachment, and have one
         * mip and one layer.
         * @param info The images. */
        void BeginRendering(const RenderingInfo<VulkanImage> &info);

        /** @brief Ends what `BeginRendering` started. */
        void EndRendering();

        [[nodiscard]] VE_INLINE VkCommandBuffer Handle() const noexcept {
            return mVkCommandBufferHandle;
        }

        [[nodiscard]] VE_INLINE Vulkyrie::QueueType QueueType() const noexcept {
            return mQueueType;
        }

        /** @brief Sets where the next draws land in the image. Flips Y: it points down in Vulkan, and up in the rest of the engine.
         * @param rect The area to draw in. Its height must be positive. */
        void SetViewport(const ViewportRect &rect);

        /** @brief Sets the only pixels that the next draws may change.
         * @param rect The area, whose left and top edges must not be negative. */
        void SetScissor(const ScissorRect &rect);

        /** @brief Makes the next draws, or the next compute work, use a pipeline.
         * @param pipeline The pipeline. For drawing, its formats must match the images of `BeginRendering`. */
        void BindPipeline(const VulkanPipeline &pipeline);

        /** @brief Draws with the bound pipeline. Only between `BeginRendering` and `EndRendering`.
         * @param vertexCount How many vertices to draw, per instance.
         * @param instanceCount How many instances to draw.
         * @param firstVertex The number of the first vertex.
         * @param firstInstance The number of the first instance. */
        void Draw(u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance);

#if VE_PROFILING
        /** @brief Stores the time at which the GPU has finished every command before this one. Does nothing if the pool has no times.
         * @param pool Where to store it. Must have been reset since this entry was last written.
         * @param index Which entry to write. */
        void WriteTimestamp(const VulkanTimestampPool &pool, u32 index);
#endif

        /** @brief Groups the commands until `EndLabel` under a name, for tools such as RenderDoc. Does nothing if no tool that reads labels was
         * attached when the renderer started, or if both `DeviceCreationInfo::EnableDebugNames` and validation are off.
         * @param name The name to show. */
        void BeginLabel(StaticString name);

        /** @brief Ends the last label that began in this list. */
        void EndLabel();

        /** @brief Emits one pass's barriers as `vkCmdPipelineBarrier2`. However many calls that takes, they count as one batch. Without barriers,
         * it does nothing.
         * @param imageBarriers One per image, for the whole image. If `Before.Layout` is `Undefined`, its old contents are lost.
         * @param bufferBarriers One per buffer, for the whole buffer. */
        void EmitBarriers(ImageBarriers imageBarriers, BufferBarriers bufferBarriers);

        /** @brief Returns how much was recorded since the last `Begin`. */
        [[nodiscard]] VE_INLINE CommandCounts Counts() const noexcept {
            return mCounts;
        }

    private:
        explicit VulkanCommandList(VulkanContext *context, VkCommandBuffer commandBuffer, enum QueueType queueType);

        CommandCounts mCounts{};
        VulkanContext *pContext{ nullptr };
        VkCommandBuffer mVkCommandBufferHandle{ VK_NULL_HANDLE };
        enum QueueType mQueueType { QueueType::Count };
    };

} // namespace Vulkyrie
