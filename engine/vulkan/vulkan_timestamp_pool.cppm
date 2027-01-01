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
     * @param to The later timestamp. It may be smaller than `from` if the counter wrapped around in between.
     * @param validBits How many bits the counter has, which must be at least 1.
     * @param periodNs The number of nanoseconds per tick. */
    [[nodiscard]] VE_INLINE constexpr f32 TimestampsToMilliseconds(u64 from, u64 to, u32 validBits, f32 periodNs) noexcept {
        const u64 mask = validBits >= 64 ? ~u64{ 0 } : (u64{ 1 } << validBits) - 1;

        return static_cast<f32>(static_cast<f64>((to - from) & mask) * static_cast<f64>(periodNs) / 1'000'000.0);
    }

    /** @brief A fixed number of timestamps that the GPU writes and the CPU reads.
     *
     * Without a Vulkan pool, it never contains any timestamps. `Handle` is then null, `Read` returns false and
     * `WriteTimestamp` does nothing. */
    class VulkanTimestampPool final {
    public:
        VulkanTimestampPool() = default;

        VE_DELETE_COPY(VulkanTimestampPool);

        VulkanTimestampPool(VulkanTimestampPool &&other) noexcept;
        VulkanTimestampPool &operator=(VulkanTimestampPool &&other) noexcept;

        /** @brief Destroys the pool. The GPU must be finished with it. */
        ~VulkanTimestampPool();

        /** @brief Creates a pool.
         * @param context The context that owns the device. It must be initialized and must outlive the pool.
         * @param queueType The type of the queue that the lists with the timestamps are submitted to.
         * @param capacity The number of timestamps, which must be at least 1.
         * @returns The pool. If the queue doesn't support timestamps or the driver fails, that is logged, and the pool
         * never contains any timestamps. */
        [[nodiscard]] static VulkanTimestampPool Create(VulkanContext *context, QueueType queueType, u32 capacity);

        /** @brief Resets the first timestamps, so that they can be written again. The GPU must be finished with them.
         * @param count How many timestamps to reset. */
        void Reset(u32 count);

        /** @brief Reads the first timestamps. It never waits.
         * @param milliseconds Receives the timestamps, in milliseconds relative to timestamp 0.
         * @returns Whether all of them were available. If not, nothing is written. */
        [[nodiscard]] bool Read(std::span<f32> milliseconds);

        /** @brief Returns the Vulkan pool. It is null if there are no timestamps. */
        [[nodiscard]] VE_INLINE VkQueryPool Handle() const noexcept {
            return mQueryPool;
        }

    private:
        /** @brief The context that owns the device. It is null for a pool that was default-constructed or moved from.
         */
        VulkanContext *pContext{ nullptr };

        /** @brief The Vulkan pool, which this object owns. */
        VkQueryPool mQueryPool{ VK_NULL_HANDLE };

        /** @brief The timestamps as the driver returns them. This is a member so that its memory is used again. Its
         * size is the capacity of the pool. */
        RendererVector<u64> mTicks;

        /** @brief How many bits of a timestamp are valid. */
        u32 mValidBits{ 0 };

        /** @brief The number of nanoseconds per tick. */
        f32 mPeriodNs{ 0.0f };
    };

} // namespace Vulkyrie

#endif
