module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:body.body;

import glm;
import :collision.collider;
import :physics_world;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.components.transform_component;

export namespace Vulkyrie {

    /** @brief A physical object in the physics world. It belongs to an Entity, has a transform and can have several
     * colliders, which together define its collision geometry.
     */
    class Body {
    public:
        /** @brief Creates the body of an entity.
         * @param entity The entity that this body belongs to. It must have a TransformComponent in the physics world.
         * @param physicsWorld The physics world that this body belongs to. It must outlive the body. */
        Body(Entity entity, PhysicsWorld &physicsWorld);

        VE_DELETE_MOVE_AND_COPY(Body);

        /** @brief Default destructor for Body. */
        virtual ~Body() = default;

        /** @brief Retrieves the Entity associated with this Body.
         * @returns The Entity associated with this Body. */
        [[nodiscard]] VE_INLINE Entity GetEntity() const {
            return _entity;
        }

        /** @brief Retrieves a reference to the PhysicsWorld that this body belongs to.
         * @returns A reference to the PhysicsWorld that this body belongs to. */
        [[nodiscard]] VE_INLINE PhysicsWorld &GetPhysicsWorld() const {
            return _physicsWorld;
        }

        /** @brief Checks whether this body is active. An active body takes part in collision detection and response,
         * and an inactive body doesn't.
         * @returns True if this body is active in the simulation, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsActive() const {
            return _physicsWorld.GetBodyComponentStore().IsBodyActive(_entity);
        }

        /** @brief Activates or deactivates this body. An inactive body stays in the physics world, but takes no part in
         * collision detection or response.
         * @param active True to activate this body, false to deactivate it. */
        virtual void SetIsActive(bool active);

        /** @brief Returns the position and rotation of this body in world space.
         * @returns A const reference to the body's TransformComponent in the physics world. */
        [[nodiscard]] VE_INLINE const TransformComponent &GetTransform() const {
            return _physicsWorld.GetTransformComponentStore().GetTransform(_entity);
        }

        /** @brief Moves and rotates this body. Its colliders keep their position and orientation relative to the body,
         * so they move with it.
         * @param transform The new position and rotation of the body in world space. */
        virtual void SetTransform(const TransformComponent &transform);

        /** @brief Returns one of the colliders that are attached to this body.
         * @param colliderIndex The index of the collider, in the range [0, GetColliderCount()).
         * @returns A reference to the Collider at this index. */
        [[nodiscard]] Collider &GetCollider(size_t colliderIndex);

        /** @brief Returns one of the colliders that are attached to this body, for reading only.
         * @param colliderIndex The index of the collider, in the range [0, GetColliderCount()).
         * @returns A const reference to the Collider at this index. */
        [[nodiscard]] const Collider &GetCollider(size_t colliderIndex) const;

        /** @brief Retrieves the number of colliders currently attached to this body.
         * @returns The number of colliders currently attached to this body. */
        [[nodiscard]] VE_INLINE size_t GetColliderCount() const {
            return _physicsWorld.GetBodyComponentStore().GetColliders(_entity).size();
        }

        /** @brief Creates a collider, attaches it to this body and adds it to the physics simulation.
         * @param collisionShape The shape of the new collider.
         * @param transform The position and rotation of the new collider in the body's local space.
         * @returns A reference to the new collider. It stays valid until the collider is removed from the body. */
        [[nodiscard]] virtual Collider &AddCollider(CollisionShape &collisionShape, const TransformComponent &transform);

        /** @brief Detaches a collider from this body, removes it from the physics simulation and deletes it. References
         * to the collider are invalid after this call.
         * @param collider The collider to remove. It must be attached to this body. */
        virtual void RemoveCollider(Collider &collider);

        /** @brief Removes and deletes all colliders of this body, as RemoveCollider() does for a single one. */
        void RemoveAllColliders();

        /** @brief Checks if a point is inside at least one of this body's colliders.
         * @param point The point to check, in world space.
         * @returns True if one of the colliders contains the point, false otherwise. */
        [[nodiscard]] bool ContainsPoint(const glm::vec3 &point) const;

        /** @brief Checks if an axis-aligned bounding box (AABB) overlaps the AABB of this body. It compares only the
         * two boxes, not the exact shapes of the colliders.
         * @param aabb The box to test, in world space.
         * @returns True if the two boxes overlap, false otherwise. */
        [[nodiscard]] VE_INLINE bool CollidesWith(const AABB &aabb) const {
            return aabb.CollidesWith(GetAABB());
        }

        /** @brief Computes the axis-aligned bounding box (AABB) that encloses all colliders of this body. The box is
         * computed again on every call.
         * @returns The box in world space. For a body without colliders, it is an empty box at the world's origin. */
        [[nodiscard]] AABB GetAABB() const;

        /** @brief Transforms a point from the body's local space to world space.
         * @param localPoint The point in the body's local space.
         * @returns The same point in world space. */
        [[nodiscard]] VE_INLINE glm::vec3 GetWorldPoint(const glm::vec3 &localPoint) const {
            return GetTransform() * localPoint;
        }

        /** @brief Transforms a vector from the body's local space to world space. Only the body's rotation is applied,
         * because a vector is a direction and has no position.
         * @param localVector The vector in the body's local space.
         * @returns The same vector in world space. */
        [[nodiscard]] VE_INLINE glm::vec3 GetWorldVector(const glm::vec3 &localVector) const {
            return GetTransform().Rotation * localVector;
        }

        /** @brief Transforms a point from world space to the body's local space.
         * @param worldPoint The point in world space.
         * @returns The same point in the body's local space. */
        [[nodiscard]] glm::vec3 GetLocalPoint(const glm::vec3 &worldPoint) const;

        /** @brief Transforms a vector from world space to the body's local space. Only the inverse of the body's
         * rotation is applied, because a vector is a direction and has no position.
         * @param worldVector The vector in world space.
         * @returns The same vector in the body's local space. */
        [[nodiscard]] glm::vec3 GetLocalVector(const glm::vec3 &worldVector) const;

        /** @brief Updates the body's "has simulation colliders" flag. It is set if at least one of the body's colliders
         * is a simulation collider, and cleared otherwise. Call it after removing a collider or changing its type. */
        void UpdateHasSimulationCollidersFlag();

    protected:
        /** @brief The entity that this body belongs to. It has a TransformComponent in the physics world. */
        Entity _entity;

        /** @brief The physics world that this body belongs to. Its component stores hold the data of the body, its
         * colliders and its transform. */
        PhysicsWorld &_physicsWorld;

        /** @brief Makes the next broad phase test all colliders of this body for overlaps again, even if they haven't
         * moved. */
        void requestBroadPhaseCollisionCheck();

        void updateBroadPhaseState();
    };

} // namespace Vulkyrie
