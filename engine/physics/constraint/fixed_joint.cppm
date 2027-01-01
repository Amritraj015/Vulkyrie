module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.world:constraint.fixed_joint;

import glm;
import :constraint.joint;
import vulkyrie.core.time_step;
import vulkyrie.ecs.entity;
import vulkyrie.physics.types.joint_types;

export namespace Vulkyrie {

    /** @brief The data for creating a fixed joint. There are two constructors:
     * - With one anchor point in world space. The joint converts it to the local space of both bodies when it is
     *   created.
     * - With one anchor point in the local space of each body. Use this one if the bodies aren't at their final
     *   positions yet. */
    struct FixedJointData final : public JointData {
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
         * @param anchorPointInWorldSpace The anchor point that both bodies share, in world space. */
        FixedJointData(RigidBody *rigidBodyOne, RigidBody *rigidBodyTwo, const glm::vec3 &anchorPointInWorldSpace)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Fixed)
            , AnchorPointInWorldSpace(anchorPointInWorldSpace)
            , IsUsingLocalSpaceAnchors(false) {
        }

        /** @brief Creates the data from one anchor point in the local space of each body.
         * @param rigidBodyOne The first body. The data doesn't own it.
         * @param rigidBodyTwo The second body. The data doesn't own it.
         * @param anchorPointInBodyOneLocalSpace The anchor point in the local space of the first body.
         * @param anchorPointInBodyTwoLocalSpace The anchor point in the local space of the second body. */
        FixedJointData(RigidBody *rigidBodyOne,
                       RigidBody *rigidBodyTwo,
                       const glm::vec3 &anchorPointInBodyOneLocalSpace,
                       const glm::vec3 &anchorPointInBodyTwoLocalSpace)
            : JointData(rigidBodyOne, rigidBodyTwo, JointType::Fixed)
            , AnchorPointInBodyOneLocalSpace(anchorPointInBodyOneLocalSpace)
            , AnchorPointInBodyTwoLocalSpace(anchorPointInBodyTwoLocalSpace)
            , IsUsingLocalSpaceAnchors(true) {
        }
    };

    /** @brief A joint that allows no relative movement between two bodies, as if they were one rigid object.
     *
     * It removes all six degrees of freedom, with one constraint for the translation and one for the rotation. The
     * relative orientation of the bodies when the joint is created is the one that the rotation constraint preserves.
     *
     * The data for the solver, such as the impulses, is in the FixedJointComponentStore of the PhysicsWorld. */
    class FixedJoint final : public Joint {
    public:
        /** @brief Creates the joint and stores the current relative orientation of the two bodies. An anchor point in
         * world space is converted to the local space of both bodies, using their current transforms.
         * @param entity The entity of the joint.
         * @param world The physics world that owns the joint.
         * @param jointData The two bodies and the anchor points. */
        FixedJoint(Entity entity, PhysicsWorld &world, const FixedJointData &jointData);

        VE_DELETE_MOVE_AND_COPY(FixedJoint);

        /** @brief Destructor for FixedJoint. */
        ~FixedJoint() override = default;

        /** @brief Returns the force that the joint applied to body two to prevent a relative translation. It is the
         * accumulated impulse of the translation constraint divided by the duration of the step.
         * @param timestep The duration of the last simulation step. It must be greater than VE_K_MACHINE_EPSILON.
         * @returns The force in world space, in newtons. */
        glm::vec3 GetReactionForce(Timestep timestep) const override;

        /** @brief Returns the torque that the joint applied to body two to prevent a relative rotation. It is the
         * accumulated impulse of the rotation constraint divided by the duration of the step.
         * @param timestep The duration of the last simulation step. It must be greater than VE_K_MACHINE_EPSILON.
         * @returns The torque in world space, in newton meters. */
        glm::vec3 GetReactionTorque(Timestep timestep) const override;
    };

} // namespace Vulkyrie
