module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.world;

import std;
import glm;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.pair;
import vulkyrie.core.utilities;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.narrowphase.capsule_vs_capsule_algorithm;
import vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms;
import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;
import vulkyrie.physics.collision.narrowphase.sphere_vs_capsule_algorithm;
import vulkyrie.physics.collision.narrowphase.sphere_vs_sphere_algorithm;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.collision.shapes.concave_shape;
import vulkyrie.physics.collision.shapes.convex_shape;
import vulkyrie.physics.collision.shapes.triangle_shape;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.physics_constants;
import vulkyrie.physics.physics_world_settings;
import vulkyrie.physics.types.collision_callback;
import vulkyrie.physics.types.contact_manifold;
import vulkyrie.physics.types.contact_manifold_data;
import vulkyrie.physics.types.contact_pair;
import vulkyrie.physics.types.contact_point;
import vulkyrie.physics.types.contact_point_data;
import vulkyrie.physics.types.event_listener;
import vulkyrie.physics.types.half_edge_mesh;
import vulkyrie.physics.types.last_frame_collision_data;
import vulkyrie.physics.types.narrow_phase_algorithm;
import vulkyrie.physics.types.narrow_phase_data;
import vulkyrie.physics.types.narrow_phase_input;
import vulkyrie.physics.types.overlap_callback;

namespace Vulkyrie {

    CollisionSystem::CollisionSystem(BodyComponentStore &bodyStore,
                                     RigidBodyComponentStore &rigidBodyStore,
                                     ColliderComponentStore &colliderStore,
                                     TransformComponentStore &transformStore,
                                     const PhysicsWorldSettings &settings,
                                     HalfEdgeMesh &triangleHalfEdgeMesh)
        : _settings(settings)
        , _bodyComponentStore(bodyStore)
        , _colliderComponentStore(colliderStore)
        , _rigidBodyComponentStore(rigidBodyStore)
        , _collisionDispatch()
        , _overlappingPairs(colliderStore, _collisionDispatch)
        , _broadPhaseSystem(colliderStore, transformStore, _overlappingPairs)
        , _narrowPhaseInput()
        , _triangleHalfEdgeMesh(triangleHalfEdgeMesh) {
    }

    void CollisionSystem::RemoveCollider(Entity colliderEntity) {
        const u32 broadPhaseID = _colliderComponentStore.GetBroadPhaseID(colliderEntity);

        VASSERT(broadPhaseID != AABB_TREE_NULL_NODE, "Collider does not have a valid broad-phase ID when trying to remove it from the collision system.");
        VASSERT(_broadPhaseIDToColliderEntityMap.contains(broadPhaseID), "Broad-phase ID does not exist in the map when trying to remove a collider.");

        const std::vector<u64> &overlappingPairs = _colliderComponentStore.GetOverlappingPairs(colliderEntity);

        // Remove all overlapping pairs of this collider. Each call removes the pair from this list, so the loop ends
        // when the list is empty.
        while (overlappingPairs.size() > 0) {
            removeOverlappingPair(overlappingPairs[0], false);
        }

        // Remove the broad-phase ID to collider entity mapping for this collider.
        _broadPhaseIDToColliderEntityMap.erase(broadPhaseID);

        // This also removes it from the AABB tree and the list of moved colliders.
        _broadPhaseSystem.RemoveCollider(colliderEntity);
    }

    void CollisionSystem::AddNonCollidablePair(Entity bodyOneEntity, Entity bodyTwoEntity) {
        _nonCollidablePairs.emplace(OverlappingPairs::ComputeBodiesIndexPair(bodyOneEntity, bodyTwoEntity));

        std::vector<u64> toBeRemoved;
        const std::vector<Entity> &colliderEntities = _bodyComponentStore.GetColliders(bodyOneEntity);

        // Find the overlapping pairs of the two bodies. They must be removed, because the two bodies would otherwise
        // still collide.
        for (const Entity colliderEntity : colliderEntities) {
            const std::vector<u64> &overlappingPairs = _colliderComponentStore.GetOverlappingPairs(colliderEntity);

            for (const u64 pairID : overlappingPairs) {
                const OverlappingPair *pair = _overlappingPairs.GetOverlappingPair(pairID);

                VASSERT(nullptr != pair, "Overlapping pair ID in the overlapping pairs of a collider does not exist in the overlapping pairs manager.");

                const Entity overlappingBodyOneEntity = _colliderComponentStore.GetBodyEntity(pair->ColliderOneEntity);
                const Entity overlappingBodyTwoEntity = _colliderComponentStore.GetBodyEntity(pair->ColliderTwoEntity);

                if (overlappingBodyOneEntity == bodyTwoEntity || overlappingBodyTwoEntity == bodyTwoEntity) {
                    toBeRemoved.push_back(pairID);
                }
            }
        }

        // Remove the pairs in a second loop, because this changes the lists that the first loop reads.
        for (const u64 pairID : toBeRemoved) {
            removeOverlappingPair(pairID, true);
        }
    }

    void CollisionSystem::ReportContactsAndTriggers(EventListener *eventListener) {
        if (nullptr != eventListener) {
            // reportContacts(*(eventListener), *_currentContactPairs, *_currentContactManifolds, *_currentContactPoints, _lostContactPairs);
            reportContacts(*eventListener, *_currentContactPairs, *_currentContactPoints, _lostContactPairs);

            reportTriggers(*eventListener, _currentContactPairs, _lostContactPairs);
        }

        // TODO: Implement the following debug rendering of contacts and triggers, which can be enabled through a debug flag in the physics world.
        // Report contacts for debug rendering (if enabled)
        // if (_physicsWorld.IsDebugRenderingEnabled()) {
        //     reportDebugRenderingContacts(_currentContactPairs, _currentContactManifolds, _currentContactPoints, _lostContactPairs);
        // }

        _overlappingPairs.UpdateCollidingInLastFrame();
        _lostContactPairs.clear();
    }

    void CollisionSystem::ComputeCollisions() {
        // Broad phase: find the pairs whose bounding boxes overlap.
        computeBroadPhase();

        // Middle phase: select the algorithm for each pair. A concave shape is split into the triangles that overlap
        // the other shape.
        computeMiddlePhase(_narrowPhaseInput, true, false);

        // Narrow phase: test whether the shapes collide, and compute the potential contact points.
        computeNarrowPhase();
    }

    void CollisionSystem::CreateContacts() {
        // TODO: Create the contacts from the potential contacts of this step.
        // _currentContactManifolds->reserve(_currentContactPairs->size());
        // _currentContactPoints->reserve(_currentContactManifolds->size());
        //
        // for(size_t i = 0; i < todo; ++i) {
        //
        // }
        //
        // // Initialize the current contacts with the contacts from the previous frame (for warm starting)
        // initContactsWithPreviousOnes();
        //
        // // Compute the lost contacts (contact pairs that were colliding in previous frame but not in this one)
        // computeLostContactPairs();

        // The next step uses these buffers as its current ones. They must be empty then.
        _previousContactPoints->clear();
        _previousContactManifolds->clear();
        _previousContactPairs->clear();

        _previousPotentialContactManifoldsCount = _potentialContactManifolds.capacity();
        _previousPotentialContactPointsCount = _potentialContactPoints.capacity();

        // Reset the potential contacts
        _potentialContactManifolds.clear();
        _potentialContactPoints.clear();

        // TODO: Compute the map from contact pairs ids to contact pair for the next frame
        // computeMapPreviousContactPairs();

        // This also deletes the triangle shapes that the middle phase created for concave shapes.
        _narrowPhaseInput.Dispose();
    }

    void CollisionSystem::TestOverlap(Entity bodyOneEntity, Entity bodyTwoEntity) {
        NarrowPhaseInput narrowPhaseInput;

        // Find the pairs whose bounding boxes overlap.
        computeBroadPhase();

        std::vector<u64> concavePairs;
        std::vector<u64> convexPairs;

        // Only keep the pairs of these two bodies.
        filterOverlappingPairs(bodyOneEntity, bodyTwoEntity, convexPairs, concavePairs);

        if (convexPairs.size() > 0 || concavePairs.size() > 0) {
            // Compute middle-phase collision detection.
            computeMiddlePhaseCollisionSnapshot(convexPairs, concavePairs, narrowPhaseInput, false);

            // Compute narrow-phase collision detection.
            computeNarrowPhaseOverlapSnapshot(narrowPhaseInput, nullptr);
        }
    }

    void CollisionSystem::TestOverlap(Entity bodyEntity, OverlapCallback &callback) {
        NarrowPhaseInput narrowPhaseInput;

        // Compute broad-phase collision detection.
        computeBroadPhase();

        std::vector<u64> convexPairs;
        std::vector<u64> concavePairs;

        // Only keep the pairs of this body.
        filterOverlappingPairs(bodyEntity, convexPairs, concavePairs);

        // Test whether the shapes of these pairs really overlap, and report the result to the callback.
        if (convexPairs.size() > 0 || concavePairs.size() > 0) {

            // Compute the middle-phase collision detection
            computeMiddlePhaseCollisionSnapshot(convexPairs, concavePairs, narrowPhaseInput, false);

            // Compute the narrow-phase collision detection
            computeNarrowPhaseOverlapSnapshot(narrowPhaseInput, &callback);
        }
    }

    void CollisionSystem::TestOverlap(OverlapCallback &callback) {
        NarrowPhaseInput narrowPhaseInput;

        // Compute broad-phase collision detection.
        computeBroadPhase();

        // Compute middle-phase collision detection.
        computeMiddlePhase(narrowPhaseInput, false, true);

        // Compute narrow-phase collision detection and report overlapping shapes.
        computeNarrowPhaseOverlapSnapshot(narrowPhaseInput, &callback);
    }

    void CollisionSystem::TestCollision(Entity bodyOneEntity, Entity bodyTwoEntity, CollisionCallback &callback) {
        NarrowPhaseInput narrowPhaseInput;

        // Compute broad-phase collision detection.
        computeBroadPhase();

        // Filter overlapping pairs to get only the ones with the selected bodies involved.
        std::vector<u64> convexPairs;
        std::vector<u64> concavePairs;

        filterOverlappingPairs(bodyOneEntity, bodyTwoEntity, convexPairs, concavePairs);

        if (convexPairs.size() > 0 || concavePairs.size() > 0) {
            // Compute middle-phase collision detection.
            computeMiddlePhaseCollisionSnapshot(convexPairs, concavePairs, narrowPhaseInput, true);

            // Compute narrow-phase collision detection and report contacts.
            computeNarrowPhaseCollisionSnapshot(narrowPhaseInput, callback);
        }
    }

    void CollisionSystem::TestCollision(Entity bodyEntity, CollisionCallback &callback) {
        NarrowPhaseInput narrowPhaseInput;

        // Compute the broad-phase collision detection.
        computeBroadPhase();

        // Filter the overlapping pairs to get only the ones with the selected body involved.
        std::vector<u64> convexPairs;
        std::vector<u64> concavePairs;

        filterOverlappingPairs(bodyEntity, convexPairs, concavePairs);

        if (convexPairs.size() > 0 || concavePairs.size() > 0) {
            // Compute the middle-phase collision detection.
            computeMiddlePhaseCollisionSnapshot(convexPairs, concavePairs, narrowPhaseInput, true);

            // Compute the narrow-phase collision detection and report contacts.
            computeNarrowPhaseCollisionSnapshot(narrowPhaseInput, callback);
        }
    }

