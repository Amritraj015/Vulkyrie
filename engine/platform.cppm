// Only apps and tests may import this module, because engine libraries don't link `Vulkyrie::Engine`. It must list
// every public module under engine/platform/.
export module vulkyrie.platform;

export import vulkyrie.platform.events.application.window_closed_event;
export import vulkyrie.platform.events.application.frame_buffer_resized_event;
export import vulkyrie.platform.events.enums.event_category;
export import vulkyrie.platform.events.enums.event_type;
export import vulkyrie.platform.events.enums.key_code;
export import vulkyrie.platform.events.enums.key_modifier;
export import vulkyrie.platform.events.enums.mouse_button;
export import vulkyrie.platform.events.event;
export import vulkyrie.platform.events.event_dispatcher;
export import vulkyrie.platform.events.keyboard.key_char_event;
export import vulkyrie.platform.events.keyboard.key_event;
export import vulkyrie.platform.events.keyboard.key_pressed_event;
export import vulkyrie.platform.events.keyboard.key_released_event;
export import vulkyrie.platform.events.mouse.mouse_button_event;
export import vulkyrie.platform.events.mouse.mouse_button_pressed_event;
export import vulkyrie.platform.events.mouse.mouse_button_released_event;
export import vulkyrie.platform.events.mouse.mouse_moved_event;
export import vulkyrie.platform.events.mouse.mouse_scrolled_event;
export import vulkyrie.platform.platform;
