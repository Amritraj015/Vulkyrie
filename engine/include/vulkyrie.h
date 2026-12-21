#pragma once

// TODO: Remove this.
#include "audio/audio_system.h"
// TODO: Remove this.

// Core includes
#include "core/application.h"
#include "core/status_codes.h"
#include "core/logger.h"
#include "core/noise_generator.h"
#include "core/ecs/entity.h"
#include "core/ecs/entity_manager.h"
#include "core/utilities.h"

// Debug includes
#include "debug/profiler.h"

// Events includes
#include "events/event_dispatcher.h"
#include "events/application/window_closed_event.h"
#include "events/application/window_created_event.h"
#include "events/application/window_resized_event.h"
#include "events/keyboard/key_char_event.h"
#include "events/keyboard/key_pressed_event.h"
#include "events/keyboard/key_released_event.h"
#include "events/mouse/mouse_button_pressed_event.h"
#include "events/mouse/mouse_button_released_event.h"
#include "events/mouse/mouse_moved_event.h"
#include "events/mouse/mouse_scrolled_event.h"

// Input includes
#include "input/inputs.h"

// Material includes
#include "materials/lighting_props.h"

// Physics includes, above the frame graph's: GCC can't merge a libstdc++ template that a plain header's inline
// code instantiated with the same instantiation brought in by a later import (here, `sphere`).
#include "physics/body/body.h"
#include "physics/body/rigid_body.h"
#include "physics/physics_world_settings.h"
#include "physics/physics_context.h"
#include "physics/physics_world.h"
#include "physics/components/transform_component_store.h"
#include "physics/collision/shapes/aabb.h"
#include "physics/collision/shapes/capsule_shape.h"
#include "physics/collision/shapes/plane.h"
#include "physics/collision/shapes/sphere.h"
#include "physics/collision/shapes/sphere_shape.h"
#include "physics/collision/shapes/box_shape.h"
#include "physics/collision/broadphase/dynamic_aabb_tree.h"
#include "physics/collision/narrowphase/capsule_vs_capsule_algorithm.h"
#include "physics/collision/narrowphase/sphere_vs_sphere_algorithm.h"
#include "physics/collision/narrowphase/sphere_vs_capsule_algorithm.h"
#include "physics/collision/narrowphase/sphere_vs_convex_polyhedron_algorithm.h"
#include "physics/collision/narrowphase/capsule_vs_convex_polyhedron_algorithm.h"
#include "physics/collision/narrowphase/narrow_phase_data_batch.h"
#include "physics/collision/narrowphase/gjk/gjk_algorithm.h"
#include "physics/collision/narrowphase/gjk/voronoi_simplex.h"
#include "physics/collision/narrowphase/sat/sat_algorithm.h"
#include "physics/types/last_frame_collision_data.h"
#include "physics/types/islands.h"

// Renderer includes
// #include "renderer/shader.h"
// #include "renderer/camera.h"
// #include "renderer/buffer_element.h"
// #include "renderer/buffer_layout.h"
// #include "renderer/frame_buffer.h"
// #include "renderer/vertex_array.h"
// #include "renderer/vertex_buffer.h"
// #include "renderer/index_buffer.h"
// #include "renderer/light.h"
// #include "renderer/mesh.h"
// #include "renderer/model.h"
// #include "renderer/texture_image_format.h"
// #include "renderer/texture_specification.h"
// #include "renderer/texture.h"
// #include "renderer/texture_2D.h"
// #include "renderer/texture_cube_map.h"
// -----------------------------------------------------------
#include "renderer/frame_graph/frame_graph.h"
#include "renderer/frame_graph/frame_graph_blackboard.h"
#include "renderer/frame_graph/frame_graph_concepts.h"
#include "renderer/frame_graph/frame_graph_types.h"
#include "renderer/frame_graph/resource_node.h"
#include "renderer/frame_graph/resource_entry.h"
#include "renderer/frame_graph/pass_node.h"
// -----------------------------------------------------------

extern Vulkyrie::Application *CreateApplication();