    void CollisionSystem::TestCollision(CollisionCallback &callback) {
        NarrowPhaseInput narrowPhaseInput;

        // Compute the broad-phase collision detection.
        computeBroadPhase();

        // Compute the middle-phase collision detection.
        computeMiddlePhase(narrowPhaseInput, true, true);

        // Compute the narrow-phase collision detection and report contacts.
        computeNarrowPhaseCollisionSnapshot(narrowPhaseInput, callback);
    }

    void CollisionSystem::computeBroadPhase() {
        VASSERT(_broadphaseOverlappingPairs.size() == 0, "Broad-phase overlapping pair list should be empty at the start of broad-phase computation.");

        // Find all pairs of fat AABBs that overlap and of which at least one collider has moved.
        _broadPhaseSystem.ComputeOverlappingPairs(_broadphaseOverlappingPairs);

        // Add the pairs that are new.
        updateOverlappingPairs(_broadphaseOverlappingPairs);

        // Remove the pairs that don't overlap anymore.
        removeNonOverlappingPairs();

        // The next call expects an empty list.
        _broadphaseOverlappingPairs.clear();
    }

    void CollisionSystem::computeMiddlePhase(NarrowPhaseInput &batches, bool reportContacts, bool isWorldQuery) {
        // Delete the results of the previous step for triangles that aren't tested anymore.
        _overlappingPairs.ClearObsoleteLastFrameCollisionData();

        // The enabled colliders come first in the store, so a collider is enabled if its index is less than this
        // number.
        const size_t activeColliderComponents = _colliderComponentStore.GetActiveComponentCount();

        // Add each convex pair to the batch of its narrow phase algorithm.
        for (auto &pair : _overlappingPairs.GetConvexPairs()) {
            VASSERT(_colliderComponentStore.GetBroadPhaseID(pair.ColliderOneEntity) != AABB_TREE_NULL_NODE,
                    "Collider one in a convex pair does not have a valid broad-phase ID when trying to compute middle-phase collision.");
            VASSERT(_colliderComponentStore.GetBroadPhaseID(pair.ColliderTwoEntity) != AABB_TREE_NULL_NODE,
                    "Collider two in a convex pair does not have a valid broad-phase ID when trying to compute middle-phase collision.");
            VASSERT(_colliderComponentStore.GetBroadPhaseID(pair.ColliderOneEntity) != _colliderComponentStore.GetBroadPhaseID(pair.ColliderTwoEntity),
                    "Collider one and collider two in a convex pair have the same broad-phase ID when trying to compute middle-phase collision.");

            // The narrow phase sets this to true if the shapes collide.
            pair.AreCollidingThisFrame = false;

            const Entity colliderOneEntity = pair.ColliderOneEntity;
            const Entity colliderTwoEntity = pair.ColliderTwoEntity;

            // Look up the indices once, instead of once for each property.
            const size_t colliderOneIndex = _colliderComponentStore.GetEntityIndex(colliderOneEntity);
            const size_t colliderTwoIndex = _colliderComponentStore.GetEntityIndex(colliderTwoEntity);

            const bool isColliderOneTrigger = _colliderComponentStore.IsTriggerAtIndex(colliderOneIndex);
            const bool isColliderTwoTrigger = _colliderComponentStore.IsTriggerAtIndex(colliderTwoIndex);

            const bool isWorldQueryColliderOne = _colliderComponentStore.IsQueryColliderAtIndex(colliderOneIndex);
            const bool isWorldQueryColliderTwo = _colliderComponentStore.IsQueryColliderAtIndex(colliderTwoIndex);

            const bool isColliderOneSimulationCollider = _colliderComponentStore.IsSimulationColliderAtIndex(colliderOneIndex);
            const bool isColliderTwoSimulationCollider = _colliderComponentStore.IsSimulationColliderAtIndex(colliderTwoIndex);

            const bool isColliderOneSimulationColliderOrTrigger = isColliderOneSimulationCollider || isColliderOneTrigger;
            const bool isColliderTwoSimulationColliderOrTrigger = isColliderTwoSimulationCollider || isColliderTwoTrigger;

            // A world query tests two query colliders. The simulation tests two colliders if each of them is a
            // simulation collider or a trigger.
            if ((isWorldQuery && isWorldQueryColliderOne && isWorldQueryColliderTwo) ||
                (!isWorldQuery && isColliderOneSimulationColliderOrTrigger && isColliderTwoSimulationColliderOrTrigger)) {

                const bool isBodyOneActive = colliderOneIndex < activeColliderComponents;
                const bool isBodyTwoActive = colliderTwoIndex < activeColliderComponents;

                // The simulation skips a pair if both bodies are asleep or static. A world query tests it, because the
                // user asked for it explicitly.
                if (isWorldQuery || (!isWorldQuery && (isBodyOneActive || isBodyTwoActive))) {
                    CollisionShape &colliderOneShape = _colliderComponentStore.GetCollisionShapeAtIndex(colliderOneIndex);
                    CollisionShape &colliderTwoShape = _colliderComponentStore.GetCollisionShapeAtIndex(colliderTwoIndex);

                    batches.AddNarrowPhaseTest(pair.PairID,
                                               colliderOneEntity,
                                               colliderTwoEntity,
                                               colliderOneShape,
                                               colliderTwoShape,
                                               _colliderComponentStore.GetLocalToWorldTransformAtIndex(colliderOneIndex),
                                               _colliderComponentStore.GetLocalToWorldTransformAtIndex(colliderTwoIndex),
                                               pair.NarrowPhaseAlgorithmToUse,
                                               reportContacts,
                                               pair.LastFrameCollisionInfo

                    );
                }
            }
        }

        // Add a test for each triangle of a concave shape that overlaps the other shape of its pair.
        for (auto &pair : _overlappingPairs.GetConcavePairs()) {
            VASSERT(_colliderComponentStore.GetBroadPhaseID(pair.ColliderOneEntity) != AABB_TREE_NULL_NODE,
                    "Collider one in a concave pair does not have a valid broad-phase ID when trying to compute middle-phase collision.");
            VASSERT(_colliderComponentStore.GetBroadPhaseID(pair.ColliderTwoEntity) != AABB_TREE_NULL_NODE,
                    "Collider two in a concave pair does not have a valid broad-phase ID when trying to compute middle-phase collision.");
            VASSERT(_colliderComponentStore.GetBroadPhaseID(pair.ColliderOneEntity) != _colliderComponentStore.GetBroadPhaseID(pair.ColliderTwoEntity),
                    "Collider one and collider two in a concave pair have the same broad-phase ID when trying to compute middle-phase collision.");

            // The narrow phase sets this to true if the shapes collide.
            pair.AreCollidingThisFrame = false;

            const Entity colliderOneEntity = pair.ColliderOneEntity;
            const Entity colliderTwoEntity = pair.ColliderTwoEntity;

            // Look up the indices once, instead of once for each property.
            const size_t colliderOneIndex = _colliderComponentStore.GetEntityIndex(colliderOneEntity);
            const size_t colliderTwoIndex = _colliderComponentStore.GetEntityIndex(colliderTwoEntity);

            const bool isColliderOneTrigger = _colliderComponentStore.IsTriggerAtIndex(colliderOneIndex);
            const bool isColliderTwoTrigger = _colliderComponentStore.IsTriggerAtIndex(colliderTwoIndex);

            const bool isWorldQueryColliderOne = _colliderComponentStore.IsQueryColliderAtIndex(colliderOneIndex);
            const bool isWorldQueryColliderTwo = _colliderComponentStore.IsQueryColliderAtIndex(colliderTwoIndex);

            const bool isColliderOneSimulationCollider = _colliderComponentStore.IsSimulationColliderAtIndex(colliderOneIndex);
            const bool isColliderTwoSimulationCollider = _colliderComponentStore.IsSimulationColliderAtIndex(colliderTwoIndex);

            const bool isColliderOneSimulationColliderOrTrigger = isColliderOneSimulationCollider || isColliderOneTrigger;
            const bool isColliderTwoSimulationColliderOrTrigger = isColliderTwoSimulationCollider || isColliderTwoTrigger;

            // A world query tests two query colliders. The simulation tests two colliders if each of them is a
            // simulation collider or a trigger.
            if ((isWorldQuery && isWorldQueryColliderOne && isWorldQueryColliderTwo) ||
                (!isWorldQuery && isColliderOneSimulationColliderOrTrigger && isColliderTwoSimulationColliderOrTrigger)) {

                const bool isBodyOneActive = colliderOneIndex < activeColliderComponents;
                const bool isBodyTwoActive = colliderTwoIndex < activeColliderComponents;

                // The simulation skips a pair if both bodies are asleep or static. A world query tests it, because the
                // user asked for it explicitly.
                if (isWorldQuery || (!isWorldQuery && (isBodyOneActive || isBodyTwoActive))) {
                    computeConvexVsConcaveMiddlePhase(pair, batches, reportContacts);
                }
            }
        }
    }

    void CollisionSystem::computeMiddlePhaseCollisionSnapshot(std::vector<u64> &convexPairs,
                                                              std::vector<u64> &concavePairs,
                                                              NarrowPhaseInput &batches,
                                                              bool reportContacts) {
        // Delete the results of the previous step for triangles that aren't tested anymore.
        _overlappingPairs.ClearObsoleteLastFrameCollisionData();

        // Add each convex pair to the batch of its narrow phase algorithm.
        for (const auto &pairID : convexPairs) {
            ConvexOverlappingPair &pair = _overlappingPairs.GetConvexPair(pairID);
            const Entity colliderOneEntity = pair.ColliderOneEntity;
            const Entity colliderTwoEntity = pair.ColliderTwoEntity;
            const size_t colliderOneIndex = _colliderComponentStore.GetEntityIndex(colliderOneEntity);
            const size_t colliderTwoIndex = _colliderComponentStore.GetEntityIndex(colliderTwoEntity);

            VASSERT(_colliderComponentStore.GetBroadPhaseIDAtIndex(colliderOneIndex) != AABB_TREE_NULL_NODE,
                    "Collider one in a convex pair does not have a valid broad-phase ID when trying to compute middle-phase collision snapshot.");
            VASSERT(_colliderComponentStore.GetBroadPhaseIDAtIndex(colliderTwoIndex) != AABB_TREE_NULL_NODE,
                    "Collider two in a convex pair does not have a valid broad-phase ID when trying to compute middle-phase collision snapshot.");
            VASSERT(_colliderComponentStore.GetBroadPhaseIDAtIndex(colliderOneIndex) != _colliderComponentStore.GetBroadPhaseIDAtIndex(colliderTwoIndex),
                    "Collider one and collider two in a convex pair have the same broad-phase ID when trying to compute middle-phase collision snapshot.");

            CollisionShape &colliderOneShape = _colliderComponentStore.GetCollisionShapeAtIndex(colliderOneIndex);
            CollisionShape &colliderTwoShape = _colliderComponentStore.GetCollisionShapeAtIndex(colliderTwoIndex);
            const TransformComponent &localToWorldTransformOne = _colliderComponentStore.GetLocalToWorldTransformAtIndex(colliderOneIndex);
            const TransformComponent &localToWorldTransformTwo = _colliderComponentStore.GetLocalToWorldTransformAtIndex(colliderTwoIndex);

            batches.AddNarrowPhaseTest(pairID,
                                       colliderOneEntity,
                                       colliderTwoEntity,
                                       colliderOneShape,
                                       colliderTwoShape,
                                       localToWorldTransformOne,
                                       localToWorldTransformTwo,
                                       pair.NarrowPhaseAlgorithmToUse,
                                       reportContacts,
                                       pair.LastFrameCollisionInfo);
        }

        // Add a test for each triangle of a concave shape that overlaps the other shape of its pair.
        for (const auto &pairID : concavePairs) {
            ConcaveOverlappingPair &pair = _overlappingPairs.GetConcavePair(pairID);

            VASSERT(_colliderComponentStore.GetBroadPhaseID(pair.ColliderOneEntity) != AABB_TREE_NULL_NODE,
                    "Collider one in a concave pair does not have a valid broad-phase ID when trying to compute middle-phase collision snapshot.");
            VASSERT(_colliderComponentStore.GetBroadPhaseID(pair.ColliderTwoEntity) != AABB_TREE_NULL_NODE,
                    "Collider two in a concave pair does not have a valid broad-phase ID when trying to compute middle-phase collision snapshot.");
            VASSERT(_colliderComponentStore.GetBroadPhaseID(pair.ColliderOneEntity) != _colliderComponentStore.GetBroadPhaseID(pair.ColliderTwoEntity),
                    "Collider one and collider two in a concave pair have the same broad-phase ID when trying to compute middle-phase collision snapshot.");

            computeConvexVsConcaveMiddlePhase(pair, batches, reportContacts);
        }
    }

