#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie;
import tests.core.temporary_directory;
import tests.support.profiler_session;

using namespace Vulkyrie;

#if VE_PROFILING

using std::chrono::milliseconds;
using Vulkyrie::Tests::FindRow;
using Vulkyrie::Tests::GetRow;
using Vulkyrie::Tests::ProfilerSession;
using Vulkyrie::Tests::TemporaryDirectory;

namespace {

    /** @brief How much a time can differ because of rounding. */
    constexpr f32 kRounding = 0.01F;

    /** @brief Returns how many bytes were allocated since the program started. */
    [[nodiscard]] i64 allocatedBytes() {
        const auto bytes = [](u32 tag) { return MemoryTracker::TotalAllocated(static_cast<MemoryTag>(tag)); };

        return std::ranges::fold_left(std::views::iota(0U, MemoryTagCount) | std::views::transform(bytes), i64{ 0 }, std::plus{});
    }

    [[nodiscard]] std::string readFile(const std::filesystem::path &path) {
        std::ifstream file(path);

        return std::string{ std::istreambuf_iterator<char>(file), {} };
    }

} // namespace

TEST_CASE("Profiler - measures nothing while it's off", "[core][profiler]") {
    // This deletes the times that other tests measured.
    Profiler::SetEnabled(true);
    Profiler::SetEnabled(false);
    REQUIRE_FALSE(Profiler::Enabled());

    for (u32 frame = 0; frame < 3; ++frame) {
        {
            VE_PROFILE_SCOPE("Test - Off");
        }

        Profiler::EndFrame();
        Profiler::SkipFrame();
    }

    REQUIRE(Profiler::Rows().empty());
    REQUIRE(Profiler::Frame().Total.Count() == 0);
}

TEST_CASE("Profiler - a scope measures the rest of its block", "[core][profiler]") {
    const ProfilerSession session;
    REQUIRE(Profiler::Enabled());
    Profiler::EndFrame();

    {
        VE_PROFILE_SCOPE("Test - Outer");

        for (u32 i = 0; i < 2; ++i) {
            VE_PROFILE_SCOPE("Test - Inner");
            std::this_thread::sleep_for(milliseconds{ 5 });
        }
    }

    Profiler::EndFrame();

    const ProfileRow &outer = GetRow("Test - Outer");
    const ProfileRow &inner = GetRow("Test - Inner");
    REQUIRE(outer.Calls == 1);
    REQUIRE(inner.Calls == 2);
    REQUIRE(outer.Cpu.Count() == 1);
    REQUIRE(outer.Gpu.Count() == 0);

    // Sleeping may take longer than requested, but never less.
    REQUIRE(inner.Cpu.Latest() >= 10.0F - kRounding);
    REQUIRE(outer.Cpu.Latest() >= inner.Cpu.Latest());
    REQUIRE(Profiler::Frame().Total.Latest() >= outer.Cpu.Latest());
}

TEST_CASE("Profiler - its milliseconds are real ones", "[core][profiler]") {
    using Milliseconds = std::chrono::duration<f32, std::milli>;
    const auto now = [] { return std::chrono::steady_clock::now(); };

    const ProfilerSession session;

    const auto beforeStart = now();
    Profiler::EndFrame();
    const auto afterStart = now();
    std::this_thread::sleep_for(milliseconds{ 50 });
    const auto beforeEnd = now();
    Profiler::EndFrame();
    const auto afterEnd = now();

    // The two clocks may differ by up to 0.1%.
    REQUIRE(Profiler::Frame().Total.Latest() >= Milliseconds{ beforeEnd - afterStart }.count() * 0.999F);
    REQUIRE(Profiler::Frame().Total.Latest() <= Milliseconds{ afterEnd - beforeStart }.count() * 1.001F);
}

TEST_CASE("Profiler - scopes in jobs add to the same row, whatever thread runs them", "[core][profiler][jobs]") {
    const ProfilerSession session;
    Profiler::EndFrame();

    for (u32 frame = 0; frame < 20; ++frame) {
        CAPTURE(frame);
        std::atomic<u32> ran{ 0 };

        {
            VE_PROFILE_SCOPE("Test - All items");
            ParallelFor(500, 1, [&ran](u32) {
                VE_PROFILE_SCOPE("Test - Item");
                ++ran;
            });
        }

        Profiler::EndFrame();

        REQUIRE(ran == 500);
        REQUIRE(GetRow("Test - Item").Calls == 500);
        REQUIRE(GetRow("Test - All items").Calls == 1);
        REQUIRE(Profiler::Frame().Total.Count() == frame + 1);
    }
}

