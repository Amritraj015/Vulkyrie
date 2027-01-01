module;

#include "vulkyrie_macros.hpp"

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_timestamp_pool;

import std;
import :internal.vulkan_types;
import vulkyrie.core.types;
import vulkyrie.rhi.rhi_types;

#if VE_PROFILING

namespace Vulkyrie {

    class VulkanContext;

    /** @brief Returns the milliseconds between two GPU timestamps.
     * @param from The earlier timestamp.
     * @param to The later one. Smaller than `from` if the counter started over in between, which is fine.
     * @param validBits How many bits the counter has; at least 1.
     * @param periodNs The nanoseconds between two ticks. */
    [[nodiscard]] VE_INLINE constexpr f32 TimestampsToMilliseconds(u64 from, u64 to, u32 validBits, f32 periodNs) noexcept {
        const u64 mask = validBits >= 64 ? ~u64{ 0 } : (u64{ 1 } << validBits) - 1;

        return static_cast<f32>(static_cast<f64>((to - from) & mask) * static_cast<f64>(periodNs) / 1'000'000.0);
    }

    /** @brief A fixed number of times that the GPU writes and the CPU reads.
     *
     * Without a Vulkan pool it never has any times: `Handle` is null, `Read` returns false and `WriteTimestamp` does nothing. */
    class VulkanTimestampPool final {
    public:
        VulkanTimestampPool() = default;

        VE_DELETE_COPY(VulkanTimestampPool);

        VulkanTimestampPool(VulkanTimestampPool &&other) noexcept;
        VulkanTimestampPool &operator=(VulkanTimestampPool &&other) noexcept;

        /** @brief Destroys the pool. The GPU must be finished with it. */
        ~VulkanTimestampPool();

        /** @brief Creates an empty pool.
         * @param context Owner of the device; must be initialized, and must outlive the pool.
         * @param queueType Which queue the lists that write the times are submitted to.
         * @param capacity How many times the pool holds; at least 1.
         * @returns The pool. If the queue has no timestamps, or the driver fails, it is logged and the pool never has any times. */
        [[nodiscard]] static VulkanTimestampPool Create(VulkanContext *context, QueueType queueType, u32 capacity);

        /** @brief Forgets the first times, so that they can be written again. The GPU must be finished with them.
         * @param count How many to forget. */
        void Reset(u32 count);

        /** @brief Fetches the first times. Never waits.
         * @param milliseconds Receives one time per element, as the milliseconds since time 0.
         * @returns Whether all of them were there. If not, nothing is stored. */
        [[nodiscard]] bool Read(std::span<f32> milliseconds);

        /** @brief Returns the Vulkan pool. Null if there are no timestamps. */
        [[nodiscard]] VE_INLINE VkQueryPool Handle() const noexcept {
            return mQueryPool;
        }

    private:
        /** @brief Owner of the device. Null in a default-constructed or moved-from pool. */
        VulkanContext *pContext{ nullptr };

        /** @brief The Vulkan pool, which this object owns. */
        VkQueryPool mQueryPool{ VK_NULL_HANDLE };

        /** @brief The times as the driver returns them. A member only to keep its memory. Its size is the pool's capacity. */
        RendererVector<u64> mTicks;

        /** @brief How many bits of a tick count. */
        u32 mValidBits{ 0 };

        /** @brief The nanoseconds between two ticks. */
        f32 mPeriodNs{ 0.0f };
    };

} // namespace Vulkyrie

#endif
