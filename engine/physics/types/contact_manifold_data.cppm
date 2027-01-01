export module vulkyrie.physics.types.contact_manifold_data;

import vulkyrie.physics.physics_constants;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief A potential contact manifold of an overlapping pair, before the collision system reduces its contact
     * points.
     *
     * It holds the indices of its potential contact points in the buffer that the narrow phase filled. If there are
     * more than MAX_CONTACT_POINTS_IN_MANIFOLD, the collision system keeps only the ones that represent the contact
     * area best. The remaining ones become a ContactManifold.
     */
    struct ContactManifoldData {
        /** @brief The ID of the overlapping pair that the manifold belongs to. */
        u64 PairID;

        /** @brief The indices of the potential contact points in the buffer that the narrow phase filled. Only the
         * first entries are valid, see the count below.
         */
        u32 PotentialContactPointsIndices[MAX_CONTACT_POINTS_IN_POTENTIAL_MANIFOLD];

        /** @brief The number of valid entries in PotentialContactPointsIndices. */
        u8 TotalPotentialContactPoints;

        /** @brief Creates a manifold without contact points.
         * @param pairID The ID of the overlapping pair that the manifold belongs to.
         */
        ContactManifoldData(u64 pairID)
            : PairID(pairID)
            , PotentialContactPointsIndices{ 0 }
            , TotalPotentialContactPoints(0) {
        }
    };

} // namespace Vulkyrie
