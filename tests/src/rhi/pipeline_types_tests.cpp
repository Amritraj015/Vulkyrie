#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.shader_types;

using namespace Vulkyrie;

namespace {

    /** @brief Checks that each change results in a descriptor that differs from the default one and from all others,
     * and that it also has a different hash. */
    template <typename TDescriptor> void checkEveryChange(std::span<void (*const)(TDescriptor &)> changes) {
        std::vector<TDescriptor> descriptors{ TDescriptor{} };

        for (void (*const change)(TDescriptor &) : changes) {
            change(descriptors.emplace_back());
        }

        for (usize i = 0; i < descriptors.size(); ++i) {
            for (usize j = 0; j < descriptors.size(); ++j) {
                CAPTURE(i, j);
                CHECK((descriptors[i] == descriptors[j]) == (i == j));
                CHECK((HashDescriptor(descriptors[i]) == HashDescriptor(descriptors[j])) == (i == j));
            }
        }
    }

    /** @brief Changes one field of the key of a shader.
     * @tparam Shader The key to change. */
    template <auto Shader> void changeSource(auto &descriptor) {
        (descriptor.*Shader).SourceHash = 1;
    }

    template <auto Shader> void changeStage(auto &descriptor) {
        (descriptor.*Shader).ShaderStage = ShaderStage::Vertex;
    }

    template <auto Shader> void changeTarget(auto &descriptor) {
        (descriptor.*Shader).ShaderTarget = ShaderTarget::SpirV;
    }

} // namespace

TEST_CASE("GraphicsPipelineDescriptor - every field tells two descriptions apart", "[rhi][pipelinetypes]") {
    using D = GraphicsPipelineDescriptor;

    std::vector<void (*)(D &)> changes{
        &changeSource<&D::TaskShader>,
        &changeStage<&D::TaskShader>,
        &changeTarget<&D::TaskShader>,
        &changeSource<&D::MeshShader>,
        &changeStage<&D::MeshShader>,
        &changeTarget<&D::MeshShader>,
        &changeSource<&D::VertexShader>,
        &changeStage<&D::VertexShader>,
        &changeTarget<&D::VertexShader>,
        &changeSource<&D::TessellationControlShader>,
        &changeStage<&D::TessellationControlShader>,
        &changeTarget<&D::TessellationControlShader>,
        &changeSource<&D::TessellationEvaluationShader>,
        &changeStage<&D::TessellationEvaluationShader>,
        &changeTarget<&D::TessellationEvaluationShader>,
        &changeSource<&D::FragmentShader>,
        &changeStage<&D::FragmentShader>,
        &changeTarget<&D::FragmentShader>,

        [](D &d) { d.Topology = PrimitiveTopology::LineList; },
        [](D &d) { d.PatchControlPoints = 3; },
        [](D &d) { d.PushConstantBytes = 16; },

        [](D &d) { d.Raster.DepthBiasConstant = 1.0f; },
        [](D &d) { d.Raster.DepthBiasSlope = 1.0f; },
        [](D &d) { d.Raster.Cull = CullMode::Front; },
        [](D &d) { d.Raster.FrontFace = FrontFace::Clockwise; },
        [](D &d) { d.Raster.FillMode = PolygonFillMode::Line; },
        [](D &d) { d.Raster.DepthClamp = true; },
        [](D &d) { d.Raster.DepthBiasEnabled = true; },

        [](D &d) { d.DepthStencil.DepthTest = true; },
        [](D &d) { d.DepthStencil.DepthWrite = true; },
        [](D &d) { d.DepthStencil.DepthCompare = CompareOp::Less; },
        [](D &d) { d.DepthStencil.StencilTest = true; },

        [](D &d) { d.RenderTargetLayout.ColorCount = 1; },
        [](D &d) { d.RenderTargetLayout.DepthFormat = Format::D32Float; },
        [](D &d) { d.RenderTargetLayout.Samples = SampleCount::X4; },
        [](D &d) { d.RenderTargetLayout.ColorFormats[0] = Format::RGBA8Unorm; },
        [](D &d) { d.RenderTargetLayout.ColorFormats[kMaxColorAttachments - 1] = Format::RGBA8Unorm; },
    };

    // Change the first and the last attachment. This detects a loop that stops too early.
    changes.append_range(std::array<void (*)(D &), 16>{
        [](D &d) { d.Blends[0].Enable = true; },
        [](D &d) { d.Blends[0].SrcColor = BlendFactor::SrcAlpha; },
        [](D &d) { d.Blends[0].DstColor = BlendFactor::SrcAlpha; },
        [](D &d) { d.Blends[0].ColorOp = BlendOp::Max; },
        [](D &d) { d.Blends[0].SrcAlpha = BlendFactor::SrcAlpha; },
        [](D &d) { d.Blends[0].DstAlpha = BlendFactor::SrcAlpha; },
        [](D &d) { d.Blends[0].AlphaOp = BlendOp::Max; },
        [](D &d) { d.Blends[0].WriteMask = 0x7; },
        [](D &d) { d.Blends[kMaxColorAttachments - 1].Enable = true; },
        [](D &d) { d.Blends[kMaxColorAttachments - 1].SrcColor = BlendFactor::SrcAlpha; },
        [](D &d) { d.Blends[kMaxColorAttachments - 1].DstColor = BlendFactor::SrcAlpha; },
        [](D &d) { d.Blends[kMaxColorAttachments - 1].ColorOp = BlendOp::Max; },
        [](D &d) { d.Blends[kMaxColorAttachments - 1].SrcAlpha = BlendFactor::SrcAlpha; },
        [](D &d) { d.Blends[kMaxColorAttachments - 1].DstAlpha = BlendFactor::SrcAlpha; },
        [](D &d) { d.Blends[kMaxColorAttachments - 1].AlphaOp = BlendOp::Max; },
        [](D &d) { d.Blends[kMaxColorAttachments - 1].WriteMask = 0x7; },
    });

    checkEveryChange<D>(changes);
}

TEST_CASE("ComputePipelineDescriptor - every field tells two descriptions apart", "[rhi][pipelinetypes]") {
    using D = ComputePipelineDescriptor;

    const std::vector<void (*)(D &)> changes{
        &changeSource<&D::ComputeShader>,
        &changeStage<&D::ComputeShader>,
        &changeTarget<&D::ComputeShader>,
        [](D &d) { d.PushConstantBytes = 16; },
    };

    checkEveryChange<D>(changes);
}
