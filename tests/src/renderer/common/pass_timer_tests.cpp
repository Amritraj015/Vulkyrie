#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import tests.support.mock_backend;
import tests.support.profiler_session;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.debug.profiler;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.renderer.common.pass_timer;
import vulkyrie.rhi.device_creation_info;

#if VE_PROFILING

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;
using Vulkyrie::Tests::FindRow;
using Vulkyrie::Tests::GetRow;
using Vulkyrie::Tests::ProfilerSession;

namespace {

    using Names = std::vector<StaticString>;
    using Commands = std::vector<std::string>;

    /** @brief A pass timer, and the timestamps that the GPU returns. The profiler is on, and its first frame has
     * started. */
    struct Fixture final {
        Fixture() {
            Profiler::EndFrame();
        }

        /** @brief Records a frame in the current slot, which must be empty.
         * @param names The names of the passes.
         * @param listCount How many lists the passes are divided into, in equal parts and in order. */
        void Record(const Names &names, u32 listCount = 1) {
            const u32 passCount = static_cast<u32>(names.size());
            Timer.BeginFrame(passCount, listCount, [&names](u32 index) { return names[index]; });

            for (u32 list = 0; list < listCount; ++list) {
                const u32 begin = passCount * list / listCount;
                PassTimer<MockBackend>::List times = Timer.BeginList(List, list, begin);

                for (u32 pass = begin; pass < passCount * (list + 1) / listCount; ++pass) {
                    List.Commands.emplace_back("Pass");
                    times.EndPass();
                }
            }
        }

        /** @brief Acts as if the GPU had finished the frame of a slot, starts a new frame in the slot, and ends the
         * frame of the profiler.
         * @param slot The slot.
         * @param timestamps What the GPU wrote, in milliseconds. For each list, this is the start of the list, followed
         * by the end of each of its passes. */
        void Finish(u32 slot, std::vector<f32> timestamps) {
            Display.TimestampMs = std::move(timestamps);
            Timer.BeginSlot(slot);
            Profiler::EndFrame();
        }

        /** @brief Returns the GPU times of a name, with the oldest one first. */
        [[nodiscard]] static std::vector<f32> GpuTimesOf(std::string_view name) {
            return toVector(nullptr == FindRow(name) ? TimeHistory{} : GetRow(name).Gpu);
        }

        /** @brief Returns the GPU times of whole frames, with the oldest one first. */
        [[nodiscard]] static std::vector<f32> GpuFrames() {
            return toVector(Profiler::Frame().Gpu);
        }

        ProfilerSession Session;
        MockDisplay Display;
        MockContext Context{ DeviceCreationInfo{ .WindowHandle = { nullptr, &Display } } };
        PassTimer<MockBackend> Timer{ Context };
        MockCommandList List;

    private:
        [[nodiscard]] static std::vector<f32> toVector(const TimeHistory &history) {
            return std::views::iota(0U, history.Count()) | std::views::transform([&history](u32 i) { return history.At(i); }) | std::ranges::to<std::vector>();
        }
    };

    using Times = std::vector<f32>;

    template <u32 I> constexpr char kNameText[]{ 'P', 'a', 's', 's', '0' + I / 100, '0' + I / 10 % 10, '0' + I % 10, '\0' };

    /** @brief Returns 200 different names, `Pass000` to `Pass199`. */
    [[nodiscard]] Names manyNames() {
        return []<u32... I>(std::integer_sequence<u32, I...>) { return Names{ StaticString{ kNameText<I> }... }; }(std::make_integer_sequence<u32, 200>{});
    }

    /** @brief Returns timestamps for one list of passes that each take 1 ms. */
    [[nodiscard]] Times oneMillisecondEach(u32 passCount) {
        return std::views::iota(0U, passCount + 1) | std::views::transform([](u32 i) { return static_cast<f32>(i); }) | std::ranges::to<std::vector>();
    }

} // namespace

