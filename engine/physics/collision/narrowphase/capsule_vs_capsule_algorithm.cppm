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

        /** @brief Performs narrow phase collision detection for a batch of capsule pairs.
         * For each pair, checks if the capsules are intersecting and, if so, computes contact information.
         * @param batch Batch of narrow phase data for collision pairs.
         * @param batchStartIndex Index of the first pair in the batch.
         * @param batchItemsCount Number of pairs to process in the batch.
         * @returns True if any collision is detected in the batch, false otherwise.
         */
        bool PerformCollisionCheck(NarrowPhaseDataBatch &batch, size_t batchStartIndex, size_t batchItemsCount);
    };

} // namespace Vulkyrie
