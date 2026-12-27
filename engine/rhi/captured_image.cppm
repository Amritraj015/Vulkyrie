module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.rhi.captured_image;

import std;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;

export namespace Vulkyrie {

    /** @brief The colour of one pixel, 0 to 255 per channel. */
    struct Rgba8 final {
        u8 R{ 0 };
        u8 G{ 0 };
        u8 B{ 0 };
        u8 A{ 0 };

        /** @brief Returns whether every channel is equal. */
        friend constexpr bool operator==(const Rgba8 &, const Rgba8 &) = default;
    };

    // Uses the defaulted `operator==` here, so the module defines it: GCC 16 crashes when a plain file that imports this
    // module is the first to compare two of these.
    static_assert(Rgba8{} == Rgba8{});

    /** @brief A picture copied from the GPU. */
    struct CapturedImage final {
        /** @brief The size in pixels. */
        Extent2D Extents{};

        /** @brief Every pixel, row by row from the top left, with nothing between the rows. */
        std::vector<Rgba8> Pixels;

        /** @brief Returns one pixel. Both coordinates must be inside the picture; nothing checks them.
         * @param x Counts from the left.
         * @param y Counts from the top. */
        [[nodiscard]] VE_INLINE const Rgba8 &At(usize x, usize y) const {
            return Pixels[y * Extents.Width + x];
        }
    };

} // namespace Vulkyrie
