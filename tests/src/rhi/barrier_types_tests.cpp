#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.rhi.barrier_types;

using namespace Vulkyrie;

TEST_CASE("IsWriteAccess - tells reads from writes", "[rhi][barriertypes]") {
    CHECK_FALSE(IsWriteAccess(AccessFlags::None));
    CHECK_FALSE(IsWriteAccess(AccessFlags::IndirectCommandRead));
    CHECK_FALSE(IsWriteAccess(AccessFlags::IndexRead));
    CHECK_FALSE(IsWriteAccess(AccessFlags::VertexAttributeRead));
    CHECK_FALSE(IsWriteAccess(AccessFlags::UniformRead));
    CHECK_FALSE(IsWriteAccess(AccessFlags::InputAttachmentRead));
    CHECK_FALSE(IsWriteAccess(AccessFlags::ShaderSampledRead));
    CHECK_FALSE(IsWriteAccess(AccessFlags::ShaderStorageRead));
    CHECK(IsWriteAccess(AccessFlags::ShaderStorageWrite));
    CHECK_FALSE(IsWriteAccess(AccessFlags::ColorAttachmentRead));
    CHECK(IsWriteAccess(AccessFlags::ColorAttachmentWrite));
    CHECK_FALSE(IsWriteAccess(AccessFlags::DepthStencilAttachmentRead));
    CHECK(IsWriteAccess(AccessFlags::DepthStencilAttachmentWrite));
    CHECK_FALSE(IsWriteAccess(AccessFlags::TransferRead));
    CHECK(IsWriteAccess(AccessFlags::TransferWrite));
    CHECK_FALSE(IsWriteAccess(AccessFlags::HostRead));
    CHECK(IsWriteAccess(AccessFlags::HostWrite));
    CHECK_FALSE(IsWriteAccess(AccessFlags::AccelerationStructureRead));
    CHECK(IsWriteAccess(AccessFlags::AccelerationStructureWrite));
    CHECK_FALSE(IsWriteAccess(AccessFlags::MemoryRead));
    CHECK(IsWriteAccess(AccessFlags::MemoryWrite));
}

TEST_CASE("IsWriteAccess - one write among the accesses is enough", "[rhi][barriertypes]") {
    CHECK(IsWriteAccess(AccessFlags::ColorAttachmentRead | AccessFlags::ColorAttachmentWrite));
    CHECK(IsWriteAccess(AccessFlags::ShaderStorageWrite | AccessFlags::TransferWrite));
    CHECK_FALSE(IsWriteAccess(AccessFlags::ShaderSampledRead | AccessFlags::UniformRead | AccessFlags::MemoryRead));
}
