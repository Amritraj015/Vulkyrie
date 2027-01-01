// Measures the Chase-Lev deque on its own, without the scheduler. Every job that is queued pays for one push and one
// pop, so no benchmark of the job system can be faster than these. If dispatching jobs becomes slower, these benchmarks
// show whether the deque is the cause.

module;

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/benchmark/catch_chronometer.hpp>
#include <catch2/catch_test_macros.hpp>

// Part of the job system's module, so that it can import its internal `job_queue` partition.
module vulkyrie.jobs.job_system;

import std;
import benchmarks.support.benchmark_support;
import vulkyrie.core.types;

using namespace Vulkyrie;

namespace {

    constexpr std::size_t kCapacity = 1024;

} // namespace

TEST_CASE("JobQueue owner-side operations", "[jobs][queue]") {
    JobQueue queue(kCapacity);

    // The most common case: the owning thread pushes one job and takes it back immediately. This is what a thread does
    // as long as no other thread steals its jobs.
    BENCHMARK("Push + pop round trip") {
        const bool pushed = queue.TryPush(u64{ 1 });
        const std::optional<u64> popped = queue.TryPop();
        return pushed && popped.has_value();
    };

    // Fills the whole deque and then empties it from the owner's end. The checks for an empty and a full deque are
    // spread over many jobs here, so the difference between this row and the one above is what those checks cost.
    BENCHMARK_ADVANCED("Fill 1024, drain via TryPop")(Catch::Benchmark::Chronometer meter) {
        meter.measure([&queue] {
            for (u64 i = 0; i < kCapacity; ++i) {
                (void)queue.TryPush(i);
            }

            u64 taken = 0;
            while (queue.TryPop().has_value()) {
                ++taken;
            }

            return taken;
        });
    };

    // The same as the row above, except that the jobs are stolen. No other thread competes for them, so the difference
    // between the two rows is what the CAS of a steal costs on its own.
    BENCHMARK_ADVANCED("Fill 1024, drain via TrySteal")(Catch::Benchmark::Chronometer meter) {
        meter.measure([&queue] {
            for (u64 i = 0; i < kCapacity; ++i) {
                (void)queue.TryPush(i);
            }

            u64 taken = 0;
            while (queue.TrySteal().has_value()) {
                ++taken;
            }

            return taken;
        });
    };
}
