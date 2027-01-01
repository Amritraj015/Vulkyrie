module;

#include "vulkyrie_macros.hpp"

module vulkyrie.physics.world;

import std;
import glm;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.physics_world_settings;
import vulkyrie.physics.types.body_type;
import vulkyrie.physics.types.material;

namespace Vulkyrie {

    RigidBody::RigidBody(Entity entity, PhysicsWorld &physicsWorld)
        : Body(entity, physicsWorld) {};

    void RigidBody::SetTransform(const TransformComponent &transform) {
        RigidBodyComponentStore &rigidBodyComponentStore = _physicsWorld.GetRigidBodyComponentStore();
        const glm::vec3 oldCenterOfMass = rigidBodyComponentStore.GetWorldCenterOfMass(_entity);
        const glm::vec3 centerOfMassLocal = rigidBodyComponentStore.GetLocalCenterOfMass(_entity);

        // Calculate the new world-space center of mass based on the
        // new transform and the local center of mass, and update it in the component store.
        const glm::vec3 newCenterOfMass = transform * centerOfMassLocal;
        rigidBodyComponentStore.SetWorldCenterOfMass(_entity, newCenterOfMass);

        // The linear velocity is the velocity of the center of mass, so it changes when the center of mass moves. The
        // angular velocity stays the same.
        // newLinearVelocity = oldLinearVelocity + cross(angularVelocity, newCenterOfMass - oldCenterOfMass)
        glm::vec3 linearVelocity = rigidBodyComponentStore.GetLinearVelocity(_entity);
        const glm::vec3 angularVelocity = rigidBodyComponentStore.GetAngularVelocity(_entity);
        linearVelocity += glm::cross(angularVelocity, newCenterOfMass - oldCenterOfMass);

        // Set the new linear velocity in the component store to account for the change in center of mass position.
        rigidBodyComponentStore.SetLinearVelocity(_entity, linearVelocity);

        // A static body has no velocity that could move it to the new transform, so set its constrained position and
        // orientation directly.
        if (BodyType::Static == GetBodyType()) {
            rigidBodyComponentStore.SetConstrainedPosition(_entity, transform.Position);
            rigidBodyComponentStore.SetConstrainedOrientation(_entity, transform.Rotation);
        }

        // The body was moved, so it must be simulated again.
        SetIsSleeping(false);

        // Finally, we can set the new transform in the TransformComponentStore
        // to update the body's position and rotation in the physics world.
        Body::SetTransform(transform);
    }

    void RigidBody::SetMass(f32 mass) {
        VASSERT(mass >= 0.0f, "Mass must be greater than or equal zero.");

        RigidBodyComponentStore &rigidBodyComponentStore = _physicsWorld.GetRigidBodyComponentStore();
        rigidBodyComponentStore.SetMass(_entity, mass);

        if (BodyType::Dynamic == GetBodyType()) {
            if (mass > 0.0f) {
                // For a dynamic body with positive mass, the inverse mass is simply 1 / mass.
                rigidBodyComponentStore.SetInverseMass(_entity, 1.0f / mass);
            } else {
                // For a dynamic body with zero mass, we treat it as immovable and set inverse mass to zero.
                rigidBodyComponentStore.SetInverseMass(_entity, 0.0f);
            }
        }
    }

    void RigidBody::SetLinearVelocity(const glm::vec3 &velocity) {
        // If this is a static body, it should not have its velocity changed,
        // so we can skip setting the velocity and return early.
        if (BodyType::Static == GetBodyType()) {
            return;
        }

        // Else, set the new linear velocity in the component store.
        _physicsWorld.GetRigidBodyComponentStore().SetLinearVelocity(_entity, velocity);

        // A velocity that isn't zero makes the body move, so wake it up.
        if (glm::dot(velocity, velocity) > 0.0f) {
            SetIsSleeping(false);
        }
    }

