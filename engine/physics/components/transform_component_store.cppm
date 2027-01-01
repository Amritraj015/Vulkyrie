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

    /** @brief Holds the position and rotation of all entities that take part in the physics simulation.
     *
     * The components of the enabled entities come first, in the indices [0, _activeCount). Those of the disabled ones,
     * such as sleeping bodies, follow in [_activeCount, size). The simulation only goes through the first part. */
    class TransformComponentStore final : public ComponentStore {
    public:
        /** @brief Constructs an instance of TransformComponentStore. */
        TransformComponentStore();

        VE_DELETE_MOVE_AND_COPY(TransformComponentStore);

        /** @brief Destructor for TransformComponentStore. */
        ~TransformComponentStore() override = default;

        /** @brief Adds the transform of an entity.
         * @param entity The entity. It must not have a TransformComponent yet.
         * @param transformComponent The transform to copy into the store.
         * @param active True to add the entity to the enabled part of the store, false to add it to the disabled part.
         */
        void AddComponent(Entity entity, const TransformComponent &transformComponent, bool active);

        /** @brief Replaces the transform of an entity.
         * @param entity The entity. It must have a TransformComponent.
         * @param transformComponent The new transform.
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
        /** @brief The transforms of all entities. The entity of a transform is at the same index in _entities. */
        std::vector<TransformComponent> _transforms;
    };

} // namespace Vulkyrie