    void CollisionSystem::computeNarrowPhase() {
        // The contacts of the last step become the previous ones.
        swapPreviousAndCurrentContacts();

        // The number of potential contacts usually changes little between two steps, so reserve as much memory as the
        // last step used.
        _potentialContactManifolds.reserve(_previousPotentialContactManifoldsCount);
        _potentialContactPoints.reserve(_previousPotentialContactPointsCount);

        // Test all pairs of the middle phase.
        testNarrowPhaseCollision(_narrowPhaseInput, true);

        // Create the contact pairs and the potential manifolds.
        processAllPotentialContacts(_narrowPhaseInput, true, _potentialContactPoints, _potentialContactManifolds, *_currentContactPairs);

        // Limit the number of manifolds of each pair and the number of contact points of each manifold, so that the
        // solver has less work.
        reducePotentialContactManifolds(*_currentContactPairs, _potentialContactManifolds, _potentialContactPoints);

        // Store the indices of the contact pairs in both of their bodies.
        addContactPairsToBodies();

        VASSERT(_currentContactManifolds->size() == 0, "Current contact manifolds should be empty at the end of narrow-phase collision detection.");
        VASSERT(_currentContactPoints->size() == 0, "Current contact points should be empty at the end of narrow-phase collision detection.");
    }

    bool CollisionSystem::computeNarrowPhaseOverlapSnapshot(NarrowPhaseInput &batches, OverlapCallback *callback) {
        // Only test whether the shapes overlap.
        bool isColliding = testNarrowPhaseCollision(batches, false);

        if (isColliding && nullptr != callback) {
            std::vector<ContactPair> contactPairs;
            std::vector<ContactPair> lostContactPairs;

            // Create a contact pair for each pair that overlaps.
            computeOverlapSnapshotContactPairs(batches, contactPairs);

            // Report these pairs.
            OverlapCallback::Data callbackData(contactPairs, lostContactPairs, false);
            (*callback).OnOverlap(callbackData);
        }

        return isColliding;
    }

    bool CollisionSystem::computeNarrowPhaseCollisionSnapshot(NarrowPhaseInput &batches, CollisionCallback &callback) {
        bool isColliding = testNarrowPhaseCollision(batches, false);

        if (isColliding) {
            std::vector<ContactPointData> potentialContactPoints;
            std::vector<ContactManifoldData> potentialContactManifolds;
            std::vector<ContactPair> contactPairs;
            std::vector<ContactPair> lostContactPairs;
            std::vector<ContactManifold> contactManifolds;
            std::vector<ContactPoint> contactPoints;

            // Create the contact pairs and the potential manifolds.
            processAllPotentialContacts(batches, true, potentialContactPoints, potentialContactManifolds, contactPairs);

            // Limit the number of manifolds and of contact points.
            reducePotentialContactManifolds(contactPairs, potentialContactManifolds, potentialContactPoints);

            // Create the final contact manifolds and contact points.
            createSnapshotContacts(contactPairs, contactManifolds, contactPoints, potentialContactManifolds, potentialContactPoints);

            // reportContacts(callback, contactPairs, contactManifolds, contactPoints, lostContactPairs);
            reportContacts(callback, contactPairs, contactPoints, lostContactPairs);
        }

        return isColliding;
    }

    void CollisionSystem::computeOverlapSnapshotContactPairs(NarrowPhaseInput &batches, std::vector<ContactPair> &contactPair) {
        std::unordered_set<u64> overlappingContactPairIDs;

        NarrowPhaseDataBatch &sphereVsSphereBatch = batches.GetSphereVsSphereBatch();
        NarrowPhaseDataBatch &sphereVsCapsuleBatch = batches.GetSphereVsCapsuleBatch();
        NarrowPhaseDataBatch &sphereVsConvexPolyhedronBatch = batches.GetSphereVsConvexPolyhedronBatch();
        NarrowPhaseDataBatch &capsuleVsCapsuleBatch = batches.GetCapsuleVsCapsuleBatch();
        NarrowPhaseDataBatch &capsuleVsConvexPolyhedronBatch = batches.GetCapsuleVsConvexPolyhedronBatch();
        NarrowPhaseDataBatch &convexPolyhedronVsConvexPolyhedronBatch = batches.GetConvexPolyhedronVsConvexPolyhedronBatch();

        // Create a contact pair for each pair that overlaps, batch by batch.
        computeOverlapSnapshotContactPairs(sphereVsSphereBatch, contactPair, overlappingContactPairIDs);
        computeOverlapSnapshotContactPairs(sphereVsCapsuleBatch, contactPair, overlappingContactPairIDs);
        computeOverlapSnapshotContactPairs(sphereVsConvexPolyhedronBatch, contactPair, overlappingContactPairIDs);
        computeOverlapSnapshotContactPairs(capsuleVsCapsuleBatch, contactPair, overlappingContactPairIDs);
        computeOverlapSnapshotContactPairs(capsuleVsConvexPolyhedronBatch, contactPair, overlappingContactPairIDs);
        computeOverlapSnapshotContactPairs(convexPolyhedronVsConvexPolyhedronBatch, contactPair, overlappingContactPairIDs);
    }

    void CollisionSystem::computeOverlapSnapshotContactPairs(NarrowPhaseDataBatch &batch,
                                                             std::vector<ContactPair> &contactPairs,
                                                             std::unordered_set<u64> overlappingContactPairIDs) const {
        // A concave shape has one entry for each of its triangles, but the pair is only reported once.
        for (size_t i = 0; i < batch.Data.size(); i++) {
            const NarrowPhaseData &data = batch.Data[i];

            if (data.IsColliding && !overlappingContactPairIDs.contains(data.OverlappingPairID)) {
                const Entity colliderOneEntity = data.ColliderOneEntity;
                const Entity colliderTwoEntity = data.ColliderTwoEntity;

                const size_t colliderOneIndex = _colliderComponentStore.GetEntityIndex(colliderOneEntity);
                const size_t colliderTwoIndex = _colliderComponentStore.GetEntityIndex(colliderTwoEntity);

                const Entity bodyOneEntity = _colliderComponentStore.GetBodyEntityAtIndex(colliderOneIndex);
                const Entity bodyTwoEntity = _colliderComponentStore.GetBodyEntityAtIndex(colliderTwoIndex);

                const bool isTrigger = _colliderComponentStore.IsTriggerAtIndex(colliderOneIndex) || _colliderComponentStore.IsTriggerAtIndex(colliderTwoIndex);
                const u32 contactPairIndex = static_cast<u32>(contactPairs.size());

                contactPairs.emplace_back(
                    data.OverlappingPairID, bodyOneEntity, bodyTwoEntity, colliderOneEntity, colliderTwoEntity, contactPairIndex, false, isTrigger);

                overlappingContactPairIDs.insert(data.OverlappingPairID);
            }

            batch.ResetContactPoints(i);
        }
    }

    void CollisionSystem::updateOverlappingPairs(const std::vector<Pair<u32, u32>> &overlappingNodes) {
        for (const auto &pair : overlappingNodes) {
            VASSERT(pair.First != AABB_TREE_NULL_NODE && pair.Second != AABB_TREE_NULL_NODE,
                    "Broad-phase overlapping pair contains an invalid broad-phase ID when trying to update overlapping pairs.");

            // A collider always overlaps itself.
            if (pair.First != pair.Second) {
                // Find the colliders that belong to the two broad phase IDs.
                const auto itBroadPhaseIDColliderEntityPairOne = _broadPhaseIDToColliderEntityMap.find(pair.First);
                const auto itBroadPhaseIDColliderEntityPairTwo = _broadPhaseIDToColliderEntityMap.find(pair.Second);

                VASSERT(itBroadPhaseIDColliderEntityPairOne != _broadPhaseIDToColliderEntityMap.end(), "Could not find Collider Entity One");
                VASSERT(itBroadPhaseIDColliderEntityPairTwo != _broadPhaseIDToColliderEntityMap.end(), "Could not find Collider Entity Two");

                const size_t colliderOneIndex = _colliderComponentStore.GetEntityIndex(itBroadPhaseIDColliderEntityPairOne->second);
                const size_t colliderTwoIndex = _colliderComponentStore.GetEntityIndex(itBroadPhaseIDColliderEntityPairTwo->second);

                const Entity bodyOneEntity = _colliderComponentStore.GetBodyEntityAtIndex(colliderOneIndex);
                const Entity bodyTwoEntity = _colliderComponentStore.GetBodyEntityAtIndex(colliderTwoIndex);

                // Colliders of the same body don't collide with each other.
                if (bodyOneEntity != bodyTwoEntity) {

                    // Skip the pair if the user has excluded the two bodies from colliding with each other.
                    const Pair<Entity, Entity> bodyPair = OverlappingPairs::ComputeBodiesIndexPair(bodyOneEntity, bodyTwoEntity);

                    if (!_nonCollidablePairs.contains(bodyPair)) {
                        // The larger ID comes first, so that the ID of the pair doesn't depend on the order of the
                        // colliders.
                        const u64 pairID = PairNumbers(std::max(pair.First, pair.Second), std::min(pair.First, pair.Second));

                        OverlappingPair *overlappingPair = _overlappingPairs.GetOverlappingPair(pairID);

                        // Add the pair if it is new.
                        if (nullptr == overlappingPair) {
                            const u16 shapeOneCollidesWithMaskBits = _colliderComponentStore.GetCollidesWithMaskBitsAtIndex(colliderOneIndex);
                            const u16 shapeTwoCollidesWithMaskBits = _colliderComponentStore.GetCollidesWithMaskBitsAtIndex(colliderTwoIndex);

                            const u16 shapeOneCollisionCategoryBits = _colliderComponentStore.GetCollisionCategoryBitsAtIndex(colliderOneIndex);
                            const u16 shapeTwoCollisionCategoryBits = _colliderComponentStore.GetCollisionCategoryBitsAtIndex(colliderTwoIndex);

                            // Each collider must accept the collision category of the other one.
                            if ((shapeOneCollidesWithMaskBits & shapeTwoCollisionCategoryBits) != 0 &&
                                (shapeTwoCollidesWithMaskBits & shapeOneCollisionCategoryBits) != 0) {

                                const bool isShapeOneConvex = _colliderComponentStore.GetCollisionShapeAtIndex(colliderOneIndex).IsConvex();
                                const bool isShapeTwoConvex = _colliderComponentStore.GetCollisionShapeAtIndex(colliderTwoIndex).IsConvex();

                                // There is no algorithm for two concave shapes, so at least one shape must be convex.
                                if (isShapeOneConvex || isShapeTwoConvex) {
                                    _overlappingPairs.AddPair(colliderOneIndex, colliderTwoIndex, isShapeOneConvex && isShapeTwoConvex);
                                }
                            }
                        } else {
                            // The pair exists already. The broad phase has just found out that it still overlaps, so
                            // removeNonOverlappingPairs() doesn't have to test it.
                            overlappingPair->RequiresCollisionCheck = false;
                        }
                    }
                }
            }
        }
    }

