module;

#include "vulkyrie_macros.hpp"

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_utilities;

import std;
import vulkyrie.core.logger;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.rendering_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.resource_types;

namespace Vulkyrie {

    namespace detail {

        struct FormatPair final {
            Format rhi;
            VkFormat vk;
        };

        constexpr usize kFormatCount = static_cast<usize>(Format::Count);

        // This table has one row for each Format, in the order of the enum. Each row also names its Format, so that the
        // order can be checked. The assert on the number of rows isn't enough. It can't detect a format that was added
        // in the middle of the enum while its row was added at the end of this table, and every format after it would
        // then get the value of its neighbor.
        constexpr FormatPair kFormats[] = {
            { Format::Undefined, VK_FORMAT_UNDEFINED },

            { Format::R8Unorm, VK_FORMAT_R8_UNORM },
            { Format::R8Uint, VK_FORMAT_R8_UINT },
            { Format::RG8Unorm, VK_FORMAT_R8G8_UNORM },
            { Format::RGBA8Unorm, VK_FORMAT_R8G8B8A8_UNORM },
            { Format::RGBA8Srgb, VK_FORMAT_R8G8B8A8_SRGB },
            { Format::RGBA8Uint, VK_FORMAT_R8G8B8A8_UINT },
            { Format::BGRA8Unorm, VK_FORMAT_B8G8R8A8_UNORM },
            { Format::BGRA8Srgb, VK_FORMAT_B8G8R8A8_SRGB },

            { Format::R16Uint, VK_FORMAT_R16_UINT },
            { Format::R16Float, VK_FORMAT_R16_SFLOAT },
            { Format::RG16Snorm, VK_FORMAT_R16G16_SNORM },
            { Format::RG16Float, VK_FORMAT_R16G16_SFLOAT },
            { Format::RGBA16Float, VK_FORMAT_R16G16B16A16_SFLOAT },

            { Format::R32Uint, VK_FORMAT_R32_UINT },
            { Format::R32Float, VK_FORMAT_R32_SFLOAT },
            { Format::RG32Float, VK_FORMAT_R32G32_SFLOAT },
            { Format::RGB32Float, VK_FORMAT_R32G32B32_SFLOAT },
            { Format::RGBA32Float, VK_FORMAT_R32G32B32A32_SFLOAT },

            // This is B10G11R11, which is the order of the components in memory. The name of the RHI format follows
            // DXGI's R11G11B10, which lists the components in the opposite order.
            { Format::R11G11B10Float, VK_FORMAT_B10G11R11_UFLOAT_PACK32 },
            // This is A2B10G10R10 and not A2R10G10B10. It has the component order that DXGI calls R10G10B10A2, and that
            // every packing function in the engine uses.
            { Format::RGB10A2Unorm, VK_FORMAT_A2B10G10R10_UNORM_PACK32 },
            { Format::RGB9E5Float, VK_FORMAT_E5B9G9R9_UFLOAT_PACK32 },

            { Format::D16Unorm, VK_FORMAT_D16_UNORM },
            { Format::D32Float, VK_FORMAT_D32_SFLOAT },
            { Format::D24UnormS8Uint, VK_FORMAT_D24_UNORM_S8_UINT },
            { Format::D32FloatS8Uint, VK_FORMAT_D32_SFLOAT_S8_UINT },

            // BC1 maps to the RGBA variant and not to BC1_RGB. Both need 8 bytes per block, but the RGB variant ignores
            // the 1-bit alpha, so the RGBA variant can do more at the same cost.
            { Format::BC1Unorm, VK_FORMAT_BC1_RGBA_UNORM_BLOCK },
            { Format::BC1Srgb, VK_FORMAT_BC1_RGBA_SRGB_BLOCK },
            { Format::BC3Unorm, VK_FORMAT_BC3_UNORM_BLOCK },
            { Format::BC3Srgb, VK_FORMAT_BC3_SRGB_BLOCK },
            { Format::BC4Unorm, VK_FORMAT_BC4_UNORM_BLOCK },
            { Format::BC5Unorm, VK_FORMAT_BC5_UNORM_BLOCK },
            { Format::BC6HFloat, VK_FORMAT_BC6H_UFLOAT_BLOCK },
            { Format::BC7Unorm, VK_FORMAT_BC7_UNORM_BLOCK },
            { Format::BC7Srgb, VK_FORMAT_BC7_SRGB_BLOCK },
        };

