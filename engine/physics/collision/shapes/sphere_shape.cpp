module;

#include "vulkyrie_macros.hpp"

module vulkyrie.physics.collision.shapes.sphere_shape;

import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.convex_shape;
import vulkyrie.physics.physics_constants;

namespace Vulkyrie {

    SphereShape::SphereShape(f32 radius)
        : ConvexShape(CollisionShapeType::Sphere, CollisionShapeName::Sphere, radius) {
        VASSERT(radius > 0.0f, "Radius must be positive for sphere shape.");
    }

} // namespace Vulkyrie
