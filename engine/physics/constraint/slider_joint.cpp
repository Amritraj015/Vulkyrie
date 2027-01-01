module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.world;

import glm;
import vulkyrie.core.constants;
import vulkyrie.core.logger;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.components.transform_component;

namespace Vulkyrie {

    SliderJoint::SliderJoint(Entity entity, PhysicsWorld &world, const SliderJointData &jointData)
        : Joint(entity, world) {

        SliderJointComponentStore &sliderJointStore = _physicsWorld.GetSliderJointComponentStore();
        TransformComponentStore &transformStore = _physicsWorld.GetTransformComponentStore();

        // PhysicsWorld has already added the component of this joint, so these values are set.
        VASSERT(sliderJointStore.GetUpperLimit(_entity) >= f32(0.0), "Upper limit must be >= 0.");
        VASSERT(sliderJointStore.GetLowerLimit(_entity) <= f32(0.0), "Lower limit must be <= 0.");
        VASSERT(sliderJointStore.GetMaxMotorForce(_entity) >= f32(0.0), "Max motor force must be >= 0.");

        glm::vec3 anchorPointInBodyOneLocalSpace;
        glm::vec3 anchorPointInBodyTwoLocalSpace;
        glm::vec3 sliderAxisInBodyOneLocalSpace;

        const TransformComponent &bodyOneTransform = transformStore.GetTransform(jointData.BodyOne->GetEntity());
        const TransformComponent &bodyTwoTransform = transformStore.GetTransform(jointData.BodyTwo->GetEntity());
        const TransformComponent bodyTwoInverseTransform = bodyTwoTransform.Inverse();

        if (jointData.IsUsingLocalSpaceAnchors) {
            // The anchor points and the axis are already in local space, so use them as they are.
            anchorPointInBodyOneLocalSpace = jointData.AnchorPointInBodyOneLocalSpace;
            anchorPointInBodyTwoLocalSpace = jointData.AnchorPointInBodyTwoLocalSpace;
            sliderAxisInBodyOneLocalSpace = jointData.SliderAxisInBodyOneLocalSpace;
        } else {
            // Convert the anchor point to the local space of both bodies, and the axis to the local space of body one.
            const TransformComponent bodyOneInverseTransform = bodyOneTransform.Inverse();
            anchorPointInBodyOneLocalSpace = bodyOneInverseTransform * jointData.AnchorPointInWorldSpace;
            anchorPointInBodyTwoLocalSpace = bodyTwoInverseTransform * jointData.AnchorPointInWorldSpace;
            sliderAxisInBodyOneLocalSpace = glm::normalize(bodyOneInverseTransform.Rotation * jointData.SliderAxisInWorldSpace);
        }

        sliderJointStore.SetLocalSpaceAnchorPointOnBodyOne(_entity, anchorPointInBodyOneLocalSpace);
        sliderJointStore.SetLocalSpaceAnchorPointOnBodyTwo(_entity, anchorPointInBodyTwoLocalSpace);
        sliderJointStore.SetSliderAxisInBodyOneLocalSpace(_entity, sliderAxisInBodyOneLocalSpace);

        // Store the inverse of the initial relative orientation (r0^-1 = q2^-1 * q1). In every step, the solver uses it
        // to compute how far the bodies have rotated away from this orientation.
        sliderJointStore.SetInitialOrientationDifferenceInverse(_entity, bodyTwoInverseTransform.Rotation * bodyOneTransform.Rotation);
    }

    void SliderJoint::EnableOrDisableLimit(bool limitEnabled) {
        bool enabled = _physicsWorld.GetSliderJointComponentStore().IsLimitEnabled(_entity);

        // Only reset the impulse if the value really changes, because the solver starts the next step with it (warm
        // starting).
        if (enabled != limitEnabled) {
            _physicsWorld.GetSliderJointComponentStore().SetLimitEnabledFlag(_entity, limitEnabled);

            // Reset the accumulated impulses of both limits, because they belong to the old limits.
            resetLimits();
        }
    }

    bool SliderJoint::LimitEnabled() const {
        return _physicsWorld.GetSliderJointComponentStore().IsLimitEnabled(_entity);
    }

