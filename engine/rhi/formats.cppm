module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.rhi.formats;

import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief The texel formats that the RHI supports, independent of the backend.
     *
     * They are grouped by texel size. The values are never stored outside of the running program, so the order may
     * change. If you change it, change the order of the table in rhi/formats.cpp in the same way.
     */
    enum class Format : u16 {
        Undefined = 0,

        // 8-bit per channel
        R8Unorm,
        R8Uint,
        RG8Unorm,
        RGBA8Unorm,
        RGBA8Srgb,
        RGBA8Uint,
        BGRA8Unorm,
        BGRA8Srgb,

        // 16-bit per channel
        R16Uint,
        R16Float,
        RG16Snorm, // Used for octahedral-encoded normals.
        RG16Float,
        RGBA16Float,

        // 32-bit per channel
        R32Uint,
        R32Float,
        RG32Float,
        RGB32Float,
        RGBA32Float,

        // Packed
        R11G11B10Float,
        RGB10A2Unorm,
        RGB9E5Float,

        // Depth and stencil. D24UnormS8Uint is the most common depth-stencil format, and the faster one on NVIDIA GPUs.
        // D32FloatS8Uint is its counterpart on AMD GPUs.
        D16Unorm,
        D32Float,
        D24UnormS8Uint,
        D32FloatS8Uint,

        // Block compressed. All of these use 4x4 blocks.
        BC1Unorm,
        BC1Srgb,
        BC3Unorm,
        BC3Srgb,
        BC4Unorm,
        BC5Unorm,
        BC6HFloat,
        BC7Unorm,
        BC7Srgb,

        Count
    };

    enum class SampleCount : u8 {
        None = 0,
        X1 = BIT(0),
        X2 = BIT(1),
        X4 = BIT(2),
        X8 = BIT(3),
        X16 = BIT(4),
        X32 = BIT(5),
        X64 = BIT(6),
    };

    /** @brief Returns whether a format has a depth aspect.
     * @param format The format to check.
     * @returns True for the D* formats, false otherwise.
     */
    [[nodiscard]] bool IsDepthFormat(Format format) noexcept;

    /** @brief Returns whether a format has a stencil aspect.
     * @param format The format to check.
     * @returns True for the combined depth-stencil formats, false otherwise.
     */
    [[nodiscard]] bool IsStencilFormat(Format format) noexcept;

    /** @brief Returns whether a format stores its texels in compressed blocks.
     * @param format The format to check.
     * @returns True for the BC formats, false otherwise.
     */
    [[nodiscard]] bool IsCompressed(Format format) noexcept;

    /** @brief Returns the size of one texel or block of a format.
     * @param format The format to check.
     * @returns The bytes per texel for uncompressed formats, the bytes per 4x4 block for compressed ones, and 0 for
     * Format::Undefined.
     */
    [[nodiscard]] u32 BytesPerBlock(Format format) noexcept;

    /** @brief Returns the width and height of a compression block, in texels.
     * @param format The format to check.
     * @returns 4 for the BC formats, and 1 for every uncompressed format, so callers can always divide by it.
     */
    [[nodiscard]] u32 BlockDim(Format format) noexcept;

} // namespace Vulkyrie
