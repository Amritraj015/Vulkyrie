#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import vulkyrie;
import tests.renderer.frame_graph.frame_graph_test_support;
import tests.support.mock_backend;

using namespace Vulkyrie;
using namespace Vulkyrie::FrameGraphTests;

namespace {

    using Commands = std::vector<std::string>;
    using Texture = MockPlacedTextureFor<RecordingBackend>;
    using Handle = FrameGraphHandle<Texture>;

    struct ChainData {
        u32 Pass = 0;
        std::vector<std::atomic<u32>> *Runs = nullptr;
    };

    /** @brief A graph, and a frame that can record any number of groups. */
    struct Fixture final {
        explicit Fixture(u32 groupCount)
            : Frame(Dev.Context(), 0, groupCount, 0) {
            REQUIRE(Frame.Initialize() == StatusCode::Successful);
            Frame.BeginFrame(0);
        }

        /** @brief Adds passes that each draw a texture and sample the one before, so every pass has a barrier.
         * @param count How many passes. */
        void AddChain(u32 count) {
            Handle previous;
            Runs = std::vector<std::atomic<u32>>(count);

            for (u32 pass = 0; pass < count; ++pass) {
                Graph.AddPass<ChainData>(
                    "Pass",
                    [&](FrameGraph<RecordingBackend>::Builder &builder, ChainData &data) {
                        if (previous.IsValid()) {
                            (void)builder.Read(previous, SAMPLED);
                        }

                        previous = builder.Create<Texture>("Texture", MockTextureDescriptor{ 64, 64, "RGBA8" }, ATTACHMENT);
                        builder.MarkSideEffect();
                        data = { .Pass = pass, .Runs = &Runs };
                    },
                    [](const ChainData &data, FrameGraphPassContext<RecordingBackend> &context) {
                        context.Commands.Commands.push_back("Pass " + std::to_string(data.Pass));
                        ++(*data.Runs)[data.Pass];
                    });
            }

            Graph.Compile();
        }

        /** @brief Ends the frame.
         * @returns The commands of each list, in the order they would be submitted. */
        [[nodiscard]] std::vector<Commands> EndFrame() {
            Frame.EndFrame();

            std::vector<Commands> lists;

            for (const auto *list : Frame.Lists(QueueType::Graphics)) {
                REQUIRE(list->Commands.front() == "Begin");
                REQUIRE(list->Commands.back() == "End");
                lists.emplace_back(list->Commands.begin() + 1, list->Commands.end() - 1);
            }

            return lists;
        }

        Device<RecordingBackend> Dev{ DeviceCreationInfo{} };
        FrameContext<RecordingBackend> Frame;
        FrameGraph<RecordingBackend> Graph{ Dev };
        std::vector<std::atomic<u32>> Runs;
    };

    /** @brief Returns what `Execute` records for a chain of passes: one list. */
    [[nodiscard]] Commands ExecuteChain(u32 passCount) {
        Fixture fixture{ 1 };
        fixture.AddChain(passCount);
        REQUIRE(fixture.Graph.Execute(fixture.Frame));

        const std::vector<Commands> lists = fixture.EndFrame();
        REQUIRE(lists.size() == 1);

        return lists.front();
    }

} // namespace

TEST_CASE("FrameGraph - Execute records each pass right after its barriers", "[framegraph][record]") {
    const Commands commands = ExecuteChain(3);

    REQUIRE(commands == Commands{
                            "Batch(1):" + Transition(0, ImageLayout::Undefined, ImageLayout::ColorAttachment),
                            "Pass 0",
                            "Batch(2):" + Transition(0, ImageLayout::ColorAttachment, ImageLayout::ShaderReadOnly) +
                                Transition(1, ImageLayout::Undefined, ImageLayout::ColorAttachment),
                            "Pass 1",
                            "Batch(2):" + Transition(1, ImageLayout::ColorAttachment, ImageLayout::ShaderReadOnly) +
                                Transition(2, ImageLayout::Undefined, ImageLayout::ColorAttachment),
                            "Pass 2",
                        });
}

