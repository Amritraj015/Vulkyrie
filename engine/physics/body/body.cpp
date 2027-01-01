module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.world;

import std;
import glm;
import vulkyrie.core.logger;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.physics_constants;
import vulkyrie.physics.physics_world_settings;
import vulkyrie.physics.types.material;

namespace Vulkyrie {

    Body::Body(Entity entity, PhysicsWorld &physicsWorld)
        : _entity(entity)
        , _physicsWorld(physicsWorld) {
    }

    void Body::SetTransform(const TransformComponent &transform) {
        // Update the body's transform component in the physics world with the new transform.
        _physicsWorld.GetTransformComponentStore().SetTransform(_entity, transform);

        // Move the colliders in the broad phase as well, so that their AABBs match the new transform and their
        // overlapping pairs are tested again.
        updateBroadPhaseState();
    }

    Collider &Body::GetCollider(size_t colliderIndex) {
        VASSERT(colliderIndex < GetColliderCount(), "Collider index out of bounds.");

        Entity colliderEntity = _physicsWorld.GetBodyComponentStore().GetColliders(_entity)[colliderIndex];
        return _physicsWorld.GetCollider(colliderEntity);
    }

    const Collider &Body::GetCollider(size_t colliderIndex) const {
        VASSERT(colliderIndex < GetColliderCount(), "Collider index out of bounds.");

        Entity colliderEntity = _physicsWorld.GetBodyComponentStore().GetColliders(_entity)[colliderIndex];
        return _physicsWorld.GetCollider(colliderEntity);
    }

    bool Body::ContainsPoint(const glm::vec3 &point) const {
        // Get all colliders associated with this body.
        const std::vector<Entity> &colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);

        // Check if the point lies within any of the colliders.
        for (Entity colliderEntity : colliderEntities) {
            Collider &collider = _physicsWorld.GetCollider(colliderEntity);

            // If the point is contained within the collider, return true.
            if (collider.ContainsPoint(point)) {
                return true;
            }
        }

