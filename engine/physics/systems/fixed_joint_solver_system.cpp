module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.world;

import std;
import glm;
import vulkyrie.core.constants;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.utilities;
import vulkyrie.ecs.entity;
import vulkyrie.physics.types.body_type;
import vulkyrie.physics.types.joint_types;

namespace Vulkyrie {

    FixedJointSolverSystem::FixedJointSolverSystem(RigidBodyComponentStore &rigidBodyStore,
                                                   TransformComponentStore &transformStore,
                                                   JointComponentStore &jointStore,
                                                   FixedJointComponentStore &fixedJointStore,
                                                   bool &enableWarmStartup)
        : _rigidBodyStore(rigidBodyStore)
        , _transformStore(transformStore)
        , _jointStore(jointStore)
        , _fixedJointStore(fixedJointStore)
        , _enableWarmStartup(enableWarmStartup) {
    }

    void FixedJointSolverSystem::InitializeBeforeSolving(f32 biasFactor) {
        // Compute everything that stays the same in all iterations of the velocity solver.
        const size_t activeJointCount = _fixedJointStore.GetActiveComponentCount();
        _jointIndices.resize(activeJointCount);

        for (size_t i = 0; i < activeJointCount; ++i) {
            const Entity jointEntity = _fixedJointStore.GetEntityAtIndex(i);
            const size_t jointIndex = _jointStore.GetEntityIndex(jointEntity);

            const Entity bodyOneEntity = _jointStore.GetBodyOneEntityAtIndex(jointIndex);
            const Entity bodyTwoEntity = _jointStore.GetBodyTwoEntityAtIndex(jointIndex);

            const size_t bodyOneIndex = _rigidBodyStore.GetEntityIndex(bodyOneEntity);
            const size_t bodyTwoIndex = _rigidBodyStore.GetEntityIndex(bodyTwoEntity);

            VASSERT(!_rigidBodyStore.EntityDisabled(bodyOneEntity) || !_rigidBodyStore.EntityDisabled(bodyTwoEntity), "Both bodies must be active.");

            // Look up the indices once per step, because the solver needs them in every iteration.
            _jointIndices[i] = { jointIndex, bodyOneIndex, bodyTwoIndex };

            const bool baumgartePositionCorrection =
                JointsPositionCorrectionTechnique::BaumgarteJoints == _jointStore.GetJointsPositionCorrectionTechniqueAtIndex(jointIndex);

            // Compute the inverse inertia tensors in world space once per step. The mass matrices below need them.
            const glm::mat3 &invI1 = _rigidBodyStore.GetInverseWorldInertiaTensorAtIndex(bodyOneIndex);
            const glm::mat3 &invI2 = _rigidBodyStore.GetInverseWorldInertiaTensorAtIndex(bodyTwoIndex);
            _fixedJointStore.SetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i, invI1);
            _fixedJointStore.SetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i, invI2);

            const glm::quat &q1 = _transformStore.GetTransform(bodyOneEntity).Rotation;
            const glm::quat &q2 = _transformStore.GetTransform(bodyTwoEntity).Rotation;

            const glm::vec3 &localAnchorPointBodyOne = _fixedJointStore.GetLocalSpaceAnchorPointOnBodyOneAtIndex(i);
            const glm::vec3 &localAnchorPointBodyTwo = _fixedJointStore.GetLocalSpaceAnchorPointOnBodyTwoAtIndex(i);

