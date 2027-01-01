// The physics world and the objects that it creates. Bodies, colliders and joints refer to the world and to each other.
// Classes that forward-declare each other must be in the same module, so each file here is a partition of this module.
// The private code of these classes is here too, and so is `PhysicsContext`, which shares some of it.
// This file only exports the partitions again, and every partition must be listed here.
export module vulkyrie.physics.world;

export import :body.body;
export import :body.rigid_body;
export import :collision.collider;
export import :constraint.ball_and_socket_joint;
export import :constraint.fixed_joint;
export import :constraint.hinge_joint;
export import :constraint.joint;
export import :constraint.slider_joint;
export import :physics_context;
export import :physics_world;

// Private: nothing in these is exported.
export import :internal.collision.shapes.shape_half_edge_meshes;
export import :internal.components.ball_and_socket_joint_component_store;
export import :internal.components.body_component_store;
export import :internal.components.collider_component_store;
export import :internal.components.component_store;
export import :internal.components.entity_object_map;
export import :internal.components.fixed_joint_component_store;
export import :internal.components.hinge_joint_component_store;
export import :internal.components.joint_component_store;
export import :internal.components.rigid_body_component_store;
export import :internal.components.slider_joint_component_store;
export import :internal.components.transform_component_store;
export import :internal.inertia_tensor;
export import :internal.systems.ball_and_socket_joint_solver_system;
export import :internal.systems.broad_phase_system;
export import :internal.systems.collision_system;
export import :internal.systems.constraint_solver_system;
export import :internal.systems.contact_solver_system;
export import :internal.systems.dynamics_system;
export import :internal.systems.fixed_joint_solver_system;
export import :internal.systems.hinge_joint_solver_system;
export import :internal.systems.slider_joint_solver_system;
export import :internal.types.overlapping_pairs;
