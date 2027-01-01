#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import tests.memory.memory_test_support;
import tests.renderer.frame_graph.frame_graph_test_support;
import tests.support.mock_backend;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.memory.memory_scope;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.renderer.common.frame_context;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.rendering_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;
using Vulkyrie::FrameGraphTests::RecordingBackend;

namespace {

    constexpr std::array kQueues{ QueueType::Graphics, QueueType::Compute, QueueType::Transfer };
    static_assert(kQueues.size() == static_cast<usize>(QueueType::Count), "Every queue type must be tested.");

    /** @brief A context and one initialized frame that uses it. */
    template <typename B> struct Fixture final {
        explicit Fixture(u32 workerCount)
            : Frame(Context, 0, workerCount, 0) {
            REQUIRE(Frame.Initialize() == StatusCode::Successful);
        }

        MockContext Context{ DeviceCreationInfo{} };
        FrameContext<B> Frame;
    };

} // namespace

TEST_CASE("FrameContext - only the first request of a frame resets the pool and begins the list", "[renderer][framecontext]") {
    Fixture<MockBackend> fixture{ 1 };
    REQUIRE(fixture.Context.PoolResets == std::vector<u32>{ 0, 0, 0 });

    for (u32 frame = 0; frame < 4; ++frame) {
        fixture.Frame.BeginFrame(frame);
        REQUIRE(fixture.Context.PoolResets == std::vector<u32>{ frame, 0, 0 });

        MockCommandList &list = fixture.Frame.AcquireCommandList(0, QueueType::Graphics);
        REQUIRE(&fixture.Frame.AcquireCommandList(0, QueueType::Graphics) == &list);
        REQUIRE(&fixture.Frame.AcquireCommandList(0, QueueType::Graphics) == &list);

        REQUIRE(fixture.Context.PoolResets == std::vector<u32>{ frame + 1, 0, 0 });
        REQUIRE(list.Begins == frame + 1);
        REQUIRE(list.Ends == frame);

        fixture.Frame.EndFrame();
        REQUIRE(list.Begins == frame + 1);
        REQUIRE(list.Ends == frame + 1);
    }
}

TEST_CASE("FrameContext - an unused list is never reset, begun, ended or returned", "[renderer][framecontext]") {
    Fixture<MockBackend> fixture{ 1 };

    fixture.Frame.BeginFrame(0);
    fixture.Frame.EndFrame();
    REQUIRE(fixture.Context.PoolResets == std::vector<u32>{ 0, 0, 0 });
    for (const QueueType queue : kQueues) REQUIRE(fixture.Frame.Lists(queue).empty());

    fixture.Frame.BeginFrame(1);
    const MockCommandList &graphics = fixture.Frame.AcquireCommandList(0, QueueType::Graphics);
    fixture.Frame.EndFrame();
    REQUIRE(fixture.Context.PoolResets == std::vector<u32>{ 1, 0, 0 });
    REQUIRE(fixture.Frame.Lists(QueueType::Graphics).size() == 1);
    REQUIRE(fixture.Frame.Lists(QueueType::Compute).empty());
    REQUIRE(fixture.Frame.Lists(QueueType::Transfer).empty());

    // Its counters show that the previous two frames never used the compute list.
    fixture.Frame.BeginFrame(2);
    const MockCommandList &compute = fixture.Frame.AcquireCommandList(0, QueueType::Compute);
    REQUIRE(compute.Begins == 1);
    REQUIRE(compute.Ends == 0);

    fixture.Frame.EndFrame();
    REQUIRE(fixture.Context.PoolResets == std::vector<u32>{ 1, 1, 0 });
    REQUIRE(compute.Ends == 1);
    REQUIRE(graphics.Begins == 1);
    REQUIRE(graphics.Ends == 1);
    REQUIRE(fixture.Frame.Lists(QueueType::Graphics).empty());
    REQUIRE(fixture.Frame.Lists(QueueType::Compute).size() == 1);
}

TEST_CASE("FrameContext - every worker and queue has its own list", "[renderer][framecontext]") {
    const u32 workerCount = GENERATE(1U, 4U, 16U);
    Fixture<MockParallelBackend> fixture{ workerCount };
    fixture.Frame.BeginFrame(0);

    std::set<const MockSilentCommandList *> lists;
    for (u32 worker = 0; worker < workerCount; ++worker) {
        for (const QueueType queue : kQueues) lists.insert(&fixture.Frame.AcquireCommandList(worker, queue));
    }

    REQUIRE(lists.size() == workerCount * kQueues.size());
    REQUIRE(fixture.Context.PoolResets == std::vector<u32>(workerCount * kQueues.size(), 1));
}

