// Tests for the Chase-Lev deque of the job system with a single thread. The stress test in job_queue_stress_tests.cpp
// shows that no value is lost or taken twice, but not in which order they are taken. These tests check what the
// scheduler relies on:
// - The owner gets the newest value, whose data is most likely still in the cache.
// - A thief gets the oldest value.
// - A push only fails if the queue is full. The scheduler then runs the job immediately.
// - The queue still works after each of these cases.

module;

#include <catch2/catch_test_macros.hpp>

// This file belongs to the module of the job system, so that it can import its private `job_queue` partition.
module vulkyrie.jobs.job_system;

import std;
import vulkyrie.core.types;

using namespace Vulkyrie;

TEST_CASE("An empty JobQueue yields nothing and stays usable afterwards", "[jobs]") {
    JobQueue queue(4);

    REQUIRE(queue.LooksEmpty());
    REQUIRE_FALSE(queue.TryPop().has_value());
    REQUIRE_FALSE(queue.TrySteal().has_value());

    // The failed pop has decremented `bottom` and must have restored it. Otherwise, the queue would use wrong indices
    // from now on, or would claim to contain values.
    REQUIRE(queue.TryPush(u64{ 7 }));
    REQUIRE_FALSE(queue.LooksEmpty());

    const std::optional<u64> popped = queue.TryPop();
    REQUIRE(popped.has_value());
    REQUIRE(*popped == 7);
    REQUIRE(queue.LooksEmpty());
}

TEST_CASE("The owner pops in LIFO order while thieves steal in FIFO order", "[jobs]") {
    JobQueue queue(8);

    for (u64 i = 0; i < 4; ++i) {
        REQUIRE(queue.TryPush(i));
    }

    // The owner gets the newest value first.
    const std::optional<u64> newest = queue.TryPop();
    REQUIRE(newest.has_value());
    REQUIRE(*newest == 3);

    // A thief gets the oldest value first.
    const std::optional<u64> oldest = queue.TrySteal();
    REQUIRE(oldest.has_value());
    REQUIRE(*oldest == 0);

    const std::optional<u64> secondOldest = queue.TrySteal();
    REQUIRE(secondOldest.has_value());
    REQUIRE(*secondOldest == 1);

    // Only one value is left, so the owner must use a CAS, as a thief does. No other thread competes for it here, so
    // the CAS must succeed.
    const std::optional<u64> last = queue.TryPop();
    REQUIRE(last.has_value());
    REQUIRE(*last == 2);

    REQUIRE(queue.LooksEmpty());
    REQUIRE_FALSE(queue.TrySteal().has_value());
}

TEST_CASE("JobQueue rejects a push only once it holds its full capacity", "[jobs]") {
    constexpr std::size_t kCapacity = 8;
    JobQueue queue(kCapacity);

    for (u64 i = 0; i < kCapacity; ++i) {
        // The whole capacity must be usable, and not one slot less.
        REQUIRE(queue.TryPush(i));
    }

    REQUIRE_FALSE(queue.TryPush(u64{ 999 })); // The queue is full now.

    // After one value was taken, exactly one more must fit.
    REQUIRE(queue.TrySteal().has_value());
    REQUIRE(queue.TryPush(u64{ 999 }));
    REQUIRE_FALSE(queue.TryPush(u64{ 1000 }));
}

TEST_CASE("JobQueue indices wrap past its capacity without losing or aliasing values", "[jobs]") {
    constexpr std::size_t kCapacity = 4;
    constexpr u32 kRounds = 100; // 200 pushes into 4 slots, so the index wraps around 50 times.

    JobQueue queue(kCapacity);

    u64 value = 0;
    for (u32 round = 0; round < kRounds; ++round) {
        const u64 first = value++;
        const u64 second = value++;

        REQUIRE(queue.TryPush(first));
        REQUIRE(queue.TryPush(second));

        const std::optional<u64> stolen = queue.TrySteal();
        REQUIRE(stolen.has_value());
        REQUIRE(*stolen == first);

        const std::optional<u64> popped = queue.TryPop();
        REQUIRE(popped.has_value());
        REQUIRE(*popped == second);

        REQUIRE(queue.LooksEmpty());
    }
}