        static_assert(std::size(kFormats) == kFormatCount,
                      "The Format table has drifted from the enum. Add the row rather than letting "
                      "the new format fall through to VK_FORMAT_UNDEFINED.");

        consteval bool RowsMatchEnum() {
            for (usize i = 0; i < kFormatCount; ++i) {
                if (static_cast<usize>(kFormats[i].rhi) != i) return false;
            }

            return true;
        }

        static_assert(RowsMatchEnum(), "kFormats is not in Format declaration order; row i must carry enum value i");

        consteval usize ReverseSize() {
            usize hi = 0;

            for (const FormatPair &e : kFormats) {
                const auto v = static_cast<usize>(e.vk);
                if (v > hi) hi = v;
            }

            return hi + 1;
        }

        consteval auto MakeReverse() {
            // All entries start as 0, which is Format::Undefined. That is the right result for every VkFormat that this
            // backend doesn't use.
            std::array<Format, ReverseSize()> t{};

            for (const FormatPair &e : kFormats) t[static_cast<usize>(e.vk)] = e.rhi;

            return t;
        }

        // The size is determined by the largest core VkFormat above. Formats from extensions have numbers from
        // 1000000000 on, and the bounds check in the lookup below rejects them.
        constexpr auto kReverseFormats = MakeReverse();

        // One entry for each bit of PipelineStage, in the order of the enum, because ToVkFlags uses the number of the
        // bit as the index.
        constexpr std::array kPipelineStages{
            VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT,
            VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT,
            VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
            VK_PIPELINE_STAGE_2_TESSELLATION_CONTROL_SHADER_BIT,
            VK_PIPELINE_STAGE_2_TESSELLATION_EVALUATION_SHADER_BIT,
            VK_PIPELINE_STAGE_2_GEOMETRY_SHADER_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT,
            VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT,
            VK_PIPELINE_STAGE_2_MESH_SHADER_BIT_EXT,
            VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR,
            VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            VK_PIPELINE_STAGE_2_COPY_BIT,
            VK_PIPELINE_STAGE_2_BLIT_BIT,
            VK_PIPELINE_STAGE_2_RESOLVE_BIT,
            VK_PIPELINE_STAGE_2_CLEAR_BIT,
            VK_PIPELINE_STAGE_2_HOST_BIT,
            VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        };

        // One entry for each bit of AccessFlags, in the order of the enum.
        constexpr std::array kAccessFlags{
            VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT,
            VK_ACCESS_2_INDEX_READ_BIT,
            VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT,
            VK_ACCESS_2_UNIFORM_READ_BIT,
            VK_ACCESS_2_INPUT_ATTACHMENT_READ_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_ACCESS_2_HOST_READ_BIT,
            VK_ACCESS_2_HOST_WRITE_BIT,
            VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR,
            VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
            VK_ACCESS_2_MEMORY_READ_BIT,
            VK_ACCESS_2_MEMORY_WRITE_BIT,
        };

        /** @brief Converts every set bit with a table, and combines the results.
         * @param bits The bits to convert.
         * @param table The Vulkan flag for each bit, starting with bit 0.
         * @returns The combined flags. They are 0 if no bit is set.
         */
        template <usize Count> [[nodiscard]] constexpr VkFlags64 ToVkFlags(u32 bits, const std::array<VkFlags64, Count> &table) noexcept {
            VkFlags64 flags = 0;

            for (; 0 != bits; bits &= bits - 1) {
                const auto bit = static_cast<usize>(std::countr_zero(bits));
                VASSERT(bit < Count, "Bit {} has no Vulkan equivalent.", bit);

                flags |= table[bit];
            }

            return flags;
        }

    } // namespace detail