    void CollisionSystem::removeNonOverlappingPairs() {
        // Remove the convex pairs that don't overlap anymore. Only the marked ones have to be tested, because the
        // colliders of the others haven't moved.
        for (size_t i = 0; i < _overlappingPairs.GetConvexPairs().size(); ++i) {
            ConvexOverlappingPair &pair = _overlappingPairs.GetConvexPairs()[i];

            if (pair.RequiresCollisionCheck) {
                if (_broadPhaseSystem.TestOverlap(pair.ColliderOneBroadPhaseID, pair.ColliderTwoBroadPhaseID)) {
                    pair.RequiresCollisionCheck = false;
                } else {
                    removeConvexOverlappingPairWithIndex(i);
                    --i; // Another pair has taken this index, so visit it again.
                }
            }
        }

        // Do the same for the concave pairs.
        for (size_t i = 0; i < _overlappingPairs.GetConcavePairs().size(); ++i) {
            ConcaveOverlappingPair &pair = _overlappingPairs.GetConcavePairs()[i];

            if (pair.RequiresCollisionCheck) {
                if (_broadPhaseSystem.TestOverlap(pair.ColliderOneBroadPhaseID, pair.ColliderTwoBroadPhaseID)) {
                    pair.RequiresCollisionCheck = false;
                } else {
                    removeConcaveOverlappingPairWithIndex(i);
                    --i; // Another pair has taken this index, so visit it again.
                }
            }
        }
    }

    void CollisionSystem::disableOverlappingPair(u64 pairID) {
        _overlappingPairs.DisablePair(pairID);
    }

    void CollisionSystem::removeOverlappingPair(u64 pairID, bool notifyLostContact) {
        OverlappingPair *pair = _overlappingPairs.GetOverlappingPair(pairID);

        // If the two shapes collided in the last step, report that they don't collide anymore.
        if (pair->WereCollidingLastFrame && notifyLostContact) {
            addLostContactPair(*pair);
        }

        _overlappingPairs.RemovePair(pairID);
    }

    void CollisionSystem::removeConvexOverlappingPairWithIndex(u64 pairIndex) {
        OverlappingPair &pair = _overlappingPairs.GetConvexPairs()[pairIndex];

        // If the two shapes collided in the last step, report that they don't collide anymore.
        if (pair.WereCollidingLastFrame) {
            addLostContactPair(pair);
        }

        _overlappingPairs.RemoveConvexPairWithIndex(pairIndex, true);
    }

    void CollisionSystem::removeConcaveOverlappingPairWithIndex(u64 pairIndex) {
        OverlappingPair &pair = _overlappingPairs.GetConcavePairs()[pairIndex];

        // If the two shapes collided in the last step, report that they don't collide anymore.
        if (pair.WereCollidingLastFrame) {
            addLostContactPair(pair);
        }

        _overlappingPairs.RemoveConcavePairWithIndex(pairIndex, true);
    }

    void CollisionSystem::addLostContactPair(OverlappingPair &pair) {
        const size_t colliderOneIndex = _colliderComponentStore.GetEntityIndex(pair.ColliderOneEntity);
        const size_t colliderTwoIndex = _colliderComponentStore.GetEntityIndex(pair.ColliderTwoEntity);

        const Entity bodyOneEntity = _colliderComponentStore.GetBodyEntityAtIndex(colliderOneIndex);
        const Entity bodyTwoEntity = _colliderComponentStore.GetBodyEntityAtIndex(colliderTwoIndex);

        // A pair with a trigger is reported as an overlap instead of a collision.
        const bool isColliderOneTrigger = _colliderComponentStore.IsTriggerAtIndex(colliderOneIndex);
        const bool isColliderTwoTrigger = _colliderComponentStore.IsTriggerAtIndex(colliderTwoIndex);
        const bool isTrigger = isColliderOneTrigger || isColliderTwoTrigger;

        const size_t contactPairIndex = _lostContactPairs.size();

        _lostContactPairs.emplace_back(
            pair.PairID, bodyOneEntity, bodyTwoEntity, pair.ColliderOneEntity, pair.ColliderTwoEntity, contactPairIndex, true, isTrigger);
    }

    bool CollisionSystem::testNarrowPhaseCollision(NarrowPhaseInput &batches, bool clipWithPreviousAxisIfStillColliding) {
        bool isColliding = false;

        SphereVsSphereAlgorithm &sphereVsSphereAlgorithm = _collisionDispatch.GetSphereVsSphereAlgorithm();
        SphereVsCapsuleAlgorithm &sphereVsCapsuleAlgorithm = _collisionDispatch.GetSphereVsCapsuleAlgorithm();
        SphereVsConvexPolyhedronAlgorithm &sphereVsConvexPolyhedronAlgorithm = _collisionDispatch.GetSphereVsConvexPolyhedronAlgorithm();
        CapsuleVsCapsuleAlgorithm &capsuleVsCapsuleAlgorithm = _collisionDispatch.GetCapsuleVsCapsuleAlgorithm();
        CapsuleVsConvexPolyhedronAlgorithm &capsuleVsConvexPolyhedronAlgorithm = _collisionDispatch.GetCapsuleVsConvexPolyhedronAlgorithm();
        ConvexPolyhedronVsConvexPolyhedronAlgorithm &convexPolyhedronVsConvexPolyhedronAlgorithm =
            _collisionDispatch.GetConvexPolyhedronVsConvexPolyhedronAlgorithm();

        NarrowPhaseDataBatch &sphereVsSphereBatch = batches.GetSphereVsSphereBatch();
        NarrowPhaseDataBatch &sphereVsCapsuleBatch = batches.GetSphereVsCapsuleBatch();
        NarrowPhaseDataBatch &sphereVsConvexPolyhedronBatch = batches.GetSphereVsConvexPolyhedronBatch();
        NarrowPhaseDataBatch &capsuleVsCapsuleBatch = batches.GetCapsuleVsCapsuleBatch();
        NarrowPhaseDataBatch &capsuleVsConvexPolyhedronBatch = batches.GetCapsuleVsConvexPolyhedronBatch();
        NarrowPhaseDataBatch &convexPolyhedronVsConvexPolyhedronBatch = batches.GetConvexPolyhedronVsConvexPolyhedronBatch();

        // Run each algorithm on its batch, if there is something to test.
        size_t batchSize = sphereVsSphereBatch.Data.size();
        if (batchSize > 0) {
            isColliding |= sphereVsSphereAlgorithm.PerformCollisionCheck(sphereVsSphereBatch, 0, batchSize);
        }

        batchSize = sphereVsCapsuleBatch.Data.size();
        if (batchSize > 0) {
            isColliding |= sphereVsCapsuleAlgorithm.PerformCollisionCheck(sphereVsCapsuleBatch, 0, batchSize);
        }

        batchSize = sphereVsConvexPolyhedronBatch.Data.size();
        if (batchSize > 0) {
            isColliding |=
                sphereVsConvexPolyhedronAlgorithm.PerformCollisionCheck(sphereVsConvexPolyhedronBatch, 0, batchSize, clipWithPreviousAxisIfStillColliding);
        }

        batchSize = capsuleVsCapsuleBatch.Data.size();
        if (batchSize > 0) {
            isColliding |= capsuleVsCapsuleAlgorithm.PerformCollisionCheck(capsuleVsCapsuleBatch, 0, batchSize);
        }

        batchSize = capsuleVsConvexPolyhedronBatch.Data.size();
        if (batchSize > 0) {
            isColliding |=
                capsuleVsConvexPolyhedronAlgorithm.PerformCollisionCheck(capsuleVsConvexPolyhedronBatch, 0, batchSize, clipWithPreviousAxisIfStillColliding);
        }

        batchSize = convexPolyhedronVsConvexPolyhedronBatch.Data.size();
        if (batchSize > 0) {
            isColliding |= convexPolyhedronVsConvexPolyhedronAlgorithm.PerformCollisionCheck(
                convexPolyhedronVsConvexPolyhedronBatch, 0, batchSize, clipWithPreviousAxisIfStillColliding);
        }

        return isColliding;
    }

