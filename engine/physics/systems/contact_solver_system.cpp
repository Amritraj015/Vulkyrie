module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.world;

import std;
import glm;
import vulkyrie.core.constants;
import vulkyrie.core.logger;
import vulkyrie.core.time_step;
import vulkyrie.core.types;
import vulkyrie.core.utilities;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.types.contact_manifold;
import vulkyrie.physics.types.contact_point;
import vulkyrie.physics.types.islands;
import vulkyrie.physics.types.material;

namespace Vulkyrie {

    ContactSolverSystem::ContactSolverSystem(BodyComponentStore &bodyStore,
                                             RigidBodyComponentStore &rigidBodyStore,
                                             ColliderComponentStore &colliderStore,
                                             Islands &islands,
                                             f32 &restitutionVelocityThreshold)
        : _restitutionVelocityThreshold(restitutionVelocityThreshold)
        , _islands(islands)
        , _allContactManifolds(nullptr)
        , _allContactPoints(nullptr)
        , _bodyStore(bodyStore)
        , _rigidBodyStore(rigidBodyStore)
        , _colliderStore(colliderStore)
        , _splitImpulseActive(true) {
    }

    void ContactSolverSystem::Initialize(std::vector<ContactManifold> *contactManifolds, std::vector<ContactPoint> *contactPoints) {
        _allContactManifolds = contactManifolds;
        _allContactPoints = contactPoints;

        // Clear the constraints of the previous step. The vectors keep their memory, so they only allocate if a step
        // has more contacts than all steps before it.
        _contactConstraints.clear();
        _contactPoints.clear();

        if (_allContactManifolds->empty() || _allContactPoints->empty()) {
            return;
        }

        _contactConstraints.reserve(_allContactManifolds->size());
        _contactPoints.reserve(_allContactPoints->size());

        // Create the constraints for each island.
        for (size_t i = 0; i < _islands.GetTotalIslands(); ++i) {
            if (_islands.TotalContactManifolds[i] > 0) {
                initializeForIsland(i);
            }
        }

        // Start with the impulses of the previous step.
        warmStart();
    }

    void ContactSolverSystem::StoreImpulses() {
        size_t contactPointIndex = 0;

        // Save the accumulated impulses in the contacts, so that the next step can start with them.
        for (size_t c = 0; c < _contactConstraints.size(); ++c) {
            ContactManifoldConstraint &constraint = _contactConstraints[c];
            ContactManifold *manifold = constraint.ExternalContactManifold;

            for (u8 i = 0; i < constraint.TotalContactPoints; ++i) {
                ContactPointConstraint &point = _contactPoints[contactPointIndex];
                point.ExternalPoint->SetPenetrationImpulse(point.PenetrationImpulse);

                contactPointIndex++;
            }

            manifold->FrictionImpulseOne = constraint.Friction1Impulse;
            manifold->FrictionImpulseTwo = constraint.Friction2Impulse;
            manifold->FrictionTwistImpulse = constraint.FrictionTwistImpulse;
            manifold->FrictionVectorOne = constraint.FrictionVector1;
            manifold->FrictionVectorTwo = constraint.FrictionVector2;
        }
    }

