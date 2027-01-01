module vulkyrie.physics.collision.shapes.convex_shape;

import glm;
import vulkyrie.core.constants;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.physics_constants;

namespace Vulkyrie {

    ConvexShape::ConvexShape(CollisionShapeType type, CollisionShapeName name, f32 margin, u32 id)
        : CollisionShape(type, name, id)
        , _margin(margin) {
    }

    glm::vec3 ConvexShape::GetLocalSupportPointWithMargin(const glm::vec3 &direction) const {
        glm::vec3 supportPoint = GetLocalSupportPointWithoutMargin(direction);

        if (_margin != f32(0.0)) {
            // A direction without a length can't be normalized, so the margin is added downward in that case.
            glm::vec3 unitVector(0.0f, -1.0f, 0.0f);

            if (glm::length2(direction) > VE_K_MACHINE_EPSILON * VE_K_MACHINE_EPSILON) {
                unitVector = glm::normalize(direction);
            }

            supportPoint += unitVector * _margin;
        }

        return supportPoint;
    }

} // namespace Vulkyrie