            const glm::vec3 &localCenterOfMassBodyOne = _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyOneIndex);
            const glm::vec3 &localCenterOfMassBodyTwo = _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyTwoIndex);

            // Compute the vectors from the centers of mass to the anchor points in world space.
            const glm::vec3 r1 = q1 * (localAnchorPointBodyOne - localCenterOfMassBodyOne);
            const glm::vec3 r2 = q2 * (localAnchorPointBodyTwo - localCenterOfMassBodyTwo);

            _fixedJointStore.SetR1WorldAtIndex(i, r1);
            _fixedJointStore.SetR2WorldAtIndex(i, r2);

            // A cross product r x v is the same as the matrix product SkewSymmetric(r) * v, which the mass matrix
            // needs.
            const glm::mat3 skewR1 = SkewSymmetric(r1);
            const glm::mat3 skewR2 = SkewSymmetric(r2);

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);
            const f32 sumInvMass = invM1 + invM2;

            // Compute the mass matrix K = J * M^-1 * J^T of the 3 translation constraints.
            const glm::mat3 kTranslation = glm::mat3(sumInvMass) + skewR1 * invI1 * glm::transpose(skewR1) + skewR2 * invI2 * glm::transpose(skewR2);

            // Leave the inverse at zero if the matrix is singular or neither of the bodies is dynamic. The solver then
            // applies no impulse.
            _fixedJointStore.SetInverseMassTranslationMatrixAtIndex(i, glm::mat3(0));
            const f32 kTranslationDet = glm::determinant(kTranslation);

            if (VE_K_MACHINE_EPSILON < std::abs(kTranslationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    _fixedJointStore.SetInverseMassTranslationMatrixAtIndex(i, InverseMat3(kTranslation, kTranslationDet));
                }
            }

            // The centers of mass are needed to compute the distance between the anchor points.
            const glm::vec3 &x1 = _rigidBodyStore.GetWorldCenterOfMassAtIndex(bodyOneIndex);
            const glm::vec3 &x2 = _rigidBodyStore.GetWorldCenterOfMassAtIndex(bodyTwoIndex);

            // The bias of the translation constraint corrects the distance between the anchor points (Baumgarte
            // stabilization).
            if (baumgartePositionCorrection) {
                _fixedJointStore.SetTranslationBiasAtIndex(i, biasFactor * (x2 + r2 - x1 - r1));
            } else {
                _fixedJointStore.SetTranslationBiasAtIndex(i, glm::vec3(0));
            }

            // Compute the mass matrix K = J * M^-1 * J^T of the 3 rotation constraints and invert it. Leave the inverse
            // at zero in the same cases as above.
            const glm::mat3 kRotation = invI1 + invI2;
            _fixedJointStore.SetInverseMassRotationMatrixAtIndex(i, glm::mat3(0));

            const f32 kRotationDet = glm::determinant(kRotation);
            if (VE_K_MACHINE_EPSILON < std::abs(kRotationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    _fixedJointStore.SetInverseMassRotationMatrixAtIndex(i, InverseMat3(kRotation, kRotationDet));
                }
            }

            // The bias of the rotation constraint corrects the difference to the initial relative orientation q0.
            if (baumgartePositionCorrection) {
                // This difference is the rotation qError = q2 * q0^-1 * q1^-1. If it is small, 2 * qError.xyz is
                // approximately the rotation axis multiplied by the angle.
                const glm::quat &initialOrientationDifferenceInverse = _fixedJointStore.GetInitialOrientationDifferenceInverseAtIndex(i);
                const glm::quat qError = q2 * initialOrientationDifferenceInverse * glm::inverse(q1);

                _fixedJointStore.SetRotationBiasAtIndex(i, biasFactor * f32(2.0) * glm::vec3(qError.x, qError.y, qError.z));
            } else {
                _fixedJointStore.SetRotationBiasAtIndex(i, glm::vec3(0));
            }

            // Without warm starting, every step starts with impulses of zero.
            if (!_enableWarmStartup) {
                _fixedJointStore.SetImpulseTranslationAtIndex(i, glm::vec3(0));
                _fixedJointStore.SetImpulseRotationAtIndex(i, glm::vec3(0));
            }
        }
    }

    void FixedJointSolverSystem::WarmStart() {
        // Start with the impulses of the previous step. Body 1 gets -P and body 2 gets +P.
        VASSERT(_jointIndices.size() == _fixedJointStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before WarmStart().");

        for (size_t i = 0; i < _fixedJointStore.GetActiveComponentCount(); ++i) {
            const size_t bodyOneIndex = _jointIndices[i].BodyOneIndex;
            const size_t bodyTwoIndex = _jointIndices[i].BodyTwoIndex;

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);

            const glm::vec3 &impulseTranslation = _fixedJointStore.GetImpulseTranslationAtIndex(i);
            const glm::vec3 &impulseRotation = _fixedJointStore.GetImpulseRotationAtIndex(i);

            const glm::vec3 &r1 = _fixedJointStore.GetR1WorldAtIndex(i);
            const glm::vec3 &r2 = _fixedJointStore.GetR2WorldAtIndex(i);

            const glm::mat3 &invI1 = _fixedJointStore.GetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i);
            const glm::mat3 &invI2 = _fixedJointStore.GetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i);

            const glm::vec3 &v1 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &v2 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyTwoIndex);
            const glm::vec3 &w1 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &w2 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyTwoIndex);

            // Compute the impulse P = J^T * lambda of the translation constraint for body 1.
            glm::vec3 linearImpulseBody1 = -impulseTranslation;
            glm::vec3 angularImpulseBody1 = glm::cross(impulseTranslation, r1);

            // Compute the impulse P = J^T * lambda of the rotation constraint for body 1.
            angularImpulseBody1 += -impulseRotation;

            // Apply the impulses to body 1.
            const glm::vec3 &linearLockAxisFactorBodyOne = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &angularLockAxisFactorBodyOne = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 newV1 = v1 + invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
            const glm::vec3 newW1 = w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyOneIndex, newV1);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, newW1);

            // Compute the impulse P = J^T * lambda of the translation constraint for body 2.
            glm::vec3 angularImpulseBody2 = glm::cross(-impulseTranslation, r2);

            // Compute the impulse P = J^T * lambda of the rotation constraint for body 2.
            angularImpulseBody2 += impulseRotation;

            // Apply the impulses to body 2.
            const glm::vec3 &linearLockAxisFactorBodyTwo = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 &angularLockAxisFactorBodyTwo = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 newV2 = v2 + invM2 * linearLockAxisFactorBodyTwo * impulseTranslation;
            const glm::vec3 newW2 = w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyTwoIndex, newV2);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, newW2);
        }
    }

    void FixedJointSolverSystem::SolveVelocityConstraint() {
        // Solve the translation constraint first. The rotation constraint then uses the velocities that result from it
        // (Gauss-Seidel).
        VASSERT(_jointIndices.size() == _fixedJointStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before SolveVelocityConstraint().");

        for (size_t i = 0; i < _fixedJointStore.GetActiveComponentCount(); ++i) {
            const size_t bodyOneIndex = _jointIndices[i].BodyOneIndex;
            const size_t bodyTwoIndex = _jointIndices[i].BodyTwoIndex;

            const glm::vec3 &r1 = _fixedJointStore.GetR1WorldAtIndex(i);
            const glm::vec3 &r2 = _fixedJointStore.GetR2WorldAtIndex(i);

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);

            const glm::mat3 &invI1 = _fixedJointStore.GetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i);
            const glm::mat3 &invI2 = _fixedJointStore.GetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i);

            const glm::vec3 &v1 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &v2 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyTwoIndex);
            const glm::vec3 &w1 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &w2 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyTwoIndex);

            // --------------- Translation Constraints --------------- //

            // Compute J * v of the translation constraint, which is the relative velocity of the two anchor points.
            const glm::vec3 JvTranslation = v2 + glm::cross(w2, r2) - v1 - glm::cross(w1, r1);

            const glm::mat3 &invKTranslation = _fixedJointStore.GetInverseMassTranslationMatrixAtIndex(i);

            // Compute the impulse that is missing, and add it to the accumulated impulse.
            const glm::vec3 deltaLambdaTranslation = invKTranslation * (-JvTranslation - _fixedJointStore.GetTranslationBiasAtIndex(i));
            _fixedJointStore.SetImpulseTranslationAtIndex(i, _fixedJointStore.GetImpulseTranslationAtIndex(i) + deltaLambdaTranslation);

            // Compute the impulse P = J^T * lambda for body 1.
            const glm::vec3 linearImpulseBody1 = -deltaLambdaTranslation;
            glm::vec3 angularImpulseBody1 = glm::cross(deltaLambdaTranslation, r1);

            // Apply the impulse to body 1. The angular velocity is only stored after the rotation constraint, because
            // that one changes it as well.
            const glm::vec3 &linearLockAxisFactorBodyOne = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &angularLockAxisFactorBodyOne = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 newV1 = v1 + invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
            const glm::vec3 newW1 = w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyOneIndex, newV1);

            // Compute the impulse P = J^T * lambda for body 2. Its linear part is +deltaLambdaTranslation.
            const glm::vec3 angularImpulseBody2 = -glm::cross(deltaLambdaTranslation, r2);

            // Apply the impulse to body 2. The angular velocity is stored later here, too.
            const glm::vec3 &linearLockAxisFactorBodyTwo = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 &angularLockAxisFactorBodyTwo = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 newV2 = v2 + invM2 * linearLockAxisFactorBodyTwo * deltaLambdaTranslation;
            const glm::vec3 newW2 = w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyTwoIndex, newV2);

            // --------------- Rotation Constraints --------------- //

            // Compute J * v of the rotation constraint, which is the relative angular velocity after the translation
            // constraint.
            const glm::vec3 JvRotation = newW2 - newW1;

            const glm::vec3 &bRotation = _fixedJointStore.GetRotationBiasAtIndex(i);
            const glm::mat3 &invKRotation = _fixedJointStore.GetInverseMassRotationMatrixAtIndex(i);

            // Compute the impulse that is missing, and add it to the accumulated impulse.
            glm::vec3 deltaLambdaRotation = invKRotation * (-JvRotation - bRotation);
            _fixedJointStore.SetImpulseRotationAtIndex(i, _fixedJointStore.GetImpulseRotationAtIndex(i) + deltaLambdaRotation);

            // Compute the impulse P = J^T * lambda for body 1. Body 2 gets +deltaLambdaRotation.
            angularImpulseBody1 = -deltaLambdaRotation;

            // Add the impulse of the rotation constraint to the angular velocities.
            const glm::vec3 finalW1 = newW1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);

            const glm::vec3 finalW2 = newW2 + angularLockAxisFactorBodyTwo * (invI2 * deltaLambdaRotation);

            // Store the final angular velocities.
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, finalW1);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, finalW2);
        }
    }

    void FixedJointSolverSystem::SolvePositionConstraint() {
        // Move and rotate the bodies to correct the error that the velocity solver has left. The bodies have moved
        // since InitializeBeforeSolving(), so everything that depends on their orientation has to be computed again.
        VASSERT(_jointIndices.size() == _fixedJointStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before SolvePositionConstraint().");

        for (size_t i = 0; i < _fixedJointStore.GetActiveComponentCount(); ++i) {
            const size_t jointIndex = _jointIndices[i].JointIndex;

            // Skip joints with another position correction technique.
            if (JointsPositionCorrectionTechnique::NonLinearGaussSeidel != _jointStore.GetJointsPositionCorrectionTechniqueAtIndex(jointIndex)) {
                continue;
            }

            const size_t bodyOneIndex = _jointIndices[i].BodyOneIndex;
            const size_t bodyTwoIndex = _jointIndices[i].BodyTwoIndex;

            // These are references, so they always show the changes of the constraints before.
            const glm::quat &q1 = _rigidBodyStore.GetConstrainedOrientationAtIndex(bodyOneIndex);
            const glm::quat &q2 = _rigidBodyStore.GetConstrainedOrientationAtIndex(bodyTwoIndex);

            // The inertia tensors in world space are computed from these.
            const glm::vec3 &invI1Local = _rigidBodyStore.GetInverseLocalInertiaTensorAtIndex(bodyOneIndex);
            const glm::vec3 &invI2Local = _rigidBodyStore.GetInverseLocalInertiaTensorAtIndex(bodyTwoIndex);

            // The lock factors are 0 for the axes that the body can't move along or rotate around.
            const glm::vec3 &angularLockAxisFactorBodyOne = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &angularLockAxisFactorBodyTwo = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex);

            // Compute the inverse inertia tensors in world space again, because earlier iterations may have rotated the
            // bodies.
            glm::mat3 invI1;
            glm::mat3 invI2;

            ComputeWorldSpaceInertiaTensorInverse(glm::mat3_cast(q1), invI1Local, invI1);
            ComputeWorldSpaceInertiaTensorInverse(glm::mat3_cast(q2), invI2Local, invI2);

            _fixedJointStore.SetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i, invI1);
            _fixedJointStore.SetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i, invI2);

            // Compute the vectors from the centers of mass to the anchor points from the current orientations.
            const glm::vec3 r1 =
                q1 * (_fixedJointStore.GetLocalSpaceAnchorPointOnBodyOneAtIndex(i) - _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyOneIndex));
            const glm::vec3 r2 =
                q2 * (_fixedJointStore.GetLocalSpaceAnchorPointOnBodyTwoAtIndex(i) - _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyTwoIndex));

            _fixedJointStore.SetR1WorldAtIndex(i, r1);
            _fixedJointStore.SetR2WorldAtIndex(i, r2);

            // A cross product r x v is the same as the matrix product SkewSymmetric(r) * v, which the mass matrix
            // needs.
            const glm::mat3 skewR1 = SkewSymmetric(r1);
            const glm::mat3 skewR2 = SkewSymmetric(r2);

            // --------------- Translation Constraints --------------- //

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);
            const f32 sumInvMass = invM1 + invM2;

            // Compute the mass matrix K = J * M^-1 * J^T of the 3 translation constraints.
            const glm::mat3 kTranslation = glm::mat3(sumInvMass) + skewR1 * invI1 * glm::transpose(skewR1) + skewR2 * invI2 * glm::transpose(skewR2);

            // Leave the inverse at zero if the matrix is singular or neither of the bodies is dynamic. The solver then
            // applies no impulse.
            glm::mat3 invKTranslation(0);
            _fixedJointStore.SetInverseMassTranslationMatrixAtIndex(i, invKTranslation);

            const f32 kTranslationDet = glm::determinant(kTranslation);

            if (VE_K_MACHINE_EPSILON < std::abs(kTranslationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    invKTranslation = InverseMat3(kTranslation, kTranslationDet);
                    _fixedJointStore.SetInverseMassTranslationMatrixAtIndex(i, invKTranslation);
                }

                // Compute the error, which is the distance between the two anchor points.
                const glm::vec3 &x1 = _rigidBodyStore.GetConstrainedPositionAtIndex(bodyOneIndex);
                const glm::vec3 &x2 = _rigidBodyStore.GetConstrainedPositionAtIndex(bodyTwoIndex);

                const glm::vec3 errorTranslation = x2 + r2 - x1 - r1;

                // Solve K * lambda = -error.
                const glm::vec3 lambdaTranslation = invKTranslation * (-errorTranslation);

                // Compute the impulse P = J^T * lambda for body 1.
                glm::vec3 linearImpulseBody1 = -lambdaTranslation;
                glm::vec3 angularImpulseBody1 = glm::cross(lambdaTranslation, r1);

                // Use it as a velocity to correct the position and orientation of body 1. The derivative of the
                // orientation is 0.5 * (0, w) * q.
                const glm::vec3 &linearLockAxisFactorBodyOne = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex);
                const glm::vec3 v1 = invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
                glm::vec3 w1 = angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);

                _rigidBodyStore.SetConstrainedPositionAtIndex(bodyOneIndex, x1 + v1);
                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, glm::normalize(q1 + glm::quat(0, w1) * q1 * f32(0.5)));

                // Compute the impulse P = J^T * lambda for body 2. Its linear part is +lambdaTranslation.
                glm::vec3 angularImpulseBody2 = -glm::cross(lambdaTranslation, r2);

                // Use it as a velocity to correct the position and orientation of body 2.
                const glm::vec3 &linearLockAxisFactorBodyTwo = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex);
                const glm::vec3 v2 = invM2 * linearLockAxisFactorBodyTwo * lambdaTranslation;
                glm::vec3 w2 = angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);

                _rigidBodyStore.SetConstrainedPositionAtIndex(bodyTwoIndex, x2 + v2);
                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, glm::normalize(q2 + glm::quat(0, w2) * q2 * f32(0.5)));
            }

            // --------------- Rotation Constraints --------------- //

            // Compute the mass matrix K = J * M^-1 * J^T of the 3 rotation constraints and invert it. The Jacobian is
            // [-1, 1] for the angular velocities, so K is the sum of the two inverse inertia tensors. Leave the inverse
            // at zero in the same cases as above.
            const glm::mat3 kRotation = invI1 + invI2;
            glm::mat3 invKRotation(0);
            _fixedJointStore.SetInverseMassRotationMatrixAtIndex(i, invKRotation);
            const f32 kRotationDet = glm::determinant(kRotation);

            if (VE_K_MACHINE_EPSILON < std::abs(kRotationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    invKRotation = InverseMat3(kRotation, kRotationDet);
                    _fixedJointStore.SetInverseMassRotationMatrixAtIndex(i, invKRotation);
                }

                // Compute how far the bodies have rotated away from the initial relative orientation q0. Without an
                // error, q2 = q1 * q0. With an error, q2 = qError * q1 * q0, which gives qError = q2 * q0^-1 * q1^-1.
                // GetInitialOrientationDifferenceInverse() returns q0^-1.
                glm::quat qError = q2 * _fixedJointStore.GetInitialOrientationDifferenceInverseAtIndex(i) * glm::inverse(q1);

                // Convert the error to a rotation axis multiplied by the angle. A quaternion is [sin(theta/2) * axis,
                // cos(theta/2)], and sin(theta/2) is approximately theta/2 for a small angle. Twice the vector part is
                // therefore approximately theta * axis.
                const glm::vec3 errorRotation = f32(2.0) * glm::vec3(qError.x, qError.y, qError.z);

                // Solve K * lambda = -errorRotation.
                const glm::vec3 lambdaRotation = invKRotation * (-errorRotation);

                // Compute the impulse P = J^T * lambda for body 1. It is negative, because the Jacobian of body 1 is
                // -1.
                glm::vec3 angularImpulseBody1 = -lambdaRotation;

                // Use it as an angular velocity to correct the orientation of body 1. The derivative of the orientation
                // is 0.5 * (0, w) * q.
                glm::vec3 w1 = angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);

                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, glm::normalize(q1 + glm::quat(0, w1) * q1 * f32(0.5)));

                // Do the same for body 2. Its impulse is +lambdaRotation, because its Jacobian is +1.
                glm::vec3 w2 = angularLockAxisFactorBodyTwo * (invI2 * lambdaRotation);

                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, glm::normalize(q2 + glm::quat(0, w2) * q2 * f32(0.5)));
            }
        }
    }

} // namespace Vulkyrie
