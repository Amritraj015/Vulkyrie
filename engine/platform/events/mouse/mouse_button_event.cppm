module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.platform.events.mouse.mouse_button_event;

import std;
import vulkyrie.platform.events.event;
import vulkyrie.platform.events.enums.mouse_button;
import vulkyrie.platform.events.enums.event_category;
import vulkyrie.core.types;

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
