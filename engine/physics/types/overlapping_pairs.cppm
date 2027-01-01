module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.types.overlapping_pairs;

import std;
import :internal.components.collider_component_store;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.pair;
import vulkyrie.core.utilities;
import vulkyrie.ecs.entity;
import vulkyrie.physics.types.collision_dispatch;
import vulkyrie.physics.types.last_frame_collision_data;
import vulkyrie.physics.types.narrow_phase_algorithm;

namespace Vulkyrie {

    /** @brief Two colliders whose bounding boxes overlap in the broad phase. The narrow phase tests whether the shapes
     * inside these boxes really collide.
     */
    struct OverlappingPair {
        /** @brief The ID of the pair, computed with PairNumbers() from the larger and the smaller one of the two broad
         * phase IDs. The order of the colliders therefore doesn't matter. */
        u64 PairID;

        /** @brief The ID of the first collider in the AABB tree of the broad phase. */
        u32 ColliderOneBroadPhaseID;

        /** @brief The ID of the second collider in the AABB tree of the broad phase. */
        u32 ColliderTwoBroadPhaseID;

        /** @brief The entity of the first collider. */
        Entity ColliderOneEntity;

        /** @brief The entity of the second collider. */
        Entity ColliderTwoEntity;

        /** @brief Whether one of the colliders has moved, so that the broad phase must test again whether the bounding
         * boxes still overlap. If they don't, the pair is removed. */
        bool RequiresCollisionCheck;

        /** @brief The algorithm that tests this pair in the narrow phase. */
        NarrowPhaseAlgorithm NarrowPhaseAlgorithmToUse;

        /** @brief Whether the shapes collided in the previous step. */
        bool WereCollidingLastFrame;

        /** @brief Whether the shapes collide in the current step. */
        bool AreCollidingThisFrame;

        /** @brief Whether the collision system tests this pair. It is false while neither of the two bodies can move,
         * because each of them is asleep or static. */
        bool IsEnabled;

        /** @brief Creates the pair.
         * @param pairID The ID of the pair, see `PairID`.
         * @param colliderOneBroadPhaseID The broad phase ID of the first collider.
         * @param colliderTwoBroadPhaseID The broad phase ID of the second collider.
         * @param colliderOneEntity The entity of the first collider.
         * @param colliderTwoEntity The entity of the second collider.
         * @param narrowPhaseAlgorithmToUse The algorithm that tests the pair in the narrow phase.
         * @param isEnabled Whether the pair is enabled, see `IsEnabled`.
         */
        explicit OverlappingPair(u64 pairID,
                                 u32 colliderOneBroadPhaseID,
                                 u32 colliderTwoBroadPhaseID,
                                 Entity colliderOneEntity,
                                 Entity colliderTwoEntity,
                                 NarrowPhaseAlgorithm narrowPhaseAlgorithmToUse,
                                 bool isEnabled)
            : PairID(pairID)
            , ColliderOneBroadPhaseID(colliderOneBroadPhaseID)
            , ColliderTwoBroadPhaseID(colliderTwoBroadPhaseID)
            , ColliderOneEntity(colliderOneEntity)
            , ColliderTwoEntity(colliderTwoEntity)
            , RequiresCollisionCheck(false)
            , NarrowPhaseAlgorithmToUse(narrowPhaseAlgorithmToUse)
            , WereCollidingLastFrame(false)
            , AreCollidingThisFrame(false)
            , IsEnabled(isEnabled) {
        }

        virtual ~OverlappingPair() = default;
    };

    /** @brief An overlapping pair of two convex shapes. */
    struct ConvexOverlappingPair : public OverlappingPair {
    public:
        /** @brief The result of the narrow phase in the previous step. GJK and SAT start with its separating axis,
         * which makes them faster because the axis rarely changes much between two steps. */
        Vulkyrie::LastFrameCollisionData LastFrameCollisionInfo;

