module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.world;

import vulkyrie.core.logger;
import vulkyrie.ecs.entity;

namespace Vulkyrie {

    ComponentStore::ComponentStore()
        : _activeCount(0) {
        _entities.reserve(INITIAL_COMPONENT_RESERVATION_COUNT);
        _entityToComponentIndex.reserve(INITIAL_COMPONENT_RESERVATION_COUNT);
    }

    void ComponentStore::SetActiveStatus(Entity entity, bool active) {
        VASSERT(HasComponent(entity), "Entity does not have a component.");

        size_t index = _entityToComponentIndex.find(entity)->second;

        if (active && index >= _activeCount) {
            // Swap the component at the current index with the component at the index corresponding to
            // the current count of active components to maintain the dense packing of active components.
            swapComponents(index, _activeCount);

            // Increment the count of active components since we have activated a new component.
            _activeCount++;
        } else if (!active && index < _activeCount) {
            // Decrement the count of active components since we will be deactivating a component.
            _activeCount--;

            // Swap the component at the current index with the component at the index corresponding to
            // the new count of active components to maintain the dense packing of active components.
            swapComponents(index, _activeCount);
        }
    }

    void ComponentStore::RemoveComponent(Entity entity) {
        VASSERT(HasComponent(entity), "Entity does not have a component.");

        size_t index = _entityToComponentIndex.find(entity)->second;
        bool wasActive = index < _activeCount;
        size_t lastIndex = _entities.size() - 1;

        if (wasActive) {
            // Swap the removed component with the last enabled one, so that the enabled part has no gap. The removed
            // component is then at the end of the enabled part.
            size_t lastActiveIndex = _activeCount - 1;
            if (index != lastActiveIndex) {
                swapComponents(index, lastActiveIndex);
                index = lastActiveIndex;
            }

            // The removed component doesn't count as enabled anymore.
            _activeCount--;
        }

        // Swap the removed component to the very end of the vector so it can be popped off.
        if (index != lastIndex) {
            swapComponents(index, lastIndex);
        }

        // Pop the last component off the vector and remove the corresponding entity from the _entities vector.
        removeLastComponentAndEntity();

        // The entity has no component anymore, so remove it from the map.
        _entityToComponentIndex.erase(entity);
    }

} // namespace Vulkyrie
