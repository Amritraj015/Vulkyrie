module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.world:body.rigid_body;

import glm;
import :body.body;
import :collision.collider;
import :physics_world;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.types.body_type;

export namespace Vulkyrie {

    /** @brief A body with a mass, velocities and an inertia tensor, which moves according to the laws of rigid body
     * dynamics.
     * Its BodyType decides how it behaves. A static body never moves, a dynamic body reacts to forces and collisions,
     * and a kinematic body moves at the velocity that it was given and ignores forces.
     */
    class RigidBody final : public Body {
    public:
        /** @brief Creates the rigid body of an entity.
         * @param entity The entity that this rigid body belongs to. It must have a TransformComponent in the physics
         * world.
         * @param physicsWorld The physics world that this rigid body belongs to. It must outlive the body. */
        RigidBody(Entity entity, PhysicsWorld &physicsWorld);

        VE_DELETE_MOVE_AND_COPY(RigidBody);

        /** @brief Default destructor for Body. */
        ~RigidBody() override = default;

        /** @brief Retrieves the mass of this rigid body.
         * @returns The mass of this rigid body. */
        [[nodiscard]] VE_INLINE f32 GetMass() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetMass(_entity);
        }

        /** @brief Retrieves the linear velocity of this rigid body.
         * @returns The linear velocity of this rigid body. */
        [[nodiscard]] VE_INLINE glm::vec3 GetLinearVelocity() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetLinearVelocity(_entity);
        }

        /** @brief Retrieves the angular velocity of this rigid body.
         * @returns The angular velocity of this rigid body. */
        [[nodiscard]] VE_INLINE glm::vec3 GetAngularVelocity() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetAngularVelocity(_entity);
        }

        /** @brief Returns the inertia tensor of this rigid body in its local space. The tensor says how strongly the
         * body resists a change of its rotation around each local axis.
         * @returns The diagonal of the local inertia tensor. */
        [[nodiscard]] VE_INLINE glm::vec3 GetLocalInertiaTensor() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetLocalInertiaTensor(_entity);
        }

        /** @brief Returns the center of mass of this rigid body in its local space. The body rotates around this point.
         * @returns The local center of mass of this rigid body. */
        [[nodiscard]] VE_INLINE glm::vec3 GetLocalCenterOfMass() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetLocalCenterOfMass(_entity);
        }

        /** @brief Returns the linear damping factor of this rigid body. Damping slows the body down over time, as air
         * resistance does, and a higher factor slows it down faster.
         * @returns The linear damping factor of this rigid body. */
        [[nodiscard]] VE_INLINE f32 GetLinearDamping() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetLinearDamping(_entity);
        }

        /** @brief Sets the linear damping factor of this rigid body. Damping slows the body down over time, as air
         * resistance does, and a higher factor slows it down faster.
         * @param linearDamping The new linear damping factor. It must be greater than or equal to zero. */
        VE_INLINE void SetLinearDamping(f32 linearDamping) {
            VASSERT(linearDamping >= 0.0f, "Linear damping must be greater than or equal to zero.");

            _physicsWorld.GetRigidBodyComponentStore().SetLinearDamping(_entity, linearDamping);
        }

        /** @brief Returns the angular damping factor of this rigid body. Damping slows the body's rotation down over
         * time, as air resistance does, and a higher factor slows it down faster.
         * @returns The angular damping factor of this rigid body. */
        [[nodiscard]] VE_INLINE f32 GetAngularDamping() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetAngularDamping(_entity);
        }

        /** @brief Sets the angular damping factor of this rigid body. Damping slows the body's rotation down over time,
         * as air resistance does, and a higher factor slows it down faster.
         * @param angularDamping The new angular damping factor. It must be greater than or equal to zero. */
        VE_INLINE void SetAngularDamping(f32 angularDamping) {
            VASSERT(angularDamping >= 0.0f, "Angular damping must be greater than or equal to zero.");

            _physicsWorld.GetRigidBodyComponentStore().SetAngularDamping(_entity, angularDamping);
        }

        /** @brief Returns how strongly forces and impulses move this rigid body along each world axis. With a factor of
         * 1 they have their full effect. With a factor of 0 the axis is locked: they can't change the body's velocity
         * along it.
         * @returns The linear lock factor of the x, y and z axes. */
        [[nodiscard]] VE_INLINE glm::vec3 GetLinearLockAxisFactor() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetLinearLockAxisFactor(_entity);
        }

        /** @brief Sets how strongly forces and impulses move this rigid body along each world axis. With a factor of 1
         * they have their full effect. With a factor of 0 the axis is locked: they can't change the body's velocity
         * along it.
         * @param lockAxisFactor The linear lock factor of the x, y and z axes, each in the range [0, 1]. */
        VE_INLINE void SetLinearLockAxisFactor(const glm::vec3 &lockAxisFactor) {
            _physicsWorld.GetRigidBodyComponentStore().SetLinearLockAxisFactor(_entity, lockAxisFactor);
        }

        /** @brief Returns how strongly torques and impulses rotate this rigid body around each world axis. With a
         * factor of 1 they have their full effect. With a factor of 0 the axis is locked: they can't change the body's
         * rotation speed around it.
         * @returns The angular lock factor of the x, y and z axes. */
        [[nodiscard]] VE_INLINE glm::vec3 GetAngularLockAxisFactor() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetAngularLockAxisFactor(_entity);
        }

        /** @brief Sets how strongly torques and impulses rotate this rigid body around each world axis. With a factor
         * of 1 they have their full effect. With a factor of 0 the axis is locked: they can't change the body's
         * rotation speed around it.
         * @param lockAxisFactor The angular lock factor of the x, y and z axes, each in the range [0, 1]. */
        VE_INLINE void SetAngularLockAxisFactor(const glm::vec3 &lockAxisFactor) {
            _physicsWorld.GetRigidBodyComponentStore().SetAngularLockAxisFactor(_entity, lockAxisFactor);
        }

        /** @brief Returns whether this rigid body is static, dynamic or kinematic.
         * @returns The body type of this rigid body. */
        [[nodiscard]] VE_INLINE BodyType GetBodyType() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetBodyType(_entity);
        }

        /** @brief Checks whether the gravity of the physics world acts on this rigid body.
         * @returns True if gravity is enabled for this rigid body, false otherwise. */
        [[nodiscard]] VE_INLINE bool GravityEnabled() const {
            return _physicsWorld.GetRigidBodyComponentStore().IsGravityEnabled(_entity);
        }

        /** @brief Sets whether the gravity of the physics world acts on this rigid body. Without gravity, the body
         * still reacts to other forces and to collisions.
         * @param gravityEnabled True to enable gravity for this rigid body, false to disable it. */
        VE_INLINE void SetGravityEnabled(bool gravityEnabled) {
            _physicsWorld.GetRigidBodyComponentStore().SetGravityEnabled(_entity, gravityEnabled);
        }

        /** @brief Returns the sum of the forces that were applied to this rigid body with the Apply...Force...()
         * methods. The next simulation step turns it into an acceleration.
         * @returns The accumulated external force in world space. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetAccumulatedForce() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetExternalForce(_entity);
        }

        /** @brief Returns the sum of the torques that were applied to this rigid body, including those from forces that
         * don't act at the center of mass. The next simulation step turns it into an angular acceleration.
         * @returns The accumulated external torque in world space. */
        [[nodiscard]] VE_INLINE const glm::vec3 &GetAccumulatedTorque() const {
            return _physicsWorld.GetRigidBodyComponentStore().GetExternalTorque(_entity);
        }

        /** @brief Checks whether this rigid body may fall asleep when it comes to rest. This doesn't say whether the
         * body sleeps right now: see IsSleeping().
         * @returns True if this rigid body is allowed to sleep, false otherwise. */
        [[nodiscard]] VE_INLINE bool CanSleep() const {
            return _physicsWorld.GetRigidBodyComponentStore().CanSleep(_entity);
        }

        /** @brief Checks whether this rigid body sleeps. A body that has come to rest is put to sleep, and isn't
         * simulated until a force, a collision or a change of its properties wakes it up. A static body never sleeps.
         * @returns True if this rigid body sleeps, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsSleeping() const {
            return _physicsWorld.GetRigidBodyComponentStore().IsSleeping(_entity);
        }

        /** @brief Sets the mass of this rigid body. Static and kinematic bodies behave as if their mass were infinite,
         * whatever value they have.
         * @param mass The new mass. It must be greater than or equal to zero. Forces can't accelerate a dynamic body
         * whose mass is zero. */
        void SetMass(f32 mass);

        /** @brief Sets the linear velocity of this rigid body and wakes the body up if the velocity isn't zero. This
         * has no effect on a static body.
         * @param velocity The new linear velocity in world space. */
        void SetLinearVelocity(const glm::vec3 &velocity);

        /** @brief Sets the angular velocity of this rigid body and wakes the body up if the velocity isn't zero. This
         * has no effect on a static body.
         * @param angularVelocity The new angular velocity in world space. */
        void SetAngularVelocity(const glm::vec3 &angularVelocity);

        /** @brief Sets the inertia tensor of this rigid body in its local space. The tensor says how strongly the body
         * resists a change of its rotation around each local axis. UpdateLocalInertiaTensorFromColliders() computes it
         * from the colliders.
         * @param localInertiaTensor The diagonal of the new local inertia tensor. The body can't be rotated around an
         * axis whose component is zero. */
        void SetLocalInertiaTensor(const glm::vec3 &localInertiaTensor);

        /** @brief Sets the center of mass of this rigid body in its local space. The body rotates around this point.
         * UpdateLocalCenterOfMassFromColliders() computes it from the colliders.
         * The linear velocity of a dynamic body changes as well, because it is the velocity of the center of mass.
         * @param localCenterOfMass The new local center of mass. */
        void SetLocalCenterOfMass(const glm::vec3 &localCenterOfMass);

        /** @brief Computes the local center of mass from the volumes, densities and positions of the attached
         * colliders. Call it after adding, removing or changing a collider. */
        void UpdateLocalCenterOfMassFromColliders();

        /** @brief Computes the local inertia tensor from the attached colliders and the current center of mass. Call it
         * after adding, removing or changing a collider, and after updating the center of mass. */
        void UpdateLocalInertiaTensorFromColliders();

        /** @brief Computes the mass as the sum of the masses of the attached colliders. Call it after adding, removing
         * or changing a collider. */
        void UpdateMassFromColliders();

        /** @brief Computes the mass, the local center of mass and the local inertia tensor from the attached colliders.
         * Call it after adding, removing or changing a collider. */
        void UpdateMassPropertiesFromColliders();

        /** @brief Changes this rigid body into a static, dynamic or kinematic one. This clears its accumulated force
         * and torque and wakes it up. A body that becomes static also loses its velocities.
         * @param bodyType The new body type. */
        void SetBodyType(BodyType bodyType);

        /** @brief Applies a force at the center of mass of this rigid body, and wakes the body up if it sleeps. The
         * force is added to the accumulated force for the next simulation step. This has no effect on static and
         * kinematic bodies.
         * @param force The force in the body's local space. */
        void ApplyLocalForceAtCenterOfMass(const glm::vec3 &force);

        /** @brief Applies a force at the center of mass of this rigid body, and wakes the body up if it sleeps. The
         * force is added to the accumulated force for the next simulation step. This has no effect on static and
         * kinematic bodies.
         * @param force The force in world space. */
        void ApplyWorldForceAtCenterOfMass(const glm::vec3 &force);

        /** @brief Applies a force at a point of this rigid body, and wakes the body up if it sleeps. The force is added
         * to the accumulated force for the next simulation step. It also adds a torque unless it points through the
         * center of mass. This has no effect on static and kinematic bodies.
         * @param force The force in the body's local space.
         * @param localPoint The point where the force acts, in the body's local space. */
        void ApplyLocalForceAtLocalPoint(const glm::vec3 &force, const glm::vec3 &localPoint);

        /** @brief Applies a force at a point of this rigid body, and wakes the body up if it sleeps. The force is added
         * to the accumulated force for the next simulation step. It also adds a torque unless it points through the
         * center of mass. This has no effect on static and kinematic bodies.
         * @param force The force in world space.
         * @param localPoint The point where the force acts, in the body's local space. */
        void ApplyWorldForceAtLocalPoint(const glm::vec3 &force, const glm::vec3 &localPoint);

        /** @brief Applies a force at a point of this rigid body, and wakes the body up if it sleeps. The force is added
         * to the accumulated force for the next simulation step. It also adds a torque unless it points through the
         * center of mass. This has no effect on static and kinematic bodies.
         * @param force The force in the body's local space.
         * @param worldPoint The point where the force acts, in world space. */
        void ApplyLocalForceAtWorldPoint(const glm::vec3 &force, const glm::vec3 &worldPoint);

        /** @brief Applies a force at a point of this rigid body, and wakes the body up if it sleeps. The force is added
         * to the accumulated force for the next simulation step. It also adds a torque unless it points through the
         * center of mass. This has no effect on static and kinematic bodies.
         * @param force The force in world space.
         * @param worldPoint The point where the force acts, in world space. */
        void ApplyWorldForceAtWorldPoint(const glm::vec3 &force, const glm::vec3 &worldPoint);

        /** @brief Applies a torque to this rigid body, and wakes the body up if it sleeps. The torque is added to the
         * accumulated torque for the next simulation step. This has no effect on static and kinematic bodies.
         * @param torque The torque in the body's local space. */
        void ApplyLocalTorque(const glm::vec3 &torque);

        /** @brief Applies a torque to this rigid body, and wakes the body up if it sleeps. The torque is added to the
         * accumulated torque for the next simulation step. This has no effect on static and kinematic bodies.
         * @param torque The torque in world space. */
        void ApplyWorldTorque(const glm::vec3 &torque);

        /** @brief Resets the accumulated external force applied to this rigid body to zero. The body must be a dynamic body for this method to have any
         * effect, as static and kinematic bodies do not respond to forces. */
        void ResetForce();

        /** @brief Resets the accumulated external torque applied to this rigid body to zero. The body must be a dynamic body for this method to have any
         * effect, as static and kinematic bodies do not respond to torques. */
        void ResetTorque();

        /** @brief Sets whether this rigid body may fall asleep when it comes to rest. A body that may not sleep is
         * always simulated, and is woken up by this call if it sleeps. This has no effect on a static body.
         * @param canSleep True to allow this rigid body to sleep, false to keep it awake. */
        void SetCanSleep(bool canSleep);

        /** @brief Puts this rigid body to sleep or wakes it up. A sleeping body isn't simulated until something wakes
         * it up, and it loses its velocities and its accumulated force and torque. This has no effect on static and
         * inactive bodies.
         * @param sleeping True to put this rigid body to sleep, false to wake it up. */
        void SetIsSleeping(bool sleeping);

        /** @brief Moves and rotates this rigid body and wakes it up. Its colliders move with it. The linear velocity
         * changes as well, to match the new position of the center of mass.
         * @param transform The new position and rotation of the body in world space. */
        void SetTransform(const TransformComponent &transform) override;

        /** @brief Activates or deactivates this rigid body. An inactive body stays in the physics world, but isn't
         * simulated and takes no part in collision detection.
         * @param isActive True to activate this rigid body, false to deactivate it. */
        void SetIsActive(bool isActive) override;

        /** @brief Overrides the AddCollider method from the Body class to add a new collider to this rigid body using the specified collision shape and
         * local transform.
         * @param collisionShape The CollisionShape that defines the geometry of the new collider to be added to this rigid body.
         * @param transform The local transform of the new collider relative to this rigid body's origin.
         * @returns A reference to the newly created Collider that has been added to this rigid body. */
        Collider &AddCollider(CollisionShape &collisionShape, const TransformComponent &transform) override;

        /** @brief Overrides the RemoveCollider method from the Body class to remove a collider from this rigid body.
         * @param collider The collider to be removed from this rigid body. The collider must be currently attached to this body. */
        void RemoveCollider(Collider &collider) override;

    private:
        void enableOverlappingPairs();
        void checkForDisabledOverlappingPairs();
        void awakeNeighborDisabledBodies();
    };

} // namespace Vulkyrie
