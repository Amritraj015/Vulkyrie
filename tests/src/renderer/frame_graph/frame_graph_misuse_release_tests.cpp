// Tests for wrong use of the frame graph in Release builds. A Release build logs the first mistake, records nothing for
// that frame and then continues. A Debug build asserts at the mistake, so these tests only exist in Release.
#if !defined(VE_DEBUG)

#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import vulkyrie;
import tests.core.temporary_directory;
import tests.renderer.frame_graph.frame_graph_test_support;
import tests.support.mock_backend;
import tests.support.profiler_session;

using namespace Vulkyrie;
using namespace Vulkyrie::FrameGraphTests;
using Vulkyrie::Tests::TemporaryDirectory;

namespace {

    using Texture = MockPlacedTextureFor<RecordingBackend>;
    using Handle = FrameGraphHandle<Texture>;
    using Graph = FrameGraph<RecordingBackend>;
    using Builder = Graph::Builder;
    using PassContext = FrameGraphPassContext<RecordingBackend>;

    constexpr ResourceUsage GENERAL{ .Stages = PipelineStage::ComputeShader, .Access = AccessFlags::ShaderStorageRead, .Layout = ImageLayout::General };
    constexpr ResourceUsage SAMPLED_ON_COMPUTE_QUEUE{
        .Stages = PipelineStage::ComputeShader, .Access = AccessFlags::ShaderSampledRead, .Layout = ImageLayout::ShaderReadOnly, .Queue = QueueType::Compute
    };

    const MockTextureDescriptor SIZE{ 64, 64, "RGBA8" };

    /** @brief Writes the log to a file while it exists, and returns the lines about invalid graphs. */
    class LogCapture final {
    public:
        LogCapture() {
            // The logger writes into the current folder, and other test processes may run in the same one. This folder
            // is unique.
            std::filesystem::current_path(mFolder.Path());
            REQUIRE(StatusCode::Successful == Logger::InitializeLogger(LoggerType::File));
        }

        VE_DELETE_MOVE_AND_COPY(LogCapture);

        ~LogCapture() {
            (void)Logger::InitializeLogger(LoggerType::Console);
            std::filesystem::current_path(mOldFolder);
        }

        /** @brief Returns every line about an invalid graph since this object was created. */
        [[nodiscard]] std::vector<std::string> Lines() const {
            // Replacing the logger closes the file, which also writes the text that is still buffered.
            REQUIRE(StatusCode::Successful == Logger::InitializeLogger(LoggerType::File));

            std::ifstream file{ "vulkyrie_log.txt" };

            std::vector<std::string> lines;
            for (std::string line; std::getline(file, line);) {
                if (line.contains("Invalid frame graph")) {
                    lines.push_back(line);
                }
            }

            return lines;
        }

    private:
        std::filesystem::path mOldFolder = std::filesystem::current_path();
        TemporaryDirectory mFolder;
    };

    /** @brief The data of a pass: the handle to look up, and the function that does it. */
    struct Lookup {
        Handle Texture;
        void (*Run)(const Lookup &, PassContext &) = nullptr;
        std::atomic<u32> *Runs = nullptr;
    };

    void RunLookup(const Lookup &data, PassContext &context) {
        ++*data.Runs;
        context.Commands.Commands.push_back("Pass");

        if (nullptr != data.Run) {
            data.Run(data, context);
        }
    }

    void GetTexture(const Lookup &data, PassContext &context) {
        // An empty or an old handle must not lead to memory that isn't a texture.
        const bool acquired = context.Resources.Get(data.Texture).Acquired;
        context.Commands.Commands.push_back(acquired ? "Got a texture" : "Got nothing");
    }

    struct Fixture;

    /** @brief One way in which the graph can be used wrongly. */
    struct Mistake {
        std::string_view Name;

        /** @brief The text that the log must contain. */
        std::string_view Message;

        /** @brief Whether the mistake is only detected while the passes run. */
        bool IsInPassBody = false;

        /** @brief Declares and compiles a graph with the mistake. The graph already contains a pass that created
         * `Fixture::Color`. */
        void (*Declare)(Fixture &) = nullptr;
    };

    /** @brief A graph, a frame with four groups, and the handles that the mistakes need. */
    struct Fixture final {
        Fixture() {
            REQUIRE(StatusCode::Successful == Frame.Initialize());
        }

