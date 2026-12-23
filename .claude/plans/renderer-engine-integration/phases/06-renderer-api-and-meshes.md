# Phase 6: Renderer API and mesh drawing

**Goal:** an app creates meshes and materials, describes a frame, and calls `Render`. The renderer culls, batches and
draws it.

**You'll see:** 10,000 test meshes in the sandbox, with a camera you can fly. The overlay shows how many were culled and
how few draw calls remain.

**Needs first:** phases 4 and 5.

This phase builds the interface everything after it depends on. [api-design.md](../api-design.md) has the full
signatures. **Change that file first if the code wants a different shape.**

## Files

| Action | Files |
|---|---|
| Add | `engine/renderer/frame_packet.cppm`, `engine/renderer/frame_packet_builder.cppm`, `engine/renderer/gpu_types.cppm`, `engine/renderer/common/{range_allocator,geometry_pool,mirrored_buffer,readback_ring}.cppm`, `engine/renderer/culling.{cppm,cpp}`, `engine/renderer/draw_list.{cppm,cpp}`, `engine/renderer/math/packing.cppm`, `engine/renderer/geometry/primitives.{cppm,cpp}`, `engine/renderer/passes/{mesh_pass,debug_line_pass}.cppm`, `engine/renderer/shaders/{mesh,debug_line}.slang`, `engine/renderer/shaders/shared/gpu_types.slang` |
| Change | `engine/renderer/renderer.cppm`, `renderer_impl.cppm`, `engine/application/application.*`, `engine/vulkan/internal/vulkan_{device_selection,command_list}.*`, `engine/rhi/capabilities.cppm`, `examples/sandbox/`, the mocks, `engine/vulkyrie.cppm` |
| Delete | `engine/rhi/frame_packet.cppm` (`DrawItem` and today's `ViewInfo`), `engine/renderer/materials/lighting_props.cppm`, the triangle and quad passes |

## Steps

### 1. `HandlePool`

Phase 5 builds this for its textures. Here it also holds meshes, materials and viewports.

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

### 5. Meshes

`CreateMesh`:

1. Check the input: sizes match the counts, no indices past the vertex count (Debug only, O(indices)). Fail → log and
   mark the record failed.
2. Reserve a range; queue four uploads with one ticket.
3. Return the handle. State: `Loading`.
4. Each frame, look at the front of a "loading" queue. Tickets complete in order, so stop at the first unfinished one. A
   finished mesh gets its `GpuMesh` written and becomes `Ready`.

`UpdateMesh` does the same with a second range, and swaps when ready. Two updates in quick succession: the newest wins
and the older range is freed.

`DestroyMesh` on a mesh that's still uploading waits for its ticket before freeing the range, by recording the ticket
beside it in the deletion queue. **Otherwise the copy could land in another mesh.**

### 6. Textures and materials

- `CreateTexture` follows the same steps. Until ready, its table index is the neutral texture for its use.
- **When a texture becomes ready or is replaced, its table index changes,** so materials that use it must be rewritten.
  Keep a list of materials per texture. Cost: O(materials using it).
- A draw's pipeline depends on alpha mode and on which faces to skip: back faces, none (double-sided), or front faces
  (mirrored). That's nine per pass, all created at startup through `PreCompile`, so creating a material never compiles a
  shader.
- **Mirrored means the world matrix has a negative determinant,** for example a scale of −1 on one axis. It reverses the
  triangles' winding, and [glTF defines it that
  way](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#instantiation). Work it out per instance, with the
  instance upload.
- A texture larger than the GPU's limit counts as failed, with a message naming the limit. Vulkan guarantees only 4,096;
  yours allows 16,384.
- Destroying a texture still used by a material logs a warning; the material goes back to neutral.

### 7. The frame packet

- Move and replace `FramePacket` as [api-design.md](../api-design.md#frame-packet) says.
- `FramePacketBuilder` hands out spans from its own memory:

```cpp
class FramePacketBuilder final {
public:
    void Begin();
    template <typename T> [[nodiscard]] std::span<T> Allocate(usize count);
    [[nodiscard]] u32 AddScene(const SceneSnapshot &scene);              // returns its SceneIndex
    void AddViewport(const ViewportRender &viewport);
    void AddDebugLine(const glm::vec3 &from, const glm::vec3 &to, u32 color);
    void SetUI(const UIDrawData &ui);
    [[nodiscard]] FramePacket Finish();
};
```

- **`Allocate` must not move earlier spans.** Use a chain of blocks, not one growing vector. After a frame that needed
  several, the next `Begin` replaces them with one block of the total size.
- `Finish` checks in Debug: every `TransformIndex` and `SceneIndex` is in range, and no value is NaN.
- `Application` calls `Begin`, each layer's `OnRender`, `Finish`, `Render`.

### 8. Upload instances, cull, batch

Once per scene: write a `GpuInstance` for each instance into `UploadRing`, with `ParallelFor`.

Once per viewport:

1. **Cull.** `ParallelFor` over instances in chunks of 512. Test the bounding sphere against five planes; there's no far
   plane. The sphere's radius is scaled by the longest axis of the matrix. Each chunk writes to its own part of a
   scratch array; then compact.
2. **Sort** 64-bit keys with a radix sort. No allocation, and no comparison function for a Debug build to be slow in.

```
opaque, cutout:  | pipeline 8 | geometry block 8 | mesh 20 |  0 … 0  |     front to back doesn't matter: the depth pass handles it
blended:         | 1 … 1 | inverted view depth 32 | pipeline 8 |            back to front
```

3. **Batch.** Neighbours with the same pipeline and mesh become one indirect command. Blended instances merge only when
   already adjacent.
4. Write the sorted instance numbers and the commands into `UploadRing`.

```cpp
struct IndirectDrawIndexed final { u32 IndexCount, InstanceCount, FirstIndex; i32 VertexOffset; u32 FirstInstance; };
static_assert(sizeof(IndirectDrawIndexed) == 20);
```

- `VertexOffset` is always 0. The shader reaches vertices through the mesh's pointer;
  [portability.md](../portability.md#what-was-tested) says why.
- `FirstInstance` is where the batch starts in the sorted array.

`culling` and `draw_list` are plain functions on spans. They know nothing about the GPU, so they get thorough tests.

### 9. Draw

```hlsl
[shader("vertex")]
VertexOutput vertexMain(uint vertexIndex : SV_VertexID, InstanceInput input)
{
    const uint visible = InstanceIndex(input);                                 // includes FirstInstance on every API
    const GpuInstance instance = Frame.Instances.Load(Frame.Visible.Load(visible));
    const GpuMesh mesh = Frame.Meshes.Load(instance.MeshIndex);
    const float3 position = mesh.Positions.Load(vertexIndex);
    ...
}
```

- One pass draws everything: opaque, then cut-out, then blended, with a depth buffer and simple shading from the normal.
  Phase 9 replaces it.
- Push constants hold one pointer to a per-view struct in `UploadRing`. Adding a field there never touches the 128-byte
  limit.
- One `DrawIndexedIndirect` per (pipeline, geometry block).
- Features to enable: `multiDrawIndirect`, `drawIndirectFirstInstance`, `drawIndirectCount`.

### 10. Viewports

- A viewport owns its colour image, which outlives the frame because UI samples it. It's imported into the graph; depth
  is transient.
- `ResizeViewport` creates a new image and deletes the old through the queue. The `TextureHandle` stays the same.
- The window is a viewport whose image is the swapchain's.
- Several viewports of one scene share the instance data and cull separately.
- A viewport of size 0 is skipped.

### 11. Capture

`RequestCapture` copies the viewport into a buffer in that frame. `ReadbackRing` has one buffer per slot, read right
after the slot's wait, so the result arrives two frames later without stalling. It replaces phase 1's `ReadBackForTest`.
Remove the padding a row alignment adds. Picking uses the same ring in phase 10.

### 12. Test content

`MakeCube`, `MakeSphere`, `MakePlane` and `MakeGrid` in `engine/renderer/geometry/primitives.cppm`, returning a
`MeshDescription`. `MakeSphere` exists already and returns the temporary `Mesh` (`geometry/mesh.cppm`): convert it and
delete `Mesh`. The editor's "add cube" uses them later.

The sandbox gets one layer with 10,000 instances and `CameraController`.

## Common mistakes

| Mistake | Result |
|---|---|
| Culling with the unscaled radius | Large objects vanish at the screen's edge |
| Ignoring negative scale | Mirrored parts are drawn inside out |
| Reusing a mesh's range before its upload finished | Another mesh shows the wrong shape, once in a thousand |
| Writing a material record while a frame reads it | Flicker for one frame |
| Building a pipeline in `Render` | A hitch the first time something appears |
| Doing per-instance work in single-threaded code | Fine at 1,000, not at 100,000 |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Handle lookups | O(1) | No | A generation check |
| Instance upload | 64 bytes each | No | The loop is unoptimised; measure |
| Cull, sort, batch | O(instances) | No, after warm-up | Same |
| Records | O(changed) | Only when growing | None |
| Draw calls | O(pipelines × blocks) | No | None |

**Check the Debug frame time with 10,000 instances.** If it's above 16 ms, compile `culling.cpp` and `draw_list.cpp`
with optimisation in Debug builds. They're small, tested, and rarely stepped through.

## Tests

| File | Covers |
|---|---|
| `tests/src/renderer/common/handle_pool_tests.cpp` | Reuse order, stale handles, retirement, the reserved index, random test |
| `tests/src/renderer/common/range_allocator_tests.cpp` | Full, exact fit, merging, random test |
| `tests/src/renderer/common/geometry_pool_tests.cpp` | New block, oversized mesh, free waits for the GPU |
| `tests/src/renderer/common/mirrored_buffer_tests.cpp` | Each slot sees each change exactly once; growth |
| `tests/src/renderer/culling_tests.cpp` | Inside, outside, touching, behind; scaled; camera inside the sphere; same result for 1 and 16 workers |
| `tests/src/renderer/draw_list_tests.cpp` | Batches, order, blended order, empty, one instance, every instance different |
| `tests/src/renderer/math/packing_tests.cpp` | Round trip under 0.01°; axes; tangent sign |
| `tests/src/renderer/gpu_types_tests.cpp` | C++ and Slang sizes and offsets agree |
| `tests/src/renderer/frame_packet_builder_tests.cpp` | Spans stay put; index checks; no allocation after warm-up |
| `tests/src/renderer/renderer_resources_tests.cpp` | Create → loading → ready; update keeps the handle; destroy while loading; failed; each fallback |
| `tests/src/renderer/renderer_gpu_tests.cpp` `[gpu]` | Overlapping meshes, a mirrored mesh, two viewports, resizing one, capture |
| Golden images | `overlapping_cubes.png`, `blended_quads.png`, `missing_mesh.png` |
| `benchmarks/src/renderer/draw_list_benchmarks.cpp` | 1,000, 10,000 and 100,000 instances |

## Done when

- [ ] 10,000 instances draw with no allocation per frame
- [ ] The sandbox contains no graphics types beyond handles
- [ ] Updating a mesh every frame for 1,000 frames shows no flicker and doesn't grow memory
- [ ] Benchmark results are recorded here

**Suggestion:** write the small second backend now, before assets and scenes make it easy to postpone.
