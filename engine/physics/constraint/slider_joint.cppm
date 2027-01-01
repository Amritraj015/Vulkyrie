module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.world:constraint.slider_joint;

import glm;
import :constraint.joint;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.types.joint_types;

export namespace Vulkyrie {

    /** @brief The data for creating a slider joint with PhysicsWorld::CreateJoint().
     *
     * The constructors take the anchor points and the slider axis either in world space or in the local space of the
     * bodies, and set IsUsingLocalSpaceAnchors accordingly. */
    struct SliderJointData final : public JointData {

        /** @brief Anchor point shared by both bodies, in world space.
         *  Only read when IsUsingLocalSpaceAnchors is false. */
        glm::vec3 AnchorPointInWorldSpace;

        /** @brief Anchor point on body one expressed in body one's local space.
         *  Only read when IsUsingLocalSpaceAnchors is true. */
        glm::vec3 AnchorPointInBodyOneLocalSpace;

        /** @brief Anchor point on body two expressed in body two's local space.
         *  Only read when IsUsingLocalSpaceAnchors is true. */
        glm::vec3 AnchorPointInBodyTwoLocalSpace;

        /** @brief Slider axis in world space.
         *  Only read when IsUsingLocalSpaceAnchors is false. Need not be normalized. */
        glm::vec3 SliderAxisInWorldSpace;

        /** @brief Slider axis in body one's local space.
         *  Only read when IsUsingLocalSpaceAnchors is true. Need not be normalized. */
        glm::vec3 SliderAxisInBodyOneLocalSpace;

        /** @brief Minimum allowed translation along the slider axis (meters). Must be <= 0. */
        f32 MinTranslationLimit;

        /** @brief Maximum allowed translation along the slider axis (meters). Must be >= 0. */
        f32 MaxTranslationLimit;

        /** @brief Target speed of the linear motor (m/s). */
        f32 MotorSpeed;

        /** @brief Maximum force the motor may exert to reach the target speed (N). Must be >= 0. */
        f32 MaxMotorForce;

        /** @brief Whether the anchor points and the axis were given in the local space of the bodies. If it is false,
         * they were given in world space, and the joint converts them when it is created. */
        bool IsUsingLocalSpaceAnchors;

        /** @brief Whether the translation limits are enabled at creation time. */
        bool LimitEnabled;

        /** @brief Whether the linear motor is enabled at creation time. */
        bool MotorEnabled;

        /** @brief Creates the data from an anchor point and a slider axis in world space, without limits and without a motor.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param anchorPointInWorldSpace Shared anchor point in world space.
         *  @param sliderAxisInWorldSpace Slider axis in world space. */
        SliderJointData(RigidBody *rigidBodyOne, RigidBody *rigidBodyTwo, const glm::vec3 &anchorPointInWorldSpace, const glm::vec3 &sliderAxisInWorldSpace)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Slider)
            , AnchorPointInWorldSpace(anchorPointInWorldSpace)
            , SliderAxisInWorldSpace(sliderAxisInWorldSpace)
            , MinTranslationLimit(-1.0)
            , MaxTranslationLimit(1.0)
            , MotorSpeed(0)
            , MaxMotorForce(0)
            , IsUsingLocalSpaceAnchors(false)
            , LimitEnabled(false)
            , MotorEnabled(false) {
        }

