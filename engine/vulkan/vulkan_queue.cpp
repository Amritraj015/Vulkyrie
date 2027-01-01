module;

#include "vulkyrie_macros.hpp"
#include "vulkan_macros.hpp"

#include <volk.h>

module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.logger;
import vulkyrie.core.types.static_string;
import vulkyrie.memory.allocators.tracked_std_allocator;
import vulkyrie.rhi.rhi_types;

namespace Vulkyrie {

    namespace {

        inline constexpr usize kReservedLists = 128;
        inline constexpr usize kReservedSemaphores = 16;

        /** @brief How many seconds `WaitValue` waits before it logs a warning and waits again. */
        inline constexpr u64 kWaitSeconds = 5;

        // This is unused in Release, because the only log message that needs it isn't compiled in there.
        [[maybe_unused]] inline constexpr std::array<StaticString, static_cast<usize>(QueueType::Count)> kRoleNames{
#define X(name) #name,
            VE_RENDERER_QUEUE_TYPES(X)
#undef X
        };

        // The name for each combination of roles. In the index, bit 0 is graphics, bit 1 is compute and bit 2 is
        // transfer.
        inline constexpr std::array<StaticString, 8> kQueueNames{
            "",
            "GraphicsQueue",
            "ComputeQueue",
            "GraphicsQueue | ComputeQueue",
            "TransferQueue",
            "GraphicsQueue | TransferQueue",
            "ComputeQueue | TransferQueue",
            "GraphicsQueue | ComputeQueue | TransferQueue",
        };

        inline constexpr std::array<StaticString, static_cast<usize>(QueueType::Count)> kTimelineNames{
#define X(name) #name "QueueTimeline",
            VE_RENDERER_QUEUE_TYPES(X)
#undef X
        };

        [[nodiscard]] VE_INLINE constexpr StaticString toTimelineDebugName(QueueType queueType) {
            return kTimelineNames[static_cast<usize>(queueType)];
        }

        [[nodiscard]] VE_INLINE VkSemaphoreSubmitInfo toSubmitInfo(const VulkanSemaphoreSubmit &info) {
            return VkSemaphoreSubmitInfo{
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                .pNext = VK_NULL_HANDLE,
                .semaphore = info.Semaphore,
                .value = info.Value,
                .stageMask = info.StageFlags,
                .deviceIndex = 0,
            };
        }

        /** @brief Replaces the contents of `out` with every semaphore that isn't null.
         * @param semaphores The semaphores to convert.
         * @param out The list to write to. */
        VE_INLINE void writeSemaphores(std::span<const VulkanSemaphoreSubmit> semaphores, RendererVector<VkSemaphoreSubmitInfo> &out) {
            out.clear();

            for (const VulkanSemaphoreSubmit &s : semaphores) {
                if (VK_NULL_HANDLE != s.Semaphore) {
                    out.push_back(toSubmitInfo(s));
                }
            }
        }

    } // namespace

    VulkanQueue::VulkanQueue(QueueType queueType) noexcept
        : mQueueType(queueType) {
    }

    StaticString QueueDebugName(const VulkanDeviceQueueCapabilities &families, u32 familyIndex) {
        usize roles = 0;

        if (familyIndex == families.GraphicsFamily) roles |= 1U;
        if (familyIndex == families.ComputeFamily) roles |= 2U;
        if (familyIndex == families.TransferFamily) roles |= 4U;

        return kQueueNames[roles];
    }

    VulkanQueue::~VulkanQueue() {
        Release();
    }