    /** @brief Converts RHI texture dimensions to the type of a Vulkan view that covers the whole image.
     * @param dimensions The dimensions to convert.
     * @returns The matching VkImageViewType.
     */
    [[nodiscard]] VE_INLINE constexpr VkImageViewType ToVkImageViewType(TextureDimensions dimensions) noexcept {
        switch (dimensions) {
            case TextureDimensions::Texture1D:
                return VK_IMAGE_VIEW_TYPE_1D;
            case TextureDimensions::Texture1DArray:
                return VK_IMAGE_VIEW_TYPE_1D_ARRAY;
            case TextureDimensions::Texture2D:
                return VK_IMAGE_VIEW_TYPE_2D;
            case TextureDimensions::Texture2DArray:
                return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            case TextureDimensions::Texture3D:
                return VK_IMAGE_VIEW_TYPE_3D;
            case TextureDimensions::CubeMap:
                return VK_IMAGE_VIEW_TYPE_CUBE;
            case TextureDimensions::CubeMapArray:
                return VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
        }

        std::unreachable();
    }

    /** @brief Returns whether an image of the given dimensions can have this many layers.
     * @param dimensions The dimensions of the image.
     * @param layers The number of layers to check.
     * @returns True in the following cases:
     * - An array has at least 1 layer.
     * - A cube map has 6 layers.
     * - An array of cube maps has a multiple of 6 layers.
     * - Any other image has 1 layer.
     */
    [[nodiscard]] VE_INLINE constexpr bool HasValidLayers(TextureDimensions dimensions, u32 layers) noexcept {
        switch (dimensions) {
            case TextureDimensions::Texture1D:
            case TextureDimensions::Texture2D:
            case TextureDimensions::Texture3D:
                return 1 == layers;
            case TextureDimensions::Texture1DArray:
            case TextureDimensions::Texture2DArray:
                return layers > 0;
            case TextureDimensions::CubeMap:
                return 6 == layers;
            case TextureDimensions::CubeMapArray:
                return layers > 0 && 0 == layers % 6;
        }

        return false;
    }

    /** @brief Converts an RHI format to the Vulkan format that the backend creates resources with.
     * @param format The format to convert.
     * @returns The matching VkFormat, which is VK_FORMAT_UNDEFINED for Format::Undefined.
     */
    [[nodiscard]] VE_INLINE constexpr VkFormat ToVkFormat(Format format) noexcept {
        VASSERT(static_cast<usize>(format) < detail::kFormatCount, "Format index {} is out of range", static_cast<usize>(format));
        return detail::kFormats[static_cast<usize>(format)].vk;
    }

    /** @brief Converts a Vulkan format to the matching RHI format.
     * @param format The format to convert, from a query of the surface or the capabilities.
     * @returns The matching Format, or Format::Undefined if the RHI doesn't have it.
     */
    [[nodiscard]] VE_INLINE constexpr Format ToRhiFormat(VkFormat format) noexcept {
        const auto v = static_cast<usize>(format);
        if (v >= detail::kReverseFormats.size()) return Format::Undefined;
        return detail::kReverseFormats[v];
    }

    /** @brief Converts an RHI sample count to the Vulkan sample count.
     * @param s The sample count to convert.
     * @returns The matching flag, which is VK_SAMPLE_COUNT_1_BIT for SampleCount::None.
     */
    [[nodiscard]] VE_INLINE constexpr VkSampleCountFlagBits ToVkSampleCount(SampleCount s) noexcept {
        switch (s) {
            case SampleCount::X1:
                return VK_SAMPLE_COUNT_1_BIT;
            case SampleCount::X2:
                return VK_SAMPLE_COUNT_2_BIT;
            case SampleCount::X4:
                return VK_SAMPLE_COUNT_4_BIT;
            case SampleCount::X8:
                return VK_SAMPLE_COUNT_8_BIT;
            case SampleCount::X16:
                return VK_SAMPLE_COUNT_16_BIT;
            case SampleCount::X32:
                return VK_SAMPLE_COUNT_32_BIT;
            case SampleCount::X64:
                return VK_SAMPLE_COUNT_64_BIT;
            // This is a combination of several sample counts, and no pipeline can be created with that.
            default:
                return VK_SAMPLE_COUNT_1_BIT;
        }
    }