        VE_DELETE_MOVE_AND_COPY(Fixture);

        /** @brief Adds a pass that is never culled.
         * @param name The name of the pass.
         * @param setup Declares what the pass uses, and can choose what its body looks up. */
        template <typename TSetup> const Lookup &AddPass(StaticString name, TSetup &&setup) {
            return Graph.AddPass<Lookup>(
                name,
                [&](Builder &builder, Lookup &data) {
                    data.Runs = &Runs;
                    builder.MarkSideEffect();
                    setup(builder, data);
                },
                &RunLookup);
        }

        /** @brief Starts a frame whose first pass creates `Color`. */
        void Begin() {
            Runs = 0;
            Graph.Reset();
            Dev.Transients().ResetFrame();
            Frame.BeginFrame(Frame.GetFrameIndex() + 1);

            AddPass("Source", [&](Builder &builder, Lookup &) { Color = builder.Create<Texture>("Color", SIZE, ATTACHMENT); });
        }

        /** @brief Records the frame and ends it.
         * @returns The return value of the graph, and every command that the GPU would receive. */
        [[nodiscard]] std::pair<bool, std::vector<std::string>> Finish() {
            const bool recorded = InParallel ? Graph.RecordParallel(Frame) : Graph.Execute(Frame);
            Frame.EndFrame();

            std::vector<std::string> commands;
            for (const QueueType queue : { QueueType::Graphics, QueueType::Compute, QueueType::Transfer }) {
                for (const auto *list : Frame.Lists(queue)) {
                    commands.append_range(list->Commands);
                }
            }

            return { recorded, commands };
        }

        /** @brief Runs a frame without a mistake, and keeps its handle for the next frame. */
        void RunValidFrame() {
            Begin();
            AddPass("User", [&](Builder &builder, Lookup &data) {
                data.Texture = builder.Read(Color, SAMPLED);
                data.Run = &GetTexture;
            });
            Graph.Compile();
            OldColor = Color;

            const auto [recorded, commands] = Finish();
            REQUIRE(recorded);
            REQUIRE(2 == Runs);
            REQUIRE(std::ranges::contains(commands, std::string{ "Got a texture" }));
        }

        /** @brief Runs a frame with a mistake, and checks that the GPU receives nothing from it. */
        void RunWrongFrame(const Mistake &mistake) {
            Begin();

            // Commands that the caller recorded before the graph must not be submitted on their own either.
            Frame.AcquireCommandList(3, QueueType::Compute).Commands.push_back("Upload");

            mistake.Declare(*this);

            const auto [recorded, commands] = Finish();
            REQUIRE_FALSE(recorded);
            REQUIRE(commands.empty());
            REQUIRE(mistake.IsInPassBody == (0 != Runs));
        }

        bool InParallel = false;
        RendererTests::MockDisplay Display;
        Device<RecordingBackend> Dev{ DeviceCreationInfo{ .WindowHandle = { nullptr, &Display } } };
        FrameContext<RecordingBackend> Frame{ Dev.Context(), 0, 4, 0 };
        ::Graph Graph{ Dev };

        /** @brief The first version of the resource that the first pass of this frame creates. */
        Handle Color;

        /** @brief `Color` of the last valid frame. */
        Handle OldColor;

        std::atomic<u32> Runs = 0;
    };

    /** @brief Adds one pass and compiles the graph. */
    template <typename TSetup> void CompileWith(Fixture &fixture, TSetup &&setup) {
        fixture.AddPass("Wrong", setup);
        fixture.Graph.Compile();
    }

    constexpr std::string_view NOT_ITS_OWN = "The pass \"Wrong\" uses the resource \"Color\" through a handle that isn't its own.";
    constexpr std::string_view UNUSABLE_IN_BODY = "The pass \"Wrong\" uses a handle that is empty or from an earlier frame.";
    constexpr std::string_view UNUSABLE_IN_SETUP = "The pass \"Wrong\" reads or writes a resource through a handle that is empty or from an earlier frame.";
    constexpr std::string_view OUTDATED = "The pass \"Wrong\" reads or writes an old version of the resource \"Color\".";
    constexpr std::string_view TWO_LAYOUTS = "The pass \"Wrong\" uses the resource \"Color\" in two image layouts";
    constexpr std::string_view TWO_QUEUES = "The pass \"Wrong\" uses the resource \"Color\" on two queues";

