module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.types.contact_pair;

import vulkyrie.core.logger;
import vulkyrie.ecs.entity;
import vulkyrie.physics.physics_constants;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief Two colliders whose collision was confirmed by the narrow phase, with the contact data that belongs to
     * them.
     *
     * The contact manifolds and contact points are in buffers that all pairs share. A pair only stores the index of its
     * first entry and the number of its entries. The pair also records whether it is part of an island, whether it
     * contains a trigger, and whether it collided in the previous frame.
     */
    struct ContactPair {
        /** @brief The unique identifier of the broad-phase overlapping pair this contact belongs to. */
        u64 PairID;

        /** @brief The entity representing the first rigid body involved in this contact. */
        Entity BodyOneEntity;

        /** @brief The entity representing the second rigid body involved in this contact. */
        Entity BodyTwoEntity;

        /** @brief The entity representing the first collider involved in this contact. */
        Entity ColliderOneEntity;

        /** @brief The entity representing the second collider involved in this contact. */
        Entity ColliderTwoEntity;

        /** @brief The index of this contact pair in the global contact pair buffer. */
        u32 ContactPairIndex;

        /** @brief The index into the global contact manifold buffer where this pair's manifolds begin. */
        u32 ContactManifoldIndex{};

        /** @brief The number of contact manifolds currently active for this pair. */
        u32 ContactManifoldCount{};

        /** @brief The index into the global contact point buffer where this pair's contact points begin. */
        u32 ContactPointIndex{};

        /** @brief The total number of contact points across all manifolds for this pair. */
        u32 ContactPointCount{};

        /** @brief The number of valid entries in PotentialContactManifoldIndices. */
        u8 PotentialContactManifoldsCount{};

        /** @brief Whether this pair was already added to an island in this step. An island is a group of bodies that
         * are connected by contacts or joints. */
        bool IsAlreadyInIsland{};

        /** @brief Whether the two colliders also collided in the previous frame. It tells a collision that has just
         * started from one that continues. */
        bool CollidingInPreviousFrame;

        /** @brief Whether at least one of the colliders is a trigger. Such a pair is reported, but the solver doesn't
         * push the bodies apart. */
        bool IsTrigger;

        /** @brief The indices of this pair's potential manifolds in the buffer of all potential manifolds. The valid
         * entries are in the range [0, PotentialContactManifoldsCount). */
        u32 PotentialContactManifoldIndices[MAX_POTENTIAL_CONTACT_MANIFOLDS]{};

        /** @brief Creates a contact pair without contact manifolds.
         * @param pairId The ID of the overlapping pair that the broad phase found.
         * @param bodyOneEntity The entity of the first body.
         * @param bodyTwoEntity The entity of the second body.
         * @param colliderOneEntity The entity of the first collider.
         * @param colliderTwoEntity The entity of the second collider.
         * @param contactPairIndex The index of this pair in the buffer of all contact pairs.
         * @param collidingInPreviousFrame Whether the pair also collided in the previous frame.
         * @param isTrigger Whether at least one of the colliders is a trigger.
         */
        ContactPair(u64 pairId,
                    Entity bodyOneEntity,
                    Entity bodyTwoEntity,
                    Entity colliderOneEntity,
                    Entity colliderTwoEntity,
                    u32 contactPairIndex,
                    bool collidingInPreviousFrame,
                    bool isTrigger)
            : PairID(pairId)
            , BodyOneEntity(bodyOneEntity)
            , BodyTwoEntity(bodyTwoEntity)
            , ColliderOneEntity(colliderOneEntity)
            , ColliderTwoEntity(colliderTwoEntity)
            , ContactPairIndex(contactPairIndex)
            , CollidingInPreviousFrame(collidingInPreviousFrame)
            , IsTrigger(isTrigger) {
        }

        VE_DELETE_COPY(ContactPair);

        ContactPair(ContactPair &&) = default;
        ContactPair &operator=(ContactPair &&) = delete;

        /** @brief Removes a potential manifold from this pair. The last entry takes its place, so the order of the
         * entries changes.
         * @param index The position in PotentialContactManifoldIndices. It must be less than
         * PotentialContactManifoldsCount.
         */
        VE_INLINE void RemovePotentialManifoldAtIndex(u32 index) {
            VASSERT(index < PotentialContactManifoldsCount, "Index out of bounds when trying to remove potential manifold index.");

            PotentialContactManifoldIndices[index] = PotentialContactManifoldIndices[PotentialContactManifoldsCount - 1];
            PotentialContactManifoldsCount--;
        }
    };

} // namespace Vulkyrie
