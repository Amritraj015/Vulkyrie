module;

#include "vulkyrie_macros.hpp"

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_queue;

import std;
import :internal.vulkan_types;
import :internal.vulkan_host_allocator;
import :internal.vulkan_command_list;
import vulkyrie.rhi.rhi_types;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.memory.allocators.tracked_std_allocator;

namespace Vulkyrie {

    class VulkanContext;

    /** @brief One semaphore to wait on or signal in a submit. */
    struct VulkanSemaphoreSubmit final {
        /** @brief Binary or timeline. A null semaphore is skipped. */
        VkSemaphore Semaphore{ VK_NULL_HANDLE };

        /** @brief The timeline value to wait for or signal. Ignored for a binary semaphore. */
        u64 Value{ 0 };

        /** @brief The stages that wait, or that must finish before the signal. */
        VkPipelineStageFlags2 StageFlags{ VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT };
    };

    /** @brief Names a family's queue after every role it serves, such as "GraphicsQueue | TransferQueue".
     * @param families The family that serves each role.
     * @param familyIndex The family the queue belongs to.
     * @returns The name, empty if the family serves no role. */
    [[nodiscard]] StaticString QueueDebugName(const VulkanDeviceQueueCapabilities &families, u32 familyIndex);

    /** @brief The GPU queue for one role, and the timeline semaphore that counts this object's submits.
     *
     * Several objects can use the same `VkQueue`, on a GPU with fewer queues than roles. Vulkan lets only one thread at a time
     * use a `VkQueue`, so only the thread that called `CreateAll` may use any of them. Pinned in place, because `VulkanContext`
     * hands out references to it. */
    class VulkanQueue final {
    public:
        /** @brief Constructs an empty queue; only `CreateAll` makes it usable. */
        VulkanQueue() = default;

        VE_DELETE_MOVE_AND_COPY(VulkanQueue);

        /** @brief Calls `Release`. */
        ~VulkanQueue();

        /** @brief Sets up the queue of every role, each with its own timeline. Roles can share a GPU queue. The calling thread
         * becomes the only one that may use them.
         * @param context Owner of the device; must outlive the queues.
         * @param families The family that serves each role.
         * @param allocator Host allocation callbacks for the timelines; must outlive the queues.
         * @param graphics The empty queue to set up for graphics.
         * @param compute The empty queue to set up for compute.
         * @param transfer The empty queue to set up for transfer.
         * @returns `Successful`, or which role's queue couldn't be set up. */
        [[nodiscard]] static StatusCode CreateAll(VulkanContext *context,
                                                  const VulkanDeviceQueueCapabilities &families,
                                                  VulkanHostAllocator *allocator,
                                                  VulkanQueue &graphics,
                                                  VulkanQueue &compute,
                                                  VulkanQueue &transfer);

        /** @brief Destroys the timeline. Must run before the device is destroyed, with the queue idle. */
        void Release();

        /** @brief Submits the lists, then signals this queue's timeline. Submits even without any lists.
         *
         * Only call it from the thread that called `CreateAll`. A failed submit marks the device lost, and its value is never signalled.
         * Allocates only when a submit is larger than every one before it and than the space `CreateAll` reserves.
         * @param lists The recorded lists, in execution order.
         * @param waits What the GPU waits for before it starts.
         * @param signals What the GPU signals besides the timeline.
         * @returns The timeline value this submit signals, for `WaitValue`. */
        [[nodiscard]] u64
        Submit(std::span<const VulkanCommandList *const> lists, std::span<const VulkanSemaphoreSubmit> waits, std::span<const VulkanSemaphoreSubmit> signals);

        /** @brief Blocks until the timeline reaches `value`. Returns immediately once the device is lost. Logs a warning every few
         * seconds while it waits, so a hung GPU shows in the log.
         * @param value A value returned by `Submit`. */
        void WaitValue(u64 value) const;

        /** @brief Asserts that the calling thread is the one that called `CreateAll`. Call it before anything that uses a `VkQueue`:
         * submitting, presenting or waiting for the device to be idle. Every role has the same thread, so checking one is enough. */
        VE_INLINE void AssertThread() const {
            VASSERT(std::this_thread::get_id() == mSubmitThread, "Only the thread that created the GPU queues may use them.");
        }

        /** @brief Returns the role the queue serves. */
        [[nodiscard]] VE_INLINE QueueType Type() const noexcept {
            return mQueueType;
        }

        /** @brief Returns the family the queue belongs to. */
        [[nodiscard]] VE_INLINE u32 FamilyIndex() const noexcept {
            return mFamilyIndex;
        }

        /** @brief Returns the Vulkan queue, null before `CreateAll`. */
        [[nodiscard]] VE_INLINE VkQueue Handle() const noexcept {
            return mVkQueueHandle;
        }

        /** @brief Returns the timeline semaphore, null before `CreateAll`. */
        [[nodiscard]] VE_INLINE VkSemaphore Timeline() const noexcept {
            return mVkTimelineSemaphore;
        }

    private:
        VulkanHostAllocator *pHostAllocator{ nullptr };
        VulkanContext *pContext{ nullptr };
        VkQueue mVkQueueHandle{ VK_NULL_HANDLE };
        VkSemaphore mVkTimelineSemaphore{ VK_NULL_HANDLE };

        /** @brief What `Submit` hands to Vulkan. Members only to keep their capacity between calls. */
        RendererVector<VkCommandBufferSubmitInfo> mListInfos;
        RendererVector<VkSemaphoreSubmitInfo> mWaitInfos;
        RendererVector<VkSemaphoreSubmitInfo> mSignalInfos;

        /** @brief The value the next `Submit` signals. */
        u64 mNextValue{ 0 };

        u32 mFamilyIndex{ kInvalidQueueFamilyIndex };

        /** @brief The only thread that may use the queue. */
        std::thread::id mSubmitThread{};

        QueueType mQueueType{ QueueType::Count };

        /** @brief Gets one role's queue from the device, names it and creates its timeline.
         * @param context Owner of the device.
         * @param families The family that serves each role.
         * @param queueType The role the queue serves.
         * @param queueFamilyIndex The family to take the queue from.
         * @param allocator Host allocation callbacks for the timeline.
         * @returns False if the device has no such queue or the timeline can't be created. */
        [[nodiscard]] bool initialize(
            VulkanContext *context, const VulkanDeviceQueueCapabilities &families, QueueType queueType, u32 queueFamilyIndex, VulkanHostAllocator *allocator);

        /** @brief Records why a Vulkan call failed as the device's status, and logs it.
         * @param result What the call returned, neither `VK_SUCCESS` nor `VK_TIMEOUT`.
         * @param action What the queue was doing, such as "submitting". */
        void recordFailure(VkResult result, StaticString action) const;
    };

} // namespace Vulkyrie
