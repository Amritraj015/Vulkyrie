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
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.types.body_type;
import vulkyrie.physics.types.joint_types;

namespace Vulkyrie {

    BallAndSocketJointSolverSystem::BallAndSocketJointSolverSystem(RigidBodyComponentStore &rigidBodyStore,
                                                                   TransformComponentStore &transformStore,
                                                                   JointComponentStore &jointStore,
                                                                   BallAndSocketJointComponentStore &ballAndSocketJointStore,
                                                                   bool &enableWarmStartup)
        : _rigidBodyStore(rigidBodyStore)
        , _transformStore(transformStore)
        , _jointStore(jointStore)
        , _basStore(ballAndSocketJointStore)
        , _enableWarmStartup(enableWarmStartup) {
    }

    void BallAndSocketJointSolverSystem::InitializeBeforeSolving(f32 biasFactor) {
        const size_t activeJointCount = _basStore.GetActiveComponentCount();
        _jointIndices.resize(activeJointCount);

        for (size_t i = 0; i < activeJointCount; ++i) {
            const Entity jointEntity = _basStore.GetEntityAtIndex(i);
            const size_t jointIndex = _jointStore.GetEntityIndex(jointEntity);

            const Entity bodyOneEntity = _jointStore.GetBodyOneEntityAtIndex(jointIndex);
            const Entity bodyTwoEntity = _jointStore.GetBodyTwoEntityAtIndex(jointIndex);

            VASSERT(!_rigidBodyStore.EntityDisabled(bodyOneEntity) || !_rigidBodyStore.EntityDisabled(bodyTwoEntity), "Both bodies must be active.");

            const size_t bodyOneIndex = _rigidBodyStore.GetEntityIndex(bodyOneEntity);
            const size_t bodyTwoIndex = _rigidBodyStore.GetEntityIndex(bodyTwoEntity);

            // Look up the indices once per step, because the solver needs them in every iteration.
            _jointIndices[i] = { jointIndex, bodyOneIndex, bodyTwoIndex };

            const bool baumgartePositionCorrection =
                JointsPositionCorrectionTechnique::BaumgarteJoints == _jointStore.GetJointsPositionCorrectionTechniqueAtIndex(jointIndex);

            const glm::mat3 &invI1 = _rigidBodyStore.GetInverseWorldInertiaTensorAtIndex(bodyOneIndex);
            const glm::mat3 &invI2 = _rigidBodyStore.GetInverseWorldInertiaTensorAtIndex(bodyTwoIndex);
            _basStore.SetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i, invI1);
            _basStore.SetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i, invI2);

            const TransformComponent &bodyOneTransform = _transformStore.GetTransform(bodyOneEntity);
            const TransformComponent &bodyTwoTransform = _transformStore.GetTransform(bodyTwoEntity);

