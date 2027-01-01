module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.memory.memory_tracker;

import std;
import vulkyrie.memory.memory_record;
import vulkyrie.memory.memory_tag;
import vulkyrie.core.types;

// These modules are private. Nothing in them is exported.
export import :internal.callstack;

// Nothing in this namespace is exported, so importers can't use it.
namespace Vulkyrie {

    /** @brief The assumed cache line size, which keeps the counters of different subsystems on separate lines. It has
     * the same value as `VE_CACHE_LINE_SIZE` in `jobs/job.cppm`. It isn't imported from there, because the memory
     * library is a lower layer than the job system and must not depend on it. */
    inline constexpr std::size_t VE_MEMORY_CACHE_LINE_SIZE = 64;

    /** @brief The counters of one subsystem, which are always on, in Release too. They use relaxed atomics, so counting
     * an allocation only takes a few nanoseconds.
     *
     * Each subsystem has its own cache lines, which prevents false sharing. Otherwise, the fourteen tags would fit into
     * about 7 cache lines. An allocation by a physics worker could then invalidate the line that a render worker is
     * writing to, which would make the counters much slower. */
    struct alignas(VE_MEMORY_CACHE_LINE_SIZE) SubsystemCounters {
        /** @brief @brief The bytes that are currently allocated. */
        std::atomic<i64> CurrentBytes{ 0 };
        /** @brief @brief The number of live allocations. */
        std::atomic<i64> LiveAllocations{ 0 };
        /** @brief @brief All bytes that were ever allocated. */
        std::atomic<i64> TotalAllocated{ 0 };
        /** @brief @brief All bytes that were ever freed. */
        std::atomic<i64> TotalFreed{ 0 };
        /** @brief @brief The highest value that `CurrentBytes` has ever reached. */
        std::atomic<i64> PeakBytes{ 0 };

        /** @brief @brief The bytes that the subsystem's pools have reserved, whether they are in use or not. */
        std::atomic<i64> PoolReserved{ 0 };
        /** @brief @brief The bytes in those pools that are currently in use. */
        std::atomic<i64> PoolUsed{ 0 };
        /** @brief @brief The highest value that `PoolUsed` has ever reached. */
        std::atomic<i64> PoolPeakUsed{ 0 };
    };

    static_assert(sizeof(SubsystemCounters) == VE_MEMORY_CACHE_LINE_SIZE, "SubsystemCounters is expected to occupy exactly one cache line.");

    namespace detail {

        /** @brief The counters of all subsystems.
         *
         * They are an `inline` variable in this file so that the functions below can be inlined. Those functions run on
         * every heap allocation and on every allocation from one of the engine's allocators, where a call into another
         * file would take longer than the atomic operation itself.
         *
         * `constinit` makes sure that the counters are valid before any global is constructed, so allocations that
         * happen before `main` are counted too. */
        inline constinit std::array<SubsystemCounters, MemoryTagCount> gSubsystemCounters{};

        /** @brief Returns the counters of a subsystem. */
        [[nodiscard]] VE_INLINE SubsystemCounters &CountersFor(MemoryTag tag) {
            return gSubsystemCounters[static_cast<std::size_t>(tag)];
        }

    } // namespace detail

} // namespace Vulkyrie

export namespace Vulkyrie {

    /** @brief The memory tracker. It has atomic counters for each `MemoryTag`, separate counters for reserved pools,
     * and an optional table of all allocations, which finds leaks and hot spots.
     *
     * All functions are static, and all state is in static storage that is constant-initialized. It is therefore valid
     * before any global is constructed, and allocations that happen before `main` are counted too.
     *
     * The tracker never uses the replaced `operator new` for its own data. The memory of the table comes from
     * `UntrackedAllocator`, because otherwise recording an allocation would itself be an allocation.
     */
    class MemoryTracker final {
    public:
        MemoryTracker() = delete;

        // --- Cheap tier ---------------------------------------------------------------------------------

