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
import vulkyrie.ecs.entity;
import vulkyrie.physics.types.body_type;
import vulkyrie.physics.types.joint_types;

namespace Vulkyrie {

    HingeJointSolverSystem::HingeJointSolverSystem(RigidBodyComponentStore &rigidBodyStore,
                                                   TransformComponentStore &transformStore,
                                                   JointComponentStore &jointStore,
                                                   HingeJointComponentStore &hingeJointStore,
                                                   bool &enableWarmStartup)
        : _rigidBodyStore(rigidBodyStore)
        , _transformStore(transformStore)
        , _jointStore(jointStore)
        , _hingeJointStore(hingeJointStore)
        , _enableWarmStartup(enableWarmStartup) {
    }

    void HingeJointSolverSystem::InitializeBeforeSolving(f32 biasFactor) {
        // Compute everything that stays the same in all iterations of the velocity solver.
        const size_t activeJointCount = _hingeJointStore.GetActiveComponentCount();
        _jointIndices.resize(activeJointCount);

        for (size_t i = 0; i < activeJointCount; ++i) {
            const Entity jointEntity = _hingeJointStore.GetEntityAtIndex(i);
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

            // Compute the inverse inertia tensors in world space once per step. The mass matrices below need them.
            const glm::mat3 &invI1 = _rigidBodyStore.GetInverseWorldInertiaTensorAtIndex(bodyOneIndex);
            const glm::mat3 &invI2 = _rigidBodyStore.GetInverseWorldInertiaTensorAtIndex(bodyTwoIndex);
            _hingeJointStore.SetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i, invI1);
            _hingeJointStore.SetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i, invI2);

            const glm::quat &q1 = _transformStore.GetTransform(bodyOneEntity).Rotation;
            const glm::quat &q2 = _transformStore.GetTransform(bodyTwoEntity).Rotation;

            const glm::vec3 &localAnchorPointBodyOne = _hingeJointStore.GetLocalSpaceAnchorPointOnBodyOneAtIndex(i);
            const glm::vec3 &localAnchorPointBodyTwo = _hingeJointStore.GetLocalSpaceAnchorPointOnBodyTwoAtIndex(i);

