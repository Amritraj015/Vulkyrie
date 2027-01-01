module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.formats;

using namespace Vulkyrie;

TEST_CASE("ToVkPipelineStages - maps every stage", "[vulkan][barrierconversion]") {
    CHECK(ToVkPipelineStages(PipelineStage::None) == 0);
    CHECK(ToVkPipelineStages(PipelineStage::DrawIndirect) == VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::VertexInput) == VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::VertexShader) == VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::TessellationControlShader) == VK_PIPELINE_STAGE_2_TESSELLATION_CONTROL_SHADER_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::TessellationEvaluationShader) == VK_PIPELINE_STAGE_2_TESSELLATION_EVALUATION_SHADER_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::GeometryShader) == VK_PIPELINE_STAGE_2_GEOMETRY_SHADER_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::FragmentShader) == VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::EarlyFragmentTests) == VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::LateFragmentTests) == VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::ColorAttachmentOutput) == VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::ComputeShader) == VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::TaskShader) == VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT);
    CHECK(ToVkPipelineStages(PipelineStage::MeshShader) == VK_PIPELINE_STAGE_2_MESH_SHADER_BIT_EXT);
    CHECK(ToVkPipelineStages(PipelineStage::RayTracingShader) == VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR);
    CHECK(ToVkPipelineStages(PipelineStage::AccelerationStructureBuild) == VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);
    CHECK(ToVkPipelineStages(PipelineStage::Copy) == VK_PIPELINE_STAGE_2_COPY_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::Blit) == VK_PIPELINE_STAGE_2_BLIT_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::Resolve) == VK_PIPELINE_STAGE_2_RESOLVE_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::Clear) == VK_PIPELINE_STAGE_2_CLEAR_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::Host) == VK_PIPELINE_STAGE_2_HOST_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::AllGraphics) == VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT);
    CHECK(ToVkPipelineStages(PipelineStage::AllCommands) == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
}

TEST_CASE("ToVkPipelineStages - combines stages and adds none", "[vulkan][barrierconversion]") {
    CHECK(ToVkPipelineStages(PipelineStage::EarlyFragmentTests | PipelineStage::LateFragmentTests) ==
          (VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT));

    // Combine the first and the last bit, with others between them that aren't set.
    CHECK(ToVkPipelineStages(PipelineStage::DrawIndirect | PipelineStage::ComputeShader | PipelineStage::AllCommands) ==
          (VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT));
}

TEST_CASE("ToVkAccessFlags - maps every access", "[vulkan][barrierconversion]") {
    CHECK(ToVkAccessFlags(AccessFlags::None) == 0);
    CHECK(ToVkAccessFlags(AccessFlags::IndirectCommandRead) == VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::IndexRead) == VK_ACCESS_2_INDEX_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::VertexAttributeRead) == VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::UniformRead) == VK_ACCESS_2_UNIFORM_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::InputAttachmentRead) == VK_ACCESS_2_INPUT_ATTACHMENT_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::ShaderSampledRead) == VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::ShaderStorageRead) == VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::ShaderStorageWrite) == VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::ColorAttachmentRead) == VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::ColorAttachmentWrite) == VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::DepthStencilAttachmentRead) == VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::DepthStencilAttachmentWrite) == VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::TransferRead) == VK_ACCESS_2_TRANSFER_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::TransferWrite) == VK_ACCESS_2_TRANSFER_WRITE_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::HostRead) == VK_ACCESS_2_HOST_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::HostWrite) == VK_ACCESS_2_HOST_WRITE_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::AccelerationStructureRead) == VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR);
    CHECK(ToVkAccessFlags(AccessFlags::AccelerationStructureWrite) == VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR);
    CHECK(ToVkAccessFlags(AccessFlags::MemoryRead) == VK_ACCESS_2_MEMORY_READ_BIT);
    CHECK(ToVkAccessFlags(AccessFlags::MemoryWrite) == VK_ACCESS_2_MEMORY_WRITE_BIT);
}

TEST_CASE("ToVkAccessFlags - combines accesses and adds none", "[vulkan][barrierconversion]") {
    CHECK(ToVkAccessFlags(AccessFlags::ColorAttachmentRead | AccessFlags::ColorAttachmentWrite) ==
          (VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT));

    // Combine the first and the last bit, with others between them that aren't set.
    CHECK(ToVkAccessFlags(AccessFlags::IndirectCommandRead | AccessFlags::TransferWrite | AccessFlags::MemoryWrite) ==
          (VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT));
}

TEST_CASE("ToVkImageLayout - maps every layout", "[vulkan][barrierconversion]") {
    CHECK(ToVkImageLayout(ImageLayout::Undefined) == VK_IMAGE_LAYOUT_UNDEFINED);
    CHECK(ToVkImageLayout(ImageLayout::General) == VK_IMAGE_LAYOUT_GENERAL);
    CHECK(ToVkImageLayout(ImageLayout::ColorAttachment) == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL);
    CHECK(ToVkImageLayout(ImageLayout::DepthStencilAttachment) == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL);
    CHECK(ToVkImageLayout(ImageLayout::DepthStencilReadOnly) == VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL);
    CHECK(ToVkImageLayout(ImageLayout::ShaderReadOnly) == VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL);
    CHECK(ToVkImageLayout(ImageLayout::TransferSource) == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    CHECK(ToVkImageLayout(ImageLayout::TransferDestination) == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    CHECK(ToVkImageLayout(ImageLayout::Present) == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}

TEST_CASE("ToVkImageAspect - names exactly what each format has", "[vulkan][barrierconversion]") {
    for (usize i = 1; i < static_cast<usize>(Format::Count); ++i) {
        const auto format = static_cast<Format>(i);
        CAPTURE(i);

        // This asks the RHI whether it is a depth format. If a depth format is added later, this test therefore fails
        // as long as the conversion treats it as color.
        VkImageAspectFlags expected = IsDepthFormat(format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        if (IsStencilFormat(format)) {
            expected |= VK_IMAGE_ASPECT_STENCIL_BIT;
        }

        CHECK(ToVkImageAspect(ToVkFormat(format)) == expected);
    }

    CHECK(ToVkImageAspect(VK_FORMAT_D32_SFLOAT) == VK_IMAGE_ASPECT_DEPTH_BIT);
    CHECK(ToVkImageAspect(VK_FORMAT_D32_SFLOAT_S8_UINT) == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT));
}
