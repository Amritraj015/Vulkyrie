module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.collision.shapes.concave_shape;

import std;
import glm;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.collision.shapes.triangle_shape;
import vulkyrie.physics.physics_constants;

export namespace Vulkyrie {

    /** @brief The base class of all concave shapes, such as triangle meshes and height fields. A concave shape consists
     * of triangles, and can be scaled by a different factor on each axis. It is meant for static geometry such as
     * terrain and walls. */
    class ConcaveShape : public CollisionShape {
    public:
        /** @brief Construct a concave shape with the specified name and scale.
         * @param name The specific name of the collision shape (e.g., TriangleMesh, Heightfield).
         * @param scale The non-uniform scale applied to the concave shape in local space.
         */
        explicit ConcaveShape(CollisionShapeName name, const glm::vec3 &scale);

        VE_DELETE_MOVE_AND_COPY(ConcaveShape);

        /** @brief Default destructor. */
        virtual ~ConcaveShape() override = default;

        /** @brief Get the non-uniform scale of the concave shape.
         * @returns The scale vector applied to the shape in local space.
         */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetScale() const {
            return _scale;
        }

        /** @brief Set the non-uniform scale of the concave shape and notify all attached colliders of the change.
         * @param scale The new scale vector to apply to the shape in local space.
         */
        VE_INLINE virtual void SetScale(const glm::vec3 &scale) {
            _scale = scale;

            markSizeChanged();
        }

        /** @brief Get which side(s) of triangles are tested during raycasting.
         * @returns The `TriangleRaycastSide` value indicating whether raycasts are tested against the front face, back face, or both faces of triangles.
         */
        [[nodiscard]] VE_INLINE TriangleRaycastSide GetTriangleRaycastSide() const {
            return _triangleRaycastSide;
        }

        /** @brief Set which side(s) of triangles are tested during raycasting.
         * @param triangleRaycastSide The side(s) of triangles to test against during raycasting. Use `TriangleRaycastSide::Front` for one-sided geometry,
         * or `TriangleRaycastSide::FrontAndBack` for double-sided geometry.
         */
        VE_INLINE void SetTriangleRaycastSide(TriangleRaycastSide triangleRaycastSide) {
            _triangleRaycastSide = triangleRaycastSide;
        }

        /** @brief Check if the collision shape is convex.
         * @returns Always false, since concave shapes are non-convex by definition.
         */
        [[nodiscard]] VE_INLINE virtual constexpr bool IsConvex() const override {
            return false;
        }

        /** @brief Check if the collision shape is polyhedral.
         * @returns Always true, since concave shapes are represented as a collection of polygons (triangles).
         */
        [[nodiscard]] VE_INLINE virtual constexpr bool IsPolyhedral() const override {
            return true;
        }

        /** @brief Get the local inertia tensor of the concave shape for a given mass.
         * @param mass The mass of the object.
         * @returns A uniform inertia tensor approximation using the given mass. Concave shapes do not have an analytically exact inertia tensor, so this
         * returns a conservative approximation.
         */
        [[nodiscard]] VE_INLINE virtual glm::vec3 GetLocalInertiaTensor(f32 mass) const override {
            return glm::vec3(mass);
        }

        /** @brief Check if the concave shape contains a given point in local space.
         * @param point The point to test, in local space.
         * @returns Always false. Point-in-shape containment is not supported for concave shapes.
         */
        [[nodiscard]] VE_INLINE virtual constexpr bool ContainsPoint([[maybe_unused]] const glm::vec3 &point) const override {
            return false;
        }

        /** @brief Get the volume of the concave shape.
         * @returns The volume of the concave shape.
         */
        [[nodiscard]] virtual f32 GetVolume() const override;

        /** @brief Finds all triangles that overlap a box, so that collision detection only has to test these triangles
         * and not the whole shape.
         * @param localAABB The box in the shape's local space.
         * @param triangleVertices Receives three vertex positions for each triangle.
         * @param triangleVerticesNormals Receives the normal of each vertex in `triangleVertices`.
         * @param shapeIds Receives one identifier for each triangle, which tells it apart from the other triangles of
         * the shape.
         */
        virtual void ComputeOverlappingTriangles(const AABB &localAABB,
                                                 std::vector<glm::vec3> &triangleVertices,
                                                 std::vector<glm::vec3> &triangleVerticesNormals,
                                                 std::vector<u32> &shapeIds) const = 0;

    protected:
        /** @brief The non-uniform scale applied to the concave shape in local space. */
        glm::vec3 _scale;

        /** @brief The side(s) of triangles to consider during ray-triangle intersection tests. */
        TriangleRaycastSide _triangleRaycastSide;
    };

} // namespace Vulkyrie