    void CollisionSystem::computeConvexVsConcaveMiddlePhase(ConcaveOverlappingPair &overlappingPair, NarrowPhaseInput &batches, bool reportContacts) {
        const Entity colliderOneEntity = overlappingPair.ColliderOneEntity;
        const Entity colliderTwoEntity = overlappingPair.ColliderTwoEntity;

        const size_t colliderOneIndex = _colliderComponentStore.GetEntityIndex(colliderOneEntity);
        const size_t colliderTwoIndex = _colliderComponentStore.GetEntityIndex(colliderTwoEntity);

        const TransformComponent &shapeOneLocalToWorldTransform = _colliderComponentStore.GetLocalToWorldTransformAtIndex(colliderOneIndex);
        const TransformComponent &shapeTwoLocalToWorldTransform = _colliderComponentStore.GetLocalToWorldTransformAtIndex(colliderTwoIndex);

        TransformComponent convexToConcaveTransform;
        ConvexShape *convexShape = nullptr;
        ConcaveShape *concaveShape = nullptr;

        // Find out which shape is the convex one, and compute the transform from its local space to the local space of
        // the concave shape.
        if (overlappingPair.IsFirstShapeConvex) {
            convexShape = static_cast<ConvexShape *>(&_colliderComponentStore.GetCollisionShapeAtIndex(colliderOneIndex));
            concaveShape = static_cast<ConcaveShape *>(&_colliderComponentStore.GetCollisionShapeAtIndex(colliderTwoIndex));
            convexToConcaveTransform = shapeTwoLocalToWorldTransform.Inverse() * shapeOneLocalToWorldTransform;
        } else {
            convexShape = static_cast<ConvexShape *>(&_colliderComponentStore.GetCollisionShapeAtIndex(colliderTwoIndex));
            concaveShape = static_cast<ConcaveShape *>(&_colliderComponentStore.GetCollisionShapeAtIndex(colliderOneIndex));
            convexToConcaveTransform = shapeOneLocalToWorldTransform.Inverse() * shapeTwoLocalToWorldTransform;
        }

        VASSERT(convexShape->IsConvex(),
                "Convex shape in a convex vs concave pair does not have a convex collision shape when trying to compute convex vs concave middle-phase.");
        VASSERT(!concaveShape->IsConvex(),
                "Concave shape in a convex vs concave pair does not have a concave collision shape when trying to compute convex vs concave middle-phase.");
        VASSERT(overlappingPair.NarrowPhaseAlgorithmToUse != NarrowPhaseAlgorithm::NoCollisionCheck,
                "Narrow-phase algorithm to use for a convex vs concave pair is not set when trying to compute convex vs concave middle-phase.");

        const AABB aabb = convexShape->ComputeTransformedAABB(convexToConcaveTransform);

        std::vector<glm::vec3> triangleVertices;
        std::vector<glm::vec3> triangleVerticesNormals;
        std::vector<u32> shapeIDs;
        triangleVertices.reserve(64);
        triangleVerticesNormals.reserve(64);
        shapeIDs.reserve(64);

        // Find the triangles of the concave shape that overlap the AABB of the convex shape. Both are in the local
        // space of the concave shape.
        concaveShape->ComputeOverlappingTriangles(aabb, triangleVertices, triangleVerticesNormals, shapeIDs);

        VASSERT(triangleVertices.size() == triangleVerticesNormals.size(),
                "Triangle vertices and triangle vertex normals arrays should have the same size after computing overlapping triangles for convex vs concave "
                "middle-phase.");

        VASSERT(shapeIDs.size() == triangleVertices.size() / 3,
                "Shape IDs array size should be equal to the number of triangles (i.e. triangle vertices array size divided by 3) after computing overlapping "
                "triangles for "
                "convex vs concave middle-phase.");

        VASSERT(triangleVertices.size() % 3 == 0,
                "Triangle vertices array size should be a multiple of 3 after computing overlapping triangles for convex vs concave middle-phase.");

        VASSERT(triangleVerticesNormals.size() % 3 == 0,
                "Triangle vertex normals array size should be a multiple of 3 after computing overlapping triangles for convex vs concave middle-phase.");

        const bool isColliderOneTrigger = _colliderComponentStore.IsTriggerAtIndex(colliderOneIndex);
        const bool isColliderTwoTrigger = _colliderComponentStore.IsTriggerAtIndex(colliderTwoIndex);
        reportContacts = reportContacts && !isColliderOneTrigger && !isColliderTwoTrigger;

        CollisionShape *shapeOne = nullptr;
        CollisionShape *shapeTwo = nullptr;

        if (overlappingPair.IsFirstShapeConvex) {
            shapeOne = convexShape;
        } else {
            shapeTwo = convexShape;
        }

        // Add one narrow phase test for each of these triangles.
        for (size_t i = 0; i < shapeIDs.size(); ++i) {
            // The destructor of NarrowPhaseDataBatch deletes the triangle shape.
            auto *triangleShape = new TriangleShape(&(triangleVertices[i * 3]), &(triangleVerticesNormals[i * 3]), shapeIDs[i], _triangleHalfEdgeMesh);

            if (overlappingPair.IsFirstShapeConvex) {
                shapeTwo = triangleShape;
            } else {
                shapeOne = triangleShape;
            }

            // Get the result of the last step for this triangle, or create an empty one.
            LastFrameCollisionData *lastFrameInfo = overlappingPair.AddLastFrameCollisionDataIfNecessary(shapeOne->GetID(), shapeTwo->GetID());

            batches.AddNarrowPhaseTest(overlappingPair.PairID,
                                       colliderOneEntity,
                                       colliderTwoEntity,
                                       *shapeOne,
                                       *shapeTwo,
                                       shapeOneLocalToWorldTransform,
                                       shapeTwoLocalToWorldTransform,
                                       overlappingPair.NarrowPhaseAlgorithmToUse,
                                       reportContacts,
                                       *lastFrameInfo);
        }
    }

    void CollisionSystem::swapPreviousAndCurrentContacts() {
        if (_previousContactPairs == &_contactPairsOne) {
            _previousContactPairs = &_contactPairsTwo;
            _currentContactPairs = &_contactPairsOne;

            _previousContactManifolds = &_contactManifoldsTwo;
            _currentContactManifolds = &_contactManifoldsOne;

            _previousContactPoints = &_contactPointsTwo;
            _currentContactPoints = &_contactPointsOne;
        } else {
            _previousContactPairs = &_contactPairsOne;
            _currentContactPairs = &_contactPairsTwo;

            _previousContactManifolds = &_contactManifoldsOne;
            _currentContactManifolds = &_contactManifoldsTwo;

            _previousContactPoints = &_contactPointsOne;
            _currentContactPoints = &_contactPointsTwo;
        }
    }

    void CollisionSystem::processPotentialContacts(NarrowPhaseDataBatch &batch,
                                                   bool updateLastFrameData,
                                                   std::vector<ContactPointData> &potentialContactPoints,
                                                   std::vector<ContactManifoldData> &potentialContactManifolds,
                                                   std::unordered_map<u64, u32> &mapPairIdToContactPairIndex,
                                                   std::vector<ContactPair> &contactPairs) {
        const f32 cosAngleSimilarContactManifold = _settings.CosAngleSimilarContactManifold;

        for (size_t d = 0; d < batch.Data.size(); ++d) {
            NarrowPhaseData &data = batch.Data[d];

            // Store the result for the next step. This includes the pairs that don't collide, so that the next step
            // knows that they didn't.
            if (updateLastFrameData) {
                data.LastFrameCollisionData.WasColliding = data.IsColliding;
                data.LastFrameCollisionData.IsValid = true;
            }

            if (data.IsColliding) {
                const u64 pairID = data.OverlappingPairID;
                OverlappingPair *overlappingPair = _overlappingPairs.GetOverlappingPair(pairID);

                VASSERT(nullptr != overlappingPair,
                        "Overlapping pair should exist for a colliding narrow-phase data entry when trying to process potential contacts.");

                // computeLostContactPairs() compares this with the result of the last step.
                overlappingPair->AreCollidingThisFrame = true;

                const Entity colliderOneEntity = data.ColliderOneEntity;
                const Entity colliderTwoEntity = data.ColliderTwoEntity;

                const size_t colliderOneIndex = _colliderComponentStore.GetEntityIndex(colliderOneEntity);
                const size_t colliderTwoIndex = _colliderComponentStore.GetEntityIndex(colliderTwoEntity);

                const Entity bodyOneEntity = _colliderComponentStore.GetBodyEntityAtIndex(colliderOneIndex);
                const Entity bodyTwoEntity = _colliderComponentStore.GetBodyEntityAtIndex(colliderTwoIndex);

                const bool isTrigger = _colliderComponentStore.IsTriggerAtIndex(colliderOneIndex) || _colliderComponentStore.IsTriggerAtIndex(colliderTwoIndex);

                VASSERT((isTrigger && data.ContactPointCount == 0) || (!isTrigger && data.ContactPointCount > 0),
                        "Trigger pairs should not have contact points and non-trigger pairs should have at least one contact point when trying to process "
                        "potential contacts.");

                const bool isShapeOneConvex = _colliderComponentStore.GetCollisionShapeAtIndex(colliderOneIndex).IsConvex();
                const bool isShapeTwoConvex = _colliderComponentStore.GetCollisionShapeAtIndex(colliderTwoIndex).IsConvex();

                // Two convex shapes have exactly one entry in the batch. Its contact points all belong to one manifold,
                // so create one contact pair with one manifold.
                if (isShapeOneConvex && isShapeTwoConvex) {
                    const u32 newContactPairIndex = static_cast<u32>(contactPairs.size());

                    contactPairs.emplace_back(pairID,
                                              bodyOneEntity,
                                              bodyTwoEntity,
                                              colliderOneEntity,
                                              colliderTwoEntity,
                                              newContactPairIndex,
                                              overlappingPair->WereCollidingLastFrame,
                                              isTrigger);

                    ContactPair &contactPair = contactPairs[newContactPairIndex];

                    // A trigger has no contact points, so it doesn't need a manifold.
                    if (data.ContactPointCount > 0) {
                        const u32 contactManifoldIndex = static_cast<u32>(potentialContactManifolds.size());
                        potentialContactManifolds.emplace_back(pairID);
                        ContactManifoldData &contactManifoldData = potentialContactManifolds[contactManifoldIndex];

                        // The contact points of all pairs are in one array. This is the index of the first point of
                        // this manifold.
                        const u32 firstContactPointIndex = static_cast<u32>(potentialContactPoints.size());

                        for (u32 i = 0; i < data.ContactPointCount; ++i) {
                            if (contactManifoldData.TotalPotentialContactPoints < MAX_CONTACT_POINTS_IN_POTENTIAL_MANIFOLD) {
                                contactManifoldData.PotentialContactPointsIndices[contactManifoldData.TotalPotentialContactPoints] = firstContactPointIndex + i;
                                contactManifoldData.TotalPotentialContactPoints++;

                                // Store the contact point in the array of all pairs.
                                const ContactPointData &contactPoint = data.ContactPoints[i];

                                potentialContactPoints.push_back(contactPoint);
                            }
                        }

                        VASSERT(data.ContactPointCount > 0,
                                "Colliding narrow-phase data should have at least one contact point when trying to process potential contacts.");
                        VASSERT(pairID == contactManifoldData.PairID,
                                "Contact manifold data pair ID should match the narrow-phase data pair ID when trying to process potential contacts.");

                        contactPair.PotentialContactManifoldIndices[0] = contactManifoldIndex;
                        contactPair.PotentialContactManifoldsCount = 1;
                    }
                } else {
                    // A concave shape has one entry in the batch for each triangle that was tested. All of them belong
                    // to the same overlapping pair, so they share one contact pair.
                    auto it = mapPairIdToContactPairIndex.find(pairID);
                    ContactPair *contactPair = nullptr;

                    if (it == mapPairIdToContactPairIndex.end()) {
                        // This is the first triangle of the pair that collides, so create the contact pair.
                        const u32 newContactPairIndex = static_cast<u32>(contactPairs.size());
                        contactPairs.emplace_back(pairID,
                                                  bodyOneEntity,
                                                  bodyTwoEntity,
                                                  colliderOneEntity,
                                                  colliderTwoEntity,
                                                  newContactPairIndex,
                                                  overlappingPair->WereCollidingLastFrame,
                                                  isTrigger);

                        contactPair = &contactPairs[newContactPairIndex];
                        mapPairIdToContactPairIndex[pairID] = newContactPairIndex;
                    } else {
                        // Another triangle of the pair has already created the contact pair.
                        VASSERT(it->first == pairID,
                                "Pair ID in the map should match the narrow-phase data pair ID when trying to process potential contacts.");

                        const u32 contactPairIndex = it->second;
                        contactPair = &contactPairs[contactPairIndex];
                    }

                    VASSERT(nullptr != contactPair,
                            "Contact pair should exist for a colliding narrow-phase data entry when trying to process potential contacts for convex vs concave "
                            "pairs.");

                    if (data.ContactPointCount > 0) {

                        for (u8 i = 0; i < data.ContactPointCount; ++i) {
                            const ContactPointData &contactPoint = data.ContactPoints[i];
                            const u32 contactPointIndex = static_cast<u32>(potentialContactPoints.size());
                            potentialContactPoints.push_back(contactPoint);

                            bool similarManifoldFound = false;

                            // Add the contact point to a manifold that has a similar normal, if there is one. The
                            // normals of two points are similar if their dot product is at least
                            // cosAngleSimilarContactManifold. The solver is more stable if such points are in the same
                            // manifold.
                            for (u8 m = 0; m < contactPair->PotentialContactManifoldsCount; ++m) {

                                const u32 contactManifoldIndex = contactPair->PotentialContactManifoldIndices[m];
                                ContactManifoldData &contactManifoldData = potentialContactManifolds[contactManifoldIndex];

                                VASSERT(contactManifoldData.TotalPotentialContactPoints > 0,
                                        "Contact manifold data should have at least one potential contact point when trying to process potential contacts for "
                                        "convex vs concave "
                                        "pairs.");

                                if (contactManifoldData.TotalPotentialContactPoints < MAX_CONTACT_POINTS_IN_POTENTIAL_MANIFOLD) {
                                    // Compare the normal with the one of the manifold's first contact point.
                                    const u32 manifoldContactPointIndex = contactManifoldData.PotentialContactPointsIndices[0];
                                    const ContactPointData &manifoldContactPoint = potentialContactPoints[manifoldContactPointIndex];

                                    const f32 dotProduct = glm::dot(manifoldContactPoint.WorldSpaceContactNormal, contactPoint.WorldSpaceContactNormal);

                                    if (dotProduct >= cosAngleSimilarContactManifold) {
                                        // Add the contact point to the manifold.
                                        contactManifoldData.PotentialContactPointsIndices[contactManifoldData.TotalPotentialContactPoints] = contactPointIndex;
                                        contactManifoldData.TotalPotentialContactPoints++;

                                        similarManifoldFound = true;

                                        break;
                                    }
                                }
                            }

                            // If no manifold has a similar normal, create a new one for this contact point. If the pair
                            // already has the maximum number of manifolds, the contact point is ignored.
                            if (!similarManifoldFound && contactPair->PotentialContactManifoldsCount < MAX_POTENTIAL_CONTACT_MANIFOLDS) {

                                u32 contactManifoldIndex = static_cast<u32>(potentialContactManifolds.size());
                                potentialContactManifolds.push_back(pairID);
                                ContactManifoldData &contactManifoldData = potentialContactManifolds[contactManifoldIndex];

                                // Add the contact point to the manifold
                                contactManifoldData.PotentialContactPointsIndices[0] = contactPointIndex;
                                contactManifoldData.TotalPotentialContactPoints = 1;

                                VASSERT(nullptr != contactPair,
                                        "Contact pair should exist when trying to add a new potential contact manifold for a colliding narrow-phase data "
                                        "entry for convex vs concave "
                                        "pairs.");

                                VASSERT(potentialContactManifolds[contactManifoldIndex].TotalPotentialContactPoints > 0,
                                        "New contact manifold should have at least one potential contact point when trying to add a new potential contact "
                                        "manifold for a colliding narrow-phase data "
                                        "entry for convex vs concave "
                                        "pairs.");

                                VASSERT(contactPair->PairID == contactManifoldData.PairID,
                                        "Contact manifold data pair ID should match the contact pair ID when trying to add a new potential contact "
                                        "manifold for a colliding narrow-phase data "
                                        "entry for convex vs concave "
                                        "pairs.");

                                contactPair->PotentialContactManifoldIndices[contactPair->PotentialContactManifoldsCount] = contactManifoldIndex;
                                contactPair->PotentialContactManifoldsCount++;
                            }

                            VASSERT(contactPair->PotentialContactManifoldsCount > 0,
                                    "Contact pair should have at least one potential contact manifold when trying to process potential contacts for convex "
                                    "vs concave pairs.");
                        }
                    }
                }

                // The contact points were copied to the shared array, so the batch doesn't need them anymore.
                batch.ResetContactPoints(d);
            }
        }
    }

