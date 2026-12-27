module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.resource_types;

using namespace Vulkyrie;

namespace {

    [[nodiscard]] VkBufferUsageFlags usageOf(BufferUsage usage) {
        return ToVkBufferCreateInfo(BufferDescriptor{ .Size = 16, .Usage = usage }).usage;
    }

} // namespace

TEST_CASE("ToVkBufferCreateInfo - each usage sets its own bit", "[vulkan][bufferconversion]") {
    CHECK(usageOf(BufferUsage::None) == 0);
    CHECK(usageOf(BufferUsage::Vertex) == VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    CHECK(usageOf(BufferUsage::Index) == VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    CHECK(usageOf(BufferUsage::Uniform) == VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    CHECK(usageOf(BufferUsage::Storage) == VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    CHECK(usageOf(BufferUsage::Indirect) == VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
    CHECK(usageOf(BufferUsage::CopySrc) == VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    CHECK(usageOf(BufferUsage::CopyDst) == VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    CHECK(usageOf(BufferUsage::DeviceAddress) == VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
}

TEST_CASE("ToVkBufferCreateInfo - combines usages", "[vulkan][bufferconversion]") {
    CHECK(usageOf(BufferUsage::Storage | BufferUsage::Indirect | BufferUsage::CopyDst) ==
          VkBufferUsageFlags{ VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT });
}

TEST_CASE("ToVkBufferCreateInfo - takes the size, and the usage never reaches the flags", "[vulkan][bufferconversion]") {
    const VkBufferCreateInfo info = ToVkBufferCreateInfo(BufferDescriptor{
        .Size = 1001,
        .Usage = BufferUsage::Vertex | BufferUsage::Index | BufferUsage::Uniform | BufferUsage::Storage | BufferUsage::Indirect | BufferUsage::CopySrc |
                 BufferUsage::CopyDst | BufferUsage::DeviceAddress,
    });

    CHECK(info.sType == VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    CHECK((nullptr == info.pNext));
    CHECK(info.flags == 0);
    CHECK(info.size == 1001);
    CHECK(info.sharingMode == VK_SHARING_MODE_EXCLUSIVE);
}
