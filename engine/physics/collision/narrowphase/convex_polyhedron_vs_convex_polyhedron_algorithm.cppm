module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms:convex_polyhedron_vs_convex_polyhedron_algorithm;

import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;

export namespace Vulkyrie {

    class ConvexPolyhedronVsConvexPolyhedronAlgorithm final {
    public:
        /** @brief Default constructor. */
        ConvexPolyhedronVsConvexPolyhedronAlgorithm() = default;

        VE_DELETE_MOVE_AND_COPY(ConvexPolyhedronVsConvexPolyhedronAlgorithm);

        /** @brief Default destructor. */
        ~ConvexPolyhedronVsConvexPolyhedronAlgorithm() = default;

        /** @brief Checks a range of convex polyhedron pairs for collisions, and computes the contacts of those that
         * collide.
         * @param batch The pairs to check. The results are written into the same batch.
         * @param batchStartIndex The index of the first pair to check.
         * @param batchItemsCount The number of pairs to check.
         * @param clipWithPreviousAxisIfStillColliding True to compute the contacts on the separating axis of the last
         * frame as long as the shapes still overlap on it, instead of testing all axes again.
         * @returns True if at least one pair collides, false otherwise.
         */
        bool PerformCollisionCheck(NarrowPhaseDataBatch &batch, size_t batchStartIndex, size_t batchItemsCount, bool clipWithPreviousAxisIfStillColliding);
    };

} // namespace Vulkyrie
