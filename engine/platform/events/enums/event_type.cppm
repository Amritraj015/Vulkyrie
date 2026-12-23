export module vulkyrie.platform.events.enums.event_type;

import vulkyrie.core.types;

export namespace Vulkyrie {
    enum class EventType : u32 {
        Unknown = 0,         // Unknown event.
        WindowCreated,       // Window created event.
        WindowClosed,        // Window close event.
        FrameBufferResized,  // Framebuffer resize event, in pixels.
        WindowFocused,       // Window focus event.
        WindowLostFocus,     // Window lost focus event.
        WindowMoved,         // Window moved event.
        AppTick,             // Application tick event.
        AppUpdate,           // Application update event.
        AppRender,           // Application render event.
        AppShutDown,         // Application shutdown event.
        KeyPressed,          // Keyboard button pressed event.
        KeyReleased,         // Keyboard button released event.
        KeyChar,             // Keyboard button typed event.
        MouseButtonPressed,  // Mouse button pressed event.
        MouseButtonReleased, // Mouse button released event.
        MouseMoved,          // Mouse moved event.
        MouseScrolled,       // Mouse scrolled event.
    };
}
