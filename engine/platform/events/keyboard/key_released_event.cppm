module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.platform.events.keyboard.key_released_event;

import std;
import vulkyrie.platform.events.keyboard.key_event;
import vulkyrie.platform.events.enums.event_type;
import vulkyrie.platform.events.enums.key_code;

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
