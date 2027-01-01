module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.math.projection;

import std;
import glm;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief Builds the perspective projection of a camera. The camera looks down -Z with Y up, and there is no far
     * limit.
     *
     * The depth is reversed. It is 1 at the near plane and falls towards 0 with the distance, so clear the depth to 0
     * and compare with `GreaterEqual`.
     * @param verticalFieldOfView The angle between the top and the bottom of the view, in radians. It must be greater
     * than 0 and less than pi.
     * @param aspect The width of the view divided by its height. It must be greater than 0.
     * @param nearPlane The distance to the closest visible point. It must be greater than 0.
     * @returns The matrix that transforms view space into clip space. */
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
