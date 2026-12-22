# Scene and physics

How entities, transforms and components work, and how the scene and the physics engine stay in step. Built in [phase
8](phases/08-scene-world-physics.md).

- [Two kinds of id](#two-kinds-of-id)
- [Components](#components)
- [Transforms](#transforms)
- [Who owns a position](#who-owns-a-position)
- [The bridge](#the-bridge)
- [One world update](#one-world-update)
- [Smooth motion](#smooth-motion)
- [Play and Stop](#play-and-stop)
- [Saving](#saving)

## Two kinds of id

```cpp
// engine/ecs/entity.cppm
template <typename TTag> class BasicEntity final { /* 48-bit index, 16-bit generation; default is "none" */ };
using Entity = BasicEntity<struct SceneEntityTag>;

// engine/physics/types/physics_entity.cppm
using PhysicsEntity = BasicEntity<struct PhysicsEntityTag>;
```

**Passing one where the other is expected doesn't compile.** That removes the usual danger of having two ids.

**Why not share one id?** Because one scene entity isn't one physics object:

| Case | Scene entities | Physics objects |
|---|---|---|
| A crate | 1 | 2: a body and a collider |
| A lamp | 1 | 0 |
| A car with six colliders | 1 | 7 |
| The same scene open for editing and playing | 1 | One set in each `PhysicsWorld` |

`PhysicsWorld` already gives bodies, colliders and joints separate ids
(`PhysicsWorld::GetRigidBody/GetCollider/GetJoint`). Sharing ids would force the scene to create an entity for every
collider, and would tie each scene to a single physics world, which Play needs two of. It would also make physics
unusable without a scene, and its tests run without one.

**Why it isn't error-prone:** one class translates, `PhysicsBridge`. No other code may hold both kinds. The rest of the
engine and every game uses `Entity`.

**Cost:** each lookup is one array read in either direction.

## Components

`ComponentPool<T>` (`engine/ecs/component_pool.cppm`, new) stores one type:

- `mDense`: the components, packed.
- `mEntities`: who owns each one, same order.
- `mSparse`: entity index → position in `mDense`.

Add, remove and look up are O(1); removing moves the last element into the gap. Looping reads packed memory. It's an
array lookup, where the physics stores use a hash map.

**Pointers and references to components are valid only until the next `Add` or `Remove` of that type.** Debug builds
count structural changes and assert inside `Each` if one happens during a loop.

**Change lists.** Each pool records entities that were added, edited (through `Edit`) and removed. `World::Update`
passes them to the bridge, then clears them. An entity appears once however often it's edited: a per-slot flag makes
recording O(1).

**Changing a component without `Edit` isn't possible:** `Get` returns `const`. That's the rule that keeps everything in
step.

## Transforms

`LocalTransform` (position, rotation, scale) is relative to the parent and is what's saved. The world matrix is
computed.

- `HierarchyComponent` holds parent, first child, and next and previous sibling, so re-parenting is O(1) plus the
  subtree.
- Changing a transform puts the entity in a list, once. `UpdateWorldTransforms` walks only the subtrees below changed
  entities, parents first. **A scene where nothing moves costs nothing.**
- World transforms are matrices, because a rotated child of a stretched parent is skewed, and position + rotation +
  scale can't express that.
- `SetParent` rejects making an entity its own ancestor.
- `KeepWorldTransform::Yes` recomputes the local transform. If the new parent is skewed, the result is the closest
  position, rotation and scale, with a warning.

## Who owns a position

**Exactly one side owns each entity's position at any moment.**

| Entity | Owner | The other side |
|---|---|---|
| No body | Scene | — |
| Static body | Scene | The bridge moves the body when the transform changes |
| Kinematic body (moved by code, pushes others) | Scene | The bridge gives the body a velocity that reaches the new pose during the next step, so it pushes things instead of jumping into them |
| Dynamic body | **Physics** | The bridge writes the pose to the scene after each step |

**Setting the transform of a dynamic body** through `SetLocalTransform` would be overwritten one step later, which is
the classic hard-to-find bug. So while a world is simulating:

- In Debug it asserts, and the message names `World::Teleport` and `World::AddForce`.
- In Release it's treated as a teleport.

**Dynamic bodies and parents.** Physics poses are in world space. The bridge converts to local space with the inverse of
the parent's world matrix. A dynamic body under another dynamic body is allowed but usually a mistake; use a joint.

**Scale.** `PhysicsWorld` has no scale. The world scale is applied to the collider's size when it's created, and
changing it rebuilds the collider. Boxes take three factors; spheres and capsules take the largest. Skew is ignored,
with a warning.

## The bridge

`engine/world/physics_bridge.cppm` (new). The only code that touches both `Scene` and `PhysicsWorld`.

```cpp
class PhysicsBridge final {
    struct BodyLink final {              // per scene entity with a body
        PhysicsEntity Body;
        Pose Previous;                   // last two physics poses, for smoothing
        Pose Current;
    };
    ComponentPool<BodyLink> mLinks;      // scene → physics
    std::vector<Entity> mSceneByPhysics; // physics index → scene
    std::vector<PhysicsEntity> mAwake;   // reused every step
    ...
};
```

**Before the steps — scene to physics:**

1. Removed bodies and destroyed entities: destroy the body and its shapes.
2. Added bodies: create the body, then its colliders, then set mass from the component or from the colliders' volume.
3. Edited body or collider components: apply the change. If the collider's shape changed, replace the collider.
4. Moved static and kinematic entities: update the body.
5. Teleports: set the pose, clear velocities, and set `Previous = Current` so drawing doesn't smear across the jump.

Removals run before additions, so an entity that loses and gains a body in one frame ends up right.

**Around each step — physics to scene:**

1. Copy the list of awake bodies.
2. `PhysicsWorld::Update(step)`.
3. For each body in the **copied** list that's dynamic: `Previous = Current`, read `Current`, write it to the scene.

**Why the list is copied first.** `PhysicsWorld::Update` ends by putting resting bodies to sleep, which removes them
from the active range. Reading that range after the step would miss the last movement of every body that just fell
asleep, leaving it slightly out of place for good.

Bodies woken during a step weren't in the list; they moved at most once, and step 1 of the next step picks them up.
After the last step of a frame, the bridge also reads bodies that are awake but weren't in the copy.

**Collision events.** The bridge implements `EventListener`, translates each pair to `Entity`, and stores them.
`World::GetCollisionEvents` returns them after `Update`. Game code never runs inside the physics step, so it can't
change the world while it's being solved. If an entity was destroyed since, its events are dropped.

**Debug check.** After each update in Debug builds: every entity with a `RigidBodyComponent` has exactly one live body,
every body maps back to its entity, and dynamic poses match. The full check is O(bodies), so it runs on 64 bodies per
frame in turn. The randomised test checks all of them after every action.

## One world update

```
World::Update(deltaTime)
  bridge: apply scene changes to physics
  accumulator += deltaTime
  repeat while accumulator ≥ step, at most MaxStepsPerFrame times:
      bridge: remember poses → PhysicsWorld::Update(step) → bridge: read poses
      accumulator −= step
  if steps ran out: drop the rest of the time
  scene: update changed world matrices
  clear change lists
```

- **Steps are always the same length,** so results don't depend on frame rate. The physics engine's settings are tuned
  per step, and the recorded test uses a fixed one.
- **Time is dropped when the machine can't keep up.** Otherwise each slow frame asks for more steps, which makes the
  next one slower. The simulation runs slower than real time instead of freezing.

## Smooth motion

The screen and the physics steps don't line up, so drawing the latest pose judders. `World::Extract` draws a blend:

```cpp
const f32 alpha = mAccumulator / mSettings.FixedTimestep;     // 0 to 1
const Pose drawn = Interpolate(link.Previous, link.Current, alpha);
```

- **Only the snapshot is blended.** The scene keeps the real pose, so gameplay reads exact values.
- Children of a moving body follow the blended pose: the same correction is applied to their world matrices.
- It shows the world up to one step (16.7 ms) late. That's the usual price; predicting ahead instead visibly overshoots
  at collisions.
- Sleeping bodies have `Previous == Current` and skip the work.

## Play and Stop

- **Edit mode** is a `World` with `SimulatePhysics = false`. It has no bodies at all.
- **Play** clones the scene and creates a second `World` that simulates. Both share `RenderAssetCache`, so nothing is
  uploaded again.
- **Stop** deletes that world. The edited scene was never touched, so it's restored exactly, with no code to undo what
  the game did.
- Entity ids are the same in the clone, so the editor's selection carries over.
- Closing the program, or a crash in game code, can't damage the scene being edited.

## Saving

Scenes are JSON (`.vscene`), so they merge in git and can be read in a review.

```json
{
  "version": 1,
  "entities": [
    {
      "id": 1,
      "name": "Crate",
      "parent": 0,
      "transform": { "position": [0, 5, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] },
      "components": {
        "Mesh": { "model": "9f3a61c2d47b0e58" },
        "RigidBody": { "type": "Dynamic", "mass": 2.0 },
        "BoxCollider": { "halfExtents": [0.5, 0.5, 0.5] }
      }
    }
  ]
}
```

- Ids in the file are numbered 1 to N in hierarchy order and exist only there. Saving an unchanged scene gives an
  identical file.
- Rotation is stored x, y, z, w.
- **Unknown components and fields are kept and written back,** with a warning. Opening a scene in a build that lacks a
  game's component doesn't delete its data.
- Missing fields get their default, so adding a field needs no version change.
- Saving writes a temporary file and renames it.
- JSON is parsed without exceptions (`nlohmann::json::parse` with `allow_exceptions = false`); errors return a
  `StatusCode` and log the position.