    /** @brief Describes an image for Vulkan. The result is used to create the image, and to ask how much memory it
     * needs.
     * @param descriptor The image to describe. Its layers must pass `HasValidLayers`, and the width and height of a
     * cube map must be equal.
     * @returns The create info for an image that only the GPU reads and writes.
     */
    [[nodiscard]] VE_INLINE constexpr VkImageCreateInfo ToVkImageCreateInfo(const TextureDescriptor &descriptor) noexcept {
        const bool isCube = TextureDimensions::CubeMap == descriptor.Dimension || TextureDimensions::CubeMapArray == descriptor.Dimension;

        VASSERT(HasValidLayers(descriptor.Dimension, descriptor.Layers),
                "TextureDimensions value {} can't have {} layers.",
                std::to_underlying(descriptor.Dimension),
                descriptor.Layers);
        VASSERT(!isCube || descriptor.Extents.Width == descriptor.Extents.Height,
                "A cube map's faces must be square, not {}x{}.",
                descriptor.Extents.Width,
                descriptor.Extents.Height);

        VkImageCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.flags = isCube ? VkImageCreateFlags{ VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT } : VkImageCreateFlags{ 0 };
        info.format = ToVkFormat(descriptor.Format);
        info.extent = { .width = descriptor.Extents.Width, .height = descriptor.Extents.Height, .depth = descriptor.Extents.Depth };
        info.mipLevels = descriptor.Mips;
        info.arrayLayers = descriptor.Layers;
        info.samples = ToVkSampleCount(descriptor.Samples);
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        switch (descriptor.Dimension) {
            case TextureDimensions::Texture1D:
            case TextureDimensions::Texture1DArray:
                info.imageType = VK_IMAGE_TYPE_1D;
                break;
            // The faces of a cube map are 2D layers.
            case TextureDimensions::Texture2D:
            case TextureDimensions::Texture2DArray:
            case TextureDimensions::CubeMap:
            case TextureDimensions::CubeMapArray:
                info.imageType = VK_IMAGE_TYPE_2D;
                break;
            case TextureDimensions::Texture3D:
                info.imageType = VK_IMAGE_TYPE_3D;
                break;
        }

        if (HasFlag(descriptor.Usage, TextureUsage::Sampled)) info.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
        if (HasFlag(descriptor.Usage, TextureUsage::Storage)) info.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
        if (HasFlag(descriptor.Usage, TextureUsage::RenderTarget)) info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (HasFlag(descriptor.Usage, TextureUsage::DepthStencil)) info.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        if (HasFlag(descriptor.Usage, TextureUsage::CopySrc)) info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if (HasFlag(descriptor.Usage, TextureUsage::CopyDst)) info.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (HasFlag(descriptor.Usage, TextureUsage::TransientAttach)) info.usage |= VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;

        return info;
    }

    /** @brief Describes a buffer for Vulkan. The result is used to create the buffer, and to ask how much memory it
     * needs.
     * @param descriptor The buffer to describe. Its `Domain` isn't part of the create info, because it only affects the
     * memory and not the buffer.
     * @returns The create info, with one usage flag for each usage.
     */
    [[nodiscard]] VE_INLINE constexpr VkBufferCreateInfo ToVkBufferCreateInfo(const BufferDescriptor &descriptor) noexcept {
        VkBufferCreateInfo bufferCreateInfo{};
        bufferCreateInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferCreateInfo.size = descriptor.Size;

        if (HasFlag(descriptor.Usage, BufferUsage::Vertex)) bufferCreateInfo.usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
        if (HasFlag(descriptor.Usage, BufferUsage::Index)) bufferCreateInfo.usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
        if (HasFlag(descriptor.Usage, BufferUsage::Uniform)) bufferCreateInfo.usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        if (HasFlag(descriptor.Usage, BufferUsage::Storage)) bufferCreateInfo.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if (HasFlag(descriptor.Usage, BufferUsage::Indirect)) bufferCreateInfo.usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
        if (HasFlag(descriptor.Usage, BufferUsage::CopySrc)) bufferCreateInfo.usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        if (HasFlag(descriptor.Usage, BufferUsage::CopyDst)) bufferCreateInfo.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (HasFlag(descriptor.Usage, BufferUsage::DeviceAddress)) bufferCreateInfo.usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

        return bufferCreateInfo;
    }

