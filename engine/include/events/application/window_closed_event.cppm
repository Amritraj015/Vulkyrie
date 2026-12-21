module;

#include "vulkyrie_macros.h"

#include <string>
#include <utility>

export module vulkyrie.events.application.window_closed_event;

import vulkyrie.events.event;
import vulkyrie.events.enums.event_category;
import vulkyrie.types;
import vulkyrie.events.enums.event_type;

export namespace Vulkyrie {
    class WindowClosedEvent : public Event {
    public:
        [[nodiscard]] VE_INLINE EventType GetEventType() const override {
            return GetStaticEventType();
        }

        [[nodiscard]] VE_INLINE i32 GetCategoryFlags() const override {
            return _categoryFlags;
        }

        [[nodiscard]] VE_INLINE std::string ToString() const override {
            return "WindowCloseEvent";
        }

        /** @brief Gets the static event type for this event class.
         * @returns The static event type.
         */
        [[nodiscard]] static VE_INLINE EventType GetStaticEventType() {
            return EventType::WindowClosed;
        }

    private:
        const static i32 _categoryFlags = std::to_underlying(EventCategory::ApplicationEvent);
    };
} // namespace Vulkyrie
