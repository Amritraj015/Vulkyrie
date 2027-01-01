// Only apps and tests may import this module, because engine libraries don't link `Vulkyrie::Engine`. It must list
// every public module under engine/memory/.
export module vulkyrie.memory;

export import vulkyrie.memory.allocators.arena_allocator;
export import vulkyrie.memory.allocators.free_list_allocator;
export import vulkyrie.memory.allocators.heap_allocator;
export import vulkyrie.memory.allocators.pool_allocator;
export import vulkyrie.memory.allocators.stack_allocator;
export import vulkyrie.memory.allocators.tracked_std_allocator;
export import vulkyrie.memory.allocators.untracked_allocator;
export import vulkyrie.memory.memory_record;
export import vulkyrie.memory.memory_scope;
export import vulkyrie.memory.memory_system;
export import vulkyrie.memory.memory_tag;
export import vulkyrie.memory.memory_tracker;
