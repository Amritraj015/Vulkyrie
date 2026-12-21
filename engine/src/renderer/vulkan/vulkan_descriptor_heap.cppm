module;

#include <volk.h>

export module vulkyrie.renderer.vulkan.vulkan_descriptor_heap;

export namespace Vulkyrie {

    class VulkanDescriptorHeap final {
    public:
        [[nodiscard]] VkDescriptorSetLayout Layout() const noexcept {
            return VK_NULL_HANDLE;
        }
    };

} // namespace Vulkyrie
