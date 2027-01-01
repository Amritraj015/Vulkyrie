module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.jobs.parallel_for;

import std;
import vulkyrie.jobs.job;
import vulkyrie.jobs.job_system;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief The maximum number of chunks of a `ParallelFor`. It is a constant and doesn't depend on the number of
     * cores, so a loop is split in the same way on every machine. Results that are stored per chunk are therefore
     * identical everywhere. */
    inline constexpr u32 MAX_PARALLEL_FOR_CHUNKS = 1024;

    /** @brief The part `[Begin, End)` of the indices that one chunk covers. */
    struct IndexRange {
    public:
        u32 Begin = 0;
        u32 End = 0;

        [[nodiscard]] constexpr bool operator==(const IndexRange &) const = default;
    };

    /** @brief Returns how many chunks a loop over `count` items is split into. The result only depends on `count`,
     * `grainSize` and `MAX_PARALLEL_FOR_CHUNKS`, never on the hardware. A 4-core and a 32-core machine therefore split
     * a loop in the same way, which deterministic results need.
     * @param count The number of items.
     * @param grainSize The number of items that a chunk should have. 0 counts as 1.
     * @returns `clamp(ceil(count / grainSize), 1, MAX_PARALLEL_FOR_CHUNKS)`, or 0 if `count` is 0.
     */
    [[nodiscard]] constexpr u32 ChunkCountFor(u32 count, u32 grainSize) {
        if (count == 0U) {
            return 0U;
        }

        const u64 grain = std::max<u64>(grainSize, 1U);
        const u64 chunks = (static_cast<u64>(count) + grain - 1U) / grain;
        return static_cast<u32>(std::min<u64>(chunks, MAX_PARALLEL_FOR_CHUNKS));
    }

    /** @brief Returns the range of items that a chunk covers. Together, the chunks cover `[0, count)` exactly once.
     *
     * With `base = count / chunkCount` and `remainder = count % chunkCount`, chunk c covers `[c*base + min(c,
     * remainder), (c+1)*base + min(c+1, remainder))`. So each of the first `remainder` chunks gets one extra item.
     * @param count The number of items.
     * @param chunkCount The number of chunks, from `ChunkCountFor`.
     * @param chunkIndex The chunk, in `[0, chunkCount)`.
     * @returns The range `[Begin, End)` of the chunk.
     */
    [[nodiscard]] constexpr IndexRange ChunkRangeFor(u32 count, u32 chunkCount, u32 chunkIndex) {
        const u32 base = count / chunkCount;
        const u32 remainder = count % chunkCount;
        const u32 begin = chunkIndex * base + std::min(chunkIndex, remainder);
        const u32 end = begin + base + (chunkIndex < remainder ? 1U : 0U);
        return IndexRange{ begin, end };
    }

    /** @brief A callable for `ParallelForRange`. It is called as `fn(chunkIndex, begin, end)` and returns `void`. */
    template <typename TFunc>
    concept ParallelForRangeFunc = std::invocable<TFunc &, u32, u32, u32> && std::same_as<std::invoke_result_t<TFunc &, u32, u32, u32>, void>;

    /** @brief A callable for `ParallelFor`. It is called as `fn(index)` and returns `void`. */
    template <typename TFunc>
    concept ParallelForFunc = std::invocable<TFunc &, u32> && std::same_as<std::invoke_result_t<TFunc &, u32>, void>;

    /** @brief Calls `fn(chunkIndex, begin, end)` once for each chunk, spread over the job system, and returns when
     * every chunk is done. The calling thread runs chunks too.
     *
     * The loop is split in the same way on every machine (see `ChunkCountFor`). Without workers, the chunks run inline
     * in ascending order. Several threads call `fn` at the same time, so it must be thread-safe.
     * @tparam TFunc A callable of the form `fn(u32 chunkIndex, u32 begin, u32 end)`.
     * @param count The number of items.
     * @param grainSize The number of items that a chunk should have.
     * @param fn The function to call for each chunk. For deterministic results, store its output by `chunkIndex` (see
     * `ChunkedOutput`).
     */
    template <ParallelForRangeFunc TFunc> void ParallelForRange(u32 count, u32 grainSize, TFunc &&fn) {
        const u32 chunkCount = ChunkCountFor(count, grainSize);
        if (chunkCount == 0U) {
            return;
        }

        if (chunkCount == 1U) {
            fn(0U, 0U, count);
            return;
        }

        // The chunk jobs capture the callable by reference. That is safe, because this function only returns after the
        // join job, which depends on every chunk.
        const JobHandle join = JobSystem::Create([] {});

        for (u32 chunk = 0; chunk < chunkCount; ++chunk) {
            const IndexRange range = ChunkRangeFor(count, chunkCount, chunk);
            const JobHandle handle = JobSystem::Create([&fn, chunk, range] { fn(chunk, range.Begin, range.End); });
            JobSystem::AddDependency(join, handle);
            JobSystem::Schedule(handle);
        }

        JobSystem::Schedule(join);
        JobSystem::Wait(join);
    }

    /** @brief Calls `fn(index)` for every index in `[0, count)`, spread over the job system, and returns when all calls
     * are done. It splits the loop like `ParallelForRange`.
     * @tparam TFunc A callable of the form `fn(u32 index)`.
     * @param count The number of items.
     * @param grainSize The number of items that a chunk should have.
     * @param fn The function to call for each index. Several threads call it at the same time.
     */
    template <ParallelForFunc TFunc> void ParallelFor(u32 count, u32 grainSize, TFunc &&fn) {
        ParallelForRange(count, grainSize, [&fn](u32 /*chunkIndex*/, u32 begin, u32 end) {
            for (u32 index = begin; index < end; ++index) {
                fn(index);
            }
        });
    }

    /** @brief Collects results from a parallel loop in an order that is always the same, such as the list of pairs from
     * the broadphase.
     *
     * Each chunk writes to its own buffer, and the buffers are merged in ascending chunk order. The result is therefore
     * identical for any number of workers. Use `JobSystem::CurrentWorkerIndex()` only for scratch memory that never
     * ends up in a result.
     *
     * The buffers are on separate cache lines, so `push_back` calls on neighboring chunks don't cause false sharing.
     * @tparam T The type of the collected elements.
     */
    template <typename T> class ChunkedOutput {
    public:
        /** @brief Creates an empty buffer for each chunk.
         * @param chunkCount The number of chunks of the loop, from `ChunkCountFor`.
         */
        explicit ChunkedOutput(u32 chunkCount)
            : _chunks(chunkCount) {
        }

        /** @brief Returns the number of chunk buffers. */
        [[nodiscard]] VE_INLINE u32 ChunkCount() const {
            return static_cast<u32>(_chunks.size());
        }

        /** @brief Returns the buffer of a chunk. The job of a chunk may only use its own buffer.
         * @param chunkIndex The chunk, in `[0, ChunkCount())`.
         */
        [[nodiscard]] VE_INLINE std::vector<T> &Chunk(u32 chunkIndex) {
            return _chunks[chunkIndex].Items;
        }

        /** @brief Returns the buffer of a chunk for reading.
         * @param chunkIndex The chunk, in `[0, ChunkCount())`.
         */
        [[nodiscard]] VE_INLINE const std::vector<T> &Chunk(u32 chunkIndex) const {
            return _chunks[chunkIndex].Items;
        }

        /** @brief Appends the elements of every chunk to `out`, in ascending chunk order. It reserves the memory once.
         * @param out The destination vector. Its existing contents stay.
         */
        void MergeInto(std::vector<T> &out) const {
            std::size_t total = out.size();
            for (const PaddedChunk &chunk : _chunks) {
                total += chunk.Items.size();
            }
            out.reserve(total);

            for (const PaddedChunk &chunk : _chunks) {
                out.insert(out.end(), chunk.Items.begin(), chunk.Items.end());
            }
        }

    private:
        /** @brief A buffer on its own cache line, which prevents false sharing between the vectors of neighboring
         * chunks. */
        struct alignas(VE_CACHE_LINE_SIZE) PaddedChunk {
        public:
            std::vector<T> Items;
        };

        std::vector<PaddedChunk> _chunks;
    };

} // namespace Vulkyrie
