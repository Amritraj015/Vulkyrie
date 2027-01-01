module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.world:constraint.hinge_joint;

import glm;
import :constraint.joint;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.types.joint_types;

export namespace Vulkyrie {

    /** @brief The data for creating a hinge joint with PhysicsWorld::CreateJoint().
     *
     * The constructors take the anchor points and the hinge axis either in world space or in the local space of the
     * bodies, and set IsUsingLocalSpaceAnchors accordingly. */
    struct HingeJointData final : public JointData {

        /** @brief Anchor point shared by both bodies, in world space.
         *  Only read when IsUsingLocalSpaceAnchors is false. */
        glm::vec3 AnchorPointInWorldSpace;

        /** @brief Anchor point on body one expressed in body one's local space.
         *  Only read when IsUsingLocalSpaceAnchors is true. */
        glm::vec3 AnchorPointInBodyOneLocalSpace;

        /** @brief Anchor point on body two expressed in body two's local space.
         *  Only read when IsUsingLocalSpaceAnchors is true. */
        glm::vec3 AnchorPointInBodyTwoLocalSpace;

        /** @brief Hinge rotation axis in world space.
         *  Only read when IsUsingLocalSpaceAnchors is false. Need not be normalized. */
        glm::vec3 RotationAxisInWorldSpace;

        /** @brief Hinge rotation axis in body one's local space.
         *  Only read when IsUsingLocalSpaceAnchors is true. Need not be normalized. */
        glm::vec3 RotationAxisInBodyOneLocalSpace;

        /** @brief Hinge rotation axis in body two's local space.
         *  Only read when IsUsingLocalSpaceAnchors is true. Need not be normalized. */
        glm::vec3 RotationAxisInBodyTwoLocalSpace;

        /** @brief Minimum allowed rotation angle about the hinge axis (radians). Must be in [-2π, 0]. */
        f32 MinAngleLimit;

        /** @brief Maximum allowed rotation angle about the hinge axis (radians). Must be in [0, 2π]. */
        f32 MaxAngleLimit;

        /** @brief Target angular speed of the rotational motor (rad/s). */
        f32 MotorSpeed;

        /** @brief Maximum torque the motor may exert to reach the target speed (N·m). Must be >= 0. */
        f32 MaxMotorTorque;

        /** @brief Whether the anchor points and the axis were given in the local space of the bodies. If it is false,
         * they were given in world space, and the joint converts them when it is created. */
        bool IsUsingLocalSpaceAnchors;

        /** @brief Whether the rotation limits are enabled at creation time. */
        bool LimitEnabled;

        /** @brief Whether the motor is enabled when the joint is created. All constructors set this to false, including
         * the ones with motor parameters. To use the motor, call HingeJoint::EnableOrDisableMotor() after creating the
         * joint. */
        bool MotorEnabled;

        /** @brief Creates the data from an anchor point and a hinge axis in world space, without limits and without a motor.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param initAnchorPointWorldSpace Shared anchor point in world space.
         *  @param initRotationAxisWorld Hinge rotation axis in world space. */
        HingeJointData(RigidBody *rigidBodyOne, RigidBody *rigidBodyTwo, const glm::vec3 &initAnchorPointWorldSpace, const glm::vec3 &initRotationAxisWorld)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Hinge)
            , AnchorPointInWorldSpace(initAnchorPointWorldSpace)
            , RotationAxisInWorldSpace(initRotationAxisWorld)
            , MinAngleLimit(-1)
            , MaxAngleLimit(1)
            , MotorSpeed(0)
            , MaxMotorTorque(0)
            , IsUsingLocalSpaceAnchors(false)
            , LimitEnabled(false)
            , MotorEnabled(false) {
        }

