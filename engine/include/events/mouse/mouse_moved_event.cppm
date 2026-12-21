module;

#include "vulkyrie_macros.h"

#include <format>
#include <string>
#include <utility>

export module vulkyrie.events.mouse.mouse_moved_event;

import vulkyrie.events.event;
import vulkyrie.events.enums.event_category;
import vulkyrie.types;
import vulkyrie.events.enums.event_type;

export namespace Vulkyrie {
    class MouseMovedEvent : public Event {
    public:
        MouseMovedEvent(const f32 x, const f32 y)
            : MouseX(x)
            , MouseY(y) {
        }

        /** The X coordinate of the mouse cursor. */
        const f32 MouseX;

        /** The Y coordinate of the mouse cursor. */
        const f32 MouseY;

        [[nodiscard]] VE_INLINE i32 GetCategoryFlags() const override {
            return _categoryFlags;
        }

        [[nodiscard]] VE_INLINE EventType GetEventType() const override {
            return GetStaticEventType();
        }

        [[nodiscard]] VE_INLINE std::string ToString() const override {
            return std::format("MouseMovedEvent: ({}, {})", MouseX, MouseY);
        }

        /** @brief Gets the static event type for this event class.
         * @returns The static event type.
         */
        [[nodiscard]] static VE_INLINE EventType GetStaticEventType() {
            return EventType::MouseMoved;
        }

    private:
        const static i32 _categoryFlags = std::to_underlying(EventCategory::Mouse) | std::to_underlying(EventCategory::Input);
    };
} // namespace Vulkyrie
