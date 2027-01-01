module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.world;

import std;
import glm;
import vulkyrie.core.constants;
import vulkyrie.core.logger;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.components.transform_component;

namespace Vulkyrie {

    HingeJoint::HingeJoint(Entity entity, PhysicsWorld &world, const HingeJointData &jointData)
        : Joint(entity, world) {

        TransformComponentStore &transformStore = _physicsWorld.GetTransformComponentStore();
        HingeJointComponentStore &hingeJointStore = _physicsWorld.GetHingeJointComponentStore();

        glm::vec3 anchorPointInBodyOneLocalSpace;
        glm::vec3 anchorPointInBodyTwoLocalSpace;
        glm::vec3 hingeAxisInBodyOneLocalSpace;
        glm::vec3 hingeAxisInBodyTwoLocalSpace;

        const TransformComponent &bodyOneTransform = transformStore.GetTransform(jointData.BodyOne->GetEntity());
        const TransformComponent &bodyTwoTransform = transformStore.GetTransform(jointData.BodyTwo->GetEntity());

        if (jointData.IsUsingLocalSpaceAnchors) {
            // The anchor points and the axis are already in local space, so use them as they are.
            anchorPointInBodyOneLocalSpace = jointData.AnchorPointInBodyOneLocalSpace;
            anchorPointInBodyTwoLocalSpace = jointData.AnchorPointInBodyTwoLocalSpace;

            hingeAxisInBodyOneLocalSpace = jointData.RotationAxisInBodyOneLocalSpace;
            hingeAxisInBodyTwoLocalSpace = jointData.RotationAxisInBodyTwoLocalSpace;
        } else {
            // Convert the anchor point and the axis to the local space of both bodies.
            anchorPointInBodyOneLocalSpace = bodyOneTransform.Inverse() * jointData.AnchorPointInWorldSpace;
            anchorPointInBodyTwoLocalSpace = bodyTwoTransform.Inverse() * jointData.AnchorPointInWorldSpace;

            hingeAxisInBodyOneLocalSpace = glm::normalize(glm::inverse(bodyOneTransform.Rotation) * jointData.RotationAxisInWorldSpace);
            hingeAxisInBodyTwoLocalSpace = glm::normalize(glm::inverse(bodyTwoTransform.Rotation) * jointData.RotationAxisInWorldSpace);
        }

        VASSERT(hingeJointStore.GetLowerLimit(_entity) <= f32(0) && hingeJointStore.GetLowerLimit(_entity) >= f32(-2.0) * std::numbers::pi_v<f32>,
                "Invalid lower limit.");
        VASSERT(hingeJointStore.GetUpperLimit(_entity) >= f32(0) && hingeJointStore.GetUpperLimit(_entity) <= f32(2.0) * std::numbers::pi_v<f32>,
                "Invalid upper limit.");

        hingeJointStore.SetLocalSpaceAnchorPointOnBodyOne(_entity, anchorPointInBodyOneLocalSpace);
        hingeJointStore.SetLocalSpaceAnchorPointOnBodyTwo(_entity, anchorPointInBodyTwoLocalSpace);

        hingeJointStore.SetHingeAxisInBodyOneLocalSpace(_entity, hingeAxisInBodyOneLocalSpace);
        hingeJointStore.SetHingeAxisInBodyTwoLocalSpace(_entity, hingeAxisInBodyTwoLocalSpace);

        // Store the inverse of the initial rotation from body one to body two in world space, which is (q2 * q1^-1)^-1.
        // ComputeCurrentHingeAngleAtIndex() multiplies it with the current rotation to get the angle since the joint
        // was created.
        glm::quat initialOrientationDifferenceInverse = glm::inverse(glm::normalize(bodyTwoTransform.Rotation * glm::inverse(bodyOneTransform.Rotation)));
        hingeJointStore.SetInitialOrientationDifferenceInverse(_entity, initialOrientationDifferenceInverse);
    }