TEST_CASE("Profiler - any number of threads can measure, one after another", "[core][profiler]") {
    const ProfilerSession session;
    Profiler::EndFrame();

    // This is more threads than can have a table at the same time.
    for (u32 i = 0; i < 300; ++i) {
        std::jthread([] { VE_PROFILE_SCOPE("Test - Short thread"); }).join();
    }

    Profiler::EndFrame();
    REQUIRE(GetRow("Test - Short thread").Calls == 300);
}

TEST_CASE("Profiler - a wait is part of the frame, but isn't work", "[core][profiler]") {
    const ProfilerSession session;
    Profiler::EndFrame();

    {
        VE_PROFILE_WAIT("Test - Wait");
        std::this_thread::sleep_for(milliseconds{ 20 });
    }

    // Waiting on another thread must not reduce the CPU time of the main thread.
    std::this_thread::sleep_for(milliseconds{ 5 });
    std::jthread([] {
        VE_PROFILE_WAIT("Test - Wait");
        std::this_thread::sleep_for(milliseconds{ 5 });
    }).join();

    Profiler::EndFrame();

    const FrameTimes &frame = Profiler::Frame();
    REQUIRE(GetRow("Test - Wait").Calls == 2);
    REQUIRE(GetRow("Test - Wait").Cpu.Latest() >= 25.0F - kRounding);
    REQUIRE(frame.Total.Latest() >= 30.0F - kRounding);
    REQUIRE(frame.Total.Latest() - frame.Cpu.Latest() >= 20.0F - kRounding);
    REQUIRE(frame.Cpu.Latest() >= 10.0F - kRounding);
}

TEST_CASE("Profiler - a skipped frame is in no row, and not in the next frame", "[core][profiler]") {
    const ProfilerSession session;
    Profiler::EndFrame();

    {
        VE_PROFILE_SCOPE("Test - Skipped");
        std::this_thread::sleep_for(milliseconds{ 30 });
    }

    Profiler::SkipFrame();
    const auto start = std::chrono::steady_clock::now();
    Profiler::EndFrame();
    const auto end = std::chrono::steady_clock::now();

    REQUIRE(nullptr == FindRow("Test - Skipped"));
    REQUIRE(Profiler::Frame().Total.Count() == 1);

    // The time must not contain the 30 ms of waiting. The limit depends on how long the machine took for everything
    // else.
    REQUIRE(Profiler::Frame().Total.Latest() <= std::chrono::duration<f32, std::milli>(end - start).count() + 20.0F);
}

TEST_CASE("Profiler - keeps its times when it's turned off, and forgets them when it's turned on", "[core][profiler]") {
    const auto runFrames = [](u32 count) {
        for (u32 frame = 0; frame < count; ++frame) {
            {
                VE_PROFILE_SCOPE("Test - Frame");
            }

            Profiler::EndFrame();
        }
    };

    const ProfilerSession session;
    runFrames(5);
    REQUIRE(Profiler::Frame().Total.Count() == 4);
    REQUIRE(GetRow("Test - Frame").Cpu.Count() == 4);

    Profiler::SetEnabled(false);
    runFrames(5);
    REQUIRE(Profiler::Frame().Total.Count() == 4);
    REQUIRE(GetRow("Test - Frame").Cpu.Count() == 4);

    Profiler::SetEnabled(true);
    REQUIRE(Profiler::Rows().empty());
    REQUIRE(Profiler::Frame().Total.Count() == 0);

    // The time during which the profiler was off must not count as a frame.
    runFrames(3);
    REQUIRE(Profiler::Frame().Total.Count() == 2);
    REQUIRE(GetRow("Test - Frame").Cpu.Count() == 2);

    // Also if it's on already.
    Profiler::SetEnabled(true);
    REQUIRE(Profiler::Rows().empty());
    REQUIRE(Profiler::Frame().Total.Count() == 0);
    runFrames(2);
    REQUIRE(GetRow("Test - Frame").Cpu.Count() == 1);
}

