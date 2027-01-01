module;

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_instance_layers;

import std;
import :internal.vulkan_types;

namespace Vulkyrie {

    /** @brief The requested instance layers, separated into installed and missing ones. */
    struct InstanceLayerSelection final {
        RendererVector<const char *> Enabled;
        RendererVector<const char *> Missing;
    };

    /** @brief Separates the requested layers into those that can be enabled and those that aren't installed.
     * @param wanted The names of the requested layers. The result points to these strings.
     * @param available The layers that are installed.
     * @returns Both lists, in the order of `wanted`. */
    [[nodiscard]] InstanceLayerSelection SelectInstanceLayers(std::span<const char *const> wanted, std::span<const VkLayerProperties> available) {
        InstanceLayerSelection selection;

        for (const char *name : wanted) {
            const bool installed = std::ranges::any_of(available, [name](const VkLayerProperties &layer) { return 0 == std::strcmp(layer.layerName, name); });

            (installed ? selection.Enabled : selection.Missing).push_back(name);
        }

        return selection;
    }

} // namespace Vulkyrie
