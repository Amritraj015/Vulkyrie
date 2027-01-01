#include <catch2/catch_test_macros.hpp>

#include <cstddef>

import std;
import vulkyrie;
import tests.renderer.frame_graph.frame_graph_test_support;
import tests.support.mock_backend;

using namespace Vulkyrie;
using namespace Vulkyrie::FrameGraphTests;

namespace {

    using MockTextureHandle = FrameGraphHandle<MockTexture>;
    using MockBufferHandle = FrameGraphHandle<MockBuffer>;
    using MockPodHandle = FrameGraphHandle<MockPodTexture>;
    using MockPlacedTextureHandle = FrameGraphHandle<MockPlacedTexture>;
    using MockAliasedTextureHandle = FrameGraphHandle<MockAliasedTexture>;
    using MockAliasedBufferHandle = FrameGraphHandle<MockAliasedBuffer>;

    /** @brief Returns whether the pass `first` runs before the pass `second`. */
    [[nodiscard]] bool RunsBefore(const std::vector<std::string> &order, const std::string &first, const std::string &second) {
        return std::ranges::find(order, first) < std::ranges::find(order, second);
    }

    /** @brief Returns whether the execution order contains a pass with this name. */
    [[nodiscard]] bool Ran(const std::vector<std::string> &order, const std::string &name) {
        return std::ranges::find(order, name) != order.end();
    }

    /** @brief A resource that records every barrier that the graph plans for it. The mock command list isn't enough for
     * this, because it only writes down the layouts or the stages. */
    struct LoggedResource {
    public:
        struct Descriptor {
        public:
            std::vector<ResourceBarrier> *Log = nullptr;
        };

        LoggedResource() = default;

        /** @brief Creates a resource for `Import`, which never acquires it.
         * @param log Receives the barriers. */
        explicit LoggedResource(std::vector<ResourceBarrier> *log)
            : mLog(log) {
        }

        void Acquire(const Descriptor &descriptor, const TransientRequest &, const FrameGraphContext<Backend> &) {
            mLog = descriptor.Log;
        }

        void AppendBarrier(const ResourceBarrier &barrier, BarrierBatch<Backend> &) const {
            mLog->push_back(barrier);
        }

    private:
        std::vector<ResourceBarrier> *mLog = nullptr;
    };

    static_assert(HasAppendBarrier<LoggedResource, Backend>, "LoggedResource writes down its barriers.");

    /** @brief How a pass uses the resource. If a member is empty, the pass doesn't read or doesn't write it. */
    struct PassUsages {
    public:
        std::optional<ResourceUsage> Read;
        std::optional<ResourceUsage> Write;
    };

    /** @brief A barrier, with the usage before it and the usage after it. */
    using UsageChange = std::pair<ResourceUsage, ResourceUsage>;

    /** @brief Runs a graph with one resource.
     * @param created How the first pass writes the resource that it creates.
     * @param passes How each later pass uses the resource.
     * @returns The barriers that the graph planned for the resource, in order. */
    [[nodiscard]] std::vector<UsageChange> PlanBarriers(const ResourceUsage &created, std::span<const PassUsages> passes) {
        GraphFixture fixture;
        std::vector<ResourceBarrier> log;
        FrameGraphHandle<LoggedResource> resource;

        struct PassData {
        public:
            FrameGraphHandle<LoggedResource> Resource;
        };

        fixture.Graph.AddPass<PassData>(
            "Create",
            [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Resource = builder.Create<LoggedResource>("Resource", { &log }, created);
                resource = data.Resource;
            },
            [](const PassData &, FrameGraphPassContext<Backend> &) {});

        for (const PassUsages &pass : passes) {
            fixture.Graph.AddPass<PassData>(
                "Use",
                [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                    if (pass.Read.has_value()) {
                        resource = builder.Read(resource, *pass.Read);
                    }
                    if (pass.Write.has_value()) {
                        resource = builder.Write(resource, *pass.Write);
                    }

                    data.Resource = resource;
                    builder.MarkSideEffect();
                },
                [](const PassData &, FrameGraphPassContext<Backend> &) {});
        }

        fixture.Graph.Compile();
        REQUIRE(fixture.Graph.Execute(fixture.Frame));

        std::vector<UsageChange> changes;
        for (const ResourceBarrier &barrier : log) {
            changes.emplace_back(barrier.Before, barrier.After);
        }

        return changes;
    }

    constexpr ResourceUsage COMPUTE_WRITE{ .Stages = PipelineStage::ComputeShader, .Access = AccessFlags::ShaderStorageWrite, .Layout = ImageLayout::General };
    constexpr ResourceUsage COMPUTE_READ{ .Stages = PipelineStage::ComputeShader, .Access = AccessFlags::ShaderStorageRead, .Layout = ImageLayout::General };
    constexpr ResourceUsage VERTEX_READ{ .Stages = PipelineStage::VertexShader, .Access = AccessFlags::ShaderStorageRead, .Layout = ImageLayout::General };

} // namespace

// ===========================================================================================
// Handle and id typing
// ===========================================================================================

TEST_CASE("FrameGraph - Handles and ids are zero-cost strong types", "[framegraph][typing]") {
    STATIC_REQUIRE(sizeof(MockTextureHandle) == 2 * sizeof(u32));
    STATIC_REQUIRE(sizeof(FrameGraphResourceID) == sizeof(u32));
    STATIC_REQUIRE(std::is_trivially_copyable_v<MockTextureHandle>);

    // All handles must have the same size, no matter which resource type they belong to.
    STATIC_REQUIRE(sizeof(MockTextureHandle) == sizeof(MockBufferHandle));

    // The different kinds of ids must not convert to each other. This is why each kind has its own type.
    STATIC_REQUIRE_FALSE(std::is_convertible_v<FrameGraphPassID, FrameGraphResourceID>);
    STATIC_REQUIRE_FALSE(std::is_convertible_v<FrameGraphResourceID, FrameGraphResourceEntryID>);
    STATIC_REQUIRE_FALSE(std::is_convertible_v<MockTextureHandle, MockBufferHandle>);

    // A handle that was never set must be invalid, and must not refer to the element with index 0.
    REQUIRE_FALSE(MockTextureHandle{}.IsValid());
    REQUIRE_FALSE(FrameGraphResourceID{}.IsValid());
    REQUIRE(FrameGraphResourceID{ 0 }.IsValid());
}

// ===========================================================================================
// Basic construction and execution
// ===========================================================================================

TEST_CASE("FrameGraph - Basic pass addition", "[framegraph]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    i32 executionCount = 0;

    struct PassData {
        i32 Value = 42;
        PassProbe Probe;
    };

    const auto &data = graph.AddPass<PassData>(
        "TestPass",
        [&](FrameGraph<Backend>::Builder &builder, PassData &data) { builder.MarkSideEffect();
            data.Probe.Counter = &executionCount;
        },
        [](const PassData &data, FrameGraphPassContext<Backend> &) {
            ++*data.Probe.Counter;
            REQUIRE(data.Value == 42);
        });

    REQUIRE(data.Value == 42);

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(executionCount == 1);
}

TEST_CASE("FrameGraph - Resource creation and access", "[framegraph]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    bool passExecuted = false;

    struct PassData {
        MockTextureHandle Texture;
        PassProbe Probe;
    };

    graph.AddPass<PassData>(
        "CreateTexture",
        [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data.Texture = builder.Create<MockTexture>("MainTexture", MockTextureDescriptor{ 1920, 1080, "RGBA8" });
            builder.MarkSideEffect();
            data.Probe.Flag = &passExecuted;
        },
        [](const PassData &data, FrameGraphPassContext<Backend> &) { *data.Probe.Flag = true; });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(passExecuted);
    REQUIRE(fixture.Acquisitions().front() == "Acquire:1920x1080");
}

TEST_CASE("FrameGraph - Execute functor can reach the resource it declared", "[framegraph]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    const MockTexture *observed = nullptr;

    // The body of the pass can't capture `observed`. The setup function may capture it, because it runs immediately,
    // and passes it to the body through the pass data.
    struct PassData {
        MockTextureHandle Texture;
        const MockTexture **Observed = nullptr;
        PassProbe Probe;
    };

    graph.AddPass<PassData>(
        "ResourceReadBack",
        [&observed](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data.Texture = builder.Create<MockTexture>("ReadBackTarget", MockTextureDescriptor{ 64, 64, "RGBA8" });
            data.Observed = &observed;
            builder.MarkSideEffect();
        },
        [](const PassData &data, FrameGraphPassContext<Backend> &ctx) {
            *data.Observed = &ctx.Resources.Get(data.Texture);
        });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(observed != nullptr);
    REQUIRE(observed->Acquired); // The graph must have acquired the resource before the pass ran.
}

TEST_CASE("FrameGraph - Names cost no arena bytes", "[framegraph]") {
    struct PassData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    // The two graphs only differ in their names, which are 139 characters longer in one of them. If the graph copied a
    // name, it would allocate more memory for one of them.
    const auto usedFor = [](StaticString passName, StaticString resourceName) {
        GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

        graph.AddPass<PassData>(
            passName,
            [resourceName](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Output = builder.Create<MockTexture>(resourceName, MockTextureDescriptor{ 64, 64, "D32" });
                builder.MarkSideEffect();
            },
            [](const PassData &, FrameGraphPassContext<Backend> &) {});

        graph.Compile();

        return graph.GetFrameArena().Used();
    };

    REQUIRE(usedFor("P", "R") == usedFor("PassNameThatIsConsiderablyLongerThanTheOtherOneByFiftyOrSoCharacters",
                                         "ResourceNameThatIsAlsoMuchLongerThanItsCounterpartAboveForTheSameReason"));
}

TEST_CASE("FrameGraph - Names that vary come from a table of literals", "[framegraph]") {
    struct PassData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    static constexpr StaticString CASCADE_NAMES[]{ "Cascade0", "Cascade1", "Cascade2", "Cascade3" };

    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    for (u32 cascade = 0; cascade < 4; ++cascade) {
        graph.AddPass<PassData>(
            CASCADE_NAMES[cascade],
            [](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Output = builder.Create<MockTexture>("CascadeTarget", MockTextureDescriptor{ 64, 64, "D32" });
                builder.MarkSideEffect();
            },
            [](const PassData &, FrameGraphPassContext<Backend> &) {});
    }

    graph.Compile();

    REQUIRE(graph.GetPassCount() == 4);
    REQUIRE(graph.GetPassName(FrameGraphPassID{ 0 }) == "Cascade0");
    REQUIRE(graph.GetPassName(FrameGraphPassID{ 3 }) == "Cascade3");
}

