# Phase 3: Frame graph on Vulkan

**Goal:** passes say what they read and write. The graph does all barriers and owns all per-frame textures. Every pass
is timed.

**You'll see:** the same triangle, drawn by a frame graph pass. RenderDoc shows named passes. In the sandbox, F3 starts
measuring, and pressing it again prints how long each pass and every other part of the frame took, on the CPU and on the
GPU. F4 does the same for a timeline, which it saves as a file.

**Needs first:** phase 2.

**Bugs fixed:** [7](../known-bugs.md#7-no-barrier-between-two-identical-writes),
[8](../known-bugs.md#8-reused-textures-dont-wait-for-the-previous-frame),
[9](../known-bugs.md#9-barriers-name-a-graph-id-not-a-resource),
[10](../known-bugs.md#10-parallel-recording-puts-barriers-last),
[11](../known-bugs.md#11-memory-sharing-is-on-but-asserts),
[22](../known-bugs.md#22-validation-misses-hazards-between-frames), and the frame graph part of
[12](../known-bugs.md#12-templates-that-dont-compile-once-used).

**This is the phase to be slowest and most careful in.** A mistake here doesn't fail; it flickers on someone else's
machine. Read [`docs/renderer/frame_graph/frame_graph.md`](../../../../docs/renderer/frame_graph/frame_graph.md) first.

The project builds after every step. Add and run [the new benchmark rows](#benchmarks) before step 2. Run the whole test
suite once, after step 12.

## Files

| Action | Files |
|---|---|
| Add, public | `engine/rhi/rendering_types.cppm` (`vulkyrie.rhi.rendering_types`), `engine/core/debug/profile_times.{cppm,cpp}` (`vulkyrie.core.debug.profile_times`), `engine/renderer/common/pass_timer.cppm` (`vulkyrie.renderer.common.pass_timer`). List them in `engine/rhi.cppm`, `engine/core.cppm` and `engine/renderer.cppm` |
| Add, private | `engine/renderer/passes/triangle_pass.cppm` (`vulkyrie.renderer.renderer_impl:internal.passes.triangle_pass`), `engine/core/debug/{profiler_core,profile_trace}.{cppm,cpp}` (`vulkyrie.core.debug.profiler:internal.profiler_core` and `:internal.profile_trace`), `engine/vulkan/vulkan_timestamp_pool.{cppm,cpp}` (`vulkyrie.vulkan.vulkan_renderer:internal.vulkan_timestamp_pool`) |
| Add, sandbox | `examples/sandbox/src/frame_times_layer.cppm` (`sandbox.frame_times_layer`) |
| Change, renderer | `engine/renderer/frame_graph/*` and `resources/*`, `engine/renderer/{renderer,renderer_impl,renderer_statistics}.cppm`, `engine/renderer/common/{device,frame_context,resource_lifetime,transient_pool}.cppm` |
| Change, RHI | `engine/rhi/{backend_concepts,barrier_types,device_creation_info,rhi_types,viewport_types}.cppm` |
| Change, Vulkan | `engine/vulkan/vulkan_{backend,command_list,context,device_selection,queue,renderer}.*`, `engine/vulkan/vulkan_utilities.cppm` |
| Change, application | `engine/application/{engine.cpp,device_creation_info.cppm,engine_arguments.cppm}`, `engine/main/main.cpp`, `examples/sandbox/src/sandbox_application.cppm` |
| Change, core and jobs | `engine/core/debug/profiler.{cppm,cpp}`, `engine/core/types/{application_types,static_string}.cppm`, `engine/core/vulkyrie_macros.hpp`, `engine/jobs/job_system.cpp` |
| Change, build | `CMakePresets.json`, `CMakeLists.txt`, `cmake/VulkyrieLibrary.cmake`, `engine/{core,jobs,memory,renderer,vulkan}/CMakeLists.txt`, `tests/CMakeLists.txt`, `benchmarks/CMakeLists.txt` |
| Change, tests | `tests/support/mock_backend.cppm`, `tests/support/profiler_session.cppm` (new, `tests.support.profiler_session`), `tests/src/vulkan/headless_renderer.cppm` (new, `tests.vulkan.headless_renderer`), and the test and benchmark files that each step names |
| Change, documents | `docs/core/profiler.md` (new), `docs/renderer/frame_graph/frame_graph.md`, `docs/architecture.md`, `README.md`, `CLAUDE.md`, `benchmarks/README.md`, `.claude/rules/{renderer,testing}.md`, `.claude/commands/{verify,compare-benchmarks}.md`, and in this plan's folder `{known-bugs,portability}.md` |

## Steps

### 1. Make the resource types compile

**Status: done**, 2026-12-29.

- `FrameGraphTexture` and `FrameGraphBuffer` (`engine/renderer/frame_graph/resources/`) use `Device::Transients()` and
  `Device::GetTransientRegistry()`, in the code and in the comment that names `GetRegistry()`.
- Add `template class` lines for `FrameGraph`, `FrameGraphTexture` and `FrameGraphBuffer` with `VulkanBackend` in
  `vulkan_renderer.cpp`. The next mismatch then fails the build, not the first use. Delete the two `static_assert`s on
  `FrameGraphResourceType` there and their comment: the new lines check more.
- **Those lines don't cover member templates.** `AddPass`, `Create`, `Import` and step 8's attachment functions compile
  only where something calls them, which is the triangle pass and the tests.
- Return two files to their builds by removing the `list(REMOVE_ITEM ...)` and its comment:
  `frame_graph_resource_tests.cpp` (`tests/CMakeLists.txt`) and `pooled_transients_benchmarks.cpp`
  (`benchmarks/CMakeLists.txt`). Remove the line about the first from `.claude/rules/testing.md`, and the sentence
  "Before this wiring existed..." from its first test.

### 2. Barriers that name real resources

**Status: done**, 2026-12-29.

The core keeps planning with ids; that's what makes it fast and testable. `FrameGraph<B>` converts on the way out.
In `engine/rhi/barrier_types.cppm`, beside `ResourceUsage`:

```cpp
/** @brief One image going from one use to the next. If `Before.Layout` is `Undefined`, its old contents don't matter. */
template <typename TImage> struct ImageBarrier final {
    TImage Image{};
    ResourceUsage Before{};
    ResourceUsage After{};
};

/** @brief The same for a buffer, which has no layout. */
template <typename TBuffer> struct BufferBarrier final {
    TBuffer Buffer{};
    ResourceUsage Before{};
    ResourceUsage After{};
};
```

- **They're templates on the handle, not on the backend.** A backend is defined after its command list, so a command
  list can't name it. The four mock backends also share their command lists.
- **There's no discard flag.** `Undefined` already says it, and two ways to say one thing can disagree. Delete
  `ResourceBarrier::AliasingTransition` too; only the core and the mock use it. A Direct3D 12 backend sets its own flag
  when it sees `Undefined`.

**From the graph to the command list:**

1. `BarrierBatch<B>` (`frame_graph_context.cppm`) holds a vector of `ImageBarrier<typename B::Image>` and one of
   `BufferBarrier<typename B::Buffer>`. Each reserves 32 and keeps what it grows to, so nothing allocates after warm-up.
2. A resource type provides `void AppendBarrier(const ResourceBarrier &, BarrierBatch<B> &) const`. The concept
   `HasAppendBarrier` goes beside `HasPreRead`, and `ResourceEntry` stores the function as one pointer, null if the type
   has none.
3. Before each pass the graph empties the batch, calls the hook for every planned barrier, and hands both vectors to
   `EmitBarriers`. An empty batch calls nothing.

- **A barrier for a type without the hook is an assert if the backend has `kHasExplicitBarriers`.** The hook is
  optional, so a signature that's slightly off would otherwise just lose the barriers.
- The graph calls `EmitBarriers` on every backend. One without explicit barriers does nothing in it. `MockBackend` is
  such a backend, but it still records the calls, because its tests count them.

**`VulkanCommandList::EmitBarriers(images, buffers)`** fills `VkImageMemoryBarrier2` and `VkBufferMemoryBarrier2` arrays
on the stack, up to 64 of each per `vkCmdPipelineBarrier2`. More than 64 means a second call, which is fine: after step
3 the barriers of one pass are all about different resources.

- Both queue families are `VK_QUEUE_FAMILY_IGNORED`. A barrier covers all mips and layers, or the whole buffer.
- The aspect is color, or depth for a depth format, or depth **and** stencil for a format with both: [Vulkan requires
  both](https://docs.vulkan.org/refpages/latest/refpages/source/VkImageMemoryBarrier2.html) unless
  `separateDepthStencilLayouts` is on, which the engine doesn't ask for.
- `ReadbackImage` uses it too: a `BufferBarrier` from `{ Copy, TransferWrite }` to `{ Host, HostRead }`.

**The conversions** are `ToVk...` functions in `vulkan_utilities.cppm`, beside the others.

- **Stages and access have the same names in Vulkan, one to one.** `PipelineStage::X` is `VK_PIPELINE_STAGE_2_X_BIT` and
  `AccessFlags::X` is `VK_ACCESS_2_X_BIT`. Only endings differ: `_BIT_EXT` for `TaskShader` and `MeshShader`, `_BIT_KHR`
  for `RayTracingShader` and everything with `AccelerationStructure`. `None` is 0. Use one `constexpr` array indexed by
  bit and a loop over the set bits. A bit without an entry asserts.
- **The conversion never adds a flag.** Vulkan gets what the pass declared. An attachment reads as well as writes, and
  step 8 declares both.
- **Name only stages that are turned on.** Tessellation, geometry, mesh and ray tracing stages need features the engine
  doesn't enable, so a barrier naming one is invalid today. `AllGraphics` and `AllCommands` are always allowed.

| `ImageLayout` | `VkImageLayout` | Note |
|---|---|---|
| `Undefined` | `UNDEFINED` | Only in `Before`. In `After` it's an assert: [a barrier can't end there](https://docs.vulkan.org/refpages/latest/refpages/source/VkImageMemoryBarrier2.html) |
| `General` | `GENERAL` | |
| `ColorAttachment`, `DepthStencilAttachment` | `ATTACHMENT_OPTIMAL` | [Any attachment, whatever its format](https://docs.vulkan.org/refpages/latest/refpages/source/VkImageLayout.html) |
| `DepthStencilReadOnly`, `ShaderReadOnly` | `READ_ONLY_OPTIMAL` | Read-only attachments and sampled images, also of any format |
| `TransferSource`, `TransferDestination` | `TRANSFER_SRC_OPTIMAL`, `TRANSFER_DST_OPTIMAL` | |
| `Present` | `PRESENT_SRC_KHR` | |

So a layout never depends on the format. Write it as a `switch` without a `default`, so a missing case fails the build.
Phase 4's descriptors must name the layout this function returns for `ShaderReadOnly`.

**The concept and both mock command lists change in the same commit.** The table in
[portability.md](../portability.md#how-operations-map) already has the operations of the steps below. `Counts` needs no
row there, because the engine counts by itself and calls no graphics API. Over the phase, the concept gains:

| Step | Added |
|---|---|
| 2 | `EmitBarriers(std::span<const ImageBarrier<Image>>, std::span<const BufferBarrier<Buffer>>)`, instead of today's |
| 8 | `BeginRendering`, `EndRendering`, `SetViewport`, `SetScissor`; `Extents` on an image, an `Extent3D` as `VulkanImage` has already |
| 9 | `BindPipeline`, `Draw` |
| 10 | The type `TimestampPool` with `Create`, `Read`, `Reset`; `WriteTimestamp`, `BeginLabel`, `EndLabel` |
| 11 | `Counts` |

- `MockCommandList` also writes every call, in order, into a list of strings, `Commands`: `Begin` first, then for
  example `BindPipeline(3)` and `Draw(3, 1, 0, 0)`, and `End` last. `Begin` empties it.
  `MockQueue::Submit` copies the strings to `MockDisplay` if the list has them, so renderer tests can read them.
- `BarrierBatches` keeps its text. `e<n>` becomes the image's id. The types in `frame_graph_test_support.cppm` get an
  `AppendBarrier` that puts the graph's entry id there, so today's expected strings stay. It prints the discard part
  when `Before.Layout` is `Undefined` and `Before.Stages` isn't `None`.
- `MockSilentCommandList` gets empty `VE_INLINE` functions.
- `MockImage` gets `Extents`, filled in by `CreateImage` and by the swapchain's `Acquire` (step 8).

### 3. Barriers between writes

**Status: done**, 2026-12-29.

Three fixes in `buildBarriers`:

1. **Skip a barrier only if the usage stays the same and doesn't write**
   ([bug 7](../known-bugs.md#7-no-barrier-between-two-identical-writes)). `IsWriteAccess` goes in `barrier_types.cppm`,
   as one mask of all writing flags.
2. **One barrier per resource and pass.** A pass that reads and writes one resource has two accesses, and the write
   names a newer version, so match them by entry. Join them with `mergeUsage`, which reports a mistake if they name
   different layouts: an image has one layout during a pass. Two barriers for one image in one batch have no order
   between them.
3. **Skip an access without a usage, and leave the current usage as it is.** Today such a read, after an access with a
   usage, plans a barrier to layout `Undefined`, which Vulkan forbids. The builder's comment already promises no
   barrier. After this, an empty `Before` always means "first use", which step 4 needs. Check this before looking at
   what the resource takes over, so that a takeover's wait goes to the first access that has a usage.

**Change these tests** in `tests/src/renderer/frame_graph/frame_graph_tests.cpp`:

- "Read-modify-write never transitions through undefined": two batches instead of one, because two writes in a row need
  a barrier. The second goes from `ColorAttachment` to `ColorAttachment`.
- "A real read alongside a write is still reported": both accesses name `General`, because two layouts in one pass
  assert.

**Keep the barrier between two reads in different stages.** It looks unnecessary, but the next write waits only for the
last usage, and this barrier is what links the earlier read to it.

### 4. Barriers between frames

**Status: done**, 2026-12-29.

`TransientPool` hands out real images through phase 1's `CreateImage`. What's missing is that it must remember each
image's last usage ([bug 8](../known-bugs.md#8-reused-textures-dont-wait-for-the-previous-frame)).

1. `TransientRequest`, a new struct in `resource_lifetime.cppm`, is what the graph asks the pool for. It has two
   members: `ResourceLifetime Lifetime{}` says when the resource is used, and `ResourceUsage FinalUsage{}` says what
   its last pass in this frame does with it. Every `Acquire` takes it instead of a `ResourceLifetime`. `buildBarriers`
   already ends with the final usage of every entry, so the core returns the whole request from
   `GetTransientRequest(entryID)`, and `FrameGraph::acquireEntry` passes it on.
2. Each pool entry gets a `ResourceUsage LastUsage{}` beside its interval. `acquireFrom` returns the old value in
   `ImageAcquisition` and `BufferAcquisition`, then stores the request's `FinalUsage`. It keeps the old value if
   `FinalUsage` is empty: a user without a usage plans no barrier, so the next one must still wait for the user before
   it. A brand-new image has an empty `LastUsage`: there's nothing to wait for. `RequiresDiscard` stays as it is.
3. The texture uses it in its first barrier. `FrameGraphBuffer` does the same, without the line about the layout:

```cpp
void AppendBarrier(const ResourceBarrier &barrier, BarrierBatch<B> &batch) const {
    ResourceUsage before = barrier.Before;

    // The first use in this frame: wait for whoever had the image last, and drop its contents.
    if (ResourceUsage{} == before) {
        before = mLastUsage;
        before.Layout = ImageLayout::Undefined;
    }

    batch.ImageBarriers.push_back({ .Image = mImage, .Before = before, .After = barrier.After });
}
```

- **`FinalUsage` isn't a member of `ResourceLifetime`.** A lifetime is only positions in the frame, which decide who
  can share a resource. It isn't a parameter of its own either: a resource type that forgot to pass it on would lose
  the wait without an error.
- **Store the usage at acquire, not at release.** The graph acquires everything before any pass runs, so at release it
  would be too late for a second user in the same frame. Acquires happen in first-use order, so the stored value is
  always the right predecessor's. Nor can a barrier look up what the barrier before it did, because step 6 records
  several groups of passes at the same time.
- A barrier covers everything submitted earlier on the same queue, including the previous frame. That's why no semaphore
  is needed.
- `EntryState` stays at 24 bytes, and `ResourceLifetime` at 8. The final usage stays in the core's `mCurrentUsages`,
  which must therefore keep its values from `Compile` until `Reset`.
- `barrier_types.cppm` needs `static_assert(ResourceUsage{} == ResourceUsage{});`, as `Extent2D` has: GCC 16 crashes if
  a file outside the module is the first to use a defaulted `==`.
- **Validation sees a missing wait between frames only if `VulkanQueue::WaitValue` never waits for one value twice**
  ([bug 22](../known-bugs.md#22-validation-misses-hazards-between-frames)). Don't trust a clean run without that.
- **Within a frame, the wait can still be for the wrong resource until step 5.** The core plans a takeover for every
  backend, so `Before` isn't empty when two resources share an image, and the pool's value isn't used.

### 5. Turn memory sharing off

**Status: done**, 2026-12-30.

**Why this step is needed:** `VulkanBackend::kHasMemoryAliasing` is `true`. The graph therefore plans to put textures
whose lifetimes don't overlap into the same bytes of GPU memory. The engine can't do that yet, because it would need
blocks of memory that several textures are placed in, and those don't exist. This causes three problems:

- **Textures and buffers assert.** `FrameGraphTexture::Acquire` and `FrameGraphBuffer::Acquire` assert when the plan
  gives a resource a place in shared memory, and it gives every resource that the graph owns such a place, even if no
  other one uses the same bytes. So a single texture is enough to stop a Debug build ([bug
  11](../known-bugs.md#11-memory-sharing-is-on-but-asserts)).
- **Barriers wait for the wrong texture.** If the plan says that a texture takes over the bytes of another, its first
  barrier waits for that other one. In reality nothing is taken over: the pool hands out a whole image, and a different
  texture may have used that image last. The barrier's `Before` isn't empty, so step 4's wait for the real last user is
  lost, and the GPU can overwrite an image that is still in use. This is the rest of [bug
  8](../known-bugs.md#8-reused-textures-dont-wait-for-the-previous-frame).
- **The plan is wasted work.** The graph makes it in every frame on every backend, and on Vulkan nothing uses it. In a
  graph of 60 passes it takes 5 of 11 µs per frame in Release, and 95 of 202 µs in Debug.

Setting the flag to `false` fixes only the first problem, because the core makes the plan for every backend.

**How this step fixes all three:** a resource only enters the plan if the backend shares memory. Without resources there
is no plan, so nothing is calculated, and no barrier can wait for a planned owner. A first barrier then has an empty
`Before`, and step 4's wait for the real last user is used. The planner, the search for earlier owners and their
barriers stay as they are, so this step makes no extra work for the day when sharing is turned on. The pool still reuses
whole images.

**What to do:**

1. In `vulkan_backend.cppm`, set `kHasMemoryAliasing = false`.
2. In `frame_graph_core.{cppm,cpp}`, give `DeclareResource` a fourth parameter, `const ResourceMemoryRequirements
   &memory`, and add the resource to the plan's list right there, after the line that fills `mEntryStates`:

   ```cpp
   if (memory.Size > 0) {
       mAliasCandidates.push_back(AliasCandidate{
           .EntryIndex = entryID.Get(), .Size = memory.Size, .Alignment = std::max<u64>(memory.Alignment, 1), .MemoryTypeBits = memory.MemoryTypeBits });
   }
   ```

   In its comment, say that a size of 0 keeps a resource out of the plan: an import, a type without
   `GetMemoryRequirements`, and everything on a backend that doesn't share memory.
3. In the same files, `Compile` and `buildAliasingPlan` take no parameters. The list of sizes that `Compile` gets today
   must match the core's own list position by position, and that second list is no longer needed. Remove the parameter
   from the comment on `Compile` too. In `buildAliasingPlan`, replace everything above the comment "Grouped by
   memory-type mask first" with this:

   ```cpp
   // Empty on a backend that doesn't share memory.
   if (mAliasCandidates.empty()) {
       return;
   }

   // A resource that no surviving pass uses takes no memory.
   std::erase_if(mAliasCandidates, [this](const AliasCandidate &candidate) { return mEntryStates[candidate.EntryIndex].FirstUse == UNORDERED; });

   for (AliasCandidate &candidate : mAliasCandidates) {
       const EntryState &state = mEntryStates[candidate.EntryIndex];
       candidate.FirstUse = state.FirstUse;
       candidate.LastUse = state.LastUse;
   }

   mAliasPredecessorBegin.assign(mEntryStates.size(), 0);
   mAliasPredecessorCount.assign(mEntryStates.size(), 0);
   ```

4. In `buildBarriers`, check first whether there are any earlier owners. Without a plan, `mAliasPredecessorCount` is
   empty, and reading it would read outside the list:

   ```cpp
   if (!mAliasPredecessors.empty() && mAliasPredecessorCount[entryIndex] > 0) {
   ```

5. In `frame_graph.cppm`:
   - `declareResource` asks the type for its size, but only if the backend shares memory. An import takes no memory from
     the graph, and its descriptor may be an empty id, on which the registry asserts:

     ```cpp
     ResourceMemoryRequirements memory{};

     // A resource is only planned if the backend shares memory. An import takes no memory from the graph.
     if constexpr (B::kHasMemoryAliasing && HasMemoryRequirements<T, B>) {
         if (isTransient) {
             memory = storage->Resource.GetMemoryRequirements(storage->Descriptor, mDevice);
         }
     }

     const auto declared = mCore.DeclareResource(isTransient, name, producer, memory);
     ```

   - `Compile` only calls `mCore.Compile()`. Delete the loop and the comment above it.
   - Delete `mMemoryRequirements` and the lines that reserve and clear it.
   - In the comment on `GetAliasingReport`, say that everything is 0 on a backend that doesn't share memory.
6. In `resource_entry.cppm`, delete what nothing calls any more: `MemoryRequirementsFn`, `mMemoryRequirementsFn`,
   `getMemoryRequirements`, and the `HasMemoryRequirements` block in `create`. An entry is then 64 bytes, not 72.
7. In `benchmarks/src/renderer/frame_graph/frame_graph_benchmarks.cpp`, correct the comments on `BenchTexture` and its
   `static_assert`. They say that these rows measure the plan. They only do that if the backend shares memory. Keep the
   `static_assert`, because [phase 10, step 8](10-hidden-objects-and-frame-budget.md#8-turn-memory-sharing-on) needs it.

**Change these tests.** Whatever checks the plan must run on a backend that has one. Otherwise it compares 0 with 0, or
fails. Use `AliasingGraphFixture` and `MockAliasedTexture`, and keep the assertions:

- In `tests/src/renderer/frame_graph/frame_graph_tests.cpp`: "Disjoint transient lifetimes share storage", "Overlapping
  transients get separate storage", "Small transients pack into the space a dead large one leaves", "Taking over aliased
  storage emits a discard", "Backends without memory requirements stay out of the plan", "Reset carries no derived state
  into the next frame", "Complex deferred rendering pipeline", and the two tests about memory types with their
  `TypedResource` and `PlanTwoDisjoint`.
  - In "Overlapping transients …" also require a `ResourceCount` of 2, and in "Reset …" one of 1. Both only compare
    numbers that would also be equal without a plan.
- "A backend without memory aliasing is never handed a placement" stays on `MockBackend`. Its last two assertions change
  from the size of two textures to 0, because there is no plan now. Correct the comments here and in "The plan's offsets
  reach the backend at acquire time": they say that every backend has a plan.
- In `tests/src/renderer/frame_graph/frame_graph_resource_tests.cpp`:
  - "Disjoint lifetimes share one pooled image" keeps what it checks about the pool. Its two assertions about the plan
    move to a new test on the backend that shares memory, "Disjoint lifetimes share bytes in the memory plan".
  - "Sizing is exact and reaches the aliasing report" uses the backend that shares memory.
  - These two only call `Compile`. `Execute` would acquire the textures, and `Acquire` asserts on that backend until
    phase 10, step 8.
- In `frame_graph_test_support.cppm`, `RunProbe` gets the backend as a second template parameter, and `MockBuffer`
  becomes a template like `MockPlacedTextureFor`, with `MockAliasedBuffer` for the backend that shares memory.

**Write these tests** in `tests/src/renderer/frame_graph/frame_graph_resource_tests.cpp`:

- **A reused image waits for its real last user.** Two textures of different sizes, the second one starting after the
  first one's last use, in two frames. Fragment shaders sample the first one last, and a compute pass the second one. In
  the second frame, the second texture's first barrier must wait for the compute shader. Without this step it waits for
  the fragment shader, already in the first frame, where there is nothing to wait for.
- **An import stays out of the plan,** also with an empty id as its descriptor. Without this step the registry asserts.

**Then run the benchmarks** in Release, and compare them with the step's column in [the table](#benchmarks).

**Not now:** [phase 10, step 8](10-hidden-objects-and-frame-budget.md#8-turn-memory-sharing-on) builds what's missing
and turns sharing on.

### 6. Parallel recording that's correct

**Status: done**, 2026-12-30.

**Why this step is needed:** `RecordParallel` gives each thread a command list of its own, and each thread records
whichever passes the job system gives it. That goes wrong in two ways ([bug
10](../known-bugs.md#10-parallel-recording-puts-barriers-last)):

- **The barriers are in the wrong place.** `Submit` adds all of them at the end of the first thread's list, after the
  bodies there. A barrier only works between the work it waits for and the pass that needs it. Here the passes in one
  list have no barrier between them, so a pass can use an image that is still being written, or that is in the wrong
  layout.
- **The passes are in the wrong order.** The lists are submitted one after the other, and each holds whichever passes
  its thread got. A pass can therefore run before the one whose result it reads.

Only `Execute` puts each pass's barriers right before it, and it uses one thread. This is how the step fixes it:

- **Passes are recorded in groups of neighbors.** Each group gets a list of its own, and the lists are submitted in the
  order of the groups. Every pass's barriers go into the same list, right before the pass, so they always come after the
  work they wait for. The GPU then gets the same commands as from `Execute`.
- **It's done now, although the renderer keeps using `Execute`** until phase 10 measures whether parallel is faster.
  Every later pass is written against these two functions, so changing them later would mean changing all of those.
- **It comes before steps 7 to 10 because they build on it.** The final barriers (step 7), the drawing around a body
  (step 8), the frame without passes (step 9) and the timing of passes (step 10) all go into the functions that this
  step writes.

**The step also deletes work that every frame pays for and nobody uses:**

- **The access hooks.** Before each pass, the graph tells every resource type what the pass reads and writes (`PreRead`
  and `PreWrite`). Only a test type listens. What other frame graphs do in such hooks is done elsewhere here: the graph
  plans the barriers itself, step 8 begins the drawing into attachments, and from phase 4 on a texture gets its number
  for shaders when it's created. A pass that has to do something before it reads does it in its body.
- **Releasing.** After its last pass, each texture forgets its image. The pool ignores that: it decides who can reuse an
  image by the lifetimes that it gets when the image is acquired, and takes everything back in `ResetFrame`.
- **`FrameGraphPassContext::WorkerIndex`.** No pass reads it. A pass that needs the number of its thread calls
  `JobSystem::CurrentWorkerIndex()`.

**One check goes away with releasing, so a better one replaces it.** Today a pass that uses a texture after the last
pass that declared it gets an empty image, which is easy to notice. Without releasing, it would get an image that
another texture may already be using, and would silently read or overwrite that one's contents. So `ctx.Resources.Get`
checks that the running pass declared the resource.

**All checks of the graph then also work in Release.** Today they are asserts, which a Release build leaves out. There a
wrong graph gives a wrong picture, or reads memory that isn't a resource, and nothing says why. After this step, a
mistake does this:

| Build | What happens |
|---|---|
| Debug | The program logs the mistake and stops at it, as with every assert. The call stack shows the pass |
| Release | The mistake is logged once, not every frame. Nothing of that frame's graph is recorded, `Execute` returns `false`, and the program goes on. The next correct frame is drawn as always |

This costs less than 1 µs per frame with 100 passes ([measured](#benchmarks)), because no check searches
anything. **Every pass has a number, and each handle carries the number of the pass that declared it.** `Get` compares
the two. Numbers aren't repeated from frame to frame, so the same comparison finds a handle that was kept from an
earlier frame.

**What a pass has to do for that:** keep the handle that its own `Read` or `Write` returns, and use that one in its
body. `(void)builder.Read(shadow); data.Shadow = shadow;` is reported, because `shadow` belongs to the pass that created
it.

**What these checks don't find:**

- A pass that declares a read but writes. The graph doesn't see what a body does with a resource. Synchronization
  validation can find it, in Debug.
- A handle of another `FrameGraph`, if this graph has a pass with the same number and a resource with the same id. The
  engine has only one graph. An id that's too high is reported.
- The asserts of `FrameGraphBlackboard` (setting a type twice, or getting one that isn't there) stay asserts.
- **In Release, a body that uses a wrong handle still runs to its end.** It gets an empty resource if the handle is
  empty or old, and a driver may crash on an empty image or buffer. Nothing can stop a body halfway without exceptions.

**What to do:** replace `Execute`, `Record`, `RecordParallel` and `Submit` with two functions. Both must work more than
once on one compiled graph, because the benchmarks record the same graph again and again.

1. In `frame_graph.cppm`, write the two public functions:

   ```cpp
   bool Execute(FrameContext<B> &frame) {
       return record(frame, 1);
   }

   bool RecordParallel(FrameContext<B> &frame) {
       return record(frame, std::clamp(static_cast<u32>(mCore.GetExecutionOrder().size()), 1U, frame.GetWorkerCount()));
   }
   ```

   - `GetWorkerCount()` is already 1 on a backend with `kRecordsInParallel = false`, so no check for it is needed.
   - They return `false` if the graph is invalid. They aren't `[[nodiscard]]`, because about 60 tests ignore the result.
     Ignoring it is safe: the frame's command lists are empty then.
2. Write the private function that both call. It replaces `acquireCreates` and `prepareResources`:

   ```cpp
   bool record(FrameContext<B> &frame, u32 groupCount) {
       VE_MEMORY_SCOPE(MemoryTag::Rendering);

       if (!mCore.IsCompiled()) [[unlikely]] {
           mCore.ReportInvalid("It was recorded before compiling.");
       }

       // A pass may hold an empty handle, so none of them may run.
       if (mCore.IsInvalid()) [[unlikely]] {
           frame.BeginFrame(frame.GetFrameIndex());
           return false;
       }

       const FrameGraphContext<B> context{ mDevice, frame };

       // In first-use order: the pool tells each resource who used its image last, and that may be an earlier pass.
       for (const u32 passIndex : mCore.GetExecutionOrder()) {
           for (const FrameGraphResourceID resourceID : mCore.GetCreates(passIndex)) {
               acquireEntry(mCore.GetEntryID(resourceID), context);
           }
       }

       if (mBarrierBatches.size() < groupCount) {
           mBarrierBatches.resize(groupCount);
       }

       ParallelFor(groupCount, 1, [this, &frame, groupCount](u32 group) { recordGroup(frame, group, groupCount); });

       // A pass used a resource that it didn't declare, so the barriers don't fit what was recorded.
       if (mCore.IsInvalid()) [[unlikely]] {
           frame.BeginFrame(frame.GetFrameIndex());
           return false;
       }

       return true;
   }
   ```

   - `BeginFrame` marks all of the frame's lists as unused, so none of them is submitted. That includes what the caller
     recorded before the graph: it may be in the same list, and can't be taken out alone.
   - Everything is acquired before the first pass is recorded, on the calling thread. The pool has no lock, so only one
     thread may call it.
   - With one group, `ParallelFor` calls the function directly on the calling thread, without creating a job. So
     `Execute` needs no path of its own.
3. Write `recordGroup`, which replaces `invokePassBody`:

   ```cpp
   void recordGroup(FrameContext<B> &frame, u32 group, u32 groupCount) {
       VE_MEMORY_SCOPE(MemoryTag::Rendering);

       const std::span<const u32> order = mCore.GetExecutionOrder();
       const usize begin = order.size() * group / groupCount;
       const usize end = order.size() * (group + 1) / groupCount;

       if (begin == end) {
           return;
       }

       typename B::CommandList &commands = frame.AcquireCommandList(group, QueueType::Graphics);
       FrameGraphResources<B> resources{ mCore, mEntries };
       FrameGraphPassContext<B> passContext{ .Device = mDevice, .Resources = resources, .Commands = commands };

       for (const u32 passIndex : order.subspan(begin, end - begin)) {
           emitBarriers(mCore.GetBarriers(passIndex), mBarrierBatches[group], commands);

           resources.mPassNumber = mCore.GetPassNumber(passIndex);

           const TypedPass &pass = mTypedPasses[passIndex];
           pass.Invoke(pass.Payload, passContext);
       }
   }
   ```

   - One thread records a group from start to end, and it doesn't matter which one. Every index has its own command
     pool, and a pool is reset once per frame, so two groups never touch the same one. `FrameContext::Lists` returns the
     lists in the order of the index, which is the order of the passes.
   - A group without passes takes no command list, so nothing empty is submitted.
   - `VE_MEMORY_SCOPE` is needed here as well as in `record`, because each thread has a tag of its own. Without it,
     memory that a pass allocates on another thread is counted as untagged.
4. Change `emitBarriers` so that it gets the barriers, the batch and the command list. Step 7's final barriers are its
   second caller:

   ```cpp
   void emitBarriers(std::span<const ResourceBarrier> barriers, BarrierBatch<B> &batch, typename B::CommandList &commands) {
       batch.ImageBarriers.clear();
       batch.BufferBarriers.clear();

       for (const ResourceBarrier &barrier : barriers) {
           if (!mEntries[barrier.Entry.Get()].appendBarrier(barrier, batch)) [[unlikely]] {
               mCore.ReportInvalid(
                   std::format("The resource \"{}\" needs a barrier, but its type has no `AppendBarrier`.", mCore.GetEntryName(barrier.Entry)));
           }
       }

       if (!batch.ImageBarriers.empty() || !batch.BufferBarriers.empty()) {
           commands.EmitBarriers(batch.ImageBarriers, batch.BufferBarriers);
       }
   }
   ```

5. Replace `mBarrierBatch` with `std::vector<BarrierBatch<B>> mBarrierBatches`, one per group, because groups fill
   theirs at the same time. It grows to the most groups ever used, so it stops allocating after the first frames. In
   `frame_graph_context.cppm`, declare `struct alignas(VE_CACHE_LINE_SIZE) BarrierBatch`, because threads fill neighbors
   at the same time. That needs `import vulkyrie.jobs.job;`.
6. Delete what the new functions leave over:
   - In `frame_graph.cppm`: `Record`, `Submit`, `releaseAfter`, `Reset(FrameContext<B> &)`, and the imports of
     `vulkyrie.jobs.job` and `vulkyrie.jobs.job_system`. `Reset()` is then the only caller of `resetInternal`, so move
     those lines into it. The assert that compares the frame's worker count with the job system's goes too: a list
     belongs to a group and not to a thread, so a frame may have fewer lists than there are threads.
   - In `frame_graph_core.{cppm,cpp}`: `GetReleases`, `mReleases`, `mReleaseCounts`, and the second half of
     `computeResourceLifetimes`, which fills them.
   - In `pass_node.cppm`: `mReleaseBegin` and `mReleaseCount`. Lower the size check from 56 to 48 bytes, and correct the
     comment above it: 48 bytes are eleven `u32`s and a flag.
7. Delete the access hooks:
   - `HasPreRead` and `HasPreWrite` in `frame_graph_concepts.cppm`.
   - `AccessFn`, `mPreReadFn`, `mPreWriteFn`, `preRead` and `preWrite` in `resource_entry.cppm`, and the two blocks in
     `create` that fill them.
   - `runAccessHooks` in `frame_graph.cppm`.
   - `ResourceAccess::OrderingOnly` in `frame_graph_types.cppm`, and the `orderingOnly` parameter of `registerRead` in
     `frame_graph_core.{cppm,cpp}`. Only the hooks read the flag. The read that a write adds for its order has an empty
     usage, and `buildBarriers` already skips those. Say on `ResourceAccess::Usage` that an empty one plans no barrier
     but still counts for culling and lifetimes.
8. Delete releasing:
   - The requirement for `Release` in `FrameGraphResourceType` (`frame_graph_concepts.cppm`).
   - `Release` in `FrameGraphTexture` and `FrameGraphBuffer`.
   - `ReleaseFn`, `mReleaseFn`, `releaseResource`, `mIsLive` and `isLive` in `resource_entry.cppm`. `acquireResource`
     then only calls `mAcquireFn`, without its `isTransient` parameter: `GetCreates` never returns an import. An entry
     shrinks from 64 to 40 bytes.
   - `anyResourceLive`, `isTransient` and the assert in `Reset` in `frame_graph.cppm`. Keep `EntryState::IsTransient`,
     which `WriteImpl` and `ToDot` read.
9. Delete `FrameGraphPassContext::WorkerIndex` in `frame_graph_context.cppm`.
10. Give every handle the number of its pass. In `frame_graph_types.cppm`:

    ```cpp
    struct FrameGraphUntypedHandle {
        FrameGraphResourceID ID{};
        u32 DeclaredBy = 0;   // the number of the pass whose Builder returned it, or the number that the frame's imports share
        [[nodiscard]] constexpr bool IsValid() const noexcept { return ID.IsValid(); }
    };

    template <typename TResource> struct FrameGraphHandle final : FrameGraphUntypedHandle {
        friend constexpr bool operator==(FrameGraphHandle lhs, FrameGraphHandle rhs) noexcept { return lhs.ID == rhs.ID; }
    };
    ```

    - A handle grows from 4 to 8 bytes. Change the `static_assert` on its size.
    - Two handles are equal if they name the same version, whichever pass declared them.
    - The core takes and returns the untyped handle, in `ReadImpl`, `WriteImpl` and `DeclaredResource`.
11. In `frame_graph_core.{cppm,cpp}`, count the passes:
    - `mImportNumber` starts at 1. The frame's imports carry it, and pass `i` has the number `mImportNumber + 1 + i`,
      which `GetPassNumber(i)` returns.
    - `Reset` adds the number of passes plus 1. Above half of what a `u32` holds, it starts at 1 again. So 0 always
      means an empty handle, and only a handle that is two billion passes old could match again.
    - `IsFromThisFrame(handle)` is one subtraction and two comparisons. The second one looks at the id, for a handle
      that comes from another graph:

      ```cpp
      return handle.DeclaredBy - mImportNumber <= mPassNodes.size() && handle.ID.Get() < mResourceNodes.size();
      ```
12. Add the function that every check calls:

    ```cpp
    void FrameGraphCore::ReportInvalid(std::string_view message) const {
        VASSERT(false, "Invalid frame graph: {}", message);

        // The next frame usually repeats the mistake, and one mistake often causes others.
        if (!mIsInvalid.exchange(true, std::memory_order_relaxed) && !mWasInvalid) {
            VERROR("Invalid frame graph: {} No pass is recorded until this is fixed.", message);
        }
    }
    ```

    - `mIsInvalid` is a `mutable std::atomic<bool>`, because passes that are recorded at the same time report through a
      const graph. `Reset` moves it to `mWasInvalid` and clears it.
    - Every message names the pass and the resource. The callers build it with `std::format`, which allocates, but only
      once there is a mistake.
13. Report these mistakes, and delete the asserts that some of them have today:

    | Where | Mistake | What the caller gets |
    |---|---|---|
    | `FrameGraphResources::Get` | The handle's number isn't the running pass's | The resource. An empty one if the handle is empty or from an earlier frame |
    | `GetDescriptor` and `GetName` in `FrameGraphResources`, `GetResource` and `GetDescriptor` in `FrameGraph` | The handle is empty or from an earlier frame. A pass may look up what another pass declared, because neither changes | An empty one |
    | `Read`, `Write` | The handle is empty, from an earlier frame, or names a version that another pass has written since | An empty handle |
    | `Read` | The pass creates the resource itself | An empty handle |
    | `mergeUsage` | A pass uses one resource in two layouts, or on two queues | The handle |
    | `AddPass` | Called in the setup of another pass, or after `Compile` | Empty pass data. The setup doesn't run |
    | `Import` | Called after `Compile` | An empty handle |
    | `record` | The graph isn't compiled | `false` |
    | `emitBarriers` | A resource needs a barrier, but its type has no `AppendBarrier` and the backend has explicit barriers | `false`, from `Execute` |

    - `appendBarrier` in `resource_entry.cppm` returns whether the barrier was added or isn't needed.
    - `passCreatesResource` first compares the resource's producer with the pass. Usually they differ, and then it
      searches nothing.
    - `mergeUsage` becomes a private member, so that it can report. **It must ignore an empty usage.** The read that
      `Write` adds for its order has one, and it says `Graphics` for the queue only because that is the default. Without
      this, a pass on the compute queue that reads a resource and then writes it would be reported for using two queues.
14. In `resource_lifetime.cppm`, add `static_assert(ResourceLifetime{} == ResourceLifetime{});` after the type. The
    tests below compare two lifetimes, and without this line GCC 16 crashes on `frame_graph_tests.cpp`.
15. Correct the comments that describe what's gone:
    - in `frame_graph.cppm`: on the class, `AddPass`, `Import`, `Compile`, `Reset` and `GetResource`;
    - in `frame_graph_concepts.cppm`: on `HasPlacedAcquire` and `FrameGraphResourceType`;
    - in `frame_graph_context.cppm`: on both contexts;
    - in `frame_graph_core.cppm`: on `EntryState`, which says "six trampoline pointers", and on `EntryState::LastUse`;
    - in `frame_graph_resources.cppm` and `resource_entry.cppm`: on the class and on `GetResource`;
    - in `frame_graph_texture.cppm` and `frame_graph_buffer.cppm`: on the class;
    - in `frame_context.cppm`: say "group" where it says "worker", also in the parameter of `AcquireCommandList`;
    - in `mock_backend.cppm`: on `MockParallelBackend`;
    - in `.claude/rules/renderer.md`: graph-owned resources are acquired from `TransientPool<B>`, not released to it.
16. In `frame_graph_benchmarks.cpp`, delete `BenchTexture::Release` and "Record + Submit (serial)". Rename "Record +
    Submit (parallel)" to "RecordParallel 41 passes", without its call to `Submit`. Correct the comments on `Backend`
    and on the command list per worker. Add "Execute 40 passes that look up 3 resources each", which measures `Get`.
17. In `pooled_transients_benchmarks.cpp`, use `MockParallelBackend`. The list of `MockBackend` writes every command
    down as text, and the row would measure that too.

**Change the mocks:**

- In `tests/support/mock_backend.cppm`, rename `MockContext::Lifecycle` to `Acquisitions`. It returns only the events
  that start with `Acquire`.
- In `frame_graph_test_support.cppm`, delete `Release` from every mock type, and `Released`, `PreRead`, `PreWrite`,
  their counters and `mExtent` from `MockTexture`. Delete the two `static_assert`s about the hooks.
  `frame_graph_tests.cpp` has two more types with a `Release`.
- Turn `MockPodTexture` into the template `MockPodTextureFor<B>` with an `AppendBarrier`, and keep `MockPodTexture` as
  its name for `Backend`. A new test below and step 10 need it on `MockParallelBackend`.
- Replace `LifetimeReachableThroughConst` with a concept that asks for `Acquire`: a pass gets a `const` resource and
  must not be able to acquire it. Check in the same place that the graph can.

**Change these tests** in `tests/src/renderer/frame_graph/`:

| Test | Change | Why |
|---|---|---|
| "Read and Write operations", "Multi-version resource has a single lifetime", "Diamond resource lifetimes" | Instead of the `Release` events, compare `Request.Lifetime` of each texture with its first and last pass | The lifetime is what the pool goes by. It names the pass, which an event didn't |
| "Record and Submit split runs every pass" | Call `Execute`. Rename it to "Execute acquires everything and runs every pass" | The split is gone |
| "Parallel recording runs every pass exactly once" | Remove the call to `Submit` | `RecordParallel` does everything |
| "Read-modify-write never transitions through undefined" | Remove the two checks of the hooks' counters. The checks of the barriers stay | The hooks are gone |
| "A pass cannot drive a resource's lifetime" | Use the new concept, for a `const` texture and for one that isn't | A pass can't acquire |

In `frame_graph_tests.cpp`, also correct the headings "Access hooks and barriers" and "Compile / Record / Submit".

**Delete these tests,** because what they check is gone:

- "Access hooks fire for every declared access".
- "A real read alongside a write is still reported". "Reading and writing one resource in a pass makes one barrier"
  checks the same for barriers.
- "Release clears the handle so a stale bind is visible" in `frame_graph_resource_tests.cpp`. The new check in `Get`
  replaces it.

"Handles and ids are zero-cost strong types" expects a handle of 8 bytes instead of 4.

**Write these tests** in the new file `tests/src/renderer/frame_graph/frame_graph_recording_tests.cpp`, with the new
`RecordingBackend` from `frame_graph_test_support.cppm`: `MockBackend` that records in parallel. Every list has its own
`Begin` and `End`, so leave those two out before joining the lists, or they never equal the one list of `Execute`.

- The joined lists equal what `Execute` records, for 1, 2, 7 and 16 groups, also with one pass and with fewer passes
  than groups.
- Each pass comes right after its barriers.
- A graph without passes records nothing.
- A compiled graph can be recorded twice. The benchmarks do that.
- A single group is recorded on the calling thread, both when the frame allows only one and when there's only one pass.
- On `MockParallelBackend`, `RecordParallel` with 32 passes in 8 groups allocates nothing after two frames.
- A pass gets every resource that it created, read or wrote, and `Execute` and `RecordParallel` return `true`. It can
  look up the descriptor and the name of a resource that it didn't declare. The handle of a read equals the one it was
  given.

**Write this test** in `frame_graph_tests.cpp`: a pass on the compute queue reads a resource and then writes it. That
plans one barrier, and isn't a mistake.

**Write these tests** in the new file `tests/src/renderer/frame_graph/frame_graph_core_tests.cpp`. It has to join the
module `vulkyrie.renderer.frame_graph.frame_graph`, because the core is private:

- A handle carries the number of the pass that declared it, and an import's belongs to no pass.
- A handle is only from the frame that declared it, also when every frame declares the same graph.
- A handle from a larger graph, whose id is too high for this one, isn't from this frame.

**Write these tests** in the new file `tests/src/renderer/frame_graph/frame_graph_misuse_release_tests.cpp`. All of it
is inside `#if !defined(VE_DEBUG)`, like `tests/src/jobs/job_misuse_release_tests.cpp`, because a Debug build stops at
the first mistake:

- Every mistake in the table of item 13, except the missing `AppendBarrier`, with `Execute` and with `RecordParallel`.
  The frame records nothing, also not what the caller recorded before the graph. No pass runs if the mistake was made
  while declaring. The log names the mistake once for three wrong frames in a row, and again after a correct frame in
  between. The correct frame is recorded as always. To read the log, switch the logger to its file and back.
- The missing `AppendBarrier` needs `MockAliasingBackend`, which has explicit barriers, and only `Execute`.
- 40 passes make a mistake at the same time in `RecordParallel`: one line in the log.

**Check by hand in Debug,** because no test can: that each of these mistakes stops the program with the right message.
Run each in a process of its own.

### 7. Import with a known state

**Status: done**, 2026-12-30.

**Why this step is needed:** the graph plans a barrier from how a resource was used before. For its own textures it
knows that. For an imported image it knows nothing, so two barriers are missing or wrong:

- **The first one waits for nothing.** The window's image comes from the window system, and the window must have
  released it before a pass draws into it. A buffer that lives across frames, such as phase 6's buffer of all objects,
  must wait for the frame before.
- **There's no last one.** The window's image must be in the layout `Present` when it's presented, and the headless
  image must be ready to be copied. No pass does that, because it isn't the work of any pass.

`RecordTriangle` writes both barriers by hand today, so step 9 can't delete it before the graph can do them.

**What to do:** give `Import` both states, how the resource arrives and how it must be left. The core stores them and
plans the barriers.

1. In `frame_graph_types.cppm`, add this after `ResourceAccess`:

   ```cpp
   struct ImportState final {
   public:
       ResourceUsage Initial{};   // what its last user did with it. With the layout Undefined, an image's old contents are lost
       ResourceUsage Final{};     // what its next user will do with it. Empty: it stays as its last pass leaves it
   };
   ```

2. In `frame_graph_core.{cppm,cpp}`, replace `DeclareResource` with one function for each kind of resource:

   ```cpp
   [[nodiscard]] DeclaredResource DeclareTransient(StaticString name, FrameGraphPassID producer, const ResourceMemoryRequirements &memory);
   [[nodiscard]] DeclaredResource DeclareImport(StaticString name, const ImportState &state);
   ```

   One call then gives an import its state. With a second call for the state, forgetting it would compile, and the first
   barrier would wait for nothing.

   - `DeclareTransient` is `DeclareResource` without the `bool`. A transient always has a producer, so its handle always
     carries `GetPassNumber(producer.Get())`.
   - `DeclareImport` stores the state in a new list, `mImports`:

     ```cpp
     FrameGraphCore::DeclaredResource FrameGraphCore::DeclareImport(StaticString name, const ImportState &state) {
         VE_MEMORY_SCOPE(MemoryTag::Rendering);

         const auto entryID = FrameGraphResourceEntryID{ static_cast<u32>(mEntryStates.size()) };

         mEntryStates.push_back(EntryState{ .IsTransient = false });
         mImports.push_back(Import{ .EntryID = entryID, .State = state });

         const FrameGraphResourceID resourceID = createResourceNode(name, entryID, FrameGraphPassID{});

         return DeclaredResource{ .EntryID = entryID, .Handle = { .ID = resourceID, .DeclaredBy = mImportNumber } };
     }
     ```

3. In the same files, add the private members that this needs, and the function that returns the final barriers:

   ```cpp
   struct Import final {
   public:
       FrameGraphResourceEntryID EntryID{};
       ImportState State{};
   };

   std::vector<Import> mImports;    // every import of this frame
   usize mFinalBarrierBegin = 0;    // where the final barriers begin in mBarriers

   [[nodiscard]] VE_INLINE std::span<const ResourceBarrier> GetFinalBarriers() const {   // public
       return std::span{ mBarriers }.subspan(mFinalBarrierBegin);
   }
   ```

   - The constructor reserves `config.ExpectedResources` for `mImports`, so that a frame allocates nothing.
   - `Reset` clears `mImports` and sets `mFinalBarrierBegin` to 0. Without the 0, `GetFinalBarriers` would start behind
     the end of the emptied `mBarriers`.
4. In `buildBarriers`, start each import from its `Initial`, right after the line that fills `mCurrentUsages`:

   ```cpp
   for (const Import &import : mImports) {
       mCurrentUsages[import.EntryID.Get()] = import.State.Initial;
   }
   ```

   At the end, after the loop over the passes, plan the way to every `Final`. `transition` follows step 3's rules, so an
   import that is already there gets no barrier:

   ```cpp
   mFinalBarrierBegin = mBarriers.size();

   for (const Import &import : mImports) {
       if (ResourceUsage{} != import.State.Final) {
           transition(import.EntryID.Get(), import.State.Final);
       }
   }
   ```

5. In `frame_graph.cppm`, change `Import`. Below the check for a call after `Compile`, which stays:

   ```cpp
   template <FrameGraphResourceType<B> T> [[nodiscard]] FrameGraphHandle<T> Import(StaticString name, T &&resource, const ImportState &state) {
       VE_MEMORY_SCOPE(MemoryTag::Rendering);

       // ... the check from step 6

       auto *storage = mArena.template Emplace<FrameGraphResourceStorage<T>>(typename T::Descriptor{}, std::forward<T>(resource));
       const auto declared = mCore.DeclareImport(name, state);

       VASSERT(declared.EntryID.Get() == mEntries.size(), "Frame graph entry arrays fell out of step with the core's entry states.");

       mEntries.push_back(ResourceEntry<B>::template create<T>(storage));

       return FrameGraphHandle<T>{ declared.Handle };
   }
   ```

   - **Don't give the state a default.** Forgetting it would compile, and its barriers would wait for nothing.
   - **The descriptor is gone.** An import has no registered one, so the only one that a caller could pass is an empty
     id, which says nothing. `GetDescriptor` returns an empty one for an import; say that in the comment. It reports no
     error for this, which is [accepted](../known-bugs.md#23-an-import-has-no-descriptor).
6. In the same file, `declareResource` now only serves `Create`. Rename it to `declareTransient`, and remove the
   parameters `isTransient` and `resource`, which are always `true` and `T{}` there. The check of `isTransient` around
   `GetMemoryRequirements` goes too:

   ```cpp
   template <FrameGraphResourceType<B> T>
   [[nodiscard]] FrameGraphUntypedHandle declareTransient(StaticString name, const typename T::Descriptor &descriptor, FrameGraphPassID producer) {
   ```

7. In `recordGroup`, let the last group record the final barriers after its last pass:

   ```cpp
   const std::span<const ResourceBarrier> finalBarriers = group + 1 == groupCount ? mCore.GetFinalBarriers() : std::span<const ResourceBarrier>{};

   if (begin == end && finalBarriers.empty()) {
       return;
   }
   ```

   After the loop over the passes:

   ```cpp
   emitBarriers(finalBarriers, mBarrierBatches[group], commands);
   ```

   They must be recorded even if every pass was culled, or the window's image couldn't be presented in that frame.
   `Execute` and `RecordParallel` always have at least one group, so that group does it.
8. Add `Wrap` to `FrameGraphTexture`, and the same for a buffer to `FrameGraphBuffer`. They make a resource from an
   image or a buffer that something else owns:

   ```cpp
   [[nodiscard]] static FrameGraphTexture Wrap(const typename B::Image &image) {
       FrameGraphTexture wrapped;
       wrapped.mImage = image;

       return wrapped;
   }
   ```

   `RequiresDiscard()` is always true for a wrapped one, even if it holds something to keep, because only its
   `ImportState` says what it holds. Say that in its comment.

**How to choose the two states:**

- **Something that keeps its contents from one frame to the next needs an `Initial` equal to the `Final` of the frame
  before,** and that `Final` must not be empty. With an empty one, how a frame leaves it depends on which passes ran,
  and in a frame that runs none (step 9) it stays at `Initial`. The next frame would then wait for the wrong thing.
  Phase 6 imports the buffer that holds every object this way.
- **Something that lives across frames but starts empty in each one,** such as step 9's headless image, only has to wait
  for the frame before. Its `Initial` names the stages of the last `Final`, any access in it that writes, and the layout
  `Undefined`, which drops the old contents.
- A pass reads a texture's size from `Image().Extents`, which works for imports too.

**Change these tests.** Their assertions stay:

- **Every call to `Import`:** pass a state, `{}` in all of these, and remove the descriptor. There are two in
  `frame_graph_tests.cpp` ("Write-after-read orders a reader before the next writer" and "Imported resources are handed
  an unplaced placement"), one in `frame_graph_resource_tests.cpp` ("An import needs no registered descriptor and stays
  out of the memory plan") and two in `frame_graph_misuse_release_tests.cpp`. **A Debug build skips that last file, so
  only a Release build shows if a call in it is wrong.**
- **Every call to `DeclareResource`:** `frame_graph_core_tests.cpp` has three, two of them for imports.
- **"Recording in parallel allocates nothing once warmed up"** in `frame_graph_recording_tests.cpp`: import something
  with a `Final` in each frame, so that the test also covers the list of imports.
- **`LoggedResource`** in `frame_graph_tests.cpp`: add a constructor that takes the log, because an import is never
  acquired and would have none.

**Write these tests:**

- `tests/src/renderer/frame_graph/frame_graph_tests.cpp`: an import goes from `Initial`, through its passes, to `Final`;
  the same if every pass is culled or there is none; with an empty `Final` it stays as its last pass leaves it; it
  follows step 3's rules; its state doesn't carry over into the next frame. `LoggedResource` shows whole barriers.
- `tests/src/renderer/frame_graph/frame_graph_recording_tests.cpp`: the final barriers are recorded once, after every
  pass, in the last list, for several numbers of groups and passes. Without passes, there's one list with only them.
- `tests/src/renderer/frame_graph/frame_graph_resource_tests.cpp`: wrapped images and buffers are used as they are, and
  cost the graph no memory.

### 8. Attachments

**Status: done**, 2026-12-30.

**Why this step is needed:** a pass that draws has to do two things that must agree. It declares the write, so that the
graph plans the barriers. And it calls `vkCmdBeginRendering` with the same images, in the layout that those barriers end
in, and says what the images hold at the start and at the end. If every pass did both by hand, they could disagree: a
forgotten read flag or a wrong layout works on one GPU and gives garbage on another.

So a pass declares each attachment once, and the graph does the rest:

- **One declaration gives both the barrier and the drawing,** so they can't disagree.
- **The graph begins and ends the drawing,** because barriers must come before it. Vulkan doesn't allow them while a
  pass is drawing.
- **The graph decides whether an image is kept after the pass.** It knows each resource's last use. If a pass decided
  it and were wrong, the image would hold garbage on some GPUs, and nothing would report it.
- **Bodies only bind and draw.** They never call `vkCmdBeginRendering`, and they don't need the images at all.

It comes before step 9 because the triangle is the first pass that needs it.

**What to do:** give the builder two functions, which a pass uses like this:

```cpp
data.Color = builder.AddColorAttachment(data.Color, { .Load = LoadOp::Clear, .ClearColor = glm::vec4(0.0f) });
data.Depth = builder.SetDepthAttachment(data.Depth, { .Load = LoadOp::Clear, .ClearDepth = 0.0f });
```

**The shared types,** in `engine/rhi/`:

1. Create `rendering_types.cppm`, and export it from `engine/rhi.cppm`. Delete the commented-out `LoadOp` and `StoreOp`
   in `rhi_types.cppm`.

   ```cpp
   enum class LoadOp : u8 { Load, Clear, DontCare };
   enum class StoreOp : u8 { Store, DontCare };   // the graph decides it, never a pass

   struct ColorAttachmentOptions final {
       LoadOp Load{ LoadOp::Clear };
       glm::vec4 ClearColor{ 0.0f };
   };

   struct DepthAttachmentOptions final {
       LoadOp Load{ LoadOp::Clear };
       f32 ClearDepth{ 0.0f };   // the far end: depth is reversed
   };

   template <typename TImage> struct ColorAttachment final {
       const TImage *Image{ nullptr };
       ColorAttachmentOptions Options{};
       StoreOp Store{ StoreOp::Store };
   };

   template <typename TImage> struct DepthAttachment final {
       const TImage *Image{ nullptr };   // null for a pass without depth
       DepthAttachmentOptions Options{};
       StoreOp Store{ StoreOp::Store };
   };

   template <typename TImage> struct RenderingInfo final {
       Extent2D Extents{};
       std::span<const ColorAttachment<TImage>> Colors{};   // a shader's output number is the place in here
       DepthAttachment<TImage> Depth{};
   };
   ```

2. Add `ScissorRect` to `viewport_types.cppm`: `i32 X, Y` and `u32 Width, Height`, all 0 by default.
3. In `backend_concepts.cppm`, ask the command list for `BeginRendering(const RenderingInfo<Image> &)`,
   `EndRendering()`, `SetViewport(const ViewportRect &)` and `SetScissor(const ScissorRect &)`. Ask an image for
   `Extents`, an `Extent3D`. `VulkanImage` has it already.

**The Vulkan side,** in `engine/vulkan/`:

4. Add `ToVkAttachmentLoadOp` and `ToVkAttachmentStoreOp` to `vulkan_utilities.cppm`, each a `switch` without a
   `default`.
5. Add `BeginRendering`, `EndRendering` and `SetScissor` to `VulkanCommandList`, which has `SetViewport` already. One
   function in the `.cpp` describes an attachment, for color and for depth:

   ```cpp
   [[nodiscard]] VkRenderingAttachmentInfo
   toVkAttachment(const VulkanImage &image, ImageLayout layout, LoadOp load, StoreOp store, VkClearValue clearValue) {
       VASSERT(1 == image.Mips && 1 == image.Layers, "An attachment must have one mip and one layer: its view covers the whole image.");

       return {
           .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
           .pNext = VK_NULL_HANDLE,
           .imageView = image.ImageViewHandle,
           .imageLayout = ToVkImageLayout(layout),
           .resolveMode = VK_RESOLVE_MODE_NONE,
           .resolveImageView = VK_NULL_HANDLE,
           .resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
           .loadOp = ToVkAttachmentLoadOp(load),
           .storeOp = ToVkAttachmentStoreOp(store),
           .clearValue = clearValue,
       };
   }
   ```

   ```cpp
   void VulkanCommandList::BeginRendering(const RenderingInfo<VulkanImage> &info) {
       std::array<VkRenderingAttachmentInfo, kMaxColorAttachments> colors;
       VkRenderingAttachmentInfo depth;

       VASSERT(info.Colors.size() <= colors.size(), "A pass has too many color attachments.");

       for (usize i = 0; i < info.Colors.size(); ++i) {
           const auto &[image, options, store] = info.Colors[i];
           const VkClearValue clear{ .color = { .float32 = { options.ClearColor.r, options.ClearColor.g, options.ClearColor.b, options.ClearColor.a } } };

           colors[i] = toVkAttachment(*image, ImageLayout::ColorAttachment, options.Load, store, clear);
       }

       const bool hasDepth = nullptr != info.Depth.Image;

       if (hasDepth) {
           const auto &[image, options, store] = info.Depth;

           depth = toVkAttachment(
               *image, ImageLayout::DepthStencilAttachment, options.Load, store, { .depthStencil = { .depth = options.ClearDepth, .stencil = 0 } });
       }

       const VkRenderingInfo renderingInfo{
           .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
           .pNext = VK_NULL_HANDLE,
           .flags = 0,
           .renderArea = { .offset = { .x = 0, .y = 0 }, .extent = { .width = info.Extents.Width, .height = info.Extents.Height } },
           .layerCount = 1,
           .viewMask = 0,
           .colorAttachmentCount = static_cast<u32>(info.Colors.size()),
           .pColorAttachments = colors.data(),
           .pDepthAttachment = hasDepth ? &depth : VK_NULL_HANDLE,
           .pStencilAttachment = VK_NULL_HANDLE,
       };

       vkCmdBeginRendering(mVkCommandBufferHandle, &renderingInfo);
   }

   void VulkanCommandList::EndRendering() {
       vkCmdEndRendering(mVkCommandBufferHandle);
   }

   void VulkanCommandList::SetScissor(const ScissorRect &rect) {
       const VkRect2D scissor{ .offset = { .x = rect.X, .y = rect.Y }, .extent = { .width = rect.Width, .height = rect.Height } };

       vkCmdSetScissor(mVkCommandBufferHandle, 0, 1, &scissor);
   }
   ```

   - The two layouts are the ones that the graph's barriers end in. `ToVkImageLayout` makes both `ATTACHMENT_OPTIMAL`.
   - The assert is there because an image's view covers all of it, and a pass draws into one mip of one layer. It also
     catches an image that was never filled in, because that one has 0 mips.

**The graph's core,** in `engine/renderer/frame_graph/frame_graph_core.{cppm,cpp}`. Both functions are public there,
because `FrameGraph<B>` calls them:

6. Add `HasContents`, for the check of `LoadOp::Load` in item 10. A version that a pass produced holds something, unless
   this same pass created it. A version without a producer is an import, and its `Initial` layout says it:

   ```cpp
   bool FrameGraphCore::HasContents(const PassNode &passNode, FrameGraphResourceID resourceID) const {
       if (mResourceNodes[resourceID.Get()].mProducer.IsValid()) {
           return !passCreatesResource(passNode, resourceID);
       }

       const auto import = std::ranges::find(mImports, GetEntryID(resourceID), &Import::EntryID);

       return import != mImports.end() && ImageLayout::Undefined != import->State.Initial.Layout;
   }
   ```

7. Add `GetStoreOp`. An import is always kept, because something outside the graph owns it. A resource of the graph is
   kept only if a later pass uses it. A culled pass doesn't count, because lifetimes are worked out after culling:

   ```cpp
   [[nodiscard]] VE_INLINE StoreOp GetStoreOp(u32 passIndex, FrameGraphResourceEntryID entryID) const {
       const EntryState &state = GetEntryState(entryID);

       return !state.IsTransient || state.LastUse > mPassNodes[passIndex].mExecutionIndex ? StoreOp::Store : StoreOp::DontCare;
   }
   ```

   An image that a later pass only clears is kept too, although nobody needs it. That wastes a little memory bandwidth
   and is never wrong.

**The typed graph,** in `engine/renderer/frame_graph/`:

8. Add the concept `HasImage` to `frame_graph_concepts.cppm`. The builder's functions need it, because
   `frame_graph.cppm` can't name `FrameGraphTexture`, whose file imports it:

   ```cpp
   template <typename T, typename B>
   concept HasImage = requires(const T &resource) {
       { resource.Image() } -> std::same_as<const typename B::Image &>;
   };
   ```

   Its comment must say that `Image()` returns the same object before and after `Acquire`, because the graph keeps a
   pointer to it. `FrameGraphTexture` does, and the resource stays at its place in the frame arena until `Reset`.
9. In `frame_graph.cppm`, store what each pass draws into. Add this to the private part of `FrameGraph`:

   ```cpp
   static constexpr ResourceUsage kColorAttachmentUsage{ .Stages = PipelineStage::ColorAttachmentOutput,
                                                         .Access = AccessFlags::ColorAttachmentRead | AccessFlags::ColorAttachmentWrite,
                                                         .Layout = ImageLayout::ColorAttachment };
   static constexpr ResourceUsage kDepthAttachmentUsage{ .Stages = PipelineStage::EarlyFragmentTests | PipelineStage::LateFragmentTests,
                                                         .Access = AccessFlags::DepthStencilAttachmentRead | AccessFlags::DepthStencilAttachmentWrite,
                                                         .Layout = ImageLayout::DepthStencilAttachment };

   template <typename TOptions> struct DeclaredAttachment final {
   public:
       const typename B::Image *Image = nullptr;   // in the frame arena, filled in when recording starts
       FrameGraphResourceEntryID Entry{};          // for GetStoreOp
       TOptions Options{};
   };

   std::vector<DeclaredAttachment<ColorAttachmentOptions>> mColorAttachments;   // of all passes, one after the other
   ```

   `TypedPass` gets its range in that list, and its depth attachment:

   ```cpp
   u32 ColorBegin = 0;
   u32 ColorCount = 0;
   DeclaredAttachment<DepthAttachmentOptions> Depth{};   // without an image if the pass has no depth
   ```

   - **The usages always contain the read,** because blending, the depth test and `LoadOp::Load` all read. Without it, a
     pass could read an image before the writes of the pass before are visible.
   - The constructor reserves `config.ExpectedPasses` for `mColorAttachments`, and `Reset` clears it. It allocates
     nothing after the first frames, and a color attachment takes 32 bytes.
   - `Builder` needs its pass's `TypedPass`. Add a `TypedPass &mTypedPass` to it, and declare `struct TypedPass;` at the
     top of `FrameGraph`, before `public:`, because `Builder` comes before the struct.
   - In `AddPass`, set the range before the setup runs, and pass the element on:

     ```cpp
     typed.ColorBegin = static_cast<u32>(mColorAttachments.size());
     mTypedPasses.push_back(typed);

     mCore.SetInSetup(true);
     Builder builder{ *this, passNode, mTypedPasses.back() };
     ```

     The reference stays valid during the setup, because a pass can't be added inside another one.
10. Add the two functions to `Builder`. Like `Write`, both are `[[nodiscard]]` and return the pass's own handle to the
    new version. Each declares the write itself, so no pass can forget it. The place of a color attachment is the number
    of the shader's output, so the first call is for output 0:

    ```cpp
    template <FrameGraphResourceType<B> T>
        requires HasImage<T, B>
    [[nodiscard]] FrameGraphHandle<T> AddColorAttachment(FrameGraphHandle<T> handle, const ColorAttachmentOptions &options = {}) {
        if (kMaxColorAttachments == mTypedPass.ColorCount) [[unlikely]] {
            reportAttachment("has too many color attachments");
            return {};
        }

        const FrameGraphHandle<T> written = writeAttachment(handle, kColorAttachmentUsage, options.Load);

        if (!written.IsValid()) [[unlikely]] {
            return {};
        }

        const auto *image = &mFrameGraph.GetResource(written).Image();

        if (std::ranges::contains(mFrameGraph.colorAttachments(mTypedPass), image, &DeclaredAttachment<ColorAttachmentOptions>::Image)) [[unlikely]] {
            reportAttachment("adds the same color attachment twice");
            return {};
        }

        mFrameGraph.mColorAttachments.push_back({ .Image = image, .Entry = mFrameGraph.mCore.GetEntryID(written.ID), .Options = options });
        ++mTypedPass.ColorCount;

        return written;
    }

    template <FrameGraphResourceType<B> T>
        requires HasImage<T, B>
    [[nodiscard]] FrameGraphHandle<T> SetDepthAttachment(FrameGraphHandle<T> handle, const DepthAttachmentOptions &options = {}) {
        if (nullptr != mTypedPass.Depth.Image) [[unlikely]] {
            reportAttachment("sets its depth attachment twice");
            return {};
        }

        const FrameGraphHandle<T> written = writeAttachment(handle, kDepthAttachmentUsage, options.Load);

        if (!written.IsValid()) [[unlikely]] {
            return {};
        }

        mTypedPass.Depth = { .Image = &mFrameGraph.GetResource(written).Image(),
                             .Entry = mFrameGraph.mCore.GetEntryID(written.ID),
                             .Options = options };

        return written;
    }
    ```

    Both use these private functions of `Builder`:

    ```cpp
    template <typename T> [[nodiscard]] FrameGraphHandle<T> writeAttachment(FrameGraphHandle<T> handle, const ResourceUsage &usage, LoadOp load) {
        // `Write` reports a handle that is empty or from an earlier frame.
        if (LoadOp::Load == load && mFrameGraph.mCore.IsFromThisFrame(handle) && !mFrameGraph.mCore.HasContents(mPassNode, handle.ID)) [[unlikely]] {
            reportAttachment("loads an attachment that nothing has drawn into. Use `Clear` or `DontCare`");
        }

        return Write(handle, usage);
    }

    void reportAttachment(std::string_view mistake) const {
        mFrameGraph.mCore.ReportInvalid(std::format("The pass \"{}\" {}.", mFrameGraph.GetPassName(mPassNode.GetPassID()), mistake));
    }
    ```

    Mistakes go to `ReportInvalid`, like in [step 6](#6-parallel-recording-thats-correct), so that a Release build
    finds them too. One image for color and depth needs no check here, because `Compile` already reports a resource in
    two layouts.
11. Begin and end the drawing in `recordGroup`, around the call of the pass's body:

    ```cpp
    const TypedPass &pass = mTypedPasses[passIndex];
    const bool draws = pass.ColorCount > 0 || nullptr != pass.Depth.Image;

    if (draws) {
        beginRendering(passIndex, commands);
    }

    pass.Invoke(pass.Payload, passContext);

    if (draws) {
        commands.EndRendering();
    }
    ```

    The barriers come before this, because `emitBarriers` runs first. Compute and copy passes have no attachments, so
    nothing is called for them. These are the two private functions that this and item 10 need:

    ```cpp
    void beginRendering(u32 passIndex, typename B::CommandList &commands) {
        const TypedPass &pass = mTypedPasses[passIndex];
        const std::span declared = colorAttachments(pass);
        const Extent2D extents = declared.empty() ? pass.Depth.Image->Extents : declared.front().Image->Extents;

        std::array<ColorAttachment<typename B::Image>, kMaxColorAttachments> colors;
        DepthAttachment<typename B::Image> depth;
        bool sameSize = true;

        for (usize i = 0; i < declared.size(); ++i) {
            const auto &[image, entryID, options] = declared[i];

            colors[i] = { .Image = image, .Options = options, .Store = mCore.GetStoreOp(passIndex, entryID) };
            sameSize = sameSize && extents == Extent2D{ image->Extents };
        }

        if (nullptr != pass.Depth.Image) {
            const auto &[image, entryID, options] = pass.Depth;

            depth = { .Image = image, .Options = options, .Store = mCore.GetStoreOp(passIndex, entryID) };
            sameSize = sameSize && extents == Extent2D{ image->Extents };
        }

        if (!sameSize) [[unlikely]] {
            mCore.ReportInvalid(std::format("The pass \"{}\" draws into attachments of different sizes.", GetPassName(FrameGraphPassID{ passIndex })));
        }

        commands.BeginRendering({ .Extents = extents, .Colors = std::span{ std::as_const(colors) }.first(declared.size()), .Depth = depth });
        commands.SetViewport({ .Width = static_cast<f32>(extents.Width), .Height = static_cast<f32>(extents.Height) });
        commands.SetScissor({ .Width = extents.Width, .Height = extents.Height });
    }

    [[nodiscard]] VE_INLINE std::span<const DeclaredAttachment<ColorAttachmentOptions>> colorAttachments(const TypedPass &pass) const {
        return std::span{ mColorAttachments }.subspan(pass.ColorBegin, pass.ColorCount);
    }
    ```

    - The sizes are compared here and not in the builder, because an image gets its size when it's acquired. The pass is
      recorded anyway: nothing of an invalid frame is submitted.
    - The viewport and the scissor both start out undefined in every command list, so the graph sets them. A body may
      set a smaller scissor, as phase 5's UI pass does.

**Change the mocks** in `tests/support/mock_backend.cppm`:

- `MockCommandList` writes the four calls into `Commands`, such as `BeginRendering(1920x1080): color 7 depth 1`,
  `SetViewport(0, 0, 1920, 1080)`, `SetScissor(0, 0, 1920, 1080)` and `EndRendering`. It keeps a copy of every
  `RenderingInfo` it gets, in a new `Renderings`. It also keeps every image barrier, in a new
  `std::vector<ImageBarrier<MockImage>> ImageBarriers`: a test compares whole barriers with the usages in item 9, and
  the text in `BarrierBatches` leaves parts of them out.
- `MockSilentCommandList` gets the four calls as empty `VE_INLINE` functions.
- `MockImage` gets `Extents`, filled in by `CreateImage` and by the swapchain's `Acquire`.

**Write these tests.** No existing test changes.

- `tests/src/renderer/frame_graph/frame_graph_resource_tests.cpp`:
  - Drawing starts after the barriers and ends before the next pass. The options reach `BeginRendering`, the viewport
    and the scissor cover the image, and the returned handle is a new one.
  - An attachment is kept if a later pass samples it, draws over it or only waits for it, and if it's an import. It
    isn't kept if nothing uses it later, or only a culled pass does.
  - An attachment is declared with the usage in item 9.
  - Color attachments are in the order in which they were added, not created. Use all 8.
  - Every pass draws into its own attachments, with different numbers of them, with culled passes in between, with 1, 2
    and 7 groups, and also in the frame after a `Reset`.
  - A pass can draw only depth. A pass without attachments gets no `BeginRendering`. An import can keep its contents.
  - Attachments allocate nothing once warmed up.
  - `HasImage` holds for a texture and not for a buffer, as `static_assert`s.
- `tests/src/renderer/frame_graph/frame_graph_misuse_release_tests.cpp`: more than 8 color attachments; one image added
  twice, both one that the pass created and an import; one image for color and depth, both kinds again; depth set twice;
  `LoadOp::Load` on color and on depth that the pass created, and on an import without contents; an empty handle, with
  and without `LoadOp::Load`; different sizes, of two colors, and of color and depth.
- `tests/src/vulkan/command_list_tests.cpp`, without a GPU: what `BeginRendering` passes on, with every `LoadOp` and
  `StoreOp`; without color, without depth, and with 8 colors; `EndRendering`; `SetScissor`.

**What this costs:** about 20 ns more per pass with three attachments than declaring the same three writes by hand, in
Release, and about 0.6 µs in Debug. A pass without attachments pays one check. The driver's part isn't in these numbers.

**Not now:** depth that's tested but not written (phase 9), whole-number clear values (phase 11), stencil.

### 9. The triangle as a pass

**Status: done**, 2026-12-30.

**Why this step is needed:** the renderer builds and runs a frame graph every frame, but that graph has no passes.
`RecordTriangle` draws beside it, with barriers written by hand, into a depth image that the renderer owns. So nothing
from steps 1 to 8 has drawn anything on a GPU yet. This step makes the triangle the first real pass: the graph then does
every barrier and owns the depth texture, and phase 4 can add passes to something that is known to work.

Three problems appear as soon as the graph owns textures, and this step solves them too:

- **Old sizes pile up.** The pool keeps an image in case the same description comes back. After a resize it doesn't.
- **Small textures get memory of their own.** `CreateImage` does that for every image that can be drawn into. That was
  fine for one depth image, but not for a graph with many small ones: a GPU may allow as few as 4,096 allocations, and
  validation warns about each one below 1 MiB. The picture tests fail on that warning, because the graph creates the
  depth texture in the first frame, when they already collect warnings.
- **A texture can fail to be created in the middle of a frame.** The depth image is created at startup and after a
  resize, before the window's image is acquired, so today the renderer can simply skip the frame. The graph creates its
  textures later, when the window's image is already acquired and must be presented. The same is true for a frame whose
  graph has a mistake: since step 6 a Release build records nothing for it, but the window's image must still reach the
  layout `Present`.

**What to do, for the pass:**

1. Add `BindPipeline(pipeline)` and `Draw(vertexCount, instanceCount, firstVertex, firstInstance)` to the concept, to
   `VulkanCommandList` and to the mock command lists. `BindPipeline` binds for compute work if the pipeline's
   `IsCompute` says so. `vulkan_command_list.cppm` needs `import vulkyrie.core.types;` for `u32`.
2. Create `engine/renderer/passes/triangle_pass.cppm`, which starts with this line:

   ```cpp
   export module vulkyrie.renderer.renderer_impl:internal.passes.triangle_pass;
   ```

   List it in `renderer_impl.cppm` with `export import`. The Vulkan library instantiates it, and [Clang needs that form
   for it](../../../rules/modules.md). The file imports `std`, `glm`, `transient_registry`, `frame_graph`,
   `frame_graph_types`, `resources.frame_graph_texture`, `backend_concepts` and `rendering_types`.

   ```cpp
   template <RendererBackend B>
   [[nodiscard]] FrameGraphHandle<FrameGraphTexture<B>>
   AddTrianglePass(FrameGraph<B> &graph, FrameGraphHandle<FrameGraphTexture<B>> target, TransientTextureID depth, const typename B::Pipeline &pipeline) {
       struct PassData final {
           typename B::Pipeline Pipeline;
       };

       graph.template AddPass<PassData>(
           "Triangle",
           [&](typename FrameGraph<B>::Builder &builder, PassData &pass) {
               target = builder.AddColorAttachment(target, { .ClearColor = glm::vec4(0.01f, 0.01f, 0.01f, 1.0f) });
               (void)builder.SetDepthAttachment(builder.template Create<FrameGraphTexture<B>>("Depth", depth));

               pass.Pipeline = pipeline;
           },
           [](const PassData &pass, FrameGraphPassContext<B> &context) {
               context.Commands.BindPipeline(pass.Pipeline);
               context.Commands.Draw(3, 1, 0, 0);
           });

       return target;
   }
   ```

   - It returns the new handle, because writing the image makes the old handle invalid, and phases 4 and 5 draw into the
     same image after the triangle. With a returned value, the call in `Render` shows that `target` changes, and the
     compiler reports a call that forgets it.
   - The clear color is the one in `triangle.png`. Another one fails the golden image.
   - The execute function can't capture, so the pipeline travels in the pass data. The body doesn't use the handles,
     because the graph has already begun drawing into the images.

**For the renderer,** in `renderer_impl.cppm`:

3. Delete `mDepthImage` and `createDepthImage` there, and `RecordTriangle` in `vulkan_renderer.cpp`.
4. Register the depth texture's description instead, at startup (with and without a window) and in `updateSwapchain`,
   and keep its id in `mDepthTexture`. Don't do it every frame, or while the window has no size. Each new window size adds about 100 bytes to `TransientRegistry` that stay there, which
   is harmless.
5. Add the states of the two images that the renderer imports:

   ```cpp
   static constexpr ImportState kWindowState{
       .Initial = { .Stages = PipelineStage::ColorAttachmentOutput, .Access = AccessFlags::None, .Layout = ImageLayout::Undefined },
       .Final = { .Stages = PipelineStage::None, .Access = AccessFlags::None, .Layout = ImageLayout::Present },
   };

   static constexpr ImportState kHeadlessState{
       .Initial = { .Stages = PipelineStage::Copy, .Access = AccessFlags::None, .Layout = ImageLayout::Undefined },
       .Final = { .Stages = PipelineStage::Copy, .Access = AccessFlags::TransferRead, .Layout = ImageLayout::TransferSource },
   };
   ```

   - **The window's `Initial.Stages` must not be `None`.** The submit waits for the window to release the image, at
     `ALL_COMMANDS`. A barrier that starts at no stage isn't connected to that wait, so the layout could change while
     the image is still on screen. Naming a stage that the wait covers connects them.
   - The window's `Final` names no stage and no access. The frame's last semaphore already covers all commands, and
     [presenting does the rest](https://docs.vulkan.org/refpages/latest/refpages/source/VkPresentInfoKHR.html).
   - The headless image ends ready to be copied, as `ReadbackImage` expects. Its `Initial` names the stage in which the
     last frame's `Final` ended. That links the two frames, so each one waits for the one before.
6. In `Render`, import the window's image, or the headless image with `kHeadlessState`:

   ```cpp
   [[maybe_unused]] FrameGraphHandle<FrameGraphTexture<B>> target =
       mSwapchain.has_value() ? mFrameGraph.Import("Window", FrameGraphTexture<B>::Wrap(image.Image), kWindowState)
                              : mFrameGraph.Import("ColorImage", FrameGraphTexture<B>::Wrap(mColorImage), kHeadlessState);

   if constexpr (GraphicsAPI::Vulkan == B::kType) {
       target = AddTrianglePass(mFrameGraph, target, mDepthTexture, mTrianglePipeline);
   }
   ```

   Only then call `Compile` and `Execute`. Write this directly in `Render`, because it's
   only a few lines; `buildGraph` arrives with phase 6's passes. Use `Execute` and not `RecordParallel`: one pass has
   nothing to split.
7. Keep `if constexpr (GraphicsAPI::Vulkan == B::kType)` around adding the pass and building its pipeline until phase 6
   deletes the triangle. The mocks have no shaders, so their graph has no passes. This breaks [rule
   9](../architecture.md#rules), for code that's about to go.
8. Let `TransientPool::ResetFrame` free what 8 frames in a row didn't take, and delete `TrimUnused`, which nothing calls.
   Without this, every old window size would leave a depth image behind. While someone drags the window, every frame can
   have a new size, so about ten old ones are alive at once: 330 MB at 4K, in blocks of 640 MB together. They're gone
   about ten frames after the dragging stops.

   ```cpp
   void ResetFrame() {
       if (mFailed) { // item 16
           waitForEverything(mImages);
           waitForEverything(mBuffers);
       }

       ++mFrameIndex;
       mFailed = false; // item 11

       freeUnused(mImages);
       freeUnused(mBuffers);

       // The statistics follow here.
   }
   ```

   - Add `usize TakenCount = 0;` to `Pool`: how many entries the current frame has taken. In `acquireFrom`, write
     `pool.TakenCount += fromEarlierFrame ? 1 : 0;` where an entry is reused, and `++pool.TakenCount;` where a new one is
     added. One entry can be taken several times in a frame, but it must count once.
   - `trimPool` becomes `freeUnused(pool)` and starts with this:

     ```cpp
     if (std::exchange(pool.TakenCount, 0) == pool.Entries.size()) {
         return;
     }
     ```

     If the last frame took everything, nothing can be too old. In a steady scene that's every frame, so the pool isn't
     searched at all. Searching it every frame would cost time and find nothing.
   - The condition in its loop becomes `mFrameIndex - e.LastUsedFrame > kMaxUnusedFrames`, with a private
     `static constexpr u32 kMaxUnusedFrames = 8;`. The frame number only grows, so the check that it isn't smaller than
     `LastUsedFrame` isn't needed.
   - Delete `InUse` and `resetPool`. Every frame, `resetPool` goes through everything in the pool only to clear that flag,
     and `LastUsedFrame` already says the same.
   - `Render` calls `ResetFrame` after `DeletionQueue::BeginSlot`, and that must stay so: a freed image then waits for
     every frame that may still use it.
9. In `application_types.cppm`, add `static_assert(Extent3D{} == Extent3D{});` beside the same line for `Extent2D`.
   Without it, GCC 16 crashes on `tests/src/renderer/renderer_impl_tests.cpp`.

`Render` then does this, in this order:

| # | What |
|---|---|
| 1 | Return if the device is lost. Recreate the swapchain if it's dirty. Wait for the slot. Acquire |
| 2 | `DeletionQueue::BeginSlot`. From step 10 on, then `PassTimer::BeginSlot`, which reads the GPU times of the slot's last frame and resets its timestamps |
| 3 | `TransientPool::ResetFrame`, which also frees what 8 frames in a row didn't take |
| 4 | `FrameGraph::Reset` |
| 5 | `FrameContext::BeginFrame` |
| 6 | Import the image, add the triangle pass, `Compile` |
| 7 | `Execute`, `EndFrame` |
| 8 | Submit, present |
| 9 | Count the frame |

**For the memory of an image:**

10. In `VulkanContext::CreateImage`, delete the condition on `RenderTarget | DepthStencil` with its comment, so that
    nothing sets `VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT`. VMA then decides: an image gets memory of its own if the
    driver asks for it, or if it's larger than half a memory block, which is 128 MB. All others share blocks, and
    `CreateImage` doesn't need to know what an image is for.
    - Creating a depth image takes 10 µs instead of 30 µs (Release, RX 6900 XT).
    - In return, more memory stays reserved. At 4K, the first depth image takes a block of 128 MB instead of 33 MB. Other
      textures and buffers can use the rest of it. The memory of an old window size goes back to its block and not to the
      GPU, and one empty block stays.

**For a frame that runs out of GPU memory or has a mistake in its graph:**

11. In `TransientPool`, remember that a create failed, and return it from `Failed()` until the next `ResetFrame`. Add
    `DropFrame()`, which sets the same flag.
12. Add `FrameGraphCore::DropPasses()`. It empties the execution order and plans the barriers again, so only the final
    barriers are left. They take each import straight from `Initial` to `Final`, so that the window's image can be
    presented.
13. Change `record` so that both kinds of frame end in the same few lines. Move the loop that acquires everything into
    `acquireTransients(frame)`, which returns `!mDevice.Transients().Failed()`:

    ```cpp
    if (mBarrierBatches.size() < groupCount) {
        mBarrierBatches.resize(groupCount);
    }

    // A pass of an invalid graph may hold an empty handle, so none of them may run.
    if (!mCore.IsInvalid() && acquireTransients(frame)) [[likely]] {
        ParallelFor(groupCount, 1, [this, &frame, groupCount](u32 group) { recordGroup(frame, group, groupCount); });

        // A pass may have used a resource that it didn't declare. The barriers then don't fit what was recorded.
        if (!mCore.IsInvalid()) [[likely]] {
            return true;
        }

        mDevice.Transients().DropFrame();
    }

    // Only the final barriers are left to record, into a list without any commands from an invalid graph.
    if (mCore.IsInvalid()) {
        frame.BeginFrame(frame.GetFrameIndex());
    }

    mCore.DropPasses();
    recordGroup(frame, 0, 1);

    return false;
    ```

    - The `resize` must come first, because the frame without passes needs a batch for its final barriers too.
    - `recordGroup` is the function that every frame uses, now with one group and no passes. Don't write a second one
      for this case: it would run so rarely that a mistake in it could go unseen.
    - A frame that ran out of memory keeps what the caller recorded before the graph. An invalid one can't
      ([step 6](#6-parallel-recording-thats-correct), item 2).
    - An import that was refused because it came after `Compile` isn't in the graph, so nothing can bring it to its
      `Final` state. If that's the window's image, that frame is presented in the wrong layout.
14. Make `Execute`, `RecordParallel` and `record` `[[nodiscard]]`: a caller that ignores the result would count an empty
    frame as drawn. Correct the comments of the first two: `false` also means that a transient couldn't be created, and
    the frame must be submitted anyway, because of the final barriers.
15. In `Render`, submit, present and count such a frame as usual, because its slot and the window's image are in use
    until it's submitted. But return `Skipped`, because nothing was drawn. The next frame tries again. What the window
    shows for that one frame is undefined, usually an older picture.
16. In `ResetFrame`, after a failed frame, set the `LastUsage` of everything that was taken in it to
    `PipelineStage::AllCommands` with `AccessFlags::MemoryRead | AccessFlags::MemoryWrite`. The stored usage names work
    that never ran, and the real one is lost, so the next user must wait for all earlier work. That's why `record` calls
    `DropFrame` when it throws away passes that were already recorded: they had taken their images. Write it as
    `waitForEverything(pool)`, which changes the entries whose `LastUsedFrame` is the current `mFrameIndex`. So
    `ResetFrame` must call it before it counts `mFrameIndex` up, as in item 8.
17. Correct the comments on `Render` and `RendererStatistics::FrameIndex`. They say that a skipped frame changes nothing
    and isn't counted. This is the only skipped frame that changes something: it's submitted, presented and counted.

**A pass that copies changes to the GPU doesn't run in such a frame.** Keep the changes until `Execute` has returned
`true`. Phase 6 is the first to need that, for [the objects that
changed](06-renderer-api-and-meshes.md#7-the-instance-table).

**Change these tests** in `tests/src/renderer/renderer_impl_tests.cpp`. `RecordedTriangle` and the test's own
`RecordTriangle` go; read `MockDisplay`'s recorded commands instead, because the triangle is a pass now. Tests that need
the depth texture use `MockTriangleBackend`, because `MockBackend` has no triangle pass and therefore no depth texture:

| Test | Change | Why |
|---|---|---|
| "ends the frame's list before submitting it" | The list holds the triangle's commands and the window's final barrier, between `Begin` and `End` | The graph records the triangle and the final barrier into the frame's list |
| "waits for the slot's last frame…", "a skipped frame changes nothing…", "still draws and presents…", "skips every frame while the window is hidden", "can start with a hidden window" | Expect no `CreateImage` and no `DestroyImage` | `MockBackend` has no triangle pass, so there is no depth texture to create |
| "tries again on the next frame after recreating fails" | Keep the swapchain section, without `CreateImage` and `DestroyImage`. The depth image section becomes a test of its own: the frame is submitted, presented and `Skipped`, a later one is `Rendered`, and the device isn't lost | The depth texture is created while a frame runs, after the window's image was acquired |
| "a resize or a VSync change…", "the depth image has the size the window system chose…" | Move the size check from the first to the second. The second uses `MockTriangleBackend` and checks after each `Render`, which is what creates the texture | The first frame after a resize creates the texture, not the resize |
| "without a window, draws every frame into its own image", "…creates images of the configured size…" | The color image is created at startup, and the depth texture by the first frame. The second test uses `MockTriangleBackend` | The renderer owns only the color image |
| "doesn't start without a depth image" | Becomes "without a window, doesn't start without its color image" | Only the color image is needed at startup |
| "without a window, doesn't start if either image can't be created" | With room for one image, the renderer starts, and `Render` returns `Skipped` until there's room for the depth texture | The start creates only the color image |
| "keeps exactly one depth image through any number of resizes" | Use `MockTriangleBackend`. Each image is created and destroyed once, and 12 frames after the last resize only the newest is left | `ResetFrame` and the deletion queue free the old ones a few frames later |
| "builds the triangle's pipeline once…", "never draws with a pipeline for another format…", "a window that starts hidden gets its pipeline…" | Read the pipeline from the recorded `BindPipeline` | There is no `RecordTriangle` that a test could read it from |

**Change these tests** in `tests/src/vulkan/resource_tests.cpp`, which check that an image has memory of its own:

- "gives a depth image's memory back at once" and "frees the image when its view can't be created": use 6144×6144
  instead of 256×256, also in the number of bytes expected. That's 144 MiB, so VMA gives the image memory of its own.
  The assertions stay.

**Change these tests** because of `ResetFrame` and `[[nodiscard]]`:

- `tests/src/renderer/common/transient_pool_tests.cpp`: the two tests of `TrimUnused` check the same through `ResetFrame`,
  with its 8 frames instead of the 2 that they passed: "ResetFrame frees what eight frames in a row didn't take" and
  "ResetFrame keeps what is still being taken".
- `frame_graph_tests.cpp`, `frame_graph_resource_tests.cpp` and `frame_graph_recording_tests.cpp`: 58 calls of `Execute`
  and `RecordParallel` ignore the result. Put each into `REQUIRE(...)`.
- `frame_graph_benchmarks.cpp` (4) and `pooled_transients_benchmarks.cpp` (2): the measured function returns
  `graph.Execute(device.Frame) ? sink : 0`.
- `frame_graph_misuse_release_tests.cpp`: `LogCapture` reads `vulkyrie_log.txt` in the current folder, which test
  processes that run at the same time share. A test then fails because of another process's lines. Give `LogCapture` a
  `TemporaryDirectory`, and make that the current folder until it's destroyed.

**Write these tests:**

- `tests/src/renderer/common/transient_pool_tests.cpp`: `Failed` lasts until the next `ResetFrame`; a dropped frame counts
  as failed; whoever reuses a resource from a failed frame waits for all earlier work; taking one resource twice in a
  frame doesn't hide another one that nobody takes; what's left can still be found after something was freed.
- `tests/src/renderer/frame_graph/frame_graph_resource_tests.cpp`: if a texture can't be created, `Execute` returns
  `false`, runs no pass and still records the final barriers.
- `tests/src/renderer/frame_graph/frame_graph_misuse_release_tests.cpp`: with a mistake in a setup, in a body, and
  without `Compile`, the only command left is the window's final barrier. The frame after the mistake in the body waits
  for all earlier work before it reuses an image, and the one after that waits for the image's last use again.
- `tests/src/renderer/renderer_impl_tests.cpp`: after a resize, the old depth image is destroyed only after the wait for
  the last frame that used it. That's the last test of [bug
  2](../known-bugs.md#2-deleted-objects-are-freed-before-the-wait).
- `tests/src/vulkan/command_list_tests.cpp`, without a GPU: `BindPipeline` and `Draw`.
- `tests/src/vulkan/resource_tests.cpp`: once one small image to draw into exists, eight more take nothing from the GPU.
- `triangle.png` must still match.

### 10. Time and label every pass

**Status: done**, 2026-12-31.

**Why this step is needed:** [the target](../README.md#the-speed-target) is that 99 of 100 frames take 3.33 ms or less,
on the CPU and on the GPU, and that no frame takes more than 6.7 ms. Every later phase adds work to that frame: passes
here, physics and animation elsewhere. Without a time for each part, nobody can say which one makes a frame slow, or
whether a change helped. Phase 10 also needs these times to decide whether recording in parallel is faster.

- **One profiler serves the whole engine.** It's in `core`, which every library links. Physics, animation and the game
  measure with the same line of code as the renderer, and all times are in one table.
  [`profiler.md`](../../../../docs/core/profiler.md) says how to use it.
- **Measuring must cost almost nothing, in Debug too.** The target also holds while somebody looks, and a slow profiler
  mostly shows itself.
- **The GPU has to measure its own time.** It works later than the CPU, so a clock on the CPU only shows how long
  recording took. The GPU writes timestamps while it works, and the CPU reads them two frames later, when that frame is
  finished, so nobody waits.
- **Times are measured only while somebody looks.** Measuring is off until `Profiler::SetEnabled(true)`. While it's
  off, no timestamp is written, no clock is read and no timestamp pool exists. In return, a slow frame from before
  somebody turned it on isn't recorded.
- **Passes need names in tools.** A RenderDoc capture shows hundreds of commands, and without labels nothing says which
  pass they belong to.
- **Names and labels need a switch,** because labels cost time in every frame.

`recordGroup` records its passes in this order:

```
timestamp → BeginLabel → barriers → BeginRendering → body → EndRendering → EndLabel → timestamp → BeginLabel → …
```

- **A pass writes one timestamp, when it ends,** because that is also when the next one starts. Only a list needs one
  more, at its start: phase 10 splits a frame into two submits, and the time between them belongs to no pass.
- **The barriers count too,** because waiting for them is part of what a pass costs.
- **Never write a timestamp between a pass's barriers and its body.** With 100 passes, it makes the GPU 15 µs slower (RX
  6900 XT).

**If a build sets `VE_PROFILING` to 0, no code of the profiler may be in it,** not even an empty class or a call to one.
In each new file, put everything after the imports into `#if VE_PROFILING`. Do the same with every line elsewhere that
uses `Profiler`, `PassTimer`, `TimestampPool` or `hostQueryReset`, in the engine, the sandbox, the tests and the
benchmarks. Only the mock backends may keep their timestamps, because no app contains them. A `module` line can't be in
an `#if`, so the modules stay, but they're empty. The macros of item 5 need no `#if`, because they are empty then.
Labels and names have a switch of their own.

**What to do, for the profiler** in `engine/core/debug/`:

1. Add the public module `profile_times.{cppm,cpp}`, and list it in `engine/core.cppm`:

   ```cpp
   struct TimeSummary final { f32 Average{ 0.0f }; f32 Percentile99{ 0.0f }; f32 Worst{ 0.0f }; };   // milliseconds

   /** @brief The last 1,000 times of one thing, in milliseconds. */
   class TimeHistory final {
   public:
       static constexpr u32 kCapacity = 1000;

       void Add(f32 milliseconds) noexcept;               // O(1). Replaces the oldest once full
       [[nodiscard]] u32 Count() const noexcept;
       [[nodiscard]] f32 At(u32 index) const noexcept;    // 0 is the oldest
       [[nodiscard]] f32 Latest() const noexcept;         // 0 if empty
       [[nodiscard]] TimeSummary Summarize() const;       // reads all of them
   };

   struct ProfileRow final { StaticString Name; TimeHistory Cpu; TimeHistory Gpu; u32 Calls{ 0 }; };   // Calls in the last frame
   struct FrameTimes final { TimeHistory Total; TimeHistory Cpu; TimeHistory Gpu; };
   struct GpuTime final { u32 Row{ 0 }; f32 Milliseconds{ 0.0f }; };
   ```

   - **`FrameTimes::Cpu` leaves out the waiting.** With VSync on at 60 Hz, a frame of the triangle takes 16.6 ms, and
     the CPU works for 0.09 ms of it. A single number for both would say that the CPU misses the target.
   - **Don't smooth the times.** At 300 FPS, a frame of 10 ms every half second adds only about 0.04 ms to the average,
     so nobody would see it there. The target forbids it, because no frame may take more than 6.7 ms. That's why there
     are three numbers over the last 1,000 frames: the average, the time that 99 of 100 frames stay under
     (`Percentile99`), and the worst.
   - `Percentile99` is number `(99 * count + 99) / 100` from the smallest. `Summarize` finds it with
     `std::ranges::partial_sort_copy`, which keeps only the slowest 1 in 100 on the stack. It allocates nothing, but for
     100 rows it takes 0.17 ms, so call it only when somebody looks.
2. Add the private partition `profiler_core.{cppm,cpp}` with the class `ProfilerCore`. It does everything except reading
   the clock, so that tests can choose every time:
   - **A name becomes the number of a row.** `RowOf` finds it by the address of its text, in a hash table that needs no
     lock. Only a text at a new address is compared with the others, under a lock. Compare it with the other's `View()`,
     because `==` between two `StaticString`s is ambiguous. There is room for 1,022 names. Every further one shares the
     row "Other names", and the log says so once.
   - **Each thread adds to a table of its own,** `ThreadTimes`, so measuring never waits for another thread. Align it to
     128 bytes, so that no two threads write to the same cache line. One line has 64, but processors load them in pairs.
     The table has one number per row: the ticks, and in the lowest 20 bits the calls, so that one addition counts both. A thread takes a
     table when it first measures something, and gives it back when it ends. There are 256.
   - **`EndFrame` reads the tables, and subtracts what it read there before.** Nothing is set back to 0, because the
     thread may be adding to it at that moment. Each table also counts its changes, so that one without news costs a
     single read.
   - **The times of one frame are side by side in memory,** in a block for each of the last 1,000 frames, so that
     `EndFrame` writes to one place. `Rows` puts them together by name. That takes 0.2 ms for 100 names, and only
     happens when somebody looks.
   - Rows are in the order they first ran. Calls with the same name are added up, over all threads. A row gets 0 for a
     frame that it didn't run in.
3. Add the private partition `profile_trace.{cppm,cpp}` with the class `ProfileTrace`. While a timeline is recorded, it
   keeps the thread, the start and the end of every scope, up to a million per thread. `End` writes them as JSON in the
   format that [ui.perfetto.dev](https://ui.perfetto.dev) and `chrome://tracing` open. Reserve the room for a million at
   once, because growing step by step copies the scopes, which takes long enough to show up in the timeline. Align what
   belongs to one thread as in `ThreadTimes`. Otherwise a scope on 16 threads costs 165 ns instead of 37.
4. In `profiler.{cppm,cpp}`, write the class `Profiler`. It replaces the class of that name and `Timer`, which write to
   a file under a lock whenever a scope ends. All of it is static, so that no library has to be handed an object before
   it can measure:

   ```cpp
   class Profiler final {
   public:
       static void SetEnabled(bool enable);                       // true forgets all earlier times
       [[nodiscard]] static bool Enabled() noexcept;              // any thread
       static void EndFrame();                                    // adds everything since the last one to the rows
       static void SkipFrame();                                   // drops it
       [[nodiscard]] static std::span<const ProfileRow> Rows();   // valid until the next EndFrame or SetEnabled
       [[nodiscard]] static const FrameTimes &Frame() noexcept;
       static void BeginTrace();                                  // starts a timeline
       static bool EndTrace(const std::filesystem::path &file);   // saves it

       // For code that measures many things in a row, such as the frame graph.
       [[nodiscard]] static u64 Now() noexcept;                                     // ticks. Any thread
       [[nodiscard]] static u32 RowOf(StaticString name, bool isWait = false);      // any thread
       static u64 AddTime(u32 row, u64 start) noexcept;                             // any thread. Returns the end
       static void AddGpuFrame(u64 recordedAt, std::span<const GpuTime> times, f32 milliseconds);
   };
   ```

   - **`Now` reads the CPU's own counter,** with `__rdtsc`. That takes 5 ns, and `steady_clock` takes 13.
     How long a tick is, is measured against `steady_clock`, from the start of the program to `SetEnabled(true)`.
     On other processors than x86-64, it's `steady_clock` itself.
   - After `SetEnabled(true)`, the first frame is the one that starts with the next `EndFrame`, so no frame is measured
     from its middle. `SetEnabled(false)` keeps the times.
   - `AddGpuFrame` adds to the frame that `EndFrame` ends next, which is two frames younger than the one that the GPU
     measured. The other way would keep frames open until their times arrive. It ignores a frame that was recorded before
     `SetEnabled(true)`.
   - `ProfileScope` measures from its constructor to its destructor, if the profiler was on when it was created.
   - The flag is an `std::atomic<u32>`: GCC's library inlines the read of a number in Debug, but not that of a `bool`.
5. In `vulkyrie_macros.hpp`, replace the `VLKY_PROFILE_*` macros with four others. All of them are empty if
   `VE_PROFILING` is 0:
   - `VE_PROFILE_SCOPE(name)` creates a `ProfileScope`, and so does `VE_PROFILE_WAIT(name)`, for a block that only waits.
   - `VE_PROFILE_END_FRAME()` calls `Profiler::EndFrame()`, and `VE_PROFILE_SKIP_FRAME()` calls `Profiler::SkipFrame()`.

   Remove the session from `main.cpp`, and the import of the profiler from there and from `engine/audio/`, which don't
   use it.

   **The build sets `VE_PROFILING`, not a header,** so that every file gets the same value, also one that doesn't include
   that header. Add it as a CMake option, on by default, and pass it on in `engine/core/CMakeLists.txt`, beside
   `VE_LOG_LEVEL`, as `VE_PROFILING=$<BOOL:${VE_PROFILING}>`. That turns CMake's `ON` into a 1; `#if ON` would be 0. In
   `CMakePresets.json`, set it to 1 in `base-debug` and to 0 in `base-release`. Times matter most in Release, so give
   every Release preset a second one with the profiler, named `release-profiling` instead of `release`. Add Clang's to
   `/verify`, which then builds Release without and with the profiler.
6. In the main loop in `engine.cpp`, write `VE_PROFILE_END_FRAME();` after a frame that was drawn. After one that was
   skipped, write `VE_PROFILE_SKIP_FRAME();`, and only after `WaitForEvents`. **No frame's time may include a skipped
   one,** or a minimized window would leave one huge time.
7. Measure "Engine - Events" and "Engine - Layers" there, and "Job" in `ExecutePackedJob` (`job_system.cpp`).

**For the GPU's times:**

8. Add the type `TimestampPool` to the backend concept. It holds a fixed number of times that the GPU writes. It can be
   default-constructed and moved, because `PassTimer` replaces a pool that is too small. Check all of it in one concept,
   `RendererBackendTimestampOps`, so that a single `#if` leaves it out:

   ```cpp
   static TimestampPool Create(Context *, QueueType, u32 capacity);   // never fails, but the pool may never have a time
   [[nodiscard]] bool Read(std::span<f32> milliseconds);              // the first ones, since time 0. Never waits. False if one is missing
   void Reset(u32 count);                                             // forgets the first ones. The GPU must be finished with them

   void CommandList::WriteTimestamp(const TimestampPool &, u32 index);
   ```

   `Read` and `Reset` are told how many, because the driver takes time for each one, and a pool has more than the frame
   uses.
9. Write `VulkanTimestampPool` in `vulkan_timestamp_pool.{cppm,cpp}`. List it in `vulkan_renderer.cppm`, and name it in
   `VulkanBackend`:
   - `Create` resets the new pool, because writing or reading a time that was never reset is invalid.
   - **A queue can have 0 valid bits, which means no timestamps.** Two of the RX 6900 XT's five queue families do,
     though not the one that draws. `Create` then logs a warning and returns a pool without a query pool. It does the
     same, with an error in the log, if the driver can't create one: missing times are no reason to stop drawing. On
     such a pool `WriteTimestamp` and `Reset` do nothing, and `Read` returns `false`.
   - `Reset` calls `vkResetQueryPool`, so the CPU does it, and no command list has to.
   - `Read` doesn't pass `VK_QUERY_RESULT_WAIT_BIT`. It returns `false` for `VK_NOT_READY`, for every error, and for a
     count of 0, which Vulkan forbids. If the GPU is lost, the next submit finds out.
   - `Read` converts with a pure function, `TimestampsToMilliseconds`, that a test can reach. It subtracts, masks to
     `TimestampValidBits`, and multiplies by `TimestampPeriodNs`. The mask also handles [the counter starting
     over](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdWriteTimestamp2.html).
10. `VulkanCommandList::WriteTimestamp` uses `VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT`: the time at which everything before
    it has finished. [Direct3D 12 has only that kind](https://learn.microsoft.com/en-us/windows/win32/direct3d12/timing),
    so the function takes no stage.
11. Add `hostQueryReset` to `kRequiredDeviceFeatures`; `vkResetQueryPool` needs it. Every Vulkan 1.2 device has it, so no
    GPU is turned away.
12. Create `engine/renderer/common/pass_timer.cppm`, and export it from `engine/renderer.cppm`. In
    `vulkan_renderer.cpp`, add its `template class` line for `VulkanBackend`:

    ```cpp
    template <RendererBackend B> class PassTimer final {
    public:
        /** @brief Measures the passes of one command list, in order. */
        class List final { public: void EndPass(); };

        explicit PassTimer(typename B::Context &context);

        void BeginSlot(u32 slot);     // after the slot's wait: passes on the times of its last frame, then empties it
        void BeginFrame(u32 passCount, u32 listCount, const std::invocable<u32> auto &nameOf);   // before recording. Nothing while off
        void DropFrame() noexcept;    // what was recorded will never reach the GPU
        [[nodiscard]] List BeginList(typename B::CommandList &, u32 list, u32 firstPass);        // any thread, each for its own list
    };
    ```

    - List `l`, whose first pass is `f`, writes timestamp `f + l` when it starts. Each pass writes the next one. So two
      lists never share a timestamp, and the threads share nothing.
    - **While measuring is off, `EndPass` only compares a pointer with null.** That's all that a pass costs then.
    - `BeginFrame` makes room, so there's no limit on the number of passes: if the slot has fewer entries than the
      frame needs, it gets `std::bit_ceil(passes + lists)` of them, and a new pool of that size. The old pool can be
      destroyed at once, because the GPU has finished with the slot.
    - `BeginFrame` also looks up the rows of all passes, on the calling thread. The threads that record would add new
      names in any order.
    - `BeginSlot` resets the pool also if measuring was turned off since, but then reads nothing.
    - **`BeginSlot` sets the slot's number of passes back to 0.** Otherwise a frame that runs no pass, as in step 9,
      would report the passes of an older one. `DropFrame` does the same for a frame whose passes were thrown away,
      because their timestamps are never written.
13. In `device.cppm`, let `Device` own the timer, beside the transient pool, and return it from `GetPassTimer()`. The
    frame graph already has the device, so `Execute` and `RecordParallel` need no new parameter.
14. In `frame_graph.cppm`, `record` calls `BeginFrame` before `ParallelFor`, and `DropFrame` after the pool's.
    `recordGroup` begins the list, ends each pass, and adds the labels. Measure "Frame graph - Compile" and "Frame graph
    - Record".
15. In `Render`, call `BeginSlot` right after that of the deletion queue. The GPU has finished with the slot by then, so
    reading never stalls.
16. Measure "Renderer", and inside it "Renderer - Submit" and "Renderer - Present". Use `VE_PROFILE_WAIT` for "Renderer -
    Wait for the GPU" around `WaitValue`, and for "Renderer - Wait for the window" around `Acquire`, which waits for the
    window's next image. `Present` counts as work, because it didn't wait with VSync on (RX 6900 XT, Linux).
17. In `renderer_statistics.cppm`, delete `GpuFrameMs`, `GraphCompileMs` and `CpuRecordMs`. The profiler has all three.
    Correct the comments there and in `renderer.cppm`, which promise what the last frame cost.
18. Create `examples/sandbox/src/frame_times_layer.cppm` (`sandbox.frame_times_layer`). In `sandbox_application.cppm`,
    push the layer in the constructor:
    - F3 starts measuring. Pressing it again prints a table to the terminal and stops: one row per name, one for the
      frame, one for the frame with waiting, and a dash for a time that isn't known. Phase 5's overlay replaces the
      table, on the same key.
    - F4 starts a timeline. Pressing it again saves it as `profile.json` in the working directory. If F3 is measuring
      too, F4 must neither forget its times nor stop it.
    - Ignore a `KeyPressedEvent` with `IsRepeat`, or holding the key turns measuring on and off again and again.
    - Use `std::println` and not `VINFO`: Release builds compile that out, and Release is where times matter.

**For the labels and names:**

19. Add `BeginLabel(name)` and `EndLabel()` to the command list. They call `vkCmdBeginDebugUtilsLabelEXT` and
    `vkCmdEndDebugUtilsLabelEXT`. Begin and end a label in the same list, because step 6 records passes into several.
    The label goes around the pass's barriers too, so a capture shows which pass a barrier belongs to.
20. **Both must test `vkCmdBeginDebugUtilsLabelEXT` for null, and do nothing if it is.** If they tested different
    pointers, a list could end a label that it never began, which is invalid.
21. In `static_string.cppm`, make the constructor reject an array that doesn't end in a null character, at compile time.
    Vulkan reads a name until it finds one, and `StaticString` doesn't promise one today: an array without it compiles,
    and the driver would read past its end. Correct the comment on `Data()`, which says that there may be none.
22. Add one switch for labels and object names to `GraphicsSettings`. Labels need it because they run in every frame: on
    the RX 6900 XT, [Mesa's
    driver](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.3.3/src/vulkan/runtime/vk_debug_utils.c) allocates a
    copy of the text at each begin, 9 bytes for "Triangle", and frees it at the matching end. Object names are cheap,
    one such copy when the object is created. But only tools and validation messages show them, so a Release build
    doesn't need them either.

    ```cpp
    /** @brief Whether tools such as RenderDoc show GPU objects and passes by name: on in Debug builds, off in Release.
     * Always on while validation is on, because its messages use the names.
     * Running an app with `--debug-names=on` or `--debug-names=off` overrides it. */
    #if defined(VE_DEBUG)
        bool EnableDebugNames{ true };
    #else
        bool EnableDebugNames{ false };
    #endif
    ```

23. Pass it on the way the validation switch is passed on. `DeviceCreationInfo` gets `bool EnableDebugNames`, off by
    default, and `MakeDeviceCreationInfo` copies it. In `ApplyEngineArguments`
    (`engine/application/engine_arguments.cppm`), add the argument beside `--validation`:

    ```cpp
    if (const std::optional<bool> debugNames = commandLineArgs.TakeSwitch("--debug-names"); debugNames.has_value()) {
        settings.GraphicsSettings.EnableDebugNames = *debugNames;
    }
    ```

    The argument is for profiling: `--debug-names=on` gives a Release build named objects and passes in a RenderDoc
    capture. `engine.cpp` logs the switch beside "Enable Validation": on if either switch is.
24. In `VulkanContext::createInstance`, ask for `VK_EXT_debug_utils` only if `EnableDebugNames` or validation is on, and
    the extension is available. Validation needs it because its messages come through the same extension. Log the "isn't
    available" warning only if it was wanted, or a Debug build with both switches off would say that the extension is
    missing when nothing asked for it. The Release presets compile warnings out, so they never show it.
    **Check the switch nowhere else:** without the extension, `vkGetInstanceProcAddr` [returns null for its
    functions](https://docs.vulkan.org/refpages/latest/refpages/source/vkGetInstanceProcAddr.html), so our pointers to
    them are null. `SetDebugName` already returns early on that, and `BeginLabel` and `EndLabel` do the same.
25. **Leave the labels out if nobody reads them.** The switch is on in Debug builds, where the two calls take 0.5 µs per
    pass, and usually no tool is attached. After `volkLoadDevice`, ask
    `vkGetPhysicalDeviceToolProperties` (`HasLabelReader` in `vulkan_device_selection.cpp`) whether an attached tool has
    `VK_TOOL_PURPOSE_DEBUG_MARKERS_BIT_EXT`. If none has, set the two label functions to null. If Vulkan can't say, keep
    them. Three tools that have it are
    [RenderDoc](https://github.com/baldurk/renderdoc/blob/v1.x/renderdoc/driver/vulkan/wrappers/vk_get_funcs.cpp), [the
    validation
    layer](https://github.com/KhronosGroup/Vulkan-ValidationLayers/blob/main/layers/chassis/chassis_manual.cpp) and
    [Radeon GPU Profiler in Mesa's
    driver](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.3.3/src/amd/vulkan/radv_physical_device.c#L3578). A
    tool that doesn't name itself to Vulkan shows no names of passes, unless validation is on. Object names don't depend
    on this.
26. Correct the comments in `createInstance` and on `SetDebugName`. They say that names are on in every build and don't
    depend on validation. Document `--debug-names` in `README.md`, beside `--device`.

- **With validation on, names and labels are on even if the switch is off.** To measure or test without them, turn off
  both.
- Every `Create*` still takes a name in every build. The switch only decides whether the driver receives it.
- Timestamps don't depend on the switch. GPU times are reported with labels off too.

**For the speed of the frame itself:**

27. **Delete the sort in `buildExecutionOrder`.** Passes run in the order in which they were added, without the culled
    ones. That order fits every dependency. A pass can only read what an earlier pass wrote, because it needs that
    pass's handle. And it can't read what an earlier pass has overwritten, because `checkUsable` rejects the old handle.
    So the dependencies can't form a cycle either, and the check for one goes too, with `mNextVersion`, `mInDegrees`,
    `mReadyPasses` and `mEdges`. Correct the comments that call the order topological.
28. **In `JobSystemState`, start `NextJobSlot` and `WorkSignal` on two cache lines of their own,** with
    `alignas(2 * VE_CACHE_LINE_SIZE)`. Every new job changes the counters from there on, while each worker that looks for
    work reads the members above them. Without this, it depends on where the state lies in memory whether they share a
    cache line. In one of three cases they did, and 256 empty jobs then took 105 µs instead of 68. A frame of 100 passes
    isn't measurably faster.

**Change these tests and mocks:**

- `tests/support/mock_backend.cppm`: add `MockTimestampPool`. It returns the times that a test puts into `MockDisplay`,
  and none without a display. `MockDisplay` also counts pools, reads and resets, and says how long `WaitValue` and
  `Acquire` wait. `MockCommandList` writes timestamps and labels into `Commands`; `MockSilentCommandList` does nothing.
- `tests/support/profiler_session.cppm` (new, `tests.support.profiler_session`): `ProfilerSession` turns the profiler on,
  and off again at the end of the scope, because the whole program shares one. `FindRow(name)` returns a row, or null if
  there is none. `GetRow(name)` fails the test instead. The benchmarks need the first two as well.
- `tests/src/renderer/frame_graph/frame_graph_recording_tests.cpp`: expect each pass's label.
- `tests/src/renderer/frame_graph/frame_graph_resource_tests.cpp`: expect the label in the three tests that compare a
  whole list, which are about attachments, a pass without them, and a texture that can't be created. The test that
  compares only the drawing calls leaves labels out, as it does with barriers.
- `tests/src/renderer/frame_graph/frame_graph_misuse_release_tests.cpp`: expect the label in "an invalid frame still
  leaves the window's image ready to present".
- `tests/src/renderer/renderer_impl_tests.cpp`: expect the triangle's label in every list with the triangle.
- "Steady state is allocation-free" in `tests/src/renderer/frame_graph/frame_graph_tests.cpp`: use
  `MockParallelBackend`, because `MockBackend`'s list writes every label down as text, which allocates. The assertions
  stay. Its resource type then has to be step 6's `MockPodTextureFor<MockParallelBackend>`.
- In the same file, correct the comments of the two tests about the order of passes, which explain it with the sort.
  Their assertions stay.
- `tests/src/vulkan/device_selection_tests.cpp`: add the `hostQueryReset` row, and set `HostQueryReset` in
  `SuitableDevice()`.
- `tests/src/vulkan/queue_tests.cpp`: "names objects whether or not validation is on" needs `EnableDebugNames` on where
  validation is off. Set it in `QueueTestDevice`.
- Move `HeadlessRenderer` from `tests/src/vulkan/headless_tests.cpp` to the new
  `tests/src/vulkan/headless_renderer.cppm` (`tests.vulkan.headless_renderer`), because the tests for timestamps, labels
  and allocations need it too. Its checks move with it, unchanged. Give it options for validation and debug names.
  Reading the picture back stays in `tests/src/vulkan/headless_tests.cpp`. In `tests/CMakeLists.txt`, put the new file
  into the `VULKYRIE_TESTS_DIRECTORY` list in place of `tests/src/vulkan/headless_tests.cpp`.

**Write these tests:**

- `tests/src/core/static_string_tests.cpp` (new): a string literal is accepted, and an array without a null character at
  its end isn't.
- `tests/src/core/debug/profile_times_tests.cpp` (new): average, 99 of 100 and worst for hand-made lists, with one slow
  frame among them; an empty list; more than 1,000 times; for lists of every length up to 1,000, the same result as
  sorting all of them.
- `tests/src/core/debug/profiler_core_tests.cpp` (new), with times that the test chooses: names at different addresses,
  parts of names, more names than there is room for, the same new names on several threads at once; sums over calls and
  threads; 0 for a row that didn't run; the order of the rows; the first frame after turning on; waits; skipped frames;
  GPU times, also from before turning on; more than 1,000 frames while new names appear; a million calls in a frame;
  more threads than there are tables; a thread that ends right after measuring; frames that end while other threads
  measure.
- `tests/src/core/debug/profile_trace_tests.cpp` (new): the file's text, for scopes inside each other, names that JSON
  has to escape, thread names, and scopes from before the start or after the end; more than a million scopes; threads
  that write while timelines begin and end.
- `tests/src/core/debug/profiler_tests.cpp` (new), with the real clock: nothing is measured while it's off; a scope
  measures its block; the milliseconds are real ones; jobs; waits; skipped frames; turning it on and off, also inside a
  scope; no allocation once every name has run; a saved timeline, and one that can't be saved. If `VE_PROFILING` is 0,
  the file has one other test instead: the four macros are empty, and the engine has no `Profiler`, `ProfileScope`,
  `ProfileRow`, `TimeHistory` or `PassTimer`.
- `tests/src/renderer/common/pass_timer_tests.cpp` (new): nothing is written, read or created while it's off; each
  pass's time, from the end of the one before it; the time between two lists belongs to no pass; rows in the order of
  the passes; equal names are summed; a missing pass gets 0; a frame without passes doesn't repeat an older one; slots
  stay apart; more passes than there is room for; no timestamps; a frame from before measuring stopped or started again;
  several threads at once.
- `tests/src/renderer/frame_graph/frame_graph_core_tests.cpp`: for random graphs with thousands of passes, the order of
  adding fits every dependency, and every pass that isn't culled runs once.
- `tests/src/renderer/frame_graph/frame_graph_recording_tests.cpp`: each pass is timed around its barriers, its label and
  its body, for 1, 3 and 16 groups; nothing is timed while measuring is off, or in a graph without passes.
- `tests/src/renderer/frame_graph/frame_graph_misuse_release_tests.cpp`: a frame with a mistake reports no times,
  whether the mistake is found before or while the passes run.
- `tests/src/renderer/renderer_impl_tests.cpp`: nothing is measured until the profiler is on; a frame's GPU times appear
  when its slot comes round again; all times stay when it's turned off, and are gone when it's turned on again; no time
  includes a skipped frame; `FrameTimes::Cpu` leaves out both waits; a frame without passes reports no pass times;
  without GPU times, the CPU's are still there; each step of `Render` has its row and runs once per frame; a frame
  allocates nothing after warm-up, with measuring on and off, on a backend of the test's own that draws the triangle
  into `MockSilentCommandList`. Check those frames only after counting the memory: if Catch2's output also shows the
  checks that pass, each one allocates.
- `tests/src/vulkan/command_list_tests.cpp`, without a GPU: labels reach the driver, and none does if the driver can't
  begin one.
- `tests/src/vulkan/device_selection_tests.cpp`: `HasLabelReader` with no tool, with one that reads labels, with one
  that doesn't, and if Vulkan can't say.
- `tests/src/application/device_creation_info_tests.cpp`: `EnableDebugNames` is passed on; it's on by default in Debug
  only.
- `tests/src/application/engine_arguments_tests.cpp`: `--debug-names` overrides the setting, and nothing else.
- `tests/src/application/engine_tests.cpp`, `[gpu]`: the application can turn measuring on in its constructor, and a layer
  can turn it off; each of the engine's scopes ran once per frame; no frame's time includes a skipped frame, or the wait
  after it.
- `tests/src/vulkan/timestamp_pool_tests.cpp` (new): valid bits, the counter starting over, the period; a queue without
  timestamps; a count of 0; only as many are reset as asked for; every timestamp waits for all earlier work;
  `VK_NOT_READY` and errors only mean that there are no times; moving a pool; a pool that can't be created. `[gpu]`:
  after a few headless frames, the triangle has a GPU time above 0, with labels on and off, and no pool is created
  before measuring starts. The renderer still draws, and measures the CPU, if the driver can't create a pool.
- `tests/src/vulkan/pass_label_tests.cpp` `[gpu]` (new): intercept the two label functions, as `NameRecorder` in
  `tests/src/vulkan/name_recorder.cppm` does for names. With validation on, every begin has its end in the same list,
  with the pass's name. With only the switch on, that depends on whether a tool is attached. With both off, the naming
  function and the two label functions are null, `SetDebugName` still returns `Successful`, and a frame renders without
  crashing. The same holds on a driver without the extension, which the test imitates by setting the three pointers to
  null. There are no validation errors.
- `tests/src/vulkan/frame_graph_tests.cpp` `[gpu]` (new), with its own `Device`, frames and graph:
  - For 10 frames with validation on, which checks synchronization by default: one pass clears a texture, the next
    copies it to another, and a third draws over the copy with `LoadOp::Load`. There are no errors. The copy calls
    `vkCmdCopyImage2` on the list's `Handle()`, because the engine's copy functions come in phase 4. `kShaderCode` in
    `tests/src/vulkan/gpu_test_support.cppm` is enough for the pipeline.
  - **Validation reports a missing barrier.** Break one kind at a time, with a `FunctionOverride` on
    `vkCmdPipelineBarrier2`: leave out the barrier before the copy; let it wait for nothing; let the first barrier of a
    texture wait for nothing, so not for the frame before either. Each must give an error. **Record this test with
    `Execute`,** because then each fault needs a different part of validation: the check of layouts finds the first even
    without any check of synchronization, the second is found while recording, and the third only at the submit. With
    `RecordParallel` the copy is in another list than the pass it must wait for. The second fault is then found only at
    the submit too, and nothing shows that the check while recording works.
  - Two textures of different sizes, whose lifetimes don't overlap, work ([bug
    11](../known-bugs.md#11-memory-sharing-is-on-but-asserts)).
  - With names and validation off, 100 headless frames after 10 allocate only what the driver takes inside
    `vkQueueSubmit2`. The driver does allocate there: 192 bytes per submit on the RX 6900 XT. Measure that with a
    `FunctionOverride`, and require 0 for everything else.

Put every test that uses the profiler into an `#if`, because it doesn't compile if `VE_PROFILING` is 0. "A frame
allocates nothing after warm-up" still runs then, with measuring off.

**Write these benchmarks,** and run them from `clang-benchmarks-release-profiling` and from `clang-benchmarks-debug`:

- `benchmarks/src/vulkan/renderer_benchmarks.cpp` (`[vulkan]`, new): without a window, on a real GPU, how long the CPU
  and the GPU take for the triangle, and for 10 and 100 passes that each have to wait for the one before. Every row runs
  with the profiler off and on, in turn, so the difference is what measuring costs. It joins the Vulkan library's
  module, because the backend is private. The GPU's time comes from two timestamps of its own, so that it's also known
  while the profiler is off. It prints the median, 99 of 100 and the worst, because Catch2's `BENCHMARK` only knows the
  average of one time. If `VE_PROFILING` is 0, leave out the rows with the profiler on, and all of the next file.
- `benchmarks/src/core/profiler_benchmarks.cpp` (`[profiler]`, new): a scope while the profiler is off, while it's on
  and while it records a timeline, on one thread and on all at once; the end of a frame with few and many names, on one
  thread and on all; looking at the times.
- **Align the counters that several threads change** in `job_system_benchmarks.cpp`, `parallel_for_benchmarks.cpp` and
  `frame_graph_benchmarks.cpp`, with a new constant `Bench::SHARED_ALIGNMENT` of 128 bytes. Otherwise a row also
  measures what lies next to the counter on the stack, and that depends on the length of the program's path: for the
  same program, 1,024 empty jobs took 191 to 259 µs.

### 11. Count the work

**Status: done**, 2027-01-01.

**Why this step is needed:** step 10 shows that a frame was slow, but not why. The number of draws, pipeline changes and
barriers, the passes that were left out, and the memory that the graph takes give the reason. `RendererStatistics` has
fields for these already, but they are always 0, so they look like results and aren't. Phase 5's overlay shows them, and
phase 6 adds its own. Until phase 5, only tests read them.

They describe the last frame that was submitted, and there's no history: a count only changes when the scene does.
**Counting isn't part of the profiler,** so it needs no `#if`: the overlay also shows the counts in a Release build
without the profiler.

**What to do:**

1. In `engine/rhi/rendering_types.cppm`, add `CommandStatistics` after `RenderingInfo`. It can't be in
   `renderer_statistics.cppm`, because the concept in item 2 names it, and `engine/rhi` can't import the renderer's
   library. Only the tests compare two of them. `VE_INLINE` needs `vulkyrie_macros.hpp`.

   ```cpp
   /** @brief How much was recorded into a command list, or into all lists of a frame. */
   struct CommandStatistics final {
       /** @brief How many draw commands were recorded. */
       u32 DrawCalls{ 0 };

       /** @brief How many times barriers were recorded. One batch can hold many. */
       u32 BarrierBatches{ 0 };

       /** @brief How many times a pipeline was bound. */
       u32 PipelineBinds{ 0 };

       /** @brief Adds the numbers of another list.
        * @param other The numbers to add.
        * @returns The sum. */
       constexpr VE_INLINE CommandStatistics &operator+=(const CommandStatistics &other) noexcept {
           DrawCalls += other.DrawCalls;
           BarrierBatches += other.BarrierBatches;
           PipelineBinds += other.PipelineBinds;

           return *this;
       }

       /** @brief Returns whether every count is equal. */
       friend constexpr bool operator==(const CommandStatistics &, const CommandStatistics &) = default;
   };

   // Uses the defaulted `operator==` here, so the module defines it: GCC 16 crashes when a plain file that imports this
   // module is the first to compare two of these.
   static_assert(CommandStatistics{} == CommandStatistics{});
   ```

2. In `engine/rhi/backend_concepts.cppm`, require `Statistics()` from every command list. `RendererBackendCommandListOps`
   gets the parameter `const typename B::CommandList &ccl` after `cl`, and this line at its end:

   ```cpp
   { ccl.Statistics() } -> std::same_as<CommandStatistics>; // How much was recorded since the last `Begin`.
   ```

3. In `vulkan_command_list.cppm`, give `VulkanCommandList` the private member `CommandStatistics mStatistics{};` and this
   public function:

   ```cpp
   /** @brief Returns how much was recorded since the last `Begin`. */
   [[nodiscard]] VE_INLINE CommandStatistics Statistics() const noexcept {
       return mStatistics;
   }
   ```

   In `vulkan_command_list.cpp`, put these lines first in the function that each comment names:

   ```cpp
   // Begin
   mStatistics = {};

   // BindPipeline
   ++mStatistics.PipelineBinds;

   // Draw
   ++mStatistics.DrawCalls;

   // EmitBarriers
   if (imageBarriers.empty() && bufferBarriers.empty()) {
       return;
   }

   ++mStatistics.BarrierBatches;
   ```

   So an `EmitBarriers` without barriers isn't counted. More than 64 barriers still count as one batch, because the
   number shows how often passes wait, not how many calls the driver gets. Say both in the comment on `EmitBarriers`,
   and say in the one on `Begin` that it sets the counts to 0.
4. In `frame_context.cppm`, import `vulkyrie.rhi.rendering_types`, and add `GetStatistics` after `Lists`:

   ```cpp
   /** @brief Returns how much the frame recorded, over all of its command lists. All zeros until `EndFrame`. */
   [[nodiscard]] CommandStatistics GetStatistics() const noexcept {
       CommandStatistics statistics{};

       for (const auto &usedList : mUsedLists) {
           for (const typename B::CommandList *cl : usedList) {
               statistics += cl->Statistics();
           }
       }

       return statistics;
   }
   ```

   It adds up only the lists that this frame used, because the others still hold an older frame's counts. Don't let
   `EndFrame` return the sum: every caller except `Render` would ignore it.
5. In `transient_pool.cppm`, count the memory of everything the pool holds, also of what no pass uses right now, because
   the GPU's memory is taken either way:
   - Rename `GetStats` to `GetStatistics`, and give `Stats` one more field:

     ```cpp
     /** @brief The GPU memory of everything in the pool, also of what this frame doesn't use. Unlike `ImageCount` and `BufferCount`, it
      * changes as soon as something is created. */
     u64 Bytes{ 0 };
     ```

   - `Entry` gets one too, `u64 Bytes{ 0 };`, so that freeing an entry doesn't have to look its size up again.
   - `acquireFrom` needs the id itself, because the registry finds the size by it. Pass `id` instead of `id.Get()` in
     both `Acquire` functions, and take the number inside:

     ```cpp
     template <typename TResource, typename TID, typename CreateFn>
     Acquisition<TResource> acquireFrom(Pool<TResource> &pool, TID id, const TransientRequest &request, CreateFn &&create, u32 &createdCounter) {
         VASSERT(request.Lifetime.Valid(), "TransientPool::Acquire: the lifetime's LastUse must be >= its FirstUse.");

         const u32 registrationIndex = id.Get();
     ```

   - Further down in `acquireFrom`, where it fills in a new entry, add `e.Bytes = mRegistry.Requirements(id).Size;`, and
     after `++createdCounter;` add `mStats.Bytes += e.Bytes;`. Only something new needs its size, so reusing an image
     costs nothing more, and a failed create has already returned by then.
   - In `freeUnused`, add `mStats.Bytes -= e.Bytes;` after `mDeletionQueue.Push(e.Resource);`.
   - **Don't put the size into `VulkanImage` and `VulkanBuffer`.** Every barrier and every graph texture holds a copy
     of its image, so all of them would grow for a number that only creating and freeing need.
6. Let the frame graph count its own passes. In `frame_graph_types.cppm`, add a struct after
   `FrameGraphAliasingReport`. It can't be inside `FrameGraph`, which is a template: `RendererStatistics` would have to
   name a backend to use it.

   ```cpp
   /** @brief How many passes one compiled graph has. */
   struct FrameGraphStatistics final {
       /** @brief How many passes were added. */
       u32 PassesDeclared{ 0 };

       /** @brief How many of them were left out, because nothing used their results. */
       u32 PassesCulled{ 0 };
   };
   ```

   - `FrameGraphCore` gets the private member `FrameGraphStatistics mStats{};`. `Compile` fills it in after
     `buildExecutionOrder();`, and `Reset` clears it with `mStats = {};`:

     ```cpp
     const u32 passCount = static_cast<u32>(mPassNodes.size());
     mStats.PassesDeclared = passCount;
     mStats.PassesCulled = passCount - static_cast<u32>(GetExecutionOrder().size());
     ```

   - **Count in `Compile`, not in the function that returns the numbers.** A frame that runs out of memory empties the
     execution order in `Execute`, and all of its passes would count as culled.
   - `FrameGraphCore` returns `mStats` from `GetStatistics`, and `FrameGraph` passes it on:

     ```cpp
     /** @brief Returns how many passes the graph has. All zeros until `Compile`, and then the same until `Reset`. */
     [[nodiscard]] VE_INLINE FrameGraphStatistics GetStatistics() const {
         return mCore.GetStatistics();
     }
     ```

   - Keep `GetPassCount` in both classes. One test adds a pass after `Compile` and checks that the graph didn't take it,
     which numbers from `Compile` can't show.
7. In `renderer_statistics.cppm`, import `vulkyrie.rhi.rendering_types` and
   `vulkyrie.renderer.frame_graph.frame_graph_types`. One `FrameGraphStatistics` replaces the two pass counts, and one
   `CommandStatistics` the other three. Rename `TransientBytesPeak` to `TransientBytes`, and delete `PlanCacheHit`, because
   the graph keeps no plans:

   ```cpp
   /** @brief The frame count and what the last of these frames consisted of. How long it took is in `Profiler`. */
   struct RendererStatistics final {
       /** @brief How many frames were submitted. A skipped frame counts only if it was submitted without its passes; see
        * `Renderer::Render`. */
       u64 FrameIndex{ 0 };

       /** @brief How many passes the frame graph had. */
       FrameGraphStatistics Graph{};

       /** @brief The GPU memory of the images and buffers that the frame graph created itself, also of those that the frame didn't use. */
       u64 TransientBytes{ 0 };

       /** @brief How much was recorded, over all command lists. */
       CommandStatistics Commands{};
   };
   ```

   **Take only `Bytes` from the pool's `Stats`.** `ImageCount` and `BufferCount` are a frame behind, because only
   `ResetFrame` updates them, and the two "created" counts are 0 in almost every frame. `RendererStatistics` and the
   pool's `Stats` stay in the renderer's library, because no backend sees them.
8. In `Render` (`renderer_impl.cppm`), fill them in after `EndFrame`. Until then, the frame's counts are zeros, and the
   graph's images are only created in `Execute`.

   ```cpp
   frame.EndFrame();
   mDevice.Pipelines().SetRecording(false);

   mStats.Graph = mFrameGraph.GetStatistics();
   mStats.Commands = frame.GetStatistics();
   mStats.TransientBytes = mDevice.Transients().GetStatistics().Bytes;
   ```

9. In `renderer.cppm`, correct the comment on `GetStatistics`, which says that only `FrameIndex` is filled in: "Returns
   the frame count and what the last of these frames consisted of. All zeros before the first."

**Change the mocks** in `tests/support/mock_backend.cppm`:

- `MockCommandList::Counts` counts the lines of `Commands` that start with `Draw(`, `Batch(` and `BindPipeline(`. It
  needs no counters of its own, so it can't disagree with what the tests read there.
- `MockSilentCommandList::Counts` is `VE_INLINE` and returns zeros, because counting would be work that a benchmark
  measures.

**Change these tests:** `GetStats` is `GetStatistics` now, in `tests/src/renderer/common/transient_pool_tests.cpp`,
`tests/src/renderer/frame_graph/frame_graph_resource_tests.cpp` and `tests/src/vulkan/frame_graph_tests.cpp`.

**Write these tests:**

- `tests/src/renderer/common/frame_context_tests.cpp`, on `RecordingBackend`: `GetStatistics` adds up the lists of
  several groups and queues. It's all zeros until `EndFrame` and again after `BeginFrame`, and it leaves out lists that
  still hold an older frame's counts.
- `tests/src/renderer/common/transient_pool_tests.cpp`: `Bytes` is 0 for an empty pool and after a failed create. It
  grows by everything that is created, and not when a second pass gets the same image. What nobody takes counts for
  eight more frames, until the pool frees it. Give these textures a format: the ones in the file's `Fixture` have none,
  so they take no memory.
- `tests/src/renderer/frame_graph/frame_graph_tests.cpp`: the graph's numbers are zeros until `Compile`, include the
  culled passes, stay the same in `Execute`, and start over after `Reset`.
- `tests/src/renderer/frame_graph/frame_graph_core_tests.cpp`: in the random graphs, they match the passes that run.
- `tests/src/renderer/frame_graph/frame_graph_resource_tests.cpp`: a pass that can't run because memory ran out isn't
  culled.
- `tests/src/vulkan/command_list_tests.cpp`, without a GPU: a draw of 1,000 instances counts once; binding a compute
  pipeline counts too; no barriers count nothing; 65 image barriers with 129 buffer barriers take three calls to the
  driver, and count once; `Begin` sets everything to 0.
- `tests/src/renderer/renderer_impl_tests.cpp`:
  - Every field is 0 before the first frame. Five frames in a row have the same numbers, and a skipped one changes
    nothing. After a resize, the old depth image still counts for eight frames.
  - A frame without memory has one pass and none culled, 0 bytes, no draw, and one batch: the barrier that makes the
    window's image ready to present.
- `tests/src/vulkan/headless_tests.cpp` `[gpu]`, in the test that draws the triangle: 1 pass and none culled, 1 draw,
  1 pipeline bind, 2 batches, and at least 4 bytes for each pixel, which is the depth image.

`PassesCulled` is always 0 in the renderer's own tests, because it has one pass, and nothing leaves that out. Only the
frame graph's tests have culled ones.

**Benchmarks:** the trial's [numbers](#benchmarks) show almost no cost. It ran an earlier version of this code, in which
`Render` counted the passes and not `Compile`, which is the same work. If yours differs in more than that, run
`[vulkan]` again, in Release and in Debug, in turn with step 10. The frame graph benchmarks can't show what counting
commands costs, because their command list counts nothing. Look at "100 passes, several threads" first: every thread
now writes to its own list, and threads slow each other down if two of these lists share a cache line.

### 12. Update the documents

**Status: done**, 2027-01-01.

**Why this step is needed:** `frame_graph.md` is what everyone reads before working on the graph. It explains functions
that step 6 deletes (`Record`, `Submit`, `Reset(frame)`), a barrier flag that step 2 deleted (`AliasingTransition`), and
no attachments at all. Someone who follows it writes a pass that doesn't compile. The other documents list modules and
bugs whose state this phase changes.

**What to do:**

1. Write [`frame_graph.md`](../../../../docs/renderer/frame_graph/frame_graph.md) again, for a person who has never used
   the frame graph. Use whole, simple sentences, and explain every term when it first appears. Leave out the details of
   single functions, because their comments already describe them. The document has to explain the following:

   - It shows how to write a pass, with one complete example. It explains when the setup function and the execute
     function run, why the execute function can't capture variables, and why a pass has to use the handle that it got
     back.
   - It shows how a pass draws into images. It explains the order of the color attachments and the three load options.
   - It shows how to import an image, and how to choose its `Initial` and `Final` state.
   - It shows one whole frame, and says that the frame has to be submitted even if `Execute` returns `false`.
   - It follows one example frame through the six steps of `Compile`. It says that Vulkan doesn't use the memory plan yet.
   - It explains the difference between `Execute` and `RecordParallel`, and what an execute function must not do.
   - It says what a mistake does in a Debug and in a Release build, and how to find the mistakes that cause no message.
   - It shows how to add a new type of resource, and lists what doesn't work yet.

2. Search the document for `Record(`, `Submit(`, `release`, `hook`, `WorkerIndex`, `OrderingOnly`, `AliasingTransition`
   and `interprets`. Nothing may describe what's gone. Then compile every example in it.
3. In `docs/architecture.md`, add the new modules and the folder `passes/`.
4. In `.claude/rules/renderer.md`, correct "What works today". It says that the graph has no passes, and names
   `RecordTriangle`.
5. In `.claude/rules/testing.md`, correct "Only measure Release builds": the `[vulkan]` and `[profiler]` benchmarks are
   also for Debug builds, because those have [a speed target](../README.md#the-speed-target) too.
6. In `CLAUDE.md`, add `VE_PROFILE_SCOPE`, `VE_PROFILE_WAIT`, `VE_PROFILE_END_FRAME` and `VE_PROFILE_SKIP_FRAME` to the
   table of macros, and [`profiler.md`](../../../../docs/core/profiler.md) to "Where to look".
7. In [`known-bugs.md`](../known-bugs.md), update the status of bug 10, of bug 11, whose last test comes with step 10,
   and of bug 2, whose last test comes with step 9.
8. Write the numbers of [the benchmarks](#benchmarks) into this document.
9. Do [step 6 of how to work through a phase](../README.md#how-to-work-through-a-phase).

## Common mistakes

| Mistake | Result |
|---|---|
| Importing the window image with stage `None` | The layout can change while the window still shows the image. Validation didn't report it when tried, so nothing warns you |
| `Layout = Undefined` in the `Initial` of something with contents to keep | Works on some GPUs, garbage on others |
| An empty `Final` for something that lives across frames | The next frame's `Initial` is wrong whenever another pass runs last, or none does |
| Declaring a blended target with `Write` and only the write flag, instead of `AddColorAttachment` | Works on some GPUs, wrong on others |
| Calling `AddColorAttachment` in another order than the shader's outputs | Each output lands in the wrong image. Validation only notices if the formats differ |
| An `AppendBarrier` whose signature is slightly off | The type gets no barriers, which makes the graph invalid as soon as it needs one |
| Using a texture in a pass body that the pass didn't declare | Another texture may already be using its image, so the graph is invalid |
| `(void)builder.Read(handle)`, then using `handle` in the body | The graph is invalid: that handle belongs to another pass. Keep the one that `Read` returns |
| Reading timestamps before the slot's wait | The times are missing if the GPU isn't finished. The reset after it then hits timestamps that the GPU still writes, which is invalid |
| A timestamp between a pass's barriers and its body | The GPU gets slower, by 15 µs per frame with 100 passes (RX 6900 XT) |
| `VE_PROFILE_END_FRAME()` inside a scope | The time of that scope counts for the next frame |
| Checking the memory plan in a test on `MockBackend` | It has no plan, so the test compares 0 with 0 and always passes |
| Counting the culled passes with `GetExecutionOrder()` after `Execute` | A frame that ran out of memory has an empty order, so all of its passes look culled. `GetStatistics()` counts them in `Compile` |
| A condition with braces in `VASSERT_EXPR`, such as `std::span{ x }` | The macro puts the condition's text into the format string, so it throws "format error" and the message is lost. Use `VASSERT` |
| Copying or emitting barriers inside a rendering scope | Invalid. Make it a separate pass |
| Testing different things in `BeginLabel` and `EndLabel` | A label ends that never began. Invalid |
| Turning off `EnableDebugNames` but not validation, then expecting no labels | Labels stay on, and the driver allocates every frame |
| Weakening an existing graph test to pass | The tests are right, except for the ones that a step tells you to change. Fix the graph |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Converting barriers | O(barriers), one indirect call each | No, after warm-up | Small |
| No memory plan without sharing | One check per frame, and one per use of a resource | No | None. It saves 95 µs with 60 passes |
| Extra write barriers | O(accesses) | No | None |
| Joining a pass's read and write of one resource | O(reads × writes) within the pass | No | Small |
| Last usage in the pool | O(1) per transient | No | None |
| Checking the graph for mistakes | One comparison for each `Get`, about three for each `Read` and `Write`: less than 1 µs with 100 passes | Only to report a mistake | Small |
| The two states of an import | About 15 ns per import | No, after warm-up | Not measured |
| Attachments | About 20 ns per pass with three of them, one check per pass without | No, after warm-up | About 0.6 µs per pass with three |
| VMA decides which image gets memory of its own | None. Creating a depth image takes 10 µs instead of 30 µs | GPU memory in blocks of 32 to 256 MB | None. 25 µs instead of 48 µs with validation |
| Dropping the passes of a frame without memory, or with a mistake | Two checks. O(resources) in such a frame | No | None |
| The order of the passes | One step per pass, without a sort. It saves 3 µs with 100 passes | No | None |
| Times, off | One comparison per pass, and 0.2 ns per scope | No | 6 ns per scope |
| Times, on | About 1 µs per frame, and for each pass 0.05 µs on the CPU and 0.04 µs on the GPU (RX 6900 XT). If several threads record, 18 µs more on the GPU, because the driver lets it wait at the end of each list with a timestamp | Only for a name that never ran before, or for more passes than any frame before | About 3 µs per frame, and 0.2 µs per pass. With validation on, 3 µs per pass |
| Looking at the times | 0.37 ms for 100 rows, so only when somebody looks | Yes | 6 ms |
| Counting | One addition per command, and three per list. Too little to measure | No | About 0.4 µs per frame |
| Labels, if a tool reads them | 0.2 µs per pass in Release (RX 6900 XT) | **Yes**, in the driver: one copy of the text per pass | Up to 1 µs per pass. With validation on, the two calls alone take 2.2 µs |
| Labels, without such a tool or off | 2 branches per pass | No | None |
| Object names, off | None. One branch when an object is created | No | Not applicable: names are on in Debug by default |

## Tests

**Each step says which tests to change and which to write.** Change the existing ones together with the step's code,
because the step doesn't build or pass without that. Every test that no step names stays as it is.

- `headless_renderer.cppm`, from step 10 on, is for every `[gpu]` test that needs a whole renderer. It finds the shaders
  by itself. A test file that loads shaders on its own must be in the `VULKYRIE_TESTS_DIRECTORY` list in
  `tests/CMakeLists.txt`.
- The test that shows that validation reports a missing barrier, also one between two frames, is in
  [step 10](#10-time-and-label-every-pass).
- The frame graph test with compute shaders comes in phase 6, with the first of them.

**Already there, from steps 1 to 5:** `barrier_conversion_tests.cpp`; `EmitBarriers` in `command_list_tests.cpp`;
write → write, read → read, reading and writing in one pass, and accesses without a usage in `frame_graph_tests.cpp`;
barriers that name the pool's image and wait for its last user, and imports that stay out of the memory plan, in
`frame_graph_resource_tests.cpp`; the memory plan on a backend that shares memory in both files; `LastUsage` in
`transient_pool_tests.cpp`; and in `queue_tests.cpp`, that `WaitValue` asks the driver only for values it hasn't seen
([bug 22](../known-bugs.md#22-validation-misses-hazards-between-frames)).

### Benchmarks

- **Before step 2,** add a compile row and an execute row whose resources declare usages. **Done**, 2026-12-29: the two
  "with usages" rows. The other rows declare none, so they plan no barriers from step 3 on.
- After each step that changes the graph, run the frame graph benchmarks in Release, in turn with the step before, and
  add a column. `Compile` shouldn't get slower by more than a few percent.
- From step 10 on, also run the `[vulkan]` ones, in Release and in Debug. Only they include the driver's part. They show
  what measuring costs only if the build has the profiler, as `clang-benchmarks-release-profiling` does.
- To measure a commit from before step 6, first change `pooled_transients_benchmarks.cpp` there to
  `MockParallelBackend`.

Time in µs after each step, with `clang-benchmarks-release` on an i9-9900K. Each number is the lowest mean of nine runs
on one core, or of six runs on all cores for the parallel row. Step 9 was measured on 2026-12-31, in turn with step 8,
whose numbers came out within 3% of its column again. Step 10 was measured on the same day, with the profiler in the
build but off, and in turn with step 9, whose numbers came out up to 7% below its column. Step 11 was measured on
2027-01-01 in the same way, in turn with step 10, whose numbers came out up to 5% above its column. All other columns
were measured together on 2026-12-30, in turn.

| Row | Before | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| Declare 41 passes into a warm graph | 2.33 | 2.33 | 2.34 | 2.35 | 2.35 | 2.53 | 2.52 | 2.56 | 2.56 | 2.39 | 2.37 |
| Declare 41 passes into a fresh graph | 3.99 | 4.04 | 4.14 | 4.10 | 4.03 | 4.10 | 4.15 | 4.27 | 4.27 | 3.93 | 3.93 |
| Declare + compile a full frame | 7.32 | 7.45 | 6.78 | 7.04 | 4.39 | 4.35 | 4.35 | 4.38 | 4.35 | 2.96 | 3.00 |
| Compile 41 passes / 41 resources | 5.30 | 5.37 | 4.68 | 4.89 | 2.07 | 1.81 | 1.83 | 1.82 | 1.82 | 0.66 | 0.66 |
| Compile 41 passes / 41 resources, with usages | 5.37 | 5.48 | 5.46 | 5.65 | 2.63 | 2.36 | 2.39 | 2.38 | 2.38 | 1.16 | 1.18 |
| Compile a graph that is half dead | 5.57 | 5.78 | 5.02 | 5.06 | 1.81 | 1.52 | 1.52 | 1.54 | 1.56 | 0.78 | 0.79 |
| Compile only, 60 passes | 9.13 | 9.44 | 8.09 | 8.42 | 3.09 | 2.71 | 2.74 | 2.74 | 2.76 | 0.95 | 0.97 |
| Compile only, 80 passes | 14.65 | 15.37 | 12.93 | 13.29 | 4.18 | 3.78 | 3.84 | 3.85 | 3.90 | 1.24 | 1.26 |
| Compile only, 100 passes | 21.41 | 21.88 | 18.39 | 19.31 | 5.31 | 4.75 | 4.88 | 4.85 | 4.84 | 1.57 | 1.55 |
| Full frame cycle, 60 passes | 12.18 | 12.35 | 11.09 | 11.41 | 6.55 | 6.52 | 6.57 | 6.61 | 6.56 | 4.50 | 4.47 |
| Full frame cycle, 80 passes | 18.62 | 19.23 | 16.85 | 17.26 | 8.98 | 8.87 | 8.94 | 8.97 | 9.04 | 6.10 | 6.06 |
| Full frame cycle, 100 passes | 25.91 | 26.57 | 23.57 | 24.38 | 11.28 | 11.24 | 11.24 | 11.31 | 11.35 | 7.61 | 7.69 |
| Execute 41 passes (serial, fused) | 0.62 | 0.94 | 0.73 | 0.76 | 0.74 | 0.46 | 0.46 | 0.49 | 0.49 | 0.48 | 0.49 |
| Execute 41 passes, with usages | 0.63 | 1.24 | 1.24 | 1.25 | 1.25 | 0.93 | 0.93 | 0.96 | 0.96 | 0.93 | 0.96 |
| Execute 40 passes that look up 3 resources each | – | – | – | – | – | 0.97 | 0.97 | 1.00 | 1.00 | 0.98 | 0.99 |
| Record + Submit (serial) | 0.64 | 0.92 | 0.63 | 0.67 | 0.70 | – | – | – | – | – | – |
| Record + Submit (parallel), from step 6 on RecordParallel | 15.72 | 17.02 | 15.36 | 16.22 | 15.76 | 7.13 | 7.63 | 7.37 | 7.18 | 5.71 | 5.54 |
| Full frame, 32 pooled transients | 6.10 | 6.30 | 6.20 | 6.45 | 4.32 | 4.02 | 3.99 | 4.11 | 4.08 | 3.14 | 3.22 |

**Differences below 7% mean nothing:** two measurements of step 10 differ by up to 6%, and steps 6 and 7 by 7% in the
parallel row, although step 7 changes almost nothing for these graphs. The mock command list does nothing with a barrier
or a drawing call, so the driver's part isn't in the numbers.

| Step | Why the numbers changed |
|---|---|
| 2 | `Execute` names a real image in each barrier, about 8 ns each: 37 barriers without usages, 80 with |
| 3 | A graph without usages plans no barriers |
| 4 | `Execute` hands each resource 20 bytes instead of 8. Why `Compile` is 4% slower isn't known: its code didn't change |
| 5 | `Compile` makes no memory plan |
| 6 | No release lists, access hooks or releasing. The checks for mistakes make declaring 8% slower. With 100 passes that look up 3 resources each, they cost about 0.7 µs per frame |
| 7 | Nothing here, because these graphs import nothing. An import costs about 80 ns, 15 ns more than before |
| 8 | One check per pass, less than 1 ns. A pass with three attachments costs about 20 ns more than one that declares the same writes by hand |
| 9 | Nothing here. Whether every texture could be created is checked once per frame |
| 10 | Without the sort, `Compile` takes a third to a half of the time: 1.6 µs instead of 4.8 µs for 100 passes. `Execute` asks for each pass whether to measure it, which takes less than 1 ns. The parallel row is faster only because its benchmark's counter got cache lines of its own: with the same benchmark, step 9 takes 5.79 µs |
| 11 | Nothing here: every row is within 5% of step 10, measured at the same time. `Compile` counts the passes that it already goes through |

**Whole frames on a real GPU,** from `[vulkan]`: the median in µs with the profiler off → on, without a window. Measured
on 2026-12-31 on an i9-9900K and an RX 6900 XT, as the lowest of three runs.

| Frame | CPU, Release | CPU, Debug | GPU, Release |
|---|---|---|---|
| `Render`, the triangle | 21.7 → 22.8 | 37.1 → 40.9 | – |
| 10 passes, one thread | 12.7 → 14.0 | 33.5 → 38.4 | 12.9 → 13.9 |
| 100 passes, one thread | 72.0 → 78.3 | 202.9 → 223.3 | 103.6 → 107.5 |
| 100 passes, several threads | 34.4 → 40.1 | 143.8 → 167.5 | 105.4 → 123.5 |
| `Render`, with validation | 84.2 → 91.7 | 152.4 → 166.9 | – |
| 10 passes, one thread, with validation | 220.8 → 243.0 | 406.6 → 446.6 | 20.5 → 22.1 |
| 100 passes, one thread, with validation | 2,025 → 2,271 | 3,813 → 4,130 | 164.2 → 170.2 |
| 100 passes, several threads, with validation | 1,871 → 1,922 | 3,030 → 3,248 | 166.6 → 196.1 |

- Each pass draws one triangle into a texture of 256 × 256, over what the pass before it left there, so it has to wait
  for that one.
- **Validation takes most of the time of a Debug frame,** because it checks every call to Vulkan. To judge speed in
  Debug, turn it off with `--validation=off`.
- **Step 11 changes almost nothing here.** It was measured on 2027-01-01, in turn with step 10. In Debug, `Render` takes
  0.4 µs longer. No other CPU time changed by more than 3.2%, in Release or in Debug, and step 10's own runs differ by
  more than that.
- **The profiler's cost at the end of the phase,** measured on 2027-01-01 with 100 passes on one thread: 73.7 → 82.8 µs
  in Release, which is 9.1 µs, and 200.6 → 223.1 µs in Debug, which is 22.5 µs. With several threads it's 6.7 µs in
  Release and 23.1 µs in Debug. **In Release, that is close to the limit of 10 µs:** the single runs show between 8.4
  and 10.3 µs. Step 10 shows 6.6 µs on the same day, but not because it measures faster: with the profiler on, both steps
  take 83 µs. With it off, step 11 is 3 µs faster.
- With validation on, the GPU looks slower because its clock stays lower: the CPU gives it less to do. The driver mostly
  reports 0.2 GHz then, and 2.5 GHz otherwise.

The costs of the checks, imports and attachments were measured separately, with rows that aren't in the repo.

## Done when

- [x] `vkCmdPipelineBarrier2` is called in one place in `engine/`, in `EmitBarriers`
- [x] Synchronization validation, including at submit, reports nothing. A test shows that it works: it breaks barriers
      in three ways, one at a time, and one of them is the wait for the frame before
- [x] `frame_graph_resource_tests.cpp` and `pooled_transients_benchmarks.cpp` are in their builds, and the tests pass
- [x] Pressing F3 twice in the sandbox prints each pass's CPU and GPU time, in a Debug and in a `release-profiling` build.
      Pressing F4 twice saves a timeline
- [x] [ui.perfetto.dev](https://ui.perfetto.dev) opens that timeline without errors
- [x] `RendererStatistics` describes the last submitted frame. On a real GPU, the triangle has 1 pass, 1 draw, 1
      pipeline bind and 2 barrier batches, and its depth image counts as memory
- [x] In `[vulkan]` with validation off, the profiler adds less than 10 µs to a frame of 100 passes on the CPU in a
      `release-profiling` build, and less than 30 µs in Debug
- [x] In a Release build without the profiler, all tests pass, and `nm -C` finds no `Profile`, `PassTimer` or
      `TimestampPool` in the sandbox
- [x] A RenderDoc capture shows the object and pass names in a Debug build, and in a Release build with
      `--debug-names=on`
- [x] With neither switch on, the engine doesn't ask for `VK_EXT_debug_utils`, and a Debug build logs no warning about
      it. A Release build can't show the second part, because its presets compile warnings out
- [x] With `EnableDebugNames` and validation off, the engine allocates nothing in a frame after warm-up. Only the driver
      may, inside `vkQueueSubmit2`
- [x] A frame without memory for its textures is still presented, and the next one is drawn. So is a frame whose graph
  has a mistake, in a Release build
- [x] [`known-bugs.md`](../known-bugs.md) says "fixed" for every bug listed at the top, except the last part of bug 12,
      which is phase 4's
- [x] The benchmark numbers of the last step are in this document, and no row is slower without a reason

**Checked on 2027-01-01,** with the finished phase and Clang: every target builds without warnings in Debug, in Release
and in Release with the profiler, and the whole test suite passes in each (1,443, 1,369 and 1,455 tests, none skipped).
Both apps run with validation on and report nothing. F3 and F4 were pressed through an X server, in both builds that the
list above names.

**The phase was finished on 2027-01-01.** Raj checked the timeline in Perfetto and the names in RenderDoc by hand.

**Starting RenderDoc on Linux** needs two variables:

```bash
XDG_SESSION_TYPE=x11 VK_LOADER_DRIVERS_SELECT='radeon*' qrenderdoc
```

- The first one makes the sandbox use X11, because Fedora's RenderDoc is built without Wayland support.
- The second one loads only the AMD driver. Without it, the sandbox crashes at startup: RenderDoc doesn't pass our
  allocation callbacks on to the drivers, but the Vulkan loader uses them to free the memory of every driver that found
  no GPU. On a machine with another GPU, use the name of its file in `/usr/share/vulkan/icd.d`.

**Not checked at all:** GCC with the last versions of steps 11 and 12, any GPU other than the RX 6900 XT, and Windows with
MSVC or MinGW.

**Suggestion for the end of this phase:** set up automated builds. The repo has no `.github/workflows`, and from here on
the `[gpu]` tests can run on the software driver, on any machine.
