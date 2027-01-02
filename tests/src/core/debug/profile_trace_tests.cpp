module;

#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.core.debug.profiler;

import std;
import vulkyrie.core.types;

#if VE_PROFILING

using namespace Vulkyrie;
using Vulkyrie::detail::ProfilerCore;
using Vulkyrie::detail::ProfileTrace;

namespace {

    /** @brief A timeline that started at tick 1,000, and the names for it. One tick is half a microsecond, unless a test
     * passes another length to `End`. */
    struct Fixture final {
        Fixture() {
            Trace.NameThread(0, "Main");
            Trace.Begin(1'000);
        }

        /** @brief Ends the timeline.
         * @param microsecondsPerTick The length of a tick.
         * @returns The text of the file, without the beginning and the end that every file has. */
        [[nodiscard]] std::string End(f64 microsecondsPerTick = 0.5) {
            std::ostringstream out;
            Trace.End(out, microsecondsPerTick, *Core);

            const std::string text = out.str();
            constexpr std::string_view start = R"({"traceEvents":[)";
            constexpr std::string_view end = "\n]}\n";
            REQUIRE(text.starts_with(start));
            REQUIRE(text.ends_with(end));

            return text.substr(start.size(), text.size() - start.size() - end.size());
        }

        // This is on the heap, because the core takes 4 MB.
        Scope<ProfilerCore> Core = CreateScope<ProfilerCore>();
        ProfileTrace Trace;
        u32 Physics{ Core->RowOf("Physics", false) };
        u32 Animation{ Core->RowOf("Animation", false) };
    };

    /** @brief Counts the scopes in a file instead of storing its text. */
    class ScopeCounter final : public std::streambuf {
    public:
        [[nodiscard]] u32 Count() const {
            return mCount;
        }

    protected:
        int_type overflow(int_type character) override {
            const char value = traits_type::to_char_type(character);
            (void)xsputn(&value, 1);

            return traits_type::not_eof(character);
        }

        std::streamsize xsputn(const char *text, std::streamsize size) override {
            const std::string_view part{ text, static_cast<usize>(size) };

            // Each scope contains an X, and the entry for the name of a thread doesn't. This uses a search, because
            // checking every character takes a second in Debug.
            for (usize i = part.find('X'); std::string_view::npos != i; i = part.find('X', i + 1)) {
                ++mCount;
            }

            return size;
        }

    private:
        u32 mCount{ 0 };
    };

    /** @brief Sets a flag at the end of the scope, even if the test fails. */
    struct FlagAtEnd final {
        std::atomic<bool> &Flag;

