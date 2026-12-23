module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.physics.types.event_listener;

import vulkyrie.physics.types.collision_callback;
import vulkyrie.physics.types.overlap_callback;

export namespace Vulkyrie {

    class EventListener : public CollisionCallback {
    public:
        EventListener() = default;

        VE_DELETE_MOVE_AND_COPY(EventListener);

        virtual ~EventListener() override = default;

        virtual void OnCollision([[maybe_unused]] const CollisionCallback::Data &collisionData) override {
        }

        virtual void OnTrigger(const OverlapCallback::Data &overlapData) = 0;
    };

} // namespace Vulkyrie
