module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.systems.collision_system;

import std;
import :internal.components.body_component_store;
import :internal.components.collider_component_store;
import :internal.components.rigid_body_component_store;
import :internal.components.transform_component_store;
import :internal.systems.broad_phase_system;
import :internal.types.overlapping_pairs;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.pair;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.physics_constants;
import vulkyrie.physics.physics_world_settings;
import vulkyrie.physics.types.collision_callback;
import vulkyrie.physics.types.collision_dispatch;
import vulkyrie.physics.types.contact_manifold;
import vulkyrie.physics.types.contact_manifold_data;
import vulkyrie.physics.types.contact_pair;
import vulkyrie.physics.types.contact_point;
import vulkyrie.physics.types.contact_point_data;
import vulkyrie.physics.types.event_listener;
import vulkyrie.physics.types.half_edge_mesh;
import vulkyrie.physics.types.narrow_phase_input;
import vulkyrie.physics.types.overlap_callback;

namespace Vulkyrie {

    class CollisionSystem final {
    public:
        /** @brief Creates the system. Everything that is passed in must outlive it.
         * @param bodyStore The bodies that the colliders are attached to.
         * @param rigidBodyStore The rigid bodies. This system stores the indices of their contact pairs there.
         * @param colliderStore The colliders to test against each other.
         * @param transformStore The transforms of the bodies.
         * @param settings The settings of the world. They are read in every step, so a change takes effect immediately.
         * @param triangleHalfEdgeMesh The mesh that all triangles of concave shapes share, created by
         * `CreateTriangleHalfEdgeMesh`. */
        explicit CollisionSystem(BodyComponentStore &bodyStore,
                                 RigidBodyComponentStore &rigidBodyStore,
                                 ColliderComponentStore &colliderStore,
                                 TransformComponentStore &transformStore,
                                 const PhysicsWorldSettings &settings,
                                 HalfEdgeMesh &triangleHalfEdgeMesh);

        VE_DELETE_MOVE_AND_COPY(CollisionSystem);

        /** @brief Default destructor for CollisionSystem. */
        ~CollisionSystem() = default;

        VE_INLINE void AddCollider(Entity colliderEntity, const AABB &aabb) {
            _broadPhaseSystem.AddCollider(colliderEntity, aabb);

            const u32 broadPhaseID = _colliderComponentStore.GetBroadPhaseID(colliderEntity);

            VASSERT(!_broadPhaseIDToColliderEntityMap.contains(broadPhaseID), "Broad-phase ID already exists in the map when trying to add a collider.");

            _broadPhaseIDToColliderEntityMap.emplace(broadPhaseID, colliderEntity);
        }

        VE_INLINE void UpdateCollider(Entity entity) {
            _broadPhaseSystem.UpdateCollider(entity);
        }

        VE_INLINE void UpdateColliders() {
            _broadPhaseSystem.UpdateColliders();
        }

        VE_INLINE void RemoveNonCollidablePair(Entity bodyOneEntity, Entity bodyTwoEntity) {
            _nonCollidablePairs.erase(OverlappingPairs::ComputeBodiesIndexPair(bodyOneEntity, bodyTwoEntity));
        }

        VE_INLINE void RequestBroadPhaseCollisionCheck(Entity colliderEntity) {
            const u32 broadPhaseID = _colliderComponentStore.GetBroadPhaseID(colliderEntity);

            if (broadPhaseID != AABB_TREE_NULL_NODE) {
                _broadPhaseSystem.AddMovedCollider(broadPhaseID, colliderEntity);
            }
        }

        [[nodiscard]] VE_INLINE const AABB GetWorldAABB(Entity colliderEntity) const {
            const u32 broadPhaseID = _colliderComponentStore.GetBroadPhaseID(colliderEntity);

            VASSERT(broadPhaseID != AABB_TREE_NULL_NODE, "Invalid BroadPhaseID for collider.");
            return _broadPhaseSystem.GetFatAABB(broadPhaseID);
        }

        [[nodiscard]] VE_INLINE std::vector<ContactManifold> *GetCurrentContactManifolds() const {
            return _currentContactManifolds;
        }

        [[nodiscard]] VE_INLINE std::vector<ContactPoint> *GetCurrentContactPoints() const {
            return _currentContactPoints;
        }

