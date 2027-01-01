module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.systems.slider_joint_solver_system;

import std;
import :internal.components.joint_component_store;
import :internal.components.rigid_body_component_store;
import :internal.components.slider_joint_component_store;
import :internal.components.transform_component_store;
import vulkyrie.core.time_step;
import vulkyrie.core.types;

namespace Vulkyrie {

    /** @brief Solves all enabled slider joints.
     *
     * A slider joint lets two bodies only move along a common axis, like a drawer. It has 2 translation constraints
     * along n1 and n2, which are orthogonal to the slider axis, and 3 rotation constraints, which keep the relative
     * orientation that the bodies had when the joint was created (q0).
     *
     * Two optional constraints act on the movement along the axis. The limits keep the translation between the lower
     * and the upper limit. The motor drives the movement to a given speed, with a limited force.
     *
     * Usage in every step:
     * 1. InitializeBeforeSolving() computes the data that stays the same during the step.
     * 2. WarmStart() applies the impulses of the previous step again, which makes the solver converge faster.
     * 3. SolveVelocityConstraint() is called several times. Each call corrects the velocities with impulses (sequential
     *    impulses).
     * 4. SolvePositionConstraint() is called several times. Each call moves the bodies to correct the remaining
     *    position error (non-linear Gauss-Seidel).
     *
     * The data of each joint is in the SliderJointComponentStore. */
    class SliderJointSolverSystem final {
    public:
        /** @brief Creates the solver. Everything that is passed in must outlive it.
         * @param rigidBodyStore The bodies that the joints connect.
         * @param transformStore The transforms of these bodies.
         * @param jointStore The bodies and settings of every joint.
         * @param sliderJointStore The solver data of the joints that this system solves.
         * @param enableWarmStartup The setting of the world for warm starting. If it is false, every step starts with
         * impulses of zero instead of those of the previous step. */
        explicit SliderJointSolverSystem(RigidBodyComponentStore &rigidBodyStore,
                                         TransformComponentStore &transformStore,
                                         JointComponentStore &jointStore,
                                         SliderJointComponentStore &sliderJointStore,
                                         bool &enableWarmStartup);

        VE_DELETE_MOVE_AND_COPY(SliderJointSolverSystem);

        ~SliderJointSolverSystem() = default;

        /** @brief Computes the data that stays the same during the step, for every enabled joint. Call it once per
         * step, before WarmStart().
         *
         * This is:
         * - The vectors from the centers of mass to the anchor points (r1 and r2), the vector between the anchor points
         *   (u), and the inverse inertia tensors in world space.
         * - The slider axis in world space, and the two vectors n1 and n2 that are orthogonal to it.
         * - The inverse mass matrices and the biases of the translation constraint and the rotation constraint.
         * - The inverse masses of the limits and the motor. They differ, because the motor doesn't rotate the bodies.
         * - Whether the current translation is beyond one of the limits. If this has changed, the accumulated impulse
         *   of the limit is reset.
         *
         * It also resets all accumulated impulses if warm starting is disabled.
         * @param biasFactor The Baumgarte factor (BETA / duration of the step). It is multiplied with the position
         * error to get the bias of the velocity constraints. */
        void InitializeBeforeSolving(f32 biasFactor);

        /** @brief Applies the impulses of the previous step again, so that the solver starts close to the solution and
         * needs fewer iterations. It does nothing if warm starting is disabled. Call it after InitializeBeforeSolving()
         * and before SolveVelocityConstraint(). */
        void WarmStart();

        /** @brief Performs one iteration of the velocity solver for all enabled joints. It solves the limits, the
         * motor, the rotation constraint and the translation constraint in this order. Each of them uses the velocities
         * that result from the one before (Gauss-Seidel).
         *
         * The impulse of a limit can't be negative, because a limit only acts in one direction. The impulse of the
         * motor is limited by maxMotorForce * timestep.
         * @param timestep The duration of the step. */
        void SolveVelocityConstraint(Timestep timestep);

        /** @brief Performs one iteration of the position solver for all enabled joints. It moves and rotates the bodies
         * so that the translation is within the limits, the anchor points are on the slider axis and the relative
         * orientation is the initial one. Joints with another position correction technique are skipped. */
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
        SliderJointComponentStore &_sliderJointStore;

        /** @brief Whether warm starting is enabled. This setting belongs to the world. */
        bool &_enableWarmStartup;
    };

} // namespace Vulkyrie
