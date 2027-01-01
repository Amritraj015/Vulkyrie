module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.world:internal.systems.constraint_solver_system;

import glm;
import :internal.components.ball_and_socket_joint_component_store;
import :internal.components.fixed_joint_component_store;
import :internal.components.hinge_joint_component_store;
import :internal.components.joint_component_store;
import :internal.components.rigid_body_component_store;
import :internal.components.slider_joint_component_store;
import :internal.components.transform_component_store;
import :internal.systems.ball_and_socket_joint_solver_system;
import :internal.systems.fixed_joint_solver_system;
import :internal.systems.hinge_joint_solver_system;
import :internal.systems.slider_joint_solver_system;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;

namespace Vulkyrie {

    /** @brief Solves all joints of the world.
     *
     * Each type of joint has a solver system of its own, and this system forwards every call to all of them:
     * - BallAndSocketJointSolverSystem
     * - FixedJointSolverSystem
     * - HingeJointSolverSystem
     * - SliderJointSolverSystem
     *
     * Usage in every step:
     * 1. Initialize() computes the data that stays the same during the step, and applies the impulses of the previous
     *    step again if warm starting is enabled.
     * 2. SolveVelocityConstraints() is called several times. Each call corrects the velocities with impulses.
     * 3. SolvePositionConstraints() is called several times. Each call moves the bodies to correct the remaining
     *    position error. */
    class ConstraintSolverSystem final {
    public:
        /** @brief Creates the solver and the solver systems of all joint types. Everything that is passed in must
         * outlive it.
         * @param rigidBodyStore The bodies that the joints connect.
         * @param transformStore The transforms of these bodies.
         * @param jointStore The bodies and settings of every joint.
         * @param ballAndSocketJointStore The solver data of the ball-and-socket joints.
         * @param fixedJointStore The solver data of the fixed joints.
         * @param hingeJointStore The solver data of the hinge joints.
         * @param sliderJointStore The solver data of the slider joints.
         * @param enableWarmStartup The setting of the world for warm starting. If it is false, every step starts with
         * impulses of zero instead of those of the previous step. */
        explicit ConstraintSolverSystem(RigidBodyComponentStore &rigidBodyStore,
                                        TransformComponentStore &transformStore,
                                        JointComponentStore &jointStore,
                                        BallAndSocketJointComponentStore &ballAndSocketJointStore,
                                        FixedJointComponentStore &fixedJointStore,
                                        HingeJointComponentStore &hingeJointStore,
                                        SliderJointComponentStore &sliderJointStore,
                                        bool &enableWarmStartup);

        VE_DELETE_MOVE_AND_COPY(ConstraintSolverSystem);

        ~ConstraintSolverSystem() = default;

        /** @brief Computes the current angle of a hinge joint around its axis, see
         * HingeJointSolverSystem::ComputeCurrentHingeAngle().
         * @param jointEntity The entity of the hinge joint.
         * @param bodyOneOrientation The current orientation of body one.
         * @param bodyTwoOrientation The current orientation of body two.
         * @returns The angle in radians. */
        [[nodiscard]] VE_INLINE f32 ComputeCurrentHingeAngle(Entity jointEntity, const glm::quat &bodyOneOrientation, const glm::quat &bodyTwoOrientation) {
            return _hingeJointSolverSystem.ComputeCurrentHingeAngle(jointEntity, bodyOneOrientation, bodyTwoOrientation);
        }

        /** @brief Prepares all enabled joints for the step, and applies the impulses of the previous step again if warm
         * starting is enabled. Call it once per step, before SolveVelocityConstraints().
         * @param timestep The duration of the step. */
        void Initialize(Timestep timestep);

        /** @brief Performs one iteration of the velocity solver for all enabled joints. More iterations make the result
         * more accurate.
         * @param timestep The duration of the step. It limits the impulse that a motor can apply. */
        void SolveVelocityConstraints(Timestep timestep);

        /** @brief Performs one iteration of the position solver for all enabled joints. More iterations make the result
         * more accurate. Joints with another position correction technique than non-linear Gauss-Seidel are skipped. */
        void SolvePositionConstraints();

    private:
        /** @brief The part of the position error that Baumgarte stabilization corrects in each step. All joint types
         * use the same value. */
        static constexpr f32 BETA = f32(0.2);

        /** @brief Solves the ball-and-socket joints. */
        BallAndSocketJointSolverSystem _ballAndSocketJointSolverSystem;

        /** @brief Solves the fixed joints. */
        FixedJointSolverSystem _fixedJointSolverSystem;

        /** @brief Solves the hinge joints. */
        HingeJointSolverSystem _hingeJointSolverSystem;

        /** @brief Solves the slider joints. */
        SliderJointSolverSystem _sliderJointSolverSystem;

        /** @brief Whether warm starting is enabled. This setting belongs to the world. */
        bool &_enableWarmStartup;
    };

} // namespace Vulkyrie
