module;

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.core.debug.profiler;

import std;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

#if VE_PROFILING

using namespace Vulkyrie;
using Vulkyrie::detail::kMaxProfiledThreads;
using Vulkyrie::detail::kMaxProfileRows;
using Vulkyrie::detail::kProfileCallBits;
using Vulkyrie::detail::ProfilerCore;
using Vulkyrie::detail::ThreadTimes;

namespace {

    /** @brief The text of a name. A `StaticString` only accepts text that is known at compile time, so the names are
     * generated there. */
    template <usize Index>
    constexpr char kText[]{ 'N', 'a', 'm', 'e', '0' + Index / 1000, '0' + Index / 100 % 10, '0' + Index / 10 % 10, '0' + Index % 10, '\0' };

    /** @brief Returns the names `Name0000`, `Name0001` and so on. */
    template <usize Count> [[nodiscard]] constexpr std::array<StaticString, Count> makeNames() {
        return []<usize... Index>(std::index_sequence<Index...>) {
            return std::array<StaticString, Count>{ StaticString{ kText<Index> }... };
        }(std::make_index_sequence<Count>{});
    }

    /** @brief A profiler for which one tick is a millisecond, and the table of one thread. The first frame starts at
     * tick 1,000. */
    struct Fixture final {
        Fixture() {
            Core.Restart(500, 1.0);
            Core.EndFrame(Now, Main);
        }

        /** @brief Ends a frame on the main thread.
         * @param length How long the frame took. */
        void EndFrame(u64 length = 100) {
            Now += length;
            Core.EndFrame(Now, Main);
        }

        /** @brief Adds one call of a scope on the main thread. */
        void Add(StaticString name, u64 ticks) {
            Main.Add(Core.RowOf(name, false), ticks);
        }

        /** @brief Returns the rows as text. Each contains the name, the number of calls in the last frame, and all CPU
         * and GPU times. */
        [[nodiscard]] std::vector<std::string> Rows() {
            const auto toText = [](const TimeHistory &history) {
                std::string text;

                for (u32 i = 0; i < history.Count(); ++i) {
                    text += std::format(" {}", history.At(i));
                }

                return text;
            };

            std::vector<std::string> rows;

            for (const ProfileRow &row : Core.Rows()) {
                rows.push_back(std::format("{} x{} CPU{} GPU{}", row.Name, row.Calls, toText(row.Cpu), toText(row.Gpu)));
            }

            return rows;
        }

        // This is on the heap, because it takes 4 MB.
        Scope<ProfilerCore> Owner = CreateScope<ProfilerCore>();
        ProfilerCore &Core = *Owner;
        ThreadTimes &Main = Core.ClaimThread();
        u64 Now{ 1'000 };
    };

