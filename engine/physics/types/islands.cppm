module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.types.islands;

import std;
import vulkyrie.ecs.entity;

export namespace Vulkyrie {

    /** @brief The islands of a simulation step.
     *
     * An island is a group of awake bodies that are connected by contacts or joints. Bodies of different islands can't
     * influence each other during the step, so each island can be solved on its own.
     *
     * Every property has an array of its own, which is indexed with the index of the island. The bodies of all islands
     * are in one array, and each island uses one continuous part of it.
     *
     * Usage in every step:
     * 1. Call `ReserveMemory()` once.
     * 2. Call `AddIsland()` to start an island, then `AddBodyToIsland()` for each of its bodies.
     * 3. Solve the contacts and joints of each island.
     * 4. Call `Clear()` at the end of the step.
     */
    struct Islands final {
    public:
        /** @brief The index of each island's first contact manifold in the array of all contact manifolds. */
        std::vector<size_t> ContactManifoldIndices;

        /** @brief The number of contact manifolds of each island. */
        std::vector<size_t> TotalContactManifolds;

        /** @brief The index of each island's first body in `BodyEntities`. */
        std::vector<size_t> StartingBodyIndexForIsland;

        /** @brief The number of bodies of each island. */
        std::vector<size_t> TotalBodiesInIsland;

        /** @brief The bodies of all islands. The bodies of one island are next to each other. */
        std::vector<Entity> BodyEntities;

        /** @brief Creates an object without islands. Because there is no previous step to take the numbers from, the
         * first `ReserveMemory()` reserves memory for 16 islands and 32 bodies, like ReactPhysics3D does.
         */
        Islands()
            : _totalIslandsInLastFrame(16)
            , _totalBodyEntitiesInLastFrame(32)
            , _maxBodiesInIslandInLastFrame(0)
            , _maxBodiesInIslandInCurrentFrame(0) {
        }

        VE_DELETE_MOVE_AND_COPY(Islands);

        /** @brief Default destructor. */
        ~Islands() = default;

        /** @brief Returns the number of islands of the current step.
         * @returns The number of islands.
         */
        [[nodiscard]] VE_INLINE size_t GetTotalIslands() const {
            return ContactManifoldIndices.size();
        }

        /** @brief Returns the number of bodies that all islands of the previous step had together.
         * @returns The number of bodies.
         */
        [[nodiscard]] VE_INLINE size_t GetTotalBodiesInIslandInLastFrame() const {
            return _totalBodyEntitiesInLastFrame;
        }

        /** @brief Returns the number of bodies in the largest island of the previous step. It can be used to reserve
         * memory for the data of one island.
         * @returns The number of bodies.
         */
        [[nodiscard]] VE_INLINE size_t GetMaxBodiesInIslandInLastFrame() const {
            return _maxBodiesInIslandInLastFrame;
        }

        /** @brief Adds a body to the island that was added last. Call `AddIsland()` first.
         * @param bodyEntity The entity of the body.
         */
        VE_INLINE void AddBodyToIsland(Entity bodyEntity) {
            const size_t islandIndex = ContactManifoldIndices.size();

            BodyEntities.push_back(bodyEntity);
            TotalBodiesInIsland[islandIndex - 1]++;
        }

        /** @brief Starts a new island. The following calls to `AddBodyToIsland()` add their bodies to it.
         * @param contactManifoldStartIndex The index of the island's first contact manifold in the array of all contact
         * manifolds.
         * @returns The index of the new island.
         */
        [[nodiscard]] VE_INLINE size_t AddIsland(size_t contactManifoldStartIndex) {
            const size_t islandIndex = ContactManifoldIndices.size();
            ContactManifoldIndices.push_back(contactManifoldStartIndex);
            TotalContactManifolds.push_back(0);
            StartingBodyIndexForIsland.push_back(BodyEntities.size());
            TotalBodiesInIsland.push_back(0);

            if (islandIndex > 0 && TotalBodiesInIsland[islandIndex - 1] > _maxBodiesInIslandInCurrentFrame) {
                _maxBodiesInIslandInCurrentFrame = TotalBodiesInIsland[islandIndex - 1];
            }

            return islandIndex;
        }

        /** @brief Reserves memory for as many islands and bodies as the previous step had. Call it once in each step,
         * before the first island is added.
         */
        VE_INLINE void ReserveMemory() {
            ContactManifoldIndices.reserve(_totalIslandsInLastFrame);
            TotalContactManifolds.reserve(_totalIslandsInLastFrame);
            StartingBodyIndexForIsland.reserve(_totalIslandsInLastFrame);
            TotalBodiesInIsland.reserve(_totalIslandsInLastFrame);
            BodyEntities.reserve(_totalBodyEntitiesInLastFrame);
        }

        /** @brief Removes all islands at the end of a step. It keeps the numbers that `ReserveMemory()` and the getters
         * for the previous step need.
         */
        VE_INLINE void Clear() {
            const size_t totalIslands = TotalContactManifolds.size();

            if (totalIslands > 0 && TotalBodiesInIsland[totalIslands - 1] > _maxBodiesInIslandInCurrentFrame) {
                _maxBodiesInIslandInCurrentFrame = TotalBodiesInIsland[totalIslands - 1];
            }

            _maxBodiesInIslandInLastFrame = _maxBodiesInIslandInCurrentFrame;
            _totalIslandsInLastFrame = totalIslands;

            _maxBodiesInIslandInCurrentFrame = 0;
            _totalBodyEntitiesInLastFrame = BodyEntities.size();

            ContactManifoldIndices.clear();
            TotalContactManifolds.clear();
            StartingBodyIndexForIsland.clear();
            TotalBodiesInIsland.clear();
            BodyEntities.clear();
        }

    private:
        /** @brief The number of islands in the previous step. */
        size_t _totalIslandsInLastFrame;

        /** @brief The number of bodies in all islands of the previous step. */
        size_t _totalBodyEntitiesInLastFrame;

        /** @brief The number of bodies in the largest island of the previous step. */
        size_t _maxBodiesInIslandInLastFrame;

        /** @brief The number of bodies in the largest island of the current step so far. The island that was added last
         * isn't included yet. */
        size_t _maxBodiesInIslandInCurrentFrame;
    };

} // namespace Vulkyrie
