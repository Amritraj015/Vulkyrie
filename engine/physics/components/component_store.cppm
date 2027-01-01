module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.components.component_store;

import std;
import vulkyrie.ecs.entity;
import vulkyrie.core.logger;
import vulkyrie.core.types;

namespace Vulkyrie {

    /** @brief The base class of all component stores. It keeps track of which entity has which component, and of which
     * components are enabled.
     *
     * A store keeps its components in arrays without gaps. The enabled components come first, so that a loop over them
     * doesn't have to skip the disabled ones. Adding, removing, enabling and disabling a component swaps it with
     * another one to keep this order. An index is therefore only valid until the next of these calls.
     *
     * A derived class holds the arrays with the data. Its swapComponents() and removeLastComponentAndEntity() must
     * treat all of its arrays in the same way. */
    class ComponentStore {
    protected:
        /** @brief Constructs an instance of ComponentStore. Initializes the active component count to zero. */
        ComponentStore();

        VE_DELETE_MOVE_AND_COPY(ComponentStore);

        /** @brief Virtual destructor for ComponentStore. Ensures proper cleanup of derived classes. */
        virtual ~ComponentStore() = default;

        /** @brief Initial reservation count for component storage vectors. */
        static constexpr u16 INITIAL_COMPONENT_RESERVATION_COUNT = 128;

        /** @brief The entity of each component, at the same index as the component. */
        std::vector<Entity> _entities;

        /** @brief Total count of active entities. */
        size_t _activeCount;

        /** @brief The index of each entity's component. */
        std::unordered_map<Entity, size_t> _entityToComponentIndex;

        /** @brief Swaps two components in all arrays, and updates _entities and _entityToComponentIndex.
         * @param indexA The index of the first component.
         * @param indexB The index of the second component.
         */
        virtual void swapComponents(size_t indexA, size_t indexB) = 0;

        /** @brief Removes the last component from all arrays, and its entity from _entities. RemoveComponent() swaps
         * the component to remove to the end before it calls this.
         */
        virtual void removeLastComponentAndEntity() = 0;

    public:
        /** @brief Enables or disables the component of an entity by moving it into the enabled or the disabled part of
         * the store.
         * @param entity The entity. It must have a component.
         * @param active True to enable the component, false to disable it.
         */
        void SetActiveStatus(Entity entity, bool active);

        /** @brief Removes the component of an entity. Other components change their index, because they fill the gap.
         * @param entity The entity. It must have a component.
         */
        void RemoveComponent(Entity entity);

        /** @brief Checks if the specified entity is currently disabled in this component store.
         * @param entity The entity to check for being disabled.
         * @returns True if the entity has a component that is currently inactive, false otherwise.
         */
        [[nodiscard]] VE_INLINE bool EntityDisabled(Entity entity) const {
            VASSERT(HasComponent(entity), "Entity does not have a component.");

            return _entityToComponentIndex.find(entity)->second >= _activeCount;
        }

        [[nodiscard]] VE_INLINE bool EntityEnabled(Entity entity) const {
            VASSERT(HasComponent(entity), "Entity does not have a component.");

            return _entityToComponentIndex.find(entity)->second < _activeCount;
        }

        /** @brief Checks if the specified entity has a component associated with it in this component store.
         * @param entity The entity to check for having a component.
         * @returns True if the entity has a component associated with it, false otherwise.
         */
        [[nodiscard]] VE_INLINE bool HasComponent(Entity entity) const {
            return _entityToComponentIndex.contains(entity);
        }

        /** @brief Gets the total number of components (active + inactive) currently managed.
         * @returns The total number of entities that have a component associated with them.
         */
        [[nodiscard]] VE_INLINE size_t GetTotalComponentCount() const {
            return _entities.size();
        }

        /** @brief Gets the total number of active components currently managed by this component store.
         * @returns The total number of entities that currently have an active component associated with them.
         */
        [[nodiscard]] VE_INLINE size_t GetActiveComponentCount() const {
            return _activeCount;
        }

        /** @brief Returns a contiguous view of the entities that have active components.
         * @returns A span over the entities corresponding to the densely packed active components at the front of the storage.
         */
        [[nodiscard]] VE_INLINE std::span<const Entity> GetActiveEntities() const {
            return { _entities.data(), _activeCount };
        }

        /** @brief Returns a contiguous view of the entities in this component store.
         * @returns A span over the entities all entities in this component store.
         */
        [[nodiscard]] VE_INLINE std::span<const Entity> GetAllEntities() const {
            return { _entities.data(), _entities.size() };
        }

        /** @brief Returns the entity that the component at an index belongs to.
         * @param index The index of the component.
         * @returns The entity of the component. */
        [[nodiscard]] VE_INLINE Entity GetEntityAtIndex(size_t index) const {
            VASSERT(index < _entities.size(), "Index out of bounds.");

            return _entities[index];
        }

        /** @brief Returns the index of an entity's component. It is valid until a component is added, removed, enabled
         * or disabled.
         * @param entity The entity. It must have a component.
         * @returns The index of the component.
         */
        [[nodiscard]] VE_INLINE size_t GetEntityIndex(Entity entity) const {
            VASSERT(HasComponent(entity), "Entity does not have a component.");

            return _entityToComponentIndex.find(entity)->second;
        }
    };

} // namespace Vulkyrie
