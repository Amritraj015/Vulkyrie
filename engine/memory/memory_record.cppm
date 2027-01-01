export module vulkyrie.memory.memory_record;

import std;
import vulkyrie.memory.allocators.untracked_allocator;
import vulkyrie.memory.memory_tag;

// NOTE: This module only imports `untracked_allocator` and `memory_tag`. The memory tracker uses these types for its
// own data, which is a lower layer than `vulkyrie.core.types`.
export namespace Vulkyrie {

    /** @brief The maximum number of stack frames that are captured per allocation if `VE_MEMORY_CALLSTACKS` is on. This
     * is deep enough to reach engine code behind the allocator functions, but still keeps each record small. */
    inline constexpr std::uint32_t VE_MEMORY_CALLSTACK_DEPTH = 16;

    /** @brief A container that the tracker can fill without allocating through the path that it tracks. */
    template <typename T> using UntrackedVector = std::vector<T, UntrackedAllocator<T>>;

    /** @brief One live allocation in the table of all allocations. */
    struct AllocationRecord {
    public:
        /** @brief The payload address that the caller received. */
        void *Address = nullptr;

        /** @brief The payload size in bytes, without the header. */
        std::size_t Size = 0;

        /** @brief The subsystem that the allocation counts for. */
        MemoryTag Tag = MemoryTag::Untagged;

        /** @brief The hash of the id of the thread that allocated the memory. It helps to find memory that one thread
         * allocates and another one frees. */
        std::uint32_t ThreadId = 0;

        /** @brief The time of the allocation, in nanoseconds since the first recorded one. It tells a leak that has
         * existed since startup from one that appeared in a certain frame. */
        std::uint64_t TimestampNanos = 0;

        /** @brief The hash of the call site. It is 0 if callstacks aren't captured. */
        std::uint64_t SiteHash = 0;
    };

    /** @brief The totals for one call site, which is identified by its callstack. */
    struct AllocationSite {
    public:
        /** @brief Hash identifying this site. */
        std::uint64_t Hash = 0;

        /** @brief The captured return addresses, starting with the innermost frame. */
        std::array<void *, VE_MEMORY_CALLSTACK_DEPTH> Frames{};

        /** @brief Number of valid entries in `Frames`. */
        std::uint32_t FrameCount = 0;

        /** @brief The subsystem that the first allocation from this site counts for. */
        MemoryTag Tag = MemoryTag::Untagged;

        /** @brief How many bytes from this site haven't been freed yet. Use it to look for leaks. */
        std::int64_t LiveBytes = 0;

        /** @brief How many allocations from this site haven't been freed yet. */
        std::int64_t LiveCount = 0;

        /** @brief How many bytes this site has ever allocated. Use it to find code that allocates too often. */
        std::int64_t TotalBytes = 0;

        /** @brief How many allocations this site has ever made. */
        std::int64_t TotalCount = 0;
    };

    /** @brief The totals of everything in the table that hasn't been freed yet. */
    struct LeakSummary {
    public:
        /** @brief The number of live allocations. */
        std::int64_t Count = 0;

        /** @brief The number of live bytes. */
        std::int64_t Bytes = 0;

        /** @brief The live bytes of each subsystem, indexed by `MemoryTag`. */
        std::array<std::int64_t, MemoryTagCount> BytesByTag{};
    };

} // namespace Vulkyrie
