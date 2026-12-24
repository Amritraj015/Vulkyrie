module;

#include "vulkyrie_macros.hpp"

#include <vulkan/vulkan_core.h>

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

        /** @brief How long `WaitValue` waits before it logs a warning and waits again. */
        inline constexpr u64 kWaitSeconds = 5;

        inline constexpr std::array<StaticString, static_cast<usize>(QueueType::Count)> kRoleNames{
#define X(name) #name,
            VE_RENDERER_QUEUE_TYPES(X)
#undef X
        };

        // One name per set of roles: bit 0 is graphics, bit 1 compute, bit 2 transfer.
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

        /** @brief Replaces the contents of `out` with every non-null semaphore.
         * @param semaphores The semaphores to convert.
         * @param out Where to write them. */
        VE_INLINE void writeSemaphores(std::span<const VulkanSemaphoreSubmit> semaphores, RendererVector<VkSemaphoreSubmitInfo> &out) {
            out.clear();

            for (const VulkanSemaphoreSubmit &s : semaphores) {
                if (VK_NULL_HANDLE != s.Semaphore) {
                    out.push_back(toSubmitInfo(s));
                }
            }
        }

    } // namespace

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

    StatusCode VulkanQueue::CreateAll(VulkanContext *context,
                                      const VulkanDeviceQueueCapabilities &families,
                                      VulkanHostAllocator *allocator,
                                      VulkanQueue &graphics,
                                      VulkanQueue &compute,
                                      VulkanQueue &transfer) {
        if (!graphics.initialize(context, families, QueueType::Graphics, families.GraphicsFamily, allocator)) {
            return StatusCode::FailedToGetVulkanGraphicsQueue;
        }

        if (!compute.initialize(context, families, QueueType::Compute, families.ComputeFamily, allocator)) {
            return StatusCode::FailedToGetVulkanComputeQueue;
        }

        if (!transfer.initialize(context, families, QueueType::Transfer, families.TransferFamily, allocator)) {
            return StatusCode::FailedToGetVulkanTransferQueue;
        }

        return StatusCode::Successful;
    }

    bool VulkanQueue::initialize(
        VulkanContext *context, const VulkanDeviceQueueCapabilities &families, QueueType queueType, u32 queueFamilyIndex, VulkanHostAllocator *allocator) {
        VASSERT(VK_NULL_HANDLE == mVkTimelineSemaphore, "This queue is already set up. QueueType: {}.", static_cast<u8>(queueType));

        VkQueue queue = VK_NULL_HANDLE;

        vkGetDeviceQueue(context->Device(), queueFamilyIndex, 0, &queue);

        if (VK_NULL_HANDLE == queue) {
            return false;
        }

        // mNextValue must start above this: a signal has to raise the timeline.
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

        if (VK_SUCCESS != vkCreateSemaphore(context->Device(), &timelineSemaphoreCreateInfo, allocator->Callbacks(), &timelineSemaphore)) {
            return false;
        }

        // Every role that shares this GPU queue gives it the same name.
        context->SetDebugName(QueueDebugName(families, queueFamilyIndex), VK_OBJECT_TYPE_QUEUE, reinterpret_cast<u64>(queue));
        context->SetDebugName(toTimelineDebugName(queueType), VK_OBJECT_TYPE_SEMAPHORE, reinterpret_cast<u64>(timelineSemaphore));

        pHostAllocator = allocator;
        pContext = context;
        mVkQueueHandle = queue;
        mVkTimelineSemaphore = timelineSemaphore;
        mNextValue = kInitialValue + 1;
        mFamilyIndex = queueFamilyIndex;
        mSubmitThread = std::this_thread::get_id();
        mQueueType = queueType;

        mListInfos.reserve(kReservedLists);
        mWaitInfos.reserve(kReservedSemaphores);
        mSignalInfos.reserve(kReservedSemaphores + 1); // + 1 for this queue's timeline

        return true;
    }

    void VulkanQueue::Release() {
        if (VK_NULL_HANDLE == mVkTimelineSemaphore) {
            return;
        }

        vkDestroySemaphore(pContext->Device(), mVkTimelineSemaphore, pHostAllocator->Callbacks());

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

        const VkResult result = vkQueueSubmit2(mVkQueueHandle, 1, &submitInfo, VK_NULL_HANDLE);

        if (VK_SUCCESS != result) {
            recordFailure(result, "submitting");
        }

        return value;
    }

    void VulkanQueue::WaitValue(u64 value) const {
        // A failed submit never signals its value, so waiting for it would never end.
        if (pContext->DeviceLost()) {
            return;
        }

        const VkSemaphoreWaitInfo waitInfo{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
            .pNext = VK_NULL_HANDLE,
            .flags = 0,
            .semaphoreCount = 1,
            .pSemaphores = &mVkTimelineSemaphore,
            .pValues = &value,
        };

        while (true) {
            const VkResult result = vkWaitSemaphores(pContext->Device(), &waitInfo, kWaitSeconds * 1'000'000'000);

            if (VK_SUCCESS == result) {
                pContext->SetDeviceStatus(DeviceStatus::Ok);
                return;
            }

            if (VK_TIMEOUT != result) {
                recordFailure(result, "waiting for the GPU");
                return;
            }

            pContext->SetDeviceStatus(DeviceStatus::Timeout);
            VWARN("{} queue: the GPU hasn't reached value {} after another {} seconds. It may be hung.",
                  kRoleNames[static_cast<usize>(mQueueType)],
                  value,
                  kWaitSeconds);
        }
    }

    void VulkanQueue::recordFailure(VkResult result, StaticString action) const {
        DeviceStatus status = DeviceStatus::Unknown;
        StaticString reason = "unknown error";

        switch (result) {
            case VK_ERROR_DEVICE_LOST:
                status = DeviceStatus::Lost;
                reason = "device lost";
                break;
            case VK_ERROR_OUT_OF_DEVICE_MEMORY:
                status = DeviceStatus::OutOfDeviceMemory;
                reason = "out of GPU memory";
                break;
            case VK_ERROR_OUT_OF_HOST_MEMORY:
                status = DeviceStatus::OutOfHostMemory;
                reason = "out of CPU memory";
                break;
            case VK_ERROR_VALIDATION_FAILED:
                status = DeviceStatus::ValidationFailed;
                reason = "validation failed";
                break;
            default:
                break;
        }

        pContext->SetDeviceStatus(status);
        VFATAL("{} queue: {} while {}.", kRoleNames[static_cast<usize>(mQueueType)], reason, action);
    }

} // namespace Vulkyrie
