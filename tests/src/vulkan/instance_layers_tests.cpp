module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;

using namespace Vulkyrie;

namespace {

    [[nodiscard]] VkLayerProperties Layer(std::string_view name) {
        VkLayerProperties layer{};
        std::ranges::copy(name, layer.layerName);
        return layer;
    }

    [[nodiscard]] std::vector<std::string> Names(std::span<const char *const> names) {
        return { names.begin(), names.end() };
    }

    using Strings = std::vector<std::string>;

} // namespace

TEST_CASE("SelectInstanceLayers - an installed layer is enabled", "[vulkan][instancelayers]") {
    const std::array wanted{ "VK_LAYER_KHRONOS_validation" };
    const std::array available{ Layer("VK_LAYER_MESA_overlay"), Layer("VK_LAYER_KHRONOS_validation") };

    const InstanceLayerSelection selection = SelectInstanceLayers(wanted, available);

    REQUIRE(Names(selection.Enabled) == Strings{ "VK_LAYER_KHRONOS_validation" });
    REQUIRE(selection.Missing.empty());
}

TEST_CASE("SelectInstanceLayers - a layer that isn't installed is reported and not enabled", "[vulkan][instancelayers]") {
    const std::array wanted{ "VK_LAYER_KHRONOS_validation" };
    const std::array similar{ Layer("VK_LAYER_KHRONOS_validation2"), Layer("VK_LAYER_KHRONOS") };

    const InstanceLayerSelection noneInstalled = SelectInstanceLayers(wanted, {});
    REQUIRE(noneInstalled.Enabled.empty());
    REQUIRE(Names(noneInstalled.Missing) == Strings{ "VK_LAYER_KHRONOS_validation" });

    const InstanceLayerSelection onlySimilar = SelectInstanceLayers(wanted, similar);
    REQUIRE(onlySimilar.Enabled.empty());
    REQUIRE(Names(onlySimilar.Missing) == Strings{ "VK_LAYER_KHRONOS_validation" });
}

TEST_CASE("SelectInstanceLayers - splits a mixed list and keeps its order", "[vulkan][instancelayers]") {
    const std::array wanted{ "A", "B", "C", "D" };
    const std::array available{ Layer("D"), Layer("B") };

    const InstanceLayerSelection selection = SelectInstanceLayers(wanted, available);

    REQUIRE(Names(selection.Enabled) == Strings{ "B", "D" });
    REQUIRE(Names(selection.Missing) == Strings{ "A", "C" });
}

TEST_CASE("SelectInstanceLayers - wanting nothing gives nothing", "[vulkan][instancelayers]") {
    const std::array available{ Layer("VK_LAYER_KHRONOS_validation") };

    const InstanceLayerSelection selection = SelectInstanceLayers({}, available);

    REQUIRE(selection.Enabled.empty());
    REQUIRE(selection.Missing.empty());
}