            const glm::vec3 &localCenterOfMassBodyOne = _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyOneIndex);
            const glm::vec3 &localCenterOfMassBodyTwo = _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyTwoIndex);

            // Compute the vectors from the centers of mass to the anchor points in world space.
            const glm::vec3 r1 = q1 * (localAnchorPointBodyOne - localCenterOfMassBodyOne);
            const glm::vec3 r2 = q2 * (localAnchorPointBodyTwo - localCenterOfMassBodyTwo);

            _hingeJointStore.SetR1WorldAtIndex(i, r1);
            _hingeJointStore.SetR2WorldAtIndex(i, r2);

            // Compute the hinge axis of both bodies in world space. a1 is the axis of the joint. a2 is only needed for
            // b2 and c2.
            const glm::vec3 a1 = glm::normalize(q1 * _hingeJointStore.GetHingeAxisInBodyOneLocalSpaceAtIndex(i));
            const glm::vec3 a2 = glm::normalize(q2 * _hingeJointStore.GetHingeAxisInBodyTwoLocalSpaceAtIndex(i));

            _hingeJointStore.SetHingeAxisWorldSpaceAtIndex(i, a1);

            // b2 and c2 are orthogonal to a2 and to each other. a1 and a2 are parallel if dot(a1, b2) and dot(a1, c2)
            // are both zero, which are the two rotation constraints. Their Jacobians are therefore b2 x a1 and c2 x a1.
            const glm::vec3 b2 = GetOrthogonalUnitVector(a2);
            const glm::vec3 c2 = glm::cross(a2, b2);
            const glm::vec3 b2CrossA1 = glm::cross(b2, a1);
            const glm::vec3 c2CrossA1 = glm::cross(c2, a1);

            _hingeJointStore.SetB2CrossA1AtIndex(i, b2CrossA1);
            _hingeJointStore.SetC2CrossA1AtIndex(i, c2CrossA1);

            // The bias of the rotation constraint corrects the angle between the two hinge axes (Baumgarte
            // stabilization).
            if (baumgartePositionCorrection) {
                _hingeJointStore.SetRotationBiasAtIndex(i, biasFactor * glm::vec2(glm::dot(a1, b2), glm::dot(a1, c2)));
            } else {
                _hingeJointStore.SetRotationBiasAtIndex(i, glm::vec2(0));
            }

            // A cross product r x v is the same as the matrix product SkewSymmetric(r) * v, which the mass matrix
            // needs.
            const glm::mat3 skewR1 = SkewSymmetric(r1);
            const glm::mat3 skewR2 = SkewSymmetric(r2);

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);
            const f32 sumInvMass = invM1 + invM2;

            // Compute the mass matrix K = J * M^-1 * J^T of the 3 translation constraints and invert it.
            const glm::mat3 kTranslation = glm::mat3(sumInvMass) + skewR1 * invI1 * glm::transpose(skewR1) + skewR2 * invI2 * glm::transpose(skewR2);

            _hingeJointStore.SetInverseMassTranslationMatrixAtIndex(i, glm::mat3(0));
            const f32 kTranslationDet = glm::determinant(kTranslation);

            // Leave the inverse at zero if the matrix is singular or neither of the bodies is dynamic. The solver then
            // applies no impulse.
            if (VE_K_MACHINE_EPSILON < std::abs(kTranslationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    _hingeJointStore.SetInverseMassTranslationMatrixAtIndex(i, InverseMat3(kTranslation, kTranslationDet));
                }
            }

            const glm::vec3 &x1 = _rigidBodyStore.GetWorldCenterOfMassAtIndex(bodyOneIndex);
            const glm::vec3 &x2 = _rigidBodyStore.GetWorldCenterOfMassAtIndex(bodyTwoIndex);

            // The bias of the translation constraint corrects the distance between the anchor points.
            if (baumgartePositionCorrection) {
                _hingeJointStore.SetTranslationBiasAtIndex(i, biasFactor * (x2 + r2 - x1 - r1));
            } else {
                _hingeJointStore.SetTranslationBiasAtIndex(i, glm::vec3(0));
            }

            // Compute the mass matrix K = J * M^-1 * J^T of the 2 rotation constraints and invert it. Only three of the
            // four elements have to be computed, because K is symmetric (el21 == el12).
            const glm::vec3 invI1B2CrossA1 = invI1 * b2CrossA1;
            const glm::vec3 invI1C2CrossA1 = invI1 * c2CrossA1;
            const glm::vec3 invI2B2CrossA1 = invI2 * b2CrossA1;
            const glm::vec3 invI2C2CrossA1 = invI2 * c2CrossA1;
            const f32 el11 = glm::dot(b2CrossA1, invI1B2CrossA1) + glm::dot(b2CrossA1, invI2B2CrossA1);
            const f32 el12 = glm::dot(b2CrossA1, invI1C2CrossA1) + glm::dot(b2CrossA1, invI2C2CrossA1);
            const f32 el22 = glm::dot(c2CrossA1, invI1C2CrossA1) + glm::dot(c2CrossA1, invI2C2CrossA1);

            const glm::mat2 kRotation(el11, el12, el12, el22);
            const f32 kRotationDet = glm::determinant(kRotation);

            _hingeJointStore.SetInverseMassRotationMatrixAtIndex(i, glm::mat2(0));

            // Leave the inverse at zero in the same cases as above.
            if (VE_K_MACHINE_EPSILON < std::abs(kRotationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    _hingeJointStore.SetInverseMassRotationMatrixAtIndex(i, InverseMat2(kRotation, kRotationDet));
                }
            }

            // Without warm starting, every step starts with impulses of zero.
            if (!_enableWarmStartup) {
                _hingeJointStore.SetImpulseTranslationAtIndex(i, glm::vec3(0.0f));
                _hingeJointStore.SetImpulseRotationAtIndex(i, glm::vec2(0.0f));
                _hingeJointStore.SetImpulseLowerLimitAtIndex(i, 0.0f);
                _hingeJointStore.SetImpulseUpperLimitAtIndex(i, 0.0f);
                _hingeJointStore.SetImpulseMotorAtIndex(i, 0.0f);
            }

            // Check whether the joint is beyond one of its limits. If this has changed or the limit isn't exceeded,
            // reset the accumulated impulse of the limit, because it belongs to another situation.
            const f32 hingeAngle = ComputeCurrentHingeAngleAtIndex(i, q1, q2);
            const f32 lowerLimitError = hingeAngle - _hingeJointStore.GetLowerLimitAtIndex(i);
            const f32 upperLimitError = _hingeJointStore.GetUpperLimitAtIndex(i) - hingeAngle;
            const bool oldIsLowerLimitViolated = _hingeJointStore.GetIsLowerLimitViolatedAtIndex(i);
            const bool isLowerLimitViolated = lowerLimitError <= 0;

            _hingeJointStore.SetIsLowerLimitViolatedAtIndex(i, isLowerLimitViolated);
            if (!isLowerLimitViolated || isLowerLimitViolated != oldIsLowerLimitViolated) {
                _hingeJointStore.SetImpulseLowerLimitAtIndex(i, 0.0f);
            }

            const bool oldIsUpperLimitViolated = _hingeJointStore.GetIsUpperLimitViolatedAtIndex(i);
            const bool isUpperLimitViolated = upperLimitError <= 0;

            _hingeJointStore.SetIsUpperLimitViolatedAtIndex(i, isUpperLimitViolated);
            if (!isUpperLimitViolated || isUpperLimitViolated != oldIsUpperLimitViolated) {
                _hingeJointStore.SetImpulseUpperLimitAtIndex(i, 0.0f);
            }

            const bool limitEnabled = _hingeJointStore.IsLimitEnabledAtIndex(i);

            // The motor and the limits all act around the hinge axis a1, so they share the inverse mass 1 / (a1 . I1 *
            // a1 + a1 . I2 * a1). It is only needed if one of them acts in this step.
            if (_hingeJointStore.IsMotorEnabledAtIndex(i) || (limitEnabled && (isLowerLimitViolated || isUpperLimitViolated))) {
                const f32 kLimitMotor = glm::dot(a1, invI1 * a1) + glm::dot(a1, invI2 * a1);
                const f32 invKLimitMotor = (kLimitMotor > f32(0.0)) ? f32(1.0) / kLimitMotor : f32(0.0);

                _hingeJointStore.SetInverseMassMatrixLimitMotorAtIndex(i, invKLimitMotor);

                if (limitEnabled) {
                    // The biases of the limits correct the angle if it is beyond a limit.
                    if (baumgartePositionCorrection) {
                        _hingeJointStore.SetBiasLowerLimitAtIndex(i, biasFactor * lowerLimitError);
                        _hingeJointStore.SetBiasUpperLimitAtIndex(i, biasFactor * upperLimitError);
                    } else {
                        _hingeJointStore.SetBiasLowerLimitAtIndex(i, 0.0f);
                        _hingeJointStore.SetBiasUpperLimitAtIndex(i, 0.0f);
                    }
                }
            }
        }
    }

    void HingeJointSolverSystem::WarmStart() {
        // Start with the impulses of the previous step. Body 1 gets -P and body 2 gets +P.
        VASSERT(_jointIndices.size() == _hingeJointStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before WarmStart().");

        for (size_t i = 0; i < _hingeJointStore.GetActiveComponentCount(); ++i) {
            const size_t bodyOneIndex = _jointIndices[i].BodyOneIndex;
            const size_t bodyTwoIndex = _jointIndices[i].BodyTwoIndex;

            const glm::vec3 &v1 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &v2 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyTwoIndex);
            const glm::vec3 &w1 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &w2 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyTwoIndex);

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);

            const glm::vec3 &impulseTranslation = _hingeJointStore.GetImpulseTranslationAtIndex(i);
            const glm::vec2 &impulseRotation = _hingeJointStore.GetImpulseRotationAtIndex(i);

            const f32 impulseLowerLimit = _hingeJointStore.GetImpulseLowerLimitAtIndex(i);
            const f32 impulseUpperLimit = _hingeJointStore.GetImpulseUpperLimitAtIndex(i);

            const glm::mat3 &invI1 = _hingeJointStore.GetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i);
            const glm::mat3 &invI2 = _hingeJointStore.GetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i);

            const glm::vec3 &b2CrossA1 = _hingeJointStore.GetB2CrossA1AtIndex(i);
            const glm::vec3 &a1 = _hingeJointStore.GetHingeAxisWorldSpaceAtIndex(i);

            // Compute the impulse P = J^T * lambda of the rotation constraint.
            glm::vec3 rotationImpulse = -b2CrossA1 * impulseRotation.x - _hingeJointStore.GetC2CrossA1AtIndex(i) * impulseRotation.y;

            // Compute the impulse P = J^T * lambda of both limits.
            const glm::vec3 limitsImpulse = (impulseUpperLimit - impulseLowerLimit) * a1;

            // Compute the impulse P = J^T * lambda of the motor.
            const glm::vec3 motorImpulse = -_hingeJointStore.GetImpulseMotorAtIndex(i) * a1;

            // Compute the impulse P = J^T * lambda of the translation constraint for body 1.
            glm::vec3 linearImpulseBody1 = -impulseTranslation;
            glm::vec3 angularImpulseBody1 = glm::cross(impulseTranslation, _hingeJointStore.GetR1WorldAtIndex(i));

            // Add the impulses of the rotation constraint, the limits and the motor for body 1.
            angularImpulseBody1 += rotationImpulse;
            angularImpulseBody1 += limitsImpulse;
            angularImpulseBody1 += motorImpulse;

            // Apply the impulses to body 1.
            const glm::vec3 &linearLockAxisFactorBodyOne = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &angularLockAxisFactorBodyOne = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 newV1 = v1 + invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
            const glm::vec3 newW1 = w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyOneIndex, newV1);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, newW1);

            // Compute the impulse P = J^T * lambda of the translation constraint for body 2.
            glm::vec3 angularImpulseBody2 = glm::cross(-impulseTranslation, _hingeJointStore.GetR2WorldAtIndex(i));

            // Add the impulses of the rotation constraint, the limits and the motor for body 2. They are the opposite
            // of those of body 1.
            angularImpulseBody2 += -rotationImpulse;
            angularImpulseBody2 += -limitsImpulse;
            angularImpulseBody2 += -motorImpulse;

            // Apply the impulses to body 2.
            const glm::vec3 &linearLockAxisFactorBodyTwo = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 &angularLockAxisFactorBodyTwo = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 newV2 = v2 + invM2 * linearLockAxisFactorBodyTwo * impulseTranslation;
            const glm::vec3 newW2 = w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyTwoIndex, newV2);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, newW2);
        }
    }

    void HingeJointSolverSystem::SolveVelocityConstraint(Timestep timestep) {
        // Solve the limits, the motor, the rotation constraint and the translation constraint in this order. v1, v2, w1
        // and w2 are references to the velocities in the store, so each constraint sees the changes of the ones before
        // it (sequential impulses).
        VASSERT(_jointIndices.size() == _hingeJointStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before SolveVelocityConstraint().");

        for (size_t i = 0; i < _hingeJointStore.GetActiveComponentCount(); ++i) {
            const size_t bodyOneIndex = _jointIndices[i].BodyOneIndex;
            const size_t bodyTwoIndex = _jointIndices[i].BodyTwoIndex;

            const glm::vec3 &v1 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &v2 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyTwoIndex);
            const glm::vec3 &w1 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &w2 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyTwoIndex);

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);

            const glm::mat3 &invI1 = _hingeJointStore.GetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i);
            const glm::mat3 &invI2 = _hingeJointStore.GetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i);

            const glm::vec3 &r1 = _hingeJointStore.GetR1WorldAtIndex(i);
            const glm::vec3 &r2 = _hingeJointStore.GetR2WorldAtIndex(i);

            const glm::vec3 &a1 = _hingeJointStore.GetHingeAxisWorldSpaceAtIndex(i);

            const glm::vec3 &linearLockAxisFactorBodyOne = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &linearLockAxisFactorBodyTwo = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 &angularLockAxisFactorBodyOne = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &angularLockAxisFactorBodyTwo = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex);

            // The limits and the motor act around the same axis, so they share this inverse mass.
            const f32 invKLimitMotor = _hingeJointStore.GetInverseMassMatrixLimitMotorAtIndex(i);

            // --------------- Limits Constraints --------------- //

            if (_hingeJointStore.IsLimitEnabledAtIndex(i)) {
                // The angle must be at least the lower limit. The accumulated impulse can't become negative, because
                // the limit can only increase the angle.
                if (_hingeJointStore.GetIsLowerLimitViolatedAtIndex(i)) {
                    const f32 JvLowerLimit = glm::dot(w2 - w1, a1);
                    f32 deltaLambdaLower = invKLimitMotor * (-JvLowerLimit - _hingeJointStore.GetBiasLowerLimitAtIndex(i));
                    const f32 currentImpulseLowerLimit = _hingeJointStore.GetImpulseLowerLimitAtIndex(i);
                    const f32 newImpulseLowerLimit = std::max(currentImpulseLowerLimit + deltaLambdaLower, f32(0.0));

                    _hingeJointStore.SetImpulseLowerLimitAtIndex(i, newImpulseLowerLimit);
                    // Only apply the part that was really added to the accumulated impulse.
                    deltaLambdaLower = newImpulseLowerLimit - currentImpulseLowerLimit;

                    const glm::vec3 angularImpulseBody1 = -deltaLambdaLower * a1;
                    _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1));

                    const glm::vec3 angularImpulseBody2 = deltaLambdaLower * a1;
                    _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2));
                }

                // The upper limit works like the lower one in the opposite direction. Its accumulated impulse can't
                // become negative either.
                if (_hingeJointStore.GetIsUpperLimitViolatedAtIndex(i)) {
                    const f32 JvUpperLimit = -glm::dot(w2 - w1, a1);
                    f32 deltaLambdaUpper = invKLimitMotor * (-JvUpperLimit - _hingeJointStore.GetBiasUpperLimitAtIndex(i));
                    const f32 currentImpulseUpperLimit = _hingeJointStore.GetImpulseUpperLimitAtIndex(i);
                    const f32 newImpulseUpperLimit = std::max(currentImpulseUpperLimit + deltaLambdaUpper, f32(0.0));

                    _hingeJointStore.SetImpulseUpperLimitAtIndex(i, newImpulseUpperLimit);
                    deltaLambdaUpper = newImpulseUpperLimit - currentImpulseUpperLimit;

                    const glm::vec3 angularImpulseBody1 = deltaLambdaUpper * a1;
                    _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1));

                    const glm::vec3 angularImpulseBody2 = -deltaLambdaUpper * a1;
                    _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2));
                }
            }

            // --------------- Motor --------------- //

            if (_hingeJointStore.IsMotorEnabledAtIndex(i)) {
                // The motor drives the angular speed of body 2 relative to body 1 around a1 to the motor speed. The
                // torque of the motor limits the accumulated impulse (impulse = torque * duration).
                const f32 JvMotor = glm::dot(a1, w2 - w1);
                const f32 maxMotorImpulse = _hingeJointStore.GetMaxMotorTorqueAtIndex(i) * timestep.GetSeconds();
                f32 deltaLambdaMotor = invKLimitMotor * (_hingeJointStore.GetMotorSpeedAtIndex(i) - JvMotor);
                const f32 currentMotorImpulse = _hingeJointStore.GetImpulseMotorAtIndex(i);
                const f32 newMotorImpulse = std::clamp(currentMotorImpulse + deltaLambdaMotor, -maxMotorImpulse, maxMotorImpulse);

                _hingeJointStore.SetImpulseMotorAtIndex(i, newMotorImpulse);
                deltaLambdaMotor = newMotorImpulse - currentMotorImpulse;

                const glm::vec3 angularImpulseBody1 = -deltaLambdaMotor * a1;
                _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1));

                const glm::vec3 angularImpulseBody2 = deltaLambdaMotor * a1;
                _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2));
            }

            // --------------- Joint Rotation Constraints --------------- //

            // The rotation constraint keeps a1 and a2 parallel. b2CrossA1 and c2CrossA1 are its Jacobian.
            const glm::vec3 &b2CrossA1 = _hingeJointStore.GetB2CrossA1AtIndex(i);
            const glm::vec3 &c2CrossA1 = _hingeJointStore.GetC2CrossA1AtIndex(i);
            const glm::vec3 relativeAngularVelocity = w2 - w1;
            const glm::vec2 JvRotation(glm::dot(b2CrossA1, relativeAngularVelocity), glm::dot(c2CrossA1, relativeAngularVelocity));
            glm::vec2 deltaLambdaRotation =
                _hingeJointStore.GetInverseMassRotationMatrixAtIndex(i) * (-JvRotation - _hingeJointStore.GetRotationBiasAtIndex(i));

            // This constraint acts in both directions, so its impulse has no limit.
            _hingeJointStore.SetImpulseRotationAtIndex(i, _hingeJointStore.GetImpulseRotationAtIndex(i) + deltaLambdaRotation);

            glm::vec3 angularImpulseBody1 = -b2CrossA1 * deltaLambdaRotation.x - c2CrossA1 * deltaLambdaRotation.y;
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1));

            glm::vec3 angularImpulseBody2 = b2CrossA1 * deltaLambdaRotation.x + c2CrossA1 * deltaLambdaRotation.y;
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2));

            // --------------- Joint Translation Constraints --------------- //

            // The translation constraint brings the relative velocity of the anchor points to zero, which is v2 + w2 x
            // r2 - v1 - w1 x r1.
            const glm::vec3 JvTranslation = v2 + glm::cross(w2, r2) - v1 - glm::cross(w1, r1);
            const glm::vec3 deltaLambdaTranslation =
                _hingeJointStore.GetInverseMassTranslationMatrixAtIndex(i) * (-JvTranslation - _hingeJointStore.GetTranslationBiasAtIndex(i));
            _hingeJointStore.SetImpulseTranslationAtIndex(i, _hingeJointStore.GetImpulseTranslationAtIndex(i) + deltaLambdaTranslation);

            // Apply the impulse to body 1. Its linear part is -P and its angular part is r1 x P.
            const glm::vec3 linearImpulseBody1 = -deltaLambdaTranslation;
            angularImpulseBody1 = glm::cross(deltaLambdaTranslation, r1);
            const glm::vec3 newV1 = v1 + invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
            const glm::vec3 newW1 = w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyOneIndex, newV1);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, newW1);

            // Apply the opposite impulse to body 2. Its linear part is +P and its angular part is -r2 x P.
            angularImpulseBody2 = -glm::cross(deltaLambdaTranslation, r2);
            const glm::vec3 newV2 = v2 + invM2 * linearLockAxisFactorBodyTwo * deltaLambdaTranslation;
            const glm::vec3 newW2 = w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyTwoIndex, newV2);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, newW2);
        }
    }

    void HingeJointSolverSystem::SolvePositionConstraint() {
        // Move and rotate the bodies to correct the error that the velocity solver has left. The bodies have moved
        // since InitializeBeforeSolving(), so everything that depends on their orientation has to be computed again.
        VASSERT(_jointIndices.size() == _hingeJointStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before SolvePositionConstraint().");

        for (size_t i = 0; i < _hingeJointStore.GetActiveComponentCount(); ++i) {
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
            const glm::vec3 &linearLockAxisFactorBodyOne = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &linearLockAxisFactorBodyTwo = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 &angularLockAxisFactorBodyOne = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &angularLockAxisFactorBodyTwo = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex);

            // Compute the inverse inertia tensors in world space again, because earlier iterations may have rotated the
            // bodies.
            glm::mat3 invI1;
            glm::mat3 invI2;

            ComputeWorldSpaceInertiaTensorInverse(glm::mat3_cast(q1), invI1Local, invI1);
            ComputeWorldSpaceInertiaTensorInverse(glm::mat3_cast(q2), invI2Local, invI2);

            _hingeJointStore.SetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i, invI1);
            _hingeJointStore.SetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i, invI2);

            // Compute the vectors from the centers of mass to the anchor points from the current orientations.
            const glm::vec3 r1 =
                q1 * (_hingeJointStore.GetLocalSpaceAnchorPointOnBodyOneAtIndex(i) - _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyOneIndex));
            const glm::vec3 r2 =
                q2 * (_hingeJointStore.GetLocalSpaceAnchorPointOnBodyTwoAtIndex(i) - _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyTwoIndex));

            _hingeJointStore.SetR1WorldAtIndex(i, r1);
            _hingeJointStore.SetR2WorldAtIndex(i, r2);

            // Compute the hinge axes and the vectors b2 and c2 again. InitializeBeforeSolving() explains them.
            const glm::vec3 a1 = glm::normalize(q1 * _hingeJointStore.GetHingeAxisInBodyOneLocalSpaceAtIndex(i));
            const glm::vec3 a2 = glm::normalize(q2 * _hingeJointStore.GetHingeAxisInBodyTwoLocalSpaceAtIndex(i));
            const glm::vec3 b2 = GetOrthogonalUnitVector(a2);
            const glm::vec3 c2 = glm::cross(a2, b2);
            const glm::vec3 b2CrossA1 = glm::cross(b2, a1);
            const glm::vec3 c2CrossA1 = glm::cross(c2, a1);

            _hingeJointStore.SetHingeAxisWorldSpaceAtIndex(i, a1);
            _hingeJointStore.SetB2CrossA1AtIndex(i, b2CrossA1);
            _hingeJointStore.SetC2CrossA1AtIndex(i, c2CrossA1);

            // Compute the angle from the current orientations, and check whether it is beyond one of the limits.
            const f32 hingeAngle = ComputeCurrentHingeAngleAtIndex(i, q1, q2);
            const f32 lowerLimitError = hingeAngle - _hingeJointStore.GetLowerLimitAtIndex(i);
            const f32 upperLimitError = _hingeJointStore.GetUpperLimitAtIndex(i) - hingeAngle;
            const bool lowerLimitViolated = lowerLimitError <= 0;
            const bool upperLimitViolated = upperLimitError <= 0;
            _hingeJointStore.SetIsLowerLimitViolatedAtIndex(i, lowerLimitViolated);
            _hingeJointStore.SetIsUpperLimitViolatedAtIndex(i, upperLimitViolated);

            // --------------- Limits Constraints --------------- //

            if (_hingeJointStore.IsLimitEnabledAtIndex(i)) {
                // Both limits share the inverse mass 1 / (a1 . I1 * a1 + a1 . I2 * a1).
                f32 invKLimitMotor = f32(0.0);

                if (lowerLimitViolated || upperLimitViolated) {
                    const f32 kLimitMotor = glm::dot(a1, invI1 * a1) + glm::dot(a1, invI2 * a1);
                    invKLimitMotor = (kLimitMotor > f32(0.0)) ? f32(1.0) / kLimitMotor : f32(0.0);
                    _hingeJointStore.SetInverseMassMatrixLimitMotorAtIndex(i, invKLimitMotor);
                }

                // The angle is below the lower limit, so rotate the bodies around a1 in opposite directions until it
                // isn't anymore. The derivative of the orientation is 0.5 * (0, w) * q.
                if (lowerLimitViolated) {
                    const f32 lambdaLowerLimit = invKLimitMotor * (-lowerLimitError);

                    const glm::vec3 angularImpulseBody1 = -lambdaLowerLimit * a1;
                    const glm::vec3 w1 = angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
                    const glm::quat newQ1 = glm::normalize(q1 + glm::quat(0, w1) * q1 * f32(0.5));
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, newQ1);

                    const glm::vec3 angularImpulseBody2 = lambdaLowerLimit * a1;
                    const glm::vec3 w2 = angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
                    const glm::quat newQ2 = glm::normalize(q2 + glm::quat(0, w2) * q2 * f32(0.5));
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, newQ2);
                }

                // The angle is above the upper limit, so rotate the bodies the other way around.
                if (upperLimitViolated) {
                    const f32 lambdaUpperLimit = invKLimitMotor * (-upperLimitError);

                    const glm::vec3 angularImpulseBody1 = lambdaUpperLimit * a1;
                    const glm::vec3 w1 = angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
                    const glm::quat newQ1 = glm::normalize(q1 + glm::quat(0, w1) * q1 * f32(0.5));
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, newQ1);

                    const glm::vec3 angularImpulseBody2 = -lambdaUpperLimit * a1;
                    const glm::vec3 w2 = angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
                    const glm::quat newQ2 = glm::normalize(q2 + glm::quat(0, w2) * q2 * f32(0.5));
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, newQ2);
                }
            }

            // --------------- Rotation Constraints --------------- //

            // Compute the mass matrix K = J * M^-1 * J^T of the 2 rotation constraints and invert it. Only three of the
            // four elements have to be computed, because K is symmetric (el21 == el12).
            const glm::vec3 invI1B2CrossA1 = invI1 * b2CrossA1;
            const glm::vec3 invI1C2CrossA1 = invI1 * c2CrossA1;
            const glm::vec3 invI2B2CrossA1 = invI2 * b2CrossA1;
            const glm::vec3 invI2C2CrossA1 = invI2 * c2CrossA1;
            const f32 el11 = glm::dot(b2CrossA1, invI1B2CrossA1) + glm::dot(b2CrossA1, invI2B2CrossA1);
            const f32 el12 = glm::dot(b2CrossA1, invI1C2CrossA1) + glm::dot(b2CrossA1, invI2C2CrossA1);
            const f32 el22 = glm::dot(c2CrossA1, invI1C2CrossA1) + glm::dot(c2CrossA1, invI2C2CrossA1);
            const glm::mat2 kRotation(el11, el12, el12, el22);

            // If the matrix is singular, skip the correction. If neither of the bodies is dynamic, the inverse stays at
            // zero, so the correction is zero as well.
            glm::mat2 invKRotation(0.0f);
            _hingeJointStore.SetInverseMassRotationMatrixAtIndex(i, invKRotation);
            const f32 kRotationDet = glm::determinant(kRotation);

            if (VE_K_MACHINE_EPSILON < std::abs(kRotationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    invKRotation = InverseMat2(kRotation, kRotationDet);
                    _hingeJointStore.SetInverseMassRotationMatrixAtIndex(i, invKRotation);
                }

                // The error is dot(a1, b2) and dot(a1, c2), which are both zero if the hinge axes are parallel. Solve K
                // * lambda = -error and rotate the bodies in opposite directions.
                const glm::vec2 errorRotation = glm::vec2(glm::dot(a1, b2), glm::dot(a1, c2));
                const glm::vec2 lambdaRotation = invKRotation * (-errorRotation);
                const glm::vec3 angularImpulseBody1 = -b2CrossA1 * lambdaRotation.x - c2CrossA1 * lambdaRotation.y;
                const glm::vec3 w1 = angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
                const glm::quat newQ1 = glm::normalize(q1 + glm::quat(0, w1) * q1 * f32(0.5));
                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, newQ1);

                const glm::vec3 angularImpulseBody2 = b2CrossA1 * lambdaRotation.x + c2CrossA1 * lambdaRotation.y;
                const glm::vec3 w2 = angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
                const glm::quat newQ2 = glm::normalize(q2 + glm::quat(0, w2) * q2 * f32(0.5));
                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, newQ2);
            }

            // --------------- Translation Constraints --------------- //

            // A cross product r x v is the same as the matrix product SkewSymmetric(r) * v, which the mass matrix
            // needs.
            const glm::mat3 skewR1 = SkewSymmetric(r1);
            const glm::mat3 skewR2 = SkewSymmetric(r2);

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);
            const f32 sumInvMass = invM1 + invM2;

            // Compute the mass matrix K = J * M^-1 * J^T of the 3 translation constraints and invert it.
            const glm::mat3 kTranslation = glm::mat3(sumInvMass) + skewR1 * invI1 * glm::transpose(skewR1) + skewR2 * invI2 * glm::transpose(skewR2);

            // Skip the correction in the same cases as above.
            glm::mat3 invKTranslation(0.0f);
            _hingeJointStore.SetInverseMassTranslationMatrixAtIndex(i, invKTranslation);
            const f32 kTranslationDet = glm::determinant(kTranslation);

            if (VE_K_MACHINE_EPSILON < std::abs(kTranslationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    invKTranslation = InverseMat3(kTranslation, kTranslationDet);
                    _hingeJointStore.SetInverseMassTranslationMatrixAtIndex(i, invKTranslation);
                }

                // The error is the distance between the two anchor points. Solve K * lambda = -error.
                const glm::vec3 &x1 = _rigidBodyStore.GetConstrainedPositionAtIndex(bodyOneIndex);
                const glm::vec3 &x2 = _rigidBodyStore.GetConstrainedPositionAtIndex(bodyTwoIndex);

                const glm::vec3 errorTranslation = x2 + r2 - x1 - r1;
                const glm::vec3 lambdaTranslation = invKTranslation * (-errorTranslation);

                // Use the impulse as a velocity to correct the position and orientation of body 1. Its linear part is
                // -P and its angular part is r1 x P. The derivative of the orientation is 0.5 * (0, w) * q.
                const glm::vec3 linearImpulseBody1 = -lambdaTranslation;
                const glm::vec3 angularImpulseBody1 = glm::cross(lambdaTranslation, r1);
                const glm::vec3 v1 = invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
                const glm::vec3 w1 = angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
                const glm::quat newQ1 = glm::normalize(q1 + glm::quat(0, w1) * q1 * f32(0.5));
                _rigidBodyStore.SetConstrainedPositionAtIndex(bodyOneIndex, x1 + v1);
                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, newQ1);

                // Correct body 2 with the opposite impulse. Its linear part is +P and its angular part is -r2 x P.
                const glm::vec3 angularImpulseBody2 = -glm::cross(lambdaTranslation, r2);
                const glm::vec3 v2 = invM2 * linearLockAxisFactorBodyTwo * lambdaTranslation;
                const glm::vec3 w2 = angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
                const glm::quat newQ2 = glm::normalize(q2 + glm::quat(0, w2) * q2 * f32(0.5));
                _rigidBodyStore.SetConstrainedPositionAtIndex(bodyTwoIndex, x2 + v2);
                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, newQ2);
            }
        }
    }

    f32 HingeJointSolverSystem::ComputeCurrentHingeAngleAtIndex(size_t jointComponentIndex,
                                                                const glm::quat &bodyOneOrientation,
                                                                const glm::quat &bodyTwoOrientation) {
        f32 hingeAngle;

        // Compute the current rotation from body 1 to body 2.
        const glm::quat currentOrientationDiff = glm::normalize(bodyTwoOrientation * glm::inverse(bodyOneOrientation));

        // Remove the initial rotation, so that only the rotation since the joint was created is left.
        const glm::quat relativeRotation =
            glm::normalize(currentOrientationDiff * _hingeJointStore.GetInitialOrientationDifferenceInverseAtIndex(jointComponentIndex));

        // A rotation by theta around a unit vector is the quaternion q = [cos(theta/2); sin(theta/2) * axis]. So q.w is
        // cos(theta/2), and the length of the vector part is |sin(theta/2)|. q and -q are the same rotation. If the
        // axis of q points against the hinge axis, use -q, which only changes the sign of cos(theta/2). OpenTissue
        // (http://www.opentissue.org) does the same.
        const f32 cosHalfAngle = relativeRotation.w;
        const glm::vec3 relativeRotationToVec3 = glm::vec3(relativeRotation.x, relativeRotation.y, relativeRotation.z);
        const f32 sinHalfAngleAbs = glm::length(relativeRotationToVec3);

        // The dot product tells whether the rotation axis and the hinge axis point in the same direction.
        const f32 dotProduct = glm::dot(relativeRotationToVec3, _hingeJointStore.GetHingeAxisWorldSpaceAtIndex(jointComponentIndex));

        // They point in the same direction.
        if (dotProduct >= f32(0.0)) {
            hingeAngle = f32(2.0) * std::atan2(sinHalfAngleAbs, cosHalfAngle);
        } else {
            hingeAngle = f32(2.0) * std::atan2(sinHalfAngleAbs, -cosHalfAngle);
        }

        // Convert the angle from the range [0; 2 * pi] to the range [-pi; pi].
        hingeAngle = computeNormalizedAngle(hingeAngle);

        // Return the equivalent angle that is closest to the limits.
        return computeCorrespondingAngleNearLimits(
            hingeAngle, _hingeJointStore.GetLowerLimitAtIndex(jointComponentIndex), _hingeJointStore.GetUpperLimitAtIndex(jointComponentIndex));
    }

    f32 HingeJointSolverSystem::computeNormalizedAngle(f32 angle) const {
        // Convert the angle to the range [-2 * pi, 2 * pi].
        angle = std::fmod(angle, TWICE_PI);

        // Convert the angle to the range [-pi, pi].
        if (angle < -std::numbers::pi_v<f32>) {
            return angle + TWICE_PI;
        } else if (angle > std::numbers::pi_v<f32>) {
            return angle - TWICE_PI;
        } else {
            return angle;
        }
    }

    f32 HingeJointSolverSystem::computeCorrespondingAngleNearLimits(f32 inputAngle, f32 lowerLimitAngle, f32 upperLimitAngle) const {
        // Without a range between the limits, there is nothing to compare the angle with.
        if (upperLimitAngle <= lowerLimitAngle) {
            return inputAngle;
        } else if (inputAngle > upperLimitAngle) {
            // The angle is above the upper limit. If it is closer to the lower limit after subtracting a full turn,
            // return that angle.
            f32 diffToUpperLimit = std::abs(computeNormalizedAngle(inputAngle - upperLimitAngle));
            f32 diffToLowerLimit = std::abs(computeNormalizedAngle(inputAngle - lowerLimitAngle));

            return (diffToUpperLimit > diffToLowerLimit) ? (inputAngle - TWICE_PI) : inputAngle;
        } else if (inputAngle < lowerLimitAngle) {
            // The angle is below the lower limit. If it is closer to the upper limit after adding a full turn, return
            // that angle.
            f32 diffToUpperLimit = std::abs(computeNormalizedAngle(upperLimitAngle - inputAngle));
            f32 diffToLowerLimit = std::abs(computeNormalizedAngle(lowerLimitAngle - inputAngle));

            return (diffToUpperLimit > diffToLowerLimit) ? inputAngle : (inputAngle + TWICE_PI);
        } else {
            // The angle already lies within the limits.
            return inputAngle;
        }
    }

} // namespace Vulkyrie
