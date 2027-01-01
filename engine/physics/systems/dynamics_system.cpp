module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.world;

import glm;
import vulkyrie.core.logger;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.components.transform_component;

namespace Vulkyrie {

    DynamicsSystem::DynamicsSystem(ColliderComponentStore &colliderStore,
                                   RigidBodyComponentStore &rigidBodyStore,
                                   TransformComponentStore &transformStore,
                                   bool &enableGravity,
                                   glm::vec3 &gravity)
        : _colliderStore(colliderStore)
        , _rigidBodyStore(rigidBodyStore)
        , _transformStore(transformStore)
        , _enableGravity(enableGravity)
        , _gravity(gravity) {
    }

    void DynamicsSystem::IntegratePositions(Timestep timeStep, bool isSplitImpulseActive) {
        // If split impulses are active, add the split velocities as well. They correct the position, but aren't part of
        // the body's real velocity.
        const f32 splitImpulseFactor = isSplitImpulseActive ? f32(1.0) : f32(0.0);
        const size_t activeBodyCount = _rigidBodyStore.GetActiveComponentCount();

        for (size_t i = 0; i < activeBodyCount; ++i) {
            glm::vec3 newLinearVelocity = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(i);
            glm::vec3 newAngularVelocity = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(i);

            newLinearVelocity += splitImpulseFactor * _rigidBodyStore.GetSplitLinearVelocityAtIndex(i);
            newAngularVelocity += splitImpulseFactor * _rigidBodyStore.GetSplitAngularVelocityAtIndex(i);

            // These are the values from the end of the previous step.
            const glm::vec3 currentPosition = _rigidBodyStore.GetWorldCenterOfMassAtIndex(i);
            const glm::quat currentOrientation = _transformStore.GetTransform(_rigidBodyStore.GetEntityAtIndex(i)).Rotation;

            // p' = p + v * dt
            const glm::vec3 newPosition = currentPosition + newLinearVelocity * timeStep.GetSeconds();

            // The derivative of the orientation is dq/dt = 0.5 * ω_q * q, where ω_q is the quaternion (0, ω). This
            // gives q' = normalize(q + 0.5 * dt * ω_q * q).
            const glm::quat newOrientation =
                glm::normalize(currentOrientation + 0.5F * glm::quat(0.0F, newAngularVelocity) * currentOrientation * timeStep.GetSeconds());

            _rigidBodyStore.SetConstrainedPositionAtIndex(i, newPosition);
            _rigidBodyStore.SetConstrainedOrientationAtIndex(i, newOrientation);
        }
    }

    // Forces, gravity and damping are computed in the same loop, so that the velocities are only read and written once.
    void DynamicsSystem::IntegrateVelocities(Timestep timeStep) {
        // The contact solver adds to the split velocities, and IntegratePositions() reads them. So they have to start
        // at zero in every step.
        ResetSplitVelocities();

        const f32 dt = timeStep.GetSeconds();
        const size_t activeComponentCount = _rigidBodyStore.GetActiveComponentCount();

        for (size_t i = 0; i < activeComponentCount; ++i) {
            VASSERT(_rigidBodyStore.GetSplitLinearVelocityAtIndex(i) == glm::vec3(0.0F),
                    "Split linear velocity was not reset to zero before integrating velocities.");
            VASSERT(_rigidBodyStore.GetSplitAngularVelocityAtIndex(i) == glm::vec3(0.0F),
                    "Split angular velocity was not reset to zero before integrating velocities.");

            // Forces: v' = v + dt * (1/m) * lockFactor * F
            glm::vec3 newLinearVelocity = _rigidBodyStore.GetLinearVelocityAtIndex(i) + dt * _rigidBodyStore.GetInverseMassAtIndex(i) *
                                                                                            _rigidBodyStore.GetLinearLockAxisFactorAtIndex(i) *
                                                                                            _rigidBodyStore.GetExternalForceAtIndex(i);

            // Torques: ω' = ω + dt * lockFactor * I⁻¹ * τ
            glm::vec3 newAngularVelocity = _rigidBodyStore.GetAngularVelocityAtIndex(i) +
                                           dt * _rigidBodyStore.GetAngularLockAxisFactorAtIndex(i) *
                                               (_rigidBodyStore.GetInverseWorldInertiaTensorAtIndex(i) * _rigidBodyStore.GetExternalTorqueAtIndex(i));

            // Gravity: the force is F = m * g, so the mass cancels out: dt * (1/m) * lockFactor * (m * g) = dt *
            // lockFactor * g.
            if (_enableGravity && _rigidBodyStore.IsGravityEnabledAtIndex(i)) {
                newLinearVelocity += dt * _rigidBodyStore.GetLinearLockAxisFactorAtIndex(i) * _gravity;
            }

            // Damping: the exact result is v * e^(-c * dt). It is approximated with e^(-c * dt) ≈ 1 / (1 + c * dt).
            newLinearVelocity *= f32(1.0) / (f32(1.0) + _rigidBodyStore.GetLinearDampingAtIndex(i) * dt);
            newAngularVelocity *= f32(1.0) / (f32(1.0) + _rigidBodyStore.GetAngularDampingAtIndex(i) * dt);

            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(i, newLinearVelocity);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(i, newAngularVelocity);
        }
    }