    const std::array MISTAKES{
        Mistake{ "a pass gets a resource it didn't declare",
                 NOT_ITS_OWN,
                 true,
                 [](Fixture &fixture) { CompileWith(fixture, [&](Builder &, Lookup &data) { data = { fixture.Color, &GetTexture, data.Runs }; }); } },
        Mistake{ "a pass drops the handle that Read returned",
                 NOT_ITS_OWN,
                 true,
                 [](Fixture &fixture) {
                     CompileWith(fixture, [&](Builder &builder, Lookup &data) {
                         (void)builder.Read(fixture.Color, SAMPLED);
                         data = { fixture.Color, &GetTexture, data.Runs };
                     });
                 } },
        Mistake{ "a pass gets an import it didn't declare",
                 "The pass \"Wrong\" uses the resource \"Imported\" through a handle that isn't its own.",
                 true,
                 [](Fixture &fixture) {
                     const Handle imported = fixture.Graph.Import("Imported", Texture{}, {});
                     CompileWith(fixture, [&](Builder &, Lookup &data) { data = { imported, &GetTexture, data.Runs }; });
                 } },
        Mistake{ "a pass gets an empty handle",
                 UNUSABLE_IN_BODY,
                 true,
                 [](Fixture &fixture) { CompileWith(fixture, [&](Builder &, Lookup &data) { data = { {}, &GetTexture, data.Runs }; }); } },
        Mistake{ "a pass gets a handle from an earlier frame",
                 UNUSABLE_IN_BODY,
                 true,
                 [](Fixture &fixture) { CompileWith(fixture, [&](Builder &, Lookup &data) { data = { fixture.OldColor, &GetTexture, data.Runs }; }); } },
        Mistake{ "a pass gets the descriptor of an empty handle",
                 UNUSABLE_IN_BODY,
                 true,
                 [](Fixture &fixture) {
                     CompileWith(fixture, [&](Builder &, Lookup &data) {
                         data.Run = [](const Lookup &, PassContext &context) {
                             context.Commands.Commands.push_back(std::to_string(context.Resources.GetDescriptor(Handle{}).Width));
                         };
                     });
                 } },
        Mistake{ "a pass gets the name of a handle from an earlier frame",
                 UNUSABLE_IN_BODY,
                 true,
                 [](Fixture &fixture) {
                     CompileWith(fixture, [&](Builder &, Lookup &data) {
                         data = { fixture.OldColor,
                                  [](const Lookup &lookup, PassContext &context) {
                                      context.Commands.Commands.emplace_back(context.Resources.GetName(lookup.Texture).View());
                                  },
                                  data.Runs };
                     });
                 } },
        Mistake{ "a pass reads an empty handle",
                 UNUSABLE_IN_SETUP,
                 false,
                 [](Fixture &fixture) { CompileWith(fixture, [](Builder &builder, Lookup &) { REQUIRE_FALSE(builder.Read(Handle{}, SAMPLED).IsValid()); }); } },
        Mistake{ "a pass reads a handle from an earlier frame",
                 UNUSABLE_IN_SETUP,
                 false,
                 [](Fixture &fixture) {
                     CompileWith(fixture, [&](Builder &builder, Lookup &) { REQUIRE_FALSE(builder.Read(fixture.OldColor, SAMPLED).IsValid()); });
                 } },
        Mistake{
            "a pass writes an empty handle",
            UNUSABLE_IN_SETUP,
            false,
            [](Fixture &fixture) { CompileWith(fixture, [](Builder &builder, Lookup &) { REQUIRE_FALSE(builder.Write(Handle{}, ATTACHMENT).IsValid()); }); } },
        Mistake{ "a pass writes a handle from an earlier frame",
                 UNUSABLE_IN_SETUP,
                 false,
                 [](Fixture &fixture) {
                     CompileWith(fixture, [&](Builder &builder, Lookup &) { REQUIRE_FALSE(builder.Write(fixture.OldColor, ATTACHMENT).IsValid()); });
                 } },
        Mistake{ "a pass reads an outdated version",
                 OUTDATED,
                 false,
                 [](Fixture &fixture) {
                     fixture.AddPass("Writer", [&](Builder &builder, Lookup &) { REQUIRE(builder.Write(fixture.Color, ATTACHMENT).IsValid()); });
                     CompileWith(fixture, [&](Builder &builder, Lookup &) { REQUIRE_FALSE(builder.Read(fixture.Color, SAMPLED).IsValid()); });
                 } },
        Mistake{ "a pass writes an outdated version",
                 OUTDATED,
                 false,
                 [](Fixture &fixture) {
                     fixture.AddPass("Writer", [&](Builder &builder, Lookup &) { REQUIRE(builder.Write(fixture.Color, ATTACHMENT).IsValid()); });
                     CompileWith(fixture, [&](Builder &builder, Lookup &) { REQUIRE_FALSE(builder.Write(fixture.Color, ATTACHMENT).IsValid()); });
                 } },
        Mistake{ "a pass reads what it creates",
                 "The pass \"Wrong\" reads the resource \"Own\", which it creates itself",
                 false,
                 [](Fixture &fixture) {
                     CompileWith(fixture, [](Builder &builder, Lookup &) {
                         const Handle own = builder.Create<Texture>("Own", SIZE, ATTACHMENT);
                         REQUIRE_FALSE(builder.Read(own, SAMPLED).IsValid());
                     });
                 } },
        Mistake{ "a pass reads a resource in two layouts",
                 TWO_LAYOUTS,
                 false,
                 [](Fixture &fixture) {
                     CompileWith(fixture, [&](Builder &builder, Lookup &) {
                         (void)builder.Read(fixture.Color, SAMPLED);
                         (void)builder.Read(fixture.Color, GENERAL);
                     });
                 } },
        Mistake{ "a pass reads and writes a resource in two layouts",
                 TWO_LAYOUTS,
                 false,
                 [](Fixture &fixture) {
                     CompileWith(fixture, [&](Builder &builder, Lookup &) { (void)builder.Write(builder.Read(fixture.Color, SAMPLED), ATTACHMENT); });
                 } },
        Mistake{ "a pass reads a resource on two queues",
                 TWO_QUEUES,
                 false,
                 [](Fixture &fixture) {
                     CompileWith(fixture, [&](Builder &builder, Lookup &) {
                         (void)builder.Read(fixture.Color, SAMPLED);
                         (void)builder.Read(fixture.Color, SAMPLED_ON_COMPUTE_QUEUE);
                     });
                 } },
        Mistake{ "a pass is added in another pass's setup",
                 "The pass \"Nested\" was added in the setup function of another pass.",
                 false,
                 [](Fixture &fixture) {
                     CompileWith(fixture, [&](Builder &builder, Lookup &) {
                         const Lookup &nested = fixture.AddPass("Nested", [](Builder &, Lookup &) { FAIL("The nested pass must not be set up."); });
                         REQUIRE(nullptr == nested.Runs);

                         // The builder of the outer pass must still work.
                         REQUIRE(builder.Read(fixture.Color, SAMPLED).IsValid());
                     });
                     REQUIRE(2 == fixture.Graph.GetPassCount());
                 } },
        Mistake{ "a pass is added after Compile",
                 "The pass \"Late\" was added after `Compile`.",
                 false,
                 [](Fixture &fixture) {
                     fixture.Graph.Compile();
                     const Lookup &late = fixture.AddPass("Late", [](Builder &, Lookup &) { FAIL("The late pass must not be set up."); });
                     REQUIRE(nullptr == late.Runs);
                     REQUIRE(1 == fixture.Graph.GetPassCount());
                 } },
        Mistake{ "a resource is imported after Compile",
                 "The resource \"Late\" was imported after `Compile`.",
                 false,
                 [](Fixture &fixture) {
                     fixture.Graph.Compile();
                     const Handle late = fixture.Graph.Import("Late", Texture{}, {});
                     REQUIRE_FALSE(late.IsValid());

                     // This is how a caller would use the empty handle.
                     REQUIRE_FALSE(fixture.Graph.GetResource(late).Acquired);
                     REQUIRE(0 == fixture.Graph.GetDescriptor(late).Width);
                 } },
        Mistake{ "the graph's GetResource gets a handle from an earlier frame",
                 "`GetResource` got a handle that is empty or from an earlier frame.",
                 false,
                 [](Fixture &fixture) {
                     fixture.Graph.Compile();
                     REQUIRE_FALSE(fixture.Graph.GetResource(fixture.OldColor).Acquired);
                 } },
        Mistake{ "the graph's GetDescriptor gets an empty handle",
                 "`GetDescriptor` got a handle that is empty or from an earlier frame.",
                 false,
                 [](Fixture &fixture) {
                     fixture.Graph.Compile();
                     REQUIRE(0 == fixture.Graph.GetDescriptor(Handle{}).Width);
                 } },
        Mistake{ "the graph is recorded before Compile", "It was recorded before compiling.", false, [](Fixture &) {} },
    };

} // namespace

