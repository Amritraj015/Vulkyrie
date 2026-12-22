# Phase 8: Scene, world and physics

**Goal:** entities with components, saved to files, simulated by your physics engine and drawn by the renderer, with no
way for the three to disagree.

**You'll see:** a sandbox scene of models falling, colliding and coming to rest. It's loaded from a file.

**Needs first:** phase 7.

**Bug fixed:** [13](../known-bugs.md#13-entities-can-be-destroyed-twice).

The design and its reasons are in [scene-and-physics.md](../scene-and-physics.md). Read it first.

## Files

| Action | Files |
|---|---|
| Add | `engine/ecs/component_pool.cppm`, `engine/physics/types/physics_entity.cppm`, `engine/scene/` (`scene`, `scene_components`, `transform`, `component_registry`, `scene_serializer`), `engine/world/` (`world`, `physics_bridge`, `frame_extraction`, `collision_event`), `engine/application/camera_controller.cppm` |
| Change | `engine/ecs/{entity,entity_manager}.*`, every file in `engine/physics/` and its tests that names `Entity`, `engine/scene/CMakeLists.txt`, `engine/application/`, `examples/sandbox/`, `docs/architecture.md`, `engine/vulkyrie.cppm` |
| Delete | `engine/scene/camera.cppm` (its input half becomes `CameraController`, its maths `CameraComponent`) |

## Steps

### 1. Separate the id types

Do this first and alone, so the diff is mechanical and easy to check.

1. Record the physics test results.
2. Turn `Entity` into `BasicEntity<TTag>`, with a default value of "none". It has no default constructor today, and
   components need one. Move the hash specialisation with it. `EntityManager` becomes `BasicEntityManager<TTag>`.
3. Add `PhysicsEntity` and use it throughout `engine/physics/`: 59 engine files, 14 test files and 1 benchmark.
4. Run the tests. `"PhysicsWorld - The mixed scene ends at the recorded positions"`
   (`tests/src/physics/physics_world_tests.cpp`) must pass **unchanged**. A rename can't change a simulation, so any
   difference is a mistake.
5. Compare the physics benchmarks. They should be equal.

### 2. Fix the double destroy

Fix [bug 13](../known-bugs.md#13-entities-can-be-destroyed-twice). It affects both id types. Also decide what happens
when a 16-bit generation runs out: retire the index, as `HandlePool` does.

### 3. `ComponentPool<T>`

As [scene-and-physics.md](../scene-and-physics.md#components) describes. `Scene` keeps the pools in a vector indexed by
component type id, behind a small interface (`Remove(entity)`, `Clone()`, `ClearChanges()`), so it can destroy an entity
without knowing the types.

Type ids are given out at first use and never saved; files use the registered name.

### 4. `Scene` and transforms

- `DestroyEntity` destroys children first, then removes the entity from every pool: O(pools) each. **It's allowed inside
  `Each`**, and takes effect when the loop ends.
- `UpdateWorldTransforms`: sort changed entities by depth in the tree, skip those below another changed entity, and walk
  each subtree. Don't use recursion; a deep hierarchy would overflow the stack.
- `Clone` copies pools as whole blocks. Entity ids are identical in the copy.

### 5. Components and the registry

- The eight components in [api-design.md](../api-design.md#scene), each with a `Describe`.
- `Describe` visitors: write JSON, read JSON, count fields. Phase 10 adds the inspector.
- Registering two components with one name is an assert.

### 6. Save and load

As [scene-and-physics.md](../scene-and-physics.md#saving) describes. Load into a new `Scene` and return it only if
everything worked; a failed load must not leave half a scene.

### 7. The bridge

Build it in this order, with the randomised test growing alongside:

1. Create and destroy bodies.
2. Static bodies follow the scene.
3. Dynamic bodies move the scene.
4. Changed components and scale.
5. Kinematic bodies.
6. Teleport, forces, velocity.
7. Collision events.
8. The Debug check.

- **`PhysicsContext` owns collision shapes, and they must outlive their colliders.** The bridge destroys the collider
  first, then the shape. `World` owns one `PhysicsContext`, so nothing is shared between the edit and play worlds.
- `RigidBody::SetTransform` wakes a sleeping body. That's right for a teleport, and it's why the bridge must not call it
  for bodies that haven't moved.
- Box, sphere and capsule only. `BoxShape` takes half extents. Convex and concave mesh shapes exist in `PhysicsContext`,
  but creating them is incomplete.
- **Destroying many bodies is slow today:** `PhysicsWorld::DestroyRigidBody` searches the whole body list each time, so
  stopping a world of 10,000 bodies does about 50 million comparisons. Store each body's position in the list, and
  remove by moving the last one into the gap. That changes the order of `GetRigidBody(index)`; check that nothing
  depends on it.

### 8. The world

- Fixed steps, interpolation and extraction as described.
- **Extraction** walks `MeshComponent`, asks `RenderAssetCache` for the model's parts, and writes one `MeshInstance` per
  part. One transform per part: the entity's matrix times the part's.
- `ObjectID` is an index into a table built during extraction, because an `Entity` has 64 bits and the picking
  texture 32. Keep the tables of the last three frames, since a pick result arrives late; `PickResult` says which frame
  it belongs to.
- `ViewInfo` comes from the camera's world matrix, inverted, without scale.
- Extraction uses `ParallelFor` above 1,000 meshes.

### 9. Connect the application

- `Application` owns `AssetServer` and `RenderAssetCache` and updates them each frame.
- `CameraController` moves an entity with a `CameraComponent`. It has the settings today's `Camera` has. Clamp the look
  angle just below straight up and straight down.

### 10. The sandbox scene

Load `scenes/falling.vscene`: a floor, 200 crates and spheres, the backpack, a sun and a camera. Keys: drop another,
reset, pause.

## Common mistakes

| Mistake | Result |
|---|---|
| Reading awake bodies only after the step | Bodies that fall asleep stop slightly out of place |
| Setting a dynamic body's transform directly | Overwritten one step later |
| Interpolating the scene instead of the snapshot | Gameplay reads positions that never existed |
| Changing the world in a collision callback | Crash inside the solver |
| Passing the frame time to `PhysicsWorld::Update` | Different results on different machines |
| Keeping a component reference across `Add` | Points at another entity's component |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Component access | O(1), one array read | No | A generation check |
| World matrices | O(changed subtrees) | No | None |
| Bridge before the steps | O(changed) | When a body is created | None |
| Bridge after a step | O(awake) | No | None |
| Debug check | 64 bodies | No | Constant |
| Extraction | O(mesh parts) | No, after warm-up | Unoptimised loop |

## Tests

| File | Covers |
|---|---|
| `tests/src/ecs/entity_tests.cpp`, `entity_manager_tests.cpp` | Bug 13; default is none; retirement; `static_assert` that the two ids don't convert |
| `tests/src/ecs/component_pool_tests.cpp` | Add, remove, move into the gap, stale entity, change lists, `Each` with several types |
| `tests/src/scene/transform_tests.cpp` | Parents, scale, skew, cycles, keep world transform, deep chains, random against brute force |
| `tests/src/scene/scene_tests.cpp` | Destroy with children, destroy inside a loop, clone independence |
| `tests/src/scene/scene_serializer_tests.cpp` | Round trip, identical second save, missing and unknown fields, damaged JSON, missing parent, a cycle in the file |
| `tests/src/world/physics_bridge_tests.cpp` | Each step above; a body that falls asleep mid-step; scale; removal and adding in one frame; body type changed |
| `tests/src/world/physics_bridge_random_tests.cpp` `[random]` | 10,000 random actions |
| `tests/src/world/world_tests.cpp` | Same result at 30, 60 and 144 frames per second; steps capped; interpolation; pausing; collision events; extraction |
| `tests/src/application/camera_controller_tests.cpp` | Movement, look limits |
| `benchmarks/src/world/bridge_benchmarks.cpp` | 1,000 awake of 10,000; destroying 10,000 bodies |
| Golden image | `falling_scene.png` after 120 fixed steps |

## Done when

- [ ] The recorded physics test passes unchanged
- [ ] The random test passes with the full check after every action
- [ ] Passing an `Entity` to a physics function doesn't compile
- [ ] `engine/renderer/` contains no import from `ecs`, `scene`, `physics` or `world`, and CMake would reject one
- [ ] The sandbox scene loads from a file, runs, and rests without jitter