        /** @brief Creates the data from an anchor point and a hinge axis in world space, with limits and without a motor.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param initAnchorPointWorldSpace Shared anchor point in world space.
         *  @param initRotationAxisWorld Hinge rotation axis in world space.
         *  @param minAngleLimit Minimum angle (radians, must be in [-2π, 0]).
         *  @param maxAngleLimit Maximum angle (radians, must be in [0, 2π]). */
        HingeJointData(RigidBody *rigidBodyOne,
                       RigidBody *rigidBodyTwo,
                       const glm::vec3 &initAnchorPointWorldSpace,
                       const glm::vec3 &initRotationAxisWorld,
                       f32 minAngleLimit,
                       f32 maxAngleLimit)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Hinge)
            , AnchorPointInWorldSpace(initAnchorPointWorldSpace)
            , RotationAxisInWorldSpace(initRotationAxisWorld)
            , MinAngleLimit(minAngleLimit)
            , MaxAngleLimit(maxAngleLimit)
            , MotorSpeed(0)
            , MaxMotorTorque(0)
            , IsUsingLocalSpaceAnchors(false)
            , LimitEnabled(true)
            , MotorEnabled(false) {
        }

        /** @brief Creates the data from an anchor point and a hinge axis in world space, with limits and a motor. The motor is disabled at first.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param initAnchorPointWorldSpace Shared anchor point in world space.
         *  @param initRotationAxisWorld Hinge rotation axis in world space.
         *  @param minAngleLimit Minimum angle (radians, must be in [-2π, 0]).
         *  @param maxAngleLimit Maximum angle (radians, must be in [0, 2π]).
         *  @param motorSpeed Target angular motor speed (rad/s).
         *  @param maxMotorTorque Maximum torque the motor may exert (N·m, must be >= 0). */
        HingeJointData(RigidBody *rigidBodyOne,
                       RigidBody *rigidBodyTwo,
                       const glm::vec3 &initAnchorPointWorldSpace,
                       const glm::vec3 &initRotationAxisWorld,
                       f32 minAngleLimit,
                       f32 maxAngleLimit,
                       f32 motorSpeed,
                       f32 maxMotorTorque)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Hinge)
            , AnchorPointInWorldSpace(initAnchorPointWorldSpace)
            , RotationAxisInWorldSpace(initRotationAxisWorld)
            , MinAngleLimit(minAngleLimit)
            , MaxAngleLimit(maxAngleLimit)
            , MotorSpeed(motorSpeed)
            , MaxMotorTorque(maxMotorTorque)
            , IsUsingLocalSpaceAnchors(false)
            , LimitEnabled(true)
            , MotorEnabled(false) {
        }

        /** @brief Creates the data from anchor points and hinge axes in local space, without limits and without a motor.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param anchorPointInBodyOneLocalSpace Anchor point in body one's local space.
         *  @param anchorPointInBodyTwoLocalSpace Anchor point in body two's local space.
         *  @param rotationAxisInBodyOneLocalSpace Hinge axis in body one's local space.
         *  @param rotationAxisInBodyTwoLocalSpace Hinge axis in body two's local space. */
        HingeJointData(RigidBody *rigidBodyOne,
                       RigidBody *rigidBodyTwo,
                       const glm::vec3 &anchorPointInBodyOneLocalSpace,
                       const glm::vec3 &anchorPointInBodyTwoLocalSpace,
                       const glm::vec3 &rotationAxisInBodyOneLocalSpace,
                       const glm::vec3 &rotationAxisInBodyTwoLocalSpace)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Hinge)
            , AnchorPointInBodyOneLocalSpace(anchorPointInBodyOneLocalSpace)
            , AnchorPointInBodyTwoLocalSpace(anchorPointInBodyTwoLocalSpace)
            , RotationAxisInBodyOneLocalSpace(rotationAxisInBodyOneLocalSpace)
            , RotationAxisInBodyTwoLocalSpace(rotationAxisInBodyTwoLocalSpace)
            , MinAngleLimit(-1)
            , MaxAngleLimit(1)
            , MotorSpeed(0)
            , MaxMotorTorque(0)
            , IsUsingLocalSpaceAnchors(true)
            , LimitEnabled(false)
            , MotorEnabled(false) {
        }

        /** @brief Creates the data from anchor points and hinge axes in local space, with limits and without a motor.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param anchorPointInBodyOneLocalSpace Anchor point in body one's local space.
         *  @param anchorPointInBodyTwoLocalSpace Anchor point in body two's local space.
         *  @param rotationAxisInBodyOneLocalSpace Hinge axis in body one's local space.
         *  @param rotationAxisInBodyTwoLocalSpace Hinge axis in body two's local space.
         *  @param minAngleLimit Minimum angle (radians, must be in [-2π, 0]).
         *  @param maxAngleLimit Maximum angle (radians, must be in [0, 2π]). */
        HingeJointData(RigidBody *rigidBodyOne,
                       RigidBody *rigidBodyTwo,
                       const glm::vec3 &anchorPointInBodyOneLocalSpace,
                       const glm::vec3 &anchorPointInBodyTwoLocalSpace,
                       const glm::vec3 &rotationAxisInBodyOneLocalSpace,
                       const glm::vec3 &rotationAxisInBodyTwoLocalSpace,
                       f32 minAngleLimit,
                       f32 maxAngleLimit)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Hinge)
            , AnchorPointInBodyOneLocalSpace(anchorPointInBodyOneLocalSpace)
            , AnchorPointInBodyTwoLocalSpace(anchorPointInBodyTwoLocalSpace)
            , RotationAxisInBodyOneLocalSpace(rotationAxisInBodyOneLocalSpace)
            , RotationAxisInBodyTwoLocalSpace(rotationAxisInBodyTwoLocalSpace)
            , MinAngleLimit(minAngleLimit)
            , MaxAngleLimit(maxAngleLimit)
            , MotorSpeed(0)
            , MaxMotorTorque(0)
            , IsUsingLocalSpaceAnchors(true)
            , LimitEnabled(true)
            , MotorEnabled(false) {
        }

        /** @brief Creates the data from anchor points and hinge axes in local space, with limits and a motor. The motor is disabled at first.
         *  @param rigidBodyOne First body of the joint.
         *  @param rigidBodyTwo Second body of the joint.
         *  @param anchorPointInBodyOneLocalSpace Anchor point in body one's local space.
         *  @param anchorPointInBodyTwoLocalSpace Anchor point in body two's local space.
         *  @param rotationAxisInBodyOneLocalSpace Hinge axis in body one's local space.
         *  @param rotationAxisInBodyTwoLocalSpace Hinge axis in body two's local space.
         *  @param minAngleLimit Minimum angle (radians, must be in [-2π, 0]).
         *  @param maxAngleLimit Maximum angle (radians, must be in [0, 2π]).
         *  @param motorSpeed Target angular motor speed (rad/s).
         *  @param maxMotorTorque Maximum torque the motor may exert (N·m, must be >= 0). */
        HingeJointData(RigidBody *rigidBodyOne,
                       RigidBody *rigidBodyTwo,
                       const glm::vec3 &anchorPointInBodyOneLocalSpace,
                       const glm::vec3 &anchorPointInBodyTwoLocalSpace,
                       const glm::vec3 &rotationAxisInBodyOneLocalSpace,
                       const glm::vec3 &rotationAxisInBodyTwoLocalSpace,
                       f32 minAngleLimit,
                       f32 maxAngleLimit,
                       f32 motorSpeed,
                       f32 maxMotorTorque)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Hinge)
            , AnchorPointInBodyOneLocalSpace(anchorPointInBodyOneLocalSpace)
            , AnchorPointInBodyTwoLocalSpace(anchorPointInBodyTwoLocalSpace)
            , RotationAxisInBodyOneLocalSpace(rotationAxisInBodyOneLocalSpace)
            , RotationAxisInBodyTwoLocalSpace(rotationAxisInBodyTwoLocalSpace)
            , MinAngleLimit(minAngleLimit)
            , MaxAngleLimit(maxAngleLimit)
            , MotorSpeed(motorSpeed)
            , MaxMotorTorque(maxMotorTorque)
            , IsUsingLocalSpaceAnchors(true)
            , LimitEnabled(true)
            , MotorEnabled(false) {
        }
    };

    /** @brief A joint that lets two bodies only rotate around a common axis (revolute joint).
     *
     * It removes five degrees of freedom, which are all three translations and the rotations around the two axes
     * perpendicular to the hinge axis. The angle can be limited, and a motor can drive the rotation. */
    class HingeJoint final : public Joint {
    public:
        /** @brief Creates the joint and stores the current relative orientation of the two bodies, for which the hinge
         * angle is 0. An anchor point and an axis in world space are converted to the local space of both bodies.
         * @param entity The entity of the joint.
         * @param world The physics world that owns the joint.
         * @param jointData The two bodies, the anchor points, the axis, the limits and the motor. */
        HingeJoint(Entity entity, PhysicsWorld &world, const HingeJointData &jointData);

        VE_DELETE_MOVE_AND_COPY(HingeJoint);

        /** @brief Destructor. */
        ~HingeJoint() override = default;

        /** @brief Returns true if the angular limits are currently enabled.
         *  @returns True when limits are active. */
        bool LimitEnabled() const;

        /** @brief Enables or disables the limits. A change resets the accumulated impulses of the limits and wakes both
         * bodies.
         * @param isLimitEnabled True to enable the limits, false to disable them. */
        void EnableOrDisableLimit(bool isLimitEnabled);

        /** @brief Returns true if the rotational motor is currently enabled.
         *  @returns True when the motor is active. */
        bool MotorEnabled() const;

        /** @brief Enables or disables the motor. This always resets the accumulated impulse of the motor and wakes both
         * bodies, even if the state doesn't change.
         * @param isMotorEnabled True to enable the motor, false to disable it. */
        void EnableOrDisableMotor(bool isMotorEnabled);

        /** @brief Returns the minimum allowed rotation angle about the hinge axis (radians).
         *  @returns The lower angle limit stored in the component. */
        f32 GetMinAngleLimit() const;

        /** @brief Sets the minimum allowed rotation angle about the hinge axis.
         *
         *  Resets accumulated limit impulses and awakens both bodies if the value changes.
         *  @param lowerLimit New lower angle limit (radians). Must be in [-2π, 0]. */
        void SetMinAngleLimit(f32 lowerLimit);

        /** @brief Returns the maximum allowed rotation angle about the hinge axis (radians).
         *  @returns The upper angle limit stored in the component. */
        f32 GetMaxAngleLimit() const;

        /** @brief Sets the maximum allowed rotation angle about the hinge axis.
         *
         *  Resets accumulated limit impulses and awakens both bodies if the value changes.
         *  @param upperLimit New upper angle limit (radians). Must be in [0, 2π]. */
        void SetMaxAngleLimit(f32 upperLimit);

        /** @brief Returns the target angular speed of the rotational motor (rad/s).
         *  @returns Motor speed in radians per second. */
        f32 GetMotorSpeed() const;

        /** @brief Sets the target angular speed of the rotational motor.
         *
         *  Awakens both bodies if the value changes.
         *  @param motorSpeed New target speed in radians per second. */
        void SetMotorSpeed(f32 motorSpeed);

        /** @brief Returns the maximum torque the motor may exert (N·m).
         *  @returns Maximum motor torque in newton meters. */
        f32 GetMaxMotorTorque() const;

        /** @brief Sets the maximum torque the motor may exert.
         *
         *  Awakens both bodies if the value changes.
         *  @param maxMotorTorque New maximum torque (N·m). Must be >= 0. */
        void SetMaxMotorTorque(f32 maxMotorTorque);

        /** @brief Returns the torque currently applied by the motor (N·m).
         *
         *  Computed as accumulated motor impulse / time step.
         *  @param timestep Duration of the last simulation step.
         *  @returns Current motor torque in newton meters. */
        f32 GetMotorTorque(Timestep timestep) const;

        /** @brief Returns the current angle of body two relative to body one around the hinge axis. It is 0 for the
         * relative orientation that the bodies had when the joint was created.
         * @returns The angle in radians. */
        f32 GetAngle() const;

        /** @brief Returns the force that the joint applied to body two to prevent a relative translation.
         * @param timestep The duration of the last simulation step. It must be greater than VE_K_MACHINE_EPSILON.
         * @returns The force in world space, in newtons. */
        glm::vec3 GetReactionForce(Timestep timestep) const override;

        /** @brief Returns the torque that the joint applied to body two. It is the sum of the impulses of the rotation
         * constraint, the two limits and the motor, divided by the duration of the step.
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
