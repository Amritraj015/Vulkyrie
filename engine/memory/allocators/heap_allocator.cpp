module;

#include "vulkyrie_macros.hpp"

#include <cstddef>
#include <cstdint>

module vulkyrie.memory.allocators.heap_allocator;

import std;
import vulkyrie.core.logger;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.core.types;

#include "allocation_block.hpp"

namespace Vulkyrie {

    HeapAllocator::HeapAllocator(MemoryTag tag)
        : mUsed{ 0 }
        , mAllocationCount{ 0 }
        , mHighWaterMark{ 0 }
        , mTag{ tag } {
    }

    HeapAllocator::~HeapAllocator() {
        VASSERT(mAllocationCount.load(std::memory_order_relaxed) == 0, "Heap allocator destroyed with allocations still outstanding.");
    }

    void *HeapAllocator::Allocate(size_t size, size_t alignment) {
        // Allocations of 0 bytes still get their own address, so no two of them are ever equal.
        const size_t payloadSize = std::max(size, size_t{ 1 });

        // Use the allocator's own tag and not the memory scope of the calling thread. A driver may call this from its
        // own threads, which have no scope.
        void *payload = detail::AllocateBlock(payloadSize, alignment, mTag, detail::BlockOwner::HeapAllocator);

        if (nullptr == payload) {
            return nullptr;
        }

        const size_t used = mUsed.fetch_add(payloadSize, std::memory_order_relaxed) + payloadSize;
        mAllocationCount.fetch_add(1, std::memory_order_relaxed);

        // Do a plain load first. Once the peak no longer rises, this is only a load and a branch that isn't taken,
        // instead of a second read-modify-write.
        if (used > mHighWaterMark.load(std::memory_order_relaxed)) {
            mHighWaterMark.fetch_max(used, std::memory_order_relaxed);
        }

        return payload;
    }

    void *HeapAllocator::Reallocate(void *pointer, size_t size, size_t alignment) {
        if (nullptr == pointer) {
            return Allocate(size, alignment);
        }

        if (0 == size) {
            Free(pointer);

            return nullptr;
        }

        void *replacement = Allocate(size, alignment);

        if (nullptr == replacement) {
            // If the resize fails, the original allocation stays as it is.
            return nullptr;
        }

        std::memcpy(replacement, pointer, std::min(SizeOf(pointer), size));

        Free(pointer);

        return replacement;
    }

    void HeapAllocator::Free(void *pointer) {
        if (nullptr == pointer) {
            return;
        }

        const size_t size = detail::ReleaseBlock(pointer, detail::BlockOwner::HeapAllocator);

        mUsed.fetch_sub(size, std::memory_order_relaxed);
        mAllocationCount.fetch_sub(1, std::memory_order_relaxed);
    }

    size_t HeapAllocator::SizeOf(const void *pointer) {
        VASSERT(pointer != nullptr, "Heap allocator asked for the size of a null pointer.");

        return detail::BlockSize(pointer);
    }

} // namespace Vulkyrie
