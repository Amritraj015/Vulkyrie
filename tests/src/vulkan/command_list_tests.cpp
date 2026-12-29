module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.viewport_types;
import tests.vulkan.function_override;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;

namespace {

    /** @brief One call to `vkCmdSetViewport`. */
    struct ViewportCall final {
        u32 First{};
        std::vector<VkViewport> Viewports;
    };

    std::vector<ViewportCall> sViewportCalls;

    VKAPI_ATTR void VKAPI_CALL recordSetViewport(VkCommandBuffer, u32 first, u32 count, const VkViewport *viewports) {
        sViewportCalls.push_back({ .First = first, .Viewports = { viewports, viewports + count } });
    }

} // namespace

TEST_CASE("VulkanCommandList::SetViewport - flips Y and stays inside the given area", "[vulkan][commandlist]") {
    sViewportCalls.clear();
    const FunctionOverride setViewport(vkCmdSetViewport, &recordSetViewport);

    VulkanCommandList list;
    list.SetViewport({ .X = 10.0F, .Y = 20.0F, .Width = 300.0F, .Height = 200.0F });

    REQUIRE(sViewportCalls.size() == 1);
    CHECK(sViewportCalls[0].First == 0);
    REQUIRE(sViewportCalls[0].Viewports.size() == 1);

    // With a negative height, y is the bottom edge.
    const VkViewport &viewport = sViewportCalls[0].Viewports[0];
    CHECK(viewport.x == 10.0F);
    CHECK(viewport.y == 220.0F);
    CHECK(viewport.width == 300.0F);
    CHECK(viewport.height == -200.0F);
    CHECK(viewport.minDepth == 0.0F);
    CHECK(viewport.maxDepth == 1.0F);
}