TEST_CASE("Release: a frame graph with a mistake records nothing, and says why once", "[framegraph][invalid]") {
    for (const Mistake &mistake : MISTAKES) {
        DYNAMIC_SECTION(mistake.Name) {
            Fixture fixture;
            fixture.InParallel = GENERATE(false, true);
            CAPTURE(fixture.InParallel);

            const LogCapture log;

            fixture.RunValidFrame();
            REQUIRE(log.Lines().empty());

            // If the same mistake happens in every frame, it must only be logged once.
            for (u32 frame = 0; frame < 3; ++frame) {
                fixture.RunWrongFrame(mistake);
            }

            std::vector<std::string> lines = log.Lines();
            CAPTURE(lines);
            REQUIRE(1 == lines.size());
            REQUIRE(lines.front().contains(mistake.Message));

            // The wrong frames must not affect a correct one after them.
            fixture.RunValidFrame();
            REQUIRE(1 == log.Lines().size());

            // After a correct frame, the same mistake must be logged again.
            fixture.RunWrongFrame(mistake);
            lines = log.Lines();
            REQUIRE(2 == lines.size());
            REQUIRE(lines.back().contains(mistake.Message));
        }
    }
}

#if VE_PROFILING

using Vulkyrie::Tests::GetRow;
using Vulkyrie::Tests::ProfilerSession;