    void ContactSolverSystem::Solve(Timestep timestep) {
        size_t contactPointIndex = 0;

        const f32 beta = _splitImpulseActive ? BETA_SPLIT_IMPULSE : BETA;

        // Solve the penetration constraints of each manifold first, then its friction constraints.
        for (size_t c = 0; c < _contactConstraints.size(); c++) {
            ContactManifoldConstraint &cmc = _contactConstraints[c];

            const size_t rigidBody1Index = cmc.RigidBodyComponentIndexOfBody1;
            const size_t rigidBody2Index = cmc.RigidBodyComponentIndexOfBody2;

            // The sum of the penetration impulses limits the friction impulses of the manifold (Coulomb friction).
            f32 sumPenetrationImpulse = 0.0f;

            // Change copies of the velocities, and write them back when the whole manifold is solved. Each constraint
            // still sees the changes of the constraints before it, as Gauss-Seidel requires.
            glm::vec3 v1 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(rigidBody1Index);
            glm::vec3 w1 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(rigidBody1Index);
            glm::vec3 v2 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(rigidBody2Index);
            glm::vec3 w2 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(rigidBody2Index);

            // Do the same for the split velocities.
            glm::vec3 v1Split(0.0f);
            glm::vec3 w1Split(0.0f);
            glm::vec3 v2Split(0.0f);
            glm::vec3 w2Split(0.0f);

            if (_splitImpulseActive) {
                v1Split = _rigidBodyStore.GetSplitLinearVelocityAtIndex(rigidBody1Index);
                w1Split = _rigidBodyStore.GetSplitAngularVelocityAtIndex(rigidBody1Index);
                v2Split = _rigidBodyStore.GetSplitLinearVelocityAtIndex(rigidBody2Index);
                w2Split = _rigidBodyStore.GetSplitAngularVelocityAtIndex(rigidBody2Index);
            }

            for (u8 i = 0; i < cmc.TotalContactPoints; i++) {
                ContactPointConstraint &cpc = _contactPoints[contactPointIndex];

                // --------- Penetration constraint --------- //

                // Compute J * v, which is the relative velocity at the contact point along the contact normal.
                const glm::vec3 deltaV = v2 + glm::cross(w2, cpc.R2) - v1 - glm::cross(w1, cpc.R1);
                const f32 Jv = glm::dot(deltaV, cpc.Normal);

                // Baumgarte stabilization adds a velocity that corrects the penetration beyond SLOP.
                f32 biasPenetrationDepth = 0.0f;
                if (cpc.PenetrationDepth > SLOP) {
                    biasPenetrationDepth = -(beta / timestep.GetSeconds()) * std::max(f32(0.0), cpc.PenetrationDepth - SLOP);
                }
                const f32 b = biasPenetrationDepth + cpc.RestitutionBias;

                // Compute the impulse that is missing. If split impulses are active, they correct the penetration
                // below, so only the restitution is added here.
                f32 deltaLambda = _splitImpulseActive ? -(Jv + cpc.RestitutionBias) * cpc.InversePenetrationMass //
                                                      : -(Jv + b) * cpc.InversePenetrationMass;

                // The accumulated impulse can't become negative, because a contact can only push the bodies apart.
                // Apply only the part that was really added to it.
                const f32 lambdaTemp = cpc.PenetrationImpulse;
                cpc.PenetrationImpulse = std::max(cpc.PenetrationImpulse + deltaLambda, f32(0.0));
                deltaLambda = cpc.PenetrationImpulse - lambdaTemp;

                // Apply the impulse P = lambda * n to both bodies.
                const glm::vec3 linearImpulse = cpc.Normal * deltaLambda;
                v1 -= cmc.MassInverseOfBody1 * (linearImpulse * cmc.LinearLockAxisFactorOfBody1);
                w1 -= (cpc.i1TimesR1CrossN * cmc.AngularLockAxisFactorOfBody1) * deltaLambda;

                v2 += cmc.MassInverseOfBody2 * (linearImpulse * cmc.LinearLockAxisFactorOfBody2);
                w2 += (cpc.i2TimesR2CrossN * cmc.AngularLockAxisFactorOfBody2) * deltaLambda;

                sumPenetrationImpulse += cpc.PenetrationImpulse;

                // --------- Split impulse (position correction) --------- //

                if (_splitImpulseActive) {
                    // Solve the same constraint with the split velocities. This corrects the penetration without
                    // changing the real velocities of the bodies.
                    const glm::vec3 deltaVSplit = v2Split + glm::cross(w2Split, cpc.R2) - v1Split - glm::cross(w1Split, cpc.R1);
                    const f32 JvSplit = glm::dot(deltaVSplit, cpc.Normal);

                    f32 deltaLambdaSplit = -(JvSplit + biasPenetrationDepth) * cpc.InversePenetrationMass;

                    const f32 lambdaTempSplit = cpc.PenetrationSplitImpulse;
                    cpc.PenetrationSplitImpulse = std::max(cpc.PenetrationSplitImpulse + deltaLambdaSplit, f32(0.0));
                    deltaLambdaSplit = cpc.PenetrationSplitImpulse - lambdaTempSplit;

                    // Apply the impulse P = lambda * n to the split velocities of both bodies.
                    const glm::vec3 splitImpulse = cpc.Normal * deltaLambdaSplit;
                    v1Split -= cmc.MassInverseOfBody1 * (splitImpulse * cmc.LinearLockAxisFactorOfBody1);
                    w1Split -= (cpc.i1TimesR1CrossN * cmc.AngularLockAxisFactorOfBody1) * deltaLambdaSplit;

                    v2Split += cmc.MassInverseOfBody2 * (splitImpulse * cmc.LinearLockAxisFactorOfBody2);
                    w2Split += (cpc.i2TimesR2CrossN * cmc.AngularLockAxisFactorOfBody2) * deltaLambdaSplit;
                }

                contactPointIndex++;
            }

            // The penetration impulses limit all three friction impulses.
            const f32 frictionLimit = cmc.FrictionCoefficient * sumPenetrationImpulse;

            // ------ First friction constraint at the center of the contact manifold ------ //

            // Compute J * v, which is the relative velocity at the friction point along the first friction direction.
            glm::vec3 deltaV = v2 + glm::cross(w2, cmc.r2Friction) - v1 - glm::cross(w1, cmc.r1Friction);
            f32 Jv = glm::dot(deltaV, cmc.FrictionVector1);

            // Compute the impulse that is missing, and keep the accumulated impulse within the limit.
            f32 deltaLambda = -Jv * cmc.InverseFriction1Mass;
            f32 lambdaTemp = cmc.Friction1Impulse;
            cmc.Friction1Impulse = std::max(-frictionLimit, std::min(cmc.Friction1Impulse + deltaLambda, frictionLimit));
            deltaLambda = cmc.Friction1Impulse - lambdaTemp;

            // Compute the impulse P = J^T * lambda and apply it to both bodies.
            glm::vec3 angularImpulseBody1 = -cmc.r1CrossT1 * deltaLambda;
            glm::vec3 linearImpulseBody2 = cmc.FrictionVector1 * deltaLambda;
            glm::vec3 angularImpulseBody2 = cmc.r2CrossT1 * deltaLambda;

            v1 -= cmc.MassInverseOfBody1 * (linearImpulseBody2 * cmc.LinearLockAxisFactorOfBody1);
            w1 += cmc.AngularLockAxisFactorOfBody1 * (cmc.InverseInertiaTensorOfBody1 * angularImpulseBody1);

            v2 += cmc.MassInverseOfBody2 * (linearImpulseBody2 * cmc.LinearLockAxisFactorOfBody2);
            w2 += cmc.AngularLockAxisFactorOfBody2 * (cmc.InverseInertiaTensorOfBody2 * angularImpulseBody2);

            // ------ Second friction constraint at the center of the contact manifold ----- //

            // Compute J * v along the second friction direction. The first friction constraint has changed the
            // velocities.
            deltaV = v2 + glm::cross(w2, cmc.r2Friction) - v1 - glm::cross(w1, cmc.r1Friction);
            Jv = glm::dot(deltaV, cmc.FrictionVector2);

            deltaLambda = -Jv * cmc.InverseFriction2Mass;
            lambdaTemp = cmc.Friction2Impulse;
            cmc.Friction2Impulse = std::max(-frictionLimit, std::min(cmc.Friction2Impulse + deltaLambda, frictionLimit));
            deltaLambda = cmc.Friction2Impulse - lambdaTemp;

            // Compute the impulse P = J^T * lambda and apply it to both bodies.
            angularImpulseBody1 = -cmc.r1CrossT2 * deltaLambda;
            linearImpulseBody2 = cmc.FrictionVector2 * deltaLambda;
            angularImpulseBody2 = cmc.r2CrossT2 * deltaLambda;

            v1 -= cmc.MassInverseOfBody1 * (linearImpulseBody2 * cmc.LinearLockAxisFactorOfBody1);
            w1 += cmc.AngularLockAxisFactorOfBody1 * (cmc.InverseInertiaTensorOfBody1 * angularImpulseBody1);

            v2 += cmc.MassInverseOfBody2 * (linearImpulseBody2 * cmc.LinearLockAxisFactorOfBody2);
            w2 += cmc.AngularLockAxisFactorOfBody2 * (cmc.InverseInertiaTensorOfBody2 * angularImpulseBody2);

            // ------ Twist friction constraint at the center of the contact manifold ------ //

            // Compute J * v, which is the relative angular velocity around the contact normal.
            Jv = glm::dot(w2 - w1, cmc.Normal);

            deltaLambda = -Jv * cmc.InverseTwistFrictionMass;
            lambdaTemp = cmc.FrictionTwistImpulse;
            cmc.FrictionTwistImpulse = std::max(-frictionLimit, std::min(cmc.FrictionTwistImpulse + deltaLambda, frictionLimit));
            deltaLambda = cmc.FrictionTwistImpulse - lambdaTemp;

            // Apply the impulse P = lambda * n. It only changes the angular velocities.
            angularImpulseBody2 = cmc.Normal * deltaLambda;
            w1 -= cmc.AngularLockAxisFactorOfBody1 * (cmc.InverseInertiaTensorOfBody1 * angularImpulseBody2);
            w2 += cmc.AngularLockAxisFactorOfBody2 * (cmc.InverseInertiaTensorOfBody2 * angularImpulseBody2);

            // Write the velocities back to the store.
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(rigidBody1Index, v1);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(rigidBody1Index, w1);

            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(rigidBody2Index, v2);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(rigidBody2Index, w2);

            if (_splitImpulseActive) {
                _rigidBodyStore.SetSplitLinearVelocityAtIndex(rigidBody1Index, v1Split);
                _rigidBodyStore.SetSplitAngularVelocityAtIndex(rigidBody1Index, w1Split);

                _rigidBodyStore.SetSplitLinearVelocityAtIndex(rigidBody2Index, v2Split);
                _rigidBodyStore.SetSplitAngularVelocityAtIndex(rigidBody2Index, w2Split);
            }
        }
    }

