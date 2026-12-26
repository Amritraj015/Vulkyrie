module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.resource_types;

using namespace Vulkyrie;

TEST_CASE("ToVkBufferUsage - each usage sets its own bit", "[vulkan][bufferconversion]") {
    CHECK(ToVkBufferUsage(BufferUsage::None) == 0);
    CHECK(ToVkBufferUsage(BufferUsage::Vertex) == VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    CHECK(ToVkBufferUsage(BufferUsage::Index) == VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    CHECK(ToVkBufferUsage(BufferUsage::Uniform) == VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    CHECK(ToVkBufferUsage(BufferUsage::Storage) == VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    CHECK(ToVkBufferUsage(BufferUsage::Indirect) == VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
    CHECK(ToVkBufferUsage(BufferUsage::CopySrc) == VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    CHECK(ToVkBufferUsage(BufferUsage::CopyDst) == VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    CHECK(ToVkBufferUsage(BufferUsage::DeviceAddress) == VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
}

TEST_CASE("ToVkBufferUsage - combines usages", "[vulkan][bufferconversion]") {
    CHECK(ToVkBufferUsage(BufferUsage::Storage | BufferUsage::Indirect | BufferUsage::CopyDst) ==
          VkBufferUsageFlags{ VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT });
}
