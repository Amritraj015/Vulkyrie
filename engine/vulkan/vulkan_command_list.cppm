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

        /** @brief Opens the list for recording and resets its statistics to 0. If the list was used before, its pool
         * must have been reset since then. */
        void Begin();
        void End();

        /** @brief Starts drawing into the given images, until `EndRendering`. Each image must be in the layout for its
         * kind of attachment, and have one mip and one layer.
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

        /** @brief Sets the area that the following draws are mapped to. This flips the Y axis, because it points down
         * in Vulkan and up in the rest of the engine.
         * @param rect The area to draw in. Its height must be positive. */
        void SetViewport(const ViewportRect &rect);

        /** @brief Limits the following draws to the pixels inside a rectangle.
         * @param rect The rectangle. Its left and top edges must not be negative. */
        void SetScissor(const ScissorRect &rect);

        /** @brief Sets the pipeline for the following draws or for the following compute work.
         * @param pipeline The pipeline. For drawing, its formats must match the images of `BeginRendering`. */
        void BindPipeline(const VulkanPipeline &pipeline);

        /** @brief Draws with the current pipeline. This is only allowed between `BeginRendering` and `EndRendering`.
         * @param vertexCount The number of vertices per instance.
         * @param instanceCount The number of instances.
         * @param firstVertex The index of the first vertex.
         * @param firstInstance The index of the first instance. */
        void Draw(u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance);

#if VE_PROFILING
        /** @brief Writes a timestamp once the GPU has finished every earlier command. It does nothing if the pool has
         * no timestamps.
         * @param pool The pool to write to. The entry must have been reset since it was last written.
         * @param index The entry to write. */
        void WriteTimestamp(const VulkanTimestampPool &pool, u32 index);
#endif

        /** @brief Groups the commands until `EndLabel` under a name, for tools such as RenderDoc. It does nothing if no
         * such tool was attached when the renderer started, or if `DeviceCreationInfo::EnableDebugNames` and validation
         * are both off.
         * @param name The name to show. */
        void BeginLabel(StaticString name);

        /** @brief Ends the last label that began in this list. */
        void EndLabel();

        /** @brief Records all barriers of a pass with `vkCmdPipelineBarrier2`. Even if this needs several calls, they
         * count as one batch. Without any barriers, it does nothing.
         * @param imageBarriers One barrier per image, for the whole image. If `Before.Layout` is `Undefined`, the old
         * contents are discarded.
         * @param bufferBarriers One barrier per buffer, for the whole buffer. */
        void EmitBarriers(ImageBarriers imageBarriers, BufferBarriers bufferBarriers);

        /** @brief Returns how much was recorded since the last `Begin`. */
        [[nodiscard]] VE_INLINE CommandStatistics Statistics() const noexcept {
            return mStatistics;
        }

    private:
        explicit VulkanCommandList(VulkanContext *context, VkCommandBuffer commandBuffer, enum QueueType queueType);

        CommandStatistics mStatistics{};
        VulkanContext *pContext{ nullptr };
        VkCommandBuffer mVkCommandBufferHandle{ VK_NULL_HANDLE };
        enum QueueType mQueueType { QueueType::Count };
    };

} // namespace Vulkyrie