    void CollisionSystem::processAllPotentialContacts(NarrowPhaseInput &batches,
                                                      bool updateLastFrameInfo,
                                                      std::vector<ContactPointData> &potentialContactPoints,
                                                      std::vector<ContactManifoldData> &potentialContactManifolds,
                                                      std::vector<ContactPair> &contactPairs) {
        VASSERT(contactPairs.size() == 0, "Contact pairs list should be empty at the start of processing potential contacts.");

        std::unordered_map<u64, u32> pairIdToContactPairIndexMap;
        pairIdToContactPairIndexMap.reserve(_previousPairIDToContactPairIndexMap.size());

        NarrowPhaseDataBatch &sphereVsSphereBatch = batches.GetSphereVsSphereBatch();
        NarrowPhaseDataBatch &sphereVsCapsuleBatch = batches.GetSphereVsCapsuleBatch();
        NarrowPhaseDataBatch &sphereVsConvexPolyhedronBatch = batches.GetSphereVsConvexPolyhedronBatch();
        NarrowPhaseDataBatch &capsuleVsCapsuleBatch = batches.GetCapsuleVsCapsuleBatch();
        NarrowPhaseDataBatch &capsuleVsConvexPolyhedronBatch = batches.GetCapsuleVsConvexPolyhedronBatch();
        NarrowPhaseDataBatch &convexPolyhedronVsConvexPolyhedronBatch = batches.GetConvexPolyhedronVsConvexPolyhedronBatch();

        processPotentialContacts(
            sphereVsSphereBatch, updateLastFrameInfo, potentialContactPoints, potentialContactManifolds, pairIdToContactPairIndexMap, contactPairs);

        processPotentialContacts(
            sphereVsCapsuleBatch, updateLastFrameInfo, potentialContactPoints, potentialContactManifolds, pairIdToContactPairIndexMap, contactPairs);

        processPotentialContacts(
            sphereVsConvexPolyhedronBatch, updateLastFrameInfo, potentialContactPoints, potentialContactManifolds, pairIdToContactPairIndexMap, contactPairs);

        processPotentialContacts(
            capsuleVsCapsuleBatch, updateLastFrameInfo, potentialContactPoints, potentialContactManifolds, pairIdToContactPairIndexMap, contactPairs);

        processPotentialContacts(
            capsuleVsConvexPolyhedronBatch, updateLastFrameInfo, potentialContactPoints, potentialContactManifolds, pairIdToContactPairIndexMap, contactPairs);

        processPotentialContacts(convexPolyhedronVsConvexPolyhedronBatch,
                                 updateLastFrameInfo,
                                 potentialContactPoints,
                                 potentialContactManifolds,
                                 pairIdToContactPairIndexMap,
                                 contactPairs);
    }

    void CollisionSystem::reducePotentialContactManifolds(std::vector<ContactPair> &contactPairs,
                                                          std::vector<ContactManifoldData> &potentialContactManifolds,
                                                          const std::vector<ContactPointData> &potentialContactPoints) const {
        // If a pair has too many manifolds, remove the ones with the smallest depth. The depth of a manifold is the
        // largest penetration depth of its contact points, so the manifolds that matter most for the collision are
        // kept.
        for (ContactPair &pair : contactPairs) {
            while (pair.PotentialContactManifoldsCount > MAX_CONTACT_MANIFOLDS) {
                f32 minDepth = std::numeric_limits<f32>::max();
                u32 minDepthManifoldIndex = std::numeric_limits<u32>::max();

                // Find the manifold with the smallest depth.
                for (u32 j = 0; j < pair.PotentialContactManifoldsCount; ++j) {
                    ContactManifoldData &manifoldData = potentialContactManifolds[pair.PotentialContactManifoldIndices[j]];

                    VASSERT(manifoldData.TotalPotentialContactPoints > 0,
                            "Contact manifold data should have at least one potential contact point when trying to reduce potential contact manifolds.");

                    const f32 depth = computePotentialManifoldLargestContactDepth(manifoldData, potentialContactPoints);

                    if (depth < minDepth) {
                        minDepth = depth;
                        minDepthManifoldIndex = j;
                    }
                }

                VASSERT(minDepthManifoldIndex != std::numeric_limits<u32>::max(),
                        "Minimum depth manifold index should be valid when trying to reduce potential contact manifolds.");

                pair.RemovePotentialManifoldAtIndex(minDepthManifoldIndex);
            }
        }

        // Reduce the number of contact points in the remaining manifolds.
        for (ContactPair &pair : contactPairs) {
            for (u32 i = 0; i < pair.PotentialContactManifoldsCount; ++i) {
                ContactManifoldData &manifoldData = potentialContactManifolds[pair.PotentialContactManifoldIndices[i]];

                VASSERT(manifoldData.TotalPotentialContactPoints > 0,
                        "Contact manifold data should have at least one potential contact point when trying to reduce potential contact manifolds.");

                // Keep the contact points that cover the largest area.
                if (manifoldData.TotalPotentialContactPoints > MAX_CONTACT_POINTS_IN_MANIFOLD) {
                    TransformComponent shapeOneLocalToWorldTransform = _colliderComponentStore.GetLocalToWorldTransform(pair.ColliderOneEntity);

                    reduceContactPoints(manifoldData, shapeOneLocalToWorldTransform, potentialContactPoints);
                }

                VASSERT(manifoldData.TotalPotentialContactPoints <= MAX_CONTACT_POINTS_IN_MANIFOLD,
                        "Contact manifold data should have less than or equal to the maximum contact points in manifold after trying to reduce potential "
                        "contact manifolds.");

                // Remove contact points that are almost at the same position.
                removeDuplicatedContactPointsInManifold(manifoldData, potentialContactPoints);
            }
        }
    }

    void CollisionSystem::addContactPairsToBodies() {
        // TODO: See if we can use size_t instead of u32.
        for (u32 i = 0; i < static_cast<u32>(_currentContactPairs->size()); ++i) {
            const ContactPair &pair = (*_currentContactPairs)[i];

            // The solver uses these lists to find all contact pairs of a body.
            _rigidBodyComponentStore.AddContactPair(pair.BodyOneEntity, i);
            _rigidBodyComponentStore.AddContactPair(pair.BodyTwoEntity, i);
        }
    }

    void CollisionSystem::computeMapPreviousContactPairs() {
        _previousPairIDToContactPairIndexMap.clear();

        // Store the index of each contact pair, so that the next step can find the pair by its ID.
        for (u32 i = 0; i < static_cast<u32>(_currentContactPairs->size()); ++i) {
            _previousPairIDToContactPairIndexMap.emplace((*_currentContactPairs)[i].PairID, i);
        }
    }

    void CollisionSystem::computeLostContactPairs() {
        // Find the convex pairs that collided in the last step, but don't collide in this one.
        for (size_t i = 0; i < _overlappingPairs.GetConvexPairs().size(); ++i) {
            const ConvexOverlappingPair &pair = _overlappingPairs.GetConvexPairs()[i];

            if (pair.WereCollidingLastFrame && !pair.AreCollidingThisFrame) {

                VASSERT(_colliderComponentStore.HasComponent(pair.ColliderOneEntity),
                        "Collider one entity in convex pair should exist in the collider component store when computing lost contact pairs.");
                VASSERT(_colliderComponentStore.HasComponent(pair.ColliderTwoEntity),
                        "Collider two entity in convex pair should exist in the collider component store when computing lost contact pairs.");

                addLostContactPair(const_cast<ConvexOverlappingPair &>(pair));
            }
        }

        // Do the same for the concave pairs.
        for (size_t i = 0; i < _overlappingPairs.GetConcavePairs().size(); ++i) {
            const ConcaveOverlappingPair &pair = _overlappingPairs.GetConcavePairs()[i];

            if (pair.WereCollidingLastFrame && !pair.AreCollidingThisFrame) {

                VASSERT(_colliderComponentStore.HasComponent(pair.ColliderOneEntity),
                        "Collider one entity in concave pair should exist in the collider component store when computing lost contact pairs.");
                VASSERT(_colliderComponentStore.HasComponent(pair.ColliderTwoEntity),
                        "Collider two entity in concave pair should exist in the collider component store when computing lost contact pairs.");

                addLostContactPair(const_cast<ConcaveOverlappingPair &>(pair));
            }
        }
    }

