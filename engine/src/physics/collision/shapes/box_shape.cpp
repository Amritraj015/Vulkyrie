module;

#include "vulkyrie_macros.h"

#include <glm/glm.hpp>

module vulkyrie.physics.world;

import vulkyrie.core.logger;
import vulkyrie.physics.physics_constants;

namespace Vulkyrie {

    BoxShape::BoxShape(const glm::vec3 &halfExtents, PhysicsContext &context)
        : ConvexPolyhedronShape(CollisionShapeName::Box)
        , _halfExtents(halfExtents)
        , _boxShapeHalfEdgeMesh(context.GetBoxShapeHalfEdgeMesh()) {
        VASSERT(halfExtents.x > 0.0f && halfExtents.y > 0.0f && halfExtents.z > 0.0f, "Half extents must be positive for box shape.");
    }

} // namespace Vulkyrie