TEST_CASE("Profiler - can be turned on and off inside a scope", "[core][profiler]") {
    const ProfilerSession session;
    Profiler::SetEnabled(false);

    {
        VE_PROFILE_SCOPE("Test - Started while off");
        Profiler::SetEnabled(true);
        Profiler::EndFrame();
    }

    Profiler::EndFrame();
    REQUIRE(nullptr == FindRow("Test - Started while off"));

    // This scope counts for the frame in which it ends.
    {
        VE_PROFILE_SCOPE("Test - Over two frames");
        Profiler::EndFrame();
        REQUIRE(nullptr == FindRow("Test - Over two frames"));
    }

    Profiler::EndFrame();
    REQUIRE(GetRow("Test - Over two frames").Cpu.Count() == 1);

    {
        VE_PROFILE_SCOPE("Test - Ended while off");
        Profiler::SetEnabled(false);
    }

    // What was measured before must not appear in the new times.
    Profiler::SetEnabled(true);
    Profiler::EndFrame();
    Profiler::EndFrame();
    REQUIRE(Profiler::Rows().empty());
}

TEST_CASE("Profiler - measures things in a row with one look at the clock each", "[core][profiler]") {
    const ProfilerSession session;
    Profiler::EndFrame();

    const u32 first = Profiler::RowOf("Test - First");
    const u32 second = Profiler::RowOf("Test - Second");
    REQUIRE(first != second);
    REQUIRE(Profiler::RowOf("Test - First") == first);

    const u64 start = Profiler::Now();
    std::this_thread::sleep_for(milliseconds{ 2 });
    const u64 middle = Profiler::AddTime(first, start);
    std::this_thread::sleep_for(milliseconds{ 4 });
    const u64 end = Profiler::AddTime(second, middle);
    REQUIRE(start < middle);
    REQUIRE(middle < end);

    Profiler::EndFrame();
    REQUIRE(GetRow("Test - First").Cpu.Latest() >= 2.0F - kRounding);
    REQUIRE(GetRow("Test - Second").Cpu.Latest() >= 4.0F - kRounding);
    REQUIRE(Profiler::Frame().Total.Latest() >= GetRow("Test - First").Cpu.Latest() + GetRow("Test - Second").Cpu.Latest());
}

TEST_CASE("Profiler - shows the GPU's times of a frame that was recorded since it was turned on", "[core][profiler]") {
    const u64 before = Profiler::Now();
    const ProfilerSession session;
    Profiler::EndFrame();

    const std::array times{ GpuTime{ .Row = Profiler::RowOf("Test - GPU"), .Milliseconds = 1.5F } };
    Profiler::AddGpuFrame(before, times, 2.0F);
    Profiler::EndFrame();
    REQUIRE(Profiler::Frame().Gpu.Count() == 0);

    Profiler::AddGpuFrame(Profiler::Now(), times, 2.0F);
    Profiler::EndFrame();
    REQUIRE(Profiler::Frame().Gpu.Count() == 1);
    REQUIRE(Profiler::Frame().Gpu.Latest() == 2.0F);
    REQUIRE(GetRow("Test - GPU").Gpu.Latest() == 1.5F);
    REQUIRE(GetRow("Test - GPU").Cpu.Count() == 0);
}

