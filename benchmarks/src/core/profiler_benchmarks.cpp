// What measuring costs. A scope runs thousands of times per frame, and the end of a frame once, so the scope is what has to be cheap.

#include "vulkyrie_macros.hpp"

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

import std;
import tests.support.profiler_session;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.debug.profiler;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.jobs.job_system;
import vulkyrie.jobs.parallel_for;

// A build without the profiler has nothing to measure.
#if VE_PROFILING

using namespace Vulkyrie;
using Vulkyrie::Tests::ProfilerSession;

namespace {

    /** @brief The text of a name. A `StaticString` only takes literals, so the compiler has to write them. */
    template <usize Index> constexpr char kText[]{ 'N', 'a', 'm', 'e', ' ', '0' + Index / 100, '0' + Index / 10 % 10, '0' + Index % 10, '\0' };

    /** @brief A hundred names, which is about what a whole engine measures. */
    constexpr std::array kNames = []<usize... Index>(std::index_sequence<Index...>) {
        return std::array{ StaticString{ kText<Index> }... };
    }(std::make_index_sequence<100>{});

    /** @brief Runs a thousand scopes around nothing. */
    [[nodiscard]] u32 runScopes() {
        u32 count = 0;

        for (u32 i = 0; i < 1'000; ++i) {
            VE_PROFILE_SCOPE("Benchmark");
            count += i;
        }

        return count;
    }

    /** @brief Runs one scope for each of the first names. */
    void runNames(usize count) {
        for (const StaticString name : std::span{ kNames }.first(count)) {
            const ProfileScope scope(name);
        }
    }

    /** @brief Prints one row of a table.
     * @param name What was measured.
     * @param times How long it took, in microseconds. */
    void printRow(std::string_view name, std::vector<f32> times) {
        std::ranges::sort(times);
        std::println("{:<58}{:>10.2f}{:>10.2f}{:>10.2f}", name, times[times.size() / 2], times[times.size() * 99 / 100], times.back());
    }

    /** @brief Returns how long a function took, in microseconds. */
    [[nodiscard]] f32 timeOf(const std::invocable auto &function) {
        const auto start = std::chrono::steady_clock::now();
        function();

        return std::chrono::duration<f32, std::micro>(std::chrono::steady_clock::now() - start).count();
    }

} // namespace

TEST_CASE("Profiler - what a scope costs", "[core][profiler]") {
    BENCHMARK("1,000 scopes, profiler off") {
        return runScopes();
    };

    {
        const ProfilerSession session;

        BENCHMARK("1,000 scopes, profiler on") {
            return runScopes();
        };

        BENCHMARK_ADVANCED("1,000 scopes, profiler on, recording a timeline")(Catch::Benchmark::Chronometer meter) {
            // Starts over, because a thread has room for only a million scopes.
            Profiler::BeginTrace();
            meter.measure([] { return runScopes(); });
        };

        // Recording only stops by saving.
        const std::filesystem::path file = std::filesystem::temp_directory_path() / "vulkyrie_profiler_benchmark.json";
        REQUIRE(Profiler::EndTrace(file));
        std::filesystem::remove(file);
    }
}

// No two threads write to the same cache line, so a scope may only cost more here because each core runs two of them.
TEST_CASE("Profiler - what a scope costs on many threads at once", "[core][profiler]") {
    const u32 threadCount = JobSystem::WorkerCount();
    const ProfilerSession session;
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "vulkyrie_profiler_benchmark.json";

    std::println("\n{:<58}{:>10}{:>10}{:>10}", "1,000 scopes on each thread, microseconds", "median", "99%", "worst");

    for (const u32 count : { 1U, threadCount }) {
        for (const bool recordsTimeline : { false, true }) {
            std::vector<std::vector<f32>> times(count);
            std::barrier together(static_cast<std::ptrdiff_t>(count));

            if (recordsTimeline) Profiler::BeginTrace();

            {
                std::vector<std::jthread> threads;

                for (std::vector<f32> &mine : times) {
                    threads.emplace_back([&mine, &together] {
                        for (u32 round = 0; round < 60; ++round) {
                            together.arrive_and_wait();
                            const f32 time = timeOf([] { (void)runScopes(); });

                            if (round >= 10) mine.push_back(time);
                        }
                    });
                }
            }

            if (recordsTimeline) REQUIRE(Profiler::EndTrace(file));

            printRow(std::format("{} thread(s), {}", count, recordsTimeline ? "recording a timeline" : "profiler on"),
                     std::ranges::to<std::vector>(times | std::views::join));
        }
    }

    std::filesystem::remove(file);
}

TEST_CASE("Profiler - what the end of a frame costs", "[core][profiler]") {
    const u32 workerCount = JobSystem::WorkerCount();
    const ProfilerSession session;

    // From here on, every row looks through all names, whoever runs them.
    runNames(kNames.size());

    std::println("\n{:<58}{:>10}{:>10}{:>10}", "Profiler::EndFrame, microseconds", "median", "99%", "worst");

    for (const u32 threadCount : { 1U, workerCount }) {
        for (const usize nameCount : { usize{ 10 }, kNames.size() }) {
            std::vector<f32> times;

            for (u32 frame = 0; frame < 2'100; ++frame) {
                ParallelFor(threadCount, 1, [nameCount](u32) { runNames(nameCount); });
                const f32 time = timeOf([] { Profiler::EndFrame(); });

                if (frame >= 100) times.push_back(time);
            }

            printRow(std::format("{} names on each of {} thread(s), {} names in all", nameCount, threadCount, kNames.size()), std::move(times));
        }
    }
}

TEST_CASE("Profiler - what looking at the times costs", "[core][profiler]") {
    const ProfilerSession session;

    for (u32 frame = 0; frame <= TimeHistory::kCapacity; ++frame) {
        runNames(kNames.size());
        Profiler::EndFrame();
    }

    std::vector<f32> gather;
    std::vector<f32> summarize;
    f32 sum = 0.0F;

    for (u32 i = 0; i < 200; ++i) {
        // Until the next frame ends, the rows are ready.
        Profiler::EndFrame();
        gather.push_back(timeOf([] { (void)Profiler::Rows(); }));
        summarize.push_back(timeOf([&sum] {
            for (const ProfileRow &row : Profiler::Rows()) {
                sum += row.Cpu.Summarize().Percentile99;
            }
        }));
    }

    REQUIRE(Profiler::Rows().size() == kNames.size());
    REQUIRE(Profiler::Rows()[0].Cpu.Count() == TimeHistory::kCapacity);
    REQUIRE(sum > 0.0F);

    std::println("\n{:<58}{:>10}{:>10}{:>10}", "Microseconds, for 100 names and 1,000 frames", "median", "99%", "worst");
    printRow("Profiler::Rows", std::move(gather));
    printRow("TimeHistory::Summarize, for every row", std::move(summarize));
}

#endif