    void RigidBody::SetAngularVelocity(const glm::vec3 &angularVelocity) {
        // If this is a static body, it should not have its angular velocity changed,
        // so we can skip setting the angular velocity and return early.
        if (BodyType::Static == GetBodyType()) {
            return;
        }

        // Else, set the new angular velocity in the component store.
        _physicsWorld.GetRigidBodyComponentStore().SetAngularVelocity(_entity, angularVelocity);

        // A velocity that isn't zero makes the body rotate, so wake it up.
        if (glm::dot(angularVelocity, angularVelocity) > 0.0f) {
            SetIsSleeping(false);
        }
    }

    void RigidBody::SetLocalInertiaTensor(const glm::vec3 &localInertiaTensor) {
        RigidBodyComponentStore &rigidBodyComponentStore = _physicsWorld.GetRigidBodyComponentStore();

        // Set the new local inertia tensor in the component store.
        rigidBodyComponentStore.SetLocalInertiaTensor(_entity, localInertiaTensor);

        // If this is a dynamic body, we need to update the inverse mass and inverse inertia tensor in the component store as well.
        if (BodyType::Dynamic == GetBodyType()) {
            rigidBodyComponentStore.SetInverseLocalInertiaTensor(_entity,
                                                                 glm::vec3(localInertiaTensor.x > 0.0f ? 1.0f / localInertiaTensor.x : 0.0f,
                                                                           localInertiaTensor.y > 0.0f ? 1.0f / localInertiaTensor.y : 0.0f,
                                                                           localInertiaTensor.z > 0.0f ? 1.0f / localInertiaTensor.z : 0.0f));
        }
    }

    void RigidBody::SetLocalCenterOfMass(const glm::vec3 &localCenterOfMass) {
        RigidBodyComponentStore &rigidBodyComponentStore = _physicsWorld.GetRigidBodyComponentStore();

        // First, we need to calculate the new world-space center of mass based on the new local center of mass and the body's current transform.
        const glm::vec3 oldCenterOfMass = rigidBodyComponentStore.GetWorldCenterOfMass(_entity);
        const TransformComponent &transform = GetTransform();
        const glm::vec3 newCenterOfMass = transform * localCenterOfMass;

        // Update the local and world-space center of mass in the component store.
        rigidBodyComponentStore.SetLocalCenterOfMass(_entity, localCenterOfMass);
        rigidBodyComponentStore.SetWorldCenterOfMass(_entity, newCenterOfMass);

        // The linear velocity is the velocity of the center of mass, so it changes when the center of mass moves. The
        // angular velocity stays the same.
        // newLinearVelocity = oldLinearVelocity + cross(angularVelocity, newCenterOfMass - oldCenterOfMass)
        if (BodyType::Dynamic == GetBodyType()) {
            glm::vec3 linearVelocity = rigidBodyComponentStore.GetLinearVelocity(_entity);
            const glm::vec3 angularVelocity = rigidBodyComponentStore.GetAngularVelocity(_entity);
            linearVelocity += glm::cross(angularVelocity, newCenterOfMass - oldCenterOfMass);
            rigidBodyComponentStore.SetLinearVelocity(_entity, linearVelocity);
        }
    }

    void RigidBody::UpdateLocalCenterOfMassFromColliders() {
        ColliderComponentStore &colliderComponentStore = _physicsWorld.GetColliderComponentStore();

        f32 totalMass(0.0f);
        glm::vec3 centerOfMassLocal(0.0f);

        // Get all colliders associated with this body.
        const std::vector<Entity> &colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);

        // Iterate through each collider and accumulate the mass-weighted position of the center of mass in local space, as well as the total mass.
        for (Entity colliderEntity : colliderEntities) {
            const f32 colliderVolume = colliderComponentStore.GetCollisionShape(colliderEntity).GetVolume();
            const f32 colliderDensity = colliderComponentStore.GetMaterial(colliderEntity).GetDensity();

            // The mass of a collider is the weight of its position in the body's center of mass.
            const f32 colliderMass = colliderVolume * colliderDensity;

            const TransformComponent &localToBodyTransform = colliderComponentStore.GetLocalToBodyTransform(colliderEntity);

            // The center of mass contribution from this collider is its local position (from the local to body transform) weighted by its mass.
            centerOfMassLocal += localToBodyTransform.Position * colliderMass;

            // We also accumulate the total mass of the body by summing up the masses of all its colliders.
            totalMass += colliderMass;
        }

