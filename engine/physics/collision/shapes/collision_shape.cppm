module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.collision.shapes.collision_shape;

import std;
import glm;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.physics_constants;

export namespace Vulkyrie {

    /** Base class for all collision shapes. */
    class CollisionShape {
    public:
        /** @brief Creates a collision shape.
         * @param type The general type of the shape, such as Sphere, Capsule or ConvexPolyhedron. It selects the
         * collision algorithm.
         * @param name The specific name of the shape, such as Triangle or Sphere.
         * @param id The identifier of the shape within its overlapping pair. It tells the triangles of a concave shape
         * apart.
         */
        explicit CollisionShape(CollisionShapeType type, CollisionShapeName name, u32 id = 0);

        VE_DELETE_MOVE_AND_COPY(CollisionShape);

        /** Virtual destructor to allow proper cleanup of derived classes. */
        virtual ~CollisionShape() = default;

        /** @brief Get the type of the collision shape.
         * @returns The type of the collision shape (e.g., Sphere, Capsule, ConvexPolyhedron, Concave).
         */
        [[nodiscard]] VE_INLINE CollisionShapeType GetType() const {
            return _type;
        }

        /** @brief Get the specific name of the collision shape.
         * @returns The specific name of the collision shape (e.g., Triangle, Sphere, Capsule, Box, ConvexMesh, TriangleMesh, Heightfield).
         */
        [[nodiscard]] VE_INLINE CollisionShapeName GetName() const {
            return _name;
        }

        /** @brief Get the unique identifier of the collision shape in the overlapping pair.
         * @returns The unique identifier of the collision shape in the overlapping pair.
         */
        [[nodiscard]] VE_INLINE u32 GetID() const {
            return _id;
        }

        /** @brief Retrieves how many times this shape's size has changed. A collider compares it with the last number it handled to find out whether its
         * bounds are out of date.
         * @returns The number of size changes since construction. */
        [[nodiscard]] VE_INLINE u32 GetSizeRevision() const {
            return _sizeRevision;
        }

        /** @brief Check if the collision shape is convex.
         * @returns True if the collision shape is convex, false otherwise.
         */
        virtual bool IsConvex() const = 0;

        /** @brief Check if the collision shape is polyhedral.
         * @returns True if the collision shape is polyhedral, false otherwise.
         */
        virtual bool IsPolyhedral() const = 0;

        /** @brief Get the axis-aligned bounding box (AABB) of the collision shape in local space.
         * @returns The AABB of the collision shape defined in its local coordinate system.
         */
        virtual AABB GetLocalAABB() const = 0;

        /** @brief Get the local inertia tensor of the collision shape for a given mass.
         * @param mass The mass of the object for which to compute the inertia tensor.
         * @returns The local inertia tensor of the collision shape as a 3D vector, where each component represents the inertia around the corresponding
         * axis.
         */
        virtual glm::vec3 GetLocalInertiaTensor(f32 mass) const = 0;

        /** @brief Get the volume of the collision shape.
         * @returns The volume of the collision shape.
         */
        virtual f32 GetVolume() const = 0;

        /** @brief Check if the collision shape contains a given point in local space.
         * @param point The point to check, specified in the local coordinate system of the collision shape.
         * @returns True if the point is inside the collision shape, false otherwise.
         */
        virtual bool ContainsPoint(const glm::vec3 &point) const = 0;

        /** @brief Compute the axis-aligned bounding box (AABB) of the collision shape after applying the given transformation.
         * @param transform The transformation to apply to the collision shape.
         * @returns The computed AABB that encompasses the transformed collision shape.
         */
        virtual AABB ComputeTransformedAABB(const TransformComponent &transform) const;

    protected:
        /** @brief The type of the collision shape (e.g., Sphere, Capsule, ConvexPolyhedron, Concave). */
        const CollisionShapeType _type;

        /** @brief The specific name of the collision shape (e.g., Triangle, Sphere, Capsule, Box, ConvexMesh, TriangleMesh, Heightfield). */
        const CollisionShapeName _name;

        /** @brief The unique identifier of the collision shape in the overlapping pair. */
        const u32 _id;

        /** @brief Records that the size has changed. Every setter that changes the shape's bounds must call it, or the broad phase keeps the old ones. */
        VE_INLINE void markSizeChanged() {
            _sizeRevision++;
        }

    private:
        /** @brief The number of size changes since construction. */
        u32 _sizeRevision = 0;
    };

} // namespace Vulkyrie
