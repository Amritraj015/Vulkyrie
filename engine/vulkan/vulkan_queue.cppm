module;

#include "vulkyrie_macros.hpp"

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_queue;

import std;
import :internal.vulkan_types;
import :internal.vulkan_command_list;
import vulkyrie.rhi.rhi_types;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

namespace Vulkyrie {

    class VulkanContext;

    /** @brief Names a family's queue after every role it serves, such as "GraphicsQueue | TransferQueue".
     * @param families The family that serves each role.
     * @param familyIndex The family the queue belongs to.
     * @returns The name, empty if the family serves no role. */
    [[nodiscard]] StaticString QueueDebugName(const VulkanDeviceQueueCapabilities &families, u32 familyIndex);

    /** @brief The GPU queue for one role, and the timeline semaphore that counts this object's submits.
     *
     * Several objects can use the same `VkQueue`, on a GPU with fewer queues than roles. Vulkan lets only one thread at a time
     * use a `VkQueue`, so only the thread that called `Initialize` may use any of them. Pinned in place, because `VulkanContext`
     * hands out references to it. */
    class VulkanQueue final {
    public:
        /** @brief Constructs an empty queue type; only `Initialize` makes it usable.
         * @param queueType The queue type.
         */
        explicit VulkanQueue(QueueType queueType) noexcept;

        VE_DELETE_MOVE_AND_COPY(VulkanQueue);

        /** @brief Calls `Release`. */
        ~VulkanQueue();

        /** @brief Gets one role's queue from the device, names it and creates its timeline.
         * @param context Owner of the device.
         * @returns A `StatusCode` representing the operation status. */
        [[nodiscard]] StatusCode Initialize(VulkanContext *context);

        /** @brief Destroys the timeline. Must run before the device is destroyed, with the queue idle. */
        void Release();

        /** @brief Submits the lists, then signals this queue's timeline. Submits even without any lists.
         *
         * Only call it from the thread that called `Initialize`. A failed submit marks the device lost, and its value is never signalled.
         * Allocates only when a submit is larger than every one before it and than the space `Initialize` reserves.
         * @param lists The recorded lists, in execution order.
         * @param waits What the GPU waits for before it starts.
         * @param signals What the GPU signals besides the timeline.
         * @returns The timeline value this submit signals, for `WaitValue`. */
        [[nodiscard]] u64
        Submit(std::span<const VulkanCommandList *const> lists, std::span<const VulkanSemaphoreSubmit> waits, std::span<const VulkanSemaphoreSubmit> signals);

        /** @brief Blocks until the timeline reaches `value`. Returns immediately once the device is lost. Logs a warning every few
         * seconds while it waits, so a hung GPU shows in the log. Only call it from the thread that called `Initialize`.
         * @param value A value returned by `Submit`, or 0, which needs no wait. */
        void WaitValue(u64 value);

        /** @brief Asserts that the calling thread is the one that called `Initialize`. Call it before anything that uses a `VkQueue`:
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

        /** @brief Returns the Vulkan queue, null before `Initialize`. */
        [[nodiscard]] VE_INLINE VkQueue Handle() const noexcept {
            return mVkQueueHandle;
        }

        /** @brief Returns the timeline semaphore, null before `Initialize`. */
        [[nodiscard]] VE_INLINE VkSemaphore Timeline() const noexcept {
            return mVkTimelineSemaphore;
        }

    private:
        VulkanContext *pContext{ nullptr };
        VkQueue mVkQueueHandle{ VK_NULL_HANDLE };
        VkSemaphore mVkTimelineSemaphore{ VK_NULL_HANDLE };

        /** @brief What `Submit` hands to Vulkan. Members only to keep their capacity between calls. */
        RendererVector<VkCommandBufferSubmitInfo> mListInfos;
        RendererVector<VkSemaphoreSubmitInfo> mWaitInfos;
        RendererVector<VkSemaphoreSubmitInfo> mSignalInfos;

        /** @brief The value the next `Submit` signals. */
        u64 mNextValue{ 0 };

        /** @brief The highest value that `WaitValue` has seen the timeline reach. */
        u64 mReachedValue{ 0 };

        u32 mFamilyIndex{ kInvalidQueueFamilyIndex };

        /** @brief The only thread that may use the queue. */
        std::thread::id mSubmitThread{};

        QueueType mQueueType{ QueueType::Count };
    };

} // namespace Vulkyrie