        // Else the point is not contained within any of the colliders, return false.
        return false;
    }

    AABB Body::GetAABB() const {
        // Get all colliders entities associated with this body.
        const std::vector<Entity> &colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);

        // A body without colliders has an empty AABB at the world's origin.
        if (colliderEntities.empty()) {
            return AABB(glm::vec3(0.0f), glm::vec3(0.0f));
        }

        // Get the body's transform to world space.
        const TransformComponent &bodyTransform = GetTransform();

        // Initialize the body's AABB to the world-space AABB of the first collider.
        Collider &firstCollider = _physicsWorld.GetCollider(colliderEntities[0]);
        AABB bodyAABB = firstCollider.GetCollisionShape().ComputeTransformedAABB(bodyTransform * firstCollider.GetLocalToBodyTransform());

        // Start at index 1, because the AABB already holds the first collider's box.
        for (size_t i = 1; i < colliderEntities.size(); ++i) {
            Collider &collider = _physicsWorld.GetCollider(colliderEntities[i]);
            AABB colliderAABB = collider.GetCollisionShape().ComputeTransformedAABB(bodyTransform * collider.GetLocalToBodyTransform());

            bodyAABB.MergeWithAABB(colliderAABB);
        }

        // Return the final merged AABB that encompasses all colliders attached to this body.
        return bodyAABB;
    }

    glm::vec3 Body::GetLocalPoint(const glm::vec3 &worldPoint) const {
        return GetTransform().Inverse() * worldPoint;
    }

    glm::vec3 Body::GetLocalVector(const glm::vec3 &worldVector) const {
        const TransformComponent &transform = GetTransform();
        const glm::quat inverseRotation = glm::inverse(transform.Rotation);
        const glm::vec3 localVector = inverseRotation * worldVector;

        return localVector;
    }

    void Body::UpdateHasSimulationCollidersFlag() {
        auto &bodyComponentStore = _physicsWorld.GetBodyComponentStore();

        // Get all collider entities associated with this body.
        const std::vector<Entity> &colliderEntities = bodyComponentStore.GetColliders(_entity);

        // One simulation collider is enough to set the flag, so stop at the first one.
        for (Entity colliderEntity : colliderEntities) {
            const bool isSimulationCollider = _physicsWorld.GetColliderComponentStore().IsSimulationCollider(colliderEntity);

            if (isSimulationCollider) {
                bodyComponentStore.SetHasSimulationColliders(_entity, true);
                return;
            }
        }

        bodyComponentStore.SetHasSimulationColliders(_entity, false);
    }

    void Body::RemoveAllColliders() {
        // Iterate over a copy of the list, not over a reference. RemoveCollider() erases from the list in the component
        // store, which would invalidate the iterators of this loop and make it skip colliders.
        const std::vector<Entity> colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);

        // TODO: This can be optimized by batching the removal of colliders from the
        // collision system instead of doing it one by one in the RemoveCollider method.
        for (Entity colliderEntity : colliderEntities) {
            RemoveCollider(_physicsWorld.GetCollider(colliderEntity));
        }
    }

    void Body::SetIsActive(bool active) {
        auto &bodyComponentStore = _physicsWorld.GetBodyComponentStore();

        // If the body is already in the desired active state, do nothing.
        if (bodyComponentStore.IsBodyActive(_entity) == active) return;

        // Update only the body's active flag. This function doesn't move the body between the enabled and the disabled
        // components of the store, because that depends on whether the body sleeps: RigidBody::SetIsActive() does it
        // through SetIsSleeping() and PhysicsWorld::SetActiveStatusForBody().
        // ReactPhysics3D works in the same way: its Body::setIsActive() updates only the active flag and the body's
        // colliders.
        bodyComponentStore.SetBodyActive(_entity, active);

        // When activating the body, we need to add its colliders to the collision system so that it can participate in collision detection.
        if (active) {
            const TransformComponent &transform = GetTransform();
            const std::vector<Entity> &colliderEntities = bodyComponentStore.GetColliders(_entity);

            for (Entity colliderEntity : colliderEntities) {
                Collider &collider = _physicsWorld.GetCollider(colliderEntity);
                const TransformComponent &localToBodyTransform = _physicsWorld.GetColliderComponentStore().GetLocalToBodyTransform(colliderEntity);

                const auto aabb = collider.GetCollisionShape().ComputeTransformedAABB(transform * localToBodyTransform);

                _physicsWorld.GetCollisionSystem().AddCollider(colliderEntity, aabb);
            }
        } else {
            // An inactive body takes no part in collision detection, so take its colliders out of the collision system.
            const std::vector<Entity> &colliderEntities = bodyComponentStore.GetColliders(_entity);

            for (Entity colliderEntity : colliderEntities) {
                Collider &collider = _physicsWorld.GetCollider(colliderEntity);

                if (collider.GetBroadPhaseID() != AABB_TREE_NULL_NODE) {
                    _physicsWorld.GetCollisionSystem().RemoveCollider(colliderEntity);
                }
            }
        }
    }

    Collider &Body::AddCollider(CollisionShape &collisionShape, const TransformComponent &transform) {
        const Entity colliderEntity = _physicsWorld.GetEntityManager().CreateEntity();
        auto *collider = new Collider(colliderEntity, *this);

        const TransformComponent localToWorldTransform = GetTransform() * transform;
        const PhysicsWorldSettings &settings = _physicsWorld.GetSettings();
        const Material material(settings.FrictionCoefficient, settings.RestitutionCoefficient);

        ColliderComponent colliderComponent{
            _entity,
            transform,
            &collisionShape,
            0x0001, // Default to category 1
            0xFFFF, // Default to colliding with all categories
            localToWorldTransform,
            material // Default material
        };

        const bool isActive = IsActive();
        _physicsWorld.GetColliderComponentStore().AddComponent(colliderEntity, colliderComponent, isActive);
        _physicsWorld.GetBodyComponentStore().AddColliderToBody(_entity, colliderEntity);
        _physicsWorld.RegisterCollider(colliderEntity, *collider);

        if (isActive) {
            const AABB aabb = collisionShape.ComputeTransformedAABB(localToWorldTransform);
            _physicsWorld.GetCollisionSystem().AddCollider(colliderEntity, aabb);
        }

        return *collider;
    }

    void Body::RemoveCollider(Collider &collider) {
        if (collider.GetBroadPhaseID() != AABB_TREE_NULL_NODE) {
            _physicsWorld.GetCollisionSystem().RemoveCollider(collider.GetEntity());
        }

        auto &bodyComponentStore = _physicsWorld.GetBodyComponentStore();

        bodyComponentStore.RemoveColliderFromBody(_entity, collider.GetEntity());

        _physicsWorld.GetColliderComponentStore().RemoveComponent(collider.GetEntity());

        _physicsWorld.UnregisterCollider(collider.GetEntity());
        _physicsWorld.GetEntityManager().DestroyEntity(collider.GetEntity());

        if (bodyComponentStore.HasSimulationColliders(_entity)) {
            UpdateHasSimulationCollidersFlag();
        }

        delete &collider;
    }

    void Body::requestBroadPhaseCollisionCheck() {
        // Get all collider entities associated with this body.
        const std::vector<Entity> &colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);

        // Ask the broad phase to test every collider again, so that the next collision detection includes colliders
        // that are new or have moved.
        for (Entity colliderEntity : colliderEntities) {
            _physicsWorld.GetCollisionSystem().RequestBroadPhaseCollisionCheck(colliderEntity);
        }
    }

    void Body::updateBroadPhaseState() {
        // Get all collider entities associated with this body.
        const std::vector<Entity> &colliderEntities = _physicsWorld.GetBodyComponentStore().GetColliders(_entity);

        for (Entity colliderEntity : colliderEntities) {
            // Update local-to-world transform for this collider in the collider component store based on the body's current transform.
            const TransformComponent &bodyTransform = GetTransform();
            const TransformComponent &localToBodyTransform = _physicsWorld.GetColliderComponentStore().GetLocalToBodyTransform(colliderEntity);
            _physicsWorld.GetColliderComponentStore().SetLocalToWorldTransform(colliderEntity, bodyTransform * localToBodyTransform);

            // After updating the local-to-world transform for this collider,
            // we need to update its position in the broad phase system to
            // ensure that it is correctly accounted for in collision detection.
            _physicsWorld.GetCollisionSystem().UpdateCollider(colliderEntity);
        }
    }

} // namespace Vulkyrie
