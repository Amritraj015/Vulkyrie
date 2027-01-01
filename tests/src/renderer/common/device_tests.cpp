#include <catch2/catch_test_macros.hpp>

import std;
import tests.support.mock_backend;
import vulkyrie.core.types;
import vulkyrie.memory.memory_scope;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.renderer.common.device;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;

namespace {

    /** @brief Returns how many bytes are allocated when a device is created. Only memory with its tag is counted, so
     * that allocations of other threads have no effect. */
    [[nodiscard]] i64 bytesToCreate(const DeviceCreationInfo &info) {
        const i64 before = MemoryTracker::TotalAllocated(MemoryTag::Rendering);
        const MemoryScope scope(MemoryTag::Rendering);
        const Device<MockBackend> device{ info };

        return MemoryTracker::TotalAllocated(MemoryTag::Rendering) - before;
    }

} // namespace

TEST_CASE("Device - reserves memory for the frame graph's textures and buffers, not for all of them", "[renderer]") {
    const i64 bytes = bytesToCreate(DeviceCreationInfo{});

    REQUIRE(bytes > 0);
    REQUIRE(bytes < 1024 * 1024);
    REQUIRE(bytesToCreate(DeviceCreationInfo{ .MaxTextures = 1 }) == bytes);
    REQUIRE(bytesToCreate(DeviceCreationInfo{ .MaxBuffers = 1 }) == bytes);
    REQUIRE(bytesToCreate(DeviceCreationInfo{ .MaxTransientTextures = 1 }) < bytes);
    REQUIRE(bytesToCreate(DeviceCreationInfo{ .MaxTransientBuffers = 1 }) < bytes);
}
