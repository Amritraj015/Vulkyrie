# Phase 10: Hidden objects and the 300 FPS check

**Goal:** the dense scene meets [the speed target](../README.md#the-speed-target).

**You'll see:** the dense scene at 300 FPS, a view of which objects were skipped because something is in front of them,
and a filled-in table of where every part of a millisecond goes.

**Needs first:** phases 8 and 9.

**This phase has a pass or fail at the end.** Steps 1–4 are needed whatever happens. Steps 5–7 are tried one at a time,
and each stays only if it makes the measured frame faster. Step 8 is about memory, not speed. It needs its own plan,
which also names the files that it changes.

## Files

| Action | Files |
|---|---|
| Add | `engine/renderer/passes/depth_pyramid_pass.cppm`, `engine/renderer/shaders/depth_pyramid.slang` |
| Change | `engine/renderer/passes/{select_objects_pass,depth_pass,lighting_pass}.cppm`, `engine/renderer/shaders/select_objects.slang`, `engine/renderer/object_selection.{cppm,cpp}`, `engine/renderer/renderer_impl.cppm`, `engine/renderer/frame_graph/frame_graph.cppm`, `engine/ui/ui_overlay.cpp`, `benchmarks/src/renderer/scene_benchmarks.cpp`, `docs/renderer/frame_graph/frame_graph.md` |

## How it works

In a city street, most of what's in view is behind a house. Phase 6 draws all of it. The depth pass sorts it out per
pixel, but only after every vertex has been processed twice.

```
choose, early:  objects that were visible last frame           → list A
depth:          draw A
pyramid:        smaller and smaller copies of that depth
choose, late:   test EVERY object on screen against the pyramid
                  visible, and not drawn yet                   → list B
                  remember for the next frame: visible or not
depth:          draw B
lighting:       draw A and B
```

- **Nothing visible is ever missing.** The second test looks at every object, with this frame's camera, against depth
  that was drawn this frame. The memory from last frame only decides which objects are drawn first.
- **A wrong guess costs time, never correctness.** After a camera cut, list A is useless and list B is long. The picture
  is right.
- **Nothing else is kept between frames:** no old depth, no old matrices. The memory is one bit per object and viewport,
  kept twice: 250 KB for a million objects.

[VTK](https://www.vtk.org/doc/nightly/html/classvtkWebGPUComputeOcclusionCuller.html) and a [talk at Vulkanised
2026](https://vulkan.org/user/pages/09.events/vulkanised-2026/1415-Lucas-Silva-DevshGraphicsProgramming.pptx.pdf) describe
the same method. The talk warns that it's slow on phone GPUs, which matters only if you port there.

## Steps

### 1. Remember what was visible

- Two buffers of bits per (viewport, scene), one bit per instance slot: last frame's, which is read, and this frame's,
  which is written. They swap every frame. They grow with the instance buffer; new bits are 0.
- They live across frames, so the graph imports them, like the instance buffer.
- **An instance slot that's reused keeps its old bit.** That's harmless: the new object may be drawn early for one
  frame.
- Delete both with the viewport or the scene.

### 2. Choose twice

`select_objects.slang` gets two entry points that share every test from phase 6.

- **Early:** if the object's bit is 0, stop before reading anything else. Otherwise test the planes and the size, choose
  the level, and add it to list A.
- **Late:** every object. Test the planes and the size. Test it against the pyramid (step 4). Write its bit. If it's
  visible and its old bit was 0, add it to list B.
- **Both must decide alike which objects "early" drew,** or an object is drawn twice or not at all. Early draws an
  object exactly when its old bit is 1 and it passes the planes and the size. Late reads the *old* bit, so write the new
  bits to a second buffer and swap the two each frame.
- Early and late choose the same level, because they use the same camera.
- The sorted list is shared: late continues where early stopped. The records' counts and the commands are separate.
- With `ViewInfo::OcclusionCulling` off, early takes every object and late does nothing.
- See-through objects aren't tested. The depth test rejects their hidden pixels, and there are few of them.

### 3. The depth pyramid

- Each level is half the size of the one before and keeps the **farthest** of four texels. Depth is reversed, so that's
  the **minimum**.
- **Round sizes with care:** halving an odd size drops a row, and something behind it would disappear. Make level 0 a
  power of two no larger than the image, and read enough texels that every one is covered. At 1920×1080 that's 1024×512,
  and each texel covers up to 3×4.
- It's a transient texture. It's made and used in the same frame.
- **Each level needs its own view and its own storage slot.** `CreateImage` makes one view of all levels, and a shader can
  only write the first level of a view. `VulkanDescriptorHeap::AllocateStorageTexture` takes a view, so it can already give
  each level a slot. Create these views together with the image and free them with it, so that a frame creates none.
- One dispatch per level is simplest. Merging levels into fewer dispatches is worth trying only if the overlay shows
  more than 0.1 ms.

### 4. Test against the pyramid

- Find the rectangle that the object's bounding sphere covers on screen. Choose the level where that's at most 2×2
  texels. Compare the sphere's **nearest** depth with the **farthest** of those texels. The object is hidden if it's
  farther than that.
- **If the sphere crosses the near plane, it's visible.** Its rectangle can't be computed.
- Clamp the rectangle to the screen. An object half outside it must still be tested correctly.
- The same function exists in C++, `IsHidden`, beside the others in `object_selection.cppm`.

**Debug views:** a key freezes the camera used for choosing, so you can fly around and see what's missing. Colours show
list A, list B, and the level of detail. The overlay shows how many objects were hidden.

### 5. Wait for the window image only where it's used

Phase 1 makes the whole frame's GPU work wait until the window has released its image. Only tonemap and UI touch that
image.

- Submit twice: everything up to lighting without a wait, then the window passes with it. The graph already knows which
  pass uses the window image first, so it starts a new [group of
  passes](03-frame-graph-on-vulkan.md#6-parallel-recording-thats-correct), and with it a new list, there. `FrameContext`
  then needs one more list per queue than there are workers.
- The second submit signals the value that the frame slot waits for.
- **Measure it.** [AMD advises](https://gpuopen.com/learn/rdna-performance-guide/) as few submits as possible, and says
  each has a cost on both sides. If the frame isn't faster in a window with VSync off, take it out again.

### 6. Record on several threads

Switch the renderer from `Execute` to `RecordParallel`, which phase 3 made correct. **Measure first:** the GPU writes
the draws, so the CPU records about 20 passes with a few dozen calls. Starting jobs may cost more than it saves. If so,
leave it off and write that here.

**Compare the GPU's time with the profiler off.** While it's on, each list holds timestamps, and the RX 6900 XT's driver
then lets the GPU wait at the end of each list: 18 µs per frame with 16 lists. The `[vulkan]` benchmarks show how to take
the time of a whole frame without the profiler.

### 7. Measure, and spend the budget

Run [the speed check](../testing.md#speed-checks) and fill this in:

| Work | Budget, ms | 1080p: 99 of 100 | 1080p: worst | 1440p: 99 of 100 |
|---|---|---|---|---|
| GPU: update, choose, pyramid, light grid | 0.5 | | | |
| GPU: depth, both halves | 0.6 | | | |
| GPU: lighting | 0.9 | | | |
| GPU: tonemap, lines, UI | 0.2 | | | |
| **GPU: whole frame** | **2.5** | | | |
| CPU: `World::Update` | 0.3 | | | |
| CPU: `Extract` | 0.2 | | | |
| CPU: `Render` | 0.5 | | | |
| **CPU: whole frame, without a game** | **2.5** | | | |
| **Debug: whole frame, CPU and GPU** | **16.7** | | | |

The GPU's limit here is 2.5 ms, not 3.33: 0.8 ms stays free for shadows and anti-aliasing. The CPU's is 2.5 ms, because
the game's 0.8 ms isn't in the benchmark.

**If the GPU is over its budget, look at the counts first.** They say which kind of problem it is:

| The counts show | Try, in this order |
|---|---|
| More than 2 million triangles in the depth pass | Which meshes? Do their levels go low enough (phase 7's warning)? Then `MaxLodErrorPixels` 1.5, then `MinObjectPixels` 2 |
| Few objects hidden | Is list A wrong (a bug), or does the scene have nothing large in front? |
| Lighting over, triangles fine | The number-of-lights view. Then a smaller light format (`R11G11B10Float`: half the size, no alpha, less precision) |
| Depth over, triangles fine | Give positions of far levels fewer bytes. Then draw only list A's large objects early |
| Everything fits alone, but not together | Barriers: are passes waiting that needn't? A capture in Radeon GPU Profiler shows gaps |

**If all of that isn't enough,** the next two steps are larger, and each needs its own plan: running choosing, the
pyramid and the light grid on the compute queue beside the depth pass; or drawing at a lower resolution and scaling up.
Come back to this document with the numbers before starting either.

**If the CPU is over,** something loops over all objects. Find it; don't move it to more threads.

### 8. Turn memory sharing on

**Why this step is needed:** two textures that are never needed at the same time can use the same bytes of GPU memory.
The pool can only hand out a whole texture again, and only for the same description. The graph can already plan places
for textures of any size, but the parts below don't exist, so [phase 3, step
5](03-frame-graph-on-vulkan.md#5-turn-memory-sharing-off) turned sharing off. This is the first phase with large
textures whose lifetimes don't overlap.

It saves GPU memory. It doesn't make a frame faster: planning takes about 4 µs of CPU time per frame with 60 passes in
Release (10.4 instead of 6.3 µs for the whole graph), and the new parts add to that.

**This step needs its own plan before it starts.** The list below is what that plan has to cover, not a finished design,
and Raj answers the questions at the end of this step first.

**Already there, and staying as it is:** the plan of places (`buildAliasingPlan`), the search for the earlier owners of
a resource's bytes in the same frame, and the barriers that wait for them. The graph's tests cover all three on
`MockAliasingBackend`.

**What's missing:**

1. **Blocks of GPU memory.** `Context` needs functions to create and destroy a block, and to create an image or a buffer
   at an offset in one. On Vulkan these are `vmaAllocateMemory`, `vmaCreateAliasingImage2` and
   `vmaCreateAliasingBuffer2`. `vmaAllocateMemory` doesn't accept `VMA_MEMORY_USAGE_AUTO`, which `CreateImage` uses, so
   ask for device-local memory with `preferredFlags`. `DestroyImage` and `DestroyBuffer` free the memory together with
   the object today. For a placed one they must leave the block alone, which they do if its `ImageAllocation` or
   `BufferAllocation` is null.
2. **The size of each block.** The graph packs one block per set of allowed memory types, but only reports the sum of
   all blocks. It must also hand over each block's size, alignment and memory types.
3. **A cache of placed images and buffers,** found by description, block and offset, so that nothing is created in a
   frame that looks like the one before. When a pass is switched on or off, places move and new objects are created. The
   memory stays, so that costs only the calls that create them. If a block must grow, the old block and everything in it
   go through the `DeletionQueue`, because the GPU may still use them.
4. **The wait for the frame before.** The planned barriers only wait for earlier owners in the same frame. The first
   owner of some bytes in a frame must also wait for whoever used them last in the frame before, and nothing remembers
   that for a block. `AppendBarrier` in `FrameGraphTexture` and `FrameGraphBuffer` only adds the pool's last user if
   `Before` is empty. A texture can take over some of its bytes from this frame and the rest from the last one, so for a
   placed one both waits must be combined.
   - Vulkan requires a memory dependency between two uses of the same bytes if one of them writes, and an image must
     then start from the layout `Undefined` ([Memory
     Aliasing](https://docs.vulkan.org/spec/latest/chapters/resources.html#resources-memory-aliasing)). The planned
     barriers already start from that layout.
5. **Room between images and buffers.** A buffer and an image that are neighbors in a block may need to be
   `bufferImageGranularity` bytes apart. It's 1 on the RX 6900 XT, and 64 on the software driver that the tests can use.
   The planner doesn't know which resource is a buffer. Round `Size` and `Alignment` up to it in
   `GetImageMemoryRequirements` and `GetBufferMemoryRequirements`. Those run once per registered description, so this
   costs nothing per frame.
6. **Buffers that the CPU reads or writes must stay out of the plan.** The driver is asked about the buffer, and doesn't
   know its `Domain`, so its allowed memory types don't keep it apart from textures. Two frames can also be in progress
   at once, and the CPU would overwrite bytes that the GPU still reads.
7. **`Acquire` in `FrameGraphTexture` and `FrameGraphBuffer`** takes the placed image or buffer instead of asserting.
8. **No result that nobody reads.** `buildAliasingPlan` also adds up `PeakLiveBytes`, `UnaliasedBytes` and
   `ResourceCount` in every frame, and only tests read them. Calculate them when somebody asks for the report.
9. **A frame that runs out of memory.** If a block can't be created, the frame takes the path of [phase 3, step
   9](03-frame-graph-on-vulkan.md#9-the-triangle-as-a-pass), like a texture that can't be created.
10. **The statistics.** `RendererStatistics::TransientBytes` must count the blocks too.

Then set `kHasMemoryAliasing` to `true` in `vulkan_backend.cppm`, and in `MockParallelBackend`, so that the graph's
benchmarks measure the plan again.

**Tests that the plan must contain:**

- The tests in `frame_graph_resource_tests.cpp` that only call `Compile` since phase 3, step 5 also call `Execute`, so
  real `FrameGraphTexture`s and `FrameGraphBuffer`s are placed.
- The first owner of some bytes waits for their last owner in the frame before, also if it shares only a part of them.
- Two frames that look the same create nothing in the second one.
- A block that grows is freed only after the GPU is finished with it.
- `[gpu]`: two textures of different sizes in the same bytes give the right picture, with validation on. Leave out one
  barrier between them on purpose, as [phase 3, step 10](03-frame-graph-on-vulkan.md#10-time-and-label-every-pass) does,
  to find out whether validation notices a missing wait between two objects in the same bytes. If it doesn't, write
  that here, because a clean run then says nothing about these barriers.

**Measure it.** Run `scene_benchmarks` at 3840×2160 with sharing off and with sharing on, take the numbers after the
first 200 frames, and write them here:

| | Sharing off | Sharing on |
|---|---|---|
| `TransientBytes` | | |
| GPU: whole frame, 99 of 100 | | |
| CPU: `Render`, 99 of 100 | | |

- **Don't use the report's `SavedBytes()`.** It compares with a frame that reuses nothing at all, so it also counts what
  the pool saves today by handing out whole textures again.
- **Watch the GPU time.** [A driver can ask for an image to have memory of its
  own](https://docs.vulkan.org/refpages/latest/refpages/source/VkMemoryDedicatedRequirements.html), because it may be
  faster, and VMA does what it asks. Textures that share memory can't have that. The RX 6900 XT's driver doesn't ask for
  it at any size, but another one may. It never requires it for the kind of image that the engine creates.
- **Expect little in this phase.** At 4K the light texture takes 66 MB, and the only large texture that's finished
  before it starts is the depth pyramid, with about 22 MB. The depth texture is still needed while the light is drawn.
  Measure again whenever a pass adds a large texture, such as shadows, bloom, ambient occlusion or anti-aliasing.

**Questions for Raj, before the plan is written:**

1. **How exact is the wait for the frame before?** Remembering one last use per block is simple and costs almost
   nothing. But then the first pass of a frame waits for the last pass of the frame before that touched the block, and
   the GPU can't work on two frames at once. Remembering the last use per range of bytes avoids that, but the graph must
   compare this frame's places with those of the last frame. Suggestion: per range.
2. **What happens to the pool?** With sharing on, it would only hand out what the plan leaves out. It can stay for
   those, or everything can go through blocks. Suggestion: keep it.

## Common mistakes

| Mistake | Result |
|---|---|
| Keeping the nearest depth in the pyramid | Visible objects disappear |
| Drawing only what was visible last frame | Objects pop in one frame late when you turn |
| Writing the new bit where late still reads the old one | Objects drawn twice, or missing every other frame |
| Halving odd sizes | A thin row of hidden objects that aren't hidden |
| Judging by the average | The slow frames you feel are not in it |
| Measuring with validation, the overlay or VSync on | Numbers that mean nothing |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Choosing twice | On the GPU, O(instances), about 1.3 times phase 6's | No | None |
| Depth pyramid | One small dispatch per level, 11 at 1080p | From the transient pool | None |
| Bits | 250 KB per viewport for a million objects | When growing | None |
| Second submit | One more `vkQueueSubmit2` | No | One thread-id comparison |

## Tests

| File | Covers |
|---|---|
| `tests/src/renderer/object_selection_tests.cpp` | Add `IsHidden`: in front, behind, partly behind, exactly at the depth, crossing the near plane, half off screen, larger than the screen, smaller than a texel |
| `tests/src/renderer/depth_pyramid_tests.cpp` `[gpu]` | Every level against a C++ version, for sizes 1×1, 5×3, 1920×1080, 2560×1440 |
| `tests/src/renderer/hidden_objects_gpu_tests.cpp` `[gpu]` | The camera moves through a wall for 100 frames: with and without `OcclusionCulling`, every frame is the same picture. The same for a camera cut, a resize, objects that move out from behind the wall, one that's added in the open, and a slot that's reused |
| | No object is in both lists. Behind a full-screen wall, only the wall is drawn from the second frame on |
| | Two viewports with different cameras don't disturb each other |
| `tests/src/renderer/renderer_impl_tests.cpp` | Add, if step 5 stays: only the second submit waits for the window image, and the slot waits for the second |
| Existing | All golden images pass with `OcclusionCulling` on and off |

Run once with GPU-assisted validation.

## Done when

- [ ] The table above is filled in, and 99 of 100 frames meet the target on the CPU and on the GPU, in Release
- [ ] Debug with validation off meets 16.7 ms in the same scene
- [ ] No frame of the 3,000 takes more than 6.7 ms
- [ ] Steps 5 and 6 are each decided by a measurement, written here
- [ ] Textures share memory: `kHasMemoryAliasing` is `true` on Vulkan, and the numbers of step 8 are written here
- [ ] Turning `OcclusionCulling` off never changes a picture
