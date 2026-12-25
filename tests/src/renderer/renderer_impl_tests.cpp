#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import tests.support.mock_backend;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.renderer.renderer;
import vulkyrie.renderer.renderer_impl;
import vulkyrie.rhi.rhi_types;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;

TEST_CASE("RendererImpl - renders with any number of workers", "[renderer]") {
    const u32 workerCount = GENERATE(1U, 4U, 16U);
    RendererImpl<MockParallelBackend> renderer{ DeviceCreationInfo{ .WorkerCount = workerCount } };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    for (u32 frame = 0; frame < MockParallelBackend::kFramesInFlight * 3; ++frame) {
        REQUIRE(renderer.Render() == FrameResult::Rendered);
    }

    REQUIRE(renderer.GetStatistics().FrameIndex == MockParallelBackend::kFramesInFlight * 3);
}