            const glm::vec3 &localAnchorPointOnBodyOne = _basStore.GetLocalSpaceAnchorPointOnBodyOneAtIndex(i);
            const glm::vec3 &localCenterOfMassBodyOne = _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyOneIndex);
            const glm::vec3 r1 = bodyOneTransform.Rotation * (localAnchorPointOnBodyOne - localCenterOfMassBodyOne);

            const glm::vec3 &localAnchorPointOnBodyTwo = _basStore.GetLocalSpaceAnchorPointOnBodyTwoAtIndex(i);
            const glm::vec3 &localCenterOfMassBodyTwo = _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyTwoIndex);
            const glm::vec3 r2 = bodyTwoTransform.Rotation * (localAnchorPointOnBodyTwo - localCenterOfMassBodyTwo);

            _basStore.SetR1WorldAtIndex(i, r1);
            _basStore.SetR2WorldAtIndex(i, r2);

            const glm::mat3 skewR1 = SkewSymmetric(r1);
            const glm::mat3 skewR2 = SkewSymmetric(r2);

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);
            const f32 sumInvMass = invM1 + invM2;

            const glm::mat3 kTranslation = glm::mat3(sumInvMass) + skewR1 * invI1 * glm::transpose(skewR1) + skewR2 * invI2 * glm::transpose(skewR2);

            _basStore.SetInverseMassMatrixAtIndex(i, glm::mat3(0));
            const f32 kTranslationDet = glm::determinant(kTranslation);

            if (VE_K_MACHINE_EPSILON < std::abs(kTranslationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    _basStore.SetInverseMassMatrixAtIndex(i, InverseMat3(kTranslation, kTranslationDet));
                }
            }

            const glm::vec3 &x1 = _rigidBodyStore.GetWorldCenterOfMassAtIndex(bodyOneIndex);
            const glm::vec3 &x2 = _rigidBodyStore.GetWorldCenterOfMassAtIndex(bodyTwoIndex);

            if (baumgartePositionCorrection) {
                _basStore.SetBiasVectorAtIndex(i, biasFactor * (x2 + r2 - x1 - r1));
            } else {
                _basStore.SetBiasVectorAtIndex(i, glm::vec3(0.0f));
            }

            // Normalizing the vectors and computing the angle is expensive, so only do it if the cone limit is enabled.
            if (_basStore.ConeLimitEnabledAtIndex(i)) {
                const glm::vec3 r1Unit = glm::normalize(r1);
                const glm::vec3 r2Unit = glm::normalize(r2);
                const glm::vec3 coneLimitAxis = glm::cross(r1Unit, -r2Unit);
                _basStore.SetConeLimitAxesCrossProductAtIndex(i, coneLimitAxis);

                const f32 coneAngle = ComputeCurrentConeHalfAngle(r1Unit, -r2Unit);
                const f32 coneLimitError = _basStore.GetConeLimitHalfAngleAtIndex(i) - coneAngle;

                const bool oldConeLimitViolated = _basStore.ConeLimitViolatedAtIndex(i);
                const bool coneLimitViolated = coneLimitError < 0;
                _basStore.SetConeLimitViolatedFlagAtIndex(i, coneLimitViolated);

                if (!coneLimitViolated || coneLimitViolated != oldConeLimitViolated) {
                    _basStore.SetConeLimitImpulseAtIndex(i, f32(0.0f));
                }

                // Compute the mass matrix K = J * M^-1 * J^T of the cone limit, which has one dimension, and invert it.
                const f32 kConeLimit = glm::dot(coneLimitAxis, invI1 * coneLimitAxis) + glm::dot(coneLimitAxis, invI2 * coneLimitAxis);
                const f32 invKConeLimit = (kConeLimit > f32(0.0)) ? f32(1.0) / kConeLimit : f32(0.0);

                _basStore.SetInverseMassMatrixConeLimitAtIndex(i, invKConeLimit);

                // Compute the bias of the cone limit.
                if (baumgartePositionCorrection) {
                    _basStore.SetConeLimitBiasAtIndex(i, biasFactor * coneLimitError);
                } else {
                    _basStore.SetConeLimitBiasAtIndex(i, f32(0.0f));
                }
            }

            if (!_enableWarmStartup) {
                _basStore.SetImpulseAtIndex(i, glm::vec3(0.0f));
                _basStore.SetConeLimitImpulseAtIndex(i, f32(0.0));
            }
        }
    }

    void BallAndSocketJointSolverSystem::WarmStart() {
        VASSERT(_jointIndices.size() == _basStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before WarmStart().");

        for (size_t i = 0; i < _basStore.GetActiveComponentCount(); i++) {
            const size_t bodyOneIndex = _jointIndices[i].BodyOneIndex;
            const size_t bodyTwoIndex = _jointIndices[i].BodyTwoIndex;

            const glm::vec3 &r1 = _basStore.GetR1WorldAtIndex(i);
            const glm::vec3 &r2 = _basStore.GetR2WorldAtIndex(i);

            const glm::mat3 &invI1 = _basStore.GetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i);
            const glm::mat3 &invI2 = _basStore.GetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i);

            const glm::vec3 &impulse = _basStore.GetImpulseAtIndex(i);

            // Compute the impulse P = J^T * lambda of the translation constraint for body 1.
            const glm::vec3 linearImpulseBody1 = -impulse;
            glm::vec3 angularImpulseBody1 = glm::cross(impulse, r1);

            // Add the impulse of the cone limit for body 1.
            const glm::vec3 coneLimitImpulse = _basStore.GetConeLimitImpulseAtIndex(i) * _basStore.GetConeLimitAxesCrossProductAtIndex(i);
            angularImpulseBody1 += coneLimitImpulse;

            const glm::vec3 &v1 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &v2 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyTwoIndex);
            const glm::vec3 &w1 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &w2 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyTwoIndex);

            // Apply the impulses to body 1.
            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const glm::vec3 &linearLockAxisFactorBodyOne = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 newV1 = v1 + invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
            const glm::vec3 newW1 = w1 + _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex) * (invI1 * angularImpulseBody1);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyOneIndex, newV1);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, newW1);

            // Body 2 gets the opposite impulses.
            glm::vec3 angularImpulseBody2 = -glm::cross(impulse, r2);
            angularImpulseBody2 += -coneLimitImpulse;

            // Apply the impulses to body 2.
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);
            const glm::vec3 &linearLockAxisFactorBodyTwo = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 newV2 = v2 + invM2 * linearLockAxisFactorBodyTwo * impulse;
            const glm::vec3 newW2 = w2 + _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex) * (invI2 * angularImpulseBody2);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyTwoIndex, newV2);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, newW2);
        }
    }

    void BallAndSocketJointSolverSystem::SolveVelocityConstraint() {
        VASSERT(_jointIndices.size() == _basStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before SolveVelocityConstraint().");

        for (size_t i = 0; i < _basStore.GetActiveComponentCount(); ++i) {
            const size_t bodyOneIndex = _jointIndices[i].BodyOneIndex;
            const size_t bodyTwoIndex = _jointIndices[i].BodyTwoIndex;

            const glm::vec3 &v1 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &v2 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyTwoIndex);
            const glm::vec3 &w1 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &w2 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyTwoIndex);
            const glm::vec3 &angularLockAxisFactorBodyOne = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &angularLockAxisFactorBodyTwo = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex);

            const glm::mat3 &invI1 = _basStore.GetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i);
            const glm::mat3 &invI2 = _basStore.GetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i);

            // --------------- Cone Limit Constraint --------------- //

            if (_basStore.ConeLimitEnabledAtIndex(i) && _basStore.ConeLimitViolatedAtIndex(i)) {
                const glm::vec3 &coneLimitAxis = _basStore.GetConeLimitAxesCrossProductAtIndex(i);

                // Compute J * v for the cone limit, with J = [0, coneLimitAxis, 0, -coneLimitAxis].
                const f32 JvConeLimit = glm::dot(coneLimitAxis, w1 - w2);

                // Compute the impulse that is missing. The accumulated impulse can't become negative, because the limit
                // only acts in one direction.
                f32 deltaLambdaConeLimit = _basStore.GetInverseMassMatrixConeLimitAtIndex(i) * (-JvConeLimit - _basStore.GetConeLimitBiasAtIndex(i));
                const f32 oldConeLimitImpulse = _basStore.GetConeLimitImpulseAtIndex(i);
                const f32 newConeLimitImpulse = std::max(oldConeLimitImpulse + deltaLambdaConeLimit, f32(0.0));
                _basStore.SetConeLimitImpulseAtIndex(i, newConeLimitImpulse);
                deltaLambdaConeLimit = newConeLimitImpulse - oldConeLimitImpulse;

                // Apply the impulse P = J^T * lambda to both bodies. It only changes the angular velocities.
                const glm::vec3 angularImpulseBody1 = deltaLambdaConeLimit * coneLimitAxis;
                const glm::vec3 newW1 = w1 + (angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1));
                _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, newW1);

                const glm::vec3 angularImpulseBody2 = -deltaLambdaConeLimit * coneLimitAxis;
                const glm::vec3 newW2 = w2 + (angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2));
                _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, newW2);
            }

            // --------------- Translational Joint Constraint --------------- //

            const glm::vec3 &r1 = _basStore.GetR1WorldAtIndex(i);
            const glm::vec3 &r2 = _basStore.GetR2WorldAtIndex(i);

            // Compute J * v, which is the relative velocity of the two anchor points: v2 + w2 x r2 - v1 - w1 x r1.
            const glm::vec3 JvTranslation = v2 + glm::cross(w2, r2) - v1 - glm::cross(w1, r1);

            // Compute the impulse that is missing, and add it to the accumulated impulse.
            const glm::mat3 &invKTranslation = _basStore.GetInverseMassMatrixAtIndex(i);
            const glm::vec3 deltaLambdaTranslation = invKTranslation * (-JvTranslation - _basStore.GetBiasVectorAtIndex(i));
            _basStore.SetImpulseAtIndex(i, _basStore.GetImpulseAtIndex(i) + deltaLambdaTranslation);

            // Apply the impulse P = J^T * lambda to body 1.
            const glm::vec3 linearImpulseBody1 = -deltaLambdaTranslation;
            const glm::vec3 angularImpulseBody1 = glm::cross(deltaLambdaTranslation, r1);

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const glm::vec3 &linearLockAxisFactorBodyOne = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 newV1 = v1 + invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyOneIndex, newV1);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1));

            // Apply the impulse P = J^T * lambda to body 2.
            const glm::vec3 angularImpulseBody2 = glm::cross(-deltaLambdaTranslation, r2);

            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);
            const glm::vec3 &linearLockAxisFactorBodyTwo = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 newV2 = v2 + invM2 * linearLockAxisFactorBodyTwo * deltaLambdaTranslation;
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyTwoIndex, newV2);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2));
        }
    }

    void BallAndSocketJointSolverSystem::SolvePositionConstraint() {
        VASSERT(_jointIndices.size() == _basStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before SolvePositionConstraint().");

        for (size_t i = 0; i < _basStore.GetActiveComponentCount(); ++i) {
            const size_t jointIndex = _jointIndices[i].JointIndex;

            if (JointsPositionCorrectionTechnique::NonLinearGaussSeidel != _jointStore.GetJointsPositionCorrectionTechniqueAtIndex(jointIndex)) {
                continue;
            }

            const size_t bodyOneIndex = _jointIndices[i].BodyOneIndex;
            const size_t bodyTwoIndex = _jointIndices[i].BodyTwoIndex;

            const glm::quat &q1 = _rigidBodyStore.GetConstrainedOrientationAtIndex(bodyOneIndex);
            const glm::quat &q2 = _rigidBodyStore.GetConstrainedOrientationAtIndex(bodyTwoIndex);

            const glm::vec3 &invI1Local = _rigidBodyStore.GetInverseLocalInertiaTensorAtIndex(bodyOneIndex);
            const glm::vec3 &invI2Local = _rigidBodyStore.GetInverseLocalInertiaTensorAtIndex(bodyTwoIndex);

            // Compute the inverse inertia tensors in world space again, because earlier iterations may have rotated the
            // bodies.
            glm::mat3 invI1;
            glm::mat3 invI2;

            ComputeWorldSpaceInertiaTensorInverse(glm::mat3_cast(q1), invI1Local, invI1);
            ComputeWorldSpaceInertiaTensorInverse(glm::mat3_cast(q2), invI2Local, invI2);

            _basStore.SetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i, invI1);
            _basStore.SetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i, invI2);

            // Compute r1 and r2 in world space from the current orientations.
            const glm::vec3 r1 = q1 * (_basStore.GetLocalSpaceAnchorPointOnBodyOneAtIndex(i) - _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyOneIndex));
            const glm::vec3 r2 = q2 * (_basStore.GetLocalSpaceAnchorPointOnBodyTwoAtIndex(i) - _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyTwoIndex));

            _basStore.SetR1WorldAtIndex(i, r1);
            _basStore.SetR2WorldAtIndex(i, r2);

            // --------------- Cone Limit Constraint --------------- //

            if (_basStore.ConeLimitEnabledAtIndex(i)) {
                const glm::vec3 r1Unit = glm::normalize(r1);
                const glm::vec3 r2Unit = glm::normalize(r2);

                // Compute the axis of the cone limit, which is the axis of the rotation between the two cone axes (r1 x
                // -r2).
                const glm::vec3 coneLimitAxis = glm::cross(r1Unit, -r2Unit);
                _basStore.SetConeLimitAxesCrossProductAtIndex(i, coneLimitAxis);

                // The cone limit is exceeded if the error is negative.
                const f32 coneAngle = ComputeCurrentConeHalfAngle(r1Unit, -r2Unit);
                const f32 coneLimitError = _basStore.GetConeLimitHalfAngleAtIndex(i) - coneAngle;
                const bool coneLimitViolated = coneLimitError < 0;
                _basStore.SetConeLimitViolatedFlagAtIndex(i, coneLimitViolated);

                if (coneLimitViolated) {
                    // Compute the mass matrix K = J * M^-1 * J^T of the cone limit, which has one dimension, and invert
                    // it.
                    const f32 kConeLimit = glm::dot(coneLimitAxis, invI1 * coneLimitAxis) + glm::dot(coneLimitAxis, invI2 * coneLimitAxis);
                    const f32 invKConeLimit = kConeLimit > f32(0.0) ? f32(1.0) / kConeLimit : f32(0.0);

                    _basStore.SetInverseMassMatrixConeLimitAtIndex(i, invKConeLimit);

                    // Compute the correction that removes the error.
                    const f32 lambdaConeLimit = invKConeLimit * (-coneLimitError);

                    // Apply the correction to the orientation of body 1.
                    const glm::vec3 angularImpulseBody1 = lambdaConeLimit * coneLimitAxis;
                    const glm::vec3 w1 = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex) * (invI1 * angularImpulseBody1);
                    const glm::quat newQ1 = glm::normalize(q1 + (glm::quat(0, w1) * q1 * f32(0.5)));
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, newQ1);

                    // Apply the correction to the orientation of body 2.
                    const glm::vec3 angularImpulseBody2 = -lambdaConeLimit * coneLimitAxis;
                    const glm::vec3 w2 = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex) * (invI2 * angularImpulseBody2);
                    const glm::quat newQ2 = glm::normalize(q2 + (glm::quat(0, w2) * q2 * f32(0.5)));
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, newQ2);
                }
            }

            // --------------- Translational Joint Constraint --------------- //

            // A cross product r x v is the same as the matrix product SkewSymmetric(r) * v, which the mass matrix
            // needs.
            const glm::mat3 skewR1 = SkewSymmetric(r1);
            const glm::mat3 skewR2 = SkewSymmetric(r2);

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);

            // Compute the mass matrix K = J * M^-1 * J^T of the 3 translation constraints.
            const f32 sumInvMass = invM1 + invM2;
            const glm::mat3 kTranslation = glm::mat3(sumInvMass) + skewR1 * invI1 * glm::transpose(skewR1) + skewR2 * invI2 * glm::transpose(skewR2);

            // If the mass matrix is singular, there is no unique solution, so skip the correction.
            const f32 kTranslationDet = glm::determinant(kTranslation);

            if (VE_K_MACHINE_EPSILON < std::abs(kTranslationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {

                    const glm::vec3 &x1 = _rigidBodyStore.GetConstrainedPositionAtIndex(bodyOneIndex);
                    const glm::vec3 &x2 = _rigidBodyStore.GetConstrainedPositionAtIndex(bodyTwoIndex);

                    // Compute the error, which is the distance between the two anchor points.
                    const glm::vec3 errorTranslation = (x2 + r2 - x1 - r1);

                    // Solve K * lambda = -errorTranslation with Cramer's rule, which doesn't need the inverse of K. The
                    // determinant is inverted once, so that the 3 divisions become multiplications.
                    const glm::vec3 rhs = -errorTranslation;
                    const f32 invDet = f32(1.0) / kTranslationDet;
                    const glm::vec3 lambdaTranslation(glm::determinant(glm::mat3(rhs, kTranslation[1], kTranslation[2])) * invDet,
                                                      glm::determinant(glm::mat3(kTranslation[0], rhs, kTranslation[2])) * invDet,
                                                      glm::determinant(glm::mat3(kTranslation[0], kTranslation[1], rhs)) * invDet);

                    // Compute the impulse P = J^T * lambda for body 1.
                    const glm::vec3 linearImpulseBody1 = -lambdaTranslation;
                    const glm::vec3 angularImpulseBody1 = glm::cross(lambdaTranslation, r1);

                    // Use it as a velocity to correct the position and orientation of body 1.
                    const glm::vec3 v1 = invM1 * _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex) * linearImpulseBody1;
                    const glm::vec3 w1 = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex) * (invI1 * angularImpulseBody1);
                    const glm::quat newQ1 = glm::normalize(q1 + glm::quat(0, w1) * q1 * f32(0.5));

                    _rigidBodyStore.SetConstrainedPositionAtIndex(bodyOneIndex, x1 + v1);
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, newQ1);

                    // Compute the impulse P = J^T * lambda for body 2.
                    const glm::vec3 angularImpulseBody2 = glm::cross(-lambdaTranslation, r2);

                    // Use it as a velocity to correct the position and orientation of body 2.
                    const glm::vec3 v2 = invM2 * _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex) * lambdaTranslation;
                    const glm::vec3 w2 = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex) * (invI2 * angularImpulseBody2);
                    const glm::quat newQ2 = glm::normalize(q2 + glm::quat(0, w2) * q2 * f32(0.5));

                    _rigidBodyStore.SetConstrainedPositionAtIndex(bodyTwoIndex, x2 + v2);
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, newQ2);
                }
            }
        }
    }

} // namespace Vulkyrie