    void ContactSolverSystem::Reset() {
        // The collision system owns the contacts and fills them again in the next step.
        if (nullptr != _allContactPoints) {
            _allContactPoints->clear();
        }

        if (nullptr != _allContactManifolds) {
            _allContactManifolds->clear();
        }
    }

    void ContactSolverSystem::initializeForIsland(size_t islandIndex) {
        VASSERT(_islands.TotalBodiesInIsland[islandIndex] > 0, "Total bodies in island at this index must be greater than 0.");
        VASSERT(_islands.TotalContactManifolds[islandIndex] > 0, "Total contact manifolds at this index must be greater than 0.");

        const size_t contactManifoldsIndex = _islands.ContactManifoldIndices[islandIndex];
        const size_t totalContactManifolds = _islands.TotalContactManifolds[islandIndex];

        // Create one friction constraint for each contact manifold, and one penetration constraint for each of its
        // contact points.
        for (size_t m = contactManifoldsIndex; m < contactManifoldsIndex + totalContactManifolds; m++) {
            ContactManifold &externalManifold = (*_allContactManifolds)[m];

            VASSERT(externalManifold.ContactPointCount > 0, "Contact point count must be greater than 0.");

            const size_t rigidBodyIndex1 = _rigidBodyStore.GetEntityIndex(externalManifold.BodyOneEntity);
            const size_t rigidBodyIndex2 = _rigidBodyStore.GetEntityIndex(externalManifold.BodyTwoEntity);

            const size_t collider1Index = _colliderStore.GetEntityIndex(externalManifold.ColliderOneEntity);
            const size_t collider2Index = _colliderStore.GetEntityIndex(externalManifold.ColliderTwoEntity);

            // The centers of mass of both bodies in world space.
            const glm::vec3 &x1 = _rigidBodyStore.GetWorldCenterOfMassAtIndex(rigidBodyIndex1);
            const glm::vec3 &x2 = _rigidBodyStore.GetWorldCenterOfMassAtIndex(rigidBodyIndex2);

            // The materials are the same for all contact points of the manifold, so compute the friction and the
            // restitution once.
            const Material &material1 = _colliderStore.GetMaterialAtIndex(collider1Index);
            const Material &material2 = _colliderStore.GetMaterialAtIndex(collider2Index);
            const f32 restitutionFactor = computeMixedRestitutionFactor(material1, material2);

            // Copy the properties of the bodies that all contact points of the manifold need.
            ContactManifoldConstraint &cmc = _contactConstraints.emplace_back();
            cmc.RigidBodyComponentIndexOfBody1 = rigidBodyIndex1;
            cmc.RigidBodyComponentIndexOfBody2 = rigidBodyIndex2;
            cmc.InverseInertiaTensorOfBody1 = _rigidBodyStore.GetInverseWorldInertiaTensorAtIndex(rigidBodyIndex1);
            cmc.InverseInertiaTensorOfBody2 = _rigidBodyStore.GetInverseWorldInertiaTensorAtIndex(rigidBodyIndex2);
            cmc.MassInverseOfBody1 = _rigidBodyStore.GetInverseMassAtIndex(rigidBodyIndex1);
            cmc.MassInverseOfBody2 = _rigidBodyStore.GetInverseMassAtIndex(rigidBodyIndex2);
            cmc.LinearLockAxisFactorOfBody1 = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(rigidBodyIndex1);
            cmc.LinearLockAxisFactorOfBody2 = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(rigidBodyIndex2);
            cmc.AngularLockAxisFactorOfBody1 = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(rigidBodyIndex1);
            cmc.AngularLockAxisFactorOfBody2 = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(rigidBodyIndex2);
            cmc.TotalContactPoints = externalManifold.ContactPointCount;
            cmc.FrictionCoefficient = computeMixedFrictionCoefficient(material1, material2);
            cmc.ExternalContactManifold = &externalManifold;

            // These are sums over all contact points. They become averages after the loop.
            cmc.Normal = glm::vec3(0.0f);
            cmc.FrictionPointBody1 = glm::vec3(0.0f);
            cmc.FrictionPointBody2 = glm::vec3(0.0f);

            // All inverse masses below start with this sum.
            const f32 inverseMassSum = cmc.MassInverseOfBody1 + cmc.MassInverseOfBody2;

            // The velocities at the beginning of the step decide how the bodies bounce, and in which direction they
            // slide.
            const glm::vec3 &v1 = _rigidBodyStore.GetLinearVelocityAtIndex(rigidBodyIndex1);
            const glm::vec3 &w1 = _rigidBodyStore.GetAngularVelocityAtIndex(rigidBodyIndex1);
            const glm::vec3 &v2 = _rigidBodyStore.GetLinearVelocityAtIndex(rigidBodyIndex2);
            const glm::vec3 &w2 = _rigidBodyStore.GetAngularVelocityAtIndex(rigidBodyIndex2);

            const TransformComponent &collider1LocalToWorldTransform = _colliderStore.GetLocalToWorldTransformAtIndex(collider1Index);
            const TransformComponent &collider2LocalToWorldTransform = _colliderStore.GetLocalToWorldTransformAtIndex(collider2Index);

            const size_t contactPointsStartIndex = externalManifold.ContactPointIndex;
            const size_t nbContactPoints = externalManifold.ContactPointCount;

            for (size_t c = contactPointsStartIndex; c < contactPointsStartIndex + nbContactPoints; c++) {
                ContactPoint &externalContact = (*_allContactPoints)[c];

                ContactPointConstraint &cpc = _contactPoints.emplace_back();
                cpc.ExternalPoint = &externalContact;
                cpc.Normal = externalContact.GetWorldSpaceContactNormal();

                // Convert the contact points to world space, and compute the vectors from the centers of mass to them.
                const glm::vec3 p1 = collider1LocalToWorldTransform * externalContact.GetLocalSpaceContactPointOnBodyOne();
                const glm::vec3 p2 = collider2LocalToWorldTransform * externalContact.GetLocalSpaceContactPointOnBodyTwo();
                cpc.R1 = p1 - x1;
                cpc.R2 = p2 - x2;

                cpc.PenetrationDepth = externalContact.GetPenetrationDepth();

                // Remember whether the point already existed in the previous step, then mark it as existing for the
                // next step.
                cpc.IsRestingContact = externalContact.IsRestingContact();
                externalContact.SetIsRestingContact(true);

                // Warm starting uses the impulse of the previous step.
                cpc.PenetrationImpulse = externalContact.GetPenetrationImpulse();
                cpc.PenetrationSplitImpulse = 0.0f;

                // Add up the contact points in world space. The friction acts at their average.
                cmc.FrictionPointBody1 += p1;
                cmc.FrictionPointBody2 += p2;

                // Compute the relative velocity at the contact point: deltaV = v2 + w2 x r2 - v1 - w1 x r1.
                const glm::vec3 deltaV = v2 + glm::cross(w2, cpc.R2) - v1 - glm::cross(w1, cpc.R1);

                // Compute I^-1 * (r x n) for both bodies, because every iteration needs it.
                const glm::vec3 r1CrossN = glm::cross(cpc.R1, cpc.Normal);
                const glm::vec3 r2CrossN = glm::cross(cpc.R2, cpc.Normal);
                cpc.i1TimesR1CrossN = cmc.InverseInertiaTensorOfBody1 * r1CrossN;
                cpc.i2TimesR2CrossN = cmc.InverseInertiaTensorOfBody2 * r2CrossN;

                // Compute the mass matrix of the penetration constraint: K = m1^-1 + m2^-1 + ((I1^-1 (r1 x n)) x r1) .
                // n + ((I2^-1 (r2 x n)) x r2) . n
                const f32 massPenetration = inverseMassSum                                                  //
                                            + glm::dot(glm::cross(cpc.i1TimesR1CrossN, cpc.R1), cpc.Normal) //
                                            + glm::dot(glm::cross(cpc.i2TimesR2CrossN, cpc.R2), cpc.Normal);
                cpc.InversePenetrationMass = massPenetration > f32(0.0) ? f32(1.0) / massPenetration : f32(0.0);

                // The restitution depends on the relative velocity at the beginning of the step, so it has to be
                // computed here and not in Solve(). Bodies that touch more slowly than the threshold don't bounce.
                cpc.RestitutionBias = f32(0.0);
                const f32 deltaVDotN = glm::dot(deltaV, cpc.Normal);
                if (deltaVDotN < -_restitutionVelocityThreshold) {
                    cpc.RestitutionBias = restitutionFactor * deltaVDotN;
                }

                cmc.Normal += cpc.Normal;
            }

            // The friction acts at the average of the contact points.
            cmc.FrictionPointBody1 /= static_cast<f32>(cmc.TotalContactPoints);
            cmc.FrictionPointBody2 /= static_cast<f32>(cmc.TotalContactPoints);
            cmc.r1Friction = cmc.FrictionPointBody1 - x1;
            cmc.r2Friction = cmc.FrictionPointBody2 - x2;

            // Warm starting needs the old friction directions to convert the old impulses to the new directions.
            cmc.OldFrictionVector1 = externalManifold.FrictionVectorOne;
            cmc.OldFrictionVector2 = externalManifold.FrictionVectorTwo;

            // Warm starting uses the friction impulses of the previous step.
            cmc.Friction1Impulse = externalManifold.FrictionImpulseOne;
            cmc.Friction2Impulse = externalManifold.FrictionImpulseTwo;
            cmc.FrictionTwistImpulse = externalManifold.FrictionTwistImpulse;

            // The friction constraints use the average normal of the manifold.
            cmc.Normal = glm::normalize(cmc.Normal);

            // Compute the relative velocity at the friction point, which tells the direction in which the bodies slide:
            // deltaVFrictionPoint = v2 + w2 x r2Friction - v1 - w1 x r1Friction.
            const glm::vec3 deltaVFrictionPoint = v2 + glm::cross(w2, cmc.r2Friction) - v1 - glm::cross(w1, cmc.r1Friction);
            computeFrictionVectors(deltaVFrictionPoint, cmc);

            // Compute the mass matrices of the friction constraints, with the same formula as for the penetration
            // constraint.
            cmc.r1CrossT1 = glm::cross(cmc.r1Friction, cmc.FrictionVector1);
            cmc.r1CrossT2 = glm::cross(cmc.r1Friction, cmc.FrictionVector2);
            cmc.r2CrossT1 = glm::cross(cmc.r2Friction, cmc.FrictionVector1);
            cmc.r2CrossT2 = glm::cross(cmc.r2Friction, cmc.FrictionVector2);

            const f32 friction1Mass = inverseMassSum +
                                      glm::dot(glm::cross(cmc.InverseInertiaTensorOfBody1 * cmc.r1CrossT1, cmc.r1Friction), cmc.FrictionVector1) +
                                      glm::dot(glm::cross(cmc.InverseInertiaTensorOfBody2 * cmc.r2CrossT1, cmc.r2Friction), cmc.FrictionVector1);

            const f32 friction2Mass = inverseMassSum +
                                      glm::dot(glm::cross(cmc.InverseInertiaTensorOfBody1 * cmc.r1CrossT2, cmc.r1Friction), cmc.FrictionVector2) +
                                      glm::dot(glm::cross(cmc.InverseInertiaTensorOfBody2 * cmc.r2CrossT2, cmc.r2Friction), cmc.FrictionVector2);

            const f32 frictionTwistMass = glm::dot(cmc.Normal, cmc.InverseInertiaTensorOfBody1 * cmc.Normal) //
                                          + glm::dot(cmc.Normal, cmc.InverseInertiaTensorOfBody2 * cmc.Normal);

            // A mass of zero means that neither of the bodies can move in this direction. Store zero as the inverse, so
            // that the solver applies no impulse.
            cmc.InverseFriction1Mass = friction1Mass > f32(0.0) ? f32(1.0) / friction1Mass : f32(0.0);
            cmc.InverseFriction2Mass = friction2Mass > f32(0.0) ? f32(1.0) / friction2Mass : f32(0.0);
            cmc.InverseTwistFrictionMass = frictionTwistMass > f32(0.0) ? f32(1.0) / frictionTwistMass : f32(0.0);
        }
    }

