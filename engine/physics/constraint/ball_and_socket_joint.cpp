module;

#include "vulkyrie_macros.hpp"

module vulkyrie.physics.world;

import glm;
import vulkyrie.core.constants;
import vulkyrie.core.logger;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.components.transform_component;

namespace Vulkyrie {

    BallAndSocketJoint::BallAndSocketJoint(Entity entity, PhysicsWorld &world, const BallAndSocketJointData &jointData)
        : Joint(entity, world) {
        glm::vec3 anchorPointOnBodyOneLocalSpace;
        glm::vec3 anchorPointOnBodyTwoLocalSpace;

        if (jointData.IsUsingLocalSpaceAnchors) {
            // The anchor points are already in local space, so use them as they are.
            anchorPointOnBodyOneLocalSpace = jointData.AnchorPointInBodyOneLocalSpace;
            anchorPointOnBodyTwoLocalSpace = jointData.AnchorPointInBodyTwoLocalSpace;
        } else {
            // Convert the anchor point to the local space of both bodies, so that it moves with them.
            TransformComponentStore &transformStore = _physicsWorld.GetTransformComponentStore();
            const TransformComponent &bodyOneTransform = transformStore.GetTransform(jointData.BodyOne->GetEntity());
            const TransformComponent &bodyTwoTransform = transformStore.GetTransform(jointData.BodyTwo->GetEntity());

            anchorPointOnBodyOneLocalSpace = bodyOneTransform.Inverse() * jointData.AnchorPointInWorldSpace;
            anchorPointOnBodyTwoLocalSpace = bodyTwoTransform.Inverse() * jointData.AnchorPointInWorldSpace;
        }

        BallAndSocketJointComponentStore &ballAndSocketJointStore = _physicsWorld.GetBallAndSocketJointComponentStore();
        ballAndSocketJointStore.SetLocalSpaceAnchorPointOnBodyOne(entity, anchorPointOnBodyOneLocalSpace);
        ballAndSocketJointStore.SetLocalSpaceAnchorPointOnBodyTwo(entity, anchorPointOnBodyTwoLocalSpace);
    }

    void BallAndSocketJoint::EnableOrDisableConeLimit(bool enable) {
        _physicsWorld.GetBallAndSocketJointComponentStore().SetConeLimitEnabledFlag(_entity, enable);

        // Reset the accumulated impulse, because it belongs to the old state of the limit.
        resetLimits();
    }

    bool BallAndSocketJoint::ConeLimitEnabled() const {
        return _physicsWorld.GetBallAndSocketJointComponentStore().ConeLimitEnabled(_entity);
    }

    void BallAndSocketJoint::SetConeLimitHalfAngle(f32 coneHalfAngle) {
        // Only reset the accumulated impulse if the angle really changes.
        if (_physicsWorld.GetBallAndSocketJointComponentStore().GetConeLimitHalfAngle(_entity) != coneHalfAngle) {
            _physicsWorld.GetBallAndSocketJointComponentStore().SetConeLimitHalfAngle(_entity, coneHalfAngle);

            resetLimits();
        }
    }

    f32 BallAndSocketJoint::GetConeLimitHalfAngle() const {
        return _physicsWorld.GetBallAndSocketJointComponentStore().GetConeLimitHalfAngle(_entity);
    }

    f32 BallAndSocketJoint::GetConeHalfAngle() const {
        JointComponentStore &jointStore = _physicsWorld.GetJointComponentStore();
        const Entity bodyOneEntity = jointStore.GetBodyOneEntity(_entity);
        const Entity bodyTwoEntity = jointStore.GetBodyTwoEntity(_entity);

        TransformComponentStore &transformStore = _physicsWorld.GetTransformComponentStore();
        const TransformComponent &bodyOneTransform = transformStore.GetTransform(bodyOneEntity);
        const TransformComponent &bodyTwoTransform = transformStore.GetTransform(bodyTwoEntity);

        RigidBodyComponentStore &rigidBodyStore = _physicsWorld.GetRigidBodyComponentStore();
        BallAndSocketJointComponentStore &ballAndSocketJointStore = _physicsWorld.GetBallAndSocketJointComponentStore();

        // Compute the vector from the center of mass of each body to its anchor point, in the local space of the body.
        // The center of mass can be somewhere else than the origin of the body.
        const glm::vec3 r1LocalSpace = ballAndSocketJointStore.GetLocalSpaceAnchorPointOnBodyOne(_entity) - rigidBodyStore.GetLocalCenterOfMass(bodyOneEntity);
        const glm::vec3 r2LocalSpace = ballAndSocketJointStore.GetLocalSpaceAnchorPointOnBodyTwo(_entity) - rigidBodyStore.GetLocalCenterOfMass(bodyTwoEntity);

        // Rotate both vectors to world space and normalize them, because the angle is computed from unit vectors.
        const glm::vec3 r1WorldSpace = glm::normalize(bodyOneTransform.Rotation * r1LocalSpace);
        const glm::vec3 r2WorldSpace = glm::normalize(bodyTwoTransform.Rotation * r2LocalSpace);

        // Reverse the second vector, so that the angle is 0 when the two bodies are on opposite sides of the anchor
        // point.
        return BallAndSocketJointSolverSystem::ComputeCurrentConeHalfAngle(r1WorldSpace, -r2WorldSpace);
    }

    glm::vec3 BallAndSocketJoint::GetReactionForce(Timestep timestep) const {
        VASSERT(timestep.GetSeconds() > VE_K_MACHINE_EPSILON, "Timestep must be greater than VE_MACHINE_EPSILON.");

        // Divide the accumulated impulse (N·s) by the duration of the step to get the force (N).
        return _physicsWorld.GetBallAndSocketJointComponentStore().GetImpulse(_entity) / timestep.GetSeconds();
    }

    glm::vec3 BallAndSocketJoint::GetReactionTorque([[maybe_unused]] Timestep timestep) const {
        VASSERT(timestep.GetSeconds() > VE_K_MACHINE_EPSILON, "Timestep must be greater than VE_MACHINE_EPSILON.");

        // A ball-and-socket joint only constrains the translation, so it produces no torque.
        return glm::vec3(0.0f, 0.0f, 0.0f);
    }

    void BallAndSocketJoint::resetLimits() {
        // Reset the accumulated impulse, because it was computed with the old limit. The solver would otherwise start
        // the next step with it.
        _physicsWorld.GetBallAndSocketJointComponentStore().SetConeLimitImpulse(_entity, f32(0.0));

        awakeBodies();
    }

} // namespace Vulkyrie
