module;

#include "vulkyrie_macros.h"

#include <glm/glm.hpp>

module vulkyrie.physics.collision.shapes.aabb;

import vulkyrie.core.logger;

namespace Vulkyrie {

    AABB::AABB(const glm::vec3 &minCoordinates, const glm::vec3 &maxCoordinates)
        : _minCoordinates(minCoordinates)
        , _maxCoordinates(maxCoordinates) {
        VASSERT(minCoordinates.x <= maxCoordinates.x && minCoordinates.y <= maxCoordinates.y && minCoordinates.z <= maxCoordinates.z,
                "Min coordinates must not exceed max coordinates.");
    }

} // namespace Vulkyrie
