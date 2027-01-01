module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.components.collider_component_store;

import std;
import :internal.components.component_store;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.collision.shapes.collision_shape;
import vulkyrie.physics.components.transform_component;
import vulkyrie.physics.types.material;

namespace Vulkyrie {

    /** @brief The data for adding a collider to the store, see `ColliderComponentStore::AddComponent`. The store copies
     * it, so it can be a temporary object. */
    struct ColliderComponent final {
    public:
        /** @brief The entity of the rigid body to which this collider is attached. */
        Entity BodyEntity;

        /** @brief Transform from the collider's local space to the owning body's local space. */
        TransformComponent LocalToBodyTransform;

        /** @brief The shape of the collider. It must live as long as the component. */
        Vulkyrie::CollisionShape *CollisionShape;

        /** @brief The collision categories that the collider belongs to. Each bit stands for one category. */
        u16 CollisionCategoryBits;

        /** @brief The collision categories that the collider can collide with. Two colliders can only collide if each
         * one's mask contains a category of the other one:
         * (one.CollisionCategoryBits & two.CollidesWithMaskBits) != 0 and (two.CollisionCategoryBits &
         * one.CollidesWithMaskBits) != 0. */
        u16 CollidesWithMaskBits;

        /** @brief Transform from the collider's local space to world space, updated each simulation step. */
        TransformComponent LocalToWorldTransform;

        /** @brief Physical material properties (friction, restitution, etc.) for this collider. */
        Vulkyrie::Material Material;

        /** @brief Creates the data of a collider.
         * @param bodyEntity The entity of the body that the collider is attached to.
         * @param localToBodyTransform The transform from the collider's local space to the body's local space.
         * @param collisionShape The shape of the collider. It must live as long as the component.
         * @param collisionCategoryBits The collision categories that the collider belongs to.
         * @param collidesWithMaskBits The collision categories that the collider can collide with.
         * @param localToWorldTransform The transform from the collider's local space to world space.
         * @param material The friction, restitution and density of the collider. */
        ColliderComponent(Entity bodyEntity,
                          const TransformComponent &localToBodyTransform,
                          Vulkyrie::CollisionShape *collisionShape,
                          u16 collisionCategoryBits,
                          u16 collidesWithMaskBits,
                          const TransformComponent &localToWorldTransform,
                          const Vulkyrie::Material &material)
            : BodyEntity(bodyEntity)
            , LocalToBodyTransform(localToBodyTransform)
            , CollisionShape(collisionShape)
            , CollisionCategoryBits(collisionCategoryBits)
            , CollidesWithMaskBits(collidesWithMaskBits)
            , LocalToWorldTransform(localToWorldTransform)
            , Material(material) {
        }
    };

    /** @brief Holds the data of all colliders, such as their shapes, materials, transforms and collision filters.
     *
     * Each property has an array of its own, and the data of one collider has the same index in all of them (structure
     * of arrays). A loop over all colliders therefore reads only the properties that it needs, which is cache friendly.
     *
     * The components of the enabled colliders come first, in the indices [0, _activeCount). The components of the
     * disabled ones, such as those of sleeping bodies, follow in [_activeCount, size). */
    class ColliderComponentStore final : public ComponentStore {
    public:
        /** @brief Constructs an instance of ColliderComponentStore. */
        ColliderComponentStore();

        VE_DELETE_MOVE_AND_COPY(ColliderComponentStore);

        /** @brief Destructor for ColliderComponentStore. */
        ~ColliderComponentStore() override = default;

        /** @brief Adds the data of a collider.
         * @param entity The entity of the collider. It must not have a ColliderComponent yet.
         * @param component The data to copy into the store.
         * @param active True to add the collider to the enabled part of the store, false to add it to the disabled
         * part. */
        void AddComponent(Entity entity, const ColliderComponent &component, bool active);

        /** @brief Returns the body that a collider is attached to.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns The entity of the body. */
        [[nodiscard]] VE_INLINE Entity GetBodyEntity(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return _bodyEntities[_entityToComponentIndex.find(colliderEntity)->second];
        }

        /** @brief Returns the body that the collider at an index is attached to.
         * @param index The index of the collider's component in this store.
         * @returns The entity of the body. */
        [[nodiscard]] VE_INLINE Entity GetBodyEntityAtIndex(size_t index) const {
            VASSERT(index < _entities.size(), "Index out of bounds.");

            return _bodyEntities[index];
        }