        [[nodiscard]] VE_INLINE const std::vector<ContactPair> *GetCurrentContactPairs() const {
            return _currentContactPairs;
        }

        [[nodiscard]] VE_INLINE ContactPair &GetCurrentContactPairAtIndex(size_t index) {
            return (*_currentContactPairs)[index];
        }

        [[nodiscard]] VE_INLINE const OverlappingPair &GetOverlappingPair(u64 pairID) {
            return *_overlappingPairs.GetOverlappingPair(pairID);
        }

        VE_INLINE void EnableOverlappingPair(u64 pairID) {
            _overlappingPairs.EnablePair(pairID);
        }

        VE_INLINE void DisableOverlappingPair(u64 pairID) {
            _overlappingPairs.DisablePair(pairID);
        }

        void RemoveCollider(Entity colliderEntity);
        void AddNonCollidablePair(Entity bodyOneEntity, Entity bodyTwoEntity);

        /** @brief Reports the contacts and triggers of this step, then ends the step for the overlapping pairs. It must
         * be called in every step, even if there is no listener.
         * @param eventListener The listener, or nullptr if there is none. */
        void ReportContactsAndTriggers(EventListener *eventListener);

        void ComputeCollisions();
        void CreateContacts();

        void TestOverlap(Entity bodyOneEntity, Entity bodyTwoEntity);
        void TestOverlap(Entity bodyEntity, OverlapCallback &callback);
        void TestOverlap(OverlapCallback &callback);

        void TestCollision(Entity bodyOneEntity, Entity bodyTwoEntity, CollisionCallback &callback);
        void TestCollision(Entity bodyEntity, CollisionCallback &callback);
        void TestCollision(CollisionCallback &callback);

    private:
        const PhysicsWorldSettings &_settings;
        BodyComponentStore &_bodyComponentStore;
        ColliderComponentStore &_colliderComponentStore;
        RigidBodyComponentStore &_rigidBodyComponentStore;
        CollisionDispatch _collisionDispatch{};

        std::unordered_set<Pair<Entity, Entity>> _nonCollidablePairs{};
        OverlappingPairs _overlappingPairs;
        std::vector<Pair<u32, u32>> _broadphaseOverlappingPairs;
        BroadPhaseSystem _broadPhaseSystem;
        std::unordered_map<u32, Entity> _broadPhaseIDToColliderEntityMap;

        NarrowPhaseInput _narrowPhaseInput;
        std::vector<ContactPointData> _potentialContactPoints;
        std::vector<ContactManifoldData> _potentialContactManifolds;

        std::vector<ContactPair> _contactPairsOne;
        std::vector<ContactPair> _contactPairsTwo;
        std::vector<ContactPair> *_previousContactPairs = &_contactPairsOne;
        std::vector<ContactPair> *_currentContactPairs = &_contactPairsTwo;
        std::vector<ContactPair> _lostContactPairs;
        std::unordered_map<u64, u32> _previousPairIDToContactPairIndexMap;

        std::vector<ContactManifold> _contactManifoldsOne;
        std::vector<ContactManifold> _contactManifoldsTwo;
        std::vector<ContactManifold> *_previousContactManifolds = &_contactManifoldsOne;
        std::vector<ContactManifold> *_currentContactManifolds = &_contactManifoldsTwo;

        std::vector<ContactPoint> _contactPointsOne;
        std::vector<ContactPoint> _contactPointsTwo;
        std::vector<ContactPoint> *_previousContactPoints = &_contactPointsOne;
        std::vector<ContactPoint> *_currentContactPoints = &_contactPointsTwo;

        HalfEdgeMesh &_triangleHalfEdgeMesh;

        size_t _previousPotentialContactManifoldsCount = 0;
        size_t _previousPotentialContactPointsCount = 0;

        void computeBroadPhase();
        void computeMiddlePhase(NarrowPhaseInput &batches, bool reportContacts, bool isWorldQuery);
        void computeMiddlePhaseCollisionSnapshot(std::vector<u64> &convexPairs, std::vector<u64> &concavePairs, NarrowPhaseInput &batches, bool reportContacts);
        void computeNarrowPhase();
        bool computeNarrowPhaseOverlapSnapshot(NarrowPhaseInput &batches, OverlapCallback *callback);

