module vulkyrie.physics.world;

import vulkyrie.core.types;
import vulkyrie.physics.physics_constants;

namespace Vulkyrie {

    ConvexPolyhedronShape::ConvexPolyhedronShape(CollisionShapeName name, f32 margin, u32 id)
        : ConvexShape(CollisionShapeType::ConvexPolyhedron, name, margin, id) {
    }

} // namespace Vulkyrie