        /** @brief Returns the position and rotation of a collider in the local space of its body.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns The transform from the collider's local space to the body's local space. */
        [[nodiscard]] VE_INLINE const TransformComponent &GetLocalToBodyTransform(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return _localToBodyTransforms[_entityToComponentIndex.find(colliderEntity)->second];
        }

        /** @brief Returns the position and rotation of the collider at an index in the local space of its body.
         * @param index The index of the collider's component in this store.
         * @returns The transform from the collider's local space to the body's local space. */
        [[nodiscard]] VE_INLINE const TransformComponent &GetLocalToBodyTransformAtIndex(size_t index) const {
            VASSERT(index < _entities.size(), "Index out of bounds.");

            return _localToBodyTransforms[index];
        }

        /** @brief Sets the position and rotation of a collider in the local space of its body.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @param transform The new transform from the collider's local space to the body's local space. */
        VE_INLINE void SetLocalToBodyTransform(Entity colliderEntity, const TransformComponent &transform) {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            _localToBodyTransforms[_entityToComponentIndex.find(colliderEntity)->second] = transform;
        }

        /** @brief Returns the collision shape of a collider.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns The shape. */
        [[nodiscard]] VE_INLINE CollisionShape &GetCollisionShape(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return *_collisionShapes[_entityToComponentIndex.find(colliderEntity)->second];
        }

        /** @brief Returns the collision shape of the collider at an index.
         * @param index The index of the collider's component in this store.
         * @returns The shape. */
        [[nodiscard]] VE_INLINE CollisionShape &GetCollisionShapeAtIndex(size_t index) const {
            VASSERT(index < _entities.size(), "Index out of bounds.");

            return *_collisionShapes[index];
        }

        /** @brief Returns the index of the leaf of a collider in the AABB tree of the broad phase.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns The index of the leaf, or AABB_TREE_NULL_NODE if the collider isn't in the broad phase. */
        [[nodiscard]] VE_INLINE u32 GetBroadPhaseID(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return _broadPhaseIDs[_entityToComponentIndex.find(colliderEntity)->second];
        }

        /** @brief Sets the index of the leaf of a collider in the AABB tree of the broad phase.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @param broadPhaseID The new index. */
        VE_INLINE void SetBroadPhaseID(Entity colliderEntity, u32 broadPhaseID) {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            _broadPhaseIDs[_entityToComponentIndex.find(colliderEntity)->second] = broadPhaseID;
        }

        /** @brief Returns the index of the leaf of the collider at an index in the AABB tree of the broad phase.
         * @param index The index of the collider's component in this store.
         * @returns The index of the leaf, or AABB_TREE_NULL_NODE if the collider isn't in the broad phase. */
        [[nodiscard]] VE_INLINE u32 GetBroadPhaseIDAtIndex(size_t index) const {
            VASSERT(index < _entities.size(), "Index out of bounds.");

            return _broadPhaseIDs[index];
        }

        /** @brief Returns the collision categories that a collider belongs to. Each bit stands for one category. Two
         * colliders can only collide if each one's CollidesWithMaskBits contain a category of the other one.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns The category bitmask. */
        [[nodiscard]] VE_INLINE u16 GetCollisionCategoryBits(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return _collisionCategoryBits[_entityToComponentIndex.find(colliderEntity)->second];
        }

        /** @brief Returns the collision categories that the collider at an index belongs to.
         * @param index The index of the collider's component in this store.
         * @returns The category bitmask. */
        [[nodiscard]] VE_INLINE u16 GetCollisionCategoryBitsAtIndex(size_t index) const {
            VASSERT(index < _entities.size(), "Index out of bounds.");

            return _collisionCategoryBits[index];
        }

        /** @brief Sets the collision categories that a collider belongs to.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @param collisionCategoryBits The new category bitmask. */
        VE_INLINE void SetCollisionCategoryBits(Entity colliderEntity, u16 collisionCategoryBits) {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            _collisionCategoryBits[_entityToComponentIndex.find(colliderEntity)->second] = collisionCategoryBits;
        }