    /** @brief Converts an RHI cull mode to the Vulkan cull mode.
     * @param m The cull mode to convert.
     * @returns The matching flags.
     */
    [[nodiscard]] VE_INLINE constexpr VkCullModeFlags ToVkCullMode(CullMode m) noexcept {
        switch (m) {
            case CullMode::None:
                return VK_CULL_MODE_NONE;
            case CullMode::Front:
                return VK_CULL_MODE_FRONT_BIT;
            case CullMode::Back:
                return VK_CULL_MODE_BACK_BIT;
            case CullMode::FrontAndBack:
                return VK_CULL_MODE_FRONT_AND_BACK;
        }

        std::unreachable();
    }

    /** @brief Converts an RHI comparison to the Vulkan compare op.
     * @param op The comparison to convert.
     * @returns The matching VkCompareOp.
     */
    [[nodiscard]] VE_INLINE constexpr VkCompareOp ToVkCompareOp(CompareOp op) noexcept {
        switch (op) {
            case CompareOp::Never:
                return VK_COMPARE_OP_NEVER;
            case CompareOp::Less:
                return VK_COMPARE_OP_LESS;
            case CompareOp::Equal:
                return VK_COMPARE_OP_EQUAL;
            case CompareOp::LessEqual:
                return VK_COMPARE_OP_LESS_OR_EQUAL;
            case CompareOp::Greater:
                return VK_COMPARE_OP_GREATER;
            case CompareOp::NotEqual:
                return VK_COMPARE_OP_NOT_EQUAL;
            case CompareOp::GreaterEqual:
                return VK_COMPARE_OP_GREATER_OR_EQUAL;
            case CompareOp::Always:
                return VK_COMPARE_OP_ALWAYS;
        }

        std::unreachable();
    }

    /** @brief Converts an RHI blend factor to the Vulkan blend factor.
     * @param f The blend factor to convert.
     * @returns The matching VkBlendFactor.
     */
    [[nodiscard]] VE_INLINE constexpr VkBlendFactor ToVkBlendFactor(BlendFactor f) noexcept {
        switch (f) {
            case BlendFactor::Zero:
                return VK_BLEND_FACTOR_ZERO;
            case BlendFactor::One:
                return VK_BLEND_FACTOR_ONE;
            case BlendFactor::SrcColor:
                return VK_BLEND_FACTOR_SRC_COLOR;
            case BlendFactor::OneMinusSrcColor:
                return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
            case BlendFactor::DstColor:
                return VK_BLEND_FACTOR_DST_COLOR;
            case BlendFactor::OneMinusDstColor:
                return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
            case BlendFactor::SrcAlpha:
                return VK_BLEND_FACTOR_SRC_ALPHA;
            case BlendFactor::OneMinusSrcAlpha:
                return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            case BlendFactor::DstAlpha:
                return VK_BLEND_FACTOR_DST_ALPHA;
            case BlendFactor::OneMinusDstAlpha:
                return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
            case BlendFactor::ConstantColor:
                return VK_BLEND_FACTOR_CONSTANT_COLOR;
            case BlendFactor::OneMinusConstantColor:
                return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
            case BlendFactor::ConstantAlpha:
                return VK_BLEND_FACTOR_CONSTANT_ALPHA;
            case BlendFactor::OneMinusConstantAlpha:
                return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
            case BlendFactor::SrcAlphaSaturate:
                return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
            case BlendFactor::Src1Color:
                return VK_BLEND_FACTOR_SRC1_COLOR;
            case BlendFactor::OneMinusSrc1Color:
                return VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR;
            case BlendFactor::Src1Alpha:
                return VK_BLEND_FACTOR_SRC1_ALPHA;
            case BlendFactor::OneMinusSrc1Alpha:
                return VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
        }

        std::unreachable();
    }

    /** @brief Converts an RHI blend equation to the Vulkan blend op.
     * @param op The blend equation to convert.
     * @returns The matching VkBlendOp.
     */
    [[nodiscard]] VE_INLINE constexpr VkBlendOp ToVkBlendOp(BlendOp op) noexcept {
        switch (op) {
            case BlendOp::Add:
                return VK_BLEND_OP_ADD;
            case BlendOp::Subtract:
                return VK_BLEND_OP_SUBTRACT;
            case BlendOp::ReverseSubtract:
                return VK_BLEND_OP_REVERSE_SUBTRACT;
            case BlendOp::Min:
                return VK_BLEND_OP_MIN;
            case BlendOp::Max:
                return VK_BLEND_OP_MAX;
        }

        std::unreachable();
    }

