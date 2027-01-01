#pragma once

// heap_allocator.cpp and global_new_delete.cpp share this file. Include it after their imports, because it uses `std`
// and the engine modules but can't import them itself.

namespace Vulkyrie::detail {

    /** @brief Which of the two raw heap paths allocated a block. It is checked when the block is freed. Without this
     * check, freeing a pointer through the wrong path would silently corrupt the counters of the other path. Debug
     * builds only. */
    enum class BlockOwner : u32 { GlobalNew, HeapAllocator };

    /** @brief The header in front of every payload from the engine's two raw heap paths, which are the replaced global
     * `operator new` and `HeapAllocator`.
     *
     * Both only receive a pointer when memory is freed. The header then tells them where the heap's own pointer is, how
     * many bytes the caller asked for, and which subsystem the memory belongs to.
     *
     * `alignas` rounds the size of the header up to a multiple of the heap's alignment. `std::malloc` already returns
     * an aligned pointer, so the payload after the header is aligned too, and an allocation with the default alignment
     * needs no padding. */
    struct alignas(std::max_align_t) AllocationBlockHeader {
        /** @brief How many bytes the caller asked for, which can be less than what was reserved. */
        size_t Size = 0;

        /** @brief The distance from the heap's pointer to the payload. It is stored as an offset instead of a pointer,
         * so that the header fits into a single alignment unit. */
        u32 BaseOffset = 0;

        /** @brief The subsystem that the memory counts for. */
        MemoryTag Tag = MemoryTag::Untagged;

#if defined(VE_DEBUG)
        /** @brief A known value that detects a foreign or corrupted pointer when it is freed. */
        u32 Magic = 0;

        /** @brief The path that allocated the block. Only this path may free it. */
        BlockOwner Owner = BlockOwner::GlobalNew;
#endif
    };

    static_assert(sizeof(AllocationBlockHeader) % alignof(std::max_align_t) == 0, "AllocationBlockHeader must be a whole number of heap alignment units.");

#if defined(VE_DEBUG)
    inline constexpr u32 kAllocationBlockMagic = 0x564C4B59U; // "VLKY"
#endif

    /** @brief Returns the header of a payload pointer. */
    [[nodiscard]] VE_INLINE AllocationBlockHeader *HeaderOf(void *payload) {
        return reinterpret_cast<AllocationBlockHeader *>(static_cast<std::byte *>(payload) - sizeof(AllocationBlockHeader));
    }

    [[nodiscard]] VE_INLINE const AllocationBlockHeader *HeaderOf(const void *payload) {
        return reinterpret_cast<const AllocationBlockHeader *>(static_cast<const std::byte *>(payload) - sizeof(AllocationBlockHeader));
    }

    /** @brief Allocates a block with a header from the process heap, and reports it to the tracker.
     * @param size The payload size in bytes. It is recorded and reported exactly as given.
     * @param alignment The alignment of the payload, which must be a power of two.
     * @param tag The subsystem that the memory counts for.
     * @param owner The path that allocates the block. Only this path may free it.
     * @returns The payload pointer, or nullptr if the heap has no memory left. */
    [[nodiscard]] VE_INLINE void *AllocateBlock(size_t size, size_t alignment, MemoryTag tag, [[maybe_unused]] BlockOwner owner) {
        VASSERT(alignment > 0 && (alignment & (alignment - 1)) == 0, "Allocation alignment must be a power of two.");

        // The header is directly in front of the payload, so the payload needs at least the alignment of the header.
        const size_t effectiveAlignment = std::max(alignment, alignof(AllocationBlockHeader));
        const size_t padding = effectiveAlignment - alignof(AllocationBlockHeader);

        if (size > SIZE_MAX - padding - sizeof(AllocationBlockHeader)) {
            return nullptr;
        }

        // This allocation is deliberately untracked, because the block is reported below under `tag`.
        void *base = std::malloc(size + padding + sizeof(AllocationBlockHeader));

        if (nullptr == base) {
            return nullptr;
        }

        const auto belowPayload = reinterpret_cast<uintptr_t>(base) + sizeof(AllocationBlockHeader);
        auto *payload = reinterpret_cast<std::byte *>((belowPayload + effectiveAlignment - 1) & ~(effectiveAlignment - 1));

        const auto offset = static_cast<size_t>(payload - static_cast<std::byte *>(base));
        VASSERT(offset <= UINT32_MAX, "Allocation alignment is too large for the block header to record.");

        AllocationBlockHeader header{ .Size = size, .BaseOffset = static_cast<u32>(offset), .Tag = tag };
#if defined(VE_DEBUG)
        header.Magic = kAllocationBlockMagic;
        header.Owner = owner;
#endif
        std::construct_at(HeaderOf(payload), header);

        MemoryTracker::OnAllocation(tag, static_cast<i64>(size));

#if VE_MEMORY_DEEP_TRACKING
        MemoryTracker::OnAllocationDeep(payload, tag, static_cast<i64>(size));
#endif

        return payload;
    }

    /** @brief Frees a block to the process heap, and reports that to the tracker.
     * @param payload A pointer from `AllocateBlock`. It must not be nullptr.
     * @param owner The path that frees the block. It must be the one that allocated it.
     * @returns The recorded payload size, for callers that keep their own counters. */
    VE_INLINE size_t ReleaseBlock(void *payload, [[maybe_unused]] BlockOwner owner) noexcept {
        AllocationBlockHeader *header = HeaderOf(payload);

#if defined(VE_DEBUG)
        VASSERT(header->Magic == kAllocationBlockMagic, "Freed a pointer the engine did not allocate, or one whose header was overwritten.");
        VASSERT(header->Owner == owner, "Freed a pointer through the wrong path: global delete and HeapAllocator::Free are not interchangeable.");
#endif

        const size_t size = header->Size;
        const MemoryTag tag = header->Tag;
        void *base = static_cast<std::byte *>(payload) - header->BaseOffset;

#if VE_MEMORY_DEEP_TRACKING
        // Report this before the block is freed. Afterwards, another thread could receive the same address.
        MemoryTracker::OnFreeDeep(payload);
#endif

        std::destroy_at(header);
        std::free(base);

        MemoryTracker::OnFree(tag, static_cast<i64>(size));

        return size;
    }

    /** @brief Returns the recorded payload size of a block.
     * @param payload A pointer from `AllocateBlock`. It must not be nullptr. */
    [[nodiscard]] VE_INLINE size_t BlockSize(const void *payload) {
#if defined(VE_DEBUG)
        VASSERT(HeaderOf(payload)->Magic == kAllocationBlockMagic, "Asked for the size of a pointer the engine did not allocate.");
#endif

        return HeaderOf(payload)->Size;
    }

} // namespace Vulkyrie::detail
