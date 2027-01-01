module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.world:internal.systems.dynamics_system;

import glm;
import :internal.components.collider_component_store;
import :internal.components.rigid_body_component_store;
import :internal.components.transform_component_store;
import vulkyrie.core.time_step;

namespace Vulkyrie {

    /** @brief Moves all enabled rigid bodies according to their forces and velocities.
     *
     * The functions are called in this order in every step:
     * 1. IntegrateVelocities() computes the new velocities from the forces, torques, gravity and damping.
     * 2. The contact solver and the joint solvers correct these velocities.
     * 3. IntegratePositions() computes the new positions and orientations from the corrected velocities.
     * 4. UpdateStates() copies the results to the bodies and colliders.
     * 5. ResetForcesAndTorques() clears the forces and torques for the next step.
     *
     * Until UpdateStates() is called, the results are in the "constrained" properties of the RigidBodyComponentStore.
     */
    class DynamicsSystem {
    public:
        /** @brief Creates the system. Everything that is passed in must outlive it.
         * @param colliderStore The colliders, which follow their bodies.
         * @param rigidBodyStore The bodies to move.
         * @param transformStore The transforms of these bodies.
         * @param enableGravity The setting of the world that enables gravity. It is read in every step.
         * @param gravity The gravity of the world. It is read in every step.
         */
        explicit DynamicsSystem(ColliderComponentStore &colliderStore,
                                RigidBodyComponentStore &rigidBodyStore,
                                TransformComponentStore &transformStore,
                                bool &enableGravity,
                                glm::vec3 &gravity);

        VE_DELETE_MOVE_AND_COPY(DynamicsSystem);

        /** @brief Default destructor for DynamicsSystem. */
        ~DynamicsSystem() = default;

        /** @brief Computes the new positions and orientations from the velocities, with semi-implicit Euler
         * integration:
         * - Position: p' = p + v * dt
         * - Orientation: q' = normalize(q + 0.5 * dt * ω_q * q), where ω_q is the quaternion (0, ω)
         *
         * The results are stored in the constrained positions and orientations. Call UpdateStates() to copy them to the
         * bodies.
         * @param timeStep The duration of the step.
         * @param isSplitImpulseActive Whether to add the split velocities. They move overlapping bodies apart without
         * changing their real velocities.
         */
        void IntegratePositions(Timestep timeStep, bool isSplitImpulseActive);

        /** @brief Computes the new velocities from the forces that act on the bodies, in this order:
         * 1. Forces and torques: v' = v + dt * (1/m) * lockFactor * F and ω' = ω + dt * lockFactor * I⁻¹ * τ
         * 2. Gravity, if it is enabled for the body: v' += dt * lockFactor * g
         * 3. Damping: v' *= 1 / (1 + c * dt), which is an approximation of e^(-c * dt) (Padé)
         *
         * The results are stored in the constrained velocities, which the solvers then correct. This function also sets
         * the split velocities to zero.
         * @param timeStep The duration of the step.
         */
        void IntegrateVelocities(Timestep timeStep);

        /** @brief Copies the results of the step to the bodies and colliders.
         * - The constrained velocities become the velocities of the body.
         * - The constrained position becomes its center of mass in world space.
         * - The constrained orientation becomes the rotation of its transform.
         * - The origin of the transform follows from them: origin = center of mass - rotation * local center of mass.
         *
         * It then computes the new transform from local space to world space for every enabled collider.
         */
        void UpdateStates();

        /** @brief Sets the forces and torques of all bodies to zero, including the disabled ones. Call it at the end of
         * a step, so that a force only acts for one step unless it is applied again.
         */
        void ResetForcesAndTorques();

        /** @brief Sets the split velocities of all enabled bodies to zero, so that the corrections of the previous step
         * aren't applied again. IntegrateVelocities() calls it.
         */
        void ResetSplitVelocities();

    private:
        /** @brief The colliders. UpdateStates() computes their transforms. */
        ColliderComponentStore &_colliderStore;

        /** @brief The bodies, with their velocities, masses, inertia tensors and constrained properties. */
        RigidBodyComponentStore &_rigidBodyStore;

        /** @brief The transforms of the bodies. */
        TransformComponentStore &_transformStore;

        /** @brief Whether gravity is enabled in the world. */
        bool &_enableGravity;

        /** @brief The gravity of the world in m/s². It acts on every body for which gravity is enabled. */
        glm::vec3 &_gravity;
    };

} // namespace Vulkyrie
