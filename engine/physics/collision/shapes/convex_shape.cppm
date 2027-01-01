module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.collision.shapes.convex_shape;

import glm;
import vulkyrie.core.types;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.physics_constants;

export namespace Vulkyrie {

    /** @brief The base class of all convex shapes, such as boxes and spheres. A shape is convex if the straight line
     * between any two of its points lies entirely inside of it. A convex shape can have a margin, which is a distance
     * that is added around it on all sides. */
    class ConvexShape : public CollisionShape {
    public:
        /** @brief Creates a convex shape.
         * @param type The general type of the shape, such as ConvexPolyhedron.
         * @param name The specific name of the shape, such as Box or ConvexMesh.
         * @param margin The distance that is added around the shape on all sides. GJK needs a margin to compute
         * contacts.
         * @param id The identifier of the shape within its overlapping pair.
         */
        explicit ConvexShape(CollisionShapeType type, CollisionShapeName name, f32 margin = 0.0f, u32 id = 0);

        VE_DELETE_MOVE_AND_COPY(ConvexShape);

        /** @brief Virtual destructor for the ConvexShape class. */
        virtual ~ConvexShape() = default;

        /** @brief Returns the margin, which is the distance that is added around the shape on all sides. If two shapes
         * overlap only in their margins, GJK can compute the contact. It can't do that for a deeper overlap.
         * @returns The margin of this shape.
         */
        [[nodiscard]] VE_INLINE f32 GetMargin() const {
            return _margin;
        }

        /** @brief Check if the collision shape is convex.
         * @returns True if the collision shape is convex, false otherwise.
         */
        [[nodiscard]] VE_INLINE constexpr bool IsConvex() const override {
            return true;
        }

        /** @brief Returns the point of the shape that lies farthest in a direction, including the margin. It is called
         * the support point of that direction, and GJK uses it to find out if two shapes overlap.
         * @param direction The direction in the shape's local space. It doesn't have to be normalized.
         * @returns The support point in the shape's local space. */
        virtual glm::vec3 GetLocalSupportPointWithMargin(const glm::vec3 &direction) const;

        /** @brief Returns the point of the shape that lies farthest in a direction, without the margin.
         * @param direction The direction in the shape's local space. It doesn't have to be normalized.
         * @returns The support point in the shape's local space. */
        virtual glm::vec3 GetLocalSupportPointWithoutMargin(const glm::vec3 &direction) const = 0;

    protected:
        f32 _margin;
    };

} // namespace Vulkyrie