TEST_CASE("FrameContext - Lists returns the used lists in worker order", "[renderer][framecontext]") {
    Fixture<MockParallelBackend> fixture{ 6 };
    fixture.Frame.BeginFrame(0);

    std::array<std::array<const MockSilentCommandList *, 3>, kQueues.size()> expected{};
    for (usize q = 0; q < kQueues.size(); ++q) {
        // The workers ask for their lists in a different order. Workers 0, 3 and 5 must still get the places 0, 1 and
        // 2.
        for (const u32 worker : { 5U, 0U, 3U }) expected[q][worker / 2] = &fixture.Frame.AcquireCommandList(worker, kQueues[q]);
        REQUIRE(fixture.Frame.Lists(kQueues[q]).empty());
    }

    fixture.Frame.EndFrame();
    for (usize q = 0; q < kQueues.size(); ++q) REQUIRE(std::ranges::equal(fixture.Frame.Lists(kQueues[q]), expected[q]));

    fixture.Frame.BeginFrame(1);
    for (const QueueType queue : kQueues) REQUIRE(fixture.Frame.Lists(queue).empty());
}

TEST_CASE("FrameContext - GetStatistics adds up the lists that this frame used, and no others", "[renderer][framecontext]") {
    Fixture<RecordingBackend> fixture{ 4 };

    const auto record = [&fixture](u32 group, QueueType queue, const CommandStatistics &statistics) {
        constexpr std::array<ImageBarrier<MockImage>, 1> barrier{};
        MockCommandList &list = fixture.Frame.AcquireCommandList(group, queue);

        for (u32 i = 0; i < statistics.BarrierBatches; ++i) list.EmitBarriers(barrier, {});
        for (u32 i = 0; i < statistics.DrawCalls; ++i) list.Draw(3, 1, 0, 0);
        for (u32 i = 0; i < statistics.PipelineBinds; ++i) list.BindPipeline({});
    };

    fixture.Frame.BeginFrame(0);
    record(0, QueueType::Graphics, { .DrawCalls = 20, .BarrierBatches = 1, .PipelineBinds = 3 });
    record(3, QueueType::Graphics, { .DrawCalls = 2, .BarrierBatches = 10, .PipelineBinds = 30 });
    record(1, QueueType::Compute, { .BarrierBatches = 4, .PipelineBinds = 5 });
    record(3, QueueType::Transfer, { .BarrierBatches = 6 });
    REQUIRE(fixture.Frame.GetStatistics() == CommandStatistics{});

    fixture.Frame.EndFrame();
    REQUIRE(fixture.Frame.GetStatistics() == CommandStatistics{ .DrawCalls = 22, .BarrierBatches = 21, .PipelineBinds = 38 });

    fixture.Frame.BeginFrame(1);
    REQUIRE(fixture.Frame.GetStatistics() == CommandStatistics{});

    // The other three lists still contain the commands of the previous frame, which must not be counted.
    record(0, QueueType::Graphics, { .DrawCalls = 1 });
    fixture.Frame.EndFrame();
    REQUIRE(fixture.Frame.GetStatistics() == CommandStatistics{ .DrawCalls = 1 });

    fixture.Frame.BeginFrame(2);
    fixture.Frame.EndFrame();
    REQUIRE(fixture.Frame.GetStatistics() == CommandStatistics{});
}

TEST_CASE("FrameContext - every worker can ask for its lists at the same time", "[renderer][framecontext]") {
    constexpr u32 kWorkers = 16;
    constexpr u32 kFrames = 50;

    Fixture<MockParallelBackend> fixture{ kWorkers };

    for (u32 frame = 0; frame < kFrames; ++frame) {
        fixture.Frame.BeginFrame(frame);

        std::array<std::array<const MockSilentCommandList *, kQueues.size()>, kWorkers> first{};
        std::array<std::array<const MockSilentCommandList *, kQueues.size()>, kWorkers> second{};

        {
            std::barrier start{ kWorkers };
            std::vector<std::jthread> threads;

            for (u32 worker = 0; worker < kWorkers; ++worker) {
                threads.emplace_back([&, worker] {
                    start.arrive_and_wait();
                    for (usize q = 0; q < kQueues.size(); ++q) first[worker][q] = &fixture.Frame.AcquireCommandList(worker, kQueues[q]);
                    for (usize q = 0; q < kQueues.size(); ++q) second[worker][q] = &fixture.Frame.AcquireCommandList(worker, kQueues[q]);
                });
            }
        }

        fixture.Frame.EndFrame();
        REQUIRE(first == second);

        for (usize q = 0; q < kQueues.size(); ++q) {
            REQUIRE(std::ranges::equal(fixture.Frame.Lists(kQueues[q]), first, {}, {}, [q](const auto &lists) { return lists[q]; }));
        }
    }

    REQUIRE(fixture.Context.PoolResets == std::vector<u32>(kWorkers * kQueues.size(), kFrames));
}

