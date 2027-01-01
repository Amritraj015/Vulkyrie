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

    /** @brief A timeline that started at tick 1,000, and the names for it. A tick is half a microsecond. */
    struct Fixture final {
        Fixture() {
            Trace.NameThread(0, "Main");
            Trace.Begin(1'000);
        }

        /** @brief Ends the timeline.
         * @returns The file's text, without what every file starts and ends with. */
        [[nodiscard]] std::string End() {
            std::ostringstream out;
            Trace.End(out, 0.5, *Core);

            const std::string text = out.str();
            constexpr std::string_view start = R"({"traceEvents":[)";
            constexpr std::string_view end = "\n]}\n";
            REQUIRE(text.starts_with(start));
            REQUIRE(text.ends_with(end));

            return text.substr(start.size(), text.size() - start.size() - end.size());
        }

        // On the heap, because the core takes 4 MB.
        Scope<ProfilerCore> Core = CreateScope<ProfilerCore>();
        ProfileTrace Trace;
        u32 Physics{ Core->RowOf("Physics", false) };
        u32 Animation{ Core->RowOf("Animation", false) };
    };

    /** @brief Counts the scopes in a file instead of keeping its text. */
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

            // Each scope has one, and the name of a thread has none. A search, because looking at every character takes a second in Debug.
            for (usize i = part.find('X'); std::string_view::npos != i; i = part.find('X', i + 1)) {
                ++mCount;
            }

            return size;
        }

    private:
        u32 mCount{ 0 };
    };

    /** @brief Sets a flag at the end of the scope, also if the test fails. */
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

    // Starts with its first inner scope.
    fixture.Trace.Add(0, fixture.Physics, 1'000, 1'060);

    REQUIRE(fixture.End() == R"(
{"ph":"M","pid":1,"tid":0,"name":"thread_name","args":{"name":"Main"}},
{"ph":"X","pid":1,"tid":0,"ts":0.000,"dur":30.000,"name":"Physics"},
{"ph":"X","pid":1,"tid":0,"ts":0.000,"dur":10.000,"name":"Animation"},
{"ph":"X","pid":1,"tid":0,"ts":10.000,"dur":10.000,"name":"Animation"})");
}

TEST_CASE("ProfileTrace - holds only what started and ended between Begin and End", "[core][profiler]") {
    Fixture fixture;
    REQUIRE(fixture.Trace.Active());

    // Started one tick too early.
    fixture.Trace.Add(0, fixture.Physics, 999, 1'010);
    fixture.Trace.Add(0, fixture.Animation, 1'000, 1'010);
    REQUIRE(fixture.End() == R"(
{"ph":"M","pid":1,"tid":0,"name":"thread_name","args":{"name":"Main"}},
{"ph":"X","pid":1,"tid":0,"ts":0.000,"dur":5.000,"name":"Animation"})");
    REQUIRE_FALSE(fixture.Trace.Active());

    // Too late. Not in the next timeline either.
    fixture.Trace.Add(0, fixture.Physics, 2'000, 2'010);
    REQUIRE(fixture.End().empty());
    fixture.Trace.Begin(2'000);
    REQUIRE(fixture.End().empty());

    // A timeline that was never saved is dropped by the next one.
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

    // Another thread isn't affected.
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

        // Destroyed before the threads, which wait for it.
        const FlagAtEnd stopThreads{ stop };

        for (u32 round = 0; round < 50; ++round) {
            std::this_thread::sleep_for(std::chrono::microseconds(200));
            const std::string text = fixture.End();
            count += static_cast<u32>(std::ranges::count(text, 'X'));

            // No scope started before its timeline did, which would be a negative number.
            REQUIRE_FALSE(text.contains(R"("ts":-)"));
            fixture.Trace.Begin(now);
        }
    }

    REQUIRE(count > 0);
}

#endif
