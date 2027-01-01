module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.systems.hinge_joint_solver_system;

import std;
import glm;
import :internal.components.hinge_joint_component_store;
import :internal.components.joint_component_store;
import :internal.components.rigid_body_component_store;
import :internal.components.transform_component_store;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;

namespace Vulkyrie {

    /** @brief Solves all enabled hinge joints.
     *
     * A hinge joint lets two bodies only rotate around a common axis, like a door and its frame. It has 3 translation
     * constraints, which keep the anchor points at the same position, and 2 rotation constraints, which keep the hinge
     * axes of both bodies (a1 and a2) parallel.
     *
     * Two optional constraints act on the rotation around the axis. The limits keep the angle between the lower and the
     * upper limit. The motor drives the rotation to a given speed, with a limited torque.
     *
     * Usage in every step:
     * 1. InitializeBeforeSolving() computes the data that stays the same during the step.
     * 2. WarmStart() applies the impulses of the previous step again, which makes the solver converge faster.
     * 3. SolveVelocityConstraint() is called several times. Each call corrects the velocities with impulses (sequential
     *    impulses).
     * 4. SolvePositionConstraint() is called several times. Each call moves the bodies to correct the remaining
     *    position error (non-linear Gauss-Seidel).
     *
     * The data of each joint is in the HingeJointComponentStore. */
    class HingeJointSolverSystem final {
    public:
        /** @brief Creates the solver. Everything that is passed in must outlive it.
         * @param rigidBodyStore The bodies that the joints connect.
         * @param transformStore The transforms of these bodies.
         * @param jointStore The bodies and settings of every joint.
         * @param hingeJointStore The solver data of the joints that this system solves.
         * @param enableWarmStartup The setting of the world for warm starting. If it is false, every step starts with
         * impulses of zero instead of those of the previous step. */
        explicit HingeJointSolverSystem(RigidBodyComponentStore &rigidBodyStore,
                                        TransformComponentStore &transformStore,
                                        JointComponentStore &jointStore,
                                        HingeJointComponentStore &hingeJointStore,
                                        bool &enableWarmStartup);

        VE_DELETE_MOVE_AND_COPY(HingeJointSolverSystem);

        ~HingeJointSolverSystem() = default;

        /** @brief Computes the data that stays the same during the step, for every enabled joint. Call it once per
         * step, before WarmStart().
         *
         * This is:
         * - The vectors from the centers of mass to the anchor points (r1 and r2), and the inverse inertia tensors in
         *   world space.
         * - The hinge axis a1 in world space, and the two vectors b2 and c2 that the rotation constraint needs.
         * - The inverse mass matrices and the biases of the translation constraint and the rotation constraint.
         * - The inverse mass that the limits and the motor share, if one of them acts in this step.
         * - Whether the current angle is beyond one of the limits. If this has changed, the accumulated impulse of the
         *   limit is reset.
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
         * motor is limited by maxMotorTorque * timestep.
         * @param timestep The duration of the step. */
        void SolveVelocityConstraint(Timestep timestep);

        /** @brief Performs one iteration of the position solver for all enabled joints. It moves and rotates the bodies
         * so that the angle is within the limits, the hinge axes are parallel and the anchor points come together.
         * Joints with another position correction technique are skipped. */
        void SolvePositionConstraint();

        /** @brief Computes the current angle of a joint around its hinge axis. The angle is 0 for the relative
         * orientation that the bodies had when the joint was created.
         *
         * The same orientation has several angles that differ by a full turn. This function returns the one that is
         * closest to the limits, so that the error of a limit is as small as possible. It uses the hinge axis in world
         * space from the store, which must be up to date.
         * @param jointEntity The entity of the joint.
         * @param bodyOneOrientation The current orientation of body one.
         * @param bodyTwoOrientation The current orientation of body two.
         * @returns The angle in radians. */
        [[nodiscard]] VE_INLINE f32 ComputeCurrentHingeAngle(Entity jointEntity, const glm::quat &bodyOneOrientation, const glm::quat &bodyTwoOrientation) {
            return ComputeCurrentHingeAngleAtIndex(_hingeJointStore.GetEntityIndex(jointEntity), bodyOneOrientation, bodyTwoOrientation);
        }

        /** @brief Does the same as ComputeCurrentHingeAngle(), but takes the index of the joint. The solver uses it,
         * because it already knows the index.
         * @param jointComponentIndex The index of the joint in the hinge joint store.
         * @param bodyOneOrientation The current orientation of body one.
         * @param bodyTwoOrientation The current orientation of body two.
         * @returns The angle in radians. */
        f32 ComputeCurrentHingeAngleAtIndex(size_t jointComponentIndex, const glm::quat &bodyOneOrientation, const glm::quat &bodyTwoOrientation);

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
        HingeJointComponentStore &_hingeJointStore;

        /** @brief Whether warm starting is enabled. This setting belongs to the world. */
        bool &_enableWarmStartup;

        /** @brief A full turn in radians (2 * pi). */
        constexpr static f32 TWICE_PI = 2 * std::numbers::pi_v<f32>;

        /** @brief Converts an angle to the equivalent angle between -pi and pi.
         * @param angle The angle in radians.
         * @returns The equivalent angle between -pi and pi. */
        f32 computeNormalizedAngle(f32 angle) const;

        /** @brief Converts an angle to the equivalent angle that is closest to the limits, by adding or subtracting a
         * full turn if necessary. An angle within the limits isn't changed. If the upper limit isn't greater than the
         * lower one, no angle is changed.
         * @param inputAngle The angle in radians, between -pi and pi.
         * @param lowerLimitAngle The lower limit in radians.
         * @param upperLimitAngle The upper limit in radians.
         * @returns The equivalent angle, between -2 * pi and 2 * pi. */
        f32 computeCorrespondingAngleNearLimits(f32 inputAngle, f32 lowerLimitAngle, f32 upperLimitAngle) const;
    };

} // namespace Vulkyrie
