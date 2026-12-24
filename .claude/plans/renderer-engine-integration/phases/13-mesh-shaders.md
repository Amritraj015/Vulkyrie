# Phase 13: Mesh shaders

**Goal:** find out whether drawing small clusters of triangles, each tested on its own, is faster than drawing whole
objects.

**You'll see:** the same picture drawn two ways, a debug view colouring each cluster, and a switch between them.

**Needs first:** phase 10. Phases 11 and 12 aren't needed.

**This phase is an experiment with a decision at the end,** and nothing depends on it. Published results show [30–48%
less GPU time](https://interplayoflight.wordpress.com/2025/05/05/meshlets-and-mesh-shaders/), on an NVIDIA card. Yours is
AMD and behaves differently, and phase 10 already skips hidden objects. **It becomes the default only if it's faster on
your RX 6900 XT.** Indexed drawing stays either way, for GPUs without mesh shaders.

**When it can help:** objects that are large and partly hidden. Phase 10 draws all of a building if one window is in
view. If phase 10's counts show few such objects, skip this phase.

## Files

| Action | Files |
|---|---|
| Add | `engine/renderer/passes/{cluster_select_pass,cluster_depth_pass}.cppm`, `engine/renderer/shaders/{cluster_list,cluster_select,cluster}.slang` |
| Change | `engine/rhi/{capabilities,backend_concepts}.cppm`, `engine/vulkan/vulkan_{device_selection,command_list,pipeline_builder}.*`, `engine/renderer/{renderer_impl,gpu_types}.cppm`, `engine/renderer/common/{geometry_pool,instance_table}.cppm`, `engine/renderer/passes/lighting_pass.cppm`, `benchmarks/src/renderer/scene_benchmarks.cpp` |

## How it works

Phase 10's order stays. Between choosing objects and drawing them, two more dispatches choose clusters:

```
early:  objects visible last frame → their clusters → visible last frame, on screen, facing us → list A → depth
        depth pyramid
late:   all objects on screen, not hidden → their clusters → on screen, facing us, not hidden,
                                                              not in list A                    → list B → depth
lighting: draw A and B
```

- **Clusters remember whether they were visible, as objects do:** one bit each, tested and written the same way. It
  needs no old depth and no old matrices.
- **Why test in a compute shader and not in a task shader,** the optional stage in front of a mesh shader? The depth and
  lighting passes need the same list, so testing runs once rather than twice, and one list works on every API.

## Steps

### 1. Turn on mesh shaders

- Enable `VK_EXT_mesh_shader` when present. It's optional: a capability, not a requirement.
- Add `DrawMeshTasksIndirect` to the concept, and `CreateMeshPipeline`.
- `Renderer::SetGeometryPath` takes `Automatic`, `Indexed` or `MeshShaders`. The benchmarks and the overlay switch it.

### 2. Clusters on the GPU

The files have held meshlets for every level of detail since phase 7. Upload them with the mesh, and fill in
`GpuMesh::Meshlets`. It points to a table of `{ first meshlet, meshlet count }` per level, followed by the meshlets.

Check the counts against the GPU's limits when loading. All drivers allow at least 256 vertices and 256 triangles; ours
have 64 and 124.

### 3. List the clusters

A compute pass writes `{ instance, cluster }` pairs, 8 bytes each, for the level of detail that was chosen for the
object. Objects have different numbers of clusters, so first add up the counts (a prefix sum) to know where each
object's go.

### 4. Remember each cluster

- One bit per cluster of each instance, for its most detailed level. `InstanceTable` gives every instance a range of
  bits with a `RangeAllocator` when it's added, and stores where it starts in a second small buffer.
- **A change of level makes the bits belong to other clusters.** That's harmless, like any wrong guess: it only changes
  which of the two lists a cluster is in.
- A million objects with 45 clusters each need about 6 MB. If the bits pass 64 MB, later instances get none and all
  their clusters count as visible last frame.

### 5. Test each cluster

```hlsl
bool IsFacingAway(float3 center, float radius, float3 coneAxis, float coneCutoff, float3 camera)
{
    const float3 toCenter = center - camera;
    return dot(toCenter, coneAxis) >= coneCutoff * length(toCenter) + radius;
}
```

- Transform the sphere by the instance's matrix, with the largest scale. The cone test needs the axis as a direction;
  **skip it for non-uniform scale and for double-sided materials.**
- The planes and the pyramid are tested with phase 10's functions.

### 6. Draw

- One mesh shader group per cluster. It reads the list, then the meshlet, and outputs up to 64 vertices and 124
  triangles.
- Sort clusters into one list per pipeline while testing, with a fixed capacity each.
- **A command can start at most 65,535 groups** ([the guaranteed
  limit](https://docs.vulkan.org/spec/latest/chapters/limits.html)). Issue several, each with its starting offset in a
  push constant, and let the compute pass write 0 for the ones not needed.
- **If a list is full,** drop the rest, count them, and report it. Never write past the end.
- Blended materials stay on the indexed path, because they must be drawn in order.
- Vertex and pixel code come from the same shared files as before, so both paths give the same picture.

### 7. Measure and decide

The dense scene, and two more: few detailed objects (over 20 million triangles before levels of detail), and the inside
of one large building that's a single mesh. [The speed check's](../testing.md#speed-checks) rules apply: Release, no
overlay, a fixed camera path, 3,000 frames, at 1080p and at 1440p.

| Measure | Indexed | Mesh shaders |
|---|---|---|
| GPU time, 99 of 100 frames | | |
| GPU time, worst frame | | |
| Triangles drawn | | |
| CPU time, 99 of 100 frames | | |

Then import the models again with other cluster sizes.
[meshoptimizer](https://github.com/zeux/meshoptimizer#mesh-shading) suggests 64 vertices and 126 triangles for NVIDIA;
for AMD, try 64 and 64, and 128 and 128. It also suggests 64 and 96 as a middle way.

**Write the table and the decision here.** If mesh shaders aren't faster in the dense scene, keep `Automatic` on indexed
drawing.

## Common mistakes

| Mistake | Result |
|---|---|
| Different levels of detail in the early and the late test | Holes where the two lists meet |
| Cone test on mirrored objects | The wrong half disappears. Flip the axis |
| Measuring in a Debug build | Numbers that say nothing about Release |
| Comparing with phase 10's switched-off version | Mesh shaders look better than they are |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Choosing clusters | On the GPU, O(clusters of visible objects) | No | None on the CPU |
| Cluster lists | 8 bytes per cluster, about 8 MB per million | Once per viewport | None |
| Cluster bits | About 6 MB per viewport for a million objects | When growing | None |

## Tests

| File | Covers |
|---|---|
| `tests/src/renderer/cluster_culling_tests.cpp` | The same tests in C++: sphere on each plane, cone at its limit, mirrored, near plane |
| `tests/src/renderer/cluster_gpu_tests.cpp` `[gpu]` | **Both paths give the same image, pixel for pixel within golden tolerance**, on every golden scene |
| | With the camera moving through a wall for 100 frames, culling on and off match in every frame, also while levels of detail change |
| | A full list; more than 65,535 clusters; an instance without bits; a resize; a camera cut; no instances |
| Existing | All golden images pass with either setting |

Run once with GPU-assisted validation.

## Done when

- [ ] Both ways of drawing give the same images
- [ ] The table above is filled in and the default is chosen from it