    void CollisionSystem::createSnapshotContacts(std::vector<ContactPair> &contactPairs,
                                                 std::vector<ContactManifold> &contactManifolds,
                                                 std::vector<ContactPoint> &contactPoints,
                                                 std::vector<ContactManifoldData> &potentialContactManifolds,
                                                 std::vector<ContactPointData> &potentialContactPoints) {
        contactManifolds.reserve(contactPairs.size());
        contactPoints.reserve(contactManifolds.size());

        // Convert the potential manifolds and contact points of each pair to the final ones.
        for (ContactPair &pair : contactPairs) {
            VASSERT(pair.PotentialContactManifoldsCount > 0, "Contact pair should have at least one contact manifold when trying to create snapshot contacts.");

            pair.ContactManifoldIndex = static_cast<u32>(contactManifolds.size());
            pair.ContactManifoldCount = pair.PotentialContactManifoldsCount;
            pair.ContactPointIndex = static_cast<u32>(contactPoints.size());

            for (u32 i = 0; i < pair.PotentialContactManifoldsCount; ++i) {
                ContactManifoldData &manifoldData = potentialContactManifolds[pair.PotentialContactManifoldIndices[i]];

                VASSERT(manifoldData.TotalPotentialContactPoints > 0,
                        "Contact manifold data should have at least one potential contact point when trying to create snapshot contacts.");

                const u32 contactPointIndex = static_cast<u32>(contactPoints.size());
                const u8 contactPointCount = static_cast<u8>(manifoldData.TotalPotentialContactPoints);

                pair.ContactPointCount += contactPointCount;

                contactManifolds.emplace_back(
                    pair.BodyOneEntity, pair.BodyTwoEntity, pair.ColliderOneEntity, pair.ColliderTwoEntity, contactPointIndex, contactPointCount);

                VASSERT(manifoldData.TotalPotentialContactPoints > 0,
                        "Contact manifold data should have at least one potential contact point when trying to create snapshot contacts.");

                for (u32 j = 0; j < manifoldData.TotalPotentialContactPoints; ++j) {
                    const ContactPointData &pointData = potentialContactPoints[manifoldData.PotentialContactPointsIndices[j]];

                    contactPoints.emplace_back(pointData);
                }
            }
        }
    }

    void CollisionSystem::initContactsWithPreviousOnes() {
        const f32 persistentContactDistanceThreshold = _settings.PersistentContactDistanceThresholdSquared;
        const f32 cosAngleSimilarContactManifold = _settings.CosAngleSimilarContactManifold;

        // Copy the impulses of the last step to the contacts that still exist. The solver starts with them (warm
        // starting), which makes the contacts more stable and reduces jitter.
        for (ContactPair &currentContactPair : *_currentContactPairs) {
            auto itPreviousContactPair = _previousPairIDToContactPairIndexMap.find(currentContactPair.PairID);

            // The pair also collided in the last step.
            if (itPreviousContactPair != _previousPairIDToContactPairIndexMap.end()) {
                const u32 previousContactPairIndex = itPreviousContactPair->second;
                const ContactPair &previousContactPair = (*_previousContactPairs)[previousContactPairIndex];

                /****************************************************************************/
                // Copy the friction of the manifolds.
                /****************************************************************************/

                const u32 contactManifoldIndex = currentContactPair.ContactManifoldIndex;
                const u32 contactManifoldCount = currentContactPair.ContactManifoldCount;

                for (u32 m = contactManifoldIndex; m < contactManifoldIndex + contactManifoldCount; ++m) {
                    VASSERT(m < _currentContactManifolds->size(),
                            "Contact manifold index should be within bounds of current contact manifolds list when trying to initialize contacts with previous "
                            "ones.");

                    ContactManifold &currentContactManifold = (*_currentContactManifolds)[m];

                    VASSERT(currentContactManifold.ContactPointCount > 0,
                            "Contact manifold should have at least one contact point when trying to initialize contacts with previous ones.");

                    ContactPoint &currentContactPoint = (*_currentContactPoints)[currentContactManifold.ContactPointIndex];
                    const glm::vec3 currentContactPointNormal = currentContactPoint.GetWorldSpaceContactNormal();

                    const u32 previousContactManifoldIndex = previousContactPair.ContactManifoldIndex;
                    const u32 previousContactManifoldCount = previousContactPair.ContactManifoldCount;

                    // Find the manifold of the last step that has a similar normal. The normals don't have to be equal,
                    // because they always change a little. They are similar if their dot product, which is the cosine
                    // of the angle between them, is at least cosAngleSimilarContactManifold.
                    for (u32 p = previousContactManifoldIndex; p < previousContactManifoldIndex + previousContactManifoldCount; ++p) {
                        ContactManifold &previousContactManifold = (*_previousContactManifolds)[p];

                        VASSERT(previousContactManifold.ContactPointCount > 0,
                                "Contact manifold should have at least one contact point when trying to initialize contacts with previous ones.");

                        ContactPoint &previousContactPoint = (*_previousContactPoints)[previousContactManifold.ContactPointIndex];

                        if (glm::dot(previousContactPoint.GetWorldSpaceContactNormal(), currentContactPointNormal) >= cosAngleSimilarContactManifold) {
                            currentContactManifold.FrictionVectorOne = previousContactManifold.FrictionVectorOne;
                            currentContactManifold.FrictionVectorTwo = previousContactManifold.FrictionVectorTwo;
                            currentContactManifold.FrictionImpulseOne = previousContactManifold.FrictionImpulseOne;
                            currentContactManifold.FrictionImpulseTwo = previousContactManifold.FrictionImpulseTwo;
                            currentContactManifold.FrictionTwistImpulse = previousContactManifold.FrictionTwistImpulse;

                            break;
                        }
                    }
                }

                /****************************************************************************/
                // Copy the penetration impulses of the contact points.
                /*****************************************************************************/

                const u32 contactPointIndex = currentContactPair.ContactPointIndex;
                const u32 contactPointCount = currentContactPair.ContactPointCount;

                for (u32 c = contactPointIndex; c < contactPointIndex + contactPointCount; ++c) {
                    VASSERT(
                        c < _currentContactPoints->size(),
                        "Contact point index should be within bounds of current contact points list when trying to initialize contacts with previous ones.");

                    ContactPoint &currentContactPoint = (*_currentContactPoints)[c];
                    const glm::vec3 currentLocalSpaceContactPointOnBodyOne = currentContactPoint.GetLocalSpaceContactPointOnBodyOne();

                    const u32 previousContactPointIndex = previousContactPair.ContactPointIndex;
                    const u32 previousContactPointCount = previousContactPair.ContactPointCount;

                    // Find the contact point of the last step that is close to this one. The positions are compared in
                    // the local space of body one, so that the movement of the bodies doesn't matter.
                    for (u32 p = previousContactPointIndex; p < previousContactPointIndex + previousContactPointCount; ++p) {
                        ContactPoint &previousContactPoint = (*_previousContactPoints)[p];
                        const f32 distanceSquared =
                            glm::distance2(previousContactPoint.GetLocalSpaceContactPointOnBodyOne(), currentLocalSpaceContactPointOnBodyOne);

                        if (distanceSquared <= persistentContactDistanceThreshold) {
                            currentContactPoint.SetPenetrationImpulse(previousContactPoint.GetPenetrationImpulse());
                            currentContactPoint.SetIsRestingContact(previousContactPoint.IsRestingContact());

                            break;
                        }
                    }
                }
            }
        }
    }