    void SliderJoint::EnableOrDisableMotor(bool motorEnabled) {
        SliderJointComponentStore &sliderJointStore = _physicsWorld.GetSliderJointComponentStore();

        // Always reset the accumulated impulse of the motor, even if the state doesn't change. The solver would
        // otherwise start the next step with an old value.
        sliderJointStore.SetMotorEnabledFlag(_entity, motorEnabled);
        sliderJointStore.SetImpulseMotor(_entity, f32(0.0));

        awakeBodies();
    }

    bool SliderJoint::MotorEnabled() const {
        return _physicsWorld.GetSliderJointComponentStore().IsMotorEnabled(_entity);
    }

    f32 SliderJoint::GetTranslation() const {
        JointComponentStore &jointStore = _physicsWorld.GetJointComponentStore();
        TransformComponentStore &transformStore = _physicsWorld.GetTransformComponentStore();
        SliderJointComponentStore &sliderJointStore = _physicsWorld.GetSliderJointComponentStore();

        const Entity bodyOneEntity = jointStore.GetBodyOneEntity(_entity);
        const Entity bodyTwoEntity = jointStore.GetBodyTwoEntity(_entity);

        const TransformComponent &bodyOneTransform = transformStore.GetTransform(bodyOneEntity);
        const TransformComponent &bodyTwoTransform = transformStore.GetTransform(bodyTwoEntity);

        const glm::vec3 &bodyOnePosition = bodyOneTransform.Position;
        const glm::vec3 &bodyTwoPosition = bodyTwoTransform.Position;
        const glm::quat &bodyOneRotation = bodyOneTransform.Rotation;
        const glm::quat &bodyTwoRotation = bodyTwoTransform.Rotation;

        // Convert the anchor points to world space.
        const glm::vec3 anchorPointOnBodyOne = bodyOnePosition + bodyOneRotation * sliderJointStore.GetLocalSpaceAnchorPointOnBodyOne(_entity);
        const glm::vec3 anchorPointOnBodyTwo = bodyTwoPosition + bodyTwoRotation * sliderJointStore.GetLocalSpaceAnchorPointOnBodyTwo(_entity);

        // u is the vector from the anchor point of body one to the one of body two.
        const glm::vec3 u = anchorPointOnBodyTwo - anchorPointOnBodyOne;

        // Rotate the slider axis to world space.
        glm::vec3 sliderAxisInWorldSpace = glm::normalize(bodyOneRotation * sliderJointStore.GetSliderAxisInBodyOneLocalSpace(_entity));

        // The translation is positive if body two has moved in the direction of the axis, relative to body one.
        return glm::dot(u, sliderAxisInWorldSpace);
    }

    f32 SliderJoint::GetMinTranslationLimit() const {
        return _physicsWorld.GetSliderJointComponentStore().GetLowerLimit(_entity);
    }

    void SliderJoint::SetMinTranslationLimit(f32 lowerLimit) {
        SliderJointComponentStore &sliderJointStore = _physicsWorld.GetSliderJointComponentStore();

        VASSERT(sliderJointStore.GetUpperLimit(_entity) >= lowerLimit, "lower Limit cannot be less than upper limit");

        // Only reset the impulse if the value really changes, because the solver starts the next step with it (warm
        // starting).
        if (sliderJointStore.GetLowerLimit(_entity) != lowerLimit) {
            sliderJointStore.SetLowerLimit(_entity, lowerLimit);

            resetLimits();
        }
    }

    f32 SliderJoint::GetMaxTranslationLimit() const {
        return _physicsWorld.GetSliderJointComponentStore().GetUpperLimit(_entity);
    }

    void SliderJoint::SetMaxTranslationLimit(f32 upperLimit) {
        SliderJointComponentStore &sliderJointStore = _physicsWorld.GetSliderJointComponentStore();

        VASSERT(sliderJointStore.GetLowerLimit(_entity) <= upperLimit, "lower Limit cannot be less than upper limit");

        // Only reset the impulse if the value really changes, because the solver starts the next step with it (warm
        // starting).
        if (sliderJointStore.GetUpperLimit(_entity) != upperLimit) {
            sliderJointStore.SetUpperLimit(_entity, upperLimit);

            resetLimits();
        }
    }