        ~FlagAtEnd() {
            Flag = true;
        }
    };

} // namespace

TEST_CASE("ProfileTrace - writes one line per scope, in microseconds since the start", "[core][profiler]") {
    Fixture fixture;
    fixture.Trace.Add(0, fixture.Physics, 1'000, 1'003);
    fixture.Trace.Add(0, fixture.Animation, 1'500, 5'500);
    fixture.Trace.NameThread(3, "Worker 3");
    fixture.Trace.Add(3, fixture.Physics, 1'200, 1'200);

    REQUIRE(fixture.End() == R"(
{"ph":"M","pid":1,"tid":0,"name":"thread_name","args":{"name":"Main"}},
{"ph":"X","pid":1,"tid":0,"ts":0.000,"dur":1.500,"name":"Physics"},
{"ph":"X","pid":1,"tid":0,"ts":250.000,"dur":2000.000,"name":"Animation"},
{"ph":"M","pid":1,"tid":3,"name":"thread_name","args":{"name":"Worker 3"}},
{"ph":"X","pid":1,"tid":3,"ts":100.000,"dur":0.000,"name":"Physics"})");
}

TEST_CASE("ProfileTrace - a scope comes before the ones inside it, which ended earlier", "[core][profiler]") {
    Fixture fixture;
    fixture.Trace.Add(0, fixture.Animation, 1'020, 1'040);
    fixture.Trace.Add(0, fixture.Animation, 1'000, 1'020);

    // This scope starts at the same time as the first scope inside of it.
    fixture.Trace.Add(0, fixture.Physics, 1'000, 1'060);

    REQUIRE(fixture.End() == R"(
{"ph":"M","pid":1,"tid":0,"name":"thread_name","args":{"name":"Main"}},
{"ph":"X","pid":1,"tid":0,"ts":0.000,"dur":30.000,"name":"Physics"},
{"ph":"X","pid":1,"tid":0,"ts":0.000,"dur":10.000,"name":"Animation"},
{"ph":"X","pid":1,"tid":0,"ts":10.000,"dur":10.000,"name":"Animation"})");
}

TEST_CASE("ProfileTrace - rounding to nanoseconds never makes scopes overlap", "[core][profiler]") {
    Fixture fixture;

    // With a tick of 0.4 ns, the second scope lasts from 0.8 to 2.4 ns. This is rounded to 1 and 2 ns, so its duration
    // has to be 1 ns. Its exact duration of 1.6 ns would be rounded to 2 ns, and the scope would then end after the
    // scope around it and after the start of the next one.
    fixture.Trace.Add(0, fixture.Animation, 1'002, 1'006);
    fixture.Trace.Add(0, fixture.Physics, 1'000, 1'006);
    fixture.Trace.Add(0, fixture.Physics, 1'006, 1'010);

    REQUIRE(fixture.End(0.0004) == R"(
{"ph":"M","pid":1,"tid":0,"name":"thread_name","args":{"name":"Main"}},
{"ph":"X","pid":1,"tid":0,"ts":0.000,"dur":0.002,"name":"Physics"},
{"ph":"X","pid":1,"tid":0,"ts":0.001,"dur":0.001,"name":"Animation"},
{"ph":"X","pid":1,"tid":0,"ts":0.002,"dur":0.002,"name":"Physics"})");
}

TEST_CASE("ProfileTrace - holds only what started and ended between Begin and End", "[core][profiler]") {
    Fixture fixture;
    REQUIRE(fixture.Trace.Active());

    // This scope started one tick before the timeline did, so it must be left out.
    fixture.Trace.Add(0, fixture.Physics, 999, 1'010);
    fixture.Trace.Add(0, fixture.Animation, 1'000, 1'010);
    REQUIRE(fixture.End() == R"(
{"ph":"M","pid":1,"tid":0,"name":"thread_name","args":{"name":"Main"}},
{"ph":"X","pid":1,"tid":0,"ts":0.000,"dur":5.000,"name":"Animation"})");
    REQUIRE_FALSE(fixture.Trace.Active());

    // The timeline has already ended, so this scope must be left out. It must not appear in the next timeline either.
    fixture.Trace.Add(0, fixture.Physics, 2'000, 2'010);
    REQUIRE(fixture.End().empty());
    fixture.Trace.Begin(2'000);
    REQUIRE(fixture.End().empty());

    // If a timeline was never saved, starting the next one discards it.
    fixture.Trace.Begin(3'000);
    fixture.Trace.Add(0, fixture.Physics, 3'000, 3'010);
    fixture.Trace.Begin(4'000);
    fixture.Trace.Add(0, fixture.Animation, 4'002, 4'004);
    REQUIRE(fixture.End() == R"(
{"ph":"M","pid":1,"tid":0,"name":"thread_name","args":{"name":"Main"}},
{"ph":"X","pid":1,"tid":0,"ts":1.000,"dur":1.000,"name":"Animation"})");
}

TEST_CASE("ProfileTrace - writes names so that JSON can hold them", "[core][profiler]") {
    Fixture fixture;
    fixture.Trace.Add(0, fixture.Core->RowOf("\"C:\\Jobs\"\n\x01 é", false), 1'000, 1'002);
    fixture.Trace.NameThread(1, "Thread \"1\"");
    fixture.Trace.Add(1, fixture.Physics, 1'000, 1'002);

    REQUIRE(fixture.End() == R"(
{"ph":"M","pid":1,"tid":0,"name":"thread_name","args":{"name":"Main"}},
{"ph":"X","pid":1,"tid":0,"ts":0.000,"dur":1.000,"name":"\"C:\\Jobs\"\u000a\u0001 é"},
{"ph":"M","pid":1,"tid":1,"name":"thread_name","args":{"name":"Thread \"1\""}},
{"ph":"X","pid":1,"tid":1,"ts":0.000,"dur":1.000,"name":"Physics"})");
}

TEST_CASE("ProfileTrace - a thread's name has up to 15 characters, and is its number if it has none", "[core][profiler]") {
    Fixture fixture;
    fixture.Trace.NameThread(1, "A name that is too long");
    fixture.Trace.NameThread(2, "Old and longer");
    fixture.Trace.NameThread(2, "New");

    for (const u32 thread : { 1U, 2U, 255U }) {
        fixture.Trace.Add(thread, fixture.Physics, 1'000, 1'000);
    }

    const std::string text = fixture.End();
    CAPTURE(text);
    REQUIRE(text.contains(R"("tid":1,"name":"thread_name","args":{"name":"A name that is "}})"));
    REQUIRE(text.contains(R"("tid":2,"name":"thread_name","args":{"name":"New"}})"));
    REQUIRE(text.contains(R"("tid":255,"name":"thread_name","args":{"name":"Thread 255"}})"));
}

TEST_CASE("ProfileTrace - a thread keeps its first million scopes", "[core][profiler]") {
    Fixture fixture;

    for (u64 i = 0; i < ProfileTrace::kMaxEventsPerThread + 10; ++i) {
        fixture.Trace.Add(0, fixture.Physics, 1'000 + i, 1'001 + i);
    }

    // The limit applies to each thread separately, so this one can still add scopes.
    fixture.Trace.Add(1, fixture.Physics, 1'000, 1'001);

    ScopeCounter counter;
    std::ostream out(&counter);
    fixture.Trace.End(out, 0.5, *fixture.Core);
    REQUIRE(counter.Count() == ProfileTrace::kMaxEventsPerThread + 1);
}

TEST_CASE("ProfileTrace - threads can write while the main thread begins and ends timelines", "[core][profiler]") {
    Fixture fixture;
    std::atomic<bool> stop{ false };
    std::atomic<u64> now{ 1'000 };
    u32 count = 0;

    {
        std::vector<std::jthread> threads;

        for (u32 thread = 1; thread < 5; ++thread) {
            threads.emplace_back([&, thread] {
                while (!stop) {
                    if (fixture.Trace.Active()) {
                        const u64 start = now++;
                        fixture.Trace.Add(thread, fixture.Physics, start, now++);
                    }
                }
            });
        }

        // This is destroyed before the threads. They only end once the flag is set.
        const FlagAtEnd stopThreads{ stop };

        for (u32 round = 0; round < 50; ++round) {
            std::this_thread::sleep_for(std::chrono::microseconds(200));
            const std::string text = fixture.End();
            count += static_cast<u32>(std::ranges::count(text, 'X'));

            // A scope that started before its timeline would have a negative time.
            REQUIRE_FALSE(text.contains(R"("ts":-)"));
            fixture.Trace.Begin(now);
        }
    }

    REQUIRE(count > 0);
}

#endif
