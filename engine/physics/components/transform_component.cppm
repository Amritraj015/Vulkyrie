module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.components.transform_component;

import glm;

export namespace Vulkyrie {

    /** @brief The position and rotation of an entity. It has no scale, because a collision shape stores its own size.
     * Combining a non-uniform scale with a rotation could not be represented exactly. */
    struct TransformComponent final {
    public:
        /** Rotation of the entity represented as a quaternion. */
        glm::quat Rotation;

        /** Position of the entity in 3D space. */
        glm::vec3 Position;

        VE_INLINE TransformComponent operator*(const TransformComponent &other) const {
            return { Rotation * other.Rotation, Position + Rotation * other.Position };
        }

        VE_INLINE glm::vec3 operator*(const glm::vec3 &point) const {
            return Position + Rotation * point;
        }

        /** @brief Returns the inverse of this transform. If this transform converts from local space to world space,
         * the inverse converts from world space to local space. */
        [[nodiscard]] VE_INLINE TransformComponent Inverse() const {
            const glm::quat inverseRotation = glm::conjugate(Rotation);
            return { inverseRotation, inverseRotation * (-Position) };
        }

        /** @brief Returns an identity transform component, which represents no rotation and no translation. The rotation is set to the identity quaternion (1,
         * 0, 0, 0), and the position is set to the zero vector (0, 0, 0). This can be used as a default or starting point for transformations. */
        [[nodiscard]] VE_INLINE static constexpr TransformComponent Identity() {
            return { glm::quat(1.f, 0.f, 0.f, 0.f), glm::vec3(0.f) };
        }
    };

} // namespace Vulkyrie
