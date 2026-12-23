module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.platform.events.keyboard.key_pressed_event;

import std;
import vulkyrie.platform.events.keyboard.key_event;
import vulkyrie.platform.events.enums.key_modifier;
import vulkyrie.platform.events.enums.event_type;
import vulkyrie.platform.events.enums.key_code;

export namespace Vulkyrie {
    class KeyPressedEvent : public KeyEvent {
    public:
        KeyPressedEvent(const enum KeyCode keycode, const KeyModifier modifiers, const bool isRepeat = false)
            : KeyEvent(keycode)
            , IsRepeat(isRepeat)
            , Modifiers(modifiers) {
        }

        /** @brief Indicates whether the key press is a repeat. */
        const bool IsRepeat;

        /** @brief The key modifiers active during the key press. */
        const KeyModifier Modifiers;

        [[nodiscard]] VE_INLINE EventType GetEventType() const override {
            return GetStaticEventType();
        }

        [[nodiscard]] VE_INLINE std::string ToString() const override {
            return std::format(
                "KeyPressedEvent: {} (repeats: {}, modifiers: {})", std::to_underlying(KeyCode), IsRepeat ? "true" : "false", std::to_underlying(Modifiers));
        }

        /** @brief Gets the static event type for this event class.
         * @returns The static event type.
         */
        [[nodiscard]] static VE_INLINE EventType GetStaticEventType() {
            return EventType::KeyPressed;
        }
    };
} // namespace Vulkyrie
