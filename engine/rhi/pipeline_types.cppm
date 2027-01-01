module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.rhi.pipeline_types;

import vulkyrie.rhi.formats;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.shader_types;
import vulkyrie.core.types;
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

        friend constexpr bool operator==(const RasterState &, const RasterState &) = default;
    };

    struct DepthStencilState final {
        bool DepthTest{ false };
        bool DepthWrite{ false };
        CompareOp DepthCompare{ CompareOp::GreaterEqual };
        bool StencilTest{ false };

        friend constexpr bool operator==(const DepthStencilState &, const DepthStencilState &) = default;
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

        friend constexpr bool operator==(const BlendState &, const BlendState &) = default;
    };

    inline constexpr u32 kMaxColorAttachments = 8;

    struct RenderTargetLayout final {
        Format ColorFormats[kMaxColorAttachments]{};
        u32 ColorCount{ 0 };
        Format DepthFormat{ Format::Undefined };
        SampleCount Samples{ SampleCount::None };

        friend constexpr bool operator==(const RenderTargetLayout &, const RenderTargetLayout &) = default;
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

        friend constexpr bool operator==(const GraphicsPipelineDescriptor &, const GraphicsPipelineDescriptor &) = default;
    };

    struct ComputePipelineDescriptor final {
        ShaderKey ComputeShader{};
        u32 PushConstantBytes{ 0 };

        friend constexpr bool operator==(const ComputePipelineDescriptor &, const ComputePipelineDescriptor &) = default;
    };

    // The defaulted `operator==` is used here so that this module defines it, because GCC 16 crashes otherwise.
    static_assert(ComputePipelineDescriptor{} == ComputePipelineDescriptor{});
    static_assert(GraphicsPipelineDescriptor{} == GraphicsPipelineDescriptor{});

    [[nodiscard]] VE_INLINE constexpr u64 HashDescriptor(const GraphicsPipelineDescriptor &d) noexcept {
        HashBuilder hb;

        hb.Value(d.TaskShader.SourceHash)
            .Value(d.TaskShader.ShaderStage)
            .Value(d.TaskShader.ShaderTarget)
            .Value(d.MeshShader.SourceHash)
            .Value(d.MeshShader.ShaderStage)
            .Value(d.MeshShader.ShaderTarget)
            .Value(d.VertexShader.SourceHash)
            .Value(d.VertexShader.ShaderStage)
            .Value(d.VertexShader.ShaderTarget)
            .Value(d.TessellationControlShader.SourceHash)
            .Value(d.TessellationControlShader.ShaderStage)
            .Value(d.TessellationControlShader.ShaderTarget)
            .Value(d.TessellationEvaluationShader.SourceHash)
            .Value(d.TessellationEvaluationShader.ShaderStage)
            .Value(d.TessellationEvaluationShader.ShaderTarget)
            .Value(d.FragmentShader.SourceHash)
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

        return hb.Value(d.ComputeShader.SourceHash).Value(d.ComputeShader.ShaderStage).Value(d.ComputeShader.ShaderTarget).Value(d.PushConstantBytes).Finish();
    }

    /** @brief Lets an `std::unordered_map` use a pipeline description as its key. */
    struct PipelineDescriptorHasher final {
        /** @brief Returns `HashDescriptor(descriptor)`.
         * @param descriptor The graphics or compute description to hash. */
        [[nodiscard]] VE_INLINE usize operator()(const auto &descriptor) const noexcept {
            return HashDescriptor(descriptor);
        }
    };

} // namespace Vulkyrie