        /** @brief Creates the pair.
         * @param pairID The ID of the pair, see `PairID`.
         * @param colliderOneBroadPhaseID The broad phase ID of the first collider.
         * @param colliderTwoBroadPhaseID The broad phase ID of the second collider.
         * @param colliderOneEntity The entity of the first collider.
         * @param colliderTwoEntity The entity of the second collider.
         * @param narrowPhaseAlgorithmToUse The algorithm that tests the pair in the narrow phase.
         * @param isEnabled Whether the pair is enabled, see `IsEnabled`.
         */
        explicit ConvexOverlappingPair(u64 pairID,
                                       u32 colliderOneBroadPhaseID,
                                       u32 colliderTwoBroadPhaseID,
                                       Entity colliderOneEntity,
                                       Entity colliderTwoEntity,
                                       NarrowPhaseAlgorithm narrowPhaseAlgorithmToUse,
                                       bool isEnabled)
            : OverlappingPair(
                  pairID, colliderOneBroadPhaseID, colliderTwoBroadPhaseID, colliderOneEntity, colliderTwoEntity, narrowPhaseAlgorithmToUse, isEnabled)
            , LastFrameCollisionInfo() {};
    };

    /** @brief An overlapping pair of a convex shape and a concave shape, such as a triangle mesh.
     *
     * The narrow phase tests the convex shape against each triangle that it overlaps. The result of the previous step
     * is therefore stored for each triangle. ClearObsoleteLastFrameCollisionData() removes the results of triangles
     * that don't overlap anymore.
     */
    struct ConcaveOverlappingPair : public OverlappingPair {
    public:
        /** @brief Whether the first collider has the convex shape. If it is false, the second collider has it. */
        bool IsFirstShapeConvex;

        /** @brief The result of the previous step for each pair of sub-shapes. The key is computed with PairNumbers()
         * from the larger and the smaller sub-shape ID. This map owns the objects that it points to. */
        std::unordered_map<size_t, LastFrameCollisionData *> LastFrameCollisionDataMap;

        /** @brief Creates the pair.
         * @param pairID The ID of the pair, see `PairID`.
         * @param colliderOneBroadPhaseID The broad phase ID of the first collider.
         * @param colliderTwoBroadPhaseID The broad phase ID of the second collider.
         * @param colliderOneEntity The entity of the first collider.
         * @param colliderTwoEntity The entity of the second collider.
         * @param narrowPhaseAlgorithmToUse The algorithm that tests the pair in the narrow phase.
         * @param isFirstShapeConvex Whether the first collider has the convex shape.
         * @param isEnabled Whether the pair is enabled, see `IsEnabled`.
         */
        explicit ConcaveOverlappingPair(u64 pairID,
                                        u32 colliderOneBroadPhaseID,
                                        u32 colliderTwoBroadPhaseID,
                                        Entity colliderOneEntity,
                                        Entity colliderTwoEntity,
                                        NarrowPhaseAlgorithm narrowPhaseAlgorithmToUse,
                                        bool isFirstShapeConvex,
                                        bool isEnabled)
            : OverlappingPair(
                  pairID, colliderOneBroadPhaseID, colliderTwoBroadPhaseID, colliderOneEntity, colliderTwoEntity, narrowPhaseAlgorithmToUse, isEnabled)
            , IsFirstShapeConvex(isFirstShapeConvex) {
        }

        /** @brief Deletes the results of the previous step for all pairs of sub-shapes. */
        void DestroyLastFrameCollisionData() {
            for (auto &entry : LastFrameCollisionDataMap) {
                delete entry.second;
            }

            LastFrameCollisionDataMap.clear();
        }

