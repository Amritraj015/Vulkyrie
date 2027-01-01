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

    /** @brief Provides command lists for one queue, and takes all of them back at once.
     *
     * Only one thread at a time may use a pool or record into any of its lists. */
    class VulkanCommandPool final {
    public:
        VulkanCommandPool() = default;

        VE_DELETE_COPY(VulkanCommandPool);

        VulkanCommandPool(VulkanCommandPool &&) noexcept;
        VulkanCommandPool &operator=(VulkanCommandPool &&) noexcept;

        /** @brief Destroys the pool and all of its lists. The GPU must be finished with them. */
        ~VulkanCommandPool();

        /** @brief Creates an empty pool.
         * @param context The context that owns the device. It must be initialized and must outlive the pool.
         * @param queueType The type of the queue that the lists are submitted to.
         * @param commandListCapacity How many lists can be acquired between two resets.
         * @returns The pool, or `FailedToCreateCommandPool`. */
        [[nodiscard]] static std::expected<VulkanCommandPool, StatusCode> Create(VulkanContext *context, QueueType queueType, size_t commandListCapacity);

        /** @brief Returns a list that isn't open for recording yet. Lists are used again after `ResetAll`.
         * @returns The list, which still belongs to the pool. It is null if no list is left or if the driver fails. A
         * driver failure also marks the device as lost. */
        [[nodiscard]] VulkanCommandList *Acquire();

        /** @brief Takes all lists back and erases their commands. The GPU must be finished with them. If the driver
         * fails, this marks the device as lost and the lists stay in use. */
        void ResetAll();

        /** @brief Returns the Vulkan pool. It is null for an object that was default-constructed or moved from. */
        [[nodiscard]] VkCommandPool Handle() const noexcept {
            return mCommandPoolHandle;
        }

    private:
        /** @brief Takes ownership of `pool` and reserves memory for every list. */
        VulkanCommandPool(VulkanContext *context, VkCommandPool pool, QueueType queueType, u32 queueFamilyIndex, size_t commandListCapacity);

        /** @brief Every list that was created so far. This must never grow beyond its reserved capacity, because
         * `Acquire` returns pointers to its elements. */
        RendererVector<VulkanCommandList> mCommandList;

        /** @brief The context that owns the device. It is null for a pool that was default-constructed or moved from.
         */
        VulkanContext *pContext{ nullptr };

        /** @brief The Vulkan pool, which this object owns. */
        VkCommandPool mCommandPoolHandle{ VK_NULL_HANDLE };

        /** @brief The maximum number of lists in `mCommandList`. */
        size_t mCapacity{ 0 };

        /** @brief The queue family the pool was created for. */
        u32 mQueueFamilyIndex{ kInvalidQueueFamilyIndex };

        /** @brief The index of the next list to return. The lists before it are in use until `ResetAll`. */
        u32 mNextFree{ 0 };

        /** @brief The type of the queue that the lists are submitted to. */
        QueueType mQueueType{ QueueType::Count };

        /** @brief Empties a pool that was moved from, so that its destructor doesn't destroy anything. */
        void reset(VulkanCommandPool &pool);
    };

} // namespace Vulkyrie