    f32 SliderJoint::GetMotorSpeed() const {
        return _physicsWorld.GetSliderJointComponentStore().GetMotorSpeed(_entity);
    }

    void SliderJoint::SetMotorSpeed(f32 motorSpeed) {
        if (_physicsWorld.GetSliderJointComponentStore().GetMotorSpeed(_entity) != motorSpeed) {
            _physicsWorld.GetSliderJointComponentStore().SetMotorSpeed(_entity, motorSpeed);

            awakeBodies();
        }
    }

    f32 SliderJoint::GetMaxMotorForce() const {
        return _physicsWorld.GetSliderJointComponentStore().GetMaxMotorForce(_entity);
    }

    void SliderJoint::SetMaxMotorForce(f32 maxMotorForce) {
        const f32 maxForce = _physicsWorld.GetSliderJointComponentStore().GetMaxMotorForce(_entity);

        if (maxForce != maxMotorForce) {
            VASSERT(maxMotorForce >= f32(0.0), "Max force must be greater than 0.");

            _physicsWorld.GetSliderJointComponentStore().SetMaxMotorForce(_entity, maxMotorForce);

            awakeBodies();
        }
    }

    f32 SliderJoint::GetMotorForce(Timestep timeStep) const {
        return _physicsWorld.GetSliderJointComponentStore().GetImpulseMotor(_entity) / timeStep.GetSeconds();
    }

    glm::vec3 SliderJoint::GetReactionForce(Timestep timestep) const {
        VASSERT(VE_K_MACHINE_EPSILON <= timestep.GetSeconds(), "timestep must be greater than machine epsilon.");

        SliderJointComponentStore &sliderJointStore = _physicsWorld.GetSliderJointComponentStore();

        // Look up the index once, instead of once for each property.
        const size_t jointIndex = sliderJointStore.GetEntityIndex(_entity);

        // This impulse prevents translations along n1 and n2, which are perpendicular to the slider axis.
        const glm::vec2 translationImpulse = sliderJointStore.GetImpulseTranslationAtIndex(jointIndex);
        const glm::vec3 &n1 = sliderJointStore.GetN1AtIndex(jointIndex);
        const glm::vec3 &n2 = sliderJointStore.GetN2AtIndex(jointIndex);
        const glm::vec3 jointImpulse = n1 * translationImpulse.x + n2 * translationImpulse.y;

        // The impulses of the limits and the motor act along the slider axis. The ones of the upper limit and the motor
        // are subtracted, because they act in the opposite direction to the one of the lower limit.
        const glm::vec3 &sliderAxisInWorldSpace = sliderJointStore.GetSliderAxisInWorldSpaceAtIndex(jointIndex);
        const glm::vec3 impulseLowerLimit = sliderJointStore.GetImpulseLowerLimitAtIndex(jointIndex) * sliderAxisInWorldSpace;
        const glm::vec3 impulseUpperLimit = -sliderJointStore.GetImpulseUpperLimitAtIndex(jointIndex) * sliderAxisInWorldSpace;
        const glm::vec3 motorImpulse = -sliderJointStore.GetImpulseMotorAtIndex(jointIndex) * sliderAxisInWorldSpace;

        // Divide the impulse by the duration of the step to get the force.
        return (jointImpulse + impulseLowerLimit + impulseUpperLimit + motorImpulse) / timestep.GetSeconds();
    }

    glm::vec3 SliderJoint::GetReactionTorque(Timestep timestep) const {
        VASSERT(VE_K_MACHINE_EPSILON <= timestep.GetSeconds(), "timestep must be greater than machine epsilon.");

        return _physicsWorld.GetSliderJointComponentStore().GetImpulseRotation(_entity) / timestep.GetSeconds();
    }

    void SliderJoint::resetLimits() {
        SliderJointComponentStore &sliderJointStore = _physicsWorld.GetSliderJointComponentStore();
        sliderJointStore.SetImpulseLowerLimit(_entity, f32(0.0));
        sliderJointStore.SetImpulseUpperLimit(_entity, f32(0.0));

        awakeBodies();
    }

} // namespace Vulkyrie