        /** @brief Returns the result of the previous step for a pair of sub-shapes, and creates it if it doesn't exist
         * yet. The result is marked as still in use, so the next ClearObsoleteLastFrameCollisionData() keeps it. The
         * order of the two IDs doesn't matter.
         * @param shapeOneID The ID of the first sub-shape, such as the index of a triangle.
         * @param shapeTwoID The ID of the second sub-shape.
         * @returns A pointer to the result. The pair owns it.
         */
        LastFrameCollisionData *AddLastFrameCollisionDataIfNecessary(u32 shapeOneID, u32 shapeTwoID) {
            u32 maxShapeID = shapeOneID;
            u32 minShapeID = shapeTwoID;

            if (shapeTwoID > shapeOneID) {
                maxShapeID = shapeTwoID;
                minShapeID = shapeOneID;
            }

            const u64 shapeIDPair = PairNumbers(maxShapeID, minShapeID);

            auto it = LastFrameCollisionDataMap.find(shapeIDPair);

            if (it != LastFrameCollisionDataMap.end()) {
                it->second->IsObsolete = false;
                return it->second;
            } else {
                auto *newData = new LastFrameCollisionData();
                LastFrameCollisionDataMap[shapeIDPair] = newData;
                return newData;
            }
        }

        /** @brief Deletes the results that weren't used since the previous call. All others are marked as obsolete, so
         * that the next call deletes them if they aren't used until then.
         */
        void ClearObsoleteLastFrameCollisionData() {
            for (auto it = LastFrameCollisionDataMap.begin(); it != LastFrameCollisionDataMap.end();) {
                if (it->second->IsObsolete) {
                    delete it->second;
                    it = LastFrameCollisionDataMap.erase(it);
                } else {
                    it->second->IsObsolete = true;
                    ++it;
                }
            }
        }
    };

    /** @brief Holds all overlapping pairs that the broad phase has found.
     *
     * There are four lists, because convex and concave pairs are stored separately, and each kind has one list for the
     * active pairs and one for the disabled ones. A pair is disabled while neither of its bodies can move. It stays in
     * the disabled list, so that it can be enabled again without searching for it in the broad phase.
     *
     * Each list has a map from the ID of a pair to its index. Adding, finding and removing a pair therefore takes
     * constant time. When a pair is removed, the last pair of the list takes its place, so the order of the pairs
     * changes.
     */
    class OverlappingPairs final {
    public:
        /** @brief Creates an object without pairs.
         * @param colliderStore The colliders that the pairs consist of. Each collider keeps the IDs of its own pairs.
         * @param collisionDispatch Selects the narrow phase algorithm for two shapes.
         */
        explicit OverlappingPairs(ColliderComponentStore &colliderStore, CollisionDispatch &collisionDispatch);

        VE_DELETE_MOVE_AND_COPY(OverlappingPairs);

        /** @brief Removes all pairs. */
        ~OverlappingPairs();

        /** @brief Enables a disabled pair, which moves it to the list of active pairs.
         * @param pairID The ID of the pair. The pair must be disabled.
         */
        void EnablePair(u64 pairID);

        /** @brief Disables an active pair, which moves it to the list of disabled pairs.
         * @param pairID The ID of the pair. The pair must be active.
         */
        void DisablePair(u64 pairID);

        /** @brief Enables a disabled convex pair.
         * @param pairIndex The index of the pair in the list of disabled convex pairs.
         */
        void EnableConvexPairWithIndex(size_t pairIndex);

        /** @brief Disables an active convex pair.
         * @param pairIndex The index of the pair in the list of active convex pairs.
         */
        void DisableConvexPairWithIndex(size_t pairIndex);
        /** @brief Enables a disabled concave pair.
         * @param pairIndex The index of the pair in the list of disabled concave pairs.
         */
        void EnableConcavePairWithIndex(size_t pairIndex);

        /** @brief Disables an active concave pair.
         * @param pairIndex The index of the pair in the list of active concave pairs.
         */
        void DisableConcavePairWithIndex(size_t pairIndex);

        /** @brief Adds a pair, selects its narrow phase algorithm, and adds its ID to the list of pairs of both
         * colliders.
         * @param colliderOneIndex The index of the first collider in the collider store.
         * @param colliderTwoIndex The index of the second collider in the collider store.
         * @param isConvexPair True if both shapes are convex, false if one of them is concave.
         * @returns The ID of the new pair.
         */
        size_t AddPair(size_t colliderOneIndex, size_t colliderTwoIndex, bool isConvexPair);

