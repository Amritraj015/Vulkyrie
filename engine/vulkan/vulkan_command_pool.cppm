module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_command_pool;

import std;
import :internal.vulkan_context;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.rhi_types;
import :internal.vulkan_host_allocator;
import :internal.vulkan_types;

namespace Vulkyrie {

    class VulkanCommandPool final {
    public:
        VulkanCommandPool() = default;

        VE_DELETE_COPY(VulkanCommandPool);

        VulkanCommandPool(VulkanCommandPool &&) noexcept;
        VulkanCommandPool &operator=(VulkanCommandPool &&) noexcept;

        ~VulkanCommandPool();

        [[nodiscard]] static std::expected<VulkanCommandPool, StatusCode>
        Create(VulkanContext *context, u32 queueFamilyIndex, QueueType queueType, VulkanHostAllocator *allocator, size_t commandListCapacity);

        [[nodiscard]] VulkanCommandList *Acquire();

        void ResetAll();

        [[nodiscard]] VkCommandPool Handle() const noexcept {
            return mCommandPoolHandle;
        }

    private:
        VulkanCommandPool(
            VulkanHostAllocator *allocator, VulkanContext *context, VkCommandPool pool, QueueType queueType, u32 queueFamilyIndex, size_t commandListCapacity);

        RendererVector<VulkanCommandList> mCommandList;
        VulkanHostAllocator *pHostAllocator{ nullptr };
        VulkanContext *pContext{ nullptr };
        VkCommandPool mCommandPoolHandle{ VK_NULL_HANDLE };
        size_t mCapacity{ 0 };
        u32 mQueueFamilyIndex{ kInvalidQueueFamilyIndex };
        u32 mNextFree{ 0 };
        QueueType mQueueType{ QueueType::Count };

        void reset(VulkanCommandPool &pool);
    };

} // namespace Vulkyrie