    using Rows = std::vector<std::string>;

} // namespace

// ===================================================================================================
// Names
// ===================================================================================================

TEST_CASE("ProfilerCore - a name has one row, wherever its text is", "[core][profiler]") {
    // These two texts are equal but have different addresses.
    static constexpr char kFirst[] = "Physics";
    static constexpr char kSecond[] = "Physics";
    REQUIRE(static_cast<const void *>(kFirst) != static_cast<const void *>(kSecond));

    const auto core = CreateScope<ProfilerCore>();
    const u32 physics = core->RowOf(StaticString{ kFirst }, false);
    const u32 animation = core->RowOf("Animation", false);

    REQUIRE(0 != physics);
    REQUIRE(0 != animation);
    REQUIRE(physics != animation);
    REQUIRE(core->NameOf(physics) == "Physics");
    REQUIRE(core->NameOf(animation) == "Animation");

    for (u32 repeat = 0; repeat < 3; ++repeat) {
        REQUIRE(core->RowOf(StaticString{ kSecond }, false) == physics);
        REQUIRE(core->RowOf(StaticString{ kFirst }, false) == physics);
        REQUIRE(core->RowOf("Animation", false) == animation);
    }
}

TEST_CASE("ProfilerCore - part of a name, or a longer one, is another name", "[core][profiler]") {
    const auto core = CreateScope<ProfilerCore>();

    const std::set<u32> rows{
        core->RowOf("Physics", false), core->RowOf("Physics ", false), core->RowOf("Physic", false), core->RowOf("physics", false), core->RowOf("", false),
    };

    REQUIRE(rows.size() == 5);
    REQUIRE_FALSE(rows.contains(0));
}

TEST_CASE("ProfilerCore - names that don't fit any more share the last row", "[core][profiler]") {
    // This is more than the number of rows, and also more than the table of known texts can hold.
    static constexpr auto kNames = makeNames<2'200>();
    constexpr u32 kOwnRows = kMaxProfileRows - 2;

    Fixture fixture;

    // In the second round, each text was already looked up before.
    for (u32 repeat = 0; repeat < 2; ++repeat) {
        for (u32 i = 0; i < kNames.size(); ++i) {
            CAPTURE(repeat, i);
            const u32 row = fixture.Core.RowOf(kNames[i], false);

            REQUIRE(row == (i < kOwnRows ? i + 1 : kMaxProfileRows - 1));
            REQUIRE(fixture.Core.NameOf(row).View() == (i < kOwnRows ? kNames[i].View() : "Other names"));
        }
    }

    for (const StaticString name : kNames) {
        fixture.Add(name, 1);
    }

    fixture.EndFrame();
    const std::span<const ProfileRow> rows = fixture.Core.Rows();
    REQUIRE(rows.size() == kMaxProfileRows - 1);
    REQUIRE(rows[0].Calls == 1);
    REQUIRE(rows.back().Name == "Other names");
    REQUIRE(rows.back().Calls == kNames.size() - kOwnRows);
    REQUIRE(rows.back().Cpu.Latest() == static_cast<f32>(kNames.size() - kOwnRows));
}

TEST_CASE("ProfilerCore - threads that meet the same new names at once agree on their rows", "[core][profiler]") {
    static constexpr auto kNames = makeNames<300>();
    constexpr u32 kThreadCount = 8;

    const auto core = CreateScope<ProfilerCore>();
    std::array<std::array<u32, kNames.size()>, kThreadCount> rows{};
    std::barrier start(kThreadCount);

    {
        std::vector<std::jthread> threads;

        for (u32 thread = 0; thread < kThreadCount; ++thread) {
            threads.emplace_back([&, thread] {
                start.arrive_and_wait();

                // Each in another order.
                for (usize i = 0; i < kNames.size(); ++i) {
                    const usize name = (i + thread * 37) % kNames.size();
                    rows[thread][name] = core->RowOf(kNames[name], false);
                }
            });
        }
    }

    for (const auto &ofThread : rows) {
        REQUIRE(ofThread == rows.front());
    }

    std::array<u32, kNames.size()> sorted = rows.front();
    std::ranges::sort(sorted);
    REQUIRE(std::ranges::equal(sorted, std::views::iota(1U, static_cast<u32>(kNames.size()) + 1)));

    for (usize i = 0; i < kNames.size(); ++i) {
        REQUIRE(core->NameOf(rows.front()[i]) == kNames[i].View());
    }
}

// ===================================================================================================
// Frames
// ===================================================================================================

TEST_CASE("ProfilerCore - a row adds up every call of a frame, on all threads", "[core][profiler]") {
    Fixture fixture;
    ThreadTimes &other = fixture.Core.ClaimThread();
    const u32 row = fixture.Core.RowOf("Physics", false);

    fixture.Main.Add(row, 3);
    fixture.Main.Add(row, 4);
    other.Add(row, 20);
    fixture.EndFrame();
    REQUIRE(fixture.Rows() == Rows{ "Physics x3 CPU 27 GPU" });

    // This frame must only contain what was added since the last one.
    other.Add(row, 5);
    fixture.EndFrame();
    REQUIRE(fixture.Rows() == Rows{ "Physics x1 CPU 27 5 GPU" });
}

TEST_CASE("ProfilerCore - ticks become milliseconds", "[core][profiler]") {
    Fixture fixture;
    fixture.Core.Restart(0, 0.25);
    fixture.Core.EndFrame(10, fixture.Main);
    fixture.Add("Physics", 6);
    fixture.Core.EndFrame(50, fixture.Main);

    REQUIRE(fixture.Rows() == Rows{ "Physics x1 CPU 1.5 GPU" });
    REQUIRE(fixture.Core.Frame().Total.Latest() == 10.0F);
}

TEST_CASE("ProfilerCore - what doesn't run in a frame gets 0, and what is new has no times from before", "[core][profiler]") {
    Fixture fixture;
    fixture.Add("Physics", 1);
    fixture.EndFrame();

    fixture.Add("Animation", 2);
    fixture.EndFrame();

    fixture.EndFrame();

    fixture.Add("Physics", 4);
    fixture.EndFrame();

    REQUIRE(fixture.Rows() == Rows{ "Physics x1 CPU 1 0 0 4 GPU", "Animation x0 CPU 2 0 0 GPU" });
}

TEST_CASE("ProfilerCore - the rows are in the order they first ran", "[core][profiler]") {
    Fixture fixture;

    // These names are known, but nothing was measured for them, so they don't have a row.
    (void)fixture.Core.RowOf("Audio", false);
    (void)fixture.Core.RowOf("Animation", false);

    fixture.Add("Physics", 1);
    fixture.EndFrame();
    fixture.Add("Animation", 1);
    fixture.Add("Physics", 1);
    fixture.EndFrame();

    REQUIRE(fixture.Rows() == Rows{ "Physics x1 CPU 1 1 GPU", "Animation x1 CPU 1 GPU" });
}

TEST_CASE("ProfilerCore - a call that takes no time still counts", "[core][profiler]") {
    Fixture fixture;
    fixture.Add("Physics", 0);
    fixture.EndFrame();

    REQUIRE(fixture.Rows() == Rows{ "Physics x1 CPU 0 GPU" });
}

TEST_CASE("ProfilerCore - the first frame starts after Restart, and nothing from before is in it", "[core][profiler]") {
    const auto core = CreateScope<ProfilerCore>();
    ThreadTimes &thread = core->ClaimThread();
    const u32 row = core->RowOf("Physics", false);

    // This was measured while the profiler was off, so it must not be counted.
    thread.Add(row, 1'000);
    REQUIRE(core->FrameStart() == 0);

    core->Restart(40, 1.0);
    REQUIRE(core->FrameStart() == 0);

    // This belongs to the rest of the frame in which the profiler was turned on, so it must not be counted.
    thread.Add(row, 2'000);
    core->EndFrame(50, thread);
    REQUIRE(core->FrameStart() == 50);
    REQUIRE(core->Frame().Total.Count() == 0);
    REQUIRE(core->Rows().empty());

    thread.Add(row, 7);
    core->EndFrame(80, thread);
    REQUIRE(core->FrameStart() == 80);
    REQUIRE(core->Frame().Total.Count() == 1);
    REQUIRE(core->Frame().Total.Latest() == 30.0F);
    REQUIRE(core->Rows().size() == 1);
    REQUIRE(core->Rows()[0].Cpu.Count() == 1);
    REQUIRE(core->Rows()[0].Cpu.Latest() == 7.0F);
}

TEST_CASE("ProfilerCore - Restart forgets the times, but not the names", "[core][profiler]") {
    Fixture fixture;
    const u32 physics = fixture.Core.RowOf("Physics", false);

    for (u32 frame = 0; frame < 3; ++frame) {
        fixture.Add("Physics", 1);
        fixture.Core.AddGpuFrame(fixture.Now, std::array{ GpuTime{ .Row = physics, .Milliseconds = 2.0F } }, 3.0F);
        fixture.EndFrame();
    }

    REQUIRE(fixture.Rows() == Rows{ "Physics x1 CPU 1 1 1 GPU 2 2 2" });

    fixture.Core.Restart(fixture.Now, 1.0);
    REQUIRE(fixture.Core.Rows().empty());
    REQUIRE(fixture.Core.Frame().Total.Count() == 0);
    REQUIRE(fixture.Core.Frame().Cpu.Count() == 0);
    REQUIRE(fixture.Core.Frame().Gpu.Count() == 0);
    REQUIRE(fixture.Core.RowOf("Physics", false) == physics);

    fixture.EndFrame();
    fixture.Add("Animation", 5);
    fixture.EndFrame();
    REQUIRE(fixture.Rows() == Rows{ "Animation x1 CPU 5 GPU" });

    // `Animation` ran in an earlier frame, but not in this one.
    fixture.Add("Physics", 6);
    fixture.EndFrame();
    REQUIRE(fixture.Rows() == Rows{ "Animation x0 CPU 5 0 GPU", "Physics x1 CPU 6 GPU" });
}

TEST_CASE("ProfilerCore - only the waits of the main thread aren't work", "[core][profiler]") {
    Fixture fixture;
    ThreadTimes &other = fixture.Core.ClaimThread();

    const u32 wait = fixture.Core.RowOf("Wait", true);

    // The first call with a name decides whether it is a wait.
    REQUIRE(fixture.Core.RowOf("Wait", false) == wait);

    fixture.Main.Add(wait, 30);
    fixture.Main.Add(wait, 10);
    fixture.Add("Physics", 50);
    fixture.EndFrame(100);
    REQUIRE(fixture.Core.Frame().Total.Latest() == 100.0F);
    REQUIRE(fixture.Core.Frame().Cpu.Latest() == 60.0F);

    other.Add(wait, 90);
    fixture.EndFrame(100);
    REQUIRE(fixture.Core.Frame().Total.Latest() == 100.0F);
    REQUIRE(fixture.Core.Frame().Cpu.Latest() == 100.0F);

    // The wait started before the frame did, so it is longer than the frame.
    fixture.Main.Add(wait, 150);
    fixture.EndFrame(100);
    REQUIRE(fixture.Core.Frame().Cpu.Latest() == 0.0F);

    REQUIRE(fixture.Rows() == Rows{ "Wait x1 CPU 40 90 150 GPU", "Physics x0 CPU 50 0 0 GPU" });
}

TEST_CASE("ProfilerCore - a skipped frame leaves nothing behind", "[core][profiler]") {
    Fixture fixture;
    const u32 physics = fixture.Core.RowOf("Physics", false);
    fixture.Add("Physics", 1);
    fixture.EndFrame(10);

    fixture.Add("Physics", 500);
    fixture.Main.Add(fixture.Core.RowOf("Wait", true), 500);
    fixture.Core.AddGpuFrame(fixture.Now, std::array{ GpuTime{ .Row = physics, .Milliseconds = 500.0F } }, 500.0F);
    fixture.Now += 1'000;
    fixture.Core.SkipFrame(fixture.Now);
    REQUIRE(fixture.Core.FrameStart() == fixture.Now);

    fixture.Add("Physics", 2);
    fixture.EndFrame(20);

    REQUIRE(fixture.Rows() == Rows{ "Physics x1 CPU 1 2 GPU" });
    REQUIRE(fixture.Core.Frame().Total.Count() == 2);
    REQUIRE(fixture.Core.Frame().Total.Latest() == 20.0F);
    REQUIRE(fixture.Core.Frame().Cpu.Latest() == 20.0F);
    REQUIRE(fixture.Core.Frame().Gpu.Count() == 0);
}

// ===================================================================================================
// GPU times
// ===================================================================================================

TEST_CASE("ProfilerCore - GPU times count for the frame that ends next", "[core][profiler]") {
    Fixture fixture;
    const u32 shadows = fixture.Core.RowOf("Shadows", false);
    const u32 blur = fixture.Core.RowOf("Blur", false);

    fixture.Add("Shadows", 1);
    fixture.EndFrame();
    REQUIRE(fixture.Core.Frame().Gpu.Count() == 0);

    // `Blur` occurs twice with the same row, so its times are added up.
    fixture.Add("Shadows", 1);
    fixture.Core.AddGpuFrame(fixture.Now,
                             std::array{ GpuTime{ .Row = blur, .Milliseconds = 1.0F },
                                         GpuTime{ .Row = shadows, .Milliseconds = 2.0F },
                                         GpuTime{ .Row = blur, .Milliseconds = 0.5F } },
                             4.0F);
    REQUIRE(fixture.Core.Frame().Gpu.Count() == 0);
    fixture.EndFrame();

    // `Blur` only ran on the GPU, so it has no calls and no CPU times.
    REQUIRE(fixture.Rows() == Rows{ "Shadows x1 CPU 1 1 GPU 2", "Blur x0 CPU GPU 1.5" });
    REQUIRE(fixture.Core.Frame().Gpu.Count() == 1);
    REQUIRE(fixture.Core.Frame().Gpu.Latest() == 4.0F);

    // There were no GPU times in this frame. That isn't the same as a time of 0, so the rows don't get a new one.
    fixture.Add("Shadows", 1);
    fixture.EndFrame();
    REQUIRE(fixture.Rows() == Rows{ "Shadows x1 CPU 1 1 1 GPU 2", "Blur x0 CPU GPU 1.5" });
    REQUIRE(fixture.Core.Frame().Gpu.Count() == 1);

    // This time there are GPU times, but not for `Shadows`. Its row gets a 0.
    fixture.Core.AddGpuFrame(fixture.Now, std::array{ GpuTime{ .Row = blur, .Milliseconds = 3.0F } }, 3.0F);
    fixture.EndFrame();
    REQUIRE(fixture.Rows() == Rows{ "Shadows x0 CPU 1 1 1 0 GPU 2 0", "Blur x0 CPU GPU 1.5 3" });
}

TEST_CASE("ProfilerCore - a GPU frame from before Restart is ignored", "[core][profiler]") {
    Fixture fixture;
    const std::array times{ GpuTime{ .Row = fixture.Core.RowOf("Shadows", false), .Milliseconds = 2.0F } };
    fixture.Core.Restart(5'000, 1.0);
    fixture.Now = 6'000;
    fixture.Core.EndFrame(fixture.Now, fixture.Main);

    fixture.Core.AddGpuFrame(4'999, times, 2.0F);
    fixture.EndFrame();
    REQUIRE(fixture.Core.Frame().Gpu.Count() == 0);
    REQUIRE(fixture.Core.Rows().empty());

    // This frame was recorded right after the profiler was turned on, before the first whole frame.
    fixture.Core.AddGpuFrame(5'000, times, 2.0F);
    fixture.EndFrame();
    REQUIRE(fixture.Core.Frame().Gpu.Count() == 1);
    REQUIRE(fixture.Rows() == Rows{ "Shadows x0 CPU GPU 2" });
}

// ===================================================================================================
// Limits
// ===================================================================================================

TEST_CASE("ProfilerCore - keeps the last 1,000 frames, also while new names appear", "[core][profiler]") {
    static constexpr auto kNames = makeNames<300>();
    constexpr u32 kFrames = 2'600;

    /** @brief Returns how many names have run until a frame. The memory for the names grows in steps, and these numbers
     * reach each of them. */
    const auto nameCountIn = [](u32 frame) { return frame < 500 ? 10U : frame < 1'500 ? 63U : frame < 2'300 ? 64U : 300U; };
    const auto timeOf = [](u32 frame, u32 name) { return (frame * 7 + name * 13) % 1'000; };

    Fixture fixture;

    for (u32 frame = 0; frame < kFrames; ++frame) {
        for (u32 name = 0; name < nameCountIn(frame); ++name) {
            fixture.Add(kNames[name], timeOf(frame, name));
        }

        fixture.EndFrame(1 + frame % 50);

        // Calling `Rows` between two frames must not change the result.
        if (0 == frame % 700) REQUIRE(fixture.Core.Rows().size() == nameCountIn(frame));
    }

    const std::span<const ProfileRow> rows = fixture.Core.Rows();
    REQUIRE(rows.size() == kNames.size());
    REQUIRE(fixture.Core.Frame().Total.Count() == TimeHistory::kCapacity);

    for (u32 name = 0; name < kNames.size(); ++name) {
        CAPTURE(name);
        const u32 firstFrame = name < 10 ? 0U : name < 63 ? 500U : name < 64 ? 1'500U : 2'300U;
        const u32 count = std::min(kFrames - firstFrame, TimeHistory::kCapacity);

        REQUIRE(rows[name].Name == kNames[name].View());
        REQUIRE(rows[name].Cpu.Count() == count);
        REQUIRE(rows[name].Gpu.Count() == 0);

        bool isRight = true;

        for (u32 i = 0; i < count; ++i) {
            isRight = isRight && rows[name].Cpu.At(i) == static_cast<f32>(timeOf(kFrames - count + i, name));
        }

        REQUIRE(isRight);
    }
}

TEST_CASE("ProfilerCore - a frame can hold a million calls, and sums may start over", "[core][profiler]") {
    Fixture fixture;
    constexpr u32 kMostCalls = (1U << kProfileCallBits) - 1;

    SECTION("calls") {
        for (u32 frame = 0; frame < 3; ++frame) {
            const u32 row = fixture.Core.RowOf("Physics", false);

            for (u32 call = 0; call < kMostCalls; ++call) {
                fixture.Main.Add(row, 1);
            }

            fixture.EndFrame();
            REQUIRE(fixture.Core.Rows()[0].Calls == kMostCalls);
            REQUIRE(fixture.Core.Rows()[0].Cpu.Latest() == static_cast<f32>(kMostCalls));
        }
    }

    SECTION("ticks") {
        // This is the largest time that fits. The sum overflows in every frame except the first.
        constexpr u64 kMostTicks = (u64{ 1 } << (64 - kProfileCallBits)) - 1;

        for (u32 frame = 0; frame < 5; ++frame) {
            CAPTURE(frame);
            fixture.Add("Physics", kMostTicks);
            fixture.EndFrame();
            REQUIRE(fixture.Core.Rows()[0].Calls == 1);
            REQUIRE(fixture.Core.Rows()[0].Cpu.Latest() == static_cast<f32>(kMostTicks));
        }
    }
}

// ===================================================================================================
// Threads
// ===================================================================================================

TEST_CASE("ProfilerCore - every thread gets a table of its own until there is none left", "[core][profiler]") {
    const auto core = CreateScope<ProfilerCore>();
    std::vector<ThreadTimes *> threads;

    for (u32 i = 0; i < kMaxProfiledThreads; ++i) {
        threads.push_back(&core->ClaimThread());
        REQUIRE(core->IndexOf(*threads.back()) == i);
        REQUIRE(threads.back() != &core->UnseenThread());
    }

    // All tables are in use, so these calls get the shared table. Its times never appear in any row.
    for (u32 repeat = 0; repeat < 3; ++repeat) {
        REQUIRE(&core->ClaimThread() == &core->UnseenThread());
    }

    core->Restart(0, 1.0);
    core->EndFrame(1, *threads[0]);

    const u32 row = core->RowOf("Physics", false);
    core->UnseenThread().Add(row, 1'000);
    threads.front()->Add(row, 1);
    threads.back()->Add(row, 2);
    core->EndFrame(2, *threads[0]);
    REQUIRE(core->Rows().size() == 1);
    REQUIRE(core->Rows()[0].Calls == 2);
    REQUIRE(core->Rows()[0].Cpu.Latest() == 3.0F);

    // Releasing the shared table must not make it available as a normal one.
    core->ReleaseThread(core->UnseenThread());
    REQUIRE(&core->ClaimThread() == &core->UnseenThread());

    core->ReleaseThread(*threads[7]);
    REQUIRE(&core->ClaimThread() == threads[7]);
    REQUIRE(&core->ClaimThread() == &core->UnseenThread());
}

TEST_CASE("ProfilerCore - what a thread measured right before it ended still counts, once", "[core][profiler]") {
    Fixture fixture;
    const u32 row = fixture.Core.RowOf("Physics", false);

    ThreadTimes &first = fixture.Core.ClaimThread();
    first.Add(row, 5);
    fixture.Core.ReleaseThread(first);

    // The next thread gets the same table and continues with it.
    ThreadTimes &second = fixture.Core.ClaimThread();
    REQUIRE(&second == &first);
    second.Add(row, 7);
    fixture.EndFrame();
    REQUIRE(fixture.Rows() == Rows{ "Physics x2 CPU 12 GPU" });

    second.Add(row, 1);
    fixture.Core.ReleaseThread(second);
    fixture.EndFrame();
    REQUIRE(fixture.Rows() == Rows{ "Physics x1 CPU 12 1 GPU" });
}

TEST_CASE("ProfilerCore - frames that end while other threads measure lose nothing and count nothing twice", "[core][profiler]") {
    static constexpr auto kNames = makeNames<8>();
    constexpr u32 kThreadCount = 6;
    constexpr u32 kCallsPerThread = 400'000;

    Fixture fixture;
    std::atomic<u32> running{ kThreadCount };
    std::vector<std::jthread> threads;

    for (u32 thread = 0; thread < kThreadCount; ++thread) {
        threads.emplace_back([&, thread] {
            for (u32 part = 0; part < 4; ++part) {
                // Claim a table again in each round, as if the thread had ended and a new one had started. The new one
                // gets a table that was used before.
                ThreadTimes &times = fixture.Core.ClaimThread();

                for (u32 call = 0; call < kCallsPerThread / 4; ++call) {
                    times.Add(fixture.Core.RowOf(kNames[(call + thread) % kNames.size()], false), 3);
                }

                fixture.Core.ReleaseThread(times);
            }

            --running;
        });
    }

    u64 calls = 0;
    f64 ticks = 0.0;
    u32 frames = 0;

    // End one more frame after the last thread has finished.
    for (bool isLast = false; !isLast;) {
        isLast = 0 == running;
        fixture.EndFrame();
        ++frames;

        for (const ProfileRow &row : fixture.Core.Rows()) {
            calls += row.Calls;
            ticks += static_cast<f64>(row.Cpu.Latest());
        }
    }

    CAPTURE(frames);
    REQUIRE(calls == u64{ kThreadCount } * kCallsPerThread);
    REQUIRE(ticks == 3.0 * kThreadCount * kCallsPerThread);
    REQUIRE(fixture.Core.Rows().size() == kNames.size());
}

#endif
