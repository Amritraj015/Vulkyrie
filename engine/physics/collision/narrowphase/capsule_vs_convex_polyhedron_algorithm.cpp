module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms;

import std;
import glm;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.utilities;
import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;
import vulkyrie.physics.collision.shapes.capsule_shape;
import vulkyrie.physics.collision.shapes.convex_polyhedron_shape;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.physics_constants;
import vulkyrie.physics.types.contact_point_data;
import vulkyrie.physics.types.last_frame_collision_data;
import vulkyrie.physics.types.narrow_phase_data;

namespace Vulkyrie {

    bool CapsuleVsConvexPolyhedronAlgorithm::PerformCollisionCheck(NarrowPhaseDataBatch &batch,
                                                                   size_t batchStartIndex,
                                                                   size_t batchItemsCount,
                                                                   bool clipWithPreviousAxisIfStillColliding) {
        bool collisionDetected = false;

        // Run GJK first. Most pairs are either separated or overlap only in their collision margins, and GJK handles
        // both cases without testing every face of the polyhedron.
        GJKAlgorithm gjkAlgorithm;
        SATAlgorithm satAlgorithm(clipWithPreviousAxisIfStillColliding);

        std::vector<GJKAlgorithm::GJKResult> results;
        results.reserve(batchItemsCount);

        gjkAlgorithm.PerformCollisionCheck(batch, batchStartIndex, batchItemsCount, results);

        VASSERT(results.size() == batchItemsCount, "results size must be equal to batchItemsCount");

        for (size_t i = batchStartIndex; i < batchStartIndex + batchItemsCount; ++i) {
            NarrowPhaseData &data = batch.Data[i];

            VASSERT((data.ShapeOne.GetType() == CollisionShapeType::Capsule && data.ShapeTwo.GetType() == CollisionShapeType::ConvexPolyhedron) ||
                        (data.ShapeTwo.GetType() == CollisionShapeType::Capsule && data.ShapeOne.GetType() == CollisionShapeType::ConvexPolyhedron),
                    "Collision pair must have a capsule and a convex polyhedron shapes.");

            LastFrameCollisionData &lastFrameCollisionData = data.LastFrameCollisionData;

            // Remember which algorithm handled this pair, because the next frame continues from its result. This is GJK
            // unless the pair needs SAT below.
            lastFrameCollisionData.WasUsingGJKAlgorithm = true;
            lastFrameCollisionData.WasUsingSATAlgorithm = false;

            // The shapes overlap only in their collision margins, and GJK has found a single contact point.
            // If a face of the polyhedron is orthogonal to the contact normal, and the capsule lies flat on that face,
            // then replace this point with up to two points, one for each end of the capsule's inner segment. A capsule
            // that rests on two points is more stable.
            if (results[i] == GJKAlgorithm::GJKResult::CollideInMargin) {
                if (data.ReportContacts) {
                    VASSERT(data.ContactPointCount > 0, "Total contact points must be more than 0.");

                    ContactPointData &contactPoint = data.ContactPoints[0];
                    const bool isShapeOneCapsule = data.ShapeOne.GetType() == CollisionShapeType::Capsule;

                    const auto *capsuleShape = static_cast<CapsuleShape *>(isShapeOneCapsule ? &data.ShapeOne : &data.ShapeTwo);
                    const auto *polyhedronShape = static_cast<ConvexPolyhedronShape *>(isShapeOneCapsule ? &data.ShapeTwo : &data.ShapeOne);

                    // Search for a polyhedron face whose normal is parallel to the GJK contact normal
                    // and orthogonal to the capsule inner segment. Only the first matching face is used.
                    for (size_t f = 0; f < polyhedronShape->GetFacesCount(); ++f) {
                        const TransformComponent &polyhedronToWorld = isShapeOneCapsule ? data.ShapeTwoToWorldTransform : data.ShapeOneToWorldTransform;
                        const TransformComponent &capsuleToWorld = isShapeOneCapsule ? data.ShapeOneToWorldTransform : data.ShapeTwoToWorldTransform;

                        const glm::vec3 faceNormal = polyhedronShape->GetFaceNormal(f);
                        glm::vec3 faceNormalInWorldSpace = polyhedronToWorld.Rotation * faceNormal;

                        const f32 capsuleHalfHeight = capsuleShape->GetHalfHeight();
                        const glm::vec3 capsuleSegmentStart(0, -capsuleHalfHeight, 0);
                        const glm::vec3 capsuleSegmentEnd(0, capsuleHalfHeight, 0);
                        const glm::vec3 capsuleInnerSegmentDirection = glm::normalize(capsuleToWorld.Rotation * (capsuleSegmentEnd - capsuleSegmentStart));

                        // The contact normal points from shape one to shape two, and the normal of a face that touches
                        // the capsule points from the polyhedron to the capsule. The two must therefore be opposed if
                        // the capsule is shape one, and have the same direction if it is shape two.
                        const bool isFaceNormalInDirectionOfContactNormal = glm::dot(faceNormalInWorldSpace, contactPoint.WorldSpaceContactNormal) > 0.0f;
                        const bool isFaceNormalInContactDirection =
                            (isShapeOneCapsule && !isFaceNormalInDirectionOfContactNormal) || (!isShapeOneCapsule && isFaceNormalInDirectionOfContactNormal);

                        // Use this face only if all three conditions are true: it faces the capsule, the capsule's
                        // inner segment is parallel to it, and its normal is parallel to the contact normal.
                        if (isFaceNormalInContactDirection && AreOrthogonalVectors(faceNormalInWorldSpace, capsuleInnerSegmentDirection) &&
                            AreParallelVectors(faceNormalInWorldSpace, contactPoint.WorldSpaceContactNormal)) {

                            const TransformComponent &polyhedronToCapsuleTransform = capsuleToWorld.Inverse() * polyhedronToWorld;
                            const TransformComponent &capsuleToPolyhedronTransform = polyhedronToCapsuleTransform.Inverse();

                            // Convert the capsule inner segment endpoints into polyhedron local space for clipping.
                            const glm::vec3 capsuleSegmentStartInPolyhedronSpace = capsuleToPolyhedronTransform * capsuleSegmentStart;
                            const glm::vec3 capsuleSegmentEndInPolyhedronSpace = capsuleToPolyhedronTransform * capsuleSegmentEnd;

                            // The separating axis is the face normal expressed in capsule local space.
                            const glm::vec3 separatingAxisInCapsuleSpace = polyhedronToCapsuleTransform.Rotation * faceNormal;

                            // The contact normal must point from shape one to shape two, but the face normal points
                            // from the polyhedron to the capsule.
                            if (isShapeOneCapsule) {
                                faceNormalInWorldSpace = -faceNormalInWorldSpace;
                            }

                            // Clip the capsule segment against the face and write up to two contact points.
                            const bool contactFound = satAlgorithm.ComputeCapsulePolyhedronFaceContactPoints(f,
                                                                                                             capsuleShape->GetRadius(),
                                                                                                             *polyhedronShape,
                                                                                                             contactPoint.PenetrationDepth,
                                                                                                             polyhedronToCapsuleTransform,
                                                                                                             faceNormalInWorldSpace,
                                                                                                             separatingAxisInCapsuleSpace,
                                                                                                             capsuleSegmentStartInPolyhedronSpace,
                                                                                                             capsuleSegmentEndInPolyhedronSpace,
                                                                                                             batch,
                                                                                                             i,
                                                                                                             isShapeOneCapsule);

                            if (contactFound) {
                                break;
                            }
                        }
                    }
                }

                data.IsColliding = true;
                collisionDetected = true;
                continue;
            }

            // Deep penetration: the shapes interpenetrate beyond their margins, which GJK cannot resolve.
            // Fall back to SAT to find the minimum-penetration axis and compute accurate contact points.
            if (results[i] == GJKAlgorithm::GJKResult::Interpenetrate) {
                data.IsColliding = satAlgorithm.PerformCapsuleVsConvexPolyhedronCollisionCheck(batch, i);

                lastFrameCollisionData.WasUsingGJKAlgorithm = false;
                lastFrameCollisionData.WasUsingSATAlgorithm = true;

                if (data.IsColliding) {
                    collisionDetected = true;
                }

                // For GJKResult::Separated there is nothing to do, because data.IsColliding is already false.
            }
        }

        return collisionDetected;
    }

} // namespace Vulkyrie
