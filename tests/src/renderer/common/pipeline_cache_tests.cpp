#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import tests.jobs.jobs_test_support;
import tests.renderer.shaders.shader_test_support;
import tests.support.mock_backend;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.jobs.job_system;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.pipeline_cache;
import vulkyrie.renderer.common.shader_module_cache;
import vulkyrie.renderer.shaders.shader_library;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.shader_types;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;

namespace {

    /** @brief A cache, and a shader library with one shader for every stage that a pipeline can have. */
    struct Fixture final {
        Fixture() {
            LoadTestShaders(Library,
                            {
                                { kFragment, "fragment" },
                                { kCompute, "compute" },
                                { kTessellationEvaluation, "evaluation" },
                                { kTessellationControl, "control" },
                                { kVertex, "vertex" },
                                { kMesh, "mesh" },
                                { kTask, "task" },
                            });
        }

        [[nodiscard]] ShaderKey Key(const std::string &entryPoint) const {
            const ShaderEntry *shader = Library.Find("test." + entryPoint);
            REQUIRE(shader != nullptr);

            return shader->Key;
        }

        /** @brief Returns the id of the module of a shader, and creates the module if it doesn't exist. */
        [[nodiscard]] u32 ModuleId(const std::string &entryPoint) {
            const auto shaderModule = Shaders.Get(Key(entryPoint));
            REQUIRE(shaderModule.has_value());

            return shaderModule->Id;
        }

        /** @brief Returns a pipeline with a vertex and a fragment shader.
         * @param pushConstantBytes Makes a descriptor different from others. */
        [[nodiscard]] GraphicsPipelineDescriptor Graphics(u32 pushConstantBytes = 0) const {
            GraphicsPipelineDescriptor descriptor{};
            descriptor.VertexShader = Key("vertex");
            descriptor.FragmentShader = Key("fragment");
            descriptor.PushConstantBytes = pushConstantBytes;

            return descriptor;
        }

        /** @brief Returns a compute pipeline.
         * @param pushConstantBytes Makes a descriptor different from others. */
        [[nodiscard]] ComputePipelineDescriptor Compute(u32 pushConstantBytes = 0) const {
            return ComputePipelineDescriptor{ .ComputeShader = Key("compute"), .PushConstantBytes = pushConstantBytes };
        }

        DeviceCreationInfo Info{ .WorkerCount = JobSystem::WorkerCount() };
        ShaderLibrary Library;
        MockContext Context{ Info };
        DeletionQueue<MockBackend> Queue{ Context, Info };
        ShaderModuleCache<MockBackend> Shaders{ Context, Library, Queue };
        std::optional<PipelineCache<MockBackend>> Cache{ std::in_place, Context, Shaders, Queue };
    };

} // namespace

TEST_CASE("PipelineCache::Get - builds each graphics pipeline once", "[renderer][pipelinecache]") {
    Fixture fixture;
    REQUIRE(fixture.Cache->Size() == 0);

    const auto first = fixture.Cache->Get("First", fixture.Graphics(0));
    const auto second = fixture.Cache->Get("Second", fixture.Graphics(16));
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(first->Id != second->Id);

    // The name isn't part of the key, so another name must return the same pipeline.
    const auto firstAgain = fixture.Cache->Get("Renamed", fixture.Graphics(0));
    const auto secondAgain = fixture.Cache->Get("Second", fixture.Graphics(16));
    REQUIRE(firstAgain.has_value());
    REQUIRE(secondAgain.has_value());
    CHECK(firstAgain->Id == first->Id);
    CHECK(secondAgain->Id == second->Id);

    CHECK(fixture.Cache->Size() == 2);
    REQUIRE(fixture.Context.CreatedPipelines.size() == 2);
    CHECK(fixture.Context.CreatedPipelines[0].Name == "First");
    CHECK(fixture.Context.CreatedPipelines[1].Name == "Second");
}

TEST_CASE("PipelineCache::Get - builds each compute pipeline once", "[renderer][pipelinecache]") {
    Fixture fixture;

    const auto first = fixture.Cache->Get("First", fixture.Compute(0));
    const auto second = fixture.Cache->Get("Second", fixture.Compute(16));
    const auto firstAgain = fixture.Cache->Get("First", fixture.Compute(0));
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    REQUIRE(firstAgain.has_value());
    CHECK(first->Id != second->Id);
    CHECK(firstAgain->Id == first->Id);

    // Compute and graphics pipelines are counted together.
    REQUIRE(fixture.Cache->Get("Graphics", fixture.Graphics()).has_value());
    CHECK(fixture.Cache->Size() == 3);

    REQUIRE(fixture.Context.CreatedPipelines.size() == 3);
    CHECK(fixture.Context.CreatedPipelines[0].Name == "First");
    CHECK(fixture.Context.CreatedPipelines[0].ShaderModules == std::vector<u32>{ fixture.ModuleId("compute") });
}

