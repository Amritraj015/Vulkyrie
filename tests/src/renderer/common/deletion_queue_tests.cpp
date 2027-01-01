#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import tests.jobs.jobs_test_support;
import tests.support.mock_backend;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.jobs.job;
import vulkyrie.jobs.job_system;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;

namespace {

    /** @brief A deletion queue, and a job system with as many threads as the queue has workers. */
    template <typename B> struct Fixture final {
        explicit Fixture(u32 workerCount)
            : Info{ .WorkerCount = workerCount } {
            JobSystem::Shutdown();

            if (workerCount > 1) {
                // The main thread also counts as a worker, so start one fewer.
                REQUIRE(JobSystem::Initialize(JobSystemConfig{ .WorkerCount = workerCount - 1, .PinToCores = false }) == StatusCode::Successful);
            } else {
                // `Initialize` can't start a job system without workers, because 0 means one worker per core there.
                // Running a job first starts one without workers.
                JobSystem::Wait(JobSystem::Run([] {}));
            }

            REQUIRE(JobSystem::WorkerCount() == std::max(1U, workerCount));
        }

        Tests::JobSystemConfigRestorer Restorer;
        DeviceCreationInfo Info;
        MockContext Context{ Info };
        DeletionQueue<B> Queue{ Context, Info };
    };

    /** @brief Calls `function(workerIndex)` once on every thread of the job system, all at the same time. */
    template <typename TFunction> void OnEveryWorker(const TFunction &function) {
        // Each job waits until all of them are running, so no thread can take two.
        std::barrier start{ static_cast<std::ptrdiff_t>(JobSystem::WorkerCount()) };
        std::vector<JobHandle> jobs;

        for (u32 i = 0; i < JobSystem::WorkerCount(); ++i) {
            jobs.push_back(JobSystem::Run([&start, &function] {
                start.arrive_and_wait();
                function(JobSystem::CurrentWorkerIndex());
            }));
        }

        for (const JobHandle job : jobs) JobSystem::Wait(job);
    }

    [[nodiscard]] std::vector<u32> Sorted(std::vector<u32> values) {
        std::ranges::sort(values);
        return values;
    }

} // namespace

TEMPLATE_TEST_CASE("DeletionQueue - an object is freed only when its own slot comes round again",
                   "[renderer][deletionqueue]",
                   MockBackend,
                   MockThreeFrameBackend) {
    constexpr u32 kSlots = TestType::kFramesInFlight;
    const u32 workerCount = GENERATE(1U, 4U, 16U);
    Fixture<TestType> fixture{ workerCount };

    // What each worker pushed in each frame. There are enough frames to use every slot more than once.
    std::vector<std::vector<u32>> pushed;

    for (u32 frame = 0; frame < kSlots * 3; ++frame) {
        fixture.Context.DestroyedImages.clear();
        fixture.Queue.BeginSlot(frame % kSlots);

        // The GPU has only finished the previous frame of this slot, so nothing from a later frame may be freed.
        const std::vector<u32> expected = frame < kSlots ? std::vector<u32>{} : pushed[frame - kSlots];
        REQUIRE(Sorted(fixture.Context.DestroyedImages) == expected);

        OnEveryWorker([&fixture, frame](u32 worker) { fixture.Queue.Push(MockImage{ .Id = (frame * 100) + worker }); });

        std::vector<u32> &ids = pushed.emplace_back(workerCount);
        std::ranges::iota(ids, frame * 100);

        REQUIRE(Sorted(fixture.Context.DestroyedImages) == expected); // pushing frees nothing
        REQUIRE(fixture.Queue.PendingCount() == static_cast<usize>(workerCount) * std::min(frame + 1, kSlots));
    }
}

TEMPLATE_TEST_CASE("DeletionQueue - pushing after a skipped frame frees nothing early", "[renderer][deletionqueue]", MockBackend, MockThreeFrameBackend) {
    constexpr u32 kSlots = TestType::kFramesInFlight;
    Fixture<TestType> fixture{ 1 };

    fixture.Queue.BeginSlot(0);
    fixture.Queue.Push(MockImage{ .Id = 1 });

    // A skipped frame doesn't start a new slot, so whatever is deleted next still belongs to slot 0.
    fixture.Queue.Push(MockImage{ .Id = 2 });

    for (u32 slot = 1; slot < kSlots; ++slot) {
        fixture.Queue.BeginSlot(slot);
        REQUIRE(fixture.Context.DestroyedImages.empty());
        REQUIRE(fixture.Queue.PendingCount() == 2);
    }

    fixture.Queue.BeginSlot(0);
    REQUIRE(fixture.Context.DestroyedImages == std::vector<u32>{ 1, 2 });
    REQUIRE(fixture.Queue.PendingCount() == 0);
}

TEST_CASE("DeletionQueue - every worker can push at the same time", "[renderer][deletionqueue]") {
    constexpr u32 kWorkers = 8;
    // This is more than the initial capacity, so some workers grow their array while others write to theirs.
    constexpr u32 kImagesPerWorker = 500;
    Fixture<MockBackend> fixture{ kWorkers };

    OnEveryWorker([&fixture](u32 worker) {
        for (u32 i = 0; i < kImagesPerWorker; ++i) {
            fixture.Queue.Push(MockImage{ .Id = (worker * kImagesPerWorker) + i });
        }
    });

    fixture.Queue.Flush();

    std::vector<u32> expected(static_cast<usize>(kWorkers) * kImagesPerWorker);
    std::ranges::iota(expected, 0U);
    REQUIRE(Sorted(fixture.Context.DestroyedImages) == expected);
}

TEST_CASE("DeletionQueue - flush frees every kind of object in every slot once", "[renderer][deletionqueue]") {
    Fixture<MockBackend> fixture{ 4 };

    OnEveryWorker([&fixture](u32 worker) {
        switch (worker) {
            case 0:
                fixture.Queue.Push(MockImage{ .Id = 7 });
                break;
            case 1:
                fixture.Queue.Push(MockBuffer{});
                break;
            case 2:
                fixture.Queue.Push(MockSampler{});
                break;
            default:
                fixture.Queue.Push(MockPipeline{});
                fixture.Queue.Push(MockShaderModule{});
                break;
        }
    });
    REQUIRE(fixture.Queue.PendingCount() == 5);

    fixture.Queue.BeginSlot(1);
    fixture.Queue.Push(MockImage{ .Id = 8 });
    REQUIRE(fixture.Queue.PendingCount() == 6);
    REQUIRE(fixture.Context.DestroyedImages.empty());

    fixture.Queue.Flush();
    fixture.Queue.Flush();

    REQUIRE(fixture.Context.DestroyedImages == std::vector<u32>{ 7, 8 });
    REQUIRE(fixture.Context.OtherObjectsDestroyed == 4);
    REQUIRE(fixture.Queue.PendingCount() == 0);
}

TEST_CASE("DeletionQueue - a worker count of zero still gives the main thread a bucket", "[renderer][deletionqueue]") {
    Fixture<MockBackend> fixture{ 0 };

    fixture.Queue.Push(MockImage{ .Id = 1 });
    fixture.Queue.Flush();

    REQUIRE(fixture.Context.DestroyedImages == std::vector<u32>{ 1 });
}
