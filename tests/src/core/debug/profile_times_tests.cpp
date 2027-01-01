#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.types;

#if VE_PROFILING

using namespace Vulkyrie;

namespace {

    /** @brief Fills a history with times of 1 ms and some slow times of 50 ms.
     * @param count How many times to add.
     * @param slow How many of them are slow. They are distributed evenly. */
    [[nodiscard]] TimeHistory historyOf(u32 count, u32 slow) {
        TimeHistory history;

        for (u32 i = 0; i < count; ++i) {
            // Distribute the slow times evenly.
            const bool isSlow = (i + 1) * slow / count != i * slow / count;
            history.Add(isSlow ? 50.0F : 1.0F);
        }

        return history;
    }

} // namespace

TEST_CASE("TimeHistory - an empty one has no times and a summary of zeroes", "[core][profiler]") {
    const TimeHistory history;
    const TimeSummary summary = history.Summarize();

    REQUIRE(history.Count() == 0);
    REQUIRE(history.Latest() == 0.0F);
    REQUIRE(summary.Average == 0.0F);
    REQUIRE(summary.Percentile99 == 0.0F);
    REQUIRE(summary.Worst == 0.0F);
}

TEST_CASE("TimeHistory - one time is the average, the 99% and the worst", "[core][profiler]") {
    TimeHistory history;
    history.Add(3.5F);
    const TimeSummary summary = history.Summarize();

    REQUIRE(history.Count() == 1);
    REQUIRE(history.At(0) == 3.5F);
    REQUIRE(history.Latest() == 3.5F);
    REQUIRE(summary.Average == 3.5F);
    REQUIRE(summary.Percentile99 == 3.5F);
    REQUIRE(summary.Worst == 3.5F);
}

TEST_CASE("TimeHistory - 99 of 100 times are at most the percentile", "[core][profiler]") {
    struct Case final {
        u32 Count;
        u32 Slow;
        f32 Average;
        f32 Percentile99;
    };

    // If 1 of 99 times is slow, that is more than 1%. If 1 of 100 is slow, it is exactly 1%.
    const Case expected = GENERATE(Case{ 99, 0, 1.0F, 1.0F },
                                   Case{ 99, 1, 148.0F / 99.0F, 50.0F },
                                   Case{ 100, 1, 1.49F, 1.0F },
                                   Case{ 100, 2, 1.98F, 50.0F },
                                   Case{ 1000, 1, 1.049F, 1.0F },
                                   Case{ 1000, 10, 1.49F, 1.0F },
                                   Case{ 1000, 11, 1.539F, 50.0F });
    CAPTURE(expected.Count, expected.Slow);

    const TimeHistory history = historyOf(expected.Count, expected.Slow);
    const TimeSummary summary = history.Summarize();

    REQUIRE(history.Count() == expected.Count);
    REQUIRE(summary.Average == Catch::Approx(expected.Average));
    REQUIRE(summary.Percentile99 == expected.Percentile99);
    REQUIRE(summary.Worst == (0 == expected.Slow ? 1.0F : 50.0F));
}

TEST_CASE("TimeHistory - keeps the newest 1,000 times, oldest first", "[core][profiler]") {
    const u32 added = GENERATE(999U, 1000U, 1001U, 2500U);
    CAPTURE(added);
    TimeHistory history;

    for (u32 i = 0; i < added; ++i) {
        history.Add(static_cast<f32>(i));
    }

    const u32 count = std::min(added, TimeHistory::kCapacity);
    const u32 oldest = added - count;
    REQUIRE(history.Count() == count);

    for (u32 i = 0; i < count; ++i) {
        REQUIRE(history.At(i) == static_cast<f32>(oldest + i));
    }

    const f32 newest = static_cast<f32>(added - 1);
    const TimeSummary summary = history.Summarize();
    REQUIRE(history.Latest() == newest);
    REQUIRE(summary.Average == Catch::Approx((static_cast<f32>(oldest) + newest) / 2.0F));
    REQUIRE(summary.Percentile99 == static_cast<f32>(oldest + (99 * count + 99) / 100 - 1));
    REQUIRE(summary.Worst == newest);

    // Summarize only sorts a copy, so the history must be unchanged.
    REQUIRE(history.At(0) == static_cast<f32>(oldest));
    REQUIRE(history.Latest() == newest);
}

TEST_CASE("TimeHistory - a slow time is forgotten after 1,000 others", "[core][profiler]") {
    TimeHistory history;
    history.Add(500.0F);

    for (u32 i = 0; i < 999; ++i) {
        history.Add(2.0F);
    }

    REQUIRE(history.Summarize().Worst == 500.0F);
    history.Add(2.0F);
    REQUIRE(history.Summarize().Worst == 2.0F);
    REQUIRE(history.Summarize().Average == 2.0F);
}

TEST_CASE("TimeHistory - the summary is what sorting every time would give", "[core][profiler]") {
    std::mt19937 random(7);
    std::uniform_real_distribution<f32> milliseconds(0.1F, 20.0F);

    // Check every count until the history is full. Then add more times, so that the oldest one isn't at the start of
    // the array.
    TimeHistory history;
    std::deque<f32> expected;

    for (u32 added = 1; added <= TimeHistory::kCapacity + 300; ++added) {
        const f32 time = milliseconds(random);
        history.Add(time);
        expected.push_back(time);

        if (expected.size() > TimeHistory::kCapacity) expected.pop_front();

        std::vector<f32> sorted{ expected.begin(), expected.end() };
        std::ranges::sort(sorted);

        // This is the smallest time for which at least 99% of all times are equal or lower.
        const usize percentile = static_cast<usize>(std::ceil(0.99 * static_cast<f64>(sorted.size()))) - 1;
        const TimeSummary summary = history.Summarize();

        CAPTURE(added);
        REQUIRE(summary.Worst == sorted.back());
        REQUIRE(summary.Percentile99 == sorted[percentile]);
        REQUIRE(summary.Average == Catch::Approx(std::ranges::fold_left(sorted, 0.0F, std::plus{}) / static_cast<f32>(sorted.size())));
    }
}

#endif