        /** @brief Removes an active or disabled pair, and removes its ID from the lists of both colliders.
         * @param pairID The ID of the pair.
         */
        void RemovePair(u64 pairID);

        /** @brief Removes an active convex pair. The last active convex pair takes its index.
         * @param pairIndex The index of the pair in the list of active convex pairs.
         * @param removeFromColliders Whether to remove the ID of the pair from the lists of both colliders.
         */
        void RemoveConvexPairWithIndex(size_t pairIndex, bool removeFromColliders = true);

        /** @brief Removes an active concave pair and its results of the previous step. The last active concave pair
         * takes its index.
         * @param pairIndex The index of the pair in the list of active concave pairs.
         * @param removeFromColliders Whether to remove the ID of the pair from the lists of both colliders.
         */
        void RemoveConcavePairWithIndex(size_t pairIndex, bool removeFromColliders = true);

        /** @brief Deletes the results of the previous step that aren't used anymore, for all active concave pairs. See
         * ConcaveOverlappingPair::ClearObsoleteLastFrameCollisionData(). */
        void ClearObsoleteLastFrameCollisionData();

        /** @brief Ends a step for all active pairs, by copying AreCollidingThisFrame to WereCollidingLastFrame. */
        void UpdateCollidingInLastFrame();

        /** @brief Checks whether a pair is disabled.
         * @param pairID The ID of the pair.
         * @returns True if the pair exists and is disabled, false otherwise.
         */
        [[nodiscard]] VE_INLINE bool IsPairDisabled(u64 pairID) const {
            return _disabledConvexPairIDToPairIndexMap.contains(pairID) || _disabledConcavePairIDToPairIndexMap.contains(pairID);
        }

        /** @brief Sets whether the broad phase must test again if the bounding boxes of a pair still overlap.
         * @param pairID The ID of the pair. The pair must be active.
         * @param requiresCollisionCheck True if one of the colliders has moved, false if the boxes were just tested.
         */
        VE_INLINE void SetRequiresCollisionCheck(u64 pairID, bool requiresCollisionCheck) {
            VASSERT(_convexPairIDToPairIndexMap.contains(pairID) || _concavePairIDToPairIndexMap.contains(pairID),
                    "Trying to set requires collision check for a pair ID that does not exist.");

            auto it = _convexPairIDToPairIndexMap.find(pairID);

            if (it != _convexPairIDToPairIndexMap.end()) {
                _convexPairs[it->second].RequiresCollisionCheck = requiresCollisionCheck;
            } else {
                _concavePairs[_concavePairIDToPairIndexMap[pairID]].RequiresCollisionCheck = requiresCollisionCheck;
            }
        }

        /** @brief Returns an active or disabled pair.
         * @param pairID The ID of the pair.
         * @returns A pointer to the pair, or nullptr if there is no pair with this ID. Adding, removing, enabling or
         * disabling a pair invalidates it.
         */
        [[nodiscard]] VE_INLINE OverlappingPair *GetOverlappingPair(u64 pairID) {
            auto it = _convexPairIDToPairIndexMap.find(pairID);
            if (it != _convexPairIDToPairIndexMap.end()) {
                return &_convexPairs[it->second];
            }

            it = _concavePairIDToPairIndexMap.find(pairID);
            if (it != _concavePairIDToPairIndexMap.end()) {
                return &_concavePairs[it->second];
            }

            it = _disabledConvexPairIDToPairIndexMap.find(pairID);
            if (it != _disabledConvexPairIDToPairIndexMap.end()) {
                return &_disabledConvexPairs[it->second];
            }

            it = _disabledConcavePairIDToPairIndexMap.find(pairID);
            if (it != _disabledConcavePairIDToPairIndexMap.end()) {
                return &_disabledConcavePairs[it->second];
            }

            return nullptr;
        }