TEST_CASE("PassTimer - does nothing until the profiler is turned on", "[renderer][profiler]") {
    Fixture fixture;
    Profiler::SetEnabled(false);
    fixture.Display.TimestampMs = oneMillisecondEach(2);

    for (u32 frame = 0; frame < 4; ++frame) {
        fixture.Timer.BeginSlot(frame % 2);
        fixture.Record({ "Opaque", "Opaque" });
        Profiler::EndFrame();
    }

    REQUIRE(Profiler::Rows().empty());
    REQUIRE(fixture.List.Commands == Commands(8, "Pass"));
    REQUIRE(fixture.Display.CreatedTimestampPools.empty());
    REQUIRE(fixture.Display.TimestampReads == 0);
    REQUIRE(fixture.Display.TimestampResets.empty());
}

TEST_CASE("PassTimer - writes one timestamp when a list starts, and one after each pass", "[renderer][profiler]") {
    Fixture fixture;

    SECTION("in one list") {
        fixture.Record({ "A", "B", "C" });
        REQUIRE(fixture.List.Commands ==
                Commands{ "WriteTimestamp(0)", "Pass", "WriteTimestamp(1)", "Pass", "WriteTimestamp(2)", "Pass", "WriteTimestamp(3)" });
    }

    SECTION("in several, without two of them sharing one") {
        fixture.Record({ "A", "B", "C" }, 2);
        REQUIRE(fixture.List.Commands ==
                Commands{ "WriteTimestamp(0)", "Pass", "WriteTimestamp(1)", "WriteTimestamp(2)", "Pass", "WriteTimestamp(3)", "Pass", "WriteTimestamp(4)" });
    }
}

TEST_CASE("PassTimer - each pass lasts from the end of the one before it to its own", "[renderer][profiler]") {
    Fixture fixture;
    fixture.Record({ "Shadows", "Opaque" });
    REQUIRE(fixture.GpuFrames().empty());

    fixture.Finish(0, { 1.0F, 3.0F, 8.0F });
    REQUIRE(fixture.GpuTimesOf("Shadows") == Times{ 2.0F });
    REQUIRE(fixture.GpuTimesOf("Opaque") == Times{ 5.0F });
    REQUIRE(fixture.GpuFrames() == Times{ 7.0F });

    // Another order.
    fixture.Record({ "Opaque", "Shadows" });
    fixture.Finish(0, { 0.0F, 1.0F, 4.0F });
    REQUIRE(fixture.GpuTimesOf("Shadows") == Times{ 2.0F, 3.0F });
    REQUIRE(fixture.GpuTimesOf("Opaque") == Times{ 5.0F, 1.0F });
    REQUIRE(fixture.GpuFrames() == Times{ 7.0F, 4.0F });

    for (const std::string_view name : { "Shadows", "Opaque" }) {
        REQUIRE(GetRow(name).Calls == 1);
        REQUIRE(GetRow(name).Cpu.Count() == 2);
    }
}

TEST_CASE("PassTimer - the time between two lists belongs to no pass, but to the frame", "[renderer][profiler]") {
    Fixture fixture;
    fixture.Record({ "Shadows", "Opaque", "Bloom" }, 2);

    // There are 0.5 ms between the first list, which contains one pass, and the second list. No pass may get that time.
    fixture.Finish(0, { 1.0F, 3.0F, 3.5F, 4.5F, 8.0F });
    REQUIRE(fixture.GpuTimesOf("Shadows") == Times{ 2.0F });
    REQUIRE(fixture.GpuTimesOf("Opaque") == Times{ 1.0F });
    REQUIRE(fixture.GpuTimesOf("Bloom") == Times{ 3.5F });
    REQUIRE(fixture.GpuFrames() == Times{ 7.0F });
    REQUIRE(fixture.Display.TimestampResets == std::vector<u32>{ 5 });
}

