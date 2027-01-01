module;

#include "vulkyrie_macros.hpp"

module vulkyrie.physics.world;

import glm;
import vulkyrie.core.constants;
import vulkyrie.core.logger;
import vulkyrie.core.time_step;
import vulkyrie.ecs.entity;
import vulkyrie.physics.components.transform_component;

namespace Vulkyrie {

    FixedJoint::FixedJoint(Entity entity, PhysicsWorld &world, const FixedJointData &jointData)
        : Joint(entity, world) {
        glm::vec3 anchorPointInBodyOneLocalSpace;
        glm::vec3 anchorPointInBodyTwoLocalSpace;

        // The transforms are needed in both cases, because the initial orientation difference is computed from them
        // below.
        TransformComponentStore &transformStore = _physicsWorld.GetTransformComponentStore();
        const TransformComponent &bodyOneTransform = transformStore.GetTransform(jointData.BodyOne->GetEntity());
        const TransformComponent &bodyTwoTransform = transformStore.GetTransform(jointData.BodyTwo->GetEntity());

        if (jointData.IsUsingLocalSpaceAnchors) {
            // The anchor points are already in local space, so use them as they are.
            anchorPointInBodyOneLocalSpace = jointData.AnchorPointInBodyOneLocalSpace;
            anchorPointInBodyTwoLocalSpace = jointData.AnchorPointInBodyTwoLocalSpace;
        } else {
            // Convert the anchor point to the local space of both bodies. This needs the full inverse transform,
            // because an inverse rotation alone would be wrong for a body that isn't at the world origin.
            anchorPointInBodyOneLocalSpace = bodyOneTransform.Inverse() * jointData.AnchorPointInWorldSpace;
            anchorPointInBodyTwoLocalSpace = bodyTwoTransform.Inverse() * jointData.AnchorPointInWorldSpace;
        }

        FixedJointComponentStore &fixedJointStore = _physicsWorld.GetFixedJointComponentStore();
        fixedJointStore.SetLocalSpaceAnchorPointOnBodyOne(_entity, anchorPointInBodyOneLocalSpace);
        fixedJointStore.SetLocalSpaceAnchorPointOnBodyTwo(_entity, anchorPointInBodyTwoLocalSpace);

        // Store the inverse of the initial relative orientation (r0^-1 = q2^-1 * q1). In every step, the solver uses it
        // to compute how far the bodies have rotated away from this orientation, and corrects it with an impulse.
        fixedJointStore.SetInitialOrientationDifferenceInverse(_entity, glm::inverse(bodyTwoTransform.Rotation) * bodyOneTransform.Rotation);
    }

    glm::vec3 FixedJoint::GetReactionForce(Timestep timestep) const {
        VASSERT(timestep.GetSeconds() > VE_K_MACHINE_EPSILON, "Timestep must be greater than VE_MACHINE_EPSILON.");

        // Divide the accumulated impulse of the translation constraint (N·s) by the duration of the step to get the
        // force (N).
        return _physicsWorld.GetFixedJointComponentStore().GetImpulseTranslation(_entity) / timestep.GetSeconds();
    }

    glm::vec3 FixedJoint::GetReactionTorque(Timestep timestep) const {
        VASSERT(timestep.GetSeconds() > VE_K_MACHINE_EPSILON, "Timestep must be greater than VE_MACHINE_EPSILON.");

        // Divide the accumulated impulse of the rotation constraint (N·m·s) by the duration of the step to get the
        // torque (N·m).
        return _physicsWorld.GetFixedJointComponentStore().GetImpulseRotation(_entity) / timestep.GetSeconds();
    }

} // namespace Vulkyrie