    bool HingeJoint::LimitEnabled() const {
        return _physicsWorld.GetHingeJointComponentStore().IsLimitEnabled(_entity);
    }

    void HingeJoint::EnableOrDisableLimit(bool isLimitEnabled) {
        // Only reset the impulse if the value really changes, because the solver starts the next step with it (warm
        // starting).
        if (isLimitEnabled != _physicsWorld.GetHingeJointComponentStore().IsLimitEnabled(_entity)) {
            _physicsWorld.GetHingeJointComponentStore().SetLimitEnabledFlag(_entity, isLimitEnabled);

            // Reset the accumulated impulses of both limits, because they belong to the old limits.
            resetLimits();
        }
    }

    bool HingeJoint::MotorEnabled() const {
        return _physicsWorld.GetHingeJointComponentStore().IsMotorEnabled(_entity);
    }

    void HingeJoint::EnableOrDisableMotor(bool isMotorEnabled) {
        // Always reset the accumulated impulse of the motor, even if the state doesn't change. The solver would
        // otherwise start the next step with an old value.
        _physicsWorld.GetHingeJointComponentStore().SetMotorEnabledFlag(_entity, isMotorEnabled);
        _physicsWorld.GetHingeJointComponentStore().SetImpulseMotor(_entity, f32(0.0));

        awakeBodies();
    }

    f32 HingeJoint::GetMinAngleLimit() const {
        return _physicsWorld.GetHingeJointComponentStore().GetLowerLimit(_entity);
    }

    void HingeJoint::SetMinAngleLimit(f32 lowerLimit) {
        const f32 limit = _physicsWorld.GetHingeJointComponentStore().GetLowerLimit(_entity);

        VASSERT(lowerLimit <= f32(0.0) && lowerLimit >= f32(-2.0) * std::numbers::pi_v<f32>, "Invalid min angle limit.");

        // Only reset the impulse if the value really changes, because the solver starts the next step with it (warm
        // starting).
        if (lowerLimit != limit) {
            _physicsWorld.GetHingeJointComponentStore().SetLowerLimit(_entity, lowerLimit);

            resetLimits();
        }
    }

    f32 HingeJoint::GetMaxAngleLimit() const {
        return _physicsWorld.GetHingeJointComponentStore().GetUpperLimit(_entity);
    }

    void HingeJoint::SetMaxAngleLimit(f32 upperLimit) {
        const f32 limit = _physicsWorld.GetHingeJointComponentStore().GetUpperLimit(_entity);

        VASSERT(upperLimit >= f32(0) && upperLimit <= f32(2.0) * std::numbers::pi_v<f32>, "Invalid max angle limit.");

        // Only reset the impulse if the value really changes, because the solver starts the next step with it (warm
        // starting).
        if (upperLimit != limit) {
            _physicsWorld.GetHingeJointComponentStore().SetUpperLimit(_entity, upperLimit);

            resetLimits();
        }
    }

    f32 HingeJoint::GetMotorSpeed() const {
        return _physicsWorld.GetHingeJointComponentStore().GetMotorSpeed(_entity);
    }

    void HingeJoint::SetMotorSpeed(f32 motorSpeed) {
        if (motorSpeed != _physicsWorld.GetHingeJointComponentStore().GetMotorSpeed(_entity)) {
            _physicsWorld.GetHingeJointComponentStore().SetMotorSpeed(_entity, motorSpeed);

            awakeBodies();
        }
    }

    f32 HingeJoint::GetMaxMotorTorque() const {
        return _physicsWorld.GetHingeJointComponentStore().GetMaxMotorTorque(_entity);
    }

    void HingeJoint::SetMaxMotorTorque(f32 maxMotorTorque) {
        const f32 torque = _physicsWorld.GetHingeJointComponentStore().GetMaxMotorTorque(_entity);

        if (maxMotorTorque != torque) {
            VASSERT(maxMotorTorque >= f32(0.0), "Torque must be >= 0.");

            _physicsWorld.GetHingeJointComponentStore().SetMaxMotorTorque(_entity, maxMotorTorque);

            awakeBodies();
        }
    }