    /** @brief Converts an RHI primitive topology to the Vulkan topology.
     * @param t The topology to convert.
     * @returns The matching VkPrimitiveTopology.
     */
    [[nodiscard]] VE_INLINE constexpr VkPrimitiveTopology ToVkTopology(PrimitiveTopology t) noexcept {
        switch (t) {
            case PrimitiveTopology::PointList:
                return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
            case PrimitiveTopology::LineList:
                return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
            case PrimitiveTopology::LineStrip:
                return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
            case PrimitiveTopology::TriangleList:
                return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            case PrimitiveTopology::TriangleStrip:
                return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
            case PrimitiveTopology::PatchList:
                return VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
        }

        std::unreachable();
    }

    /** @brief Converts an RHI fill mode to the Vulkan polygon mode.
     * @param m The fill mode to convert.
     * @returns The matching VkPolygonMode.
     */
    [[nodiscard]] VE_INLINE constexpr VkPolygonMode ToVkPolygonMode(PolygonFillMode m) noexcept {
        switch (m) {
            case PolygonFillMode::Fill:
                return VK_POLYGON_MODE_FILL;
            case PolygonFillMode::Line:
                return VK_POLYGON_MODE_LINE;
            case PolygonFillMode::Point:
                return VK_POLYGON_MODE_POINT;
        }

        std::unreachable();
    }

    /** @brief Converts an RHI winding order to the Vulkan front face.
     * @param f The winding order to convert.
     * @returns The matching VkFrontFace.
     */
    [[nodiscard]] VE_INLINE constexpr VkFrontFace ToVkFrontFace(FrontFace f) noexcept {
        switch (f) {
            case FrontFace::CounterClockwise:
                return VK_FRONT_FACE_COUNTER_CLOCKWISE;
            case FrontFace::Clockwise:
                return VK_FRONT_FACE_CLOCKWISE;
        }

        std::unreachable();
    }

    /** @brief Converts an RHI filter to the Vulkan filter.
     * @param filter The filter to convert.
     * @returns The matching VkFilter.
     */
    [[nodiscard]] VE_INLINE constexpr VkFilter ToVkFilter(Filter filter) noexcept {
        switch (filter) {
            case Filter::Linear:
                return VK_FILTER_LINEAR;
            case Filter::Nearest:
                return VK_FILTER_NEAREST;
        }

        std::unreachable();
    }

    /** @brief Converts an RHI mipmap mode to the Vulkan mipmap mode.
     * @param mipmapMode The mipmap mode to convert.
     * @returns The matching VkSamplerMipmapMode.
     */
    [[nodiscard]] VE_INLINE constexpr VkSamplerMipmapMode ToVkSamplerMipmapMode(MipmapMode mipmapMode) noexcept {
        switch (mipmapMode) {
            case MipmapMode::Nearest:
                return VK_SAMPLER_MIPMAP_MODE_NEAREST;
            case MipmapMode::Linear:
                return VK_SAMPLER_MIPMAP_MODE_LINEAR;
        }

        std::unreachable();
    }

    /** @brief Converts an RHI address mode to the Vulkan address mode.
     * @param addressMode The address mode to convert.
     * @returns The matching VkSamplerAddressMode.
     */
    [[nodiscard]] VE_INLINE constexpr VkSamplerAddressMode ToVkSamplerAddressMode(AddressMode addressMode) noexcept {
        switch (addressMode) {
            case AddressMode::MirroredRepeat:
                return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
            case AddressMode::Repeat:
                return VK_SAMPLER_ADDRESS_MODE_REPEAT;
            case AddressMode::ClampToEdge:
                return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            case AddressMode::ClampToBorder:
                return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        }

        std::unreachable();
    }

    /** @brief Converts an RHI border color to the Vulkan border color.
     * @param borderColor The border color to convert.
     * @returns The matching VkBorderColor, which is always one of the floating-point colors.
     */
    [[nodiscard]] VE_INLINE constexpr VkBorderColor ToVkBorderColor(BorderColor borderColor) noexcept {
        switch (borderColor) {
            case BorderColor::OpaqueBlack:
                return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
            case BorderColor::OpaqueWhite:
                return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
            case BorderColor::TransparentBlack:
                return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        }

        std::unreachable();
    }

