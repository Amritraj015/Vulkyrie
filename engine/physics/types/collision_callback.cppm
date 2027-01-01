module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.types.collision_callback;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.ecs.entity;
import vulkyrie.physics.types.contact_pair;
import vulkyrie.physics.types.contact_point;

export namespace Vulkyrie {

    class CollisionCallback {
    public:
        /** @brief Default constructor for CollisionCallback. */
        CollisionCallback() = default;

        VE_DELETE_MOVE_AND_COPY(CollisionCallback);

        /** @brief Default destructor for CollisionCallback. */
        virtual ~CollisionCallback() = default;

        class ContactPair {
        public:
            /** @brief What happened to a contact pair in the current frame, compared with the previous one. */
            enum class EventType : i32 {
                /** @brief The pair collides in the current frame, but didn't collide in the previous one. */
                ContactStart,

                /** @brief The pair collides in the current frame and also collided in the previous one. */
                ContactStay,

                /** @brief The pair collided in the previous frame, but doesn't collide in the current one. */
                ContactExit,
            };

        private:
            /** @brief The data of the pair in the collision system. */
            const Vulkyrie::ContactPair &_contactPair;

            /** @brief The contact points of all pairs. The points of this pair start at _contactPair.ContactPointIndex.
             */
            std::vector<Vulkyrie::ContactPoint> &_contactPoints;

            /** @brief Whether the pair collided in the previous frame, but doesn't collide in the current one. */
            bool _isLostContactPair;

        public:
            /** @brief Creates the view of a contact pair that a callback receives.
             * @param contactPair The data of the pair in the collision system. It must outlive this object.
             * @param contactPoints The contact points of all pairs. They must outlive this object.
             * @param isLostContactPair Whether the pair collided in the previous frame, but doesn't collide in the
             * current one. */
            ContactPair(const Vulkyrie::ContactPair &contactPair, std::vector<Vulkyrie::ContactPoint> &contactPoints, bool isLostContactPair);

            // Allow copying but prevent copy assignment (references cannot be reseated).
            ContactPair(const ContactPair &contactPair) = default;
            ContactPair &operator=(const ContactPair &contactPair) = delete;

            // Delete the move constructor and move assignment operator.
            VE_DELETE_MOVE(ContactPair);

            /** @brief Default destructor for ContactPair. */
            ~ContactPair() = default;

            /** @brief Returns the number of contact points of this pair, summed over all of its contact manifolds.
             * @returns The number of contact points. */
            [[nodiscard]] VE_INLINE size_t GetContactPointsCount() const {
                return _contactPair.ContactPointCount;
            }

            /** @brief Returns a contact point of this pair.
             * @param index The index of the contact point, less than GetContactPointsCount().
             * @returns A copy of the contact point. */
            [[nodiscard]] VE_INLINE ContactPoint GetContactPoint(size_t index) const {
                VASSERT(index < GetContactPointsCount(), "Contact point index out of bounds in CollisionCallback::ContactPair::GetContactPoint.");

                return ContactPoint(_contactPoints[_contactPair.ContactPointIndex + index]);
            }

            /** @brief Returns the first body of this pair. `PhysicsWorld::GetRigidBody` finds the object that belongs
             * to the entity.
             * @returns The entity of the first body. */
            [[nodiscard]] VE_INLINE Entity GetBodyOneEntity() const {
                return _contactPair.BodyOneEntity;
            }

            /** @brief Returns the second body of this pair. `PhysicsWorld::GetRigidBody` finds the object that belongs
             * to the entity.
             * @returns The entity of the second body. */
            [[nodiscard]] VE_INLINE Entity GetBodyTwoEntity() const {
                return _contactPair.BodyTwoEntity;
            }

            /** @brief Returns the first collider of this pair. `PhysicsWorld::GetCollider` finds the object that
             * belongs to the entity.
             * @returns The entity of the first collider. */
            [[nodiscard]] VE_INLINE Entity GetColliderOneEntity() const {
                return _contactPair.ColliderOneEntity;
            }

            /** @brief Returns the second collider of this pair. `PhysicsWorld::GetCollider` finds the object that
             * belongs to the entity.
             * @returns The entity of the second collider. */
            [[nodiscard]] VE_INLINE Entity GetColliderTwoEntity() const {
                return _contactPair.ColliderTwoEntity;
            }

            /** @brief Returns whether the pair has started, continued or stopped colliding in the current frame.
             * @returns The type of the event. */
            [[nodiscard]] VE_INLINE EventType GetEventType() const {
                if (_isLostContactPair)
                    return EventType::ContactExit;
                else if (_contactPair.CollidingInPreviousFrame)
                    return EventType::ContactStay;

                return EventType::ContactStart;
            }
        };

        class Data final {
        public:
            Data(std::vector<Vulkyrie::ContactPair> &contactPairs,
                 // std::vector<Vulkyrie::ContactManifold> &contactManifolds,
                 std::vector<Vulkyrie::ContactPoint> &contactPoints,
                 std::vector<Vulkyrie::ContactPair> &lostContactPairs);

            VE_DELETE_MOVE_AND_COPY(Data);

            /** @brief Default destructor for Data. */
            ~Data() = default;

            /** @brief Returns the number of contact pairs. This includes the lost pairs, which collided in the previous
             * frame but don't collide in the current one. Pairs with a trigger aren't included, because they are
             * reported to `EventListener::OnTrigger`.
             * @returns The number of contact pairs. */
            [[nodiscard]] VE_INLINE size_t GetContactPairCount() const {
                return _contactPairIndices.size() + _lostContactPairIndices.size();
            }

            /** @brief Returns a contact pair. The lost pairs come after the pairs that collide in the current frame.
             * @param index The index of the pair, less than GetContactPairCount().
             * @returns A view of the pair. It is only valid as long as the collision data is. */
            [[nodiscard]] CollisionCallback::ContactPair GetContactPair(size_t index) const;

        private:
            std::vector<Vulkyrie::ContactPair> &_contactPairs;
            // std::vector<Vulkyrie::ContactManifold> &_contactManifolds;
            std::vector<Vulkyrie::ContactPoint> &_contactPoints;
            std::vector<Vulkyrie::ContactPair> &_lostContactPairs;
            std::vector<size_t> _contactPairIndices;
            std::vector<size_t> _lostContactPairIndices;
        };

        virtual void OnCollision(const Data &collisionData) = 0;
    };

} // namespace Vulkyrie
