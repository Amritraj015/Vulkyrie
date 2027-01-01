module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

#include <volk.h>

module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.memory.memory_tracker;
import vulkyrie.core.types;
import vulkyrie.core.logger;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.allocators.heap_allocator;
import vulkyrie.memory.allocators.untracked_allocator;

namespace Vulkyrie {

    VulkanHostAllocator::VulkanHostAllocator(MemoryTag tag)
        : mHeap{ tag }
        , mCallbacks{ .pUserData = this,
                      .pfnAllocation = &VulkanHostAllocator::allocate,
                      .pfnReallocation = &VulkanHostAllocator::reallocate,
                      .pfnFree = &VulkanHostAllocator::release,
                      .pfnInternalAllocation = &VulkanHostAllocator::notifyInternalAllocation,
                      .pfnInternalFree = &VulkanHostAllocator::notifyInternalFree }
        , mInternalBytes{ 0 } {
    }

    VulkanHostAllocator::~VulkanHostAllocator() {
        const size_t outstanding = mHeap.AllocationCount();

        if (outstanding > 0) {
            VWARN("Vulkan host allocator destroyed with {} allocation(s), {} bytes, still outstanding.", outstanding, mHeap.Used());
        }
    }

    void *VulkanHostAllocator::allocate(void *userData, size_t size, size_t alignment, VkSystemAllocationScope scope) {
        // The scope says how long the driver expects to keep the memory. It isn't recorded, because the tracker counts
        // memory per subsystem and not per lifetime.
        (void)scope;

        return static_cast<VulkanHostAllocator *>(userData)->mHeap.Allocate(size, alignment);
    }

    void *VulkanHostAllocator::reallocate(void *userData, void *original, size_t size, size_t alignment, VkSystemAllocationScope scope) {
        (void)scope;

        return static_cast<VulkanHostAllocator *>(userData)->mHeap.Reallocate(original, size, alignment);
    }

    void VulkanHostAllocator::release(void *userData, void *memory) {
        static_cast<VulkanHostAllocator *>(userData)->mHeap.Free(memory);
    }

    void VulkanHostAllocator::notifyInternalAllocation(void *userData, size_t size, VkInternalAllocationType type, VkSystemAllocationScope scope) {
        // This is only a notification. The driver has allocated this memory itself and will also free it itself.
        (void)type;
        (void)scope;

        auto *self = static_cast<VulkanHostAllocator *>(userData);
        self->mInternalBytes.fetch_add(size, std::memory_order_relaxed);

        MemoryTracker::OnAllocation(self->mHeap.Tag(), static_cast<i64>(size));
    }

    void VulkanHostAllocator::notifyInternalFree(void *userData, size_t size, VkInternalAllocationType type, VkSystemAllocationScope scope) {
        (void)type;
        (void)scope;

        auto *self = static_cast<VulkanHostAllocator *>(userData);
        self->mInternalBytes.fetch_sub(size, std::memory_order_relaxed);

        MemoryTracker::OnFree(self->mHeap.Tag(), static_cast<i64>(size));
    }

} // namespace Vulkyrie