TEST_CASE("PassTimer - new passes get their rows in the order they run in", "[renderer][profiler]") {
    // No other test uses these names. The profiler remembers every name, so the rows would otherwise already exist.
    Fixture fixture;
    fixture.Record({ "PassTimer row 3", "PassTimer row 1", "PassTimer row 2" }, 3);
    fixture.Finish(0, { 0.0F, 1.0F, 1.0F, 2.0F, 2.0F, 3.0F });

    const std::vector names =
        Profiler::Rows() | std::views::transform([](const ProfileRow &row) { return std::string{ row.Name.View() }; }) | std::ranges::to<std::vector>();
    REQUIRE(names == std::vector<std::string>{ "PassTimer row 3", "PassTimer row 1", "PassTimer row 2" });
}

TEST_CASE("PassTimer - passes with the same name share a row, which holds their sum", "[renderer][profiler]") {
    // These two texts are equal but have different addresses.
    static constexpr char kFirst[] = "Blur";
    static constexpr char kSecond[] = "Blur";

    Fixture fixture;
    fixture.Record({ StaticString{ kFirst }, "Tonemap", StaticString{ kSecond } });

    fixture.Finish(0, { 0.0F, 1.0F, 1.5F, 3.5F });
    REQUIRE(fixture.GpuTimesOf("Blur") == Times{ 3.0F });
    REQUIRE(fixture.GpuTimesOf("Tonemap") == Times{ 0.5F });
    REQUIRE(GetRow("Blur").Calls == 2);
    REQUIRE(GetRow("Blur").Cpu.Count() == 1);
}

TEST_CASE("PassTimer - a pass that didn't run gets 0, and a new one has no times from before", "[renderer][profiler]") {
    Fixture fixture;
    fixture.Record({ "Shadows", "Opaque" });
    fixture.Finish(0, { 0.0F, 1.0F, 2.0F });

    fixture.Record({ "Opaque", "Bloom" });
    fixture.Finish(0, { 0.0F, 4.0F, 9.0F });

    REQUIRE(fixture.GpuTimesOf("Shadows") == Times{ 1.0F, 0.0F });
    REQUIRE(fixture.GpuTimesOf("Opaque") == Times{ 1.0F, 4.0F });
    REQUIRE(fixture.GpuTimesOf("Bloom") == Times{ 5.0F });
    REQUIRE(GetRow("Shadows").Cpu.Count() == 2);
    REQUIRE(GetRow("Shadows").Cpu.Latest() == 0.0F);
    REQUIRE(GetRow("Bloom").Cpu.Count() == 1);
}

TEST_CASE("PassTimer - a frame without passes has no GPU time, and doesn't repeat an older one", "[renderer][profiler]") {
    Fixture fixture;
    fixture.Record({ "Opaque" });
    fixture.Finish(0, { 0.0F, 1.0F });
    REQUIRE(fixture.GpuFrames() == Times{ 1.0F });

    SECTION("that says so") {
        fixture.Record({});
    }

    SECTION("that never got as far as recording") {
    }

    SECTION("whose passes were dropped after recording them") {
        fixture.Record({ "Opaque" });
        fixture.Timer.DropFrame();
    }

    fixture.Finish(0, { 0.0F, 1.0F });
    REQUIRE(fixture.GpuFrames() == Times{ 1.0F });
    REQUIRE(fixture.GpuTimesOf("Opaque") == Times{ 1.0F });
    REQUIRE(fixture.Display.TimestampReads == 1);
}

