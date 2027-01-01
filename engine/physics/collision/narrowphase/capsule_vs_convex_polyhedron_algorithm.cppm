module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms:capsule_vs_convex_polyhedron_algorithm;

import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;

export namespace Vulkyrie {

    class CapsuleVsConvexPolyhedronAlgorithm final {
    public:
        /** @brief Default constructor. */
        CapsuleVsConvexPolyhedronAlgorithm() = default;

        VE_DELETE_MOVE_AND_COPY(CapsuleVsConvexPolyhedronAlgorithm);

        /** @brief Default destructor. */
        ~CapsuleVsConvexPolyhedronAlgorithm() = default;

        /** @brief Checks a range of pairs of a capsule and a convex polyhedron for collisions, and computes the
         * contacts of those that collide.
         * @param batch The pairs to check. The results are written into the same batch.
         * @param batchStartIndex The index of the first pair to check.
         * @param batchItemsCount The number of pairs to check.
         * @param clipWithPreviousAxisIfStillColliding Passed on to SATAlgorithm, which uses it only for pairs of two
         * convex polyhedra. It has no effect here.
         * @returns True if at least one pair collides, false otherwise.
         */
        bool PerformCollisionCheck(NarrowPhaseDataBatch &batch, size_t batchStartIndex, size_t batchItemsCount, bool clipWithPreviousAxisIfStillColliding);
    };

} // namespace Vulkyrie
