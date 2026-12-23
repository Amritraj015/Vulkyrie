module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.platform.events.application.frame_buffer_resized_event;

import std;
import vulkyrie.platform.events.event;
import vulkyrie.platform.events.enums.event_category;
import vulkyrie.platform.events.enums.event_type;
import vulkyrie.core.types;

export namespace Vulkyrie {
    class FrameBufferResizedEvent : public Event {
    public:
        FrameBufferResizedEvent(const u32 width, const u32 height)
            : Width(width)
            , Height(height) {
        }

        /** @brief The new width of the framebuffer, in pixels. */
        const u32 Width;

        /** @brief The new height of the framebuffer, in pixels. */
        const u32 Height;

        [[nodiscard]] VE_INLINE i32 GetCategoryFlags() const override {
            return _categoryFlags;
        }

        [[nodiscard]] VE_INLINE EventType GetEventType() const override {
            return GetStaticEventType();
        }

        [[nodiscard]] VE_INLINE std::string ToString() const override {
            return std::format("FrameBufferResizedEvent: {}x{}", Width, Height);
        }

        /** @brief Gets the static event type for this event class.
         * @returns The static event type.
         */
        [[nodiscard]] static VE_INLINE EventType GetStaticEventType() {
            return EventType::FrameBufferResized;
        }

    private:
        const static i32 _categoryFlags = std::to_underlying(EventCategory::ApplicationEvent);
    };
} // namespace Vulkyrie
