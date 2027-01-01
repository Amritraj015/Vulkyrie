// Only apps and tests may import this module, because engine libraries don't link `Vulkyrie::Engine`. It must list
// every public module under engine/core/.
export module vulkyrie.core;

export import vulkyrie.core.constants;
export import vulkyrie.core.debug.profile_times;
export import vulkyrie.core.debug.profiler;
export import vulkyrie.core.graphics_api;
export import vulkyrie.core.logger;
export import vulkyrie.core.noise_generator;
export import vulkyrie.core.status_codes;
export import vulkyrie.core.time_step;
export import vulkyrie.core.types;
export import vulkyrie.core.types.application_types;
export import vulkyrie.core.types.handle;
export import vulkyrie.core.types.message;
export import vulkyrie.core.types.pair;
export import vulkyrie.core.types.static_string;
export import vulkyrie.core.utilities;
export import vulkyrie.core.utilities.hash_builder;
export import vulkyrie.core.utilities.uuid;
export import vulkyrie.core.version;
