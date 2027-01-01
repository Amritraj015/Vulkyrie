module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.world:collision.collider;

import glm;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.types.material;

export namespace Vulkyrie {
    class Body;

    /** @brief Gives a Body a shape for collisions. A body can have several colliders, and each one has its own shape,
     * material, collision filter and position relative to the body.
     */
    class Collider final {
    public:
        /** @brief Creates the collider of an entity and attaches it to a body.
         * @param entity The entity that this collider belongs to. It must have a ColliderComponent in the physics
         * world.
         * @param body The body that this collider is attached to. The collider moves with it. */
        Collider(Entity entity, Body &body);

        VE_DELETE_MOVE_AND_COPY(Collider);

        /** @brief Default destructor for Collider. */
        ~Collider() = default;

        /** @brief Retrieves the Entity associated with this Collider.
         * @returns The Entity associated with this Collider. */
        [[nodiscard]] VE_INLINE Entity GetEntity() const {
            return _entity;
        }

        /** @brief Returns the body that this collider is attached to.
         * @returns A reference to the Body that this collider is attached to. */
        [[nodiscard]] VE_INLINE const Body &GetBody() const {
            return _body;
        }

        /** @brief Checks if an axis-aligned bounding box (AABB) overlaps the AABB of this collider. It compares only
         * the two boxes, not the exact shape of the collider.
         * @param aabb The box to test, in world space.
         * @returns True if the two boxes overlap, false otherwise. */
        [[nodiscard]] VE_INLINE bool CollidesWith(const AABB &aabb) const {
            return aabb.CollidesWith(GetWorldSpaceAABB());
        }

        /** @brief Retrieves a reference to the CollisionShape associated with this collider. The CollisionShape defines the geometric shape used for
         * collision detection and response in the physics simulation.
         * @returns A reference to the CollisionShape associated with this collider. */
        [[nodiscard]] CollisionShape &GetCollisionShape();

        /** @brief Retrieves a const reference to the CollisionShape associated with this collider. The CollisionShape defines the geometric shape used for
         * collision detection and response in the physics simulation.
         * @returns A const reference to the CollisionShape associated with this collider. */
        [[nodiscard]] const CollisionShape &GetCollisionShape() const;

        /** @brief Returns the position and rotation of this collider in the body's local space.
         * @returns The transform that converts the collider's local space to the body's local space. */
        [[nodiscard]] const TransformComponent &GetLocalToBodyTransform() const;

        /** @brief Moves and rotates this collider relative to its body, and wakes the body up if it is a rigid body.
         * @param transform The new position and rotation in the body's local space. */
        void SetLocalToBodyTransform(const TransformComponent &transform);

        /** @brief Returns the position and rotation of this collider in world space.
         * @returns The transform that converts the collider's local space to world space. */
        [[nodiscard]] const TransformComponent &GetLocalToWorldTransform() const;

        /** @brief Computes the axis-aligned bounding box (AABB) that encloses this collider. The box is computed again
         * on every call.
         * @returns The box in world space. */
        [[nodiscard]] const AABB GetWorldSpaceAABB() const;

        /** @brief Checks if a point is inside this collider.
         * @param worldSpacePoint The point to check, in world space.
         * @returns True if the collider contains the point, false otherwise. */
        [[nodiscard]] bool ContainsPoint(const glm::vec3 &worldSpacePoint) const;

        /** @brief Retrieves a reference to the Material associated with this collider. The Material defines the physical properties of the collider, such
         * as friction and restitution, which affect how it interacts with other colliders in the physics simulation.
         * @returns A reference to the Material associated with this collider. */
        [[nodiscard]] const Material &GetMaterial() const;

        /** @brief Sets the material of this collider. It holds the physical properties that decide how the collider
         * reacts to a collision, such as friction and restitution.
         * @param material The new material. The collider stores a copy of it. */
        void SetMaterial(const Material &material);

        /** @brief Returns the collision categories that this collider belongs to. Each bit stands for one category. Two
         * colliders can only collide if each one's mask contains a category of the other one.
         * @returns The collision category bitmask of this collider. */
        [[nodiscard]] u16 GetCollisionCategoryBits() const;

        /** @brief Sets the collision categories that this collider belongs to. Each bit stands for one category. Two
         * colliders can only collide if each one's mask contains a category of the other one.
         * @param collisionCategoryBits The new collision category bitmask. */
        void SetCollisionCategoryBits(u16 collisionCategoryBits);

        /** @brief Returns the collision categories that this collider can collide with. Two colliders can only collide
         * if each one's mask contains a category of the other one:
         * (one.CollisionCategoryBits & two.CollidesWithMaskBits) != 0 and (two.CollisionCategoryBits &
         * one.CollidesWithMaskBits) != 0.
         * @returns The collides-with bitmask of this collider. */
        [[nodiscard]] u16 GetCollidesWithMaskBits() const;

        /** @brief Sets the collision categories that this collider can collide with. Two colliders can only collide if
         * each one's mask contains a category of the other one:
         * (one.CollisionCategoryBits & two.CollidesWithMaskBits) != 0 and (two.CollisionCategoryBits &
         * one.CollidesWithMaskBits) != 0.
         * @param maskBits The new collides-with bitmask. */
        void SetCollidesWithMaskBits(u16 maskBits);

        /** @brief Returns the index of this collider's leaf in the AABB tree of the broad phase.
         * @returns The index of the leaf, or AABB_TREE_NULL_NODE if the collider isn't in the broad phase. */
        [[nodiscard]] u32 GetBroadPhaseID() const;

        /** @brief Checks if this collider is a trigger. A trigger reports overlaps with other colliders, but causes no
         * collision response.
         * @returns True if this collider is a trigger, false otherwise. */
        [[nodiscard]] bool IsTrigger() const;

        /** @brief Sets whether this collider is a trigger. A trigger reports overlaps with other colliders, but causes
         * no collision response. A collider that becomes a trigger stops being a simulation collider.
         * @param isTrigger True to make this collider a trigger, false otherwise. */
        void SetTrigger(bool isTrigger);

        /** @brief Checks if this collider is a simulation collider, which means that it pushes other simulation
         * colliders away when they collide.
         * @returns True if this collider is a simulation collider, false otherwise. */
        [[nodiscard]] bool IsSimulationCollider() const;

        /** @brief Sets whether this collider is a simulation collider, which means that it pushes other simulation
         * colliders away when they collide. A collider that becomes a simulation collider stops being a trigger.
         * @param isSimulationCollider True to make this collider a simulation collider, false otherwise. */
        void SetSimulationCollider(bool isSimulationCollider);

        /** @brief Checks if this collider is a query collider, which means that scene queries such as raycasts and
         * overlap tests can find it. This doesn't depend on whether it takes part in the simulation.
         * @returns True if this collider is a query collider, false otherwise. */
        [[nodiscard]] bool IsQueryCollider() const;

        /** @brief Sets whether this collider is a query collider, which means that scene queries such as raycasts and
         * overlap tests can find it. This doesn't change whether it takes part in the simulation.
         * @param isQueryCollider True to make this collider a query collider, false otherwise. */
        void SetQueryCollider(bool isQueryCollider);

    private:
        /** @brief The entity that this collider belongs to. Its ColliderComponent in the physics world holds the shape,
         * the material and all other data of the collider. */
        Entity _entity;

        /** @brief The body that this collider is attached to. */
        Body &_body;
    };

} // namespace Vulkyrie
