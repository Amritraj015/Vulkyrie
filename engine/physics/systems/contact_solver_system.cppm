module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.systems.contact_solver_system;

import std;
import glm;
import :internal.components.body_component_store;
import :internal.components.collider_component_store;
import :internal.components.rigid_body_component_store;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.physics.types.contact_manifold;
import vulkyrie.physics.types.contact_point;
import vulkyrie.physics.types.islands;
import vulkyrie.physics.types.material;

namespace Vulkyrie {

    /** @brief Solves all contacts of the world, so that bodies don't move into each other.
     *
     * Each contact point has one penetration constraint. Each contact manifold also has three friction constraints at
     * its center: two for sliding along the surface, and one for turning around the contact normal (twist). The
     * friction impulses are limited by the penetration impulses (Coulomb friction).
     *
     * Usage in every step:
     * 1. Initialize() creates the constraints from the contacts, and applies the impulses of the previous step again
     *    (warm starting).
     * 2. Solve() is called several times. Each call corrects the velocities with impulses.
     * 3. StoreImpulses() saves the impulses in the contacts for the next step.
     * 4. Reset() lets go of the contacts.
     *
     * There are two ways to correct the remaining penetration. Split impulses use separate velocities that only move
     * the bodies apart. Baumgarte stabilization adds the correction to the real velocities instead. See
     * SetSplitImpulseActive(). */
    class ContactSolverSystem {
        /** @brief The penetration constraint of a contact point. */
        struct ContactPointConstraint {
            /** @brief The contact normal in world space. */
            glm::vec3 Normal;

            /** @brief The vector from the center of mass of body one to the contact point, in world space. */
            glm::vec3 R1;

            /** @brief The vector from the center of mass of body two to the contact point, in world space. */
            glm::vec3 R2;

            /** @brief The contact point that this constraint was created from. StoreImpulses() saves the accumulated
             * impulse there. */
            ContactPoint *ExternalPoint;

            /** @brief The penetration depth at the beginning of the step. */
            f32 PenetrationDepth;

            /** @brief The velocity that the bodies need for a bounce, computed from their relative velocity at the
             * beginning of the step. */
            f32 RestitutionBias;

            /** @brief The accumulated impulse along the contact normal. It is never negative. */
            f32 PenetrationImpulse;

            /** @brief The accumulated split impulse, which corrects the position. It is never negative. */
            f32 PenetrationSplitImpulse;

            /** @brief The inverse mass matrix 1/K of the penetration constraint. It is 0 if neither of the bodies can
             * move. */
            f32 InversePenetrationMass;

            /** @brief I1^-1 * (R1 x N), which every iteration needs for the angular velocity of body one. */
            glm::vec3 i1TimesR1CrossN;

            /** @brief I2^-1 * (R2 x N), which every iteration needs for the angular velocity of body two. */
            glm::vec3 i2TimesR2CrossN;

            /** @brief Whether the contact point already existed in the previous step. Warm starting only uses the
             * impulses of these points. */
            bool IsRestingContact;
        };

        /** @brief The friction constraints of a contact manifold, and the properties of the two bodies that all of its
         * contact points need. */
        struct ContactManifoldConstraint {
            /** @brief The inverse inertia tensor of body one in world space. */
            glm::mat3 InverseInertiaTensorOfBody1;

            /** @brief The inverse inertia tensor of body two in world space. */
            glm::mat3 InverseInertiaTensorOfBody2;

            /** @brief The linear lock factor of body one. Each axis is 1 if the body can move along it, and 0 if it is
             * locked. */
            glm::vec3 LinearLockAxisFactorOfBody1;

            /** @brief The linear lock factor of body two. Each axis is 1 if the body can move along it, and 0 if it is
             * locked. */
            glm::vec3 LinearLockAxisFactorOfBody2;

            /** @brief The angular lock factor of body one. Each axis is 1 if the body can rotate around it, and 0 if it
             * is locked. */
            glm::vec3 AngularLockAxisFactorOfBody1;

            /** @brief The angular lock factor of body two. Each axis is 1 if the body can rotate around it, and 0 if it
             * is locked. */
            glm::vec3 AngularLockAxisFactorOfBody2;

            /** @brief The contact manifold that this constraint was created from. StoreImpulses() saves the friction
             * impulses there. */
            ContactManifold *ExternalContactManifold;

            /** @brief The index of body one in the RigidBodyComponentStore. */
            size_t RigidBodyComponentIndexOfBody1;

            /** @brief The index of body two in the RigidBodyComponentStore. */
            size_t RigidBodyComponentIndexOfBody2;

