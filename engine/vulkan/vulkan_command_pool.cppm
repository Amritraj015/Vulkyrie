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
import :internal.vulkan_types;

namespace Vulkyrie {

    /** @brief Hands out command lists for one queue, and takes them all back at once.
     *
     * Only one thread may use a pool, or record into any of its lists, at a time. */
    class VulkanCommandPool final {
    public:
        VulkanCommandPool() = default;

        VE_DELETE_COPY(VulkanCommandPool);

        VulkanCommandPool(VulkanCommandPool &&) noexcept;
        VulkanCommandPool &operator=(VulkanCommandPool &&) noexcept;

        /** @brief Frees the pool and every list it handed out. The GPU must be finished with all of them. */
        ~VulkanCommandPool();

        /** @brief Creates an empty pool.
         * @param context Owner of the device; must be initialised, and must outlive the pool.
         * @param queueType Which queue the lists will be submitted to.
         * @param commandListCapacity How many lists the pool can hand out between resets.
         * @returns The pool, or `FailedToCreateCommandPool`. */
        [[nodiscard]] static std::expected<VulkanCommandPool, StatusCode> Create(VulkanContext *context, QueueType queueType, size_t commandListCapacity);

        /** @brief Hands out a list that hasn't been begun. Lists are reused after a `ResetAll`.
         * @returns The list, which the pool still owns. Null if the pool is at capacity, or if the driver fails, which also marks
         * the device lost. */
        [[nodiscard]] VulkanCommandList *Acquire();

        /** @brief Takes back every list and erases what was recorded. The GPU must be finished with all of them. If the driver
         * fails, it marks the device lost and takes nothing back. */
        void ResetAll();

        /** @brief Returns the Vulkan pool, null for a default-constructed or moved-from object. */
        [[nodiscard]] VkCommandPool Handle() const noexcept {
            return mCommandPoolHandle;
        }

    private:
        /** @brief Takes ownership of `pool` and reserves space for every list. */
        VulkanCommandPool(VulkanContext *context, VkCommandPool pool, QueueType queueType, u32 queueFamilyIndex, size_t commandListCapacity);

        /** @brief Every list created so far. Must never grow past the space reserved for it: `Acquire` hands out pointers into it. */
        RendererVector<VulkanCommandList> mCommandList;

        /** @brief Owner of the device. Null in a default-constructed or moved-from pool. */
        VulkanContext *pContext{ nullptr };

        /** @brief The Vulkan pool, which this object owns. */
        VkCommandPool mCommandPoolHandle{ VK_NULL_HANDLE };

        /** @brief The most lists `mCommandList` may hold. */
        size_t mCapacity{ 0 };

        /** @brief The queue family the pool was created for. */
        u32 mQueueFamilyIndex{ kInvalidQueueFamilyIndex };

        /** @brief Index of the next list to hand out. The ones before it are in use until `ResetAll`. */
        u32 mNextFree{ 0 };

        /** @brief Which queue the lists are for. */
        QueueType mQueueType{ QueueType::Count };

        /** @brief Empties a moved-from pool, so that its destructor frees nothing. */
        void reset(VulkanCommandPool &pool);
    };

} // namespace Vulkyrie