        // Finally, we can calculate the overall center of mass in local space
        // by dividing the accumulated mass-weighted position by the total mass.
        if (totalMass > 0.0f) {
            centerOfMassLocal /= totalMass;
        }

        // Set the new local center of mass in the component store, which will also
        // update the world center of mass and adjust the linear velocity accordingly.
        SetLocalCenterOfMass(centerOfMassLocal);
    }

    void RigidBody::UpdateLocalInertiaTensorFromColliders() {
        glm::mat3 inertiaTensor(0.0f);

        ColliderComponentStore &colliderComponentStore = _physicsWorld.GetColliderComponentStore();
        RigidBodyComponentStore &rigidBodyComponentStore = _physicsWorld.GetRigidBodyComponentStore();
        const std::vector<Entity> &colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);

        // The parallel axis theorem requires the displacement from each collider's center to the body's
        // center of mass, so we need to fetch it before iterating over colliders.
        const glm::vec3 centerOfMassLocal = rigidBodyComponentStore.GetLocalCenterOfMass(_entity);

        for (Entity colliderEntity : colliderEntities) {
            const auto &shape = colliderComponentStore.GetCollisionShape(colliderEntity);
            const f32 colliderVolume = shape.GetVolume();
            const f32 colliderDensity = colliderComponentStore.GetMaterial(colliderEntity).GetDensity();
            const f32 colliderMass = colliderVolume * colliderDensity;

            // Get the inertia tensor of this shape in its own local frame (returned as a diagonal vec3).
            const glm::vec3 shapeInertiaDiag = shape.GetLocalInertiaTensor(colliderMass);

            // Rotate the diagonal shape tensor into body space: I_body = R * diag(I_shape) * R^T
            const TransformComponent &localToBodyTransform = colliderComponentStore.GetLocalToBodyTransform(colliderEntity);
            const glm::mat3 R = glm::mat3_cast(localToBodyTransform.Rotation);
            const glm::mat3 shapeInertiaMat(shapeInertiaDiag.x, 0.0f, 0.0f, 0.0f, shapeInertiaDiag.y, 0.0f, 0.0f, 0.0f, shapeInertiaDiag.z);
            const glm::mat3 bodyFrameTensor = R * shapeInertiaMat * glm::transpose(R);

            // Apply the parallel axis theorem to shift the tensor from the collider's center to the
            // body's center of mass: I_shifted = I_body + m * (|d|^2 * I3 - d (x) d)
            const glm::vec3 d = localToBodyTransform.Position - centerOfMassLocal;
            const glm::mat3 parallelAxisTerm = colliderMass * (glm::dot(d, d) * glm::mat3(1.0f) - glm::outerProduct(d, d));

            inertiaTensor += bodyFrameTensor + parallelAxisTerm;
        }

        // The result is a symmetric 3x3 matrix, of which only the diagonal is stored as the local inertia tensor. This
        // is exact if the axes of all colliders are aligned with the axes of the body. For other bodies it is an
        // approximation that is common in games.
        SetLocalInertiaTensor(glm::vec3(inertiaTensor[0][0], inertiaTensor[1][1], inertiaTensor[2][2]));
    }

    void RigidBody::UpdateMassFromColliders() {
        f32 totalMass(0.0f);
        ColliderComponentStore &colliderComponentStore = _physicsWorld.GetColliderComponentStore();

        // Get all colliders associated with this body.
        const std::vector<Entity> &colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);

        // Add up the masses of the colliders. The mass of a collider is its volume multiplied by its density.
        for (Entity colliderEntity : colliderEntities) {
            const f32 colliderVolume = colliderComponentStore.GetCollisionShape(colliderEntity).GetVolume();
            const f32 colliderDensity = colliderComponentStore.GetMaterial(colliderEntity).GetDensity();
            const f32 colliderMass = colliderVolume * colliderDensity;

            totalMass += colliderMass;
        }

        // Finally, we can set the total mass of the body in the component store,
        // which will also update the inverse mass for dynamic bodies.
        SetMass(totalMass);
    }

    void RigidBody::UpdateMassPropertiesFromColliders() {
        ColliderComponentStore &colliderComponentStore = _physicsWorld.GetColliderComponentStore();
        const std::vector<Entity> &colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);

        // ── Pass 1: accumulate total mass and mass-weighted local center of mass ──
        f32 totalMass(0.0f);
        glm::vec3 centerOfMassLocal(0.0f);

        for (Entity colliderEntity : colliderEntities) {
            const CollisionShape &shape = colliderComponentStore.GetCollisionShape(colliderEntity);
            const f32 colliderMass = shape.GetVolume() * colliderComponentStore.GetMaterial(colliderEntity).GetDensity();
            centerOfMassLocal += colliderComponentStore.GetLocalToBodyTransform(colliderEntity).Position * colliderMass;
            totalMass += colliderMass;
        }

        if (totalMass > 0.0f) {
            centerOfMassLocal /= totalMass;
        }

        // Commit mass (also updates inverse mass for dynamic bodies).
        SetMass(totalMass);

        // Store the local and the world center of mass, and adjust the linear velocity to the new center of mass.
        SetLocalCenterOfMass(centerOfMassLocal);

        // ── Pass 2: accumulate inertia tensor using the now-known center of mass ──
        glm::mat3 inertiaTensor(0.0f);

        for (Entity colliderEntity : colliderEntities) {
            const CollisionShape &shape = colliderComponentStore.GetCollisionShape(colliderEntity);
            const f32 colliderMass = shape.GetVolume() * colliderComponentStore.GetMaterial(colliderEntity).GetDensity();
            const glm::vec3 shapeInertiaDiag = shape.GetLocalInertiaTensor(colliderMass);

            const TransformComponent &localToBodyTransform = colliderComponentStore.GetLocalToBodyTransform(colliderEntity);
            const glm::mat3 R = glm::mat3_cast(localToBodyTransform.Rotation);
            const glm::mat3 shapeInertiaMat(shapeInertiaDiag.x, 0.0f, 0.0f, 0.0f, shapeInertiaDiag.y, 0.0f, 0.0f, 0.0f, shapeInertiaDiag.z);
            const glm::mat3 bodyFrameTensor = R * shapeInertiaMat * glm::transpose(R);

            const glm::vec3 d = localToBodyTransform.Position - centerOfMassLocal;
            const glm::mat3 parallelAxisTerm = colliderMass * (glm::dot(d, d) * glm::mat3(1.0f) - glm::outerProduct(d, d));
            inertiaTensor += bodyFrameTensor + parallelAxisTerm;
        }

        // Commit inertia tensor (also updates inverse tensor for dynamic bodies).
        SetLocalInertiaTensor(glm::vec3(inertiaTensor[0][0], inertiaTensor[1][1], inertiaTensor[2][2]));
    }

    void RigidBody::SetBodyType(BodyType bodyType) {
        if (GetBodyType() == bodyType) {
            return;
        }

        RigidBodyComponentStore &rigidBodyComponentStore = _physicsWorld.GetRigidBodyComponentStore();
        rigidBodyComponentStore.SetBodyType(_entity, bodyType);

        if (BodyType::Static == bodyType) {
            rigidBodyComponentStore.SetLinearVelocity(_entity, glm::vec3(0));
            rigidBodyComponentStore.SetAngularVelocity(_entity, glm::vec3(0));

            const TransformComponent &transform = GetTransform();
            rigidBodyComponentStore.SetConstrainedPosition(_entity, transform.Position);
            rigidBodyComponentStore.SetConstrainedOrientation(_entity, transform.Rotation);
        }

        if (BodyType::Static == bodyType || BodyType::Kinematic == bodyType) {
            rigidBodyComponentStore.SetInverseMass(_entity, 0.0f);
            rigidBodyComponentStore.SetInverseLocalInertiaTensor(_entity, glm::vec3(0));
            rigidBodyComponentStore.SetInverseWorldInertiaTensor(_entity, glm::mat3(0));
        } else {
            const f32 mass = GetMass();

            if (mass > 0.0f) {
                rigidBodyComponentStore.SetInverseMass(_entity, 1.0f / mass);
            } else {
                rigidBodyComponentStore.SetInverseMass(_entity, 0.0f);
            }

            const glm::vec3 localInertiaTensor = GetLocalInertiaTensor();
            rigidBodyComponentStore.SetInverseLocalInertiaTensor(_entity,
                                                                 glm::vec3(localInertiaTensor.x > 0.0f ? 1.0f / localInertiaTensor.x : 0.0f,
                                                                           localInertiaTensor.y > 0.0f ? 1.0f / localInertiaTensor.y : 0.0f,
                                                                           localInertiaTensor.z > 0.0f ? 1.0f / localInertiaTensor.z : 0.0f));
        }

        _physicsWorld.SetActiveStatusForBody(_entity, BodyType::Static != bodyType);

        SetIsSleeping(false);

        if (BodyType::Static == bodyType) {
            checkForDisabledOverlappingPairs();
        }

        rigidBodyComponentStore.SetExternalForce(_entity, glm::vec3(0));
        rigidBodyComponentStore.SetExternalTorque(_entity, glm::vec3(0));
    }

    void RigidBody::SetIsSleeping(bool sleeping) {
        RigidBodyComponentStore &rigidBodyComponentStore = _physicsWorld.GetRigidBodyComponentStore();
        const bool isCurrentlySleeping = rigidBodyComponentStore.IsSleeping(_entity);

        if (sleeping == isCurrentlySleeping) {
            return;
        }

        if (GetBodyType() == BodyType::Static) {
            return;
        }

        if (!IsActive()) {
            VASSERT(isCurrentlySleeping, "Inactive bodies should always be sleeping.");
            return;
        }

        if (sleeping || isCurrentlySleeping) {
            rigidBodyComponentStore.SetSleepTime(_entity, 0.0f);
        }

        rigidBodyComponentStore.SetIsSleeping(_entity, sleeping);

        _physicsWorld.SetActiveStatusForBody(_entity, !sleeping);

        if (sleeping) {

            checkForDisabledOverlappingPairs();

            rigidBodyComponentStore.SetLinearVelocity(_entity, glm::vec3(0));
            rigidBodyComponentStore.SetAngularVelocity(_entity, glm::vec3(0));
            rigidBodyComponentStore.SetExternalForce(_entity, glm::vec3(0));
            rigidBodyComponentStore.SetExternalTorque(_entity, glm::vec3(0));
        } else {

            enableOverlappingPairs();

            requestBroadPhaseCollisionCheck();
        }
    }

    void RigidBody::ApplyLocalForceAtCenterOfMass(const glm::vec3 &force) {
        // Convert the local-space force to world space by applying the body's rotation from its transform.
        const glm::vec3 worldForce = GetTransform().Rotation * force;

        // Then we can apply the transformed world-space force at the center of mass of the body.
        ApplyWorldForceAtCenterOfMass(worldForce);
    }

    void RigidBody::ApplyWorldForceAtCenterOfMass(const glm::vec3 &force) {
        // If this not a dynamic body, it should not have forces applied to it,
        // so we can skip applying the force and return early.
        if (BodyType::Dynamic != GetBodyType()) {
            return;
        }

        // A sleeping body isn't simulated, so wake it up before the force is added.
        if (IsSleeping()) {
            SetIsSleeping(false);
        }

        // Add the new force to the accumulated external force.
        const glm::vec3 &externalForce = GetAccumulatedForce();
        _physicsWorld.GetRigidBodyComponentStore().SetExternalForce(_entity, externalForce + force);
    }

    void RigidBody::ApplyLocalForceAtLocalPoint(const glm::vec3 &force, const glm::vec3 &localPoint) {
        // Convert the local-space force to world space by applying the body's rotation from its transform.
        const glm::vec3 worldForce = GetTransform().Rotation * force;

        // Then we can apply the transformed world-space force at the specified local point on the body.
        ApplyWorldForceAtLocalPoint(worldForce, localPoint);
    }

    void RigidBody::ApplyWorldForceAtLocalPoint(const glm::vec3 &force, const glm::vec3 &localPoint) {
        // If this is not a dynamic body, it should not have forces applied to it,
        // so we can skip applying the force and return early.
        if (BodyType::Dynamic != GetBodyType()) {
            return;
        }

        // A sleeping body isn't simulated, so wake it up before the force is added.
        if (IsSleeping()) {
            SetIsSleeping(false);
        }

        RigidBodyComponentStore &rigidBodyComponentStore = _physicsWorld.GetRigidBodyComponentStore();

        // Add the new force to the accumulated external force.
        const glm::vec3 &externalForce = GetAccumulatedForce();
        rigidBodyComponentStore.SetExternalForce(_entity, externalForce + force);

        // We also need to calculate the torque generated by applying the force at the specified local
        // point and accumulate it with any existing external torque in the component store.
        const glm::vec3 &externalTorque = GetAccumulatedTorque();
        const glm::vec3 &centerOfMassWorld = rigidBodyComponentStore.GetWorldCenterOfMass(_entity);
        const glm::vec3 worldPoint = GetTransform() * localPoint;
        const glm::vec3 torqueFromForce = glm::cross(worldPoint - centerOfMassWorld, force);
        rigidBodyComponentStore.SetExternalTorque(_entity, externalTorque + torqueFromForce);
    }

    void RigidBody::ApplyLocalForceAtWorldPoint(const glm::vec3 &force, const glm::vec3 &worldPoint) {
        // Convert the local-space force to world space by applying the body's rotation from its transform.
        const glm::vec3 worldForce = GetTransform().Rotation * force;

        // Then we can apply the transformed world-space force at the specified world point on the body.
        ApplyWorldForceAtWorldPoint(worldForce, worldPoint);
    }

    void RigidBody::ApplyWorldForceAtWorldPoint(const glm::vec3 &force, const glm::vec3 &worldPoint) {
        // If this is not a dynamic body, it should not have forces applied to it,
        // so we can skip applying the force and return early.
        if (BodyType::Dynamic != GetBodyType()) {
            return;
        }

        // A sleeping body isn't simulated, so wake it up before the force is added.
        if (IsSleeping()) {
            SetIsSleeping(false);
        }

        RigidBodyComponentStore &rigidBodyComponentStore = _physicsWorld.GetRigidBodyComponentStore();

        // Add the new force to the accumulated external force.
        const glm::vec3 &externalForce = GetAccumulatedForce();
        rigidBodyComponentStore.SetExternalForce(_entity, externalForce + force);

        // We also need to calculate the torque generated by applying the force at the specified world
        // point and accumulate it with any existing external torque in the component store.
        const glm::vec3 &externalTorque = GetAccumulatedTorque();
        const glm::vec3 &centerOfMassWorld = rigidBodyComponentStore.GetWorldCenterOfMass(_entity);
        const glm::vec3 torqueFromForce = glm::cross(worldPoint - centerOfMassWorld, force);
        rigidBodyComponentStore.SetExternalTorque(_entity, externalTorque + torqueFromForce);
    }

    void RigidBody::ApplyLocalTorque(const glm::vec3 &torque) {
        // Convert the local-space torque to world space by applying the body's rotation from its transform.
        const glm::vec3 worldTorque = GetTransform().Rotation * torque;

        // Then we can apply the transformed world-space torque to the body.
        ApplyWorldTorque(worldTorque);
    }

    void RigidBody::ApplyWorldTorque(const glm::vec3 &torque) {
        // If this is not a dynamic body, it should not have torques applied to it,
        // so we can skip applying the torque and return early.
        if (BodyType::Dynamic != GetBodyType()) {
            return;
        }

        RigidBodyComponentStore &rigidBodyComponentStore = _physicsWorld.GetRigidBodyComponentStore();

        // Else, accumulate the new torque with any existing external torque in the component store.
        const glm::vec3 currentTorque = rigidBodyComponentStore.GetExternalTorque(_entity);
        const glm::vec3 newTorque = currentTorque + torque;
        rigidBodyComponentStore.SetExternalTorque(_entity, newTorque);

        // A torque that isn't zero makes the body rotate, so wake it up.
        if (glm::dot(newTorque, newTorque) > 0.0f) {
            SetIsSleeping(false);
        }
    }

    void RigidBody::ResetForce() {
        // If the body is not dynamic, it should not have forces applied to it, so we can skip resetting.
        if (BodyType::Dynamic != GetBodyType()) return;

        // Else reset the accumulated force to zero for the next simulation step.
        _physicsWorld.GetRigidBodyComponentStore().SetExternalForce(_entity, glm::vec3(0.0f));
    }

    void RigidBody::ResetTorque() {
        // If the body is not dynamic, it should not have torques applied to it, so we can skip resetting.
        if (BodyType::Dynamic != GetBodyType()) return;

        // Else reset the accumulated torque to zero for the next simulation step.
        _physicsWorld.GetRigidBodyComponentStore().SetExternalTorque(_entity, glm::vec3(0.0f));
    }

    void RigidBody::SetCanSleep(bool canSleep) {
        // A static body is never simulated, so it can't sleep.
        if (BodyType::Static == GetBodyType()) {
            return;
        }

        // Set the can sleep flag in the component store,
        // which will allow or disallow the body from being put to sleep by the physics simulation.
        _physicsWorld.GetRigidBodyComponentStore().SetCanSleep(_entity, canSleep);

        // If canSleep is false, we need to wake the body up if it's currently sleeping, since it should not be allowed to sleep.
        if (!canSleep) {
            SetIsSleeping(false);
        }
    }

    void RigidBody::SetIsActive(bool isActive) {
        // If the body is currently in the desired active state,
        // we can skip changing it and return early.
        if (IsActive() == isActive) {
            return;
        }

        // When activating a body, we need to wake it up if it's currently sleeping,
        // since an active body should be able to participate in the simulation and respond to forces.
        SetIsSleeping(!isActive);

        // Set the active status on the body component store,
        // which will also disable the body in the physics world when deactivating.
        Body::SetIsActive(isActive);
    }

    Collider &RigidBody::AddCollider(CollisionShape &collisionShape, const TransformComponent &transform) {
        // Create a new entity and runtime collider bound to this body.
        Entity colliderEntity = _physicsWorld.GetEntityManager().CreateEntity();
        auto *collider = new Collider(colliderEntity, *this);

        // Build the collider's local-to-world transform and default material from the world settings.
        const TransformComponent localToWorldTransform = GetTransform() * transform;
        const PhysicsWorldSettings &settings = _physicsWorld.GetSettings();
        Material material(settings.FrictionCoefficient, settings.RestitutionCoefficient);

        ColliderComponent colliderComponent{
            _entity,
            transform,
            &collisionShape,
            0x0001, // Default to category 1
            0xFFFF, // Default to colliding with all categories
            localToWorldTransform,
            material // Default material
        };

        // Put the new collider into the same zone of its component store as the body. The collider of a sleeping or
        // static body therefore goes into the disabled zone.
        const bool isDisabled = _physicsWorld.GetRigidBodyComponentStore().EntityDisabled(_entity);
        _physicsWorld.GetColliderComponentStore().AddComponent(colliderEntity, colliderComponent, !isDisabled);
        _physicsWorld.GetBodyComponentStore().AddColliderToBody(_entity, colliderEntity);
        _physicsWorld.RegisterCollider(colliderEntity, *collider);

        // Add the collider to the broad phase only if the body is active. This checks the active flag and not the
        // disabled zone, because a sleeping body also needs its colliders in the broad phase: a collision can only wake
        // it up if they are there.
        const bool isActive = IsActive();

        if (isActive) {
            const AABB aabb = collisionShape.ComputeTransformedAABB(localToWorldTransform);
            _physicsWorld.GetCollisionSystem().AddCollider(colliderEntity, aabb);
        }

        // A rigid body's colliders participate in the simulation, so mark the body as having simulation colliders.
        _physicsWorld.GetBodyComponentStore().SetHasSimulationColliders(_entity, true);

        return *collider;
    }

    void RigidBody::RemoveCollider(Collider &collider) {
        // Without this collider, a neighbor that sleeps against this body may start to move. So wake up the neighbors
        // that were colliding with it before the collider is removed.
        awakeNeighborDisabledBodies();

        Body::RemoveCollider(collider);
    }

    void RigidBody::enableOverlappingPairs() {
        // Enable all overlapping pairs of this body's colliders again. They were disabled while the body slept.
        const std::vector<Entity> &colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);
        auto &colliderStore = _physicsWorld.GetColliderComponentStore();
        auto &collisionSystem = _physicsWorld.GetCollisionSystem();

        for (const Entity colliderEntity : colliderEntities) {
            const std::vector<u64> &overlappingPairs = colliderStore.GetOverlappingPairs(colliderEntity);

            for (const u64 pairID : overlappingPairs) {
                const OverlappingPair &pair = collisionSystem.GetOverlappingPair(pairID);

                if (!pair.IsEnabled) {
                    collisionSystem.EnableOverlappingPair(pairID);
                }
            }
        }
    }

    void RigidBody::checkForDisabledOverlappingPairs() {
        // Disable the overlapping pairs of this body in which both bodies are disabled, which means asleep or static.
        // Neither of them can move, so their contacts don't have to be solved.
        const std::vector<Entity> &colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);
        auto &collisionSystem = _physicsWorld.GetCollisionSystem();
        auto &colliderStore = _physicsWorld.GetColliderComponentStore();
        auto &rigidBodyStore = _physicsWorld.GetRigidBodyComponentStore();

        for (const Entity colliderEntity : colliderEntities) {
            const std::vector<u64> &overlappingPairs = colliderStore.GetOverlappingPairs(colliderEntity);

            for (const u64 pairID : overlappingPairs) {
                const OverlappingPair &pair = collisionSystem.GetOverlappingPair(pairID);

                const Entity body1Entity = colliderStore.GetBodyEntity(pair.ColliderOneEntity);
                const Entity body2Entity = colliderStore.GetBodyEntity(pair.ColliderTwoEntity);

                const bool body1Disabled = rigidBodyStore.EntityDisabled(body1Entity);
                const bool body2Disabled = rigidBodyStore.EntityDisabled(body2Entity);

                if (body1Disabled && body2Disabled) {
                    collisionSystem.DisableOverlappingPair(pairID);
                }
            }
        }
    }

    void RigidBody::awakeNeighborDisabledBodies() {
        // After a change of this body, such as a removed collider, a sleeping neighbor that touches it may start to
        // move. So wake up every disabled body that was colliding with this one in the last frame.
        auto &colliderStore = _physicsWorld.GetColliderComponentStore();
        auto &rigidBodyStore = _physicsWorld.GetRigidBodyComponentStore();
        auto &collisionSystem = _physicsWorld.GetCollisionSystem();

        const std::vector<Entity> &colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);

        for (const Entity colliderEntity : colliderEntities) {
            const std::vector<u64> &overlappingPairs = colliderStore.GetOverlappingPairs(colliderEntity);

            for (const u64 pairID : overlappingPairs) {
                const OverlappingPair &pair = collisionSystem.GetOverlappingPair(pairID);

                // Skip pairs that weren't colliding in the last frame.
                if (pair.WereCollidingLastFrame) {
                    const Entity body1Entity = colliderStore.GetBodyEntity(pair.ColliderOneEntity);
                    const Entity body2Entity = colliderStore.GetBodyEntity(pair.ColliderTwoEntity);

                    // Identify the other body of the pair and wake it if it is currently disabled.
                    const bool isCurrentBody1 = _entity == body1Entity;
                    const bool isNeighborDisabled = rigidBodyStore.EntityDisabled(isCurrentBody1 ? body2Entity : body1Entity);

                    if (isNeighborDisabled) {
                        RigidBody &neighborBody = _physicsWorld.GetRigidBody(isCurrentBody1 ? body2Entity : body1Entity);

                        neighborBody.SetIsSleeping(false);
                    }
                }
            }
        }
    }

} // namespace Vulkyrie