TEST_CASE("FrameGraph - Descriptors are readable through a handle", "[framegraph]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    struct PassData {
        MockTextureHandle Texture;
        PassProbe Probe;
    };

    const auto &data = graph.AddPass<PassData>(
        "DescriptorPass",
        [](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data.Texture = builder.Create<MockTexture>("Described", MockTextureDescriptor{ 800, 600, "RGBA8" });
            builder.MarkSideEffect();
        },
        [](const PassData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();

    REQUIRE(graph.GetDescriptor(data.Texture).Width == 800);
    REQUIRE(graph.GetDescriptor(data.Texture).Height == 600);
}

TEST_CASE("FrameGraph - Read and Write operations", "[framegraph]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    MockTextureHandle sharedTexture;

    struct ProducerData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct ConsumerData {
        MockTextureHandle Input;
        PassProbe Probe;
    };

    graph.AddPass<ProducerData>(
        "Producer",
        [&sharedTexture](FrameGraph<Backend>::Builder &builder, ProducerData &data) {
            data.Output = builder.Create<MockTexture>("SharedTexture", MockTextureDescriptor{ 512, 512, "RGBA8" });
            sharedTexture = data.Output;
        },
        [](const ProducerData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<ConsumerData>(
        "Consumer",
        [&sharedTexture](FrameGraph<Backend>::Builder &builder, ConsumerData &data) {
            data.Input = builder.Read(sharedTexture);
            builder.MarkSideEffect();
        },
        [](const ConsumerData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(fixture.Acquisitions() == std::vector<std::string>{ "Acquire:512x512" });
    REQUIRE(graph.GetResource(sharedTexture).Request.Lifetime == ResourceLifetime{ .FirstUse = 0, .LastUse = 1 });
}

TEST_CASE("FrameGraph - Multiple resource types", "[framegraph]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    i32 executionCount = 0;

    struct PassData {
        MockTextureHandle Texture;
        MockBufferHandle Buffer;
        PassProbe Probe;
    };

    graph.AddPass<PassData>(
        "MultiResourcePass",
        [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data.Texture = builder.Create<MockTexture>("MultiTexture", MockTextureDescriptor{ 512, 512, "RGBA8" });
            data.Buffer = builder.Create<MockBuffer>("MultiBuffer", size_t{ 1024 });
            builder.MarkSideEffect();
            data.Probe.Counter = &executionCount;
        },
        [](const PassData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(executionCount == 1);

    // A type that only has `Acquire` must also be acquired.
    REQUIRE(std::ranges::find(fixture.Events(), std::string_view{ "AcquireBuffer:1024" }) != fixture.Events().end());
}

TEST_CASE("FrameGraph - Empty graph", "[framegraph]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(graph.GetExecutionOrder().empty());
}

// ===========================================================================================
// Culling
// ===========================================================================================

TEST_CASE("FrameGraph - Pass culling for unreferenced resources", "[framegraph][cull]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    i32 producerExecuted = 0;
    i32 consumerExecuted = 0;

    struct ProducerData {
        MockTextureHandle Texture;
        PassProbe Probe;
    };

    struct ConsumerData {
        PassProbe Probe;
    };

    graph.AddPass<ProducerData>(
        "UnusedProducer",
        [&](FrameGraph<Backend>::Builder &builder, ProducerData &data) {
            data.Texture = builder.Create<MockTexture>("UnusedTexture", MockTextureDescriptor{ 256, 256, "RGBA8" });
            // This pass has no side effects, and nothing reads its texture, so it must be culled.
            data.Probe.Counter = &producerExecuted;
        },
        [](const ProducerData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

    graph.AddPass<ConsumerData>(
        "ConsumerWithSideEffects",
        [&](FrameGraph<Backend>::Builder &builder, ConsumerData &data) { builder.MarkSideEffect();
            data.Probe.Counter = &consumerExecuted;
        },
        [](const ConsumerData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(producerExecuted == 0);
    REQUIRE(consumerExecuted == 1);
    REQUIRE(graph.GetExecutionOrder().size() == 1);
}

TEST_CASE("FrameGraph - Producer that writes what it creates is culled", "[framegraph][cull]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    i32 producerExecuted = 0;

    struct ProducerData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    // `Write(Create(...))` is the usual way to declare that a pass creates a resource and writes it. Creating a
    // resource already counts as a write. If the graph counted both, the pass would seem to have two outputs and could
    // never be culled.
    graph.AddPass<ProducerData>(
        "WriteCreateProducer",
        [&](FrameGraph<Backend>::Builder &builder, ProducerData &data) {
            data.Output = builder.Write(builder.Create<MockTexture>("UnconsumedTexture", MockTextureDescriptor{ 256, 256, "RGBA8" }));
            data.Probe.Counter = &producerExecuted;
        },
        [](const ProducerData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(producerExecuted == 0);
}

TEST_CASE("FrameGraph - Dead chain of Write(Create(...)) producers is fully culled", "[framegraph][cull]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    i32 firstExecuted = 0;
    i32 secondExecuted = 0;
    MockTextureHandle intermediate;

    struct FirstData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct SecondData {
        MockTextureHandle Input;
        MockTextureHandle Output;
        PassProbe Probe;
    };

    // If a pass is culled, the passes that only produce its inputs must be culled too.
    graph.AddPass<FirstData>(
        "DeadFirst",
        [&](FrameGraph<Backend>::Builder &builder, FirstData &data) {
            data.Output = builder.Write(builder.Create<MockTexture>("DeadFirstOutput", MockTextureDescriptor{ 128, 128, "RGBA8" }));
            intermediate = data.Output;
            data.Probe.Counter = &firstExecuted;
        },
        [](const FirstData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

    graph.AddPass<SecondData>(
        "DeadSecond",
        [&](FrameGraph<Backend>::Builder &builder, SecondData &data) {
            data.Input = builder.Read(intermediate);
            data.Output = builder.Write(builder.Create<MockTexture>("DeadSecondOutput", MockTextureDescriptor{ 128, 128, "RGBA8" }));
            data.Probe.Counter = &secondExecuted;
        },
        [](const SecondData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(firstExecuted == 0);
    REQUIRE(secondExecuted == 0);
    REQUIRE(graph.GetExecutionOrder().empty());
}

TEST_CASE("FrameGraph - Side effects prevent culling", "[framegraph][cull]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    i32 executionCount = 0;

    struct PassData {
        MockTextureHandle Texture;
        PassProbe Probe;
    };

    graph.AddPass<PassData>(
        "PassWithSideEffects",
        [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data.Texture = builder.Create<MockTexture>("SideEffectTexture", MockTextureDescriptor{ 128, 128, "RGBA8" });
            builder.MarkSideEffect();
            data.Probe.Counter = &executionCount;
        },
        [](const PassData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(executionCount == 1);
}

TEST_CASE("FrameGraph - All passes culled except side effects", "[framegraph][cull]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    i32 executed = 0;

    struct PassData {
        MockTextureHandle Resource;
        PassProbe Probe;
    };

    for (i32 i = 0; i < 4; ++i) {
        graph.AddPass<PassData>(
            "CulledPass",
            [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Resource = builder.Create<MockTexture>("CulledRes", MockTextureDescriptor{ 128, 128, "RGBA8" });
            data.Probe.Counter = &executed;
        },
            [](const PassData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });
    }

    graph.AddPass<PassData>(
        "KeptPass",
        [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data.Resource = builder.Create<MockTexture>("KeptRes", MockTextureDescriptor{ 128, 128, "RGBA8" });
            builder.MarkSideEffect();
            data.Probe.Counter = &executed;
        },
        [](const PassData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(executed == 1);
}

TEST_CASE("FrameGraph - GetStatistics says how many passes were compiled, and how many of them were culled", "[framegraph][cull]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    struct PassData {
        MockTextureHandle Texture;
    };

    const auto declare = [&graph](u32 unusedPasses) {
        for (u32 i = 0; i < unusedPasses; ++i) {
            graph.AddPass<PassData>(
                "Unused",
                [](FrameGraph<Backend>::Builder &builder, PassData &data) {
                    data.Texture = builder.Create<MockTexture>("UnusedTexture", MockTextureDescriptor{ 64, 64, "RGBA8" });
                },
                [](const PassData &, FrameGraphPassContext<Backend> &) {});
        }

        graph.AddPass<PassData>(
            "Kept",
            [](FrameGraph<Backend>::Builder &builder, PassData &) { builder.MarkSideEffect(); },
            [](const PassData &, FrameGraphPassContext<Backend> &) {});
    };
    const auto requireStatistics = [&graph](u32 declared, u32 culled) {
        REQUIRE(graph.GetStatistics().PassesDeclared == declared);
        REQUIRE(graph.GetStatistics().PassesCulled == culled);
    };

    requireStatistics(0, 0);

    // Only `Compile` counts.
    declare(3);
    requireStatistics(0, 0);

    graph.Compile();
    requireStatistics(4, 3);

    REQUIRE(graph.Execute(fixture.Frame));
    requireStatistics(4, 3);

    graph.Reset();
    requireStatistics(0, 0);

    declare(0);
    graph.Compile();
    requireStatistics(1, 0);
}

// ===========================================================================================
// Ordering
// ===========================================================================================

TEST_CASE("FrameGraph - Multiple passes with dependencies", "[framegraph][order]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    std::vector<std::string> executionOrder;
    MockTextureHandle texture1, texture2;

    struct Pass1Data {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct Pass2Data {
        MockTextureHandle Input;
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct Pass3Data {
        MockTextureHandle Input;
        PassProbe Probe;
    };

    graph.AddPass<Pass1Data>(
        "Pass1",
        [&](FrameGraph<Backend>::Builder &builder, Pass1Data &data) {
            data.Output = builder.Create<MockTexture>("Texture1", MockTextureDescriptor{ 512, 512, "RGBA8" });
            texture1 = data.Output;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "Pass1";
        },
        [](const Pass1Data &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.AddPass<Pass2Data>(
        "Pass2",
        [&](FrameGraph<Backend>::Builder &builder, Pass2Data &data) {
            data.Input = builder.Read(texture1);
            data.Output = builder.Create<MockTexture>("Texture2", MockTextureDescriptor{ 512, 512, "RGBA8" });
            texture2 = data.Output;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "Pass2";
        },
        [](const Pass2Data &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.AddPass<Pass3Data>(
        "Pass3",
        [&](FrameGraph<Backend>::Builder &builder, Pass3Data &data) {
            data.Input = builder.Read(texture2);
            builder.MarkSideEffect();
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "Pass3";
        },
        [](const Pass3Data &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(executionOrder == std::vector<std::string>{ "Pass1", "Pass2", "Pass3" });
}

TEST_CASE("FrameGraph - Independent chains keep declaration order", "[framegraph][order]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    std::vector<std::string> executionOrder;
    MockTextureHandle chainA, chainB, chainAFinal, chainBFinal;

    struct ProduceData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct TransformData {
        MockTextureHandle Input;
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct PresentData {
        MockTextureHandle InputA;
        MockTextureHandle InputB;
        PassProbe Probe;
    };

    // These two chains are independent, but their passes are declared in turn. The graph may run one chain after the
    // other, but it must keep the order of declaration.
    graph.AddPass<ProduceData>(
        "A1",
        [&](FrameGraph<Backend>::Builder &builder, ProduceData &data) {
            data.Output = builder.Create<MockTexture>("A1Output", MockTextureDescriptor{ 10, 10, "RGBA8" });
            chainA = data.Output;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "A1";
        },
        [](const ProduceData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.AddPass<ProduceData>(
        "B1",
        [&](FrameGraph<Backend>::Builder &builder, ProduceData &data) {
            data.Output = builder.Create<MockTexture>("B1Output", MockTextureDescriptor{ 20, 20, "RGBA8" });
            chainB = data.Output;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "B1";
        },
        [](const ProduceData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.AddPass<TransformData>(
        "A2",
        [&](FrameGraph<Backend>::Builder &builder, TransformData &data) {
            data.Input = builder.Read(chainA);
            data.Output = builder.Create<MockTexture>("A2Output", MockTextureDescriptor{ 30, 30, "RGBA8" });
            chainAFinal = data.Output;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "A2";
        },
        [](const TransformData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.AddPass<TransformData>(
        "B2",
        [&](FrameGraph<Backend>::Builder &builder, TransformData &data) {
            data.Input = builder.Read(chainB);
            data.Output = builder.Create<MockTexture>("B2Output", MockTextureDescriptor{ 40, 40, "RGBA8" });
            chainBFinal = data.Output;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "B2";
        },
        [](const TransformData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.AddPass<PresentData>(
        "Present",
        [&](FrameGraph<Backend>::Builder &builder, PresentData &data) {
            data.InputA = builder.Read(chainAFinal);
            data.InputB = builder.Read(chainBFinal);
            builder.MarkSideEffect();
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "Present";
        },
        [](const PresentData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(executionOrder == std::vector<std::string>{ "A1", "B1", "A2", "B2", "Present" });
}

TEST_CASE("FrameGraph - Write-after-read orders a reader before the next writer", "[framegraph][order]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    std::vector<std::string> executionOrder;

    struct PresentData {
        MockTextureHandle Image;
        PassProbe Probe;
    };

    struct RenderData {
        MockTextureHandle Image;
        PassProbe Probe;
    };

    // No pass has written the imported resource yet, so this pass reads its initial contents. The next pass writes the
    // resource, so it must run after this one.
    const MockTextureHandle backbuffer = graph.Import("Backbuffer", MockTexture{}, {});

    graph.AddPass<PresentData>(
        "Present",
        [&](FrameGraph<Backend>::Builder &builder, PresentData &data) {
            data.Image = builder.Read(backbuffer);
            builder.MarkSideEffect();
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "Present";
        },
        [](const PresentData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.AddPass<RenderData>(
        "RenderToBackbuffer",
        [&](FrameGraph<Backend>::Builder &builder, RenderData &data) { data.Image = builder.Write(backbuffer);
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "RenderToBackbuffer";
        },
        [](const RenderData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.Compile();

    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(executionOrder == std::vector<std::string>{ "Present", "RenderToBackbuffer" });

    // The graph must not acquire imported resources, because it doesn't own them.
    REQUIRE(fixture.Acquisitions().empty());
}

TEST_CASE("FrameGraph - Compiled order satisfies every derived dependency", "[framegraph][order]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    MockTextureHandle source, left, right;

    struct SourceData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct BranchData {
        MockTextureHandle Input;
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct MergeData {
        MockTextureHandle Left;
        MockTextureHandle Right;
        PassProbe Probe;
    };

    graph.AddPass<SourceData>(
        "Source",
        [&source](FrameGraph<Backend>::Builder &builder, SourceData &data) {
            data.Output = builder.Create<MockTexture>("Source", MockTextureDescriptor{ 64, 64, "RGBA8" });
            source = data.Output;
        },
        [](const SourceData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<BranchData>(
        "Left",
        [&source, &left](FrameGraph<Backend>::Builder &builder, BranchData &data) {
            data.Input = builder.Read(source);
            data.Output = builder.Create<MockTexture>("Left", MockTextureDescriptor{ 64, 64, "RGBA8" });
            left = data.Output;
        },
        [](const BranchData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<BranchData>(
        "Right",
        [&source, &right](FrameGraph<Backend>::Builder &builder, BranchData &data) {
            data.Input = builder.Read(source);
            data.Output = builder.Create<MockTexture>("Right", MockTextureDescriptor{ 64, 64, "RGBA8" });
            right = data.Output;
        },
        [](const BranchData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<MergeData>(
        "Merge",
        [&left, &right](FrameGraph<Backend>::Builder &builder, MergeData &data) {
            data.Left = builder.Read(left);
            data.Right = builder.Read(right);
            builder.MarkSideEffect();
        },
        [](const MergeData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();

    std::vector<std::string> executionOrder;

    for (const u32 passIndex : graph.GetExecutionOrder()) {
        executionOrder.emplace_back(graph.GetPassName(FrameGraphPassID{ passIndex }).View());
    }

    // Each pass must run after the passes whose results it reads. Check each dependency on its own, because Left and
    // Right don't depend on each other.
    REQUIRE(RunsBefore(executionOrder, "Source", "Left"));
    REQUIRE(RunsBefore(executionOrder, "Source", "Right"));
    REQUIRE(RunsBefore(executionOrder, "Left", "Merge"));
    REQUIRE(RunsBefore(executionOrder, "Right", "Merge"));
    REQUIRE(Ran(executionOrder, "Merge"));

    REQUIRE(graph.GetExecutionOrder().size() == 4);
    REQUIRE(graph.GetPassName(FrameGraphPassID{ 0 }) == "Source");
}

// ===========================================================================================
// Resource versioning and lifetimes
// ===========================================================================================

TEST_CASE("FrameGraph - Resource Write creates new version", "[framegraph][lifetime]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    MockTextureHandle texture1, texture2;
    i32 pass1Executed = 0;
    i32 pass2Executed = 0;
    i32 pass3Executed = 0;

    struct Pass1Data {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct Pass2Data {
        MockTextureHandle Modified;
        PassProbe Probe;
    };

    struct Pass3Data {
        MockTextureHandle Input;
        PassProbe Probe;
    };

    graph.AddPass<Pass1Data>(
        "CreatePass",
        [&](FrameGraph<Backend>::Builder &builder, Pass1Data &data) {
            data.Output = builder.Create<MockTexture>("ModifiableTexture", MockTextureDescriptor{ 256, 256, "RGBA8" });
            texture1 = data.Output;
            data.Probe.Counter = &pass1Executed;
        },
        [](const Pass1Data &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

    graph.AddPass<Pass2Data>(
        "ModifyPass",
        [&](FrameGraph<Backend>::Builder &builder, Pass2Data &data) {
            data.Modified = builder.Write(texture1);
            texture2 = data.Modified;
            data.Probe.Counter = &pass2Executed;
        },
        [](const Pass2Data &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

    graph.AddPass<Pass3Data>(
        "ReadPass",
        [&](FrameGraph<Backend>::Builder &builder, Pass3Data &data) {
            data.Input = builder.Read(texture2);
            builder.MarkSideEffect();
            data.Probe.Counter = &pass3Executed;
        },
        [](const Pass3Data &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(pass1Executed == 1);
    REQUIRE(pass2Executed == 1);
    REQUIRE(pass3Executed == 1);

    // The write must return a different handle, which refers to a later version of the same resource.
    REQUIRE(texture1 != texture2);
    REQUIRE(graph.GetResourceNode(texture2.ID).GetResourceID().Get() > graph.GetResourceNode(texture1.ID).GetResourceID().Get());
    REQUIRE(graph.GetResourceNode(texture1.ID).GetResourceEntryID() == graph.GetResourceNode(texture2.ID).GetResourceEntryID());
}

TEST_CASE("FrameGraph - Multi-version resource has a single lifetime", "[framegraph][lifetime]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    std::vector<std::string> executionOrder;
    MockTextureHandle resource;

    struct CreateData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct ModifyData {
        MockTextureHandle InOut;
        PassProbe Probe;
    };

    struct ReadData {
        MockTextureHandle Input;
        PassProbe Probe;
    };

    graph.AddPass<CreateData>(
        "Create",
        [&](FrameGraph<Backend>::Builder &builder, CreateData &data) {
            data.Output = builder.Create<MockTexture>("VersionedResource", MockTextureDescriptor{ 128, 128, "RGBA8" });
            resource = data.Output;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "Create";
        },
        [](const CreateData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.AddPass<ModifyData>(
        "Modify1",
        [&](FrameGraph<Backend>::Builder &builder, ModifyData &data) {
            data.InOut = builder.Write(resource);
            resource = data.InOut;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "Modify1";
        },
        [](const ModifyData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.AddPass<ModifyData>(
        "Modify2",
        [&](FrameGraph<Backend>::Builder &builder, ModifyData &data) {
            data.InOut = builder.Write(resource);
            resource = data.InOut;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "Modify2";
        },
        [](const ModifyData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.AddPass<ReadData>(
        "Read",
        [&](FrameGraph<Backend>::Builder &builder, ReadData &data) {
            data.Input = builder.Read(resource);
            builder.MarkSideEffect();
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "Read";
        },
        [](const ReadData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(executionOrder == std::vector<std::string>{ "Create", "Modify1", "Modify2", "Read" });

    // All three versions are the same resource. It must be acquired once, and its lifetime goes from the pass that
    // creates it to the pass that reads the last version.
    REQUIRE(fixture.Acquisitions() == std::vector<std::string>{ "Acquire:128x128" });
    REQUIRE(graph.GetResource(resource).Request.Lifetime == ResourceLifetime{ .FirstUse = 0, .LastUse = 3 });
}

TEST_CASE("FrameGraph - Diamond resource lifetimes", "[framegraph][lifetime]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    MockTextureHandle source, intermediate1, intermediate2;

    struct SourceData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct PathData {
        MockTextureHandle Input;
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct MergeData {
        MockTextureHandle Input1;
        MockTextureHandle Input2;
        PassProbe Probe;
    };

    // The sizes are different, so that each entry in the log shows which resource it belongs to.
    graph.AddPass<SourceData>(
        "Source",
        [&source](FrameGraph<Backend>::Builder &builder, SourceData &data) {
            data.Output = builder.Create<MockTexture>("DiamondSource", MockTextureDescriptor{ 100, 100, "RGBA8" });
            source = data.Output;
        },
        [](const SourceData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<PathData>(
        "Path1",
        [&source, &intermediate1](FrameGraph<Backend>::Builder &builder, PathData &data) {
            data.Input = builder.Read(source);
            data.Output = builder.Create<MockTexture>("DiamondIntermediate1", MockTextureDescriptor{ 200, 200, "RGBA8" });
            intermediate1 = data.Output;
        },
        [](const PathData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<PathData>(
        "Path2",
        [&source, &intermediate2](FrameGraph<Backend>::Builder &builder, PathData &data) {
            data.Input = builder.Read(source);
            data.Output = builder.Create<MockTexture>("DiamondIntermediate2", MockTextureDescriptor{ 300, 300, "RGBA8" });
            intermediate2 = data.Output;
        },
        [](const PathData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<MergeData>(
        "Merge",
        [&intermediate1, &intermediate2](FrameGraph<Backend>::Builder &builder, MergeData &data) {
            data.Input1 = builder.Read(intermediate1);
            data.Input2 = builder.Read(intermediate2);
            builder.MarkSideEffect();
        },
        [](const MergeData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    // Both branches read the source, so its lifetime ends with the later one. The results of both branches are needed
    // until the merge.
    REQUIRE(fixture.Acquisitions() == std::vector<std::string>{ "Acquire:100x100", "Acquire:200x200", "Acquire:300x300" });
    REQUIRE(graph.GetResource(source).Request.Lifetime == ResourceLifetime{ .FirstUse = 0, .LastUse = 2 });
    REQUIRE(graph.GetResource(intermediate1).Request.Lifetime == ResourceLifetime{ .FirstUse = 1, .LastUse = 3 });
    REQUIRE(graph.GetResource(intermediate2).Request.Lifetime == ResourceLifetime{ .FirstUse = 2, .LastUse = 3 });
}

TEST_CASE("FrameGraph - Complex chain with multiple reads and writes", "[framegraph][lifetime]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    std::vector<i32> executionOrder;
    MockTextureHandle resource;

    struct CreateData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct ModifyData {
        MockTextureHandle InOut;
        PassProbe Probe;
    };

    struct ReadData {
        MockTextureHandle Input;
        PassProbe Probe;
    };

    graph.AddPass<CreateData>(
        "Create",
        [&](FrameGraph<Backend>::Builder &builder, CreateData &data) {
            data.Output = builder.Create<MockTexture>("ChainResource", MockTextureDescriptor{ 256, 256, "RGBA8" });
            resource = data.Output;
            data.Probe.IntOrder = &executionOrder;
            data.Probe.IntLabel = 1;
        },
        [](const CreateData &data, FrameGraphPassContext<Backend> &) { data.Probe.IntOrder->push_back(data.Probe.IntLabel); });

    graph.AddPass<ModifyData>(
        "Modify1",
        [&](FrameGraph<Backend>::Builder &builder, ModifyData &data) {
            data.InOut = builder.Write(resource);
            resource = data.InOut;
            data.Probe.IntOrder = &executionOrder;
            data.Probe.IntLabel = 2;
        },
        [](const ModifyData &data, FrameGraphPassContext<Backend> &) { data.Probe.IntOrder->push_back(data.Probe.IntLabel); });

    graph.AddPass<ModifyData>(
        "Modify2",
        [&](FrameGraph<Backend>::Builder &builder, ModifyData &data) {
            data.InOut = builder.Write(resource);
            resource = data.InOut;
            data.Probe.IntOrder = &executionOrder;
            data.Probe.IntLabel = 3;
        },
        [](const ModifyData &data, FrameGraphPassContext<Backend> &) { data.Probe.IntOrder->push_back(data.Probe.IntLabel); });

    graph.AddPass<ReadData>(
        "Read",
        [&](FrameGraph<Backend>::Builder &builder, ReadData &data) {
            data.Input = builder.Read(resource);
            builder.MarkSideEffect();
            data.Probe.IntOrder = &executionOrder;
            data.Probe.IntLabel = 4;
        },
        [](const ReadData &data, FrameGraphPassContext<Backend> &) { data.Probe.IntOrder->push_back(data.Probe.IntLabel); });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(executionOrder == std::vector<i32>{ 1, 2, 3, 4 });
}

// ===========================================================================================
// Barriers
// ===========================================================================================

TEST_CASE("FrameGraph - Barriers are batched once per pass", "[framegraph][barriers]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    MockTextureHandle colorTexture, depthTexture;

    struct GBufferData {
        MockTextureHandle Color;
        MockTextureHandle Depth;
        PassProbe Probe;
    };

    struct LightingData {
        MockTextureHandle Color;
        MockTextureHandle Depth;
        PassProbe Probe;
    };

    graph.AddPass<GBufferData>(
        "GBuffer",
        [&colorTexture, &depthTexture](FrameGraph<Backend>::Builder &builder, GBufferData &data) {
            data.Color = builder.Create<MockTexture>("Color", MockTextureDescriptor{ 64, 64, "RGBA8" }, ATTACHMENT);
            data.Depth = builder.Create<MockTexture>("Depth", MockTextureDescriptor{ 64, 64, "D32" }, ATTACHMENT);
            colorTexture = data.Color;
            depthTexture = data.Depth;
        },
        [](const GBufferData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<LightingData>(
        "Lighting",
        [&colorTexture, &depthTexture](FrameGraph<Backend>::Builder &builder, LightingData &data) {
            data.Color = builder.Read(colorTexture, SAMPLED);
            data.Depth = builder.Read(depthTexture, SAMPLED);
            builder.MarkSideEffect();
        },
        [](const LightingData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    // There must be one call per pass and not one per resource. The G-buffer pass changes both of its attachments with
    // a single call, and so does the lighting pass when it samples them.
    REQUIRE(fixture.BarrierBatches().size() == 2);
    REQUIRE(fixture.BarrierBatches()[0] ==
            "Batch(2):" + Transition(0, ImageLayout::Undefined, ImageLayout::ColorAttachment) +
                Transition(1, ImageLayout::Undefined, ImageLayout::ColorAttachment));
    REQUIRE(fixture.BarrierBatches()[1] ==
            "Batch(2):" + Transition(0, ImageLayout::ColorAttachment, ImageLayout::ShaderReadOnly) +
                Transition(1, ImageLayout::ColorAttachment, ImageLayout::ShaderReadOnly));
}

TEST_CASE("FrameGraph - Unchanged usage emits no barrier", "[framegraph][barriers]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    MockTextureHandle texture;

    struct ProduceData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct ConsumeData {
        MockTextureHandle Input;
        PassProbe Probe;
    };

    // No pass declares a usage, so there are no barriers, and the function for them must not be called.
    graph.AddPass<ProduceData>(
        "Produce",
        [&texture](FrameGraph<Backend>::Builder &builder, ProduceData &data) {
            data.Output = builder.Create<MockTexture>("Plain", MockTextureDescriptor{ 32, 32, "RGBA8" });
            texture = data.Output;
        },
        [](const ProduceData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<ConsumeData>(
        "Consume",
        [&texture](FrameGraph<Backend>::Builder &builder, ConsumeData &data) {
            data.Input = builder.Read(texture);
            builder.MarkSideEffect();
        },
        [](const ConsumeData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(fixture.BarrierBatches().empty());
}

TEST_CASE("FrameGraph - Read-modify-write never transitions through undefined", "[framegraph][barriers]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    MockTextureHandle target;

    struct PassData {
    public:
        MockTextureHandle Target;
        PassProbe Probe;
    };

    graph.AddPass<PassData>(
        "Produce",
        [&target](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data.Target = builder.Create<MockTexture>("Target", MockTextureDescriptor{ 64, 64, "RGBA8" }, ATTACHMENT);
            target = data.Target;
        },
        [](const PassData &, FrameGraphPassContext<Backend> &) {});

    // This pass blends into a texture that another pass created, so the contents must be kept.
    graph.AddPass<PassData>(
        "Blend",
        [&target](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data.Target = builder.Write(target, ATTACHMENT);
            target = data.Target;
            builder.MarkSideEffect();
        },
        [](const PassData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    // The pass that blends waits for the writes of the first pass, and the layout stays the same. `Write` also adds a
    // read without a usage, which only exists to keep the order of the two passes. That read must not cause a barrier.
    // Its layout is Undefined, so the barrier would discard the contents that the pass wants to blend with.
    REQUIRE(fixture.BarrierBatches().size() == 2);
    REQUIRE(fixture.BarrierBatches()[0] == "Batch(1):" + Transition(0, ImageLayout::Undefined, ImageLayout::ColorAttachment));
    REQUIRE(fixture.BarrierBatches()[1] == "Batch(1):" + Transition(0, ImageLayout::ColorAttachment, ImageLayout::ColorAttachment));
}

TEST_CASE("FrameGraph - A write waits for an identical write", "[framegraph][barriers]") {
    const std::array passes{ PassUsages{ .Write = COMPUTE_WRITE }, PassUsages{ .Write = COMPUTE_WRITE } };

    REQUIRE(PlanBarriers(COMPUTE_WRITE, passes) == std::vector<UsageChange>{
                                                       { ResourceUsage{}, COMPUTE_WRITE },
                                                       { COMPUTE_WRITE, COMPUTE_WRITE },
                                                       { COMPUTE_WRITE, COMPUTE_WRITE },
                                                   });
}

TEST_CASE("FrameGraph - Repeating a read needs no barrier", "[framegraph][barriers]") {
    const std::array passes{ PassUsages{ .Read = COMPUTE_READ }, PassUsages{ .Read = COMPUTE_READ }, PassUsages{ .Write = COMPUTE_WRITE } };

    REQUIRE(PlanBarriers(COMPUTE_WRITE, passes) == std::vector<UsageChange>{
                                                       { ResourceUsage{}, COMPUTE_WRITE },
                                                       { COMPUTE_WRITE, COMPUTE_READ },
                                                       { COMPUTE_READ, COMPUTE_WRITE },
                                                   });
}

TEST_CASE("FrameGraph - Reads in different stages keep the barrier between them", "[framegraph][barriers]") {
    const std::array passes{ PassUsages{ .Read = VERTEX_READ }, PassUsages{ .Read = COMPUTE_READ }, PassUsages{ .Write = COMPUTE_WRITE } };

    // The last write only waits for the compute read. It still waits for the vertex read too, because of the barrier
    // between the two reads.
    REQUIRE(PlanBarriers(COMPUTE_WRITE, passes) == std::vector<UsageChange>{
                                                       { ResourceUsage{}, COMPUTE_WRITE },
                                                       { COMPUTE_WRITE, VERTEX_READ },
                                                       { VERTEX_READ, COMPUTE_READ },
                                                       { COMPUTE_READ, COMPUTE_WRITE },
                                                   });
}

TEST_CASE("FrameGraph - Reading and writing one resource in a pass makes one barrier", "[framegraph][barriers]") {
    constexpr ResourceUsage BOTH{ .Stages = PipelineStage::VertexShader | PipelineStage::ComputeShader,
                                  .Access = AccessFlags::ShaderStorageRead | AccessFlags::ShaderStorageWrite,
                                  .Layout = ImageLayout::General };

    SECTION("The next pass waits for both") {
        const std::array passes{ PassUsages{ .Read = VERTEX_READ, .Write = COMPUTE_WRITE }, PassUsages{ .Read = COMPUTE_READ } };

        REQUIRE(PlanBarriers(COMPUTE_WRITE, passes) == std::vector<UsageChange>{
                                                           { ResourceUsage{}, COMPUTE_WRITE },
                                                           { COMPUTE_WRITE, BOTH },
                                                           { BOTH, COMPUTE_READ },
                                                       });
    }

    SECTION("Also if the read alone would need no barrier") {
        const std::array passes{ PassUsages{ .Read = VERTEX_READ }, PassUsages{ .Read = VERTEX_READ, .Write = COMPUTE_WRITE } };

        REQUIRE(PlanBarriers(COMPUTE_WRITE, passes) == std::vector<UsageChange>{
                                                           { ResourceUsage{}, COMPUTE_WRITE },
                                                           { COMPUTE_WRITE, VERTEX_READ },
                                                           { VERTEX_READ, BOTH },
                                                       });
    }
}

TEST_CASE("FrameGraph - A pass on the compute queue can read a resource and then write it", "[framegraph][barriers]") {
    constexpr ResourceUsage ASYNC_READ{
        .Stages = PipelineStage::ComputeShader, .Access = AccessFlags::ShaderStorageRead, .Layout = ImageLayout::General, .Queue = QueueType::Compute
    };
    constexpr ResourceUsage ASYNC_WRITE{
        .Stages = PipelineStage::ComputeShader, .Access = AccessFlags::ShaderStorageWrite, .Layout = ImageLayout::General, .Queue = QueueType::Compute
    };
    constexpr ResourceUsage ASYNC_BOTH{ .Stages = PipelineStage::ComputeShader,
                                        .Access = AccessFlags::ShaderStorageRead | AccessFlags::ShaderStorageWrite,
                                        .Layout = ImageLayout::General,
                                        .Queue = QueueType::Compute };

    // `Write` also adds a read without a usage, which only exists for the order. It doesn't name a queue, so it must
    // not conflict with the first read.
    const std::array passes{ PassUsages{ .Read = ASYNC_READ, .Write = ASYNC_WRITE } };

    REQUIRE(PlanBarriers(ASYNC_WRITE, passes) == std::vector<UsageChange>{ { ResourceUsage{}, ASYNC_WRITE }, { ASYNC_WRITE, ASYNC_BOTH } });
}

TEST_CASE("FrameGraph - An access without a usage changes nothing", "[framegraph][barriers]") {
    SECTION("The next access waits for the last declared one") {
        const std::array passes{ PassUsages{ .Read = ResourceUsage{} }, PassUsages{ .Write = ResourceUsage{} }, PassUsages{ .Read = COMPUTE_READ } };

        REQUIRE(PlanBarriers(COMPUTE_WRITE, passes) == std::vector<UsageChange>{
                                                           { ResourceUsage{}, COMPUTE_WRITE },
                                                           { COMPUTE_WRITE, COMPUTE_READ },
                                                       });
    }

    SECTION("The first declared access is the first use") {
        const std::array passes{ PassUsages{ .Read = COMPUTE_READ } };

        REQUIRE(PlanBarriers(ResourceUsage{}, passes) == std::vector<UsageChange>{ { ResourceUsage{}, COMPUTE_READ } });
    }

    SECTION("In the same pass as a declared one, only that one counts") {
        const std::array passes{ PassUsages{ .Read = ResourceUsage{}, .Write = COMPUTE_WRITE }, PassUsages{ .Read = COMPUTE_READ, .Write = ResourceUsage{} } };

        REQUIRE(PlanBarriers(COMPUTE_WRITE, passes) == std::vector<UsageChange>{
                                                           { ResourceUsage{}, COMPUTE_WRITE },
                                                           { COMPUTE_WRITE, COMPUTE_WRITE },
                                                           { COMPUTE_WRITE, COMPUTE_READ },
                                                       });
    }
}

namespace {

    constexpr ResourceUsage PRESENTED{ .Layout = ImageLayout::Present };
    constexpr ResourceUsage RELEASED_BY_WINDOW{ .Stages = PipelineStage::ColorAttachmentOutput };

    /** @brief Imports a resource into a graph.
     * @param state The states of the resource before and after the frame.
     * @param passes How each pass uses the resource. A pass that doesn't use it is culled.
     * @returns The barriers that the graph planned for the resource, in order. */
    [[nodiscard]] std::vector<UsageChange> PlanImportBarriers(const ImportState &state, std::span<const PassUsages> passes) {
        GraphFixture fixture;
        std::vector<ResourceBarrier> log;
        FrameGraphHandle<LoggedResource> resource = fixture.Graph.Import("Import", LoggedResource{ &log }, state);

        struct PassData {};

        for (const PassUsages &pass : passes) {
            fixture.Graph.AddPass<PassData>(
                "Use",
                [&](FrameGraph<Backend>::Builder &builder, PassData &) {
                    if (pass.Read.has_value()) {
                        resource = builder.Read(resource, *pass.Read);
                        builder.MarkSideEffect();
                    }
                    if (pass.Write.has_value()) {
                        resource = builder.Write(resource, *pass.Write);
                    }
                },
                [](const PassData &, FrameGraphPassContext<Backend> &) {});
        }

        fixture.Graph.Compile();
        REQUIRE(fixture.Graph.Execute(fixture.Frame));

        std::vector<UsageChange> changes;
        for (const ResourceBarrier &barrier : log) {
            changes.emplace_back(barrier.Before, barrier.After);
        }

        return changes;
    }

} // namespace

TEST_CASE("FrameGraph - An import goes from its initial state, through its passes, to its final one", "[framegraph][barriers][import]") {
    const std::array passes{ PassUsages{ .Write = ATTACHMENT }, PassUsages{ .Read = SAMPLED } };

    REQUIRE(PlanImportBarriers({ .Initial = RELEASED_BY_WINDOW, .Final = PRESENTED }, passes) == std::vector<UsageChange>{
                                                                                                     { RELEASED_BY_WINDOW, ATTACHMENT },
                                                                                                     { ATTACHMENT, SAMPLED },
                                                                                                     { SAMPLED, PRESENTED },
                                                                                                 });
}

TEST_CASE("FrameGraph - An import reaches its final state even if every pass is culled", "[framegraph][barriers][import]") {
    const std::vector<UsageChange> expected{ { RELEASED_BY_WINDOW, PRESENTED } };
    const std::array unrelated{ PassUsages{}, PassUsages{} };

    REQUIRE(PlanImportBarriers({ .Initial = RELEASED_BY_WINDOW, .Final = PRESENTED }, unrelated) == expected);
    REQUIRE(PlanImportBarriers({ .Initial = RELEASED_BY_WINDOW, .Final = PRESENTED }, {}) == expected);
}

TEST_CASE("FrameGraph - An import with an empty final state stays as its last pass leaves it", "[framegraph][barriers][import]") {
    const std::array passes{ PassUsages{ .Write = ATTACHMENT } };

    REQUIRE(PlanImportBarriers({ .Initial = SAMPLED }, passes) == std::vector<UsageChange>{ { SAMPLED, ATTACHMENT } });
    REQUIRE(PlanImportBarriers({ .Initial = SAMPLED }, {}).empty());
}

TEST_CASE("FrameGraph - An import follows the same rules as any other resource", "[framegraph][barriers][import]") {
    const std::array read{ PassUsages{ .Read = SAMPLED } };
    const std::array write{ PassUsages{ .Write = COMPUTE_WRITE } };

    // A read after the same kind of read needs no barrier, neither at the start nor at the end.
    REQUIRE(PlanImportBarriers({ .Initial = SAMPLED, .Final = SAMPLED }, read).empty());

    // Repeating a write does.
    REQUIRE(PlanImportBarriers({ .Initial = COMPUTE_WRITE, .Final = COMPUTE_WRITE }, write) == std::vector<UsageChange>{
                                                                                                   { COMPUTE_WRITE, COMPUTE_WRITE },
                                                                                                   { COMPUTE_WRITE, COMPUTE_WRITE },
                                                                                               });
}

TEST_CASE("FrameGraph - Import states don't carry over into the next frame", "[framegraph][barriers][import]") {
    GraphFixture fixture;
    std::vector<ResourceBarrier> log;

    (void)fixture.Graph.Import("Import", LoggedResource{ &log }, { .Initial = SAMPLED, .Final = PRESENTED });
    fixture.Graph.Compile();
    REQUIRE(fixture.Graph.Execute(fixture.Frame));
    fixture.Frame.EndFrame();
    REQUIRE(1 == log.size());
    REQUIRE(1 == fixture.Frame.Lists(QueueType::Graphics).size());

    // The second frame doesn't import anything, so it must not record anything either.
    fixture.Graph.Reset();
    fixture.Frame.BeginFrame(1);
    fixture.Graph.Compile();
    REQUIRE(fixture.Graph.Execute(fixture.Frame));
    fixture.Frame.EndFrame();
    REQUIRE(1 == log.size());
    REQUIRE(fixture.Frame.Lists(QueueType::Graphics).empty());
}

TEST_CASE("FrameGraph - A resource is acquired with the usage its last pass declares", "[framegraph][barriers]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    struct PassData {
    public:
        MockTextureHandle Used;
        MockTextureHandle Unused;
    };

    // The second frame ends with another usage. This would show a value that is left over from the first frame.
    for (const ResourceUsage &last : { SAMPLED, COMPUTE_READ }) {
        MockTextureHandle used, unused;

        graph.AddPass<PassData>(
            "Create",
            [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Used = builder.Create<MockTexture>("Used", { 64, 64, "RGBA8" }, ATTACHMENT);
                data.Unused = builder.Create<MockTexture>("Unused", { 32, 32, "RGBA8" });
                used = data.Used;
                unused = data.Unused;
            },
            [](const PassData &, FrameGraphPassContext<Backend> &) {});

        graph.AddPass<PassData>(
            "Read",
            [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Used = builder.Read(used, last);
                data.Unused = builder.Read(unused);
                builder.MarkSideEffect();
            },
            [](const PassData &, FrameGraphPassContext<Backend> &) {});

        // This read has no usage. It makes the lifetime longer, but no barrier has to wait for it.
        graph.AddPass<PassData>(
            "ReadWithoutUsage",
            [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Used = builder.Read(used);
                builder.MarkSideEffect();
            },
            [](const PassData &, FrameGraphPassContext<Backend> &) {});

        graph.Compile();
        REQUIRE(graph.Execute(fixture.Frame));

        const TransientRequest usedRequest = graph.GetResource(used).Request;
        REQUIRE(usedRequest.Lifetime.FirstUse == 0);
        REQUIRE(usedRequest.Lifetime.LastUse == 2);
        REQUIRE(usedRequest.FinalUsage == last);

        const TransientRequest unusedRequest = graph.GetResource(unused).Request;
        REQUIRE(unusedRequest.Lifetime.FirstUse == 0);
        REQUIRE(unusedRequest.Lifetime.LastUse == 1);
        REQUIRE(unusedRequest.FinalUsage == ResourceUsage{});

        graph.Reset();
    }
}

// ===========================================================================================
// Transient aliasing
// ===========================================================================================

TEST_CASE("FrameGraph - Disjoint transient lifetimes share storage", "[framegraph][aliasing]") {
    AliasingGraphFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;
    MockAliasedTextureHandle first, second;

    struct StageData {
        MockAliasedTextureHandle Input;
        MockAliasedTextureHandle Output;
        PassProbe Probe;
    };

    struct SeedData {
        MockAliasedTextureHandle Output;
        PassProbe Probe;
    };

    // Each stage only needs the texture of the previous one, so a texture can use the memory of the one two stages
    // before it.
    graph.AddPass<SeedData>(
        "Stage0",
        [&first](FrameGraph<AliasingBackend>::Builder &builder, SeedData &data) {
            data.Output = builder.Create<MockAliasedTexture>("Stage0", MockTextureDescriptor{ 256, 256, "RGBA8" });
            first = data.Output;
        },
        [](const SeedData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.AddPass<StageData>(
        "Stage1",
        [&first, &second](FrameGraph<AliasingBackend>::Builder &builder, StageData &data) {
            data.Input = builder.Read(first);
            data.Output = builder.Create<MockAliasedTexture>("Stage1", MockTextureDescriptor{ 256, 256, "RGBA8" });
            second = data.Output;
        },
        [](const StageData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.AddPass<StageData>(
        "Stage2",
        [&second](FrameGraph<AliasingBackend>::Builder &builder, StageData &data) {
            data.Input = builder.Read(second);
            data.Output = builder.Create<MockAliasedTexture>("Stage2", MockTextureDescriptor{ 256, 256, "RGBA8" });
            builder.MarkSideEffect();
        },
        [](const StageData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.Compile();

    const FrameGraphAliasingReport &report = graph.GetAliasingReport();

    constexpr u64 TEXTURE_BYTES = 256ULL * 256ULL * 4ULL;

    REQUIRE(report.ResourceCount == 3);
    REQUIRE(report.UnaliasedBytes == 3 * TEXTURE_BYTES);

    // The texture of Stage0 isn't needed after Stage1, so the texture of Stage2 can use its memory. Two textures at
    // most exist at the same time.
    REQUIRE(report.PeakLiveBytes == 2 * TEXTURE_BYTES);
    REQUIRE(report.AliasedBytes == 2 * TEXTURE_BYTES);
    REQUIRE(report.SavedBytes() == TEXTURE_BYTES);
}

TEST_CASE("FrameGraph - Overlapping transients get separate storage", "[framegraph][aliasing]") {
    AliasingGraphFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;
    MockAliasedTextureHandle left, right;

    struct ProduceData {
        MockAliasedTextureHandle Output;
        PassProbe Probe;
    };

    struct MergeData {
        MockAliasedTextureHandle Left;
        MockAliasedTextureHandle Right;
        PassProbe Probe;
    };

    graph.AddPass<ProduceData>(
        "Left",
        [&left](FrameGraph<AliasingBackend>::Builder &builder, ProduceData &data) {
            data.Output = builder.Create<MockAliasedTexture>("Left", MockTextureDescriptor{ 128, 128, "RGBA8" });
            left = data.Output;
        },
        [](const ProduceData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.AddPass<ProduceData>(
        "Right",
        [&right](FrameGraph<AliasingBackend>::Builder &builder, ProduceData &data) {
            data.Output = builder.Create<MockAliasedTexture>("Right", MockTextureDescriptor{ 128, 128, "RGBA8" });
            right = data.Output;
        },
        [](const ProduceData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.AddPass<MergeData>(
        "Merge",
        [&left, &right](FrameGraph<AliasingBackend>::Builder &builder, MergeData &data) {
            data.Left = builder.Read(left);
            data.Right = builder.Read(right);
            builder.MarkSideEffect();
        },
        [](const MergeData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.Compile();

    // Both textures are needed at the merge, so they can't share memory.
    REQUIRE(graph.GetAliasingReport().ResourceCount == 2);
    REQUIRE(graph.GetAliasingReport().PeakLiveBytes == graph.GetAliasingReport().UnaliasedBytes);
    REQUIRE(graph.GetAliasingReport().SavedBytes() == 0);
}

TEST_CASE("FrameGraph - Small transients pack into the space a dead large one leaves", "[framegraph][aliasing]") {
    AliasingGraphFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;
    MockAliasedTextureHandle big, drained, left, right;

    struct BigData {
        MockAliasedTextureHandle Output;
        PassProbe Probe;
    };

    struct DrainData {
        MockAliasedTextureHandle Input;
        MockAliasedTextureHandle Output;
        PassProbe Probe;
    };

    struct FanData {
        MockAliasedTextureHandle Input;
        MockAliasedTextureHandle Left;
        MockAliasedTextureHandle Right;
        PassProbe Probe;
    };

    struct SinkData {
        MockAliasedTextureHandle Left;
        MockAliasedTextureHandle Right;
        PassProbe Probe;
    };

    graph.AddPass<BigData>(
        "Big",
        [&big](FrameGraph<AliasingBackend>::Builder &builder, BigData &data) {
            data.Output = builder.Create<MockAliasedTexture>("Big", MockTextureDescriptor{ 1024, 1024, "RGBA8" });
            big = data.Output;
        },
        [](const BigData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.AddPass<DrainData>(
        "Drain",
        [&big, &drained](FrameGraph<AliasingBackend>::Builder &builder, DrainData &data) {
            data.Input = builder.Read(big);
            data.Output = builder.Create<MockAliasedTexture>("Drained", MockTextureDescriptor{ 128, 128, "RGBA8" });
            drained = data.Output;
        },
        [](const DrainData &, FrameGraphPassContext<AliasingBackend> &) {});

    // Both of these textures are needed after the large one, so they must be placed in its memory and not next to it.
    graph.AddPass<FanData>(
        "Fan",
        [&drained, &left, &right](FrameGraph<AliasingBackend>::Builder &builder, FanData &data) {
            data.Input = builder.Read(drained);
            data.Left = builder.Create<MockAliasedTexture>("Left", MockTextureDescriptor{ 128, 128, "RGBA8" });
            data.Right = builder.Create<MockAliasedTexture>("Right", MockTextureDescriptor{ 128, 128, "RGBA8" });
            left = data.Left;
            right = data.Right;
        },
        [](const FanData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.AddPass<SinkData>(
        "Sink",
        [&left, &right](FrameGraph<AliasingBackend>::Builder &builder, SinkData &data) {
            data.Left = builder.Read(left);
            data.Right = builder.Read(right);
            builder.MarkSideEffect();
        },
        [](const SinkData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.Compile();

    const FrameGraphAliasingReport &report = graph.GetAliasingReport();

    constexpr u64 BIG_BYTES = 1024ULL * 1024ULL * 4ULL;
    constexpr u64 SMALL_BYTES = 128ULL * 128ULL * 4ULL;

    REQUIRE(report.ResourceCount == 4);
    REQUIRE(report.UnaliasedBytes == BIG_BYTES + 3 * SMALL_BYTES);

    // The most memory is needed while the large texture and the first small one exist. The two later ones must fit into
    // the memory of the large one, so they don't add anything.
    //
    // This only works if each resource gets its own offset. If whole regions were used again, the region of the large
    // texture could only hold one of the small ones, and the other one would need another region.
    REQUIRE(report.PeakLiveBytes == BIG_BYTES + SMALL_BYTES);
    REQUIRE(report.AliasedBytes == report.PeakLiveBytes);
    REQUIRE(report.SavedBytes() == 2 * SMALL_BYTES);
}

TEST_CASE("FrameGraph - Taking over aliased storage emits a discard", "[framegraph][aliasing][barriers]") {
    AliasingGraphFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;
    MockAliasedTextureHandle first, second;

    struct SeedData {
        MockAliasedTextureHandle Output;
        PassProbe Probe;
    };

    struct StageData {
        MockAliasedTextureHandle Input;
        MockAliasedTextureHandle Output;
        PassProbe Probe;
    };

    graph.AddPass<SeedData>(
        "Stage0",
        [&first](FrameGraph<AliasingBackend>::Builder &builder, SeedData &data) {
            data.Output = builder.Create<MockAliasedTexture>("Stage0", MockTextureDescriptor{ 256, 256, "RGBA8" }, ATTACHMENT);
            first = data.Output;
        },
        [](const SeedData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.AddPass<StageData>(
        "Stage1",
        [&first, &second](FrameGraph<AliasingBackend>::Builder &builder, StageData &data) {
            data.Input = builder.Read(first, SAMPLED);
            data.Output = builder.Create<MockAliasedTexture>("Stage1", MockTextureDescriptor{ 256, 256, "RGBA8" }, ATTACHMENT);
            second = data.Output;
        },
        [](const StageData &, FrameGraphPassContext<AliasingBackend> &) {});

    // The texture of Stage0 isn't needed anymore, so the texture of Stage2 gets its memory.
    graph.AddPass<StageData>(
        "Stage2",
        [&second](FrameGraph<AliasingBackend>::Builder &builder, StageData &data) {
            data.Input = builder.Read(second, SAMPLED);
            data.Output = builder.Create<MockAliasedTexture>("Stage2", MockTextureDescriptor{ 256, 256, "RGBA8" }, ATTACHMENT);
            builder.MarkSideEffect();
        },
        [](const StageData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(fixture.BarrierBatches().size() == 3);

    // Nothing used the memory of the textures of Stage0 and Stage1 before, so there is nothing to discard.
    REQUIRE(fixture.BarrierBatches()[0] == "Batch(1):" + Transition(0, ImageLayout::Undefined, ImageLayout::ColorAttachment));
    REQUIRE(fixture.BarrierBatches()[1] ==
            "Batch(2):" + Transition(0, ImageLayout::ColorAttachment, ImageLayout::ShaderReadOnly) +
                Transition(1, ImageLayout::Undefined, ImageLayout::ColorAttachment));

    // The texture of Stage2 gets the memory of entry 0. Its first use must discard the old contents, and must wait for
    // the last use of entry 0. That is the read in Stage1 (SAMPLED), and not the write in Stage0 (ATTACHMENT).
    REQUIRE(fixture.BarrierBatches()[2] ==
            "Batch(2):" + Transition(1, ImageLayout::ColorAttachment, ImageLayout::ShaderReadOnly) +
                Transition(2, ImageLayout::Undefined, ImageLayout::ColorAttachment) + Discard(SAMPLED.Stages));
}

TEST_CASE("FrameGraph - The first declared use of aliased storage waits for its last owner", "[framegraph][aliasing][barriers]") {
    AliasingGraphFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;
    MockAliasedTextureHandle first, second;

    struct PassData {
        MockAliasedTextureHandle Texture;
    };

    const auto body = [](const PassData &, FrameGraphPassContext<AliasingBackend> &) {};

    graph.AddPass<PassData>(
        "Draw first",
        [&first](FrameGraph<AliasingBackend>::Builder &builder, PassData &data) {
            data.Texture = builder.Create<MockAliasedTexture>("First", MockTextureDescriptor{ 256, 256, "RGBA8" }, ATTACHMENT);
            first = data.Texture;
        },
        body);

    graph.AddPass<PassData>(
        "Sample first",
        [&first](FrameGraph<AliasingBackend>::Builder &builder, PassData &data) {
            data.Texture = builder.Read(first, SAMPLED);
            builder.MarkSideEffect();
        },
        body);

    // This texture gets the memory of the first one, but its pass doesn't declare a usage.
    graph.AddPass<PassData>(
        "Create second",
        [&second](FrameGraph<AliasingBackend>::Builder &builder, PassData &data) {
            data.Texture = builder.Create<MockAliasedTexture>("Second", MockTextureDescriptor{ 256, 256, "RGBA8" });
            second = data.Texture;
        },
        body);

    graph.AddPass<PassData>(
        "Draw second",
        [&second](FrameGraph<AliasingBackend>::Builder &builder, PassData &data) {
            data.Texture = builder.Write(second, ATTACHMENT);
            builder.MarkSideEffect();
        },
        body);

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(graph.GetAliasingReport().BlockCount == 1);

    REQUIRE(fixture.BarrierBatches().size() == 3);
    REQUIRE(fixture.BarrierBatches()[0] == "Batch(1):" + Transition(0, ImageLayout::Undefined, ImageLayout::ColorAttachment));
    REQUIRE(fixture.BarrierBatches()[1] == "Batch(1):" + Transition(0, ImageLayout::ColorAttachment, ImageLayout::ShaderReadOnly));
    REQUIRE(fixture.BarrierBatches()[2] == "Batch(1):" + Transition(1, ImageLayout::Undefined, ImageLayout::ColorAttachment) + Discard(SAMPLED.Stages));
}

TEST_CASE("FrameGraph - The plan's offsets reach the backend at acquire time", "[framegraph][aliasing]") {
    // This backend can place two resources in the same memory. Only such a backend (`kHasMemoryAliasing`) gets a plan,
    // because no other one could use the offsets.
    AliasingGraphFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;
    MockAliasedTextureHandle first, second, third;

    struct SeedData {
        MockAliasedTextureHandle Output;
        PassProbe Probe;
    };

    struct StageData {
        MockAliasedTextureHandle Input;
        MockAliasedTextureHandle Output;
        PassProbe Probe;
    };

    // The same chain as in the test for sharing above. Each stage only needs the texture of the previous one.
    graph.AddPass<SeedData>(
        "Stage0",
        [&first](FrameGraph<AliasingBackend>::Builder &builder, SeedData &data) {
            data.Output = builder.Create<MockAliasedTexture>("Stage0", MockTextureDescriptor{ 256, 256, "RGBA8" });
            first = data.Output;
        },
        [](const SeedData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.AddPass<StageData>(
        "Stage1",
        [&first, &second](FrameGraph<AliasingBackend>::Builder &builder, StageData &data) {
            data.Input = builder.Read(first);
            data.Output = builder.Create<MockAliasedTexture>("Stage1", MockTextureDescriptor{ 256, 256, "RGBA8" });
            second = data.Output;
        },
        [](const StageData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.AddPass<StageData>(
        "Stage2",
        [&second, &third](FrameGraph<AliasingBackend>::Builder &builder, StageData &data) {
            data.Input = builder.Read(second);
            data.Output = builder.Create<MockAliasedTexture>("Stage2", MockTextureDescriptor{ 256, 256, "RGBA8" });
            third = data.Output;
            builder.MarkSideEffect();
        },
        [](const StageData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    constexpr u64 TEXTURE_BYTES = 256ULL * 256ULL * 4ULL;

    // The texture of Stage0 isn't needed anymore when Stage2 runs, so the two share their memory. The texture of Stage1
    // overlaps with both, so it is placed behind them. Checking the offsets proves that the plan really reaches the
    // resource type, which the totals alone wouldn't.
    REQUIRE(graph.GetResource(first).Placement.IsAliased);
    REQUIRE(graph.GetResource(first).Placement.Offset == 0);
    REQUIRE(graph.GetResource(second).Placement.Offset == TEXTURE_BYTES);
    REQUIRE(graph.GetResource(third).Placement.Offset == 0);

    REQUIRE(graph.GetAliasingReport().AliasedBytes == 2 * TEXTURE_BYTES);
}

TEST_CASE("FrameGraph - A backend without memory aliasing is never handed a placement", "[framegraph][aliasing]") {
    // The same graph with a backend that can't place two resources in the same memory. There must be no plan, and no
    // resource type may receive an offset. With such a backend, only TransientPool uses whole images and buffers again.
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    MockPlacedTextureHandle first, second;

    struct SeedData {
        MockPlacedTextureHandle Output;
        PassProbe Probe;
    };

    struct StageData {
        MockPlacedTextureHandle Input;
        MockPlacedTextureHandle Output;
        PassProbe Probe;
    };

    graph.AddPass<SeedData>(
        "Stage0",
        [&first](FrameGraph<Backend>::Builder &builder, SeedData &data) {
            data.Output = builder.Create<MockPlacedTexture>("Stage0", MockTextureDescriptor{ 256, 256, "RGBA8" });
            first = data.Output;
        },
        [](const SeedData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<StageData>(
        "Stage1",
        [&first, &second](FrameGraph<Backend>::Builder &builder, StageData &data) {
            data.Input = builder.Read(first);
            data.Output = builder.Create<MockPlacedTexture>("Stage1", MockTextureDescriptor{ 256, 256, "RGBA8" });
            second = data.Output;
            builder.MarkSideEffect();
        },
        [](const StageData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE_FALSE(graph.GetResource(first).Placement.IsAliased);
    REQUIRE_FALSE(graph.GetResource(second).Placement.IsAliased);

    // Both textures report their size. There must still be no plan, because this backend couldn't use it.
    REQUIRE(graph.GetAliasingReport().ResourceCount == 0);
    REQUIRE(graph.GetAliasingReport().UnaliasedBytes == 0);
}

TEST_CASE("FrameGraph - Imported resources are handed an unplaced placement", "[framegraph][aliasing]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    struct PassData {
        MockPlacedTextureHandle Target;
        PassProbe Probe;
    };

    const MockPlacedTextureHandle imported = graph.Import("Backbuffer", MockPlacedTexture{}, {});

    graph.AddPass<PassData>(
        "Draw",
        [imported](FrameGraph<Backend>::Builder &builder, PassData &data) { data.Target = builder.Write(imported); },
        [](const PassData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    // The graph doesn't create imported resources, so they must not be part of the plan.
    REQUIRE_FALSE(graph.GetResource(imported).Acquired);
    REQUIRE_FALSE(graph.GetResource(imported).Placement.IsAliased);
}

TEST_CASE("FrameGraph - Backends without memory requirements stay out of the plan", "[framegraph][aliasing]") {
    AliasingGraphFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;

    struct PassData {
        MockAliasedBufferHandle Buffer;
        PassProbe Probe;
    };

    graph.AddPass<PassData>(
        "BufferPass",
        [](FrameGraph<AliasingBackend>::Builder &builder, PassData &data) {
            data.Buffer = builder.Create<MockAliasedBuffer>("Buffer", size_t{ 4096 });
            builder.MarkSideEffect();
        },
        [](const PassData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.Compile();

    REQUIRE(graph.GetAliasingReport().ResourceCount == 0);
    REQUIRE(graph.GetAliasingReport().UnaliasedBytes == 0);
}

// ===========================================================================================
// Compile / Execute / RecordParallel
// ===========================================================================================

namespace {

    /** @brief A resource whose descriptor contains the allowed memory types, so that a test can create two resources
     * that can't use the same memory. */
    struct TypedResource final {
    public:
        struct Descriptor final {
        public:
            u64 Size = 0;
            u32 MemoryTypeBits = std::numeric_limits<u32>::max();
        };

        void Acquire(const Descriptor &, const TransientRequest &, const FrameGraphContext<AliasingBackend> &) {
        }

        [[nodiscard]] ResourceMemoryRequirements GetMemoryRequirements(const Descriptor &descriptor, const Device<AliasingBackend> &device) const {
            (void)device;

            return ResourceMemoryRequirements{ .Size = descriptor.Size, .Alignment = 256, .MemoryTypeBits = descriptor.MemoryTypeBits };
        }
    };

    using TypedHandle = FrameGraphHandle<TypedResource>;

    /** @brief Declares two transient resources whose lifetimes don't overlap, and returns the plan for them.
     *
     * Each resource is created and used by a single pass. The passes don't depend on each other, so they run in the
     * order in which they are declared.
     * @param first The descriptor of the first resource.
     * @param second The descriptor of the second resource. */
    [[nodiscard]] FrameGraphAliasingReport
    PlanTwoDisjoint(AliasingGraphFixture &fixture, const TypedResource::Descriptor &first, const TypedResource::Descriptor &second) {
        FrameGraph<AliasingBackend> &graph = fixture.Graph;

        struct PassData {
        public:
            TypedHandle Resource;
        };

        graph.AddPass<PassData>(
            "First",
            [&first](FrameGraph<AliasingBackend>::Builder &builder, PassData &data) {
                data.Resource = builder.Create<TypedResource>("First", first);
                builder.MarkSideEffect();
            },
            [](const PassData &, FrameGraphPassContext<AliasingBackend> &) {});

        graph.AddPass<PassData>(
            "Second",
            [&second](FrameGraph<AliasingBackend>::Builder &builder, PassData &data) {
                data.Resource = builder.Create<TypedResource>("Second", second);
                builder.MarkSideEffect();
            },
            [](const PassData &, FrameGraphPassContext<AliasingBackend> &) {});

        graph.Compile();

        return graph.GetAliasingReport();
    }

} // namespace

TEST_CASE("FrameGraph - Disjoint transients sharing a memory type share bytes", "[framegraph][aliasing]") {
    AliasingGraphFixture fixture;

    constexpr u32 DEVICE_LOCAL = 0b0001;

    const FrameGraphAliasingReport report =
        PlanTwoDisjoint(fixture, { .Size = 4096, .MemoryTypeBits = DEVICE_LOCAL }, { .Size = 4096, .MemoryTypeBits = DEVICE_LOCAL });

    // Both resources share one block.
    REQUIRE(report.BlockCount == 1);
    REQUIRE(report.UnaliasedBytes == 8192);
    REQUIRE(report.AliasedBytes == 4096);
    REQUIRE(report.PeakLiveBytes == 4096);
}

TEST_CASE("FrameGraph - Transients needing different memory types never share bytes", "[framegraph][aliasing]") {
    AliasingGraphFixture fixture;

    constexpr u32 DEVICE_LOCAL = 0b0001;
    constexpr u32 HOST_VISIBLE = 0b0010;

    // The sizes and the lifetimes are the same as above, and only the memory types differ. Each allocation uses a
    // single memory type, so these two can never share memory, even though their lifetimes don't overlap. Otherwise, a
    // readback buffer could end up in memory that the CPU can't access.
    const FrameGraphAliasingReport report =
        PlanTwoDisjoint(fixture, { .Size = 4096, .MemoryTypeBits = DEVICE_LOCAL }, { .Size = 4096, .MemoryTypeBits = HOST_VISIBLE });

    REQUIRE(report.BlockCount == 2);
    REQUIRE(report.UnaliasedBytes == 8192);
    REQUIRE(report.AliasedBytes == 8192);

    // Each of the two blocks contains one resource, so both sizes count.
    REQUIRE(report.PeakLiveBytes == 8192);
}

TEST_CASE("FrameGraph - Reset carries no derived state into the next frame", "[framegraph]") {
    AliasingGraphFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;
    i32 executed = 0;

    struct ProduceData {
        MockAliasedTextureHandle Output;
        PassProbe Probe;
    };

    struct ConsumeData {
        MockAliasedTextureHandle Input;
        PassProbe Probe;
    };

    // Compile stores reference counts, an execution order and a memory plan, and some of that is stored in the nodes.
    // Reset must clear all of it. If it forgot something, the second frame would be different from the first one.
    const auto buildFrame = [&executed, &fixture](FrameGraph<AliasingBackend> &g) {
        MockAliasedTextureHandle texture;

        g.AddPass<ProduceData>(
            "Produce",
            [&](FrameGraph<AliasingBackend>::Builder &builder, ProduceData &data) {
                data.Output = builder.Create<MockAliasedTexture>("Resource", MockTextureDescriptor{ 64, 64, "RGBA8" });
                texture = data.Output;
                data.Probe.Counter = &executed;
            },
            &RunProbe<ProduceData, AliasingBackend>);

        g.AddPass<ConsumeData>(
            "Consume",
            [&](FrameGraph<AliasingBackend>::Builder &builder, ConsumeData &data) {
                data.Input = builder.Read(texture);
                builder.MarkSideEffect();
                data.Probe.Counter = &executed;
            },
            &RunProbe<ConsumeData, AliasingBackend>);

        g.Compile();
    };

    buildFrame(graph);
    const std::vector<u32> firstOrder(graph.GetExecutionOrder().begin(), graph.GetExecutionOrder().end());
    const FrameGraphAliasingReport firstReport = graph.GetAliasingReport();

    REQUIRE(firstReport.ResourceCount == 1);

    REQUIRE(graph.Execute(fixture.Frame));
    REQUIRE(executed == 2);

    graph.Reset();
    buildFrame(graph);

    const std::vector<u32> secondOrder(graph.GetExecutionOrder().begin(), graph.GetExecutionOrder().end());

    REQUIRE(firstOrder == secondOrder);
    REQUIRE(graph.GetAliasingReport().AliasedBytes == firstReport.AliasedBytes);
    REQUIRE(graph.GetAliasingReport().UnaliasedBytes == firstReport.UnaliasedBytes);

    REQUIRE(graph.Execute(fixture.Frame));
    REQUIRE(executed == 4);
}

TEST_CASE("FrameGraph - Execute acquires everything and runs every pass", "[framegraph][record]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    std::vector<std::string> executionOrder;
    MockTextureHandle texture;

    struct ProduceData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct ConsumeData {
        MockTextureHandle Input;
        PassProbe Probe;
    };

    graph.AddPass<ProduceData>(
        "Produce",
        [&](FrameGraph<Backend>::Builder &builder, ProduceData &data) {
            data.Output = builder.Create<MockTexture>("Recorded", MockTextureDescriptor{ 64, 64, "RGBA8" });
            texture = data.Output;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "Produce";
        },
        [](const ProduceData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.AddPass<ConsumeData>(
        "Consume",
        [&](FrameGraph<Backend>::Builder &builder, ConsumeData &data) {
            data.Input = builder.Read(texture);
            builder.MarkSideEffect();
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "Consume";
        },
        [](const ConsumeData &data, FrameGraphPassContext<Backend> &) { data.Probe.Order->push_back(data.Probe.Label); });

    graph.Compile();

    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(executionOrder == std::vector<std::string>{ "Produce", "Consume" });

    REQUIRE(fixture.Acquisitions() == std::vector<std::string>{ "Acquire:64x64" });
}

TEST_CASE("FrameGraph - Parallel recording runs every pass exactly once", "[framegraph][record]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    std::atomic<i32> executed{ 0 };
    std::vector<MockTextureHandle> outputs;

    struct ProduceData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct PresentData {
        PassProbe Probe;
    };

    constexpr i32 PASS_COUNT = 16;
    outputs.resize(PASS_COUNT);

    for (i32 i = 0; i < PASS_COUNT; ++i) {
        graph.AddPass<ProduceData>(
            "Produce",
            [&](FrameGraph<Backend>::Builder &builder, ProduceData &data) {
                data.Output = builder.Create<MockTexture>("Parallel", MockTextureDescriptor{ 32, 32, "RGBA8" });
                outputs[static_cast<size_t>(i)] = data.Output;
            data.Probe.AtomicCounter = &executed;
        },
            [](const ProduceData &data, FrameGraphPassContext<Backend> &) { data.Probe.AtomicCounter->fetch_add(1, std::memory_order_relaxed); });
    }

    graph.AddPass<PresentData>(
        "Present",
        [&](FrameGraph<Backend>::Builder &builder, PresentData &data) {
            for (const MockTextureHandle handle : outputs) {
                (void)builder.Read(handle);
            }

            builder.MarkSideEffect();
            data.Probe.AtomicCounter = &executed;
        },
        [](const PresentData &data, FrameGraphPassContext<Backend> &) { data.Probe.AtomicCounter->fetch_add(1, std::memory_order_relaxed); });

    graph.Compile();

    REQUIRE(graph.RecordParallel(fixture.Frame));

    REQUIRE(executed.load() == PASS_COUNT + 1);
}

// ===========================================================================================
// Cross-frame reuse
// ===========================================================================================

TEST_CASE("FrameGraph - Reset returns the graph to empty and keeps capacity", "[framegraph][reset]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    struct PassData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    const auto buildFrame = [&graph](i32 &counter) {
        graph.AddPass<PassData>(
            "Frame",
            [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Output = builder.Create<MockTexture>("FrameTarget", MockTextureDescriptor{ 64, 64, "RGBA8" });
                builder.MarkSideEffect();
            data.Probe.Counter = &counter;
        },
            [](const PassData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });
    };

    i32 firstFrame = 0;
    buildFrame(firstFrame);
    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(firstFrame == 1);
    REQUIRE(graph.GetPassCount() == 1);

    graph.Reset();

    REQUIRE(graph.GetPassCount() == 0);
    REQUIRE(graph.GetResourceVersionCount() == 0);
    REQUIRE(graph.GetExecutionOrder().empty());
    REQUIRE(graph.GetFrameArena().Used() == 0);

    i32 secondFrame = 0;
    buildFrame(secondFrame);
    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(secondFrame == 1);
    REQUIRE(graph.GetPassCount() == 1);
}

TEST_CASE("FrameGraph - Steady state is allocation-free", "[framegraph][reset][alloc]") {
    // The descriptors don't allocate memory, and the lambdas only capture references. Any allocation must therefore
    // come from the graph itself. The command list of this backend does nothing.
    using Backend = RendererTests::MockParallelBackend;
    using MockPodTexture = MockPodTextureFor<Backend>;
    using MockPodHandle = FrameGraphHandle<MockPodTexture>;

    GraphFixtureFor<Backend> fixture{ FrameGraphConfig{ .ExpectedPasses = 32, .ExpectedResources = 64, .InitialArenaBytes = 32 * 1024 } };
    FrameGraph<Backend> &graph = fixture.Graph;
    i32 executed = 0;

    struct ProduceData {
        MockPodHandle Output;
        PassProbe Probe;
    };

    struct ConsumeData {
        MockPodHandle Input;
        MockPodHandle Output;
        PassProbe Probe;
    };

    const auto buildFrame = [&graph, &executed] {
        MockPodHandle previous;

        graph.AddPass<ProduceData>(
            "Seed",
            [&](FrameGraph<Backend>::Builder &builder, ProduceData &data) {
                data.Output = builder.Create<MockPodTexture>("Seed", MockPodTexture::Descriptor{ 64, 64 });
                previous = data.Output;
            data.Probe.Counter = &executed;
        },
            [](const ProduceData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });

        for (i32 stage = 0; stage < 20; ++stage) {
            graph.AddPass<ConsumeData>(
                "Stage",
                [&](FrameGraph<Backend>::Builder &builder, ConsumeData &data) {
                    data.Input = builder.Read(previous);
                    data.Output = builder.Create<MockPodTexture>("Stage", MockPodTexture::Descriptor{ 64, 64 });
                    previous = data.Output;
            data.Probe.Counter = &executed;
        },
                [](const ConsumeData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });
        }

        graph.AddPass<ConsumeData>(
            "Present",
            [&](FrameGraph<Backend>::Builder &builder, ConsumeData &data) {
                data.Input = builder.Read(previous);
                builder.MarkSideEffect();
            data.Probe.Counter = &executed;
        },
            [](const ConsumeData &data, FrameGraphPassContext<Backend> &) { ++*data.Probe.Counter; });
    };

    const auto runFrame = [&] {
        buildFrame();
        graph.Compile();
        REQUIRE(graph.Execute(fixture.Frame));
        graph.Reset();
    };

    // Run a few frames first, so that the arrays and the arena don't have to grow anymore.
    runFrame();
    runFrame();

    const i64 heapBefore = MemoryTracker::TotalAllocated(MemoryTag::Rendering);
    const i64 reservedBefore = MemoryTracker::PoolReservedBytes(MemoryTag::Rendering);
    const size_t chunksBefore = graph.GetFrameArena().ChunkCount();

    runFrame();
    runFrame();
    runFrame();

    REQUIRE(executed == 22 * 5);

    // This is the most important check: the arrays of the graph must not allocate heap memory, and the arena must not
    // reserve any more chunks.
    REQUIRE(MemoryTracker::TotalAllocated(MemoryTag::Rendering) == heapBefore);
    REQUIRE(MemoryTracker::PoolReservedBytes(MemoryTag::Rendering) == reservedBefore);
    REQUIRE(graph.GetFrameArena().ChunkCount() == chunksBefore);
}

// ===========================================================================================
// Tooling
// ===========================================================================================

TEST_CASE("FrameGraph - DOT dump describes the compiled graph", "[framegraph][tooling]") {
    GraphFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    MockTextureHandle texture;

    struct ProduceData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    struct ConsumeData {
        MockTextureHandle Input;
        PassProbe Probe;
    };

    struct DeadData {
        MockTextureHandle Output;
        PassProbe Probe;
    };

    graph.AddPass<ProduceData>(
        "Producer",
        [&texture](FrameGraph<Backend>::Builder &builder, ProduceData &data) {
            data.Output = builder.Create<MockTexture>("Target", MockTextureDescriptor{ 64, 64, "RGBA8" });
            texture = data.Output;
        },
        [](const ProduceData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<ConsumeData>(
        "Consumer",
        [&texture](FrameGraph<Backend>::Builder &builder, ConsumeData &data) {
            data.Input = builder.Read(texture);
            builder.MarkSideEffect();
        },
        [](const ConsumeData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<DeadData>(
        "DeadPass",
        [](FrameGraph<Backend>::Builder &builder, DeadData &data) { data.Output = builder.Create<MockTexture>("Dead", MockTextureDescriptor{ 8, 8, "RGBA8" }); },
        [](const DeadData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();

    const std::string dot = graph.ToDot();

    REQUIRE(dot.starts_with("digraph FrameGraph {"));
    REQUIRE(dot.ends_with("}\n"));
    REQUIRE(dot.find("Producer") != std::string::npos);
    REQUIRE(dot.find("Target") != std::string::npos);
    REQUIRE(dot.find("label=\"create\"") != std::string::npos);
    REQUIRE(dot.find("label=\"read\"") != std::string::npos);

    // The output must contain the culled passes and mark them as culled.
    REQUIRE(dot.find("(culled)") != std::string::npos);
}

// ===========================================================================================
// Blackboard
// ===========================================================================================

TEST_CASE("FrameGraphBlackboard - Store and retrieve data", "[framegraph][blackboard]") {
    FrameGraphBlackboard blackboard;

    struct TestData {
        i32 Value = 42;
        std::string Name = "test";
        PassProbe Probe;
    };

    SECTION("Set and Get") {
        auto &data = blackboard.Set<TestData>();
        REQUIRE(data.Value == 42);
        REQUIRE(data.Name == "test");

        auto &retrieved = blackboard.Get<TestData>();
        REQUIRE(retrieved.Value == 42);
        REQUIRE(retrieved.Name == "test");
        REQUIRE(&retrieved == &data);
    }

    SECTION("Contains check") {
        REQUIRE_FALSE(blackboard.Contains<TestData>());
        blackboard.Set<TestData>();
        REQUIRE(blackboard.Contains<TestData>());
    }

    SECTION("TryGet with missing data") {
        REQUIRE(blackboard.TryGet<TestData>() == nullptr);

        blackboard.Set<TestData>();
        const TestData *pointer = blackboard.TryGet<TestData>();

        REQUIRE(pointer != nullptr);
        REQUIRE(pointer->Value == 42);
    }

    SECTION("Clear destroys entries and can be refilled") {
        blackboard.Set<TestData>().Value = 7;
        REQUIRE(blackboard.Size() == 1);

        blackboard.Clear();

        REQUIRE(blackboard.Size() == 0);
        REQUIRE_FALSE(blackboard.Contains<TestData>());
        REQUIRE(blackboard.Set<TestData>().Value == 42);
    }
}

TEST_CASE("FrameGraphBlackboard - Multiple types", "[framegraph][blackboard]") {
    FrameGraphBlackboard blackboard;

    struct TypeA {
        i32 X = 10;
    };

    struct TypeB {
        f32 Y = 3.14f;
    };

    blackboard.Set<TypeA>();
    blackboard.Set<TypeB>();

    REQUIRE(blackboard.Contains<TypeA>());
    REQUIRE(blackboard.Contains<TypeB>());
    REQUIRE(blackboard.Get<TypeA>().X == 10);
    REQUIRE(blackboard.Get<TypeB>().Y == 3.14f);
    REQUIRE(blackboard.Size() == 2);
}

TEST_CASE("FrameGraphBlackboard - Entries survive growth past the initial arena", "[framegraph][blackboard]") {
    // The references that Set returns must stay valid when the blackboard grows. This is why its arena consists of
    // chunks and never moves its contents.
    FrameGraphBlackboard blackboard{ 64 };

    struct Big {
        std::array<u64, 32> Padding{};
        i32 Marker = 0;
    };

    struct Other {
        i32 Marker = 0;
    };

    Big &first = blackboard.Set<Big>();
    first.Marker = 1234;

    auto &second = blackboard.Set<Other>();
    second.Marker = 5678;

    REQUIRE(blackboard.Get<Big>().Marker == 1234);
    REQUIRE(blackboard.Get<Other>().Marker == 5678);
    REQUIRE(&blackboard.Get<Big>() == &first);
}

// ===========================================================================================
// Full pipeline
// ===========================================================================================

TEST_CASE("FrameGraph - Complex deferred rendering pipeline", "[framegraph]") {
    AliasingGraphFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;
    std::vector<std::string> executionOrder;

    constexpr bool ENABLE_SSAO = true;
    constexpr bool ENABLE_BLOOM = true;

    MockAliasedTextureHandle dirShadowMap, spot1ShadowMap;
    MockAliasedTextureHandle gbufferAlbedo, gbufferNormal, gbufferDepth, gbufferMaterial;
    MockAliasedTextureHandle ssaoTexture, ssaoBlurred;
    MockAliasedTextureHandle sceneColor, sceneDepth;
    MockAliasedTextureHandle bloomDown1, bloomDown2, bloomDown3, bloomUp1, bloomUp2;
    MockAliasedTextureHandle toneMappedColor, gradedColor, finalColor;

    struct ShadowMapData {
        MockAliasedTextureHandle ShadowMap;
        PassProbe Probe;
    };

    graph.AddPass<ShadowMapData>(
        "DirectionalShadowMap",
        [&](FrameGraph<AliasingBackend>::Builder &builder, ShadowMapData &data) {
            data.ShadowMap = builder.Create<MockAliasedTexture>("DirShadowMap", MockTextureDescriptor{ 2048, 2048, "D32" });
            dirShadowMap = data.ShadowMap;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "DirectionalShadowMap";
        },
        &RunProbe<ShadowMapData, AliasingBackend>);

    graph.AddPass<ShadowMapData>(
        "SpotLight1ShadowMap",
        [&](FrameGraph<AliasingBackend>::Builder &builder, ShadowMapData &data) {
            data.ShadowMap = builder.Create<MockAliasedTexture>("Spot1ShadowMap", MockTextureDescriptor{ 1024, 1024, "D32" });
            spot1ShadowMap = data.ShadowMap;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "SpotLight1ShadowMap";
        },
        &RunProbe<ShadowMapData, AliasingBackend>);

    // Nothing reads the textures of these passes, so they must be culled.
    graph.AddPass<ShadowMapData>(
        "SpotLight2ShadowMap",
        [&](FrameGraph<AliasingBackend>::Builder &builder, ShadowMapData &data) {
            data.ShadowMap = builder.Create<MockAliasedTexture>("Spot2ShadowMap", MockTextureDescriptor{ 1024, 1024, "D32" });
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "SpotLight2ShadowMap";
        },
        &RunProbe<ShadowMapData, AliasingBackend>);

    graph.AddPass<ShadowMapData>(
        "PointLightShadowMap",
        [&](FrameGraph<AliasingBackend>::Builder &builder, ShadowMapData &data) {
            data.ShadowMap = builder.Create<MockAliasedTexture>("PointShadowMap", MockTextureDescriptor{ 512, 512, "D32" });
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "PointLightShadowMap";
        },
        &RunProbe<ShadowMapData, AliasingBackend>);

    struct GBufferData {
        MockAliasedTextureHandle Albedo, Normal, Depth, Material;
        PassProbe Probe;
    };

    graph.AddPass<GBufferData>(
        "GBufferPass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, GBufferData &data) {
            data.Albedo = builder.Create<MockAliasedTexture>("GBufferAlbedo", MockTextureDescriptor{ 1920, 1080, "RGBA8" });
            data.Normal = builder.Create<MockAliasedTexture>("GBufferNormal", MockTextureDescriptor{ 1920, 1080, "RGBA16F" });
            data.Depth = builder.Create<MockAliasedTexture>("GBufferDepth", MockTextureDescriptor{ 1920, 1080, "D32" });
            data.Material = builder.Create<MockAliasedTexture>("GBufferMaterial", MockTextureDescriptor{ 1920, 1080, "RGBA8" });

            gbufferAlbedo = data.Albedo;
            gbufferNormal = data.Normal;
            gbufferDepth = data.Depth;
            gbufferMaterial = data.Material;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "GBufferPass";
        },
        &RunProbe<GBufferData, AliasingBackend>);

    struct SSAOData {
        MockAliasedTextureHandle DepthIn, NormalIn, Output;
        PassProbe Probe;
    };

    if constexpr (ENABLE_SSAO) {
        graph.AddPass<SSAOData>(
            "SSAOPass",
            [&](FrameGraph<AliasingBackend>::Builder &builder, SSAOData &data) {
                data.DepthIn = builder.Read(gbufferDepth);
                data.NormalIn = builder.Read(gbufferNormal);
                data.Output = builder.Create<MockAliasedTexture>("SSAO", MockTextureDescriptor{ 1920, 1080, "R8" });
                ssaoTexture = data.Output;
                data.Probe.Order = &executionOrder;
                data.Probe.Label = "SSAOPass";
            },
            &RunProbe<SSAOData, AliasingBackend>);

        graph.AddPass<SSAOData>(
            "SSAOBlurPass",
            [&](FrameGraph<AliasingBackend>::Builder &builder, SSAOData &data) {
                data.DepthIn = builder.Read(ssaoTexture);
                data.Output = builder.Create<MockAliasedTexture>("SSAOBlurred", MockTextureDescriptor{ 1920, 1080, "R8" });
                ssaoBlurred = data.Output;
                data.Probe.Order = &executionOrder;
                data.Probe.Label = "SSAOBlurPass";
            },
            &RunProbe<SSAOData, AliasingBackend>);
    }

    struct LightingData {
        MockAliasedTextureHandle AlbedoIn, NormalIn, DepthIn, MaterialIn;
        MockAliasedTextureHandle DirShadowIn, Spot1ShadowIn, SsaoIn;
        MockAliasedTextureHandle ColorOut, DepthOut;
        PassProbe Probe;
    };

    graph.AddPass<LightingData>(
        "LightingPass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, LightingData &data) {
            data.AlbedoIn = builder.Read(gbufferAlbedo);
            data.NormalIn = builder.Read(gbufferNormal);
            data.DepthIn = builder.Read(gbufferDepth);
            data.MaterialIn = builder.Read(gbufferMaterial);
            data.DirShadowIn = builder.Read(dirShadowMap);
            data.Spot1ShadowIn = builder.Read(spot1ShadowMap);

            if constexpr (ENABLE_SSAO) {
                data.SsaoIn = builder.Read(ssaoBlurred);
            }

            data.ColorOut = builder.Create<MockAliasedTexture>("SceneColor", MockTextureDescriptor{ 1920, 1080, "RGBA16F" });
            data.DepthOut = builder.Create<MockAliasedTexture>("SceneDepth", MockTextureDescriptor{ 1920, 1080, "D32" });

            sceneColor = data.ColorOut;
            sceneDepth = data.DepthOut;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "LightingPass";
        },
        &RunProbe<LightingData, AliasingBackend>);

    struct SkyData {
        MockAliasedTextureHandle DepthIn, ColorInOut;
        PassProbe Probe;
    };

    graph.AddPass<SkyData>(
        "SkyPass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, SkyData &data) {
            data.DepthIn = builder.Read(sceneDepth);
            data.ColorInOut = builder.Write(sceneColor);
            sceneColor = data.ColorInOut;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "SkyPass";
        },
        &RunProbe<SkyData, AliasingBackend>);

    graph.AddPass<SkyData>(
        "TransparentPass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, SkyData &data) {
            data.DepthIn = builder.Read(sceneDepth);
            data.ColorInOut = builder.Write(sceneColor);
            sceneColor = data.ColorInOut;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "TransparentPass";
        },
        &RunProbe<SkyData, AliasingBackend>);

    struct BloomData {
        MockAliasedTextureHandle Input, Output;
        PassProbe Probe;
    };

    if constexpr (ENABLE_BLOOM) {
        graph.AddPass<BloomData>(
            "BloomDownsample1",
            [&](FrameGraph<AliasingBackend>::Builder &builder, BloomData &data) {
                data.Input = builder.Read(sceneColor);
                data.Output = builder.Create<MockAliasedTexture>("BloomDown1", MockTextureDescriptor{ 960, 540, "RGBA16F" });
                bloomDown1 = data.Output;
                data.Probe.Order = &executionOrder;
                data.Probe.Label = "BloomDownsample1";
            },
            &RunProbe<BloomData, AliasingBackend>);

        graph.AddPass<BloomData>(
            "BloomDownsample2",
            [&](FrameGraph<AliasingBackend>::Builder &builder, BloomData &data) {
                data.Input = builder.Read(bloomDown1);
                data.Output = builder.Create<MockAliasedTexture>("BloomDown2", MockTextureDescriptor{ 480, 270, "RGBA16F" });
                bloomDown2 = data.Output;
                data.Probe.Order = &executionOrder;
                data.Probe.Label = "BloomDownsample2";
            },
            &RunProbe<BloomData, AliasingBackend>);

        graph.AddPass<BloomData>(
            "BloomDownsample3",
            [&](FrameGraph<AliasingBackend>::Builder &builder, BloomData &data) {
                data.Input = builder.Read(bloomDown2);
                data.Output = builder.Create<MockAliasedTexture>("BloomDown3", MockTextureDescriptor{ 240, 135, "RGBA16F" });
                bloomDown3 = data.Output;
                data.Probe.Order = &executionOrder;
                data.Probe.Label = "BloomDownsample3";
            },
            &RunProbe<BloomData, AliasingBackend>);

        graph.AddPass<BloomData>(
            "BloomUpsample1",
            [&](FrameGraph<AliasingBackend>::Builder &builder, BloomData &data) {
                data.Input = builder.Read(bloomDown3);
                data.Output = builder.Create<MockAliasedTexture>("BloomUp1", MockTextureDescriptor{ 480, 270, "RGBA16F" });
                bloomUp1 = data.Output;
                data.Probe.Order = &executionOrder;
                data.Probe.Label = "BloomUpsample1";
            },
            &RunProbe<BloomData, AliasingBackend>);

        graph.AddPass<BloomData>(
            "BloomUpsample2",
            [&](FrameGraph<AliasingBackend>::Builder &builder, BloomData &data) {
                data.Input = builder.Read(bloomUp1);
                data.Output = builder.Create<MockAliasedTexture>("BloomUp2", MockTextureDescriptor{ 960, 540, "RGBA16F" });
                bloomUp2 = data.Output;
                data.Probe.Order = &executionOrder;
                data.Probe.Label = "BloomUpsample2";
            },
            &RunProbe<BloomData, AliasingBackend>);

        struct BloomCombineData {
            MockAliasedTextureHandle Scene, Bloom, Output;
            PassProbe Probe;
        };

        graph.AddPass<BloomCombineData>(
            "BloomCombine",
            [&](FrameGraph<AliasingBackend>::Builder &builder, BloomCombineData &data) {
                data.Bloom = builder.Read(bloomUp2);
                data.Output = builder.Write(sceneColor);
                sceneColor = data.Output;
                data.Probe.Order = &executionOrder;
                data.Probe.Label = "BloomCombine";
            },
            &RunProbe<BloomCombineData, AliasingBackend>);
    }

    struct PostData {
        MockAliasedTextureHandle Input, Output;
        PassProbe Probe;
    };

    graph.AddPass<PostData>(
        "ToneMappingPass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, PostData &data) {
            data.Input = builder.Read(sceneColor);
            data.Output = builder.Create<MockAliasedTexture>("ToneMapped", MockTextureDescriptor{ 1920, 1080, "RGBA8" });
            toneMappedColor = data.Output;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "ToneMappingPass";
        },
        &RunProbe<PostData, AliasingBackend>);

    graph.AddPass<PostData>(
        "ColorGradingPass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, PostData &data) {
            data.Input = builder.Read(toneMappedColor);
            data.Output = builder.Create<MockAliasedTexture>("ColorGraded", MockTextureDescriptor{ 1920, 1080, "RGBA8" });
            gradedColor = data.Output;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "ColorGradingPass";
        },
        &RunProbe<PostData, AliasingBackend>);

    graph.AddPass<PostData>(
        "FXAAPass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, PostData &data) {
            data.Input = builder.Read(gradedColor);
            data.Output = builder.Create<MockAliasedTexture>("FinalColor", MockTextureDescriptor{ 1920, 1080, "RGBA8" });
            finalColor = data.Output;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "FXAAPass";
        },
        &RunProbe<PostData, AliasingBackend>);

    // Nothing reads the textures of these debug passes, and they have no side effects, so all three must be culled.
    graph.AddPass<PostData>(
        "DebugWireframePass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, PostData &data) {
            data.Input = builder.Read(gbufferDepth);
            data.Output = builder.Create<MockAliasedTexture>("DebugWireframe", MockTextureDescriptor{ 1920, 1080, "RGBA8" });
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "DebugWireframePass";
        },
        &RunProbe<PostData, AliasingBackend>);

    graph.AddPass<PostData>(
        "DebugNormalsPass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, PostData &data) {
            data.Input = builder.Read(gbufferNormal);
            data.Output = builder.Create<MockAliasedTexture>("DebugNormals", MockTextureDescriptor{ 1920, 1080, "RGBA8" });
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "DebugNormalsPass";
        },
        &RunProbe<PostData, AliasingBackend>);

    graph.AddPass<PostData>(
        "DebugLightHeatmapPass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, PostData &data) {
            data.Input = builder.Read(gbufferAlbedo);
            data.Output = builder.Create<MockAliasedTexture>("DebugHeatmap", MockTextureDescriptor{ 1920, 1080, "RGBA8" });
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "DebugLightHeatmapPass";
        },
        &RunProbe<PostData, AliasingBackend>);

    struct UIData {
        MockAliasedTextureHandle ColorInOut;
        PassProbe Probe;
    };

    graph.AddPass<UIData>(
        "UIPass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, UIData &data) {
            data.ColorInOut = builder.Write(finalColor);
            finalColor = data.ColorInOut;
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "UIPass";
        },
        &RunProbe<UIData, AliasingBackend>);

    struct PresentData {
        MockAliasedTextureHandle FinalImage;
        PassProbe Probe;
    };

    graph.AddPass<PresentData>(
        "PresentPass",
        [&](FrameGraph<AliasingBackend>::Builder &builder, PresentData &data) {
            data.FinalImage = builder.Read(finalColor);
            builder.MarkSideEffect();
            data.Probe.Order = &executionOrder;
            data.Probe.Label = "PresentPass";
        },
        &RunProbe<PresentData, AliasingBackend>);

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    for (const std::string &name : { "DirectionalShadowMap",
                                     "SpotLight1ShadowMap",
                                     "GBufferPass",
                                     "LightingPass",
                                     "SkyPass",
                                     "TransparentPass",
                                     "ToneMappingPass",
                                     "ColorGradingPass",
                                     "FXAAPass",
                                     "UIPass",
                                     "PresentPass" }) {
        INFO("expected to run: " << name);
        REQUIRE(Ran(executionOrder, name));
    }

    for (const std::string &name : { "SpotLight2ShadowMap", "PointLightShadowMap", "DebugWireframePass", "DebugNormalsPass", "DebugLightHeatmapPass" }) {
        INFO("expected to be culled: " << name);
        REQUIRE_FALSE(Ran(executionOrder, name));
    }

    if constexpr (ENABLE_SSAO) {
        REQUIRE(Ran(executionOrder, "SSAOPass"));
        REQUIRE(Ran(executionOrder, "SSAOBlurPass"));
        REQUIRE(RunsBefore(executionOrder, "SSAOPass", "SSAOBlurPass"));
        REQUIRE(RunsBefore(executionOrder, "SSAOBlurPass", "LightingPass"));
    }

    if constexpr (ENABLE_BLOOM) {
        REQUIRE(RunsBefore(executionOrder, "BloomDownsample1", "BloomDownsample2"));
        REQUIRE(RunsBefore(executionOrder, "BloomDownsample3", "BloomUpsample1"));
        REQUIRE(RunsBefore(executionOrder, "BloomUpsample2", "BloomCombine"));
        REQUIRE(RunsBefore(executionOrder, "BloomCombine", "ToneMappingPass"));
    }

    REQUIRE(RunsBefore(executionOrder, "GBufferPass", "LightingPass"));
    REQUIRE(RunsBefore(executionOrder, "LightingPass", "SkyPass"));
    REQUIRE(RunsBefore(executionOrder, "SkyPass", "TransparentPass"));
    REQUIRE(RunsBefore(executionOrder, "ToneMappingPass", "PresentPass"));
    REQUIRE(RunsBefore(executionOrder, "UIPass", "PresentPass"));

    // In a graph of this size, some textures must be able to share memory.
    REQUIRE(graph.GetAliasingReport().SavedBytes() > 0);
}