TEST_CASE("FrameContext - still returns a list after the driver fails", "[renderer][framecontext]") {
    const bool failReset = GENERATE(true, false);
    // 0: The pool has never been reset before.
    const u32 failingFrame = GENERATE(0U, 1U, 2U);
    Fixture<MockBackend> fixture{ 1 };

    const MockCommandList *previous = nullptr;
    for (u32 frame = 0; frame < failingFrame; ++frame) {
        fixture.Frame.BeginFrame(frame);
        previous = &fixture.Frame.AcquireCommandList(0, QueueType::Graphics);
        fixture.Frame.EndFrame();
    }

    (failReset ? fixture.Context.FailPoolResets : fixture.Context.FailPoolAcquires) = true;

    fixture.Frame.BeginFrame(failingFrame);
    const MockCommandList &list = fixture.Frame.AcquireCommandList(0, QueueType::Graphics);
    REQUIRE((nullptr == previous || previous == &list));
    REQUIRE(list.Begins == failingFrame + 1);

    fixture.Frame.EndFrame();
    REQUIRE(list.Ends == failingFrame + 1);
    REQUIRE(std::ranges::equal(fixture.Frame.Lists(QueueType::Graphics), std::array{ &list }));
}

TEST_CASE("FrameContext - Initialize reports a pool or a list that can't be created", "[renderer][framecontext]") {
    MockContext context{ DeviceCreationInfo{} };
    FrameContext<MockParallelBackend> frame{ context, 0, 4, 0 };

    SECTION("pool") {
        context.FailPoolCreates = true;
        REQUIRE(frame.Initialize() == StatusCode::FailedToCreateCommandPool);
    }

    SECTION("list") {
        context.FailPoolAcquires = true;
        REQUIRE(frame.Initialize() == StatusCode::FailedToAllocateCommandBuffer);
    }
}

TEST_CASE("FrameContext - creates pools for at least one worker, and only one if the backend can't record in parallel", "[renderer][framecontext]") {
    REQUIRE(Fixture<MockParallelBackend>{ 0 }.Frame.GetWorkerCount() == 1);
    REQUIRE(Fixture<MockParallelBackend>{ 16 }.Frame.GetWorkerCount() == 16);
    REQUIRE(Fixture<MockParallelBackend>{ 16 }.Context.PoolResets.size() == 16 * kQueues.size());

    REQUIRE(Fixture<MockBackend>{ 16 }.Frame.GetWorkerCount() == 1);
    REQUIRE(Fixture<MockBackend>{ 16 }.Context.PoolResets.size() == kQueues.size());
}

TEST_CASE("FrameContext - keeps its slot and the whole 64-bit frame number", "[renderer][framecontext]") {
    constexpr u64 kFrame = (u64{ 1 } << 40) + 7;

    MockContext context{ DeviceCreationInfo{} };
    FrameContext<MockBackend> frame{ context, 1, 1, 0 };
    REQUIRE(frame.Initialize() == StatusCode::Successful);

    frame.BeginFrame(kFrame);
    REQUIRE(frame.GetFrameIndex() == kFrame);
    REQUIRE(frame.GetSlot() == 1);
}

TEST_CASE("FrameContext - a frame allocates nothing", "[renderer][framecontext]") {
    if (!MemoryTests::GlobalNewOverrideActive()) {
        SUCCEED("The global new override is disabled in this build.");
        return;
    }

    constexpr u32 kWorkers = 16;
    Fixture<MockParallelBackend> fixture{ kWorkers };

    const i64 before = MemoryTracker::TotalAllocated(MemoryTag::Rendering);

    {
        VE_MEMORY_SCOPE(MemoryTag::Rendering);

        for (u32 frame = 0; frame < 3; ++frame) {
            fixture.Frame.BeginFrame(frame);

            for (u32 worker = 0; worker < kWorkers; ++worker) {
                for (const QueueType queue : kQueues) (void)fixture.Frame.AcquireCommandList(worker, queue);
            }

            fixture.Frame.EndFrame();
        }
    }

    REQUIRE(MemoryTracker::TotalAllocated(MemoryTag::Rendering) == before);
    REQUIRE(fixture.Frame.Lists(QueueType::Graphics).size() == kWorkers);
}
