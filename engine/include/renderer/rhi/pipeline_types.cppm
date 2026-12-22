module;

#include "vulkyrie_macros.h"

export module vulkyrie.renderer.rhi.pipeline_types;

import vulkyrie.renderer.rhi.formats;
import vulkyrie.renderer.rhi.rhi_types;
import vulkyrie.renderer.rhi.shader_types;
import vulkyrie.types;
import vulkyrie.core.types.static_string;
import vulkyrie.core.utilities.hash_builder;

export namespace Vulkyrie {

    enum class PrimitiveTopology : u8 { PointList, LineList, LineStrip, TriangleList, TriangleStrip, PatchList };
    enum class CullMode : u8 { None, Front, Back, FrontAndBack };
    enum class FrontFace : u8 { CounterClockwise, Clockwise };
    enum class PolygonFillMode : u8 { Fill, Line, Point };
    enum class BlendOp : u8 { Add, Subtract, ReverseSubtract, Min, Max };
    enum class BlendFactor : u8 {
        Zero,
        One,
        SrcColor,
        OneMinusSrcColor,
        DstColor,
        OneMinusDstColor,
        SrcAlpha,
        OneMinusSrcAlpha,
        DstAlpha,
        OneMinusDstAlpha,
        ConstantColor,
        OneMinusConstantColor,
        ConstantAlpha,
        OneMinusConstantAlpha,
        SrcAlphaSaturate,
        Src1Color,
        OneMinusSrc1Color,
        Src1Alpha,
        OneMinusSrc1Alpha,
    };

    struct RasterState final {
        f32 DepthBiasConstant{ 0.0f };
        f32 DepthBiasSlope{ 0.0f };
        CullMode Cull{ CullMode::Back };
        Vulkyrie::FrontFace FrontFace{ FrontFace::CounterClockwise };
        PolygonFillMode FillMode{ PolygonFillMode::Fill };
        bool DepthClamp{ false };
        bool DepthBiasEnabled{ false };
    };

    struct DepthStencilState final {
        bool DepthTest{ false };
        bool DepthWrite{ false };
        CompareOp DepthCompare{ CompareOp::GreaterEqual };
        bool StencilTest{ false };
    };

    struct BlendState final {
        bool Enable{ false };
        BlendFactor SrcColor{ BlendFactor::One };
        BlendFactor DstColor{ BlendFactor::Zero };
        BlendOp ColorOp{ BlendOp::Add };
        BlendFactor SrcAlpha{ BlendFactor::One };
        BlendFactor DstAlpha{ BlendFactor::Zero };
        BlendOp AlphaOp{ BlendOp::Add };
        u8 WriteMask{ 0xF };
    };

    inline constexpr u32 kMaxColorAttachments = 8;

    struct RenderTargetLayout final {
        Format ColorFormats[kMaxColorAttachments]{};
        u32 ColorCount{ 0 };
        Format DepthFormat{ Format::Undefined };
        SampleCount Samples{ SampleCount::None };
    };

    struct GraphicsPipelineDescriptor final {
        ShaderKey TaskShader{};
        ShaderKey MeshShader{};
        ShaderKey VertexShader{};
        ShaderKey TessellationControlShader{};
        ShaderKey TessellationEvaluationShader{};
        ShaderKey FragmentShader{};

        PrimitiveTopology Topology{ PrimitiveTopology::TriangleList };
        u32 PatchControlPoints{ 0 };
        RasterState Raster{};
        DepthStencilState DepthStencil{};
        BlendState Blends[kMaxColorAttachments]{};
        Vulkyrie::RenderTargetLayout RenderTargetLayout{};
        u32 PushConstantBytes{ 0 };

#if defined(VE_VK_ENABLE_VALIDATION)
        StaticString DebugName{ "GraphicsPipeline" }; // not hashed
#endif
    };

    struct ComputePipelineDescriptor final {
        ShaderKey ComputeShader{};
        u32 PushConstantBytes{ 0 };

#if defined(VE_VK_ENABLE_VALIDATION)
        StaticString DebugName{ "ComputePipeline" }; // not hashed
#endif
    };

    [[nodiscard]] VE_INLINE constexpr u64 HashDescriptor(const GraphicsPipelineDescriptor &d) noexcept {
        HashBuilder hb;

        hb.Value(d.TaskShader.SourceHash)
            .Value(d.TaskShader.DefineHash)
            .Value(d.TaskShader.ShaderStage)
            .Value(d.TaskShader.ShaderTarget)
            .Value(d.MeshShader.SourceHash)
            .Value(d.MeshShader.DefineHash)
            .Value(d.MeshShader.ShaderStage)
            .Value(d.MeshShader.ShaderTarget)
            .Value(d.VertexShader.SourceHash)
            .Value(d.VertexShader.DefineHash)
            .Value(d.VertexShader.ShaderStage)
            .Value(d.VertexShader.ShaderTarget)
            .Value(d.TessellationControlShader.SourceHash)
            .Value(d.TessellationControlShader.DefineHash)
            .Value(d.TessellationControlShader.ShaderStage)
            .Value(d.TessellationControlShader.ShaderTarget)
            .Value(d.TessellationEvaluationShader.SourceHash)
            .Value(d.TessellationEvaluationShader.DefineHash)
            .Value(d.TessellationEvaluationShader.ShaderStage)
            .Value(d.TessellationEvaluationShader.ShaderTarget)
            .Value(d.FragmentShader.SourceHash)
            .Value(d.FragmentShader.DefineHash)
            .Value(d.FragmentShader.ShaderStage)
            .Value(d.FragmentShader.ShaderTarget)
            .Value(d.Topology)
            .Value(d.PatchControlPoints)
            .Value(d.Raster.DepthBiasConstant)
            .Value(d.Raster.DepthBiasSlope)
            .Value(d.Raster.Cull)
            .Value(d.Raster.FrontFace)
            .Value(d.Raster.FillMode)
            .Value(d.Raster.DepthClamp)
            .Value(d.Raster.DepthBiasEnabled)
            .Value(d.DepthStencil.DepthTest)
            .Value(d.DepthStencil.DepthWrite)
            .Value(d.DepthStencil.DepthCompare)
            .Value(d.DepthStencil.StencilTest);

        for (usize i = 0; i < kMaxColorAttachments; ++i) {
            hb.Value(d.Blends[i].Enable)
                .Value(d.Blends[i].SrcColor)
                .Value(d.Blends[i].DstColor)
                .Value(d.Blends[i].ColorOp)
                .Value(d.Blends[i].SrcAlpha)
                .Value(d.Blends[i].DstAlpha)
                .Value(d.Blends[i].AlphaOp)
                .Value(d.Blends[i].WriteMask);
        }

        for (usize i = 0; i < kMaxColorAttachments; ++i) {
            hb.Value(d.RenderTargetLayout.ColorFormats[i]);
        }

        return hb.Value(d.RenderTargetLayout.ColorCount)
            .Value(d.RenderTargetLayout.DepthFormat)
            .Value(d.RenderTargetLayout.Samples)
            .Value(d.PushConstantBytes)
            .Finish();
    }

    [[nodiscard]] VE_INLINE constexpr u64 HashDescriptor(const ComputePipelineDescriptor &d) noexcept {
        HashBuilder hb;

        return hb.Value(d.ComputeShader.SourceHash)
            .Value(d.ComputeShader.DefineHash)
            .Value(d.ComputeShader.ShaderStage)
            .Value(d.ComputeShader.ShaderTarget)
            .Value(d.PushConstantBytes)
            .Finish();
    }

} // namespace Vulkyrie
