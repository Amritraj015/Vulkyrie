# Phase 6: Renderer API and mesh drawing

**Goal:** an app creates meshes, materials and objects, describes a frame, and calls `Render`. The GPU holds every
object, chooses which to draw and in how much detail, and writes its own list of draws.

**You'll see:** a million test meshes in the sandbox, with a camera you can fly. The overlay shows how many were drawn,
how few draw calls that took, and that the CPU's part of the frame stays under half a millisecond.

**Needs first:** phases 4 and 5.

This phase builds the interface everything after it depends on. [api-design.md](../api-design.md) has the full
signatures. **Change that file first if the code wants a different shape.** [How an object reaches the
screen](../architecture.md#how-an-object-reaches-the-screen) shows the whole path, and why it's built this way.

**Decide first how an app reaches the renderer.** [Nothing returns
it](../api-design.md#engine-application-and-layers), because an app could then call `Render`.

**This is the largest phase.** Steps 1–6 are storage, 7–8 get objects to the GPU, 9–12 draw them. The sandbox shows
something again after step 12.

## Files

| Action | Files |
|---|---|
| Add | `engine/renderer/frame_packet.cppm`, `engine/renderer/frame_packet_builder.cppm`, `engine/renderer/gpu_types.cppm`, `engine/renderer/common/{range_allocator,geometry_pool,mirrored_buffer,readback_ring,instance_table,draw_groups}.cppm`, `engine/renderer/object_selection.{cppm,cpp}`, `engine/renderer/draw_list.{cppm,cpp}`, `engine/renderer/math/packing.cppm`, `engine/renderer/geometry/primitives.{cppm,cpp}`, `engine/renderer/passes/{instance_update_pass,select_objects_pass,mesh_pass,debug_line_pass}.cppm`, `engine/renderer/shaders/{instance_update,select_objects,mesh,debug_line}.slang`, `engine/renderer/shaders/shared/gpu_types.slang`, `tests/support/dense_scene.cppm`, `tests/src/support/gpu_test_fixture.{cppm,cpp}` ([one shared windowless renderer](../testing.md#rendering-without-a-window)), `benchmarks/src/renderer/scene_benchmarks.cpp` |
| Change | `engine/renderer/renderer.cppm`, `renderer_impl.cppm`, `engine/renderer/shaders/shared/gpu_ptr.slang`, `engine/application/{engine,layer}.*`, `engine/vulkan/vulkan_{device_selection,command_list}.*`, `engine/rhi/capabilities.cppm`, `examples/sandbox/`, the mocks, `engine/vulkyrie.cppm` |
| Delete | `engine/rhi/frame_packet.cppm` (`DrawItem` and today's `ViewInfo`), `engine/renderer/materials/lighting_props.cppm`, the triangle and quad passes |

## Steps

### 1. `HandlePool`

Phase 5 builds this for its textures. Here it also holds meshes, materials, scenes and viewports. Instances have their
own table (step 7).

```cpp
template <typename T, typename TTag> class HandlePool final {
public:
    [[nodiscard]] GenerationalHandle<TTag> Insert(T value);
    [[nodiscard]] T *TryGet(GenerationalHandle<TTag> handle);       // null if never set or destroyed
    [[nodiscard]] std::optional<T> Remove(GenerationalHandle<TTag> handle);
};
```

- Freed indices are reused oldest first, so a generation lasts as long as possible.
- A slot at the highest generation is retired.
- **Never hand out index `0xFFFFF`.** With the highest generation it would equal the "never set" value.
- `T *` is valid until the next `Insert`. Keep it inside one function.

### 2. `RangeAllocator`

Allocates ranges of a buffer it never touches, so it's testable without a GPU. Use the two-level bitmap scheme of
[OffsetAllocator](https://github.com/sebbbi/OffsetAllocator): allocate and free are O(1), and rounding wastes at most
12.5%.

### 3. `GeometryPool`

- 128 MB device-local buffers ("blocks"), used for positions, attributes, indices and meshlets alike. A new block is
  added when none has room. A mesh larger than a block gets its own.
- One mesh is one allocation, so its index buffer and vertices are in one block.
- Freed ranges go through the deletion queue. The GPU may still be reading them.
- Never move meshes to reduce gaps. Report the wasted space in the statistics instead.

### 4. `MirroredBuffer<T>`: mesh and material records

The GPU reads `GpuMesh` and `GpuMaterial` arrays indexed by handle. Changing an element while a frame is using it would
be a race.

- Keep one copy per frame slot, in CPU-visible GPU memory, plus one normal CPU copy.
- `Set(index, value)` changes the CPU copy and adds the index to each slot's dirty list.
- At the start of a frame, after the wait, write only that slot's dirty elements.
- Growing doubles the capacity and marks everything dirty. The old buffers go to the deletion queue.

Cost per frame is O(changed elements), usually zero.

**This is for small tables only.** It keeps three copies of everything, two of them in memory the CPU can write
directly, and your GPU has 256 MB of that. A million instances would need 128 MB of it, so they work differently (step
7).

### 5. Meshes

`CreateMesh`:

1. Check the input: sizes match the counts, no indices past the vertex count (Debug only, O(indices)). Fail → log and
   mark the record failed.
2. Reserve a range; queue the uploads with one ticket.
3. Return the handle. State: `Loading`.
4. Each frame, look at the front of a "loading" queue. Tickets complete in order, so stop at the first unfinished one. A
   finished mesh gets its `GpuMesh` and its draw records written and becomes `Ready`.

**`GpuMesh::LodCount` is 0 until then,** and the GPU skips instances of such a mesh. So a mesh that becomes ready
appears everywhere at once, and nobody has to go through its instances.

**Levels of detail:** `GpuMesh` holds the error of each level, and the draw records hold their index ranges. A
description without levels gets one, with error 0. A failed mesh gets the magenta cube's record.

`UpdateMesh` does the same with a second range, and swaps when ready. Two updates in quick succession: the newest wins
and the older range is freed.

`DestroyMesh` on a mesh that's still uploading waits for its ticket before freeing the range, by recording the ticket
beside it in the deletion queue. **Otherwise the copy could land in another mesh.**

### 6. Textures and materials

- Add `SamplerPreset` from [api-design.md](../api-design.md#textures), and create one sampler for each preset at startup. Each
  one takes a slot in the table, and a material's `SamplerIndex` is that slot.
- `CreateTexture` follows the same steps. Until ready, its table index is the neutral texture for its use.
- **When a texture becomes ready or is replaced, its table index changes,** so materials that use it must be rewritten.
  Keep a list of materials per texture. Cost: O(materials using it).
- A draw's pipeline depends on alpha mode and on which faces to skip: back faces, none (double-sided), or front faces
  (mirrored). That's nine per pass, all created at startup through `PreCompile`, so creating a material never compiles a
  shader.
- **Mirrored means the world matrix has a negative determinant,** for example a scale of −1 on one axis. It reverses the
  triangles' winding, and [glTF defines it that
  way](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#instantiation). Work it out in `AddInstances` and
  `MoveInstances`, and keep it in the instance's flags. When it changes, the instance moves to another draw group.
- A texture larger than the GPU's limit counts as failed, with a message naming the limit. Vulkan guarantees only 4,096;
  yours allows 16,384.
- Destroying a texture still used by a material logs a warning; the material goes back to neutral.

### 7. The instance table

One per scene. **The GPU has one copy of every instance, in one device-local buffer, and the CPU sends only changes.**

**On the CPU** (`instance_table.cppm`, which knows nothing about the GPU):

- A `GpuInstance` array, a generation per slot, and a list of free slots.
- A list of changed slots, with one bit per slot so that each is listed once.
- `AddInstances`, `MoveInstances` and `RemoveInstances` write to these. O(1) per object.

**In `Render`:** take up to 131,072 changed slots, copy their numbers and their current contents into `UploadRing` with
`ParallelFor`, and leave the rest on the list for the next frame. That's 8 MB. Reading the *current* contents means the
order of the list doesn't matter.

**On the GPU:** the first pass of every frame puts each one in its place.

```hlsl
[shader("compute")] [numthreads(64, 1, 1)]
void updateInstances(uint3 id : SV_DispatchThreadID)
{
    if (id.x < Update.Count) Update.Instances.Store(Update.Slots.Load(id.x), Update.Contents.Load(id.x));
}
```

- **One copy is enough,** although two frames are in flight. The GPU runs this pass after the previous frame's drawing,
  and the barrier between them is the frame graph's, because the buffer is imported ([phase 3, step
  7](03-frame-graph-on-vulkan.md#7-import-with-a-known-state)).
- **Growing:** create a buffer twice the size, let the GPU copy the old one in the same pass, and send the old one to
  the deletion queue. The CPU sends nothing again.
- **A frame can lose this pass.** If GPU memory runs out, or the graph has a mistake, `FrameGraph::Execute` drops every
  pass and returns `false` ([phase 3, step 9](03-frame-graph-on-vulkan.md#9-the-triangle-as-a-pass)). So take the slots
  off the list, and replace the old buffer by the larger one, only after it has returned `true`. Otherwise those
  changes, or every object, are lost.
- **A removed slot is reused only after every frame in flight has finished.** Drawing doesn't need that, but a pick that
  arrives two frames late does: it could name the slot's new owner.
- `GpuRWPtr<T>`, with `Store` and an atomic add, goes into `gpu_ptr.slang` beside `GpuPtr<T>`.

**Draw groups** (`draw_groups.cppm`). Instances can share a draw only if they have the same mesh and the same pipeline.
Each such pair in use is a *draw group*.

- A hash map finds the group when an instance is added. It counts its instances, and the group is freed with the last.
  Remember the last group found: neighbours in a list are usually alike.
- **A group owns `kMaxMeshLods` = 8 records in a row**, one per level of detail, whether the mesh has them or not. So
  the shader finds a record as `DrawGroup * 8 + level`, and a group can be made before its mesh has loaded.
- A record says which index range to draw and which *bucket* it's in. There's one bucket per (pipeline, geometry block),
  because those two are bound on the CPU. Each bucket gets a range of the command buffer as long as its number of
  records.
- The records are a `MirroredBuffer`. They change when a group is made or freed and when a mesh becomes ready or is
  replaced, never per instance.

### 8. The frame packet

- Move and replace `FramePacket` as [api-design.md](../api-design.md#frame-packet) says.
- `FramePacketBuilder` hands out spans from its own memory:

```cpp
class FramePacketBuilder final {
public:
    void Begin();
    template <typename T> [[nodiscard]] std::span<T> Allocate(usize count);
    [[nodiscard]] u32 AddScene(const SceneFrame &scene);                 // returns its SceneIndex
    void AddViewport(const ViewportRender &viewport);
    void AddDebugLine(const glm::vec3 &from, const glm::vec3 &to, u32 color);
    void SetUI(const UIDrawData &ui);
    [[nodiscard]] FramePacket Finish();
};
```

- **`Allocate` must not move earlier spans.** Use a chain of blocks, not one growing vector. After a frame that needed
  several, the next `Begin` replaces them with one block of the total size.
- Adding the same scene twice returns the same index.
- `Finish` checks in Debug: every `SceneIndex` is in range, every scene exists, and no value is NaN. `MoveInstances`
  checks its matrices for NaN too.
- `Engine` calls `Begin`, each layer's `OnRender`, `Finish`, `Render`.

### 9. Let the GPU choose what to draw

`select_objects_pass.cppm`: three compute dispatches per viewport. No loop over instances runs on the CPU.

**First, choose.** One thread per slot, 64 at a time:

1. Skip slots that aren't in use, are see-through (step 10), or whose mesh has no levels yet.
2. Move the bounding sphere into the world. Scale its radius by the longest axis of the matrix.
3. Skip it if it's outside one of five planes. There's no far plane.
4. Skip it if it's smaller on screen than `MinObjectPixels`.
5. Choose the level: the coarsest whose error is at most `MaxLodErrorPixels` on screen.
6. Add 1 to the count of that level's record. The number before the addition is the instance's *place* in the record.
   Append `{ instance, record, place }` to a list.

```hlsl
const float distance = max(length(center - view.CameraPosition) - radius, view.NearPlane);
const float pixelsPerMetre = view.PixelsPerRadian / distance;              // Projection[1][1] * height / 2, over distance
if (2.0 * radius * pixelsPerMetre < view.MinObjectPixels) return;

uint level = 0;
while (level + 1 < mesh.LodCount && mesh.LodErrors[level + 1] * scale * pixelsPerMetre <= view.MaxLodErrorPixels) ++level;
```

**Second, write the commands.** One thread per record. A record with a count takes that many entries in the sorted list,
by one atomic addition to a shared cursor, and appends one draw command to its bucket.

**Third, sort.** One thread per entry of the list from the first dispatch: `Sorted[recordStart + place] = instance`. Its
size comes from the GPU, so it's a `DispatchIndirect`.

```cpp
struct IndirectDrawIndexed final { u32 IndexCount, InstanceCount, FirstIndex; i32 VertexOffset; u32 FirstInstance; };
static_assert(sizeof(IndirectDrawIndexed) == 20);
```

- `VertexOffset` is always 0. The shader reaches vertices through the mesh's pointer;
  [portability.md](../portability.md#what-was-tested) says why.
- `FirstInstance` is where the record starts in the sorted list.
- **Nothing can overflow.** Each instance is in the list at most once, so the lists are as long as the instance buffer.
  Each record gives at most one command, so a bucket's range is long enough.
- **The commands have no gaps, and their number is in a buffer.** AMD [asks for
  that](https://gpuopen.com/learn/rdna-performance-guide/) whenever some draws are culled.
- **The order inside a record changes from frame to frame,** because it depends on which thread adds first. Depth
  testing hides that, unless two surfaces are at exactly the same depth. Keep golden scenes free of those.
- Clear the counts at the start with `ClearBuffer`. Clear them in the graph, or a pass could read last frame's.
- One dispatch can start [65,535 groups per axis](https://docs.vulkan.org/spec/latest/chapters/limits.html), which is 4
  million instances. Beyond that, use the second axis.
- The lists are transient buffers of the frame graph, one set per viewport.

**The same tests exist in C++,** in `object_selection.cppm`: `IsOnScreen`, `SizeOnScreen`, `ChooseLod`. They're plain
functions on one object. Step 10 uses them, and the tests compare the GPU's choice with theirs.

### 10. See-through objects, on the CPU

Blended objects must be drawn back to front, across all meshes, so they can't use the lists above. The instance table
keeps their slots in a list of their own.

1. Test each with the functions from step 9.
2. Sort 64-bit keys with a radix sort: `inverted view depth 32 | pipeline 8`. No allocation, and no comparison function
   for a Debug build to be slow in.
3. Neighbours with the same pipeline, mesh and level become one command (`draw_list.cppm`).
4. Write the sorted instance numbers and the commands into `UploadRing`.

This is O(see-through objects) per frame. Up to about 5,000 that's fine. The statistics report how many there are, so a
scene with too much glass shows up.

### 11. Draw

```hlsl
[shader("vertex")]
VertexOutput vertexMain(uint vertexIndex : SV_VertexID, InstanceInput input)
{
    const uint visible = InstanceIndex(input);                                 // includes FirstInstance on every API
    const GpuInstance instance = Frame.Instances.Load(Frame.Sorted.Load(visible));
    const GpuMesh mesh = Frame.Meshes.Load(instance.MeshIndex);
    const float3 position = mesh.Positions.Load(vertexIndex);
    ...
}
```

- One pass draws everything: opaque, then cut-out, then blended, with a depth buffer and simple shading from the normal.
  Phase 9 replaces it.
- **`RendererImpl::buildGraph` arrives here:** one function that adds every pass, in order. Until this phase, `Render`
  adds its few passes itself. Delete the triangle and quad passes, and the
  `if constexpr (GraphicsAPI::Vulkan == B::kType)` around the triangle.
- Push constants hold one pointer to a per-view struct in `UploadRing`. Adding a field there never touches the 128-byte
  limit.
- One `DrawIndexedIndirectCount` per bucket that has records. The CPU records a few dozen calls whatever the scene
  holds.
- Features to enable: `multiDrawIndirect`, `drawIndirectFirstInstance`, `drawIndirectCount`.
- **Check `maxDrawIndirectCount`** against the longest bucket. If a GPU allows fewer, split the bucket into several
  calls.

### 12. Viewports

- A viewport owns its colour image, which outlives the frame because UI samples it. It's imported into the graph; depth
  is transient.
- `ResizeViewport` creates a new image and deletes the old through the queue. The `TextureHandle` stays the same.
- The window is a viewport whose image is the swapchain's.
- Several viewports of one scene share the instance buffer. Each chooses its own objects and has its own lists.
- A viewport of size 0 is skipped.

### 13. Capture and counts

`RequestCapture` copies the viewport into a buffer in that frame. `ReadbackRing` has one buffer per slot, read right
after the slot's wait, so the result arrives two frames later without stalling. It replaces phase 1's
`ReadbackColorImage` and `ReadbackImage`. Remove the padding a row alignment adds. Picking uses the same ring in
phase 11.

**Keep the two steps `ReadbackImage` takes before the CPU reads,** or the CPU may see old data on some GPUs:

1. After the copy, a barrier from the copy's writes to reads by the CPU (`VK_PIPELINE_STAGE_2_HOST_BIT`,
   `VK_ACCESS_2_HOST_READ_BIT`). Waiting for the slot doesn't replace it.
2. After the slot's wait, invalidate memory that isn't coherent (`vmaInvalidateAllocation`).

**The GPU's counts come back the same way:** objects tested, off screen, too small and drawn, draw commands, and
triangles per level of detail. Add them to `RendererStatistics`. They're two frames old, which doesn't matter.

### 14. Test content

`MakeCube`, `MakeSphere`, `MakePlane` and `MakeGrid` in `engine/renderer/geometry/primitives.cppm`, returning a
`MeshDescription`. `MakeSphere` exists already and returns the temporary `Mesh` (`geometry/mesh.cppm`): convert it and
delete `Mesh`. The editor's "add cube" uses them later.

The sandbox gets one layer with 1,000,000 instances and `CameraController`.

**The dense scene** (`tests/support/dense_scene.cppm`) is what every speed check from here on measures.
[testing.md](../testing.md#the-dense-scene) describes it. It's generated from a fixed seed, so it needs no files and is
the same every time. `scene_benchmarks.cpp` flies the camera along a fixed path through it.

## Common mistakes

| Mistake | Result |
|---|---|
| Testing with the unscaled radius | Large objects vanish at the screen's edge |
| Ignoring negative scale | Mirrored parts are drawn inside out |
| Reusing a mesh's range before its upload finished | Another mesh shows the wrong shape, once in a thousand |
| Writing a material record while a frame reads it | Flicker for one frame |
| Building a pipeline in `Render` | A hitch the first time something appears |
| Any loop over all instances on the CPU, "just to count them" | 2.5 ms per 100,000 in Release, 13.7 ms in Debug |
| Using a level's error without the object's scale | Large copies of a small mesh look blocky |
| Reusing an instance slot at once | A late pick selects the wrong object |
| Taking changed slots off their list before `Execute` has returned `true` | Objects stay where they were after GPU memory ran out once |
| Forgetting the barrier between the three dispatches | Objects flicker, on some GPUs only |
| Reading the GPU's counts in the same frame | The CPU waits for the GPU |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Handle lookups | O(1) | No | A generation check |
| Changed instances | 68 bytes each, at most 8 MB | No | The loop is unoptimised; measure |
| Choosing objects | O(instances) **on the GPU**; O(1) on the CPU | No | None |
| See-through objects | O(see-through objects) | No, after warm-up | Unoptimised loop |
| Records | O(changed) | Only when growing | None |
| Draw calls | O(pipelines × blocks) | No | None |
| Memory for a million instances | 64 MB on the GPU, 72 MB on the CPU, about 18 MB on the GPU per viewport | When growing | None |

**If copying changed instances is slow in Debug,** compile `instance_table.cpp` and `draw_list.cpp` with optimisation
there. They're small, tested, and rarely stepped through.

## Tests

| File | Covers |
|---|---|
| `tests/src/renderer/common/handle_pool_tests.cpp` | Reuse order, stale handles, retirement, the reserved index, random test |
| `tests/src/renderer/common/range_allocator_tests.cpp` | Full, exact fit, merging, random test |
| `tests/src/renderer/common/geometry_pool_tests.cpp` | New block, oversized mesh, free waits for the GPU |
| `tests/src/renderer/common/mirrored_buffer_tests.cpp` | Each slot sees each change exactly once; growth |
| `tests/src/renderer/common/instance_table_tests.cpp` | Add, move, remove; many moves send once; more changes than one frame allows arrive over several frames, all of them; a skipped frame loses nothing, and neither does one whose graph ran no pass; stale handles are ignored; a slot isn't reused while a frame is in flight; mirrored and see-through flags; growth; random test against a simple `std::map` version |
| `tests/src/renderer/common/draw_groups_tests.cpp` | Same mesh and pipeline share a group; the last instance frees it; records follow a mesh that becomes ready, is replaced or fails; a new geometry block changes only that mesh's bucket; bucket ranges never overlap |
| `tests/src/renderer/object_selection_tests.cpp` | Inside, outside, touching, behind; scaled; camera inside the sphere; exactly at the size limit; each level's limit, with and without scale; one level |
| `tests/src/renderer/draw_list_tests.cpp` | Back to front, equal depths keep their order, merging neighbours, empty, one instance |
| `tests/src/renderer/math/packing_tests.cpp` | Round trip under 0.01°; axes; tangent sign |
| `tests/src/renderer/gpu_types_tests.cpp` | C++ and Slang sizes and offsets agree |
| `tests/src/renderer/frame_packet_builder_tests.cpp` | Spans stay put; index checks; no allocation after warm-up |
| `tests/src/renderer/renderer_resources_tests.cpp` | Create → loading → ready; update keeps the handle; destroy while loading; failed; each fallback |
| `tests/src/renderer/object_selection_gpu_tests.cpp` `[gpu]` | For 10,000 random objects, 100 random cameras and every pipeline: the GPU draws exactly the objects, at exactly the levels, that the C++ functions choose, apart from those within 0.1% of a limit, where the two may round differently. Commands have no gaps, and their instance ranges don't overlap. No objects; one object; all in one record; every one in its own |
| `tests/src/renderer/renderer_gpu_tests.cpp` `[gpu]` | Overlapping meshes, a mirrored mesh, two viewports, resizing one, capture; moving 1,000 random objects per frame for 100 frames ends with the same picture as adding them at their last place; growth while drawing; a mesh that becomes ready later |
| `tests/src/vulkan/frame_graph_tests.cpp` `[gpu]` | Add: a compute pass writes a texture, another blurs it, a third pass draws it, for 10 frames with synchronisation validation |
| Golden images | `overlapping_cubes.png`, `blended_quads.png`, `missing_mesh.png`, `levels_of_detail.png` (one mesh at 8 distances, each level in its own colour) |
| `benchmarks/src/renderer/instance_benchmarks.cpp` | Add, move and remove 1,000, 10,000 and 100,000 instances, in a scene of 10,000 and of 1,000,000. The size of the scene must make no difference |
| `benchmarks/src/renderer/scene_benchmarks.cpp` | The [speed check](../testing.md#speed-checks) |

## Done when

- [ ] 1,000,000 instances draw with no allocation per frame
- [ ] With nothing moving, `Render` takes the same CPU time for 1,000 instances as for 1,000,000
- [ ] The sandbox contains no graphics types beyond handles
- [ ] Updating a mesh every frame for 1,000 frames shows no flicker and doesn't grow memory
- [ ] The speed check's rows for this phase are met, in Release and in Debug, and its table is recorded here

**Suggestion:** write the small second backend now, before assets and scenes make it easy to postpone.
