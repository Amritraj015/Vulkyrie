// The physics world and the objects it hands out. Bodies, colliders and joints refer to the world and to each other,
// and files that forward-declare each other's classes have to share one module, so each is a partition of this one.
// This file only re-exports them: every partition must be listed here.
export module vulkyrie.physics.world;

export import :body.body;
export import :body.rigid_body;
export import :collision.collider;
export import :constraint.ball_and_socket_joint;
export import :constraint.fixed_joint;
export import :constraint.hinge_joint;
export import :constraint.joint;
export import :constraint.slider_joint;
export import :physics_world;