    f32 HingeJoint::GetMotorTorque(Timestep timestep) const {
        return _physicsWorld.GetHingeJointComponentStore().GetImpulseMotor(_entity) / timestep.GetSeconds();
    }

    f32 HingeJoint::GetAngle() const {
        JointComponentStore &jointStore = _physicsWorld.GetJointComponentStore();
        TransformComponentStore &transformStore = _physicsWorld.GetTransformComponentStore();

        const Entity bodyOneEntity = jointStore.GetBodyOneEntity(_entity);
        const Entity bodyTwoEntity = jointStore.GetBodyTwoEntity(_entity);

        const glm::quat &bodyOneOrientation = transformStore.GetTransform(bodyOneEntity).Rotation;
        const glm::quat &bodyTwoOrientation = transformStore.GetTransform(bodyTwoEntity).Rotation;

        // The solver system computes the angle from the initial and the current orientations of the two bodies.
        return _physicsWorld.GetConstraintSolverSystem().ComputeCurrentHingeAngle(_entity, bodyOneOrientation, bodyTwoOrientation);
    }

    glm::vec3 HingeJoint::GetReactionForce(Timestep timestep) const {
        VASSERT(VE_K_MACHINE_EPSILON <= timestep.GetSeconds(), "timestep must be greater than machine epsilon.");

        return _physicsWorld.GetHingeJointComponentStore().GetImpulseTranslation(_entity) / timestep.GetSeconds();
    }

    glm::vec3 HingeJoint::GetReactionTorque(Timestep timestep) const {
        VASSERT(VE_K_MACHINE_EPSILON <= timestep.GetSeconds(), "timestep must be greater than machine epsilon.");

        // Look up the index once, instead of once for each property.
        HingeJointComponentStore &hingeJointStore = _physicsWorld.GetHingeJointComponentStore();
        const size_t jointIndex = hingeJointStore.GetEntityIndex(_entity);

        // This impulse prevents rotations around the two axes that are perpendicular to the hinge axis.
        const glm::vec2 &impulseRotation = hingeJointStore.GetImpulseRotationAtIndex(jointIndex);
        const glm::vec3 &b2CrossA1 = hingeJointStore.GetB2CrossA1AtIndex(jointIndex);
        const glm::vec3 &c2CrossA1 = hingeJointStore.GetC2CrossA1AtIndex(jointIndex);
        const glm::vec3 jointImpulse = b2CrossA1 * impulseRotation.x + c2CrossA1 * impulseRotation.y;

        // The impulses of the limits and the motor act along the hinge axis. The one of the upper limit is subtracted,
        // because it acts in the opposite direction to the one of the lower limit.
        const glm::vec3 hingeJointRotationAxis = hingeJointStore.GetHingeAxisWorldSpaceAtIndex(jointIndex);
        const glm::vec3 impulseLowerLimit = hingeJointStore.GetImpulseLowerLimitAtIndex(jointIndex) * hingeJointRotationAxis;
        const glm::vec3 impulseUpperLimit = -hingeJointStore.GetImpulseUpperLimitAtIndex(jointIndex) * hingeJointRotationAxis;
        const glm::vec3 motorImpulse = hingeJointStore.GetImpulseMotorAtIndex(jointIndex) * hingeJointRotationAxis;

        // Divide the impulse by the duration of the step to get the torque.
        return (jointImpulse + impulseLowerLimit + impulseUpperLimit + motorImpulse) / timestep.GetSeconds();
    }

    void HingeJoint::resetLimits() {
        HingeJointComponentStore &hingeJointStore = _physicsWorld.GetHingeJointComponentStore();

        // Reset the accumulated impulses of both limits, because they belong to the old limits.
        hingeJointStore.SetImpulseLowerLimit(_entity, f32(0.0));
        hingeJointStore.SetImpulseUpperLimit(_entity, f32(0.0));

        awakeBodies();
    }

} // namespace Vulkyrie
