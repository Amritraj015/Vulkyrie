// Measures whether ParallelFor is worth using, and with which grain size. Each parallel row can be compared directly
// with the serial row above it, because both do the same calculation for the same items. Only the way in which the work
// is distributed is different.
//
// If a parallel row is slower than the serial one, managing the chunks costs more than the work in them. The rows with
// different grain sizes show where that happens.

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

import std;
import benchmarks.support.benchmark_support;
import vulkyrie.jobs.parallel_for;
import vulkyrie.core.types;

using namespace Vulkyrie;

namespace {

    constexpr u32 kItems = 10000;

    /** Grain sizes that cover the whole range for kItems. A grain size of 1 reaches the limit of 1,024 chunks, which
     * means maximum parallelism and maximum overhead. With 4,096, only three chunks are left. */
    constexpr std::array<u32, 4> kGrainSizes{ 1U, 32U, 256U, 4096U };

    /** @brief The work that every row of this file does, as a plain serial loop.
     * @returns The sum. The caller must use it, so that the compiler doesn't remove the loop.
     */
    [[nodiscard]] u64 SerialWorkload() {
        u64 accumulator = 0;

        for (u32 i = 0; i < kItems; ++i) {
            accumulator += Bench::BusyWork(i, Bench::SMALL_WORK);
        }

        return accumulator;
    }

    /** @brief The same work with ParallelForRange. Each chunk calculates its own sum and only adds it to the shared
     * atomic once, at the end. If every item changed the atomic, the benchmark would measure the contention on it and
     * not the loop.
     * @param grainSize The target number of items per chunk.
     * @returns The sum. The caller must use it, so that the compiler doesn't remove the loop.
     */
    [[nodiscard]] u64 ParallelWorkload(u32 grainSize) {
        alignas(Bench::SHARED_ALIGNMENT) std::atomic<u64> accumulator{ 0 };

        ParallelForRange(kItems, grainSize, [&accumulator](u32 /*chunkIndex*/, u32 begin, u32 end) {
            u64 local = 0;

            for (u32 i = begin; i < end; ++i) {
                local += Bench::BusyWork(i, Bench::SMALL_WORK);
            }

            accumulator.fetch_add(local, std::memory_order_relaxed);
        });

        return accumulator.load(std::memory_order_relaxed);
    }

} // namespace

TEST_CASE("ParallelFor against a serial loop", "[jobs][parallel-for]") {
    BENCHMARK("Serial loop, 10000 items") {
        return SerialWorkload();
    };

    for (const u32 grain : kGrainSizes) {
        BENCHMARK("ParallelForRange, grain " + std::to_string(grain)) {
            return ParallelWorkload(grain);
        };
    }
}

TEST_CASE("ParallelFor scales with worker count", "[jobs][parallel-for][scaling]") {
    // The same work and the same grain size, with one row per pool size. The synchronous row runs the loop through
    // ParallelFor without any workers. The difference between that row and the serial loop above is the cost of
    // dividing the work into chunks.
    constexpr u32 kGrain = 64;

    for (const u32 workers : Bench::ScalingWorkerCounts()) {
        const Bench::JobSystemScope scope(workers);

        BENCHMARK("10000 items of SMALL_WORK - " + Bench::WorkerLabel(workers)) {
            return ParallelWorkload(kGrain);
        };
    }
}
