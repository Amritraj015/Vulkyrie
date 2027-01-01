module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.components.body_component_store;

import std;
import :internal.components.component_store;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;

namespace Vulkyrie {

    /** @brief Holds the colliders and flags of all bodies. The Body object of an entity is found with PhysicsWorld.
     *
     * Each property has an array of its own, and the data of one body has the same index in all of them (structure of
     * arrays). The components of the enabled bodies come first, in the indices [0, _activeCount). Those of the disabled
     * ones follow in [_activeCount, size). */
    class BodyComponentStore final : public ComponentStore {
    public:
        /** @brief Constructs an instance of BodyComponentStore. */
        BodyComponentStore();

        VE_DELETE_MOVE_AND_COPY(BodyComponentStore);

        /** @brief Destructor for BodyComponentStore. */
        ~BodyComponentStore() override = default;

        /** @brief Adds the component of a body.
         * @param entity The entity of the body. It must not have a component in this store yet.
         * @param active True to add the body to the enabled part of the store, false to add it to the disabled part. */
        void AddComponent(Entity entity, bool active);

        /** @brief Appends the specified collider entity to the collider list of the given body entity. The body entity
         * must have a component associated with it.
         * @param bodyEntity The entity that owns the body.
         * @param colliderEntity The collider entity to associate with this body. */
        VE_INLINE void AddColliderToBody(Entity bodyEntity, Entity colliderEntity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a body component.");

            _colliders[_entityToComponentIndex.find(bodyEntity)->second].push_back(colliderEntity);
        }

        /** @brief Removes a collider from the list of a body's colliders. The last collider of the list takes its
         * place, so the order of the list changes.
         * @param bodyEntity The entity of the body. It must have a component in this store.
         * @param colliderEntity The entity of the collider. It must be in the list. */
        VE_INLINE void RemoveColliderFromBody(Entity bodyEntity, Entity colliderEntity) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a body component.");

            auto &colliders = _colliders[_entityToComponentIndex.find(bodyEntity)->second];
            auto it = std::find(colliders.begin(), colliders.end(), colliderEntity);

            if (it != colliders.end()) {
                *it = colliders.back();
                colliders.pop_back();
            } else {
                VASSERT(false, "Collider entity not found in body's collider list.");
            }
        }

        /** @brief Returns the colliders of a body.
         * @param bodyEntity The entity of the body. It must have a component in this store.
         * @returns A const reference to the list of collider entities. */
        [[nodiscard]] VE_INLINE const std::vector<Entity> &GetColliders(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a body component.");

            return _colliders[_entityToComponentIndex.find(bodyEntity)->second];
        }

        /** @brief Checks whether the body associated with the specified entity is active in the physics simulation.
         * The entity must have a component associated with it.
         * @param bodyEntity The entity to be checked.
         * @returns True if the body is active in the simulation, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsBodyActive(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a body component.");

            return static_cast<bool>(_bodyActiveFlags[_entityToComponentIndex.find(bodyEntity)->second]);
        }

        /** @brief Sets whether the body associated with the specified entity is active in the physics simulation.
         * The entity must have a component associated with it.
         * @param bodyEntity The entity to be updated.
         * @param active True to mark the body as active in the simulation, false to deactivate it. */
        VE_INLINE void SetBodyActive(Entity bodyEntity, bool active) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a body component.");

            _bodyActiveFlags[_entityToComponentIndex.find(bodyEntity)->second] = static_cast<u8>(active);
        }

        /** @brief Checks whether a body has simulation colliders, which push other simulation colliders away when they
         * collide.
         * @param bodyEntity The entity of the body. It must have a component in this store.
         * @returns The value of the flag that SetHasSimulationColliders() sets. */
        [[nodiscard]] VE_INLINE bool HasSimulationColliders(Entity bodyEntity) const {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a body component.");

            return static_cast<bool>(_simulationColliderFlags[_entityToComponentIndex.find(bodyEntity)->second]);
        }

        /** @brief Sets whether the specified entity has simulation colliders attached. The entity must have a
         * BodyComponent associated with it.
         * @param bodyEntity The entity to be updated.
         * @param hasSimulationColliders True if the body has at least one simulation collider, false otherwise. */
        VE_INLINE void SetHasSimulationColliders(Entity bodyEntity, bool hasSimulationColliders) {
            VASSERT(HasComponent(bodyEntity), "Entity does not have a body component.");

            _simulationColliderFlags[_entityToComponentIndex.find(bodyEntity)->second] = static_cast<u8>(hasSimulationColliders);
        }

    protected:
        /** @brief Swaps all parallel data arrays at the two given indices and updates the entity-to-index map accordingly.
         * @param indexA Index of the first component to swap.
         * @param indexB Index of the second component to swap. */
        void swapComponents(size_t indexA, size_t indexB) override;

        /** @brief Removes the last element from every parallel data array. Called after the target component has been swapped to the back. */
        void removeLastComponentAndEntity() override;

    private:
        /** @brief Parallel array of collider entity lists. Entry i holds the collider entities attached to body i. */
        std::vector<std::vector<Entity>> _colliders;

        /** @brief Parallel array of physics-simulation active flags stored as u8. A non-zero value for entry i
         * indicates body i is active in the simulation. */
        std::vector<u8> _bodyActiveFlags;

        /** @brief Parallel array of simulation-collider flags stored as u8. A non-zero value for entry i indicates
         * body i has at least one simulation collider attached. */
        std::vector<u8> _simulationColliderFlags;
    };

} // namespace Vulkyrie
