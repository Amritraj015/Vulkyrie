// A stress test for the Chase-Lev deque of the job system. It checks that each value is taken exactly once, either by
// the owner or by a thief, so that none is lost and none is taken twice.
//
// ThreadSanitizer can't replace this test. It shows that the relaxed atomics contain no data race, but it doesn't model
// the two seq_cst fences that the order of the operations depends on.

module;

#include <catch2/catch_test_macros.hpp>

// This file belongs to the module of the job system, so that it can import its private `job_queue` partition.
module vulkyrie.jobs.job_system;

import std;
import vulkyrie.core.types;

using namespace Vulkyrie;

TEST_CASE("JobQueue delivers every pushed value exactly once under owner/thief contention", "[jobs]") {
    constexpr u64 kItems = 2'000'000;
    constexpr u32 kThieves = 4;

    JobQueue queue(1024);
    std::atomic<bool> stop{ false };
    std::vector<std::vector<u64>> stolenPerThief(kThieves);
    std::vector<u64> ownerTaken;

    {
        std::vector<std::jthread> thieves;
        thieves.reserve(kThieves);
        for (u32 t = 0; t < kThieves; ++t) {
            thieves.emplace_back([&queue, &stop, &stolenPerThief, t] {
                std::vector<u64> &stolen = stolenPerThief[t];
                while (!stop.load(std::memory_order_relaxed)) {
                    if (const auto value = queue.TrySteal()) {
                        stolen.push_back(*value);
                    } else {
                        std::this_thread::yield();
                    }
                }
                // Take everything that is left after the owner has stopped pushing.
                while (const auto value = queue.TrySteal()) {
                    stolen.push_back(*value);
                }
            });
        }

        for (u64 i = 0; i < kItems; ++i) {
            // If the queue is full, the owner takes a value itself. The scheduler does the same when it runs a job
            // immediately.
            while (!queue.TryPush(i)) {
                if (const auto value = queue.TryPop()) {
                    ownerTaken.push_back(*value);
                }
            }
            // Mix pushes and pops of the owner, so that it also competes with the thieves for the last value.
            if ((i & 1U) == 0U) {
                if (const auto value = queue.TryPop()) {
                    ownerTaken.push_back(*value);
                }
            }
        }

        while (const auto value = queue.TryPop()) {
            ownerTaken.push_back(*value);
        }

        stop.store(true, std::memory_order_relaxed);
        // The jthreads are joined here. Each thief empties the queue before it ends.
    }

    // Check once more after the threads have ended, in case a pop and a steal competed for the last value and both gave
    // up.
    while (const auto value = queue.TryPop()) {
        ownerTaken.push_back(*value);
    }

    std::vector<u8> seen(kItems, 0);
    u64 duplicated = 0;
    for (const u64 value : ownerTaken) {
        if (seen[value]++ != 0) {
            ++duplicated;
        }
    }
    for (const std::vector<u64> &stolen : stolenPerThief) {
        for (const u64 value : stolen) {
            if (seen[value]++ != 0) {
                ++duplicated;
            }
        }
    }

    u64 lost = 0;
    for (u64 i = 0; i < kItems; ++i) {
        if (seen[i] == 0) {
            ++lost;
        }
    }

    REQUIRE(lost == 0);
    REQUIRE(duplicated == 0);
}