    StatusCode VulkanQueue::Initialize(VulkanContext *context) {
        VASSERT(VK_NULL_HANDLE == mVkTimelineSemaphore, "This queue is already set up. QueueType: {}.", static_cast<u8>(mQueueType));

        const auto &capabilities = context->GetVulkanDeviceCapabilities();
        u32 queueFamilyIndex = kInvalidQueueFamilyIndex;

        switch (mQueueType) {
            case QueueType::Graphics:
                queueFamilyIndex = capabilities.Queues.GraphicsFamily;
                break;
            case QueueType::Compute:
                queueFamilyIndex = capabilities.Queues.ComputeFamily;
                break;
            case QueueType::Transfer:
                queueFamilyIndex = capabilities.Queues.TransferFamily;
                break;
            default:
                return StatusCode::FailedToGetVulkanQueue;
        }

        VkQueue queue = VK_NULL_HANDLE;

        vkGetDeviceQueue(context->Device(), queueFamilyIndex, 0, &queue);

        if (VK_NULL_HANDLE == queue) {
            switch (mQueueType) {
                case QueueType::Graphics:
                    return StatusCode::FailedToGetVulkanGraphicsQueue;
                case QueueType::Compute:
                    return StatusCode::FailedToGetVulkanComputeQueue;
                case QueueType::Transfer:
                    return StatusCode::FailedToGetVulkanTransferQueue;
                default:
                    return StatusCode::FailedToGetVulkanQueue;
            }
        }

        // mNextValue must start above this value, because each signal must increase the value of the timeline.
        constexpr u64 kInitialValue = VulkanBackend::kFramesInFlight;

        const VkSemaphoreTypeCreateInfo semaphoreTypeCreateInfo{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
            .pNext = VK_NULL_HANDLE,
            .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
            .initialValue = kInitialValue,
        };

        const VkSemaphoreCreateInfo timelineSemaphoreCreateInfo{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
            .pNext = &semaphoreTypeCreateInfo,
            .flags = 0,
        };

        VkSemaphore timelineSemaphore = VK_NULL_HANDLE;

        if (VK_SUCCESS != vkCreateSemaphore(context->Device(), &timelineSemaphoreCreateInfo, context->HostAllocator().Callbacks(), &timelineSemaphore)) {
            switch (mQueueType) {
                case QueueType::Graphics:
                    return StatusCode::FailedToCreateGraphicsQueueTimelineSemaphore;
                case QueueType::Compute:
                    return StatusCode::FailedToCreateComputeQueueTimelineSemaphore;
                case QueueType::Transfer:
                    return StatusCode::FailedToCreateTransferQueueTimelineSemaphore;
                default:
                    return StatusCode::FailedToCreateQueueTimelineSemaphore;
            }
        }

        // If several roles share this GPU queue, each of them sets the same name.
        context->SetDebugName(QueueDebugName(capabilities.Queues, queueFamilyIndex), VK_OBJECT_TYPE_QUEUE, reinterpret_cast<u64>(queue));
        context->SetDebugName(toTimelineDebugName(mQueueType), VK_OBJECT_TYPE_SEMAPHORE, reinterpret_cast<u64>(timelineSemaphore));

        pContext = context;
        mVkQueueHandle = queue;
        mVkTimelineSemaphore = timelineSemaphore;
        mNextValue = kInitialValue + 1;
        mReachedValue = kInitialValue;
        mFamilyIndex = queueFamilyIndex;
        mSubmitThread = std::this_thread::get_id();

        mListInfos.reserve(kReservedLists);
        mWaitInfos.reserve(kReservedSemaphores);
        // One more, for the timeline of this queue.
        mSignalInfos.reserve(kReservedSemaphores + 1);

        return StatusCode::Successful;
    }

    void VulkanQueue::Release() {
        if (VK_NULL_HANDLE == mVkTimelineSemaphore) {
            return;
        }

        vkDestroySemaphore(pContext->Device(), mVkTimelineSemaphore, pContext->HostAllocator().Callbacks());

        mVkTimelineSemaphore = VK_NULL_HANDLE;
        mVkQueueHandle = VK_NULL_HANDLE;
    }

    u64 VulkanQueue::Submit(std::span<const VulkanCommandList *const> lists,
                            std::span<const VulkanSemaphoreSubmit> waits,
                            std::span<const VulkanSemaphoreSubmit> signals) {
        AssertThread();

        mListInfos.clear();

        for (const VulkanCommandList *list : lists) {
            mListInfos.push_back({
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                .pNext = VK_NULL_HANDLE,
                .commandBuffer = list->Handle(),
                .deviceMask = 0,
            });
        }

        const u64 value = mNextValue++;
        writeSemaphores(waits, mWaitInfos);
        writeSemaphores(signals, mSignalInfos);

        mSignalInfos.push_back(toSubmitInfo({ .Semaphore = mVkTimelineSemaphore, .Value = value }));

        const VkSubmitInfo2 submitInfo = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
            .pNext = VK_NULL_HANDLE,
            .flags = 0,
            .waitSemaphoreInfoCount = static_cast<u32>(mWaitInfos.size()),
            .pWaitSemaphoreInfos = mWaitInfos.data(),
            .commandBufferInfoCount = static_cast<u32>(mListInfos.size()),
            .pCommandBufferInfos = mListInfos.data(),
            .signalSemaphoreInfoCount = static_cast<u32>(mSignalInfos.size()),
            .pSignalSemaphoreInfos = mSignalInfos.data(),
        };

        VE_VK_MARK_DEVICE_LOST_ON_FAILURE(pContext, vkQueueSubmit2(mVkQueueHandle, 1, &submitInfo, VK_NULL_HANDLE));

        return value;
    }

    void VulkanQueue::WaitValue(u64 value) {
        AssertThread();

        // Return without calling Vulkan. Synchronization validation would treat a wait for a value that was already
        // reached as a wait for the next submit, and would then miss every hazard with that submit.
        if (value <= mReachedValue) {
            return;
        }

        const VkSemaphoreWaitInfo waitInfo{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
            .pNext = nullptr,
            .flags = 0,
            .semaphoreCount = 1,
            .pSemaphores = &mVkTimelineSemaphore,
            .pValues = &value,
        };

        while (!pContext->DeviceLost()) {
            const VkResult r = vkWaitSemaphores(pContext->Device(), &waitInfo, kWaitSeconds * 1'000'000'000);

            if (VK_TIMEOUT == r) {
                VWARN("{} queue: GPU hasn't reached value {} after another {} seconds.", kRoleNames[static_cast<usize>(mQueueType)], value, kWaitSeconds);
                continue;
            }

            VE_VK_MARK_DEVICE_LOST_ON_FAILURE(pContext, r);
            mReachedValue = value;
            return;
        }
    }

} // namespace Vulkyrie