            /** @brief The inverse mass of body one. */
            f32 MassInverseOfBody1;

            /** @brief The inverse mass of body two. */
            f32 MassInverseOfBody2;

            /** @brief The friction coefficient that results from the materials of both colliders. */
            f32 FrictionCoefficient;

            // ---- Data of the friction constraints applied at the center of the manifold. ---- //

            /** @brief The normalized average of the contact normals of the manifold. */
            glm::vec3 Normal;

            /** @brief The average of the contact points on body one, in world space. The friction acts at this point.
             */
            glm::vec3 FrictionPointBody1;

            /** @brief The average of the contact points on body two, in world space. The friction acts at this point.
             */
            glm::vec3 FrictionPointBody2;

            /** @brief The vector from the center of mass of body one to its friction point, in world space. */
            glm::vec3 r1Friction;

            /** @brief The vector from the center of mass of body two to its friction point, in world space. */
            glm::vec3 r2Friction;

            /** @brief r1Friction x FrictionVector1. */
            glm::vec3 r1CrossT1;

            /** @brief r1Friction x FrictionVector2. */
            glm::vec3 r1CrossT2;

            /** @brief r2Friction x FrictionVector1. */
            glm::vec3 r2CrossT1;

            /** @brief r2Friction x FrictionVector2. */
            glm::vec3 r2CrossT2;

            /** @brief The first friction direction. It is the direction in which the bodies slide, if they do. */
            glm::vec3 FrictionVector1;

            /** @brief The second friction direction. Both directions and the normal are orthogonal to each other. */
            glm::vec3 FrictionVector2;

            /** @brief The first friction direction of the previous step. Warm starting needs it to convert the old
             * impulses to the new directions. */
            glm::vec3 OldFrictionVector1;

            /** @brief The second friction direction of the previous step. Warm starting needs it to convert the old
             * impulses to the new directions. */
            glm::vec3 OldFrictionVector2;

            /** @brief The inverse mass matrix 1/K of the first friction constraint. It is 0 if neither of the bodies
             * can move. */
            f32 InverseFriction1Mass;

            /** @brief The inverse mass matrix 1/K of the second friction constraint. It is 0 if neither of the bodies
             * can move. */
            f32 InverseFriction2Mass;

            /** @brief The inverse mass matrix 1/K of the twist friction constraint. It is 0 if neither of the bodies
             * can rotate. */
            f32 InverseTwistFrictionMass;

            /** @brief The accumulated impulse along the first friction direction. */
            f32 Friction1Impulse;

            /** @brief The accumulated impulse along the second friction direction. */
            f32 Friction2Impulse;

            /** @brief The accumulated impulse of the twist friction around the contact normal. */
            f32 FrictionTwistImpulse;

            /** @brief The number of contact points in the manifold. */
            u8 TotalContactPoints;
        };

    public:
        /** @brief Creates the solver. Everything that is passed in must outlive it.
         * @param bodyStore The bodies. It tells which of them have simulation colliders.
         * @param rigidBodyStore The velocities and masses of the bodies.
         * @param colliderStore The colliders, which have the materials.
         * @param islands The islands of the world. They contain the contact manifolds to solve.
         * @param restitutionVelocityThreshold The setting of the world for the smallest impact velocity that makes a
         * body bounce. */
        explicit ContactSolverSystem(BodyComponentStore &bodyStore,
                                     RigidBodyComponentStore &rigidBodyStore,
                                     ColliderComponentStore &colliderStore,
                                     Islands &islands,
                                     f32 &restitutionVelocityThreshold);

        VE_DELETE_MOVE_AND_COPY(ContactSolverSystem);

        ~ContactSolverSystem() = default;

        /** @brief Checks how the remaining penetration is corrected.
         * @returns True if split impulses are used, false if Baumgarte stabilization is used. */
        [[nodiscard]] VE_INLINE bool IsSplitImpulseActive() const {
            return _splitImpulseActive;
        }

        /** @brief Sets how the remaining penetration is corrected.
         * @param active True to use split impulses, false to use Baumgarte stabilization. */
        VE_INLINE void SetSplitImpulseActiveFlag(bool active) {
            _splitImpulseActive = active;
        }

        /** @brief Creates the constraints for the contacts of all islands, and applies the impulses of the previous
         * step again. Call it once per step, before Solve().
         * @param contactManifolds The contact manifolds of this step. They must stay alive and unchanged until Reset()
         * is called.
         * @param contactPoints The contact points of this step. They must stay alive and unchanged until Reset() is
         * called. */
        void Initialize(std::vector<ContactManifold> *contactManifolds, std::vector<ContactPoint> *contactPoints);

