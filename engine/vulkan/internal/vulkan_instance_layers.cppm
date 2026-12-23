module;

#include <volk.h>

export module vulkyrie.vulkan.internal.vulkan_instance_layers;

import std;
import vulkyrie.vulkan.internal.vulkan_types;

export namespace Vulkyrie {

    /** @brief The wanted instance layers, split by whether they are installed. */
    struct InstanceLayerSelection final {
        RendererVector<const char *> Enabled;
        RendererVector<const char *> Missing;
    };

    /** @brief Splits the wanted layers into the ones to enable and the ones that aren't installed.
     * @param wanted The layer names to look for. The result points at these strings.
     * @param available The layers the loader found.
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
