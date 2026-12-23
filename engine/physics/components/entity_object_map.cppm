module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.world:internal.components.entity_object_map;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;

namespace Vulkyrie {

    /** @brief Finds the object that belongs to an entity. A lookup is a vector index, so it costs no hashing, and the memory used follows the highest entity
     * index rather than the number of objects. The map doesn't own the objects. */
    template <typename T> class EntityObjectMap final {
    public:
        /** @brief Constructs an empty map. */
        EntityObjectMap() = default;

        VE_DELETE_MOVE_AND_COPY(EntityObjectMap);

        /** @brief Default destructor for EntityObjectMap. */
        ~EntityObjectMap() = default;

        /** @brief Records the object that belongs to an entity.
         * @param entity The entity. Must not already have an object.
         * @param object The object. Must stay alive until `Remove` is called for the entity. */
        void Set(Entity entity, T &object) {
            const size_t index = static_cast<size_t>(entity.GetIndex());

            if (index >= _slots.size()) {
                _slots.resize(index + 1);
            }

            VASSERT(_slots[index].Object == nullptr, "Entity index already has an object.");

            _slots[index] = { entity.GetID(), &object };
        }

        /** @brief Forgets the object that belongs to an entity. Must be called before the entity is destroyed, as its index is then reused.
         * @param entity The entity. Must have an object. */
        void Remove(Entity entity) {
            VASSERT(Contains(entity), "Entity does not have an object.");

            _slots[static_cast<size_t>(entity.GetIndex())] = {};
        }

        /** @brief Checks whether an entity has an object.
         * @param entity The entity.
         * @returns True if it has one, false if it doesn't or if its index now belongs to a newer entity. */
        [[nodiscard]] VE_INLINE bool Contains(Entity entity) const {
            const size_t index = static_cast<size_t>(entity.GetIndex());

            return index < _slots.size() && _slots[index].Object != nullptr && _slots[index].EntityID == entity.GetID();
        }

        /** @brief Retrieves the object that belongs to an entity.
         * @param entity The entity. Must have an object.
         * @returns A reference to the object. */
        [[nodiscard]] VE_INLINE T &Get(Entity entity) const {
            VASSERT(Contains(entity), "Entity does not have an object.");

            return *_slots[static_cast<size_t>(entity.GetIndex())].Object;
        }

    private:
        /** @brief One entity index. The full ID is kept because `T` may be incomplete here, so the object can't be asked for its entity. */
        struct Slot final {
            u64 EntityID = 0;
            T *Object = nullptr;
        };

        /** @brief The slots, indexed by `Entity::GetIndex()`. */
        std::vector<Slot> _slots;
    };

} // namespace Vulkyrie