        /** @brief Returns the collision categories that a collider can collide with. Two colliders can only collide if
         * each one's mask contains a category of the other one.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns The mask. */
        [[nodiscard]] VE_INLINE u16 GetCollidesWithMaskBits(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return _collidesWithMaskBits[_entityToComponentIndex.find(colliderEntity)->second];
        }

        /** @brief Returns the collision categories that the collider at an index can collide with.
         * @param index The index of the collider's component in this store.
         * @returns The mask. */
        [[nodiscard]] VE_INLINE u16 GetCollidesWithMaskBitsAtIndex(size_t index) const {
            VASSERT(index < _entities.size(), "Index out of bounds.");

            return _collidesWithMaskBits[index];
        }

        /** @brief Sets the collision categories that a collider can collide with.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @param maskBits The new mask. */
        VE_INLINE void SetCollidesWithMaskBits(Entity colliderEntity, u16 maskBits) {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            _collidesWithMaskBits[_entityToComponentIndex.find(colliderEntity)->second] = maskBits;
        }

        /** @brief Returns the position and rotation of a collider in world space.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns The transform from the collider's local space to world space. */
        [[nodiscard]] VE_INLINE const TransformComponent &GetLocalToWorldTransform(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return _localToWorldTransforms[_entityToComponentIndex.find(colliderEntity)->second];
        }

        /** @brief Returns the position and rotation of the collider at an index in world space.
         * @param index The index of the collider's component in this store.
         * @returns The transform from the collider's local space to world space. */
        [[nodiscard]] VE_INLINE const TransformComponent &GetLocalToWorldTransformAtIndex(size_t index) const {
            VASSERT(index < _entities.size(), "Index out of bounds.");

            return _localToWorldTransforms[index];
        }

        /** @brief Sets the position and rotation of a collider in world space.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @param transform The new transform from the collider's local space to world space. */
        VE_INLINE void SetLocalToWorldTransform(Entity colliderEntity, const TransformComponent &transform) {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            _localToWorldTransforms[_entityToComponentIndex.find(colliderEntity)->second] = transform;
        }

        /** @brief Sets the position and rotation of the collider at an index in world space.
         * @param index The index of the collider's component in this store.
         * @param transform The new transform from the collider's local space to world space. */
        VE_INLINE void SetLocalToWorldTransformAtIndex(size_t index, const TransformComponent &transform) {
            VASSERT(index < _localToWorldTransforms.size(), "Index out of bounds.");

            _localToWorldTransforms[index] = transform;
        }

        /** @brief Returns the broad-phase pairs that a collider belongs to. Each pair stands for another collider whose
         * AABB overlaps the one of this collider.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns A reference to the list of pair IDs, which the caller may change. */
        [[nodiscard]] VE_INLINE std::vector<u64> &GetOverlappingPairs(Entity colliderEntity) {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return _overlappingPairs[_entityToComponentIndex.find(colliderEntity)->second];
        }

        /** @brief Returns the broad-phase pairs that the collider at an index belongs to.
         * @param index The index of the collider's component in this store.
         * @returns A reference to the list of pair IDs, which the caller may change. */
        [[nodiscard]] VE_INLINE std::vector<u64> &GetOverlappingPairsAtIndex(size_t index) {
            VASSERT(index < _entities.size(), "Index out of bounds.");

            return _overlappingPairs[index];
        }

        /** @brief Checks if the shape of a collider has changed its size since the last call of
         * AcknowledgeCollisionShapeSize() for this collider.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns True if the size has changed, false otherwise. */
        [[nodiscard]] VE_INLINE bool HasCollisionShapeChangedSize(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return HasCollisionShapeChangedSizeAtIndex(_entityToComponentIndex.find(colliderEntity)->second);
        }

        /** @brief Checks if the shape of the collider at an index has changed its size since the last call of
         * AcknowledgeCollisionShapeSizeAtIndex() for this collider.
         * @param index The index of the collider's component in this store.
         * @returns True if the size has changed, false otherwise. */
        [[nodiscard]] VE_INLINE bool HasCollisionShapeChangedSizeAtIndex(size_t index) const {
            VASSERT(index < _entities.size(), "Index out of bounds.");

            return _shapeSizeRevisions[index] != _collisionShapes[index]->GetSizeRevision();
        }