    /** @brief Converts RHI pipeline stages to the Vulkan stages.
     * @param stages The stages to convert. In a barrier, the stages for tessellation, geometry, task and mesh shaders
     * and ray tracing are only valid if the device was created with the matching feature.
     * @returns Exactly the matching stages, or 0 for PipelineStage::None.
     */
    [[nodiscard]] VE_INLINE constexpr VkPipelineStageFlags2 ToVkPipelineStages(PipelineStage stages) noexcept {
        return detail::ToVkFlags(std::to_underlying(stages), detail::kPipelineStages);
    }

    /** @brief Converts RHI access flags to the Vulkan access flags.
     * @param access The access flags to convert.
     * @returns Exactly the matching flags, or 0 for AccessFlags::None.
     */
    [[nodiscard]] VE_INLINE constexpr VkAccessFlags2 ToVkAccessFlags(AccessFlags access) noexcept {
        return detail::ToVkFlags(std::to_underlying(access), detail::kAccessFlags);
    }

    /** @brief Converts the operation for the start of a pass.
     * @param loadOp The operation to convert.
     * @returns The matching VkAttachmentLoadOp.
     */
    [[nodiscard]] VE_INLINE constexpr VkAttachmentLoadOp ToVkAttachmentLoadOp(LoadOp loadOp) noexcept {
        switch (loadOp) {
            case LoadOp::Load:
                return VK_ATTACHMENT_LOAD_OP_LOAD;
            case LoadOp::Clear:
                return VK_ATTACHMENT_LOAD_OP_CLEAR;
            case LoadOp::DontCare:
                return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        }

        std::unreachable();
    }

    /** @brief Converts the operation for the end of a pass.
     * @param storeOp The operation to convert.
     * @returns The matching VkAttachmentStoreOp.
     */
    [[nodiscard]] VE_INLINE constexpr VkAttachmentStoreOp ToVkAttachmentStoreOp(StoreOp storeOp) noexcept {
        switch (storeOp) {
            case StoreOp::Store:
                return VK_ATTACHMENT_STORE_OP_STORE;
            case StoreOp::DontCare:
                return VK_ATTACHMENT_STORE_OP_DONT_CARE;
        }

        std::unreachable();
    }

    /** @brief Converts an RHI image layout to the Vulkan layout, which is the same for every format.
     * @param layout The layout to convert.
     * @returns The matching VkImageLayout. In a barrier, VK_IMAGE_LAYOUT_UNDEFINED may only be the old layout.
     */
    [[nodiscard]] VE_INLINE constexpr VkImageLayout ToVkImageLayout(ImageLayout layout) noexcept {
        switch (layout) {
            case ImageLayout::Undefined:
                return VK_IMAGE_LAYOUT_UNDEFINED;
            case ImageLayout::General:
                return VK_IMAGE_LAYOUT_GENERAL;
            case ImageLayout::ColorAttachment:
            case ImageLayout::DepthStencilAttachment:
                return VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
            case ImageLayout::DepthStencilReadOnly:
            case ImageLayout::ShaderReadOnly:
                return VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL;
            case ImageLayout::TransferSource:
                return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            case ImageLayout::TransferDestination:
                return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            case ImageLayout::Present:
                return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        }

        std::unreachable();
    }

    /** @brief Returns the aspects that a barrier for a whole image must contain.
     * @param format The format of the image.
     * @returns Depth for a depth format, depth and stencil for a combined format, and color for any other.
     */
    [[nodiscard]] VE_INLINE constexpr VkImageAspectFlags ToVkImageAspect(VkFormat format) noexcept {
        switch (format) {
            case VK_FORMAT_D16_UNORM:
            case VK_FORMAT_D32_SFLOAT:
                return VK_IMAGE_ASPECT_DEPTH_BIT;
            case VK_FORMAT_D24_UNORM_S8_UINT:
            case VK_FORMAT_D32_SFLOAT_S8_UINT:
                return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
            default:
                return VK_IMAGE_ASPECT_COLOR_BIT;
        }
    }

} // namespace Vulkyrie