TEST_CASE("Profiler - allocates nothing once every name has run", "[core][profiler][alloc]") {
    const ProfilerSession session;

    const auto runFrames = [](u32 count) {
        for (u32 frame = 0; frame < count; ++frame) {
            ParallelFor(64, 1, [](u32) { VE_PROFILE_SCOPE("Test - Item"); });

            {
                VE_PROFILE_WAIT("Test - Wait");
            }

            // This must also be true while the history isn't full yet, and when it overwrites its oldest times.
            Profiler::EndFrame();
        }
    };

    // Run enough frames first, so that every thread of the job system has measured something.
    runFrames(200);
    const i64 before = allocatedBytes();
    runFrames(1'500);
    REQUIRE(allocatedBytes() == before);

    // Reading the rows must not allocate either, starting with the second call.
    REQUIRE(Profiler::Rows().size() >= 2);
    runFrames(1);
    const i64 beforeRows = allocatedBytes();
    const usize rowCount = Profiler::Rows().size();
    REQUIRE(allocatedBytes() == beforeRows);
    REQUIRE(rowCount >= 2);
}

TEST_CASE("Profiler - saves a timeline of every thread", "[core][profiler]") {
    const TemporaryDirectory directory;
    const std::filesystem::path file = directory.Path() / "profile.json";
    const ProfilerSession session;

    {
        VE_PROFILE_SCOPE("Test - Before the timeline");
    }

    Profiler::EndFrame();
    Profiler::BeginTrace();

    {
        VE_PROFILE_SCOPE("Test - Main thread");
        std::jthread([] { VE_PROFILE_SCOPE("Test - Other thread"); }).join();
    }

    Profiler::EndFrame();
    Profiler::EndFrame();
    REQUIRE(Profiler::EndTrace(file));

    {
        VE_PROFILE_SCOPE("Test - After the timeline");
    }

    const std::string text = readFile(file);
    CAPTURE(text);
    REQUIRE(text.starts_with(R"({"traceEvents":[)"));
    REQUIRE(text.ends_with("\n]}\n"));
    REQUIRE(text.contains(R"("args":{"name":"Main"}})"));
    REQUIRE(text.contains(R"("name":"Test - Main thread"})"));
    REQUIRE(text.contains(R"("name":"Test - Other thread"})"));
    REQUIRE_FALSE(text.contains("Test - Before the timeline"));
    REQUIRE_FALSE(text.contains("Test - After the timeline"));

    // The first frame started before the timeline did, so only the second one is in the file.
    REQUIRE(1 == std::ranges::distance(text | std::views::split(std::string_view{ R"("name":"Frame"})" })) - 1);

    // Recording a timeline must not change the rows.
    REQUIRE(GetRow("Test - Main thread").Calls == 0);
    REQUIRE(GetRow("Test - Main thread").Cpu.Count() == 2);
    REQUIRE(nullptr == FindRow("Frame"));
}

TEST_CASE("Profiler - a timeline that can't be saved ends all the same", "[core][profiler]") {
    const TemporaryDirectory directory;
    const ProfilerSession session;
    Profiler::BeginTrace();

    {
        VE_PROFILE_SCOPE("Test - Lost");
    }

    REQUIRE_FALSE(Profiler::EndTrace(directory.Path() / "missing" / "profile.json"));

    {
        VE_PROFILE_SCOPE("Test - Not recorded");
    }

    // An existing file must be replaced completely.
    const std::filesystem::path file = directory.Path() / "profile.json";
    std::ofstream(file) << "An older file, which is longer than the one that replaces it. An older file, which is longer than the one that replaces it.";
    REQUIRE(Profiler::EndTrace(file));
    REQUIRE(readFile(file) == "{\"traceEvents\":[\n]}\n");
}

#else

#define TO_TEXT(...) TO_TEXT_AS_IT_IS(__VA_ARGS__)
#define TO_TEXT_AS_IT_IS(...) #__VA_ARGS__

// If the engine also declared these classes, their names would be ambiguous below, and this file wouldn't compile.
namespace Absent {

    class Profiler;
    class ProfileScope;
    class TimeHistory;
    struct ProfileRow;
    template <typename> class PassTimer;

} // namespace Absent

using namespace Absent;

TEST_CASE("Profiler - a build without it has neither its classes nor its macros' code", "[core][profiler]") {
    STATIC_REQUIRE(std::is_same_v<Profiler, Absent::Profiler>);
    STATIC_REQUIRE(std::is_same_v<ProfileScope, Absent::ProfileScope>);
    STATIC_REQUIRE(std::is_same_v<TimeHistory, Absent::TimeHistory>);
    STATIC_REQUIRE(std::is_same_v<ProfileRow, Absent::ProfileRow>);
    STATIC_REQUIRE(std::is_same_v<PassTimer<int>, Absent::PassTimer<int>>);

    STATIC_REQUIRE(std::string_view{ TO_TEXT(VE_PROFILE_SCOPE("Test")) }.empty());
    STATIC_REQUIRE(std::string_view{ TO_TEXT(VE_PROFILE_WAIT("Test")) }.empty());
    STATIC_REQUIRE(std::string_view{ TO_TEXT(VE_PROFILE_END_FRAME()) }.empty());
    STATIC_REQUIRE(std::string_view{ TO_TEXT(VE_PROFILE_SKIP_FRAME()) }.empty());
}

#endif
