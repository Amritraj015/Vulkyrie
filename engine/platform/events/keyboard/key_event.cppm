module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.platform.events.keyboard.key_event;

import std;
import vulkyrie.platform.events.event;
import vulkyrie.platform.events.enums.event_category;
import vulkyrie.platform.events.enums.key_code;
import vulkyrie.core.types;

export namespace Vulkyrie {
    // A class to represent a key press or release event.
    class KeyEvent : public Event {
    public:
        KeyEvent(Vulkyrie::KeyCode keycode)
            : KeyCode(keycode) {
        }

        /** @brief The key code associated with the event. */
        const Vulkyrie::KeyCode KeyCode;

        [[nodiscard]] VE_INLINE i32 GetCategoryFlags() const override {
            return _categoryFlags;
        }

    private:
        const static i32 _categoryFlags = std::to_underlying(EventCategory::Keyboard) | std::to_underlying(EventCategory::Input);
    };
} // namespace Vulkyrie
