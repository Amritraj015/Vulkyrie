// Apps and tests only: engine libraries don't link `Vulkyrie::Engine`.
// Every public module under engine/renderer/ is listed here except `renderer_impl`, which only the backends import.
export module vulkyrie.renderer;

export import vulkyrie.renderer.common.deletion_queue;
export import vulkyrie.renderer.common.device;
export import vulkyrie.renderer.common.frame_context;
export import vulkyrie.renderer.common.pass_timer;
export import vulkyrie.renderer.common.pipeline_cache;
export import vulkyrie.renderer.common.resource_lifetime;
export import vulkyrie.renderer.common.shader_module_cache;
export import vulkyrie.renderer.common.transient_pool;
export import vulkyrie.renderer.common.transient_registry;
export import vulkyrie.renderer.common.upload_ring;
export import vulkyrie.renderer.frame_graph.frame_graph;
export import vulkyrie.renderer.frame_graph.frame_graph_blackboard;
export import vulkyrie.renderer.frame_graph.frame_graph_types;
export import vulkyrie.renderer.frame_graph.resources.frame_graph_buffer;
export import vulkyrie.renderer.frame_graph.resources.frame_graph_texture;
export import vulkyrie.renderer.geometry.mesh;
export import vulkyrie.renderer.geometry.primitives;
export import vulkyrie.renderer.materials.lighting_props;
export import vulkyrie.renderer.math.projection;
export import vulkyrie.renderer.renderer;
export import vulkyrie.renderer.renderer_statistics;
export import vulkyrie.renderer.shaders.shader_library;
