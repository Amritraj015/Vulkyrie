module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.collision.shapes.capsule_shape;

import glm;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.collision.shapes.convex_shape;

export namespace Vulkyrie {

    /** @brief A capsule, which is a cylinder with a hemisphere at each end. It is centered at the origin of its local
     * space and aligned with the y-axis. */
    class CapsuleShape final : public ConvexShape {
    public:
        /** @brief Creates a capsule.
         * @param radius The radius of the cylinder and of both hemispheres. It must be positive.
         * @param height The height of the cylinder, which is the distance between the centers of the two hemispheres.
         * It must be positive. The whole capsule is height + 2 * radius high. */
        explicit CapsuleShape(f32 radius, f32 height);

        VE_DELETE_MOVE_AND_COPY(CapsuleShape);

        /** @brief Destructor for the CapsuleShape class. */
        ~CapsuleShape() override = default;

        /** @brief Get the radius of the capsule shape.
         * @returns The radius of the capsule shape, which is the radius of the hemispherical end caps and the cylindrical part. */
        [[nodiscard]] VE_INLINE f32 GetRadius() const {
            return _margin;
        }

        /** @brief Set the radius of the capsule shape.
         * @param radius The new radius of the capsule shape. Must be a positive value. */
        VE_INLINE void SetRadius(f32 radius) {
            VASSERT(radius > 0.0f, "Radius must be positive for capsule shape.");

            // Set the new radius for the capsule shape.
            _margin = radius;

            markSizeChanged();
        }

        /** @brief Get the height of the capsule shape.
         * @returns The height of the capsule shape, which is the distance between the centers of the two hemispherical end caps. */
        [[nodiscard]] VE_INLINE f32 GetHeight() const {
            return _halfHeight + _halfHeight;
        }

        /** @brief Get the half-height of the capsule shape, which is half of the distance between the centers of the two hemispherical end caps.
         * @returns The half-height of the capsule shape. */
        [[nodiscard]] VE_INLINE f32 GetHalfHeight() const {
            return _halfHeight;
        }

        /** @brief Set the height of the capsule shape.
         * @param height The new height of the capsule shape, which is the distance between the centers of the two hemispherical end caps. Must be a
         * positive value. */
        VE_INLINE void SetHeight(f32 height) {
            VASSERT(height > 0.0f, "Height must be positive for capsule shape.");

            // Set the half-height of the capsule.
            _halfHeight = height * 0.5f;

            markSizeChanged();
        }

        /** @brief Check if the collision shape is polyhedral.
         * @returns True if the collision shape is polyhedral, false otherwise.
         */
        [[nodiscard]] VE_INLINE bool IsPolyhedral() const override {
            return false;
        }

        /** @brief Get the axis-aligned bounding box (AABB) of the collision shape in local space.
         * @returns The AABB of the collision shape defined in its local coordinate system.
         */
        [[nodiscard]] VE_INLINE AABB GetLocalAABB() const override {
            return AABB(glm::vec3(-_margin, -_halfHeight - _margin, -_margin), glm::vec3(_margin, _halfHeight + _margin, _margin));
        }

        /** @brief Get the local inertia tensor of the collision shape for a given mass.
         * @param mass The mass of the object for which to compute the inertia tensor.
         * @returns The local inertia tensor of the collision shape as a 3D vector, where each component represents the inertia around the corresponding
         * axis. */
        glm::vec3 GetLocalInertiaTensor(f32 mass) const override;

        /** @brief Get the volume of the collision shape.
         * @returns The volume of the collision shape. */
        [[nodiscard]] VE_INLINE f32 GetVolume() const override {
            // The volume of the cylinder plus the volume of the two hemispheres, which form a sphere:
            // V = π * r² * h + (4/3) * π * r³, where r is the radius and h is the height of the cylinder.
            constexpr f32 fourThirds = 4.0f / 3.0f;
            return glm::pi<f32>() * _margin * _margin * (fourThirds * _margin + f32(2.0f) * _halfHeight);
        }

        /** @brief Check if the collision shape contains a given point in local space.
         * @param point The point to check, specified in the local coordinate system of the collision shape.
         * @returns True if the point is inside the collision shape, false otherwise. */
        bool ContainsPoint(const glm::vec3 &point) const override;

        /** @brief Returns the point of the capsule's inner segment that lies farthest in a direction. The inner segment
         * is the line between the centers of the two hemispheres, which is the capsule without its margin.
         * @param direction The direction in the shape's local space. It doesn't have to be normalized.
         * @returns The support point in the shape's local space, which is always one of the two ends of the inner
         * segment. */
        [[nodiscard]] VE_INLINE glm::vec3 GetLocalSupportPointWithoutMargin(const glm::vec3 &direction) const override {
            // Support point on the top hemisphere.
            const f32 dotProductTop = _halfHeight * direction.y;

            // Support point on the bottom hemisphere.
            const f32 dotProductBottom = -_halfHeight * direction.y;

            // Determine which hemisphere provides the support point in the given direction.
            if (dotProductTop > dotProductBottom) {
                // Support point on the top hemisphere.
                return glm::vec3(0.0f, _halfHeight, 0.0f);
            } else {
                // Support point on the bottom hemisphere.
                return glm::vec3(0.0f, -_halfHeight, 0.0f);
            }
        }

    private:
        f32 _halfHeight;
    };

} // namespace Vulkyrie
