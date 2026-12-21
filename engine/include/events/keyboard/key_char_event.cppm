module;

#include "vulkyrie_macros.h"

#include <format>
#include <string>
#include <utility>

export module vulkyrie.events.keyboard.key_char_event;

import vulkyrie.events.keyboard.key_event;
import vulkyrie.events.enums.key_code;
import vulkyrie.events.enums.event_type;

export namespace Vulkyrie {
    class KeyCharEvent : public KeyEvent {
    public:
        KeyCharEvent(const enum KeyCode keycode)
            : KeyEvent(keycode) {
        }

        [[nodiscard]] VE_INLINE EventType GetEventType() const override {
            return GetStaticEventType();
        }

        [[nodiscard]] VE_INLINE std::string ToString() const override {
            return std::format("KeyCharEvent: {}", std::to_underlying(KeyCode));
        }

        /** @brief Gets the static event type for this event class.
         * @returns The static event type.
         */
        [[nodiscard]] static VE_INLINE EventType GetStaticEventType() {
            return EventType::KeyChar;
        }
    };
} // namespace Vulkyrie
