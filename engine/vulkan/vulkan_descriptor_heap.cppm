module;

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_descriptor_heap;

namespace Vulkyrie {

    class VulkanDescriptorHeap final {
    public:
        [[nodiscard]] VkDescriptorSetLayout Layout() const noexcept {
            return VK_NULL_HANDLE;
        }
    };

} // namespace Vulkyrie
