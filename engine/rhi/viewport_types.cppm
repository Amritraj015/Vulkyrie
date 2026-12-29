export module vulkyrie.rhi.viewport_types;

import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief The part of an image that a draw fills, in pixels from the image's top left corner. */
    struct ViewportRect final {
        /** @brief The left edge. */
        f32 X{ 0 };

        /** @brief The top edge. */
        f32 Y{ 0 };

        /** @brief The distance from the left edge to the right edge. */
        f32 Width{ 0 };

        /** @brief The distance from the top edge to the bottom edge. */
        f32 Height{ 0 };
    };

} // namespace Vulkyrie
