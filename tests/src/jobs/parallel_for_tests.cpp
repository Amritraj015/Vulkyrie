#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.jobs.parallel_for;
import vulkyrie.core.types;
import vulkyrie.jobs.job_system;

using namespace Vulkyrie;

// The division into chunks only depends on the arguments, so the compiler can check it.
static_assert(ChunkCountFor(0, 16) == 0);
static_assert(ChunkCountFor(1, 16) == 1);
static_assert(ChunkCountFor(10, 100) == 1, "grainSize > count yields a single chunk");
static_assert(ChunkCountFor(1000, 10) == 100);
static_assert(ChunkCountFor(1'000'000, 10) == MAX_PARALLEL_FOR_CHUNKS, "chunk count is clamped");
static_assert(ChunkCountFor(100, 0) == 100, "grainSize 0 is treated as 1");
static_assert(ChunkRangeFor(10, 3, 0) == IndexRange{ 0, 4 });
static_assert(ChunkRangeFor(10, 3, 1) == IndexRange{ 4, 7 });
static_assert(ChunkRangeFor(10, 3, 2) == IndexRange{ 7, 10 });

namespace {

    using RangeBody = decltype([](u32, u32, u32) {});
    using IndexBody = decltype([](u32) {});
    using GenericBody = decltype([](auto...) {});
    using NonVoidRangeBody = decltype([](u32, u32, u32) { return 0; });

    /** @brief A body that changes its own state, so its `operator()` isn't const. */
    struct MutableRangeBody {
    public:
        u32 Calls = 0;

        void operator()(u32, u32, u32) {
            ++Calls;
        }
    };

    /** @brief A body that can only be called on an rvalue. ParallelFor calls it on an lvalue, so it must be rejected.
     */
    struct RvalueOnlyRangeBody {
    public:
        void operator()(u32, u32, u32) && {
        }
    };

} // namespace

// Each concept accepts a body with the right number of parameters and rejects the other one.
static_assert(ParallelForRangeFunc<RangeBody>);
static_assert(!ParallelForFunc<RangeBody>);
static_assert(ParallelForFunc<IndexBody>);
static_assert(!ParallelForRangeFunc<IndexBody>);

// A generic body satisfies both concepts.
static_assert(ParallelForRangeFunc<GenericBody>);
static_assert(ParallelForFunc<GenericBody>);

// A body must return void.
static_assert(!ParallelForRangeFunc<NonVoidRangeBody>);

// A body may change its own state, but it must be callable on an lvalue.
static_assert(ParallelForRangeFunc<MutableRangeBody>);
static_assert(!ParallelForRangeFunc<RvalueOnlyRangeBody>);

// The concepts must accept a body that is passed as an lvalue and one that is passed as an rvalue.
static_assert(ParallelForRangeFunc<RangeBody &>);
static_assert(ParallelForFunc<IndexBody &>);

namespace {

    /** @brief The work that the test below runs with different numbers of workers. Each chunk writes to its own buffer,
     * and the buffers are merged in the order of the chunks, so the result must always be the same. */
    [[nodiscard]] std::vector<u64> RunDeterministicWorkload() {
        constexpr u32 kCount = 5000;
        constexpr u32 kGrain = 16;

        const u32 chunkCount = ChunkCountFor(kCount, kGrain);
        ChunkedOutput<u64> output(chunkCount);

        ParallelForRange(kCount, kGrain, [&output](u32 chunkIndex, u32 begin, u32 end) {
            std::vector<u64> &items = output.Chunk(chunkIndex);
            for (u32 i = begin; i < end; ++i) {
                items.push_back((static_cast<u64>(i) * 2654435761ULL) ^ chunkIndex);
            }
        });

        std::vector<u64> merged;
        output.MergeInto(merged);
        return merged;
    }

} // namespace

