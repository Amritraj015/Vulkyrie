module;

#include "vulkyrie_macros.h"

#include <format>
#include <string>
#include <utility>

export module vulkyrie.events.keyboard.key_released_event;

import vulkyrie.events.keyboard.key_event;
import vulkyrie.events.enums.event_type;
import vulkyrie.events.enums.key_code;

export namespace Vulkyrie {
    class KeyReleasedEvent : public KeyEvent {
    public:
        KeyReleasedEvent(const enum KeyCode keycode)
            : KeyEvent(keycode) {
        }

        [[nodiscard]] VE_INLINE EventType GetEventType() const override {
            return GetStaticEventType();
        }

        [[nodiscard]] VE_INLINE std::string ToString() const override {
            return std::format("KeyReleasedEvent: {}", std::to_underlying(KeyCode));
        }

        /** @brief Gets the static event type for this event class.
         * @returns The static event type.
         */
        [[nodiscard]] static VE_INLINE EventType GetStaticEventType() {
            return EventType::KeyReleased;
        }
    };
} // namespace Vulkyrie