    void ContactSolverSystem::computeFrictionVectors(const glm::vec3 &deltaVelocity, ContactManifoldConstraint &contactManifold) const {
        VASSERT(glm::length2(contactManifold.Normal) > f32(0.0), "Contact Manifold Normal Length should be greater than 0.");

        // Compute the part of the relative velocity that is parallel to the contact surface.
        const f32 deltaVDotNormal = glm::dot(deltaVelocity, contactManifold.Normal);
        const glm::vec3 normalVelocity = deltaVDotNormal * contactManifold.Normal;
        const glm::vec3 tangentVelocity = deltaVelocity - normalVelocity;
        const f32 lengthTangentVelocity = glm::length(tangentVelocity);

        // If the bodies slide, use the direction of this velocity. Otherwise, any direction that is orthogonal to the
        // normal works.
        if (VE_K_MACHINE_EPSILON < lengthTangentVelocity) {
            contactManifold.FrictionVector1 = tangentVelocity / lengthTangentVelocity;
        } else {
            contactManifold.FrictionVector1 = GetOrthogonalUnitVector(contactManifold.Normal);
        }

        // The second direction is orthogonal to the first one and to the normal (t2 = n x t1).
        contactManifold.FrictionVector2 = glm::cross(contactManifold.Normal, contactManifold.FrictionVector1);
    }

