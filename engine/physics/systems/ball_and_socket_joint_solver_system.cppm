module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.systems.ball_and_socket_joint_solver_system;

import std;
import glm;
import :internal.components.ball_and_socket_joint_component_store;
import :internal.components.joint_component_store;
import :internal.components.rigid_body_component_store;
import :internal.components.transform_component_store;
import vulkyrie.core.types;

namespace Vulkyrie {

    /** @brief Solves all enabled ball-and-socket joints.
     *
     * A ball-and-socket joint keeps the anchor points of two bodies at the same position, which needs 3 translation
     * constraints. The bodies can rotate freely, unless the optional cone limit restricts the angle between them.
     *
     * Usage in every step:
     * 1. InitializeBeforeSolving() computes the data that stays the same during the step.
     * 2. WarmStart() applies the impulses of the previous step again, which makes the solver converge faster.
     * 3. SolveVelocityConstraint() is called several times. Each call corrects the velocities with impulses (sequential
     *    impulses).
     * 4. SolvePositionConstraint() is called several times. Each call moves the bodies to correct the remaining
     *    position error (non-linear Gauss-Seidel).
     *
     * The data of each joint is in the BallAndSocketJointComponentStore. */
    class BallAndSocketJointSolverSystem final {
    public:
        /** @brief Creates the solver. Everything that is passed in must outlive it.
         * @param rigidBodyStore The bodies that the joints connect.
         * @param transformStore The transforms of these bodies.
         * @param jointStore The bodies and settings of every joint.
         * @param ballAndSocketJointStore The solver data of the joints that this system solves.
         * @param enableWarmStartup The setting of the world for warm starting. If it is false, every step starts with
         * impulses of zero instead of those of the previous step. */
        explicit BallAndSocketJointSolverSystem(RigidBodyComponentStore &rigidBodyStore,
                                                TransformComponentStore &transformStore,
                                                JointComponentStore &jointStore,
                                                BallAndSocketJointComponentStore &ballAndSocketJointStore,
                                                bool &enableWarmStartup);

        VE_DELETE_MOVE_AND_COPY(BallAndSocketJointSolverSystem);

        ~BallAndSocketJointSolverSystem() = default;

        /** @brief Computes the angle between the cone axes of two bodies.
         *
         * The dot product of two unit vectors can be slightly outside of [-1, 1] because of rounding, for example if
         * they are almost parallel. It is therefore clamped, because std::acos() would return NaN.
         * @param coneLimitWorldAxisBodyOne The normalized cone axis of body one in world space.
         * @param coneLimitWorldAxisBodyTwo The normalized cone axis of body two in world space.
         * @returns The angle in radians. */
        [[nodiscard]] VE_INLINE static f32 ComputeCurrentConeHalfAngle(glm::vec3 coneLimitWorldAxisBodyOne, glm::vec3 coneLimitWorldAxisBodyTwo) {
            return std::acos(std::clamp(glm::dot(coneLimitWorldAxisBodyOne, coneLimitWorldAxisBodyTwo), f32(-1.0), f32(1.0)));
        }

        /** @brief Computes the data that stays the same during the step, for every enabled joint. Call it once per
         * step, before WarmStart().
         *
         * This is:
         * - The vectors from the centers of mass to the anchor points (r1 and r2), and the inverse inertia tensors in
         *   world space.
         * - The inverse mass matrix and the bias of the translation constraint.
         * - The axis, inverse mass, bias and state of the cone limit, if it is enabled.
         *
         * It also resets the accumulated impulses if warm starting is disabled.
         * @param biasFactor The Baumgarte factor (BETA / duration of the step). It is multiplied with the position
         * error to get the bias of the velocity constraints. */
        void InitializeBeforeSolving(f32 biasFactor);

        /** @brief Applies the impulses of the previous step again, so that the solver starts close to the solution and
         * needs fewer iterations. It does nothing if warm starting is disabled. Call it after InitializeBeforeSolving()
         * and before SolveVelocityConstraint(). */
        void WarmStart();

        /** @brief Performs one iteration of the velocity solver for all enabled joints. It solves the cone limit first
         * if it is enabled and exceeded, then the translation constraint. */
        void SolveVelocityConstraint();

        /** @brief Performs one iteration of the position solver for all enabled joints. It moves and rotates the bodies
         * so that the anchor points come together and the cone limit isn't exceeded. Joints with another position
         * correction technique are skipped. */
        void SolvePositionConstraint();

    private:
        /** @brief The indices of a joint's components in the other stores. */
        struct JointIndices {
            size_t JointIndex;
            size_t BodyOneIndex;
            size_t BodyTwoIndex;
        };

        /** @brief The component indices of every enabled joint, in the same order as in the joint store.
         * InitializeBeforeSolving() looks them up once per step, so that the solver iterations don't have to. They are
         * only valid during this step. */
        std::vector<JointIndices> _jointIndices;

        /** @brief The bodies that the joints connect. */
        RigidBodyComponentStore &_rigidBodyStore;

        /** @brief The transforms of the bodies. */
        TransformComponentStore &_transformStore;

        /** @brief The bodies and settings of every joint. */
        JointComponentStore &_jointStore;

        /** @brief The solver data of the joints that this system solves. */
        BallAndSocketJointComponentStore &_basStore;

        /** @brief Whether warm starting is enabled. This setting belongs to the world. */
        bool &_enableWarmStartup;
    };

} // namespace Vulkyrie