TEST_CASE("Release: a frame with a mistake reports no times", "[framegraph][invalid][profiler]") {
    // One mistake is found before anything is recorded. The other one is only found while the passes run. They have
    // then already written timestamps into lists that are discarded.
    const bool isInPassBody = GENERATE(false, true);
    const Mistake &mistake = *std::ranges::find(MISTAKES, isInPassBody, &Mistake::IsInPassBody);
    CAPTURE(mistake.Name);

    Fixture fixture;
    fixture.InParallel = GENERATE(false, true);
    // The timestamps of two passes in up to two lists.
    fixture.Display.TimestampMs = { 0.0F, 1.0F, 3.0F, 3.0F };
    const LogCapture log;

    PassTimer<RecordingBackend> &timer = fixture.Dev.GetPassTimer();
    const ProfilerSession session;
    Profiler::EndFrame();

    fixture.RunValidFrame();
    timer.BeginSlot(0);
    Profiler::EndFrame();
    REQUIRE(Profiler::Frame().Gpu.Count() == 1);
    REQUIRE(Profiler::Frame().Gpu.Latest() == 3.0F);

    // This is what `Engine` does for a frame that wasn't drawn.
    fixture.RunWrongFrame(mistake);
    timer.BeginSlot(0);
    Profiler::SkipFrame();
    REQUIRE(Profiler::Frame().Gpu.Count() == 1);
    REQUIRE(fixture.Display.TimestampReads == 1);
    REQUIRE(GetRow("Source").Cpu.Count() == 1);

    fixture.RunValidFrame();
    timer.BeginSlot(0);
    Profiler::EndFrame();
    REQUIRE(Profiler::Frame().Gpu.Count() == 2);
    REQUIRE(Profiler::Frame().Gpu.Latest() == 3.0F);
    REQUIRE(GetRow("Source").Cpu.Count() == 2);
}

#endif

