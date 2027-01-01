module;

#include "vulkyrie_macros.hpp"

#include <volk.h>

module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.rhi.rhi_types;

#if VE_PROFILING

namespace Vulkyrie {

    VulkanTimestampPool::VulkanTimestampPool(VulkanTimestampPool &&other) noexcept
        : pContext(std::exchange(other.pContext, nullptr))
        , mQueryPool(std::exchange(other.mQueryPool, VK_NULL_HANDLE))
        , mTicks(std::move(other.mTicks))
        , mValidBits(other.mValidBits)
        , mPeriodNs(other.mPeriodNs) {
    }

    VulkanTimestampPool &VulkanTimestampPool::operator=(VulkanTimestampPool &&other) noexcept {
        // After the swap, the other pool destroys what this one owned.
        std::swap(pContext, other.pContext);
        std::swap(mQueryPool, other.mQueryPool);
        std::swap(mTicks, other.mTicks);
        std::swap(mValidBits, other.mValidBits);
        std::swap(mPeriodNs, other.mPeriodNs);

        return *this;
    }

    VulkanTimestampPool::~VulkanTimestampPool() {
        if (VK_NULL_HANDLE != mQueryPool) {
            vkDestroyQueryPool(pContext->Device(), mQueryPool, pContext->HostAllocator().Callbacks());
        }
    }

    VulkanTimestampPool VulkanTimestampPool::Create(VulkanContext *context, QueueType queueType, u32 capacity) {
        const VulkanQueue &queue = QueueType::Graphics == queueType  ? context->GraphicsQueue()
                                   : QueueType::Compute == queueType ? context->ComputeQueue()
                                                                     : context->TransferQueue();
        const VulkanDeviceCapabilities &capabilities = context->GetVulkanDeviceCapabilities();
        const auto family = std::ranges::find(capabilities.Queues.Families, queue.FamilyIndex(), &VulkanQueueFamilyCapabilities::FamilyIndex);

        if (capabilities.Queues.Families.end() == family || 0 == family->TimestampValidBits) {
            VWARN("This GPU has no timestamps on queue family {}, so the time its work takes isn't known.", queue.FamilyIndex());
            return {};
        }

        const VkQueryPoolCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
            .pNext = VK_NULL_HANDLE,
            .flags = 0,
            .queryType = VK_QUERY_TYPE_TIMESTAMP,
            .queryCount = capacity,
            .pipelineStatistics = 0,
        };

        VkQueryPool queryPool = VK_NULL_HANDLE;

        if (const VkResult result = vkCreateQueryPool(context->Device(), &info, context->HostAllocator().Callbacks(), &queryPool); VK_SUCCESS != result) {
            VERROR("Failed to create {} GPU timestamps (Vulkan error {}), so the time the GPU's work takes isn't known.", capacity, std::to_underlying(result));
            return {};
        }

        context->SetDebugName("TimestampPool", VK_OBJECT_TYPE_QUERY_POOL, reinterpret_cast<u64>(queryPool));

        VulkanTimestampPool pool;
        pool.pContext = context;
        pool.mQueryPool = queryPool;
        pool.mTicks.resize(capacity);
        pool.mValidBits = family->TimestampValidBits;
        pool.mPeriodNs = capabilities.Limits.TimestampPeriodNs;

        // A timestamp must be reset before it is written or read for the first time.
        pool.Reset(capacity);

        return pool;
    }

    void VulkanTimestampPool::Reset(u32 count) {
        VASSERT(VK_NULL_HANDLE == mQueryPool || count <= mTicks.size(), "A pool of {} GPU timestamps can't forget {}.", mTicks.size(), count);

        // Vulkan doesn't allow a count of 0.
        if (VK_NULL_HANDLE != mQueryPool && count > 0) {
            vkResetQueryPool(pContext->Device(), mQueryPool, 0, count);
        }
    }

    bool VulkanTimestampPool::Read(std::span<f32> milliseconds) {
        const usize count = milliseconds.size();
        VASSERT(VK_NULL_HANDLE == mQueryPool || count <= mTicks.size(), "A pool of {} GPU timestamps can't return {}.", mTicks.size(), count);

        // Vulkan doesn't allow a count of 0 here either. Without the wait flag, the result is VK_NOT_READY if a
        // timestamp isn't available yet. Any error also only means that there are no timestamps.
        if (VK_NULL_HANDLE == mQueryPool || 0 == count ||
            VK_SUCCESS !=
                vkGetQueryPoolResults(
                    pContext->Device(), mQueryPool, 0, static_cast<u32>(count), count * sizeof(u64), mTicks.data(), sizeof(u64), VK_QUERY_RESULT_64_BIT)) {
            return false;
        }

        for (usize i = 0; i < count; ++i) {
            milliseconds[i] = TimestampsToMilliseconds(mTicks[0], mTicks[i], mValidBits, mPeriodNs);
        }

        return true;
    }

} // namespace Vulkyrie

#endif