        /** @brief Records that the broad phase has handled the current size of a collider's shape.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent. */
        VE_INLINE void AcknowledgeCollisionShapeSize(Entity colliderEntity) {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            AcknowledgeCollisionShapeSizeAtIndex(_entityToComponentIndex.find(colliderEntity)->second);
        }

        /** @brief Records that the broad phase has handled the current size of the shape of the collider at an index.
         * @param index The index of the collider's component in this store. */
        VE_INLINE void AcknowledgeCollisionShapeSizeAtIndex(size_t index) {
            VASSERT(index < _entities.size(), "Index out of bounds.");

            _shapeSizeRevisions[index] = _collisionShapes[index]->GetSizeRevision();
        }

        /** @brief Checks if a collider is a trigger. A trigger reports overlaps with other colliders, but causes no
         * collision response.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns True if the collider is a trigger, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsTrigger(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return static_cast<bool>(_isTriggerFlags[_entityToComponentIndex.find(colliderEntity)->second]);
        }

        /** @brief Checks if the collider at an index is a trigger.
         * @param index The index of the collider's component in this store.
         * @returns True if the collider is a trigger, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsTriggerAtIndex(size_t index) const {
            VASSERT(index < _isTriggerFlags.size(), "Index out of bounds.");

            return static_cast<bool>(_isTriggerFlags[index]);
        }

        /** @brief Sets whether a collider is a trigger. This only sets the flag, while `Collider::SetTrigger` also
         * updates the simulation collider flag.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @param isTrigger True to make the collider a trigger, false otherwise. */
        VE_INLINE void SetTrigger(Entity colliderEntity, bool isTrigger) {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            _isTriggerFlags[_entityToComponentIndex.find(colliderEntity)->second] = static_cast<u8>(isTrigger);
        }

        /** @brief Checks if a collider is a simulation collider, which means that it pushes other simulation colliders
         * away when they collide.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns True if the collider is a simulation collider, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsSimulationCollider(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return static_cast<bool>(_isSimulationColliderFlags[_entityToComponentIndex.find(colliderEntity)->second]);
        }

        /** @brief Checks if the collider at an index is a simulation collider.
         * @param index The index of the collider's component in this store.
         * @returns True if the collider is a simulation collider, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsSimulationColliderAtIndex(size_t index) const {
            VASSERT(index < _isSimulationColliderFlags.size(), "Index out of bounds.");

            return static_cast<bool>(_isSimulationColliderFlags[index]);
        }

        /** @brief Sets whether a collider is a simulation collider. This only sets the flag, while
         * `Collider::SetSimulationCollider` also updates the trigger flag and the body.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @param isSimulationCollider True to make the collider a simulation collider, false otherwise. */
        VE_INLINE void SetSimulationCollider(Entity colliderEntity, bool isSimulationCollider) {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            _isSimulationColliderFlags[_entityToComponentIndex.find(colliderEntity)->second] = static_cast<u8>(isSimulationCollider);
        }

        /** @brief Checks if a collider is a query collider, which means that scene queries such as raycasts and overlap
         * tests can find it.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns True if the collider is a query collider, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsQueryCollider(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return static_cast<bool>(_isQueryColliderFlags[_entityToComponentIndex.find(colliderEntity)->second]);
        }

        /** @brief Checks if the collider at an index is a query collider.
         * @param index The index of the collider's component in this store.
         * @returns True if the collider is a query collider, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsQueryColliderAtIndex(size_t index) const {
            VASSERT(index < _isQueryColliderFlags.size(), "Index out of bounds.");

            return static_cast<bool>(_isQueryColliderFlags[index]);
        }

        /** @brief Sets whether a collider is a query collider, which means that scene queries such as raycasts and
         * overlap tests can find it.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @param isQueryCollider True to make the collider a query collider, false otherwise. */
        VE_INLINE void SetQueryCollider(Entity colliderEntity, bool isQueryCollider) {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            _isQueryColliderFlags[_entityToComponentIndex.find(colliderEntity)->second] = static_cast<u8>(isQueryCollider);
        }

        /** @brief Returns the material of a collider. It holds its friction, restitution and density.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @returns The material. */
        [[nodiscard]] VE_INLINE const Material &GetMaterial(Entity colliderEntity) const {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            return _materials[_entityToComponentIndex.find(colliderEntity)->second];
        }