TEST_CASE("FrameGraph - RecordParallel records what Execute records, split into lists", "[framegraph][record]") {
    const u32 groupCount = GENERATE(1U, 2U, 7U, 16U);
    const u32 passCount = GENERATE(1U, 5U, 16U, 40U);
    CAPTURE(groupCount, passCount);

    const Commands expected = ExecuteChain(passCount);

    // Groups finish in another order each time.
    for (u32 repeat = 0; repeat < 20; ++repeat) {
        Fixture fixture{ groupCount };
        fixture.AddChain(passCount);
        REQUIRE(fixture.Graph.RecordParallel(fixture.Frame));

        const std::vector<Commands> lists = fixture.EndFrame();
        REQUIRE(lists.size() == std::min(groupCount, passCount));
        REQUIRE((lists | std::views::join | std::ranges::to<Commands>()) == expected);

        for (const Commands &list : lists) {
            const auto passes = static_cast<u32>(std::ranges::count_if(list, [](const std::string &command) { return command.starts_with("Pass"); }));
            const u32 least = passCount / static_cast<u32>(lists.size());
            REQUIRE(passes >= least);
            REQUIRE(passes <= least + 1);
        }

        REQUIRE(std::ranges::all_of(fixture.Runs, [](const std::atomic<u32> &runs) { return 1 == runs; }));
    }
}

TEST_CASE("FrameGraph - A compiled graph can be recorded more than once", "[framegraph][record]") {
    Fixture fixture{ 4 };
    fixture.AddChain(12);

    REQUIRE(fixture.Graph.RecordParallel(fixture.Frame));
    const std::vector<Commands> first = fixture.EndFrame();

    fixture.Frame.BeginFrame(1);
    REQUIRE(fixture.Graph.RecordParallel(fixture.Frame));
    REQUIRE(fixture.EndFrame() == first);

    fixture.Frame.BeginFrame(2);
    REQUIRE(fixture.Graph.Execute(fixture.Frame));
    REQUIRE(fixture.EndFrame() == std::vector<Commands>{ first | std::views::join | std::ranges::to<Commands>() });

    REQUIRE(std::ranges::all_of(fixture.Runs, [](const std::atomic<u32> &runs) { return 3 == runs; }));
}

TEST_CASE("FrameGraph - A graph without passes records nothing", "[framegraph][record]") {
    Fixture fixture{ 4 };
    fixture.Graph.Compile();

    REQUIRE(fixture.Graph.Execute(fixture.Frame));
    REQUIRE(fixture.Graph.RecordParallel(fixture.Frame));

    REQUIRE(fixture.EndFrame().empty());
}

TEST_CASE("FrameGraph - The final barriers come after every pass, in the last list", "[framegraph][record][import]") {
    const u32 groupCount = GENERATE(1U, 2U, 7U, 16U);
    const u32 passCount = GENERATE(0U, 1U, 5U, 16U);
    CAPTURE(groupCount, passCount);

    Fixture fixture{ groupCount };
    (void)fixture.Graph.Import("Window", Texture{}, { .Final = { .Layout = ImageLayout::Present } });
    fixture.AddChain(passCount);
    REQUIRE(fixture.Graph.RecordParallel(fixture.Frame));

    // Without passes, there's still one list for the barriers.
    const std::vector<Commands> lists = fixture.EndFrame();
    REQUIRE(lists.size() == std::clamp(passCount, 1U, groupCount));

    const std::string finalBarriers = "Batch(1):" + Transition(0, ImageLayout::Undefined, ImageLayout::Present);
    REQUIRE(lists.back().back() == finalBarriers);
    REQUIRE(1 == std::ranges::count(lists | std::views::join | std::ranges::to<Commands>(), finalBarriers));
}

TEST_CASE("FrameGraph - A single group is recorded on the calling thread", "[framegraph][record]") {
    struct ThreadData {
        std::thread::id *Recorder = nullptr;
    };

    // One group because the frame allows only one, and because the graph has only one pass.
    const u32 maxGroups = GENERATE(1U, 16U);
    CAPTURE(maxGroups);

    std::thread::id recorder;
    Fixture fixture{ maxGroups };

    fixture.Graph.AddPass<ThreadData>(
        "Pass",
        [&](FrameGraph<RecordingBackend>::Builder &builder, ThreadData &data) {
            builder.MarkSideEffect();
            data.Recorder = &recorder;
        },
        [](const ThreadData &data, FrameGraphPassContext<RecordingBackend> &) { *data.Recorder = std::this_thread::get_id(); });

    fixture.Graph.Compile();
    REQUIRE(fixture.Graph.RecordParallel(fixture.Frame));

    REQUIRE(std::this_thread::get_id() == recorder);
}

