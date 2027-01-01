module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.systems.broad_phase_system;

import std;
import :internal.components.collider_component_store;
import :internal.components.transform_component_store;
import :internal.types.overlapping_pairs;
import vulkyrie.core.types;
import vulkyrie.core.types.pair;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.broadphase.dynamic_aabb_tree;
import vulkyrie.physics.collision.shapes.aabb;

namespace Vulkyrie {

    /** @brief Finds the pairs of colliders that may collide, which is the broad phase of the collision detection.
     *
     * It keeps an enlarged bounding box of each collider (fat AABB) in a dynamic AABB tree. The tree is only updated
     * when a collider leaves its fat AABB. When that happens, this system searches for the colliders that overlap it,
     * and marks its existing overlapping pairs so that the collision system tests them again. The narrow phase then
     * decides which of these pairs really collide. */
    class BroadPhaseSystem final {
    public:
        /** @brief Creates a broad phase without colliders. Everything that is passed in must outlive the system.
         * @param colliderStore The colliders. This system stores their broad phase IDs there.
         * @param transformStore The transforms of the bodies that the colliders are attached to.
         * @param overlappingPairs The pairs that are marked when one of their colliders has moved. */
        explicit BroadPhaseSystem(ColliderComponentStore &colliderStore, TransformComponentStore &transformStore, OverlappingPairs &overlappingPairs);

        VE_DELETE_MOVE_AND_COPY(BroadPhaseSystem);

        /** @brief Destructor for BroadPhaseSystem. */
        ~BroadPhaseSystem() = default;

        /** @brief Adds a collider to the AABB tree and stores its broad phase ID in the collider store.
         * @param colliderEntity The entity of the collider. It can't be part of the broad phase yet.
         * @param aabb The AABB of the collider in world space. */
        void AddCollider(Entity colliderEntity, const AABB &aabb);

        /** @brief Removes a collider from the AABB tree, so that it can't be part of a collision anymore.
         * @param colliderEntity The entity of the collider. It must be part of the broad phase. */
        void RemoveCollider(Entity colliderEntity);

        /** @brief Updates the AABB tree for one collider after it has moved or its shape has changed.
         * @param entity The entity of the collider. */
        void UpdateCollider(Entity entity);

        /** @brief Updates the AABB tree for all colliders of enabled bodies. A collider that is still inside its fat
         * AABB doesn't change the tree. */
        void UpdateColliders();

        /** @brief Marks a collider as moved. The next call to ComputeOverlappingPairs() searches for the colliders that
         * overlap it, and the collision system tests its existing overlapping pairs again.
         * @param broadPhaseID The broad phase ID of the collider.
         * @param colliderEntity The entity of the collider. */
        void AddMovedCollider(u32 broadPhaseID, Entity colliderEntity);

        /** @brief Tests whether the fat AABBs of two colliders overlap.
         * @param shapeOneBroadPhaseID The broad phase ID of the first collider.
         * @param shapeTwoBroadPhaseID The broad phase ID of the second collider.
         * @returns True if the fat AABBs overlap, false otherwise. */
        bool TestOverlap(u32 shapeOneBroadPhaseID, u32 shapeTwoBroadPhaseID) const;

        /** @brief Finds all pairs of colliders whose fat AABBs overlap and of which at least one has moved since the
         * last call. It then clears the list of moved colliders.
         * @param outOverlappingPairs Receives the pairs, as the broad phase IDs of both colliders. */
        void ComputeOverlappingPairs(std::vector<Pair<u32, u32>> &outOverlappingPairs);

        /** @brief Returns the fat AABB of a collider. It is larger than the collider, so that the tree doesn't change
         * for every small movement.
         * @param broadPaseID The broad phase ID of the collider.
         * @returns A const reference to the fat AABB in world space. */
        [[nodiscard]] VE_INLINE const AABB &GetFatAABB(u32 broadPaseID) const {
            return _aabbTree.GetFatAABB(broadPaseID);
        }

    private:
        /** @brief The tree with the fat AABBs of all colliders. */
        DynamicAABBTree _aabbTree;

        /** @brief The colliders. */
        ColliderComponentStore &_colliderComponentStore;

        /** @brief The transforms of the bodies. */
        TransformComponentStore &_transformComponentStore;

        /** @brief The overlapping pairs. The collision system owns them. */
        OverlappingPairs &_overlappingPairs;

        /** @brief The broad phase IDs of the colliders that have moved since the last call to
         * ComputeOverlappingPairs(). */
        std::vector<u32> _movedShapes;

        /** @brief Updates the AABB tree for a range of colliders in the collider store. Colliders that aren't part of
         * the broad phase are skipped.
         * @param startIndex The index of the first collider.
         * @param count The number of colliders. It must be greater than 0. */
        void updateColliderComponentStore(size_t startIndex, size_t count);
    };

} // namespace Vulkyrie
