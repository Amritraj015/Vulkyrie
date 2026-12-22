# Splitting the physics module

## Context

51 of the 76 physics interfaces are one C++ module, `vulkyrie.physics.world`. They ended up together because their
classes forward-declare each other, and a class can only be forward-declared inside the module that defines it
([module.unit](https://eel.is/c++draft/module.unit)). The cost is that editing any of the 51 recompiles 50 of the 62
physics `.cpp` files, and nothing can use `SphereShape` without importing the whole physics engine.

Most of these links aren't needed. This plan removes them, then gives 42 of the 51 files their own module. Nine stay
together, because they are the world plus the objects it hands out, and those really do refer to each other.

| | Today | After |
|---|---|---|
| Largest module | 51 files | 9 files |
| Physics modules | 26 | 72 |
| Physics `.cpp` files recompiled when you edit a file in the big module | 50 of 62 | 11 of 62 |
| ... `box_shape` | 50 | 2 |
| ... a joint solver | 50 | 13 |
| ... `rigid_body_component_store` | 50 | 22 |
| ... `collision_shape` (the worst case) | 50 | 37 |

The "after" counts come from a script that reads which types each file names and follows them upwards. It found no
cycles among the 72 modules. [Results](#results) has the measured numbers.

**What doesn't get faster:** the test files import the `vulkyrie` umbrella, so any physics interface edit still
recompiles all of them.

### Decisions already made

- Collision callbacks return entities, not `Body &` and `Collider &`.
- The bugs that break `PhysicsWorld::Update` are fixed first.

### Correction to the bug question

I said three fixes of about 4 lines would let a full simulation run. That was wrong. Tracing a whole step showed that
`CreateContacts()`, which is still a TODO, also holds the end-of-step cleanup. Without the cleanup, the second step with
overlapping bodies traps in Debug. Step 1 therefore has eleven small fixes. The six found while planning are marked
*(new)*; the last two were found by step 2's scene, under step 1's stop rule.

## Before starting

1. **Build with `./build-cmake45.sh <preset>`.** The repo requires CMake 4.5, which Fedora doesn't ship yet. The script
   configures and builds a preset with the locally built CMake 4.5.2.
2. **Release builds use `clang-all-release`**, which contains the tests and the benchmarks.
3. Nothing is committed without Raj's OK. `docs/renderer/next_steps.md` is Raj's and isn't touched.

## The final layout

**The nine that stay in `vulkyrie.physics.world`** (partitions, as now): `physics_world`, `body.body`,
`body.rigid_body`, `collision.collider`, `constraint.joint`, `constraint.ball_and_socket_joint`,
`constraint.fixed_joint`, `constraint.hinge_joint`, `constraint.slider_joint`.

**The other 42** each become `vulkyrie.physics.<path>`, for example `vulkyrie.physics.collision.shapes.box_shape`.
Files don't move.

**Four new modules:**

| File under `engine/physics/` | Holds |
|---|---|
| `types/joint_types.cppm` | `JointType` and `JointsPositionCorrectionTechnique`, moved from `constraint/joint.cppm` |
| `inertia_tensor.cppm` | `ComputeWorldSpaceInertiaTensorInverse`, moved from a static function on `RigidBody` |
| `collision/shapes/shape_half_edge_meshes.cppm` + `.cpp` | The code that builds the box and triangle edge meshes, moved from `PhysicsContext` |
| `components/entity_object_map.cppm` | `EntityObjectMap<T>`: finds an object from its entity |

**Order, lowest layer first.** A file imports only from its own layer or an earlier one:

1. new modules, component stores for bodies and joints
2. `collision_shape`, then the other shapes and `collider_component_store`
3. joint solvers, `contact_solver_system`, `dynamics_system`, `collision_callback`, `event_listener`
4. narrow-phase data and algorithms, `collision_dispatch`
5. `overlapping_pairs`, then `broad_phase_system`, then `collision_system`
6. `vulkyrie.physics.world` (the nine)
7. `physics_context`

## Cost of each design change

| Change | O(1)? | Allocates? | Debug cost |
|---|---|---|---|
| Shape keeps a size counter instead of a list of its colliders | Yes. Resizing a shape was O(its colliders) | One vector fewer per shape | One integer compare per active collider per step, on a shape that line already reads |
| `EntityObjectMap` lookup | Yes: a vector index. The stores hash today | Only when an entity index exceeds all earlier ones | One bounds check and one entity check |
| Systems take stores instead of `PhysicsWorld &` | Same references as now | No | None |
| World builds one triangle mesh, not a whole `PhysicsContext` | Yes | Fewer: no box mesh | Slightly faster world creation |
| Callbacks return entities | Yes | No | Drops a hash lookup |

**Memory:** the map uses 16 bytes per entity index, and there are three maps (rigid bodies, colliders, joints).
10,000 bodies with one collider each take about 640 KB, or 960 KB once joints exist. The pointer lists it replaces
take 240 KB.

---

## Step 1: Fix the bugs that stop a simulation running

| # | Where | Problem | Fix |
|---|---|---|---|
| 1 | `systems/collision_system.cppm:159-160` | Two sizes passed to `reserve()` are never set. Likely cause of the Release `bad_alloc` | Initialise both to `0` |
| 2 | `types/overlapping_pairs.cpp`, `AddPair` | The assert treats broad-phase ID 0 as missing, so the first collider traps | Compare both IDs with `AABB_TREE_NULL_NODE` |
| 3 | `physics_world.cpp:36` | Box mesh passed where the triangle mesh belongs | `GetTriangleShapeHalfEdgeMesh()` |
| 4 *(new)* | `collision_system.cppm:142-155` | The six "previous/current" buffer pointers are read before they are set | Initialise previous to the `One` buffers and current to the `Two` buffers |
| 5 *(new)* | `CollisionSystem::CreateContacts` | Nothing is cleared at the end of a step, so step 2 trips "should be empty" and "already colliding" asserts | Enable only the cleanup lines already in the commented block (below) |
| 6 *(new)* | `narrow_phase_data_batch.cppm:55`, `types/contact_point.cpp:22` | Asserts that a normal's squared length is exactly `1.0f`; rounding breaks that for most directions | `glm::abs(glm::length2(n) - 1.0f) < 1.0e-4f` |
| 7 *(new)* | `CollisionSystem::createSnapshotContacts` | Asserts `ContactManifoldCount > 0` before setting it, so `TestCollision` traps on every hit in Debug | Check `PotentialContactManifoldsCount` instead |
| 8 *(new)* | `CollisionSystem::addLostContactPair` | Reports collider entities as the body entities. Callbacks now return these, so it would be visible | `GetBodyEntityAtIndex` for both |
| 9 *(new)* | `CollisionSystem::TestOverlap(Body &, Body &)` | Leaves its data in the simulation's own batch, which the next `Update` then processes | Use a local `NarrowPhaseInput`, like the other four functions |
| 10 *(step 2)* | `triangle_shape.cppm`, `ComputeSmoothTriangleMeshContact` | The assert requires one of the two shapes to be a triangle, but the function also runs for pairs without one | Assert that at most one is; do nothing when neither is |
| 11 *(step 2)* | `collider_component_store.cppm`, ten index checks | They compare with the number of active colliders, so a sleeping body's collider traps | Compare with the total number of colliders |

For fix 5, `CreateContacts()` runs these lines and keeps its TODO for creating the contacts:

```cpp
_previousContactPoints->clear();
_previousContactManifolds->clear();
_previousContactPairs->clear();

_previousPotentialContactManifoldsCount = _potentialContactManifolds.capacity();
_previousPotentialContactPointsCount = _potentialContactPoints.capacity();

_potentialContactManifolds.clear();
_potentialContactPoints.clear();

_narrowPhaseInput.Dispose();
```

`Dispose()` also frees the triangle shapes made for concave shapes, which pile up every step today.

**Stop rule:** if the scene in step 2 hits another trap, fix it here only if it is the same kind of mistake (an unset
value, a wrong assert, a missing clear). Anything that needs design work goes to Raj, and the scene avoids it.

**Not fixed here:** creating the contacts. Bodies still fall through the ground.

## Step 2: Record what the simulation does before the split

A "before" result can't be produced after the split, so this one recording happens now. It isn't a run of the test
suite, which waits for step 9.

Add a temporary file `tests/src/physics/physics_world_recording.cpp` with one test case that builds the scene, runs 120
steps of 1/60 s, and writes every body's position, rotation and velocities, plus the number of contact pairs, per step
to the file named by the environment variable `VULKYRIE_RECORDING`. Floats are written with `{:a}`, which is exact.

The scene, built by a helper in `tests/src/physics/support/mixed_scene.cppm` (module
`tests.physics.support.mixed_scene`) so step 8's permanent test can use it:

- a static box, with spheres, capsules and boxes starting above it and falling through it, some rotated;
- spheres and boxes that overlap from the first step;
- one pair of bodies for each of the four joint types, one pair with `CollisionEnabled = false`;
- one sphere whose radius changes at step 30;
- one body destroyed at step 60 and another created right after;
- one joint destroyed at step 90;
- one body at rest with gravity off, so it falls asleep;
- a height-field terrain with a body falling through it, so the concave path runs.

Every collider must call `SetSimulationCollider(true)`. The flag starts `false`, and without it the narrow phase skips
the pair, so the recording would prove nothing. The helper checks that the contact pair count is above zero.

Then:

1. Build `clang-all-debug` and `clang-all-release`.
2. Record the scene from the Debug build into the scratchpad, twice, and check that the two files are identical.
3. Save the `[physics]` benchmark numbers from the Release build.
4. Save the time and step count of rebuilding after touching `rigid_body.cppm`, `box_shape.cppm` and
   `hinge_joint_solver_system.cppm`.

## Step 3: Shapes stop knowing about colliders

This link keeps 21 of the 51 files in the module: the 11 shapes, the narrow-phase data (3), the 6 algorithms and
`collision_dispatch`.

- `collision/shapes/collision_shape.cppm`: remove `class Collider;`, `_colliders`, `AddCollider`, `RemoveCollider` and
  `NotifyCollidersOfShapeChange()`. Add `u32 _sizeRevision = 0`, a public `GetSizeRevision()`, and a protected
  `markSizeChanged()` that increments it.
- The setters in the sphere, capsule (two), box, convex mesh and concave shapes call `markSizeChanged()`.
- `components/collider_component_store`: replace `_collisionShapeChangedSizeFlags` with `std::vector<u32>
  _shapeSizeRevisions`, filled from the shape in `AddComponent`.
  - `HasCollisionShapeChangedSize[AtIndex]` compares the stored number with the shape's.
  - `SetCollisionShapeChangedSize[AtIndex]` becomes `AcknowledgeCollisionShapeSize[AtIndex]`, which stores the shape's
    current number.
  - `AddComponent` asserts that the shape isn't null.
  - Update `swapComponents` and `removeLastComponentAndEntity` for the new vector.
- `broad_phase_system.cpp` acknowledges the size where it cleared the flag.
- Remove `Collider::SetHasColliderShapeChanged`, and the `AddCollider`/`RemoveCollider` calls on shapes in `body.cpp`
  and `rigid_body.cpp`.

## Step 4: Shapes and the world stop needing `PhysicsContext`

- `shape_half_edge_meshes` exports `HalfEdgeMesh CreateBoxHalfEdgeMesh()` and `HalfEdgeMesh CreateTriangleHalfEdgeMesh()`,
  using the bodies of `PhysicsContext::initBoxShapeHalfEdgeMesh` and `initTriangleShapeHalfEdgeMesh`, including their
  comments and asserts.
- `PhysicsContext` fills its two meshes from them. Its public functions don't change.
- `BoxShape(const glm::vec3 &halfExtents, HalfEdgeMesh &boxHalfEdgeMesh)`, the way `TriangleShape` and
  `ConcaveMeshShape` already take theirs. `PhysicsContext::CreateBoxShape` passes its own mesh.
- `PhysicsWorld` replaces `PhysicsContext _context` with `HalfEdgeMesh _triangleHalfEdgeMesh`. It must be declared
  before `_collisionSystem`, which keeps a reference to it.

## Step 5: Stores hold only data, and the world finds objects

**`EntityObjectMap<T>`** is a vector of `{ entity, pointer }` slots indexed by `entity.GetIndex()`:

- `Set(Entity, T &)` grows the vector when needed.
- `Remove(Entity)` empties the slot.
- `Get(Entity)` asserts that the slot holds this exact entity, generation included, then returns `T &`.

The slot keeps the entity because `T` is only forward-declared where `PhysicsWorld` uses the map, so `Get` can't ask
the object. `body.cppm` imports the world's file, so the world's file can't import `body.cppm` back.

**`PhysicsWorld`** gets three maps and:

- `GetRigidBody(Entity)`, `GetCollider(Entity)`, `GetJoint(Entity)`. `GetRigidBody(size_t)` stays. The two can't be
  confused, because an integer doesn't convert to an `Entity`.
- `RegisterCollider(Entity, Collider &)` and `UnregisterCollider(Entity)`, called by `Body::AddCollider`,
  `RigidBody::AddCollider` and `Body::RemoveCollider`.
- Bodies and joints are set and removed in their create and destroy functions. Removal comes before
  `_entityManager.DestroyEntity`.

**Stores** lose their object pointers:

| Store | Remove |
|---|---|
| `body_component_store` | `BodyComponent`, `_bodies`, `GetBody`. `AddComponent(Entity, bool active)`, as `FixedJointComponentStore` has |
| `rigid_body_component_store` | `RigidBodyComponent::Body`, `_rigidBodies`, `GetRigidBody` |
| `collider_component_store` | `ColliderComponent::Collider`, `_colliders`, `GetCollider`, `GetColliderAtIndex` |
| `joint_component_store` | `JointComponent::Joint`, `_joints`, `GetJoint`, `GetJointAtIndex` |
| The four typed joint stores | `_joints`, `GetJoint`, `GetJointAtIndex`, `SetJoint`, `SetJointAtIndex`. Nothing reads them |

`RigidBodyComponentStore` also has a `_joints`. That one is the list of joint entities per body and stays.

**Callers to switch to the world:** `body.cpp` (every `GetCollider`), `rigid_body.cpp` (waking neighbours), `joint.cpp`
(`GetBodyOne`, `GetBodyTwo`, `awakeBodies`), and `physics_world.cpp` (the destructor, `DestroyRigidBody`,
`createIslands`, `updateSleepingBodies`). The destructor destroys `GetJoint(_jointStore.GetEntityAtIndex(0))` until the
store is empty.

**Also move** the two joint enums to `types/joint_types.cppm`, and `ComputeWorldSpaceInertiaTensorInverse` to
`inertia_tensor.cppm` as a `VE_INLINE` free function. The four joint solvers and `physics_world.cpp` call it.

## Step 6: Systems take what they use

Each constructor takes its stores in place of `PhysicsWorld &`. Parameter order is stores first, then the rest.

| System | Takes |
|---|---|
| Ball, fixed, hinge and slider solvers | rigid body, transform and joint stores, its own joint store, `bool &enableWarmStartup` |
| `ConstraintSolverSystem` | rigid body, transform and joint stores, the four typed joint stores, `bool &enableWarmStartup` |
| `ContactSolverSystem` | body, rigid body and collider stores, `Islands &`, `f32 &restitutionVelocityThreshold` |
| `DynamicsSystem` | collider, rigid body and transform stores, `bool &enableGravity`, `glm::vec3 &gravity` |
| `OverlappingPairs` | collider store, `CollisionDispatch &` |
| `BroadPhaseSystem` | collider and transform stores, `OverlappingPairs &` |
| `CollisionSystem` | body, rigid body, collider and transform stores, `const PhysicsWorldSettings &`, triangle `HalfEdgeMesh &` |

`BroadPhaseSystem` drops its unused rigid body store. `OverlappingPairs` drops its unused body and rigid body stores.

**`BroadPhaseSystem`**

- `AddCollider`, `RemoveCollider` and `AddMovedCollider` take an `Entity`.
- `AddMovedCollider` marks the collider's pairs itself, with the loop from
  `CollisionSystem::NotifyOverlappingPairsToTestOverlap`. That function is removed.
- The tree stores `entity.GetID()` through its existing `AddObject(aabb, size_t)`. It stores a `Collider *` today, which
  nothing reads.

**`CollisionSystem`**

- Every `Body &` and `Collider &` parameter becomes an `Entity`.
- `ReportContactsAndTriggers(EventListener *listener)` gets the listener from `PhysicsWorld::Update`.
- The convex checks in `updateOverlappingPairs` use `GetCollisionShapeAtIndex(i).IsConvex()`.
- Settings are read through the stored reference, so changes made through the world still apply.

**`OverlappingPairs`** loses `friend class CollisionSystem`, which can't work across modules. It gains
`GetConvexPairs()` and `GetConcavePairs()` (const and non-const, as `std::span`), and `GetConvexPair(u64 pairID)` and
`GetConcavePair(u64 pairID)`, which assert that the pair exists. The 21 private uses in `collision_system.cpp` switch
to these.

**`PhysicsWorld`'s own API keeps `Body &`.** The four `TestOverlap` and `TestCollision` functions that take a `Body &`
are now defined in `physics_world.cpp`, because calling `body.GetEntity()` needs the full `Body`, and
`physics_world.cppm` can't import `body.cppm`.

## Step 7: Callbacks return entities

In `types/collision_callback.cppm`, `ContactPair` replaces its four object getters with `GetBodyOneEntity()`,
`GetBodyTwoEntity()`, `GetColliderOneEntity()` and `GetColliderTwoEntity()`. `ContactPair` and `Data` lose their
`PhysicsWorld &` parameter, and the forward declarations of `PhysicsWorld`, `Collider` and `Body` go. The doc comments
say how to get the object:

```cpp
void OnCollision(const CollisionCallback::Data &data) override {
    RigidBody &body = mWorld.GetRigidBody(data.GetContactPair(0).GetBodyOneEntity());
}
```

## Step 8: Give the 42 files their own modules

Steps 3 to 7 are done while everything is still one module, so the build works after each of them. This step only
changes module lines and imports.

1. **Check that nothing still points upwards.** Outside the nine files and `physics_context`, no physics file may name
   `PhysicsWorld`, `Body`, `RigidBody`, `Collider` or `Joint` as a type.
2. **Interfaces.** `export module vulkyrie.physics.world:<path>;` becomes `export module vulkyrie.physics.<path>;`.
3. **Imports.** `import :<path>;` becomes `import vulkyrie.physics.<path>;` everywhere, except for the nine.
4. **Sources.** 39 of the 48 `.cpp` files change `module vulkyrie.physics.world;` to their own module. The nine's keep
   it.
5. **Missing imports.** Files in one module see each other's imports for free; separate modules don't. Add the imports
   in the table below.
6. **Unused imports.** Remove those that only existed for the shared module. `body.cppm`, `rigid_body.cppm` and
   `box_shape.cppm` have most of them. Without this, the split gains little for those files.
7. **`gjk_algorithm` and `sat_algorithm`** (interface and source) import `vulkyrie.physics.world` today. They switch to
   `narrow_phase_data_batch`, `narrow_phase_data` and the shapes they use. If they were left alone, everything would
   still build, but every edit to the world would recompile both of them and the three algorithms that use them.
8. **`physics/world.cppm`** re-exports the nine only. Its top comment says why they share a module.
9. **`engine/physics.cppm`** lists the 42 files and the 4 new modules, sorted: 72 lines.
10. **`narrow_phase_benchmarks.cpp`** imports the shapes, algorithms, batch and context it uses instead of the world.

### Imports to add

Paths are below `vulkyrie.physics.`. The script that produced this reads names only, so the compiler has the last word.

| File | Add |
|---|---|
| All joint interfaces in `constraint/`, `joint_component_store` (both files), `constraint/joint.cpp`, the four joint solver sources | `types.joint_types` |
| The four joint solver sources | `inertia_tensor`, `components.rigid_body_component_store` |
| `physics_context.cppm` | `world`, `collision.shapes.box_shape`, `collision.shapes.shape_half_edge_meshes` |
| `physics_context.cpp` | `world` and the seven shapes it creates |
| `physics_world.cppm` | `components.entity_object_map`, `types.half_edge_mesh` |
| `physics_world.cpp` | `inertia_tensor`, `types.joint_types`, `collision.shapes.shape_half_edge_meshes`, the component stores it uses |
| `broad_phase_system.cppm` | `types.overlapping_pairs` |
| `collision_system.cppm` | `physics_world_settings` |
| `collision_system.cpp` | the six narrow-phase algorithms, `narrow_phase_data_batch`, `types.narrow_phase_data`, `types.narrow_phase_input`, `types.overlapping_pairs`, `types.collision_callback`, `types.event_listener`, and the collision, convex, concave and triangle shapes |
| `overlapping_pairs.cpp` | `collision.shapes.collision_shape`, `types.collision_dispatch` |
| The narrow-phase algorithm sources | `narrow_phase_data_batch`, `types.narrow_phase_data`, and the shapes each one casts to |
| `body.cpp`, `rigid_body.cpp`, `collider.cpp` | `collision.shapes.collision_shape`, `components.collider_component_store`; `rigid_body.cpp` also `components.rigid_body_component_store`, `types.overlapping_pairs` |
| Joint sources in `constraint/` | the stores they read; `ball_and_socket_joint.cpp` also its solver system |
| Shape sources | the shape they derive from |

### Compiler traps

- A leftover `class X;` for a class in another module declares a different, empty `X`. The errors that follow
  ("incomplete type", "ambiguous") don't mention modules.
- GCC 16 crashes when a plain file is the first to use a defaulted `operator==` from a module. The fix is
  `static_assert(T{} == T{});` after the type, as in `engine/rhi/resource_types.cppm`. More modules could expose more
  such types.
- Include no glm header in any new module. Use `import glm;`.
- A member function that isn't marked `VE_INLINE` isn't inlined into other files. New one-line getters on hot paths need
  it: `EntityObjectMap::Get`, `GetSizeRevision`, and the `OverlappingPairs` getters.

### Tests and benchmarks

| File | Change |
|---|---|
| `box_shape_tests`, `sat_algorithm_tests`, `sphere_vs_...` and `capsule_vs_convex_polyhedron_algorithm_tests`, `narrow_phase_benchmarks` | 97 `BoxShape` constructions take `context.GetBoxShapeHalfEdgeMesh()` |
| `body_component_store_tests` | `AddComponent(e, active)`; drop the helper and the three `GetBody` cases |
| `rigid_body_component_store_tests` | The helper loses its pointer parameter; drop the pointer cases and checks |
| `collider_component_store_tests` | The helper uses a real `SphereShape`; drop the `GetCollider` case; the two "changed size" cases resize a real sphere |
| New `components/entity_object_map_tests.cpp` | Set, get, remove, growing, and an index reused by a newer entity |
| New `physics_world_tests.cpp` | Finding bodies, colliders and joints by entity, including after others are destroyed; callbacks return the right body and collider entities, for `TestCollision` and for the event listener; a resized shape is picked up on the next step; the mixed scene ends where the recording says, within 1e-4 |

The dropped cases tested pointers the stores no longer hold. The first group in `physics_world_tests.cpp` covers the
same promise at the world.

### Documents

- `CLAUDE.md`: what `vulkyrie.physics.world` holds; in the physics section, that stores hold no object pointers and the
  world finds objects by entity.
- `docs/architecture.md`: the cluster table (51 becomes the nine names).
- `physics-performance-parallelism-architecture.md`: the line saying stores keep raw pointers.
- `cpp-modules-migration-plan.md`, Open risks: "the whole physics step is broken" shrinks to the `CreateContacts()` TODO.

## Step 9: Verify everything at once

The test suite runs only here, after all the steps. Builds run one after another, because each already uses every core.

**1. Structure.** Each command should print nothing:

```bash
# The umbrella lists exactly the public physics modules.
comm -3 <(grep -rhoP '^export module \K[^:;]+(?=;)' engine/physics | sort) \
        <(grep -oP '^export import \K[^;]+' engine/physics.cppm | sort)

# No object types left in the lower layers' forward declarations or friends.
grep -rnE '^\s*(friend )?class (PhysicsWorld|PhysicsContext|Body|RigidBody|Collider|\w*Joint|CollisionSystem|BoxShape);' engine/physics \
  --include='*.cppm' | grep -vE 'engine/physics/(physics_world|body/|collision/collider|constraint/)'
```

**2. Builds.** `clang-all-debug`, `gcc-all-debug`, `clang-all-release`, all with no warnings. GCC matters because
its module bugs differ from Clang's.

**3. Same simulation.** Record the scene again from the `clang-all-debug` build and `diff` it with step 2's file. They
must be identical: nothing here changes a calculation or the order of one, and the build uses no fast-math flags. A
difference means the split changed behaviour. Then delete `physics_world_recording.cpp`.

**4. Tests.** The whole suite on both compilers. The two test binaries can run at the same time:
`build/clang-all-debug/tests/tests` and `build/gcc-all-debug/tests/tests`. The last recorded result is 965 cases passing.
The new total is that, minus the dropped cases, plus the new ones.

**5. Benchmarks.** `[physics]` in Release, with nothing else running, against step 2's numbers. A row more than 5% slower
is probably a function that needs `VE_INLINE`.

**6. Rebuild times.** Touch the same three files as in step 2 and put before and after in this plan. If `box_shape.cppm`
still recompiles most of physics, an unused import was left behind.

**7. Style.** `/format-check`.

**8. Programs.** Start `editor` and `sandbox` once each. Neither uses physics, so this only checks that they link and
run.

## Results

All steps are done.

| Edit | Physics `.cpp` recompiled before | After | Rebuild before | After |
|---|---|---|---|---|
| `body/rigid_body.cppm` | 50 | 10 | 8.4 s | 7.3 s |
| `collision/shapes/box_shape.cppm` | 50 | 2 | 8.4 s | 7.1 s |
| `systems/hinge_joint_solver_system.cppm` | 50 | 12 | 8.4 s | 7.7 s |
| `components/rigid_body_component_store.cppm` | not measured | 19 | not measured | 8.5 s |
| `collision/shapes/collision_shape.cppm` | not measured | 37 | not measured | 8.8 s |

Times are for a whole `clang-all-debug` build. They barely move because every test file imports the `vulkyrie` umbrella
and recompiles either way.

- **Simulation:** the 120-step recording is bit-identical to the one from before the split, on Clang Debug, Clang
  Release and GCC Debug.
- **Tests:** 970 cases pass on Clang Debug and GCC Debug, and 974 on Clang Release.
- **Benchmarks:** within 5% of the numbers from before the split. The tree query measured about 3% slower over six
  runs, with identical machine code for the tree.
- **Style:** the changed engine files follow `.clang-format`. `clang-tidy` with the repo's config runs only 2 checks,
  because `#` lines inside the `Checks: >` block of `.clang-tidy` are read as part of the list. Its bug and performance
  checks were passed on the command line instead.
- **Programs:** `editor` and `sandbox` start.

## Left alone, for Raj to decide later

- **`CreateContacts()`** still creates no contacts, so nothing collides visibly.
- **New colliders don't collide by default.** `RigidBody::AddCollider` marks the body as having simulation colliders,
  but the collider's own flag starts `false`, so its pairs are skipped until `SetSimulationCollider(true)`. A store test
  expects `false`, so it may be deliberate.
- **`OverlapCallback::Data` has no getters**, so an overlap callback can't tell what overlapped.
- **`TestOverlap(Body &, Body &)` returns nothing**, so its answer is lost.
