#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import tests.renderer.support.mock_backend;
import vulkyrie.core.types;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.rhi.rhi_types;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;

namespace {

    struct Fixture final {
        explicit Fixture(u32 workerCount)
            : Info{ .WorkerCount = workerCount } {
        }

        DeviceCreationInfo Info;
        MockContext Context{ Info };
        DeletionQueue<MockBackend> Queue{ Context, Info };
    };

    [[nodiscard]] std::vector<u32> Sorted(std::vector<u32> values) {
        std::ranges::sort(values);
        return values;
    }

} // namespace

TEST_CASE("DeletionQueue - each slot frees exactly what every worker pushed to it", "[renderer][deletionqueue]") {
    const u32 workerCount = GENERATE(1U, 4U, 16U);
    Fixture fixture{ workerCount };

    // Enough rounds to use every slot more than once.
    for (u32 frame = 0; frame < MockBackend::kFramesInFlight * 3; ++frame) {
        fixture.Queue.Collect(frame);
        fixture.Context.DestroyedImages.clear();

        std::vector<u32> pushed;
        for (u32 worker = 0; worker < workerCount; ++worker) {
            const u32 id = (frame * 100) + worker;
            fixture.Queue.Push(MockImage{ .Id = id }, worker);
            pushed.push_back(id);
        }

        REQUIRE(fixture.Queue.PendingCount() == workerCount);
        REQUIRE(fixture.Context.DestroyedImages.empty());

        fixture.Queue.Collect(frame + 1);

        REQUIRE(Sorted(fixture.Context.DestroyedImages) == pushed);
        REQUIRE(fixture.Queue.PendingCount() == 0);
    }
}

TEST_CASE("DeletionQueue - every worker can push at the same time", "[renderer][deletionqueue]") {
    constexpr u32 kWorkers = 8;
    constexpr u32 kImagesPerWorker = 500; // past the initial capacity, so buckets grow while others are written
    Fixture fixture{ kWorkers };

    {
        std::vector<std::jthread> threads;
        for (u32 worker = 0; worker < kWorkers; ++worker) {
            threads.emplace_back([&fixture, worker] {
                for (u32 i = 0; i < kImagesPerWorker; ++i) {
                    fixture.Queue.Push(MockImage{ .Id = (worker * kImagesPerWorker) + i }, worker);
                }
            });
        }
    }

    fixture.Queue.Flush();

    std::vector<u32> expected(static_cast<usize>(kWorkers) * kImagesPerWorker);
    std::ranges::iota(expected, 0U);
    REQUIRE(Sorted(fixture.Context.DestroyedImages) == expected);
}

TEST_CASE("DeletionQueue - flush frees every kind of object once", "[renderer][deletionqueue]") {
    Fixture fixture{ 4 };

    fixture.Queue.Push(MockImage{ .Id = 7 }, 0);
    fixture.Queue.Push(MockBuffer{}, 1);
    fixture.Queue.Push(MockSampler{}, 2);
    fixture.Queue.Push(MockPipeline{}, 3);
    fixture.Queue.Push(MockShaderModule{}, 3);
    REQUIRE(fixture.Queue.PendingCount() == 5);

    fixture.Queue.Flush();
    fixture.Queue.Flush();

    REQUIRE(fixture.Context.DestroyedImages == std::vector<u32>{ 7 });
    REQUIRE(fixture.Context.OtherObjectsDestroyed == 4);
    REQUIRE(fixture.Queue.PendingCount() == 0);
}

TEST_CASE("DeletionQueue - a worker count of zero still gives the main thread a bucket", "[renderer][deletionqueue]") {
    Fixture fixture{ 0 };

    fixture.Queue.Push(MockImage{ .Id = 1 });
    fixture.Queue.Flush();

    REQUIRE(fixture.Context.DestroyedImages == std::vector<u32>{ 1 });
}