TEST_CASE("Release: many passes can make a mistake at the same time", "[framegraph][invalid]") {
    Fixture fixture;
    fixture.InParallel = true;
    const LogCapture log;

    for (u32 repeat = 0; repeat < 50; ++repeat) {
        fixture.RunValidFrame();
        fixture.Begin();

        for (u32 pass = 0; pass < 40; ++pass) {
            fixture.AddPass("Wrong", [&](Builder &, Lookup &data) { data = { fixture.Color, &GetTexture, data.Runs }; });
        }

        fixture.Graph.Compile();

        const auto [recorded, commands] = fixture.Finish();
        REQUIRE_FALSE(recorded);
        REQUIRE(commands.empty());
        REQUIRE(41 == fixture.Runs);
        REQUIRE(repeat + 1 == log.Lines().size());
    }
}

TEST_CASE("Release: a barrier that a resource type can't emit makes the graph invalid", "[framegraph][invalid]") {
    AliasingGraphFixture fixture;
    const LogCapture log;

    struct PassData {
        FrameGraphHandle<MockAliasedBuffer> Buffer;
    };

    const auto addPass = [&](const ResourceUsage &usage) {
        fixture.Graph.AddPass<PassData>(
            "Wrong",
            [&](FrameGraph<AliasingBackend>::Builder &builder, PassData &data) {
                data.Buffer = builder.Create<MockAliasedBuffer>("Buffer", 256, usage);
                builder.MarkSideEffect();
            },
            [](const PassData &, FrameGraphPassContext<AliasingBackend> &) {});
    };

    addPass(GENERAL);
    fixture.Graph.Compile();
    REQUIRE_FALSE(fixture.Graph.Execute(fixture.Frame));

    const std::vector<std::string> lines = log.Lines();
    REQUIRE(1 == lines.size());
    REQUIRE(lines.front().contains("The resource \"Buffer\" needs a barrier, but its type has no `AppendBarrier`."));

    fixture.Frame.EndFrame();
    REQUIRE(fixture.Frame.Lists(QueueType::Graphics).empty());

    // Without a usage, there is no barrier that could be missing.
    fixture.Graph.Reset();
    fixture.Dev.Transients().ResetFrame();
    fixture.Frame.BeginFrame(1);
    addPass({});
    fixture.Graph.Compile();
    REQUIRE(fixture.Graph.Execute(fixture.Frame));
}

TEST_CASE("Release: an invalid frame still leaves the window's image ready to present", "[framegraph][invalid]") {
    using Target = FrameGraphTexture<Backend>;

    struct PassData {
        FrameGraphHandle<FrameGraphTexture<Backend>> Target;
    };

    enum class Kind : u8 { None, InSetup, InBody, BeforeCompile };

    GraphFixture fixture;
    const TransientTextureID descriptor = fixture.Dev.GetTransientRegistry().Register({ .Extents = Extent3D{ 64, 64, 1 }, .Format = Format::RGBA8Unorm });
    const LogCapture log;
    u64 frame = 0;

    // Returns the commands that were submitted.
    const auto runFrame = [&](Kind mistake) {
        fixture.Graph.Reset();
        fixture.Dev.Transients().ResetFrame();
        fixture.Frame.BeginFrame(++frame);

        const auto window =
            fixture.Graph.Import("Window",
                                 Target::Wrap({ .Id = 77 }),
                                 { .Initial = { .Stages = PipelineStage::ColorAttachmentOutput }, .Final = { .Layout = ImageLayout::Present } });

        fixture.Graph.AddPass<PassData>(
            "Draw",
            [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Target = builder.Write(window, ATTACHMENT);
                (void)builder.Create<Target>("Depth", descriptor, SAMPLED);

                if (Kind::InSetup == mistake) {
                    REQUIRE_FALSE(builder.Read(FrameGraphHandle<Target>{}).IsValid());
                } else if (Kind::InBody == mistake) {
                    data.Target = window;
                }
            },
            [](const PassData &data, FrameGraphPassContext<Backend> &context) { (void)context.Resources.Get(data.Target); });

        if (Kind::BeforeCompile != mistake) {
            fixture.Graph.Compile();
        }

        REQUIRE((Kind::None == mistake) == fixture.Graph.Execute(fixture.Frame));
        fixture.Frame.EndFrame();

        std::vector<std::string> commands;
        for (const auto *list : fixture.Frame.Lists(QueueType::Graphics)) {
            commands.append_range(list->Commands);
        }

        return commands;
    };

    // Returns the commands of a valid frame. Its depth texture gets the image that the previous frame used.
    const auto validFrame = [](PipelineStage depthWaitsFor) {
        return std::vector<std::string>{ "Begin",
                                         "BeginLabel(Draw)",
                                         "Batch(2):" + Transition(77, ImageLayout::Undefined, ImageLayout::ColorAttachment) +
                                             Discard(PipelineStage::ColorAttachmentOutput) +
                                             Transition(1, ImageLayout::Undefined, ImageLayout::ShaderReadOnly) + Discard(depthWaitsFor),
                                         "EndLabel",
                                         "Batch(1):" + Transition(77, ImageLayout::ColorAttachment, ImageLayout::Present),
                                         "End" };
    };

    (void)runFrame(Kind::None);
    REQUIRE(runFrame(Kind::None) == validFrame(PipelineStage::FragmentShader));

    for (const Kind mistake : { Kind::InSetup, Kind::InBody, Kind::BeforeCompile }) {
        CAPTURE(std::to_underlying(mistake));
        REQUIRE(runFrame(mistake) == std::vector<std::string>{ "Begin",
                                                               "Batch(1):" + Transition(77, ImageLayout::Undefined, ImageLayout::Present) +
                                                                   Discard(PipelineStage::ColorAttachmentOutput),
                                                               "End" });
        REQUIRE(fixture.Dev.Transients().Failed() == (Kind::InBody == mistake));

        // If a frame is discarded after its passes have run, its images were already acquired. Nobody then knows their
        // real last usage, so the next frame must wait for everything.
        REQUIRE(runFrame(Kind::None) == validFrame(Kind::InBody == mistake ? PipelineStage::AllCommands : PipelineStage::FragmentShader));
        REQUIRE(runFrame(Kind::None) == validFrame(PipelineStage::FragmentShader));
    }
}

