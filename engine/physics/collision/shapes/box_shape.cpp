module;

#include "vulkyrie_macros.hpp"

module vulkyrie.physics.collision.shapes.box_shape;

import glm;
import vulkyrie.core.logger;
import vulkyrie.physics.collision.shapes.convex_polyhedron_shape;
import vulkyrie.physics.physics_constants;
import vulkyrie.physics.types.half_edge_mesh;

namespace Vulkyrie {

    BoxShape::BoxShape(const glm::vec3 &halfExtents, HalfEdgeMesh &boxHalfEdgeMesh)
        : ConvexPolyhedronShape(CollisionShapeName::Box)
        , _halfExtents(halfExtents)
        , _boxShapeHalfEdgeMesh(boxHalfEdgeMesh) {
        VASSERT(halfExtents.x > 0.0f && halfExtents.y > 0.0f && halfExtents.z > 0.0f, "Half extents must be positive for box shape.");
    }

} // namespace Vulkyrie
