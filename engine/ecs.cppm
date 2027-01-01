// Only apps and tests may import this module, because engine libraries don't link `Vulkyrie::Engine`. It must list
// every public module under engine/ecs/.
export module vulkyrie.ecs;

export import vulkyrie.ecs.entity;
export import vulkyrie.ecs.entity_manager;
