module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.world:constraint.joint;

import glm;
import vulkyrie.core.time_step;
import vulkyrie.ecs.entity;
import vulkyrie.physics.types.joint_types;

export namespace Vulkyrie {

    class RigidBody;
    class PhysicsWorld;

    /** @brief The data for creating a joint, which all types of joints have in common. Each type derives a struct of
     * its own from it, such as HingeJointData. */
    struct JointData {
        /** @brief The first body. The data doesn't own it. */
        RigidBody *BodyOne;

        /** @brief The second body. The data doesn't own it. */
        RigidBody *BodyTwo;

        /** @brief The type of the joint. */
        JointType Type;

        /** @brief How the solver brings the bodies back together when the joint has drifted apart. */
        JointsPositionCorrectionTechnique PositionCorrectionTechnique;

        /** @brief Whether the two bodies can collide with each other. */
        bool CollisionEnabled;

        /** @brief Creates the data without bodies. They must be set before the joint is created.
         * @param jointType The type of the joint. */
        JointData(JointType jointType)
            : BodyOne(nullptr)
            , BodyTwo(nullptr)
            , Type(jointType)
            , PositionCorrectionTechnique(JointsPositionCorrectionTechnique::NonLinearGaussSeidel)
            , CollisionEnabled(true) {
        }

        /** @brief Creates the data with both bodies.
         * @param rigidBodyOne The first body. The data doesn't own it.
         * @param rigidBodyTwo The second body. The data doesn't own it.
         * @param constraintType The type of the joint. */
        JointData(RigidBody *rigidBodyOne, RigidBody *rigidBodyTwo, JointType constraintType)
            : BodyOne(rigidBodyOne)
            , BodyTwo(rigidBodyTwo)
            , Type(constraintType)
            , PositionCorrectionTechnique(JointsPositionCorrectionTechnique::NonLinearGaussSeidel)
            , CollisionEnabled(true) {
        }
    };

    /** @brief The base class of all joints. A joint connects two rigid bodies and restricts how they can move relative
     * to each other.
     *
     * The data of a joint is in the component stores of the PhysicsWorld. The Joint object itself only holds its entity
     * and a reference to the world, which it uses to find the data. */
    class Joint {
    public:
        /** @brief Creates the joint. Its data must already be in the component stores.
         * @param entity The entity of the joint.
         * @param physicsWorld The physics world that owns the joint. */
        Joint(Entity entity, PhysicsWorld &physicsWorld);

        VE_DELETE_MOVE_AND_COPY(Joint);

        /** @brief Virtual destructor for Joint. */
        virtual ~Joint() = default;

        /** @brief Returns the entity of the joint, which identifies it in the component stores.
         * @returns The entity of the joint. */
        [[nodiscard]] VE_INLINE Entity GetEntity() const {
            return _entity;
        }

        /** @brief Returns the first body.
         * @returns A pointer to the first body. The physics world owns it. */
        RigidBody *GetBodyOne() const;

        /** @brief Returns the second body.
         * @returns A pointer to the second body. The physics world owns it. */
        RigidBody *GetBodyTwo() const;

        /** @brief Returns the type of the joint.
         * @returns The type of the joint. */
        JointType GetJointType() const;

        /** @brief Checks whether the two bodies can collide with each other.
         * @returns True if they can collide, false otherwise. */
        bool CollisionEnabled() const;

        /** @brief Returns the force that the joint applied to body two to hold the bodies together. It is computed by
         * dividing the accumulated impulse by the duration of the step.
         * @param timestep The duration of the last simulation step. It must be greater than VE_K_MACHINE_EPSILON.
         * @returns The force in world space, in newtons. */
        virtual glm::vec3 GetReactionForce(Timestep timestep) const = 0;

        /** @brief Returns the torque that the joint applied to body two to hold the bodies together.
         * @param timestep The duration of the last simulation step. It must be greater than VE_K_MACHINE_EPSILON.
         * @returns The torque in world space, in newton meters. */
        virtual glm::vec3 GetReactionTorque(Timestep timestep) const = 0;

    protected:
        /** @brief The entity of the joint, which identifies it in the component stores. */
        Entity _entity;

        /** @brief The physics world that owns the joint. */
        PhysicsWorld &_physicsWorld;

        /** @brief Wakes both bodies. Call it after each change of the joint, because the solver doesn't process
         * sleeping bodies. */
        void awakeBodies() const;
    };

} // namespace Vulkyrie
