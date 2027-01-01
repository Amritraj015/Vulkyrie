module;

#include <cstddef>

module vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms;

import vulkyrie.physics.collision.narrowphase.narrow_phase_data_batch;
import vulkyrie.physics.types.last_frame_collision_data;

namespace Vulkyrie {

    bool ConvexPolyhedronVsConvexPolyhedronAlgorithm::PerformCollisionCheck(NarrowPhaseDataBatch &batch,
                                                                            size_t batchStartIndex,
                                                                            size_t batchItemsCount,
                                                                            bool clipWithPreviousAxisIfStillColliding) {

        // Two convex polyhedra go straight to SAT, without trying GJK first. GJK only says whether they overlap, so a
        // second algorithm such as EPA or MPR would have to compute the contacts. SAT finds the contacts while it tests
        // the axes.
        SATAlgorithm satAlgorithm(clipWithPreviousAxisIfStillColliding);
        const bool collisionDetected = satAlgorithm.PerformConvexPolyhedronVsConvexPolyhedronCollisionCheck(batch, batchStartIndex, batchItemsCount);

        for (size_t i = batchStartIndex; i < batchStartIndex + batchItemsCount; ++i) {
            LastFrameCollisionData &lastFrameCollisionData = batch.Data[i].LastFrameCollisionData;

            lastFrameCollisionData.WasUsingGJKAlgorithm = false;
            lastFrameCollisionData.WasUsingSATAlgorithm = true;
        }

        return collisionDetected;
    }

} // namespace Vulkyrie
