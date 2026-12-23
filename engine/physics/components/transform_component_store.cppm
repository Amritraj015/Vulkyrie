module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.components.transform_component_store;

import std;
import glm;
import :internal.components.component_store;
import vulkyrie.ecs.entity;
import vulkyrie.core.logger;
import vulkyrie.physics.components.transform_component;

namespace Vulkyrie {

    /** @brief The TransformComponentStore is responsible for managing TransformComponents associated with entities. It maintains a dense packing of active
     * components at the front of the storage vector for efficient iteration, while allowing for dynamic addition, removal, activation, and deactivation of
     * components without fragmentation. The manager uses a mapping from entities to component indices to enable fast lookups and updates. */
    class TransformComponentStore final : public ComponentStore {
    public:
        /** @brief Constructs an instance of TransformComponentStore. */
        TransformComponentStore();

        VE_DELETE_MOVE_AND_COPY(TransformComponentStore);

        /** @brief Destructor for TransformComponentStore. */
        ~TransformComponentStore() override = default;

        /** @brief Adds a TransformComponent to the specified entity. Active components are stored at the front of the vector and inactive ones at
         * the back to maintain dense packing for efficient iteration.
         * @param entity The entity to which the TransformComponent will be added. Must not already have a TransformComponent.
         * @param transformComponent The TransformComponent to be added to the entity.
         * @param active Whether the entity is currently active.
         */
        void AddComponent(Entity entity, const TransformComponent &transformComponent, bool active);

        /** @brief Sets the TransformComponent for the specified entity. The entity must already have a TransformComponent associated with it, and this
         * function will update the existing component with the new values provided.
         * @param entity The entity whose TransformComponent is to be updated. The entity must have a TransformComponent.
         * @param transformComponent The new TransformComponent values to be set for the specified entity.
         */
        VE_INLINE void SetTransform(const Entity entity, const TransformComponent &transformComponent) {
            VASSERT(HasComponent(entity), "Entity does not have a TransformComponent.");

            _transforms[_entityToComponentIndex.find(entity)->second] = transformComponent;
        }

        /** @brief Retrieves a reference to the TransformComponent associated with the specified entity.
         * @param entity The entity whose TransformComponent is to be retrieved. The entity must have a TransformComponent.
         * @returns A reference to the TransformComponent associated with the specified entity.
         */
        [[nodiscard]] VE_INLINE TransformComponent &GetTransform(const Entity entity) {
            VASSERT(HasComponent(entity), "Entity does not have a TransformComponent.");

            return _transforms[_entityToComponentIndex.find(entity)->second];
        }

        /** @brief Returns a contiguous view of the active TransformComponents.
         * @returns A span over the densely packed active TransformComponents at the front of the storage.
         */
        [[nodiscard]] VE_INLINE std::span<const TransformComponent> GetActiveTransforms() const {
            return { _transforms.data(), _activeCount };
        }

    protected:
        void swapComponents(size_t indexA, size_t indexB) override;
        void removeLastComponentAndEntity() override;

    private:
        /** @brief A vector that stores the TransformComponents for all entities. The components are densely packed in memory, with active components stored
         * at the beginning of the vector and inactive components stored at the end. This allows for efficient iteration over active components while still
         * supporting inactive entities without fragmentation in memory. The index of a component in this vector corresponds to the index of its associated
         * entity in the _entities vector, allowing for efficient lookup and management of components based on their associated entities. */
        std::vector<TransformComponent> _transforms;
    };

} // namespace Vulkyrie
