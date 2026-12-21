module;

#include "vulkyrie_macros.h"

#include <format>
#include <string>
#include <utility>

export module vulkyrie.events.mouse.mouse_button_released_event;

import vulkyrie.events.mouse.mouse_button_event;
import vulkyrie.events.enums.event_type;
import vulkyrie.events.enums.mouse_button;

export namespace Vulkyrie {
    class MouseButtonReleasedEvent : public MouseButtonEvent {
    public:
        explicit MouseButtonReleasedEvent(const enum MouseButton mouseButton)
            : MouseButtonEvent(mouseButton) {
        }

        [[nodiscard]] VE_INLINE EventType GetEventType() const override {
            return GetStaticEventType();
        }

        [[nodiscard]] VE_INLINE std::string ToString() const override {
            return std::format("MouseButtonReleasedEvent: {}", std::to_underlying(MouseButton));
        }

        /** @brief Gets the static event type for this event class.
         * @returns The static event type.
         */
        [[nodiscard]] static VE_INLINE EventType GetStaticEventType() {
            return EventType::MouseButtonReleased;
        }
    };
} // namespace Vulkyrie
