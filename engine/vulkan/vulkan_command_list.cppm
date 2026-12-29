module;

#include "vulkyrie_macros.hpp"

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_command_list;

import std;
import vulkyrie.core.status_codes;
import vulkyrie.rhi.barrier_types;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.viewport_types;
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

        void Begin();
        void End();

        [[nodiscard]] VE_INLINE VkCommandBuffer Handle() const noexcept {
            return mVkCommandBufferHandle;
        }

        [[nodiscard]] VE_INLINE Vulkyrie::QueueType QueueType() const noexcept {
            return mQueueType;
        }

        /** @brief Sets where the next draws land in the image. Flips Y: it points down in Vulkan, and up in the rest of the engine.
         * @param rect The area to draw in. Its height must be positive. */
        void SetViewport(const ViewportRect &rect);

        /** @brief Emits one pass's barriers as `vkCmdPipelineBarrier2`.
         * @param imageBarriers One per image, for the whole image. If `Before.Layout` is `Undefined`, its old contents are lost.
         * @param bufferBarriers One per buffer, for the whole buffer. */
        void EmitBarriers(ImageBarriers imageBarriers, BufferBarriers bufferBarriers);

    private:
        explicit VulkanCommandList(VulkanContext *context, VkCommandBuffer commandBuffer, enum QueueType queueType);

        VulkanContext *pContext{ nullptr };
        VkCommandBuffer mVkCommandBufferHandle{ VK_NULL_HANDLE };
        enum QueueType mQueueType { QueueType::Count };
    };

} // namespace Vulkyrie
