module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.platform.events.mouse.mouse_button_pressed_event;

import std;
import vulkyrie.platform.events.mouse.mouse_button_event;
import vulkyrie.platform.events.enums.key_modifier;
import vulkyrie.platform.events.enums.event_type;
import vulkyrie.platform.events.enums.mouse_button;

export namespace Vulkyrie {
    class MouseButtonPressedEvent : public MouseButtonEvent {
    public:
        MouseButtonPressedEvent(const enum MouseButton mouseButton, const KeyModifier modifiers)
            : MouseButtonEvent(mouseButton)
            , Modifiers(modifiers) {
        }

        const KeyModifier Modifiers;

        [[nodiscard]] VE_INLINE EventType GetEventType() const override {
            return GetStaticEventType();
        }

        [[nodiscard]] VE_INLINE std::string ToString() const override {
            return std::format("MouseButtonPressedEvent: {} (modifiers: {})", std::to_underlying(MouseButton), std::to_underlying(Modifiers));
        }

        /** @brief Gets the static event type for this event class.
         * @returns The static event type.
         */
        [[nodiscard]] static VE_INLINE EventType GetStaticEventType() {
            return EventType::MouseButtonPressed;
        }
    };
} // namespace Vulkyrie
