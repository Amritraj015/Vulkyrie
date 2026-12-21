module;

#include "vulkyrie_macros.h"

#include <format>
#include <string>
#include <utility>

export module vulkyrie.events.mouse.mouse_button_event;

import vulkyrie.events.event;
import vulkyrie.events.enums.mouse_button;
import vulkyrie.events.enums.event_category;
import vulkyrie.types;

export namespace Vulkyrie {
    class MouseButtonEvent : public Event {
    public:
        explicit MouseButtonEvent(const Vulkyrie::MouseButton mouseButton)
            : MouseButton(mouseButton) {
        }

        /** @brief The mouse button associated with the event. */
        const Vulkyrie::MouseButton MouseButton;

        [[nodiscard]] VE_INLINE i32 GetCategoryFlags() const override {
            return _categoryFlags;
        }

        [[nodiscard]] VE_INLINE std::string ToString() const override {
            return std::format("MouseButtonEvent: {}", std::to_underlying(MouseButton));
        }

    private:
        const static i32 _categoryFlags =
            std::to_underlying(EventCategory::Mouse) | std::to_underlying(EventCategory::Input) | std::to_underlying(EventCategory::MouseButton);
    };
} // namespace Vulkyrie
