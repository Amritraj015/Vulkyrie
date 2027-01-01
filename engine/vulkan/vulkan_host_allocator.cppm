module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_host_allocator;

import std;
import vulkyrie.memory.allocators.heap_allocator;
import vulkyrie.memory.memory_tag;

namespace Vulkyrie {

    /** @brief Makes a `HeapAllocator` available to the Vulkan driver, as a `VkAllocationCallbacks`.
     *
     * The driver uses it for the CPU memory that it needs internally. GPU memory isn't part of this. The memory
     * allocator handles that. If every Vulkan function that accepts these callbacks receives them, all of this CPU
     * memory counts for a single memory tag.
     *
     * This class only translates between Vulkan's callbacks and the allocator. `HeapAllocator` contains all rules about
     * sizes, alignment and reallocation.
     *
     * It is thread-safe, which Vulkan requires of the callbacks. */
    class VulkanHostAllocator final {
    public:
        /** @brief Creates the callbacks.
         * @param tag The subsystem that the driver's allocations count for. */
        explicit VulkanHostAllocator(MemoryTag tag = MemoryTag::Rendering);

        ~VulkanHostAllocator();

        // This object can't be copied or moved, because pUserData points to it.
        VE_DELETE_MOVE_AND_COPY(VulkanHostAllocator);

        /** @brief Returns the callbacks for `vkCreateInstance` and every other Vulkan function that accepts them.
         * @returns A pointer that is valid as long as this object exists. This object must outlive every Vulkan object
         * that was created with it, because the driver also uses the callbacks to destroy objects. */
        [[nodiscard]] VE_INLINE const VkAllocationCallbacks *Callbacks() const noexcept {
            return &mCallbacks;
        }

        /** @brief Returns how many bytes the driver currently has allocated through these callbacks. */
        [[nodiscard]] VE_INLINE size_t LiveBytes() const noexcept {
            return mHeap.Used();
        }

        /** @brief Returns how many allocations haven't been freed yet. If this isn't 0 after everything was destroyed,
         * either the driver has a leak, or an object was created with these callbacks and destroyed without them. */
        [[nodiscard]] VE_INLINE size_t LiveAllocations() const noexcept {
            return mHeap.AllocationCount();
        }

        /** @brief Returns the highest value that `LiveBytes()` has ever reached. */
        [[nodiscard]] VE_INLINE size_t HighWaterMark() const noexcept {
            return mHeap.HighWaterMark();
        }

        /** @brief Returns how many bytes the driver has allocated in its own way, without these callbacks. This is only
         * for information, because the engine doesn't own this memory. */
        [[nodiscard]] VE_INLINE size_t InternalBytes() const noexcept {
            return mInternalBytes.load(std::memory_order_relaxed);
        }

    private:
        static VKAPI_ATTR void *VKAPI_CALL allocate(void *userData, size_t size, size_t alignment, VkSystemAllocationScope scope);

        static VKAPI_ATTR void *VKAPI_CALL reallocate(void *userData, void *original, size_t size, size_t alignment, VkSystemAllocationScope scope);

        static VKAPI_ATTR void VKAPI_CALL release(void *userData, void *memory);

        static VKAPI_ATTR void VKAPI_CALL notifyInternalAllocation(void *userData, size_t size, VkInternalAllocationType type, VkSystemAllocationScope scope);

        static VKAPI_ATTR void VKAPI_CALL notifyInternalFree(void *userData, size_t size, VkInternalAllocationType type, VkSystemAllocationScope scope);

        /** @brief The allocator that the driver's CPU memory comes from. */
        HeapAllocator mHeap;

        /** @brief The callbacks that `Callbacks()` returns. */
        VkAllocationCallbacks mCallbacks;

        /** @brief The bytes that the driver has allocated without these callbacks. */
        std::atomic<size_t> mInternalBytes;
    };

} // namespace Vulkyrie