TEST_CASE("FrameGraph - Recording in parallel allocates nothing once warmed up", "[framegraph][record][alloc]") {
    // Its command list does nothing. The one of `RecordingBackend` allocates text for every command.
    using SilentBackend = RendererTests::MockParallelBackend;
    using SilentTexture = MockPodTextureFor<SilentBackend>;

    struct PassData {
        FrameGraphHandle<SilentTexture> Output;
    };

    Device<SilentBackend> device{ DeviceCreationInfo{} };
    FrameContext<SilentBackend> frame{ device.Context(), 0, 8, 0 };
    REQUIRE(StatusCode::Successful == frame.Initialize());

    FrameGraph<SilentBackend> graph{ device };

    const auto runFrame = [&](u64 frameIndex) {
        (void)graph.Import("Window", SilentTexture{}, { .Final = { .Layout = ImageLayout::Present } });

        FrameGraphHandle<SilentTexture> previous;

        for (u32 pass = 0; pass < 32; ++pass) {
            graph.AddPass<PassData>(
                "Pass",
                [&](FrameGraph<SilentBackend>::Builder &builder, PassData &data) {
                    if (previous.IsValid()) {
                        (void)builder.Read(previous, SAMPLED);
                    }

                    data.Output = previous = builder.Create<SilentTexture>("Texture", { 64, 64 }, ATTACHMENT);
                    builder.MarkSideEffect();
                },
                [](const PassData &, FrameGraphPassContext<SilentBackend> &) {});
        }

        frame.BeginFrame(frameIndex);
        graph.Compile();
        REQUIRE(graph.RecordParallel(frame));
        frame.EndFrame();
        graph.Reset();
    };

    runFrame(0);
    runFrame(1);

    const i64 allocated = MemoryTracker::TotalAllocated(MemoryTag::Rendering);

    runFrame(2);
    runFrame(3);

    REQUIRE(allocated == MemoryTracker::TotalAllocated(MemoryTag::Rendering));
}

TEST_CASE("FrameGraph - A pass gets every resource that it declared", "[framegraph][record]") {
    struct SourceData {
        FrameGraphHandle<Texture> Color;
        FrameGraphHandle<Texture> Depth;
        const Texture **Created = nullptr;
    };

    struct UserData {
        FrameGraphHandle<Texture> Color;
        FrameGraphHandle<Texture> Depth;
        const Texture **Read = nullptr;
        const Texture **Written = nullptr;
        u32 *DepthWidth = nullptr;
        StaticString *DepthName = nullptr;
    };

    const Texture *created = nullptr;
    const Texture *read = nullptr;
    const Texture *written = nullptr;
    u32 depthWidth = 0;
    StaticString depthName;

    Fixture fixture{ 4 };

    const SourceData source = fixture.Graph.AddPass<SourceData>(
        "Source",
        [&](FrameGraph<RecordingBackend>::Builder &builder, SourceData &data) {
            data = { .Color = builder.Create<Texture>("Color", MockTextureDescriptor{ 64, 64, "RGBA8" }, ATTACHMENT),
                     .Depth = builder.Create<Texture>("Depth", MockTextureDescriptor{ 32, 32, "D32" }, ATTACHMENT),
                     .Created = &created };
        },
        [](const SourceData &data, FrameGraphPassContext<RecordingBackend> &context) { *data.Created = &context.Resources.Get(data.Color); });

    const UserData reader = fixture.Graph.AddPass<UserData>(
        "Reader",
        [&](FrameGraph<RecordingBackend>::Builder &builder, UserData &data) {
            // Only looks up what `Depth` is, so it doesn't have to declare that.
            data = { .Color = builder.Read(source.Color, SAMPLED), .Depth = source.Depth, .Read = &read, .DepthWidth = &depthWidth, .DepthName = &depthName };
            builder.MarkSideEffect();
        },
        [](const UserData &data, FrameGraphPassContext<RecordingBackend> &context) {
            *data.Read = &context.Resources.Get(data.Color);
            *data.DepthWidth = context.Resources.GetDescriptor(data.Depth).Width;
            *data.DepthName = context.Resources.GetName(data.Depth);
        });

    const UserData writer = fixture.Graph.AddPass<UserData>(
        "Writer",
        [&](FrameGraph<RecordingBackend>::Builder &builder, UserData &data) {
            data = { .Color = builder.Write(source.Color, ATTACHMENT), .Written = &written };
            builder.MarkSideEffect();
        },
        [](const UserData &data, FrameGraphPassContext<RecordingBackend> &context) { *data.Written = &context.Resources.Get(data.Color); });

    // The reader's handle is its own, but it names the same version. The writer's names a new one.
    REQUIRE(reader.Color == source.Color);
    REQUIRE(reader.Color.DeclaredBy != source.Color.DeclaredBy);
    REQUIRE(writer.Color != source.Color);

    fixture.Graph.Compile();
    const bool recorded = GENERATE(true, false) ? fixture.Graph.RecordParallel(fixture.Frame) : fixture.Graph.Execute(fixture.Frame);

    REQUIRE(recorded);
    REQUIRE(nullptr != created);
    REQUIRE(created->Acquired);
    REQUIRE(created == read);
    REQUIRE(created == written);
    REQUIRE(32 == depthWidth);
    REQUIRE("Depth" == depthName.View());
}
