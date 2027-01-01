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

    /** @brief Returns a name for the queue of a family that lists all of its roles, such as "GraphicsQueue |
     * TransferQueue".
     * @param families The family for each role.
     * @param familyIndex The family that the queue belongs to.
     * @returns The name. It is empty if the family has no role. */
    [[nodiscard]] StaticString QueueDebugName(const VulkanDeviceQueueCapabilities &families, u32 familyIndex);

    /** @brief The GPU queue for one role, and the timeline semaphore that counts the submits of this object.
     *
     * If the GPU has fewer queues than there are roles, several of these objects use the same `VkQueue`. Vulkan only
     * allows one thread at a time to use a `VkQueue`, so only the thread that called `Initialize` may use any of them.
     * A queue can't be copied or moved, because `VulkanContext` returns references to it. */
    class VulkanQueue final {
    public:
        /** @brief Creates an object without a queue. It can't be used before `Initialize`.
         * @param queueType The type of the queue.
         */
        explicit VulkanQueue(QueueType queueType) noexcept;

        VE_DELETE_MOVE_AND_COPY(VulkanQueue);

        /** @brief Calls `Release`. */
        ~VulkanQueue();

        /** @brief Gets the queue for this role from the device, sets its name and creates its timeline.
         * @param context The context that owns the device.
         * @returns `Successful`, or the status code of the step that failed. */
        [[nodiscard]] StatusCode Initialize(VulkanContext *context);

        /** @brief Destroys the timeline. Call this before the device is destroyed, and when the queue is idle. */
        void Release();

        /** @brief Submits the lists, and then signals the timeline of this queue. This also works without any lists.
         *
         * Only the thread that called `Initialize` may call it. If a submit fails, the device is marked as lost, and
         * the value of that submit is never signaled. Memory is only allocated if a submit has more elements than any
         * before it, and more than `Initialize` has reserved.
         * @param lists The recorded lists, in the order in which they run.
         * @param waits The semaphores that the GPU waits for before it starts.
         * @param signals The semaphores that the GPU signals in addition to the timeline.
         * @returns The timeline value that this submit signals. `WaitValue` can wait for it. */
        [[nodiscard]] u64
        Submit(std::span<const VulkanCommandList *const> lists, std::span<const VulkanSemaphoreSubmit> waits, std::span<const VulkanSemaphoreSubmit> signals);

        /** @brief Blocks until the timeline reaches `value`. It returns immediately if the device is lost. While it
         * waits, it logs a warning every few seconds, so that a GPU that hangs is visible in the log. Only the thread
         * that called `Initialize` may call it.
         * @param value A value that `Submit` returned, or 0, which never waits. */
        void WaitValue(u64 value);

        /** @brief Asserts that the calling thread is the one that called `Initialize`. Call this before everything that
         * uses a `VkQueue`, such as submitting, presenting or waiting until the device is idle. All roles are
         * initialized on the same thread, so checking one of them is enough. */
        VE_INLINE void AssertThread() const {
            VASSERT(std::this_thread::get_id() == mSubmitThread, "Only the thread that created the GPU queues may use them.");
        }

        /** @brief Returns the role of the queue. */
        [[nodiscard]] VE_INLINE QueueType Type() const noexcept {
            return mQueueType;
        }

        /** @brief Returns the family that the queue belongs to. */
        [[nodiscard]] VE_INLINE u32 FamilyIndex() const noexcept {
            return mFamilyIndex;
        }

        /** @brief Returns the Vulkan queue. It is null before `Initialize`. */
        [[nodiscard]] VE_INLINE VkQueue Handle() const noexcept {
            return mVkQueueHandle;
        }

        /** @brief Returns the timeline semaphore. It is null before `Initialize`. */
        [[nodiscard]] VE_INLINE VkSemaphore Timeline() const noexcept {
            return mVkTimelineSemaphore;
        }

    private:
        VulkanContext *pContext{ nullptr };
        VkQueue mVkQueueHandle{ VK_NULL_HANDLE };
        VkSemaphore mVkTimelineSemaphore{ VK_NULL_HANDLE };

        /** @brief Everything that `Submit` passes to Vulkan. These are members so that their memory is used again. */
        RendererVector<VkCommandBufferSubmitInfo> mListInfos;
        RendererVector<VkSemaphoreSubmitInfo> mWaitInfos;
        RendererVector<VkSemaphoreSubmitInfo> mSignalInfos;

        /** @brief The value that the next `Submit` signals. */
        u64 mNextValue{ 0 };

        /** @brief The highest value that `WaitValue` has seen the timeline reach. */
        u64 mReachedValue{ 0 };

        u32 mFamilyIndex{ kInvalidQueueFamilyIndex };

        /** @brief The only thread that may use the queue. */
        std::thread::id mSubmitThread{};

        QueueType mQueueType{ QueueType::Count };
    };

} // namespace Vulkyrie
