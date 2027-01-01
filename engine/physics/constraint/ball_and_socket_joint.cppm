module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.world:constraint.ball_and_socket_joint;

import glm;
import :constraint.joint;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.types.joint_types;

export namespace Vulkyrie {

    class RigidBody;

    /** @brief The data for creating a ball-and-socket joint. There are two constructors:
     * - With one anchor point in world space. The joint converts it to the local space of both bodies when it is
     *   created.
     * - With one anchor point in the local space of each body. Use this one if the bodies aren't at their final
     *   positions yet. */
    struct BallAndSocketJointData : public JointData {
        /** @brief Shared anchor point expressed in world space. Only valid when IsUsingLocalSpaceAnchors is false. */
        glm::vec3 AnchorPointInWorldSpace;

        /** @brief Anchor point on body one expressed in body one's local space. Only valid when IsUsingLocalSpaceAnchors is true. */
        glm::vec3 AnchorPointInBodyOneLocalSpace;

        /** @brief Anchor point on body two expressed in body two's local space. Only valid when IsUsingLocalSpaceAnchors is true. */
        glm::vec3 AnchorPointInBodyTwoLocalSpace;

        /** @brief Whether the anchor points were given in the local space of the bodies. If it is false, one anchor
         * point was given in world space. */
        bool IsUsingLocalSpaceAnchors;

        /** @brief Creates the data from one anchor point in world space. The joint converts it to the local space of
         * both bodies, using their transforms at the time when the joint is created.
         * @param rigidBodyOne The first body. The data doesn't own it.
         * @param rigidBodyTwo The second body. The data doesn't own it.
         * @param anchorPointWorldSpace The anchor point that both bodies share, in world space. */
        BallAndSocketJointData(RigidBody *rigidBodyOne, RigidBody *rigidBodyTwo, const glm::vec3 &anchorPointWorldSpace)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::BallAndSocket)
            , AnchorPointInWorldSpace(anchorPointWorldSpace)
            , IsUsingLocalSpaceAnchors(false) {
        }

        /** @brief Creates the data from one anchor point in the local space of each body.
         * @param rigidBodyOne The first body. The data doesn't own it.
         * @param rigidBodyTwo The second body. The data doesn't own it.
         * @param anchorPointInBodyOneLocalSpace The anchor point in the local space of the first body.
         * @param anchorPointInBodyTwoLocalSpace The anchor point in the local space of the second body. */
        BallAndSocketJointData(RigidBody *rigidBodyOne,
                               RigidBody *rigidBodyTwo,
                               const glm::vec3 &anchorPointInBodyOneLocalSpace,
                               const glm::vec3 &anchorPointInBodyTwoLocalSpace)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::BallAndSocket)
            , AnchorPointInBodyOneLocalSpace(anchorPointInBodyOneLocalSpace)
            , AnchorPointInBodyTwoLocalSpace(anchorPointInBodyTwoLocalSpace)
            , IsUsingLocalSpaceAnchors(true) {
        }
    };

    /** @brief A joint that holds two bodies together at an anchor point and lets them rotate freely around it.
     *
     * It removes the three translational degrees of freedom and keeps the three rotational ones. An optional cone limit
     * restricts the angle between the two bodies, which is useful for the joints of a character, for example.
     *
     * The data for the solver, such as the impulses, is in the BallAndSocketJointComponentStore of the PhysicsWorld. */
    class BallAndSocketJoint final : public Joint {
    public:
        /** @brief Creates the joint. An anchor point in world space is converted to the local space of both bodies,
         * using their current transforms.
         * @param entity The entity of the joint.
         * @param world The physics world that owns the joint.
         * @param jointData The two bodies and the anchor points. */
        BallAndSocketJoint(Entity entity, PhysicsWorld &world, const BallAndSocketJointData &jointData);

        VE_DELETE_MOVE_AND_COPY(BallAndSocketJoint);

        /** @brief Destructor for BallAndSocketJoint. */
        ~BallAndSocketJoint() override = default;

        /** @brief Enables or disables the cone limit, which restricts the angle between the two bodies. A change resets
         * the accumulated impulse of the limit and wakes both bodies.
         * @param enable True to enable the limit, false to disable it. */
        void EnableOrDisableConeLimit(bool enable);

        /** @brief Returns whether the cone angular limit is currently active for this joint.
         * @returns True if the cone limit is enabled, false otherwise. */
        bool ConeLimitEnabled() const;

        /** @brief Sets the half-angle of the cone limit, which is the largest allowed angle between the axis of the
         * cone and the body. A change resets the accumulated impulse of the limit and wakes both bodies.
         * @param coneHalfAngle The new half-angle in radians, between 0 and π. */
        void SetConeLimitHalfAngle(f32 coneHalfAngle);

        /** @brief Returns the configured half-angle of the cone limit in radians.
         * @returns The cone limit half-angle in radians. */
        f32 GetConeLimitHalfAngle() const;

        /** @brief Computes the current angle between the cone axes of the two bodies. It works whether or not the cone
         * limit is enabled.
         * @returns The angle in radians, between 0 and π. */
        f32 GetConeHalfAngle() const;

        /** @brief Returns the force that the joint applied to body two to hold the bodies together. It is the
         * accumulated impulse divided by the duration of the step.
         * @param timestep The duration of the last simulation step. It must be greater than VE_K_MACHINE_EPSILON.
         * @returns The force in world space, in newtons. */
        glm::vec3 GetReactionForce(Timestep timestep) const override;

        /** @brief Returns the torque that the joint applied to body two. It is always zero, because a ball-and-socket
         * joint doesn't constrain the rotation.
         * @param timestep The duration of the last simulation step. It must be greater than VE_K_MACHINE_EPSILON.
         * @returns A zero vector. */
        glm::vec3 GetReactionTorque(Timestep timestep) const override;

    private:
        /** @brief Zeroes the accumulated cone limit impulse and wakes both bodies.
         * Called whenever the cone limit parameters change to ensure the solver starts from a clean state. */
        void resetLimits();
    };

} // namespace Vulkyrie
