module;

#include "vulkyrie_macros.h"

#include <format>
#include <string>
#include <utility>

export module vulkyrie.events.mouse.mouse_button_pressed_event;

import vulkyrie.events.mouse.mouse_button_event;
import vulkyrie.events.enums.key_modifier;
import vulkyrie.events.enums.event_type;
import vulkyrie.events.enums.mouse_button;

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
