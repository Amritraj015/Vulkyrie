module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.world;

import std;
import vulkyrie.core.logger;
import vulkyrie.ecs.entity;
import vulkyrie.physics.components.transform_component;

namespace Vulkyrie {

    TransformComponentStore::TransformComponentStore() {
        _transforms.reserve(INITIAL_COMPONENT_RESERVATION_COUNT);
    }

    void TransformComponentStore::AddComponent(Entity entity, const TransformComponent &transformComponent, bool active) {
        VASSERT(!HasComponent(entity), "Entity already has a TransformComponent.");

        size_t index = _entities.size();

        // Append the new component and its associated entity to the end of their respective vectors.
        _transforms.push_back(transformComponent);
        _entities.push_back(entity);

        if (active) {
            // A disabled component sits at _activeCount, so swap the new one into that place. swapComponents() also
            // updates _entityToComponentIndex for both. Without a swap, the index has to be stored here.
            if (index != _activeCount) {
                swapComponents(index, _activeCount);
            } else {
                _entityToComponentIndex[entity] = index;
            }

            // Grow the active zone to include the newly added component.
            _activeCount++;
        } else {
            // A disabled component stays at the end, so only its index has to be stored.
            _entityToComponentIndex[entity] = index;
        }
    }

    void TransformComponentStore::swapComponents(size_t indexA, size_t indexB) {
        if (indexA == indexB) return;

        std::swap(_transforms[indexA], _transforms[indexB]);
        std::swap(_entities[indexA], _entities[indexB]);

        _entityToComponentIndex[_entities[indexA]] = indexA;
        _entityToComponentIndex[_entities[indexB]] = indexB;
    }

    void TransformComponentStore::removeLastComponentAndEntity() {
        VASSERT(!_entities.empty(), "There are no TransformComponents available to be removed.");

        _transforms.pop_back();
        _entities.pop_back();
    }

} // namespace Vulkyrie