        /** @brief Records an allocation. It is defined here so that it can be inlined, because it runs on every heap
         * allocation of the process, and a call would take longer than the work itself.
         * @param tag The subsystem that the allocation counts for.
         * @param size The payload size in bytes.
         */
        static VE_INLINE void OnAllocation(MemoryTag tag, i64 size) {
            SubsystemCounters &counters = detail::CountersFor(tag);

            counters.TotalAllocated.fetch_add(size, std::memory_order_relaxed);
            counters.LiveAllocations.fetch_add(1, std::memory_order_relaxed);

            const i64 current = counters.CurrentBytes.fetch_add(size, std::memory_order_relaxed) + size;

            // Do a plain load before the read-modify-write. Once the peak no longer rises, this is only a cheap load
            // and a branch that isn't taken, instead of a second read-modify-write.
            if (current > counters.PeakBytes.load(std::memory_order_relaxed)) {
                counters.PeakBytes.fetch_max(current, std::memory_order_relaxed);
            }
        }

        /** @brief Records a free.
         * @param tag The subsystem that the allocation counted for.
         * @param size The payload size in bytes, as it was recorded for the allocation.
         */
        static VE_INLINE void OnFree(MemoryTag tag, i64 size) {
            SubsystemCounters &counters = detail::CountersFor(tag);

            counters.TotalFreed.fetch_add(size, std::memory_order_relaxed);
            counters.LiveAllocations.fetch_sub(1, std::memory_order_relaxed);
            counters.CurrentBytes.fetch_sub(size, std::memory_order_relaxed);
        }

        /** @brief Logs a table with the current, peak, live and total values of each subsystem through `VINFO`. The
         * rows are in the order of the enum, so reports are easy to compare. */
        static void ReportToLog();

        /** @brief Returns the bytes of a subsystem that are currently allocated. */
        [[nodiscard]] static i64 CurrentBytes(MemoryTag tag);

        /** @brief Returns the highest number of bytes that a subsystem ever had allocated at once. */
        [[nodiscard]] static i64 PeakBytes(MemoryTag tag);

        /** @brief Returns the number of live allocations of a subsystem. */
        [[nodiscard]] static i64 LiveAllocations(MemoryTag tag);

        /** @brief Returns all bytes that a subsystem has ever allocated. */
        [[nodiscard]] static i64 TotalAllocated(MemoryTag tag);

        /** @brief Returns all bytes that a subsystem has ever freed. */
        [[nodiscard]] static i64 TotalFreed(MemoryTag tag);

        // --- Reserved pools -----------------------------------------------------------------------------
        //
        // Allocator-toolkit pools take one large block up front and sub-allocate from it. Counting that block as
        // ordinary heap would make a subsystem look like it is holding memory it has not handed out, and counting
        // each sub-allocation on top would double-count the same bytes. Pools therefore take their backing memory
        // untracked and report it through this channel instead, so "heap" and "reserved by a pool" stay separable.

        /** @brief Records that a pool has allocated backing memory. This is rare, because it only happens once per
         * chunk.
         * @param tag The subsystem that the pool belongs to.
         * @param bytes The size of the allocated block. */
        static VE_INLINE void OnPoolReserve(MemoryTag tag, i64 bytes) {
            detail::CountersFor(tag).PoolReserved.fetch_add(bytes, std::memory_order_relaxed);
        }

        /** @brief Records that a pool has freed backing memory.
         * @param tag The subsystem that the pool belongs to.
         * @param bytes The size of the freed block. */
        static VE_INLINE void OnPoolRelease(MemoryTag tag, i64 bytes) {
            detail::CountersFor(tag).PoolReserved.fetch_sub(bytes, std::memory_order_relaxed);
        }