        /**
         * @brief Returns the active convex pairs. Adding, removing, enabling or disabling a pair invalidates the view.
         * @returns A view of the active convex pairs.
         */
        [[nodiscard]] VE_INLINE std::span<ConvexOverlappingPair> GetConvexPairs() {
            return _convexPairs;
        }

        /**
         * @brief Returns the active convex pairs. Adding, removing, enabling or disabling a pair invalidates the view.
         * @returns A read-only view of the active convex pairs.
         */
        [[nodiscard]] VE_INLINE std::span<const ConvexOverlappingPair> GetConvexPairs() const {
            return _convexPairs;
        }

        /**
         * @brief Returns the active concave pairs. Adding, removing, enabling or disabling a pair invalidates the view.
         * @returns A view of the active concave pairs.
         */
        [[nodiscard]] VE_INLINE std::span<ConcaveOverlappingPair> GetConcavePairs() {
            return _concavePairs;
        }

        /**
         * @brief Returns the active concave pairs. Adding, removing, enabling or disabling a pair invalidates the view.
         * @returns A read-only view of the active concave pairs.
         */
        [[nodiscard]] VE_INLINE std::span<const ConcaveOverlappingPair> GetConcavePairs() const {
            return _concavePairs;
        }

        /**
         * @brief Returns the active convex pair with the given ID.
         * @param pairID The ID of an active convex pair.
         * @returns A reference to the pair.
         */
        [[nodiscard]] VE_INLINE ConvexOverlappingPair &GetConvexPair(u64 pairID) {
            const auto it = _convexPairIDToPairIndexMap.find(pairID);
            VASSERT(it != _convexPairIDToPairIndexMap.end(), "There is no active convex pair with this ID.");

            return _convexPairs[it->second];
        }

        /**
         * @brief Returns the active concave pair with the given ID.
         * @param pairID The ID of an active concave pair.
         * @returns A reference to the pair.
         */
        [[nodiscard]] VE_INLINE ConcaveOverlappingPair &GetConcavePair(u64 pairID) {
            const auto it = _concavePairIDToPairIndexMap.find(pairID);
            VASSERT(it != _concavePairIDToPairIndexMap.end(), "There is no active concave pair with this ID.");

            return _concavePairs[it->second];
        }

        /** @brief Returns two bodies in a fixed order, so that the result is the same for (a, b) and (b, a). It can
         * therefore be used as a key for the two bodies.
         * @param bodyOneEntity The entity of one body.
         * @param bodyTwoEntity The entity of the other body.
         * @returns Both entities. The one with the lower ID comes first.
         */
        VE_INLINE static Pair<Entity, Entity> ComputeBodiesIndexPair(Entity bodyOneEntity, Entity bodyTwoEntity) {
            VASSERT(bodyOneEntity != bodyTwoEntity, "Cannot compute bodies index pair for the same entity.");

            if (bodyOneEntity.GetID() < bodyTwoEntity.GetID()) {
                return { bodyOneEntity, bodyTwoEntity };
            } else {
                return { bodyTwoEntity, bodyOneEntity };
            }
        }

    private:
        std::vector<ConvexOverlappingPair> _convexPairs;
        std::vector<ConvexOverlappingPair> _disabledConvexPairs;
        std::vector<ConcaveOverlappingPair> _concavePairs;
        std::vector<ConcaveOverlappingPair> _disabledConcavePairs;
        std::unordered_map<u64, size_t> _convexPairIDToPairIndexMap;
        std::unordered_map<u64, size_t> _disabledConvexPairIDToPairIndexMap;
        std::unordered_map<u64, size_t> _concavePairIDToPairIndexMap;
        std::unordered_map<u64, size_t> _disabledConcavePairIDToPairIndexMap;
        ColliderComponentStore &_colliderComponentStore;
        CollisionDispatch &_collisionDispatch;

        void removeDisabledConvexPairWithIndex(size_t pairIndex, bool removeFromColliders);
        void removeDisabledConcavePairWithIndex(size_t pairIndex, bool removeFromColliders);
    };

} // namespace Vulkyrie