    void ContactSolverSystem::warmStart() {
        size_t contactPointIndex = 0;

        for (size_t c = 0; c < _contactConstraints.size(); c++) {
            bool atLeastOneRestingContactPoint = false;
            ContactManifoldConstraint &cc = _contactConstraints[c];
            const size_t indexBody1 = cc.RigidBodyComponentIndexOfBody1;
            const size_t indexBody2 = cc.RigidBodyComponentIndexOfBody2;

            // Change copies of the velocities, and write them back when the whole manifold is done.
            glm::vec3 linearVelocity1 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(indexBody1);
            glm::vec3 angularVelocity1 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(indexBody1);
            glm::vec3 linearVelocity2 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(indexBody2);
            glm::vec3 angularVelocity2 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(indexBody2);

            for (u8 i = 0; i < cc.TotalContactPoints; i++) {
                ContactPointConstraint &cp = _contactPoints[contactPointIndex];

                if (cp.IsRestingContact) {
                    atLeastOneRestingContactPoint = true;

                    // Apply the penetration impulse P = lambda * n of the previous step again.
                    const glm::vec3 impulsePenetration = cp.Normal * cp.PenetrationImpulse;
                    linearVelocity1 -= cc.MassInverseOfBody1 * (impulsePenetration * cc.LinearLockAxisFactorOfBody1);
                    angularVelocity1 -= (cp.i1TimesR1CrossN * cc.AngularLockAxisFactorOfBody1) * cp.PenetrationImpulse;

                    linearVelocity2 += cc.MassInverseOfBody2 * (impulsePenetration * cc.LinearLockAxisFactorOfBody2);
                    angularVelocity2 += (cp.i2TimesR2CrossN * cc.AngularLockAxisFactorOfBody2) * cp.PenetrationImpulse;
                } else {
                    // The contact point is new, so it has no impulse yet.
                    cp.PenetrationImpulse = f32(0.0);
                }

                contactPointIndex++;
            }

            if (atLeastOneRestingContactPoint) {
                // Convert the old friction impulses to the new friction directions.
                const glm::vec3 oldFrictionImpulse = cc.Friction1Impulse * cc.OldFrictionVector1 + cc.Friction2Impulse * cc.OldFrictionVector2;
                cc.Friction1Impulse = glm::dot(oldFrictionImpulse, cc.FrictionVector1);
                cc.Friction2Impulse = glm::dot(oldFrictionImpulse, cc.FrictionVector2);

                // Apply the impulse of the first friction constraint.
                glm::vec3 angularImpulseBody1 = -cc.r1CrossT1 * cc.Friction1Impulse;
                glm::vec3 linearImpulseBody2 = cc.FrictionVector1 * cc.Friction1Impulse;
                glm::vec3 angularImpulseBody2 = cc.r2CrossT1 * cc.Friction1Impulse;

                linearVelocity1 -= cc.MassInverseOfBody1 * (linearImpulseBody2 * cc.LinearLockAxisFactorOfBody1);
                angularVelocity1 += cc.AngularLockAxisFactorOfBody1 * (cc.InverseInertiaTensorOfBody1 * angularImpulseBody1);

                linearVelocity2 += cc.MassInverseOfBody2 * (linearImpulseBody2 * cc.LinearLockAxisFactorOfBody2);
                angularVelocity2 += cc.AngularLockAxisFactorOfBody2 * (cc.InverseInertiaTensorOfBody2 * angularImpulseBody2);

                // Apply the impulse of the second friction constraint.
                angularImpulseBody1 = -cc.r1CrossT2 * cc.Friction2Impulse;
                linearImpulseBody2 = cc.FrictionVector2 * cc.Friction2Impulse;
                angularImpulseBody2 = cc.r2CrossT2 * cc.Friction2Impulse;

                linearVelocity1 -= cc.MassInverseOfBody1 * (linearImpulseBody2 * cc.LinearLockAxisFactorOfBody1);
                angularVelocity1 += cc.AngularLockAxisFactorOfBody1 * (cc.InverseInertiaTensorOfBody1 * angularImpulseBody1);

                linearVelocity2 += cc.MassInverseOfBody2 * (linearImpulseBody2 * cc.LinearLockAxisFactorOfBody2);
                angularVelocity2 += cc.AngularLockAxisFactorOfBody2 * (cc.InverseInertiaTensorOfBody2 * angularImpulseBody2);

                // Apply the impulse of the twist friction constraint.
                angularImpulseBody1 = -cc.Normal * cc.FrictionTwistImpulse;
                angularImpulseBody2 = cc.Normal * cc.FrictionTwistImpulse;

                angularVelocity1 += cc.AngularLockAxisFactorOfBody1 * (cc.InverseInertiaTensorOfBody1 * angularImpulseBody1);
                angularVelocity2 += cc.AngularLockAxisFactorOfBody2 * (cc.InverseInertiaTensorOfBody2 * angularImpulseBody2);

                _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(indexBody1, linearVelocity1);
                _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(indexBody1, angularVelocity1);

                _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(indexBody2, linearVelocity2);
                _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(indexBody2, angularVelocity2);
            } else {
                // All contact points of the manifold are new, so it has no friction impulses yet.
                cc.Friction1Impulse = f32(0.0);
                cc.Friction2Impulse = f32(0.0);
                cc.FrictionTwistImpulse = f32(0.0);
            }
        }
    }

} // namespace Vulkyrie
