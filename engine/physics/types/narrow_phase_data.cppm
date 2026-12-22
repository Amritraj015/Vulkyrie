export module vulkyrie.physics.types.narrow_phase_data;

import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.components.transform_component_store;
import vulkyrie.physics.physics_constants;
import vulkyrie.physics.types.contact_point_data;
import vulkyrie.physics.types.last_frame_collision_data;

export namespace Vulkyrie {

    struct NarrowPhaseData final {
        NarrowPhaseData(u64 pairID,
                        Entity colliderOneEntity,
                        Entity colliderTwoEntity,
                        Vulkyrie::LastFrameCollisionData &lastFrameCollisionInfo,
                        CollisionShape &shapeOne,
                        CollisionShape &shapeTwo,
                        const TransformComponent &shapeOneToWorldTransform,
                        const TransformComponent &shapeTwoToWorldTransform,
                        bool reportContacts)
            : ShapeOneToWorldTransform(shapeOneToWorldTransform)
            , ShapeTwoToWorldTransform(shapeTwoToWorldTransform)
            , LastFrameCollisionData(lastFrameCollisionInfo)
            , ColliderOneEntity(colliderOneEntity)
            , ColliderTwoEntity(colliderTwoEntity)
            , ShapeOne(shapeOne)
            , ShapeTwo(shapeTwo)
            , OverlappingPairID(pairID)
            , ContactPointCount(0)
            , ReportContacts(reportContacts)
            , IsColliding(false) {
        }

        ~NarrowPhaseData() = default;

        ContactPointData ContactPoints[MAX_CONTACT_POINTS_PER_PAIR_IN_NARROW_PHASE];
        TransformComponent ShapeOneToWorldTransform;
        TransformComponent ShapeTwoToWorldTransform;
        Vulkyrie::LastFrameCollisionData &LastFrameCollisionData;
        Entity ColliderOneEntity;
        Entity ColliderTwoEntity;
        CollisionShape &ShapeOne;
        CollisionShape &ShapeTwo;
        u64 OverlappingPairID;
        u8 ContactPointCount;
        bool ReportContacts;
        bool IsColliding;
    };

} // namespace Vulkyrie
