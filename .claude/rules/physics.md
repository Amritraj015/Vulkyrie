---
paths:
  - "engine/physics/**"
  - "engine/ecs/**"
  - "tests/src/physics/**"
  - "benchmarks/src/physics/**"
---

# Physics and ECS

## ECS

An `Entity` packs a 48-bit index and a 16-bit generation into one `u64`; the generation catches stale handles after an index
is reused. `EntityManager` only creates, destroys and recycles ids.

There is no generic component registry. Each component type has its own `*ComponentStore`, which keeps its data in dense
arrays and maps `Entity` to an index. Systems hold references to the stores they need and loop over active components by
index. The stores hold data only: `PhysicsWorld::GetRigidBody`, `GetCollider` and `GetJoint` turn an `Entity` into its object,
and collision callbacks report entities.

## What is private

Every store and system is private to `vulkyrie.physics.world`, whose main file is `physics/world.cppm`. `PhysicsWorld`'s
getters for them are private too, with bodies, colliders and joints as friends. Give apps what they need through a small public
method on `PhysicsWorld`, never through a store or a system.

`TransformComponent` and `BodyType` are public and have their own files. GJK, SAT and Voronoi are private to
`convex_polyhedron_algorithms`.

## One step

`PhysicsWorld::Update(Timestep)` runs: collision detection (`CollisionSystem`: a dynamic AABB tree finds candidate pairs, then
the algorithms in `collision/narrowphase/` test each pair) → islands → constraint solving → integration → sleeping.

Constraints are solved with sequential impulses. `ContactSolverSystem` handles contacts (`Initialize`, `Solve`,
`StoreImpulses`). Each of the four joint types in `constraint/` has its own `*SolverSystem` in `systems/`:

1. `InitializeBeforeSolving()` computes the step's lever arms, mass matrices and bias terms once.
2. `WarmStart()` re-applies the last step's impulses.
3. `SolveVelocityConstraint()` runs repeatedly to bring relative velocities to zero.
4. `SolvePositionConstraint()` corrects the remaining drift.

Position correction is set per world: Baumgarte or split impulses for contacts (`ContactsPositionCorrectionTechnique`),
Baumgarte or non-linear Gauss-Seidel for joints (`JointsPositionCorrectionTechnique`).
