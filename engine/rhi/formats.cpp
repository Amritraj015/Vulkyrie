module;

#include "vulkyrie_macros.hpp"

module vulkyrie.rhi.formats;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;

namespace Vulkyrie {

    namespace {

        struct FormatInfo final {
            Format Fmt;
            u8 BytesPerBlock;
            u8 BlockDim;
            bool Depth;
            bool Stencil;
            bool Compressed;
        };

        // This table has one row for each Format, in the order of the enum. bytesPerBlock is the number of bytes per
        // texel for uncompressed formats, and per 4x4 block for the BC formats. blockDim is 1 for uncompressed formats,
        // so callers can always divide by it.
        constexpr FormatInfo kTable[] = {
            { Format::Undefined,        0, 1, false, false, false },

            { Format::R8Unorm,          1, 1, false, false, false },
            { Format::R8Uint,           1, 1, false, false, false },
            { Format::RG8Unorm,         2, 1, false, false, false },
            { Format::RGBA8Unorm,       4, 1, false, false, false },
            { Format::RGBA8Srgb,        4, 1, false, false, false },
            { Format::RGBA8Uint,        4, 1, false, false, false },
            { Format::BGRA8Unorm,       4, 1, false, false, false },
            { Format::BGRA8Srgb,        4, 1, false, false, false },

            { Format::R16Uint,          2, 1, false, false, false },
            { Format::R16Float,         2, 1, false, false, false },
            { Format::RG16Snorm,        4, 1, false, false, false },
            { Format::RG16Float,        4, 1, false, false, false },
            { Format::RGBA16Float,      8, 1, false, false, false },

            { Format::R32Uint,          4, 1, false, false, false },
            { Format::R32Float,         4, 1, false, false, false },
            { Format::RG32Float,        8, 1, false, false, false },
            { Format::RGB32Float,      12, 1, false, false, false },
            { Format::RGBA32Float,     16, 1, false, false, false },

            { Format::R11G11B10Float,   4, 1, false, false, false },
            { Format::RGB10A2Unorm,     4, 1, false, false, false },
            { Format::RGB9E5Float,      4, 1, false, false, false },

            { Format::D16Unorm,         2, 1, true, false, false },
            { Format::D32Float,         4, 1, true, false, false },
            { Format::D24UnormS8Uint,   4, 1, true, true, false },
            // The depth and the stencil are in separate planes. 8 is the number of bytes including padding.
            { Format::D32FloatS8Uint,   8, 1, true, true, false },

            { Format::BC1Unorm,         8, 4, false, false, true },
            { Format::BC1Srgb,          8, 4, false, false, true },
            { Format::BC3Unorm,        16, 4, false, false, true },
            { Format::BC3Srgb,         16, 4, false, false, true },
            { Format::BC4Unorm,         8, 4, false, false, true },
            { Format::BC5Unorm,        16, 4, false, false, true },
            { Format::BC6HFloat,       16, 4, false, false, true },
            { Format::BC7Unorm,        16, 4, false, false, true },
            { Format::BC7Srgb,         16, 4, false, false, true },
        };

        static_assert(std::size(kTable) == static_cast<usize>(Format::Count), "kTable needs exactly one row per Format, in declaration order");

        // Row i must belong to enum value i, because every accessor uses the enum value as an index. The assert above
        // only checks the number of rows. It can't detect a format that was added in the middle of Format while its row
        // was added at the end of this table. Every format after it would then silently report the values of its
        // neighbor.
        consteval bool RowsMatchEnum() {
            for (usize i = 0; i < std::size(kTable); ++i) {
                if (static_cast<usize>(kTable[i].Fmt) != i) return false;
            }

            return true;
        }

        static_assert(RowsMatchEnum(), "kTable is not in Format declaration order");

        [[nodiscard]] const FormatInfo &Lookup(Format format) noexcept {
            const auto index = static_cast<usize>(format);
            VASSERT(index < std::size(kTable), "Format index {} is out of range", index);
            return kTable[index];
        }

    } // namespace

    [[nodiscard]] bool IsDepthFormat(Format format) noexcept {
        return Lookup(format).Depth;
    }

    [[nodiscard]] bool IsStencilFormat(Format format) noexcept {
        return Lookup(format).Stencil;
    }

    [[nodiscard]] bool IsCompressed(Format format) noexcept {
        return Lookup(format).Compressed;
    }

    [[nodiscard]] u32 BytesPerBlock(Format format) noexcept {
        return Lookup(format).BytesPerBlock;
    }

    [[nodiscard]] u32 BlockDim(Format format) noexcept {
        return Lookup(format).BlockDim;
    }

} // namespace Vulkyrie