    void DynamicsSystem::UpdateStates() {
        const size_t activeBodyCount = _rigidBodyStore.GetActiveComponentCount();

        for (size_t i = 0; i < activeBodyCount; ++i) {
            // The constrained velocities become the velocities of the body.
            _rigidBodyStore.SetLinearVelocityAtIndex(i, _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(i));
            _rigidBodyStore.SetAngularVelocityAtIndex(i, _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(i));

            // The constrained position becomes the center of mass.
            _rigidBodyStore.SetWorldCenterOfMassAtIndex(i, _rigidBodyStore.GetConstrainedPositionAtIndex(i));

            // Compute the transform from the constrained orientation and the new center of mass.
            const glm::quat &constrainedOrientation = _rigidBodyStore.GetConstrainedOrientationAtIndex(i);
            TransformComponent &transform = _transformStore.GetTransform(_rigidBodyStore.GetEntityAtIndex(i));

            const glm::vec3 &centerOfMassWorld = _rigidBodyStore.GetWorldCenterOfMassAtIndex(i);
            const glm::vec3 &centerOfMassLocal = _rigidBodyStore.GetLocalCenterOfMassAtIndex(i);

            transform.Rotation = glm::normalize(constrainedOrientation);
            transform.Position = centerOfMassWorld - transform.Rotation * centerOfMassLocal;
        }

        // The colliders follow their bodies.
        const size_t activeColliderComponentCount = _colliderStore.GetActiveComponentCount();

        for (size_t i = 0; i < activeColliderComponentCount; i++) {
            const Entity bodyEntity = _colliderStore.GetBodyEntityAtIndex(i);
            const TransformComponent transform = _transformStore.GetTransform(bodyEntity) * _colliderStore.GetLocalToBodyTransformAtIndex(i);

            _colliderStore.SetLocalToWorldTransformAtIndex(i, transform);
        }
    }

    void DynamicsSystem::ResetForcesAndTorques() {
        const size_t totalComponentCount = _rigidBodyStore.GetTotalComponentCount();

        for (size_t i = 0; i < totalComponentCount; ++i) {
            _rigidBodyStore.SetExternalForceAtIndex(i, glm::vec3(0.0F));
            _rigidBodyStore.SetExternalTorqueAtIndex(i, glm::vec3(0.0F));
        }
    }

    void DynamicsSystem::ResetSplitVelocities() {
        const size_t activeComponentCount = _rigidBodyStore.GetActiveComponentCount();

        for (size_t i = 0; i < activeComponentCount; ++i) {
            _rigidBodyStore.SetSplitLinearVelocityAtIndex(i, glm::vec3(0.0F));
            _rigidBodyStore.SetSplitAngularVelocityAtIndex(i, glm::vec3(0.0F));
        }
    }

} // namespace Vulkyrie
