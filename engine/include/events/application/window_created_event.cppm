module;

#include <format>
#include <string>
#include <utility>

export module vulkyrie.events.application.window_created_event;

import vulkyrie.events.event;
import vulkyrie.events.enums.event_category;
import vulkyrie.core.types.application_types;
import vulkyrie.types;
import vulkyrie.core.types.static_string;
import vulkyrie.events.enums.event_type;

export namespace Vulkyrie {

    /** @brief Event triggered during application bootstrap. */
    class WindowCreatedEvent final : public Event {
    public:
        WindowCreatedEvent(const Extent2D dimensions)
            : Dimensions(dimensions) {
        }

        /** @brief The dimensions of the created window. */
        const Extent2D Dimensions;

        [[nodiscard]] inline virtual EventType GetEventType() const override {
            return GetStaticEventType();
        }

        [[nodiscard]] inline virtual i32 GetCategoryFlags() const override {
            return _categoryFlags;
        }

        [[nodiscard]] inline std::string ToString() const override {
            return std::format("WindowCreatedEvent: {}x{}", Dimensions.Width, Dimensions.Height);
        }

        /** @brief Gets the static event type for this event class.
         * @returns The static event type.
         */
        [[nodiscard]] static inline EventType GetStaticEventType() {
            return EventType::WindowCreated;
        }

    private:
        const static i32 _categoryFlags = std::to_underlying(EventCategory::ApplicationEvent);
    };

} // namespace Vulkyrie