TEST_CASE("PassTimer - keeps the slots apart, and empties each only after reading it", "[renderer][profiler]") {
    Fixture fixture;
    fixture.Timer.BeginSlot(0);
    fixture.Record({ "First" });
    fixture.Timer.BeginSlot(1);
    fixture.Record({ "Second", "Third" });
    REQUIRE(fixture.Display.TimestampReads == 0);
    REQUIRE(fixture.Display.TimestampResets.empty());

    fixture.Finish(0, { 0.0F, 1.0F });
    REQUIRE(fixture.GpuFrames() == Times{ 1.0F });
    REQUIRE(fixture.GpuTimesOf("First") == Times{ 1.0F });
    REQUIRE(fixture.GpuTimesOf("Second").empty());

    // Only the timestamps that were written are reset, because resetting more takes longer.
    REQUIRE(fixture.Display.TimestampResets == std::vector<u32>{ 2 });

    fixture.Finish(1, { 0.0F, 2.0F, 5.0F });
    REQUIRE(fixture.GpuFrames() == Times{ 1.0F, 5.0F });
    REQUIRE(fixture.GpuTimesOf("First") == Times{ 1.0F, 0.0F });
    REQUIRE(fixture.GpuTimesOf("Second") == Times{ 2.0F });
    REQUIRE(fixture.GpuTimesOf("Third") == Times{ 3.0F });
    REQUIRE(fixture.Display.TimestampResets == std::vector<u32>{ 2, 3 });
}

TEST_CASE("PassTimer - without timestamps, there are only the CPU's times", "[renderer][profiler]") {
    Fixture fixture;
    fixture.Record({ "Opaque" });
    fixture.Finish(0, {});

    REQUIRE(fixture.GpuFrames().empty());
    REQUIRE(GetRow("Opaque").Gpu.Count() == 0);
    REQUIRE(GetRow("Opaque").Cpu.Count() == 1);

    // The pool must still be reset. Otherwise, the next frame would write to timestamps that are already used.
    REQUIRE(fixture.Display.TimestampResets == std::vector<u32>{ 2 });
}

TEST_CASE("PassTimer - measures how long passes took to record", "[renderer][profiler]") {
    Fixture fixture;
    const Names names{ "Slow", "Quick", "Slow" };
    fixture.Timer.BeginFrame(3, 1, [&names](u32 index) { return names[index]; });

    {
        PassTimer<MockBackend>::List times = fixture.Timer.BeginList(fixture.List, 0, 0);

        for (const u32 milliseconds : { 20U, 1U, 5U }) {
            std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
            times.EndPass();
        }
    }

    // The CPU times belong to the frame in which the passes were recorded, and not to the one in which the GPU has
    // finished.
    Profiler::EndFrame();

    // Sleeping may take longer than requested, but never less. The tolerance is for rounding.
    REQUIRE(GetRow("Slow").Calls == 2);
    REQUIRE(GetRow("Slow").Cpu.Count() == 1);
    REQUIRE(GetRow("Slow").Cpu.Latest() >= 25.0F - 0.01F);
    REQUIRE(GetRow("Quick").Cpu.Latest() >= 1.0F - 0.01F);
    REQUIRE(Profiler::Frame().Total.Latest() >= GetRow("Slow").Cpu.Latest() + GetRow("Quick").Cpu.Latest());
}

TEST_CASE("PassTimer - times any number of passes, and only makes room for more when it has to", "[renderer][profiler]") {
    const Names names = manyNames();
    Fixture fixture;

    const auto runFrame = [&](u32 passCount) {
        CAPTURE(passCount);
        fixture.List.Commands.clear();
        fixture.Record({ names.begin(), names.begin() + passCount });
        REQUIRE(static_cast<u32>(std::ranges::count_if(fixture.List.Commands, [](const std::string &c) { return c != "Pass"; })) == passCount + 1);
        fixture.Finish(0, oneMillisecondEach(passCount));
        REQUIRE(Profiler::Frame().Gpu.Latest() == static_cast<f32>(passCount));
    };

    runFrame(1);
    runFrame(5);
    runFrame(7);
    runFrame(8);
    runFrame(3);
    REQUIRE(fixture.Display.CreatedTimestampPools == std::vector<u32>{ 2, 8, 16 });

    runFrame(200);
    runFrame(199);
    REQUIRE(fixture.Display.CreatedTimestampPools == std::vector<u32>{ 2, 8, 16, 256 });

    REQUIRE(Profiler::Rows().size() == 200);
    REQUIRE(fixture.GpuTimesOf("Pass000") == Times(7, 1.0F));
    REQUIRE(fixture.GpuTimesOf("Pass198") == Times{ 1.0F, 1.0F });
    REQUIRE(fixture.GpuTimesOf("Pass199") == Times{ 1.0F, 0.0F });
}