TEST_CASE("PipelineCache::Get - gives two descriptions with the same hash a pipeline each", "[renderer][pipelinecache]") {
    Fixture fixture;

    // These two descriptors have the same hash. They were found by trying every value of `DepthBiasConstant`. They have
    // no shaders, because the hash also contains the keys of the shaders.
    const GraphicsPipelineDescriptor first{};
    const GraphicsPipelineDescriptor second{ .Raster = RasterState{ .DepthBiasConstant = -0x1.67883ep-33f, .DepthBiasSlope = -0x1.a4336p-88f } };

    // If this fails, `HashDescriptor` has changed, and this test needs another pair of descriptors.
    REQUIRE(HashDescriptor(first) == HashDescriptor(second));

    const auto firstPipeline = fixture.Cache->Get("First", first);
    const auto secondPipeline = fixture.Cache->Get("Second", second);
    REQUIRE(firstPipeline.has_value());
    REQUIRE(secondPipeline.has_value());

    CHECK(firstPipeline->Id != secondPipeline->Id);
    CHECK(fixture.Cache->Size() == 2);
    CHECK(fixture.Cache->Get("First", first)->Id == firstPipeline->Id);
    CHECK(fixture.Cache->Get("Second", second)->Id == secondPipeline->Id);
}

TEST_CASE("PipelineCache::Get - passes the modules in the order the backend expects", "[renderer][pipelinecache]") {
    Fixture fixture;

    GraphicsPipelineDescriptor everyStage{};
    everyStage.FragmentShader = fixture.Key("fragment");
    everyStage.TessellationEvaluationShader = fixture.Key("evaluation");
    everyStage.TessellationControlShader = fixture.Key("control");
    everyStage.VertexShader = fixture.Key("vertex");
    everyStage.MeshShader = fixture.Key("mesh");
    everyStage.TaskShader = fixture.Key("task");

    // The stages between mesh and fragment are empty.
    GraphicsPipelineDescriptor meshAndFragment{};
    meshAndFragment.MeshShader = fixture.Key("mesh");
    meshAndFragment.FragmentShader = fixture.Key("fragment");

    REQUIRE(fixture.Cache->Get("EveryStage", everyStage).has_value());
    REQUIRE(fixture.Cache->Get("MeshAndFragment", meshAndFragment).has_value());

    REQUIRE(fixture.Context.CreatedPipelines.size() == 2);
    CHECK(fixture.Context.CreatedPipelines[0].ShaderModules == std::vector<u32>{ fixture.ModuleId("task"),
                                                                                 fixture.ModuleId("mesh"),
                                                                                 fixture.ModuleId("vertex"),
                                                                                 fixture.ModuleId("control"),
                                                                                 fixture.ModuleId("evaluation"),
                                                                                 fixture.ModuleId("fragment") });
    CHECK(fixture.Context.CreatedPipelines[1].ShaderModules == std::vector<u32>{ fixture.ModuleId("mesh"), fixture.ModuleId("fragment") });

    // Both pipelines must use the same shader modules.
    CHECK(fixture.Shaders.Size() == 6);
}

TEST_CASE("PipelineCache::Get - reports a shader that isn't loaded", "[renderer][pipelinecache]") {
    Fixture fixture;

    GraphicsPipelineDescriptor graphics = fixture.Graphics();
    ++graphics.FragmentShader.SourceHash;

    ComputePipelineDescriptor compute = fixture.Compute();
    ++compute.ComputeShader.SourceHash;

    const auto graphicsPipeline = fixture.Cache->Get("Graphics", graphics);
    const auto computePipeline = fixture.Cache->Get("Compute", compute);
    const auto withoutShader = fixture.Cache->Get("WithoutShader", ComputePipelineDescriptor{});

    REQUIRE_FALSE(graphicsPipeline.has_value());
    REQUIRE_FALSE(computePipeline.has_value());
    REQUIRE_FALSE(withoutShader.has_value());
    CHECK(graphicsPipeline.error() == StatusCode::ShaderNotFound);
    CHECK(computePipeline.error() == StatusCode::ShaderNotFound);
    CHECK(withoutShader.error() == StatusCode::ShaderNotFound);

    CHECK(fixture.Cache->Size() == 0);
    CHECK(fixture.Context.CreatedPipelines.empty());
}

