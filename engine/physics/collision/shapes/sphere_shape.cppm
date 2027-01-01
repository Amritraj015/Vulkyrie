module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.collision.shapes.sphere_shape;

import std;
import glm;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.collision.shapes.convex_shape;
import vulkyrie.physics.components.transform_component;

export namespace Vulkyrie {

    /** @brief A sphere that is centered at the origin of its local space. Its radius is stored as the margin of the
     * convex shape, so without the margin it is a single point. */
    class SphereShape final : public ConvexShape {
    public:
        /** @brief Construct a sphere collision shape.
         * @param radius The radius of the sphere. Must be positive. */
        explicit SphereShape(f32 radius);

        VE_DELETE_MOVE_AND_COPY(SphereShape);

        ~SphereShape() override = default;

        /** @brief Get the radius of the sphere.
         * @returns The radius of the sphere. */
        [[nodiscard]] VE_INLINE f32 GetRadius() const {
            return _margin;
        }

        /** @brief Set the radius of the sphere.
         * @param radius The new radius. Must be positive. */
        void SetRadius(f32 radius) {
            VASSERT(radius > 0.0f, "Radius must be positive for sphere shape.");

            // Set the new radius for the sphere shape.
            _margin = radius;

            markSizeChanged();
        }

        /** @brief A sphere is not a polyhedral shape.
         * @returns Always false. */
        [[nodiscard]] VE_INLINE constexpr bool IsPolyhedral() const override {
            return false;
        }

        /** @brief Compute the local-space AABB of the sphere (i.e. before any transform is applied).
         * @returns An AABB centered at the origin with half-extents equal to the radius along every axis. */
        [[nodiscard]] VE_INLINE AABB GetLocalAABB() const override {
            return AABB(glm::vec3(-_margin), glm::vec3(_margin));
        }

        /** @brief Compute the local-space inertia tensor diagonal for a solid sphere.
         * @param mass The mass of the body this shape belongs to.
         * @returns A vector whose three equal components are `(2/5) * mass * radius²`, giving a uniform diagonal inertia tensor. */
        [[nodiscard]] VE_INLINE glm::vec3 GetLocalInertiaTensor(f32 mass) const override {
            f32 diag = f32(0.4) * mass * _margin * _margin;

            return glm::vec3(diag, diag, diag);
        }

        /** @brief Get the volume of the sphere shape.
         * @returns The volume of the sphere shape, calculated using the formula V = (4/3) * π * r^3, where r is the radius of the sphere.
         */
        [[nodiscard]] VE_INLINE f32 GetVolume() const override {
            return f32(4.0) / f32(3.0) * std::numbers::pi_v<f32> * _margin * _margin * _margin;
        }

        /** @brief Checks whether a point is inside the sphere.
         * @param point The point to check, in the shape's local space.
         * @returns True if the point is closer to the center than the radius, false otherwise.
         */
        [[nodiscard]] VE_INLINE bool ContainsPoint(const glm::vec3 &point) const override {
            return (glm::length2(point) < _margin * _margin);
        }

        /** @brief Computes the AABB of the sphere at a position. The rotation of the transform has no effect on it.
         * @param transform The position of the sphere in world space.
         * @returns The AABB in world space.
         */
        [[nodiscard]] VE_INLINE AABB ComputeTransformedAABB(const TransformComponent &transform) const override {
            // The sphere's radius is its margin. It is the distance from the center to each side of the AABB.
            const glm::vec3 halfExtents(_margin);

            // The sphere is centered at the local origin, so its center in world space is the position of the
            // transform.
            return AABB(transform.Position - halfExtents, transform.Position + halfExtents);
        }

        /** @brief Returns the point of the sphere that lies farthest in a direction, without the margin. The margin is
         * the sphere's radius, so this is always the center of the sphere.
         * @param direction The direction in the shape's local space. It isn't used.
         * @returns The center of the sphere, which is (0, 0, 0) in the shape's local space. */
        [[nodiscard]] VE_INLINE glm::vec3 GetLocalSupportPointWithoutMargin([[maybe_unused]] const glm::vec3 &direction) const override {
            // Without its margin, which is the radius, the sphere is only its center point.
            return glm::vec3(0.0f);
        }
    };

} // namespace Vulkyrie
