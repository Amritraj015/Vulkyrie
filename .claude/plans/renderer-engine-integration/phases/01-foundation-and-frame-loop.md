# Phase 1: Clean foundation and frame loop

**Goal:** `VulkanContext` creates and destroys things and knows nothing about frames. The frame loop is generic code
that survives resizing, minimising and errors.

**You'll see:** the same triangle, in the sandbox and the editor. Resize, minimise and restore the window as fast as you
like: no crash, no validation error.

**Needs first:** nothing.

**Bugs fixed:** [1](../known-bugs.md#1-acquiredimagevalid-is-inverted),
[2](../known-bugs.md#2-deleted-objects-are-freed-before-the-wait),
[3](../known-bugs.md#3-deletionqueue-writes-out-of-bounds), [4](../known-bugs.md#4-settings-dont-reach-the-renderer),
[5](../known-bugs.md#5-gpu-selection-misses-required-features),
[6](../known-bugs.md#6-a-missing-validation-layer-stops-the-app),
[14](../known-bugs.md#14-new-deletions-go-into-the-wrong-bucket),
[17](../known-bugs.md#17-semaphores-are-destroyed-while-presenting),
[18](../known-bugs.md#18-a-lost-surface-is-treated-as-a-lost-gpu),
[20](../known-bugs.md#20-presenting-on-a-queue-that-might-not-support-it),
[21](../known-bugs.md#21-validation-messages-are-never-shown).

## Files

| Action | Files |
|---|---|
| Delete | `engine/open_gl/`, `engine/renderer/backup/`, `examples/sandbox/src/sandbox_layer_*.h`, `sandbox_void_layer.h` |
| Add | `engine/vulkan/vulkan_device_selection.{cppm,cpp}`, `tests/src/vulkan/gpu_test_support.cppm` (skips a test on a machine without a GPU), `tests/src/vulkan/headless_tests.cpp` |
| Change | `engine/vulkan/vulkan_{context,queue,swapchain,command_pool,command_list,backend,types,utilities}.*`, `engine/vulkan/vulkan_renderer.cpp`, `engine/renderer/renderer.cppm`, `renderer_impl.cppm`, `common/{frame_context,deletion_queue,device}.cppm`, `engine/rhi/backend_concepts.cppm`, `rhi_types.cppm`, `engine/application/application.{cppm,cpp}`, `engine/platform/platform.{cppm,cpp}`, `engine/core/graphics_api.cppm`, `tests/src/renderer/support/mock_backend.cppm`, `vcpkg.json`, `cmake/Dependencies.cmake`, the CMake files that name OpenGL |

## Steps

### 1. Delete OpenGL

**Status: done**, 2026-12-22.

- Remove the library, its `add_subdirectory`, its links, `GraphicsAPI::OpenGL`, and `CreateRenderer`'s case for it.
- In `platform.cpp`, keep only `glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API)`. Remove `glfwSwapInterval`; VSync is a
  swapchain setting.
- Remove `glad` and ImGui's `opengl3-binding` from `vcpkg.json`, and `find_package(glad)` from
  `cmake/Dependencies.cmake`.
- **Editor:** set `GraphicsAPI::Vulkan` and make `VulkyrieLayerUI` empty except for its Escape handler. It shows the
  triangle until phase 5.
- **Give the editor the triangle's shaders.** `VulkanContext` reads `assets/shaders/triangle.*.spv` relative to the
  working directory, and only the sandbox's build copies them. Without a copy the editor exits with
  `FailedToReadSpirvShader` (46). Copy those two files next to `editor` after its build, and start each app from its own
  folder. Phase 2 deletes the copy step.
- Update `docs/architecture.md` (table, graph, seam), `CLAUDE.md`, and comments that explain a design by contrast with
  OpenGL.

- **Keep the old `.glsl` files in `examples/sandbox/src/assets/shaders/`.** Raj uses them for reference, and nothing
  builds or loads them.

Do this first. Every later step would otherwise need a second, empty version for OpenGL.

### 2. Connect the settings, and the application loop

**Status: done**, 2026-12-23.

- Build `DeviceCreationInfo` in one function from `ApplicationSettings` and `JobSystem::WorkerCount()`, including VSync
  and the framebuffer size. `--validation=on` or `=off` has already replaced the setting by then.
- Fix [bug 3](../known-bugs.md#3-deletionqueue-writes-out-of-bounds) before passing the real worker count.
- `OnFrameBufferResized` returns if `mRenderer` is null.
- Take the first size from the framebuffer, not from the requested window size. They differ on high-DPI screens.
- **Keep `Engine`'s members in creation order:** platform, renderer, then everything that uses the renderer, and the
  application last. C++ destroys them in reverse, so the window outlives the GPU's surface. `~Engine` destroys the
  layers before all of them, because they may use the application's own members. Later phases insert `AssetServer`,
  `RenderAssetCache` and `UIContext` between the renderer and the application.
- Add `Platform::GetFrameBufferSize()` and `Platform::WaitForEvents(f32 timeoutSeconds)`.
- `Render` returns `FrameResult`. The loop becomes:

```cpp
while (mRunning) {
    mPlatform->PollEvents();
    mLayers.ProcessQueuedOperations();

    const Timestep deltaTime = nextDeltaTime();
    for (const auto &layer : mLayers) {
        layer->OnUpdate(deltaTime);              // always, even when nothing can be drawn
    }

    switch (mRenderer->Render()) {
        case FrameResult::Rendered:
            break;
        case FrameResult::Skipped:
            mPlatform->WaitForEvents(0.01f);        // don't spin a core while minimised
            break;
        case FrameResult::DeviceLost:
            VFATAL("The GPU stopped responding.");
            Stop(StatusCode::GraphicsDeviceLost);
            break;
    }
}
```

`WaitForEvents` has a timeout so layers keep updating while minimised. Physics, networking and audio must not freeze
because the window is hidden.

### 3. Split out GPU selection

**Status: done**, 2026-12-23.

Move `selectSuitablePhysicalDevice()` and its helpers (about 600 lines) into `vulkan_device_selection.cpp`, in two
halves:

```cpp
// Asks the driver. Needs Vulkan.
[[nodiscard]] std::expected<VulkanDeviceCapabilities, StatusCode> QueryDevice(VkPhysicalDevice device, VkSurfaceKHR surface);

// Decide. Pure, so testable.
[[nodiscard]] RendererVector<std::string> MissingRequirements(const VulkanDeviceCapabilities &, const DeviceRequirements &);
[[nodiscard]] u64 ScoreDevice(const VulkanDeviceCapabilities &);
[[nodiscard]] std::optional<usize> ChooseDevice(std::span<const VulkanDeviceCapabilities>, const DeviceRequirements &,
                                                std::string_view nameFilter);
```

- `MissingRequirements` returns names (`"timelineSemaphore"`), so the log says why each GPU was rejected.
- **One table drives both checking and enabling features**, so they can't disagree. Each row has a name, a check on the
  capabilities, and the pointer to the `VkBool32` to turn on.
- Use a separate feature structure chain for querying and for creating the device. Passing the query's local structs to
  `vkCreateDevice` leaves dangling pointers.
- Require one queue family with both graphics and presenting.
- Enable `maintenance4`: `GetImageMemoryRequirements` uses functions that came with it, and Vulkan 1.3 requires support.
- Enable `imageCubeArray`: without it, Vulkan [forbids a view of several cube
  maps](https://docs.vulkan.org/refpages/latest/refpages/source/VkImageViewCreateInfo.html).
- `--device=<part of a name>` overrides the choice, for testing on the software driver. If no
  suitable GPU matches, startup fails: falling back would test the wrong driver.
- Validation: enumerate layers; if it's missing, warn and continue (`SelectInstanceLayers` in
  `vulkan_instance_layers.cppm`).

Phases 4, 6 and 11 add rows to the table.

### 4. Implement `VulkanQueue::Submit`

**Status: done**, 2026-12-23.

There's one submit function for every case. A plain `u64` can't name another queue's semaphore, and it can't carry the
swapchain's semaphores, which are on/off and have no value.

```cpp
/** @brief One semaphore to wait on or signal in a submit. */
struct VulkanSemaphoreSubmit final {
    VkSemaphore Semaphore{ VK_NULL_HANDLE };  // binary or timeline; null entries are skipped
    u64 Value{ 0 };                           // ignored for binary semaphores
    VkPipelineStageFlags2 StageFlags{ VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT };
};

/** @brief Submits the lists, then signals this queue's timeline.
 * @returns The timeline value this submit signals. */
[[nodiscard]] u64 Submit(std::span<const VulkanCommandList *const> lists,
                         std::span<const VulkanSemaphoreSubmit> waits,
                         std::span<const VulkanSemaphoreSubmit> signals);
```

- **It always signals the queue's own timeline** with the next value, added after `signals`, and returns that value. The
  caller stores it as the frame slot's wait target.
- **Nothing hands out a value without submitting it.** Taking a value and submitting it must be one step. If they're
  separate, two values can reach the GPU out of order, and signalling a timeline below its current value is invalid.
- **Null semaphores are skipped, and it submits even with no lists.** That lets a windowless frame, or a backend whose
  swapchain has no semaphores, use the same call.
- **The submit info lives in member vectors that keep their capacity.** `CreateAll` reserves room for 128 lists, 16
  waits and 16 signals besides the timeline, so those submits never allocate. A larger one works too: it grows the
  storage once.
- **The wait stage defaults to `ALL_COMMANDS`.** `COLOR_ATTACHMENT_OUTPUT` breaks as soon as a compute or copy operation
  touches the window image. Narrow it only after measuring.
- **If `vkQueueSubmit2` fails, log the error, call `MarkDeviceLost()`** and still return the value. `WaitValue` returns
  at once when the device is lost: a failed submit never signals its value, so waiting for it would hang.
- **`WaitValue` waits 5 seconds at a time** and logs a warning after each, so a hung GPU shows in the log instead of
  freezing the app silently.
- **`MarkDeviceLost` is only for failures that stop rendering:** recording, submitting and waiting, whatever the error.
  Anything recoverable goes back to the caller, such as running out of memory while creating a texture.
- **One `VulkanQueue` per role, each with its own timeline.** Roles can use the same GPU queue: on the RX 6900 XT,
  transfer uses the graphics queue until [phase 4](04-bindless-and-uploads.md#8-uploader-data-that-stays) moves it to
  the compute family; on llvmpipe, all three roles use one queue. Never compare timeline values from two
  roles. A GPU queue is named after every role it serves, such as `GraphicsQueue | TransferQueue`.
- **`VulkanQueue` can't be moved.** `VulkanQueue::CreateAll` sets up the context's three queues in place, and the
  context hands out references to them.
- **Only the thread that called `CreateAll` uses the queues.** Vulkan lets only one thread at a time use a GPU queue,
  and roles can share one. `Submit`, `WaitValue`, `Present` and `WaitIdle` call `VulkanQueue::AssertThread`, which
  checks it in Debug.
- **The start values stay paired.** The semaphore starts at `kFramesInFlight` and the first signal is `kFramesInFlight +
  1`. Change one and you must change the other.
- **Don't mix `Submit` with `test()` on the graphics queue.** `test()` signals the same timeline from its own counter
  until step 8 replaces it.

### 5. Command pools in `FrameContext`

**Status: done**, 2026-12-24.

`FrameContext<B>` owns one `B::CommandPool` per (worker, queue type). Use `VulkanCommandPool`, which is written and
unused. A pool belongs to one queue family.

```cpp
[[nodiscard]] StatusCode Initialize();                                       // creates the pools; needs a live device
void BeginFrame(u64 frameIndex);                                             // marks every list unused. No driver call
[[nodiscard]] typename B::CommandList &AcquireCommandList(u32 worker, QueueType queue);
void EndFrame();                                                             // ends the lists that were used
[[nodiscard]] std::span<const typename B::CommandList *const> Lists(QueueType queue) const;   // only those, in worker order
```

**A pool is reset, and its list begun, the first time that list is asked for in a frame.** The first
`AcquireCommandList` for a pair calls `ResetAll()`, `Acquire()` and `Begin()`; later ones return the same list.

- **Why not reset and begin everything in `BeginFrame`?** 16 workers and 3 queues are 48 pools. Resetting, beginning and
  ending all of them is 144 driver calls per frame, and almost every list stays empty. This way it's 3 calls per list
  that's used. `Submit` gets no empty lists either.
- **Workers reset their own pools,** so the first request can come from any thread. Each touches only its own entry.
- **So any thread can fail.** `VulkanContext` keeps one `std::atomic<bool>`, read and written with relaxed order.
  `MarkDeviceLost()` sets it and nothing clears it. Reading it costs the same as reading a plain variable on x86-64. Why
  it failed is only in the log: no code acts on it.
- **If a reset or `Acquire()` fails,** the pool has already marked the device lost. Return the list it handed out last,
  so callers need no check. The frame then ends as `DeviceLost`.
- Reset the whole pool. Resetting single command buffers is slower and needs an extra flag.
- `EndFrame` collects the used lists into arrays sized in the constructor, so nothing allocates.
- Call `Initialize()` from the renderer's own initialisation, after the context's.

**Pool creation** takes what [api-design.md](../api-design.md#the-backend-interface) says: `Create(Context *, QueueType,
usize capacity)`, returning `std::expected`. The pool finds the queue family and the host allocator through the context,
which needs a getter for the allocator.

**`Begin()` must work.** The body of `VulkanCommandList::Begin()` is commented out today.

**Remove `FrameResources` from the context in this step,** with `createCommandBuffers()` and the loop in the destructor
that frees them. Until step 8:

- `Render()` waits for `mStats.FrameIndex + 1` on the graphics queue, calls `BeginFrame`, and passes worker 0's graphics
  list to `test(list)`. The value is the one `test()` waits for today: frame N signals N + 3, and its slot was last used
  by frame N − 2.
- `test(list)` keeps its acquire, drawing, submit and present. It drops its own wait, reset and begin, and calls
  `list.End()` before submitting.
- Don't call `EndFrame` yet: it would end that list a second time.

**The concept and the mocks** gain `GraphicsQueue()`, `ComputeQueue()`, `TransferQueue()`, `Queue::WaitValue`,
`test(CommandList &)`, and the pool's `Create`, `Acquire` and `ResetAll`. The mock pool counts resets and can be told to
fail. Everything that builds a `FrameContext` over a mock must now call `Initialize()` and `BeginFrame(0)` first: the
frame graph's test fixture and both of its benchmarks.

### 6. Rework `DeletionQueue`

**Status: done**, 2026-12-25.

```cpp
/** @brief Frees everything deleted while `slot` was last current, and directs new deletions to it.
 * Call exactly once per submitted frame, after waiting for `slot`. */
void BeginSlot(u32 slot);

template <typename TResource> void Push(TResource resource);   // uses JobSystem::CurrentWorkerIndex()
```

`mBuckets` is already one `std::vector<Bucket>` of `kFramesInFlight * WorkerCount`: step 2 needs it, because `Collect`
visits every worker's bucket from the first frame. Read [Lifetimes on the
GPU](../architecture.md#lifetimes-on-the-gpu) first; both existing bugs here come from breaking those rules.

### 7. Move the swapchain and depth image into `RendererImpl`

**Status: done**, 2026-12-25.

- `std::optional<typename B::Swapchain> mSwapchain`, created in `Initialize` unless running without a window.
- **Write `CreateImage` and `DestroyImage` in `VulkanContext`.** `RendererImpl` works with any backend, so it can only
  make the depth image through them. Buffers, samplers, shader modules and pipelines wait for [phase
  2](02-gpu-objects-shaders-pipelines.md).
  - `CreateImage` calls `vmaCreateImage`, then creates an image view. Start from the code in `createSwapchain()`, and
    take every value from the descriptor. If the view fails, destroy the image before returning the error, or it leaks.
  - Add a conversion from `TextureUsage` to `VkImageUsageFlags` to `vulkan_utilities.cppm`. `ToVkFormat` and
    `ToVkSampleCount` are already there, and the second treats `SampleCount::None` as 1.
  - The view of an image with a depth format needs the depth aspect, and every other view the colour aspect.
    `IsDepthFormat` tells them apart.
  - The view covers the whole image, and `TextureDescriptor::Dimension` chooses its type. The number of layers can't: a
    shader that declares an array [can only read an array
    view](https://docs.vulkan.org/spec/latest/chapters/textures.html), even when the array has one element.
  - Don't set `VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT`. VMA decides which images get memory of their own, and the
    others share memory blocks, because a GPU may allow as few as 4,096 separate allocations. See
    [phase 3, step 9](03-frame-graph-on-vulkan.md#9-the-triangle-as-a-pass).
  - `DestroyImage` destroys the view, then the image with its memory. Start from the code in `destroySwapchain()`.
    Destroying a null handle does nothing.
- The depth image moves too, as a plain member. Phase 3 turns it into a frame graph texture. Create it with
  `Format::D32Float`, `TextureUsage::DepthStencil` and the size in `mSwapchain->GetExtents()`, which can differ from the
  window's. Destroy it in `~RendererImpl`, after `WaitIdle()`.
- Delete `mSwapchain`, the depth image, `createSwapchain()` and `destroySwapchain()` from the context. A window can have
  only one swapchain, so both can't exist at once. Until step 8 replaces `test()`, pass it the swapchain and the depth
  image.
- `AcquiredImage` gets `AcquireWait()` and `PresentSignal()`, which return ready-made `SemaphoreSubmit` entries. The
  renderer never sees a `VkSemaphore`.
- Keep `VulkanSwapchain`'s semaphore scheme: acquire semaphores cycle on their own counter, one more than there are
  images, and present semaphores are chosen by image. It satisfies the [Khronos
  rule](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html), which only asks that a semaphore isn't
  reused while something still waits on it.
- Drop `STORAGE` from the required image usage. Nothing writes the window image from a compute shader, and requiring it
  rejects surfaces that would work.
- **Test the size the swapchain stores,** in `tests/src/vulkan/swapchain_tests.cpp`. It must be the size the window
  system chose, which can differ from the size that was asked for. Ask for 0×0 on a hidden window, so the two always
  differ. The expected size is the surface's `currentExtent`, or its `minImageExtent` where `currentExtent` is
  `0xFFFFFFFF`, as on Wayland. Check both `GetExtents()` and an acquired image's `Extents`. The test can't be written
  before this step: a window can have only one swapchain, and the context keeps it private.

### 8. Write the frame loop

**Status: done**, 2026-12-25. `mSwapchainDirty` and `updateSwapchain()` come with step 9. `resultForSkippedFrame()` stands for
`mDevice.DeviceLost() ? FrameResult::DeviceLost : FrameResult::Skipped`, which the code writes out.

```cpp
FrameResult RendererImpl<B>::Render() {
    if (mDevice.DeviceLost()) return FrameResult::DeviceLost;
    if (!updateSwapchain()) return resultForSkippedFrame();              // step 9

    const u32 slot = static_cast<u32>(mFrameIndex % B::kFramesInFlight);
    auto &queue = mDevice.GraphicsQueue();
    queue.WaitValue(mSlotTarget[slot]);

    const auto image = mSwapchain->Acquire();
    if (!image.Valid()) {
        mSwapchainDirty = true;
        return resultForSkippedFrame();                                  // nothing has changed yet
    }

    // From here on this frame is submitted, whatever happens.
    mDevice.GetDeletionQueue().BeginSlot(slot);
    FrameContext<B> &frame = mFrames[slot];
    frame.BeginFrame(mFrameIndex);

    record(frame, image);
    frame.EndFrame();

    const std::array waits{ image.AcquireWait() };
    const std::array signals{ image.PresentSignal() };
    mSlotTarget[slot] = queue.Submit(frame.Lists(QueueType::Graphics), waits, signals);

    if (!mSwapchain->Present(image) || image.SubOptimal) mSwapchainDirty = true;
    ++mFrameIndex;
    return mDevice.DeviceLost() ? FrameResult::DeviceLost : FrameResult::Rendered;
}
```

- **Acquire comes before `BeginSlot`**, so a skipped frame changes nothing. `mSlotTarget` keeps a value that's already
  reached, so the next attempt doesn't wait forever.
- **`SubOptimal` still draws.** See [Errors](../architecture.md#errors).
- `mSlotTarget` starts at 0, which the timeline has already passed.
- Move the drawing half of `test()` into a temporary `RecordTriangle(VulkanCommandList &, ...)` in
  `vulkan_renderer.cpp`, called behind `if constexpr (B::kType == GraphicsAPI::Vulkan)`. Phase 3 deletes it.
  It gets its pipeline from `VulkanContext::GetGraphicsPipeline()`, which goes at the same time.
- Every frame in flight uses the same depth image, so its barrier must wait for the previous frame's depth writes: both
  fragment test stages and `DEPTH_STENCIL_ATTACHMENT_WRITE` as the source. [The Vulkan
  guide](https://docs.vulkan.org/guide/latest/synchronization_examples.html) has the same case.
- Replace the per-frame `RendererVector`s with `std::array`.

### 9. Resize, minimise and errors

**Status: done**, 2026-12-25.

```mermaid
stateDiagram-v2
    [*] --> Ready
    Ready --> Dirty: resize, out of date, suboptimal, VSync changed
    Dirty --> Hidden: size is 0 x 0
    Hidden --> Dirty: size is not 0 x 0
    Dirty --> Ready: recreate
    Ready --> SurfaceLost: surface lost
    SurfaceLost --> Dirty: new surface
```

- **`OnFrameBufferResized` and `SetVSync` store the new value and set `mSwapchainDirty`.** Nothing else. GLFW calls the
  first in the middle of event handling.
- **Recreating happens in one place**, `updateSwapchain()`, at the top of `Render`. It calls `Recreate`, which waits for
  the GPU, and then recreates the depth image at the size the swapchain **actually** got. If either fails, the flag
  stays set, the frame is `Skipped`, and the next one tries again.
- If the surface reports its own size, that wins over what GLFW says. `Recreate` already does this.
- **`InvalidSizeForVulkanSwapchain` means that the window is hidden.** `Recreate` returns it and keeps the old swapchain,
  because [a swapchain can't be 0 x
  0](https://docs.vulkan.org/refpages/latest/refpages/source/VkSwapchainCreateInfoKHR.html). `Create` returns an empty
  swapchain instead of the error, so the app can start hidden. `InitializeContext` then sets the flag and makes no depth
  image.
- Use `mSwapchain->GetExtents()` everywhere, never the window's size. The pipeline keeps its hard-coded
  `Format::BGRA8Unorm` until [phase 2](02-gpu-objects-shaders-pipelines.md#11-rebuild-the-triangle-through-these-calls)
  rebuilds it, because it's created before the swapchain exists.
- **`VulkanSwapchain::handleSwapchainResult` decides what a `VkResult` means**, for acquire, present, the surface query
  and swapchain creation. `VK_ERROR_SURFACE_LOST_KHR` sets `mSurfaceLost`, and only `VK_ERROR_DEVICE_LOST` calls
  `MarkDeviceLost()`: nothing clears that flag, so anything else would end rendering for no reason. Every other error is
  logged and tried again on the next frame. An error that never clears therefore keeps the window open without new
  frames, and is logged on every try.
- **A lost surface** is replaced at the start of the next `Recreate`: destroy the swapchain, call
  `VulkanContext::RecreateSurface()`, and go on without an old swapchain. The renderer only sees a failed acquire or
  present.
- **If creating a swapchain fails, destroy the old one.** Vulkan [retires it even
  then](https://docs.vulkan.org/refpages/latest/refpages/source/VkSwapchainCreateInfoKHR.html), so the next try can't use
  it.
- Fix [bug 17](../known-bugs.md#17-semaphores-are-destroyed-while-presenting). Always destroy the old swapchain before its
  semaphores. With swapchain maintenance, also give each present a fence:
  - It needs `VK_KHR_get_surface_capabilities2` and `VK_KHR_surface_maintenance1` on the instance, and
    `VK_KHR_swapchain_maintenance1` and its feature on the device. The EXT versions work the same way, but the two kinds
    don't mix. All of it is optional.
  - Creating the swapchain then has to name its present mode in `VkSwapchainPresentModesCreateInfoKHR`, or validation
    warns on every resize.
  - One fence per swapchain image, created signalled. `Present` waits for the image's fence, which is normally done by
    the time the image can be acquired again, resets it, and passes it on.
  - Destroying a swapchain waits for every fence first, for at most a second each, so a window system that never answers
    can't hang the app.
  - If a present fails without being queued, as when memory runs out, nothing will signal its fence. Destroy it.

### 10. Run without a window

**Status: done**, 2026-12-25.

- **`DeviceCreationInfo::Headless` decides, not the window handle.** No surface extensions, no swapchain extension, and
  selection doesn't require presenting. `createInstance` also turns on the surface maintenance extensions from step 9,
  which need `VK_KHR_surface`; leave them out too. With neither a window nor `Headless`, `Initialize` returns
  `CannotCreateSurfaceWithoutWindowHandle`.
- `InitializeContext` creates a colour image and a depth image of `FramebufferSize`, and no swapchain. Every frame draws
  into the same colour image. `Render` submits with no waits and no signals, and a resize or a VSync change does nothing.
- **`RecordTriangle` leaves the image ready to be copied instead of presented.** Its last barrier names the drawing stage
  as well as the copy, because the next frame draws into the same image. Vulkan runs layout changes on one queue in
  order, but [says not to rely on that to order anything
  else](https://docs.vulkan.org/spec/latest/chapters/synchronization.html#synchronization-image-barrier-layout-transition-order).
  Tests can't catch a missing stage here: the validation layer doesn't report it.
- `RendererImpl::ReadbackColorImage()` returns a `CapturedImage`, for tests only: it copies to a CPU-visible buffer,
  waits, and returns the pixels. It isn't part of `Renderer`, so apps can't call it. The Vulkan half is
  `VulkanContext::ReadbackImage(image)`. Phase 6 replaces both with `RequestCapture`.
- **Tests create their own device or renderer,** because many of them lose it, turn validation off or count its memory.
  Only `swapchain_tests.cpp` still opens a window, so the other `[gpu]` tests run on a machine without a display.
- The triangle's shaders are copied next to the tests, as for the editor. `headless_tests.cpp` finds them from any
  working directory. Phase 2 deletes the copy.

### 11. Finish `RendererBackend`

**Status: done**, 2026-12-25.

- **The concept already has the queue, pool, swapchain and context functions:** steps 4 to 9 each added what they
  needed. The rest of [api-design.md](../api-design.md#the-backend-interface) arrives with the code that uses it, such as
  the command functions in phase 3.
- Remove `kUsesBindlessHeap` and `kHasTimelineSync`, also from the mocks.
- Remove `Device::Heap()`. Nothing calls it, and it doesn't compile for Vulkan. [Phase
  4](04-bindless-and-uploads.md#2-the-descriptor-heap) adds one that does.
- In `vulkan_renderer.cpp`, add `template class` lines for `Device`, `FrameContext`, `DeletionQueue`, `TransientPool`
  and `TransientRegistry` with `VulkanBackend`. `RendererImpl<VulkanBackend>` alone compiles only the functions of these
  that something calls, so an error in any other one, such as `TransientPool::Acquire`, stays hidden until its first
  use. `ShaderModuleCache` and `PipelineCache` don't compile yet: their lines come with phase 2, and the frame graph's
  with [phase 3](03-frame-graph-on-vulkan.md#1-make-the-resource-types-compile).

## Common mistakes

| Mistake | Result |
|---|---|
| Freeing deleted objects before the wait, or on a skipped frame | Rare crashes and wrong textures |
| Returning early after a **suboptimal** acquire | A semaphore stays signalled, and a later acquire fails validation |
| Recreating the swapchain inside the resize callback | Destroys images the GPU is drawing |
| Wrapping acquire or present in `VE_VK_RETURN_STATUS_ON_FAILURE` | Resizing becomes a fatal error |
| Creating command pools in a constructor | The device doesn't exist yet |
| Resetting a pool on every request instead of the first in a frame | Erases what was just recorded |
| Using the window size instead of the swapchain's | Out-of-range viewport on high-DPI screens and Wayland |

## Cost

| Change | Per frame | Allocates | Debug cost |
|---|---|---|---|
| Frame loop | O(1) | No | None |
| `Submit` | O(lists) | No | One thread-id comparison |
| Pools and lists | 3 driver calls per list that's used, O(1) flag per list that isn't | No | None |
| `DeviceLost()` | One relaxed atomic read | No | One function call |
| `BeginSlot` | O(freed objects) | No | None |
| Recreating the swapchain | Only on change | Yes | — |
| Present fence | 2 driver calls | No | None |

## Tests

| File | Covers |
|---|---|
| `tests/src/vulkan/device_selection_tests.cpp` | One missing feature at a time; scoring order; separate present family; headless requirements |
| `tests/src/vulkan/instance_layers_tests.cpp` | An installed layer is enabled; a missing one is reported and skipped |
| `tests/src/vulkan/vulkan_context_tests.cpp` | A context with no device can be destroyed; once marked lost, it stays lost, also when many threads mark it at once |
| `tests/src/vulkan/queue_tests.cpp` `[gpu]` | Timeline values; every list, wait and signal arrives, even past the reserved space; a submit allocates nothing itself and keeps nothing from the one before; null semaphores are skipped; waiting ends after a failure and goes on after a timeout; every kind of failure marks the device lost; every role submits, even when roles share a GPU queue; validation errors are reported; objects are named with validation on or off |
| `tests/src/vulkan/swapchain_tests.cpp` `[gpu]` | The swapchain and its images store the size the window system chose, not the size asked for. Every result in the errors table, for acquire, present, the surface query and swapchain creation; a lost surface is replaced; a hidden window gives an empty swapchain and keeps an existing one; the swapchain is destroyed after its present fences and before its semaphores; 100 resizes with frames in between give no validation message; everything works without fences |
| `tests/src/vulkan/image_conversion_tests.cpp` | The view type, image type and valid layer counts of every shape; usage bits; the create info of a 2D image, a cube map and a cube map array |
| `tests/src/vulkan/resource_tests.cpp` `[gpu]` | A colour image, a depth image and a cube map array can be created and destroyed, with no validation messages; destroying a null image does nothing; the `GpuVram` tag returns to zero; the driver's size for a texture with default samples isn't 0 (bug 15). Write it in step 7. Phase 2 adds the other types |
| `tests/src/renderer/common/deletion_queue_tests.cpp` | Bugs 3 and 14, with 2 and 3 frames in flight and 1, 4 and 16 workers; push after a skipped frame |
| `tests/src/renderer/renderer_impl_tests.cpp` | Order of events, including [bug 2](../known-bugs.md#2-deleted-objects-are-freed-before-the-wait); failed acquire changes nothing; suboptimal still presents; a resize or VSync change only sets a flag, and the next frame recreates once; the depth image gets the swapchain's size; a window that is hidden, also at startup; a failed recreate is tried again; device lost; without a window, every frame draws into one image of the configured size, and nothing is acquired or presented |
| `tests/src/renderer/common/frame_context_tests.cpp` | A pool is reset on the first request of a frame and not again; an unused pool is never reset, and its list never begun, ended or returned; every (worker, queue) pair gets its own list; `Lists` keeps worker order; 16 threads ask at once; a failed reset still returns a list; no allocation after the first frame |
| `tests/src/application/device_creation_info_tests.cpp` | Settings reach the renderer |
| `tests/src/vulkan/headless_tests.cpp` `[gpu]` | Every pixel of the triangle, at four sizes, with one or several frames between two copies; a resize changes nothing; no surface or swapchain function is loaded; every way reading back can fail; starting with neither a window nor `Headless` fails. Each test also checks that there were no validation messages, up to and including shutdown, and that all GPU memory was given back |

The tests in `tests/src/vulkan/` join the Vulkan library's module to reach its private code: see [Testing private
modules](../testing.md#testing-private-modules).

By hand: resize continuously for 30 seconds; minimise and restore ten times; start with the validation layer hidden;
start with `--device=llvmpipe`.

## Done when

- [x] `vulkan_context.cppm` has no per-frame members and no `test()`
- [x] Resizing, minimising and restoring give zero validation errors. The layer's warning that a present returned
  `VK_SUBOPTIMAL_KHR` is expected: the window changed size after the frame's image was acquired, and the next frame
  recreates the swapchain
- [x] No code or build file uses OpenGL or glad
- [x] The triangle is drawn and read back without a window, on both drivers
- [x] Every bug listed at the top has a test that fails without its fix, with two exceptions. Part of [bug
  2](../known-bugs.md#2-deleted-objects-are-freed-before-the-wait)'s test comes with [phase 3, step
  9](03-frame-graph-on-vulkan.md#9-the-triangle-as-a-pass), and the null check of [bug
  4](../known-bugs.md#4-settings-dont-reach-the-renderer) can't be tested