TEST_CASE("PipelineCache::Get - tries again after a failure", "[renderer][pipelinecache]") {
    Fixture fixture;

    SECTION("a shader module") {
        fixture.Context.FailingNames = { "vertex", "compute" };

        const auto graphics = fixture.Cache->Get("Graphics", fixture.Graphics());
        const auto compute = fixture.Cache->Get("Compute", fixture.Compute());
        REQUIRE_FALSE(graphics.has_value());
        REQUIRE_FALSE(compute.has_value());
        CHECK(graphics.error() == StatusCode::FailedToCreateVulkanShaderModule);
        CHECK(compute.error() == StatusCode::FailedToCreateVulkanShaderModule);
    }

    SECTION("the pipeline itself") {
        fixture.Context.FailingNames = { "Graphics", "Compute" };

        const auto graphics = fixture.Cache->Get("Graphics", fixture.Graphics());
        const auto compute = fixture.Cache->Get("Compute", fixture.Compute());
        REQUIRE_FALSE(graphics.has_value());
        REQUIRE_FALSE(compute.has_value());
        CHECK(graphics.error() == StatusCode::FailedToCreateVulkanGraphicsPipeline);
        CHECK(compute.error() == StatusCode::FailedToCreateVulkanComputePipeline);
    }

    CHECK(fixture.Cache->Size() == 0);
    CHECK(fixture.Context.CreatedPipelines.empty());

    fixture.Context.FailingNames.clear();

    const auto graphics = fixture.Cache->Get("Graphics", fixture.Graphics());
    const auto compute = fixture.Cache->Get("Compute", fixture.Compute());
    REQUIRE(graphics.has_value());
    REQUIRE(compute.has_value());
    CHECK(graphics->Valid());
    CHECK(compute->Valid());
    CHECK(fixture.Cache->Size() == 2);
}

TEST_CASE("PipelineCache::Get - finds existing pipelines while a frame is recorded", "[renderer][pipelinecache]") {
    Fixture fixture;

    const auto graphics = fixture.Cache->Get("Graphics", fixture.Graphics());
    const auto compute = fixture.Cache->Get("Compute", fixture.Compute());
    REQUIRE(graphics.has_value());
    REQUIRE(compute.has_value());

    fixture.Cache->SetRecording(true);
    const auto graphicsAgain = fixture.Cache->Get("Graphics", fixture.Graphics());
    const auto computeAgain = fixture.Cache->Get("Compute", fixture.Compute());
    fixture.Cache->SetRecording(false);

    REQUIRE(graphicsAgain.has_value());
    REQUIRE(computeAgain.has_value());
    CHECK(graphicsAgain->Id == graphics->Id);
    CHECK(computeAgain->Id == compute->Id);

    // After the recording has ended, pipelines can be built again.
    CHECK(fixture.Cache->Get("Graphics", fixture.Graphics(16)).has_value());
}

TEST_CASE("PipelineCache - frees its pipelines through the deletion queue when it is destroyed", "[renderer][pipelinecache]") {
    Fixture fixture;

    const auto graphics = fixture.Cache->Get("Graphics", fixture.Graphics());
    const auto compute = fixture.Cache->Get("Compute", fixture.Compute());
    REQUIRE(graphics.has_value());
    REQUIRE(compute.has_value());

    // The GPU may still use the pipelines, so they must not be destroyed yet.
    fixture.Cache.reset();
    CHECK(fixture.Context.DestroyedPipelines.empty());
    CHECK(fixture.Queue.PendingCount() == 2);

    fixture.Queue.Flush();
    std::ranges::sort(fixture.Context.DestroyedPipelines);
    CHECK(fixture.Context.DestroyedPipelines == std::vector<u32>{ graphics->Id, compute->Id });

    // The shader modules belong to another cache, so this cache must not destroy them.
    CHECK(fixture.Context.DestroyedShaderModules.empty());
}

TEST_CASE("PipelineCache::PreCompile - builds every pipeline with any number of workers", "[renderer][pipelinecache]") {
    constexpr u32 kPipelineCount = 200;

    const u32 workerCount = GENERATE(1U, 4U, 16U);
    CAPTURE(workerCount);

    const Tests::JobSystemConfigRestorer restorer;
    JobSystem::Shutdown();
    REQUIRE(JobSystem::Initialize(JobSystemConfig{ .WorkerCount = workerCount, .PinToCores = false }) == StatusCode::Successful);

    Fixture fixture;

    std::vector<std::string> names;
    std::vector<GraphicsPipelineRequest> requests;

    for (u32 i = 0; i < kPipelineCount; ++i) {
        names.push_back(std::format("Pipeline{}", i));
    }

    for (u32 i = 0; i < kPipelineCount; ++i) {
        requests.push_back({ .DebugName = names[i], .Descriptor = fixture.Graphics(i) });
    }

    REQUIRE(fixture.Cache->PreCompile(requests) == StatusCode::Successful);
    CHECK(fixture.Cache->Size() == kPipelineCount);
    REQUIRE(fixture.Context.CreatedPipelines.size() == kPipelineCount);

    const std::vector<u32> shaderModules{ fixture.ModuleId("vertex"), fixture.ModuleId("fragment") };
    std::map<u32, std::string> nameOfId;

    for (const MockPipelineCreation &created : fixture.Context.CreatedPipelines) {
        CHECK(created.ShaderModules == shaderModules);
        nameOfId.emplace(created.Id, created.Name);
    }

    // Each descriptor must have its own pipeline, and `Get` must not build any more.
    for (const GraphicsPipelineRequest &request : requests) {
        const auto pipeline = fixture.Cache->Get(request.DebugName, request.Descriptor);
        REQUIRE(pipeline.has_value());
        CHECK(nameOfId.at(pipeline->Id) == request.DebugName);
    }

    CHECK(fixture.Context.CreatedPipelines.size() == kPipelineCount);
}

