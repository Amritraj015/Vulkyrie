module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.math.projection;

import std;
import glm;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief Builds a camera's perspective projection. The camera looks down -Z with Y up, and there is no far limit.
     *
     * Depth is reversed: 1 at the near plane, falling towards 0 with distance. So clear depth to 0 and compare with `GreaterEqual`.
     * @param verticalFieldOfView The angle between the top and bottom of the view, in radians. More than 0 and less than pi.
     * @param aspect The view's width divided by its height. Must be greater than 0.
     * @param nearPlane The distance to the closest visible point. Must be greater than 0.
     * @returns The matrix that takes view space to clip space. */
    [[nodiscard]] VE_INLINE glm::mat4 MakePerspective(f32 verticalFieldOfView, f32 aspect, f32 nearPlane) {
        const f32 f = f32(1.0) / std::tan(verticalFieldOfView * f32(0.5));
        glm::mat4 result{ f32(0.0) };
        result[0][0] = f / aspect;
        result[1][1] = f;
        result[2][3] = f32(-1.0);
        result[3][2] = nearPlane;

        return result;
    }

} // namespace Vulkyrie
