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

    SliderJointSolverSystem::SliderJointSolverSystem(RigidBodyComponentStore &rigidBodyStore,
                                                     TransformComponentStore &transformStore,
                                                     JointComponentStore &jointStore,
                                                     SliderJointComponentStore &sliderJointStore,
                                                     bool &enableWarmStartup)
        : _rigidBodyStore(rigidBodyStore)
        , _transformStore(transformStore)
        , _jointStore(jointStore)
        , _sliderJointStore(sliderJointStore)
        , _enableWarmStartup(enableWarmStartup) {
    }

    void SliderJointSolverSystem::InitializeBeforeSolving(f32 biasFactor) {
        // Compute everything that stays the same in all iterations of the velocity solver.
        const size_t activeJointCount = _sliderJointStore.GetActiveComponentCount();
        _jointIndices.resize(activeJointCount);

        for (size_t i = 0; i < activeJointCount; ++i) {
            const Entity jointEntity = _sliderJointStore.GetEntityAtIndex(i);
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
            _sliderJointStore.SetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i, invI1);
            _sliderJointStore.SetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i, invI2);

            const glm::quat &q1 = _transformStore.GetTransform(bodyOneEntity).Rotation;
            const glm::quat &q2 = _transformStore.GetTransform(bodyTwoEntity).Rotation;

            const glm::vec3 &localAnchorPointBodyOne = _sliderJointStore.GetLocalSpaceAnchorPointOnBodyOneAtIndex(i);
            const glm::vec3 &localAnchorPointBodyTwo = _sliderJointStore.GetLocalSpaceAnchorPointOnBodyTwoAtIndex(i);

            const glm::vec3 &localCenterOfMassBodyOne = _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyOneIndex);
            const glm::vec3 &localCenterOfMassBodyTwo = _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyTwoIndex);

            // Compute the vectors from the centers of mass to the anchor points in world space.
            const glm::vec3 r1 = q1 * (localAnchorPointBodyOne - localCenterOfMassBodyOne);
            const glm::vec3 r2 = q2 * (localAnchorPointBodyTwo - localCenterOfMassBodyTwo);

            _sliderJointStore.SetR1WorldAtIndex(i, r1);
            _sliderJointStore.SetR2WorldAtIndex(i, r2);

            // Compute the slider axis in world space. n1 and n2 are orthogonal to it and to each other. The translation
            // constraint acts along them.
            const glm::vec3 sliderAxis = glm::normalize(q1 * _sliderJointStore.GetSliderAxisInBodyOneLocalSpaceAtIndex(i));
            _sliderJointStore.SetSliderAxisInWorldSpaceAtIndex(i, sliderAxis);

            const glm::vec3 n1 = GetOrthogonalUnitVector(sliderAxis);
            const glm::vec3 n2 = glm::cross(sliderAxis, n1);
            _sliderJointStore.SetN1AtIndex(i, n1);
            _sliderJointStore.SetN2AtIndex(i, n2);

            const glm::vec3 &x1 = _rigidBodyStore.GetWorldCenterOfMassAtIndex(bodyOneIndex);
            const glm::vec3 &x2 = _rigidBodyStore.GetWorldCenterOfMassAtIndex(bodyTwoIndex);

            // u is the vector from the anchor point of body 1 to the one of body 2. The bodies can move along the axis,
            // so the constraint acts on body 1 at the anchor point of body 2. Its vector from the center of mass is
            // therefore r1 + u instead of r1.
            const glm::vec3 u = x2 + r2 - x1 - r1;
            const glm::vec3 r1PlusU = r1 + u;
            const glm::vec3 r1PlusUCrossN1 = glm::cross(r1PlusU, n1);
            const glm::vec3 r1PlusUCrossN2 = glm::cross(r1PlusU, n2);
            const glm::vec3 r1PlusUCrossSliderAxis = glm::cross(r1PlusU, sliderAxis);

            // These cross products are parts of the Jacobians. The solver needs them in every iteration.
            _sliderJointStore.SetR1PlusUCrossN1AtIndex(i, r1PlusUCrossN1);
            _sliderJointStore.SetR1PlusUCrossN2AtIndex(i, r1PlusUCrossN2);
            _sliderJointStore.SetR1PlusUCrossSliderAxisAtIndex(i, r1PlusUCrossSliderAxis);

            const glm::vec3 r2CrossN1 = glm::cross(r2, n1);
            const glm::vec3 r2CrossN2 = glm::cross(r2, n2);
            const glm::vec3 r2CrossSliderAxis = glm::cross(r2, sliderAxis);
            _sliderJointStore.SetR2CrossN1AtIndex(i, r2CrossN1);
            _sliderJointStore.SetR2CrossN2AtIndex(i, r2CrossN2);
            _sliderJointStore.SetR2CrossSliderAxisAtIndex(i, r2CrossSliderAxis);

            // Check whether the joint is beyond one of its limits. If this has changed or the limit isn't exceeded,
            // reset the accumulated impulse of the limit, because it belongs to another situation.
            const f32 uDotSliderAxis = glm::dot(u, sliderAxis);
            const f32 lowerLimitError = uDotSliderAxis - _sliderJointStore.GetLowerLimitAtIndex(i);
            const f32 upperLimitError = _sliderJointStore.GetUpperLimitAtIndex(i) - uDotSliderAxis;
            const bool oldIsLowerLimitViolated = _sliderJointStore.GetIsLowerLimitViolatedAtIndex(i);
            const bool lowerLimitViolated = lowerLimitError <= 0;
            _sliderJointStore.SetIsLowerLimitViolatedAtIndex(i, lowerLimitViolated);

            if (!lowerLimitViolated || lowerLimitViolated != oldIsLowerLimitViolated) {
                _sliderJointStore.SetImpulseLowerLimitAtIndex(i, f32(0.0));
            }

            const bool oldIsUpperLimitViolated = _sliderJointStore.GetIsUpperLimitViolatedAtIndex(i);
            const bool upperLimitViolated = upperLimitError <= 0;
            _sliderJointStore.SetIsUpperLimitViolatedAtIndex(i, upperLimitViolated);

            if (!upperLimitViolated || upperLimitViolated != oldIsUpperLimitViolated) {
                _sliderJointStore.SetImpulseUpperLimitAtIndex(i, f32(0.0));
            }

            // The bias of the translation constraint corrects the distance of the anchor points along n1 and n2
            // (Baumgarte stabilization).
            if (baumgartePositionCorrection) {
                const glm::vec2 bTranslation = glm::vec2(glm::dot(u, n1) * biasFactor, glm::dot(u, n2) * biasFactor);
                _sliderJointStore.SetTranslationBiasAtIndex(i, bTranslation);
            } else {
                _sliderJointStore.SetTranslationBiasAtIndex(i, glm::vec2(0));
            }

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);
            const f32 sumInvMass = invM1 + invM2;

            // The limits and the motor act along the same axis, but only the limits can also rotate the bodies. Their
            // inverse masses are therefore different.
            if (_sliderJointStore.IsLimitEnabledAtIndex(i) && (lowerLimitViolated || upperLimitViolated)) {
                const f32 kLimit =
                    sumInvMass + glm::dot(r1PlusUCrossSliderAxis, invI1 * r1PlusUCrossSliderAxis) + glm::dot(r2CrossSliderAxis, invI2 * r2CrossSliderAxis);
                _sliderJointStore.SetInverseMassMatrixLimitAtIndex(i, kLimit > f32(0.0) ? f32(1.0) / kLimit : f32(0.0));

                // The biases of the limits correct the translation if it is beyond a limit.
                if (baumgartePositionCorrection) {
                    _sliderJointStore.SetBiasLowerLimitAtIndex(i, biasFactor * lowerLimitError);
                    _sliderJointStore.SetBiasUpperLimitAtIndex(i, biasFactor * upperLimitError);
                } else {
                    _sliderJointStore.SetBiasLowerLimitAtIndex(i, f32(0.0));
                    _sliderJointStore.SetBiasUpperLimitAtIndex(i, f32(0.0));
                }
            }

            // Compute the mass matrix K = J * M^-1 * J^T of the 2 translation constraints and invert it. Only three of
            // the four elements have to be computed, because K is symmetric (el21 == el12).
            const glm::vec3 invI1R1PlusUCrossN1 = invI1 * r1PlusUCrossN1;
            const glm::vec3 invI1R1PlusUCrossN2 = invI1 * r1PlusUCrossN2;
            const glm::vec3 invI2R2CrossN1 = invI2 * r2CrossN1;
            const glm::vec3 invI2R2CrossN2 = invI2 * r2CrossN2;
            const f32 el11 = sumInvMass + glm::dot(r1PlusUCrossN1, invI1R1PlusUCrossN1) + glm::dot(r2CrossN1, invI2R2CrossN1);
            const f32 el12 = glm::dot(r1PlusUCrossN1, invI1R1PlusUCrossN2) + glm::dot(r2CrossN1, invI2R2CrossN2);
            const f32 el22 = sumInvMass + glm::dot(r1PlusUCrossN2, invI1R1PlusUCrossN2) + glm::dot(r2CrossN2, invI2R2CrossN2);

            const glm::mat2 kTranslation(el11, el12, el12, el22);

            _sliderJointStore.SetInverseMassTranslationMatrixAtIndex(i, glm::mat2(0));
            const f32 kTranslationDet = glm::determinant(kTranslation);

            // Leave the inverse at zero if the matrix is singular or neither of the bodies is dynamic. The solver then
            // applies no impulse.
            if (VE_K_MACHINE_EPSILON < std::abs(kTranslationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    _sliderJointStore.SetInverseMassTranslationMatrixAtIndex(i, InverseMat2(kTranslation, kTranslationDet));
                }
            }

            // Compute the mass matrix of the 3 rotation constraints, which is the sum of the two inverse inertia
            // tensors, and invert it. Leave the inverse at zero in the same cases as above.
            const glm::mat3 kRotation = invI1 + invI2;
            _sliderJointStore.SetInverseMassRotationMatrixAtIndex(i, glm::mat3(0));
            const f32 kRotationDet = glm::determinant(kRotation);

            if (VE_K_MACHINE_EPSILON < std::abs(kRotationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    _sliderJointStore.SetInverseMassRotationMatrixAtIndex(i, InverseMat3(kRotation, kRotationDet));
                }
            }

            // The bias of the rotation constraint corrects the difference to the initial relative orientation. If the
            // difference is small, twice the vector part of the quaternion is approximately the rotation axis
            // multiplied by the angle.
            if (baumgartePositionCorrection) {
                const glm::quat qError = q2 * _sliderJointStore.GetInitialOrientationDifferenceInverseAtIndex(i) * glm::inverse(q1);
                _sliderJointStore.SetRotationBiasAtIndex(i, biasFactor * f32(2.0) * glm::vec3(qError.x, qError.y, qError.z));
            } else {
                _sliderJointStore.SetRotationBiasAtIndex(i, glm::vec3(0));
            }

            // Compute the inverse mass of the motor. The motor doesn't rotate the bodies, so the inertia tensors aren't
            // part of it.
            if (_sliderJointStore.IsMotorEnabledAtIndex(i)) {
                _sliderJointStore.SetInverseMassMatrixMotorAtIndex(i, sumInvMass > f32(0.0) ? f32(1.0) / sumInvMass : f32(0.0));
            }

            // Without warm starting, every step starts with impulses of zero.
            if (!_enableWarmStartup) {
                _sliderJointStore.SetImpulseTranslationAtIndex(i, glm::vec2(0.0));
                _sliderJointStore.SetImpulseRotationAtIndex(i, glm::vec3(0.0));
                _sliderJointStore.SetImpulseLowerLimitAtIndex(i, f32(0.0));
                _sliderJointStore.SetImpulseUpperLimitAtIndex(i, f32(0.0));
                _sliderJointStore.SetImpulseMotorAtIndex(i, f32(0.0));
            }
        }
    }

    void SliderJointSolverSystem::WarmStart() {
        // Start with the impulses of the previous step. Body 1 gets -P and body 2 gets +P.
        VASSERT(_jointIndices.size() == _sliderJointStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before WarmStart().");

        for (size_t i = 0; i < _sliderJointStore.GetActiveComponentCount(); ++i) {
            const size_t bodyOneIndex = _jointIndices[i].BodyOneIndex;
            const size_t bodyTwoIndex = _jointIndices[i].BodyTwoIndex;

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);

            const glm::vec3 &v1 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &v2 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyTwoIndex);
            const glm::vec3 &w1 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &w2 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyTwoIndex);

            // The lock factors are 0 for the axes that the body can't move along or rotate around.
            const glm::vec3 &linearLockAxisFactorBodyOne = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &linearLockAxisFactorBodyTwo = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 &angularLockAxisFactorBodyOne = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &angularLockAxisFactorBodyTwo = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex);

            const glm::mat3 &inertiaTensorBodyOne = _sliderJointStore.GetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i);
            const glm::mat3 &inertiaTensorBodyTwo = _sliderJointStore.GetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i);

            // The translation constraint acts along n1 and n2.
            const glm::vec3 &n1 = _sliderJointStore.GetN1AtIndex(i);
            const glm::vec3 &n2 = _sliderJointStore.GetN2AtIndex(i);

            const glm::vec3 &sliderAxis = _sliderJointStore.GetSliderAxisInWorldSpaceAtIndex(i);

            // Compute the impulse P = J^T * lambda of both limits for body 1.
            const f32 impulseLimits = _sliderJointStore.GetImpulseUpperLimitAtIndex(i) - _sliderJointStore.GetImpulseLowerLimitAtIndex(i);
            const glm::vec3 linearImpulseLimits = impulseLimits * sliderAxis;

            // Compute the impulse P = J^T * lambda of the motor.
            const glm::vec3 impulseMotor = _sliderJointStore.GetImpulseMotorAtIndex(i) * sliderAxis;

            const glm::vec2 &impulseTranslation = _sliderJointStore.GetImpulseTranslationAtIndex(i);
            const glm::vec3 &impulseRotation = _sliderJointStore.GetImpulseRotationAtIndex(i);

            // Compute the impulse P = J^T * lambda of the translation constraint for body 1.
            glm::vec3 linearImpulseBody1 = -n1 * impulseTranslation.x - n2 * impulseTranslation.y;
            glm::vec3 angularImpulseBody1 =
                -_sliderJointStore.GetR1PlusUCrossN1AtIndex(i) * impulseTranslation.x - _sliderJointStore.GetR1PlusUCrossN2AtIndex(i) * impulseTranslation.y;

            // Add the impulses of the rotation constraint, the limits and the motor for body 1.
            angularImpulseBody1 += -impulseRotation;
            linearImpulseBody1 += linearImpulseLimits;
            angularImpulseBody1 += impulseLimits * _sliderJointStore.GetR1PlusUCrossSliderAxisAtIndex(i);
            linearImpulseBody1 += impulseMotor;

            // Apply the impulses to body 1.
            const glm::vec3 newV1 = v1 + invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
            const glm::vec3 newW1 = w1 + angularLockAxisFactorBodyOne * (inertiaTensorBodyOne * angularImpulseBody1);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyOneIndex, newV1);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, newW1);

            // Compute the impulse P = J^T * lambda of the translation constraint for body 2.
            glm::vec3 linearImpulseBody2 = n1 * impulseTranslation.x + n2 * impulseTranslation.y;
            glm::vec3 angularImpulseBody2 =
                _sliderJointStore.GetR2CrossN1AtIndex(i) * impulseTranslation.x + _sliderJointStore.GetR2CrossN2AtIndex(i) * impulseTranslation.y;

            // Add the impulses of the rotation constraint, the limits and the motor for body 2. They are the opposite
            // of those of body 1.
            angularImpulseBody2 += impulseRotation;
            linearImpulseBody2 += -linearImpulseLimits;
            angularImpulseBody2 += -impulseLimits * _sliderJointStore.GetR2CrossSliderAxisAtIndex(i);
            linearImpulseBody2 += -impulseMotor;

            // Apply the impulses to body 2.
            const glm::vec3 newV2 = v2 + invM2 * linearLockAxisFactorBodyTwo * linearImpulseBody2;
            const glm::vec3 newW2 = w2 + angularLockAxisFactorBodyTwo * (inertiaTensorBodyTwo * angularImpulseBody2);
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyTwoIndex, newV2);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, newW2);
        }
    }

    void SliderJointSolverSystem::SolveVelocityConstraint(Timestep timestep) {
        // Solve the limits, the motor, the rotation constraint and the translation constraint in this order, like
        // ReactPhysics3D does. Every impulse is stored immediately, so each constraint sees the changes of the ones
        // before it.
        VASSERT(_jointIndices.size() == _sliderJointStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before SolveVelocityConstraint().");

        for (size_t i = 0; i < _sliderJointStore.GetActiveComponentCount(); ++i) {
            const size_t bodyOneIndex = _jointIndices[i].BodyOneIndex;
            const size_t bodyTwoIndex = _jointIndices[i].BodyTwoIndex;

            const glm::vec3 &v1 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &v2 = _rigidBodyStore.GetConstrainedLinearVelocityAtIndex(bodyTwoIndex);
            const glm::vec3 &w1 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyOneIndex);
            const glm::vec3 &w2 = _rigidBodyStore.GetConstrainedAngularVelocityAtIndex(bodyTwoIndex);

            const glm::vec3 &linearLockAxisFactorBodyOne = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &linearLockAxisFactorBodyTwo = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 &angularLockAxisFactorBodyOne = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &angularLockAxisFactorBodyTwo = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex);

            const glm::mat3 &invI1 = _sliderJointStore.GetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i);
            const glm::mat3 &invI2 = _sliderJointStore.GetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i);

            const glm::vec3 &n1 = _sliderJointStore.GetN1AtIndex(i);
            const glm::vec3 &n2 = _sliderJointStore.GetN2AtIndex(i);

            const glm::vec3 &r2CrossN1 = _sliderJointStore.GetR2CrossN1AtIndex(i);
            const glm::vec3 &r2CrossN2 = _sliderJointStore.GetR2CrossN2AtIndex(i);
            const glm::vec3 &r1PlusUCrossN1 = _sliderJointStore.GetR1PlusUCrossN1AtIndex(i);
            const glm::vec3 &r1PlusUCrossN2 = _sliderJointStore.GetR1PlusUCrossN2AtIndex(i);

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);

            const glm::vec3 &r2CrossSliderAxis = _sliderJointStore.GetR2CrossSliderAxisAtIndex(i);
            const glm::vec3 &r1PlusUCrossSliderAxis = _sliderJointStore.GetR1PlusUCrossSliderAxisAtIndex(i);

            const glm::vec3 &sliderAxis = _sliderJointStore.GetSliderAxisInWorldSpaceAtIndex(i);

            // --------------- Limits Constraints --------------- //

            if (_sliderJointStore.IsLimitEnabledAtIndex(i)) {
                const f32 invKLimit = _sliderJointStore.GetInverseMassMatrixLimitAtIndex(i);

                if (_sliderJointStore.GetIsLowerLimitViolatedAtIndex(i)) {
                    // Compute J * v, which is the velocity of anchor point 2 relative to anchor point 1 along the
                    // slider axis.
                    const f32 JvLowerLimit =
                        glm::dot(sliderAxis, v2) + glm::dot(r2CrossSliderAxis, w2) - glm::dot(sliderAxis, v1) - glm::dot(r1PlusUCrossSliderAxis, w1);

                    // Compute the impulse that is missing. The accumulated impulse can't become negative, because the
                    // lower limit can only push the bodies apart. Apply only the part that was really added to it.
                    f32 deltaLambdaLower = invKLimit * (-JvLowerLimit - _sliderJointStore.GetBiasLowerLimitAtIndex(i));
                    const f32 currentImpulseLowerLimit = _sliderJointStore.GetImpulseLowerLimitAtIndex(i);
                    const f32 newImpulseLowerLimit = std::max(currentImpulseLowerLimit + deltaLambdaLower, f32(0.0));
                    _sliderJointStore.SetImpulseLowerLimitAtIndex(i, newImpulseLowerLimit);
                    deltaLambdaLower = newImpulseLowerLimit - currentImpulseLowerLimit;

                    // Apply the impulse P = J^T * lambda to body 1, and the opposite impulse to body 2.
                    const glm::vec3 linearImpulseBody1 = -deltaLambdaLower * sliderAxis;
                    const glm::vec3 angularImpulseBody1 = -deltaLambdaLower * r1PlusUCrossSliderAxis;
                    _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyOneIndex, v1 + invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1);
                    _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1));

                    const glm::vec3 linearImpulseBody2 = deltaLambdaLower * sliderAxis;
                    const glm::vec3 angularImpulseBody2 = deltaLambdaLower * r2CrossSliderAxis;
                    _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyTwoIndex, v2 + invM2 * linearLockAxisFactorBodyTwo * linearImpulseBody2);
                    _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2));
                }

                if (_sliderJointStore.GetIsUpperLimitViolatedAtIndex(i)) {
                    // The upper limit works like the lower one in the opposite direction, so it pushes the bodies
                    // together.
                    const f32 JvUpperLimit =
                        glm::dot(sliderAxis, v1) + glm::dot(r1PlusUCrossSliderAxis, w1) - glm::dot(sliderAxis, v2) - glm::dot(r2CrossSliderAxis, w2);

                    f32 deltaLambdaUpper = invKLimit * (-JvUpperLimit - _sliderJointStore.GetBiasUpperLimitAtIndex(i));
                    const f32 currentImpulseUpperLimit = _sliderJointStore.GetImpulseUpperLimitAtIndex(i);
                    const f32 newImpulseUpperLimit = std::max(currentImpulseUpperLimit + deltaLambdaUpper, f32(0.0));
                    _sliderJointStore.SetImpulseUpperLimitAtIndex(i, newImpulseUpperLimit);
                    deltaLambdaUpper = newImpulseUpperLimit - currentImpulseUpperLimit;

                    const glm::vec3 linearImpulseBody1 = deltaLambdaUpper * sliderAxis;
                    const glm::vec3 angularImpulseBody1 = deltaLambdaUpper * r1PlusUCrossSliderAxis;
                    _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyOneIndex, v1 + invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1);
                    _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1));

                    const glm::vec3 linearImpulseBody2 = -deltaLambdaUpper * sliderAxis;
                    const glm::vec3 angularImpulseBody2 = -deltaLambdaUpper * r2CrossSliderAxis;
                    _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyTwoIndex, v2 + invM2 * linearLockAxisFactorBodyTwo * linearImpulseBody2);
                    _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2));
                }
            }

            // --------------- Motor --------------- //

            if (_sliderJointStore.IsMotorEnabledAtIndex(i)) {
                // Compute J * v, which is the relative velocity along the slider axis. The motor drives it to the motor
                // speed.
                const f32 JvMotor = glm::dot(sliderAxis, v1) - glm::dot(sliderAxis, v2);

                // Compute the impulse that is missing. The motor works in both directions, and its force limits the
                // accumulated impulse (impulse = force * duration).
                const f32 maxMotorImpulse = _sliderJointStore.GetMaxMotorForceAtIndex(i) * timestep.GetSeconds();
                f32 deltaLambdaMotor = _sliderJointStore.GetInverseMassMatrixMotorAtIndex(i) * (-JvMotor - _sliderJointStore.GetMotorSpeedAtIndex(i));
                const f32 currentImpulseMotor = _sliderJointStore.GetImpulseMotorAtIndex(i);
                const f32 newImpulseMotor = std::clamp(currentImpulseMotor + deltaLambdaMotor, -maxMotorImpulse, maxMotorImpulse);
                _sliderJointStore.SetImpulseMotorAtIndex(i, newImpulseMotor);
                deltaLambdaMotor = newImpulseMotor - currentImpulseMotor;

                // Apply the impulse to both bodies. It acts along the slider axis and doesn't rotate them.
                const glm::vec3 linearImpulseBody1 = deltaLambdaMotor * sliderAxis;
                _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyOneIndex, v1 + invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1);

                const glm::vec3 linearImpulseBody2 = -deltaLambdaMotor * sliderAxis;
                _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyTwoIndex, v2 + invM2 * linearLockAxisFactorBodyTwo * linearImpulseBody2);
            }

            // --------------- Rotation Constraints --------------- //

            // Compute J * v of the rotation constraint, which is the relative angular velocity. This constraint acts in
            // both directions, so its impulse has no limit.
            const glm::vec3 JvRotation = w2 - w1;
            const glm::vec3 deltaLambdaRotation =
                _sliderJointStore.GetInverseMassRotationMatrixAtIndex(i) * (-JvRotation - _sliderJointStore.GetRotationBiasAtIndex(i));
            _sliderJointStore.SetImpulseRotationAtIndex(i, _sliderJointStore.GetImpulseRotationAtIndex(i) + deltaLambdaRotation);

            // Apply the impulse to body 1, and the opposite impulse to body 2. The translation constraint below uses
            // these two variables again.
            glm::vec3 angularImpulseBody1 = -deltaLambdaRotation;
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1));

            glm::vec3 angularImpulseBody2 = deltaLambdaRotation;
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2));

            // --------------- Translation Constraints --------------- //

            // Compute J * v of the translation constraint, which is the relative velocity of the anchor points along n1
            // and n2. This constraint acts in both directions, so its impulse has no limit.
            const f32 el1 = -glm::dot(n1, v1) - glm::dot(w1, r1PlusUCrossN1) + glm::dot(n1, v2) + glm::dot(w2, r2CrossN1);
            const f32 el2 = -glm::dot(n2, v1) - glm::dot(w1, r1PlusUCrossN2) + glm::dot(n2, v2) + glm::dot(w2, r2CrossN2);
            const glm::vec2 JvTranslation(el1, el2);

            // Compute the impulse that is missing, and add it to the accumulated impulse.
            const glm::vec2 deltaLambdaTranslation =
                _sliderJointStore.GetInverseMassTranslationMatrixAtIndex(i) * (-JvTranslation - _sliderJointStore.GetTranslationBiasAtIndex(i));
            _sliderJointStore.SetImpulseTranslationAtIndex(i, _sliderJointStore.GetImpulseTranslationAtIndex(i) + deltaLambdaTranslation);

            // Apply the impulse P = J^T * lambda to body 1, and the opposite impulse to body 2.
            const glm::vec3 linearImpulseBody1 = -n1 * deltaLambdaTranslation.x - n2 * deltaLambdaTranslation.y;
            angularImpulseBody1 = -r1PlusUCrossN1 * deltaLambdaTranslation.x - r1PlusUCrossN2 * deltaLambdaTranslation.y;
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyOneIndex, v1 + invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyOneIndex, w1 + angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1));

            const glm::vec3 linearImpulseBody2 = -linearImpulseBody1;
            angularImpulseBody2 = r2CrossN1 * deltaLambdaTranslation.x + r2CrossN2 * deltaLambdaTranslation.y;
            _rigidBodyStore.SetConstrainedLinearVelocityAtIndex(bodyTwoIndex, v2 + invM2 * linearLockAxisFactorBodyTwo * linearImpulseBody2);
            _rigidBodyStore.SetConstrainedAngularVelocityAtIndex(bodyTwoIndex, w2 + angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2));
        }
    }

    void SliderJointSolverSystem::SolvePositionConstraint() {
        // Move and rotate the bodies to correct the error that the velocity solver has left. The bodies have moved
        // since InitializeBeforeSolving(), so everything that depends on their orientation has to be computed again.
        VASSERT(_jointIndices.size() == _sliderJointStore.GetActiveComponentCount(), "InitializeBeforeSolving() must run before SolvePositionConstraint().");

        for (size_t i = 0; i < _sliderJointStore.GetActiveComponentCount(); ++i) {
            const size_t jointIndex = _jointIndices[i].JointIndex;

            // Skip joints with another position correction technique.
            if (JointsPositionCorrectionTechnique::NonLinearGaussSeidel != _jointStore.GetJointsPositionCorrectionTechniqueAtIndex(jointIndex)) {
                continue;
            }

            const size_t bodyOneIndex = _jointIndices[i].BodyOneIndex;
            const size_t bodyTwoIndex = _jointIndices[i].BodyTwoIndex;

            const glm::vec3 &x1 = _rigidBodyStore.GetConstrainedPositionAtIndex(bodyOneIndex);
            const glm::vec3 &x2 = _rigidBodyStore.GetConstrainedPositionAtIndex(bodyTwoIndex);
            const glm::quat &q1 = _rigidBodyStore.GetConstrainedOrientationAtIndex(bodyOneIndex);
            const glm::quat &q2 = _rigidBodyStore.GetConstrainedOrientationAtIndex(bodyTwoIndex);

            // Compute the inverse inertia tensors in world space again, because earlier iterations may have rotated the
            // bodies.
            const glm::vec3 &invI1Local = _rigidBodyStore.GetInverseLocalInertiaTensorAtIndex(bodyOneIndex);
            const glm::vec3 &invI2Local = _rigidBodyStore.GetInverseLocalInertiaTensorAtIndex(bodyTwoIndex);

            glm::mat3 invI1;
            glm::mat3 invI2;

            ComputeWorldSpaceInertiaTensorInverse(glm::mat3_cast(q1), invI1Local, invI1);
            ComputeWorldSpaceInertiaTensorInverse(glm::mat3_cast(q2), invI2Local, invI2);

            _sliderJointStore.SetInertiaTensorOfBodyOneInWorldSpaceAtIndex(i, invI1);
            _sliderJointStore.SetInertiaTensorOfBodyTwoInWorldSpaceAtIndex(i, invI2);

            const glm::vec3 &linearLockAxisFactorBodyOne = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &linearLockAxisFactorBodyTwo = _rigidBodyStore.GetLinearLockAxisFactorAtIndex(bodyTwoIndex);
            const glm::vec3 &angularLockAxisFactorBodyOne = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyOneIndex);
            const glm::vec3 &angularLockAxisFactorBodyTwo = _rigidBodyStore.GetAngularLockAxisFactorAtIndex(bodyTwoIndex);

            const f32 invM1 = _rigidBodyStore.GetInverseMassAtIndex(bodyOneIndex);
            const f32 invM2 = _rigidBodyStore.GetInverseMassAtIndex(bodyTwoIndex);
            const f32 sumInvMass = invM1 + invM2;

            // Compute the vectors from the centers of mass to the anchor points from the current orientations.
            const glm::vec3 &localAnchorPointBodyOne = _sliderJointStore.GetLocalSpaceAnchorPointOnBodyOneAtIndex(i);
            const glm::vec3 &localAnchorPointBodyTwo = _sliderJointStore.GetLocalSpaceAnchorPointOnBodyTwoAtIndex(i);
            const glm::vec3 &localCenterOfMassBodyOne = _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyOneIndex);
            const glm::vec3 &localCenterOfMassBodyTwo = _rigidBodyStore.GetLocalCenterOfMassAtIndex(bodyTwoIndex);

            const glm::vec3 r1 = q1 * (localAnchorPointBodyOne - localCenterOfMassBodyOne);
            const glm::vec3 r2 = q2 * (localAnchorPointBodyTwo - localCenterOfMassBodyTwo);
            _sliderJointStore.SetR1WorldAtIndex(i, r1);
            _sliderJointStore.SetR2WorldAtIndex(i, r2);

            // u is the vector from the anchor point of body 1 to the one of body 2.
            const glm::vec3 u = x2 + r2 - x1 - r1;

            // Compute the slider axis, n1 and n2 from the current orientation.
            const glm::vec3 sliderAxis = glm::normalize(q1 * _sliderJointStore.GetSliderAxisInBodyOneLocalSpaceAtIndex(i));
            _sliderJointStore.SetSliderAxisInWorldSpaceAtIndex(i, sliderAxis);

            const glm::vec3 n1 = GetOrthogonalUnitVector(sliderAxis);
            const glm::vec3 n2 = glm::cross(sliderAxis, n1);

            _sliderJointStore.SetN1AtIndex(i, n1);
            _sliderJointStore.SetN2AtIndex(i, n2);

            // Check whether the current translation is beyond one of the limits.
            const f32 uDotSliderAxis = glm::dot(u, sliderAxis);
            const f32 lowerLimitError = uDotSliderAxis - _sliderJointStore.GetLowerLimitAtIndex(i);
            const f32 upperLimitError = _sliderJointStore.GetUpperLimitAtIndex(i) - uDotSliderAxis;
            const bool lowerLimitViolated = lowerLimitError <= 0;
            const bool upperLimitViolated = upperLimitError <= 0;

            _sliderJointStore.SetIsLowerLimitViolatedAtIndex(i, lowerLimitViolated);
            _sliderJointStore.SetIsUpperLimitViolatedAtIndex(i, upperLimitViolated);

            // These cross products are parts of the Jacobians of the limits and the translation constraint.
            const glm::vec3 r2CrossN1 = glm::cross(r2, n1);
            const glm::vec3 r2CrossN2 = glm::cross(r2, n2);
            const glm::vec3 r2CrossSliderAxis = glm::cross(r2, sliderAxis);

            _sliderJointStore.SetR2CrossN1AtIndex(i, r2CrossN1);
            _sliderJointStore.SetR2CrossN2AtIndex(i, r2CrossN2);
            _sliderJointStore.SetR2CrossSliderAxisAtIndex(i, r2CrossSliderAxis);

            const glm::vec3 r1PlusU = r1 + u;
            const glm::vec3 r1PlusUCrossN1 = glm::cross(r1PlusU, n1);
            const glm::vec3 r1PlusUCrossN2 = glm::cross(r1PlusU, n2);
            const glm::vec3 r1PlusUCrossSliderAxis = glm::cross(r1PlusU, sliderAxis);

            _sliderJointStore.SetR1PlusUCrossN1AtIndex(i, r1PlusUCrossN1);
            _sliderJointStore.SetR1PlusUCrossN2AtIndex(i, r1PlusUCrossN2);
            _sliderJointStore.SetR1PlusUCrossSliderAxisAtIndex(i, r1PlusUCrossSliderAxis);

            // --------------- Limits Constraints --------------- //

            if (_sliderJointStore.IsLimitEnabledAtIndex(i)) {
                // Compute the inverse mass that both limits share.
                f32 invKLimit = f32(0.0);

                if (lowerLimitViolated || upperLimitViolated) {
                    const f32 kLimit =
                        sumInvMass + glm::dot(r1PlusUCrossSliderAxis, invI1 * r1PlusUCrossSliderAxis) + glm::dot(r2CrossSliderAxis, invI2 * r2CrossSliderAxis);
                    invKLimit = kLimit > f32(0.0) ? f32(1.0) / kLimit : f32(0.0);
                    _sliderJointStore.SetInverseMassMatrixLimitAtIndex(i, invKLimit);
                }

                // Compute the correction that removes the whole error. The position solver doesn't accumulate impulses.
                if (lowerLimitViolated) {
                    const f32 lambdaLowerLimit = invKLimit * (-lowerLimitError);

                    // Apply the correction P = J^T * lambda to body 1, and the opposite one to body 2.
                    const glm::vec3 linearImpulseBody1 = -lambdaLowerLimit * sliderAxis;
                    const glm::vec3 angularImpulseBody1 = -lambdaLowerLimit * r1PlusUCrossSliderAxis;
                    const glm::vec3 v1 = invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
                    const glm::vec3 w1 = angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
                    _rigidBodyStore.SetConstrainedPositionAtIndex(bodyOneIndex, x1 + v1);
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, glm::normalize(q1 + glm::quat(0, w1) * q1 * f32(0.5)));

                    const glm::vec3 linearImpulseBody2 = lambdaLowerLimit * sliderAxis;
                    const glm::vec3 angularImpulseBody2 = lambdaLowerLimit * r2CrossSliderAxis;
                    const glm::vec3 v2 = invM2 * linearLockAxisFactorBodyTwo * linearImpulseBody2;
                    const glm::vec3 w2 = angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
                    _rigidBodyStore.SetConstrainedPositionAtIndex(bodyTwoIndex, x2 + v2);
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, glm::normalize(q2 + glm::quat(0, w2) * q2 * f32(0.5)));
                }

                // The upper limit works like the lower one in the opposite direction.
                if (upperLimitViolated) {
                    const f32 lambdaUpperLimit = invKLimit * (-upperLimitError);

                    const glm::vec3 linearImpulseBody1 = lambdaUpperLimit * sliderAxis;
                    const glm::vec3 angularImpulseBody1 = lambdaUpperLimit * r1PlusUCrossSliderAxis;
                    const glm::vec3 v1 = invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
                    const glm::vec3 w1 = angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
                    _rigidBodyStore.SetConstrainedPositionAtIndex(bodyOneIndex, x1 + v1);
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, glm::normalize(q1 + glm::quat(0, w1) * q1 * f32(0.5)));

                    const glm::vec3 linearImpulseBody2 = -lambdaUpperLimit * sliderAxis;
                    const glm::vec3 angularImpulseBody2 = -lambdaUpperLimit * r2CrossSliderAxis;
                    const glm::vec3 v2 = invM2 * linearLockAxisFactorBodyTwo * linearImpulseBody2;
                    const glm::vec3 w2 = angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
                    _rigidBodyStore.SetConstrainedPositionAtIndex(bodyTwoIndex, x2 + v2);
                    _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, glm::normalize(q2 + glm::quat(0, w2) * q2 * f32(0.5)));
                }
            }

            // --------------- Rotation Constraints --------------- //

            // Compute the mass matrix of the 3 rotation constraints, which is the sum of the two inverse inertia
            // tensors, and invert it. Leave the inverse at zero if the matrix is singular or neither of the bodies is
            // dynamic. The solver then applies no impulse.
            const glm::mat3 kRotation = invI1 + invI2;
            glm::mat3 invKRotation(0);
            _sliderJointStore.SetInverseMassRotationMatrixAtIndex(i, invKRotation);
            const f32 kRotationDet = glm::determinant(kRotation);

            if (VE_K_MACHINE_EPSILON < std::abs(kRotationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    invKRotation = InverseMat3(kRotation, kRotationDet);
                    _sliderJointStore.SetInverseMassRotationMatrixAtIndex(i, invKRotation);
                }

                // Compute how far the bodies have rotated away from the initial relative orientation, like
                // InitializeBeforeSolving() does.
                const glm::quat qError = q2 * _sliderJointStore.GetInitialOrientationDifferenceInverseAtIndex(i) * glm::inverse(q1);
                const glm::vec3 errorRotation = f32(2.0) * glm::vec3(qError.x, qError.y, qError.z);
                const glm::vec3 lambdaRotation = invKRotation * (-errorRotation);

                const glm::vec3 angularImpulseBody1 = -lambdaRotation;
                const glm::vec3 w1 = angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, glm::normalize(q1 + glm::quat(0, w1) * q1 * f32(0.5)));

                const glm::vec3 angularImpulseBody2 = lambdaRotation;
                const glm::vec3 w2 = angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, glm::normalize(q2 + glm::quat(0, w2) * q2 * f32(0.5)));
            }

            // --------------- Translation Constraints --------------- //

            // Compute the mass matrix K = J * M^-1 * J^T of the 2 translation constraints and invert it. Only three of
            // the four elements have to be computed, because K is symmetric (el21 == el12).
            const glm::vec3 invI1R1PlusUCrossN1 = invI1 * r1PlusUCrossN1;
            const glm::vec3 invI1R1PlusUCrossN2 = invI1 * r1PlusUCrossN2;
            const glm::vec3 invI2R2CrossN1 = invI2 * r2CrossN1;
            const glm::vec3 invI2R2CrossN2 = invI2 * r2CrossN2;
            const f32 el11 = sumInvMass + glm::dot(r1PlusUCrossN1, invI1R1PlusUCrossN1) + glm::dot(r2CrossN1, invI2R2CrossN1);
            const f32 el12 = glm::dot(r1PlusUCrossN1, invI1R1PlusUCrossN2) + glm::dot(r2CrossN1, invI2R2CrossN2);
            const f32 el22 = sumInvMass + glm::dot(r1PlusUCrossN2, invI1R1PlusUCrossN2) + glm::dot(r2CrossN2, invI2R2CrossN2);
            const glm::mat2 kTranslation(el11, el12, el12, el22);

            glm::mat2 invKTranslation(0);
            _sliderJointStore.SetInverseMassTranslationMatrixAtIndex(i, invKTranslation);
            const f32 kTranslationDet = glm::determinant(kTranslation);

            // Leave the inverse at zero in the same cases as above.
            if (VE_K_MACHINE_EPSILON < std::abs(kTranslationDet)) {
                if (BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyOneIndex) ||
                    BodyType::Dynamic == _rigidBodyStore.GetBodyTypeAtIndex(bodyTwoIndex)) {
                    invKTranslation = InverseMat2(kTranslation, kTranslationDet);
                    _sliderJointStore.SetInverseMassTranslationMatrixAtIndex(i, invKTranslation);
                }

                // The error is the distance of the anchor points along n1 and n2.
                const glm::vec2 errorTranslation(glm::dot(u, n1), glm::dot(u, n2));
                const glm::vec2 lambdaTranslation = invKTranslation * (-errorTranslation);

                // Apply the correction P = J^T * lambda to body 1, and the opposite one to body 2.
                const glm::vec3 linearImpulseBody1 = -n1 * lambdaTranslation.x - n2 * lambdaTranslation.y;
                const glm::vec3 angularImpulseBody1 = -r1PlusUCrossN1 * lambdaTranslation.x - r1PlusUCrossN2 * lambdaTranslation.y;
                const glm::vec3 v1 = invM1 * linearLockAxisFactorBodyOne * linearImpulseBody1;
                const glm::vec3 w1 = angularLockAxisFactorBodyOne * (invI1 * angularImpulseBody1);
                _rigidBodyStore.SetConstrainedPositionAtIndex(bodyOneIndex, x1 + v1);
                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyOneIndex, glm::normalize(q1 + glm::quat(0, w1) * q1 * f32(0.5)));

                const glm::vec3 linearImpulseBody2 = n1 * lambdaTranslation.x + n2 * lambdaTranslation.y;
                const glm::vec3 angularImpulseBody2 = r2CrossN1 * lambdaTranslation.x + r2CrossN2 * lambdaTranslation.y;
                const glm::vec3 v2 = invM2 * linearLockAxisFactorBodyTwo * linearImpulseBody2;
                const glm::vec3 w2 = angularLockAxisFactorBodyTwo * (invI2 * angularImpulseBody2);
                _rigidBodyStore.SetConstrainedPositionAtIndex(bodyTwoIndex, x2 + v2);
                _rigidBodyStore.SetConstrainedOrientationAtIndex(bodyTwoIndex, glm::normalize(q2 + glm::quat(0, w2) * q2 * f32(0.5)));
            }
        }
    }

} // namespace Vulkyrie