TEST_CASE("PipelineCache::PreCompile - skips the pipelines that exist", "[renderer][pipelinecache]") {
    Fixture fixture;
    CHECK(fixture.Cache->PreCompile({}) == StatusCode::Successful);

    const auto existing = fixture.Cache->Get("Existing", fixture.Graphics(0));
    REQUIRE(existing.has_value());

    const std::array requests{
        GraphicsPipelineRequest{ .DebugName = "Existing", .Descriptor = fixture.Graphics(0) },
        GraphicsPipelineRequest{ .DebugName = "New", .Descriptor = fixture.Graphics(16) },
    };

    REQUIRE(fixture.Cache->PreCompile(requests) == StatusCode::Successful);
    CHECK(fixture.Cache->Size() == 2);
    CHECK(fixture.Cache->Get("Existing", fixture.Graphics(0))->Id == existing->Id);

    // A second call must not build anything.
    REQUIRE(fixture.Cache->PreCompile(requests) == StatusCode::Successful);
    CHECK(fixture.Context.CreatedPipelines.size() == 2);
}

TEST_CASE("PipelineCache::PreCompile - keeps one pipeline for a description listed twice", "[renderer][pipelinecache]") {
    Fixture fixture;

    const std::array requests{
        GraphicsPipelineRequest{ .DebugName = "First", .Descriptor = fixture.Graphics() },
        GraphicsPipelineRequest{ .DebugName = "Second", .Descriptor = fixture.Graphics() },
    };

    REQUIRE(fixture.Cache->PreCompile(requests) == StatusCode::Successful);
    CHECK(fixture.Cache->Size() == 1);

    const auto kept = fixture.Cache->Get("First", fixture.Graphics());
    REQUIRE(kept.has_value());

    // If several threads built the same pipeline, only one is kept. All others must be freed.
    fixture.Queue.Flush();
    CHECK(fixture.Context.DestroyedPipelines.size() + 1 == fixture.Context.CreatedPipelines.size());
    CHECK_FALSE(std::ranges::contains(fixture.Context.DestroyedPipelines, kept->Id));
}

TEST_CASE("PipelineCache::PreCompile - one failure doesn't stop the others", "[renderer][pipelinecache]") {
    Fixture fixture;

    GraphicsPipelineDescriptor broken = fixture.Graphics(16);
    StatusCode expected = StatusCode::Successful;

    SECTION("a shader that isn't loaded") {
        ++broken.VertexShader.SourceHash;
        expected = StatusCode::ShaderNotFound;
    }

    SECTION("a pipeline that can't be built") {
        fixture.Context.FailingNames = { "Broken" };
        expected = StatusCode::FailedToCreateVulkanGraphicsPipeline;
    }

    const std::array requests{
        GraphicsPipelineRequest{ .DebugName = "Before", .Descriptor = fixture.Graphics(0) },
        GraphicsPipelineRequest{ .DebugName = "Broken", .Descriptor = broken },
        GraphicsPipelineRequest{ .DebugName = "After", .Descriptor = fixture.Graphics(32) },
    };

    CHECK(fixture.Cache->PreCompile(requests) == expected);
    CHECK(fixture.Cache->Size() == 2);
    CHECK(fixture.Context.CreatedPipelines.size() == 2);

    // A failure isn't stored, so the next call must try again.
    const auto retried = fixture.Cache->Get("Broken", broken);
    REQUIRE_FALSE(retried.has_value());
    CHECK(retried.error() == expected);

    CHECK(fixture.Cache->Get("Before", requests[0].Descriptor).has_value());
    CHECK(fixture.Cache->Get("After", requests[2].Descriptor).has_value());
    CHECK(fixture.Context.CreatedPipelines.size() == 2);
}
