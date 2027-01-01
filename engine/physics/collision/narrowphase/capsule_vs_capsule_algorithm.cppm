module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.collision.narrowphase.capsule_vs_capsule_algorithm;

import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;

export namespace Vulkyrie {

    class CapsuleVsCapsuleAlgorithm final {
    public:
        /** @brief Default constructor. */
        CapsuleVsCapsuleAlgorithm() = default;

        VE_DELETE_MOVE_AND_COPY(CapsuleVsCapsuleAlgorithm);

        /** @brief Default destructor. */
        ~CapsuleVsCapsuleAlgorithm() = default;

        /** @brief Checks a range of capsule pairs for collisions and computes the contacts of those that collide.
         * @param batch The pairs to check. The results are written into the same batch.
         * @param batchStartIndex The index of the first pair to check.
         * @param batchItemsCount The number of pairs to check.
         * @returns True if at least one pair collides, false otherwise.
         */
        bool PerformCollisionCheck(NarrowPhaseDataBatch &batch, size_t batchStartIndex, size_t batchItemsCount);
    };

} // namespace Vulkyrie