        /** @brief Records an allocation from a pool. It is defined here so that it can be inlined, because it runs on
         * every allocation from one of the engine's allocators. Rebuilding a frame graph alone calls it well over a
         * hundred times.
         * @param tag The subsystem that the pool belongs to.
         * @param bytes The size of the allocation. */
        static VE_INLINE void OnPoolAllocate(MemoryTag tag, i64 bytes) {
            SubsystemCounters &counters = detail::CountersFor(tag);
            const i64 used = counters.PoolUsed.fetch_add(bytes, std::memory_order_relaxed) + bytes;

            // As in OnAllocation, a plain load avoids the second read-modify-write once the peak no longer rises.
            if (used > counters.PoolPeakUsed.load(std::memory_order_relaxed)) {
                counters.PoolPeakUsed.fetch_max(used, std::memory_order_relaxed);
            }
        }

        /** @brief Records that memory was returned to a pool.
         * @param tag The subsystem that the pool belongs to.
         * @param bytes The number of bytes that were returned. */
        static VE_INLINE void OnPoolFree(MemoryTag tag, i64 bytes) {
            detail::CountersFor(tag).PoolUsed.fetch_sub(bytes, std::memory_order_relaxed);
        }

        /** @brief Returns the bytes that the pools of a subsystem have reserved. */
        [[nodiscard]] static i64 PoolReservedBytes(MemoryTag tag);

        /** @brief Returns the bytes in the pools of a subsystem that are currently in use. */
        [[nodiscard]] static i64 PoolUsedBytes(MemoryTag tag);

        /** @brief Returns the highest number of bytes in the pools of a subsystem that were ever in use at once. */
        [[nodiscard]] static i64 PoolPeakUsedBytes(MemoryTag tag);

        // --- Deep tier ----------------------------------------------------------------------------------

        /** @brief Returns whether the build has the table of all allocations. This is defined in the .cpp file, so that
         * every caller gets the same answer, even if `VE_MEMORY_DEEP_TRACKING` has a different value in its own file.
         */
        [[nodiscard]] constexpr static VE_INLINE bool DeepTrackingEnabled() {
#if VE_MEMORY_DEEP_TRACKING
            return true;
#else
            return false;
#endif
        }

        /** @brief Adds an allocation to the table. It does nothing if the build has no such table.
         * @param address The payload pointer that the caller received.
         * @param tag The subsystem that the allocation counts for.
         * @param size The payload size in bytes. */
        static void OnAllocationDeep(void *address, MemoryTag tag, i64 size);

        /** @brief Removes an allocation from the table. It does nothing if the build has no such table, and ignores
         * pointers that aren't in it, because memory may have been allocated before the table existed.
         * @param address The payload pointer that is being freed. */
        static void OnFreeDeep(void *address);

        /** @brief Returns every allocation that hasn't been freed yet, in no particular order. The result uses
         * untracked memory, so this call doesn't change the numbers that it reports. */
        [[nodiscard]] static UntrackedVector<AllocationRecord> LiveAllocationRecords();

        /** @brief Returns the totals of everything that hasn't been freed yet, without creating a list of the
         * allocations. */
        [[nodiscard]] static LeakSummary CollectLeakSummary();

        /** @brief Returns the call sites with the most bytes that haven't been freed yet, starting with the largest.
         *
         * This requires `VE_MEMORY_CALLSTACKS`. Without callstacks, the call sites are unknown and the result is empty.
         *
         * @param limit The maximum number of call sites to return. */
        [[nodiscard]] static UntrackedVector<AllocationSite> TopAllocationSites(std::size_t limit);

        /** @brief Logs everything that hasn't been freed yet: the totals, the values of each subsystem and the largest
         * call sites.
         *
         * Not everything in this report is a leak. `MemorySystem::Shutdown` calls it before static destruction, when
         * the logger, the profiler and every other global still hold memory. To look for leaks, call it after a block
         * of code that should have freed all of its memory.
         *
         * @param maxSites The maximum number of call sites to list. */
        static void ReportOutstandingToLog(std::size_t maxSites = 16);
    };

} // namespace Vulkyrie
