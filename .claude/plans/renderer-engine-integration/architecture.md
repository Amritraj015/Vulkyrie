# Architecture

How the finished system is divided, who owns what, and what happens in one frame. The public functions are in
[api-design.md](api-design.md). Terms are explained in [glossary.md](glossary.md).

- [Libraries](#libraries)
- [Ownership](#ownership)
- [Inside the renderer](#inside-the-renderer)
- [One frame](#one-frame)
- [The frame budget](#the-frame-budget)
- [How an object reaches the screen](#how-an-object-reaches-the-screen)
- [Lifetimes on the GPU](#lifetimes-on-the-gpu)
- [Threads](#threads)
- [Errors](#errors)
- [Conventions](#conventions)
- [Rules](#rules)
- [Where later features attach](#where-later-features-attach)

## Libraries

Five are new: `assets`, `asset_import`, `shader_compiler`, `world`, `ui`. One is removed: `open_gl`.

| Library | Holds | PUBLIC deps | PRIVATE deps | Third-party | Phase |
|---|---|---|---|---|---|
| `rhi` | Formats, descriptors, barriers, the `RendererBackend` concept | Core | — | — | 1 |
| `renderer` | `Renderer`, `RendererImpl<B>`, `Device<B>`, frame graph, passes, the objects of every scene, `FramePacket` | Memory, Jobs, RHI | — | — | 1–6, 9, 10 |
| `vulkan` | The Vulkan backend and `CreateVulkanRenderer` | RHI, Renderer | Memory | volk, VMA, GLFW | 1–4 |
| `shader_compiler` | Slang source → `ShaderBlob`, for hot reload | RHI | — | Slang | 7 |
| `ui` | ImGui context, window input, `UIDrawData` output | Platform, Renderer | — | ImGui, GLFW | 5 |
| `assets` | Asset ids, file formats, background loading | Jobs | Memory | zstd | 7 |
| `asset_import` | OBJ/glTF/images, and parts of large scenes → engine files | Assets | Jobs; Scene from phase 12 | assimp, meshoptimizer, mikktspace, basisu, stb, nlohmann-json | 7, 12 |
| `ecs` | Entity ids, `ComponentPool<T>` | Core | — | — | 8 |
| `scene` | Entities, transforms, components, save and load | ECS, Assets | — | nlohmann-json | 8, 12 |
| `world` | A running scene: `PhysicsWorld`, `PhysicsBridge`, `RenderAssetCache`, frame extraction, `WorldStreamer` | Scene, Physics, Renderer | Jobs | — | 7, 8, 12 |
| `application` | `Engine` with the frame loop, `Application`, layers, `CameraController` | World, UI, Renderer, Platform | Vulkan, RHI | — | 1, 5, 8 |

```mermaid
graph BT
    renderer --> rhi
    renderer --> jobs
    vulkan --> renderer
    assets --> jobs
    asset_import --> assets
    asset_import --> scene
    shader_compiler --> rhi
    scene --> ecs
    scene --> assets
    physics --> ecs
    world --> scene
    world --> physics
    world --> renderer
    ui --> platform
    ui --> renderer
    application --> world
    application --> ui
    application --> vulkan
```

**What the arrows guarantee.** CMake refuses an import from a library that isn't linked, so these hold without review:

- `renderer` can't see entities, asset files or physics.
- `scene` can't see the GPU or the physics engine. It loads and saves in a tool that has no window.
- `physics` can't see the scene.
- A game that doesn't link `asset_import` or `shader_compiler` contains neither. Only the editor and `vulky-cli` link
  them.

## Ownership

**The scene owns descriptions. Each subsystem owns the runtime copy it builds from them.** A runtime copy can always be
deleted and rebuilt from the scene. The scene is never rebuilt from a runtime copy.

| Description (saved to disk) | Runtime copy (never saved) | Who builds it |
|---|---|---|
| `RigidBodyComponent`, collider components | A body and colliders in `PhysicsWorld` | `PhysicsBridge` |
| `MeshComponent` (an asset reference) | `MeshHandle`, `MaterialHandle`, `TextureHandle` | `RenderAssetCache` |
| `MeshComponent` and the world matrix | One `InstanceHandle` per part of the model: the object as the GPU knows it | `World` |
| `LocalTransform` | World matrix | `Scene::UpdateWorldTransforms` |
| `.slang` source | Shader modules and pipelines | `ShaderModuleCache`, `PipelineCache` |

One value flows back: the position of a moving body. The bridge writes it to the scene once per physics step.
[scene-and-physics.md](scene-and-physics.md#who-owns-a-position) has the exact rule.

```
Engine                       runs one application
 ├─ Platform                 the window; outlives the renderer
 ├─ Renderer                 the GPU
 ├─ AssetServer              files → decoded assets
 ├─ RenderAssetCache         decoded assets → GPU handles; shared by every World
 ├─ UIContext                ImGui
 └─ Application              your game, or the editor
     └─ LayerStack
         └─ your layer
             └─ World        one running scene; the editor has an edit World and, while playing, a play World
                 ├─ Scene
                 └─ PhysicsBridge ─ PhysicsWorld
```

**The engine destroys these from the bottom up:** the layers, the application, then its own parts, and the window last.
So a `World` can still reach the renderer when it is destroyed, whether a layer or the application itself holds it.

`RenderAssetCache` belongs to the engine, not to `World`. Pressing Play creates a second `World` from a copy of the
scene, and both must share the same GPU meshes or Play would upload everything again.

## Inside the renderer

```
RendererImpl<B>          the frame loop, the frame index, the swapchain, the handle tables
  FrameGraph<B>          culling, barriers, transient textures
  Passes                 choose objects → depth → lights → lighting → tonemap → UI, each a function that adds passes
  InstanceTable          every object of every scene: a CPU copy, and a list of what changed
  Device<B>              shader, pipeline and transient caches; deletion queue; uploads; bindless table; pass timing
    B::Context           creates and destroys GPU objects. Nothing else.
```

**Each layer calls only the one below it.** `volk.h` appears only under `engine/vulkan/`.

- `Renderer` is the only class with virtual functions. An app makes a handful of virtual calls per frame, whatever the
  scene size.
- Everything below it is a template over the backend and is checked by the `RendererBackend` concept.
- A pass is a free function template, `AddDepthPass(FrameGraph<B> &, const SceneResources &, ...)`, in
  `engine/renderer/passes/`. It returns the new handles of what it wrote, for the passes after it. Adding a feature means
  adding a pass file and one call in `RendererImpl::buildGraph`.

**Why a concept instead of virtual functions below `Renderer`.** Recording a draw is a direct call, handles are plain
values with their size checked at compile time, and a missing backend function fails the build. The costs: every
template compiles once per backend, and the concept only protects what it lists. A template that calls something the
concept doesn't require compiles until first use, so **every backend function `renderer` calls must be in the concept**,
and every template is instantiated explicitly in the backend's `*_renderer.cpp`.

## One frame

| # | Step | Where | Cost |
|---|---|---|---|
| 1 | Poll window events | `Platform::PollEvents` | |
| 2 | Finish loaded assets: hand GPU data to the renderer, publish handles. Add and remove parts of a large world | `AssetServer::Update`, `RenderAssetCache::Update`, `WorldStreamer::Update` | O(finished), capped per frame |
| 3 | Update layers: input, gameplay, editor tools | `Layer::OnUpdate` | |
| 4 | When a physics step is due: take the last one's results and start the next as a job. Then world matrices | `World::Update` | O(awake bodies + changed transforms) |
| 5 | Build the UI | `Layer::OnUI` | |
| 6 | Tell the renderer which objects were added, moved and removed. Describe the cameras and lights | `World::Extract` → `MoveInstances` and `FramePacket` | O(changed objects + lights) |
| 7 | Recreate the swapchain if the window changed | `RendererImpl::Render` | rare |
| 8 | Wait until the GPU has finished this frame slot | `Queue::WaitValue` | the only place the CPU waits for the GPU |
| 9 | Acquire the window image. On failure, return `Skipped` | `Swapchain::Acquire` | with VSync, waits until an image is free |
| 10 | Free objects this slot's old frame was using. Give up the graph's textures that no recent frame used | `DeletionQueue::BeginSlot`, `TransientPool::ResetFrame` | O(freed), and O(textures in the pool) if the last frame left one unused |
| 11 | Read last results of this slot: the GPU's times while somebody measures, picks, captures | `PassTimer`, readback buffers | never waits |
| 12 | Copy changed objects into upload memory. Sort the see-through ones | `ParallelFor`, `UploadRing` | O(changed + see-through objects), no allocation |
| 13 | Declare passes, compile the graph | `FrameGraph::Compile` | O(passes + accesses) |
| 14 | Record | `FrameGraph::Execute`, or `RecordParallel` if phase 10 finds it faster | O(passes + pipelines), never O(objects) |
| 15 | Submit, then present | `Queue::Submit`, `Swapchain::Present` | |

Steps 8–10 must stay in this order. [Lifetimes on the GPU](#lifetimes-on-the-gpu) says why.

**The renderer never reads the scene.** It reads `FramePacket` and its own tables of meshes, materials and objects.
After step 6 nothing the renderer needs can change under it, which is what lets a render thread be added later.

**Object changes are calls, not part of the packet.** `Render` can return `Skipped`, and a change that was only in that
frame's packet would be lost for good. The calls write to the renderer's own tables, so the next frame that's drawn has
them.

## The frame budget

The [target](README.md#the-speed-target) is 3.33 ms. The CPU prepares one frame while the GPU draws the one before, so
**each of them has the whole 3.33 ms.** If either takes longer, the frame rate drops to that one's speed.

These numbers are where I'd start. Nothing has been measured yet, because the code doesn't exist. Replace them with
measured ones at each [speed check](testing.md#speed-checks). Moving time from one row to another is fine; raising the
total isn't.

**GPU**, at 1920×1080 on the RX 6900 XT:

| Work | ms |
|---|---|
| Update moved objects, choose what to draw, light lists | 0.5 |
| Depth | 0.6 |
| Lighting | 0.9 |
| Tonemap, debug lines, UI | 0.2 |
| **Kept free for shadows and anti-aliasing** | 0.8 |
| Margin | 0.33 |

**CPU**, main thread, Release:

| Work | ms |
|---|---|
| Events, finished assets, parts of the world coming and going | 0.3 |
| The game's own code | 0.8 |
| Handing over physics results, world matrices | 0.3 |
| UI | 0.2 |
| `Extract` | 0.2 |
| `Render` | 0.5 |
| Margin | 1.03 |

**Triangles:** about 2 million in the depth pass at 1080p, which is one per pixel. More than that means objects are
drawn in more detail than the screen can show.

**Work that comes in lumps is the other half of the target.** One slow frame in 100 is all it allows. Each lump has one
answer:

| Lump | What keeps it out of the frame |
|---|---|
| A physics step, 60 times a second | A job beside the frames ([scene-and-physics.md](scene-and-physics.md#one-world-update)) |
| Unpacking a file | A job that waiting threads never pick up ([phase 4, step 7](phases/04-bindless-and-uploads.md#7-job-priorities)) |
| Copying a large texture to the GPU | Pieces of 1 MB, at most 4 MB per frame, on a queue other than graphics |
| Thousands of objects appearing at once | At most 8 MB of object changes per frame; the rest waits its turn |
| Building a pipeline | At startup or when a material loads ([rule 7](#rules)) |
| Growing a buffer | Doubling, and reserving room at the start |

## How an object reaches the screen

```
scene           Crate moves                                      CPU, main thread
  World::Extract         one MoveInstances call for all of them
renderer        InstanceTable: write the CPU copy, note it changed
  Render                 copy only the changed ones into upload memory
GPU             put them in their place in the instance buffer   ← holds every object, always
                for every object: on screen? hidden? big enough? which detail?
                write the list of draws
                depth, then lighting: draw that list
```

**One buffer in GPU memory holds every object,** 64 bytes each. The CPU writes changes; it never goes through the list.

### Why the GPU holds the objects

The other design rebuilds the list of objects each frame on the CPU: read the scene, copy, test, sort, merge. I timed a
stand-in for that loop on your i9-9900K, on one thread (2026-12-24, clang 23, 2,000 different meshes, 17% on screen):

| Objects | Release (`-O2`) | Debug (`-O0`) |
|---|---|---|
| 10,000 | 0.2 ms | 1.4 ms |
| 100,000 | 2.5 ms | 13.7 ms |

At a million that's about ten times the last row. Sixteen threads can't bring it under 0.5 ms, and nothing can in Debug.
On the GPU the same test is one compute shader over a buffer that's already there.

**What it costs:** 64 MB of GPU memory and 72 MB of normal memory for a million objects, and up to about 20 MB of GPU
memory per viewport for the lists.

## Lifetimes on the GPU

The CPU prepares frame N while the GPU may still draw frame N−1. `kFramesInFlight = 2` frames can be alive, and each
uses one **slot** (`N % 2`): its command pools, upload memory and deletion bucket.

**An object may be freed only when every frame that could use it has finished.** The scheme:

1. Every submit signals the queue's timeline (a counter that only goes up) and returns the value. The slot stores it.
2. Before a slot is reused, the CPU waits for its stored value.
3. Deleting anything puts it in the current slot's bucket. The bucket is emptied when that slot is next reused.

The invariants, each of which breaks something if it's violated:

| Invariant | What breaks otherwise |
|---|---|
| Empty a slot's bucket **after** waiting for that slot | Frees objects the GPU is reading |
| Empty it **exactly once per submitted frame**, so only after `Acquire` succeeds | A skipped frame would empty it twice, freeing objects deleted since the last frame, which the previous frame may still use |
| New deletions go into the slot **being started**, not the next one | They would be freed one frame too early ([bug 14](known-bugs.md)) |
| A freed bindless slot goes through the same bucket | A frame in flight would sample another texture |
| The timeline's start value is `kFramesInFlight` and its first signal is `kFramesInFlight + 1` | The first frames would wait forever |

A frame that returns `Skipped` changes nothing: no frame index, no bucket, no slot value. The next `Render` finds the
slot's value already reached.

**One kind is different.** If a texture that the frame graph owns can't be created, the window image is already acquired
and has to be presented. That frame is submitted without its passes, presented and counted like any other, and `Render`
still returns `Skipped`, because nothing was drawn ([phase 3, step
9](phases/03-frame-graph-on-vulkan.md#9-the-triangle-as-a-pass)). **Whatever a pass of that frame would have copied to
the GPU isn't there.** Keep it on its list until `FrameGraph::Execute` has returned `true`.

## Threads

| Work | Thread |
|---|---|
| Window events, layers, scene edits, UI, every `Renderer` call | Main |
| Physics steps | One job at a time, priority `Simulation`. The main thread doesn't touch `PhysicsWorld` while it runs |
| Submitting, presenting, waiting for the GPU to be idle | Main. Vulkan requires one thread at a time per queue; Debug builds assert it's the thread that created the queues |
| Reading files | One I/O thread in `AssetServer` |
| Decompressing, importing, compiling shaders, copying large data into upload memory | Job workers, priority `Background` |
| Copying changed objects, sorting see-through ones, recording passes | Main and job workers, priority `Frame` |

- **The I/O thread never schedules jobs.** The job system runs a job inline when it's submitted from a thread it doesn't
  own (`engine/jobs/job_system.cppm`, "Foreign threads"), so decoding would run on the I/O thread one file at a time.
  The thread puts finished reads in a queue; the main thread schedules the decode jobs.
- **A thread that waits for a job runs other jobs meanwhile, but only jobs at least as urgent as the one it waits for.**
  The order is `Frame`, `Simulation`, `Background`. So a `ParallelFor` in the frame never ends up unpacking a file.
  Anything that can take more than about 0.2 ms and isn't needed this frame must be marked.
- **Per-worker storage** is indexed by `JobSystem::CurrentWorkerIndex()`: 0 is the main thread, 1 to N the pool. Arrays
  are sized by `JobSystem::WorkerCount()`. Command lists are the exception: passes are recorded in groups, and each
  group has its own list, whichever thread records it ([phase 3, step
  6](phases/03-frame-graph-on-vulkan.md#6-parallel-recording-thats-correct)).
- **A render thread isn't built, but nothing blocks one.** `FramePacket` holds everything about one frame, and `Render`
  is one function. Calls that create, move or remove things would be recorded in a list and handed over with the packet.
  Adding it means keeping two or three packets instead of one, moving steps 7–15 to that thread, and making it the
  queues' thread until it ends, when the main thread takes over to shut down.

## Errors

| Kind | How it's reported | Example |
|---|---|---|
| Startup fails | `StatusCode`, which becomes the exit code of `main`. Append new values; inserting one renumbers the rest | No GPU with the needed features |
| A frame can't be drawn right now | `FrameResult::Skipped`. Normal, not logged | Window minimised |
| A texture the frame graph owns can't be created | An error in the log and `FrameResult::Skipped`. The next frame tries again | Out of GPU memory |
| The GPU is lost, or recording, submitting or waiting fails for any reason | `FrameResult::DeviceLost`. The engine stops, and the exit code is `GraphicsDeviceLost`. Every layer still gets `OnDetached`, where it saves | Driver reset; a submit that runs out of memory |
| A resource can't be created | An error in the log with its name, and an invalid handle. Draws use a visible fallback | A corrupt texture |
| An import fails | The old version stays loaded and the error shows in the editor | A half-saved file |
| Misuse | `VASSERT` in Debug. Release uses the fallback | Drawing a destroyed mesh |

**`VE_VK_RETURN_STATUS_ON_FAILURE` must not wrap `vkAcquireNextImageKHR` or `vkQueuePresentKHR`.** Their "error" results
are normal, and only a lost device stops rendering:

| Result | Semaphore | Do |
|---|---|---|
| Acquire: `VK_SUCCESS` | Signalled | Draw |
| Acquire: `VK_SUBOPTIMAL_KHR` | **Signalled** | Mark the swapchain dirty, but draw and present this frame. Returning early would leave a signalled semaphore that nothing waits on |
| Acquire: `VK_ERROR_OUT_OF_DATE_KHR` | Not signalled | Mark dirty, return `Skipped` |
| Present: `VK_SUBOPTIMAL_KHR`, `VK_ERROR_OUT_OF_DATE_KHR` | Consumed | Mark dirty |
| Acquire: `VK_ERROR_SURFACE_LOST_KHR` | Not signalled | Recreate the surface and the swapchain, not the device |
| Present: `VK_ERROR_SURFACE_LOST_KHR` | Consumed | Same |
| Acquire: any other error | Not signalled | Log it, mark dirty, return `Skipped` |
| Present: any other error | [Not consumed](https://docs.vulkan.org/refpages/latest/refpages/source/vkQueuePresentKHR.html) | Log it and mark dirty. Recreating also replaces the semaphore, which stays signalled |
| Either: `VK_ERROR_DEVICE_LOST` | — | `MarkDeviceLost()`, return `DeviceLost` |

**Validation is on in Debug builds and off in Release.** `--validation=on` or `=off` overrides that for one run, in
either build.

**The engine's command line arguments are switches and names, never paths.** A web page can pass arguments through a
link that starts the game, so none of them may name a library, a program or a file. A new one is one more `if` in
`ApplyEngineArguments` (`engine/application/engine_arguments.cppm`). `docs/architecture.md` says how apps add their own.

**Validation layers warn; they never stop the app.** A missing layer logs a warning that names the fix (install the
layer, or set `VK_ADD_LAYER_PATH`, which a shell may export but an app started from an IDE doesn't see).

**Object names and pass labels are on in Debug builds and off in Release.** One switch controls both:
`GraphicsSettings::EnableDebugNames`. `--debug-names=on` or `=off` overrides it for one run, in either build, so a
Release build can still give a RenderDoc capture with names in it ([phase 3, step
10](phases/03-frame-graph-on-vulkan.md#10-time-and-label-every-pass)).

- **The switch decides whether the engine asks for `VK_EXT_debug_utils`,** the Vulkan extension that carries both.
  Without it, Vulkan's naming and label functions are null, and the engine skips the calls.
- **Validation turns names and labels on too,** whatever the switch says. Its messages come through the same extension,
  and they show the names. To turn names and labels off, turn off both.
- **The extension works without the validation layer.** If the machine doesn't have it, the engine starts without it.
- **Labels also need a tool that reads them.** A label costs one small allocation per pass in every frame, and usually
  nobody is there to see it. So the engine asks Vulkan at the start which tools are attached, and leaves the labels out
  if none reads them. RenderDoc and the validation layer name themselves there. A tool that doesn't shows pass names only
  with validation on.
- **A name costs** one small allocation when the object is created.

## Conventions

| Topic | Convention |
|---|---|
| Units | Metres, kilograms, seconds, radians |
| Axes | Right-handed, Y up. The camera looks down −Z. glTF uses [the same axes and units](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#coordinate-system-and-units), so its data is stored unchanged |
| Front faces | Counter-clockwise |
| Matrices | Column-major, column vectors: `clip = Projection * View * World * position`. World matrices are `glm::mat4x3` (48 bytes), which is `float3x4` in Slang |
| Clip space | Y up, depth 0 to 1. The Vulkan backend flips Y with a negative viewport height; nothing above it knows |
| Depth | Reversed: 1 at the near plane, 0 at infinity. Clear to 0, compare `GreaterEqual`. It keeps precision far from the camera. Don't use `glm::perspective`, which builds neither reversed nor 0-to-1 depth by default; use `MakePerspective` (`renderer/math/projection.cppm`) |
| Colour | Lighting is linear. Base colour and emissive textures use sRGB formats, so the GPU converts on read. Normal, metal/roughness and occlusion textures are linear, as [glTF requires](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#materials) |
| Window image | A UNORM format. **The tonemap shader does the final sRGB encoding**, and the UI, whose colours are already encoded, draws after it |
| Light units | Sun in lux, point lights in candela, exposure in EV100 (glTF's light extension uses the same light units) |
| Shader and C++ structs | Scalar layout on both sides (`-fvk-use-scalar-layout`). Every shared struct has a `static_assert` on its size and offsets |

## Rules

Checked in review for every phase.

1. **Nothing in the frame loop allocates.** Use fixed arrays, the frame arena, or a vector that keeps its capacity. A
   test counts allocations after warm-up. The one exception is pass labels, where the driver allocates; the test runs
   with `EnableDebugNames` and validation off.
2. **Above the backend, pass handles and indices**, never API pointers.
3. **Only `RendererImpl` knows the frame index.** Everything else receives it.
4. **Every `VkResult` in the frame loop is checked.**
5. **Every GPU object gets a name when it's created.**
6. **No barrier is written by hand.** Passes declare what they read and write.
7. **No pipeline is created during a frame.** They're built when a material loads.
8. **Per-frame work on the CPU depends on what changed, never on how many objects exist.** Allowed: O(changed objects),
   O(awake bodies), O(lights), O(see-through objects), O(passes), and O(1) lookups. A loop over every object runs on the
   GPU, in a `Background` job, or once while loading.
9. **Backend differences are `constexpr` constants or capabilities**, never `if (api == Vulkan)`.
10. **A green build proves the templates compile.** Only a run with validation on proves they work.
11. **Slow work is marked.** A job that isn't needed this frame is `Simulation` or `Background`.
12. **Speed is judged against 3.33 ms, on the slowest 1 frame in 100.** Never against 60 FPS, and never by an average.

## Where later features attach

None of these are in this plan. Each has a place that doesn't require a redesign.

| Feature | Attaches at |
|---|---|
| Shadows | A new pass before lighting, with its own view. `ViewInfo` is already per pass, and the pass that chooses objects takes any view. The light loop gains one factor. The budget keeps time free for it |
| Sky lighting and reflections | Textures in the bindless table and one more term in `EvaluateLighting` (`shaders/shared/lighting.slang`) |
| Skeletal animation | A compute pass that writes skinned vertices to a transient buffer. `GpuInstance` points at that buffer instead of the mesh, because shaders reach vertices by pointer |
| Loading textures in parts | `RenderAssetCache` chooses which mips to load. The file format already stores each mip separately, smallest first |
| More lights | Phase 9 gives each part of the view a 64-bit mask of the lights that reach it. Replace the mask with a start and a count into a shared list |
| Render thread | `FramePacket` queue between steps 6 and 7 |
| Async compute | `ResourceUsage::Queue` already exists; the graph needs to schedule passes onto queues and signal between them |
| Ray tracing | Acceleration structures built from `GeometryPool` buffers; `VulkanDeviceCapabilities` already records support |
| Smoother edges (anti-aliasing), bloom, ambient occlusion | Passes between lighting and tonemap, or after it. The budget keeps time free for anti-aliasing. Methods that blend frames over time also need last frame's matrices; the pass that updates moved objects is where to save them |
| Drawing at a lower resolution and scaling up | Every pass up to tonemap already uses its viewport's size, not the window's |
| Game UI toolkit | Produces `UIDrawData`, like ImGui does |
| Another backend | [portability.md](portability.md) |
