module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.types.contact_manifold;

import glm;
import vulkyrie.ecs.entity;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief A contact manifold, which is a group of contact points between two colliders that share a similar normal.
     *
     * It holds the two bodies and colliders, the range of its contact points, and the friction directions and impulses.
     * The contact solver uses the impulses of the previous step as its first guess for the next one (warm starting).
     */
    struct ContactManifold {
        /**
         * @brief The first friction direction vector at the contact point, used for friction constraint resolution.
         */
        glm::vec3 FrictionVectorOne;

        /**
         * @brief The second friction direction vector at the contact point, orthogonal to FrictionVectorOne.
         */
        glm::vec3 FrictionVectorTwo;

        /**
         * @brief The entity representing the first rigid body in the contact pair.
         */
        Entity BodyOneEntity;

        /**
         * @brief The entity representing the second rigid body in the contact pair.
         */
        Entity BodyTwoEntity;

        /**
         * @brief The entity representing the first collider in the contact pair.
         */
        Entity ColliderOneEntity;

        /**
         * @brief The entity representing the second collider in the contact pair.
         */
        Entity ColliderTwoEntity;

        /**
         * @brief The index into the global contact point buffer for this manifold's contact point(s).
         */
        u32 ContactPointIndex;

        /**
         * @brief The accumulated friction impulse along FrictionVectorOne.
         */
        f32 FrictionImpulseOne;

        /**
         * @brief The accumulated friction impulse along FrictionVectorTwo.
         */
        f32 FrictionImpulseTwo;

        /**
         * @brief The accumulated twist (torsional) friction impulse at the contact point.
         */
        f32 FrictionTwistImpulse;

        /**
         * @brief The number of contact points in this manifold.
         */
        u8 ContactPointCount;

        /**
         * @brief Whether this manifold is already part of an island during constraint solving.
         */
        bool IsAlreadyInIsland;

        /** @brief Creates a manifold with no friction impulse. It isn't part of an island yet.
         * @param bodyOneEntity The entity of the first body.
         * @param bodyTwoEntity The entity of the second body.
         * @param colliderOneEntity The entity of the first collider.
         * @param colliderTwoEntity The entity of the second collider.
         * @param contactPointsIndex The index of the manifold's first contact point in the buffer of all contact
         * points.
         * @param nbContactPoints The number of contact points in the manifold.
         */
        ContactManifold(
            Entity bodyOneEntity, Entity bodyTwoEntity, Entity colliderOneEntity, Entity colliderTwoEntity, u32 contactPointsIndex, u8 nbContactPoints)
            : FrictionVectorOne(0.0f)
            , FrictionVectorTwo(0.0f)
            , BodyOneEntity(bodyOneEntity)
            , BodyTwoEntity(bodyTwoEntity)
            , ColliderOneEntity(colliderOneEntity)
            , ColliderTwoEntity(colliderTwoEntity)
            , ContactPointIndex(contactPointsIndex)
            , FrictionImpulseOne(0.0f)
            , FrictionImpulseTwo(0.0f)
            , FrictionTwistImpulse(0.0f)
            , ContactPointCount(nbContactPoints)
            , IsAlreadyInIsland(false) {
        }

        VE_DELETE_COPY(ContactManifold);

        ContactManifold(ContactManifold &&) = default;
        ContactManifold &operator=(ContactManifold &&) = delete;

        ~ContactManifold() = default;
    };

} // namespace Vulkyrie
