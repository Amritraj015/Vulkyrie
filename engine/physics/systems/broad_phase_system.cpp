module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.world;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.pair;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.physics_constants;

namespace Vulkyrie {

    BroadPhaseSystem::BroadPhaseSystem(ColliderComponentStore &colliderStore, TransformComponentStore &transformStore, OverlappingPairs &overlappingPairs)
        : _colliderComponentStore(colliderStore)
        , _transformComponentStore(transformStore)
        , _overlappingPairs(overlappingPairs) {
        _movedShapes.reserve(AABB_TREE_DEFAULT_INITIAL_NODE_CAPACITY);
    }

    void BroadPhaseSystem::AddCollider(Entity colliderEntity, const AABB &aabb) {
        VASSERT(_colliderComponentStore.GetBroadPhaseID(colliderEntity) == AABB_TREE_NULL_NODE, "Collider is already in the broad phase system.");

        // Add the collider to the AABB tree.
        const u32 broadPhaseID = _aabbTree.AddObject(aabb, static_cast<size_t>(colliderEntity.GetID()));

        // Set the broad-phase ID for this collider in the collider component store.
        _colliderComponentStore.SetBroadPhaseID(colliderEntity, broadPhaseID);

        // Treat a new collider like one that has moved, so that the next step searches for its overlapping pairs.
        AddMovedCollider(broadPhaseID, colliderEntity);
    }

    void BroadPhaseSystem::RemoveCollider(Entity colliderEntity) {
        // Get the broad-phase ID for this collider from the collider component store.
        const u32 broadPhaseID = _colliderComponentStore.GetBroadPhaseID(colliderEntity);

        VASSERT(broadPhaseID != AABB_TREE_NULL_NODE, "Collider is not in the broad phase system.");

        // The collider isn't part of the broad phase anymore.
        _colliderComponentStore.SetBroadPhaseID(colliderEntity, AABB_TREE_NULL_NODE);

        // Remove the collider object from the AABB tree using its broad-phase ID.
        _aabbTree.RemoveObject(broadPhaseID);

        // Remove this collider from the list of moved colliders. This searches the whole list, which is acceptable
        // because colliders are rarely removed.
        std::erase(_movedShapes, broadPhaseID);
    }

    void BroadPhaseSystem::UpdateCollider(Entity entity) {
        VASSERT(_colliderComponentStore.HasComponent(entity), "Entity does not have a ColliderComponent.");

        // Get the index of the collider component associated with this entity from the collider component store.
        const size_t index = _colliderComponentStore.GetEntityIndex(entity);

        // Update the state of this collider in the AABB tree based on its current transform and collision shape.
        updateColliderComponentStore(index, 1);
    }

    void BroadPhaseSystem::UpdateColliders() {
        const size_t activeColliderCount = _colliderComponentStore.GetActiveComponentCount();

        // Update the state of all active colliders in the collider component store.
        if (activeColliderCount > 0) {
            updateColliderComponentStore(0, activeColliderCount);
        }
    }

    void BroadPhaseSystem::AddMovedCollider(u32 broadPhaseID, Entity colliderEntity) {
        VASSERT(broadPhaseID != AABB_TREE_NULL_NODE, "Collider must already be in the broad phase system to be moved.");

        // Add the broad-phase ID of this moved collider to the set of moved colliders.
        _movedShapes.emplace_back(broadPhaseID);

        // The bounding boxes of all pairs with this collider have to be tested again.
        for (const u64 pairID : _colliderComponentStore.GetOverlappingPairs(colliderEntity)) {
            _overlappingPairs.SetRequiresCollisionCheck(pairID, true);
        }
    }

    bool BroadPhaseSystem::TestOverlap(u32 shapeOneBroadPhaseID, u32 shapeTwoBroadPhaseID) const {
        VASSERT(shapeOneBroadPhaseID != AABB_TREE_NULL_NODE && shapeTwoBroadPhaseID != AABB_TREE_NULL_NODE,
                "Both colliders must be in the broad phase system to test for overlap.");

        // Get the fat AABBs of both colliders, which are a little larger than the colliders themselves.
        const AABB &aabbOne = _aabbTree.GetFatAABB(shapeOneBroadPhaseID);
        const AABB &aabbTwo = _aabbTree.GetFatAABB(shapeTwoBroadPhaseID);

        // Check if these shapes overlap.
        return aabbOne.CollidesWith(aabbTwo);
    }

    void BroadPhaseSystem::ComputeOverlappingPairs(std::vector<Pair<u32, u32>> &outOverlappingPairs) {
        // Find all pairs in which at least one collider has moved.
        _aabbTree.QueryOverlappingPairs(_movedShapes, outOverlappingPairs);

        // All moved colliders are processed now.
        _movedShapes.clear();
    }

    void BroadPhaseSystem::updateColliderComponentStore(size_t startIndex, size_t count) {
        VASSERT(count > 0, "Count must be greater than 0.");
        VASSERT(startIndex < _colliderComponentStore.GetTotalComponentCount(), "Start index must be within the bounds of the collider component store.");
        VASSERT(startIndex + count <= _colliderComponentStore.GetTotalComponentCount(),
                "Start index and count must be within the bounds of the collider component store.");

        // Update the AABB tree for each collider in the range.
        for (size_t i = startIndex; i < startIndex + count; i++) {
            // Get the broad-phase ID for this collider from the collider component store.
            const u32 broadPhaseID = _colliderComponentStore.GetBroadPhaseIDAtIndex(i);

            // Skip a collider that isn't part of the broad phase.
            if (AABB_TREE_NULL_NODE != broadPhaseID) {

                // Get the body entity associated with this collider from the collider component store.
                const Entity bodyEntity = _colliderComponentStore.GetBodyEntityAtIndex(i);

                // Get the transform component of the body entity from the transform component store.
                const TransformComponent &transform = _transformComponentStore.GetTransform(bodyEntity);

                // Get the local-to-body transform for this collider from the collider component store.
                const TransformComponent &localToBodyTransform = _colliderComponentStore.GetLocalToBodyTransformAtIndex(i);

                // Compute the AABB of the collision shape in world space.
                const AABB aabb = _colliderComponentStore.GetCollisionShapeAtIndex(i).ComputeTransformedAABB(transform * localToBodyTransform);

                // If the size of the shape has changed, the collider must be inserted into the tree again. Without
                // this, the tree keeps the old fat AABB as long as it contains the new AABB, even if it is much too
                // large.
                const bool forceReInsert = _colliderComponentStore.HasCollisionShapeChangedSizeAtIndex(i);

                const bool wasReInserted = _aabbTree.UpdateObject(broadPhaseID, aabb, forceReInsert);

                // If the tree has a new AABB for the collider, search for its overlapping pairs in this step.
                if (wasReInserted) {
                    AddMovedCollider(broadPhaseID, _colliderComponentStore.GetEntityAtIndex(i));
                }

                // The tree now holds the shape's current size.
                _colliderComponentStore.AcknowledgeCollisionShapeSizeAtIndex(i);
            }
        }
    }

} // namespace Vulkyrie