    void CollisionSystem::reduceContactPoints(ContactManifoldData &manifold,
                                              const TransformComponent &shapeOneToWorldTransform,
                                              const std::vector<ContactPointData> &potentialContactPoints) const {

        u32 candidatePointsCount = manifold.TotalPotentialContactPoints;

        VASSERT(candidatePointsCount > MAX_CONTACT_POINTS_IN_MANIFOLD,
                "Contact manifold should have more than the maximum contact points in manifold when trying to reduce contact points in a manifold.");

        u32 candidatePointsIndices[MAX_CONTACT_POINTS_IN_POTENTIAL_MANIFOLD];

        for (u32 i = 0; i < candidatePointsCount; ++i) {
            candidatePointsIndices[i] = manifold.PotentialContactPointsIndices[i];
        }

        u32 pointsIndicesToKeep[MAX_CONTACT_POINTS_IN_MANIFOLD]{};
        const TransformComponent worldToShapeOneTransform = shapeOneToWorldTransform.Inverse();

        // The positions of the contact points are in the local space of body one, so the normal has to be as well.
        const glm::vec3 shapeOneSpaceContactNormal =
            worldToShapeOneTransform.Rotation * potentialContactPoints[candidatePointsIndices[0]].WorldSpaceContactNormal;

        // Point 1 is the one that is farthest along a fixed direction. The direction never changes, so the same point
        // is usually selected again in the next step.
        const glm::vec3 searchDirection(1);
        f32 maxDotProduct = -std::numeric_limits<f32>::max();
        u32 elementIndexToKeep = 0;

        for (u32 i = 0; i < candidatePointsCount; ++i) {
            const ContactPointData &point = potentialContactPoints[candidatePointsIndices[i]];
            const f32 dotProduct = glm::dot(searchDirection, point.LocalSpaceContactPointOnBodyOne);

            if (dotProduct > maxDotProduct) {
                maxDotProduct = dotProduct;
                elementIndexToKeep = i;
            }
        }

        pointsIndicesToKeep[0] = candidatePointsIndices[elementIndexToKeep];
        removeItemAtInArray(candidatePointsIndices, elementIndexToKeep, candidatePointsCount);

        // Point 2 is the one that is farthest from point 1.
        f32 maxDistanceSquared(0.0f);
        elementIndexToKeep = 0;
        const ContactPointData &pointZero = potentialContactPoints[pointsIndicesToKeep[0]];

        for (u32 i = 0; i < candidatePointsCount; ++i) {
            const ContactPointData &element = potentialContactPoints[candidatePointsIndices[i]];
            const f32 distanceSquared = glm::distance2(element.LocalSpaceContactPointOnBodyOne, pointZero.LocalSpaceContactPointOnBodyOne);

            if (distanceSquared >= maxDistanceSquared) {
                maxDistanceSquared = distanceSquared;
                elementIndexToKeep = i;
            }
        }

        pointsIndicesToKeep[1] = candidatePointsIndices[elementIndexToKeep];
        removeItemAtInArray(candidatePointsIndices, elementIndexToKeep, candidatePointsCount);

        // Point 3 is the one that forms the largest triangle with points 1 and 2. The sign of the area depends on the
        // side of the edge that the point is on, so look for the largest positive area and the largest negative one.
        u32 thirdPointMaxAreaIndex = 0;
        u32 thirdPointMinAreaIndex = 0;

        f32 minArea(0.0f);
        f32 maxArea(0.0f);

        const glm::vec3 &p0 = potentialContactPoints[pointsIndicesToKeep[0]].LocalSpaceContactPointOnBodyOne;
        const glm::vec3 &p1 = potentialContactPoints[pointsIndicesToKeep[1]].LocalSpaceContactPointOnBodyOne;

        for (u32 i = 0; i < candidatePointsCount; ++i) {
            const glm::vec3 &element = potentialContactPoints[candidatePointsIndices[i]].LocalSpaceContactPointOnBodyOne;

            const glm::vec3 edgeOne = p0 - element;
            const glm::vec3 edgeTwo = p1 - element;

            // The signed area of the triangle (multiplied by 2), seen along the contact normal.
            const f32 area = glm::dot(glm::cross(edgeOne, edgeTwo), shapeOneSpaceContactNormal);

            if (area >= maxArea) {
                maxArea = area;
                thirdPointMaxAreaIndex = i;
            }

            if (area <= minArea) {
                minArea = area;
                thirdPointMinAreaIndex = i;
            }
        }

        // Keep the point with the larger area. Its sign is needed to find point 4.
        bool isPreviousAreaPositive;
        if (maxArea > -minArea) {
            isPreviousAreaPositive = true;
            pointsIndicesToKeep[2] = candidatePointsIndices[thirdPointMaxAreaIndex];
            removeItemAtInArray(candidatePointsIndices, thirdPointMaxAreaIndex, candidatePointsCount);
        } else {
            isPreviousAreaPositive = false;
            pointsIndicesToKeep[2] = candidatePointsIndices[thirdPointMinAreaIndex];
            removeItemAtInArray(candidatePointsIndices, thirdPointMinAreaIndex, candidatePointsCount);
        }

        // Point 4 is the one that adds the largest area to the triangle of the first three points. It forms a triangle
        // with each of the three edges. If the area of one of them has the opposite sign of the first triangle, the
        // point is outside of this edge and makes the covered area larger.
        f32 largestArea(0.0f);
        elementIndexToKeep = 0;
        f32 area;

        for (u32 i = 0; i < candidatePointsCount; ++i) {
            const ContactPointData &element = potentialContactPoints[candidatePointsIndices[i]];

            for (u8 j = 0; j < 3; ++j) {
                u32 edgeVertexOneIndex = j;
                u32 edgeVertexTwoIndex = j < 2 ? j + 1 : 0;

                const ContactPointData &pointToKeepEdgeV1 = potentialContactPoints[pointsIndicesToKeep[edgeVertexOneIndex]];
                const ContactPointData &pointToKeepEdgeV2 = potentialContactPoints[pointsIndicesToKeep[edgeVertexTwoIndex]];

                const glm::vec3 newToFirst = pointToKeepEdgeV1.LocalSpaceContactPointOnBodyOne - element.LocalSpaceContactPointOnBodyOne;
                const glm::vec3 newToSecond = pointToKeepEdgeV2.LocalSpaceContactPointOnBodyOne - element.LocalSpaceContactPointOnBodyOne;

                area = glm::dot(glm::cross(newToFirst, newToSecond), shapeOneSpaceContactNormal);

                // Keep the point with the largest area of the opposite sign.
                if (isPreviousAreaPositive && area <= largestArea) {
                    largestArea = area;
                    elementIndexToKeep = i;
                } else if (!isPreviousAreaPositive && area >= largestArea) {
                    largestArea = area;
                    elementIndexToKeep = i;
                }
            }
        }

        pointsIndicesToKeep[3] = candidatePointsIndices[elementIndexToKeep];
        removeItemAtInArray(candidatePointsIndices, elementIndexToKeep, candidatePointsCount);

        // Only keep these four contact points.
        manifold.PotentialContactPointsIndices[0] = pointsIndicesToKeep[0];
        manifold.PotentialContactPointsIndices[1] = pointsIndicesToKeep[1];
        manifold.PotentialContactPointsIndices[2] = pointsIndicesToKeep[2];
        manifold.PotentialContactPointsIndices[3] = pointsIndicesToKeep[3];
        manifold.TotalPotentialContactPoints = 4;
    }

    void CollisionSystem::reportContacts(CollisionCallback &callback,
                                         std::vector<ContactPair> &contactPairs,
                                         // std::vector<ContactManifold> &manifolds,
                                         std::vector<ContactPoint> &contactPoints,
                                         std::vector<ContactPair> &lostContactPairs) {
        if (contactPairs.size() + lostContactPairs.size() > 0) {
            // CollisionCallback::Data callbackData(contactPairs, manifolds, contactPoints, lostContactPairs);
            CollisionCallback::Data callbackData(contactPairs, contactPoints, lostContactPairs);
            callback.OnCollision(callbackData);
        }
    }

    void CollisionSystem::reportTriggers(EventListener &eventListener, std::vector<ContactPair> *contactPairs, std::vector<ContactPair> &lostContactPairs) {
        if (contactPairs->size() + lostContactPairs.size() > 0) {
            OverlapCallback::Data callbackData(*contactPairs, lostContactPairs, true);
            eventListener.OnTrigger(callbackData);
        }
    }

    // void CollisionSystem::reportDebugRenderingContacts(std::vector<ContactPair> *contactPairs,
    //                                                    std::vector<ContactManifold> *manifolds,
    //                                                    std::vector<ContactPoint> *contactPoints,
    //                                                    std::vector<ContactPair> &lostContactPairs) {
    //     // Report contacts for debug rendering if there are any contact pairs or lost contact pairs to report.
    //     if (contactPairs->size() + lostContactPairs.size() > 0) {
    //         CollisionCallback::Data callbackData(contactPairs, manifolds, contactPoints, lostContactPairs, *mWorld);
    //         _physicsWorld.GetDebugRenderer().OnContact(callbackData);
    //     }
    // }

    f32 CollisionSystem::computePotentialManifoldLargestContactDepth(const ContactManifoldData &manifold,
                                                                     const std::vector<ContactPointData> &potentialContactPoints) const {
        f32 largestDepth = 0.0f;

        VASSERT(manifold.TotalPotentialContactPoints > 0,
                "Manifold should have at least one potential contact point when trying to compute the largest contact depth among the potential contact "
                "points.");

        // Find the largest penetration depth of the contact points.
        for (u32 i = 0; i < manifold.TotalPotentialContactPoints; ++i) {
            const ContactPointData &point = potentialContactPoints[manifold.PotentialContactPointsIndices[i]];

            if (point.PenetrationDepth > largestDepth) {
                largestDepth = point.PenetrationDepth;
            }
        }

        return largestDepth;
    }

    void CollisionSystem::filterOverlappingPairs(Entity bodyEntity, std::vector<u64> &convexPairs, std::vector<u64> &concavePairs) const {
        // Find the convex pairs of this body.
        for (const auto &pair : _overlappingPairs.GetConvexPairs()) {
            if (_colliderComponentStore.GetBodyEntity(pair.ColliderOneEntity) == bodyEntity ||
                _colliderComponentStore.GetBodyEntity(pair.ColliderTwoEntity) == bodyEntity) {
                convexPairs.push_back(pair.PairID);
            }
        }

        // Find the concave pairs of this body.
        for (const auto &pair : _overlappingPairs.GetConcavePairs()) {
            if (_colliderComponentStore.GetBodyEntity(pair.ColliderOneEntity) == bodyEntity ||
                _colliderComponentStore.GetBodyEntity(pair.ColliderTwoEntity) == bodyEntity) {
                concavePairs.push_back(pair.PairID);
            }
        }
    }

    void
    CollisionSystem::filterOverlappingPairs(Entity bodyOneEntity, Entity bodyTwoEntity, std::vector<u64> &convexPairs, std::vector<u64> &concavePairs) const {
        // Find the convex pairs of these two bodies.
        for (const auto &pair : _overlappingPairs.GetConvexPairs()) {
            const Entity colliderOneBodyEntity = _colliderComponentStore.GetBodyEntity(pair.ColliderOneEntity);
            const Entity colliderTwoBodyEntity = _colliderComponentStore.GetBodyEntity(pair.ColliderTwoEntity);

            if ((colliderOneBodyEntity == bodyOneEntity && colliderTwoBodyEntity == bodyTwoEntity) ||
                (colliderOneBodyEntity == bodyTwoEntity && colliderTwoBodyEntity == bodyOneEntity)) {
                convexPairs.push_back(pair.PairID);
            }
        }

        // Find the concave pairs of these two bodies.
        for (const auto &pair : _overlappingPairs.GetConcavePairs()) {
            const Entity colliderOneBodyEntity = _colliderComponentStore.GetBodyEntity(pair.ColliderOneEntity);
            const Entity colliderTwoBodyEntity = _colliderComponentStore.GetBodyEntity(pair.ColliderTwoEntity);

            if ((colliderOneBodyEntity == bodyOneEntity && colliderTwoBodyEntity == bodyTwoEntity) ||
                (colliderOneBodyEntity == bodyTwoEntity && colliderTwoBodyEntity == bodyOneEntity)) {
                concavePairs.push_back(pair.PairID);
            }
        }
    }

    void CollisionSystem::removeItemAtInArray(u32 array[], size_t index, u32 &arraySize) const {
        VASSERT(index < arraySize, "Index to remove should be within the bounds of the array size.");
        VASSERT(arraySize > 0, "Array size should be greater than zero when trying to remove an item from the array.");

        array[index] = array[arraySize - 1];
        arraySize--;
    }

    void CollisionSystem::removeDuplicatedContactPointsInManifold(ContactManifoldData &manifold,
                                                                  const std::vector<ContactPointData> &potentialContactPoints) const {
        VASSERT(manifold.TotalPotentialContactPoints > 0,
                "Manifold should have at least one potential contact point when trying to remove duplicated contact points.");

        constexpr f32 distanceThresholdSquared = SAME_CONTACT_POINT_DISTANCE_THRESHOLD * SAME_CONTACT_POINT_DISTANCE_THRESHOLD;

        // Two contact points that are very close to each other add no information, but make the solver less stable.
        // Only keep one of them.
        for (size_t i = 0; i < manifold.TotalPotentialContactPoints; ++i) {
            const ContactPointData &pointA = potentialContactPoints[manifold.PotentialContactPointsIndices[i]];

            for (size_t j = i + 1; j < manifold.TotalPotentialContactPoints; ++j) {
                const ContactPointData &pointB = potentialContactPoints[manifold.PotentialContactPointsIndices[j]];
                const f32 distanceSquared = glm::length2(pointA.LocalSpaceContactPointOnBodyOne - pointB.LocalSpaceContactPointOnBodyOne);

                if (distanceSquared < distanceThresholdSquared) {
                    manifold.PotentialContactPointsIndices[j] = manifold.PotentialContactPointsIndices[manifold.TotalPotentialContactPoints - 1];
                    --manifold.TotalPotentialContactPoints;
                    --j; // Another contact point has taken this index, so visit it again.
                }
            }
        }

        VASSERT(manifold.TotalPotentialContactPoints > 0, "Manifold should still have at least one potential contact point after removing duplicates.");
    }

} // namespace Vulkyrie
