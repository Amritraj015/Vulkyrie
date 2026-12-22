export module vulkyrie.platform.events.enums.key_modifier;

import vulkyrie.core.types;

export namespace Vulkyrie {
    enum class KeyModifier : u32 {
        None = 0,
        Shift = 1 << 0,
        Control = 1 << 1,
        Alt = 1 << 2,
        Super = 1 << 3,
        CapsLock = 1 << 4,
        NumLock = 1 << 5,
    };
} // namespace Vulkyrie
