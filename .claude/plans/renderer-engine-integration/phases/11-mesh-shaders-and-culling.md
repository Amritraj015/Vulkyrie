# Phase 11: Mesh shaders, culling and parallel recording

**Goal:** draw only the clusters of triangles that can be seen, chosen by the GPU.

**You'll see:** a dense scene running faster, with a debug view colouring each cluster, and a switch between both ways
of drawing.

**Needs first:** phase 9. Phase 10 isn't needed, but makes it easier to look at.

**This phase is an experiment with a decision at the end.** Published results show [30–48% less GPU
time](https://interplayoflight.wordpress.com/2025/05/05/meshlets-and-mesh-shaders/), on an NVIDIA card. Yours is AMD and
behaves differently. **It becomes the default only if it's faster on your RX 6900 XT.** Indexed drawing stays either
way, for GPUs without mesh shaders.

## Files

| Action | Files |
|---|---|
| Add | `engine/renderer/passes/{cluster_cull_pass,depth_pyramid_pass,cluster_depth_pass}.cppm`, `engine/renderer/shaders/{instance_cull,cluster_cull,depth_pyramid,cluster}.slang`, `benchmarks/src/renderer/scene_benchmarks.cpp` |
| Change | `engine/rhi/{capabilities,backend_concepts}.cppm`, `engine/vulkan/internal/vulkan_{device_selection,command_list,pipeline_builder}.*`, `engine/renderer/{renderer_impl,gpu_types,geometry_pool}.cppm`, `engine/renderer/passes/lighting_pass.cppm`, `engine/renderer/frame_graph/frame_graph.cppm` |

## How it works

```
CPU     cull whole objects (phase 6)
GPU     list the clusters of those objects
        test each: off screen? facing away? hidden behind last frame's depth?
          passes → list A            hidden → list B (retry)
        draw A to depth
        build the depth pyramid
        test B against the new pyramid → list C
        draw C to depth
        lighting: draw A and C
```

- **Why test twice?** Last frame's depth is slightly wrong for this frame. Anything it hides by mistake is caught by the
  second test, so nothing visible is ever missing. Mistakes the other way only cost a little drawing.
- **Why cull in a compute shader and not in a task shader,** the optional stage in front of a mesh shader? The depth and
  lighting passes need the same list, so culling runs once rather than twice, and one list works on every API.

## Steps

### 1. Turn on mesh shaders

- Enable `VK_EXT_mesh_shader` when present. It's optional: a capability, not a requirement.
- Add `DrawMeshTasksIndirect` to the concept, and `CreateMeshPipeline`.
- `Renderer::SetGeometryPath` takes `Automatic`, `Indexed` or `MeshShaders`. The benchmarks and the overlay switch it.

### 2. Clusters on the GPU

The files have held meshlets since phase 7. Upload them with the mesh, and fill in `GpuMesh::Meshlets` and
`MeshletCount`.

Check the counts against the GPU's limits when loading. All drivers allow at least 256 vertices and 256 triangles; ours
have 64 and 124.

### 3. List the clusters

A compute pass writes `{ instance, cluster }` pairs, 8 bytes each. Objects have different numbers of clusters, so first
add up the counts (a prefix sum) to know where each object's go.

### 4. Test each cluster

```hlsl
bool IsFacingAway(float3 center, float radius, float3 coneAxis, float coneCutoff, float3 camera)
{
    const float3 toCenter = center - camera;
    return dot(toCenter, coneAxis) >= coneCutoff * length(toCenter) + radius;
}
```

- Transform the sphere by the instance's matrix, with the largest scale. The cone test needs the axis as a direction;
  **skip it for non-uniform scale and for double-sided materials.**
- **Hidden:** find the cluster's rectangle on screen, choose the pyramid level where it covers at most 2×2 texels, and
  compare its nearest depth with the farthest of the four. Skip the test when the sphere crosses the near plane.
- For the first test, use last frame's matrices with last frame's pyramid. On the first frame, after a resize, or after
  a camera cut, treat everything as visible.

### 5. The depth pyramid

- Each level keeps the **farthest** of four texels. Depth is reversed, so that's the **minimum**.
- **Round sizes with care:** halving an odd size drops a row, and something behind it would disappear. Make level 0 a
  power of two no larger than the image, and sample it so every texel is covered.
- It must survive until the next frame, so it's imported, not transient. One per viewport.

### 6. Draw

- One mesh shader group per cluster. It reads the list, then the meshlet, and outputs up to 64 vertices and 124
  triangles.
- Sort clusters into one list per pipeline while culling, with a fixed capacity each.
- **A command can start at most 65,535 groups** ([the guaranteed
  limit](https://docs.vulkan.org/spec/latest/chapters/limits.html)). Issue several, each with its starting offset in a
  push constant, and let the compute pass write 0 for the ones not needed.
- **If a list is full,** drop the rest, count them, and report it. Never write past the end.
- Blended materials stay on the indexed path, because they must be drawn in order.
- Vertex and pixel code come from the same shared files as before, so both paths give the same picture.

### 7. Record on several threads

Switch the renderer from `Execute` to `RecordParallel`, which phase 3 made correct. **Measure first:** with about ten
passes and few draws, starting jobs may cost more than it saves. If so, leave it off and record that here.

### 8. Measure and decide

Three scenes: many small objects, few detailed ones (over 20 million triangles), and a wall hiding most of the scene.
Release build, 1440p, fixed camera path, 1,000 frames.

| Measure | Indexed | Mesh shaders | No occlusion test |
|---|---|---|---|
| GPU time, average | | | |
| GPU time, slowest 1% | | | |
| Triangles drawn | | | |
| CPU time | | | |

Then import the models again with other cluster sizes.
[meshoptimizer](https://github.com/zeux/meshoptimizer#mesh-shading) suggests 64 and 126 for NVIDIA; for AMD, also try 64
and 64, and 128 and 128.

**Write the table and the decision here.** If mesh shaders aren't faster, keep `Automatic` on indexed drawing. The
compute culling can still feed indexed draws, so the work isn't lost.

## Common mistakes

| Mistake | Result |
|---|---|
| Keeping the nearest depth in the pyramid | Visible objects disappear |
| Testing against last frame only | Objects pop in one frame late when you turn |
| Using this frame's matrix with last frame's pyramid | Flicker at the screen's edges |
| Cone test on mirrored objects | The wrong half disappears. Flip the axis |
| Measuring in a Debug build | Meaningless numbers |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Culling | On the GPU, O(clusters of visible objects) | No | None on the CPU |
| Cluster lists | 8 bytes per cluster, about 8 MB per million | Once per viewport | None |
| Depth pyramid | One small dispatch per level | Once per viewport | None |

## Tests

| File | Covers |
|---|---|
| `tests/src/renderer/cluster_culling_tests.cpp` | The same tests in C++: sphere on each plane, cone at its limit, mirrored, near plane |
| `tests/src/renderer/cluster_gpu_tests.cpp` `[gpu]` | **Both paths give the same image, pixel for pixel within golden tolerance**, on every golden scene |
| | With the camera moving through a wall for 100 frames, culling on and off match in every frame |
| | A full list; more than 65,535 clusters; a resize; a camera cut; no instances |
| | Pyramid levels against a C++ version, for sizes 1×1, 5×3, 1920×1080 |
| Existing | All golden images pass with either setting |

Run once with GPU-assisted validation.

## Done when

- [ ] Both ways of drawing give the same images
- [ ] The table above is filled in and the default is chosen from it
- [ ] Whether to record in parallel is decided by a measurement, written here
