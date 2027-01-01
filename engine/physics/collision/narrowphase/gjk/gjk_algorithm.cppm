module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms:internal.gjk.gjk_algorithm;

import std;
import vulkyrie.core.types;
import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;

namespace Vulkyrie {

    /** @brief The GJK (Gilbert-Johnson-Keerthi) algorithm for narrow-phase collision detection. It finds out whether
     * two convex shapes overlap, and computes the contact if only their margins do.
     *
     * The algorithm looks for the point of the Minkowski difference (A - B) that is closest to the origin. Its distance
     * to the origin is the distance between the two shapes. A simplex of up to 4 points is moved closer to the origin
     * step by step:
     * 1. Start with any search direction.
     * 2. Find the support point of each shape in that direction, which is the point that lies farthest in it.
     * 3. Add the difference of the two support points to the simplex.
     * 4. Find the point of the simplex that is closest to the origin. It gives the next search direction.
     * 5. Repeat until the closest point stops moving closer.
     *
     * The shapes are tested without their margins, which gives one of three results:
     * - Separated: The shapes don't overlap, not even with their margins.
     * - CollideInMargin: Only the margins overlap. The algorithm computes the contact.
     * - Interpenetrate: The shapes overlap even without their margins. The contact must be computed with EPA or SAT.
     *
     * The separating axis of each pair is kept for the next frame. The search starts with it, so it needs fewer steps
     * for shapes that hardly moved.
     *
     * @note This implementation is based on the one in ReactPhysics3D.
     * @see https://en.wikipedia.org/wiki/Gilbert%E2%80%93Johnson%E2%80%93Keerthi_distance_algorithm
     */
    class GJKAlgorithm final {
    public:
        /**
         * @brief Result enumeration for GJK collision detection.
         */
        enum class GJKResult : i32 {
            Separated,       ///< Shapes are separated (no collision, even with margins)
            CollideInMargin, ///< Shapes overlap only in margins (shallow penetration, contact generated)
            Interpenetrate   ///< Shapes deeply penetrate (requires EPA or SAT for contact resolution)
        };

        /** @brief Default constructor. */
        GJKAlgorithm() = default;

        VE_DELETE_MOVE_AND_COPY(GJKAlgorithm);

        /** @brief Default destructor. */
        ~GJKAlgorithm() = default;

        /** @brief Runs GJK on a range of shape pairs. See the class for the algorithm and the meaning of the results.
         *
         * @param batch The pairs to check. Contact points are written into the same batch.
         * @param batchStartIndex The index of the first pair to check.
         * @param totalBatchItems The number of pairs to check.
         * @param gjkResults Receives one GJKResult for each pair.
         *
         * @pre All shapes are convex and have a positive margin. Both are asserted.
         * @pre gjkResults.size() equals batchStartIndex.
         *
         * @post A pair whose result is CollideInMargin has a contact point in the batch if its ReportContacts is true.
         *
         * @note The algorithm works in the local space of the first shape for numerical stability.
         */
        void PerformCollisionCheck(NarrowPhaseDataBatch &batch, size_t batchStartIndex, size_t totalBatchItems, std::vector<GJKResult> &gjkResults);
    };

} // namespace Vulkyrie