        /** @brief Creates the data from an anchor point and a slider axis in world space, with limits and without a motor.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param anchorPointInWorldSpace Shared anchor point in world space.
         *  @param sliderAxisInWorldSpace Slider axis in world space.
         *  @param minTranslationLimit Minimum translation (meters, must be <= 0).
         *  @param maxTranslationLimit Maximum translation (meters, must be >= 0). */
        SliderJointData(RigidBody *rigidBodyOne,
                        RigidBody *rigidBodyTwo,
                        const glm::vec3 &anchorPointInWorldSpace,
                        const glm::vec3 &sliderAxisInWorldSpace,
                        f32 minTranslationLimit,
                        f32 maxTranslationLimit)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Slider)
            , AnchorPointInWorldSpace(anchorPointInWorldSpace)
            , SliderAxisInWorldSpace(sliderAxisInWorldSpace)
            , MinTranslationLimit(minTranslationLimit)
            , MaxTranslationLimit(maxTranslationLimit)
            , MotorSpeed(0)
            , MaxMotorForce(0)
            , IsUsingLocalSpaceAnchors(false)
            , LimitEnabled(true)
            , MotorEnabled(false) {
        }

        /** @brief Creates the data from an anchor point and a slider axis in world space, with limits and a motor.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param anchorPointInWorldSpace Shared anchor point in world space.
         *  @param sliderAxisInWorldSpace Slider axis in world space.
         *  @param minTranslationLimit Minimum translation (meters, must be <= 0).
         *  @param maxTranslationLimit Maximum translation (meters, must be >= 0).
         *  @param motorSpeed Target linear motor speed (m/s).
         *  @param maxMotorForce Maximum force the motor may exert (N, must be >= 0). */
        SliderJointData(RigidBody *rigidBodyOne,
                        RigidBody *rigidBodyTwo,
                        const glm::vec3 &anchorPointInWorldSpace,
                        const glm::vec3 &sliderAxisInWorldSpace,
                        f32 minTranslationLimit,
                        f32 maxTranslationLimit,
                        f32 motorSpeed,
                        f32 maxMotorForce)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Slider)
            , AnchorPointInWorldSpace(anchorPointInWorldSpace)
            , SliderAxisInWorldSpace(sliderAxisInWorldSpace)
            , MinTranslationLimit(minTranslationLimit)
            , MaxTranslationLimit(maxTranslationLimit)
            , MotorSpeed(motorSpeed)
            , MaxMotorForce(maxMotorForce)
            , IsUsingLocalSpaceAnchors(false)
            , LimitEnabled(true)
            , MotorEnabled(true) {
        }

        /** @brief Creates the data from anchor points and a slider axis in local space, without limits and without a motor.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param anchorPointInBodyOneLocalSpace Anchor point in body one's local space.
         *  @param anchorPointInBodyTwoLocalSpace Anchor point in body two's local space.
         *  @param sliderAxisInBodyOneLocalSpace Slider axis in body one's local space. */
        SliderJointData(RigidBody *rigidBodyOne,
                        RigidBody *rigidBodyTwo,
                        const glm::vec3 &anchorPointInBodyOneLocalSpace,
                        const glm::vec3 &anchorPointInBodyTwoLocalSpace,
                        const glm::vec3 &sliderAxisInBodyOneLocalSpace)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Slider)
            , AnchorPointInBodyOneLocalSpace(anchorPointInBodyOneLocalSpace)
            , AnchorPointInBodyTwoLocalSpace(anchorPointInBodyTwoLocalSpace)
            , SliderAxisInBodyOneLocalSpace(sliderAxisInBodyOneLocalSpace)
            , MinTranslationLimit(-1.0)
            , MaxTranslationLimit(1.0)
            , MotorSpeed(0)
            , MaxMotorForce(0)
            , IsUsingLocalSpaceAnchors(true)
            , LimitEnabled(false)
            , MotorEnabled(false) {
        }

        /** @brief Creates the data from anchor points and a slider axis in local space, with limits and without a motor.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param anchorPointInBodyOneLocalSpace Anchor point in body one's local space.
         *  @param anchorPointInBodyTwoLocalSpace Anchor point in body two's local space.
         *  @param sliderAxisInBodyOneLocalSpace Slider axis in body one's local space.
         *  @param minTranslationLimit Minimum translation (meters, must be <= 0).
         *  @param maxTranslationLimit Maximum translation (meters, must be >= 0). */
        SliderJointData(RigidBody *rigidBodyOne,
                        RigidBody *rigidBodyTwo,
                        const glm::vec3 &anchorPointInBodyOneLocalSpace,
                        const glm::vec3 &anchorPointInBodyTwoLocalSpace,
                        const glm::vec3 &sliderAxisInBodyOneLocalSpace,
                        f32 minTranslationLimit,
                        f32 maxTranslationLimit)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Slider)
            , AnchorPointInBodyOneLocalSpace(anchorPointInBodyOneLocalSpace)
            , AnchorPointInBodyTwoLocalSpace(anchorPointInBodyTwoLocalSpace)
            , SliderAxisInBodyOneLocalSpace(sliderAxisInBodyOneLocalSpace)
            , MinTranslationLimit(minTranslationLimit)
            , MaxTranslationLimit(maxTranslationLimit)
            , MotorSpeed(0)
            , MaxMotorForce(0)
            , IsUsingLocalSpaceAnchors(true)
            , LimitEnabled(true)
            , MotorEnabled(false) {
        }

        /** @brief Creates the data from anchor points and a slider axis in local space, with limits and a motor.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param anchorPointInBodyOneLocalSpace Anchor point in body one's local space.
         *  @param anchorPointInBodyTwoLocalSpace Anchor point in body two's local space.
         *  @param sliderAxisInBodyOneLocalSpace Slider axis in body one's local space.
         *  @param minTranslationLimit Minimum translation (meters, must be <= 0).
         *  @param maxTranslationLimit Maximum translation (meters, must be >= 0).
         *  @param motorSpeed Target linear motor speed (m/s).
         *  @param maxMotorForce Maximum force the motor may exert (N, must be >= 0). */
        SliderJointData(RigidBody *rigidBodyOne,
                        RigidBody *rigidBodyTwo,
                        const glm::vec3 &anchorPointInBodyOneLocalSpace,
                        const glm::vec3 &anchorPointInBodyTwoLocalSpace,
                        const glm::vec3 &sliderAxisInBodyOneLocalSpace,
                        f32 minTranslationLimit,
                        f32 maxTranslationLimit,
                        f32 motorSpeed,
                        f32 maxMotorForce)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Slider)
            , AnchorPointInBodyOneLocalSpace(anchorPointInBodyOneLocalSpace)
            , AnchorPointInBodyTwoLocalSpace(anchorPointInBodyTwoLocalSpace)
            , SliderAxisInBodyOneLocalSpace(sliderAxisInBodyOneLocalSpace)
            , MinTranslationLimit(minTranslationLimit)
            , MaxTranslationLimit(maxTranslationLimit)
            , MotorSpeed(motorSpeed)
            , MaxMotorForce(maxMotorForce)
            , IsUsingLocalSpaceAnchors(true)
            , LimitEnabled(true)
            , MotorEnabled(true) {
        }
    };

    /** @brief A joint that lets two bodies only move along a common axis (prismatic joint).
     *
     * It removes five degrees of freedom, which are all three rotations and the translations along the two axes
     * perpendicular to the slider axis. The translation can be limited, and a motor can drive it. */
    class SliderJoint final : public Joint {
    public:
        /** @brief Creates the joint and stores the current relative orientation of the two bodies, which the rotation
         * constraint preserves. An anchor point in world space is converted to the local space of both bodies, and an
         * axis in world space to the local space of body one.
         * @param entity The entity of the joint.
         * @param world The physics world that owns the joint.
         * @param jointData The two bodies, the anchor points, the axis, the limits and the motor. */
        SliderJoint(Entity entity, PhysicsWorld &world, const SliderJointData &jointData);

        VE_DELETE_MOVE_AND_COPY(SliderJoint);

        /** @brief Destructor. */
        ~SliderJoint() override = default;

        /** @brief Returns true if the translation limits are currently enabled.
         *  @returns True when limits are active. */
        bool LimitEnabled() const;

        /** @brief Returns true if the linear motor is currently enabled.
         *  @returns True when the motor is active. */
        bool MotorEnabled() const;

        /** @brief Enables or disables the limits. A change resets the accumulated impulses of the limits and wakes both
         * bodies.
         * @param limitEnabled True to enable the limits, false to disable them. */
        void EnableOrDisableLimit(bool limitEnabled);

        /** @brief Enables or disables the motor. This always resets the accumulated impulse of the motor and wakes both
         * bodies, even if the state doesn't change.
         * @param motorEnabled True to enable the motor, false to disable it. */
        void EnableOrDisableMotor(bool motorEnabled);

        /** @brief Returns how far body two has moved along the slider axis, relative to body one. It is the distance
         * between the two anchor points along the axis, and it is negative if body two has moved against the direction
         * of the axis.
         * @returns The translation in meters. */
        f32 GetTranslation() const;

        /** @brief Returns the minimum allowed translation along the slider axis (meters).
         *  @returns The lower limit stored in the component. */
        f32 GetMinTranslationLimit() const;

        /** @brief Sets the minimum allowed translation along the slider axis.
         *
         *  Resets accumulated limit impulses and awakens both bodies if the value changes.
         *  @param lowerLimit New lower limit (meters). Must be <= the current upper limit. */
        void SetMinTranslationLimit(f32 lowerLimit);

        /** @brief Returns the maximum allowed translation along the slider axis (meters).
         *  @returns The upper limit stored in the component. */
        f32 GetMaxTranslationLimit() const;

        /** @brief Sets the maximum allowed translation along the slider axis.
         *
         *  Resets accumulated limit impulses and awakens both bodies if the value changes.
         *  @param upperLimit New upper limit (meters). Must be >= the current lower limit. */
        void SetMaxTranslationLimit(f32 upperLimit);

        /** @brief Returns the target speed of the linear motor (m/s).
         *  @returns Motor speed in meters per second. */
        f32 GetMotorSpeed() const;

        /** @brief Sets the target speed of the linear motor.
         *
         *  Awakens both bodies if the value changes.
         *  @param motorSpeed New target speed in meters per second. */
        void SetMotorSpeed(f32 motorSpeed);

        /** @brief Returns the maximum force the motor may exert (N).
         *  @returns Maximum motor force in newtons. */
        f32 GetMaxMotorForce() const;

        /** @brief Sets the maximum force the motor may exert.
         *
         *  Awakens both bodies if the value changes.
         *  @param maxMotorForce New maximum force (N). Must be >= 0. */
        void SetMaxMotorForce(f32 maxMotorForce);

        /** @brief Returns the force currently applied by the motor (N).
         *
         *  Computed as accumulated motor impulse / time step.
         *  @param timeStep Duration of the last simulation step (seconds).
         *  @returns Current motor force in newtons. */
        f32 GetMotorForce(Timestep timeStep) const;

        /** @brief Returns the force that the joint applied to body two. It is the sum of the impulses of the
         * translation constraint, the two limits and the motor, divided by the duration of the step.
         * @param timestep The duration of the last simulation step. It must be greater than VE_K_MACHINE_EPSILON.
         * @returns The force in world space, in newtons. */
        glm::vec3 GetReactionForce(Timestep timestep) const override;

        /** @brief Returns the torque that the joint applied to body two to prevent a relative rotation.
         * @param timestep The duration of the last simulation step. It must be greater than VE_K_MACHINE_EPSILON.
         * @returns The torque in world space, in newton meters. */
        glm::vec3 GetReactionTorque(Timestep timestep) const override;

    private:
        /** @brief Resets the accumulated impulses of both limits and wakes both bodies. Call it after each change of
         * the limits, because the solver would otherwise start the next step with impulses that belong to the old
         * limits. */
        void resetLimits();
    };

} // namespace Vulkyrie
