# Known bugs

Bugs 1 to 20 were found by reading the code. **Most of them haven't been reproduced by running it;** bugs 10, 11, 21,
22 and 24 have. Write the regression test first and see it fail; if it passes, the entry is wrong and should be removed.

"Debug cost" is what the fix adds to a Debug build per frame.

| # | Problem | Phase | Fix cost |
|---|---|---|---|
| [1](#1-acquiredimagevalid-is-inverted) | `AcquiredImage::Valid()` is true when acquiring failed | 1 | O(1), no allocation, no Debug cost |
| [2](#2-deleted-objects-are-freed-before-the-wait) | Deleted objects are freed before waiting for the GPU | 1 | Same |
| [3](#3-deletionqueue-writes-out-of-bounds) | `DeletionQueue` writes out of bounds with more than one worker | 1 | One allocation at startup |
| [4](#4-settings-dont-reach-the-renderer) | VSync and worker count never reach the renderer; an early resize dereferences null | 1 | O(1) |
| [5](#5-gpu-selection-misses-required-features) | GPU selection doesn't check features that device creation requires | 1 | Startup only |
| [6](#6-a-missing-validation-layer-stops-the-app) | A missing validation layer stops the app | 1 | Startup only |
| [7](#7-no-barrier-between-two-identical-writes) | No barrier between two passes that write the same way | 3 | O(1) per access |
| [8](#8-reused-textures-dont-wait-for-the-previous-frame) | Reused textures don't wait for the previous frame | 3 | O(1) per transient |
| [9](#9-barriers-name-a-graph-id-not-a-resource) | Barriers carry a graph id, not an image | 3 | One indirect call per barrier |
| [10](#10-parallel-recording-puts-barriers-last) | Parallel recording puts every barrier after the drawing, and the passes in the wrong order | 3 | One command list per group of passes |
| [11](#11-memory-sharing-is-on-but-asserts) | Memory sharing is on for Vulkan but asserts when used | 3 | None |
| [12](#12-templates-that-dont-compile-once-used) | Several templates don't compile once used | 2–4 | None |
| [13](#13-entities-can-be-destroyed-twice) | An entity can be destroyed twice, giving two objects one id | 8 | O(1) |
| [14](#14-new-deletions-go-into-the-wrong-bucket) | New deletions go into the wrong bucket | 1 | O(1) |
| [15](#15-default-textures-are-estimated-at-zero-bytes) | A default texture description is estimated at 0 bytes | 2 | O(1) |
| [16](#16-the-transient-registry-reserves-17-mb) | The transient registry reserves about 17 MB | 2 | None; it saves memory |
| [17](#17-semaphores-are-destroyed-while-presenting) | Swapchain semaphores are destroyed while still in use | 1 | One fence per window image |
| [18](#18-a-lost-surface-is-treated-as-a-lost-gpu) | A lost window surface is treated as a lost GPU | 1 | Rare path |
| [19](#19-pipelinecache-trusts-the-hash) | `PipelineCache` trusts the hash and caches failures | 2 | One comparison per lookup, at load time |
| [20](#20-presenting-on-a-queue-that-might-not-support-it) | Presenting uses the graphics queue even if it can't present | 1 | Startup only |
| [21](#21-validation-messages-are-never-shown) | Validation messages are never shown after startup | 1 | Startup only |
| [22](#22-validation-misses-hazards-between-frames) | Validation misses every hazard between two frames | 3 | O(1), one comparison per wait. It saves a driver call |
| [23](#23-an-import-has-no-descriptor) | `GetDescriptor` returns an empty descriptor for an import, without an error | 3, accepted | O(1), one check per call |
| [24](#24-a-frame-is-presented-after-a-failed-submit) | A frame is presented after a failed submit, which can hang the app | 1 | O(1), one check per frame |

---

### 1. `AcquiredImage::Valid()` is inverted

**Status: fixed**, 2026-12-25.

**Where:** `engine/vulkan/vulkan_swapchain.cppm`. It returns `kInvalidRendererIndex == Index`. **Fix:** `!=`.
**Test:** a default-constructed `AcquiredImage` isn't valid; one with `Index = 0` is.

### 2. Deleted objects are freed before the wait

**Status: fixed**, 2026-12-25. Two tests in `renderer_impl_tests.cpp` cover it: one the order of the wait, the acquire,
the submit and the present, the other ("destroys an old depth image only after waiting for the last frame that used it",
from [phase 3, step 9](phases/03-frame-graph-on-vulkan.md#9-the-triangle-as-a-pass)) when an object is freed.

**Where:** `RendererImpl<B>::Render()` calls `Collect` first; the GPU wait happens later, inside `test()`. **Fix:** wait
→ acquire → free ([phase 1, step 8](phases/01-foundation-and-frame-loop.md)). **Test:** the mock context records events.
Destroy a mock image in frame N, and assert its `DestroyImage` comes after the `WaitValue` for frame N's slot.

### 3. `DeletionQueue` writes out of bounds

**Status: fixed**, 2026-12-23.

**Where:** `engine/renderer/common/deletion_queue.cppm`. `mBuckets` has `kFramesInFlight` entries; `at()` reads `slot *
mWorkerCount + worker`. **Fix:** `std::vector<Bucket>` sized `kFramesInFlight * workerCount` in the constructor. Reserve
small and let buckets grow: today's reserve of up to 1,000 of each of five types would be multiplied by the worker
count. **Test:** four workers push to both slots; each slot frees exactly its own objects. Run it under AddressSanitizer
once.

### 4. Settings don't reach the renderer

**Status: fixed**, 2026-12-23.

**Where:** `engine/application/engine.cpp`. `DeviceCreationInfo` gets neither worker count nor VSync, so they stay
1 and `false`. `OnFrameBufferResized` calls `mRenderer->` without a check, but the window exists before the renderer.
**Fix:** pass `JobSystem::WorkerCount()` and `EnableVSync`; check for null. **Test:** the function that builds
`DeviceCreationInfo` from settings is pure; test it. The null check has no
test: only the window can raise events.

### 5. GPU selection misses required features

**Status: fixed**, 2026-12-23.

**Where:** `isDeviceSuitable` (`vulkan_context.cpp`) checks the API version, the swapchain extension, queues, dynamic
rendering and synchronization2. `createLogicalDevice` also turns on descriptor indexing, buffer device address and
timeline semaphores, so an unsuitable GPU is chosen and then device creation fails. **Fix:** one list of required
features, used by both. `DeviceRequirements` in `vulkan_types.cppm` already describes most of it and is unused.
**Test:** a table of capability sets, each with one feature missing. Each is rejected with a message naming it.

### 6. A missing validation layer stops the app

**Status: fixed**, 2026-12-23.

**Where:** `vulkan_context.cpp`, `StatusCode::FailedToFindRequiredVulkanInstanceLayer`. **Fix:** warn, name the remedy,
continue without the layer. **Test:** the pure function that turns (wanted layers, available layers) into (enabled
layers, warnings).

### 7. No barrier between two identical writes

**Status: fixed**, 2026-12-29.

**Where:** `FrameGraphCore::buildBarriers` (`frame_graph_core.cpp`): `if (!aliasing && current == desired) return;`. Two
compute passes writing one buffer, or two passes blending into one colour target, have equal usages, so the second can
overtake the first. **Fix:** skip only when neither access writes.

```cpp
const bool hazard = IsWriteAccess(current.Access) || IsWriteAccess(desired.Access);
if (!aliasing && !hazard && current == desired) {
    return;
}
```

A graph that declares no usages still gets no barriers, because `AccessFlags::None` isn't a write. The existing test
"Unchanged usage emits no barrier" uses empty usages and stays as it is. "Read-modify-write never transitions through
undefined" writes twice in a row, so this fix changes what it expects: two barriers, not one. **Test:** write → write
with the same usage gives one barrier; read → read with the same usage gives none.

**The same function has two more faults:**

- A pass that reads and writes one resource gets two barriers for it in one batch, and they have no order between them.
- A read without a usage, after an access with one, gets a barrier to layout `Undefined`, which [Vulkan
  forbids](https://docs.vulkan.org/refpages/latest/refpages/source/VkImageMemoryBarrier2.html).

**Fix:** one barrier per resource and pass, and none for an access without a usage ([phase 3, step
3](phases/03-frame-graph-on-vulkan.md#3-barriers-between-writes)). **Test:** one for each.

### 8. Reused textures don't wait for the previous frame

**Status: fixed**, 2026-12-30, between frames in [phase 3, step
4](phases/03-frame-graph-on-vulkan.md#4-barriers-between-frames), and within a frame in [step
5](phases/03-frame-graph-on-vulkan.md#5-turn-memory-sharing-off).

**Where:** `TransientPool::acquireFrom` hands frame N the image frame N−1 used. The first barrier starts from an empty
usage, so it waits for nothing, and both frames can write one image at the same time. The same happens within a frame
when two transients share an image. **Fix:** the pool remembers how each image was last used and returns it on acquire;
the graph adds it to the first barrier. A barrier also covers earlier submissions on the same queue, so no semaphore is
needed. **Test:** two frames using one transient. The second frame's first barrier has the first frame's last stages and
access in `Before`, and layout `Undefined`, which drops the old contents.

### 9. Barriers name a graph id, not a resource

**Status: fixed**, 2026-12-29.

**Where:** `ResourceBarrier::Entry` (`engine/rhi/barrier_types.cppm`). A backend can't get from the id to an image.
**Fix:** the graph's core keeps planning in ids. `FrameGraph<B>` turns each planned barrier into an `ImageBarrier` or
`BufferBarrier` that holds the real object, just before emitting. **Test:** the mock command list records the image id
of every barrier.

### 10. Parallel recording puts barriers last

**Status: fixed**, 2026-12-30.

**Where:** `FrameGraph::Submit` (`frame_graph.cppm`) emits every pass's barriers into worker 0's list after all bodies
have recorded, and `Execute` is the only path that interleaves them. `RecordParallel` also puts the passes in the wrong
order: each thread records whichever passes the job system gives it into its own list, and the lists are submitted by
worker number. A pass can therefore run before the one whose result it reads. In a test with 40 passes that each read
the one before, all 20 recordings were in the wrong order. **Fix:** split the execution order into consecutive groups.
Each group records into its own list, each pass's barriers first. Lists are submitted in order ([phase 3, step
6](phases/03-frame-graph-on-vulkan.md#6-parallel-recording-thats-correct)). **Test:** with a mock backend that records
in parallel and keeps its commands, joining the lists in submit order gives the same commands as `Execute`.

### 11. Memory sharing is on but asserts

**Status: fixed**, 2026-12-30. The test on a real GPU is "textures of different sizes can follow each other"
(`tests/src/vulkan/frame_graph_tests.cpp`), from [phase 3, step
10](phases/03-frame-graph-on-vulkan.md#10-time-and-label-every-pass).

**Where:** `VulkanBackend::kHasMemoryAliasing = true`, but `FrameGraphTexture::Acquire` asserts if the plan placed the
texture, because heaps don't exist. **Fix:** set it to `false`. Whole-texture reuse through `TransientPool` works
without it. The graph must also stop planning who takes over whose memory on such a backend: it plans that for every
backend, and a reused texture's first barrier then waits for the wrong user ([phase 3, step
5](phases/03-frame-graph-on-vulkan.md#5-turn-memory-sharing-off)). [Phase 10, step
8](phases/10-hidden-objects-and-frame-budget.md#8-turn-memory-sharing-on) builds what's missing and turns sharing on.
**Test:** a Vulkan graph with two disjoint, different-sized transients
runs. On a backend that can't share memory, no first barrier names another texture's usage.

### 12. Templates that don't compile once used

A template's member functions compile only when something calls them, which hid these:

| Where | Problem | Phase |
|---|---|---|
| `ShaderModuleCache::Invalidate` | `mDeletionQueue->Push`, but it's a reference. Fixed in phase 2 by deleting it; phase 7 writes a new one | 2 |
| `FrameGraphTexture`, `FrameGraphBuffer` | Call `GetTransients()` and `GetRegistry()`; `Device` has `Transients()` and `GetTransientRegistry()`. Fixed in phase 3, 2026-12-29 | 3 |
| `UploadRing` | Initialises a pointer from a reference; its destructor has no body | 4 |

**Fix:** correct them, and instantiate every renderer template explicitly for `VulkanBackend` in `vulkan_renderer.cpp`,
so the next one fails the build. [Phase 1, step
11](phases/01-foundation-and-frame-loop.md#11-finish-rendererbackend) does that for the templates that compile already,
phase 2 for the two shader caches, and [phase 3, step
1](phases/03-frame-graph-on-vulkan.md#1-make-the-resource-types-compile) for the frame graph's. **Test:** the explicit
instantiation. `frame_graph_resource_tests.cpp` and `pooled_transients_benchmarks.cpp` return to their builds in phase
3.

### 13. Entities can be destroyed twice

**Where:** `EntityManager::DestroyEntity` (`engine/ecs/entity_manager.cpp`) doesn't check the entity is alive. The
second call puts its index in the free list again, so two later entities share an id. `IsActive` also reads past the end
of the array for an index it never handed out. **Fix:** `IsActive` checks bounds; `DestroyEntity` asserts and returns if
the entity isn't active. **Test:** destroy twice, create enough entities to use the free list (more than 2,048), assert
all ids differ.

### 14. New deletions go into the wrong bucket

**Status: fixed**, 2026-12-25.

**Where:** `DeletionQueue::Collect(completed)` empties bucket `completed % F`, then sends new deletions to `(completed +
1) % F`. With two frames in flight, frame N empties bucket `N % 2` and writes to the other one, which frame N+1 empties
after waiting only for frame N−1. Objects frame N uses are freed while it runs. Moving the call after the wait ([bug
2](#2-deleted-objects-are-freed-before-the-wait)) doesn't fix this. **Fix:** replace `Collect` with `BeginSlot(slot)`,
which empties that bucket and sends new deletions to the same one. **Test:** the same as bug 2, for three frames in a
row, with `kFramesInFlight` of 2 and 3.

### 15. Default textures are estimated at zero bytes

**Status: fixed**, 2026-12-25.

**Where:** `TextureDescriptor::Samples` defaulted to `SampleCount::None`, which is 0, and `EstimateTextureBytes`
multiplied by it. **Fix:** the default is `SampleCount::X1`. `VulkanContext::GetImageMemoryRequirements` asks the driver,
with the same settings `CreateImage` uses, and only the mock backend adds up sizes itself. **Test:** a 4×4 RGBA8 texture
with default samples is 64 bytes in the mock, and the driver's answer isn't 0.

### 16. The transient registry reserves 17 MB

**Status: fixed**, 2026-12-28.

**Where:** `Device`'s constructor passed `MaxTextures` (262,144) and `MaxBuffers` (65,536) to `TransientRegistry` as the
expected number of *transient* descriptions. At 56 and 40 bytes each, that's about 17 MB. **Fix:** pass
`MaxTransientTextures` and `MaxTransientBuffers` (128 each). **Test:** creating a device allocates less than 1 MB, and
only the transient limits change how much.

### 17. Semaphores are destroyed while presenting

**Status: fixed**, 2026-12-25.

**Where:** `VulkanSwapchain::Recreate` waits for the device to go idle, destroys the present semaphores, then destroys
the old swapchain. Waiting for the device doesn't cover presenting: with the base extension ["there is no way to provide
feedback as to when a semaphore used for presentation can be
freed"](https://docs.vulkan.org/features/latest/features/proposals/VK_EXT_swapchain_maintenance1.html). **Fix:** when
`VK_KHR_swapchain_maintenance1` or the EXT version is available (your GPU has both), give each present a fence and wait
for it before destroying. In every case, destroy the old swapchain first, then its semaphores. **Test:** the order of
the calls; resize 100 times in a run with validation on, with no messages.

### 18. A lost surface is treated as a lost GPU

**Status: fixed**, 2026-12-25.

**Where:** `Acquire`, `Present` and `Recreate` call `MarkDeviceLost()` for every unexpected result, including
`VK_ERROR_SURFACE_LOST_KHR`. **Fix:** all of them pass their result to `handleSwapchainResult`, which calls
`MarkDeviceLost()` only for `VK_ERROR_DEVICE_LOST`. The next `Recreate` replaces a lost surface. **Test:** a table of
every result in [the errors table](architecture.md#errors).

### 19. `PipelineCache` trusts the hash

**Status: fixed**, 2026-12-27.

**Where:** `PipelineCache::Get` looks up by a 64-bit hash and never compares the descriptions, so a collision returns
the wrong pipeline. A failed creation is stored too, and never retried. **Fix:** store the description with the pipeline
and compare it, as `TransientRegistry` does. Don't store failures. **Test:** two different descriptions forced to one
hash give two pipelines; a failed creation is retried.

### 20. Presenting on a queue that might not support it

**Status: fixed**, 2026-12-23.

**Where:** `Present` always uses the graphics queue, but selection accepts a GPU whose only presenting family is a
different one. **Fix:** require one family that does both graphics and presenting. **Test:** a capability set with
separate families is rejected with that reason.

### 21. Validation messages are never shown

**Status: fixed**, 2026-12-23.

**Where:** `VulkanContext::createInstance` links its message callback to `VkInstanceCreateInfo` and nowhere else. [That
one is only used](https://docs.vulkan.org/refpages/latest/refpages/source/VkInstanceCreateInfo.html) while the instance
is being created or destroyed. The layer runs, but every message in between is dropped, so "zero validation messages"
is always true. **Fix:** also register the callback with `vkCreateDebugUtilsMessengerEXT`. **Test:** make one wrong call
on purpose and require exactly one error.

### 22. Validation misses hazards between frames

**Status: fixed**, 2026-12-29.

**Where:** `VulkanQueue::WaitValue` calls `vkWaitSemaphores` for any value, also for one it has already waited for, and
for 0, where every frame slot starts. The [validation
layer](https://github.com/KhronosGroup/Vulkan-ValidationLayers/blob/vulkan-sdk-1.4.350/layers/sync/sync_validation.cpp#L264)
looks for the first submit whose value is *at least* the one waited for, and forgets it once it's found. A second wait
for the same value therefore finds the next submit, which the layer then takes for finished. The second frame waits for
0, so from then on the layer has always forgotten the frame before, and reports no missing barrier between two frames.
**So a clean validation run from before this fix proves nothing about barriers between frames.** The committed code was
run again with the fix, all tests and both apps, and validation reported nothing.

**Fix:** the queue remembers the highest value that it has waited for, and returns at once for anything up to it. That
value isn't protected against other threads, so only the thread that submits may call `WaitValue`. **Test:** intercept
`vkWaitSemaphores`. Waiting for 0, for a value twice and for an older one asks the driver only once. The test in [phase
3](phases/03-frame-graph-on-vulkan.md#tests) that takes out the wait for the frame before shows that validation reports
it.

### 23. An import has no descriptor

**Status: accepted**, 2026-12-30. It stays as it is. It comes with [phase 3, step
7](phases/03-frame-graph-on-vulkan.md#7-import-with-a-known-state).

**Where:** `GetDescriptor` in `FrameGraph` and in `FrameGraphResources`. The descriptor of a `FrameGraphTexture` or a
`FrameGraphBuffer` is the id that `TransientRegistry` gave it. An import doesn't come from the pool, so it has no such
id, and `Import` doesn't ask for one. For an import, `GetDescriptor` therefore returns an empty id and reports nothing.
A pass that looks that id up with `TransientRegistry::Descriptor` stops at an assert in Debug, but reads outside the
array in Release. This was found by reading the code, not by running it.

**What to do instead:** read what you need from the resource itself. `VulkanImage` holds its size and format, and
`VulkanBuffer` holds its size:

```cpp
const Extent3D size = context.Resources.Get(data.Target).Image().Extents;
```

**Why it's accepted:** no engine code asks an import for its descriptor. **If that changes,** let `GetDescriptor` report
an import with `ReportInvalid`, so that Debug stops there and Release skips the frame. **Test:** in Release, asking an
import for its descriptor makes the graph invalid.

### 24. A frame is presented after a failed submit

**Status: fixed**, 2026-12-31.

**Where:** `RendererImpl<B>::Render()`. It called `Present` even if `Submit` had failed. Nothing signals the semaphore
that presenting waits for then, so `vkQueuePresentKHR` never returned (RX 6900 XT, Mesa), and no layer could save.
**Fix:** present only while the device isn't lost. **Test:** in "reports a lost device in the frame that loses it", a
frame that loses the device at the submit presents nothing. A `[gpu]` test does the same with the whole engine.