TEST_CASE("Partition chunks tile [0, count) exactly once with no gap or overlap", "[jobs]") {
    constexpr std::array<std::array<u32, 2>, 7> kCases{ { { 1, 16 }, { 7, 3 }, { 100, 1 }, { 1000, 7 }, { 5000, 16 }, { 37, 100 }, { 100000, 10 } } };

    for (const auto &[count, grain] : kCases) {
        const u32 chunkCount = ChunkCountFor(count, grain);
        REQUIRE(chunkCount >= 1);
        REQUIRE(chunkCount <= MAX_PARALLEL_FOR_CHUNKS);

        std::vector<u32> hits(count, 0);
        u32 expectedBegin = 0;
        for (u32 chunk = 0; chunk < chunkCount; ++chunk) {
            const IndexRange range = ChunkRangeFor(count, chunkCount, chunk);
            REQUIRE(range.Begin == expectedBegin); // Contiguous.
            REQUIRE(range.Begin <= range.End);
            REQUIRE(range.End <= count);
            for (u32 i = range.Begin; i < range.End; ++i) {
                ++hits[i];
            }
            expectedBegin = range.End;
        }
        REQUIRE(expectedBegin == count); // Full coverage.

        u32 mismatches = 0;
        for (const u32 hit : hits) {
            if (hit != 1) {
                ++mismatches;
            }
        }
        REQUIRE(mismatches == 0);
    }
}

TEST_CASE("ParallelForRange with count 0 never invokes the body", "[jobs]") {
    std::atomic<u32> calls{ 0 };
    ParallelForRange(0, 16, [&calls](u32, u32, u32) { calls.fetch_add(1, std::memory_order_relaxed); });
    REQUIRE(calls.load(std::memory_order_relaxed) == 0);
}

TEST_CASE("ParallelForRange with grainSize > count runs one chunk covering everything", "[jobs]") {
    std::atomic<u32> calls{ 0 };
    std::atomic<u32> observedChunk{ 99 };
    std::atomic<u32> observedBegin{ 99 };
    std::atomic<u32> observedEnd{ 0 };

    ParallelForRange(10, 100, [&](u32 chunkIndex, u32 begin, u32 end) {
        calls.fetch_add(1, std::memory_order_relaxed);
        observedChunk.store(chunkIndex, std::memory_order_relaxed);
        observedBegin.store(begin, std::memory_order_relaxed);
        observedEnd.store(end, std::memory_order_relaxed);
    });

    REQUIRE(calls.load(std::memory_order_relaxed) == 1);
    REQUIRE(observedChunk.load(std::memory_order_relaxed) == 0);
    REQUIRE(observedBegin.load(std::memory_order_relaxed) == 0);
    REQUIRE(observedEnd.load(std::memory_order_relaxed) == 10);
}

TEST_CASE("ParallelForRange dispatches every chunk exactly once with the range the partition predicts", "[jobs]") {
    // The test above proves that ChunkRangeFor divides the items correctly. This one proves that each chunk really gets
    // the range that ChunkRangeFor returns for it. If the ranges were mixed up, every index would still be visited
    // exactly once, but all results that are stored per chunk would be in the wrong place.
    constexpr u32 kCount = 1000;
    constexpr u32 kGrain = 7;

    const u32 chunkCount = ChunkCountFor(kCount, kGrain);
    // With a single chunk, ParallelFor takes a shortcut, and this test wouldn't check anything.
    REQUIRE(chunkCount > 1);

    std::vector<std::atomic<u32>> calls(chunkCount);
    std::vector<std::atomic<u32>> observedBegin(chunkCount);
    std::vector<std::atomic<u32>> observedEnd(chunkCount);

    ParallelForRange(kCount, kGrain, [&calls, &observedBegin, &observedEnd](u32 chunkIndex, u32 begin, u32 end) {
        calls[chunkIndex].fetch_add(1, std::memory_order_relaxed);
        observedBegin[chunkIndex].store(begin, std::memory_order_relaxed);
        observedEnd[chunkIndex].store(end, std::memory_order_relaxed);
    });

    u32 mismatches = 0;
    for (u32 chunk = 0; chunk < chunkCount; ++chunk) {
        const IndexRange expected = ChunkRangeFor(kCount, chunkCount, chunk);

        if (calls[chunk].load(std::memory_order_relaxed) != 1 || observedBegin[chunk].load(std::memory_order_relaxed) != expected.Begin ||
            observedEnd[chunk].load(std::memory_order_relaxed) != expected.End) {
            ++mismatches;
        }
    }
    REQUIRE(mismatches == 0);
}