        /** @brief Returns the material of the collider at an index.
         * @param componentIndex The index of the collider's component in this store.
         * @returns The material. */
        [[nodiscard]] VE_INLINE const Material &GetMaterialAtIndex(size_t componentIndex) const {
            VASSERT(componentIndex < _isQueryColliderFlags.size(), "Index out of bounds.");

            return _materials[componentIndex];
        }

        /** @brief Sets the material of a collider.
         * @param colliderEntity The entity of the collider. It must have a ColliderComponent.
         * @param material The new material. */
        VE_INLINE void SetMaterial(Entity colliderEntity, const Material &material) {
            VASSERT(HasComponent(colliderEntity), "Entity does not have a ColliderComponent.");

            _materials[_entityToComponentIndex.find(colliderEntity)->second] = material;
        }

        /** @brief Returns the local-to-world transforms of all enabled colliders.
         * @returns A view of the front part of the array. It is invalid after a component was added or removed. */
        [[nodiscard]] VE_INLINE std::span<const TransformComponent> GetActiveLocalToWorldTransforms() const {
            return { _localToWorldTransforms.data(), _activeCount };
        }

        /** @brief Returns the local-to-body transforms of all enabled colliders.
         * @returns A view of the front part of the array. It is invalid after a component was added or removed. */
        [[nodiscard]] VE_INLINE std::span<const TransformComponent> GetActiveLocalToBodyTransforms() const {
            return { _localToBodyTransforms.data(), _activeCount };
        }

        /** @brief Returns the broad-phase IDs of all enabled colliders.
         * @returns A view of the front part of the array. It is invalid after a component was added or removed. */
        [[nodiscard]] VE_INLINE std::span<const u32> GetActiveBroadPhaseIDs() const {
            return { _broadPhaseIDs.data(), _activeCount };
        }

        /** @brief Returns the shapes of all enabled colliders.
         * @returns A view of the front part of the array. It is invalid after a component was added or removed. */
        [[nodiscard]] VE_INLINE std::span<CollisionShape *const> GetActiveCollisionShapes() const {
            return { _collisionShapes.data(), _activeCount };
        }

    protected:
        /** @brief Swaps all parallel data arrays at the two given indices and updates the entity-to-index map accordingly.
         * @param indexA Index of the first component to swap.
         * @param indexB Index of the second component to swap. */
        void swapComponents(size_t indexA, size_t indexB) override;

        /** @brief Removes the last element from every parallel data array. Called after the target component has been swapped to the back. */
        void removeLastComponentAndEntity() override;

    private:
        /** @brief The body that each collider is attached to. */
        std::vector<Entity> _bodyEntities;

        /** @brief The index of each collider's leaf in the AABB tree of the broad phase, or AABB_TREE_NULL_NODE if the
         * collider isn't in the broad phase. */
        std::vector<u32> _broadPhaseIDs;

        /** @brief The transform from each collider's local space to the local space of its body. */
        std::vector<TransformComponent> _localToBodyTransforms;

        /** @brief The shape of each collider. */
        std::vector<CollisionShape *> _collisionShapes;

        /** @brief The collision categories that each collider belongs to. */
        std::vector<u16> _collisionCategoryBits;

        /** @brief The collision categories that each collider can collide with. */
        std::vector<u16> _collidesWithMaskBits;

        /** @brief The transform from each collider's local space to world space. Each simulation step updates it. */
        std::vector<TransformComponent> _localToWorldTransforms;

        /** @brief The IDs of the broad-phase pairs that each collider belongs to. */
        std::vector<std::vector<u64>> _overlappingPairs;

        /** @brief The size revision of each collider's shape that the broad phase has handled last. */
        std::vector<u32> _shapeSizeRevisions;

        /** @brief Whether each collider is a trigger, where 0 means false. */
        std::vector<u8> _isTriggerFlags;

        /** @brief Whether each collider is a simulation collider, where 0 means false. */
        std::vector<u8> _isSimulationColliderFlags;

        /** @brief Whether each collider is a query collider, where 0 means false. */
        std::vector<u8> _isQueryColliderFlags;

        /** @brief The material of each collider. */
        std::vector<Material> _materials;
    };

} // namespace Vulkyrie