TEST_CASE("PassTimer - a frame that was recorded before measuring stopped or started again isn't counted", "[renderer][profiler]") {
    const bool startsAgain = GENERATE(false, true);
    CAPTURE(startsAgain);

    Fixture fixture;
    fixture.Record({ "Shadows", "Opaque" });
    fixture.Finish(0, { 0.0F, 1.0F, 2.0F });
    fixture.Record({ "Shadows", "Opaque" });

    Profiler::SetEnabled(false);

    if (startsAgain) {
        Profiler::SetEnabled(true);
        Profiler::EndFrame();
    }

    fixture.Finish(0, { 0.0F, 5.0F, 10.0F });

    // While the profiler is off, it keeps its times. Turning it on deletes them.
    REQUIRE(fixture.GpuFrames() == (startsAgain ? Times{} : Times{ 2.0F }));
    REQUIRE(fixture.GpuTimesOf("Opaque") == (startsAgain ? Times{} : Times{ 1.0F }));

    // The pool must be reset before it is used again, and it is still large enough.
    REQUIRE(fixture.Display.TimestampResets == std::vector<u32>{ 3, 3 });

    Profiler::SetEnabled(true);
    Profiler::EndFrame();
    fixture.Record({ "Opaque" });
    fixture.Finish(0, { 0.0F, 3.0F });
    REQUIRE(fixture.GpuFrames() == Times{ 3.0F });
    REQUIRE(fixture.GpuTimesOf("Opaque") == Times{ 3.0F });
    REQUIRE(nullptr == FindRow("Shadows"));
    REQUIRE(fixture.Display.CreatedTimestampPools == std::vector<u32>{ 4 });
}

TEST_CASE("PassTimer - several threads can each measure a list", "[renderer][profiler]") {
    constexpr u32 kListCount = 6;
    constexpr u32 kPassCount = 60;

    Fixture fixture;
    std::array<MockCommandList, kListCount> lists;

    for (u32 frame = 0; frame < 20; ++frame) {
        CAPTURE(frame);
        fixture.Timer.BeginFrame(kPassCount, kListCount, [](u32 index) { return 0 == index % 2 ? StaticString{ "Even" } : StaticString{ "Odd" }; });

        {
            std::vector<std::jthread> threads;

            for (u32 list = 0; list < kListCount; ++list) {
                threads.emplace_back([&, list] {
                    lists[list].Commands.clear();
                    PassTimer<MockBackend>::List times = fixture.Timer.BeginList(lists[list], list, list * kPassCount / kListCount);

                    for (u32 pass = 0; pass < kPassCount / kListCount; ++pass) {
                        times.EndPass();
                    }
                });
            }
        }

        // Each index must be written once, and in order.
        Commands expected;

        for (u32 i = 0; i < kPassCount + kListCount; ++i) {
            expected.push_back(std::format("WriteTimestamp({})", i));
        }

        REQUIRE((lists | std::views::transform(&MockCommandList::Commands) | std::views::join | std::ranges::to<Commands>()) == expected);

        fixture.Finish(0, oneMillisecondEach(kPassCount + kListCount - 1));
        REQUIRE(GetRow("Even").Calls == kPassCount / 2);
        REQUIRE(GetRow("Odd").Calls == kPassCount / 2);
        REQUIRE(GetRow("Even").Gpu.Latest() == static_cast<f32>(kPassCount / 2));
        REQUIRE(GetRow("Odd").Gpu.Latest() == static_cast<f32>(kPassCount / 2));
    }
}

#endif