TEST_CASE("ParallelFor visits every index exactly once", "[jobs]") {
    constexpr u32 kCount = 100000;

    auto counts = std::make_unique<std::atomic<u32>[]>(kCount);
    ParallelFor(kCount, 64, [&counts](u32 index) { counts[index].fetch_add(1, std::memory_order_relaxed); });

    u32 mismatches = 0;
    for (u32 i = 0; i < kCount; ++i) {
        if (counts[i].load(std::memory_order_relaxed) != 1) {
            ++mismatches;
        }
    }
    REQUIRE(mismatches == 0);
}

TEST_CASE("ParallelFor with grainSize 0 treats it as 1 and still visits every index once", "[jobs]") {
    // A grain size of 0 is a likely mistake, for example if a setting was never initialized. It must result in chunks
    // of one item, and not in a division by zero.
    constexpr u32 kCount = 512;

    auto counts = std::make_unique<std::atomic<u32>[]>(kCount);
    ParallelFor(kCount, 0, [&counts](u32 index) { counts[index].fetch_add(1, std::memory_order_relaxed); });

    u32 mismatches = 0;
    for (u32 i = 0; i < kCount; ++i) {
        if (counts[i].load(std::memory_order_relaxed) != 1) {
            ++mismatches;
        }
    }
    REQUIRE(mismatches == 0);
}

TEST_CASE("A ParallelFor nested inside another visits every pair exactly once", "[jobs]") {
    // Nested loops could easily cause a deadlock. Each chunk of the outer loop waits for its own inner loop. While a
    // worker waits there, it must run other chunks, even those that belong to the inner loop of another worker.
    constexpr u32 kOuter = 64;
    constexpr u32 kInner = 32;

    auto counts = std::make_unique<std::atomic<u32>[]>(kOuter * kInner);

    ParallelFor(kOuter, 1, [&counts](u32 outer) {
        ParallelFor(kInner, 4, [&counts, outer](u32 inner) { counts[(outer * kInner) + inner].fetch_add(1, std::memory_order_relaxed); });
    });

    u32 mismatches = 0;
    for (u32 i = 0; i < kOuter * kInner; ++i) {
        if (counts[i].load(std::memory_order_relaxed) != 1) {
            ++mismatches;
        }
    }
    REQUIRE(mismatches == 0);
}

TEST_CASE("ChunkedOutput merges in ascending chunk order and keeps the destination's contents", "[jobs]") {
    ChunkedOutput<u32> output(4);
    REQUIRE(output.ChunkCount() == 4);

    // The chunks are filled in the wrong order, and chunks 0 and 2 stay empty. The result must only depend on the index
    // of each chunk. The order in which they are filled changes with the number of workers.
    output.Chunk(3).push_back(30);
    output.Chunk(1).push_back(10);
    output.Chunk(1).push_back(11);

    std::vector<u32> merged{ 99 }; // What is already in the vector must stay.
    output.MergeInto(merged);
    REQUIRE(merged == std::vector<u32>{ 99, 10, 11, 30 });

    // Merging adds to the end of the vector and never clears it.
    output.MergeInto(merged);
    REQUIRE(merged == std::vector<u32>{ 99, 10, 11, 30, 10, 11, 30 });

    const ChunkedOutput<u32> &readOnly = output;
    REQUIRE(readOnly.Chunk(0).empty());
    REQUIRE(readOnly.Chunk(1).size() == 2);
}

TEST_CASE("ParallelForRange output is byte-identical for any worker count", "[jobs]") {
    // Run it with the configuration of the listener first, and compare all other results with this one.
    const std::vector<u64> baseline = RunDeterministicWorkload();
    REQUIRE(baseline.size() == 5000);

    const u32 autoWorkers = std::max(std::thread::hardware_concurrency(), 2U) - 1U;
    const std::array<u32, 4> workerCounts{ 0U, 1U, 2U, autoWorkers };

    for (const u32 workers : workerCounts) {
        JobSystem::Shutdown();

        if (workers > 0) {
            JobSystemConfig config{};
            config.WorkerCount = workers;
            config.PinToCores = false;
            JobSystem::Initialize(config);
        }
        // For 0 workers, don't initialize the job system. The first job then starts one without workers, and the result
        // must be the same.

        REQUIRE(RunDeterministicWorkload() == baseline);
    }

    // Restore the configuration of the listener for the next tests.
    JobSystem::Shutdown();
    JobSystemConfig config{};
    config.PinToCores = false;
    JobSystem::Initialize(config);
}
