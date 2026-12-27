# Phase 3: Frame graph on Vulkan

**Goal:** passes say what they read and write. The graph does all barriers and owns all per-frame textures. Every pass
is timed.

**You'll see:** the same triangle, drawn by a frame graph pass. RenderDoc shows named passes. The log can print each
pass's GPU time.

**Needs first:** phase 2.

**Bugs fixed:** [7](../known-bugs.md#7-no-barrier-between-two-identical-writes),
[8](../known-bugs.md#8-reused-textures-dont-wait-for-the-previous-frame),
[9](../known-bugs.md#9-barriers-name-a-graph-id-not-a-resource),
[10](../known-bugs.md#10-parallel-recording-puts-barriers-last),
[11](../known-bugs.md#11-memory-sharing-is-on-but-asserts), and the frame graph part of
[12](../known-bugs.md#12-templates-that-dont-compile-once-used).

**This is the phase to be slowest and most careful in.** A mistake here doesn't fail; it flickers on someone else's
machine. Read [`docs/renderer/frame_graph/frame_graph.md`](../../../../docs/renderer/frame_graph/frame_graph.md) first.

## Files

| Action | Files |
|---|---|
| Add | `engine/rhi/rendering_types.cppm` (load and store actions, attachments, barriers with real resources), `engine/renderer/common/gpu_profiler.cppm`, `engine/renderer/passes/triangle_pass.cppm`, `engine/vulkan/vulkan_conversions.{cppm,cpp}`, `engine/vulkan/vulkan_timestamp_pool.{cppm,cpp}` |
| Change | `engine/renderer/frame_graph/*`, `engine/renderer/common/{transient_pool,device,frame_context}.cppm`, `engine/rhi/{barrier_types,backend_concepts}.cppm`, `engine/vulkan/vulkan_{command_list,backend}.*`, `engine/vulkan/vulkan_renderer.cpp`, `engine/core/types/application_types.cppm`, `engine/rhi/rhi_types.cppm`, `engine/application/{device_creation_info.cppm,application.cpp}`, `README.md`, `tests/CMakeLists.txt`, the mocks, `docs/renderer/frame_graph/frame_graph.md` |

## Steps

### 1. Make the resource types compile

- `FrameGraphTexture` and `FrameGraphBuffer` use `Device::Transients()` and `Device::GetTransientRegistry()`.
- Add `template class` lines for `FrameGraph`, `FrameGraphTexture`, `FrameGraphBuffer`, `ShaderModuleCache` and
  `PipelineCache` with `VulkanBackend` in `vulkan_renderer.cpp`. The next mismatch then fails the build, not the first
  use.
- Return `frame_graph_resource_tests.cpp` to the build: remove its `list(REMOVE_ITEM ...)` from `tests/CMakeLists.txt`.

### 2. Barriers that name real resources

The core keeps planning with ids; that's what makes it fast and testable. `FrameGraph<B>` converts on the way out:

```cpp
template <typename B> struct ImageBarrier final {
    typename B::Image Image;
    ResourceUsage Before;
    ResourceUsage After;
    bool Discard = false;      // the old contents don't matter
};
```

- A resource type provides `AppendBarrier(BarrierBatch<B> &, const ResourceBarrier &) const`. `ResourceEntry` stores it
  as one function pointer, like the existing hooks.
- `BarrierBatch<B>` holds two vectors that keep their capacity, so nothing allocates after warm-up.
- `VulkanCommandList::EmitBarriers` fills `VkImageMemoryBarrier2` and `VkBufferMemoryBarrier2` arrays on the stack (32
  at a time) and calls `vkCmdPipelineBarrier2` once per batch.

`vulkan_conversions` maps the engine's flags to Vulkan's:

| Engine | Vulkan | Watch out |
|---|---|---|
| `PipelineStage::None` | `VK_PIPELINE_STAGE_2_NONE` | Waits for nothing |
| `AccessFlags::ShaderSampledRead` | `SHADER_SAMPLED_READ` | |
| `AccessFlags` that write | The write bit **and** its read bit for blending and depth tests | A blend reads what it writes |
| `ImageLayout::ShaderReadOnly` on depth | `DEPTH_READ_ONLY_OPTIMAL` | Depends on the format |
| `ImageLayout::General` | `GENERAL` | |

Test the table for every enum value. A missing case must fail the test, not return 0.

### 3. Barriers between writes

Fix `buildBarriers` as in [bug 7](../known-bugs.md#7-no-barrier-between-two-identical-writes). `IsWriteAccess` goes in
`barrier_types.cppm`, as one mask of all writing flags.

### 4. Barriers between frames

`TransientPool` hands out real images through phase 1's `CreateImage`. What's missing is that it must remember each
image's last usage.

1. `EntryState` gets `FinalUsage`: what the resource's last pass in this frame does with it. `buildBarriers` already
   ends with this value for every entry.
2. `Acquire(id, lifetime, finalUsage)` returns the image and the usage stored in the pool entry, then stores
   `finalUsage`.
3. When the graph emits a transient's **first** barrier, it uses the returned usage's stages and access as `Before`,
   with `Layout = Undefined` and `Discard = true`.

- Store `finalUsage` at acquire, not at release. `Record` acquires everything before any pass runs, so at release it
  would be too late for a second user in the same frame. Acquires happen in first-use order, so the stored value is
  always the right predecessor's.
- A brand-new image has no usage to wait for.
- A barrier covers everything submitted earlier on the same queue, including the previous frame. That's why no semaphore
  is needed.

### 5. Turn memory sharing off

Set `VulkanBackend::kHasMemoryAliasing = false`. Whole-image reuse through the pool stays.

Later, if `FrameGraphAliasingReport` shows it would save more than about 64 MB at 4K: add `CreateHeap`, and
`CreateImage` at an offset in a heap (`vmaCreateAliasingImage2`), and cache images by (descriptor, heap, offset) so
nothing is created per frame.

### 6. Import with a known state

```cpp
struct ImportState final {
    ResourceUsage Initial;   // how it was last used, before this frame
    ResourceUsage Final;     // how it must be left
};

template <...> FrameGraphHandle<T> Import(StaticString name, const Descriptor &, T &&resource, const ImportState &state);
```

`FrameGraphTexture<B>::Wrap(image)` makes one from an existing image, and `FrameGraphBuffer<B>::Wrap(buffer)` does the
same for a buffer. The graph adds the final barriers after the last pass. Phase 6 imports the buffer that holds every
object this way: it lives across frames, so its `Initial` is how the frame before left it.

**The window image:**

```cpp
const ImportState window{
    .Initial = { .Stages = PipelineStage::ColorAttachmentOutput, .Access = AccessFlags::None, .Layout = ImageLayout::Undefined },
    .Final = { .Stages = PipelineStage::None, .Access = AccessFlags::None, .Layout = ImageLayout::Present },
};
```

**`Initial.Stages` must not be `None`.** The submit waits for the window to release the image, at `ALL_COMMANDS`. A
barrier that starts at no stage isn't connected to that wait, so the layout change could happen while the image is still
on screen. Naming a stage the wait covers connects them.

### 7. Attachments

Passes stop calling `vkCmdBeginRendering`. They declare:

```cpp
builder.SetColorAttachment(0, data.Color, { .Load = LoadOp::Clear, .Store = StoreOp::Store, .Clear = glm::vec4(0.0f) });
builder.SetDepthAttachment(data.Depth, { .Load = LoadOp::Clear, .Store = StoreOp::DontCare, .ClearDepth = 0.0f });
```

- Declaring an attachment also declares the write, with the right usage. A pass can't forget it.
- Before the body, the graph emits barriers, calls `BeginRendering`, and sets the full viewport and scissor. After it,
  `EndRendering`. Bodies only bind and draw.
- `StoreOp::DontCare` for depth that nothing reads later saves memory bandwidth.
- Two attachments of different sizes in one pass is an assert.
- Compute and copy passes declare no attachments and get no rendering scope.

### 8. The triangle as a pass

```cpp
template <RendererBackend B>
void AddTrianglePass(FrameGraph<B> &graph, FrameGraphHandle<FrameGraphTexture<B>> &window, TransientTextureID depth, typename B::Pipeline pipeline) {
    struct PassData {
        FrameGraphHandle<FrameGraphTexture<B>> Color, Depth;
        typename B::Pipeline Pipeline;
    };

    const PassData &data = graph.template AddPass<PassData>(
        "Triangle",
        [&](auto &builder, PassData &pass) {
            pass.Color = builder.SetColorAttachment(0, window, { .Load = LoadOp::Clear });
            pass.Depth = builder.SetDepthAttachment(builder.template Create<FrameGraphTexture<B>>("Depth", depth), { .Load = LoadOp::Clear });
            pass.Pipeline = pipeline;
        },
        [](const PassData &pass, FrameGraphPassContext<B> &context) {
            context.Commands.BindPipeline(pass.Pipeline);
            context.Commands.Draw(3, 1, 0, 0);
        });

    window = data.Color;
}
```

- The execute function can't capture, so the pipeline travels in the pass data.
- Register the depth descriptor at startup and again when the size changes, not every frame.
- **On resize, old sizes leave unused images in the pool.** Call `TransientPool::TrimUnused(8)` once per frame; nothing
  calls it today.
- Record with `Execute()`: one thread, barriers in place.
- Delete `RecordTriangle`, `VulkanContext::GetGraphicsPipeline()`, the depth image in `RendererImpl`, and the last
  hand-written barrier.

### 9. Parallel recording that's correct

`Record` and `RecordParallel` run bodies first and emit every barrier afterwards. Replace that:

1. Split the execution order into consecutive groups, `min(passes, workers)` of them.
2. A worker takes a group, begins a list from **its own** pool, and for each pass records barriers, begin rendering,
   body, end rendering.
3. The lists are stored by group number and submitted in that order.

`FrameContext` gains `BeginList(worker, queue, group)`, which hands out a new list each time. `Lists(queue)` returns
them in group order. **A pool is still reset only once per frame, on the first list a worker takes from it.** Resetting
it again would erase the worker's earlier groups. `Execute` becomes the same code with one group. `FrameGraph::Submit`
is removed; the renderer submits.

The renderer keeps using `Execute` until phase 10 measures whether parallel is faster. **The fix is made now** because
it changes the command list interface that every later pass uses.

### 10. Time and label every pass

`GpuProfiler<B>`: one timestamp pool per frame slot.

- Write a timestamp before and after each pass. Reset the pool at the start of the frame.
- **Read a slot's results right after waiting for that slot.** The GPU has finished with it, so reading never stalls.
- Multiply by `TimestampPeriodNs`, and mask to `TimestampValidBits`. **On your GPU one queue family has 0 valid bits**,
  meaning no timestamps, so check before timing work on that queue.
- `RendererStatistics` gets a list of `{ name, GPU ms, CPU ms }`. Each number comes in three forms over the last 1,000
  frames: the average, the time that 99 of 100 frames stay under, and the worst. **Don't smooth.** At 300 FPS a slow
  frame every half second disappears in an average, and it's exactly what [the target](../README.md#the-speed-target)
  forbids.
- Keep the last 1,000 values of each in a fixed ring, and sort a copy only when somebody asks. Sorting costs nothing
  while the overlay is closed.

**Labels.** Wrap each pass in `BeginLabel` and `EndLabel` (`vkCmdBeginDebugUtilsLabelEXT` and
`vkCmdEndDebugUtilsLabelEXT`), with the pass's name. The label goes around the pass's barriers too, so a capture shows
which pass a barrier belongs to. Begin and end a label in the same command list, because step 9 records passes into
several.

**One switch controls pass labels and object names.** Labels need it because they run every frame: Mesa's driver, for
one, [allocates a copy of the
text](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.3.2/src/vulkan/runtime/vk_debug_utils.c#L369) at each
begin and frees it at the matching end. Names are cheap, one allocation when the object is created, but only tools and
validation messages show them, so a Release build doesn't need them either.

```cpp
struct GraphicsSettings {
    // ...
    /** @brief Whether tools such as RenderDoc show GPU objects and passes by name: on in Debug builds, off in Release.
     * Always on while validation is on, because its messages use the names.
     * Running an app with `VULKYRIE_DEBUG_NAMES=1` or `VULKYRIE_DEBUG_NAMES=0` overrides it. */
#if defined(VE_DEBUG)
    bool EnableDebugNames = true;
#else
    bool EnableDebugNames = false;
#endif
};
```

- **It travels like the validation switch.** Add `bool EnableDebugNames` to `DeviceCreationInfo`.
  `MakeDeviceCreationInfo` copies it and applies the environment variable, as it does for `VULKYRIE_VALIDATION`.
- **The override is for profiling.** `VULKYRIE_DEBUG_NAMES=1` gives a Release build named objects and passes in a
  RenderDoc capture. Document it in `README.md`, beside `VULKYRIE_VALIDATION`.
- **The switch acts in one place: whether `createInstance` asks for `VK_EXT_debug_utils`.** It asks when
  `EnableDebugNames` or validation is on, and the extension is available. Validation needs it because its messages come
  through the same extension. Change the condition, and its comment, which says names are on in every build. Log the
  "isn't available" warning only when the extension was wanted and is missing, or every Release run would warn about
  something it never asked for.
- **Nothing else stores or checks the switch.** When an instance didn't ask for the extension, `vkGetInstanceProcAddr`
  [returns null for its functions](https://docs.vulkan.org/refpages/latest/refpages/source/vkGetInstanceProcAddr.html), so
  volk's pointers to them are null. `SetDebugName` already returns early on that. `BeginLabel` and `EndLabel` do the
  same, and both test `vkCmdBeginDebugUtilsLabelEXT`. If they tested different things, a list could end a label it never
  began, which is invalid.
- **With validation on, names and labels are on even if the switch is off.** To measure or test with them off, turn off
  both.
- Every `Create*` still takes a name in every build. The switch only decides whether the driver receives it.
- Timestamps don't depend on the switch. GPU times are reported with labels off.

### 11. Count the work

Fill in what `RendererStatistics` declares and nothing sets: passes declared and culled, barrier batches, draw calls,
pipeline binds, transient memory. The command list counts; the frame adds up. Also time each frame as a whole, on the
CPU (from one `Render` to the next) and on the GPU (from the first timestamp to the last), in the same three forms.

### 12. Update the frame graph document

[`frame_graph.md`](../../../../docs/renderer/frame_graph/frame_graph.md): rewrite "Known limitations" (only queue
scheduling and byte offsets remain), and document attachments, imports and recording in groups.

## Common mistakes

| Mistake | Result |
|---|---|
| Importing the window image with stage `None` | Tearing or a validation error on some drivers |
| `Discard = true` on something with contents to keep | Works on some GPUs, garbage on others |
| Forgetting the read bit when blending | Works on some GPUs, wrong on others |
| Resetting a worker's pool for its second group | The first group's commands are gone |
| Reading timestamps before the slot's wait | The CPU stalls, or reads results from an older frame |
| Copying or emitting barriers inside a rendering scope | Invalid. Make it a separate pass |
| Testing different things in `BeginLabel` and `EndLabel` | A label ends that never began. Invalid |
| Turning off `EnableDebugNames` but not validation, then expecting no labels | Labels stay on, and the driver allocates every frame |
| Weakening an existing graph test to pass | The tests are right. Fix the graph |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Converting barriers | O(barriers), one indirect call each | No, after warm-up | Small |
| Extra write barriers | O(accesses) | No | None |
| Last usage in the pool | O(1) per transient | No | None |
| Timestamps | 2 per pass | No | None |
| Frame times | O(passes) to store; O(1,000 log 1,000) per pass while the overlay is open | No | The sort is slower; it only runs with the overlay |
| Labels, on | 2 calls per pass: 0.06 µs in Release (RX 6900 XT) | **Yes**, in the driver: one copy of the text per pass | 0.5 µs per pass; 2.5 µs with validation on |
| Labels, off | 2 branches per pass | No | None |
| Object names, off | None. One branch when an object is created | No | Not applicable: names are on in Debug by default |

## Tests

| File | Covers |
|---|---|
| `tests/src/renderer/frame_graph/frame_graph_tests.cpp` | Add: write → write; read → read; imported initial and final states; attachments declare their usage; size mismatch |
| `tests/src/renderer/frame_graph/frame_graph_resource_tests.cpp` | Back in the build. Add: reuse across frames and within a frame carries the last usage; `TrimUnused` |
| `tests/src/renderer/frame_graph/frame_graph_recording_tests.cpp` | Joined lists equal `Execute`'s events for 1, 2, 7 and 16 workers; one pass; no passes; barriers precede their pass; a worker that records two groups resets its pool once |
| `tests/src/renderer/renderer_impl_tests.cpp` | Add: after a resize, the old depth image is destroyed only after the wait for the slot that last used it ([bug 2](../known-bugs.md#2-deleted-objects-are-freed-before-the-wait)). Replace the test that uses `RecordTriangle` |
| `tests/src/vulkan/conversion_tests.cpp` | Every stage, access and layout value |
| `tests/src/application/device_creation_info_tests.cpp` | Add: `EnableDebugNames` is passed on, is on by default in Debug only, and `VULKYRIE_DEBUG_NAMES` overrides it |
| `tests/src/vulkan/pass_label_tests.cpp` `[gpu]` | Intercept the two Vulkan functions, as `NameRecorder` in `queue_tests.cpp` does. Switch on: every begin has its end in the same list, with the pass's name. Switch off, validation on: the same. Both off: the naming function and the two label functions are null, `SetDebugName` still returns `Successful`, and a frame renders without crashing. Extension not available, by setting the three pointers to null: the same. No validation errors |
| `tests/src/renderer/common/gpu_profiler_tests.cpp` | Valid bits, wrap-around, a queue without timestamps; average, 99 of 100 and worst against hand-made lists of 1, 99, 100 and 1,000 times, with one slow frame among them |
| `tests/src/vulkan/frame_graph_tests.cpp` `[gpu]` | Compute writes a texture, another pass blurs it, a third draws it, for 10 frames with synchronisation validation; a removed barrier **is** reported |
| Golden image | `triangle.png` still matches |

Run the frame graph benchmarks before and after. `Compile` shouldn't get slower by more than a few percent.

## Done when

- [ ] `vkCmdPipelineBarrier2` appears once in the repo, in `EmitBarriers`
- [ ] Synchronisation validation, including at submit, reports nothing, and is shown to work by a test that removes a
      barrier
- [ ] `frame_graph_resource_tests.cpp` is in the build and passes
- [ ] Each pass's GPU time is in `RendererStatistics`
- [ ] A RenderDoc capture shows the object and pass names in a Debug build, and in a Release build with
      `VULKYRIE_DEBUG_NAMES=1`
- [ ] A Release build with neither switch on doesn't ask for `VK_EXT_debug_utils`, and logs no warning about it
- [ ] With `EnableDebugNames` and validation off, a frame allocates nothing after warm-up

**Suggestion for the end of this phase:** set up automated builds. The repo has no `.github/workflows`, and from here on
the `[gpu]` tests can run on the software driver, on any machine.
