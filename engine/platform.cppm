// For apps and tests: engine files import the specific module, or any edit under engine/platform/ recompiles them.
// Every public module under engine/platform/ is listed here.
export module vulkyrie.platform;

export import vulkyrie.platform.events.application.window_closed_event;
export import vulkyrie.platform.events.application.window_created_event;
export import vulkyrie.platform.events.application.window_resized_event;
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
export import vulkyrie.platform.input.inputs;
export import vulkyrie.platform.platform;
