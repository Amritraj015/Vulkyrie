module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.platform.events.application.window_closed_event;

import std;
import vulkyrie.platform.events.event;
import vulkyrie.platform.events.enums.event_category;
import vulkyrie.core.types;
import vulkyrie.platform.events.enums.event_type;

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
