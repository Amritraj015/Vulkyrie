// For apps and tests: engine files import the specific module, or any edit under include/core/ recompiles them.
// Every public module under include/core/ is listed here.
export module vulkyrie.core;

export import vulkyrie.core.application;
export import vulkyrie.core.constants;
export import vulkyrie.core.ecs.entity;
export import vulkyrie.core.ecs.entity_manager;
export import vulkyrie.core.graphics_api;
export import vulkyrie.core.jobs.job;
export import vulkyrie.core.jobs.job_system;
export import vulkyrie.core.jobs.parallel_for;
export import vulkyrie.core.logger;
export import vulkyrie.core.noise_generator;
export import vulkyrie.core.platform;
export import vulkyrie.core.status_codes;
export import vulkyrie.core.time_step;
export import vulkyrie.core.types.application_types;
export import vulkyrie.core.types.handle;
export import vulkyrie.core.types.message;
export import vulkyrie.core.types.pair;
export import vulkyrie.core.types.static_string;
export import vulkyrie.core.utilities;
export import vulkyrie.core.utilities.hash_builder;
export import vulkyrie.core.utilities.uuid;