        bool computeNarrowPhaseCollisionSnapshot(NarrowPhaseInput &batches, CollisionCallback &callback);

        void computeOverlapSnapshotContactPairs(NarrowPhaseInput &batches, std::vector<ContactPair> &contactPair);
        void computeOverlapSnapshotContactPairs(NarrowPhaseDataBatch &batch,
                                                std::vector<ContactPair> &contactPairs,
                                                std::unordered_set<u64> overlappingContactPairIDs) const;
        void updateOverlappingPairs(const std::vector<Pair<u32, u32>> &overlappingNodes);
        void removeNonOverlappingPairs();
        void disableOverlappingPair(u64 pairID);
        void removeOverlappingPair(u64 pairID, bool notifyLostContact);
        void removeConvexOverlappingPairWithIndex(u64 pairIndex);
        void removeConcaveOverlappingPairWithIndex(u64 pairIndex);
        void addLostContactPair(OverlappingPair &pair);
        bool testNarrowPhaseCollision(NarrowPhaseInput &batches, bool clipWithPreviousAxisIfStillColliding);
        void computeConvexVsConcaveMiddlePhase(ConcaveOverlappingPair &overlappingPair, NarrowPhaseInput &batches, bool reportContacts);
        void swapPreviousAndCurrentContacts();
        void processPotentialContacts(NarrowPhaseDataBatch &batch,
                                      bool updateLastFrameData,
                                      std::vector<ContactPointData> &potentialContactPoints,
                                      std::vector<ContactManifoldData> &potentialContactManifolds,
                                      std::unordered_map<u64, u32> &mapPairIdToContactPairIndex,
                                      std::vector<ContactPair> &contactPairs);
        void processAllPotentialContacts(NarrowPhaseInput &batches,
                                         bool updateLastFrameInfo,
                                         std::vector<ContactPointData> &potentialContactPoints,
                                         std::vector<ContactManifoldData> &potentialContactManifolds,
                                         std::vector<ContactPair> &contactPairs);
        void reducePotentialContactManifolds(std::vector<ContactPair> &contactPairs,
                                             std::vector<ContactManifoldData> &potentialContactManifolds,
                                             const std::vector<ContactPointData> &potentialContactPoints) const;
        void addContactPairsToBodies();
        void computeMapPreviousContactPairs();
        void computeLostContactPairs();
        void createSnapshotContacts(std::vector<ContactPair> &contactPairs,
                                    std::vector<ContactManifold> &contactManifolds,
                                    std::vector<ContactPoint> &contactPoints,
                                    std::vector<ContactManifoldData> &potentialContactManifolds,
                                    std::vector<ContactPointData> &potentialContactPoints);
        void initContactsWithPreviousOnes();
        void reduceContactPoints(ContactManifoldData &manifold,
                                 const TransformComponent &shapeOneToWorldTransform,
                                 const std::vector<ContactPointData> &potentialContactPoints) const;

        void reportContacts(CollisionCallback &callback,
                            std::vector<ContactPair> &contactPairs,
                            // std::vector<ContactManifold> &manifolds,
                            std::vector<ContactPoint> &contactPoints,
                            std::vector<ContactPair> &lostContactPairs);

        void reportTriggers(EventListener &eventListener, std::vector<ContactPair> *contactPairs, std::vector<ContactPair> &lostContactPairs);
        // void reportDebugRenderingContacts(std::vector<ContactPair> *contactPairs,
        //                                   std::vector<ContactManifold> *manifolds,
        //                                   std::vector<ContactPoint> *contactPoints,
        //                                   std::vector<ContactPair> &lostContactPairs);
        f32 computePotentialManifoldLargestContactDepth(const ContactManifoldData &manifold, const std::vector<ContactPointData> &potentialContactPoints) const;
        void filterOverlappingPairs(Entity bodyEntity, std::vector<u64> &convexPairs, std::vector<u64> &concavePairs) const;
        void filterOverlappingPairs(Entity body1Entity, Entity body2Entity, std::vector<u64> &convexPairs, std::vector<u64> &concavePairs) const;
        void removeItemAtInArray(u32 array[], size_t index, u32 &arraySize) const;
        void removeDuplicatedContactPointsInManifold(ContactManifoldData &manifold, const std::vector<ContactPointData> &potentialContactPoints) const;
    };

} // namespace Vulkyrie
