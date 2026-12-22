export module vulkyrie.vulkan.vulkan_renderer;

import vulkyrie.renderer.renderer;
import vulkyrie.rhi.rhi_types;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief Creates the Vulkan renderer.
     * @param info The device creation info.
     * @returns The renderer, with its context not yet initialized.
     */
    [[nodiscard]] Scope<Renderer> CreateVulkanRenderer(const DeviceCreationInfo &info);

} // namespace Vulkyrie
