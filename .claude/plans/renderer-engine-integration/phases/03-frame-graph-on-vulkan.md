# Phase 3: Frame graph on Vulkan

**Goal:** passes say what they read and write. The graph does all barriers and owns all per-frame textures. Every pass
is timed.

**You'll see:** the same triangle, drawn by a frame graph pass. RenderDoc shows named passes. F3 in the sandbox prints
how long each pass took, on the CPU and on the GPU.

**Needs first:** phase 2.

**Bugs fixed:** [7](../known-bugs.md#7-no-barrier-between-two-identical-writes),
[8](../known-bugs.md#8-reused-textures-dont-wait-for-the-previous-frame),
[9](../known-bugs.md#9-barriers-name-a-graph-id-not-a-resource),
[10](../known-bugs.md#10-parallel-recording-puts-barriers-last),
[11](../known-bugs.md#11-memory-sharing-is-on-but-asserts), and the frame graph part of
[12](../known-bugs.md#12-templates-that-dont-compile-once-used).

**This is the phase to be slowest and most careful in.** A mistake here doesn't fail; it flickers on someone else's
machine. Read [`docs/renderer/frame_graph/frame_graph.md`](../../../../docs/renderer/frame_graph/frame_graph.md) first.

The project builds after every step. Add and run [the new benchmark rows](#benchmarks) before step 2. Run the whole test
suite once, after step 12.

## Files

| Action | Files |
|---|---|
| Add, public | `engine/rhi/rendering_types.cppm` (`vulkyrie.rhi.rendering_types`), `engine/renderer/common/gpu_profiler.cppm` (`vulkyrie.renderer.common.gpu_profiler`), `engine/renderer/renderer_statistics.cpp`. List both modules in `engine/rhi.cppm` and `engine/renderer.cppm` |
| Add, private | `engine/renderer/passes/triangle_pass.cppm` (`vulkyrie.renderer.renderer_impl:internal.passes.triangle_pass`), `engine/vulkan/vulkan_timestamp_pool.{cppm,cpp}` (`vulkyrie.vulkan.vulkan_renderer:internal.vulkan_timestamp_pool`) |
| Add, sandbox | `examples/sandbox/src/statistics_layer.{cppm,cpp}` |
| Change, renderer | `engine/renderer/frame_graph/*` and `resources/*`, `engine/renderer/{renderer,renderer_impl,renderer_statistics}.cppm`, `engine/renderer/common/{frame_context,resource_lifetime,transient_pool}.cppm` |
| Change, RHI | `engine/rhi/{backend_concepts,barrier_types,device_creation_info,rhi_types,viewport_types}.cppm` |
| Change, Vulkan | `engine/vulkan/vulkan_{backend,command_list,context,renderer}.*`, `engine/vulkan/{vulkan_utilities.cppm,vulkan_device_selection.cpp}` |
| Change, application | `engine/application/{application.cppm,application.cpp,device_creation_info.cppm}`, `engine/core/types/application_types.cppm`, `examples/sandbox/src/sandbox_application.cppm` |
| Change, tests | `tests/support/mock_backend.cppm`, `tests/CMakeLists.txt`, `benchmarks/CMakeLists.txt`, and the files under [Tests](#tests) and [Benchmarks](#benchmarks) |
| Change, documents | `docs/renderer/frame_graph/frame_graph.md`, `docs/architecture.md`, `README.md`, `.claude/rules/{renderer,testing}.md` |

## Steps

### 1. Make the resource types compile

**Status: done**, 2026-12-29.

- `FrameGraphTexture` and `FrameGraphBuffer` (`engine/renderer/frame_graph/resources/`) use `Device::Transients()` and
  `Device::GetTransientRegistry()`, in the code and in the comment that names `GetRegistry()`.
- Add `template class` lines for `FrameGraph`, `FrameGraphTexture` and `FrameGraphBuffer` with `VulkanBackend` in
  `vulkan_renderer.cpp`. The next mismatch then fails the build, not the first use. Delete the two `static_assert`s on
  `FrameGraphResourceType` there and their comment: the new lines check more.
- **Those lines don't cover member templates.** `AddPass`, `Create`, `Import` and step 7's attachment functions compile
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
- The aspect is colour, or depth for a depth format, or depth **and** stencil for a format with both: [Vulkan requires
  both](https://docs.vulkan.org/refpages/latest/refpages/source/VkImageMemoryBarrier2.html) unless
  `separateDepthStencilLayouts` is on, which the engine doesn't ask for.
- `ReadbackImage` uses it too: a `BufferBarrier` from `{ Copy, TransferWrite }` to `{ Host, HostRead }`.

**The conversions** are `ToVk...` functions in `vulkan_utilities.cppm`, beside the others.

- **Stages and access have the same names in Vulkan, one to one.** `PipelineStage::X` is `VK_PIPELINE_STAGE_2_X_BIT` and
  `AccessFlags::X` is `VK_ACCESS_2_X_BIT`. Only endings differ: `_BIT_EXT` for `TaskShader` and `MeshShader`, `_BIT_KHR`
  for `RayTracingShader` and everything with `AccelerationStructure`. `None` is 0. Use one `constexpr` array indexed by
  bit and a loop over the set bits. A bit without an entry asserts.
- **The conversion never adds a flag.** Vulkan gets what the pass declared. An attachment reads as well as writes, and
  step 7 declares both.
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

**The concept, both mock command lists and the table in [portability.md](../portability.md#how-operations-map) change in
the same commit.** Over the phase, the concept gains:

| Step | Added |
|---|---|
| 2 | `EmitBarriers(std::span<const ImageBarrier<Image>>, std::span<const BufferBarrier<Buffer>>)`, instead of today's |
| 7 | `BeginRendering`, `EndRendering`, `SetViewport`, `SetScissor`; `Extents` on an image, an `Extent3D` as `VulkanImage` has already |
| 8 | `BindPipeline`, `Draw` |
| 10 | The type `TimestampPool` with `Create`, `Reset`, `Read`, `Elapsed`; `WriteTimestamp`, `BeginLabel`, `EndLabel` |
| 11 | `Counts` |

- `MockCommandList` also writes every call, in order, into a list of strings, `Commands`: `Begin` first, then for
  example `BeginRendering(color=1,depth=2)` and `Draw(3,1,0,0)`, and `End` last. `Begin` empties it.
  `MockQueue::Submit` copies the strings to `MockDisplay` if the list has them, so renderer tests can read them.
- `BarrierBatches` keeps its text. `e<n>` becomes the image's id. The types in `frame_graph_test_support.cppm` get an
  `AppendBarrier` that puts the graph's entry id there, so today's expected strings stay. It prints the discard part
  when `Before.Layout` is `Undefined` and `Before.Stages` isn't `None`.
- `MockSilentCommandList` gets empty `VE_INLINE` functions.
- `MockImage` gets `Extents`, filled in by `CreateImage` and by the swapchain's `Acquire` (step 7).

### 3. Barriers between writes

**Status: done**, 2026-12-29.

Three fixes in `buildBarriers`:

1. **Skip a barrier only if the usage stays the same and doesn't write**
   ([bug 7](../known-bugs.md#7-no-barrier-between-two-identical-writes)). `IsWriteAccess` goes in `barrier_types.cppm`,
   as one mask of all writing flags.
2. **One barrier per resource and pass.** A pass that reads and writes one resource has two accesses, and the write
   names a newer version, so match them by entry. Join them with `MergeUsage`, which asserts if they name different
   layouts: an image has one layout during a pass. Two barriers for one image in one batch have no order between them.
3. **Skip an access without a usage, and leave the current usage as it is.** Today such a read, after an access with a
   usage, plans a barrier to layout `Undefined`, which Vulkan forbids. The builder's comment already promises no
   barrier. After this, an empty `Before` always means "first use", which step 4 needs. Check this before looking at
   what the resource takes over, so that a takeover's wait goes to the first access that has a usage.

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
  always the right predecessor's. Nor can a barrier look up what the barrier before it did, because step 9 records
  several groups of passes at the same time.
- A barrier covers everything submitted earlier on the same queue, including the previous frame. That's why no semaphore
  is needed.
- `EntryState` stays at 24 bytes, and `ResourceLifetime` at 8. The final usage stays in the core's `mCurrentUsages`,
  which must therefore keep its values from `Compile` until `Reset`.
- `barrier_types.cppm` needs `static_assert(ResourceUsage{} == ResourceUsage{});`, as `Extent2D` has: GCC 16 crashes if
  a file outside the module is the first to use a defaulted `==`.
- **Within a frame, the wait can still be for the wrong resource until step 5.** The core plans a takeover for every
  backend, so `Before` isn't empty when two resources share an image, and the pool's value isn't used.

### 5. Turn memory sharing off

Set `VulkanBackend::kHasMemoryAliasing = false`. Whole-image reuse through the pool stays.

**The core must stop planning takeovers as well.** Whatever the backend, it gives a resource that takes over another's
bytes a first barrier that waits for that other resource. On Vulkan nothing is taken over, and `Before` wouldn't be
empty, so step 4's wait for the image's real last user would be lost. Pass `B::kHasMemoryAliasing` to
`FrameGraphCore::Compile`, and skip the search for predecessors if it's false. This also fixes the rest of [bug
8](../known-bugs.md#8-reused-textures-dont-wait-for-the-previous-frame), the wait within a frame.

The plan itself stays: `FrameGraphAliasingReport` says what sharing would save. Correct the two comments that say such a
backend reports a size of 0, on `Compile` and in `buildAliasingPlan`.

Later, if `FrameGraphAliasingReport` shows it would save more than about 64 MB at 4K: add `CreateHeap`, and
`CreateImage` at an offset in a heap (`vmaCreateAliasingImage2`), and cache images by (descriptor, heap, offset) so
nothing is created per frame.

### 6. Import with a known state

`ImportState` goes in `frame_graph_types.cppm`:

```cpp
struct ImportState final {
    ResourceUsage Initial{};   // how it was last used, before this frame
    ResourceUsage Final{};     // how it must be left. Empty: as its last pass leaves it
};

template <FrameGraphResourceType<B> T>
FrameGraphHandle<T> Import(StaticString name, const typename T::Descriptor &, T &&resource, const ImportState &state = {});
```

- `FrameGraphTexture<B>::Wrap(image)` makes one from an existing image, and `FrameGraphBuffer<B>::Wrap(buffer)` does
  the same for a buffer. A wrapped resource has no registered description: import it with an empty id,
  `TransientTextureID{}`.
- `Compile` must not ask an import how much memory it needs, because the registry asserts on an empty id.
- **A pass reads a texture's size from `Image().Extents`,** which works for both kinds.
- The core keeps a short list of imports with their states. `buildBarriers` starts each from `Initial`, and plans the
  final barriers after the last pass, by step 3's rules. They're recorded even if every pass was culled.

Phase 6 imports the buffer that holds every object this way: it lives across frames, so its `Initial` is how the frame
before left it.

**The window image:**

```cpp
const ImportState window{
    .Initial = { .Stages = PipelineStage::ColorAttachmentOutput, .Access = AccessFlags::None, .Layout = ImageLayout::Undefined },
    .Final = { .Stages = PipelineStage::None, .Access = AccessFlags::None, .Layout = ImageLayout::Present },
};

auto target = mFrameGraph.Import("Window", TransientTextureID{}, FrameGraphTexture<B>::Wrap(image.Image), window);
```

**`Initial.Stages` must not be `None`.** The submit waits for the window to release the image, at `ALL_COMMANDS`. A
barrier that starts at no stage isn't connected to that wait, so the layout change could happen while the image is still
on screen. Naming a stage the wait covers connects them.

`Final` names no stage and no access: the frame's last semaphore already covers all commands, and [presenting does the
rest](https://docs.vulkan.org/refpages/latest/refpages/source/VkPresentInfoKHR.html).

**The image of a headless renderer** ends ready to be copied, which is what `ReadbackImage` expects:

```cpp
const ImportState headless{
    .Initial = { .Stages = PipelineStage::Copy, .Access = AccessFlags::None, .Layout = ImageLayout::Undefined },
    .Final = { .Stages = PipelineStage::Copy, .Access = AccessFlags::TransferRead, .Layout = ImageLayout::TransferSource },
};
```

`Initial` names the stage in which the last frame's `Final` ended. That links the two frames.

### 7. Attachments

Passes never call `vkCmdBeginRendering`. They declare:

```cpp
data.Color = builder.SetColorAttachment(0, data.Color, { .Load = LoadOp::Clear, .Store = StoreOp::Store, .Clear = glm::vec4(0.0f) });
data.Depth = builder.SetDepthAttachment(data.Depth, { .Load = LoadOp::Clear, .Store = StoreOp::DontCare, .ClearDepth = 0.0f });
```

A new file, `engine/rhi/rendering_types.cppm`, gets the types. Delete the commented-out `LoadOp` and `StoreOp` in
`rhi_types.cppm`.

```cpp
enum class LoadOp : u8 { Load, Clear, DontCare };
enum class StoreOp : u8 { Store, DontCare };

struct ColorAttachmentOptions final {
    LoadOp Load{ LoadOp::Clear };
    StoreOp Store{ StoreOp::Store };
    glm::vec4 Clear{ 0.0f };
};

struct DepthAttachmentOptions final {
    LoadOp Load{ LoadOp::Clear };
    StoreOp Store{ StoreOp::Store };
    f32 ClearDepth{ 0.0f };   // the far end: depth is reversed
};

template <typename TImage> struct ColorAttachment final { TImage Image{}; ColorAttachmentOptions Options{}; };
template <typename TImage> struct DepthAttachment final { TImage Image{}; DepthAttachmentOptions Options{}; };

template <typename TImage> struct RenderingInfo final {
    Extent2D Extents{};
    std::span<const ColorAttachment<TImage>> Colors{};
    const DepthAttachment<TImage> *Depth{ nullptr };   // null without depth
};
```

- **Declaring an attachment also declares the write, with the right usage,** so a pass can't forget it. Like `Write`,
  both functions are `[[nodiscard]]` and return the new handle.

| Attachment | Stages | Access | Layout |
|---|---|---|---|
| Colour | `ColorAttachmentOutput` | `ColorAttachmentRead`, `ColorAttachmentWrite` | `ColorAttachment` |
| Depth | `EarlyFragmentTests`, `LateFragmentTests` | `DepthStencilAttachmentRead`, `DepthStencilAttachmentWrite` | `DepthStencilAttachment` |

- The read is always there, because blending, the depth test and `LoadOp::Load` all read.
- Around the body the graph emits the barriers, calls `BeginRendering`, sets the full viewport and scissor, and calls
  `EndRendering` afterwards. Bodies only bind and draw; one may set a smaller scissor, as phase 5's UI pass does.
- Compute and copy passes declare no attachments and get no rendering scope.
- `StoreOp::DontCare` for depth that nothing reads later saves memory bandwidth.
- **How it's stored:** one block in the frame arena with up to `kMaxColorAttachments` colour slots and one for depth.
  `TypedPass` points to it, null for passes without attachments. A slot holds the handle, the options and a function
  pointer that gets the image out of the entry. The two functions accept any resource type with an `Image()`, because
  `frame_graph.cppm` can't name `FrameGraphTexture`, whose file imports it.
- **Asserts in the graph:** a gap in the slots, a slot set twice, `LoadOp::Load` on a texture the same pass created, and
  attachments of different sizes in one pass (checked while recording: that's when the images are known).
- **Assert in `VulkanCommandList::BeginRendering`:** an image with more than one mip or layer, because an image has a
  single view of all of it.
- `ScissorRect` goes in `viewport_types.cppm`: `i32 X, Y` and `u32 Width, Height`.
- **Left for later:** depth that's tested but not written (phase 9), whole-number clear values (phase 11), stencil.

### 8. The triangle as a pass

`engine/renderer/passes/triangle_pass.cppm` starts with `export module
vulkyrie.renderer.renderer_impl:internal.passes.triangle_pass;`, and `renderer_impl.cppm` lists it with `export import`.
The Vulkan library instantiates it, and [Clang needs that form for it](../../../rules/modules.md).

```cpp
template <RendererBackend B>
void AddTrianglePass(FrameGraph<B> &graph, FrameGraphHandle<FrameGraphTexture<B>> &target, TransientTextureID depth, typename B::Pipeline pipeline) {
    struct PassData {
        FrameGraphHandle<FrameGraphTexture<B>> Color, Depth;
        typename B::Pipeline Pipeline;
    };

    const PassData &data = graph.template AddPass<PassData>(
        "Triangle",
        [&](auto &builder, PassData &pass) {
            pass.Color = builder.SetColorAttachment(0, target, { .Clear = glm::vec4(0.01f, 0.01f, 0.01f, 1.0f) });
            pass.Depth = builder.SetDepthAttachment(builder.template Create<FrameGraphTexture<B>>("Depth", depth), { .Store = StoreOp::DontCare });
            pass.Pipeline = pipeline;
        },
        [](const PassData &pass, FrameGraphPassContext<B> &context) {
            context.Commands.BindPipeline(pass.Pipeline);
            context.Commands.Draw(3, 1, 0, 0);
        });

    target = data.Color;
}
```

- The clear colour is the one in `triangle.png`. Another one fails the golden image.
- The execute function can't capture, so the pipeline travels in the pass data.
- The import and the pass go straight into `Render`: it's a few lines. `buildGraph` arrives with phase 6's passes.
- **Keep `if constexpr (GraphicsAPI::Vulkan == B::kType)`** around adding the pass and building its pipeline, until
  phase 6 deletes the triangle. The mocks have no shaders, so for them the graph has no passes. It breaks
  [rule 9](../architecture.md#rules), for code that's about to go.
- Register the depth description at startup and in `updateSwapchain`, not every frame, and not while the window has no
  size.
- **On resize, old sizes leave unused images in the pool.** Call `TransientPool::TrimUnused(8)` right after
  `ResetFrame`; nothing calls it today. While someone drags the window, every frame can have a new size, so about ten
  old depth images are alive at once: 330 MB at 4K. They're gone about ten frames after the dragging stops.
- Record with `Execute()`: one thread, barriers in place.
- Delete `RecordTriangle`, and the depth image and `createDepthImage` in `RendererImpl`.

**The order of a frame:**

| # | Step |
|---|---|
| 1 | Device lost? Recreate the swapchain if it's dirty. Wait for the slot. Acquire |
| 2 | `DeletionQueue::BeginSlot` |
| 3 | `TransientPool::ResetFrame`, then `TrimUnused(8)` |
| 4 | Read the timings of the slot's last frame, then reset its timestamps (step 10) |
| 5 | `FrameGraph::Reset`, `FrameContext::BeginFrame` |
| 6 | Import the window's or the headless image, add the triangle pass, `Compile` |
| 7 | `Execute`, `EndFrame` |
| 8 | Submit, present |
| 9 | Fill in the statistics (step 11), count the frame |

**When a texture can't be created.** GPU memory can run out in any frame, and by then the window image is acquired and
has to be presented.

1. `TransientPool` remembers that a create failed (`Failed()`), until the next `ResetFrame`.
2. `Execute` acquires everything before it records anything. If something failed, it runs no pass. It only takes each
   import from `Initial` to `Final`, so that the window image can be presented, releases what it acquired, and returns
   `false`. Don't make the result `[[nodiscard]]`: about 40 tests ignore it.
3. The renderer submits, presents and counts the frame as usual, and `Render` returns `Skipped`. The next frame tries
   again. What the window shows for that one frame is undefined, usually an older picture.
4. What was acquired before the failure now has a `LastUsage` that never happened, and the real one is lost. So the
   `ResetFrame` after a failed frame sets the `LastUsage` of everything taken in that frame to
   `PipelineStage::AllCommands` with `AccessFlags::MemoryRead | AccessFlags::MemoryWrite`. The next user then waits for
   all earlier work.

**This is the only skipped frame that changes something.** Say so on `Render` and on `RendererStatistics::FrameIndex`,
whose comments say the opposite.

### 9. Parallel recording that's correct

`RecordParallel` runs the bodies first, and `Submit` emits every barrier afterwards
([bug 10](../known-bugs.md#10-parallel-recording-puts-barriers-last)). Two functions replace the four:

```cpp
bool Execute(FrameContext<B> &frame, GpuProfiler<B> *profiler = nullptr);          // one thread, one list
bool RecordParallel(FrameContext<B> &frame, GpuProfiler<B> *profiler = nullptr);   // a list per group of passes
```

The profiler comes with step 10. Both do the same:

1. Acquire every transient, in first-use order. If one couldn't be created, do what step 8 says and stop.
2. Run the access hooks, on the calling thread.
3. Split the execution order into consecutive groups: one for `Execute`, `min(passes, frame.GetWorkerCount())` for
   `RecordParallel`. Group `g` of `n` takes the passes from `count * g / n` up to `count * (g + 1) / n`. With no passes
   there's still one group if there are final barriers.
4. Each group records its passes into its own list: barriers, begin rendering, body, end rendering. The last group adds
   the final barriers.
5. Release every transient. `Reset()` asserts that none is left.

- **Group `g` records into `frame.AcquireCommandList(g, QueueType::Graphics)`.** Every index has its own pool, a pool is
  reset once per frame, and `Lists` returns the lists in index order, which is the order of the passes. One thread
  records a group from start to end; which one doesn't matter. So delete the assert that compares the frame's worker
  count with the job system's, and let `FrameContext`'s comments say "group" where they say "worker".
- **`FrameGraphPassContext::WorkerIndex` stays the thread's number from the job system,** not the group's. Per-worker
  storage is indexed by it. `Execute` passes 0.
- Each group has its own `BarrierBatch`, in a vector that grows to the most groups used. Threads write to neighbours at
  the same time, so align them to `VE_CACHE_LINE_SIZE`.
- With one group, don't go through `ParallelFor`. On a backend with `kRecordsInParallel = false`, `RecordParallel` is
  `Execute`.
- **Both must work more than once on one compiled graph.** The benchmarks do that.
- Remove `Record`, `Submit` and `releaseAfter`, and the per-pass release lists in the core that only `releaseAfter`
  used. The pool reuses images by their lifetimes, so nothing needs releasing between passes.
- Correct the comments that name `Record`, `Submit` or one list per worker: `AddPass`, `Reset`, `HasPlacedAcquire`, both
  contexts, `ResourceBarrier`, `MockParallelBackend`.

The renderer keeps using `Execute` until phase 10 measures whether parallel is faster. **The fix is made now** because
every later pass is written against this interface.

### 10. Time and label every pass

One pass records, in this order:

```
BeginLabel → timestamp → barriers → BeginRendering → body → EndRendering → timestamp → EndLabel
```

**Timestamps.** A backend's `TimestampPool` holds a fixed number of GPU times:

```cpp
static std::expected<TimestampPool, StatusCode> Create(Context *, QueueType, u32 capacity);
void Reset();                                        // the GPU must be finished with it
[[nodiscard]] bool Read(u32 count);                  // fetches the first `count` times. Never waits. False if there are none
[[nodiscard]] f32 Elapsed(u32 from, u32 to) const;   // milliseconds between two of the times that `Read` fetched

void CommandList::WriteTimestamp(TimestampPool &, u32 index);
```

- **A timestamp is taken when everything before it has finished** (`VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT`). [Direct3D 12
  has only that kind](https://learn.microsoft.com/en-us/windows/win32/direct3d12/timing), so there's no stage to choose.
- Each pass has two, because phase 10 splits a frame into two submits and the time between them belongs to no pass. Pass
  `i` in the execution order uses `2i` and `2i + 1`, so two groups never share one.
- **Read a slot's results right after waiting for that slot,** then reset the pool. The GPU has finished with it, so
  reading never stalls.
- The CPU does the reset (`vkResetQueryPool`), which needs the feature `hostQueryReset`. Add it to
  `kRequiredDeviceFeatures`, with its row in the device selection test. Every Vulkan 1.2 device has it, so no GPU is
  turned away. `Create` resets the pool as well: reading a query that was never reset is invalid.
- `Read` doesn't pass `VK_QUERY_RESULT_WAIT_BIT`, and calls nothing for a count of 0, which Vulkan forbids. It returns
  `false` for `VK_NOT_READY` and for every error. Missing times aren't worth stopping for, and if the GPU is lost, the
  next submit finds out.
- `Elapsed` subtracts, masks to `TimestampValidBits`, which also handles [the counter starting
  over](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdWriteTimestamp2.html), and multiplies by
  `TimestampPeriodNs`. Make that a pure function, so a test can reach it.
- **On your GPU one queue family has 0 valid bits**, meaning no timestamps. For such a queue `Create` succeeds without a
  query pool, `WriteTimestamp` does nothing and `Read` returns `false`.

**`GpuProfiler<B>`** belongs to `RendererImpl`, declared after `mDevice` so that it's destroyed first. `Execute` gets a
pointer to it; without one, nothing is timed.

```cpp
template <RendererBackend B> class GpuProfiler final {
public:
    static constexpr u32 kMaxPasses = 64;

    explicit GpuProfiler(typename B::Context &context);
    [[nodiscard]] StatusCode Initialize();     // one timestamp pool per slot. Called by `InitializeContext`

    // After the slot's wait: stores the times of its last frame, then empties the slot. Returns that frame's GPU time, if known.
    std::optional<f32> BeginSlot(u32 slot);

    void SetPassCount(u32 count);              // the calling thread, before recording
    void BeginPass(typename B::CommandList &, u32 index, StaticString name);   // any thread. `index` is the place in the order
    void EndPass(typename B::CommandList &, u32 index);
    [[nodiscard]] std::span<const PassTimes> Passes() const noexcept;
};
```

- Each slot keeps how many passes ran, and each one's name and CPU time. A pass writes only its own entry, so groups
  share nothing.
- **`BeginSlot` sets the slot's count back to 0.** A frame that runs no pass, as in step 8, would otherwise report the
  passes of an older one.
- When a slot is read, that frame's GPU and CPU times are stored together, so they line up. Without timestamps, only the
  CPU times are stored.
- Passes with the same name in one frame share a row, summed. Names are compared by their text. Look from the row after
  the last one found: passes usually run in the same order, so it's one comparison each. A known pass that didn't run
  gets 0.
- The 64 rows are reserved at startup, about 500 KB, so they never move. Passes beyond 64 are drawn but not timed, with
  one warning in the log.
- A pass's CPU time is its barriers and its body. The frame's GPU time goes from the first pass's start to the last
  pass's end.

**The numbers are in `RendererStatistics`,** in three forms over the last 1,000 frames: the average, the time that 99 of
100 frames stay under, and the worst. **Don't smooth.** At 300 FPS a slow frame every half second disappears in an
average, and it's exactly what [the target](../README.md#the-speed-target) forbids.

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

struct PassTimes final { StaticString Name; TimeHistory Gpu; TimeHistory Cpu; };

// In RendererStatistics, instead of GpuFrameMs:
TimeHistory CpuFrame;                 // from one `Render` to the next
TimeHistory GpuFrame;
std::span<const PassTimes> Passes;    // in the order they first ran
```

- `Summarize` (`renderer_statistics.cpp`) copies the values to the stack and takes number `(99 * count + 99) / 100` from
  the smallest, with `std::ranges::nth_element`. It allocates nothing. Call it only when somebody looks: it's slow in a
  Debug build.
- **The CPU time of a frame must not span a skipped one,** or a minimised window would leave one huge value. At the top
  of `Render`, take the last frame's start with `std::exchange(mPreviousFrameStart, std::nullopt)`, and set it again
  only when a frame was rendered. Every early return is then covered.

**Seeing them.** `Application::GetRenderer()` arrives here; it asserts while there's no renderer yet. The sandbox gets a
small layer that prints a table when F3 is pressed: one row per pass, one for the frame, and a dash for a time that
isn't known. Use `std::println`, not `VINFO`: Release builds compile that out, and Release is where times matter. Phase
5's overlay replaces it, on the same key.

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

- **It travels like the validation switch.** Add `bool EnableDebugNames` to `DeviceCreationInfo`, off by default.
  `MakeDeviceCreationInfo` copies it and applies the environment variable, as it does for `VULKYRIE_VALIDATION`.
  `application.cpp` logs it beside "Enable Validation".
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

| `RendererStatistics` | Where it comes from |
|---|---|
| `PassesDeclared` | `FrameGraph::GetPassCount()` |
| `PassesCulled` | That, minus the length of the execution order |
| `DrawCalls`, `PipelineBinds`, `BarrierBatches` | Each command list counts into a `CommandCounts` (`rendering_types.cppm`), which `Begin` clears and `Counts()` returns. `FrameContext::EndFrame` returns the sum of the frame's lists. Not `[[nodiscard]]`: its tests ignore it |
| `TransientBytes`, today `TransientBytesPeak` | What the pool holds: a new `Bytes` in `TransientPool::Stats`, from the registry's requirements, added on create and subtracted on trim |
| `GraphCompileMs`, `CpuRecordMs` | `std::chrono::steady_clock` around `Compile` and `Execute` |

- They describe the last frame, not a history. A batch counts only if it had a barrier in it.
- Delete `PlanCacheHit`: the graph keeps no plans.
- Correct the two comments that say only `FrameIndex` is filled in (`renderer.cppm`, `renderer_statistics.cppm`).

### 12. Update the frame graph document

[`frame_graph.md`](../../../../docs/renderer/frame_graph/frame_graph.md):

| Section | Change |
|---|---|
| Quick start | Attachments instead of `BindRenderTarget`; the size from `Image().Extents` |
| Setup and execute, "Why pass bodies cannot capture", "Running the compiled frame" | `Execute` and `RecordParallel`, groups, the failed texture; `Record` and `Submit` go |
| "Declaring what a pass touches" and the `Builder` table | `SetColorAttachment`, `SetDepthAttachment`. A second layout for one resource asserts; it doesn't replace the first |
| Lifetimes step, barriers step, "The aliasing discard", troubleshooting table | No release lists; when a barrier is skipped; one barrier per resource and pass; takeovers only with `kHasMemoryAliasing`; `Undefined` instead of `AliasingTransition` |
| `FrameGraph<B>` table, contexts, `ResourceBarrier` | `Import` with a state, the return values, `BarrierBatch`, `ImageBarrier`, `BufferBarrier` |
| Lifetimes, the two kinds of aliasing, the report | What `FinalUsage` and `LastUsage` are for; `GetTransientRegistry()`; `BlockCount` is missing from the report |
| "Adding your own resource type" | `AppendBarrier`, and what happens without it |
| Known limitations | Only queue scheduling and byte offsets remain |

Also `docs/architecture.md` (the new modules, `passes/`, the partitions), `.claude/rules/renderer.md` ("What works
today"), `README.md` (`VULKYRIE_DEBUG_NAMES`), and [step 6 of how to work through a
phase](../README.md#how-to-work-through-a-phase).

## Common mistakes

| Mistake | Result |
|---|---|
| Importing the window image with stage `None` | Tearing or a validation error on some drivers |
| `Layout = Undefined` in the `Initial` of something with contents to keep | Works on some GPUs, garbage on others |
| Declaring a blended target with `Write` and only the write flag, instead of `SetColorAttachment` | Works on some GPUs, wrong on others |
| `StoreOp::DontCare` on something a later pass reads | Works on some GPUs, garbage on others |
| An `AppendBarrier` whose signature is slightly off | The type gets no barriers. Debug builds assert |
| Reading timestamps before the slot's wait | Results of an older frame, or none |
| Copying or emitting barriers inside a rendering scope | Invalid. Make it a separate pass |
| Testing different things in `BeginLabel` and `EndLabel` | A label ends that never began. Invalid |
| Turning off `EnableDebugNames` but not validation, then expecting no labels | Labels stay on, and the driver allocates every frame |
| Weakening an existing graph test to pass | The tests are right, except for [the ones listed here](#tests-whose-expectations-change). Fix the graph |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Converting barriers | O(barriers), one indirect call each | No, after warm-up | Small |
| Extra write barriers | O(accesses) | No | None |
| Joining a pass's read and write of one resource | O(reads × writes) within the pass | No | Small |
| Last usage in the pool | O(1) per transient | No | None |
| Timestamps | 2 per pass, one read and one reset per frame | No | None |
| Pass and frame times | 2 clock reads per pass, O(passes) to store; O(1,000) per summary, only while somebody looks | 500 KB at startup | A summary is slow; it only runs when asked for |
| Counting | One addition per command | No | None |
| Labels, on | 2 calls per pass: 0.06 µs in Release (RX 6900 XT) | **Yes**, in the driver: one copy of the text per pass | 0.5 µs per pass; 2.5 µs with validation on |
| Labels, off | 2 branches per pass | No | None |
| Object names, off | None. One branch when an object is created | No | Not applicable: names are on in Debug by default |

## Tests

| File | Covers |
|---|---|
| `tests/src/renderer/frame_graph/frame_graph_tests.cpp` | Add: write → write; read → read in the same and in another stage; reading and writing one resource in one pass; an access without a usage; imported initial and final states, also with every pass culled, and an empty `Final` |
| `tests/src/renderer/frame_graph/frame_graph_resource_tests.cpp` | Back in the build. Add: both types satisfy `HasAppendBarrier`; barriers name the pool's image; reuse across frames and within a frame carries the last usage; a new image waits for nothing; `Wrap`; `TrimUnused`; if a texture can't be created, `Execute` returns false, runs no pass and still records the final barriers. Attachments, which need a type with an `Image()`: they declare their usage and return the new handle, their options reach `BeginRendering`, viewport and scissor cover the image; a compute pass gets no rendering scope |
| `tests/src/renderer/frame_graph/frame_graph_recording_tests.cpp` (new) | With a test-local backend, `MockBackend` that records in parallel: joined lists equal `Execute`'s commands for 1, 2, 7 and 16 workers; fewer passes than workers; one pass; no passes; barriers precede their pass; final barriers come last; recording twice |
| `tests/src/renderer/common/transient_pool_tests.cpp` | Add: `LastUsage`, `Bytes`, `Failed` and its reset, and that whoever reuses a resource from a failed frame waits for all earlier work |
| `tests/src/renderer/common/gpu_profiler_tests.cpp` (new) | Rows in first-run order; equal names summed; a missing pass gets 0; a frame without passes; more than 64 passes; no timestamps; the frame's GPU time |
| `tests/src/renderer/renderer_statistics_tests.cpp` (new) | Average, 99 of 100 and worst against hand-made lists of 1, 99, 100 and 1,000 times, with one slow frame among them; empty; more than 1,000 |
| `tests/src/renderer/renderer_impl_tests.cpp` | Add: after a resize, the old depth image is destroyed only after the wait for the slot that last used it ([bug 2](../known-bugs.md#2-deleted-objects-are-freed-before-the-wait)); the statistics of step 11; a skipped frame leaves no CPU time; a frame allocates nothing after warm-up, on a test-local backend that draws the triangle into `MockSilentCommandList`, which allocates nothing itself |
| `tests/src/vulkan/barrier_conversion_tests.cpp` (new) | Every stage, access and layout value, and combinations |
| `tests/src/vulkan/command_list_tests.cpp` | Add, without a GPU: `EmitBarriers` with 0, 1, 64 and 65 barriers, and its aspects; what `BeginRendering` passes on; `Counts` |
| `tests/src/vulkan/device_selection_tests.cpp` | Add the `hostQueryReset` row |
| `tests/src/vulkan/timestamp_pool_tests.cpp` (new) | Valid bits, wrap-around, the period; a queue without timestamps; a count of 0. `[gpu]`: after a few headless frames the triangle's row has a GPU time above 0, with labels on and off |
| `tests/src/application/device_creation_info_tests.cpp` | Add: `EnableDebugNames` is passed on, is on by default in Debug only, and `VULKYRIE_DEBUG_NAMES` overrides it |
| `tests/src/vulkan/pass_label_tests.cpp` `[gpu]` (new) | Intercept the two Vulkan functions, as `NameRecorder` in `tests/src/vulkan/name_recorder.cppm` does. Switch on: every begin has its end in the same list, with the pass's name. Switch off, validation on: the same. Both off: the naming function and the two label functions are null, `SetDebugName` still returns `Successful`, and a frame renders without crashing. Extension not available, by setting the three pointers to null: the same. No validation errors |
| `tests/src/vulkan/frame_graph_tests.cpp` `[gpu]` (new) | With its own `Device`, frames and graph. For 10 frames with validation on, which includes synchronisation by default: one pass clears a texture; the next copies it to another, with `vkCmdCopyImage2` on the list's `Handle()`, because the engine's copy functions come in phase 4; a third draws over that copy with `LoadOp::Load`. `kShaderCode` in `gpu_test_support.cppm` is enough for its pipeline. No errors. With one barrier taken out by a `FunctionOverride` on `vkCmdPipelineBarrier2`, validation **does** report it. With names and validation off, 100 frames after 10 allocate nothing. Two textures of different sizes, whose lifetimes don't overlap, work ([bug 11](../known-bugs.md#11-memory-sharing-is-on-but-asserts)). The version with compute shaders comes in phase 6, with the first of them |
| Golden image | `triangle.png` still matches |

A `[gpu]` test that loads shaders must be in the `VULKYRIE_TESTS_DIRECTORY` list in `tests/CMakeLists.txt`.

### Tests whose expectations change

Everything not listed stays as it is.

| Test | Change | Why |
|---|---|---|
| `frame_graph_tests.cpp`: "Read-modify-write never transitions through undefined" | Two batches instead of one; the second goes from `ColorAttachment` to `ColorAttachment` | Two writes in a row need a barrier |
| "A real read alongside a write is still reported" | Both accesses name `General` | Two layouts in one pass assert |
| "Taking over aliased storage emits a discard" | Runs on `AliasingGraphFixture` with `MockAliasedTexture`, same assertions. Add the same graph on `MockBackend`, which gets no discard | Only a backend that shares memory has takeovers |
| "Record and Submit split runs every pass", "Parallel recording runs every pass exactly once" | Call `Execute`; drop `Submit`. The assertions stay | Those functions are gone |
| `renderer_impl_tests.cpp`: every test that reads `RecordedTriangle` | Reads `MockDisplay`'s recorded commands. The local `RecordTriangle` goes | The triangle is a pass |
| "waits for the slot's last frame…", "a skipped frame changes nothing…", "still draws and presents…", "skips every frame while the window is hidden", "can start with a hidden window", "tries again…: the swapchain" | No `CreateImage` or `DestroyImage` events | `MockBackend` has no triangle pass, so no depth texture |
| "a resize or a VSync change…", "the depth image has the size the window system chose…" | The size check moves to the second, which uses `MockTriangleBackend` and looks after each `Render` | The first frame creates the texture |
| "tries again…: the depth image", "doesn't start without a depth image" | On `MockTriangleBackend`. The renderer starts. A frame without its depth texture is submitted, presented and `Skipped`; a later one is `Rendered`; the device isn't lost | See step 8 |
| "without a window, draws every frame into its own image", "…creates images of the configured size…", "…doesn't start if either image can't be created" | The colour image comes first, at startup, and depth with the first frame. With room for one image the renderer starts, and `Render` returns `Skipped` | Same |
| "keeps exactly one depth image through any number of resizes" | `MockTriangleBackend`. Every image is created and destroyed once, and after enough frames only the newest is left | `TrimUnused` and the deletion queue free the old ones |
| `queue_tests.cpp`: "names objects whether or not validation is on" | Turns `EnableDebugNames` on where validation is off | Names have a switch |

### Benchmarks

- **Before step 2,** add a compile row and an execute row whose resources declare usages, and write down their numbers.
  **Done**, 2026-12-29: the two "with usages" rows, and [the numbers](#numbers-before-step-2). The other rows declare no
  usages, so the only barriers they plan are for textures that take over another's memory, and from step 3 on they plan
  none. After step 2 the resource type gets `AppendBarrier`, or the new work isn't measured.
- Delete "Record + Submit (serial)", which is `Execute`. Rename "Record + Submit (parallel)" to "RecordParallel".
- Run the frame graph benchmarks before and after, in Release. `Compile` shouldn't get slower by more than a few
  percent.

#### Numbers before step 2

`clang-benchmarks-release`, Clang 23.1.8, i9-9900K. Each is the lowest mean of six runs of
`./benchmarks "[framegraph]" --benchmark-warmup-time 20`, 100 samples each. The six runs differ by up to 11%, so a
smaller change needs more runs to be believed.

| Row | Time |
|---|---|
| Compile 41 passes / 41 resources | 5.10 µs |
| **Compile 41 passes / 41 resources, with usages** | **5.28 µs** |
| Execute 41 passes (serial, fused) | 0.61 µs |
| **Execute 41 passes, with usages** | **0.61 µs** |
| Declare 41 passes into a warm graph | 2.30 µs |
| Declare 41 passes into a fresh graph | 3.90 µs |
| Declare + compile a full frame | 7.17 µs |
| Compile a graph that is half dead | 5.38 µs |
| Compile only, 60 / 80 / 100 passes | 9.08 / 14.14 / 21.03 µs |
| Full frame cycle, 60 / 80 / 100 passes | 12.25 / 18.21 / 26.37 µs |
| Full frame, 32 pooled transients | 6.13 µs |
| Record + Submit (parallel) | 19.01 µs |

The graph with usages plans 80 barriers in 41 batches, and the one without plans 37 in 37. The mock command list does
nothing with them, so the execute rows measure only the graph's own work.

#### Numbers after step 2

Measured the same way, but with the commit before step 2 and step 2 itself run in turn, six times each. Every row that
isn't here stayed within 4%, which is less than two runs of the same code differ by.

| Row | Before | After |
|---|---|---|
| Compile 41 passes / 41 resources | 5.02 µs | 4.95 µs |
| Compile 41 passes / 41 resources, with usages | 5.12 µs | 5.12 µs |
| Execute 41 passes (serial, fused) | 0.60 µs | 0.91 µs |
| Record + Submit (serial) | 0.61 µs | 0.88 µs |
| Execute 41 passes, with usages | 0.60 µs | 1.19 µs |

`Execute` now turns each planned barrier into one that names a real image, which takes 7 to 8 ns: 37 barriers in the
first graph, 80 in the second.

#### Numbers after step 3

Step 2 and step 3 run in turn, six times each. The computer was in use, so runs of the same code differ by 5 to 25%,
and by more in a few rows. A row that isn't here changed by less than that.

| Row | Before | After |
|---|---|---|
| Compile 41 passes / 41 resources | 4.87 µs | 4.39 µs |
| Compile 41 passes / 41 resources, with usages | 4.98 µs | 5.32 µs |
| Compile only, 60 / 80 / 100 passes | 8.58 / 13.72 / 20.08 µs | 7.59 / 12.35 / 17.88 µs |
| Execute 41 passes (serial, fused) | 0.89 µs | 0.71 µs |
| Record + Submit (serial) | 0.91 µs | 0.61 µs |
| Execute 41 passes, with usages | 1.21 µs | 1.19 µs |

A graph without usages plans no barriers, which is what makes it faster. With usages, `Compile` first joins each pass's
accesses to one resource. That cost 7% here and 4% in an earlier comparison of three runs each.

#### Numbers after step 4

Step 3 and step 4 run in turn, ten times each, half of them with step 4 first. Runs of the same code mostly differ by 5
to 15%. A row that isn't here changed by less than 3%.

| Row | Before | After |
|---|---|---|
| Execute 41 passes (serial, fused) | 0.69 µs | 0.73 µs |
| Record + Submit (serial) | 0.60 µs | 0.63 µs |
| Compile 41 passes / 41 resources | 4.46 µs | 4.61 µs |
| Compile only, 60 / 80 / 100 passes | 7.81 / 12.12 / 17.64 µs | 8.08 / 12.39 / 18.56 µs |
| Full frame cycle, 60 / 80 / 100 passes | 10.82 / 16.04 / 22.98 µs | 11.06 / 16.75 / 23.77 µs |
| Full frame, 32 pooled transients | 6.12 µs | 6.18 µs |
| The same, with usages (not in the repo) | 7.00 µs | 7.19 µs |

`Execute` hands each resource 20 bytes instead of 8, about 1 ns each. Why `Compile` measures slower isn't known: step 4
doesn't change `frame_graph_core.cpp`. The last two rows ran on `MockParallelBackend`, because the command list of
`MockBackend` writes text for every barrier.

## Done when

- [ ] `vkCmdPipelineBarrier2` is called in one place in `engine/`, in `EmitBarriers`
- [ ] Synchronisation validation, including at submit, reports nothing, and is shown to work by a test that removes a
      barrier
- [ ] `frame_graph_resource_tests.cpp` and `pooled_transients_benchmarks.cpp` are in their builds, and the tests pass
- [ ] F3 in the sandbox prints each pass's CPU and GPU time, also in a Release build
- [ ] A RenderDoc capture shows the object and pass names in a Debug build, and in a Release build with
      `VULKYRIE_DEBUG_NAMES=1`
- [ ] A Release build with neither switch on doesn't ask for `VK_EXT_debug_utils`, and logs no warning about it
- [ ] With `EnableDebugNames` and validation off, a frame allocates nothing after warm-up

**Suggestion for the end of this phase:** set up automated builds. The repo has no `.github/workflows`, and from here on
the `[gpu]` tests can run on the software driver, on any machine.