TEST_CASE("Release: a mistake with an attachment makes the graph invalid", "[framegraph][attachments][invalid]") {
    using Target = FrameGraphTexture<Backend>;
    using TargetHandle = FrameGraphHandle<Target>;
    using TargetBuilder = FrameGraph<Backend>::Builder;

    struct PassData {};

    /** @brief The textures that a pass can draw into. */
    struct Images {
        TransientTextureID Large;
        TransientTextureID Small;

        /** @brief An import whose initial contents are undefined. */
        TargetHandle Window;
    };

    struct Case {
        std::string_view Name;
        std::string_view Message;
        void (*Declare)(TargetBuilder &, const Images &);
    };

    static constexpr auto CREATE = [](TargetBuilder &builder, TransientTextureID id) { return builder.Create<Target>("Target", id); };

    const std::array cases{
        Case{ "too many color attachments",
              "The pass \"Wrong\" has too many color attachments.",
              [](TargetBuilder &builder, const Images &images) {
                  for (u32 i = 0; i < kMaxColorAttachments; ++i) {
                      REQUIRE(builder.AddColorAttachment(CREATE(builder, images.Large)).IsValid());
                  }

                  REQUIRE_FALSE(builder.AddColorAttachment(CREATE(builder, images.Large)).IsValid());
              } },
        Case{ "a color attachment that the pass created is added twice",
              "The pass \"Wrong\" adds the same color attachment twice.",
              [](TargetBuilder &builder, const Images &images) {
                  const TargetHandle target = builder.AddColorAttachment(CREATE(builder, images.Large));
                  REQUIRE(builder.AddColorAttachment(CREATE(builder, images.Large)).IsValid());
                  REQUIRE_FALSE(builder.AddColorAttachment(target).IsValid());
              } },
        Case{ "an imported color attachment is added twice",
              "The pass \"Wrong\" adds the same color attachment twice.",
              [](TargetBuilder &builder, const Images &images) {
                  const TargetHandle window = builder.AddColorAttachment(images.Window);
                  REQUIRE(window.IsValid());
                  REQUIRE_FALSE(builder.AddColorAttachment(window).IsValid());
              } },
        Case{
            "one image for color and depth",
            "The pass \"Wrong\" uses the resource \"Target\" in two image layouts, but an image is in one layout per pass.",
            [](TargetBuilder &builder, const Images &images) { (void)builder.SetDepthAttachment(builder.AddColorAttachment(CREATE(builder, images.Large))); } },
        Case{ "one imported image for color and depth",
              "The pass \"Wrong\" uses the resource \"Window\" in two image layouts, but an image is in one layout per pass.",
              [](TargetBuilder &builder, const Images &images) { (void)builder.SetDepthAttachment(builder.AddColorAttachment(images.Window)); } },
        Case{ "depth that is set twice",
              "The pass \"Wrong\" sets its depth attachment twice.",
              [](TargetBuilder &builder, const Images &images) {
                  REQUIRE(builder.SetDepthAttachment(CREATE(builder, images.Large)).IsValid());
                  REQUIRE_FALSE(builder.SetDepthAttachment(CREATE(builder, images.Large)).IsValid());
              } },
        Case{ "loading what the pass creates",
              "The pass \"Wrong\" loads an attachment that nothing has drawn into.",
              [](TargetBuilder &builder, const Images &images) { (void)builder.AddColorAttachment(CREATE(builder, images.Large), { .Load = LoadOp::Load }); } },
        Case{ "loading depth that the pass creates",
              "The pass \"Wrong\" loads an attachment that nothing has drawn into.",
              [](TargetBuilder &builder, const Images &images) { (void)builder.SetDepthAttachment(CREATE(builder, images.Large), { .Load = LoadOp::Load }); } },
        Case{ "loading an import that arrives without contents",
              "The pass \"Wrong\" loads an attachment that nothing has drawn into.",
              [](TargetBuilder &builder, const Images &images) { (void)builder.AddColorAttachment(images.Window, { .Load = LoadOp::Load }); } },
        Case{ "an empty handle",
              "The pass \"Wrong\" reads or writes a resource through a handle that is empty or from an earlier frame.",
              [](TargetBuilder &builder, const Images &) { REQUIRE_FALSE(builder.AddColorAttachment(TargetHandle{}).IsValid()); } },
        Case{ "loading an empty handle",
              "The pass \"Wrong\" reads or writes a resource through a handle that is empty or from an earlier frame.",
              [](TargetBuilder &builder, const Images &) { REQUIRE_FALSE(builder.SetDepthAttachment(TargetHandle{}, { .Load = LoadOp::Load }).IsValid()); } },
        Case{ "color attachments of different sizes",
              "The pass \"Wrong\" draws into attachments of different sizes.",
              [](TargetBuilder &builder, const Images &images) {
                  (void)builder.AddColorAttachment(CREATE(builder, images.Large));
                  (void)builder.AddColorAttachment(CREATE(builder, images.Small));
              } },
        Case{ "color and depth of different sizes",
              "The pass \"Wrong\" draws into attachments of different sizes.",
              [](TargetBuilder &builder, const Images &images) {
                  (void)builder.AddColorAttachment(CREATE(builder, images.Large));
                  (void)builder.SetDepthAttachment(CREATE(builder, images.Small));
              } },
    };

    for (const Case &wrong : cases) {
        DYNAMIC_SECTION(wrong.Name) {
            GraphFixture fixture;
            const LogCapture log;

            const Images images{
                .Large = fixture.Dev.GetTransientRegistry().Register({ .Extents = Extent3D{ 64, 64, 1 }, .Format = Format::RGBA8Unorm }),
                .Small = fixture.Dev.GetTransientRegistry().Register({ .Extents = Extent3D{ 64, 32, 1 }, .Format = Format::RGBA8Unorm }),
                .Window = fixture.Graph.Import("Window", Target::Wrap({ .Id = 77, .Extents = Extent3D{ 64, 64, 1 } }), {}),
            };

            fixture.Graph.AddPass<PassData>(
                "Wrong",
                [&](TargetBuilder &builder, PassData &) {
                    wrong.Declare(builder, images);
                    builder.MarkSideEffect();
                },
                [](const PassData &, FrameGraphPassContext<Backend> &) {});
            fixture.Graph.Compile();

            REQUIRE_FALSE(fixture.Graph.Execute(fixture.Frame));
            fixture.Frame.EndFrame();
            REQUIRE(fixture.Frame.Lists(QueueType::Graphics).empty());

            const std::vector<std::string> lines = log.Lines();
            CAPTURE(lines);
            REQUIRE(1 == lines.size());
            REQUIRE(lines.front().contains(wrong.Message));
        }
    }
}

#endif // !defined(VE_DEBUG)
