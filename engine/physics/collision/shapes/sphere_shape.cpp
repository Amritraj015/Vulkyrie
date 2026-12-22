module;

#include "vulkyrie_macros.h"

module vulkyrie.physics.world;

import vulkyrie.core.types;
import vulkyrie.core.logger;
import vulkyrie.physics.physics_constants;

namespace Vulkyrie {

    SphereShape::SphereShape(f32 radius)
        : ConvexShape(CollisionShapeType::Sphere, CollisionShapeName::Sphere, radius) {
        VASSERT(radius > 0.0f, "Radius must be positive for sphere shape.");
    }

} // namespace Vulkyrie