        /** @brief Saves the accumulated impulses and the friction directions in the contacts, so that the next step can
         * start with them. Call it after the last call to Solve(). */
        void StoreImpulses();

        /** @brief Performs one iteration of the velocity solver for all contacts. For each manifold, it solves the
         * penetration constraints of the contact points first, then the three friction constraints. More iterations
         * make the result more accurate.
         * @param timestep The duration of the step. Baumgarte stabilization needs it. */
        void Solve(Timestep timestep);

        /** @brief Lets go of the contacts of this step. The collision system owns them and fills them again in the next
         * step. */
        void Reset();

    private:
        /** @brief The part of the penetration that Baumgarte stabilization corrects in each step. */
        static constexpr f32 BETA = f32(0.2);

        /** @brief The part of the penetration that split impulses correct in each step. */
        static constexpr f32 BETA_SPLIT_IMPULSE = f32(0.2);

        /** @brief The penetration depth that isn't corrected. Without it, resting bodies would lose contact and jitter.
         */
        static constexpr f32 SLOP = f32(0.01);

        /** @brief The friction constraints of this step, one for each contact manifold. */
        std::vector<ContactManifoldConstraint> _contactConstraints;

        /** @brief The penetration constraints of this step, one for each contact point. The points of a manifold are
         * next to each other, in the same order as the manifolds in _contactConstraints. */
        std::vector<ContactPointConstraint> _contactPoints;

        /** @brief The smallest impact velocity that makes a body bounce. This setting belongs to the world. */
        f32 &_restitutionVelocityThreshold;

        /** @brief The islands of the world. */
        Islands &_islands;

        /** @brief The contact manifolds of this step. The collision system owns them. */
        std::vector<ContactManifold> *_allContactManifolds;

        /** @brief The contact points of this step. The collision system owns them. */
        std::vector<ContactPoint> *_allContactPoints;

        /** @brief The bodies. It tells which of them have simulation colliders. */
        BodyComponentStore &_bodyStore;

        /** @brief The velocities and masses of the bodies. */
        RigidBodyComponentStore &_rigidBodyStore;

        /** @brief The colliders, which have the materials. */
        ColliderComponentStore &_colliderStore;

        /** @brief Whether split impulses correct the remaining penetration. If it is false, Baumgarte stabilization
         * does. */
        bool _splitImpulseActive;

        /** @brief Computes the restitution between two materials, which is the larger one of the two restitution
         * coefficients.
         * @param material1 The material of the first collider.
         * @param material2 The material of the second collider.
         * @returns The restitution coefficient of the contact. */
        [[nodiscard]] VE_INLINE f32 computeMixedRestitutionFactor(const Material &material1, const Material &material2) const {
            const f32 restitution1 = material1.GetRestitutionCoefficient();
            const f32 restitution2 = material2.GetRestitutionCoefficient();

            return (restitution1 > restitution2) ? restitution1 : restitution2;
        }

        /** @brief Computes the friction between two materials, which is the geometric mean of the two friction
         * coefficients.
         * @param material1 The material of the first collider.
         * @param material2 The material of the second collider.
         * @returns The friction coefficient of the contact. */
        [[nodiscard]] VE_INLINE f32 computeMixedFrictionCoefficient(const Material &material1, const Material &material2) const {
            // The materials store the square roots, so their product is the geometric mean.
            return material1.GetFrictionCoefficientSquareRoot() * material2.GetFrictionCoefficientSquareRoot();
        }

        /** @brief Creates the constraints for all contact manifolds of an island. It computes everything that stays the
         * same during the step, such as the inverse masses and the friction directions.
         * @param islandIndex The index of the island. */
        void initializeForIsland(size_t islandIndex);

        /** @brief Computes the two friction directions of a manifold. The first one is the direction in which the
         * bodies slide, so that the first friction constraint acts directly against it. If they don't slide, it is any
         * direction that is orthogonal to the normal. The second one is orthogonal to the first one and to the normal.
         * @param deltaVelocity The relative velocity of the two bodies at the friction point.
         * @param contactManifold The constraint whose FrictionVector1 and FrictionVector2 are set. */
        void computeFrictionVectors(const glm::vec3 &deltaVelocity, ContactManifoldConstraint &contactManifold) const;

        /** @brief Applies the impulses of the previous step again, so that the solver starts close to the solution. New
         * contact points start with an impulse of zero. The old friction impulses are converted to the new friction
         * directions. Initialize() calls it. */
        void warmStart();
    };

} // namespace Vulkyrie
